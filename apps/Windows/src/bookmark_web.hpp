#pragma once
#include "vault.hpp"
#include <atomic>
#include <functional>

namespace pb {
struct AIReview {
    Entry item;
    Json analysis{};
    std::string folderID{}, newFolder{}, reason{}, error{};
};
struct AIBatch {
    std::vector<AIReview> reviews{};
    Json digest{};
    std::string digestError{};
};
std::string defaultAIEndpoint(std::string_view provider);
void validateAISettings(const AISettings& settings, bool requireModel = true);
void validateAIKeyChange(const AISettings& saved, const AISettings& edited);
std::vector<std::string> listAIModels(const AISettings& settings, const std::atomic_bool& cancelled);
AIBatch analyzeBookmarks(const std::vector<Entry>& items, const Json& folders, const AISettings& settings,
                         const std::atomic_bool& cancelled, const std::function<void()>& completed);
struct WebResourceIssue { std::wstring name, url, reason; };
struct WebPageResult { std::wstring status; std::vector<WebResourceIssue> issues; };
std::vector<WebPageResult> processPages(const std::vector<BookmarkURL>& pages, const std::string& format,
    const Path& folder, const std::atomic_bool& cancelled, const std::function<void()>& completed);
}
