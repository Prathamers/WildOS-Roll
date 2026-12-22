/*
    SPDX-FileCopyrightText: 2026 Wild OS Developers <dev@wildos.io>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include "middleclicks.h"

#include <input.h>
#include <input_event.h>
#include <plugin.h>
#include <window.h>

#include <QPointF>
#include <QPointer>
#include <QTimer>

#include <chrono>

namespace WildOS
{

// Windows' autoscroll, for every app: press the wheel down and the window
// under the pointer scrolls towards wherever the mouse is moved, faster the
// further it goes from where the wheel was pressed.
//
// As on Windows, a click (press and let go without moving) starts it and it
// runs until the next click, a turn of the wheel or Escape; pressing, moving
// and letting go scrolls only while the wheel is held.
//
// Apps that do their own thing with the middle button keep it: browsers
// (which open links in new tabs with it and have their own autoscroll),
// LibreOffice (its own autoscroll), terminals (paste) and games, including
// anything full screen. The desktop, taskbar and other shell surfaces are
// not app windows and are left alone too.
//
// In Wild OS's own apps a click on something that takes a middle click, such
// as a tab or a folder, goes to the app. Pressing and moving there scrolls as
// anywhere else.
class Autoscroll : public KWin::Plugin, public KWin::InputEventFilter
{
    Q_OBJECT

public:
    Autoscroll();
    ~Autoscroll() override;

    bool pointerMotion(KWin::PointerMotionEvent *event) override;
    bool pointerButton(KWin::PointerButtonEvent *event) override;
    bool pointerAxis(KWin::PointerAxisEvent *event) override;
    bool keyboardKey(KWin::KeyboardKeyEvent *event) override;

private:
    static bool wanted(KWin::Window *window);
    void answered(quint64 press, MiddleClicks::Answer answer);
    void passOn(bool release);
    void start();
    void stop();
    void tick();

    // What a press waits for before it scrolls.
    enum class Waiting {
        Nothing,
        // The app's answer.
        Answer,
        // Something there takes a click: a move, or the button let go.
        Move,
    };

    MiddleClicks m_clicks;
    Waiting m_waiting = Waiting::Nothing;
    // Which press an answer is for.
    quint64 m_press = 0;
    quint32 m_nativeButton = 0;
    bool m_passing = false;

    QTimer m_timer;
    QPointer<KWin::Window> m_window;
    QPointF m_origin;
    QPointF m_pointer;
    // Fractions of a pixel carried to the next tick, so slow speeds still move.
    QPointF m_carry;
    std::chrono::steady_clock::time_point m_last;
    bool m_active = false;
    // The wheel is still down from the press that started it.
    bool m_held = false;
    // The pointer left the dead zone while the wheel was held.
    bool m_dragged = false;
    // Buttons whose press was swallowed, so their release is swallowed too.
    Qt::MouseButtons m_swallow;
    bool m_sending = false;
    bool m_scrolled = false;
};

}
