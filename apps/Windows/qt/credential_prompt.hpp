#pragma once
#include <QString>
class QWindow;
class Session;

// 只向用户询问本次解锁期间的站点授权。关闭、锁定或界面加载失败都返回拒绝。
bool askWebsiteAccess(const Session &session, QWindow *owner, const QString &browser, const QString &origin);
