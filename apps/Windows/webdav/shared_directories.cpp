// 共享目录配置由本机用户显式维护；网络请求不能注册本机路径或修改目录列表。
#include "server.hpp"
#include <algorithm>

namespace pb::davhost {
namespace {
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
}

void appendDirectory(DirectoryList& folders,const std::wstring& name) {
    if (name.empty()) throw Fault("请输入目录名。");
    if (name.size()>255 || !usableName(name) || name.find_first_of(L"<>:\"|?*")!=name.npos ||
        name.back()==L'.' || name.back()==L' ' || reservedDevice(name) || sameName(name,L".pbsync-writer.lock") ||
        std::ranges::any_of(name,[](wchar_t c){return c<L' ';}))
        throw Fault("请输入有效的单级目录名，例如 work。");
    if (std::ranges::any_of(folders,[&](const auto& f){return sameName(f.name,name);}))
        throw Fault("该目录名已存在。");
    folders.push_back({name,{}});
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

DirectoryList loadDirectories(const Path& file) {
    if (!std::filesystem::exists(file)) return {};
    try {
        auto rows=Json::parse(readFile(file));
        if (!rows.is_array()) throw Fault("配置格式无效");
        DirectoryList result;
        for (const auto& row : rows) {
            if (row.is_string()) {
                appendDirectory(result,wide(row.get<std::string>()));
                continue;
            }
            // 5.5.400 的记录指向用户选择的文件夹，不能将原地址静默切换到一个新的空库。
            auto name=wide(row.at("name").get<std::string>());
            Path path=wide(row.at("path").get<std::string>());
            if (!usableName(name) || !path.is_absolute() || path.native().find(L'\0')!=std::wstring::npos ||
                std::ranges::any_of(result,[&](const auto& f){return sameName(name,f.name);}))
                throw Fault("共享目录无效");
            result.push_back({std::move(name),std::move(path)});
        }
        return result;
    } catch (const std::exception&) { throw Fault("无法读取共享目录配置，请检查配置文件。"); }
}

void saveDirectories(const Path& file,const DirectoryList& previous,const DirectoryList& next) {
    std::filesystem::create_directories(file.parent_path());
    // GUI 单实例按登录会话隔离，配置由同一用户共享。比较并替换在跨进程写锁内完成。
    auto guardPath=file;
    guardPath+=L".lock";
    HANDLE handle=CreateFileW(guardPath.c_str(),GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (handle==INVALID_HANDLE_VALUE) throw Fault("共享目录配置正在使用或不可写。");
    struct Release { HANDLE handle; ~Release(){CloseHandle(handle);} } release{handle};
    if (loadDirectories(file)!=previous) throw Fault("共享目录配置已变化，请重新打开服务窗口。");
    Json rows=Json::array();
    for (const auto& folder : next) {
        if (folder.legacyPath.empty()) rows.push_back(utf8(folder.name));
        else rows.push_back({{"name",utf8(folder.name)},{"path",utf8(folder.legacyPath.wstring())}});
    }
    auto data=rows.dump();
    writeAtomic(file,Bytes(data.begin(),data.end()));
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
    writer_.value=CreateFileW((path_/L".pbsync-writer.lock").c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,
                              OPEN_ALWAYS,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if (writer_.value==INVALID_HANDLE_VALUE || !GetFileInformationByHandle(writer_.value,&info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))
        throw SettingError(Setting::directory,"共享目录已被占用或不可写。");
}
}
