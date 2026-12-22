/*
    SPDX-FileCopyrightText: 2026 Wild OS Developers <dev@wildos.io>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "autoscroll.h"

#include <core/inputdevice.h>
#include <pointer_input.h>

#include <QFile>
#include <QHash>
#include <QLineF>
#include <QStandardPaths>

#include <cmath>

namespace WildOS
{

namespace
{
// Around the point where the wheel was pressed nothing scrolls, as on
// Windows, so the hand can rest.
constexpr qreal deadZone = 12;
// Pixels a second for each pixel the pointer is past the dead zone.
constexpr qreal speedPerPixel = 7;
// Pointer travel that turns a press into a press-and-drag.
constexpr qreal dragSlop = 6;
constexpr int frameMs = 16;

// Window classes, lower case, that keep the middle button for themselves.
const char *const ownMiddleButton[] = {
    "brave", "firefox", "mullvad", "librewolf", "floorp", "waterfox", "chromium", "chrome", "vivaldi",
    "opera", "edge",
    "libreoffice", "soffice",
    "konsole", "terminal", "kitty", "alacritty", "foot", "wezterm",
    "steam", "lutris", "heroic", "gamescope", "wine", ".exe",
    // Windows mode apps are real Windows apps with their own middle button.
    "wildos-rdp", "wildos-winmode",
};

// Kinds of app that pan or orbit with the middle button held (CAD, 3D,
// drawing, maps, editors with timelines, games). On Windows they keep it,
// as autoscroll there is something each app does for itself. Browsers and
// terminals are here too, so ones not named above (Zen, Pale Moon and the like)
// still open links in new tabs and paste.
const char *const ownMiddleCategories[] = {
    "Graphics", "2DGraphics", "3DGraphics", "VectorGraphics", "RasterGraphics", "Engineering",
    "Science", "Geography", "Maps", "Development", "IDE", "Game", "AudioVideoEditing",
    "Building", "WebBrowser", "TerminalEmulator",
};

// Whether the app's .desktop entry lets autoscroll in. A window with no
// entry to read is some app run from a file (an AppImage, a CAD package
// unpacked in a folder) that may well pan with the middle button, so it is
// left alone too.
bool desktopEntryWelcomes(const QString &desktopFileName)
{
    static QHash<QString, bool> known;
    if (desktopFileName.isEmpty()) {
        return false;
    }
    const auto found = known.constFind(desktopFileName);
    if (found != known.constEnd()) {
        return *found;
    }
    QString id = desktopFileName;
    if (!id.endsWith(QLatin1String(".desktop"))) {
        id += QLatin1String(".desktop");
    }
    bool welcome = false;
    QFile file(QStandardPaths::locate(QStandardPaths::GenericDataLocation, QLatin1String("applications/") + id));
    if (file.open(QIODevice::ReadOnly)) {
        welcome = true;
        while (!file.atEnd()) {
            const QString line = QString::fromUtf8(file.readLine()).trimmed();
            if (!line.startsWith(QLatin1String("Categories="))) {
                continue;
            }
            const QStringList categories = line.mid(11).split(QLatin1Char(';'), Qt::SkipEmptyParts);
            for (const char *own : ownMiddleCategories) {
                if (categories.contains(QLatin1String(own))) {
                    welcome = false;
                }
            }
            break;
        }
    }
    known.insert(desktopFileName, welcome);
    return welcome;
}

qreal along(qreal offset)
{
    const qreal past = std::abs(offset) - deadZone;
    if (past <= 0) {
        return 0;
    }
    return std::copysign(past * speedPerPixel, offset);
}
}

Autoscroll::Autoscroll()
    : KWin::InputEventFilter(KWin::InputFilterOrder::WindowAction)
    , m_clicks(QDBusConnection::sessionBus())
{
    m_timer.setInterval(frameMs);
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &Autoscroll::tick);
    KWin::input()->installInputEventFilter(this);
}

Autoscroll::~Autoscroll()
{
    if (m_active) {
        stop();
    }
    if (KWin::input()) {
        KWin::input()->uninstallInputEventFilter(this);
    }
}

bool Autoscroll::wanted(KWin::Window *window)
{
    if (!window || window->isDeleted() || window->isInternal() || window->isFullScreen()
        || !(window->isNormalWindow() || window->isDialog())) {
        return false;
    }
    const QString names = (window->resourceClass() + QLatin1Char(' ') + window->resourceName() + QLatin1Char(' ')
                           + window->desktopFileName())
                              .toLower();
    for (const char *own : ownMiddleButton) {
        if (names.contains(QLatin1String(own))) {
            return false;
        }
    }
    return desktopEntryWelcomes(window->desktopFileName());
}

void Autoscroll::answered(quint64 press, MiddleClicks::Answer answer)
{
    if (press != m_press || m_waiting != Waiting::Answer) {
        return;
    }
    m_waiting = Waiting::Nothing;
    if (!m_window || m_window->isDeleted()) {
        return;
    }
    // Pressed, moved and let go before the answer: that scroll is over.
    const bool over = m_dragged && !m_held;
    switch (answer) {
    case MiddleClicks::Button:
        // The app sees the button go up by itself if it is still down.
        if (m_held) {
            m_swallow &= ~Qt::MouseButtons(Qt::MiddleButton);
        }
        passOn(!m_held);
        return;
    case MiddleClicks::Click:
        if (!m_held && !m_dragged) {
            passOn(true);
            return;
        }
        if (m_held && !m_dragged) {
            m_waiting = Waiting::Move;
            return;
        }
        break;
    case MiddleClicks::Scroll:
        break;
    }
    if (!over) {
        start();
    }
}

// The button as KWin would have sent it, through its other filters too, so
// the window is raised as for any other click.
void Autoscroll::passOn(bool release)
{
    // Not to somewhere the pointer has gone on to since.
    if (!KWin::input() || KWin::input()->pointer()->hover() != m_window
        || (release && QLineF(m_origin, KWin::input()->pointer()->pos()).length() > dragSlop)) {
        return;
    }
    const auto time = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch());
    KWin::PointerInputRedirection *pointer = KWin::input()->pointer();
    m_passing = true;
    pointer->processButton(m_nativeButton, KWin::PointerButtonState::Pressed, time);
    pointer->processFrame();
    if (release) {
        pointer->processButton(m_nativeButton, KWin::PointerButtonState::Released, time);
        pointer->processFrame();
    }
    m_passing = false;
}

void Autoscroll::start()
{
    m_active = true;
    m_carry = {};
    m_last = std::chrono::steady_clock::now();
    KWin::input()->pointer()->setEffectsOverrideCursor(Qt::SizeAllCursor);
    m_timer.start();
}

void Autoscroll::stop()
{
    m_timer.stop();
    // A zero step ends the scroll the way lifting fingers off a touchpad
    // does, so no app carries it on with momentum of its own.
    if (m_scrolled && KWin::input()) {
        const auto time = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch());
        KWin::PointerInputRedirection *pointer = KWin::input()->pointer();
        m_sending = true;
        pointer->processAxis(KWin::PointerAxis::Vertical, 0, 0, KWin::PointerAxisSource::Continuous, false, time);
        pointer->processAxis(KWin::PointerAxis::Horizontal, 0, 0, KWin::PointerAxisSource::Continuous, false, time);
        pointer->processFrame();
        m_sending = false;
    }
    m_scrolled = false;
    m_active = false;
    m_held = false;
    m_window.clear();
    if (KWin::input()) {
        KWin::input()->pointer()->removeEffectsOverrideCursor();
    }
}

void Autoscroll::tick()
{
    if (!m_window || m_window->isDeleted()) {
        stop();
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const qreal seconds = std::chrono::duration<qreal>(now - m_last).count();
    m_last = now;

    const QPointF offset = m_pointer - m_origin;
    const QPointF move = QPointF(along(offset.x()), along(offset.y())) * seconds + m_carry;
    const QPointF whole(std::trunc(move.x()), std::trunc(move.y()));
    m_carry = move - whole;
    if (whole.isNull()) {
        return;
    }

    // Continuous scrolling in pixels, as a touchpad sends: apps scroll by
    // exactly this much instead of a whole wheel notch at a time.
    const auto time = std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch());
    KWin::PointerInputRedirection *pointer = KWin::input()->pointer();
    m_sending = true;
    if (whole.y() != 0) {
        pointer->processAxis(KWin::PointerAxis::Vertical, whole.y(), 0, KWin::PointerAxisSource::Continuous, false, time);
    }
    if (whole.x() != 0) {
        pointer->processAxis(KWin::PointerAxis::Horizontal, whole.x(), 0, KWin::PointerAxisSource::Continuous, false, time);
    }
    pointer->processFrame();
    m_sending = false;
    m_scrolled = true;
}

bool Autoscroll::pointerMotion(KWin::PointerMotionEvent *event)
{
    if (m_active || m_waiting != Waiting::Nothing) {
        m_pointer = event->position;
        if (m_held && QLineF(m_origin, m_pointer).length() > dragSlop) {
            m_dragged = true;
            if (m_waiting == Waiting::Move) {
                m_waiting = Waiting::Nothing;
                start();
            }
        }
    }
    return false;
}

bool Autoscroll::pointerButton(KWin::PointerButtonEvent *event)
{
    if (m_passing) {
        return false;
    }
    if (event->state == KWin::PointerButtonState::Released) {
        if (!(m_swallow & event->button)) {
            return false;
        }
        m_swallow &= ~Qt::MouseButtons(event->button);
        if (event->button == Qt::MiddleButton && m_waiting != Waiting::Nothing) {
            m_held = false;
            if (m_waiting == Waiting::Move) {
                m_waiting = Waiting::Nothing;
                // Once this release is dealt with.
                QMetaObject::invokeMethod(this, [this] {
                    passOn(true);
                }, Qt::QueuedConnection);
            }
            return true;
        }
        if (event->button == Qt::MiddleButton && m_active && m_held) {
            m_held = false;
            // Press, drag, let go: it ends with the wheel. A plain click
            // leaves it running until the next one.
            if (m_dragged) {
                stop();
            }
        }
        return true;
    }

    if (m_active) {
        // Any click ends it, and goes no further, as on Windows.
        stop();
        m_swallow |= event->button;
        return true;
    }

    // Another button takes over from a press still waiting.
    m_waiting = Waiting::Nothing;

    // Only the wheel on its own; with another button held it is the app's.
    if (event->button != Qt::MiddleButton || (event->buttons & ~Qt::MouseButtons(Qt::MiddleButton))) {
        return false;
    }
    KWin::Window *window = KWin::input()->pointer()->hover();
    if (!wanted(window)) {
        return false;
    }
    m_window = window;
    m_swallow |= Qt::MiddleButton;
    m_nativeButton = event->nativeButton;
    m_held = true;
    m_dragged = false;
    m_origin = event->position;
    m_pointer = event->position;
    if (m_clicks.knows(window->pid())) {
        m_waiting = Waiting::Answer;
        m_clicks.ask(window->pid(), window->mapToLocal(event->position), [this, press = ++m_press](MiddleClicks::Answer answer) {
            answered(press, answer);
        });
    } else {
        start();
    }
    return true;
}

bool Autoscroll::pointerAxis(KWin::PointerAxisEvent *event)
{
    Q_UNUSED(event)
    if (m_active && !m_sending) {
        stop();
        return true;
    }
    return false;
}

bool Autoscroll::keyboardKey(KWin::KeyboardKeyEvent *event)
{
    if (m_active && event->key == Qt::Key_Escape) {
        if (event->state == KWin::KeyboardKeyState::Pressed) {
            stop();
        }
        return true;
    }
    return false;
}

}
