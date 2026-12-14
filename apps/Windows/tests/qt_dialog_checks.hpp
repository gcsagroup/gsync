#pragma once
#include <QString>
class QQuickWindow;
class Session;

namespace qtCheck {
// 在独立窗口入口和带复制按钮的编辑入口验证长密码换行与操作区稳定性，结束时保留 64 位预览。
void checkGeneratorLayout(QQuickWindow *window, bool editing);
// 逐窗验证密码操作与连接页取消均不提交；使用当前隔离测试库。
void exercisePasswordDialogs(QQuickWindow *window, Session &vault, const QString &id);
void exerciseConnectionDialogs(QQuickWindow *window, Session &vault);
// 用回环服务从设置到分类预览走完整用户流程，并验证取消、作用范围和写入结果。
void exerciseBookmarkAI(QQuickWindow *window, Session &vault, const QString &previews);
// 首次打开与移动主窗后重开都须在第一帧完成定位和绘制，取消不能提交路径。
void exerciseFilePickers(QQuickWindow *window, const QString &previews);
// 服务端选择目录必须关联服务端窗口，即使还有其他 Qt 主窗。
void exerciseServicePicker(QQuickWindow *window, const QString &directory);
// 实际打开授权窗口验证显式允许与默认拒绝，最后一项锁定当前测试会话。
void exerciseWebsitePermission(QQuickWindow *window, Session &vault);
}
