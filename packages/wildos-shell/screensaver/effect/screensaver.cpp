/*
    SPDX-FileCopyrightText: 2026 Wild OS Developers <dev@wildos.io>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "screensaver.h"

#include <core/output.h>
#include <effect/effecthandler.h>
#include <effect/effectwindow.h>
#include <idledetector.h>
#include <input.h>
#include <input_event.h>
#include <input_event_spy.h>

#include <KConfigGroup>
#include <KGlobalAccel>
#include <KSharedConfig>

#include <QAction>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>

#include <cmath>
#include <utility>

using namespace std::chrono_literals;

namespace WildOS
{

namespace
{
// A mouse on a desk shifts by a pixel or two now and then; this much
// movement means someone moved it.
constexpr qreal moveToWake = 12;
// The click on Preview, and the hand leaving the mouse after it, are not
// meant to stop the preview straight away.
constexpr qint64 previewGraceMs = 1200;
// Locking first, the saver stays until the lock screen is up, or this long.
constexpr int lockWaitMs = 3000;
// A lock the saver's own wake asked for that is slower than lockWaitMs is
// still known as such for this long, so it doesn't bring the saver back.
constexpr qint64 lockAskedMs = 15000;
}

// Watches all input while the saver runs. KWin hands it every event before
// anything else sees it; the saver itself keeps the input from reaching the
// apps underneath.
class WakeSpy : public KWin::InputEventSpy
{
public:
    explicit WakeSpy(ScreenSaverEffect *effect)
        : m_effect(effect)
    {
    }

    void pointerMotion(KWin::PointerMotionEvent *event) override
    {
        m_moved += event->delta;
        m_effect->input(m_moved);
    }
    void pointerButton(KWin::PointerButtonEvent *event) override
    {
        if (event->state == KWin::PointerButtonState::Pressed) {
            m_effect->input();
        }
    }
    void pointerAxis(KWin::PointerAxisEvent *) override
    {
        m_effect->input();
    }
    void keyboardKey(KWin::KeyboardKeyEvent *event) override
    {
        if (event->state == KWin::KeyboardKeyState::Pressed) {
            m_effect->input();
        }
    }
    void touchDown(qint32, const QPointF &, std::chrono::microseconds) override
    {
        m_effect->input();
    }
    void tabletToolTipEvent(KWin::TabletEvent *) override
    {
        m_effect->input();
    }

private:
    ScreenSaverEffect *m_effect;
    QPointF m_moved;
};

ScreenSaverEffect::ScreenSaverEffect()
    : m_configWatcher(KConfigWatcher::create(KSharedConfig::openConfig(QStringLiteral("wildosrc"))))
{
    setSource(QUrl(QStringLiteral("qrc:/wildos/screensaver/Screen.qml")));

    connect(m_configWatcher.data(), &KConfigWatcher::configChanged, this, [this](const KConfigGroup &group) {
        if (group.name() == QLatin1String("ScreenSaver")) {
            loadConfig();
        }
    });
    loadConfig();

    m_retry.setInterval(30s);
    connect(&m_retry, &QTimer::timeout, this, &ScreenSaverEffect::tryStart);

    m_lockFallback.setSingleShot(true);
    m_lockFallback.setInterval(lockWaitMs);
    connect(&m_lockFallback, &QTimer::timeout, this, &ScreenSaverEffect::finish);

    // The saver goes once the lock screen its own wake asked for is up. A
    // lock that comes up on its own (its own wait) leaves it running, as on
    // Windows, where the screen saver's wait counts locked or not. With
    // "When the PC is idle: show the screen saver", any other lock (its own
    // wait, Win+L) starts the saver over the lock screen at once; waking it
    // shows the lock screen, which still wants the password.
    connect(KWin::effects, &KWin::EffectsHandler::screenLockingChanged, this, [this](bool locked) {
        watchLockedIdle();
        if (!locked) {
            return;
        }
        const bool askedFor = m_lockAsked.isValid() && m_lockAsked.elapsed() < lockAskedMs;
        m_lockAsked.invalidate();
        if (isRunning()) {
            if (m_locking) {
                finish();
            }
            return;
        }
        if (!askedFor && m_enabled && m_onLock && !blocked()) {
            start(true);
        }
    });

    watchScreens();
    watchBattery();

    // No key of its own until one is chosen in Settings > Keyboard >
    // Keyboard shortcuts.
    m_startAction = std::make_unique<QAction>();
    m_startAction->setObjectName(QStringLiteral("Wild OS screen saver"));
    m_startAction->setText(QStringLiteral("Start the screen saver"));
    KGlobalAccel::self()->setDefaultShortcut(m_startAction.get(), {});
    KGlobalAccel::self()->setShortcut(m_startAction.get(), {});
    connect(m_startAction.get(), &QAction::triggered, this, &ScreenSaverEffect::Start);

    QDBusConnection::sessionBus().registerObject(QStringLiteral("/WildOS/ScreenSaver"), QStringLiteral("org.wildos.ScreenSaver"), this,
                                                 QDBusConnection::ExportScriptableSlots);
}

ScreenSaverEffect::~ScreenSaverEffect()
{
    showPointer();
    QDBusConnection::sessionBus().unregisterObject(QStringLiteral("/WildOS/ScreenSaver"));
    if (m_idle) {
        KWin::input()->removeIdleDetector(m_idle.get());
    }
    if (m_lockedIdle) {
        KWin::input()->removeIdleDetector(m_lockedIdle.get());
    }
    if (m_spy) {
        KWin::input()->uninstallInputEventSpy(m_spy.get());
    }
}

QVariantMap ScreenSaverEffect::initialProperties(KWin::Output *screen)
{
    Q_UNUSED(screen)
    return {{QStringLiteral("effect"), QVariant::fromValue(this)}};
}

void ScreenSaverEffect::loadConfig()
{
    KSharedConfig::Ptr config = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    config->reparseConfiguration();
    const KConfigGroup fresh = config->group(QStringLiteral("ScreenSaver"));
    const bool enabled = fresh.readEntry("Enabled", false);
    const int minutes = qBound(1, fresh.readEntry("StartAfter", 5), 120);
    m_askPassword = fresh.readEntry("AskPassword", false);
    m_onLock = fresh.readEntry("OnLock", false);
    const bool wasEnabled = std::exchange(m_enabled, enabled);
    const int hadMinutes = std::exchange(m_minutes, minutes);
    watchLockedIdle();

    if (enabled == wasEnabled && minutes == hadMinutes && (m_idle != nullptr) == enabled) {
        return;
    }
    if (m_idle) {
        KWin::input()->removeIdleDetector(m_idle.get());
        m_idle.reset();
    }
    m_idleNow = false;
    m_retry.stop();
    if (!m_enabled) {
        if (isRunning() && m_previewSaver.isEmpty()) {
            finish();
        }
        return;
    }
    // KWin's idle timer: KWin marks it as held while any app is keeping the
    // screen awake.
    m_idle = std::make_unique<KWin::IdleDetector>(std::chrono::minutes(m_minutes));
    connect(m_idle.get(), &KWin::IdleDetector::idle, this, &ScreenSaverEffect::becameIdle);
    connect(m_idle.get(), &KWin::IdleDetector::resumed, this, [this]() {
        m_idleNow = false;
        m_retry.stop();
    });
    KWin::input()->addIdleDetector(m_idle.get());
}

// With the saver chosen for the lock screen, a lock screen left alone for a
// minute goes back to it, instead of waiting the whole time set for the
// desktop (#453).
void ScreenSaverEffect::watchLockedIdle()
{
    const bool want = m_enabled && m_onLock && m_minutes > 1 && KWin::effects->isScreenLocked();
    if (want == (m_lockedIdle != nullptr)) {
        return;
    }
    if (!want) {
        KWin::input()->removeIdleDetector(m_lockedIdle.get());
        m_lockedIdle.reset();
        return;
    }
    m_lockedIdle = std::make_unique<KWin::IdleDetector>(1min);
    connect(m_lockedIdle.get(), &KWin::IdleDetector::idle, this, [this]() {
        if (!isRunning() && m_screensOn && !blocked()) {
            start();
        }
    });
    KWin::input()->addIdleDetector(m_lockedIdle.get());
}

void ScreenSaverEffect::becameIdle()
{
    m_idleNow = true;
    tryStart();
}

// Not over a full screen window (a video, a game), and not while another
// full screen effect such as Overview is open. Over the lock screen it does
// run, after the same wait (D169); what the locked desktop holds behind it
// doesn't count then.
bool ScreenSaverEffect::blocked() const
{
    if (KWin::effects->hasActiveFullScreenEffect()) {
        return true;
    }
    if (KWin::effects->isScreenLocked()) {
        return false;
    }
    const auto windows = KWin::effects->stackingOrder();
    for (KWin::EffectWindow *window : windows) {
        if (window->isFullScreen() && !window->isDeleted() && !window->isMinimized() && window->isOnCurrentDesktop() && window->isVisible()) {
            return true;
        }
    }
    return false;
}

void ScreenSaverEffect::tryStart()
{
    if (!m_idleNow || isRunning() || !m_enabled) {
        m_retry.stop();
        return;
    }
    if (blocked()) {
        // Idle still, but kept out: looks again in a while, so it does come
        // on once the game is closed and nobody has come back.
        m_retry.start();
        return;
    }
    m_retry.stop();
    start();
}

void ScreenSaverEffect::start(bool grace)
{
    m_since.start();
    m_grace = grace;
    m_graceMoved = {};
    m_locking = false;
    if (!m_spy) {
        m_spy = std::make_unique<WakeSpy>(this);
        KWin::input()->installInputEventSpy(m_spy.get());
    }
    setRunning(true);
    // KWin counts these, so each one is matched in showPointer.
    if (isRunning() && !m_pointerHidden) {
        m_pointerHidden = true;
        KWin::effects->hideCursor();
    }
}

void ScreenSaverEffect::showPointer()
{
    if (m_pointerHidden) {
        m_pointerHidden = false;
        KWin::effects->showCursor();
    }
}

void ScreenSaverEffect::Preview(const QString &saver)
{
    if (isRunning() || KWin::effects->isScreenLocked()) {
        return;
    }
    m_previewSaver = saver.isEmpty() ? QStringLiteral("blank") : saver;
    Q_EMIT previewSaverChanged();
    start(true);
}

// The shortcut and the hot corner both come here from inside KWin's input
// handling, so it starts once that is done. Over a full screen window it
// starts all the same, as it was asked for. With "ask for my password" on,
// waking it locks the screen, the same as when it comes on by itself.
void ScreenSaverEffect::Start()
{
    QMetaObject::invokeMethod(
        this,
        [this]() {
            if (isRunning() || KWin::effects->hasActiveFullScreenEffect()) {
                return;
            }
            start(true);
        },
        Qt::QueuedConnection);
}

void ScreenSaverEffect::Stop()
{
    if (isRunning()) {
        finish();
    }
}

void ScreenSaverEffect::input(const QPointF &moved)
{
    if (!isRunning() || m_locking) {
        return;
    }
    if (m_grace && m_since.elapsed() < previewGraceMs) {
        if (!moved.isNull()) {
            m_graceMoved = moved;
        }
        return;
    }
    // Counted from the end of the grace: a hand still settling on the mouse
    // in it would otherwise leave the next small nudge enough to wake it.
    const QPointF since = moved - m_graceMoved;
    if (!moved.isNull() && std::hypot(since.x(), since.y()) < moveToWake) {
        return;
    }
    wake();
}

void ScreenSaverEffect::wake()
{
    // The spy goes at once; the rest is finished on the event loop, out of
    // the input handling it was called from.
    if (m_spy) {
        KWin::input()->uninstallInputEventSpy(m_spy.get());
        QMetaObject::invokeMethod(this, [spy = m_spy.release()]() { delete spy; }, Qt::QueuedConnection);
    }
    if (m_askPassword && m_previewSaver.isEmpty() && !KWin::effects->isScreenLocked()) {
        // The lock screen comes up over the saver; it goes when the lock
        // screen is there (screenLockingChanged), so the desktop never shows.
        m_locking = true;
        m_lockAsked.start();
        m_lockFallback.start();
        QDBusMessage lock = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.ScreenSaver"), QStringLiteral("/ScreenSaver"),
                                                           QStringLiteral("org.freedesktop.ScreenSaver"), QStringLiteral("Lock"));
        QDBusConnection::sessionBus().asyncCall(lock);
        return;
    }
    QMetaObject::invokeMethod(this, &ScreenSaverEffect::finish, Qt::QueuedConnection);
}

void ScreenSaverEffect::finish()
{
    m_lockFallback.stop();
    m_locking = false;
    if (m_spy) {
        KWin::input()->uninstallInputEventSpy(m_spy.get());
        m_spy.reset();
    }
    setRunning(false);
    showPointer();
    if (!m_previewSaver.isEmpty()) {
        m_previewSaver.clear();
        Q_EMIT previewSaverChanged();
    }
}

void ScreenSaverEffect::watchScreens()
{
    const auto hook = [this](KWin::Output *screen) {
        connect(screen, &KWin::Output::dpmsModeChanged, this, &ScreenSaverEffect::updateScreensOn);
    };
    const auto screens = KWin::effects->screens();
    for (KWin::Output *screen : screens) {
        hook(screen);
    }
    connect(KWin::effects, &KWin::EffectsHandler::screenAdded, this, [this, hook](KWin::Output *screen) {
        hook(screen);
        updateScreensOn();
    });
    connect(KWin::effects, &KWin::EffectsHandler::screenRemoved, this, &ScreenSaverEffect::updateScreensOn);
    updateScreensOn();
}

void ScreenSaverEffect::updateScreensOn()
{
    bool on = false;
    const auto screens = KWin::effects->screens();
    for (KWin::Output *screen : screens) {
        on = on || screen->dpmsMode() == KWin::Output::DpmsMode::On;
    }
    if (on != m_screensOn) {
        m_screensOn = on;
        Q_EMIT screensOnChanged();
    }
}

// UPower's OnBattery, asked once and then followed.
void ScreenSaverEffect::watchBattery()
{
    const QString service = QStringLiteral("org.freedesktop.UPower");
    const QString path = QStringLiteral("/org/freedesktop/UPower");
    QDBusConnection::systemBus().connect(service, path, QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("PropertiesChanged"), this,
                                         SLOT(batteryPropertiesChanged(QString, QVariantMap, QStringList)));
    QDBusMessage get = QDBusMessage::createMethodCall(service, path, QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
    get << QStringLiteral("org.freedesktop.UPower") << QStringLiteral("OnBattery");
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(get), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *watcher) {
        watcher->deleteLater();
        const QDBusPendingReply<QDBusVariant> reply = *watcher;
        if (reply.isValid()) {
            setOnBattery(reply.value().variant().toBool());
        }
    });
}

void ScreenSaverEffect::batteryPropertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &)
{
    if (interface == QLatin1String("org.freedesktop.UPower") && changed.contains(QStringLiteral("OnBattery"))) {
        setOnBattery(changed.value(QStringLiteral("OnBattery")).toBool());
    }
}

void ScreenSaverEffect::setOnBattery(bool on)
{
    if (on != m_onBattery) {
        m_onBattery = on;
        Q_EMIT onBatteryChanged();
    }
}

}

KWIN_EFFECT_FACTORY(WildOS::ScreenSaverEffect, "metadata.json")

#include "screensaver.moc"
