#pragma once
#include "vault.hpp"
#include <atomic>
#include <functional>

namespace pb {
std::vector<std::wstring> processPages(const std::vector<BookmarkURL>& pages, const std::string& format,
    const Path& folder, const std::atomic_bool& cancelled, const std::function<void()>& completed);
}
