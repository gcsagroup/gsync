// Windows 原生桌面入口，负责空间解锁、连接和界面状态。
#include "browser_bridge.hpp"
#include "browser_credentials.hpp"
#include "browser_setup.hpp"
#include "windows_hello.hpp"
#include "bookmark_web.hpp"
#include "bookmark_folder_tree.hpp"
#include "library_view.hpp"
#include "password_detail_view.hpp"
#include "login_editor.hpp"
#include "password_generator_panel.hpp"
#include "private_clipboard.hpp"
#include "sidebar_navigation.hpp"
#include "single_instance.hpp"
#include "edit_hint.hpp"
#include "combo_options.hpp"
#include "window_icon.hpp"
#include "vault_landing.hpp"
#include "vault_start_view.hpp"
#include "vault_create_page.hpp"
#include "vault_webdav_page.hpp"
#include "page_transition.hpp"
#include "recovery_key_panel.hpp"
#include "sql_vault.hpp"
#include "remote_vault.hpp"
#include "dav_credentials.hpp"
#include "bookmark_roots.hpp"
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
#ifdef PBSYNC_UI_CAPTURE
// 窗口站隔离了测试剪贴板，但同一登录会话仍共享命名互斥锁。验收版独立持锁，避免唤起日常客户端。
constexpr wchar_t clientInstanceMutex[] = L"Local\\GCSA.PBsync.WindowCheck.Instance";
#else
constexpr wchar_t clientInstanceMutex[] = L"Local\\GCSA.PBsync.Client.Instance";
#endif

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
constexpr UINT fitLoginNotes = WM_APP + 7;
constexpr UINT_PTR syncTimer = 1, listTimer = 2, navigationTimer = 3, folderActionsTimer = 4, landingTimer = 5, copyFieldTimer = 6;
constexpr int minWidth = 980, minHeight = 590;
// 密码库详情区从页首状态下方开始，与收藏夹面板的起点一致。
constexpr int pageHeaderBottom = frameContentTop + 86;

enum Control {
    navBooks = 100, navVault, navSync, searchBox, foldersBox, itemsBox, primaryButton, lockButton,
    trashButton, folderButton, editButton, deleteButton, upButton, downButton, restoreButton,
    revealButton, openFolderButton, connectBooksButton,
    fileButton = 122, detailButton, edgeButton, helloButton, webButton, webCancelButton,
    chromeButton, firefoxButton, createButton, masterBox, backupButton, attachmentButton, saveRecoveryButton = 136, moreEntryButton, unlockEyeButton, generatorTool, aiSettingsButton,
};
constexpr std::array<int, 3> browserButtons{edgeButton, chromeButton, firefoxButton};
constexpr std::array<int, 3> vaultStartButtons{fileButton, createButton, connectBooksButton};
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
    LPCWSTR hint{}; // 静态文案随字段传给原生控件，草稿值只保存在 value 中。
    std::vector<std::wstring> choices;
    int index{};
    bool multiple{}, report{};
    std::vector<int> chosen;
    std::vector<PageIssues> issueGroups;
    Field(std::wstring label, std::wstring value = {}, bool secret = false, LPCWSTR hint = nullptr)
        : label(std::move(label)), value(std::move(value)), secret(secret), hint(hint) {}

    bool expanded() const { return multiple || report || !issueGroups.empty(); }
    int rowHeight() const { return expanded() ? 211 : 66; }
};

// 只读确认与常规编辑表单共用模态宿主。
enum class FormKind { standard, maskedCredentials, acknowledge };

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
    RecoveryKeyPanel* recovery{};
    PasswordGeneratorPanel* generator{};
    bool done{}, accepted{};
    std::vector<HWND> inputs{};
    Fonts fonts{};
    SizedIcon headingIcon{101};
    int hotCaption{};
#ifdef PBSYNC_UI_CAPTURE
    RECT firstShown{};
    bool seenShow{};
    unsigned visibleMoves{}, recoveryContentPaints{};
#endif

    ~Form() { if (window) DestroyWindow(window); }

    int rowsHeight() const {
        if (generator) return PasswordGeneratorPanel::bodyHeight;
        if (recovery) return RecoveryKeyPanel::bodyHeight;
        int total = (notice.empty() ? 0 : noticeHeight) + (modelProfile ? 32 : 0);
        for (const auto& field : fields) total += field.rowHeight();
        return total;
    }

    // 首次以宿主为中心；跨 DPI 拖动采用系统建议的起点，并在目标工作区内一次确定尺寸与位置。
    RECT boundsFor(RECT anchor, HMONITOR display, bool centerOnOwner) const {
        LONG width = fonts.px(recovery ? RecoveryKeyPanel::width : 474);
        LONG height = fonts.px(headerHeight + 15 + rowsHeight() + 12 + footerHeight);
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
    void layoutFields() {
        auto position = [&](int id, HFONT font, int x, int y, int width, int height) {
            HWND handle = GetDlgItem(window, id);
            send(handle, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
            place(handle, fonts.px(x), fonts.px(y), fonts.px(width), fonts.px(height));
        };
        RECT client{};
        GetClientRect(window, &client);
        const int width = MulDiv(client.right, 96, fonts.dpi);
        const int height = MulDiv(client.bottom, 96, fonts.dpi);
        position(SC_CLOSE, fonts.body, width - captionButtonWidth - 1, 1, captionButtonWidth, captionHeight - 1);
        const int right = width - 24, inputWidth = right - 24;
        const int start = headerHeight + 15, footer = height - footerHeight;
        const int naturalRows = rowsHeight();
        const int available = std::clamp(footer - 12 - start, 0, naturalRows);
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
            if (combo) {
                send(inputs[i],CB_SETITEMHEIGHT,0,comboOptionHeight(fonts));
                send(inputs[i],CB_SETITEMHEIGHT,WPARAM(-1),fonts.inputLineHeight+fonts.px(4));
            }
            if (!field.expanded() && !combo)
                send(inputs[i], EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELONG(fonts.px(7), fonts.px(7)));
        }
        if (recovery) recovery->layout(window, fonts, right, start, footer);
        if (generator) generator->layout(window,fonts,right,start,footer);
        position(IDOK, fonts.bodyBold, right-110, footer + 15, 110, 34);
        if (GetDlgItem(window,IDCANCEL)) position(IDCANCEL, fonts.body, right - 224, footer + 15, 104, 34);
    }

    void paint() const {
        PAINTSTRUCT ps{};
        HDC target = BeginPaint(window, &ps);
        {
            ControlPaintBuffer buffer(target,ps.rcPaint);
            drawBackground(buffer.dc(),ps.rcPaint);
        }
        EndPaint(window, &ps);
    }

    // 受保护的模态窗在自己的绘图缓冲中合成脏区，仍使用 Windows 原生窗口管理捕获权限。
    void drawBackground(HDC dc,const RECT& dirty) const {
        RECT client{};
        GetClientRect(window, &client);
        FillRect(dc, &dirty, theme.canvas);
        if (generator) {
            draw(dc,title,{fonts.px(24),fonts.px(frameContentTop-9),client.right-fonts.px(24),fonts.px(headerHeight)},fonts.title,ink);
            generator->paintSample(dc,fonts);
            return;
        }
        const int edge = fonts.px(headerHeight), footer = client.bottom - fonts.px(footerHeight);
        fill(dc, {0, 0, client.right, edge}, tint);
        fill(dc, {0, footer, client.right, client.bottom}, soft);
        fill(dc, {0, edge - 1, client.right, edge}, border);
        fill(dc, {0, footer, client.right, footer + 1}, border);
        const int titleTop = fonts.px(frameContentTop), icon = fonts.px(26);
        auto lock = reinterpret_cast<HICON>(GetClassLongPtrW(window, GCLP_HICON));
        DrawIconEx(dc, fonts.px(24), titleTop, headingIcon.get(lock), icon, icon, 0, nullptr, DI_NORMAL);
        draw(dc, title, {fonts.px(61), titleTop, client.right - fonts.px(24), titleTop + icon}, fonts.brand, ink);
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
        // 测试程序只统计受保护窗口中固定内容的绘制次数，不读取密钥像素或文字。
        if (form->recovery && (message == WM_PAINT || (message == WM_DRAWITEM &&
            (w == RecoveryKeyPanel::warningId || w == RecoveryKeyPanel::labelId || w == RecoveryKeyPanel::valueId))))
            ++form->recoveryContentPaints;
        if (message == WM_APP + 20) return form->recoveryContentPaints;
        // 可绘制的测试桌面与用户共用剪贴板，仅回放操作结果；真实复制另在私有窗口站验证。
        if (message == WM_APP + 21 && form->recovery && !form->done) {
            form->recovery->showCopyResult(window, w != 0);
            return TRUE;
        }
#endif
        switch (message) {
        case WM_UPDATEUISTATE:
            // 系统列表和树控件仍接收 Tab、方向键和选区通知，只屏蔽键盘导航触发的焦点虚线。
            if (LOWORD(w)==UIS_CLEAR && (HIWORD(w)&UISF_HIDEFOCUS)) {
                w=MAKEWPARAM(UIS_CLEAR,HIWORD(w)&~UISF_HIDEFOCUS);
                if (!HIWORD(w)) return 0;
            }
            break;
        case WM_NCCALCSIZE: return 0;
        case WM_NCPAINT: return 0;
        case WM_NCACTIVATE: return activateFrame(window, w, form->hotCaption);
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
            if (const auto& choice=*reinterpret_cast<DRAWITEMSTRUCT*>(l); choice.CtlType==ODT_COMBOBOX) {
                if (choice.itemState & ODS_COMBOBOXEDIT) {
                    RECT area=choice.rcItem;
                    fill(choice.hDC,area,white);
                    area.left+=form->fonts.px(4);
                    draw(choice.hDC,textOf(choice.hwndItem),area,form->fonts.input,ink);
                } else paintComboOption(choice,form->fonts);
                return TRUE;
            }
            if (form->recovery && form->recovery->drawItem(*reinterpret_cast<DRAWITEMSTRUCT*>(l), form->fonts)) return TRUE;
            if (form->generator && form->generator->drawItem(*reinterpret_cast<DRAWITEMSTRUCT*>(l),form->fonts)) return TRUE;
            if (const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(l); item.CtlType == ODT_STATIC) {
                fill(item.hDC, item.rcItem, paper);
                const auto text = textOf(item.hwndItem);
                if (w == noticeId) drawTextBlock(item.hDC, text, item.rcItem, form->fonts.body, ink, DT_WORDBREAK);
                else draw(item.hDC, text, item.rcItem, form->fonts.small, ink);
                return TRUE;
            }
            if (w == SC_CLOSE) {
                paintCaptionButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l), form->hotCaption == SC_CLOSE,
                    false, form->fonts, form->generator ? paper : tint);
                return TRUE;
            }
            break;
        case WM_NOTIFY: {
            // 只接管表单按钮的外观。回车、Esc、空格、焦点及复选状态继续由原生控件处理。
            auto item = reinterpret_cast<NMCUSTOMDRAW*>(l);
            const auto id = item->hdr.idFrom;
            if (form->generator && item->hdr.code==NM_CUSTOMDRAW && id>=PasswordGeneratorPanel::slider &&
                id<=PasswordGeneratorPanel::lastGroup) return form->generator->customDraw(*item,form->fonts);
            if (item->hdr.code != NM_CUSTOMDRAW || item->dwDrawStage != CDDS_PREPAINT) break;
            if (id == IDOK || id == IDCANCEL || id == 650 || id == RecoveryKeyPanel::saveId) {
                const bool primary = id == IDOK, pressed = item->uItemState & CDIS_SELECTED;
                const COLORREF face = primary ? (pressed ? greenDark : green) : pressed ? tint : white;
                fill(item->hdc, item->rc, id == 650 || form->generator ? paper : soft);
                roundBox(item->hdc, item->rc, form->fonts.px(14), face, primary ? face : border);
                draw(item->hdc, textOf(item->hdr.hwndFrom), item->rc,
                    primary ? form->fonts.bodyBold : id == 650 ? form->fonts.small : form->fonts.body,
                    primary ? white : ink, DT_CENTER);
            } else break;
            return CDRF_SKIPDEFAULT;
        }
        case WM_PAINT: form->paint(); return 0;
        case WM_HSCROLL:
            if (form->generator && !form->done && l && GetDlgCtrlID(reinterpret_cast<HWND>(l))==PasswordGeneratorPanel::slider)
                form->generator->scroll(window);
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_CTLCOLORBTN:
            // 复制按钮在离屏缓冲一次画完，阻止原生 BUTTON 先擦出一帧空白背景。
            if (form->recovery && GetDlgCtrlID(reinterpret_cast<HWND>(l)) == RecoveryKeyPanel::copyId)
                return reinterpret_cast<LRESULT>(GetStockObject(NULL_BRUSH));
            break;
        case WM_TIMER:
            if (form->recovery && w == RecoveryKeyPanel::copyTimer) {
                form->recovery->finishCopy(window);
                return 0;
            }
            break;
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
        if (message==WM_COMMAND && form->generator && !form->done && HIWORD(w)==BN_CLICKED &&
            form->generator->click(window,LOWORD(w))) return 0;
        if (message == WM_COMMAND && form->recovery && HIWORD(w) == BN_CLICKED &&
            (LOWORD(w) == RecoveryKeyPanel::copyId || LOWORD(w) == RecoveryKeyPanel::saveId)) {
            if (!form->done) {
                if (LOWORD(w) == RecoveryKeyPanel::copyId) form->recovery->copy(window);
                else form->recovery->save(window, form->done);
            }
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
            if (form->done) return 0;
            bool ok = LOWORD(w) == IDOK;
            if (ok && form->generator && form->generator->value().empty()) return 0;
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
            if (form->recovery) form->recovery->clear(window);
            if (form->generator && !ok) form->generator->discard(window);
            form->accepted = ok;
            form->done = true;
            // 锁屏等同步通知可能在 GetMessage 内分派。唤醒嵌套循环，空闲时也要立即撤下预览。
            PostMessageW(window,WM_NULL,0,0);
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
                input = child(window, L"EDIT", field.value.c_str(), children | WS_BORDER | ES_MULTILINE | ES_READONLY | WS_VSCROLL,
                    500 + static_cast<int>(i), fonts.input);
            } else if (modelProfile && i == 2) {
                input = child(window, L"COMBOBOX", nullptr,
                              children | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 502, fonts.input);
                send(input, CB_LIMITTEXT, 512);
                SetWindowTextW(input, field.value.c_str());
                child(window, L"BUTTON", L"获取模型", children, 651, fonts.body);
                child(window, L"STATIC", L"", WS_CHILD | SS_LEFT, 652, fonts.small);
            } else if (field.choices.empty()) {
                input = child(window, L"EDIT", field.value.c_str(),
                    children | WS_BORDER | ES_AUTOHSCROLL | (field.secret ? ES_PASSWORD : 0), 500 + static_cast<int>(i), fonts.input);
                if (field.hint) setEditHint(input,field.hint);
                send(input, EM_LIMITTEXT, field.secret ? 4096 : 32768);
            } else {
                input = child(window, L"COMBOBOX", nullptr, children | comboOptionsStyle,
                    500 + static_cast<int>(i), fonts.input);
                for (const auto& choice : field.choices) send(input, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(choice.c_str()));
                send(input, CB_SETCURSEL, field.index);
            }
            if (!field.multiple && field.issueGroups.empty()) SetWindowTheme(input,L"",L"");
            inputs.push_back(input);
        }
        if (recovery) recovery->create(window, fonts);
        child(window, L"BUTTON", button.c_str(), children | BS_DEFPUSHBUTTON, IDOK, fonts.bodyBold);
        if (generator) generator->create(window,fonts);
        else if (kind != FormKind::acknowledge) child(window, L"BUTTON", L"取消", children | BS_PUSHBUTTON, IDCANCEL, fonts.body);
        child(window, L"BUTTON", L"关闭", WS_CHILD | BS_OWNERDRAW, SC_CLOSE, fonts.body);
        send(window,WM_UPDATEUISTATE,MAKEWPARAM(UIS_SET,UISF_HIDEFOCUS));
        layoutFields();
        // 用户主动打开的生成预览与编辑器使用相同的显示策略，恢复密钥等私有弹窗仍单独保护。
        if (!generator && (kind != FormKind::maskedCredentials || recovery))
            SetWindowDisplayAffinity(window, WDA_EXCLUDEFROMCAPTURE);
        auto previousFocus = GetFocus();
        // 禁用宿主即可隔离输入。只显示已经排好的表单，开关弹窗时宿主内容保持原有亮度。
        EnableWindow(owner, FALSE);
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
        if (query) query->cancelled = true;
        // 先恢复宿主再销毁模态窗口，避免系统在两者之间短暂激活另一个应用。
        EnableWindow(owner, TRUE);
        DestroyWindow(window);
        if (GetActiveWindow() == owner && IsChild(owner, previousFocus) && IsWindowVisible(previousFocus) && IsWindowEnabled(previousFocus))
            SetFocus(previousFocus);
        return accepted;
    }
};

struct Space {
    std::shared_ptr<Vault> vault;
    std::wstring status;
    std::string folder, selected;
    // 折叠状态仅属于本次解锁会话，锁定时随空间释放，不写入书签或同步数据。
    BookmarkFolderTree directories;
    bool trash{};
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
        // 只记住上次成功打开的位置，口令只取自当前输入或 Windows Hello。
        const auto last = root / L"last-location";
        std::error_code locationError;
        if (std::filesystem::file_size(last, locationError) <= 131072 && !locationError) {
            try {
                auto bytes = readFile(last);
                recent = wide(std::string(bytes.begin(), bytes.end()));
            } catch (const Fault&) { recent.clear(); }
        }
        try {
            browser = std::make_unique<BrowserBridge>(window, root);
            browserSetup = std::make_unique<BrowserSetup>(root);
        }
        catch (const Fault&) { browser = nullptr; }
        for (auto [id, title] : std::initializer_list<std::pair<int, LPCWSTR>>{
            {navBooks, L"收藏夹"}, {navVault, L"密码库"}, {navSync, SyncView::title},
            {SC_MINIMIZE, L"最小化"}, {SC_MAXIMIZE, L"最大化"}, {SC_CLOSE, L"关闭"},
            {unlockEyeButton, L"显示解锁凭据"}, {primaryButton, L"新增收藏"}, {lockButton, L"锁定"}, {trashButton, L"回收站"},
            {folderButton, L"新建目录"}, {editButton, L"编辑"}, {deleteButton, L"移到回收站"},
            {upButton, L"上移"}, {downButton, L"下移"}, {restoreButton, L"恢复条目"},
            {revealButton, L"显示密码"}, {openFolderButton, L"打开目录"},
            {helloButton, L"启用 Windows Hello"}, {fileButton, L"打开保险库"}, {createButton, L"新建保险库"},
            {connectBooksButton, L"连接 WebDAV"}, {detailButton, L"查看"},
            {attachmentButton,L"附件"}, {moreEntryButton,L"更多操作"}, {generatorTool,L"密码生成器"}, {webButton, L"网页工具…"}, {webCancelButton, L"取消网页任务"},
            // 可见按钮的创建次序同时决定 Tab 顺序，与管理页从上到下、从左到右的操作次序一致。
            {edgeButton, L"连接 Edge"}, {chromeButton, L"连接 Chrome"}, {firefoxButton, L"连接 Firefox"},
            {backupButton,L"备份或恢复保险库"}, {saveRecoveryButton, L"保存恢复密钥"}, {aiSettingsButton, L"AI 模型与 API"}
        }) controls.emplace(id, child(window, L"BUTTON", title, children | BS_OWNERDRAW, id, fonts.body));
        loginEditor.install(window,fonts,controls);
        constexpr std::array fieldActions{L"复制网站",L"复制用户名",L"复制密码",L"复制备注",L"打开网址"};
        for (size_t i=0;i<fieldActions.size();++i) {
            int id=PasswordDetailView::copyWebsite+static_cast<int>(i);
            controls.emplace(id,child(window,L"BUTTON",fieldActions[i],children|BS_OWNERDRAW,id,fonts.body));
        }
        // 仅解锁页保留原有的眼睛提示。密码库图标直接使用原生按钮名称提供读屏语义。
        HWND tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
            CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, window, nullptr, GetModuleHandleW(nullptr), nullptr);
        TOOLINFOW tool{};
        tool.cbSize=sizeof(tool); tool.hwnd=window;
        tool.uFlags=TTF_IDISHWND|TTF_SUBCLASS;
        tool.uId=reinterpret_cast<UINT_PTR>(control(unlockEyeButton)); tool.lpszText=LPSTR_TEXTCALLBACKW;
        send(tips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));

        controls.emplace(searchBox, child(window, L"EDIT", nullptr, children | ES_AUTOHSCROLL, searchBox, fonts.input));
        controls.emplace(masterBox, child(window, L"EDIT", nullptr, children | ES_PASSWORD | ES_AUTOHSCROLL, masterBox, fonts.input));
        // 原生 Tab 顺序由子窗口顺序决定，凭据框后应依次到达显隐、解锁以及其他可见入口。
        SetWindowPos(control(masterBox), control(SC_CLOSE), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(control(fileButton), control(SC_CLOSE), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        unlockMask=static_cast<wchar_t>(send(control(masterBox),EM_GETPASSWORDCHAR));
        setEditHint(control(masterBox), L"请输入主密码或恢复密钥");
        send(control(masterBox), EM_LIMITTEXT, 16384);
        createPage.install(window,fonts);
        for (int id : VaultCreatePage::ids) controls.emplace(id,GetDlgItem(window,id));
        davPage.install(window,fonts);
        for (int role : VaultWebDavPage::roles)
            controls.emplace(davPage.panel.controlId(role),davPage.panel.widget(window,role));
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
        SetFocus(control(recent.empty() ? fileButton : masterBox));
    }

    int px(int value) const { return fonts.px(value); }
    // 两个视图共用一次解锁。首屏及锁定过渡均不保留工作区导航或其命中区域。
    bool onLanding() const { return locking || !spaces[0].vault; }
    bool choosingVault() const { return onLanding() && landingLocation().empty(); }
    int side() const { return onLanding() || davPage.active ? 0 : px(208); }
    int header(int offset = 0) const { return px(pageHeaderBottom + offset); }
    int middle() const { return px(page == Page::bookmarks ? 192 : 310); }
    int dataIndex() const { return page == Page::passwords ? 1 : 0; }
    // 标题按钮与父窗使用同一底色，切页或弹窗时不会留下独立的色块。
    COLORREF canvasColor() const { return onLanding() || davPage.active ? VaultLanding::canvas : page == Page::passwords ? paper : libraryGround; }
    HWND control(int id) const { return controls.at(id); }
    VaultLanding landing;
    VaultStartView startView;
    VaultCreatePage createPage;
    VaultWebDavPage davPage;
    int activeLandingButton{};
    bool animateLanding{};

    void finishLandingProgress() {
        if (!activeLandingButton) return;
        KillTimer(window, landingTimer);
        activeLandingButton = 0;
        animateLanding = false;
    }
    SyncView syncView;
    LibraryView library;
    PasswordDetailView passwordDetail;
    LoginEditor loginEditor;
    int copiedField{};
    void clearCopyFeedback() {
        if (!copiedField) return;
        KillTimer(window,copyFieldTimer);
        InvalidateRect(control(copiedField),nullptr,FALSE);
        copiedField=0;
    }
    bool entryMenuOpen{};

    void layout(bool redrawChildren = false) {
        if (controls.empty()) return;
#ifdef PBSYNC_UI_CAPTURE
        ++layoutCount;
#endif
        RECT previousFrame = frame;
        GetClientRect(window, &frame);
        const auto canvas = canvasColor();
        const bool backgroundChanged = !EqualRect(&frame, &previousFrame) || canvas != previousCanvas;
        previousCanvas = canvas;
        const int edge = frame.right - px(26);
        const int left = side() + px(25);
        const int center = side() + middle();
        const auto& space = spaces[dataIndex()];
        const bool folderSelected = page == Page::bookmarks && !space.trash &&
                                    !space.selected.empty() && selectedKind() == "folder";
        if (folderActionsDue && (!folderSelected || !space.vault || locking)) cancelFolderActionsDelay();
        // 两次点击之间保留原工具栏及列表高度，已显示的编辑等操作始终作用于当前选中项。
        const bool showActions = !space.selected.empty() && (!folderActionsDue || IsWindowVisible(control(editButton)));
        // 新旧页面共用同一组原生子窗口；先收集变更，再一次提交移动、显示和隐藏。
        struct Placement { HWND child; int x,y,width,height; UINT flags; };
        std::vector<Placement> placements;
        std::set<int> visible;
        auto pos = [&](int id, int x, int y, int width, int height) {
            visible.insert(id);
            HWND handle = control(id);
            RECT prior{};
            GetWindowRect(handle,&prior);
            MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&prior),2);
            width=std::max(0,width);
            height=std::max(0,height);
            const RECT next{x,y,x+width,y+height};
            if (!EqualRect(&prior,&next) || !(GetWindowLongPtrW(handle,GWL_STYLE)&WS_VISIBLE))
                placements.push_back({handle,x,y,width,height,SWP_SHOWWINDOW});
        };
        auto placeAction = [&](int id, RECT r) { pos(id, r.left, r.top, r.right - r.left, r.bottom - r.top); };

        const bool maximized = IsZoomed(window) != FALSE;
        layoutCaptionButtons(frame.right, fonts, placeAction);
        if (!locking && !createPage.active && !davPage.active) {
            if (onLanding()) pos(generatorTool,px(168),px(19),px(128),px(38));
            else {
                const bool hasHello=page!=Page::sync && !recent.empty() && !isRemoteLocation();
                pos(generatorTool,px(13),frame.bottom-px(hasHello ? 104 : 58),side()-px(26),px(38));
            }
        }
        const auto maximizeLabel = maximized ? L"还原" : L"最大化";
        if (textOf(control(SC_MAXIMIZE)) != maximizeLabel) SetWindowTextW(control(SC_MAXIMIZE), maximizeLabel);
        if (!onLanding() && !davPage.active) {
            for (auto [id, tab] : navigationPages) {
                const int top = px(SidebarSelection::rowTop(tab));
                pos(id, px(13), top, side() - px(26), px(SidebarSelection::rowBottom(tab)) - top);
            }
        }

        if (davPage.active) {
            auto& panel=davPage.panel;
            panel.layout(window,fonts,panel.bounds(frame,fonts),pos);
        } else if (createPage.active) {
            createPage.panel.layout(window,fonts,createPage.bounds(frame,fonts),pos);
        } else if (choosingVault()) {
            startView.arrange(frame, fonts, !space.status.empty());
            if (!locking) {
                for (size_t i = 0; i < vaultStartButtons.size(); ++i)
                    placeAction(vaultStartButtons[i], startView.cards[i]);
            }
        } else if (onLanding()) {
            const bool hello = chosenFile.empty() && sessionKeys[dataIndex()];
            HDC dc=GetDC(window);
            const int pathWidth=dc ? measureText(dc,landingLocation(),0,fonts.small).cx : frame.right;
            if (dc) ReleaseDC(window,dc);
            landing.arrange(frame,fonts,hello,pathWidth);
            if (!locking) {
                RECT edit=landing.password;
                edit.left+=px(12); edit.right=landing.eye.left-px(2);
                edit.top+=(edit.bottom-edit.top-fonts.inputLineHeight)/2;
                edit.bottom=edit.top+fonts.inputLineHeight;
                placeAction(masterBox,edit);
                placeAction(primaryButton,landing.primary);
                placeAction(unlockEyeButton,landing.eye);
                if(hello) placeAction(helloButton,landing.hello);
                placeAction(fileButton,landing.openFile);
                placeAction(createButton,landing.alternatives[0]);
                placeAction(connectBooksButton,landing.alternatives[1]);
            }
        } else if (page == Page::sync) {
            syncView.arrange({left, px(frameContentTop), edge, frame.bottom - px(12)}, fonts);
            placeAction(connectBooksButton, syncView.connect);
            placeAction(backupButton, syncView.backup);
            placeAction(saveRecoveryButton, syncView.recovery);
            pos(aiSettingsButton, edge - px(145), px(frameContentTop + 3), px(145), px(34));
            for (size_t i = 0; i < browserButtons.size(); ++i) placeAction(browserButtons[i], syncView.pair[i]);
        } else {
            library.arrange(frame, side(), center, fonts, showActions, space.trash,page==Page::passwords);
            placeAction(searchBox, library.edit);
            placeAction(primaryButton, library.add);
            placeAction(lockButton, library.lock);
            const bool hasHello = !recent.empty() && !isRemoteLocation();
            const int lastTool = frame.bottom - px(58);
            if (hasHello) pos(helloButton, px(13), lastTool, side() - px(26), px(38));

            if (page == Page::bookmarks) {
                placeAction(trashButton, library.trash);
                if (!space.trash) placeAction(webRunning ? webCancelButton : webButton, library.tools);
                placeAction(foldersBox, library.directory);
                if (!space.trash) placeAction(folderButton, library.newFolder);
                if (!rows.empty() || itemList.active()) placeAction(itemsBox, library.items);
            } else {
                passwordDetail.arrange(center, frame.right, px(frameContentTop), frame.bottom, fonts, space.trash);
                pos(trashButton, center - px(105), header() + px(16), px(91), px(30));
                if (!rows.empty() || itemList.active())
                    pos(itemsBox, side() + px(13), header() + px(54), middle() - px(25),
                        (space.status.empty() ? frame.bottom-px(10) : library.status.top)-header()-px(54));
            }

            if (page==Page::passwords && loginEditor.active) {
                loginEditor.layout({center,px(frameContentTop),frame.right,frame.bottom},fonts,placeAction);
            } else if (showActions) {
                if (space.trash) {
                    pos(restoreButton, center + px(23), frame.bottom - px(66), px(111), px(34));
                } else if (page == Page::bookmarks) {
                    int x = center + px(16);
                    auto action = [&](int id, int width) {
                        pos(id, x, frame.bottom - px(66), px(width), px(34));
                        x += px(width + 4);
                    };
                    if (folderSelected && !folderActionsDue) action(openFolderButton, 88);
                    action(editButton, 62); action(attachmentButton,58);
                    action(upButton, 58);
                    action(downButton, 58);
                    pos(deleteButton, library.panel.right - px(124), frame.bottom - px(66), px(108), px(34));
                } else {
                    placeAction(selectedEditable() ? editButton : detailButton, passwordDetail.edit);
                    placeAction(moreEntryButton, passwordDetail.more);
                    if (passwordDetail.hasPassword) placeAction(revealButton, passwordDetail.eye);
                    if (selected) passwordDetail.placeFields(*selected,placeAction);
                }
            }
        }
        for (auto [id, handle] : controls) {
            if (!visible.contains(id) && (GetWindowLongPtrW(handle,GWL_STYLE)&WS_VISIBLE))
                placements.push_back({handle,0,0,0,0,SWP_HIDEWINDOW | SWP_NOSIZE | SWP_NOMOVE});
            bool enabled = !busy || id == lockButton || id == webCancelButton || isCaptionButton(id);
            if (loginEditor.active && !isCaptionButton(id) && id!=lockButton && id!=generatorTool) {
                enabled=enabled && id>=LoginEditor::title && id<=LoginEditor::message &&
                    (!loginEditor.pending || id==LoginEditor::save || id==LoginEditor::cancel || id==LoginEditor::message);
            }
            if (std::ranges::find(browserButtons, id) != browserButtons.end())
                enabled = enabled && browserSetup && spaces[0].vault && !locking;
            if (id == aiSettingsButton) enabled = enabled && spaces[0].vault && !locking;
            EnableWindow(handle, enabled);
        }
        if (!placements.empty()) {
            constexpr UINT flags = SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOREDRAW | SWP_NOCOPYBITS;
            auto batch = BeginDeferWindowPos(static_cast<int>(placements.size()));
            for (const auto& p : placements) {
                if (!batch) break;
                batch = DeferWindowPos(batch,p.child,nullptr,p.x,p.y,p.width,p.height,flags|p.flags);
            }
            // 无法分配批次时仍落到同一目标布局，结束后按最终可见性统一重绘。
            if (!batch || !EndDeferWindowPos(batch))
                for (const auto& p : placements)
                    SetWindowPos(p.child,nullptr,p.x,p.y,p.width,p.height,flags|p.flags);
        }
        // 批量定位后 EDIT 才具有最终行宽，缩放或打开已有备注也要按新的折行结果适配。
        if (loginEditor.active && loginEditor.fitNotes(control(LoginEditor::notes)))
            PostMessageW(window,fitLoginNotes,0,0);
        InvalidateRect(window, nullptr, FALSE);
        // 入口页之间保留相同按钮。系统从最小化还原时可能沿用相同尺寸，此时也要补画所有可见子窗口。
        if (redrawChildren || backgroundChanged || !placements.empty()) {
            for (int id : visible) InvalidateRect(control(id), nullptr, FALSE);
        }
    }

    void refresh(bool animate = false) {
        const auto& space = spaces[dataIndex()];
        const bool opened = space.vault && !locking;
        updateLists(animate);
        auto label = [&](int id, LPCWSTR text) {
            const HWND handle = control(id);
            if (id != activeLandingButton && textOf(handle) != text) SetWindowTextW(handle, text);
        };
        label(primaryButton, !opened ? (locking ? L"正在锁定…" : L"解锁") : page == Page::bookmarks ? L"＋ 新增收藏" : L"新增密码");
        label(fileButton, onLanding() && !choosingVault() ? VaultLanding::changeFileLabel : L"打开保险库");
        label(createButton,L"新建保险库");
        label(VaultSetupPanel::createSubmit,L"创建保险库");
        label(connectBooksButton,L"连接 WebDAV");
        label(trashButton, space.trash ? L"返回条目" : L"回收站");
        label(revealButton, reveal ? L"隐藏密码" : L"显示密码");
        label(helloButton, !opened ? L"用 Windows Hello 解锁" :
            sessionKeys[dataIndex()] ? L"关闭 Windows Hello" : L"启用 Windows Hello");
        layout();
        // 先在同一批布局中撤下离场列表，再清除其原生行。提前清空会让旧页短暂显示空目录。
        // 返回时从当前保险库重建；锁定时同一次刷新内清除两个控件保存的摘要。
        if (!opened || page != Page::bookmarks) folderList.update(control(foldersBox), {}, {}, false);
        if (!opened || page == Page::sync) itemList.update(control(itemsBox), {}, {}, false);
    }

    void paint() {
#ifdef PBSYNC_UI_CAPTURE
        ++paintCount;
#endif
        PAINTSTRUCT ps{};
        auto dc = BeginPaint(window, &ps);
        // 输入框和按钮的局部刷新只合成脏区，避免悬停或切换焦点时重新提交整张背景。
        if (!IsRectEmpty(&ps.rcPaint)) {
            ControlPaintBuffer buffer(dc,ps.rcPaint);
            drawPage(buffer.dc());
        }
        EndPaint(window, &ps);
    }

    // 所有主窗口页面共用左上角品牌标识，切换解锁状态时保持位置一致。
    void drawBrand(HDC dc) const {
        DrawIconEx(dc, px(19), px(19), brandIcon.get(), px(38), px(38), 0, nullptr, DI_NORMAL);
        draw(dc, L"Gsync", {px(65), px(17), px(185), px(59)}, fonts.brand, ink);
    }

    void drawPage(HDC dc) {
        fill(dc, frame, canvasColor());
        if (davPage.active) {
            drawBrand(dc);
            auto& panel=davPage.panel;
            panel.paint(dc,panel.bounds(frame,fonts),fonts,davPage.title());
            return;
        }
        if (onLanding()) {
            drawBrand(dc);
            const std::wstring_view status = activeLandingButton ? std::wstring_view{} : spaces[dataIndex()].status;
            if (createPage.active) createPage.panel.paint(dc,createPage.bounds(frame,fonts),fonts,L"新建保险库");
            else if (choosingVault()) startView.paint(dc, fonts, status, locking);
            else landing.paint(dc, fonts, landingLocation(), chosenFile.empty() && isRemoteLocation(),
                               status, locking);
            return;
        }
        fill(dc, {0, 0, side(), frame.bottom}, libraryRail);
        drawBrand(dc);

        const auto& space = spaces[dataIndex()];
        const auto title = page == Page::bookmarks ? L"收藏夹" : page == Page::passwords ? L"密码库" : SyncView::title;
        int left = side() + px(26), right = frame.right - px(26);
        draw(dc, title, {left, px(frameContentTop), right, px(frameContentTop + 40)}, fonts.title, ink);

        if (page == Page::sync) {
            std::array<SyncView::BrowserRow, 3> browsers;
            for (size_t i = 0; i < browsers.size(); ++i) {
                browsers[i] = {browserTargets[i].name, browserSetup ? std::wstring_view(browserSetup->status(i)) : L"本机连接不可用"};
            }
            auto path = compactLocation(dc, recent, syncView.location.right - syncView.location.left, fonts.small);
            syncView.paint(dc, fonts, isRemoteLocation(), path, browsers, space.status);
            return;
        }

        // 资料库可见就表示已经解锁。两页都只绘制具体操作反馈，状态变化不移动列表和按钮。
        if (!space.status.empty()) draw(dc, space.status, library.status, fonts.small, secondary);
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
            fill(dc,{split+1,px(frameContentTop),frame.right,frame.bottom},white);
            fill(dc, {split, px(frameContentTop), split+1, frame.bottom}, border);
            draw(dc, space.trash ? L"回收站" : L"登录条目", {left, header()+px(11), split-px(110), header()+px(51)}, fonts.small, secondary);
            if (rows.empty()) draw(dc, space.trash ? L"回收站为空" : L"没有匹配的条目", {left, header()+px(57), split, header()+px(97)}, fonts.body, secondary);
            if (loginEditor.active) {
                loginEditor.paint(dc,fonts);
                return;
            }
            if (!selected) {
                draw(dc, L"选择条目查看详情", {split + px(25), header() + px(31), right, header() + px(75)}, fonts.body, secondary);
                return;
            }
            passwordDetail.paint(dc, fonts, *selected, reveal,space.trash);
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
    void drawNavigation(const DRAWITEMSTRUCT& item, Page tab) const {
        const HDC dc = item.hDC;
        RECT face = item.rcItem;
        face.bottom = face.top + px(SidebarSelection::faceHeight);
        fill(dc, item.rcItem, libraryRail);
        RECT highlight = face;
        OffsetRect(&highlight, 0, selection.pixelTop(fonts.dpi) - px(SidebarSelection::rowTop(tab)));
        if (highlight.top < item.rcItem.bottom && highlight.bottom > item.rcItem.top) {
            roundBox(dc, highlight, px(15), librarySelection, librarySelection);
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
        const bool rail = id == helloButton;
        const auto surface = rail ? libraryRail : onPanel ? white : bookmarks ? libraryGround : paper;
        const auto dc = item.hDC;
        const auto r = item.rcItem;
        if (id>=PasswordDetailView::copyWebsite && id<=PasswordDetailView::openWebsite) {
            passwordDetail.paintAction(item,fonts,selected ? &*selected : nullptr,copiedField);
            return;
        }
        if (id>=LoginEditor::generate && id<=LoginEditor::eye) {
            loginEditor.paintAction(item,fonts);
            return;
        }
        fill(dc, r, surface);
        const auto tone = disabled ? secondary : main ? white : id == deleteButton ? RGB(153, 65, 48) : ink;
        const bool subtle = id == lockButton || id == folderButton;
        const auto face = disabled ? soft : main ? (pressed ? greenDark : green) : pressed ? tint : subtle ? white : surface;
        if (face != surface) roundBox(dc, r, px(16), face, face);
        if (rail) {
            // 整行只保留名称和尾部操作，给完整的 Windows Hello 名称留出与字体缩放相适配的宽度。
            draw(dc, L"Windows Hello", {px(13), r.top, r.right - px(42), r.bottom}, fonts.small, tone);
            drawToggle(dc, r, fonts, L"", static_cast<bool>(sessionKeys[dataIndex()]), disabled);
            return;
        }
        if (page==Page::passwords && (main || id==lockButton || id==editButton || id==detailButton ||
                                      id==moreEntryButton || id==revealButton)) {
            const bool inRow=id==revealButton;
            const auto background=main ? face : pressed || (inRow && reveal) ? tint : white;
            fill(dc,r,id==lockButton ? libraryRail : main ? paper : white);
            if (main || pressed || (inRow && reveal))
                roundBox(dc,r,px(14),background,background);
            const auto stroke=disabled ? secondary : main ? white : greenDark;
            if (inRow || id==detailButton) drawPasswordEye(dc,r,fonts,inRow && reveal,stroke);
            else {
                const auto icon=main ? PasswordIcon::add : id==editButton ? PasswordIcon::edit :
                                id==lockButton ? PasswordIcon::lock : PasswordIcon::more;
                drawPasswordIcon(dc,r,fonts,icon,stroke);
            }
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
        if (id==generatorTool) {
            const auto face=onLanding() ? VaultLanding::canvas : libraryRail;
            const auto tone=(item.itemState&ODS_DISABLED) ? secondary : greenDark;
            fill(dc,r,face);
            if (item.itemState&ODS_SELECTED) roundBox(dc,r,px(14),tint,tint);
            if (onLanding()) fill(dc,{0,px(10),1,r.bottom-px(10)},border);
            drawPasswordIcon(dc,{px(9),r.top,px(39),r.bottom},fonts,PasswordIcon::dice,tone);
            draw(dc,L"密码生成器",{px(46),r.top,r.right,r.bottom},fonts.small,tone);
            return TRUE;
        }
        if (activeLandingButton && id == activeLandingButton) {
            const float angle = animateLanding ? static_cast<float>(GetTickCount64() % 1200) * 0.3f : -90.0f;
            // 解锁只显示圆弧；原生按钮仍以「解锁中」向辅助功能报告状态。
            const bool primary=id==primaryButton || id==VaultSetupPanel::createSubmit || id==VaultWebDavPage::submit;
            const auto visibleLabel = (primary || id==fileButton) ? std::wstring{} : textOf(item.hwndItem);
            VaultLanding::paintBusyButton(dc,r,fonts,visibleLabel,angle,primary,primary ? white : VaultLanding::canvas);
            return TRUE;
        }
        if (createPage.active && createPage.panel.drawItem(item,fonts)) return TRUE;
        if (davPage.active && davPage.panel.drawItem(item,fonts)) return TRUE;
        const auto nav = navigationPage(id);
        if (isCaptionButton(id)) {
            const bool maximized = IsZoomed(window) != FALSE;
            paintCaptionButton(item, hotCaption == id, maximized, fonts,
                canvasColor());
        } else if (nav) {
            drawNavigation(item, *nav);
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
        } else if (id==fileButton && onLanding() && !choosingVault()) {
            fill(dc,r,white);
            const bool pressed = (item.itemState & ODS_SELECTED) != 0;
            const auto tone = item.itemState & ODS_DISABLED ? secondary : pressed ? greenDark : green;
            if (pressed) roundBox(dc,r,px(10),tint,tint);
            RECT icon{r.left+px(5),r.top,r.left+px(23),r.bottom};
            drawSelectionIcon(dc,icon,SelectionIcon::folder,false,tone);
            draw(dc,textOf(item.hwndItem),{icon.right+px(4),r.top,r.right,r.bottom},fonts.small,tone);
        } else if (auto button = std::ranges::find(vaultStartButtons, id); onLanding() && button != vaultStartButtons.end()) {
            using Style = VaultStartView::CardStyle;
            const auto style = choosingVault() ? (startView.stacked ? Style::row : Style::tile) : Style::shortcut;
            VaultStartView::paintChoice(item, fonts, VaultStartView::choices[button-vaultStartButtons.begin()], style, canvasColor());
        } else if (onLanding() && (id==unlockEyeButton || id==helloButton)) {
            fill(dc,r,white);
            if (item.itemState & ODS_SELECTED) roundBox(dc,r,px(12),tint,tint);
            if (id==unlockEyeButton) drawPasswordEye(dc,r,fonts,unlockRevealed,green);
            else draw(dc,textOf(item.hwndItem),r,fonts.small,green,DT_CENTER);
        } else if (!onLanding() && !davPage.active && page != Page::sync) {
            drawLibraryAction(item);
        } else if (id == backupButton || id == saveRecoveryButton) {
            SyncView::paintTool(item, fonts, id == saveRecoveryButton, canvasColor());
        } else {
            bool strong = id==VaultWebDavPage::submit || (onLanding() ? (id == primaryButton || id==VaultSetupPanel::createSubmit) : id == connectBooksButton);
            bool disabled = (item.itemState & ODS_DISABLED) != 0;
            fill(dc, r, id == connectBooksButton ? SyncView::vaultSurface : white);
            COLORREF background = strong ? green : white;
            COLORREF foreground = strong ? white : ink;
            if (disabled) { background = soft; foreground = secondary; }
            if ((item.itemState & ODS_SELECTED) && !disabled) background = strong ? greenDark : tint;
            roundBox(dc, r, px(15), background, strong ? background : border);
            const bool pair = std::ranges::find(browserButtons, id) != browserButtons.end();
            draw(dc, pair ? L"连接…" : textOf(item.hwndItem), r, strong ? fonts.bodyBold : fonts.body, foreground, DT_CENTER);
        }
        return TRUE;
    }

#ifdef PBSYNC_UI_CAPTURE
    // 仅供隔离的窗口验收进程观测重排、重绘、同步完成次数和行位移，不返回任何条目内容。
    unsigned layoutCount{}, paintCount{};
    LRESULT observation(WPARAM metric, LPARAM index) const {
        if (metric == 0) return layoutCount;
        if (metric == 1) return paintCount;
        if (metric == 2) return 0;
        if (metric == 3) return busy;
        auto row = itemList.at(static_cast<size_t>(index));
        return row ? itemList.offset(*row, 1000) : 0;
    }
    // 验收程序复用当前窗口的 GDI 绘制。无交互桌面的 WinRM 会话也能对照设计稿。
    LRESULT capture() {
        const auto* directory = _wgetenv(L"PBSYNC_QA_SCREENSHOT_DIR");
        if (!directory || frame.right <= 0 || frame.bottom <= 0 || reveal || createPage.active || davPage.active) return 0;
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
        drawPage(dc);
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

    // 眼睛只改变当前输入框的遮罩，保留选区和草稿；空框继续遮罩下一次输入。
    void setUnlockRevealed(bool show) {
        if (unlockRevealed==show) return;
        auto edit=control(masterBox);
        if (show && !GetWindowTextLengthW(edit)) return;
        unlockRevealed=show;
        send(edit,EM_SETPASSWORDCHAR,show ? 0 : unlockMask);
        InvalidateRect(edit,nullptr,TRUE);
        SetWindowTextW(control(unlockEyeButton),show ? L"隐藏解锁凭据" : L"显示解锁凭据");
        InvalidateRect(control(unlockEyeButton),nullptr,FALSE);
    }

    // 失活和最小化可能分别到达。只撤销明文显示，不清空正在编辑的草稿。
    void maskVisiblePasswords() {
        setUnlockRevealed(false);
        if (davPage.active) davPage.mask(window);
        else if (createPage.active) createPage.mask(window);
        else if (loginEditor.revealed) loginEditor.mask(window,false);
        else hideDetailPassword();
    }

    void onCommand(int id, int notification) {
        if (id==generatorTool && notification==BN_CLICKED) {
            // 工具只依赖入口自身的布局与启用状态；桌面合成器是否正在展示宿主不决定生成能力。
            if (!busy && !modal && !locking && (GetWindowLongPtrW(control(id),GWL_STYLE)&WS_VISIBLE) && IsWindowEnabled(control(id)))
                showPasswordGenerator(PasswordGeneratorPanel::Mode::standalone);
            return;
        }
        if (id == masterBox && notification == EN_CHANGE) {
            // 清空凭据后恢复遮罩，以免下次输入意外显示明文。
            bool populated=GetWindowTextLengthW(control(masterBox))>0;
            if (!populated) setUnlockRevealed(false);
            if (populated && !busy && onLanding() && !spaces[dataIndex()].status.empty()) {
                spaces[dataIndex()].status.clear();
                InvalidateRect(window, &landing.credentialLabel, FALSE);
            }
            return;
        }
        if (isCaptionButton(id) && notification == BN_CLICKED) {
            PostMessageW(window, WM_SYSCOMMAND, id == SC_MAXIMIZE && IsZoomed(window) ? SC_RESTORE : id, 0);
            return;
        }
        if (davPage.active) {
            if (!busy && !modal) handleDavCommand(id,notification);
            return;
        }
        if (createPage.active) {
            if (!busy && !modal && !createPage.picking) handleCreateCommand(id,notification);
            return;
        }
        if (loginEditor.active && id!=lockButton) {
            if (id>=LoginEditor::title && id<=LoginEditor::notes && notification==EN_CHANGE) {
                if (id==LoginEditor::notes && loginEditor.fitNotes(control(id)))
                    PostMessageW(window,fitLoginNotes,0,0);
                // 删除最后一个字符时结束本次明文查看，下次输入从遮罩开始。
                if (id==LoginEditor::password && loginEditor.revealed && !GetWindowTextLengthW(control(id)))
                    loginEditor.mask(window,false);
                if (!loginEditor.pending && GetWindowTextLengthW(control(LoginEditor::message)))
                    SetWindowTextW(control(LoginEditor::message),L"");
            } else if (!busy && !modal && notification==BN_CLICKED) handleLoginEditor(id);
            return;
        }
        if (id == IDOK && GetFocus() == control(masterBox)) id = primaryButton;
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
        if (busy) return;
        if (auto next = navigationPage(id)) {
            if (!onLanding() && *next != page) {
                PageTransition transition(window, true, PageTransition::Content::workspace);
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
            else if (!landingLocation().empty()) {
                auto password = textOf(control(masterBox));
                SetWindowTextW(control(masterBox), L"");
                if (password.empty()) { SetFocus(control(masterBox)); break; }
                auto master = std::make_shared<Secret>(password);
                if (chosenFile.empty() && isRemoteLocation()) connect(index, master);
                else openLocal(index, Path(landingLocation()), master, false);
            }
            break;
        case backupButton: backup(index); break;
        case attachmentButton: manageAttachments(index); break;
        case moreEntryButton: showEntryMenu(); break;
        case PasswordDetailView::copyWebsite: case PasswordDetailView::copyUsername:
        case PasswordDetailView::copyPassword: case PasswordDetailView::copyNotes: case PasswordDetailView::openWebsite:
            handleLoginField(id);
            break;
        case saveRecoveryButton: verifyRecoveryPassword(index); break;
        case unlockEyeButton:
            if (onLanding() && !landingLocation().empty()) {
                setUnlockRevealed(!unlockRevealed);
                SetFocus(control(masterBox));
            }
            break;
        case fileButton: chooseFile(index); break;
        case createButton:
            if (onLanding() && !modal) {
                PageTransition transition(window);
                resetUnlockInput();
                createPage.active=true;
                layout();
                SetFocus(control(500));
            }
            break;
        case helloButton: useHello(index); break;
        case lockButton: lockAll(); break;
        case connectBooksButton: connect(0); break;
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
            if (*chosen=="next-page") { readDirectory(true); filterItems(false); layout(); return; }
            auto row = std::ranges::find(rows, *chosen, &Entry::id);
            if (row == rows.end()) return;
            // 原生双击通常紧随选中通知。同一条目的第二次通知只打开它，保留宿主已经显示的详情。
            if (notification == LBN_SELCHANGE || space.selected != *chosen) {
                space.selected = *chosen;
                clearDetail();
                cancelFolderActionsDelay();
                if (notification == LBN_SELCHANGE && itemPointerClick && page == Page::bookmarks &&
                    !space.trash && row->kind == "folder" && !IsWindowVisible(control(openFolderButton))) {
                    const UINT interval = GetDoubleClickTime();
                    folderActionsDue = GetTickCount64() + interval;
                    if (!SetTimer(window, folderActionsTimer, interval, nullptr)) folderActionsDue = 0;
                }
                updateDetail();
                layout();
            }
            if (notification == LBN_DBLCLK && !space.trash) {
                if (row->kind == "folder") openFolder();
                else edit(row->kind, false);
            }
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
            if (page == Page::passwords && space.vault && !space.trash && selected && passwordDetail.hasPassword) {
                if (reveal) hideDetailPassword();
                else {
                    selected->password = space.vault->detail(space.selected).password;
                    reveal = true;
                    SetWindowTextW(control(revealButton), L"隐藏密码");
                    InvalidateRect(window, &passwordDetail.rows.back(), FALSE);
                }
            }
            break;
        }
    }

    void receiveBrowser() {
        if (!browser) return;
        bool changed = false, applied = false;
        browser->receive([&](std::string_view channel, bool enroll) {
            if (closing || !spaces[0].vault || locking) throw Fault("请先解锁保险库。");
            if (busy || modal || davPage.active) throw Fault("Gsync 正在处理，请稍后再试。");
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
            if (command.starts_with("credential.")) {
                if (channel.empty() || !spaces[1].vault) throw Fault("请从已配对的浏览器访问密码。");
                const auto origin = credentialOrigin(request.at("url").get<std::string>());
                if (origin.empty()) throw Fault("只支持 HTTPS 网站凭据。");
                const auto installation = request.at("installationId").get<std::string>();
                const auto grant = std::make_pair(std::string(channel) + "/" + installation,origin);
                if (!credentialGrants.contains(grant)) {
                    if (request.value("automatic",false)) throw Fault("此次解锁尚未授权网站自动填充。");
                    auto notice = wide(std::string(channel) + " 请求访问 " + origin + " 的网站账号。授权持续到本次锁定。");
                    if (!form(L"授权网站凭据", L"允许", {}, FormKind::standard, std::move(notice)) || !spaces[1].vault)
                        throw Fault("未获网站凭据授权。");
                    credentialGrants.insert(grant);
                }
                return browserCredential(*spaces[1].vault,request,origin);
            }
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
    }

    // 列表动画只刷新显示状态。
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
        const bool changingPage=result.views[0] || (result.remoteStep && davPage.panel.step!=*result.remoteStep);
        PageTransition transition(window,changingPage && !closing && !locking && pendingGeneration==lockGeneration);
        finishLandingProgress();
        busy = false;
        const bool wasOnLanding = onLanding();
        bool presentKey = false;
        std::wstring recoveryError;
        auto& space = spaces[pendingIndex];
        std::wstring webReport;
        std::optional<AIBatch> ai;
        std::vector<Entry> aiFolders;
        std::vector<PageIssues> issueGroups;
        webRunning = false;
        if (pendingGeneration == lockGeneration && !locking) {
            webReport = std::move(result.report);
            if (!operationCancelled) ai = std::move(result.ai);
            aiFolders = std::move(result.aiFolders);
            issueGroups = std::move(result.issueGroups);
            presentKey = result.showRecovery;
            if (checkingRecovery && !presentKey) recoveryError = result.status;
            if (result.views[0]) {
                if (createPage.active) createPage.clear(window);
                if (davPage.active) clearDavPage();
                spaces = {};
                credentialGrants.clear();
                if (!result.quickUnlock) sessionKeys = {};
                spaces[0].vault = std::move(result.views[0]);
                spaces[1].vault = std::move(result.views[1]);
                clearChosenFile();
                recent = std::move(result.location);
                auto location = utf8(recent);
                try { writeAtomic(root / L"last-location", Bytes(location.begin(), location.end())); }
                catch (const std::exception&) {
                    if (!result.status.empty()) result.status += L"。";
                    result.status += L"未能保存最近位置";
                }
                spaces[1-pendingIndex].status = result.status;
                if (browserSetup) browserSetup->reset();
            }
            if (result.sessionKey) sessionKeys.fill(result.sessionKey);
            // 成功且没有附加反馈时清空旧状态，避免重试成功后仍显示上一次的错误。
            if (davPage.active) {
                if (result.remoteStep) {
                    davUnlockMaster.reset();
                    if (davPage.panel.step!=*result.remoteStep) davPage.show(window,*result.remoteStep);
                }
                SetWindowTextW(control(VaultWebDavPage::submit),davPage.action());
                const bool notice=result.remoteStep==SetupStep::server;
                davPage.panel.setFeedback(window,-1,result.status.c_str(),!notice);
            } else if (createPage.active) createPage.panel.setFeedback(window,0,result.status.c_str());
            else space.status = std::move(result.status);
        }
        checkingRecovery = false;
        result = {};
        if (locking) lockAll();
        else {
            refresh();
            // 等控件恢复可用再交还键盘焦点：失败可重输，成功可直接搜索。
            if (davPage.active && !closing && GetForegroundWindow()==window)
                SetFocus(davPage.field(window,davPage.panel.firstField()));
            else if (wasOnLanding && !closing && GetForegroundWindow() == window)
                SetFocus(control(createPage.active ? 500 : onLanding() ? (landingLocation().empty() ? fileButton : masterBox) : searchBox));
        }
        transition.finish();
        if (closing) { DestroyWindow(window); return; }
        if (presentKey) showRecoveryKey();
        else if (!recoveryError.empty()) error(std::move(recoveryError));
        else if (ai && space.vault) showAI(std::move(*ai), aiFolders);
        else if (!webReport.empty()) {
            std::vector<Field> fields{{L"逐项结果", std::move(webReport)}};
            fields[0].report = true;
            if (!issueGroups.empty()) {
                fields.emplace_back(L"缺失资源明细");
                fields.back().issueGroups = std::move(issueGroups);
            }
            form(L"网页工具", L"完成", fields);
        }
    }

    void webProgress() {
        if (!webRunning || locking || !spaces[0].vault) return;
        spaces[0].status = L"正在处理网页 · " + std::to_wstring(++webDone) + L" / " + std::to_wstring(webTotal);
        if (page == Page::bookmarks) InvalidateRect(window, &library.status, FALSE);
    }

    void requestClose() {
        loginEditor.close(window);
        operationCancelled = true;
        if (!busy) DestroyWindow(window);
        else {
            closing = true;
            ShowWindow(window, SW_HIDE);
        }
    }

    void lockAll() {
        PageTransition::hideOnLock(window);
        loginEditor.close(window);
        if (entryMenuOpen) EndMenu();
        if (davPage.active) clearDavPage();
        if (createPage.active) createPage.clear(window);
        clearChosenFile();
        finishLandingProgress();
        ++lockGeneration;
        operationCancelled = true;
        // 后台提示可能叠在编辑框上。锁屏时从最内层取消到宿主，清空每一层口令输入。
        for (HWND dialog = activeForm ? activeForm->window : nullptr; dialog && dialog != window; ) {
            HWND owner = GetWindow(dialog, GW_OWNER);
            send(dialog, WM_COMMAND, IDCANCEL);
            dialog = owner;
        }
        page = Page::bookmarks;
        selection.select(page, GetTickCount64(), false);
        clearSearch();
        spaces = {};
        locking = false;
        credentialGrants.clear();
        SetWindowTextW(control(masterBox), L"");
        if (browserSetup) browserSetup->reset();
        clearDetail();
        refresh();
        SetFocus(control(recent.empty()?fileButton:masterBox));
    }

    void error(std::wstring message) {
        if (loginEditor.active) {
            SetWindowTextW(control(LoginEditor::message),message.c_str());
            return;
        }
        if (davPage.active) {
            davPage.panel.setFeedback(window,-1,message.c_str());
            layout();
            return;
        }
        if (createPage.active) {
            createPage.panel.setFeedback(window,0,message.c_str());
            layout();
            return;
        }
        spaces[dataIndex()].status = message;
        if(onLanding()) layout();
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
        std::wstring status;
        std::shared_ptr<SessionUnlockKey> sessionKey{};
        std::wstring report{};
        std::vector<PageIssues> issueGroups{};
        std::array<std::shared_ptr<Vault>, 2> views{};
        std::wstring location{};
        bool quickUnlock{}, showRecovery{};
        std::optional<SetupStep> remoteStep{};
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
    // 从最近远端库解锁时复用刚输入的口令，返回或锁屏时与草稿同时释放。
    std::shared_ptr<Secret> davUnlockMaster;
    Page page = Page::bookmarks;
    SidebarSelection selection;
    COLORREF previousCanvas = CLR_INVALID;

    void repaintNavigation() {
        for (const auto& entry : navigationPages) InvalidateRect(control(entry.first), nullptr, FALSE);
        if (!selection.moving()) KillTimer(window, navigationTimer);
    }
    std::array<Space, 2> spaces;
    std::array<std::shared_ptr<SessionUnlockKey>, 2> sessionKeys;
    std::unordered_map<int, HWND> controls;
    Path root;
    std::wstring recent, chosenFile;
    bool checkingRecovery{}, unlockRevealed{};
    wchar_t unlockMask{};

    // 选择文件只是本次输入的目标。验证成功前不覆盖最近位置，也不向其他会话提供密钥。
    const std::wstring& landingLocation() const { return chosenFile.empty() ? recent : chosenFile; }

    void resetUnlockInput() {
        setUnlockRevealed(false);
        SetWindowTextW(control(masterBox), L"");
    }

    void clearChosenFile() {
        resetUnlockInput();
        chosenFile.clear();
    }
    std::set<std::pair<std::string,std::string>> credentialGrants;
    std::unique_ptr<BrowserBridge> browser;
    std::unique_ptr<BrowserSetup> browserSetup;
    RECT frame{};
    // 仅缓存当前空间的列表摘要，搜索期间不重复遍历修订或重建目录，锁定时一并清空。
    std::vector<Entry> listedEntries;
    bool moreDirectory{}, globalEntries{};
    int64_t directoryGeneration{-1};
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
    std::optional<Entry> selected;
    bool busy{}, modal{}, reveal{}, closing{}, locking{};
    bool webRunning{};
    size_t webDone{}, webTotal{};
    std::atomic_bool operationCancelled{false};
    unsigned long long lockGeneration{}, pendingGeneration{};
    int pendingIndex{};
    std::thread worker;
    Form* activeForm{};
    Result result;

    bool isRemoteLocation() const { return recent.starts_with(L"https://") || recent.starts_with(L"http://"); }

    // 菜单运行自己的消息循环；返回后核对锁定代次、页签和条目，再走原有的附件或删除确认流程。
    void showEntryMenu() {
        if (entryMenuOpen || page != Page::passwords || !selected || spaces[1].trash) return;
        const auto generation = lockGeneration;
        const auto target = selected->id;
        HMENU menu = CreatePopupMenu();
        if (!menu) throw Fault("无法打开条目菜单。");
        AppendMenuW(menu, MF_STRING, attachmentButton, L"附件…");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, deleteButton, L"移到回收站…");
        RECT anchor{};
        GetWindowRect(control(moreEntryButton), &anchor);
        entryMenuOpen = true;
        const int action = TrackPopupMenuEx(menu, TPM_RIGHTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
            anchor.right, anchor.bottom, window, nullptr);
        entryMenuOpen = false;
        DestroyMenu(menu);
        if (page == Page::passwords && generation == lockGeneration && selected && selected->id == target &&
            !spaces[1].trash && (action == attachmentButton || action == deleteButton)) onCommand(action, BN_CLICKED);
    }

    void clearPassword() {
        if (selected) {
            SecureZeroMemory(selected->password.data(), selected->password.size());
            selected->password.clear();
        }
    }
    // 详情栏只在主动查看期间持有明文；切换条目、窗口失活或最小化时擦除并重绘为圆点。
    void hideDetailPassword() {
        if (!reveal) return;
        clearPassword();
        reveal = false;
        SetWindowTextW(control(revealButton), L"显示密码");
        InvalidateRect(window,&passwordDetail.rows.back(),FALSE);
    }
    void clearDetail() {
        clearCopyFeedback();
        passwordDetail.websiteTarget.clear();
        passwordDetail.hasPassword=false;
        hideDetailPassword();
        selected.reset();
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
        passwordDetail.websiteTarget=loginWebsite(selected->url);
        passwordDetail.hasPassword=selected->kind=="login" && !selected->password.empty();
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
        sizeLists();
        rows.clear(); listedEntries.clear(); clearDetail();
        if (page == Page::sync || !space.vault || locking) {
            KillTimer(window, listTimer);
            return;
        }
        setEditHint(control(searchBox), index == 0 ? L"搜索收藏夹" : L"搜索密码库");
        moreDirectory = false;
        globalEntries = false;
        BOOL motion = FALSE;
        if (animate) SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &motion, 0);
        if (index == 0) {
            space.directories.rebuild(space.vault->folders());
            if (const auto* current = space.directories.find(space.folder)) space.directories.reveal(*current);
            else space.folder = bookmarkToolbar;
            folderList.update(control(foldersBox), space.directories.visibleRows(), space.folder, motion);
        }

        filterItems(motion);
        if ((folderList.active() || itemList.active()) && !SetTimer(window, listTimer, 16, nullptr)) advanceLists(true);
    }

    // 多取一行判定是否还有下一页。继续读取时沿用末条排序键，搜索才切换为全库摘要。
    void readDirectory(bool append) {
        auto& space=spaces[0];
        auto store=space.vault->storage();
        auto generation=store->generation();
        // 外部设备可能重新排序当前目录，旧游标只能续读创建它的快照。
        const bool continuing=append && generation==directoryGeneration;
        PageAfter after;
        if (continuing && !listedEntries.empty()) { after.order=listedEntries.back().order; after.id=listedEntries.back().id; }
        auto pageRows=space.vault->directory(space.folder,after,65);
        if(store->generation()!=generation) throw Fault("读取期间保险库已变化，请刷新目录。");
        if(!continuing) listedEntries.clear();
        directoryGeneration=generation;
        moreDirectory=pageRows.size()>64;
        if (moreDirectory) pageRows.pop_back();
        listedEntries.insert(listedEntries.end(),pageRows.begin(),pageRows.end());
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
        if (index==0 && !space.trash && !searching) {
            if (globalEntries || listedEntries.empty()) readDirectory(false);
            globalEntries=false;
        } else if (!globalEntries) {
            listedEntries=space.vault->entries(space.trash);
            globalEntries=true; moreDirectory=false;
        }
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
        if (moreDirectory) items.push_back({"next-page","",L"显示更多收藏",{}});
        itemList.update(control(itemsBox), std::move(items), current == rows.end() ? std::nullopt : std::optional(current->id), animate);
        if (page == Page::passwords && (!selected || selected->id != space.selected)) {
            clearDetail();
            updateDetail();
            SetWindowTextW(control(revealButton), L"显示密码");
        }
    }

    // 编辑与确认共用模态会话，锁屏会取消正在显示的窗口并使本次返回值失效。
    bool form(std::wstring title, std::wstring button, std::span<Field> fields,
              FormKind kind = FormKind::standard, std::wstring notice = {}, RecoveryKeyPanel* recovery = nullptr,
              PasswordGeneratorPanel* generator = nullptr, const AISettings* modelProfile = nullptr) {
        const bool previouslyModal = modal;
        auto* previousForm = activeForm;
        modal = true;
        auto generation = lockGeneration;
        Form form{previousForm ? previousForm->window : window, nullptr, theme, std::move(title), std::move(button),
            fields, kind, std::move(notice), recovery, generator};
        form.modelProfile = modelProfile;
        activeForm = &form;
        try {
            auto accepted = form.show();
            activeForm = previousForm;
            modal = previouslyModal;
            return accepted && generation == lockGeneration;
        } catch (...) { activeForm = previousForm; modal = previouslyModal; throw; }
    }

    void webTools() {
        std::vector<Entry> entries;
        auto pages = spaces[0].vault->bookmarkURLs(&entries);

        std::vector<Field> fields{{L"操作", {}}, {L"点选一个或多个网址", {}}};
        fields[0].choices = {L"检测有效性", L"保存为 Markdown", L"保存为 PDF", L"保存为 HTML", L"AI 整理", L"AI 模型与 API"};
        fields[1].multiple = true;
        for (auto& entry : pages) fields[1].choices.push_back(wide(entry.title + " · " + entry.url));
        if (!form(L"网页工具", L"开始", fields)) return;

        if (fields[0].index==5) { aiSettings(); return; }
        std::vector<BookmarkURL> selectedPages;
        for (int index : fields[1].chosen) selectedPages.push_back(std::move(pages.at(index)));
        if (fields[0].index == 4) {
            startAI(selectedPages, std::move(entries));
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
            auto item = SHBrowseForFolderW(&choice);
            modal = false;
            wchar_t path[MAX_PATH]{};
            bool valid = item && SHGetPathFromIDListW(item, path);
            CoTaskMemFree(item);
            if (SUCCEEDED(com)) CoUninitialize();
            if (!valid || generation != lockGeneration) return;
            GUID id{}; wchar_t guid[40]{};
            if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, guid, 40)) throw Fault("无法创建导出目录");
            folder = Path(path) / (L"Gsync-" + std::wstring(guid + 1, 8));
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
        while (form(L"AI 模型与 API", reading ? L"读取全文" : L"保存", fields, FormKind::standard, {}, nullptr, nullptr, &profile)) {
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

    void startAI(const std::vector<BookmarkURL>& checked, std::vector<Entry> entries) {
        const auto& space = spaces[0];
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
        if (byID.contains(currentFolder)) {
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
                  entries = std::move(entries)]() mutable {
            Result outcome{};
            outcome.ai = analyzeBookmarks(items, folderList, config, operationCancelled,
                                          [this] { PostMessageW(window, WM_APP + 3, 0, 0); });
            outcome.aiFolders = std::move(entries);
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

    // 原生选择器返回后再次核对锁屏代次，目标路径只能由用户本次选择确定。
    Path outputPath(bool save,bool vault,bool overwrite) {
        wchar_t path[32768]{};
        OPENFILENAMEW dialog{}; dialog.lStructSize=sizeof(dialog); dialog.hwndOwner=window;
        dialog.lpstrFile=path; dialog.nMaxFile=static_cast<DWORD>(std::size(path));
        dialog.lpstrFilter=vault?L"Gsync 保险库 (*.pbsync)\0*.pbsync\0":L"所有文件\0*.*\0";
        dialog.lpstrDefExt=vault?L"pbsync":nullptr;
        dialog.Flags=OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|(save?(overwrite?OFN_OVERWRITEPROMPT:0):OFN_FILEMUSTEXIST);
        const auto epoch=lockGeneration;
        modal=true;
        const bool ok=(save?GetSaveFileNameW(&dialog):GetOpenFileNameW(&dialog))!=FALSE;
        modal=false;
        return ok && epoch==lockGeneration?Path(path):Path{};
    }
    void backup(int index) {
        auto view=spaces[index].vault;
        if(!view) return;
        std::vector<Field> fields{{L"操作",{}},{L"目标保险库主密码",{},true,L"请设置主密码"},{L"再次输入主密码",{},true,L"请再次输入主密码"}};
        fields[0].choices={L"导出当前保险库的完整备份",L"把当前打开的备份恢复到新文件"};
        auto local=std::dynamic_pointer_cast<SqlVault>(view->storage());
        if(local) fields[0].choices.push_back(L"把当前打开的备份恢复到空 WebDAV 目录");
        if(!form(L"备份与恢复",L"选择目标",fields,FormKind::maskedCredentials)) return;
        if(fields[1].value.empty() || fields[1].value!=fields[2].value) throw Fault("两次输入的主密码须相同且非空。");
        const bool replace=fields[0].index==0;
        auto secret=std::make_shared<Secret>(fields[1].value);
        if(fields[0].index==2) {
            std::vector<Field> server{{L"目标 WebDAV 地址",{},false,davAddressHint},{L"用户名",{},false,L"请输入用户名"},{L"WebDAV 访问密码",{},true,L"请输入密码"}};
            if(!form(L"恢复到空 WebDAV 目录",L"恢复",server,FormKind::maskedCredentials)) return;
            auto address=server[0].value;
            auto access=std::make_shared<DavCredentials>();
            access->user=server[1].value; access->password=std::move(server[2].value);
            begin(index,[local,address,access,secret]{
                restoreRemoteVault(vaultWebDAV(address,access->user,access->password),secret->value,*local);
                Result result{}; result.status=L"已恢复到 WebDAV"; return result;
            });
            return;
        }
        auto target=outputPath(true,true,replace);
        if(target.empty()) return;
        begin(index,[this,view,target,secret,replace]{
            SqlVault::backup(*view->storage(),target,secret->value,replace);
            if(!replace) return openedStore(SqlVault::open(target,secret->value),target.wstring());
            Result result{}; result.status=L"完整备份已校验并保存"; return result;
        });
    }
    void manageAttachments(int index) {
        auto view=spaces[index].vault;
        auto item=spaces[index].selected;
        if(!view || item.empty()) return;
        auto parts=view->attachments(item);
        std::vector<Field> fields{{L"操作",{}},{L"附件",{}}};
        fields[0].choices={L"添加附件"};
        if(!parts.empty()) {
            fields[0].choices.push_back(L"替换所选附件"); fields[0].choices.push_back(L"导出所选附件");
            for(const auto& part:parts) fields[1].choices.push_back(wide(part.at("name").get<std::string>()));
        } else fields.pop_back();
        if(!form(L"条目附件",L"选择文件",fields)) return;
        int action=fields[0].index;
        std::string id=action?parts.at(fields[1].index).at("id").get<std::string>():"";
        auto path=outputPath(action==2,false,true);
        if(path.empty()) return;
        begin(index,[view,item,id,action,path]{
            if(action==2) writeAtomic(path,view->attachment(item,id));
            else {
                if(std::filesystem::file_size(path)>10*1024*1024) throw Fault("单个附件不能超过 10 MiB。");
                view->attach(item,id,utf8(path.filename().wstring()),readFile(path));
            }
            Result result{}; result.status=L"附件已保存"; return result;
        });
    }

    // 草稿只属于新建页。返回时保留原来选定的库，失败保留填写内容，成功由后台完成回调切页。
    void handleCreateCommand(int id,int notification) {
        auto& panel=createPage.panel;
        if ((id==IDCANCEL || id==panel.createBack) && notification==BN_CLICKED) {
            PageTransition transition(window);
            createPage.clear(window);
            refresh();
            SetFocus(control(createButton));
            return;
        }
        if (id==500 && notification==BN_CLICKED) {
            const auto generation=lockGeneration;
            auto path=createPage.chooseLocation(window);
            if (path && createPage.active && generation==lockGeneration) {
                createPage.path=std::move(*path);
                SetDlgItemTextW(window,500,createPage.path.c_str());
                if (panel.errorField==0) panel.setFeedback(window,-1,L"");
            }
            return;
        }
        if ((id==IDOK || id==panel.createSubmit) && notification==BN_CLICKED) {
            if (!panel.validate(window,!createPage.path.empty())) return;
            panel.setFeedback(window,-1,L"");
            createPage.mask(window);
            auto password=textOf(control(501));
            openLocal(dataIndex(),Path(createPage.path),std::make_shared<Secret>(password),true);
            return;
        }
        panel.handleField(window,id,notification);
    }

    void chooseFile(int index) {
        wchar_t selectedFile[32768]{};
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = window;
        dialog.lpstrFilter = L"Gsync 保险库 (*.pbsync)\0*.pbsync\0";
        dialog.lpstrDefExt = L"pbsync";
        dialog.lpstrFile = selectedFile;
        dialog.nMaxFile = static_cast<DWORD>(std::size(selectedFile));
        dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        modal = true;
        const auto generation = lockGeneration;
        const bool accepted = GetOpenFileNameW(&dialog) != FALSE;
        modal = false;
        if (!accepted || lockGeneration != generation) return;
        PageTransition transition(window,onLanding());
        // 选定文件和最近位置共用解锁页，切换文件时清空旧草稿并恢复遮罩。
        if (onLanding()) {
            chosenFile = selectedFile;
            resetUnlockInput();
            spaces[index].status.clear();
            refresh();
            SetFocus(control(masterBox));
            return;
        }
        std::array<Field,1> fields{Field{L"主密码或恢复密钥", {}, true,L"请输入主密码或恢复密钥"}};
        transition.finish();
        if (!form(L"打开保险库",L"打开",fields,FormKind::maskedCredentials)) return;
        auto secret = std::make_shared<Secret>(fields[0].value);
        openLocal(index, Path(selectedFile), secret, false);
    }

    // 两个页面在同一后台操作成功后一起切换。错误口令不会覆盖最近位置。
    Result openedStore(const std::shared_ptr<RevisionStore>& store, std::wstring location, bool created=false) const {
        Result outcome{};
        outcome.views = {Vault::view(store, root, true), Vault::view(store, root, false)};
        outcome.location = std::move(location);
        outcome.showRecovery = created;
        return outcome;
    }

    // 补存只验证当前库主密码，工作线程返回权限结果，不把密钥塞进状态文字。
    void verifyRecoveryPassword(int index) {
        auto view=spaces[index].vault;
        if (!view) return;
        std::array<Field,1> fields{Field{L"保险库主密码",L"",true,L"请输入主密码"}};
        if (!form(L"保存恢复密钥",L"验证",fields,FormKind::maskedCredentials)) return;
        auto secret=std::make_shared<Secret>(fields[0].value);
        checkingRecovery=true;
        begin(index,[view,secret]{
            view->storage()->verifyMasterPassword(secret->value);
            Result result{};
            result.showRecovery=true;
            return result;
        });
    }

    // 创建或复验结果仍属于当前解锁代次时展示。只读字段位于受保护的窗口中，不写日志或最近位置。
    void showRecoveryKey() {
        RecoveryKeySource source{wide(spaces[0].vault->storage()->name()), recent, isRemoteLocation()};
        RecoveryKeyPanel panel(std::move(source), recoveryKeyText(spaces[0].vault->storage()->recoveryKey()));
        form(L"保存恢复密钥", L"我已保存", {}, FormKind::acknowledge, {}, &panel);
    }

    void openLocal(int index, Path file, std::shared_ptr<Secret> secret, bool create) {
        begin(index, [this, file = std::move(file), secret, create] {
            auto store = create ? SqlVault::create(file, secret->value) : SqlVault::unlock(file, secret->value);
            return openedStore(store, file.wstring(), create);
        }, create ? VaultSetupPanel::createSubmit : choosingVault() ? fileButton : primaryButton);
    }

    void useHello(int index) {
        auto file = Path(recent);
        if (!spaces[index].vault) {
            auto quick = sessionKeys[index];
            if (!quick) return;
            begin(index, [this, quick, owner = window, file] {
                Result outcome{};
                quick->withVerifiedKey(owner, [&](const Bytes& key) {
                    auto material = base64(key);
                    struct Wipe { std::string& s; ~Wipe() { SecureZeroMemory(s.data(), s.size()); } } wipe{material};
                    outcome = openedStore(SqlVault::open(file, material, true), file.wstring());
                }, &operationCancelled);
                outcome.quickUnlock = true;
                return outcome;
            }, primaryButton);
            return;
        }
        if (sessionKeys[index]) {
            sessionKeys = {};
            spaces[index].status = L"已关闭 Windows Hello 解锁";
            refresh();
            return;
        }
        std::vector<Field> fields{{L"主密码 · 仅在本次运行期间启用", {}, true,L"请输入主密码"}};
        if (!form(L"启用 Windows Hello", L"验证并启用", fields, FormKind::maskedCredentials)) return;
        auto secret = std::make_shared<Secret>(fields[0].value);
        begin(index, [this, owner = window, file, secret] {
            auto vault = SqlVault::open(file, secret->value);
            if (!verifyWindowsHello(owner, L"为本次 Gsync 运行启用 Windows Hello 解锁", &operationCancelled)) {
                throw Fault("Windows Hello 不可用或验证已取消。请检查 Windows 11 的登录选项。");
            }
            auto key = std::make_shared<SessionUnlockKey>(vault->recoveryKey());
            return Result{L"已启用 Windows Hello · 本次运行有效", key};
        });
    }

    void clearDavPage() {
        davPage.clear(window);
        davUnlockMaster.reset();
    }

    // 首页、最近位置和管理页共用连接页。已保存服务器凭据的远端解锁继续使用原按钮。
    void connect(int index, std::shared_ptr<Secret> master = {}) {
        const auto address=isRemoteLocation() ? recent : std::wstring{};
        if (master) {
            if (auto access=rememberedAccess(address)) {
                begin(index,[this,address,access,master]{ return openDavStore(address,*access,*master); },primaryButton);
                return;
            }
        }
        PageTransition transition(window);
        resetUnlockInput();
        davUnlockMaster=std::move(master);
        davPage.open(window,address,bool(davUnlockMaster));
        layout();
        SetFocus(davPage.field(window,0));
    }

    void handleDavCommand(int id,int notification) {
        auto& panel=davPage.panel;
        if ((id==IDCANCEL || id==VaultWebDavPage::back) && notification==BN_CLICKED) {
            PageTransition transition(window);
            if (!panel.serverFields()) {
                davPage.show(window,SetupStep::server);
                layout();
                SetFocus(davPage.field(window,0));
                return;
            }
            const bool fromUnlock=davPage.reconnect;
            clearDavPage();
            refresh();
            SetFocus(control(fromUnlock ? masterBox : connectBooksButton));
            return;
        }
        if ((id==IDOK || id==VaultWebDavPage::submit) && notification==BN_CLICKED) {
            if (!panel.validate(window)) return;
            davPage.mask(window);
            panel.setFeedback(window,-1,L"");
            const auto address=textOf(davPage.field(window,0));
            auto access=std::make_shared<DavCredentials>();
            access->user=textOf(davPage.field(window,1));
            access->password=textOf(davPage.field(window,2));
            const auto step=panel.step;
            // 从最近位置带来的解锁凭据只用于原地址。编辑地址或连接空目录时必须重新输入。
            auto master=address==recent ? davUnlockMaster : nullptr;
            if (step!=SetupStep::server) {
                auto value=textOf(davPage.field(window,panel.firstField()));
                master=std::make_shared<Secret>(value);
            }
            // 入口取自当前会话；已打开本地库时不进入首页的新建流程。
            const bool fromHome=onLanding();
            begin(dataIndex(),[this,address,access,master,step,fromHome] {
                if (step==SetupStep::unlock) return openDavStore(address,*access,*master);
                Result next{};
                if (step==SetupStep::remoteCreate) {
                    try {
                        if (inspectWebDAV(address,access->user,access->password,true)) throw RemoteVaultExists();
                        auto store=openRemoteVault(vaultWebDAV(address,access->user,access->password),master->value,true);
                        return openedStore(store,address,true);
                    } catch (const RemoteVaultExists&) {
                        next.remoteStep=SetupStep::unlock;
                        next.status=L"此目录已有保险库，请输入原主密码或恢复密钥。";
                        return next;
                    }
                }
                const bool exists=inspectWebDAV(address,access->user,access->password,fromHome);
                if (!exists) {
                    // 首页探测到空目录就进入主密码表单，提交表单时才写入远端。
                    next.remoteStep=fromHome ? SetupStep::remoteCreate : SetupStep::server;
                    if (!fromHome) next.status=L"已连接，此目录中没有保险库。";
                    return next;
                }
                next.remoteStep=SetupStep::unlock;
                if (master) {
                    try { return openDavStore(address,*access,*master); }
                    catch (const KeyRejected&) { next.status=L"无法解锁，请核对主密码或恢复密钥。"; }
                }
                return next;
            },VaultWebDavPage::submit);
            return;
        }
        panel.handleField(window,id-VaultSetupPanel::remoteOffset,notification);
    }

    // 已有库只走解锁；服务器密码只交给传输层，主密码或恢复密钥只交给加密层。
    Result openDavStore(const std::wstring& address,const DavCredentials& access,const Secret& master) {
        auto transport=vaultWebDAV(address,access.user,access.password);
        return openedStore(openRemoteVault(std::move(transport),master.value,false),address);
    }

    void begin(int index, std::function<Result()> action, int landingButton = 0) {
        busy = true;
        operationCancelled = false;
        pendingGeneration = lockGeneration;
        pendingIndex = index;
        // 后台验证只改变原按钮的名称和图案。其余控件保留位置并禁用，避免重复提交或换库。
        if (landingButton && (onLanding() || davPage.active)) {
            activeLandingButton = landingButton;
            const bool creating=landingButton==VaultSetupPanel::createSubmit || (davPage.active && davPage.panel.creating());
            auto label=creating ? L"创建中" : davPage.active && davPage.panel.step==SetupStep::server ? L"连接中" : L"解锁中";
            SetWindowTextW(control(landingButton),label);
            BOOL motion = FALSE;
            SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &motion, 0);
            animateLanding = motion && SetTimer(window, landingTimer, 33, nullptr);
        } else spaces[index].status = L"正在处理…";
        result = {};
        layout();
        worker = std::thread([this, action = std::move(action)] {
            try { result = action(); }
            catch (const Fault& error) { result.status = wide(error.what()); }
            catch (const std::exception&) { result.status = L"操作失败，请检查保险库文件或连接。"; }
            PostMessageW(window, finished, 0, 0);
        });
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

    // 复制密码时从当前解锁的条目取值，不切换详情显隐，不把明文留在选中项或剪贴板历史里。
    void handleLoginField(int id) {
        if (onLanding() || page!=Page::passwords || spaces[1].trash || !selected ||
            !(GetWindowLongPtrW(control(id),GWL_STYLE)&WS_VISIBLE)) return;
        if (id==PasswordDetailView::openWebsite) {
            const auto& url=passwordDetail.websiteTarget;
            if (!url.empty() && reinterpret_cast<INT_PTR>(ShellExecuteW(window,L"open",url.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
                throw Fault("无法打开默认浏览器。");
            return;
        }
        std::wstring text;
        WipeBuffer wipe{text};
        switch (id) {
        case PasswordDetailView::copyWebsite: text=wide(selected->url); break;
        case PasswordDetailView::copyUsername: text=wide(selected->username); break;
        case PasswordDetailView::copyNotes: text=wide(selected->notes); break;
        case PasswordDetailView::copyPassword: {
            auto entry=spaces[1].vault->detail(selected->id);
            WipeBuffer clear{entry.password};
            text=wide(entry.password);
            break;
        }
        default: return;
        }
        if (!copyPrivateText(window,text)) throw Fault("无法复制，请重试。");
        clearCopyFeedback();
        if (SetTimer(window,copyFieldTimer,1400,nullptr)) copiedField=id;
        InvalidateRect(control(id),nullptr,FALSE);
    }

    // 独立入口不需要条目或保险库。只有从编辑器打开并确认，才允许写入仍有效的当前草稿。
    void showPasswordGenerator(PasswordGeneratorPanel::Mode mode) {
        PasswordGeneratorPanel generator(mode);
        const bool accepted=form(L"密码生成器",generator.standalone() ? L"复制密码" : L"确认使用",
                                 {},FormKind::standard,{},nullptr,&generator);
        if (accepted && !generator.standalone() && loginEditor.active) {
            SetWindowTextW(control(LoginEditor::password),generator.value().c_str());
            SetFocus(control(LoginEditor::password));
        }
    }

    // 原位编辑期间只接受草稿操作和锁定；保存失败保留内容，取消返回原选中项。
    void handleLoginEditor(int id) {
        if (id==IDCANCEL) id=LoginEditor::cancel;
        if (id==IDOK) id=LoginEditor::save;
        if (id==LoginEditor::cancel) {
            loginEditor.close(window);
            layout();
            SetFocus(control(IsWindowVisible(control(editButton)) ? editButton : primaryButton));
        } else if (id==LoginEditor::save) {
            auto& space=spaces[1];
            if (loginEditor.submit(window,*space.vault,space.selected)) {
                loginEditor.close(window);
                space.trash=false;
                clearSearch();
                saved(1);
                SetFocus(control(itemsBox));
            } else layout();
        } else if (!loginEditor.pending && id==LoginEditor::generate) {
            showPasswordGenerator(PasswordGeneratorPanel::Mode::editor);
        } else if (!loginEditor.pending && id==LoginEditor::eye) {
            if (!GetWindowTextLengthW(control(LoginEditor::password))) { SetFocus(control(LoginEditor::password)); return; }
            loginEditor.mask(window,!loginEditor.revealed);
        }
    }

    void edit(std::string kind, bool fresh) {
        auto index = dataIndex();
        auto& space = spaces[index];
        if (!space.vault || kind.empty()) return;
        Entry value;
        if (fresh) { value.kind = kind; value.parent = space.folder; }
        else value = space.vault->detail(space.selected);
        if (kind=="login" && page==Page::passwords) {
            WipeBuffer wipe{value.password};
            hideDetailPassword();
            loginEditor.start(window,value);
            layout();
            SetFocus(control(LoginEditor::title));
            return;
        }

        std::vector<Field> fields{{L"标题", wide(value.title), false,L"请输入标题"}};
        if (kind != "folder") fields.emplace_back(L"网址", wide(value.url), false,L"例如 https://example.com");
        fields.emplace_back(L"备注", wide(value.notes), false,L"可填写备注");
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
        const wchar_t* title = kind == "folder" ? (fresh ? L"新建目录" : L"编辑目录") : (fresh ? L"新增收藏" : L"编辑收藏");
        // 对话框的字段只在当前解锁代次内保留。上传失败后仍可编辑，回执不明时只允许核对。
        const auto epoch = lockGeneration;
        std::wstring notice;
        std::optional<UnconfirmedCommit> pending;
        while (epoch == lockGeneration) {
            bool accepted = pending ? form(L"保存结果待确认", L"核对提交", {}, FormKind::standard, notice)
                                    : form(title, L"保存", fields, FormKind::standard, notice);
            if (!accepted) {
                if (epoch != lockGeneration || notice.empty() ||
                    form(L"关闭编辑", L"关闭", {}, FormKind::standard, L"关闭后不能恢复当前会话中的草稿。")) return;
                continue;
            }
            if (pending) {
                try {
                    if (space.vault->confirmed(*pending)) { saved(index); return; }
                    notice = L"远端历史中尚未找到本次提交。请稍后再核对。";
                } catch (const std::exception& e) { notice = wide(e.what()); }
                continue;
            }
            size_t field = 0;
            value.title = utf8(fields[field++].value);
            if (kind != "folder") value.url = utf8(fields[field++].value);
            value.notes = utf8(fields[field++].value);
            if (index == 0 && fields[field].index >= 0)
                value.parent = destinations.at(static_cast<size_t>(fields[field].index));
            try { space.selected = space.vault->save(value); }
            catch (const UnconfirmedCommit& e) { pending = e; notice = wide(e.what()); continue; }
            catch (const std::exception& e) { notice = wide(e.what()); continue; }
            saved(index);
            return;
        }
    }

    void saved(int index) {
        spaces[index].status.clear();
        if (page != Page::sync && index == dataIndex()) refresh(true);
        else if (page == Page::sync) InvalidateRect(window, nullptr, FALSE);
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
        case WM_ACTIVATE:
            if (LOWORD(w)==WA_INACTIVE) app->maskVisiblePasswords();
            break;
        case WM_SETCURSOR:
            if (LOWORD(l)==HTCLIENT && IsWindowEnabled(reinterpret_cast<HWND>(w)) &&
                (reinterpret_cast<HWND>(w)==app->control(PasswordDetailView::openWebsite) ||
                (reinterpret_cast<HWND>(w)==app->control(fileButton) && app->onLanding() && !app->choosingVault()))) {
                SetCursor(LoadCursorW(nullptr,IDC_HAND));
                return TRUE;
            }
            break;
        case WM_LBUTTONDOWN:
            if (app->davPage.active && IsWindowEnabled(app->control(VaultWebDavPage::submit))) {
                POINT point{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
                for (int i=app->davPage.panel.firstField();i<app->davPage.panel.fieldEnd();++i) if (PtInRect(&app->davPage.panel.fields[i].box,point)) {
                    SetFocus(app->davPage.field(window,int(i))); return 0;
                }
            }
            if (app->createPage.active) {
                POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
                for (int i : {1,2}) if (PtInRect(&app->createPage.panel.fields[i].box,pt)) {
                    SetFocus(app->control(500+i)); return 0;
                }
            }
            break;
        case WM_NCPAINT: return 0;
        case WM_NCACTIVATE: return activateFrame(window, w, app->hotCaption);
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
        case WM_SIZE:
            if (w==SIZE_MINIMIZED) app->maskVisiblePasswords();
            else app->layout(true);
            return 0;
        case WM_GETMINMAXINFO: {
            mainWindowLimits(window, *reinterpret_cast<MINMAXINFO*>(l), app->px(minWidth), app->px(minHeight));
            return 0;
        }
        case WM_DPICHANGED: {
            app->setDisplayDpi(LOWORD(w));
            EnumChildWindows(window, [](HWND child, LPARAM l) -> BOOL {
                const auto& fonts = *reinterpret_cast<const Fonts*>(l);
                const int id = GetDlgCtrlID(child);
                const auto font = (id == searchBox || id == masterBox || (id>=LoginEditor::title && id<=LoginEditor::notes)) ? fonts.input : fonts.body;
                send(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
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
        case WM_PRINTCLIENT: app->drawPage(reinterpret_cast<HDC>(w)); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_COMMAND: app->onCommand(LOWORD(w), HIWORD(w)); return 0;
        case WM_NOTIFY: {
            auto* note = reinterpret_cast<NMHDR*>(l);
            if (note->code != TTN_GETDISPINFOW) break;
            auto* tip = reinterpret_cast<NMTTDISPINFOW*>(note);
            HWND source = reinterpret_cast<HWND>(note->idFrom);
            if (GetParent(source)==window)
                GetWindowTextW(source, tip->szText, static_cast<int>(std::size(tip->szText)));
            return 0;
        }
        case folderTreeInput: return app->onFolderTreeInput(static_cast<UINT>(w), l);
        case WM_DRAWITEM: return app->ownerDraw(*reinterpret_cast<DRAWITEMSTRUCT*>(l));
        // 按钮缓冲区会覆盖整个客户区，原生 BUTTON 的预擦除不应先显示一帧底色。
        case WM_CTLCOLORBTN: return reinterpret_cast<LRESULT>(GetStockObject(NULL_BRUSH));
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
        case WM_CTLCOLORSTATIC:
            if (GetDlgCtrlID(reinterpret_cast<HWND>(l))==LoginEditor::message) {
                auto dc=reinterpret_cast<HDC>(w);
                SetTextColor(dc,RGB(157,62,42));
                SetBkColor(dc,paper);
                SetDCBrushColor(dc,paper);
                return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
            }
            // 提交时原生 EDIT 进入禁用状态，仍与原密码框共用白色底面。
            if (reinterpret_cast<HWND>(l)!=app->control(masterBox) &&
                !app->davPage.active && !(app->createPage.active && (GetDlgCtrlID(reinterpret_cast<HWND>(l))==501 || GetDlgCtrlID(reinterpret_cast<HWND>(l))==502))) break;
            [[fallthrough]];
        case WM_CTLCOLOREDIT:
            SetTextColor(reinterpret_cast<HDC>(w), ink);
            SetBkColor(reinterpret_cast<HDC>(w), white);
            return reinterpret_cast<LRESULT>(app->theme.input);
        case WM_TIMER:
            if (w == syncTimer) app->tick();
            else if (w==copyFieldTimer) app->clearCopyFeedback();
            else if (w == landingTimer && app->activeLandingButton && !IsIconic(window))
                InvalidateRect(app->control(app->activeLandingButton), nullptr, FALSE);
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
        case fitLoginNotes:
            if (app->loginEditor.active) app->layout();
            return 0;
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
    switch (instanceLock.enter(clientInstanceMutex, clientWindowClass, true, activateClient)) {
    case LaunchResult::primary: break;
    case LaunchResult::activated: return 0;
    case LaunchResult::busy: return ERROR_ALREADY_EXISTS;
    case LaunchResult::failed: return 1;
    }
    WindowGraphicsRuntime graphics;
    if (!graphics.ready()) return 1;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_TREEVIEW_CLASSES | ICC_BAR_CLASSES};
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
    // 主窗与原生子控件在同一帧合成，切页时不会先看到空白背景或孤立输入框。
    auto window = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_CONTROLPARENT | WS_EX_COMPOSITED,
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
        if (!IsDialogMessageW(window, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return result < 0 ? 1 : static_cast<int>(message.wParam);
}
