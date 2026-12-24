/*
    SPDX-FileCopyrightText: 2026 Wild OS Developers <dev@wildos.io>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include <effect/quickeffect.h>

#include <KConfigWatcher>

#include <QElapsedTimer>
#include <QPointF>
#include <QTimer>

#include <memory>

class QAction;

namespace KWin
{
class IdleDetector;
}

namespace WildOS
{

class WakeSpy;

// The screen saver (Settings > Personalisation > Screen saver). KWin draws
// it as a scene of its own on each screen, the way Overview is drawn: the
// saver (WildOS.ScreenSavers) fills every monitor, KWin keeps the input, and
// the desktop is not drawn underneath while it runs.
//
// It starts after the time chosen without a key, click or the pointer moving,
// using KWin's own idle timer, which waits while an app is keeping the screen
// awake (a video playing, a call). It does not start over a full screen
// window either, games included, which do not always ask. Any key, click,
// scroll, touch or real pointer movement stops it, and that input goes no
// further. With "ask for my password" on, the screen locks first, so the
// lock screen is what comes back. It runs over the lock screen too, after
// the same wait, as Windows' screen saver does, or as soon as the screen
// locks when Screen lock's "When the PC is idle" says so.
//
// While the screens are off it draws nothing; on battery it draws fewer
// frames. Settings' Preview button runs it on D-Bus. A hot corner or the
// "Start the screen saver" shortcut starts the chosen saver at once, which
// then behaves as if it had come on by itself.
class ScreenSaverEffect : public KWin::QuickSceneEffect
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.wildos.ScreenSaver")
    // A saver to show instead of the chosen one, for Preview.
    Q_PROPERTY(QString previewSaver READ previewSaver NOTIFY previewSaverChanged)
    Q_PROPERTY(bool onBattery READ onBattery NOTIFY onBatteryChanged)
    // False while every screen is off, when there is nothing to draw for.
    Q_PROPERTY(bool screensOn READ screensOn NOTIFY screensOnChanged)

public:
    ScreenSaverEffect();
    ~ScreenSaverEffect() override;

    QString previewSaver() const { return m_previewSaver; }
    bool onBattery() const { return m_onBattery; }
    bool screensOn() const { return m_screensOn; }

    int requestedEffectChainPosition() const override { return 99; }
    // KWin's own answer is "never while the screen is locked", made for
    // Overview and the like. The saver is meant to draw over the lock screen
    // (its wait running on while locked, or "When the PC is idle: show the
    // screen saver"), and with that answer it ran there unseen: the lock
    // screen showed and the first key only woke the hidden saver.
    bool isActive() const override { return isRunning(); }

    // From the input spy while running: a key, click, scroll or touch, or
    // the pointer moved by this much since the saver started.
    void input(const QPointF &moved = {});

public Q_SLOTS:
    // D-Bus: org.wildos.ScreenSaver at /WildOS/ScreenSaver on KWin's name.
    Q_SCRIPTABLE void Preview(const QString &saver);
    // The chosen saver, now, idle or not and whether or not it comes on by
    // itself.
    Q_SCRIPTABLE void Start();
    Q_SCRIPTABLE void Stop();

Q_SIGNALS:
    void previewSaverChanged();
    void onBatteryChanged();
    void screensOnChanged();

protected:
    QVariantMap initialProperties(KWin::Output *screen) override;

private Q_SLOTS:
    void batteryPropertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);

private:
    void loadConfig();
    void watchLockedIdle();
    void becameIdle();
    void tryStart();
    // grace: input in the first moment doesn't stop it (the click on
    // Preview, the hand leaving the keyboard after Win+L).
    void start(bool grace = false);
    void wake();
    void finish();
    void showPointer();
    bool blocked() const;
    void watchScreens();
    void updateScreensOn();
    void watchBattery();
    void setOnBattery(bool on);

    KConfigWatcher::Ptr m_configWatcher;
    std::unique_ptr<KWin::IdleDetector> m_idle;
    // The shorter wait back to the saver from a lock screen nobody uses.
    std::unique_ptr<KWin::IdleDetector> m_lockedIdle;
    bool m_enabled = false;
    int m_minutes = 5;
    bool m_askPassword = false;
    // Starts as soon as the screen locks.
    bool m_onLock = false;
    bool m_idleNow = false;
    // While idle but kept from starting (a full screen game), it looks
    // again now and then.
    QTimer m_retry;
    std::unique_ptr<WakeSpy> m_spy;
    QElapsedTimer m_since;
    // How far the pointer had moved when the grace ran out: movement in the
    // grace doesn't count towards waking it either.
    QPointF m_graceMoved;
    bool m_grace = false;
    bool m_locking = false;
    // The pointer is out of sight while the saver runs (#496).
    bool m_pointerHidden = false;
    QTimer m_lockFallback;
    // When the saver's own wake last asked for the lock screen.
    QElapsedTimer m_lockAsked;
    QString m_previewSaver;
    bool m_onBattery = false;
    bool m_screensOn = true;
    std::unique_ptr<QAction> m_startAction;
};

}
