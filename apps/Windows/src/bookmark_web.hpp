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
    bool cached{};
};
// 汇总缓存与单篇结果分离，只有本轮新生成且通过校验的归纳需要交给调用者持久化。
struct AIBatch {
    std::vector<AIReview> reviews{};
    Json digest{};
    std::string digestError{};
    Bytes newDigestKey{};
};
// 读取器不直接持有保险库。跨篇缓存只在所有工作线程退出后按来源指纹查询。
struct AIReadOptions {
    bool refresh{};
    std::function<Json(const Bytes&)> lookupDigest{};
};
// 兼容格式决定默认 API 路由；校验端点和模型，避免将已保存的密钥转交给另一个来源。
std::string defaultAIEndpoint(std::string_view provider);
void validateAISettings(const AISettings& settings, bool requireModel = true);
void validateAIKeyChange(const AISettings& saved, const AISettings& edited);
// 只向已配置的模型端点请求分页列表，取消时抛出 Fault。
std::vector<std::string> listAIModels(const AISettings& settings, const std::atomic_bool& cancelled);
// 模型只能建议筛选范围和答复方式。分类目标由阅读报告提供，不能通过聊天指定或写入。
struct AIBookmarkRequest {
    std::vector<std::string> keywords;
    bool organize{};
};
using AIChatReply = std::variant<std::string, AIBookmarkRequest>;
AIChatReply answerAI(const AISettings& settings, const Json& conversation, bool afterReading,
                     const std::atomic_bool& cancelled);
// 并发处理未缓存的收藏，同一条的分页顺序读取。进度回调串行触发，结果按输入顺序返回，不写库。
AIBatch analyzeBookmarks(const std::vector<Entry>& items, const Json& folders, const AISettings& settings,
                         const std::atomic_bool& cancelled, const std::function<void()>& completed,
                         const AIReadOptions& options = {});
struct WebResourceIssue { std::wstring name, url, reason; };
// 状态文字供展示，成功标志用于区分可访问或已落盘的网页；单项资源问题另行保留。
struct WebPageResult { std::wstring status; std::vector<WebResourceIssue> issues; bool succeeded = false; };
std::vector<WebPageResult> processPages(const std::vector<BookmarkURL>& pages, const std::string& format,
    const Path& folder, const std::atomic_bool& cancelled, const std::function<void()>& completed);
}
