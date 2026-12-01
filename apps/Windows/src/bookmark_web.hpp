#pragma once
#include "vault.hpp"
#include <atomic>
#include <functional>

namespace pb {
struct WebResourceIssue { std::wstring name, url, reason; };
struct WebPageResult { std::wstring status; std::vector<WebResourceIssue> issues; };
std::vector<WebPageResult> processPages(const std::vector<BookmarkURL>& pages, const std::string& format,
    const Path& folder, const std::atomic_bool& cancelled, const std::function<void()>& completed);
}
