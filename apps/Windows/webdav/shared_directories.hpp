#pragma once
// 共享目录由 /dav/ 后的单段名称标识，新目录的存储位置由当前数据根目录确定。
#include "vault.hpp"
#include <map>
#include <windows.h>

namespace pb::davhost {
// 连接目录只能是当前数据目录下的一级名称，不允许配置绝对路径映射。
using DirectoryList = std::vector<std::wstring>;

// 服务窗体默认使用当前用户“文档”下的专用目录。系统无法定位时留空，由用户选择。
Path defaultDataDirectory();
// 新增一个可用作 URL 段和 Windows 子目录的名称；同名（忽略大小写）时拒绝提交。
void appendDirectory(DirectoryList& folders, const std::wstring& name);
// 对一个目录名按 UTF-8 百分号编码，供复制地址、WebDAV 目录清单和路由表共用。
std::string directorySegment(std::wstring_view name);
// endpoint 是以 /dav/ 结尾的监听 URL。停服时传空值，返回同一资源在服务端的相对路径。
std::wstring directoryAddress(std::wstring_view endpoint, std::wstring_view name);
// 缺少清单时仅提供默认地址。读取不会创建目录，也不会自动发布磁盘上的其他文件夹。
DirectoryList loadDirectories(const Path& root);
// 先校验整份候选，再在同一数据根目录加锁核对基线。拒绝过期列表，未变化时不重写清单。
void saveDirectories(const Path& root, const DirectoryList& previous, const DirectoryList& next);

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
