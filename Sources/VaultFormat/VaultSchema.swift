// 所有原生客户端使用同一份建库 SQL。SwiftPM 负责在应用和扩展中定位资源包。
import Foundation
public enum VaultSchema {
    public static func load() throws -> String {
        guard let url = Bundle.module.url(forResource: "schema", withExtension: "sql") else { throw CocoaError(.fileNoSuchFile) }
        return try String(contentsOf: url, encoding: .utf8)
    }
}
