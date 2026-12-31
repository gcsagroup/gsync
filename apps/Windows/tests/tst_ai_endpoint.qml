// 使用真实 QML 输入框和本地合成地址核对切换信号，不发起网络请求。
import QtQuick
import QtTest
import "../qt/qml" as Client

Item {
    width: 520
    height: 300
    Client.AIEndpointField {
        id: endpoint
        width: 400
    }
    SignalSpy {
        id: changed
        target: endpoint
        signalName: "endpointEdited"
    }
    TestCase {
        name: "AIEndpoint"
        when: windowShown

        function init() {
            changed.clear()
            endpoint.load({provider:"ollama", defaultEndpoint:"http://127.0.0.1:11434",
                           endpoint:"https://saved.example/api"})
            compare(changed.count, 0)
        }

        // 手动改变目标或清空时立即提示外层清理，首尾空白不改变实际提交值。
        function test_manualEdit() {
            endpoint.text = " https://saved.example/api "
            compare(changed.count, 0)
            endpoint.text = "https://new.example/api"
            compare(changed.count, 1)
            endpoint.clear()
            compare(changed.count, 2)
        }

        // 重复选择同一地址不清理；切换协议时清空原筛选词且不误伤新配置。
        function test_selectionAndReload() {
            endpoint.selectAddress({address:endpoint.savedAddress})
            compare(changed.count, 0)
            endpoint.selectAddress({address:endpoint.cloudAddress})
            compare(changed.count, 1)
            endpoint.filterText = "no-match"
            endpoint.load({provider:"openai", endpoint:"https://next.example/v1"})
            compare(changed.count, 1)
            compare(endpoint.candidates.length, 1)
            compare(endpoint.candidates[0].address, "https://next.example/v1")
        }
    }
}
