#pragma once
#include "vault.hpp"
#include <atomic>
#include <functional>

namespace pb {
struct WebResourceIssue { std::wstring name, url, reason; };
// 状态文字供展示，成功标志用于区分可访问或已落盘的网页；单项资源问题另行保留。
struct WebPageResult { std::wstring status; std::vector<WebResourceIssue> issues; bool succeeded = false; };
std::vector<WebPageResult> processPages(const std::vector<BookmarkURL>& pages, const std::string& format,
    const Path& folder, const std::atomic_bool& cancelled, const std::function<void()>& completed);
}
