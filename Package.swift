// swift-tools-version: 5.9
import PackageDescription

let package = Package(
    name: "PBsync",
    platforms: [.macOS(.v14), .iOS(.v17)],
    products: [
        .library(name: "PBsyncCore", targets: ["PBsyncCore"]),
        .executable(name: "PBsyncApp", targets: ["PBsyncApp"]),
        .executable(name: "pbsync", targets: ["PBsyncCLI"])
    ],
    dependencies: [.package(url: "https://github.com/weichsel/ZIPFoundation.git", exact: "0.9.20")],
    targets: [
        .target(name: "BookmarkReader"),
        .target(name: "VaultFormat", resources: [.copy("schema.sql")]),
        // CommonCrypto 版 SQLCipher 静态链接，禁止自动回退为系统明文 SQLite。
        .target(name: "SQLCipher", exclude: ["README.md","LICENSE.txt","OpenSSL-LICENSE.txt","zlib-LICENSE.txt"],
                cSettings: [.define("SQLITE_HAS_CODEC"), .define("SQLCIPHER_CRYPTO_CC"), .define("SQLITE_TEMP_STORE", to: "3"),
                            .define("SQLITE_THREADSAFE", to: "1"), .define("SQLITE_OMIT_LOAD_EXTENSION"),
                            .define("SQLITE_EXTRA_INIT", to: "sqlcipher_extra_init"), .define("SQLITE_EXTRA_SHUTDOWN", to: "sqlcipher_extra_shutdown")],
                linkerSettings: [.linkedFramework("Security")]),
        .target(name: "UnifiedVault", dependencies: ["SQLCipher"], exclude: ["JSON-LICENSE.txt"],
                cxxSettings: [.define("SQLITE_HAS_CODEC")], linkerSettings: [.linkedFramework("Foundation"), .linkedFramework("Security")]),
        .target(name: "PBsyncCore", dependencies: ["UnifiedVault", "VaultFormat", "BookmarkReader", .product(name: "ZIPFoundation", package: "ZIPFoundation")]),
        .executableTarget(name: "PBsyncApp", dependencies: ["PBsyncCore"]),
        .executableTarget(name: "PBsyncCLI", dependencies: ["PBsyncCore"]),
        // 测试直接在内存构造多文件 Safari 包，不依赖真实浏览器导出或设备文件。
        .testTarget(name: "PBsyncCoreTests", dependencies: ["PBsyncCore", .product(name: "ZIPFoundation", package: "ZIPFoundation")]),
        .testTarget(name: "PBsyncAppTests", dependencies: ["PBsyncApp", "PBsyncCore"])
    ],
    cxxLanguageStandard: .cxx20
)
