#pragma once
// 共享目录由 /dav/ 后的单段名称标识，新目录的存储位置由当前数据根目录确定。
#include "vault.hpp"
#include <map>
#include <windows.h>

namespace pb::davhost {
struct SharedDirectory {
    std::wstring name;
    Path legacyPath; // 仅旧版物理目录映射有值，保留原库的位置和公开地址。
    bool operator==(const SharedDirectory&) const = default;
};
using DirectoryList = std::vector<SharedDirectory>;

// 新增一个可用作 URL 段和 Windows 子目录的名称；同名（忽略大小写）时拒绝提交。
void appendDirectory(DirectoryList& folders, const std::wstring& name);
// 对一个目录名按 UTF-8 百分号编码，供复制地址、WebDAV 目录清单和路由表共用。
std::string directorySegment(std::wstring_view name);
// endpoint 是以 /dav/ 结尾的监听 URL。停服时传空值，返回同一资源在服务端的相对路径。
std::wstring directoryAddress(std::wstring_view endpoint, std::wstring_view name);
// 读取名称清单，同时识别旧版本的绝对路径映射。
DirectoryList loadDirectories(const Path& file);
// 原子保存用户本次看到的目录列表；另一个登录会话已修改列表时拒绝覆盖。
void saveDirectories(const Path& file, const DirectoryList& previous, const DirectoryList& next);

// 句柄固定目录身份并独占写锁，在途请求持有引用，撤下目录不会中断该请求。
class PublishedDirectory {
public:
    explicit PublishedDirectory(const Path& path);
    PublishedDirectory(const PublishedDirectory&) = delete;
    PublishedDirectory& operator=(const PublishedDirectory&) = delete;
    const Path& path() const { return path_; }
private:
    struct Handle {
        HANDLE value = INVALID_HANDLE_VALUE;
        ~Handle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    };
    Path path_;
    Handle directory_, writer_;
};
using DirectoryRoutes = std::map<std::string,std::shared_ptr<PublishedDirectory>,std::less<>>;
}
