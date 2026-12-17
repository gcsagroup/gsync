// 只使用 Windows 当前用户的标准登录启动项。命令行不携带目录、账号或密码。
#include "startup.hpp"
#include <QCoreApplication>
#include <QDir>
#include <windows.h>

namespace {
constexpr auto runKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr auto clientKey = L"Software\\GCSA\\Gsync";
constexpr auto argument = "--startup";
}

Startup::Startup(Program program, bool hidden, QObject *parent)
    : QObject(parent), name_(program == Program::Client ? L"Gsync" : L"Gsync-Server"), hidden_(hidden),
      command_(QStringLiteral("\"%1\" %2").arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath()),
                                              QString::fromLatin1(argument))) {}

bool Startup::requested(int argc, char **argv) {
    return argc == 2 && QByteArrayView(argv[1]) == argument;
}

bool Startup::enabled() const {
    // 便携版更换路径后，旧目录的登记不能使新副本显示为已开启。
    wchar_t value[MAX_PATH + 1]{};
    DWORD size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, runKey, name_, RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS
        && command_.compare(QString::fromWCharArray(value), Qt::CaseInsensitive) == 0;
}

void Startup::setEnabled(bool enable) {
    LSTATUS result = ERROR_SUCCESS;
    if (enable) {
        // Run 的命令长度有限，拒绝登记会被截断的带参数路径。
        if (command_.size() > MAX_PATH) {
            Q_EMIT failed(tr("开机启动"), tr("程序路径过长，请移到较短的路径后重新开启。"));
            return;
        }
        result = RegSetKeyValueW(HKEY_CURRENT_USER, runKey, name_, REG_SZ, command_.utf16(),
                                 DWORD((command_.size() + 1) * sizeof(wchar_t)));
    } else if (enabled()) {
        // 不删除另一个副本或另一个入口的启动项。
        result = RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, name_);
    }
    Q_EMIT changed();
    if (result != ERROR_SUCCESS || enabled() != enable)
        Q_EMIT failed(tr("开机启动"), tr("无法更改开机启动，请检查当前账号的启动项权限。"));
}

bool Startup::closeToTray() const {
    DWORD value{}, bytes = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, clientKey, L"CloseToTray", RRF_RT_REG_DWORD, nullptr, &value, &bytes)
               == ERROR_SUCCESS && value == 1;
}

void Startup::setCloseToTray(bool enable) {
    const DWORD value = enable;
    const auto result = RegSetKeyValueW(HKEY_CURRENT_USER, clientKey, L"CloseToTray", REG_DWORD, &value, sizeof(value));
    Q_EMIT closeToTrayChanged();
    if (result != ERROR_SUCCESS || closeToTray() != enable)
        Q_EMIT failed(tr("关闭时最小化到托盘"), tr("无法保存当前账号的托盘设置。"));
}
