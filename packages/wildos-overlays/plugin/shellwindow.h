#pragma once

#include <QObject>
#include <QQmlEngine>

class QWindow;

// Ordinary windows the shell opens on an app's behalf, such as a minimised
// file copy. The taskbar knows a window by its app id, which Qt takes from
// the application when the window is shown, so these would all be Plasma's.
class ShellWindow : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    // The shell's own process, to tell its windows from the app's.
    Q_PROPERTY(qint64 pid READ pid CONSTANT)

public:
    using QObject::QObject;
    qint64 pid() const;

    // Shows the window minimised, as one of appId's, so its taskbar button
    // is there without the window coming up first or taking the keyboard.
    Q_INVOKABLE void showMinimised(QWindow *window, const QString &appId);
};
