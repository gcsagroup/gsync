import XCTest
import PBsyncCore
@testable import PBsyncApp

final class BookmarkAISettingsTests: XCTestCase {
    func testOldLocalModelIsPreservedAcrossProviderChangesAndInvalidSave() throws {
        let suite = "ai-settings-test-" + UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(suite)
        let legacy = "bookmarkAI." + Crypto.digest(Data(root.standardizedFileURL.path.utf8))
        defaults.set(["endpoint": "http://127.0.0.1:8000/v1", "model": "Qwen3.8-Flash-Next"], forKey: legacy)
        let store = BookmarkAISettingsStore(root: root, defaults: defaults)
        let original = try XCTUnwrap(store.load())
        XCTAssertEqual(original.provider, .custom)
        XCTAssertEqual(try store.load(provider: .openai)?.model, original.model)
        for provider in [BookmarkAIProvider.claude, .gemini, .grok] {
            XCTAssertNil(try store.load(provider: provider))
            var config = BookmarkAIService()
            config.provider = provider
            config.endpoint = "http://127.0.0.1:12345/v1"
            config.model = provider.rawValue + "-example"
            try store.save(config)
            XCTAssertEqual(try store.load()?.provider, provider)
        }
        for provider in [BookmarkAIProvider.claude, .gemini, .grok] {
            XCTAssertEqual(try store.load(provider: provider)?.model, provider.rawValue + "-example")
        }
        var invalid = original
        invalid.model = ""
        XCTAssertThrowsError(try store.save(invalid))
        XCTAssertEqual(try store.load()?.provider, .grok)
        try store.save(original)
        let reopened = BookmarkAISettingsStore(root: root, defaults: defaults)
        XCTAssertEqual(try reopened.load()?.model, "Qwen3.8-Flash-Next")
        XCTAssertEqual(try reopened.load()?.endpoint, original.endpoint)
    }
}
