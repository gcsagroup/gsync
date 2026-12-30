// 每个数据目录独立保存本机用户发布的连接名称。网络请求不能读写清单或注册本机路径。
#include "server.hpp"
#include <algorithm>
#include <set>
#include <shlobj.h>

namespace pb::davhost {
namespace {
constexpr auto listName = L"webdav-directories.json";
constexpr auto listLock = L"webdav-directories.json.lock";
constexpr auto writerLock = L".gsync-writer.lock";

bool sameName(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;
}
bool usableName(const std::wstring& name) {
    return !name.empty() && name!=L"." && name!=L".." && name.find_first_of(L"/\\") == name.npos &&
           name.find(L'\0')==name.npos && !sameName(name,L"manifest.pbv") &&
           !(name.size()==68 && sameName(name.substr(64),L".pbo"));
}
// Win32 的设备名即使带扩展名仍有特殊含义，目录路径不能由此产生别名。
bool reservedDevice(const std::wstring& name) {
    auto stem=name.substr(0,name.find(L'.'));
    stem.erase(stem.find_last_not_of(L' ')+1);
    for (auto device : {L"CON",L"NUL",L"PRN",L"AUX",L"CONIN$",L"CONOUT$"})
        if (sameName(stem,device)) return true;
    return stem.size()==4 && (sameName(stem.substr(0,3),L"COM") || sameName(stem.substr(0,3),L"LPT")) &&
           std::wstring_view(L"0123456789¹²³").find(stem[3])!=std::wstring_view::npos;
}

void validateName(const std::wstring& name) {
    if (name.empty()) throw Fault("请输入目录名。");
    if (name.size()>255 || !usableName(name) || name.find_first_of(L"<>:\"|?*")!=name.npos ||
        name.back()==L'.' || name.back()==L' ' || reservedDevice(name) || sameName(name,writerLock) ||
        sameName(name,listName) || sameName(name,listLock) ||
        std::ranges::any_of(name,[](wchar_t c){return c<L' ';}))
        throw Fault("请输入有效的单级目录名，例如 work。");
}

// 批量回读与保存共用 Windows 的序数忽略大小写规则。视图仅引用校验期间不变的名称，
// 不重排用户发布顺序，也不为每个目录重复扫描整张表。
void validateList(const DirectoryList& folders) {
    auto less = [](std::wstring_view a, std::wstring_view b) {
        return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE)
            == CSTR_LESS_THAN;
    };
    std::set<std::wstring_view, decltype(less)> names(less);
    for (const auto& name : folders) {
        validateName(name);
        if (!names.insert(name).second) throw Fault("该目录名已存在。");
    }
}
}

Path defaultDataDirectory() {
    // 由 Windows 解析重定向后的“文档”，仅填入建议位置。创建目录仍由启动服务的流程负责。
    PWSTR raw = nullptr;
    const auto result = SHGetKnownFolderPath(FOLDERID_Documents, KF_FLAG_DONT_VERIFY, nullptr, &raw);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> documents(raw, CoTaskMemFree);
    if (FAILED(result) || !documents)
        return {};
    const Path folder(documents.get());
    return folder.is_absolute() ? folder / L"Gsync" / L"WebDAV" : Path{};
}

void appendDirectory(DirectoryList& folders,const std::wstring& name) {
    validateName(name);
    if (std::ranges::any_of(folders,[&](const auto& f){return sameName(f,name);}))
        throw Fault("该目录名已存在。");
    folders.push_back(name);
}

std::string directorySegment(std::wstring_view name) {
    constexpr char hex[]="0123456789ABCDEF";
    std::string out;
    for (unsigned char c : utf8(name)) {
        if ((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') ||
            c=='-' || c=='_' || c=='.' || c=='~') out.push_back(static_cast<char>(c));
        else { out.push_back('%'); out.push_back(hex[c>>4]); out.push_back(hex[c&15]); }
    }
    return out;
}

std::wstring directoryAddress(std::wstring_view endpoint, std::wstring_view name) {
    std::wstring address(endpoint.empty() ? L"/dav/" : endpoint);
    if (!name.empty()) address+=wide(directorySegment(name))+L"/";
    return address;
}

DirectoryList loadDirectories(const Path& root) {
    if (!root.is_absolute()) throw Fault("请选择完整的数据目录路径。");
    // 新位置尚未建立是正常情况。目录不可读或清单被替换成链接时，禁止把它当作空清单覆盖。
    const auto dir = GetFileAttributesW(root.c_str());
    if (dir != INVALID_FILE_ATTRIBUTES && (!(dir & FILE_ATTRIBUTE_DIRECTORY) || (dir & FILE_ATTRIBUTE_REPARSE_POINT)))
        throw Fault("请选择普通文件夹作为数据目录。");
    const auto file = root / listName;
    const auto attributes = GetFileAttributesW(file.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        const auto code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return {};
        throw Fault("无法访问连接目录清单，请检查数据目录。");
    }
    if (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        throw Fault("连接目录清单必须是普通文件。");
    try {
        auto rows=Json::parse(readFile(file));
        if (!rows.is_array()) throw Fault("配置格式无效");
        DirectoryList result;
        result.reserve(rows.size());
        for (const auto& row : rows)
            result.push_back(wide(row.get_ref<const std::string&>()));
        validateList(result);
        return result;
    } catch (const std::exception&) { throw Fault("无法读取数据目录中的连接地址配置。"); }
}

void saveDirectories(const Path& root,const DirectoryList& previous,const DirectoryList& next) {
    if (!root.is_absolute()) throw Fault("请选择完整的数据目录路径。");
    validateList(next);
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    if (ec) throw Fault("无法创建数据目录，请检查路径和权限。");
    // 在根目录下创建锁文件前先拒绝目录链接，避免在重定向目标留下文件。
    const auto dir = GetFileAttributesW(root.c_str());
    if (dir == INVALID_FILE_ATTRIBUTES || !(dir & FILE_ATTRIBUTE_DIRECTORY) || (dir & FILE_ATTRIBUTE_REPARSE_POINT))
        throw Fault("请选择普通文件夹作为数据目录。");
    // 清单锁不能与运行期间的库写锁共用，否则服务启动后无法增删连接地址。
    HANDLE handle=CreateFileW((root/listLock).c_str(),GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if (handle==INVALID_HANDLE_VALUE) throw Fault("连接目录清单正在使用或不可写。");
    struct Release { HANDLE handle; ~Release(){CloseHandle(handle);} } release{handle};
    if (loadDirectories(root)!=previous) throw Fault("连接目录清单已变化，请重新选择数据目录。");
    // 即使本地列表未变，也必须先在锁内核对基线，防止用过期视图继续更新服务路由。
    if (previous == next) return;
    Json rows=Json::array();
    for (const auto& name : next) rows.push_back(utf8(name));
    auto data=rows.dump();
    writeAtomic(root/listName,Bytes(data.begin(),data.end()));
}

PublishedDirectory::PublishedDirectory(const Path& path) {
    directory_.value=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
        OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    BY_HANDLE_FILE_INFORMATION info{};
    if (directory_.value==INVALID_HANDLE_VALUE || !GetFileInformationByHandle(directory_.value,&info) ||
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        throw SettingError(Setting::directory,"请检查共享文件夹是否存在且为普通目录。");
    // 请求使用句柄对应的最终路径，避免通过上级路径别名访问其他位置。
    auto count=GetFinalPathNameByHandleW(directory_.value,nullptr,0,FILE_NAME_NORMALIZED);
    std::wstring finalPath(count,L'\0');
    auto length=count ? GetFinalPathNameByHandleW(directory_.value,finalPath.data(),count,FILE_NAME_NORMALIZED) : 0;
    if (!length || length>=count) throw SettingError(Setting::directory,"无法确定共享目录的位置。");
    finalPath.resize(length);
    path_=finalPath;
    // 每个库独占同一把磁盘写锁，两个服务或两个别名不能同时提交该库的清单。
    writer_.value=CreateFileW((path_/writerLock).c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,
                              OPEN_ALWAYS,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if (writer_.value==INVALID_HANDLE_VALUE || !GetFileInformationByHandle(writer_.value,&info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))
        throw SettingError(Setting::directory,"共享目录已被占用或不可写。");
}
}
