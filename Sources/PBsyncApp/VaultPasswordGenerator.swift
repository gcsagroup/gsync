// 独立生成器仅持有本次选项，字符集和默认值与 Android 一致。候选值的展示、复制与释放由面板负责。
struct VaultPasswordGenerator: Equatable {
    enum CharacterGroup: String, CaseIterable, Hashable {
        case lowercase = "a–z", uppercase = "A–Z", digits = "0–9", symbols = "@#%"

        var characters: String {
            switch self {
            case .lowercase: return "abcdefghijklmnopqrstuvwxyz"
            case .uppercase: return "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
            case .digits: return "0123456789"
            case .symbols: return "!@#$%&*+-_=?.:"
            }
        }
    }

    static let lengths = 8...64
    private(set) var length = 24
    private(set) var groups = Set(CharacterGroup.allCases)

    // 禁止通过成员初始化器绕过长度和非空字符组校验。
    init() {}

    /// 长度由滑块以整位调整。即使控件越界也不允许生成空密码或触发无限重抽。
    mutating func setLength(_ value: Int) {
        guard Self.lengths.contains(value) else { return }
        length = value
    }

    /// 不允许取消最后一组，忽略无效调整时界面不应更换候选密码。
    mutating func toggle(_ group: CharacterGroup) {
        if groups.contains(group) {
            if groups.count > 1 { groups.remove(group) }
        } else {
            groups.insert(group)
        }
    }

    /// 用系统随机源在启用字符的并集中均匀选取。缺少任何一组时整串重抽，不为字符类别预留固定位置。
    func generate() -> String {
        let alphabet = groups.flatMap { group in group.characters.utf8.map { ($0, group) } }
        var random = SystemRandomNumberGenerator()
        var bytes = [UInt8](repeating: 0, count: length)
        defer { for index in bytes.indices { bytes[index] = 0 } }
        while true {
            var present = Set<CharacterGroup>()
            for index in bytes.indices {
                let (byte, group) = alphabet[Int.random(in: alphabet.indices, using: &random)]
                bytes[index] = byte
                present.insert(group)
            }
            if present == groups { return String(decoding: bytes, as: UTF8.self) }
        }
    }
}
