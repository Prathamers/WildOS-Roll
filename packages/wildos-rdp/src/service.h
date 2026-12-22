#pragma once

#include <QDBusMetaType>
#include <QMap>
#include <QObject>
#include <QString>

// a{sd} on the bus: each stage's usual seconds.
using StageTimes = QMap<QString, double>;
Q_DECLARE_METATYPE(StageTimes)

class Rail;
class Client;

// org.wildos.RemoteApp on the session bus, for the Windows mode agent:
// it shows a loading window the moment an app is asked for, tells the
// windows which app they belong to, and hears what happened to both.
class Service : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.wildos.RemoteApp")

public:
    Service(Rail *rail, Client *client, QObject *parent = nullptr);
    bool registerOnBus();

    void setConnected(bool connected) { m_connected = connected; }

public Q_SLOTS:
    // Shows the loading window for an app; returns a token for it. With a
    // delay it only shows if the app has not opened by then (board 9.12:
    // no loader for an app that opens in under half a second).
    // `program` is the app's program as Windows names it (a path or file
    // name), which tells its windows from every other.
    uint Prepare(const QString &appId, const QString &title, const QString &icon, const QString &program, uint delayMs);
    // The same, for the launch the agent knows by `launchId`.
    uint PrepareLaunch(const QString &appId, const QString &title, const QString &icon, const QString &program, uint delayMs, const QString &launchId);
    // Where a launch is: its stage (starting, preparing, signing_in,
    // opening, almost), seconds since the click, seconds left (-1 unknown)
    // and each stage's usual seconds on this PC. False when no launch of
    // that id is under way.
    bool LaunchStage(const QString &launchId, const QString &stage, double elapsed, double remaining, const StageTimes &expected);
    bool CancelLaunch(const QString &launchId);
    // "running", "paused" or "stopping".
    void SetWindowsState(const QString &state);
    // Stage "almost" once the app's process is up; a reason in plain words
    // for board 9.13, with percent -1 when there is nothing to measure.
    bool Update(uint token, const QString &stage, const QString &reason, int percent, const QString &progress);
    // Closes a loading window that is still waiting; false if it is not.
    bool Cancel(uint token);
    // The app a Windows window belongs to (its taskbar group).
    void SetWindowApp(qulonglong windowId, const QString &appId);
    // Closes a Windows window as its own close button does (Windows asks
    // about unsaved work first, as it always does).
    void CloseWindow(qulonglong windowId);
    // A window of a launch's app that wild-guest lists as on screen in
    // Windows but that has not appeared here (#253): what this side knows
    // of it and what it did to show it, as JSON (Rail::showListed).
    // `guest` is wild-guest's description of the window.
    QString ShowListed(const QString &launchId, qulonglong windowId, const QString &guest);
    // A launch's app already running in Windows with no window (#253):
    // "asking", "waiting", "reopening" or "not_ended" (Rail::launchStuck).
    // The answer comes as LaunchAction "end_and_reopen" or "keep_waiting".
    bool LaunchStuck(const QString &launchId, const QString &state);
    // Ends the session.
    void Disconnect();
    // {"connected": bool, "windows": [{"id": n, "app": s, "visible": b}],
    //  "launches": [{"id": s, "stage": s, "seconds": n, ...}],
    //  "idleMs": n (-1 while anything is on screen), "silentMs": n}
    QString Status();
    // Where each app's window was last, for the org.wildos.rdp.place KWin
    // script: {"wildos-winmode-word": {"x": n, "y": n}}.
    QString Placements();
    // Doubles: the KWin script's numbers are JavaScript's, and D-Bus only
    // delivers a call whose argument types match exactly.
    void SavePlacement(const QString &appId, double x, double y);
    // A window as KWin maps it (Rail::offerPlace): its key, and where
    // Windows has it when it has a place.
    QString TakePlacement(const QString &appId, double width, double height);
    // Where the window with that key is now, after KWin placed or moved it.
    // The key is a string: a whole number from the script's JSON goes out
    // as an int, which a double argument would not take.
    void Placed(const QString &key, double x, double y);
    // For the arranged desktops plugin in KWin: whether the window KWin has
    // just mapped for this app at this size is a loading window. Its key,
    // or 0 when it is not; LoadingWindowDone says when it is the app's.
    qulonglong LoadingWindow(const QString &appId, int width, int height);

Q_SIGNALS:
    void WindowAdded(qulonglong windowId, const QString &title);
    void WindowRemoved(qulonglong windowId);
    void LoadingShown(uint token, uint milliseconds);
    void LoadingFinished(uint token, const QString &reason, qulonglong windowId);
    // "Show details" on a loading window that is taking longer.
    void DetailsRequested(uint token);
    // Try again on a loading window whose app ended before it opened.
    void RetryRequested(uint token);
    // A window closed here that Windows did not close, with nothing unsaved
    // in it: the agent ends its program (`pid`, image `program`).
    void CloseStalled(qulonglong windowId, uint pid, const QString &program);
    // How a launch ended; see Rail::launchResult.
    void LaunchResult(const QString &launchId, const QString &result, const QString &reason, qulonglong windowId, double seconds);
    // "retry" or "details" on a launch's loading window, or the answer to
    // LaunchStuck's question: "end_and_reopen" or "keep_waiting".
    void LaunchAction(const QString &launchId, const QString &action);
    void LoadingWindowDone(qulonglong key);
    // A tray icon was clicked while Windows is paused: the agent wakes it.
    void WakeWanted();
    void Connected();
    void Disconnected(const QString &error, bool authFailed);

private:
    Rail *m_rail;
    Client *m_client;
    bool m_connected = false;
};
