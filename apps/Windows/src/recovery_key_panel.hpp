#pragma once
// Windows 恢复密钥面板管理警示、只读密钥和导出反馈。模态输入、锁屏通知与截屏保护由宿主表单负责。
#include "recovery_key_actions.hpp"
#include "window_controls.hpp"

namespace pb::ui {
// 只在一个受保护的模态会话内持有明文和按钮反馈，不访问或延长保险库存储会话。
class RecoveryKeyPanel {
public:
    static constexpr int valueId = 500, labelId = 700, warningId = 710, feedbackId = 711;
    static constexpr int copyId = 611, saveId = 612, width = 552, bodyHeight = 170;
    static constexpr UINT_PTR copyTimer = 611;

    // 密钥和来源同属本次展示；禁止复制面板，以免留下额外的明文副本。
    RecoveryKeyPanel(RecoveryKeySource source, std::wstring key)
        : source_(std::move(source)), key_(std::move(key)) {}
    RecoveryKeyPanel(const RecoveryKeyPanel&) = delete;
    RecoveryKeyPanel& operator=(const RecoveryKeyPanel&) = delete;
    ~RecoveryKeyPanel() {
        wipeKey();
        if (keyFont_) DeleteObject(keyFont_);
    }

    // 实际窗口名保留完整密钥和按钮用途供辅助功能读取。静态文本不参与 Tab 顺序或表单提交。
    void create(HWND window, const Fonts& f) const {
        const auto warning = std::wstring(warningTitle) + L"。" + warningBody;
        child(window, L"STATIC", warning.c_str(),
              WS_CHILD | SS_OWNERDRAW, warningId, f.body);
        child(window, L"STATIC", L"恢复密钥", WS_CHILD | SS_OWNERDRAW, labelId, f.bodyBold);
        child(window, L"STATIC", key_.c_str(), WS_CHILD | SS_OWNERDRAW, valueId, f.input);
        child(window, L"BUTTON", L"复制恢复密钥", WS_CHILD | WS_TABSTOP | BS_OWNERDRAW, copyId, f.icons);
        child(window, L"STATIC", L"", WS_CHILD | SS_OWNERDRAW, feedbackId, f.small);
        child(window, L"BUTTON", L"保存到文件", WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, saveId, f.body);
    }

    // 只在首次显示和 DPI 变更时排版。复制反馈与字段标签各占独立区域，状态切换无需移动控件。
    void layout(HWND window, const Fonts& f, int right, int top, int footer) {
        auto placeAt = [&](int id, int x, int y, int w, int h, HFONT font) {
            HWND control = GetDlgItem(window, id);
            send(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
            place(control, f.px(x), f.px(y), f.px(w), f.px(h));
        };
        HFONT nextFont = CreateFontW(-f.px(16), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
            FIXED_PITCH | FF_MODERN, L"Consolas");
        int available = std::clamp(footer - 12 - top, 0, bodyHeight);
        auto y = [&](int offset) { return top + MulDiv(offset, available, bodyHeight); };
        placeAt(warningId, 24, top, right - 24, y(76) - top, f.body);
        placeAt(labelId, 24, y(90), 78, y(114) - y(90), f.bodyBold);
        placeAt(feedbackId, 106, y(90), right - 106, y(114) - y(90), f.small);
        placeAt(valueId, 24, y(114), right - 24 - 48, y(170) - y(114), nextFont ? nextFont : f.input);
        placeAt(copyId, right - 38, y(122), 38, y(160) - y(122), f.icons);
        placeAt(saveId, 24, footer + 15, 116, 34, f.body);
        if (keyFont_) DeleteObject(keyFont_);
        keyFont_ = nextFont;
    }

    // 返回是否已完整绘制子控件。按钮先离屏合成图标和背景，再一次性提交。
    bool drawItem(const DRAWITEMSTRUCT& item, const Fonts& f) const {
        if (item.CtlID != warningId && item.CtlID != valueId && item.CtlID != copyId &&
            item.CtlID != labelId && item.CtlID != feedbackId) return false;
        ControlPaintBuffer buffer(item.hDC, item.rcItem);
        HDC dc = buffer.dc();
        RECT r = item.rcItem;
        fill(dc, r, paper);
        if (item.CtlID == warningId) {
            roundBox(dc, r, f.px(18), RGB(255,246,224), RGB(237,206,145));
            constexpr COLORREF amber = RGB(127,72,12);
            draw(dc, L"\uE7BA", {r.left+f.px(10),r.top,r.left+f.px(43),r.bottom}, f.featureIcons, amber, DT_CENTER);
            r.left += f.px(51);
            r.right -= f.px(12);
            const LONG middle = (r.top + r.bottom) / 2;
            draw(dc, warningTitle, {r.left,r.top+f.px(6),r.right,middle}, f.bodyBold, amber);
            drawTextBlock(dc, warningBody,
                          {r.left,middle,r.right,r.bottom}, f.small, amber, DT_WORDBREAK);
        } else if (item.CtlID == valueId) {
            drawKey(dc, r, keyFont_ ? keyFont_ : f.input);
        } else if (item.CtlID == copyId) {
            roundBox(dc, r, f.px(14), (item.itemState & ODS_SELECTED) ? RGB(197,224,211) : tint, tint);
            draw(dc, copied_ ? L"\uE73E" : L"\uE8C8", r, f.icons, greenDark, DT_CENTER);
        } else if (item.CtlID == labelId) {
            draw(dc, L"恢复密钥", r, f.bodyBold, ink);
        } else {
            const bool error = feedback_ == Feedback::copyFailed || feedback_ == Feedback::saveFailed;
            draw(dc, textOf(item.hwndItem), r, f.small, error ? RGB(151,56,34) : greenDark, DT_RIGHT);
        }
        return true;
    }

    // 复制只更新图标；剪贴板占用时显示可重试的原因，不重绘警示、密钥或宿主窗口。
    void copy(HWND window) {
        showCopyResult(window, copyPrivateText(window, key_));
    }

    // 展示一次剪贴板操作的结果。图标复位和失败后重试都只更新发生变化的控件。
    void showCopyResult(HWND window, bool ok) {
        KillTimer(window, copyTimer);
        setCopied(window, ok);
        if (ok) {
            if (feedback_ == Feedback::copyFailed) feedback(window, L"", Feedback::none);
            SetTimer(window, copyTimer, 1600, nullptr);
        } else feedback(window, L"复制失败，请重试", Feedback::copyFailed);
    }

    // 成功图标短暂停留后恢复，窗口销毁时系统同时撤销定时器。
    void finishCopy(HWND window) {
        KillTimer(window, copyTimer);
        setCopied(window, false);
    }

    // 系统选择器取消时保留原状态；锁屏导致表单失效时不再写文件或更新窗口。
    void save(HWND window, const bool& closed) {
        try {
            auto result = saveRecoveryKey(window, source_, key_, closed);
            if (result && !closed) feedback(window, result->message, result->saved ? Feedback::saved : Feedback::saveFailed);
        } catch (const std::exception&) {
            if (!closed) feedback(window, L"保存失败，请检查目标位置后重试", Feedback::saveFailed);
        }
    }

    // 锁定可能发生在原生选择器的嵌套消息循环里，立即清除字段和内存，不等待窗口返回。
    void clear(HWND window) {
        wipeKey();
        SetDlgItemTextW(window, valueId, L"");
    }

private:
    static constexpr wchar_t warningTitle[] = L"持有此密钥即可解锁保险库";
    static constexpr wchar_t warningBody[] = L"导出的 TXT 为明文，请与保险库分开保管。";
    const RecoveryKeySource source_;
    std::wstring key_;
    HFONT keyFont_{};
    enum class Feedback { none, saved, saveFailed, copyFailed };
    bool copied_{};
    Feedback feedback_{};

    void wipeKey() {
        SecureZeroMemory(key_.data(), key_.size() * sizeof(wchar_t));
        key_.clear();
    }
    void setCopied(HWND window, bool copied) {
        if (copied_ == copied) return;
        copied_ = copied;
        HWND button = GetDlgItem(window, copyId);
        SetWindowTextW(button, copied ? L"已复制恢复密钥" : L"复制恢复密钥");
        InvalidateRect(button, nullptr, FALSE);
    }
    void feedback(HWND window, const wchar_t* message, Feedback state) {
        feedback_ = state;
        HWND label = GetDlgItem(window, feedbackId);
        if (textOf(label) != message) SetWindowTextW(label, message);
    }
    // 使用等宽字体直接绘制原文。窄窗口按四字符 Base64 分组折行，不截断密钥或更改复制内容。
    void drawKey(HDC dc, RECT r, HFONT font) const {
        if (key_.empty() || IsRectEmpty(&r)) return;
        int saved = SaveDC(dc);
        SelectObject(dc, font);
        TEXTMETRICW metrics{};
        GetTextMetricsW(dc, &metrics);
        int capacity{};
        SIZE extent{};
        GetTextExtentExPointW(dc, key_.data(), static_cast<int>(key_.size()), r.right-r.left, &capacity, nullptr, &extent);
        const int columns = std::max(4, capacity / 4 * 4);
        const int rows = (static_cast<int>(key_.size()) + columns - 1) / columns;
        int y = (r.top + r.bottom - rows * metrics.tmHeight) / 2;
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, ink);
        for (size_t i = 0; i < key_.size(); i += columns) {
            const auto length = std::min<size_t>(columns, key_.size() - i);
            ExtTextOutW(dc, r.left, y, ETO_CLIPPED, &r, key_.data() + i, static_cast<UINT>(length), nullptr);
            y += metrics.tmHeight;
        }
        RestoreDC(dc, saved);
    }
};
}
