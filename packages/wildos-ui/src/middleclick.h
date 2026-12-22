#pragma once

#include <QObject>
#include <QPointer>
#include <QWindow>

// What a middle click is for in a Wild OS app: closing a tab, opening a
// folder in a new tab, or nothing, and then it scrolls the page as on
// Windows.
//
// Autoscroll is a KWin plugin (wildos-shell), as it works in every app, and
// KWin cannot see what is under the pointer inside a window. It took every
// middle click for itself, so none reached the tabs (D413). Now each app
// that loads WildOS.UI makes itself known to it, and KWin asks the app about
// the place clicked before it decides.
class MiddleClick : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.wildos.AutoscrollApp")

public:
    // Shared with wildos-shell's autoscroll/middleclicks.h.
    enum Answer {
        Scroll = 0,
        // Something here takes a click. Pressing and moving still scrolls.
        Click = 1,
        // Something here needs the button itself, such as a remote desktop.
        Button = 2,
    };

    explicit MiddleClick(QObject *parent = nullptr);

    bool eventFilter(QObject *watched, QEvent *event) override;

public Q_SLOTS:
    // For the place in the window the pointer is in, in its coordinates.
    int WantsMiddleClick(double x, double y) const;

private:
    void announce();

    QPointer<QWindow> m_window;
};
