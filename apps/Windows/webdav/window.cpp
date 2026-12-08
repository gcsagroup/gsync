// PBsync WebDAV 的 Win32 窗体。只有显式退出或系统结束会话才释放服务，关闭和最小化均收起到托盘。
#include "server.hpp"
#include "tray.hpp"
#include "service_view.hpp"
#include "service_controls.hpp"
#include "username_input.hpp"
#include "single_instance.hpp"
#include "window_backdrop.hpp"
#include "window_icon.hpp"
#include <shlobj.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <optional>

namespace pb::davhost {
namespace {
using namespace pb::ui;
constexpr wchar_t webDavWindowClass[] = L"PBsyncWebDavWindow";
enum FieldId {
    enableHttps = 300,
    addressBox = 303,
    portBox,
    directoryBox,
    userBox,
    passwordBox,
    browseButton,
    statusLabel,
    bookmarksBox,
    vaultBox,
    noticeLabel,
    toggleService,
    firstLabel = 330
};
constexpr std::array<const wchar_t*, 7> labels{L"监听地址", L"端口",       L"数据目录",  L"用户名",
                                               L"密码",     L"收藏夹地址", L"密码库地址"};
constexpr std::array<int, 7> inputs{addressBox,  portBox,      directoryBox, userBox,
                                    passwordBox, bookmarksBox, vaultBox};
constexpr UINT_PTR copyFeedbackTimer = 1;
constexpr UINT_PTR statusPulseTimer = 2;
constexpr COLORREF warningInk = RGB(158, 58, 40);

class Window {
public:
    HWND hwnd{};
    Fonts fonts;
    UsernameInput usernameInput;
    int hot{};
    bool ready{};
    UINT explorerRestart = RegisterWindowMessageW(L"TaskbarCreated");

    void create() {
        fonts.set(GetDpiForWindow(hwnd));
        headingIcon_.resize(px(38));
        for (auto [id, text] :
             {std::pair{SC_MINIMIZE, L"最小化"}, {SC_MAXIMIZE, L"最大化"}, {SC_CLOSE, L"收起到托盘"}})
            child(hwnd, L"BUTTON", text, WS_CHILD | BS_OWNERDRAW, id, fonts.body);
        const DWORD tab = WS_CHILD | WS_TABSTOP;
        child(hwnd, L"BUTTON", L"启用 HTTPS", tab | BS_AUTOCHECKBOX, enableHttps, fonts.body);
        for (size_t i = 0; i < inputs.size(); ++i) {
            int id = inputs[i];
            child(hwnd, L"STATIC", labels[i], WS_CHILD | SS_OWNERDRAW, firstLabel + static_cast<int>(i),
                  fonts.small);
            if (id == addressBox) {
                auto combo = child(hwnd, L"COMBOBOX", nullptr, tab | CBS_DROPDOWNLIST | WS_VSCROLL, id, fonts.input);
                if (!SetWindowSubclass(combo, addressControlProc, 1, reinterpret_cast<DWORD_PTR>(&fonts)))
                    throw Fault("无法初始化监听地址选择框。");
            } else {
                DWORD style = tab | ES_AUTOHSCROLL;
                if (id == passwordBox) style |= ES_PASSWORD;
                if (id == portBox) style |= ES_NUMBER;
                if (id == bookmarksBox || id == vaultBox) style |= ES_READONLY;
                auto field = child(hwnd, L"EDIT", nullptr, style, id, fonts.input);
                if (id == userBox) usernameInput.attach(field);
                send(field, EM_LIMITTEXT, id == portBox ? 5 : 32767);
                if (id == userBox || id == passwordBox)
                    send(field, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(id == userBox ? L"输入英文用户名" : L"输入密码"));
                if (id == bookmarksBox || id == vaultBox) {
                    send(field, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"—"));
                    child(hwnd, L"BUTTON", id == bookmarksBox ? L"复制收藏夹地址" : L"复制密码库地址",
                          tab | BS_OWNERDRAW, id == bookmarksBox ? copyBookmarks : copyVault, fonts.body);
                }
            }
            if (id == directoryBox) child(hwnd, L"BUTTON", L"浏览…", tab | BS_OWNERDRAW, browseButton, fonts.body);
            if (id == passwordBox) {
                child(hwnd, L"BUTTON", L"启动服务", tab | BS_OWNERDRAW, toggleService, fonts.body);
                child(hwnd, L"BUTTON", L"退出程序", tab | BS_OWNERDRAW, exitApp, fonts.body);
            }
        }
        child(hwnd, L"STATIC", L"已停止", WS_CHILD | SS_OWNERDRAW, statusLabel, fonts.bodyBold);
        child(hwnd, L"STATIC", L"", WS_CHILD | SS_OWNERDRAW, noticeLabel, fonts.small);
        PWSTR local{};
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) {
            SetWindowTextW(control(directoryBox), (Path(local) / L"PBsync" / L"WebDAV").c_str());
            CoTaskMemFree(local);
        }
        refreshAddresses();
        mode_ = selectedMode();
        SetWindowTextW(control(portBox), ports_[static_cast<size_t>(mode_)].c_str());
        layout();
        update();
    }

    HWND control(int id) const {
        return GetDlgItem(hwnd, id);
    }
    int px(int n) const {
        return fonts.px(n);
    }
    // 编辑控件外的内边距也是输入区。从这里点击按相邻字符定位插入点，键盘和选区仍由原生控件处理。
    int fieldAt(POINT point) const {
        for (size_t i = 0; i < inputs.size(); ++i)
            if (PtInRect(&view_.fields[i], point) && IsWindowEnabled(control(inputs[i]))) return inputs[i];
        return 0;
    }
    bool focusField(POINT point) {
        const int id = fieldAt(point);
        if (!id) return false;
        HWND field = control(id);
        SetFocus(field);
        if (id == addressBox) send(field, CB_SHOWDROPDOWN, TRUE);
        else {
            MapWindowPoints(hwnd, field, &point, 1);
            const auto index = point.x <= 0 ? 0 : LOWORD(send(field, EM_CHARFROMPOS, 0, MAKELPARAM(point.x, 0)));
            send(field, EM_SETSEL, index, index);
        }
        return true;
    }
    void layout() {
        if (!control(statusLabel)) return;
        RECT frame{};
        GetClientRect(hwnd, &frame);
        view_.arrange(frame, fonts, 0);
        if (noticeField_) {
            // 借用原有标签行，按当前字体实际宽度为说明让出位置，卡片和按钮的坐标保持稳定。
            const auto index = static_cast<size_t>(*noticeField_);
            RECT& label = view_.labels[index];
            view_.notice = label;
            auto dc = GetDC(hwnd);
            const auto size = measureText(dc, labels[index], 0, fonts.small);
            ReleaseDC(hwnd, dc);
            label.right = label.left + size.cx;
            view_.notice.left = label.right + px(8);
            view_.notice.top += std::max<LONG>(0, (label.bottom - label.top - size.cy) / 2);
        } else if (!notice_.empty()) {
            auto dc = GetDC(hwnd);
            const auto size = measureText(dc, notice_, view_.notice.right - view_.notice.left, fonts.small);
            ReleaseDC(hwnd, dc);
            view_.arrange(frame, fonts, std::max<int>(px(21), size.cy));
        }
        auto position = [&](int id, RECT r) {
            place(control(id), r.left, r.top, r.right - r.left, r.bottom - r.top);
        };
        for (auto id : {SC_CLOSE, SC_MAXIMIZE, SC_MINIMIZE}) {
            const int x = frame.right - px(id == SC_CLOSE ? 46 : id == SC_MAXIMIZE ? 92 : 138);
            position(id, {x, 0, x + px(46), px(captionHeight)});
        }
        SetWindowTextW(control(SC_MAXIMIZE), IsZoomed(hwnd) ? L"还原" : L"最大化");
        for (size_t i = 0; i < inputs.size(); ++i) {
            position(firstLabel + static_cast<int>(i), view_.labels[i]);
            RECT r = view_.fields[i];
            if (inputs[i] == addressBox) {
                // 下拉框的窗口高度包含选项列表，收起部分由系统字体决定。
                r.left += px(10);
                r.right -= px(6);
                const auto boxHeight = send(control(addressBox), CB_GETITEMHEIGHT, WPARAM(-1)) +
                    2 * GetSystemMetricsForDpi(SM_CYEDGE, fonts.dpi);
                r.top += std::max<LONG>(0, (r.bottom - r.top - boxHeight) / 2);
                r.bottom = r.top + px(180);
            } else {
                const int y = (r.top + r.bottom - fonts.inputLineHeight) / 2;
                r = {r.left + px(11), y, r.right - px(10), y + fonts.inputLineHeight};
            }
            position(inputs[i], r);
        }
        position(enableHttps, view_.https);
        position(browseButton, view_.browse);
        position(toggleService, view_.action);
        position(copyBookmarks, view_.copy[0]);
        position(copyVault, view_.copy[1]);
        position(exitApp, view_.exit);
        position(statusLabel, view_.status);
        if (notice_.empty()) ShowWindow(control(noticeLabel), SW_HIDE);
        else position(noticeLabel, view_.notice);
        // 按钮的渐变取样位置随尺寸变化，即使标题按钮位置未变也需要重绘。
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }

    void paint(HDC dc) const {
        RECT frame{};
        GetClientRect(hwnd, &frame);
        paintWindowBackdrop(dc, frame);
        const int left = view_.settings.left, heading = px(frameContentTop);
        auto icon = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICON));
        DrawIconEx(dc, left, heading + px(2), headingIcon_.get(icon), px(38), px(38), 0, nullptr, DI_NORMAL);
        draw(dc, L"WebDAV 服务", {left + px(50), heading, view_.status.left-px(12), heading + px(40)}, fonts.title, ink);
        for (const RECT& card : {view_.settings, view_.links}) roundBox(dc, card, px(26), white, border);
        auto section = [&](RECT r, LPCWSTR symbol, LPCWSTR title) {
            const int y = (r.top+r.bottom-px(26))/2;
            RECT tile{r.left,y,r.left+px(26),y+px(26)};
            roundBox(dc, tile, px(10), tint, tint);
            draw(dc, symbol, tile, fonts.icons, green, DT_CENTER);
            r.left = tile.right + px(9);
            draw(dc, title, r, fonts.bodyBold, ink);
        };
        section(view_.settingsTitle, L"\uE713", L"服务设置");
        section(view_.linksTitle, L"\uE71B", L"客户端连接地址");
        for (size_t i = 0; i < inputs.size(); ++i) {
            HWND field = control(inputs[i]);
            const auto colors = fieldColors(field, inputs[i] == bookmarksBox || inputs[i] == vaultBox);
            const bool invalid = noticeField_ && static_cast<size_t>(*noticeField_) == i;
            RECT bounds = view_.fields[i];
            if (GetFocus() == field && IsWindowEnabled(field)) {
                const auto outline = invalid ? warningInk : green;
                roundBox(dc, bounds, px(16), outline, outline);
                InflateRect(&bounds, -px(2), -px(2));
                roundBox(dc, bounds, px(12), colors.surface, colors.surface);
            } else roundBox(dc, bounds, px(16), colors.surface, invalid ? warningInk : colors.outline);
        }
        if (!IsZoomed(hwnd)) FrameRect(dc, &frame, theme_.outline);
    }

    LRESULT button(const DRAWITEMSTRUCT& item) const {
        const int id = item.CtlID;
        if (isCaptionButton(id)) {
            RECT frame{};
            GetClientRect(hwnd, &frame);
            paintBackdropUnder(hwnd, item, frame);
            paintCaptionButton(item, hot == id, IsZoomed(hwnd) != FALSE, fonts.captionSymbols, CLR_INVALID, ink, theme_.outline);
            return TRUE;
        }
        auto dc = item.hDC;
        RECT r = item.rcItem;
        if (id == noticeLabel || (id >= firstLabel && id < firstLabel + static_cast<int>(labels.size()))) {
            fill(dc, r, white);
            if (id == noticeLabel) drawTextBlock(dc, notice_, r, fonts.small, warningInk, DT_WORDBREAK);
            else draw(dc, labels[id - firstLabel], r, fonts.small, secondary);
            return TRUE;
        }
        if (id == statusLabel) {
            RECT frame{};
            GetClientRect(hwnd, &frame);
            paintBackdropUnder(hwnd, item, frame);
            const auto face = stopping_ ? RGB(250,238,211) : running() ? tint : RGB(232,238,235);
            const auto text = stopping_ ? RGB(126,85,22) : running() ? greenDark : RGB(77,95,86);
            roundBox(dc, r, r.bottom-r.top, face, face);
            RECT icon{r.left+px(8),r.top,r.left+px(33),r.bottom};
            if (running()) drawRunningDot(dc, icon, fonts, statusAnimating_);
            else draw(dc, stopping_ ? L"…" : L"■", icon, fonts.small, text, DT_CENTER);
            r.left = icon.right;
            draw(dc, textOf(item.hwndItem), r, fonts.bodyBold, text);
            return TRUE;
        }
        const bool disabled = (item.itemState & ODS_DISABLED) != 0, pressed = (item.itemState & ODS_SELECTED) != 0;
        const bool primary = id == toggleService;
        const bool hovered = (send(item.hwndItem, BM_GETSTATE) & BST_HOT) != 0;
        fill(dc, r, white);
        const auto face = disabled ? soft : primary ? (pressed || hovered ? greenDark : green)
                                                    : pressed || hovered ? tint : fieldSurface;
        const auto text = disabled ? secondary : primary ? white : id == exitApp ? secondary : ink;
        if (id != exitApp || pressed || hovered) roundBox(dc, r, px(18), face, primary || disabled ? face : fieldOutline);
        if (primary) {
            RECT icon{r.left+px(8),r.top,r.left+px(34),r.bottom};
            draw(dc, server_ ? L"\uE71A" : L"\uE768", icon, fonts.icons, text, DT_CENTER);
            r.left = icon.right;
            draw(dc, textOf(item.hwndItem), r, fonts.bodyBold, text);
        } else if (id == copyBookmarks || id == copyVault) {
            draw(dc, id == copiedAddress_ ? L"\uE73E" : L"\uE8C8", r, fonts.icons, disabled ? secondary : greenDark, DT_CENTER);
        } else draw(dc, textOf(item.hwndItem), r, fonts.body, text, DT_CENTER);
        if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
            RECT focus = item.rcItem;
            InflateRect(&focus, -px(3), -px(3));
            DrawFocusRect(dc, &focus);
        }
        return TRUE;
    }

    void command(int id) {
        if (id == toggleService || id == IDOK) {
            // 回车可提交启动表单；运行时只在启停按钮有焦点时才允许用回车停止。
            if (stopping_ || exiting_ || (id == IDOK && server_ && GetFocus() != control(toggleService))) return;
            id = server_ ? stopService : startService;
        }
        if (id == enableHttps && !server_) {
            refreshAddresses();
            selectEndpoint();
        } else if (id == addressBox && !server_) {
            selectEndpoint();
        } else if (id == startService && !server_) {
            const auto port = readPort();
            if (!port) throw SettingError(Setting::port, "1–65535");
            // 即使刷新网卡曾失败，注册监听时仍以此刻的复选框为准，勾选 HTTPS 绝不退回明文。
            auto url = endpoint(selectedMode(), textOf(control(addressBox)), *port);
            const auto username = textOf(control(userBox));
            if (!isEnglishUsernameText(username)) throw SettingError(Setting::username, "请使用半角英文字符");
            auto password = textOf(control(passwordBox));
            auto auth = authorization(username, password);
            SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t));
            server_ = std::make_unique<Server>(
                url, Path(textOf(control(directoryBox))), std::move(auth),
                [target = hwnd](ULONG error) { PostMessageW(target, serverFinished, error, 0); });
            SetWindowTextW(control(bookmarksBox), (url + L"bookmarks/").c_str());
            SetWindowTextW(control(vaultBox), (url + L"vault/").c_str());
            setNotice(L"");
            update();
        } else if (id == stopService && server_ && !stopping_) {
            stopping_ = true;
            resetCopyFeedback();
            setNotice(L"");
            update();
            server_->requestStop();
        } else if (id == browseButton && !server_) {
            BROWSEINFOW dialog{};
            dialog.hwndOwner = hwnd;
            dialog.lpszTitle = L"选择 WebDAV 数据目录";
            dialog.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
            ModalBackdrop shade(hwnd);
            auto path = SHBrowseForFolderW(&dialog);
            if (path) {
                PWSTR selected{};
                if (SUCCEEDED(SHGetNameFromIDList(path, SIGDN_FILESYSPATH, &selected))) {
                    SetWindowTextW(control(directoryBox), selected);
                    CoTaskMemFree(selected);
                }
                CoTaskMemFree(path);
            }
        } else if ((id == copyBookmarks || id == copyVault) && server_ && !stopping_) {
            auto value = textOf(control(id == copyBookmarks ? bookmarksBox : vaultBox));
            auto bytes = (value.size() + 1) * sizeof(wchar_t);
            auto memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (!memory) throw Fault("无法复制连接地址。");
            auto data = GlobalLock(memory);
            if (data) {
                memcpy(data, value.c_str(), bytes);
                GlobalUnlock(memory);
            }
            bool copied = false;
            if (data && OpenClipboard(hwnd)) {
                copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
                CloseClipboard();
            }
            if (!copied) {
                GlobalFree(memory);
                throw Fault("剪贴板当前不可用。");
            }
            resetCopyFeedback();
            if (SetTimer(hwnd, copyFeedbackTimer, 1400, nullptr)) {
                copiedAddress_ = id;
                InvalidateRect(control(id), nullptr, FALSE);
            }
        } else if (id == showWindow)
            show();
        else if (id == exitApp) {
            exiting_ = true;
            if (!server_)
                DestroyWindow(hwnd);
            else
                command(stopService);
        } else if (isCaptionButton(id)) {
            if (id == SC_MAXIMIZE && IsZoomed(hwnd)) id = SC_RESTORE;
            send(hwnd, WM_SYSCOMMAND, id);
        }
    }

    void done(ULONG error) {
        resetCopyFeedback();
        server_.reset();
        stopping_ = false;
        SetWindowTextW(control(bookmarksBox), L"");
        SetWindowTextW(control(vaultBox), L"");
        setNotice(error ? L"服务已停止，系统错误码 " + std::to_wstring(error) : L"");
        update();
        if (exiting_) DestroyWindow(hwnd);
    }
    void show() {
        inTray_ = false;
        ShowWindow(hwnd, IsIconic(hwnd) ? SW_RESTORE : SW_SHOW);
        HWND popup = GetLastActivePopup(hwnd);
        SetForegroundWindow(popup && IsWindowVisible(popup) ? popup : hwnd);
    }
    bool activate() {
        if (!ready || exiting_) return false;
        show();
        return true;
    }
    void resetCopyFeedback() {
        if (!copiedAddress_) return;
        KillTimer(hwnd, copyFeedbackTimer);
        InvalidateRect(control(copiedAddress_), nullptr, FALSE);
        copiedAddress_ = 0;
    }
    void hide() {
        if (tray_.update(hwnd, !!server_, stopping_)) {
            inTray_ = true;
            ShowWindow(hwnd, SW_HIDE);
        } else {
            show();
            setNotice(L"通知区域暂不可用，可使用设置区的退出程序。");
        }
    }
    void shellRestart() {
        if (!tray_.update(hwnd, !!server_, stopping_, true) && inTray_) show();
    }
    void trayEvent(WPARAM where, LPARAM event) {
        switch (LOWORD(event)) {
        case WM_CONTEXTMENU:
            tray_.menu(hwnd, {GET_X_LPARAM(where), GET_Y_LPARAM(where)}, !!server_, stopping_);
            break;
        case WM_RBUTTONUP:
            tray_.menu(hwnd, {-1, -1}, !!server_, stopping_);
            break;
        case WM_LBUTTONDBLCLK:
        case NIN_SELECT:
        case NIN_KEYSELECT:
            show();
            break;
        }
    }
    // 参数或剪贴板错误单独显示，不能把仍在监听的服务误标成已停止。
    void setNotice(const std::wstring& message, std::optional<Setting> field = std::nullopt) {
        if (notice_ == message && noticeField_ == field) return;
        noticeField_ = field;
        notice_ = message;
        SetWindowTextW(control(noticeLabel), message.c_str());
        layout();
        if (!message.empty()) NotifyWinEvent(EVENT_SYSTEM_ALERT, control(noticeLabel), OBJID_CLIENT, CHILDID_SELF);
    }
    void fieldError(Setting field, const std::wstring& reason) {
        setNotice(reason, field);
        SetFocus(control(inputs[static_cast<size_t>(field)]));
    }
    void fieldEdited(int id) {
        if (!noticeField_ || id != inputs[static_cast<size_t>(*noticeField_)]) return;
        if (id == portBox && !readPort()) return;
        if (id == userBox) {
            if (const char* issue = usernameIssue(textOf(control(userBox)))) {
                setNotice(wide(issue), Setting::username);
                return;
            }
        }
        if (!GetWindowTextLengthW(control(id))) return;
        setNotice(L"");
    }
    bool running() const {
        return server_ && !stopping_;
    }
    // 收进托盘、停止服务或关闭系统动画时撤销定时器，后台服务无需刷新界面。
    void syncStatusPulse(bool visible) {
        BOOL motion = FALSE;
        const bool animate = visible && running() && SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &motion, 0) && motion;
        if (animate == statusAnimating_) return;
        if (animate) statusAnimating_ = SetTimer(hwnd, statusPulseTimer, 50, nullptr) != 0;
        else {
            KillTimer(hwnd, statusPulseTimer);
            statusAnimating_ = false;
        }
        repaintStatusDot();
    }
    void repaintStatusDot() const {
        RECT slot{px(8), 0, px(33), view_.status.bottom - view_.status.top};
        InvalidateRect(control(statusLabel), &slot, FALSE);
    }
    void dpi(int value) {
        fonts.set(value);
        headingIcon_.resize(px(38));
        // 下拉框自己管理弹出列表，顶层表单只给直接子控件重新分配其对应角色的字体。
        for (HWND child = GetWindow(hwnd, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
            const int id = GetDlgCtrlID(child);
            HFONT font = fonts.body;
            if (std::ranges::find(inputs, id) != inputs.end()) font = fonts.input;
            else if (id == noticeLabel || (id >= firstLabel && id < firstLabel + int(labels.size()))) font = fonts.small;
            else if (id == statusLabel) font = fonts.bodyBold;
            send(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
        }
    }

private:
    Tray tray_;
    std::unique_ptr<Server> server_;
    Mode mode_{Mode::local};
    ServiceView view_;
    Theme theme_;
    SizedIcon headingIcon_{101};
    int copiedAddress_{};
    bool statusAnimating_{};
    std::wstring notice_;
    std::optional<Setting> noticeField_;
    std::array<std::wstring, 3> ports_{L"49176", L"49177", L"49178"};
    bool stopping_{}, exiting_{}, inTray_{};
    // 启动校验和修改后的即时反馈采用相同的端口范围和完整数字解析规则。
    std::optional<unsigned> readPort() const {
        const auto number = utf8(textOf(control(portBox)));
        unsigned port{};
        const auto parsed = std::from_chars(number.data(), number.data() + number.size(), port);
        if (parsed.ec != std::errc{} || parsed.ptr != number.data() + number.size() || !port || port > 65535)
            return std::nullopt;
        return port;
    }
    // 协议只由复选框决定；更换协议时尽量保留用户已选的网卡，原地址不可用时采用列表中优先级最高的可用地址。
    void refreshAddresses() {
        const HWND combo = control(addressBox);
        const auto previous = textOf(combo);
        const bool https = send(control(enableHttps), BM_GETCHECK) == BST_CHECKED;
        auto options = addresses(https ? Mode::https : Mode::privateHttp);
        if (!https) options.emplace_back(L"127.0.0.1");
        send(combo, CB_RESETCONTENT);
        for (const auto& ip : options) send(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(ip.c_str()));
        const auto selected = send(combo, CB_FINDSTRINGEXACT, -1, reinterpret_cast<LPARAM>(previous.c_str()));
        send(combo, CB_SETCURSEL, selected == CB_ERR ? 0 : selected);
    }
    Mode selectedMode() const {
        if (send(control(enableHttps), BM_GETCHECK) == BST_CHECKED) return Mode::https;
        return textOf(control(addressBox)) == L"127.0.0.1" ? Mode::local : Mode::privateHttp;
    }
    void selectEndpoint() {
        const auto mode = selectedMode();
        if (mode != mode_) {
            // 回环 HTTP、局域网 HTTP 和 HTTPS 分别保留本次会话最后填写的端口。
            ports_[static_cast<size_t>(mode_)] = textOf(control(portBox));
            mode_ = mode;
            SetWindowTextW(control(portBox), ports_[static_cast<size_t>(mode_)].c_str());
        }
        if (!noticeField_ || *noticeField_ == Setting::address) setNotice(L"");
        update();
    }
    void update() {
        constexpr int editable[]{browseButton, directoryBox, userBox, passwordBox, enableHttps, addressBox, portBox};
        for (int id : editable) EnableWindow(control(id), !server_);
        SetWindowTextW(control(toggleService), stopping_ ? L"正在停止" : server_ ? L"停止服务" : L"启动服务");
        EnableWindow(control(toggleService), !stopping_ && !exiting_);
        EnableWindow(control(copyBookmarks), running());
        EnableWindow(control(copyVault), running());
        SetWindowTextW(control(statusLabel), stopping_ ? L"正在停止" : running() ? L"运行中" : L"已停止");
        syncStatusPulse(IsWindowVisible(hwnd));
        InvalidateRect(control(statusLabel), nullptr, FALSE);
        if (!tray_.update(hwnd, !!server_, stopping_) && inTray_ && !exiting_) show();
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
};

LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
    auto* app = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        app->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (!app) return DefWindowProcW(hwnd, message, w, l);
    try {
        if (message == app->explorerRestart) {
            app->shellRestart();
            return 0;
        }
        switch (message) {
        case WM_CREATE:
            app->create();
            return 0;
        case WM_NCCALCSIZE:
        case WM_NCPAINT:
            return 0;
        case WM_NCACTIVATE:
            return activateFrame(hwnd, w);
        case WM_NCHITTEST:
            return mainFrameHitTest(hwnd, l, 0, app->fonts.dpi);
        case WM_SETCURSOR:
            if (reinterpret_cast<HWND>(w) == hwnd && LOWORD(l) == HTCLIENT) {
                POINT point{};
                GetCursorPos(&point);
                ScreenToClient(hwnd, &point);
                const int id = app->fieldAt(point);
                if (id && id != addressBox) { SetCursor(LoadCursorW(nullptr, IDC_IBEAM)); return TRUE; }
            }
            break;
        case WM_LBUTTONDOWN:
            if (app->focusField({GET_X_LPARAM(l), GET_Y_LPARAM(l)})) return 0;
            break;
        case WM_NCMOUSEMOVE:
            hoverCaptionButton(hwnd, app->hot, captionCommand(w));
            break;
        case WM_NCMOUSELEAVE:
            hoverCaptionButton(hwnd, app->hot, 0);
            break;
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONDBLCLK:
            if (pressCaptionButton(hwnd, w, l)) return 0;
            break;
        case WM_GETMINMAXINFO:
            mainWindowLimits(hwnd, *reinterpret_cast<MINMAXINFO*>(l), app->px(700), app->px(490));
            return 0;
        case WM_SIZE:
            if (w == SIZE_MINIMIZED)
                app->hide();
            else
                app->layout();
            return 0;
        case WM_DPICHANGED: {
            app->dpi(LOWORD(w));
            auto r = reinterpret_cast<RECT*>(l);
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            app->layout();
            return 0;
        }
        case WM_SYSCOMMAND:
            if ((w & 0xfff0) == SC_MINIMIZE || (w & 0xfff0) == SC_CLOSE) {
                app->hide();
                return 0;
            }
            break;
        case WM_CLOSE:
            app->hide();
            return 0;
        case WM_QUERYENDSESSION:
            return TRUE;
        case WM_SHOWWINDOW:
            app->syncStatusPulse(w != 0);
            break;
        case WM_SETTINGCHANGE:
            app->syncStatusPulse(IsWindowVisible(hwnd));
            break;
        case WM_ENDSESSION:
            if (w) DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        case WM_COMMAND:
            if (HIWORD(w) == EN_CHANGE) app->fieldEdited(LOWORD(w));
            if (HIWORD(w) == BN_CLICKED || (LOWORD(w) == addressBox && HIWORD(w) == CBN_SELCHANGE))
                app->command(LOWORD(w));
            if (HIWORD(w) == EN_SETFOCUS || HIWORD(w) == EN_KILLFOCUS ||
                (LOWORD(w) == addressBox && (HIWORD(w) == CBN_SETFOCUS || HIWORD(w) == CBN_KILLFOCUS)))
                InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_NOTIFY: {
            auto* item = reinterpret_cast<NMCUSTOMDRAW*>(l);
            if (item->hdr.code == BCN_HOTITEMCHANGE) {
                InvalidateRect(item->hdr.hwndFrom, nullptr, FALSE);
                return 0;
            }
            if (item->hdr.idFrom == enableHttps && item->hdr.code == NM_CUSTOMDRAW && item->dwDrawStage == CDDS_PREPAINT) {
                drawHttpsOption(*item, app->fonts);
                return CDRF_SKIPDEFAULT;
            }
            break;
        }
        case WM_DRAWITEM:
            return app->button(*reinterpret_cast<DRAWITEMSTRUCT*>(l));
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            auto dc = BeginPaint(hwnd, &ps);
            app->paint(dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT: {
            int id = GetDlgCtrlID(reinterpret_cast<HWND>(l));
            const bool input = id >= portBox && id <= passwordBox;
            const bool output = id == bookmarksBox || id == vaultBox;
            COLORREF bg = input || output ? fieldColors(reinterpret_cast<HWND>(l), output).surface : white;
            HDC dc = reinterpret_cast<HDC>(w);
            SetBkColor(dc, bg);
            SetDCBrushColor(dc, bg);
            SetTextColor(dc, id == noticeLabel ? warningInk
                             : id >= firstLabel && id < firstLabel + 7 ? secondary
                                                                       : ink);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        case activateInstance:
            return app->activate();
        case usernamePasteRejected:
            app->setNotice(L"请使用半角英文字符", Setting::username);
            return 0;
        case WM_TIMER:
            if (w == copyFeedbackTimer) { app->resetCopyFeedback(); return 0; }
            if (w == statusPulseTimer) { app->repaintStatusDot(); return 0; }
            break;
        case trayMessage:
            app->trayEvent(w, l);
            return 0;
        case serverFinished:
            app->done(static_cast<ULONG>(w));
            return 0;
        }
    } catch (const SettingError& e) {
        if (message == WM_CREATE) return -1;
        app->show();
        app->fieldError(e.setting, wide(e.what()));
    } catch (const std::exception& e) {
        if (message == WM_CREATE) return -1;
        app->show();
        try {
            app->setNotice(wide(e.what()));
        } catch (...) {
            app->setNotice(L"操作失败，请检查设置。");
        }
    }
    return DefWindowProcW(hwnd, message, w, l);
}
} // namespace
} // namespace pb::davhost

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int show) {
    using namespace pb;
    using namespace pb::davhost;
    const bool fixture = std::wstring_view(args) == L"--fixture";
    InstanceLock instanceLock;
    // 旧版服务的托盘菜单已支持“打开窗口”；无窗口测试与 GUI 继续争用同一把服务锁。
    switch (instanceLock.enter(L"Local\\GCSA.PBsync.WebDAV.Instance", webDavWindowClass, !fixture,
                               [](HWND old) { return PostMessageW(old, WM_COMMAND, showWindow, 0) != FALSE; })) {
    case LaunchResult::primary: break;
    case LaunchResult::activated: return 0;
    case LaunchResult::busy: return ERROR_ALREADY_EXISTS;
    case LaunchResult::failed: return 1;
    }
    if (fixture) return runFixture();
    pb::ui::WindowGraphicsRuntime graphics;
    if (!graphics.ready()) return 1;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX common{sizeof(common), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&common);
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Window app;
    WNDCLASSW cls{};
    cls.style = CS_DBLCLKS;
    cls.lpfnWndProc = procedure;
    cls.hInstance = instance;
    cls.lpszClassName = webDavWindowClass;
    cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&cls)) return 1;
    // 在系统选定初始显示器后按其 DPI 调整客户区，首次显示时输入框和托盘操作均可见。
    HWND hwnd = CreateWindowExW(0, cls.lpszClassName, L"PBsync WebDAV 服务", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                CW_USEDEFAULT, CW_USEDEFAULT, 844, 575, nullptr, nullptr, instance, &app);
    if (!hwnd || !pb::prepareMainFrame(hwnd)) return 1;
    // 低完整性级别的再次启动也可请求显示窗口；不开放配置、剪贴板或服务控制消息。
    ChangeWindowMessageFilterEx(hwnd, activateInstance, MSGFLT_ALLOW, nullptr);
    RECT bounds{};
    MONITORINFO monitor{sizeof(MONITORINFO), {}, {}, 0};
    if (GetWindowRect(hwnd, &bounds) && GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
        const RECT& work = monitor.rcWork;
        const LONG width = std::min<LONG>(app.px(844), work.right - work.left);
        const LONG height = std::min<LONG>(app.px(575), work.bottom - work.top);
        SetWindowPos(hwnd, nullptr, std::clamp(bounds.left, work.left, work.right - width),
                     std::clamp(bounds.top, work.top, work.bottom - height), width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    pb::prepareWindow(hwnd);
    ShowWindow(hwnd, show == SW_HIDE ? SW_SHOWNORMAL : show);
    UpdateWindow(hwnd);
    app.ready = true;
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return static_cast<int>(msg.wParam);
}
