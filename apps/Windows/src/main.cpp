// Windows 原生桌面入口，负责空间解锁、连接和界面状态。
#include "browser_bridge.hpp"
#include "browser_setup.hpp"
#include "windows_hello.hpp"
#include "bookmark_web.hpp"
#include "bookmark_folder_tree.hpp"
#include "library_view.hpp"
#include "sidebar_navigation.hpp"
#include "single_instance.hpp"
#include "form_controls.hpp"
#include "window_icon.hpp"
#include "vault_landing.hpp"
#include "bookmark_roots.hpp"
#include "window_backdrop.hpp"
#include "sync_view.hpp"
#include <shlobj.h>
#include <windows.h>
#include <dwmapi.h>
#include <commctrl.h>
#include <commdlg.h>
#include <wtsapi32.h>
#include <algorithm>
#include <array>
#include <functional>
#include <ranges>
#include <map>
#include <span>
#include <thread>
#include <unordered_map>
#include <utility>
#ifdef PBSYNC_UI_CAPTURE
#include <fstream>
#endif

using namespace pb;
using namespace pb::ui;

namespace {
constexpr wchar_t clientWindowClass[] = L"PBsyncMainWindow";

// 只唤起可见的客户端；启动和安全退出阶段的隐藏窗口由实例锁等待。已有编辑或解锁弹窗继续接收输入。
bool activateClient(HWND window) {
    if (!IsWindowVisible(window)) return false;
    if (IsIconic(window)) {
        // 同一入口兼容无实例锁的旧版窗口，使用有时限的系统还原命令，避免被无响应的旧进程阻塞。
        DWORD_PTR ignored{};
        if (!SendMessageTimeoutW(window, WM_SYSCOMMAND, SC_RESTORE, 0,
                                 SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT, 300, &ignored)) return false;
    }
    HWND popup = GetLastActivePopup(window);
    SetForegroundWindow(popup && IsWindowVisible(popup) ? popup : window);
    return true;
}

constexpr DWORD children = WS_CHILD | WS_TABSTOP;
constexpr UINT finished = WM_APP + 1;
constexpr UINT folderTreeInput = WM_APP + 6;
constexpr UINT_PTR syncTimer = 1, listTimer = 2, navigationTimer = 3, folderActionsTimer = 4;
constexpr int minWidth = 980, minHeight = 590;
// 密码库详情区从页首状态下方开始，与收藏夹面板的起点一致。
constexpr int pageHeaderBottom = frameContentTop + 86;

enum Control {
    navBooks = 100, navVault, navSync, searchBox, foldersBox, itemsBox, primaryButton, lockButton,
    trashButton, folderButton, editButton, deleteButton, upButton, downButton, restoreButton,
    revealButton, openFolderButton, connectBooksButton, connectVaultButton, syncBooksButton,
    syncVaultButton, autoButton, fileButton, detailButton, edgeButton, helloButton, webButton, webCancelButton,
    chromeButton, firefoxButton, aiSettingsButton,
};
constexpr std::array<int, 3> browserButtons{edgeButton, chromeButton, firefoxButton};
constexpr std::array navigationPages{std::pair{navBooks, Page::bookmarks}, std::pair{navVault, Page::passwords},
                                     std::pair{navSync, Page::sync}};

std::optional<Page> navigationPage(int id) {
    for (auto [button, tab] : navigationPages) if (button == id) return tab;
    return {};
}

struct PageIssues {
    std::wstring title;
    std::vector<WebResourceIssue> resources;
};

HTREEITEM issueNode(HWND tree, HTREEITEM parent, const std::wstring& text, bool bold = false) {
    TVINSERTSTRUCTW node{};
    node.hParent = parent;
    node.hInsertAfter = TVI_LAST;
    node.item.mask = TVIF_TEXT | TVIF_STATE;
    node.item.pszText = const_cast<wchar_t*>(text.c_str());
    node.item.stateMask = TVIS_BOLD;
    node.item.state = bold ? TVIS_BOLD : 0;
    return reinterpret_cast<HTREEITEM>(send(tree, TVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&node)));
}

struct Field {
    std::wstring label, value;
    bool secret{};
    std::vector<std::wstring> choices;
    int index{};
    bool multiple{}, report{};
    std::vector<int> chosen;
    std::vector<PageIssues> issueGroups;
    Field(std::wstring label, std::wstring value = {}, bool secret = false)
        : label(std::move(label)), value(std::move(value)), secret(secret) {}

    bool expanded() const { return multiple || report || !issueGroups.empty(); }
    int rowHeight() const { return expanded() ? 211 : 66; }
};

// 口令验证表单保持宿主原有亮度。只有解锁表单支持恢复密钥，启用 Hello 必须验证主密码。
enum class FormKind { standard, unlock, verifyMaster, acknowledge };

// 应用内模态表单只绘制自己的标题区，输入、默认按钮和键盘导航继续交给原生控件。
struct Form {
    static constexpr int headerHeight = frameContentTop + 36, footerHeight = 64;
    static constexpr int noticeId = 710, noticeHeight = 44;
    HWND owner{}, window{};
    Theme& theme;
    std::wstring title, button;
    std::span<Field> fields;
    FormKind kind;
    std::wstring notice{};
    bool recovery{}, done{}, accepted{};
    std::vector<HWND> inputs{};
    Fonts fonts{};
    SizedIcon headingIcon{101};
    int hotCaption{};
#ifdef PBSYNC_UI_CAPTURE
    RECT firstShown{};
    bool seenShow{};
    unsigned visibleMoves{};
#endif

    ~Form() { if (window) DestroyWindow(window); }

    int rowsHeight() const {
        int total = (notice.empty() ? 0 : noticeHeight) + (modelProfile ? 32 : 0);
        for (const auto& field : fields) total += field.rowHeight();
        return total;
    }

    // 首次以宿主为中心；跨 DPI 拖动采用系统建议的起点，并在目标工作区内一次确定尺寸与位置。
    RECT boundsFor(RECT anchor, HMONITOR display, bool centerOnOwner) const {
        LONG width = fonts.px(474);
        LONG height = fonts.px(headerHeight + 15 + rowsHeight() + (kind == FormKind::unlock ? 29 : 0) + 12 + footerHeight);
        MONITORINFO monitor{sizeof(MONITORINFO), {}, {}, 0};
        const bool hasWorkArea = GetMonitorInfoW(display, &monitor);
        const auto& work = monitor.rcWork;
        if (hasWorkArea) {
            width = std::min(width, work.right - work.left);
            height = std::min(height, work.bottom - work.top);
        }
        LONG x = anchor.left, y = anchor.top;
        if (centerOnOwner) {
            x += (anchor.right - anchor.left - width) / 2;
            y += (anchor.bottom - anchor.top - height) / 2;
        }
        if (hasWorkArea) {
            x = std::clamp(x, work.left, work.right - width);
            y = std::clamp(y, work.top, work.bottom - height);
        }
        return {x, y, x + width, y + height};
    }

    // 控件始终用表单自身的 DPI 排版，跨屏拖动时保留输入值、选区和焦点。
    void layoutFields() const {
        auto position = [&](int id, HFONT font, int x, int y, int width, int height) {
            HWND handle = GetDlgItem(window, id);
            send(handle, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
            place(handle, fonts.px(x), fonts.px(y), fonts.px(width), fonts.px(height));
        };
        RECT client{};
        GetClientRect(window, &client);
        const int width = MulDiv(client.right, 96, fonts.dpi);
        const int height = MulDiv(client.bottom, 96, fonts.dpi);
        const int right = width - 24, inputWidth = right - 24;
        const int start = headerHeight + 15, footer = height - footerHeight;
        const int naturalRows = rowsHeight();
        const int available = std::clamp(footer - 12 - (kind == FormKind::unlock ? 29 : 0) - start, 0, naturalRows);
        position(SC_CLOSE, fonts.body, width - 47, 1, 46, captionHeight - 1);
        int consumed = 0;
        if (!notice.empty()) {
            consumed = noticeHeight;
            position(noticeId, fonts.body, 24, start, inputWidth, MulDiv(consumed, available, naturalRows));
        }
        for (size_t i = 0; i < fields.size(); ++i) {
            const auto& field = fields[i];
            // 工作区高度不足时按各行的自然高度压缩间距和报告框，保留底部操作区。
            const int y = start + MulDiv(consumed, available, naturalRows);
            const bool modelChoice = modelProfile && i == 2;
            consumed += field.rowHeight() + (modelChoice ? 32 : 0);
            const int row = start + MulDiv(consumed, available, naturalRows) - y;
            const int label = std::min(22, row / 2);
            const int inputTop = label + 3;
            const bool combo = modelChoice || (!field.multiple && !field.choices.empty());
            const int inputHeight = combo ? 164 : std::min(field.expanded() ? 170 : 31, row - inputTop - 2);
            position(700 + static_cast<int>(i), fonts.small, 24, y, field.multiple ? inputWidth - 141 : inputWidth, label);
            if (field.multiple) position(650, fonts.small, right - 137, y - 4, 137, 25);
            position(500 + static_cast<int>(i), fonts.input, 24, y + inputTop,
                     modelChoice ? inputWidth - 109 : inputWidth, inputHeight);
            if (modelChoice) {
                const int buttonHeight = std::min(31, row - inputTop - 2);
                position(651, fonts.body, right - 102, y + inputTop, 102, buttonHeight);
                const int statusTop = inputTop + buttonHeight + 3;
                position(652, fonts.small, 24, y + statusTop, inputWidth, std::max(0, row - statusTop));
            }
            if (!field.expanded() && !combo)
                send(inputs[i], EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELONG(fonts.px(7), fonts.px(7)));
        }
        if (kind == FormKind::unlock) position(600, fonts.body, 24, footer - 37, 220, 25);
        position(IDOK, fonts.bodyBold, right - 110, footer + 15, 110, 34);
        if (kind != FormKind::acknowledge) position(IDCANCEL, fonts.body, right - 224, footer + 15, 104, 34);
    }

    void paint() const {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(window, &ps);
        RECT client{};
        GetClientRect(window, &client);
        FillRect(dc, &ps.rcPaint, theme.canvas);
        // 外轮廓由客户区绘制，在系统关闭投影或窗口失焦时仍能辨认白色弹窗边界。
        const int edge = fonts.px(headerHeight), footer = client.bottom - fonts.px(footerHeight);
        fill(dc, {0, 0, client.right, edge}, tint);
        fill(dc, {0, footer, client.right, client.bottom}, soft);
        fill(dc, {0, edge - 1, client.right, edge}, border);
        fill(dc, {0, footer, client.right, footer + 1}, border);
        FrameRect(dc, &client, theme.outline);
        const int titleTop = fonts.px(frameContentTop), icon = fonts.px(26);
        auto lock = reinterpret_cast<HICON>(GetClassLongPtrW(window, GCLP_HICON));
        DrawIconEx(dc, fonts.px(24), titleTop, headingIcon.get(lock), icon, icon, 0, nullptr, DI_NORMAL);
        draw(dc, title, {fonts.px(61), titleTop, client.right - fonts.px(24), titleTop + icon}, fonts.brand, ink);
        EndPaint(window, &ps);
    }

    struct ModelQuery {
        std::atomic_bool cancelled{}, done{};
        std::vector<std::string> models;
        std::wstring error;
    };
    const AISettings* modelProfile{};
    std::shared_ptr<ModelQuery> query{};

    void loadModels() {
        if (!modelProfile || query) return;
        auto config = *modelProfile;
        config.endpoint = utf8(textOf(inputs.at(0)));
        config.key = utf8(textOf(inputs.at(1)));
        config.model.clear();
        validateAIKeyChange(*modelProfile, config);
        validateAISettings(config, false);
        query = std::make_shared<ModelQuery>();
        auto task = query;
        std::thread([task, config = std::move(config)] {
            try {
                task->models = listAIModels(config, task->cancelled);
            } catch (const Fault& err) {
                task->error = wide(err.what());
            } catch (...) {
                task->error = L"模型列表不可用，可手动输入名称";
            }
            task->done = true;
        }).detach();
        // 编辑期间保持地址与密钥配对，关闭窗口后后台任务不会接触任何窗口或保险库对象。
        for (int i : {0, 1}) EnableWindow(inputs[i], FALSE);
        EnableWindow(GetDlgItem(window, 651), FALSE);
        SetWindowTextW(GetDlgItem(window, 652), L"正在获取模型列表…");
        SetTimer(window, 651, 100, nullptr);
    }

    void showModels() {
        if (!query || !query->done) return;
        KillTimer(window, 651);
        for (int i : {0, 1}) EnableWindow(inputs[i], TRUE);
        EnableWindow(GetDlgItem(window, 651), TRUE);
        if (!query->error.empty())
            SetWindowTextW(GetDlgItem(window, 652), query->error.c_str());
        else {
            auto box = inputs.at(2);
            auto selected = textOf(box);
            send(box, CB_RESETCONTENT);
            for (const auto& model : query->models) {
                auto label = wide(model);
                send(box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
            }
            if (selected.empty())
                send(box, CB_SETCURSEL, 0);
            else
                SetWindowTextW(box, selected.c_str());
            auto label = L"已获取 " + std::to_wstring(query->models.size()) + L" 个模型";
            SetWindowTextW(GetDlgItem(window, 652), label.c_str());
            send(box, CB_SHOWDROPDOWN, TRUE);
        }
        query.reset();
    }

    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM w, LPARAM l) {
        auto form = reinterpret_cast<Form*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            form = static_cast<Form*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            form->window = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(form));
        }
        if (!form) return DefWindowProcW(window, message, w, l);
#ifdef PBSYNC_UI_CAPTURE
        // 仅测试程序记录首个显示通知后的几何变化，避免轮询漏掉首帧跳动；不读取表单内容。
        if (message == WM_SHOWWINDOW && w && !form->seenShow)
            form->seenShow = GetWindowRect(window, &form->firstShown);
        if (message == WM_WINDOWPOSCHANGED && form->seenShow && IsWindowVisible(window)) {
            RECT now{};
            if (GetWindowRect(window, &now) && !EqualRect(&now, &form->firstShown)) ++form->visibleMoves;
        }
        if (message == WM_APP + 19) return form->seenShow ? static_cast<LRESULT>(form->visibleMoves) : -1;
#endif
        switch (message) {
        case WM_NCCALCSIZE: return 0;
        case WM_NCPAINT: return 0;
        case WM_NCACTIVATE: return activateFrame(window, w);
        case WM_NCHITTEST: {
            POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(window, &pt);
            return captionHitTest(window, pt, form->fonts.px(headerHeight));
        }
        case WM_NCMOUSEMOVE: hoverCaptionButton(window, form->hotCaption, captionCommand(w)); break;
        case WM_NCMOUSELEAVE: hoverCaptionButton(window, form->hotCaption, 0); break;
        case WM_NCLBUTTONDOWN: case WM_NCLBUTTONDBLCLK:
            if (pressCaptionButton(window, w, l)) return 0;
            break;
        case WM_DRAWITEM:
            if (const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(l); item.CtlType == ODT_STATIC) {
                fill(item.hDC, item.rcItem, paper);
                const auto text = textOf(item.hwndItem);
                if (w == noticeId) drawTextBlock(item.hDC, text, item.rcItem, form->fonts.body, ink, DT_WORDBREAK);
                else draw(item.hDC, text, item.rcItem, form->fonts.small, ink);
                return TRUE;
            }
            if (w == SC_CLOSE) {
                paintCaptionButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l), form->hotCaption == SC_CLOSE,
                    false, form->fonts.captionSymbols, tint, ink);
                return TRUE;
            }
            break;
        case WM_NOTIFY: {
            // 只接管表单按钮的外观。回车、Esc、空格、焦点及复选状态继续由原生控件处理。
            auto item = reinterpret_cast<NMCUSTOMDRAW*>(l);
            const auto id = item->hdr.idFrom;
            if (item->hdr.code != NM_CUSTOMDRAW || item->dwDrawStage != CDDS_PREPAINT) break;
            if (id == 600) {
                paintFormCheck(*item, form->fonts, textOf(item->hdr.hwndFrom));
            } else if (id == IDOK || id == IDCANCEL || id == 650) {
                const bool primary = id == IDOK, pressed = item->uItemState & CDIS_SELECTED;
                const COLORREF face = primary ? (pressed ? greenDark : green) : pressed ? tint : white;
                fill(item->hdc, item->rc, id == 650 ? paper : soft);
                roundBox(item->hdc, item->rc, form->fonts.px(14), face, primary ? face : border);
                draw(item->hdc, textOf(item->hdr.hwndFrom), item->rc,
                    primary ? form->fonts.bodyBold : id == 650 ? form->fonts.small : form->fonts.body,
                    primary ? white : ink, DT_CENTER);
            } else break;
            if ((item->uItemState & CDIS_FOCUS) && !(send(item->hdr.hwndFrom, WM_QUERYUISTATE) & UISF_HIDEFOCUS)) {
                RECT focus = item->rc;
                InflateRect(&focus, -form->fonts.px(4), -form->fonts.px(4));
                DrawFocusRect(item->hdc, &focus);
            }
            return CDRF_SKIPDEFAULT;
        }
        case WM_PAINT: form->paint(); return 0;
        case WM_ERASEBKGND: return 1;
        }
        if (message == WM_NCDESTROY) {
            form->window = nullptr;
            SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        }
        if (message == WM_DPICHANGED && GetDlgItem(window, IDOK)) {
            auto suggested = reinterpret_cast<RECT*>(l);
            form->fonts.set(LOWORD(w));
            form->headingIcon.resize(form->fonts.px(26));
            const auto bounds = form->boundsFor(*suggested, MonitorFromRect(suggested, MONITOR_DEFAULTTONEAREST), false);
            SetWindowPos(window, nullptr, bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
                SWP_NOACTIVATE | SWP_NOZORDER);
            form->layoutFields();
            RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
            return 0;
        }
        if (message == WM_COMMAND && LOWORD(w) == 651) {
            try {
                form->loadModels();
            } catch (const std::exception& err) {
                form->query.reset();
                SetWindowTextW(GetDlgItem(window, 652), wide(err.what()).c_str());
            }
            return 0;
        }
        if (message == WM_TIMER && w == 651) {
            form->showModels();
            return 0;
        }
        if (message == WM_COMMAND && LOWORD(w) == 650) {
            for (size_t i = 0; i < form->fields.size(); ++i) if (form->fields[i].multiple) {
                HWND list = form->inputs[i];
                send(list, LB_SETSEL, send(list, LB_GETSELCOUNT) != send(list, LB_GETCOUNT), -1);
            }
            return 0;
        }
        if (message == WM_COMMAND && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL)) {
            bool ok = LOWORD(w) == IDOK;
            for (size_t i = 0; i < form->fields.size(); ++i) {
                auto& field = form->fields[i];
                if (ok) {
                    if (field.multiple) {
                        field.chosen.clear();
                        int count = static_cast<int>(send(form->inputs[i], LB_GETSELCOUNT));
                        if (count > 0) {
                            field.chosen.resize(count);
                            send(form->inputs[i], LB_GETSELITEMS, count, reinterpret_cast<LPARAM>(field.chosen.data()));
                        }
                    } else if (field.choices.empty() && !field.report && field.issueGroups.empty()) field.value = textOf(form->inputs[i]);
                    else if (!field.choices.empty()) field.index = static_cast<int>(send(form->inputs[i], CB_GETCURSEL));
                }
                if (field.secret) SetWindowTextW(form->inputs[i], L"");
            }
            form->recovery = form->kind == FormKind::unlock && send(GetDlgItem(window, 600), BM_GETCHECK) == BST_CHECKED;
            form->accepted = ok;
            form->done = true;
            return 0;
        }
        if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(w) == SC_CLOSE && HIWORD(w) == BN_CLICKED)) {
            send(window, WM_COMMAND, IDCANCEL);
            return 0;
        }
        if (message == WM_CTLCOLORSTATIC) {
            SetBkMode(reinterpret_cast<HDC>(w), TRANSPARENT);
            SetTextColor(reinterpret_cast<HDC>(w), ink);
            return reinterpret_cast<LRESULT>(form->theme.canvas);
        }
        return DefWindowProcW(window, message, w, l);
    }

    bool show() {
        WNDCLASSW cls{};
        cls.lpfnWndProc = proc;
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpszClassName = L"PBsyncForm";
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.hIcon = LoadIconW(cls.hInstance, MAKEINTRESOURCEW(101));
        RegisterClassW(&cls);
        fonts.set(static_cast<int>(GetDpiForWindow(owner)));
        headingIcon.resize(fonts.px(26));
        RECT parent{};
        GetWindowRect(owner, &parent);
        const auto bounds = boundsFor(parent, MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), true);
        // 不带 WS_VISIBLE 或系统标题栏创建，控件与保护属性就绪后才显示最终画面。
        window = CreateWindowExW(WS_EX_CONTROLPARENT, cls.lpszClassName, title.c_str(),
            WS_POPUP | WS_SYSMENU | WS_CLIPCHILDREN, bounds.left, bounds.top,
            bounds.right - bounds.left, bounds.bottom - bounds.top, owner, nullptr, cls.hInstance, this);
        if (!window) throw Fault("无法打开编辑窗口。");
        prepareWindow(window);
        // 确认说明是只读的原生静态文本，可由辅助功能读取，不参与字段编辑与提交。
        if (!notice.empty()) child(window, L"STATIC", notice.c_str(), WS_CHILD | SS_OWNERDRAW, noticeId, fonts.body);
        for (size_t i = 0; i < fields.size(); ++i) {
            auto& field = fields[i];
            child(window, L"STATIC", field.label.c_str(), WS_CHILD | SS_OWNERDRAW, 700 + static_cast<int>(i), fonts.small);
            HWND input;
            if (field.multiple) {
                input = child(window, L"LISTBOX", nullptr, children | LBS_MULTIPLESEL | LBS_NOINTEGRALHEIGHT | WS_VSCROLL,
                    500 + static_cast<int>(i), fonts.input, WS_EX_CLIENTEDGE);
                for (const auto& choice : field.choices) send(input, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(choice.c_str()));
                for (int row : field.chosen) send(input, LB_SETSEL, TRUE, row);
                child(window, L"BUTTON", L"全选 / 取消全选", children, 650, fonts.small);
            } else if (!field.issueGroups.empty()) {
                input = child(window, WC_TREEVIEWW, nullptr, children | TVS_HASBUTTONS | TVS_LINESATROOT |
                    TVS_HASLINES | TVS_SINGLEEXPAND | TVS_SHOWSELALWAYS, 500 + static_cast<int>(i), fonts.input, WS_EX_CLIENTEDGE);
                for (const auto& group : field.issueGroups) {
                    auto root = issueNode(input, TVI_ROOT, group.title + L"（" + std::to_wstring(group.resources.size()) + L" 项）");
                    for (const auto& issue : group.resources) {
                        issueNode(input, root, issue.name, true);
                        issueNode(input, root, issue.url);
                        issueNode(input, root, issue.reason);
                    }
                }
            } else if (field.report) {
                input = child(window, L"EDIT", field.value.c_str(), children | ES_MULTILINE | ES_READONLY | WS_VSCROLL,
                    500 + static_cast<int>(i), fonts.input, WS_EX_CLIENTEDGE);
            } else if (modelProfile && i == 2) {
                input = child(window, L"COMBOBOX", nullptr,
                              children | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 502, fonts.input);
                send(input, CB_LIMITTEXT, 512);
                SetWindowTextW(input, field.value.c_str());
                child(window, L"BUTTON", L"获取模型", children, 651, fonts.body);
                child(window, L"STATIC", L"", WS_CHILD | SS_LEFT, 652, fonts.small);
            } else if (field.choices.empty()) {
                input = child(window, L"EDIT", field.value.c_str(),
                    children | ES_AUTOHSCROLL | (field.secret ? ES_PASSWORD : 0), 500 + static_cast<int>(i), fonts.input, WS_EX_CLIENTEDGE);
                send(input, EM_LIMITTEXT, field.secret ? 4096 : 32768);
            } else {
                input = child(window, L"COMBOBOX", nullptr, children | CBS_DROPDOWNLIST | WS_VSCROLL,
                    500 + static_cast<int>(i), fonts.input);
                for (const auto& choice : field.choices) send(input, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(choice.c_str()));
                send(input, CB_SETCURSEL, field.index);
            }
            inputs.push_back(input);
        }
        if (kind == FormKind::unlock) child(window, L"BUTTON", L"使用恢复密钥", children | BS_AUTOCHECKBOX, 600, fonts.body);
        child(window, L"BUTTON", button.c_str(), children | BS_DEFPUSHBUTTON, IDOK, fonts.bodyBold);
        if (kind != FormKind::acknowledge) child(window, L"BUTTON", L"取消", children | BS_PUSHBUTTON, IDCANCEL, fonts.body);
        child(window, L"BUTTON", L"关闭", WS_CHILD | BS_OWNERDRAW, SC_CLOSE, fonts.body);
        layoutFields();
        SetWindowDisplayAffinity(window, 0x11);
        auto previousFocus = GetFocus();
        EnableWindow(owner, FALSE);
        {
            // 禁用宿主即可阻止后台输入。验证口令时不叠加整窗遮罩，收藏和密码列表都保留原有亮度。
            std::optional<ModalBackdrop> backdrop;
            if (kind == FormKind::standard || kind == FormKind::acknowledge) backdrop.emplace(owner);
            ShowWindow(window, SW_SHOW);
            SetFocus(kind == FormKind::acknowledge || inputs.empty() ? GetDlgItem(window, IDOK) : inputs.front());
            RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
            MSG message{};
            while (!done) {
                auto result = GetMessageW(&message, nullptr, 0, 0);
                if (result <= 0) { if (result == 0) PostQuitMessage(static_cast<int>(message.wParam)); break; }
                if (!IsDialogMessageW(window, &message)) {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
            }
        }
        if (query) query->cancelled = true;
        // 先恢复宿主再销毁模态窗口，避免系统在两者之间短暂激活另一个应用。
        EnableWindow(owner, TRUE);
        DestroyWindow(window);
        if (GetActiveWindow() == owner && IsChild(owner, previousFocus) && IsWindowEnabled(previousFocus))
            SetFocus(previousFocus);
        return accepted;
    }
};

struct Space {
    std::shared_ptr<Vault> vault;
    std::shared_ptr<Storage> remote;
    std::wstring status;
    std::string folder, selected;
    // 折叠状态仅属于本次解锁会话，锁定时随空间释放，不写入书签或同步数据。
    BookmarkFolderTree directories;
    bool trash{};
    bool syncFailed{};
};

// 原生列表继续处理行选择、上下键和滚动。只有分支箭头和左右键交由主窗处理。
LRESULT CALLBACK folderListProc(HWND list, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    const bool pointer = message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK;
    const bool arrow = message == WM_KEYDOWN && (w == VK_LEFT || w == VK_RIGHT);
    if ((pointer || arrow) && send(GetParent(list), folderTreeInput, message, pointer ? l : static_cast<LPARAM>(w)))
        return 0;
    return DefSubclassProc(list, message, w, l);
}

class App {
public:
    HWND window{};
    Fonts fonts;
    Theme theme;
    SizedIcon brandIcon{101}, selectedLock{102}, selectedSync{103};
    int hotCaption{};

    // 图标资源按当前 DPI 选层。新图层加载成功后再释放旧句柄，跨屏时保留可见的导航标识。
    void setDisplayDpi(int dpi) {
        fonts.set(dpi);
        brandIcon.resize(px(38));
        selectedLock.resize(px(20));
        selectedSync.resize(px(20));
    }

    void initialize() {
        setDisplayDpi(static_cast<int>(GetDpiForWindow(window)));
        const wchar_t* data = _wgetenv(L"LOCALAPPDATA");
        if (!data || !*data) throw Fault("无法定位本机应用数据目录。");
        root = Path(data) / L"PBsync";
        try {
            browser = std::make_unique<BrowserBridge>(window, root);
            browserSetup = std::make_unique<BrowserSetup>(root);
        }
        catch (const Fault&) { browser = nullptr; }
        for (auto [id, title] : std::initializer_list<std::pair<int, LPCWSTR>>{
            {navBooks, L"收藏夹"}, {navVault, L"密码库"}, {navSync, L"同步与连接"},
            {SC_MINIMIZE, L"最小化"}, {SC_MAXIMIZE, L"最大化"}, {SC_CLOSE, L"关闭"},
            {primaryButton, L"新增收藏"}, {lockButton, L"锁定"}, {trashButton, L"回收站"},
            {folderButton, L"新建目录"}, {editButton, L"编辑"}, {deleteButton, L"移到回收站"},
            {upButton, L"上移"}, {downButton, L"下移"}, {restoreButton, L"恢复条目"},
            {revealButton, L"显示密码"}, {openFolderButton, L"打开目录"}, {connectBooksButton, L"连接 WebDAV"},
            {connectVaultButton, L"连接 WebDAV"}, {syncBooksButton, L"立即同步"}, {syncVaultButton, L"立即同步"},
            {aiSettingsButton, L"AI 模型与 API"}, {fileButton, L"打开加密备份"}, {detailButton, L"查看"},
            {webButton, L"网页工具…"}, {webCancelButton, L"取消网页任务"}, {edgeButton, L"连接 Edge"},
            {chromeButton, L"连接 Chrome"}, {firefoxButton, L"连接 Firefox"}, {helloButton, L"启用 Windows Hello"}
        }) controls.emplace(id, child(window, L"BUTTON", title, children | BS_OWNERDRAW, id, fonts.body));
        controls.emplace(autoButton, child(window, L"BUTTON", L"定时同步", children | BS_AUTOCHECKBOX, autoButton, fonts.body));

        controls.emplace(searchBox, child(window, L"EDIT", nullptr, children | ES_AUTOHSCROLL, searchBox, fonts.input));
        send(control(searchBox), EM_LIMITTEXT, 500);
        for (int id : {foldersBox, itemsBox}) {
            auto list = child(window, L"LISTBOX", nullptr,
                children | WS_VSCROLL | LBS_NOTIFY | LBS_HASSTRINGS | LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT,
                id, fonts.body);
            if (id == itemsBox && !SetWindowSubclass(list, itemPointerProc, 1, reinterpret_cast<DWORD_PTR>(this)))
                throw Fault("无法初始化条目列表的鼠标交互。");
            if (id == foldersBox && !SetWindowSubclass(list, folderListProc, 1, 0))
                throw Fault("无法初始化收藏目录的展开操作。");
            controls.emplace(id, list);
        }
        SetTimer(window, syncTimer, 20000, nullptr);
        WTSRegisterSessionNotification(window, NOTIFY_FOR_THIS_SESSION);
        refresh();
    }

    int px(int value) const { return fonts.px(value); }
    int side() const { return px(208); }
    int header(int offset = 0) const { return px(pageHeaderBottom + offset); }
    int middle() const { return px(page == Page::bookmarks ? 192 : 310); }
    int dataIndex() const { return page == Page::passwords ? 1 : 0; }
    bool usesBackdrop() const { return page == Page::sync || !spaces[dataIndex()].vault || locking; }
    HWND control(int id) const { return controls.at(id); }
    VaultLanding landing;
    SyncView syncView;
    LibraryView library;

    void layout(bool redrawChildren = false) {
        if (controls.empty()) return;
#ifdef PBSYNC_UI_CAPTURE
        ++layoutCount;
#endif
        RECT previousFrame = frame;
        GetClientRect(window, &frame);
        const bool backdrop = usesBackdrop();
        const bool backgroundChanged = !EqualRect(&frame, &previousFrame) || backdrop != previousBackdrop;
        previousBackdrop = backdrop;
        const int edge = frame.right - px(26);
        const int left = side() + px(25);
        const int center = side() + middle();
        const auto& space = spaces[dataIndex()];
        const bool folderSelected = page == Page::bookmarks && !space.trash &&
                                    !space.selected.empty() && selectedKind() == "folder";
        if (folderActionsDue && (!folderSelected || !space.vault || locking)) cancelFolderActionsDelay();
        // 两次点击之间保留原工具栏及列表高度，已显示的编辑等操作始终作用于当前选中项。
        const bool showActions = !space.selected.empty() && (!folderActionsDue || IsWindowVisible(control(editButton)));
        std::set<int> visible;
        auto pos = [&](int id, int x, int y, int width, int height) {
            visible.insert(id);
            HWND handle = control(id);
            if (place(handle, x, y, width, height)) InvalidateRect(handle, nullptr, FALSE);
        };
        auto placeAction = [&](int id, RECT r) { pos(id, r.left, r.top, r.right - r.left, r.bottom - r.top); };

        const bool maximized = IsZoomed(window) != FALSE;
        const int width = px(46), buttonHeight = px(captionHeight);
        pos(SC_MINIMIZE, frame.right - 3 * width, 0, width, buttonHeight);
        pos(SC_MAXIMIZE, frame.right - 2 * width, 0, width, buttonHeight);
        pos(SC_CLOSE, frame.right - width, 0, width, buttonHeight);
        const auto maximizeLabel = maximized ? L"还原" : L"最大化";
        if (textOf(control(SC_MAXIMIZE)) != maximizeLabel) SetWindowTextW(control(SC_MAXIMIZE), maximizeLabel);
        // 每行也负责绘制其下方留白，选中背景穿过行间时仍连续。文字、图标和焦点标记保持在原按钮内。
        for (auto [id, tab] : navigationPages) {
            const int top = px(SidebarSelection::rowTop(tab));
            pos(id, px(13), top, side() - px(26), px(SidebarSelection::rowBottom(tab)) - top);
        }

        if (page == Page::sync) {
            const bool wrapModel = edge - left < px(460);
            syncView.arrange({left, px(frameContentTop + (wrapModel ? 42 : 0)), edge, frame.bottom - px(12)}, fonts);
            const int modelX = wrapModel ? left : syncView.toggle.left - px(153);
            pos(aiSettingsButton, modelX, px(frameContentTop + (wrapModel ? 45 : 3)), px(143), px(34));
            placeAction(autoButton, syncView.toggle);
            placeAction(connectBooksButton, syncView.cards[0].connect);
            placeAction(syncBooksButton, syncView.cards[0].sync);
            placeAction(connectVaultButton, syncView.cards[1].connect);
            placeAction(syncVaultButton, syncView.cards[1].sync);
            for (size_t i = 0; i < browserButtons.size(); ++i) placeAction(browserButtons[i], syncView.pair[i]);
        } else if (!space.vault || locking) {
            const bool local = exists(dataIndex());
            const int alternate = locking ? 0 : !local ? fileButton : sessionKeys[dataIndex()] ? helloButton : 0;
            landing.arrange({side(), px(frameContentTop + 48), frame.right, frame.bottom}, fonts.dpi, local,
                            alternate == helloButton ? 176 : alternate ? 144 : 0);
            placeAction(primaryButton, landing.primary);
            if (alternate) placeAction(alternate, landing.alternative);
        } else {
            library.arrange(frame, side(), center, fonts, showActions, space.trash);
            placeAction(searchBox, library.edit);
            placeAction(primaryButton, library.add);
            placeAction(lockButton, library.lock);
            if (exists(dataIndex())) pos(helloButton, px(16), frame.bottom - px(90), side() - px(32), px(34));

            if (page == Page::bookmarks) {
                placeAction(trashButton, library.trash);
                if (!space.trash) placeAction(webRunning ? webCancelButton : webButton, library.tools);
                placeAction(foldersBox, library.directory);
                if (!space.trash) placeAction(folderButton, library.newFolder);
                if (!rows.empty() || itemList.active()) placeAction(itemsBox, library.items);
            } else {
                pos(trashButton, center - px(105), header() + px(6), px(91), px(30));
                if (!rows.empty() || itemList.active())
                    pos(itemsBox, side() + px(13), header() + px(43), middle() - px(25), frame.bottom - header() - px(50));
            }

            if (showActions) {
                if (space.trash) {
                    pos(restoreButton, center + px(23), frame.bottom - px(66), px(111), px(34));
                } else if (page == Page::bookmarks) {
                    int x = center + px(16);
                    auto action = [&](int id, int width) {
                        pos(id, x, frame.bottom - px(66), px(width), px(34));
                        x += px(width + 4);
                    };
                    if (folderSelected && !folderActionsDue) action(openFolderButton, 88);
                    action(editButton, 62);
                    action(upButton, 58);
                    action(downButton, 58);
                    pos(deleteButton, library.panel.right - px(124), frame.bottom - px(66), px(108), px(34));
                } else {
                    pos(selectedEditable() ? editButton : detailButton, edge - px(157), header() + px(38), px(58), px(32));
                    pos(deleteButton, edge - px(93), header() + px(38), px(93), px(32));
                    if (selectedKind() == "login") pos(revealButton, edge - px(92), header() + px(194), px(92), px(31));
                }
            }
        }
        for (auto [id, handle] : controls) {
            if (!visible.contains(id) && (GetWindowLongPtrW(handle, GWL_STYLE) & WS_VISIBLE)) ShowWindow(handle, SW_HIDE);
            bool enabled = (!busy || (silentSync && !nextAction && !locking) || id == lockButton || id == webCancelButton || isCaptionButton(id));
            if (id == syncBooksButton) enabled = enabled && spaces[0].remote != nullptr;
            if (id == syncVaultButton) enabled = enabled && spaces[1].remote != nullptr;
            if (std::ranges::find(browserButtons, id) != browserButtons.end())
                enabled = enabled && browserSetup && spaces[0].vault && !locking;
            if (id == aiSettingsButton) enabled = enabled && spaces[0].vault && !locking;
            EnableWindow(handle, enabled);
        }
        InvalidateRect(window, nullptr, FALSE);
        // 入口页之间保留相同按钮。系统从最小化还原时可能沿用相同尺寸，此时也要补画所有可见子窗口。
        if (redrawChildren || backgroundChanged) {
            for (int id : visible) InvalidateRect(control(id), nullptr, FALSE);
        }
    }

    void refresh(bool animate = false) {
        const auto& space = spaces[dataIndex()];
        const bool opened = space.vault && !locking;
        updateLists(animate);
        auto label = [&](int id, LPCWSTR text) {
            const HWND handle = control(id);
            if (textOf(handle) != text) SetWindowTextW(handle, text);
        };
        label(primaryButton, !opened ? (locking ? L"正在锁定…" : (exists(dataIndex()) ? L"解锁保险库" :
            L"连接 WebDAV")) : page == Page::bookmarks ? L"＋ 新增收藏" : L"＋ 新增密码");
        label(trashButton, space.trash ? L"返回条目" : L"回收站");
        label(revealButton, reveal ? L"隐藏密码" : L"显示密码");
        const auto check = automatic ? BST_CHECKED : BST_UNCHECKED;
        if (send(control(autoButton), BM_GETCHECK) != check) send(control(autoButton), BM_SETCHECK, check);
        label(connectBooksButton, spaces[0].remote ? L"更改连接" : L"连接 WebDAV");
        label(connectVaultButton, spaces[1].remote ? L"更改连接" : L"连接 WebDAV");
        label(helloButton, !opened ? L"用 Windows Hello 解锁" :
            sessionKeys[dataIndex()] ? L"关闭 Windows Hello" : L"启用 Windows Hello");
        layout();
    }

    void paint() {
#ifdef PBSYNC_UI_CAPTURE
        ++paintCount;
#endif
        PAINTSTRUCT ps{};
        auto dc = BeginPaint(window, &ps);
        auto compatible = CreateCompatibleDC(dc);
        auto bitmap = CreateCompatibleBitmap(dc, frame.right, frame.bottom);
        if (bitmap && compatible) {
            auto old = SelectObject(compatible, bitmap);
            background(compatible);
            BitBlt(dc, 0, 0, frame.right, frame.bottom, compatible, 0, 0, SRCCOPY);
            SelectObject(compatible, old);
        } else background(dc);
        if (bitmap) DeleteObject(bitmap);
        if (compatible) DeleteDC(compatible);
        EndPaint(window, &ps);
    }

    void background(HDC dc) {
        drawPage(dc);
        // 普通窗使用一条物理像素轮廓，切换焦点时无需改变窗体样式或重算客户区。
        if (!IsZoomed(window)) FrameRect(dc, &frame, theme.outline);
    }

    void drawPage(HDC dc) {
        if (usesBackdrop()) {
            paintWindowBackdrop(dc, frame);
        } else {
            fill(dc, frame, page == Page::bookmarks ? libraryGround : paper);
            fill(dc, {0, 0, side(), frame.bottom}, libraryRail);
        }
        auto logical = [&](int x, int y, int w, int h) -> RECT { return {px(x), px(y), px(x+w), px(y+h)}; };
        DrawIconEx(dc, px(19), px(19), brandIcon.get(), px(38), px(38), 0, nullptr, DI_NORMAL);
        draw(dc, L"Gsync", logical(65, 17, 120, 42), fonts.brand, ink);

        const auto& space = spaces[dataIndex()];
        const std::wstring title = page == Page::bookmarks ? L"收藏夹" : page == Page::passwords ? L"密码库" : L"同步与连接";
        int left = side() + px(26), right = frame.right - px(26);
        draw(dc, title, {left, px(frameContentTop), right, px(frameContentTop + 40)}, fonts.title, ink);
        if (page != Page::sync && space.vault && !locking) {
            RECT dot{px(26), frame.bottom - px(37), px(33), frame.bottom - px(30)};
            roundBox(dc, dot, px(7), green, green);
            draw(dc, space.remote ? L"WebDAV 已连接" : L"本机保险库已解锁",
                {px(42), frame.bottom - px(48), side() - px(8), frame.bottom - px(20)}, fonts.caption, secondary);
        }

        if (page == Page::sync) {
            for (int index = 0; index < 2; ++index) {
                const auto& item = spaces[index];
                auto status = item.status.empty() ? (item.remote ? L"WebDAV 已连接" : L"等待连接") : item.status;
                SyncView::drawSpace(dc, syncView.cards[index], fonts, index == 0, status, bool(item.remote), item.syncFailed);
            }
            std::array<std::wstring, 3> status;
            for (size_t i = 0; i < status.size(); ++i)
                status[i] = !browserSetup ? L"本机连接不可用" : !spaces[0].vault ? L"请先解锁收藏夹" : browserSetup->status(i);
            syncView.drawBrowser(dc, fonts, status);
            return;
        }

        if (!space.vault || locking) {
            landing.drawEmblem(dc, brandIcon.get());
            draw(dc, locking ? L"正在锁定保险库" : landing.local ? L"保险库已锁定" : L"打开保险库",
                landing.heading, fonts.title, ink, DT_CENTER);
            const auto status = space.status.empty() ? (landing.local ? L"使用主密码或恢复密钥解锁。" :
                L"连接现有 WebDAV 空间，或从加密备份恢复。") : space.status;
            drawTextBlock(dc, status, landing.description, fonts.body, secondary, DT_CENTER | DT_WORDBREAK);
            return;
        }

        auto status = space.status.empty() ? (space.remote ? L"WebDAV 已连接" : L"已解锁 · 本机副本") : space.status;
        draw(dc, status, library.status, fonts.small, space.syncFailed ? RGB(154, 63, 44) : secondary);
        roundBox(dc, library.search, px(16), white, border);
        draw(dc, L"\uE721", {library.search.left + px(7), library.search.top, library.edit.left, library.search.bottom},
             fonts.icons, secondary, DT_CENTER);

        int split = side() + middle();
        if (page == Page::bookmarks) {
            roundBox(dc, library.panel, px(28), white, white);
            draw(dc, L"收藏目录", {left, library.panel.top, library.directory.right, library.directory.top}, fonts.small, secondary);
            const auto* folder = folderList.at(send(control(foldersBox), LB_GETCURSEL));
            const auto heading = searching ? L"搜索结果" : space.trash ? L"回收站" : folder ? folder->title.c_str() : L"收藏夹栏";
            draw(dc, heading, library.heading, fonts.section, ink);
            draw(dc, std::to_wstring(rows.size()) + L" 项", library.count, fonts.caption, secondary);
            if (rows.empty() && !itemList.active()) {
                const auto empty = searching ? L"没有匹配的收藏" : space.trash ? L"回收站为空" : L"此目录还没有收藏";
                draw(dc, empty, library.items, fonts.body, secondary, DT_CENTER);
            }
        } else {
            fill(dc, {side(), header(), frame.right, header()+1}, border);
            fill(dc, {split, header(), split+1, frame.bottom}, border);
            draw(dc, space.trash ? L"回收站" : L"登录条目", {left, header(), split - px(110), header() + px(43)}, fonts.small, secondary);
            if (rows.empty()) draw(dc, space.trash ? L"回收站为空" : L"没有匹配的条目", {left, header()+px(49), split, header()+px(89)}, fonts.body, secondary);
            if (!selected) {
                draw(dc, L"选择条目查看详情", {split + px(25), header() + px(31), right, header() + px(75)}, fonts.body, secondary);
                return;
            }
            const int head = header() + px(22), x = split + px(22);
            roundBox(dc, {x, head, x + px(44), head + px(44)}, px(13), tint, tint);
            draw(dc, L"\uE72E", {x, head, x + px(44), head + px(44)}, fonts.icons, green, DT_CENTER);
            draw(dc, wide(selected->title), {x + px(57), head, right - px(170), head + px(44)}, fonts.brand, ink);
            std::array<std::pair<LPCWSTR, std::wstring>, 3> fields{{
                {L"网站", wide(selected->url)}, {L"用户名", wide(selected->username)},
                {L"密码", selected->kind == "login" ? (reveal ? wide(selected->password) : L"● ● ● ● ● ● ● ●") : L"—"}
            }};
            for (size_t index = 0; index < fields.size(); ++index) {
                int y = header() + px(82 + static_cast<int>(index)*53);
                fill(dc, {x, y, right, y+1}, border);
                draw(dc, fields[index].first, {x, y, x + px(79), y + px(53)}, fonts.bodyBold, ink);
                draw(dc, fields[index].second.empty() ? L"—" : fields[index].second,
                    {x + px(88), y, right - (index == 2 ? px(102) : 0), y + px(53)}, fonts.body, secondary);
            }
            if (!selected->notes.empty()) draw(dc, wide(selected->notes),
                {x, header() + px(252), right, header() + px(300)}, fonts.body, secondary);
        }
    }

    enum class SelectionIcon { collection, folder, bookmark, lock, sync };

    // 侧栏和列表共用图形；调用方传入当前页面或列表选中态，焦点移动不会单独触发填色。
    void drawSelectionIcon(HDC dc, RECT slot, SelectionIcon symbol, bool active, COLORREF color) const {
        LPCWSTR glyph{};
        HICON filled{};
        switch (symbol) {
        case SelectionIcon::collection: drawCollectionIcon(dc, slot, fonts.dpi, active, color); return;
        case SelectionIcon::bookmark: case SelectionIcon::folder:
            drawLibraryIcon(dc, slot, fonts.dpi, symbol == SelectionIcon::folder, active, color); return;
        case SelectionIcon::lock: glyph = L"\uE72E"; filled = selectedLock.get(); break;
        case SelectionIcon::sync: glyph = L"\uE895"; filled = selectedSync.get(); break;
        }
        if (active && filled) {
            const int size = px(20);
            DrawIconEx(dc, (slot.left + slot.right - size) / 2, (slot.top + slot.bottom - size) / 2,
                filled, size, size, 0, nullptr, DI_NORMAL);
        } else draw(dc, glyph, slot, fonts.icons, color, DT_CENTER);
    }

    // 同一帧的三个原生按钮读取同一个背景位置，每个只画落在自身客户区的部分。
    void drawNavigation(const DRAWITEMSTRUCT& item, Page tab, bool backdrop) const {
        const HDC dc = item.hDC;
        RECT face = item.rcItem;
        face.bottom = face.top + px(SidebarSelection::faceHeight);
        if (!backdrop) fill(dc, item.rcItem, libraryRail);
        RECT highlight = face;
        OffsetRect(&highlight, 0, selection.pixelTop(fonts.dpi) - px(SidebarSelection::rowTop(tab)));
        if (highlight.top < item.rcItem.bottom && highlight.bottom > item.rcItem.top) {
            const auto tone = backdrop ? RGB(210, 231, 218) : librarySelection;
            roundBox(dc, highlight, px(15), tone, tone);
        }
        const bool active = page == tab, disabled = (item.itemState & ODS_DISABLED) != 0;
        const auto symbol = tab == Page::bookmarks ? SelectionIcon::bookmark :
                            tab == Page::passwords ? SelectionIcon::lock : SelectionIcon::sync;
        drawSelectionIcon(dc, {face.left + px(13), face.top, face.left + px(38), face.bottom}, symbol,
                          active, active && !disabled ? green : secondary);
        face.left += px(45);
        const bool emphasized = active || (item.itemState & ODS_SELECTED);
        const auto textColor = disabled ? secondary : emphasized ? greenDark : ink;
        draw(dc, textOf(item.hwndItem), face, active ? fonts.bodyBold : fonts.body, textColor);
    }

    // 列表控件空白处由系统填充，行绘制和 WM_CTLCOLORLISTBOX 必须返回同一底色。
    COLORREF listSurface(int id) const {
        return page == Page::bookmarks ? (id == foldersBox ? libraryGround : white) : paper;
    }

    // 已解锁页面的次要操作融入所在面板。原生按钮保留完整名称、点击区域和 Tab 顺序。
    void drawLibraryAction(const DRAWITEMSTRUCT& item) const {
        const int id = item.CtlID;
        const bool bookmarks = page == Page::bookmarks, main = id == primaryButton;
        const bool disabled = item.itemState & ODS_DISABLED, pressed = item.itemState & ODS_SELECTED;
        const bool onPanel = bookmarks && id != primaryButton && id != lockButton && id != folderButton;
        const auto surface = id == helloButton ? libraryRail : onPanel ? white : bookmarks ? libraryGround : paper;
        const auto dc = item.hDC;
        const auto r = item.rcItem;
        fill(dc, r, surface);
        const auto tone = disabled ? secondary : main ? white : id == deleteButton ? RGB(153, 65, 48) : ink;
        const bool subtle = id == lockButton || id == folderButton;
        const auto face = disabled ? soft : main ? (pressed ? greenDark : green) : pressed ? tint : subtle ? white : surface;
        if (face != surface) roundBox(dc, r, px(16), face, face);
        if (id == helloButton) {
            // 原生按钮仍提供完整动作名称；分开排版产品名与动作，窄侧栏也能完整显示。
            RECT badge{r.right - px(47), r.top + px(5), r.right - px(5), r.bottom - px(5)};
            roundBox(dc, badge, px(12), white, white);
            draw(dc, L"Windows Hello", {r.left + px(9), r.top, badge.left - px(3), r.bottom}, fonts.small, tone);
            draw(dc, sessionKeys[dataIndex()] ? L"关闭" : L"启用", badge, fonts.caption, disabled ? secondary : greenDark, DT_CENTER);
            return;
        }
        std::wstring_view glyph;
        switch (id) {
        case folderButton: glyph = L"\uE710"; break;
        case lockButton: glyph = L"\uE72E"; break;
        case trashButton: glyph = spaces[dataIndex()].trash ? L"\uE72B" : L"\uE74D"; break;
        case webButton: glyph = L"\uE774"; break;
        }
        const auto label = textOf(item.hwndItem);
        const auto font = main ? fonts.bodyBold : fonts.small;
        RECT text = r;
        if (!glyph.empty()) {
            const auto width = measureText(dc, label, 0, font).cx;
            int start = std::max<int>(r.left + px(6), (r.left + r.right - width - px(24)) / 2);
            draw(dc, glyph, {start, r.top, start + px(18), r.bottom}, fonts.icons, main ? tone : secondary, DT_CENTER);
            text.left = start + px(24);
        }
        draw(dc, label, text, font, tone, glyph.empty() ? DT_CENTER : DT_LEFT);
    }

    LRESULT ownerDraw(DRAWITEMSTRUCT item) {
        ControlPaintBuffer buffer(item.hDC, item.rcItem);
        item.hDC = buffer.dc();
        const auto id = static_cast<int>(item.CtlID);
        RECT r = item.rcItem;
        auto dc = item.hDC;
        COLORREF focusTone = green;
        const auto nav = navigationPage(id);
        const bool onBackdrop = usesBackdrop() && (page != Page::sync || nav || id == autoButton || isCaptionButton(id));
        if (onBackdrop) paintBackdropUnder(window, item, frame);
        if (isCaptionButton(id)) {
            const bool maximized = IsZoomed(window) != FALSE;
            paintCaptionButton(item, hotCaption == id, maximized, fonts.captionSymbols,
                onBackdrop ? CLR_INVALID : page == Page::bookmarks ? libraryGround : paper, ink, theme.outline);
        } else if (nav) {
            drawNavigation(item, *nav, onBackdrop);
        } else if (id == autoButton) {
            drawToggle(dc, r, fonts, L"定时同步", automatic, !IsWindowEnabled(item.hwndItem));
        } else if (id == foldersBox || id == itemsBox) {
            const auto& list = id == foldersBox ? folderList : itemList;
            const auto* row = list.at(item.itemID);
            fill(dc, r, listSurface(id));
            if (!row) return TRUE;
            const int width = r.right - r.left;
            OffsetRect(&r, list.offset(*row, width), 0);
            const bool active = (item.itemState & ODS_SELECTED) != 0;
            auto card = r;
            InflateRect(&card, -px(2), -px(3));
            if (active) roundBox(dc, card, px(14), librarySelection, librarySelection);
            if (id == foldersBox) {
                const auto disclosure = folderDisclosureRect(r, row->indent, fonts);
                drawFolderDisclosure(dc, disclosure, fonts.dpi, row->branch, active ? green : secondary);
                const auto x = disclosure.right;
                drawSelectionIcon(dc, {x, r.top, x + px(21), r.bottom},
                    row->id == bookmarkToolbar ? SelectionIcon::collection : SelectionIcon::folder, active, active ? green : secondary);
                draw(dc, row->title, {x + px(26), r.top, r.right - px(6), r.bottom}, active ? fonts.bodyBold : fonts.small, active ? greenDark : ink);
            } else if (page == Page::bookmarks) {
                drawBookmarkRow(dc, r, fonts, *row, active);
            } else {
                RECT icon{r.left + px(10), r.top + px(10), r.left + px(44), r.bottom - px(10)};
                roundBox(dc, icon, px(11), active ? white : tint, active ? white : tint);
                drawSelectionIcon(dc, icon, SelectionIcon::lock, active, green);
                RECT title{r.left + px(52), r.top, r.right - px(10), r.bottom};
                title.top += px(4);
                title.bottom = r.top + px(34);
                draw(dc, row->subtitle,
                    {title.left, r.top + px(31), title.right, r.bottom - px(6)}, fonts.small, secondary);
                draw(dc, row->title, title, fonts.bodyBold, ink);
            }
        } else if (!usesBackdrop()) {
            drawLibraryAction(item);
            if (id == primaryButton) focusTone = white;
        } else {
            bool strong = id == primaryButton || (id == connectBooksButton && !spaces[0].remote) ||
                (id == connectVaultButton && !spaces[1].remote) || id == syncBooksButton || id == syncVaultButton;
            bool disabled = (item.itemState & ODS_DISABLED) != 0;
            if (!onBackdrop) fill(dc, r, page == Page::sync ? white : paper);
            COLORREF background = strong ? green : white;
            COLORREF foreground = strong ? white : ink;
            if (disabled) { background = soft; foreground = secondary; }
            if ((item.itemState & ODS_SELECTED) && !disabled) background = strong ? greenDark : tint;
            roundBox(dc, r, px(15), background, strong ? background : border);
            draw(dc, textOf(item.hwndItem), r, strong ? fonts.bodyBold : fonts.body, foreground, DT_CENTER);
            if (strong) focusTone = white;
        }
        if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT) &&
            !(send(item.hwndItem, WM_QUERYUISTATE) & UISF_HIDEFOCUS)) {
            RECT focus = r;
            if (nav) focus.bottom = focus.top + px(SidebarSelection::faceHeight);
            drawFocusMark(dc, focus, fonts, focusTone);
        }
        return TRUE;
    }

#ifdef PBSYNC_UI_CAPTURE
    // 仅供隔离的窗口验收进程观测重排、重绘、同步完成次数和行位移，不返回任何条目内容。
    unsigned layoutCount{}, paintCount{}, syncCount{};
    LRESULT observation(WPARAM metric, LPARAM index) const {
        if (metric == 0) return layoutCount;
        if (metric == 1) return paintCount;
        if (metric == 2) return syncCount;
        if (metric == 3) return busy;
        auto row = itemList.at(static_cast<size_t>(index));
        return row ? itemList.offset(*row, 1000) : 0;
    }
    // 验收程序复用当前窗口的 GDI 绘制。无交互桌面的 WinRM 会话也能对照设计稿。
    LRESULT capture() {
        const auto* directory = _wgetenv(L"PBSYNC_QA_SCREENSHOT_DIR");
        if (!directory || frame.right <= 0 || frame.bottom <= 0 || reveal) return 0;
        const auto file = Path(directory) / (page == Page::bookmarks ? L"windows-bookmarks.bmp" :
            page == Page::passwords ? L"windows-passwords.bmp" : L"windows-sync.bmp");
        BITMAPINFO format{};
        auto& info = format.bmiHeader;
        info.biSize = sizeof(info);
        info.biWidth = frame.right;
        info.biHeight = frame.bottom;
        info.biPlanes = 1;
        info.biBitCount = 32;
        info.biCompression = BI_RGB;
        info.biSizeImage = frame.right * frame.bottom * 4;
        void* pixels = nullptr;
        auto dc = CreateCompatibleDC(nullptr);
        auto dib = CreateDIBSection(dc, &format, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!dc || !dib) {
            if (dib) DeleteObject(dib);
            if (dc) DeleteDC(dc);
            return 0;
        }
        auto old = SelectObject(dc, dib);
        background(dc);
        for (const auto& [id, handle] : controls) {
            const auto style = GetWindowLongW(handle, GWL_STYLE);
            if (!(style & WS_VISIBLE)) continue;
            RECT bounds{};
            GetWindowRect(handle, &bounds);
            MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&bounds), 2);
            if (id == searchBox) {
                auto label = textOf(handle);
                draw(dc, label.empty() ? (page == Page::bookmarks ? L"搜索收藏夹" : L"搜索密码库") : label,
                    bounds, fonts.body, label.empty() ? secondary : ink);
                continue;
            }
            const auto saved = SaveDC(dc);
            IntersectClipRect(dc, bounds.left, bounds.top, bounds.right, bounds.bottom);
            if (id == foldersBox || id == itemsBox) {
                auto first = static_cast<int>(send(handle, LB_GETTOPINDEX));
                auto count = static_cast<int>(send(handle, LB_GETCOUNT));
                auto chosen = static_cast<int>(send(handle, LB_GETCURSEL));
                int lineHeight = static_cast<int>(send(handle, LB_GETITEMHEIGHT));
                if (lineHeight > 0) for (int index = first, top = bounds.top; index < count && top < bounds.bottom; ++index, top += lineHeight) {
                    DRAWITEMSTRUCT item{};
                    item.CtlID = id;
                    item.itemID = index;
                    item.itemState = index == chosen ? ODS_SELECTED : 0;
                    item.hwndItem = handle;
                    item.hDC = dc;
                    item.rcItem = {bounds.left, top, bounds.right, top + lineHeight};
                    ownerDraw(item);
                }
            } else {
                DRAWITEMSTRUCT item{};
                item.CtlID = id;
                item.itemState = (style & WS_DISABLED) ? ODS_DISABLED : 0;
                item.hwndItem = handle;
                item.hDC = dc;
                item.rcItem = bounds;
                ownerDraw(item);
            }
            RestoreDC(dc, saved);
        }
        GdiFlush();
        BITMAPFILEHEADER header{};
        header.bfType = 0x4d42;
        header.bfOffBits = sizeof(header) + sizeof(info);
        header.bfSize = header.bfOffBits + info.biSizeImage;
        std::ofstream out(file, std::ios::binary);
        out.write(reinterpret_cast<const char*>(&header), sizeof(header));
        out.write(reinterpret_cast<const char*>(&info), sizeof(info));
        out.write(static_cast<const char*>(pixels), info.biSizeImage);
        SelectObject(dc, old);
        DeleteObject(dib);
        DeleteDC(dc);
        return out ? 1 : 0;
    }
#endif

    // 点击箭头只切换该分支。名称的单击选择和双击通知仍由原生列表生成。
    bool onFolderTreeInput(UINT message, LPARAM input) {
        auto list = control(foldersBox);
        if (page != Page::bookmarks || locking || !IsWindowEnabled(list) || !spaces[0].vault) return false;
        const bool keyboard = message == WM_KEYDOWN;
        const auto index = keyboard ? send(list, LB_GETCURSEL) : send(list, LB_ITEMFROMPOINT, 0, input);
        if (!keyboard && HIWORD(index)) return false;
        const auto* row = folderList.at(keyboard ? index : LOWORD(index));
        if (!row) return false;
        auto& tree = spaces[0].directories;
        const auto* node = tree.find(row->id);
        if (!node) return false;

        if (!keyboard) {
            RECT line{};
            if (send(list, LB_GETITEMRECT, LOWORD(index), reinterpret_cast<LPARAM>(&line)) == LB_ERR) return false;
            OffsetRect(&line, folderList.offset(*row, line.right - line.left), 0);
            const auto disclosure = folderDisclosureRect(line, row->indent, fonts);
            const auto point = MAKEPOINTS(input);
            if (!node->hasChildren || !PtInRect(&disclosure, {point.x, point.y})) return false;
            SetFocus(list);
            // 双击箭头的第二次按下属于同一次手势，避免马上把分支切回原状。
            if (message == WM_LBUTTONDOWN) toggleDirectory(*node);
        } else {
            const bool right = input == VK_RIGHT;
            if ((right && row->branch == FolderBranch::collapsed) || (!right && row->branch == FolderBranch::expanded)) {
                toggleDirectory(*node);
            } else if (const auto* target = right ? tree.firstChildOf(*node) : tree.parentOf(*node)) {
                navigateToFolder(target->id);
            }
        }
        return true;
    }

    void onCommand(int id, int notification) {
        if (isCaptionButton(id) && notification == BN_CLICKED) {
            PostMessageW(window, WM_SYSCOMMAND, id == SC_MAXIMIZE && IsZoomed(window) ? SC_RESTORE : id, 0);
            return;
        }
        if (id == searchBox && notification != EN_CHANGE) return;
        if ((id == foldersBox || id == itemsBox) && notification != LBN_SELCHANGE && notification != LBN_DBLCLK) return;
        if (id != searchBox && id != foldersBox && id != itemsBox && notification != BN_CLICKED) return;
        if (id == lockButton && busy && page != Page::sync && spaces[dataIndex()].vault && !locking) {
            locking = true;
            operationCancelled = true;
            spaces[dataIndex()].selected.clear();
            clearDetail();
            refresh();
            return;
        }
        if (id == webCancelButton && webRunning) { operationCancelled = true; return; }
        if (busy && (!silentSync || nextAction || locking || closing)) return;
        if (auto next = navigationPage(id)) {
            if (*next != page) {
                page = *next;
                BOOL motion = FALSE;
                SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &motion, 0);
                selection.select(page, GetTickCount64(), motion != FALSE);
                // 关闭系统动画或无法分配定时器时，也要在本次切换交付准确的最终位置。
                if (selection.moving() && !SetTimer(window, navigationTimer, 16, nullptr)) selection.finish();
                repaintNavigation();
                clearDetail();
                clearSearch();
                refresh();
            }
            return;
        }
        auto index = dataIndex();
        auto& space = spaces[index];
        switch (id) {
        case primaryButton:
            if (space.vault) edit(page == Page::bookmarks ? "bookmark" : "login", true);
            else if (exists(index)) unlock(index, {});
            else connect(index);
            break;
        case fileButton: chooseFile(index); break;
        case helloButton: useHello(index); break;
        case lockButton: lockSpace(index); break;
        case connectBooksButton: connect(0); break;
        case connectVaultButton: connect(1); break;
        case syncBooksButton: sync(0); break;
        case syncVaultButton: sync(1); break;
        case autoButton:
            automatic = !automatic;
            send(control(autoButton), BM_SETCHECK, automatic ? BST_CHECKED : BST_UNCHECKED);
            InvalidateRect(control(autoButton), nullptr, FALSE);
            break;
        case edgeButton: case chromeButton: case firefoxButton:
            if (browserSetup && spaces[0].vault && !locking) {
                const auto target = std::ranges::find(browserButtons, id) - browserButtons.begin();
                browserSetup->start(static_cast<size_t>(target), window);
                InvalidateRect(window, nullptr, FALSE);
            }
            break;
        case searchBox:
            if (page != Page::sync && !clearingSearch && space.vault) {
                const auto prior = space.selected;
                bool hadList = !rows.empty() || itemList.active();
                filterItems(false);
                const bool hasList = !rows.empty();
                if (prior != space.selected || hadList != hasList) layout();
                else if (page == Page::bookmarks) {
                    // 当前目录与全库搜索可能有相同结果数，标题和空态仍须随查询切换。
                    InvalidateRect(window, &library.panel, FALSE);
                }
            }
            break;
        case trashButton: space.trash = !space.trash; space.selected.clear(); clearDetail(); refresh(); break;
        case foldersBox: {
            auto row = folderList.selection(control(foldersBox));
            if (row) {
                const auto* node = space.directories.find(*row);
                if (notification == LBN_DBLCLK && node && node->hasChildren) toggleDirectory(*node);
                else navigateToFolder(*row);
            } else folderList.select(control(foldersBox), space.folder);
            break;
        }
        case itemsBox: {
            auto chosen = itemList.selection(control(itemsBox));
            if (!chosen) {
                itemList.select(control(itemsBox), space.selected.empty() ? std::nullopt : std::optional(space.selected));
                return;
            }
            auto row = std::ranges::find(rows, *chosen, &Entry::id);
            if (row == rows.end()) return;
            space.selected = *chosen;
            clearDetail();
            cancelFolderActionsDelay();
            if (notification == LBN_SELCHANGE && itemPointerClick && page == Page::bookmarks &&
                !space.trash && row->kind == "folder" && !IsWindowVisible(control(openFolderButton))) {
                const UINT interval = GetDoubleClickTime();
                folderActionsDue = GetTickCount64() + interval;
                if (!SetTimer(window, folderActionsTimer, interval, nullptr)) folderActionsDue = 0;
            }
            if (notification == LBN_DBLCLK && !space.trash) {
                if (row->kind == "folder") openFolder();
                else edit(row->kind, false);
            } else { updateDetail(); layout(); }
            break;
        }
        case aiSettingsButton: aiSettings(); break;
        case webButton: if (page == Page::bookmarks && space.vault && !space.trash) webTools(); break;
        case folderButton: edit("folder", true); break;
        case editButton: case detailButton: if (!space.selected.empty()) edit(selectedKind(), false); break;
        case openFolderButton: openFolder(); break;
        case upButton: case downButton:
            if (space.vault && !space.selected.empty()) {
                space.vault->move(space.selected, id == upButton ? -1 : 1);
                saved(index);
            }
            break;
        case deleteButton:
            if (space.vault && !space.selected.empty()) {
                // 确认框也会派发同步、锁屏消息，只允许删除弹出时选中的同一库和条目。
                auto vault = space.vault;
                auto target = space.selected;
                const bool confirmed = form(L"移到回收站", L"移到回收站", {}, FormKind::standard, L"条目将移到回收站，可以恢复。");
                if (confirmed && vault == space.vault && space.selected == target) {
                    vault->remove(target);
                    saved(index);
                }
            }
            break;
        case restoreButton:
            if (space.vault && !space.selected.empty()) { space.vault->recover(space.selected); saved(index); }
            break;
        case revealButton:
            if (selected && selected->kind == "login") {
                if (!reveal) selected->password = space.vault->detail(space.selected).password;
                else clearPassword();
                reveal = !reveal;
                SetWindowDisplayAffinity(window, reveal ? 0x11 : WDA_NONE);
                SetWindowTextW(control(revealButton), reveal ? L"隐藏密码" : L"显示密码");
                InvalidateRect(window, nullptr, FALSE);
            }
            break;
        }
    }

    void receiveBrowser() {
        if (!browser) return;
        bool changed = false, applied = false;
        browser->receive([&](std::string_view channel, bool enroll) {
            if (closing || !spaces[0].vault || (locking && dataIndex() == 0)) throw Fault("请先解锁 Gsync 收藏夹。");
            if (busy || modal) throw Fault("Gsync 正在处理，请稍后再试。");
            if (enroll) return browserSetup->invitation(browserIndex(channel));
            return spaces[0].vault->browserPairingKey(false, channel);
        }, [&](std::string_view channel, bool enroll, const Json& request) {
            if (enroll) {
                browserSetup->claim(browserIndex(channel), request.at("installationId").get<std::string>());
                auto key = spaces[0].vault->browserPairingKey(true, channel);
                auto token = base64(key);
                SecureZeroMemory(key.data(), key.size());
                InvalidateRect(window, nullptr, FALSE);
                return Json{{"token", std::move(token)}};
            }
            auto command = request.at("command").get<std::string>();
            if (!channel.empty() && command == "browser.synced") {
                browserSetup->connected(browserIndex(channel), request.at("installationId").get<std::string>());
                InvalidateRect(window, nullptr, FALSE);
                return Json::object();
            }
            if (command == "bookmarks.pull") return spaces[0].vault->browserSnapshot();
            if (command != "bookmarks.apply") throw Fault("此连接只支持浏览器收藏夹。");
            auto [snapshot, updated] = spaces[0].vault->browserApply(request.at("items"), request.at("deleted"),
                request.value("baselines", Json::object()));
            applied = true;
            changed = updated;
            return snapshot;
        });
        if (applied) {
            if (changed) saved(0);
            else InvalidateRect(window, nullptr, FALSE);
        }
    }

    void tick() {
        if (browserSetup && browserSetup->expire() && page == Page::sync) InvalidateRect(window, nullptr, FALSE);
        if (busy || modal || !automatic) return;
        for (int i = 0; i < 2; ++i) {
            auto index = (nextSync + i) % 2;
            if (spaces[index].remote && spaces[index].vault) {
                nextSync = (index + 1) % 2;
                sync(index);
                return;
            }
        }
    }

    // 动画和 WebDAV 使用独立计时器，绘制一帧不会发起一次同步。
    void advanceLists(bool finish = false) {
        const bool leavingLast = rows.empty() && itemList.active();
        folderList.advance(control(foldersBox), finish);
        itemList.advance(control(itemsBox), finish);
        if (leavingLast && !itemList.active()) layout();
        if (!folderList.active() && !itemList.active()) KillTimer(window, listTimer);
    }

    // 动画帧只刷新三个导航按钮，不触发页面重排、列表查询或保险库读取。
    void advanceNavigation() {
        if (!selection.moving()) return;
        selection.advance(GetTickCount64());
        repaintNavigation();
    }

    // 重选目录时可能收到上一轮已入队的 WM_TIMER，只在当前单击等待期结束后显示操作。
    void finishFolderClick() {
        if (!folderActionsDue || GetTickCount64() < folderActionsDue) return;
        cancelFolderActionsDelay();
        layout();
    }

    void sizeLists() {
        for (auto [id, height] : {std::pair{foldersBox, 38}, {itemsBox, 60}}) {
            if (send(control(id), LB_GETITEMHEIGHT) != px(height)) send(control(id), LB_SETITEMHEIGHT, 0, px(height));
        }
    }

    void complete() {
        if (worker.joinable()) worker.join();
        busy = false;
        const bool wasSync = std::exchange(silentSync, false);
#ifdef PBSYNC_UI_CAPTURE
        if (wasSync) ++syncCount;
#endif
        auto& space = spaces[pendingIndex];
        std::wstring webReport;
        std::optional<AIBatch> ai;
        std::vector<Entry> aiFolders;
        std::vector<PageIssues> issueGroups;
        if (!wasSync) webRunning = false;
        bool sameSession = pendingGeneration == lockGeneration && !locking;
        bool statusChanged = false;
        if (pendingGeneration == lockGeneration && (!locking || pendingIndex != dataIndex())) {
            webReport = std::move(result.report);
            if (!operationCancelled) ai = std::move(result.ai);
            aiFolders = std::move(result.aiFolders);
            issueGroups = std::move(result.issueGroups);
            if (result.vault) space.vault = std::move(result.vault);
            if (result.remote) space.remote = std::move(result.remote);
            if (result.sessionKey) sessionKeys[pendingIndex] = std::move(result.sessionKey);
            if (wasSync && space.syncFailed && !result.syncFailed && result.status.empty())
                result.status = L"WebDAV 已连接";
            if (wasSync) space.syncFailed = result.syncFailed;
            auto status = result.status.empty() ? (wasSync ? space.status : previousStatus) : std::move(result.status);
            statusChanged = space.status != status;
            space.status = std::move(status);
        }
        // 上传失败前可能已持久化下载，只用实际落盘的增量决定是否更新列表。
        const bool checkRows = result.sync && result.sync->downloaded != 0;
        result = {};
        if (locking) lockSpace(dataIndex());
        else if (!wasSync) refresh();
        else if (sameSession && page != Page::sync && pendingIndex == dataIndex() && checkRows) refresh(true);
        else if (sameSession && statusChanged && (page == Page::sync || pendingIndex == dataIndex())) {
            RECT status = page == Page::sync ? syncView.cards[pendingIndex].status : library.status;
            InvalidateRect(window, &status, FALSE);
        }
        if (closing) { DestroyWindow(window); return; }
        if (nextAction) {
            auto action = std::exchange(nextAction, {});
            begin(nextActionIndex, std::move(action));
            return;
        }
        if (ai && sameSession && space.vault) showAI(std::move(*ai), aiFolders);
        else if (!webReport.empty()) {
            std::vector<Field> fields{{L"逐项结果", std::move(webReport)}};
            fields[0].report = true;
            if (!issueGroups.empty()) {
                fields.emplace_back(L"缺失资源明细");
                fields.back().issueGroups = std::move(issueGroups);
            }
            form(L"网页工具", L"完成", fields);
        }
        for (int i = 0; i < 2 && !busy; ++i)
            if (std::exchange(syncAgain[i], false)) sync(i);
    }

    void webProgress() {
        if (!webRunning || locking || !spaces[0].vault) return;
        spaces[0].status = L"正在处理网页 · " + std::to_wstring(++webDone) + L" / " + std::to_wstring(webTotal);
        InvalidateRect(window, nullptr, FALSE);
    }

    void requestClose() {
        operationCancelled = true;
        if (!busy) DestroyWindow(window);
        else {
            closing = true;
            ShowWindow(window, SW_HIDE);
        }
    }

    void lockAll() {
        ++lockGeneration;
        nextAction = {};
        syncAgain = {};
        operationCancelled = true;
        // 后台提示可能叠在编辑框上。锁屏时从最内层取消到宿主，清空每一层口令输入。
        for (HWND dialog = activeForm ? activeForm->window : nullptr; dialog && dialog != window; ) {
            HWND owner = GetWindow(dialog, GW_OWNER);
            send(dialog, WM_COMMAND, IDCANCEL);
            dialog = owner;
        }
        spaces = {};
        locking = false;
        if (browserSetup) browserSetup->reset();
        clearDetail();
        refresh();
    }

    void error(std::wstring message) {
        spaces[dataIndex()].status = message;
        InvalidateRect(window, nullptr, FALSE);
        try {
            if (message.size() <= 48 && message.find_first_of(L"\r\n") == std::wstring::npos) {
                form(L"操作提示", L"确定", {}, FormKind::acknowledge, std::move(message));
                return;
            }
            // 较长的错误说明放进可滚动的只读正文，缩小的工作区仍能读到完整消息。
            Field detail{L"说明", std::move(message)};
            detail.report = true;
            form(L"操作提示", L"确定", std::span(&detail, 1), FormKind::acknowledge);
        } catch (const std::exception&) {
            // 自绘窗口资源无法建立时，仍允许用户读取错误并关闭系统提示。
            MessageBoxW(window, spaces[dataIndex()].status.c_str(), L"Gsync", MB_OK | MB_ICONERROR);
        }
    }

private:
    struct Result {
        std::shared_ptr<Vault> vault;
        std::shared_ptr<Storage> remote;
        std::wstring status;
        std::shared_ptr<SessionUnlockKey> sessionKey{};
        std::wstring report{};
        std::vector<PageIssues> issueGroups{};
        std::optional<SyncResult> sync{};
        bool syncFailed{};
        std::optional<AIBatch> ai{};
        std::vector<Entry> aiFolders{};
    };
    struct Secret {
        std::string value;
        explicit Secret(std::wstring& input) : value(utf8(input)) {
            SecureZeroMemory(input.data(), input.size() * sizeof(wchar_t));
            input.clear();
        }
        ~Secret() { SecureZeroMemory(value.data(), value.size()); }
    };
    Page page = Page::bookmarks;
    SidebarSelection selection;
    bool previousBackdrop{};

    void repaintNavigation() {
        for (const auto& entry : navigationPages) InvalidateRect(control(entry.first), nullptr, FALSE);
        if (!selection.moving()) KillTimer(window, navigationTimer);
    }
    std::array<Space, 2> spaces;
    std::array<std::shared_ptr<SessionUnlockKey>, 2> sessionKeys;
    std::unordered_map<int, HWND> controls;
    Path root;
    std::unique_ptr<BrowserBridge> browser;
    std::unique_ptr<BrowserSetup> browserSetup;
    RECT frame{};
    // 仅缓存当前空间的列表摘要，搜索期间不重复遍历修订或重建目录，锁定时一并清空。
    std::vector<Entry> listedEntries;
    std::vector<Entry> rows;
    bool clearingSearch{}, searching{};
    LibraryList folderList, itemList;
    bool itemPointerClick{};
    ULONGLONG folderActionsDue{};

    // LISTBOX 以相同的 LBN_SELCHANGE 报告鼠标和键盘选择，仅鼠标点击需要等待双击判定。
    static LRESULT CALLBACK itemPointerProc(HWND list, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
        if (message != WM_LBUTTONDOWN && message != WM_LBUTTONUP) return DefSubclassProc(list, message, w, l);
        auto& pointerClick = reinterpret_cast<App*>(data)->itemPointerClick;
        const bool previous = std::exchange(pointerClick, true);
        const LRESULT result = DefSubclassProc(list, message, w, l);
        pointerClick = previous;
        return result;
    }

    void cancelFolderActionsDelay() {
        if (folderActionsDue) KillTimer(window, folderActionsTimer);
        folderActionsDue = 0;
    }
    bool silentSync{};
    std::array<bool, 2> syncAgain{};
    std::function<Result()> nextAction;
    int nextActionIndex{};
    std::optional<Entry> selected;
    bool busy{}, modal{}, reveal{}, automatic{true}, closing{}, locking{};
    bool webRunning{};
    size_t webDone{}, webTotal{};
    std::atomic_bool operationCancelled{false};
    unsigned long long lockGeneration{}, pendingGeneration{};
    int pendingIndex{}, nextSync{};
    std::thread worker;
    Form* activeForm{};
    Result result;
    std::wstring previousStatus;

    Path archive(int index) const { return root / (index == 0 ? L"bookmarks.pbsync" : L"vault.pbsync"); }
    bool exists(int index) const {
        std::error_code error;
        return std::filesystem::is_regular_file(archive(index), error);
    }

    void clearPassword() {
        if (selected) {
            SecureZeroMemory(selected->password.data(), selected->password.size());
            selected->password.clear();
        }
    }
    void clearDetail() {
        if (reveal) SetWindowDisplayAffinity(window, WDA_NONE);
        clearPassword();
        selected.reset();
        reveal = false;
    }

    std::string selectedKind() const {
        auto& identity = spaces[dataIndex()].selected;
        auto row = std::ranges::find(rows, identity, &Entry::id);
        return row == rows.end() ? "" : row->kind;
    }
    bool selectedEditable() const { return selected && selected->editable(); }

    void updateDetail() {
        if (page != Page::passwords || spaces[1].selected.empty() || !spaces[1].vault) return;
        selected = spaces[1].vault->detail(spaces[1].selected);
        clearPassword();
        reveal = false;
    }

    void clearSearch() {
        // 切换空间或目录时由调用方统一刷新，避免用新空间查询旧空间的列表摘要。
        clearingSearch = true;
        SetWindowTextW(control(searchBox), L"");
        clearingSearch = false;
    }

    void updateLists(bool animate) {
        const int index = dataIndex();
        auto& space = spaces[index];
        auto foldersList = control(foldersBox), itemsList = control(itemsBox);
        sizeLists();
        SendMessageW(control(searchBox), EM_SETCUEBANNER, TRUE,
            reinterpret_cast<LPARAM>(index == 0 ? L"搜索收藏夹" : L"搜索密码库"));
        rows.clear(); listedEntries.clear(); clearDetail();
        if (page == Page::sync || !space.vault || locking) {
            folderList.update(foldersList, {}, {}, false);
            itemList.update(itemsList, {}, {}, false);
            KillTimer(window, listTimer);
            return;
        }
        listedEntries = space.vault->entries(space.trash);
        std::vector<LibraryRow> directories;
        if (index == 0) {
            const auto live = space.trash ? space.vault->entries() : std::vector<Entry>{};
            space.directories.rebuild(space.trash ? live : listedEntries);
            if (const auto* current = space.directories.find(space.folder)) space.directories.reveal(*current);
            else space.folder = bookmarkToolbar;
            directories = space.directories.visibleRows();
        }

        BOOL motion = TRUE;
        if (animate) SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &motion, 0);
        folderList.update(foldersList, std::move(directories), space.folder, animate && motion);
        filterItems(animate && motion);
        if ((folderList.active() || itemList.active()) && !SetTimer(window, listTimer, 16, nullptr)) advanceLists(true);
    }

    void filterItems(bool animate) {
        const int index = dataIndex();
        auto& space = spaces[index];
        rows.clear();
        auto query = textOf(control(searchBox));
        auto first = query.find_first_not_of(L" \t\r\n");
        query = first == query.npos ? L"" : query.substr(first, query.find_last_not_of(L" \t\r\n") - first + 1);
        searching = !query.empty();
        if (!query.empty()) CharLowerBuffW(query.data(), static_cast<DWORD>(query.size()));
        for (const auto& row : listedEntries) {
            // 内置目录由侧栏导航，搜索结果只列出可管理的用户条目。
            if (index == 0 && bookmarkRoot(row.id)) continue;
            if (!query.empty()) {
                auto terms = wide(row.title + "\n" + row.url + "\n" + row.username);
                CharLowerBuffW(terms.data(), static_cast<DWORD>(terms.size()));
                if (terms.find(query) == std::wstring::npos) continue;
            } else if (index == 0 && !space.trash && row.parent != space.folder) continue;
            rows.push_back(row);
        }
        auto current = std::ranges::find(rows, space.selected, &Entry::id);
        if (current == rows.end()) {
            space.selected.clear();
            if (page == Page::passwords && !space.trash && !rows.empty()) {
                space.selected = rows[0].id;
                current = rows.begin();
            }
        }
        std::vector<LibraryRow> items;
        for (const auto& row : rows) items.push_back({row.id, row.kind, wide(row.title),
            wide(page == Page::passwords && !row.username.empty() ? row.username : row.url)});
        itemList.update(control(itemsBox), std::move(items), current == rows.end() ? std::nullopt : std::optional(current->id), animate);
        if (page == Page::passwords && (!selected || selected->id != space.selected)) {
            clearDetail();
            updateDetail();
            SetWindowTextW(control(revealButton), L"显示密码");
        }
    }

    // 编辑与确认共用模态会话，锁屏会取消正在显示的窗口并使本次返回值失效。
    bool form(std::wstring title, std::wstring button, std::span<Field> fields,
              FormKind kind = FormKind::standard, std::wstring notice = {}, bool* recovery = nullptr,
              const AISettings* modelProfile = nullptr) {
        const bool previouslyModal = modal;
        auto* previousForm = activeForm;
        modal = true;
        auto generation = lockGeneration;
        Form form{previousForm ? previousForm->window : window, nullptr, theme, std::move(title), std::move(button),
            fields, kind, std::move(notice)};
        form.modelProfile = modelProfile;
        activeForm = &form;
        try {
            auto accepted = form.show();
            activeForm = previousForm;
            if (recovery) *recovery = form.recovery;
            modal = previouslyModal;
            return accepted && generation == lockGeneration;
        } catch (...) { activeForm = previousForm; modal = previouslyModal; throw; }
    }

    void webTools() {
        auto pages = spaces[0].vault->bookmarkURLs();

        std::vector<Field> fields{{L"操作", {}}, {L"点选一个或多个网址", {}}};
        fields[0].choices = {L"检测有效性", L"保存为 Markdown", L"保存为 PDF", L"保存为 HTML", L"AI 整理", L"AI 模型与 API"};
        fields[1].multiple = true;
        for (auto& entry : pages) fields[1].choices.push_back(wide(entry.title + " · " + entry.url));
        if (!form(L"网页工具", L"开始", fields)) return;

        if (fields[0].index==5) { aiSettings(); return; }
        std::vector<BookmarkURL> selectedPages;
        for (int index : fields[1].chosen) selectedPages.push_back(std::move(pages.at(index)));
        if (fields[0].index == 4) {
            startAI(selectedPages);
            return;
        }
        if (selectedPages.empty()) {
            error(L"请勾选网址");
            return;
        }
        const std::array<std::string,4> formats{"check", "md", "pdf", "html"};
        auto format = formats.at(fields[0].index);
        Path folder;
        if (format != "check") {
            auto generation = lockGeneration;
            HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            BROWSEINFOW choice{}; choice.hwndOwner = window; choice.lpszTitle = L"选择保存网页的文件夹";
            choice.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
            modal = true;
            PIDLIST_ABSOLUTE item{};
            {
                ModalBackdrop backdrop(window);
                item = SHBrowseForFolderW(&choice);
            }
            modal = false;
            wchar_t path[MAX_PATH]{};
            bool valid = item && SHGetPathFromIDListW(item, path);
            CoTaskMemFree(item);
            if (SUCCEEDED(com)) CoUninitialize();
            if (!valid || generation != lockGeneration) return;
            GUID id{}; wchar_t guid[40]{};
            if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, guid, 40)) throw Fault("无法创建导出目录");
            folder = Path(path) / (L"PBsync-" + std::wstring(guid + 1, 8));
            if (!std::filesystem::create_directory(folder)) throw Fault("无法创建导出目录");
        }
        webRunning = true; webDone = 0; webTotal = selectedPages.size();
        begin(0, [this, pages = std::move(selectedPages), format, folder] {
            auto results = processPages(pages, format, folder, operationCancelled, [this] { PostMessageW(window, WM_APP + 3, 0, 0); });
            Result outcome{};
            outcome.status = operationCancelled ? L"网页任务已取消" : L"网页任务已完成";
            if (!folder.empty()) outcome.report = folder.wstring() + L"\r\n\r\n";
            for (size_t i = 0; i < pages.size(); ++i) {
                outcome.report += wide(pages[i].title + " · " + pages[i].url) + L"\r\n" +
                    (results[i].status.empty() ? L"已取消" : results[i].status) + L"\r\n\r\n";
                if (!results[i].issues.empty())
                    outcome.issueGroups.push_back({wide(pages[i].title + " · " + pages[i].url), std::move(results[i].issues)});
            }
            return outcome;
        });
    }

    static std::wstring analysisText(const Json& value) {
        if (!value.is_object()) return {};
        if (value.value("status", "") == "pending") return L"待补读 · " + wide(value.value("reason", ""));
        if (value.value("status", "") != "complete" || !value.contains("summary") ||
            !value.at("summary").is_string())
            return {};
        std::wstring text;
        auto append = [&](const std::string& conclusion, const Json& quotes) {
            text += wide(conclusion);
            for (const auto& quote : quotes)
                text += L"\r\n原文 · “" + wide(quote.get<std::string>()) + L"”";
        };
        append(value.at("summary").get<std::string>(), value.at("summaryQuotes"));
        const auto& points = value.at("points");
        for (size_t i = 0; i < points.size(); ++i) {
            const auto& quotes = value.at("pointQuotes").at(i);
            if (points.at(i) == value.at("summary") && quotes == value.at("summaryQuotes")) continue;
            text += L"\r\n\r\n• ";
            append(points.at(i).get<std::string>(), quotes);
        }
        return text;
    }

    static constexpr std::array<std::string_view, 4> providers{"openai", "claude", "gemini", "grok"};

    static Field providerField(const std::string& current) {
        Field field(L"API 兼容格式");
        field.choices = {L"OpenAI", L"Claude", L"Gemini", L"Grok"};
        auto selected = std::ranges::find(providers, current);
        if (selected != providers.end()) field.index = static_cast<int>(selected - providers.begin());
        return field;
    }

    std::optional<AISettings> configureAI(int index, bool reading) {
        const auto provider = std::string(providers.at(index));
        auto profile = spaces[0].vault->loadAISettings(provider);
        if (profile.endpoint.empty()) profile.endpoint = defaultAIEndpoint(provider);
        std::vector<Field> fields{{L"API 地址（整理时会向此服务发送所选网页的正文）", wide(profile.endpoint)},
                                  {L"API 密钥（保存在本机，自建服务可留空）", wide(profile.key), true},
                                  {L"模型名称（可输入或从列表选择）", wide(profile.model)}};
        while (form(L"AI 模型与 API", reading ? L"读取全文" : L"保存", fields, FormKind::standard, {}, nullptr, &profile)) {
            try {
                AISettings config{utf8(fields[0].value), utf8(fields[2].value), utf8(fields[1].value), provider};
                validateAIKeyChange(profile, config);
                validateAISettings(config);
                spaces[0].vault->saveAISettings(config);
                return config;
            } catch (const Fault& err) {
                if (!spaces[0].vault) return std::nullopt;
                error(wide(err.what()));
                if (!spaces[0].vault) return std::nullopt;
            }
        }
        return std::nullopt;
    }

    void aiSettings() {
        if (!spaces[0].vault) return;
        auto active = spaces[0].vault->loadAISettings();
        std::vector<Field> fields{providerField(active.provider)};
        if (form(L"AI 模型与 API", L"配置", fields)) configureAI(fields.front().index, false);
    }

    void startAI(const std::vector<BookmarkURL>& checked) {
        const auto& space = spaces[0];
        const auto entries = space.vault->entries();
        std::map<std::string, const Entry*> byID;
        for (const auto& entry : entries) byID.emplace(entry.id, &entry);
        const std::string currentFolder = selectedKind() == "folder" ? space.selected : space.folder;
        std::set<std::string> selectedIDs;
        for (const auto& row : checked) selectedIDs.insert(row.itemID);
        if (selectedIDs.empty() && selectedKind() == "bookmark") selectedIDs.insert(space.selected);
        enum Scope { selection, folder, all };
        std::vector<Scope> scopes;
        Field scope(L"整理范围");
        if (!selectedIDs.empty()) {
            scopes.push_back(selection);
            scope.choices.push_back(L"所选收藏");
        }
        if (!currentFolder.empty()) {
            scopes.push_back(folder);
            scope.choices.push_back(L"当前目录及子目录 · " + wide(byID.at(currentFolder)->title));
        }
        scopes.push_back(all);
        scope.choices.push_back(L"整个收藏夹");
        auto active = space.vault->loadAISettings();
        std::vector<Field> fields{std::move(scope), providerField(active.provider)};
        if (!form(L"AI 整理", L"继续", fields)) return;
        auto chosen = scopes.at(fields[0].index);
        auto settings = configureAI(fields[1].index, true);
        if (!settings) return;
        auto config = std::move(*settings);
        std::vector<Entry> items;
        Json folderList = Json::array();
        auto ancestors = [&](const Entry& entry) {
            std::vector<std::string> chain;
            for (auto id = entry.parent; !id.empty() && byID.contains(id); id = byID.at(id)->parent) {
                if (std::ranges::find(chain, id) != chain.end()) break;
                chain.push_back(id);
            }
            return chain;
        };
        for (const auto& entry : entries) {
            auto chain = ancestors(entry);
            if (entry.kind == "folder") {
                std::string name;
                for (auto it = chain.rbegin(); it != chain.rend(); ++it) name += byID.at(*it)->title + " / ";
                folderList.push_back({{"id", entry.id}, {"name", name + entry.title}});
            } else if (entry.kind == "bookmark" &&
                       (chosen == all || (chosen == selection && selectedIDs.contains(entry.id)) ||
                        (chosen == folder && std::ranges::find(chain, currentFolder) != chain.end())))
                items.push_back(entry);
        }
        if (items.empty()) throw Fault("所选范围没有收藏");
        webRunning = true;
        webDone = 0;
        webTotal = items.size();
        begin(0, [this, items = std::move(items), config = std::move(config), folderList = std::move(folderList),
                  entries]() {
            Result outcome{};
            outcome.ai = analyzeBookmarks(items, folderList, config, operationCancelled,
                                          [this] { PostMessageW(window, WM_APP + 3, 0, 0); });
            outcome.aiFolders = entries;
            outcome.status = L"全文检查完成";
            return outcome;
        });
    }

    void showAI(AIBatch batch, const std::vector<Entry>& original) {
        auto& space = spaces[0];
        // 同步与锁定可能在后台完成，先验证读到的版本，之后再开放移动按钮。
        std::vector<AIChange> records;
        std::vector<AIReview*> available;
        for (auto& row : batch.reviews)
            if (row.analysis.is_object()) {
                records.push_back({row.item.id, row.item.revision, row.analysis});
                available.push_back(&row);
            }
        space.vault->applyAI(records);
        for (size_t i = 0; i < records.size(); ++i) available[i]->item.revision = records[i].revision;
        auto generation = lockGeneration;
        std::map<std::string, const Entry*> folderMap;
        for (const auto& row : original)
            if (row.kind == "folder") folderMap.emplace(row.id, &row);
        auto folderName = [&](std::string id) {
            std::wstring label;
            std::set<std::string> seen;
            while (folderMap.contains(id) && seen.insert(id).second) {
                const auto* entry = folderMap.at(id);
                label = wide(entry->title) + (label.empty() ? L"" : L" / ") + label;
                id = entry->parent;
            }
            return label.empty() ? wide(bookmarkRoots[0].title) : label;
        };
        std::vector<AIReview*> ready;
        unsigned pending = 0;
        for (auto& row : batch.reviews) {
            if (!row.error.empty()) continue;
            if (row.analysis.at("status") == "complete")
                ready.push_back(&row);
            else
                ++pending;
        }
        std::set<std::string> skip;
        auto destination = [&](const AIReview& row) {
            return row.newFolder.empty() ? folderName(row.folderID) : L"新建 · " + wide(row.newFolder);
        };
        while (generation == lockGeneration && space.vault) {
            std::wstring report;
            for (const auto& row : batch.reviews) {
                report += wide(row.item.title) + L"\r\n";
                if (!row.error.empty())
                    report += L"模型分析失败 · " + wide(row.error);
                else {
                    report += analysisText(row.analysis);
                    if (row.analysis.at("status") == "complete")
                        report += L"\r\n" + folderName(row.item.parent) + L" → " + destination(row) +
                                  L"\r\n依据 · " + wide(row.reason);
                }
                report += L"\r\n\r\n";
            }
            std::vector<Field> fields{{L"摘要与分类预览", report}, {L"操作"}};
            fields[0].report = true;
            fields[1].choices = {L"完成，仅保留摘要与待补读状态", L"勾选并应用分类建议", L"修改一条分类建议",
                                 L"查看本次归纳和来源"};
            if (!form(L"AI 整理", L"继续", fields) || fields[1].index == 0) break;
            if (fields[1].index == 3) {
                std::wstring digest = L"共 " + std::to_wstring(batch.reviews.size()) + L" 篇，已归纳 " +
                                      std::to_wstring(ready.size()) + L" 篇，待补读 " + std::to_wstring(pending) +
                                      L" 篇，分析失败 " +
                                      std::to_wstring(batch.reviews.size() - ready.size() - pending) + L" 篇";
                if (!batch.digestError.empty())
                    digest += L"\r\n归纳失败 · " + wide(batch.digestError);
                else if (batch.digest.is_object()) {
                    if (batch.digest.at("themes").empty() &&
                        batch.digest.at("differences").empty()) digest += L"\r\n未发现有原文依据的共同点或差异";
                    for (std::string key : {"themes", "differences"}) {
                        if (batch.digest.at(key).empty()) continue;
                        digest += key == "themes" ? L"\r\n\r\n共同点" : L"\r\n\r\n结论差异";
                        for (const auto& point : batch.digest.at(key)) {
                            digest += L"\r\n• " + wide(point.at("text").get<std::string>());
                            for (const auto& quote : point.at("quotes")) {
                                auto match = std::ranges::find_if(ready, [&](auto row) {
                                    return row->item.id == quote.at("id").get_ref<const std::string&>();
                                });
                                if (match != ready.end())
                                    digest += L"\r\n材料" + std::to_wstring(match - ready.begin() + 1) + L" · " +
                                              wide((*match)->item.title) + L"  “" + wide(quote.at("text").get<std::string>()) + L"”";
                            }
                        }
                    }
                } else if (ready.size() == 1)
                    digest += L"\r\n" + analysisText(ready.front()->analysis) + L" [1]";
                std::vector<Field> digestFields{{L"文件夹归纳", digest}, {L"来源收藏"}};
                digestFields[0].report = true;
                digestFields[1].choices.push_back(L"返回预览");
                for (size_t i = 0; i < ready.size(); ++i)
                    digestFields[1].choices.push_back(L"[" + std::to_wstring(i + 1) + L"] " +
                                                      wide(ready[i]->item.title));
                if (form(L"归纳与来源", L"查看", digestFields) && digestFields[1].index > 0) {
                    auto item = space.vault->detail(ready.at(digestFields[1].index - 1)->item.id);
                    space.folder = item.parent;
                    clearSearch();
                    space.selected = item.id;
                    refresh();
                    break;
                }
            } else if (ready.empty()) {
                error(L"没有已读完且可分类的收藏");
            } else if (fields[1].index == 2) {
                std::vector<Field> pick{{L"选择要调整的收藏"}};
                for (const auto* row : ready)
                    pick[0].choices.push_back(wide(row->item.title) + L" → " + destination(*row));
                if (!form(L"修改分类", L"选择目录", pick)) continue;
                auto& row = *ready.at(pick[0].index);
                std::vector<Field> change{{L"目标目录"}, {L"新目录名称（在收藏夹栏创建）", wide(row.newFolder)}};
                change[0].choices = {L"跳过此条", L"移到收藏夹栏", L"新建目录"};
                change[0].index = 1;
                std::vector<std::string> ids;
                for (const auto& [id, entry] : folderMap) {
                    (void)entry;
                    if (id == bookmarkToolbar) continue;
                    ids.push_back(id);
                    change[0].choices.push_back(folderName(id));
                    if (id == row.folderID) change[0].index = static_cast<int>(ids.size() + 2);
                }
                if (!row.newFolder.empty()) change[0].index = 2;
                if (skip.contains(row.item.id)) change[0].index = 0;
                if (!form(L"修改分类", L"更新预览", change)) continue;
                if (change[0].index == 0) {
                    skip.insert(row.item.id);
                    continue;
                }
                auto name = utf8(change[1].value);
                if (change[0].index == 2 &&
                    (name.find_first_not_of(" \t\r\n") == name.npos || name.size() > 512)) {
                    error(L"请输入有效的新目录名称");
                    continue;
                }
                skip.erase(row.item.id);
                row.folderID = change[0].index == 1 ? bookmarkToolbar : change[0].index >= 3 ? ids.at(change[0].index - 3) : "";
                row.newFolder = change[0].index == 2 ? name : "";
            } else {
                std::vector<Field> confirm{{L"勾选要移动的收藏（未勾选的保留原位置）"}};
                confirm[0].multiple = true;
                for (size_t i = 0; i < ready.size(); ++i) {
                    const auto* row = ready[i];
                    confirm[0].choices.push_back(wide(row->item.title) + L" · " + folderName(row->item.parent) +
                                                 L" → " + destination(*row));
                    if (!skip.contains(row->item.id)) confirm[0].chosen.push_back(static_cast<int>(i));
                }
                if (!form(L"确认分类移动", L"应用分类", confirm)) continue;
                std::vector<AIChange> moves;
                for (auto index : confirm[0].chosen) {
                    const auto* row = ready.at(index);
                    moves.push_back({row->item.id, row->item.revision, row->analysis, row->folderID,
                                     row->folderID.empty() ? "" : folderMap.at(row->folderID)->revision,
                                     row->newFolder, true});
                }
                space.vault->applyAI(moves);
                break;
            }
        }
        if (generation == lockGeneration && space.vault) saved(0);
    }

    void chooseFile(int index) {
        wchar_t selectedFile[32768]{};
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = window;
        dialog.lpstrFilter = L"Gsync 加密备份 (*.pbsync)\0*.pbsync\0";
        dialog.lpstrFile = selectedFile;
        dialog.nMaxFile = static_cast<DWORD>(std::size(selectedFile));
        dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        modal = true;
        bool accepted{};
        {
            ModalBackdrop backdrop(window);
            accepted = GetOpenFileNameW(&dialog) != FALSE;
        }
        modal = false;
        if (accepted) unlock(index, Path(selectedFile));
    }

    void unlock(int index, Path source) {
        std::vector<Field> fields{{L"主密码或恢复密钥", {}, true}};
        bool recovery{};
        if (!form(L"解锁保险库", L"解锁", fields, FormKind::unlock, {}, &recovery)) return;
        auto secret = std::make_shared<Secret>(fields[0].value);
        auto file = archive(index);
        begin(index, [index, file, source = std::move(source), secret, recovery] {
            auto vault = source.empty() ? Vault::open(file, secret->value, recovery, index == 0) :
                Vault::restore(file, readFile(source), secret->value, recovery, index == 0);
            return Result{vault, {}, L"已解锁 · " + wide(vault->name())};
        });
    }

    void useHello(int index) {
        auto file = archive(index);
        if (!spaces[index].vault) {
            auto quick = sessionKeys[index];
            if (!quick) return;
            begin(index, [this, quick, owner = window, file, index] {
                auto vault = quick->openAfterVerification(owner, file, index == 0, &operationCancelled);
                return Result{vault, {}, L"已用 Windows Hello 解锁"};
            });
            return;
        }
        if (sessionKeys[index]) {
            sessionKeys[index].reset();
            spaces[index].status = L"已关闭 Windows Hello 解锁";
            refresh();
            return;
        }
        std::vector<Field> fields{{L"主密码 · 仅在本次运行期间启用", {}, true}};
        if (!form(L"启用 Windows Hello", L"验证并启用", fields, FormKind::verifyMaster)) return;
        auto secret = std::make_shared<Secret>(fields[0].value);
        begin(index, [this, owner = window, file, index, secret] {
            auto vault = Vault::open(file, secret->value, false, index == 0);
            if (!verifyWindowsHello(owner, L"为本次 Gsync 运行启用 Windows Hello 解锁", &operationCancelled)) {
                throw Fault("Windows Hello 不可用或验证已取消。请检查 Windows 11 的登录选项。");
            }
            auto key = std::make_shared<SessionUnlockKey>(vault->deviceUnlockKey());
            return Result{{}, {}, L"已启用 Windows Hello · 本次运行有效", key};
        });
    }

    void connect(int index) {
        auto current = spaces[index].vault;
        if (!current && exists(index)) { unlock(index, {}); return; }
        std::vector<Field> fields{{L"WebDAV 目录"}, {L"WebDAV 用户名"}, {L"WebDAV 密码", {}, true}};
        if (!current) fields.emplace_back(L"保险库主密码", L"", true);
        if (!form(index == 0 ? L"连接收藏夹" : L"连接密码库", L"连接", fields)) return;
        auto file = archive(index);
        auto authorization = std::make_shared<Secret>(fields[2].value);
        std::shared_ptr<Secret> master;
        if (!current) master = std::make_shared<Secret>(fields[3].value);
        begin(index, [index, file, current, address = fields[0].value, login = fields[1].value, authorization, master] {
            auto password = wide(authorization->value);
            std::shared_ptr<Storage> remote;
            try { remote = webdav(address, login, password); }
            catch (...) { SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t)); throw; }
            SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t));
            if (current) {
                current->sync(*remote);
                return Result{current, remote, L"WebDAV 已连接"};
            }
            return Result{Vault::connect(file, *remote, master->value, index == 0), remote, L"WebDAV 已连接"};
        });
    }

    void sync(int index) {
        if (!spaces[index].vault || !spaces[index].remote) return;
        if (busy) { syncAgain[index] = true; return; }
        auto vault = spaces[index].vault;
        auto remote = spaces[index].remote;
        begin(index, [vault, remote] {
            Result outcome;
            auto& committed = outcome.sync.emplace();
            try {
                vault->sync(*remote, committed);
                if (committed.downloaded || committed.uploaded)
                    outcome.status = L"同步完成 · 接收 " + std::to_wstring(committed.downloaded) + L" · 上传 " + std::to_wstring(committed.uploaded);
            } catch (const Fault& error) {
                outcome.syncFailed = true;
                outcome.status = wide(error.what());
            } catch (const std::exception&) {
                outcome.syncFailed = true;
                outcome.status = L"同步失败，请检查保险库文件或连接。";
            }
            return outcome;
        }, true);
    }

    void begin(int index, std::function<Result()> action, bool quiet = false) {
        // 浏览、搜索和本机编辑可与静默同步并行。显式发起的第二个后台任务串行执行。
        if (busy && silentSync) {
            nextActionIndex = index;
            nextAction = std::move(action);
            layout();
            return;
        }
        busy = true;
        silentSync = quiet;
        operationCancelled = false;
        pendingGeneration = lockGeneration;
        pendingIndex = index;
        previousStatus = spaces[index].status;
        if (!quiet) spaces[index].status = L"正在处理…";
        result = {};
        if (!quiet) layout();
        worker = std::thread([this, action = std::move(action)] {
            try { result = action(); }
            catch (const Fault& error) { result.status = wide(error.what()); }
            catch (const std::exception&) { result.status = L"操作失败，请检查保险库文件或连接。"; }
            PostMessageW(window, finished, 0, 0);
        });
    }

    void lockSpace(int index) {
        if (nextAction && nextActionIndex == index) nextAction = {};
        syncAgain[index] = false;
        if (index == 0 && browserSetup) browserSetup->reset();
        locking = false;
        spaces[index] = {};
        clearDetail();
        refresh();
    }

    // 收起选中目录的祖先时让两栏一起定位到祖先，操作其他分支时保留内容和搜索。
    void toggleDirectory(const BookmarkFolderTree::Folder& node) {
        auto& space = spaces[0];
        if (space.directories.toggle(node, space.folder) && !space.trash && !searching) navigateToFolder(space.folder);
        else folderList.update(control(foldersBox), space.directories.visibleRows(), space.folder, false);
    }

    // 在刷新前复制目标 ID，刷新会替换目录模型和列表摘要。
    void navigateToFolder(std::string id) {
        auto& space = spaces[0];
        space.folder = std::move(id);
        space.selected.clear();
        space.trash = false;
        clearSearch();
        refresh();
        // 从搜索结果进入较深的目录时，列表更新会保留旧滚动位置，只在目标超出视口时滚动。
        const auto list = control(foldersBox);
        const auto selectedRow = send(list, LB_GETCURSEL);
        RECT client{}, row{};
        GetClientRect(list, &client);
        if (selectedRow != LB_ERR && send(list, LB_GETITEMRECT, selectedRow, reinterpret_cast<LPARAM>(&row)) != LB_ERR) {
            if (row.top < 0) send(list, LB_SETTOPINDEX, selectedRow);
            else if (row.bottom > client.bottom && row.bottom > row.top)
                send(list, LB_SETTOPINDEX, std::max<LRESULT>(0, selectedRow + 1 - client.bottom / (row.bottom - row.top)));
        }
    }

    void openFolder() {
        if (selectedKind() == "folder") navigateToFolder(spaces[0].selected);
    }

    void edit(std::string kind, bool fresh) {
        auto index = dataIndex();
        auto& space = spaces[index];
        if (!space.vault || kind.empty()) return;
        Entry value;
        if (fresh) { value.kind = kind; value.parent = space.folder; }
        else value = space.vault->detail(space.selected);

        std::vector<Field> fields{{L"标题", wide(value.title)}};
        if (kind != "folder") fields.emplace_back(L"网址", wide(value.url));
        if (kind == "login") {
            fields.emplace_back(L"用户名", wide(value.username));
            fields.emplace_back(L"密码", wide(value.password), true);
        }
        fields.emplace_back(L"备注", wide(value.notes));
        std::vector<std::string> destinations;
        if (index == 0) {
            Field parent(L"所在目录");
            for (const auto& folder : space.directories.all()) if (folder.id != value.id) {
                parent.choices.push_back(std::wstring(std::min(folder.depth, 4) * 2, L' ') + folder.title);
                destinations.push_back(folder.id);
                if (folder.id == value.parent) parent.index = static_cast<int>(destinations.size()) - 1;
            }
            fields.push_back(std::move(parent));
        }
        if (kind == "bookmark" && value.analysis.is_object()) {
            fields.emplace_back(L"AI 整理", analysisText(value.analysis));
            fields.back().report = true;
        }
        if (!value.editable()) {
            // 标题和备注一起放入可滚动正文，超长标题仍可完整阅读和复制。
            Field detail{L"内容", wide(value.title) + L"\r\n\r\n" + wide(value.notes)};
            detail.report = true;
            form(L"条目详情", L"确定", std::span(&detail, 1), FormKind::acknowledge);
            return;
        }
        const wchar_t* title = kind == "folder" ? (fresh ? L"新建目录" : L"编辑目录") :
            kind == "login" ? (fresh ? L"新增密码" : L"编辑密码") : (fresh ? L"新增收藏" : L"编辑收藏");
        bool accepted = form(title, L"保存", fields);
        if (accepted) {
            size_t field = 0;
            value.title = utf8(fields[field++].value);
            if (kind != "folder") value.url = utf8(fields[field++].value);
            if (kind == "login") {
                value.username = utf8(fields[field++].value);
                Secret password(fields[field++].value);
                value.password = password.value;
            }
            value.notes = utf8(fields[field++].value);
            if (index == 0 && fields[field].index >= 0)
                value.parent = destinations.at(static_cast<size_t>(fields[field].index));
            space.selected = space.vault->save(value);
            saved(index);
        }
        if (!value.password.empty()) SecureZeroMemory(value.password.data(), value.password.size());
        for (auto& field : fields) if (field.secret && !field.value.empty())
            SecureZeroMemory(field.value.data(), field.value.size() * sizeof(wchar_t));
    }

    void saved(int index) {
        spaces[index].status = L"已保存到本机";
        if (page != Page::sync && index == dataIndex()) refresh(true);
        else if (page == Page::sync) InvalidateRect(window, nullptr, FALSE);
        if (spaces[index].remote) sync(index);
    }
};

LRESULT CALLBACK mainProc(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        app->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (!app) return DefWindowProcW(window, message, w, l);
    try {
        switch (message) {
        case WM_CREATE: app->initialize(); return 0;
        case activateInstance: return activateClient(window);
        case WM_NCCALCSIZE: return 0;
        case WM_NCPAINT: return 0;
        case WM_NCACTIVATE: return activateFrame(window, w);
        case WM_NCHITTEST: return mainFrameHitTest(window, l, app->side(), app->fonts.dpi);
        case WM_NCMOUSEMOVE: hoverCaptionButton(window, app->hotCaption, captionCommand(w)); break;
        case WM_NCMOUSELEAVE: hoverCaptionButton(window, app->hotCaption, 0); break;
        case WM_NCLBUTTONDOWN: case WM_NCLBUTTONDBLCLK:
            if (pressCaptionButton(window, w, l)) return 0;
            break;
        case WM_SYSCOMMAND:
            if ((w & 0xfff0) == SC_RESTORE) {
                const auto result = DefWindowProcW(window, message, w, l);
                // 等系统完成还原及位图复制，再补画最终位置的控件；WM_SIZE 中的失效区域可能已被复制覆盖。
                RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
                return result;
            }
            break;
        case WM_SIZE: if (w != SIZE_MINIMIZED) app->layout(true); return 0;
        case WM_GETMINMAXINFO: {
            mainWindowLimits(window, *reinterpret_cast<MINMAXINFO*>(l), app->px(minWidth), app->px(minHeight));
            return 0;
        }
        case WM_DPICHANGED: {
            app->setDisplayDpi(LOWORD(w));
            EnumChildWindows(window, [](HWND child, LPARAM l) -> BOOL {
                const auto& fonts = *reinterpret_cast<const Fonts*>(l);
                send(child, WM_SETFONT, reinterpret_cast<WPARAM>(GetDlgCtrlID(child) == searchBox ? fonts.input : fonts.body), FALSE);
                return TRUE;
            }, reinterpret_cast<LPARAM>(&app->fonts));
            const auto* bounds = reinterpret_cast<RECT*>(l);
            SetWindowPos(window, nullptr, bounds->left, bounds->top, bounds->right-bounds->left,
                bounds->bottom-bounds->top, SWP_NOACTIVATE | SWP_NOZORDER);
            // 缩放只变更展示尺寸，后台同步期间不可读取工作线程正在合并的保险库。
            app->sizeLists();
            app->layout(true);
            return 0;
        }
        case WM_PAINT: app->paint(); return 0;
        case WM_PRINTCLIENT: app->background(reinterpret_cast<HDC>(w)); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_COMMAND: app->onCommand(LOWORD(w), HIWORD(w)); return 0;
        case folderTreeInput: return app->onFolderTreeInput(static_cast<UINT>(w), l);
        case WM_DRAWITEM: return app->ownerDraw(*reinterpret_cast<DRAWITEMSTRUCT*>(l));
        // 按钮缓冲区会覆盖整个客户区，原生 BUTTON 的预擦除不应先显示一帧底色。
        case WM_CTLCOLORBTN: return reinterpret_cast<LRESULT>(GetStockObject(NULL_BRUSH));
        case WM_NOTIFY: {
            const auto hdr = reinterpret_cast<NMHDR*>(l);
            if (hdr->idFrom != autoButton || hdr->code != NM_CUSTOMDRAW) break;
            const auto draw = reinterpret_cast<NMCUSTOMDRAW*>(l);
            if (draw->dwDrawStage != CDDS_PREPAINT) break;
            DRAWITEMSTRUCT item{};
            item.CtlID = autoButton;
            item.hwndItem = hdr->hwndFrom;
            item.hDC = draw->hdc;
            item.rcItem = draw->rc;
            if ((draw->uItemState & CDIS_FOCUS) && !(send(item.hwndItem, WM_QUERYUISTATE) & UISF_HIDEFOCUS))
                item.itemState = ODS_FOCUS;
            app->ownerDraw(item);
            return CDRF_SKIPDEFAULT;
        }
        case WM_MEASUREITEM:
            reinterpret_cast<MEASUREITEMSTRUCT*>(l)->itemHeight = app->px(48);
            return TRUE;
        case WM_CTLCOLORLISTBOX: {
            auto surface = app->listSurface(GetDlgCtrlID(reinterpret_cast<HWND>(l)));
            SetBkColor(reinterpret_cast<HDC>(w), surface);
            SetTextColor(reinterpret_cast<HDC>(w), ink);
            SetDCBrushColor(reinterpret_cast<HDC>(w), surface);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        case WM_CTLCOLOREDIT:
            SetTextColor(reinterpret_cast<HDC>(w), ink);
            SetBkColor(reinterpret_cast<HDC>(w), white);
            return reinterpret_cast<LRESULT>(app->theme.input);
        case WM_TIMER:
            if (w == syncTimer) app->tick();
            else if (w == listTimer) app->advanceLists();
            else if (w == navigationTimer) app->advanceNavigation();
            else if (w == folderActionsTimer) app->finishFolderClick();
            return 0;
        case WM_WTSSESSION_CHANGE:
            if (w == WTS_SESSION_LOCK || w == WTS_SESSION_LOGOFF ||
                w == WTS_CONSOLE_DISCONNECT || w == WTS_REMOTE_DISCONNECT) app->lockAll();
            return 0;
        case WM_POWERBROADCAST:
            if (w == PBT_APMSUSPEND) app->lockAll();
            return TRUE;
        case WM_APP + 3: app->webProgress(); return 0;
        case finished: app->complete(); return 0;
        case browserMessage: app->receiveBrowser(); return 0;
#ifdef PBSYNC_UI_CAPTURE
        case WM_APP + 17: return app->capture();
        case WM_APP + 18: return app->observation(w, l);
#endif
        case WM_CLOSE: app->requestClose(); return 0;
        case WM_DESTROY:
            WTSUnRegisterSessionNotification(window);
            PostQuitMessage(0);
            return 0;
        }
    } catch (const Fault& error) {
        if (message == WM_CREATE) {
            MessageBoxW(window, wide(error.what()).c_str(), L"Gsync", MB_OK | MB_ICONERROR);
            return -1;
        }
        app->error(wide(error.what()));
    } catch (const std::exception&) {
        app->error(L"操作未完成，请检查文件或网络。");
    }
    return DefWindowProcW(window, message, w, l);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    if (isBrowserHost()) {
        const wchar_t* local = _wgetenv(L"LOCALAPPDATA");
        if (!local || !*local) return 1;
        try { return runBrowserHost(Path(local) / L"PBsync"); }
        catch (...) { return 1; }
    }
    // 浏览器宿主使用独立的标准输入输出通道。仅桌面启动在访问保险库、注册连接和创建窗口前竞争实例。
    InstanceLock instanceLock;
    switch (instanceLock.enter(L"Local\\GCSA.PBsync.Client.Instance", clientWindowClass, true, activateClient)) {
    case LaunchResult::primary: break;
    case LaunchResult::activated: return 0;
    case LaunchResult::busy: return ERROR_ALREADY_EXISTS;
    case LaunchResult::failed: return 1;
    }
    WindowGraphicsRuntime graphics;
    if (!graphics.ready()) return 1;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_TREEVIEW_CLASSES};
    InitCommonControlsEx(&controls);
    WNDCLASSW cls{};
    cls.lpfnWndProc = mainProc;
    cls.style = CS_DBLCLKS;
    cls.hInstance = instance;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
    cls.lpszClassName = clientWindowClass;
    if (!RegisterClassW(&cls)) return 1;

    App app;
    auto window = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_CONTROLPARENT,
        cls.lpszClassName, L"Gsync", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 1160, 742, nullptr, nullptr, instance, &app);
    if (!window || !prepareMainFrame(window)) return 1;
    // 允许不同完整性级别的重复启动显示窗口；此消息只处理前台激活。
    ChangeWindowMessageFilterEx(window, activateInstance, MSGFLT_ALLOW, nullptr);
    prepareWindow(window);
    ShowWindow(window, show == SW_HIDE ? SW_SHOWNORMAL : show);
    // 系统可以用启动信息覆盖第一次显示请求。
    if (!IsWindowVisible(window)) ShowWindow(window, SW_SHOWNORMAL);
    UpdateWindow(window);
    MSG message{};
    int result;
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        // 主窗使用自绘 BUTTON、LISTBOX，在系统分发 Tab 或方向键前同步提示状态。
        // 鼠标再点已经聚焦的控件时也要撤下键盘标记，焦点本身仍由原生控件持有。
        if (message.message == WM_LBUTTONDOWN)
            send(window, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS));
        else if (message.message == WM_KEYDOWN && (message.wParam == VK_TAB ||
                 (message.wParam >= VK_LEFT && message.wParam <= VK_DOWN)))
            send(window, WM_CHANGEUISTATE, MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS));
        if (!IsDialogMessageW(window, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return result < 0 ? 1 : static_cast<int>(message.wParam);
}
