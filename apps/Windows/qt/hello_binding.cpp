// 本机记录由 DPAPI 校验账号和库范围，解开记录只能得到 Passport 密文，仍须本人验证才能解锁。
#include "hello_binding.hpp"
#include "login_actions.hpp"
#include "passport_key.hpp"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <wincrypt.h>

namespace {
constexpr size_t nonceSize = 16, recordSize = nonceSize + 256;
constexpr auto invalidRecord = "此保险库的 Windows Hello 授权不可用，请用主密码解锁并重新启用。";

QByteArray digest(const QByteArray &value) {
    return QCryptographicHash::hash(value, QCryptographicHash::Sha256);
}

// 规范化路径不解析快捷方式或访问目标磁盘。不同路径的副本、同路径新建的库分别授权。
pb::Path directory(const pb::Path &profile, const QString &file) {
    const auto path = QDir::cleanPath(QDir::fromNativeSeparators(file)).toCaseFolded();
    return profile / L"hello-v1" / digest(path.toUtf8()).toHex().toStdString();
}

std::wstring keyId(const QByteArray &scope, const pb::Bytes &record) {
    const QByteArray nonce(reinterpret_cast<const char *>(record.data()), nonceSize);
    return QString::fromLatin1(digest(scope + nonce).toHex()).toStdWString();
}

// 外层 DPAPI 不允许弹窗，阻止跨账号复制和篡改后将不可信密文传给 Passport 私钥操作。
pb::Bytes envelope(const QByteArray &scope, const pb::Bytes &bytes, bool save) {
    DATA_BLOB input{DWORD(bytes.size()), const_cast<BYTE *>(bytes.data())};
    DATA_BLOB extra{DWORD(scope.size()), reinterpret_cast<BYTE *>(const_cast<char *>(scope.constData()))};
    DATA_BLOB output{};
    const auto ok = save
        ? CryptProtectData(&input, L"Gsync Windows Hello", &extra, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output)
        : CryptUnprotectData(&input, nullptr, &extra, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output);
    if (!ok)
        throw pb::Fault(save ? "无法在当前 Windows 账号下保存授权。" : invalidRecord);
    std::unique_ptr<BYTE, decltype(&LocalFree)> release(output.pbData, LocalFree);
    return {output.pbData, output.pbData + output.cbData};
}
}

HelloBinding::HelloBinding(const pb::Path &profile, const QString &file, const pb::Bytes &salt) {
    const pb::Path local(file.toStdWString());
    if (!local.is_absolute() || !pb::SqlVault::hasFileSuffix(local) || salt.size() != 16)
        throw pb::Fault("请选择本地保险库。");
    const auto folder = directory(profile, file);
    scope_ = digest(QByteArray::fromStdString(folder.filename().string()) +
                    QByteArray(reinterpret_cast<const char *>(salt.data()), salt.size()));
    path_ = folder / scope_.toHex().toStdString();
}

bool HelloBinding::hasRecords(const pb::Path &profile, const QString &file) {
    const pb::Path local(file.toStdWString());
    std::error_code error;
    return local.is_absolute() && pb::SqlVault::hasFileSuffix(local) &&
           std::filesystem::is_directory(directory(profile, file), error);
}

pb::Bytes HelloBinding::read() const {
    QFile file(path_);
    // 在已打开的句柄上限制实际读取量，不信任配置文件报告的长度。
    if (!file.open(QIODevice::ReadOnly))
        throw pb::Fault(invalidRecord);
    const auto data = file.read(4097);
    if (data.isEmpty() || data.size() > 4096 || !file.atEnd())
        throw pb::Fault(invalidRecord);
    auto record = envelope(scope_, pb::Bytes(data.begin(), data.end()), false);
    if (record.size() != recordSize)
        throw pb::Fault(invalidRecord);
    return record;
}

bool HelloBinding::registered() const {
    try {
        read();
        return true;
    } catch (const pb::Fault &) {
        return false;
    }
}

HelloBinding::Enrollment::Enrollment(const pb::Path &profile, const QString &file, HWND owner, const pb::SqlVault &store) {
    HelloBinding binding(profile, file, store.fileSalt());
    path_ = binding.path_;
    // 每次申请独立的系统密钥，旧请求迟到或取消时不得删除后来成功的授权。
    auto record = pb::randomBytes(nonceSize);
    id_ = keyId(binding.scope_, record);
    auto wrapped = pb::passport::wrap(id_, owner, store.recoveryKey());
    try {
        record.insert(record.end(), wrapped.begin(), wrapped.end());
        sealed_ = envelope(binding.scope_, record, true);
    } catch (...) {
        pb::passport::erase(id_);
        throw;
    }
}

HelloBinding::Enrollment::~Enrollment() {
    if (!id_.empty()) {
        try {
            pb::passport::erase(id_);
        } catch (const pb::Fault &) {
            // 未发布的密文随对象销毁，即使系统清理失败，孤立的私钥也无法恢复保险库。
            qWarning("Windows Hello 未发布的系统密钥清理失败。");
        }
    }
}

void HelloBinding::Enrollment::commit() {
    std::filesystem::create_directories(path_.parent_path());
    pb::writeAtomic(path_, sealed_);
    id_.clear();
}

std::shared_ptr<pb::SqlVault> HelloBinding::unlock(const pb::Path &profile, const QString &file, HWND owner,
                                                   const std::atomic_bool &cancelled) {
    const pb::Path path(file.toStdWString());
    const auto salt = pb::SqlVault::readFileSalt(path);
    HelloBinding binding(profile, file, salt);
    const auto record = binding.read();
    std::shared_ptr<pb::SqlVault> store;
    if (cancelled) throw pb::Fault("已取消 Windows Hello 验证。");
    pb::passport::unwrap(keyId(binding.scope_, record), owner, {record.begin() + nonceSize, record.end()},
                         [&](const pb::Bytes &bytes) {
        if (cancelled) throw pb::Fault("已取消 Windows Hello 验证。");
        auto key = pb::base64(bytes);
        pb::ui::WipeBuffer clear{key};
        store = pb::SqlVault::open(path, key, true);
        // 等待系统提示时文件仍可能被替换，必须复核实际打开的库。
        if (store->fileSalt() != salt) throw pb::Fault(invalidRecord);
    });
    return store;
}

void HelloBinding::remove() const {
    const auto record = read();
    pb::passport::erase(keyId(scope_, record));
    std::filesystem::remove(path_);
    // 仅尝试移除空目录，保留同一路径下其他文件盐对应的独立授权。
    std::error_code ignored;
    std::filesystem::remove(path_.parent_path(), ignored);
}
