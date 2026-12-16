// 同步授权使用当前 Windows 用户的 DPAPI 保护，附加熵由已解锁库、设备和文件路径共同派生。
#include "sync_binding.hpp"
#include <QCryptographicHash>
#include <QDataStream>
#include <QFileInfo>
#include <QIODevice>
#include <wincrypt.h>

namespace {
struct ClearBytes {
    QByteArray &bytes;
    ~ClearBytes() { SecureZeroMemory(bytes.data(), bytes.size()); }
};
struct ProtectedBlob : DATA_BLOB {
    ProtectedBlob() : DATA_BLOB{} {}
    ~ProtectedBlob() {
        if (pbData) {
            SecureZeroMemory(pbData, cbData);
            LocalFree(pbData);
        }
    }
};
DATA_BLOB entropy(const pb::Bytes &key) {
    return {static_cast<DWORD>(key.size()), const_cast<BYTE *>(key.data())};
}
}

SyncBinding::SyncBinding(const pb::Path &profile, const pb::Vault &vault, const QString &file) {
    const auto path = QFileInfo(file).absoluteFilePath().toCaseFolded().toUtf8();
    const auto id = QCryptographicHash::hash(path + '|' + QByteArray::fromStdString(vault.storage()->identity()),
                                            QCryptographicHash::Sha256).toHex();
    path_ = profile / ("webdav-sync-" + id.toStdString() + ".dpapi");
    entropy_ = vault.syncBindingKey(id.toStdString());
}
SyncBinding::~SyncBinding() { SecureZeroMemory(entropy_.data(), entropy_.size()); }
bool SyncBinding::exists() const { return std::filesystem::exists(path_); }
void SyncBinding::save(const SyncAccess &access) const {
    QByteArray bytes;
    ClearBytes wipe{bytes};
    QDataStream writer(&bytes, QIODevice::WriteOnly);
    writer.setVersion(QDataStream::Qt_6_8);
    auto password = QString::fromStdWString(access.server.password).toUtf8();
    auto key = QByteArray::fromStdString(access.remoteKey);
    ClearBytes wipePassword{password}, wipeKey{key};
    writer << access.address << QString::fromStdWString(access.server.user) << password << key;
    DATA_BLOB input{static_cast<DWORD>(bytes.size()), reinterpret_cast<BYTE *>(bytes.data())};
    ProtectedBlob sealed;
    auto extra = entropy(entropy_);
    if (writer.status() != QDataStream::Ok || bytes.size() > 128 * 1024 ||
        !CryptProtectData(&input, L"Gsync WebDAV", &extra, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &sealed))
        throw pb::Fault("无法在此 Windows 账号下保存同步授权。");
    pb::writeAtomic(path_, pb::Bytes(sealed.pbData, sealed.pbData + sealed.cbData));
}
std::shared_ptr<SyncAccess> SyncBinding::read() const {
    if (std::filesystem::file_size(path_) > 256 * 1024)
        throw pb::Fault("请断开后重新连接 WebDAV。");
    auto bytes = pb::readFile(path_);
    DATA_BLOB input{static_cast<DWORD>(bytes.size()), bytes.data()};
    auto extra = entropy(entropy_);
    ProtectedBlob clear;
    if (!CryptUnprotectData(&input, nullptr, &extra, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &clear))
        throw pb::Fault("无法读取本机同步授权，请断开后重新连接。");
    QDataStream reader(QByteArray::fromRawData(reinterpret_cast<char *>(clear.pbData), clear.cbData));
    reader.setVersion(QDataStream::Qt_6_8);
    auto access = std::make_shared<SyncAccess>();
    QString user;
    QByteArray password, key;
    ClearBytes wipePassword{password}, wipeKey{key};
    reader >> access->address >> user >> password >> key;
    if (!reader.atEnd() || reader.status() != QDataStream::Ok || access->address.isEmpty() || key.size() != 44)
        throw pb::Fault("同步授权无效，请断开后重新连接。");
    access->server.user = user.toStdWString();
    access->server.password = QString::fromUtf8(password).toStdWString();
    access->remoteKey = key.toStdString();
    return access;
}
void SyncBinding::remove() const { std::filesystem::remove(path_); }
