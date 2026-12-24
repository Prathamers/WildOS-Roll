#pragma once

#include <QDBusMessage>
#include <QDateTime>
#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

// The system prompts of board 8.9.
//
// In the session service (watch()):
//   battery   while running on battery, as Windows warns: at the battery
//             saver level powerdevil uses (20% on Wild OS), with battery
//             saver (the power-saver profile) when the computer has one,
//             then low at 10% and reserve at 7%, each with a sound, each
//             once per discharge. powerdevil's own critical warning (5%
//             unless changed) keeps its countdown and cancel button, so
//             a level at or below it is left to powerdevil.
//   restart   when an installed update needs a restart (/run/reboot-
//             required, or an offline update PackageKit has prepared):
//             restart now, pick a time, or not now (asked again in four
//             hours). It waits while updates are paused and through
//             active hours (Settings > Updates).
//   restartcountdown
//             the screen-wide countdown (RestartScreen) before a restart
//             nobody clicked: at a time the person picked, or, with
//             "Restart when no one is using the PC" chosen, outside active
//             hours once nobody has used the PC for a while (or it is
//             locked) and nothing is playing or running full screen. A
//             notification comes 15 minutes ahead; the countdown has
//             Restart now and Snooze, and using the PC again during an
//             automatic one stops it. The restart signs out as Plasma
//             does, so an app with unsaved work can ask to save. Once the
//             countdown has run out nothing but the person can stop it:
//             browsers are closed first (they save their tabs and open
//             again at the next sign-in), and a sign-out still held up 30
//             seconds later by an app asking a question restarts anyway.
//
// One-shot, as a process of its own:
//   notresponding  in place of KWin's kill helper, with KWin's arguments
//   windowsmode    from the App Bridge when a Windows app is opened while
//                  Windows app support is turned off
//
// Asked by 32bit-blocked, which stands in for a 32-bit program while the
// kernel refuses them (a datagram on an abstract socket, see listen32bit):
//   compat32       32-bit apps are off: turn them on and restart, or not now
//
// Asked by wildos-game-launchers (wildos-helpers) over D-Bus, when a game
// launcher is installed:
//   gameready      turn on Steam and 32-bit apps and anti-cheat support,
//                  then restart now or later
//
// Asked by NetworkQuestion when this PC joins a network nobody has called
// anything yet:
//   network    Home, Work or Public. Closing it leaves the network treated
//              as public, and it is asked again in the next session.
//
// Asked by Windows mode over D-Bus (session.h), answered when chosen:
//   windowsshutdown  Windows apps are open as the session ends (9.9); the
//                    safe choice, keep, is taken after 60 seconds
//   windowsstarting  a Windows app is waiting for Windows to start or wake
//   windowsdevices   a call app in Windows mode wants the camera and
//                    microphone (9.10)
//
// Asked by Devices when the AutoPlay toast is clicked:
//   autoplay       what to do with a drive, memory card or phone just
//                  plugged in, and whether to always do it for that kind
//
// Asked by KWin (wildos-shell's sticky keys shortcut) over D-Bus:
//   stickykeys     Shift was pressed five times while sticky keys are off:
//                  turn them on or not, as Windows asks. While they are on
//                  the shortcut turns them off with no question.
class Prompts : public QObject
{
    Q_OBJECT

    // battery, restart, restartcountdown, notresponding, windowsmode or empty
    Q_PROPERTY(QString showing READ showing NOTIFY showingChanged)
    Q_PROPERTY(QVariantMap info READ info NOTIFY infoChanged)
    Q_PROPERTY(QVariantList restartTimes READ restartTimes NOTIFY infoChanged)
    Q_PROPERTY(int countdown READ countdown NOTIFY countdownChanged)

public:
    explicit Prompts(QObject *parent = nullptr);

    QString showing() const { return m_showing; }
    QVariantMap info() const { return m_info; }
    QVariantList restartTimes() const { return m_times; }
    int countdown() const { return m_countdown; }

    void watch();
    void notResponding(qint64 pid, const QString &appId, const QString &caption, const QString &handle, bool local);
    void windowsMode(const QString &id, const QString &name, const QString &icon, const QString &target);
    Q_INVOKABLE void demo(const QString &kind);

    Q_INVOKABLE void showRestart();
    Q_INVOKABLE void dismiss();
    // Battery
    Q_INVOKABLE void batterySaver();
    // Restart
    Q_INVOKABLE void restartNow();
    Q_INVOKABLE void schedule(const QString &when);
    Q_INVOKABLE void notNow();
    Q_INVOKABLE void snooze(int minutes);
    // Not responding
    Q_INVOKABLE void endTask();
    // Windows mode
    Q_INVOKABLE void useWindowsMode();
    void askWindowsShutdown(const QString &action, const QString &appsJson, const QDBusMessage &reply);
    // keep, discard or back
    Q_INVOKABLE void answerWindowsShutdown(const QString &choice);
    void askWindowsDevices(const QString &appName, const QString &devicesJson, const QDBusMessage &reply);
    Q_INVOKABLE void answerWindowsDevices(bool allow, const QString &camera, const QString &microphone);
    // 32-bit apps: Turn on and restart, Restart now or Open Settings,
    // whichever the card offers.
    Q_INVOKABLE void turnOn32bit();
    // launcher: steam, heroic or lutris; desktopId: the desktop file it
    // was found by. Answers shown, ready (both already on), busy (another
    // prompt is up) or unavailable (Settings has no helper for it yet).
    void askGameReady(const QString &launcher, const QString &desktopId, const QDBusMessage &reply);
    Q_INVOKABLE void turnOnGameReady(bool compat, bool antiCheat);
    // A Settings page by its id (gaming, anticheat, privacy); closes the
    // prompt.
    Q_INVOKABLE void openSettings(const QString &page);
    void askNetwork(const QString &uuid, const QString &name);
    // The network went, or was answered for in Settings.
    void cancelNetwork();
    // home, work or public
    Q_INVOKABLE void chooseNetwork(const QString &kind);
    // Nobody is here to see a prompt: idle, or the screen is locked.
    bool away() const;
    // A game, or an app keeping the screen on (a film, a presentation).
    bool watching() const;
    void stickyKeysShortcut();
    Q_INVOKABLE void turnOnStickyKeys();
    Q_INVOKABLE void openKeyboardSettings();
    // Windows is starting so an app can open; yields to any other prompt.
    void windowsStarting(const QString &appName, const QString &iconName, int seconds, bool cold);
    void windowsStartingDone();
    // AutoPlay's chooser for one device: {token, name, kind, canImport}.
    void showAutoPlay(const QVariantMap &info);
    // open, import or none
    Q_INVOKABLE void chooseAutoPlay(const QString &choice, bool always);
    // The device went before anything was chosen.
    void cancelAutoPlay(int token);

    // Where Settings reads the restart Wild OS will make, if one is set.
    static QString configFile() { return QStringLiteral("wildos-restartrc"); }

private Q_SLOTS:
    void upowerChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);
    void restartNoticeAction(uint id, const QString &key);
    void screenLocked(bool locked);

Q_SIGNALS:
    void showingChanged();
    void infoChanged();
    void countdownChanged();
    // The network prompt was answered, or closed by the person.
    void networkSettled(const QString &uuid);
    void autoPlayChosen(int token, const QString &choice, bool always);

private:
    void show(const QString &kind);
    void keepPublic(const QString &uuid, bool chosen);
    void readBattery();
    void listen32bit();
    void read32bit();
    void ask32bit(const QString &program, const QString &appId);
    QString state32bit() const;
    void showGameReady(const QString &launcher, const QString &desktopId);
    void onBatteryChanged();
    void checkRestart();
    void buildTimes();
    QDateTime scheduled() const;
    void setScheduled(const QDateTime &when);
    bool restartPending() const;
    bool checkAutoRestart(const QDateTime &now);
    void dropAutoRestart();
    void tellLockScreen();
    void startCountdown(bool automatic);
    bool busy(bool strict) const;
    QString busyWith(bool strict) const;
    bool heldUp(const QDateTime &now);
    static QString heldFile();
    bool aloneOnPc() const;
    void restartUnattended();
    void forceReboot();
    static QString reopenFile();
    static void reopenBrowsers(const QList<QStringList> &commands);
    void notifyRestart(const QString &title, const QString &body);
    void closeRestartNotice();

    QString m_showing;
    QVariantMap m_info;
    QVariantList m_times;
    bool m_oneShot = false;
    bool m_demo = false;

    double m_percent = 100;
    uint m_state = 0;
    qint64 m_timeToEmpty = 0;
    bool m_isBattery = false;
    // 0 none yet this discharge, 1 saver, 2 low, 3 reserve
    int m_batteryTier = 0;

    QTimer m_restartCheck;
    // Keeps the lock screen's line about updates true, while locked.
    QTimer m_lockLine;
    int m_lockLooks = 0;
    // What last held an automatic restart up; empty when nothing does.
    QString m_heldBy;
    QTimer m_scheduleTimer;
    QTimer m_countdownTimer;
    int m_countdown = 0;
    QDateTime m_snoozedUntil;
    bool m_restartAsked = false;
    // The countdown running is an automatic one, not at a picked time.
    bool m_autoCountdown = false;
    // The picked time the 15 minute notice went out for.
    QDateTime m_noticeFor;
    // When the notice of an automatic restart went out; invalid while
    // none is planned.
    QDateTime m_autoNoticeAt;
    QDateTime m_autoHeldUntil;
    // Set once nobody has touched the PC for a while, cleared on the next
    // input.
    bool m_idle = false;
    uint m_noticeId = 0;
    // From the countdown running out until the PC restarts.
    bool m_unattended = false;
    QList<qint64> m_closingBrowsers;
    QTimer m_browserWait;
    QElapsedTimer m_browserWaitClock;
    QTimer m_forceTimer;

    qint64 m_pid = 0;
    QString m_windowsId;
    QString m_windowsTarget;
    QDBusMessage m_shutdownReply;
    // shutdown, restart or signout (Wild OS ending the session), or
    // windows-shutdown or windows-restart (Windows alone, from the panel).
    QString m_shutdownAction;
    QString safeShutdownAnswer() const;
    QDBusMessage m_devicesReply;
    QTimer m_shutdownTimer;

    int m_compat32Socket = -1;
    QDateTime m_compat32QuietUntil;
};
