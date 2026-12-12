// 旧测试命令的无窗口入口。只读父进程的匿名管道；父进程退出或关闭输入时同步停止服务。
#include "server.hpp"

namespace pb::davhost {
int runFixture() {
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    if (GetFileType(input) != FILE_TYPE_PIPE) return 2;
    try {
        std::string line;
        char ch{};
        DWORD count{};
        while (ReadFile(input, &ch, 1, &count, nullptr) && count && ch != '\n') {
            if (line.size() >= 65536) return 2;
            if (ch != '\r') line.push_back(ch);
        }
        auto bytes = decode64(line);
        SecureZeroMemory(line.data(), line.size());
        auto config = Json::parse(bytes);
        SecureZeroMemory(bytes.data(), bytes.size());
        auto mode = config.at("mode").get<int>();
        if (mode < 0 || mode > 2) return 2;
        auto url =
            endpoint(static_cast<Mode>(mode), mode ? L"+" : L"127.0.0.1", config.at("port").get<unsigned>(), true);
        auto root = Path(wide(config.at("root").get<std::string>()));
        auto& rawPassword = config.at("password").get_ref<std::string&>();
        auto password = wide(rawPassword);
        auto auth = authorization(wide(config.at("user").get<std::string>()), password);
        SecureZeroMemory(rawPassword.data(), rawPassword.size());
        SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t));
        std::atomic_bool ended{};
        // 测试服务也只发布父进程选定的目录，不读取桌面用户的共享设置。
        DirectoryList folders;
        if (config.contains("folders")) for (const auto& name : config.at("folders"))
            appendDirectory(folders,wide(name.get<std::string>()));
        Server server(url, std::move(root), std::move(auth), [&](ULONG) { ended = true; },folders);
        // 兼容脚本在等待期间保持标准输入开启；管道关闭即失去服务所有者。
        DWORD available{};
        while (!ended && PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr) && !available)
            Sleep(100);
        return ended ? 1 : 0;
    } catch (const std::exception&) {
        return 1;
    }
}
} // namespace pb::davhost
