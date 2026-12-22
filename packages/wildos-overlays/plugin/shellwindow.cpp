#include "shellwindow.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QWindow>

qint64 ShellWindow::pid() const
{
    return QCoreApplication::applicationPid();
}

void ShellWindow::showMinimised(QWindow *window, const QString &appId)
{
    if (!window) {
        return;
    }
    const QString own = QGuiApplication::desktopFileName();
    QGuiApplication::setDesktopFileName(appId);
    window->showMinimized();
    QGuiApplication::setDesktopFileName(own);
}
