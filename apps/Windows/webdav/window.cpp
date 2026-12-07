// PBsync WebDAV 的 Win32 窗体。只有显式退出或系统结束会话才释放服务，关闭和最小化均收起到托盘。
#include "server.hpp"
#include "tray.hpp"
#include "service_view.hpp"
#include "service_controls.hpp"
#include "window_backdrop.hpp"
#include <shlobj.h>
#include <algorithm>
#include <array>
#include <charconv>

namespace pb::davhost {
namespace {
using namespace pb::ui;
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
    firstLabel = 330
};
constexpr std::array<const wchar_t*, 7> labels{L"监听地址", L"端口",       L"数据目录",  L"用户名",
                                               L"密码",     L"收藏夹地址", L"密码库地址"};
constexpr std::array<int, 7> inputs{addressBox,  portBox,      directoryBox, userBox,
                                    passwordBox, bookmarksBox, vaultBox};

class Window {
public:
    HWND hwnd{};
    Fonts fonts;
    int hot{};
    UINT explorerRestart = RegisterWindowMessageW(L"TaskbarCreated");

    void create() {
        fonts.set(GetDpiForWindow(hwnd));
        for (auto [id, text] :
             {std::pair{SC_MINIMIZE, L"最小化"}, {SC_MAXIMIZE, L"最大化"}, {SC_CLOSE, L"收起到托盘"}})
            child(hwnd, L"BUTTON", text, WS_CHILD | BS_OWNERDRAW, id, fonts.body);
        const DWORD tab = WS_CHILD | WS_TABSTOP;
        child(hwnd, L"BUTTON", L"启用 HTTPS", tab | BS_AUTOCHECKBOX, enableHttps, fonts.body);
        for (size_t i = 0; i < inputs.size(); ++i) {
            int id = inputs[i];
            child(hwnd, L"STATIC", labels[i], WS_CHILD | SS_CENTERIMAGE, firstLabel + static_cast<int>(i),
                  fonts.small);
            if (id == addressBox) {
                auto combo = child(hwnd, L"COMBOBOX", nullptr, tab | CBS_DROPDOWNLIST | WS_VSCROLL, id, fonts.body);
                if (!SetWindowSubclass(combo, addressControlProc, 1, reinterpret_cast<DWORD_PTR>(&fonts)))
                    throw Fault("无法初始化监听地址选择框。");
            } else {
                DWORD style = tab | ES_AUTOHSCROLL;
                if (id == passwordBox) style |= ES_PASSWORD;
                if (id == portBox) style |= ES_NUMBER;
                if (id == bookmarksBox || id == vaultBox) style |= ES_READONLY;
                auto field = child(hwnd, L"EDIT", nullptr, style, id, fonts.body);
                send(field, EM_LIMITTEXT, id == portBox ? 5 : 32767);
                if (id == bookmarksBox || id == vaultBox) send(field, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"—"));
            }
            if (id == directoryBox) child(hwnd, L"BUTTON", L"浏览…", tab | BS_OWNERDRAW, browseButton, fonts.body);
            if (id == passwordBox) {
                child(hwnd, L"BUTTON", L"启动服务", tab | BS_OWNERDRAW, startService, fonts.body);
                child(hwnd, L"BUTTON", L"停止服务", tab | BS_OWNERDRAW, stopService, fonts.body);
                child(hwnd, L"BUTTON", L"退出程序", tab | BS_OWNERDRAW, exitApp, fonts.body);
            }
        }
        child(hwnd, L"STATIC", L"已停止", WS_CHILD | SS_OWNERDRAW, statusLabel, fonts.bodyBold);
        child(hwnd, L"STATIC", L"", WS_CHILD | SS_NOPREFIX | SS_EDITCONTROL, noticeLabel, fonts.small);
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
    void layout() {
        if (!control(statusLabel)) return;
        RECT frame{};
        GetClientRect(hwnd, &frame);
        view_.arrange(frame, fonts, 0);
        if (!notice_.empty()) {
            RECT bounds{0, 0, view_.notice.right - view_.notice.left, 0};
            auto dc = GetDC(hwnd);
            auto old = SelectObject(dc, fonts.small);
            DrawTextW(dc, notice_.c_str(), -1, &bounds, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
            SelectObject(dc, old);
            ReleaseDC(hwnd, dc);
            view_.arrange(frame, fonts, std::max<int>(px(19), bounds.bottom));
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
                r.top += std::max<LONG>(0, (r.bottom - r.top - px(24)) / 2);
                r.bottom = r.top + px(180);
            } else {
                const int y = (r.top + r.bottom - px(21)) / 2;
                r = {r.left + px(11), y, r.right - px(10), y + px(21)};
            }
            position(inputs[i], r);
        }
        position(enableHttps, view_.https);
        position(browseButton, view_.browse);
        position(startService, view_.start);
        position(stopService, view_.stop);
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
        DrawIconEx(dc, left, heading + px(2), icon, px(38), px(38), 0, nullptr, DI_NORMAL);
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
            const bool focused = GetFocus() == control(inputs[i]);
            roundBox(dc, view_.fields[i], px(16), fieldSurface, focused ? green : fieldOutline);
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
        if (id == statusLabel) {
            RECT frame{};
            GetClientRect(hwnd, &frame);
            paintBackdropUnder(hwnd, item, frame);
            const auto face = stopping_ ? RGB(250,238,211) : running() ? tint : RGB(232,238,235);
            const auto text = stopping_ ? RGB(126,85,22) : running() ? greenDark : RGB(77,95,86);
            roundBox(dc, r, r.bottom-r.top, face, face);
            RECT icon{r.left+px(8),r.top,r.left+px(33),r.bottom};
            draw(dc, stopping_ ? L"…" : running() ? L"▶" : L"■", icon, fonts.small, text, DT_CENTER);
            r.left = icon.right;
            draw(dc, textOf(item.hwndItem), r, fonts.bodyBold, text);
            return TRUE;
        }
        const bool disabled = (item.itemState & ODS_DISABLED) != 0, pressed = (item.itemState & ODS_SELECTED) != 0;
        const bool primary = (id == startService && !server_) || (id == stopService && running());
        const bool hovered = (send(item.hwndItem, BM_GETSTATE) & BST_HOT) != 0;
        fill(dc, r, white);
        const auto face = disabled ? soft : primary ? (pressed || hovered ? greenDark : green)
                                                    : pressed || hovered ? tint : fieldSurface;
        const auto text = disabled ? secondary : primary ? white : id == exitApp ? secondary : ink;
        if (id != exitApp || pressed || hovered) roundBox(dc, r, px(18), face, primary || disabled ? face : fieldOutline);
        if (id == startService || id == stopService) {
            RECT icon{r.left+px(8),r.top,r.left+px(34),r.bottom};
            draw(dc, id == startService ? L"\uE768" : L"\uE71A", icon, fonts.icons, text, DT_CENTER);
            r.left = icon.right;
            draw(dc, textOf(item.hwndItem), r, primary ? fonts.bodyBold : fonts.body, text);
        } else draw(dc, textOf(item.hwndItem), r, fonts.body, text, DT_CENTER);
        if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
            RECT focus = item.rcItem;
            InflateRect(&focus, -px(3), -px(3));
            DrawFocusRect(dc, &focus);
        }
        return TRUE;
    }

    void command(int id) {
        if (id == enableHttps && !server_) {
            refreshAddresses();
            selectEndpoint();
        } else if (id == addressBox && !server_) {
            selectEndpoint();
        } else if (id == startService && !server_) {
            std::string number = utf8(textOf(control(portBox)));
            unsigned port{};
            auto parsed = std::from_chars(number.data(), number.data() + number.size(), port);
            if (parsed.ec != std::errc{} || parsed.ptr != number.data() + number.size())
                throw Fault("请填写有效端口。");
            // 即使刷新网卡曾失败，注册监听时仍以此刻的复选框为准，勾选 HTTPS 绝不退回明文。
            auto url = endpoint(selectedMode(), textOf(control(addressBox)), port);
            auto password = textOf(control(passwordBox));
            auto auth = authorization(textOf(control(userBox)), password);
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
        SetForegroundWindow(hwnd);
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
    void setNotice(const std::wstring& message) {
        if (notice_ == message) return;
        notice_ = message;
        SetWindowTextW(control(noticeLabel), message.c_str());
        layout();
    }
    bool running() const {
        return server_ && !stopping_;
    }
    void dpi(int value) {
        fonts.set(value);
        EnumChildWindows(
            hwnd,
            [](HWND child, LPARAM font) -> BOOL {
                send(child, WM_SETFONT, font, TRUE);
                return TRUE;
            },
            reinterpret_cast<LPARAM>(fonts.body));
        send(control(noticeLabel), WM_SETFONT, reinterpret_cast<WPARAM>(fonts.small), TRUE);
        for (size_t i = 0; i < labels.size(); ++i)
            send(control(firstLabel + static_cast<int>(i)), WM_SETFONT, reinterpret_cast<WPARAM>(fonts.small), TRUE);
    }

private:
    Tray tray_;
    std::unique_ptr<Server> server_;
    Mode mode_{Mode::local};
    ServiceView view_;
    Theme theme_;
    std::wstring notice_;
    std::array<std::wstring, 3> ports_{L"49176", L"49177", L"49178"};
    bool stopping_{}, exiting_{}, inTray_{};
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
            // 每种监听方式保留上次输入的端口。私网明文测试沿用客户端认可的固定端口。
            ports_[static_cast<size_t>(mode_)] = textOf(control(portBox));
            mode_ = mode;
            SetWindowTextW(control(portBox), ports_[static_cast<size_t>(mode_)].c_str());
        }
        setNotice(L"");
        update();
    }
    void update() {
        constexpr int editable[]{startService, browseButton, directoryBox, userBox, passwordBox, enableHttps, addressBox};
        for (int id : editable) EnableWindow(control(id), !server_);
        EnableWindow(control(portBox), !server_ && mode_ != Mode::privateHttp);
        EnableWindow(control(stopService), running());
        SetWindowTextW(control(statusLabel), stopping_ ? L"正在停止" : running() ? L"运行中" : L"已停止");
        InvalidateRect(control(statusLabel), nullptr, FALSE);
        if (!tray_.update(hwnd, !!server_, stopping_) && inTray_ && !exiting_) show();
        InvalidateRect(hwnd, nullptr, FALSE);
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
        case WM_ENDSESSION:
            if (w) DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        case WM_COMMAND:
            if (HIWORD(w) == BN_CLICKED || (LOWORD(w) == addressBox && HIWORD(w) == CBN_SELCHANGE))
                app->command(LOWORD(w));
            if (HIWORD(w) == EN_SETFOCUS || HIWORD(w) == EN_KILLFOCUS ||
                (LOWORD(w) == addressBox && (HIWORD(w) == CBN_SETFOCUS || HIWORD(w) == CBN_KILLFOCUS)))
                InvalidateRect(hwnd, nullptr, FALSE);
            if (LOWORD(w) == IDOK && IsWindowEnabled(app->control(startService))) app->command(startService);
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
            COLORREF bg = input || id == bookmarksBox || id == vaultBox ? fieldSurface : white;
            HDC dc = reinterpret_cast<HDC>(w);
            SetBkColor(dc, bg);
            SetDCBrushColor(dc, bg);
            SetTextColor(dc, id == noticeLabel ? RGB(151,62,41)
                             : id >= firstLabel && id < firstLabel + 7 ? secondary
                                                                       : ink);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        case trayMessage:
            app->trayEvent(w, l);
            return 0;
        case serverFinished:
            app->done(static_cast<ULONG>(w));
            return 0;
        }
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
    using namespace pb::davhost;
    if (std::wstring_view(args) == L"--fixture") return runFixture();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX common{sizeof(common), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&common);
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Window app;
    WNDCLASSW cls{};
    cls.style = CS_DBLCLKS;
    cls.lpfnWndProc = procedure;
    cls.hInstance = instance;
    cls.lpszClassName = L"PBsyncWebDavWindow";
    cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&cls)) return 1;
    // 在系统选定初始显示器后按其 DPI 调整客户区，首次显示时输入框和托盘操作均可见。
    HWND hwnd = CreateWindowExW(0, cls.lpszClassName, L"PBsync WebDAV 服务", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                CW_USEDEFAULT, CW_USEDEFAULT, 844, 575, nullptr, nullptr, instance, &app);
    if (!hwnd || !pb::prepareMainFrame(hwnd)) return 1;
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
