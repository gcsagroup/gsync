// 仅在临时目录中模拟升级、旧路径和存储损坏，确认不可用的提示不会变成可自动恢复的位置。
#include "vault_locations.hpp"
#include <QTemporaryDir>
#include <iostream>

int main() {
    QTemporaryDir temp;
    if (!temp.isValid()) return 2;
    const pb::Path profile(temp.path().toStdWString());
    const QString local = temp.filePath("测试.GSYNC");
    auto verify = [&](const QByteArray &bytes, const QString &expected = {}) {
        QFile file(temp.filePath("last-location"));
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.flush())
            return false;
        file.close();
        return vaultLocations::recent(profile) == expected;
    };
    if (!vaultLocations::recent(profile).isEmpty() || !verify(local.toUtf8(), local) ||
        vaultLocations::vaultParent(local) != temp.path()) return 3;
    const QString remote = "HTTPS://example.invalid:8443/dir%20one/";
    if (!verify(remote.toUtf8(), remote) || !vaultLocations::vaultParent(remote).isEmpty()) return 4;
    for (const auto &invalid : QList<QByteArray>{
             "relative.gsync", "C:/old.pbsync", "C:/bad\nname.gsync", QByteArray("C:/a") + '\0' + "b.gsync",
             QByteArray("C:/") + char(0xff) + ".gsync", "https://", "https://user@example.invalid/",
             "https://example.invalid:0/", "https://example.invalid/?test", "https://example.invalid/#test",
             QByteArray("C:/") + QByteArray(131072, 'a') + ".gsync"}) {
        if (!verify(invalid)) {
            std::cerr << "接受了不完整或无效的最近位置记录\n";
            return 5;
        }
    }
}
