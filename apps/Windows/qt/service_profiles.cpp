// 目录、监听参数和凭据整体由当前用户 DPAPI 加密并校验。读写均在服务主线程执行。
#include "service_profiles.hpp"
#include "login_actions.hpp"
#include <QDataStream>
#include <QDir>
#include <QIODevice>
#include <wincrypt.h>

namespace {
constexpr auto unreadable = "无法读取此 Windows 账号的同步服务配置。";
constexpr auto unsaved = "无法保存同步服务配置，请检查本机配置目录。";
constexpr size_t maxBytes = 4 * 1024 * 1024;

// 路径只做 Windows 分隔符、大小写和末尾斜线归一化，不解析链接或探测离线磁盘。
QString directoryKey(const QString &directory) {
    return QDir::cleanPath(QDir::fromNativeSeparators(directory)).toCaseFolded();
}

// 读写共用同一边界。单条非法记录会使所有目录都无法回读，必须在替换旧文件前拒绝。
bool validProfile(const ServiceProfile &entry) {
    return !entry.directory.contains(QChar::Null) && pb::Path(entry.directory.toStdWString()).is_absolute()
        && !entry.host.isEmpty() && entry.port >= 1 && entry.port <= 65535
        && !entry.user.isEmpty() && !entry.password.isEmpty();
}

// DPAPI 返回的内存归 LocalFree 所有。解密区不拷贝给文件系统或异常消息。
struct Blob : DATA_BLOB {
    Blob() : DATA_BLOB{} {}
    ~Blob() {
        if (pbData) {
            SecureZeroMemory(pbData, cbData);
            LocalFree(pbData);
        }
    }
};

// 独立用途标识阻止误读同一账号下其他组件的 DPAPI 记录。无交互且不回退到机器范围。
void protect(DATA_BLOB input, Blob &output, bool save) {
    BYTE purpose[] = "Gsync.WebDAV.Server.Profiles.v1";
    DATA_BLOB extra{sizeof(purpose), purpose};
    const BOOL ok = save
        ? CryptProtectData(&input, L"Gsync 同步服务配置", &extra, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output)
        : CryptUnprotectData(&input, nullptr, &extra, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output);
    if (!ok)
        throw pb::Fault(save ? unsaved : unreadable);
}

QList<ServiceProfile> readProfiles(const pb::Path &file) {
    if (!std::filesystem::exists(file))
        return {};
    if (std::filesystem::file_size(file) > maxBytes)
        throw pb::Fault(unreadable);
    auto encrypted = pb::readFile(file);
    Blob clear;
    protect({DWORD(encrypted.size()), encrypted.data()}, clear, false);
    QDataStream stream(QByteArray::fromRawData(reinterpret_cast<char *>(clear.pbData), clear.cbData));
    stream.setVersion(QDataStream::Qt_6_8);
    QList<ServiceProfile> entries;
    while (!stream.atEnd()) {
        auto &entry = entries.emplaceBack();
        stream >> entry.directory >> entry.host >> entry.port >> entry.https >> entry.user >> entry.password;
        if (stream.status() != QDataStream::Ok || !validProfile(entry))
            throw pb::Fault(unreadable);
    }
    if (entries.isEmpty())
        throw pb::Fault(unreadable);
    return entries;
}
} // namespace

ServiceProfile::~ServiceProfile() {
    // QString 可能在临时副本间共享，只清理最后一个所有者，避免析构时分配新副本。
    if (password.isDetached())
        SecureZeroMemory(password.data(), password.size() * sizeof(QChar));
}

ServiceProfiles::ServiceProfiles(const pb::Path &profile) : file_(profile / L"webdav-server.dpapi") {}

std::optional<ServiceProfile> ServiceProfiles::find(const QString &directory) const {
    const auto key = directoryKey(directory);
    for (const auto &entry : readProfiles(file_))
        if (directory.isEmpty() || directoryKey(entry.directory) == key)
            return entry;
    return std::nullopt;
}

void ServiceProfiles::save(const ServiceProfile &settings) const {
    if (!validProfile(settings))
        throw pb::Fault(unsaved);
    auto entries = readProfiles(file_);
    // 只有首项相同才能跳过写入。重新启用较早的目录仍需更新下次启动的默认选择。
    if (!entries.isEmpty() && entries.constFirst() == settings)
        return;
    const auto key = directoryKey(settings.directory);
    entries.removeIf([&](const ServiceProfile &entry) { return directoryKey(entry.directory) == key; });
    entries.prepend(settings);
    QByteArray bytes;
    pb::ui::WipeBuffer wipe{bytes};
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_8);
    for (const auto &entry : std::as_const(entries))
        stream << entry.directory << entry.host << entry.port << entry.https << entry.user << entry.password;
    if (stream.status() != QDataStream::Ok || bytes.size() > maxBytes)
        throw pb::Fault(unsaved);
    Blob sealed;
    protect({DWORD(bytes.size()), reinterpret_cast<BYTE *>(bytes.data())}, sealed, true);
    if (sealed.cbData > maxBytes)
        throw pb::Fault(unsaved);
    std::filesystem::create_directories(file_.parent_path());
    pb::writeAtomic(file_, pb::Bytes(sealed.pbData, sealed.pbData + sealed.cbData));
}
