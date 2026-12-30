// 只使用临时文件和合成口令。配置回读失败或无效保存都必须保留已存在的文件。
#include "service_profiles.hpp"
#include <QTemporaryDir>
#include <iostream>

namespace {
void require(bool ok) {
    if (!ok) throw std::runtime_error("服务配置校验失败");
}
}

int main() {
    try {
        QTemporaryDir folder;
        require(folder.isValid());
        const pb::Path root(folder.path().toStdWString());
        const auto file = root / L"webdav-server.dpapi";
        ServiceProfiles profiles(root);
        ServiceProfile first{folder.filePath("first"), "127.0.0.1", "test", "synthetic", 48101, false};
        ServiceProfile other{folder.filePath("second"), "127.0.0.1", "test", "synthetic", 48102, false};
        profiles.save(first);
        const auto original = pb::readFile(file);
        profiles.save(first);
        require(pb::readFile(file) == original);
        auto reject = [&](const ServiceProfile &invalid) {
            try { profiles.save(invalid); }
            catch (const pb::Fault &) { return; }
            throw std::runtime_error("无效配置覆盖了已有文件");
        };
        auto invalid = first;
        invalid.port = 65536;
        reject(invalid);
        invalid = first;
        invalid.directory = "relative";
        reject(invalid);
        invalid = first;
        invalid.password.clear();
        reject(invalid);
        require(pb::readFile(file) == original);
        profiles.save(other);
        require(profiles.find() == other && profiles.find(first.directory.toUpper() + "/") == first);
        profiles.save(first);
        require(profiles.find() == first && profiles.find(other.directory) == other);
        // 已有配置损坏时不允许以新记录覆盖唯一的恢复依据。
        pb::writeAtomic(file, pb::Bytes{1, 2, 3});
        reject(other);
        require(pb::readFile(file) == pb::Bytes{1, 2, 3});
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
