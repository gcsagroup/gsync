#pragma once
#include <QString>
class QQuickWindow;
class QObject;
class Session;
class DavService;

namespace qtCheck {
// 确认框必须同时展示操作对象、影响说明和两个决策按钮，默认焦点只能在取消上。
QObject *checkRemovalDialog(QQuickWindow *window, const QString &name, const QString &actionName);
// 两个入口都从底部复制，只有编辑入口能填入草稿。验证字符选择、长密码换行与布局稳定性。
void checkGeneratorLayout(QQuickWindow *window, bool editing);
// 逐窗验证密码操作与连接页取消均不提交；使用当前隔离测试库。
void exercisePasswordDialogs(QQuickWindow *window, Session &vault, const QString &id, const QString &previews);
// 预检使用只读系统接口。调用方须在进程内接收登录选项链接，测试不更改系统设置。
void exerciseHelloDialog(QQuickWindow *window, Session &vault, const QString &previews);
void exerciseConnectionDialogs(QQuickWindow *window, Session &vault);
// 回环 WebDAV 与独立测试库验证连接授权、双向修订交换、离线重连和解除绑定。
void exerciseLocalSync(QQuickWindow *window, Session &vault, DavService &server, const QString &folder,
                       const QString &previews);
// 用回环服务从设置到分类预览走完整用户流程，并验证取消、作用范围和写入结果。
void exerciseBookmarkAI(QQuickWindow *window, Session &vault, const QString &previews);
// 首次打开与移动主窗后重开都须在第一帧完成定位和绘制，取消不能提交路径。
void exerciseFilePickers(QQuickWindow *window, const QString &previews);
// 服务端选择目录必须关联服务端窗口，即使还有其他 Qt 主窗。
void exerciseServicePicker(QQuickWindow *window, const QString &directory);
// 独立的临时目录和回环监听，验证登录恢复、换目录及损坏配置的拒绝路径。
void exerciseServiceProfiles(const QString &directory);
// 实际打开授权窗口验证显式允许与默认拒绝，最后一项锁定当前测试会话。
void exerciseWebsitePermission(QQuickWindow *window, Session &vault);
}
