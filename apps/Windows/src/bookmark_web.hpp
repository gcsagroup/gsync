#pragma once
// Windows 网页工具及模型调用接口。网络层只处理调用方明确传入的资料，没有保险库写权限。
#include "vault.hpp"
#include <atomic>
#include <functional>
#include <variant>

namespace pb {
// 一条收藏的原始修订、带证据的归纳和待确认目标，移动必须经过单独的写入操作。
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
// 兼容格式决定默认 API 路由；校验端点和模型，避免将已保存的密钥转交给另一个来源。
std::string defaultAIEndpoint(std::string_view provider);
void validateAISettings(const AISettings& settings, bool requireModel = true);
void validateAIKeyChange(const AISettings& saved, const AISettings& edited);
// 只向已配置的模型端点请求分页列表，取消时抛出 Fault。
std::vector<std::string> listAIModels(const AISettings& settings, const std::atomic_bool& cancelled);
// 普通回答与请求筛选是互斥结果。筛选只带用户原话中的关键词，不带条目身份或执行指令。
using AIChatReply = std::variant<std::string, std::vector<std::string>>;
AIChatReply answerAI(const AISettings& settings, const Json& conversation, bool afterReading,
                     const std::atomic_bool& cancelled);
// 读取每条收藏全部网址及分页，校验归纳和引文；失败条目返回待补读，函数本身不修改保险库。
AIBatch analyzeBookmarks(const std::vector<Entry>& items, const Json& folders, const AISettings& settings,
                         const std::atomic_bool& cancelled, const std::function<void()>& completed);
struct WebResourceIssue { std::wstring name, url, reason; };
// 状态文字供展示，成功标志用于区分可访问或已落盘的网页；单项资源问题另行保留。
struct WebPageResult { std::wstring status; std::vector<WebResourceIssue> issues; bool succeeded = false; };
std::vector<WebPageResult> processPages(const std::vector<BookmarkURL>& pages, const std::string& format,
    const Path& folder, const std::atomic_bool& cancelled, const std::function<void()>& completed);
}
