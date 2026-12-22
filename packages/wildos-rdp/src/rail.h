#pragma once

#include "client.h"
#include "launchprogress.h"

#include <QCursor>
#include <QElapsedTimer>
#include <QHash>
#include <QIcon>
#include <QSet>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>

class QScreen;
class RailWindow;

// The windows of the one RemoteApp session: one RailWindow per Windows
// window, the loading windows waiting for their app, and which Windows
// window each loading window turns into.
class Rail : public QObject
{
    Q_OBJECT

public:
    Rail(Client *client, double scale, QObject *parent = nullptr);
    ~Rail() override;

    // The scale Windows draws at on its primary monitor: Windows' pixels
    // per desktop unit, for anything not yet on a monitor.
    double scale() const { return m_scale; }
    void setScale(double scale) { m_scale = scale; }

    // Windows' monitors as Windows has them, the primary first.
    const QList<Monitor> &layout() const { return m_layout; }
    void setLayout(const QList<Monitor> &layout) { m_layout = layout; }
    // The screens changed: Windows is given their new layout, and every
    // window goes to the monitor of the screen it is on now.
    void relayout(const QList<Monitor> &layout);
    // The monitor for a screen here; -1 when Windows has none for it (a
    // screen plugged in while Windows could not be told).
    int monitorFor(const QScreen *screen) const;
    // Whether Windows has a monitor for exactly the screens there are now.
    // Not while a screen just went or came and the new layout has yet to
    // reach Windows: a window moved then lands in a layout Windows is about
    // to replace, and is not rescaled for its new monitor.
    bool layoutCurrent() const;
    // The part of each screen here that windows maximise into, by screen
    // name in logical units; Windows is given each monitor's as soon as it
    // can take it, and again whenever it or the layout changes.
    void setWorkAreas(const QHash<QString, QRectF> &areas);
    // A monitor's work area in Windows' pixels, as last given to Windows.
    // Invalid when KWin has not said, or the layout is about to change.
    QRect workAreaFor(int monitor) const;
    // The scale Windows draws a window at, by the monitor it is on there.
    double scaleFor(const QRect &frame) const;
    double scaleForScreen(const QScreen *screen) const;
    // The pointer is over a window Windows draws at this scale; its
    // pictures of the pointer are at that scale too.
    void pointerOver(double scale);

    // Shows a loading window for an app, at once or after `delayMs` if the
    // app has not opened by then. `program` is the app's program (a Windows
    // path or file name): the first app window from it takes the loading
    // window over, and every window from it gets the app's id. Returns the
    // loading window's token.
    // `launchId` is the agent's id for the launch (every log line and the
    // result carry it); `stage` where the launch is when it comes.
    quint32 prepare(const QString &appId, const QString &title, const QString &icon, const QString &program = {}, int delayMs = 0,
                    const QString &launchId = {}, LaunchProgress::Stage stage = LaunchProgress::Unknown);
    // The program of a loading window that was opened without one.
    void setProgram(quint32 token, const QString &program);
    // The loading window of the app the connection itself asks for.
    void setCold(quint32 token);
    // That loading window is for an app started through a connection that
    // ended (#237): it says Windows is being reconnected to until this
    // connection has the session's windows, and may take a window of its
    // program that was already open in Windows when it connected.
    void setReconnecting(quint32 token);
    // News for a loading window from the agent: stage "almost" once the
    // app's process is up, and why it is taking longer when it knows.
    bool update(quint32 token, const QString &stage, const QString &reason, int percent, const QString &progress);
    // Closes a launch's loading window for a window of its app already on
    // screen, bringing that forward; false when there is none.
    bool toOpenWindow(quint32 token);
    // Where a launch is now, from the agent (see LaunchProgress::update).
    bool launchStage(const QString &launchId, LaunchProgress::Stage stage, double elapsed, double remaining, const QHash<QString, double> &expected);
    // A launch whose app was already running in Windows with no window and
    // is idle (#253), from the agent: "asking" puts the question on its
    // loading window (end that copy and open the app again, or keep
    // waiting); "waiting" takes it back to waiting for the app;
    // "reopening" says the copy was ended and the app is starting again;
    // "not_ended" says it couldn't be ended. False when the launch has no
    // loading window waiting.
    bool launchStuck(const QString &launchId, const QString &state);
    // wildos-rdp's own news for the launches still waiting: connecting
    // began, Windows started the connection's app.
    void advanceLaunches(LaunchProgress::Stage stage, bool connectionOnly);
    quint32 tokenOf(const QString &launchId) const { return m_launchTokens.value(launchId); }
    // Closes a loading window that is still waiting. `shown` is the window
    // the app showed instead, when that is why.
    bool cancel(quint32 token, const QString &reason, quint32 shown = 0);
    // Cancel or Close on the loading window: the person no longer wants
    // the app, so a window it opens in the next while is closed unseen.
    void cancelledHere(quint32 token);
    // Whether Windows is running or paused, from the agent: a connection
    // only counts as frozen while Windows runs.
    void setWindowsState(const QString &state);
    bool windowsPaused() const { return m_windowsState == QLatin1String("paused"); }
    // A notification area icon is being clicked, at a place on the desktop
    // here: Windows' pointer goes there, as that is where apps open their
    // menu, and the menu that comes belongs to no window (realize).
    void trayClicked(quint32 owner, const QPoint &at);
    // Nothing on screen (no app window, no loading window) and no launch
    // under way.
    bool idle() const;
    // For Status: the launches under way, and how long the screen has had
    // nothing of Windows' on it (-1 while it has).
    QJsonArray launchesJson() const;
    qint64 idleMs() const;
    // Which app a Windows window belongs to, from the agent.
    void setWindowApp(quint32 id, const QString &appId);
    // Every window, loading or not, closes.
    void closeAll();
    // The connection ended (why, in the log for each launch still waiting),
    // and every window closes.
    void connectionEnded(const QString &why);

    RailWindow *window(quint32 id) const { return m_windows.value(id); }
    RailWindow *loadingWindow(quint32 token) const
    {
        RailWindow *w = m_placeholders.value(token).window;
        return w ? w : m_loadingByToken.value(token).data();
    }
    QList<quint32> windowIds() const { return m_windows.keys(); }
    const QCursor &cursor() const { return m_cursor; }

    // Each app's last place on screen, kept between sessions.
    static QJsonObject placements();
    static void savePlacement(const QString &appId, const QPoint &at);
    // From the KWin script: kept only for a window placed as itself (not a
    // loading window, not maximised or full screen).
    void placementFrom(const QString &appId, const QPoint &at);

    // Windows apps that lay out several windows of their own (a trading
    // platform's bar along the screen's edge with its panels below) need
    // each where Windows has it, and Windows needs to hear where each is
    // moved to here, or the app saves a layout nobody sees. A window about
    // to show is offered to the org.wildos.rdp.place KWin script, which
    // takes it by app id and size as KWin maps it, puts it there and says
    // where it is after every move.
    void offerPlace(RailWindow *window, quint32 state);
    // {"key": n, "x": n, "y": n}, x and y only when Windows has a place for
    // it; empty when nothing waits for that app and size.
    QString takePlace(const QString &appId, int width, int height);
    void placed(quint64 key, const QPoint &at);
    // The key (RailWindow::placeKey) of the loading window KWin has just
    // mapped for this app at about this size, or 0 when it is not one.
    // Arranged desktops leave a loading window out of their layout until
    // loadingDone.
    quint64 loadingKey(const QString &appId, int width, int height);
    // Tells Windows where the window is here, if it thinks otherwise.
    void syncPosition(RailWindow *window);

    // From the windows.
    void windowActivated(RailWindow *window, bool active);
    // Our close (taskbar, Alt+F4): off the screen now, Windows told after.
    void closeRequested(RailWindow *window);
    void loadingShown(quint32 token);
    void detailsRequested(quint32 token);
    void retryRequested(quint32 token);
    // The answer to launchStuck's question: "end_and_reopen" or
    // "keep_waiting", passed on to the agent as a launch action.
    void stuckChoice(quint32 token, const QString &action);
    // A window's first picture is on screen.
    void windowDrawn(RailWindow *window);
    // A loading window has become its app's window and takes input.
    void handedOver(RailWindow *window);

    // A line in the connection log about one window.
    void log(quint32 id, const QString &what) const;

    // A window of a launch's app that wild-guest lists as on screen in
    // Windows, which has not appeared here (#253). Says what this side
    // knows of it (never sent by Windows, or sent and not shown, and by
    // which rule), logs that with the launch's id, and makes it appear:
    // a window held back by a rule here is shown as the app's window, one
    // Windows never sent is activated and restored through RemoteApp so
    // Windows sends it. `guest` is wild-guest's description of it.
    // {"here": s, "why": s, "did": s, "shown": b}
    QJsonObject showListed(const QString &launchId, quint32 id, const QJsonObject &guest);

Q_SIGNALS:
    // A Windows window appeared on screen, or went.
    void windowShown(quint32 id, const QString &title);
    void windowGone(quint32 id);
    // A loading window finished: "window" when its app's window took it
    // over, "timeout", "cancelled" or "ended" otherwise.
    void loadingFinished(quint32 token, const QString &reason, quint32 id);
    void loadingVisible(quint32 token, qint64 milliseconds);
    // "Show details" on a loading window that is taking longer.
    void loadingDetails(quint32 token);
    void loadingRetry(quint32 token);
    // A window closed here that Windows has not closed, with nothing unsaved
    // in it, and its program has no other window: it can be ended.
    void closeStalled(quint32 id, quint32 pid, const QString &program);
    // How a launch ended: "visible", with the app's window, or "failed"
    // with why ("hidden", "no_window", "closed", "connection_lost",
    // "cancelled"); seconds since the click.
    void launchResult(const QString &launchId, const QString &result, const QString &reason, quint32 window, double seconds);
    // Try again ("retry"), Show details ("details"), or the answer to the
    // question about a stuck copy ("end_and_reopen", "keep_waiting").
    void launchAction(const QString &launchId, const QString &action);
    void windowsStateChanged();
    // The loading window with this key is its app's window now.
    void loadingDone(quint64 key);

public Q_SLOTS:
    void notificationAction(uint notification, const QString &action);

private:
    void order(const RailOrder &order);
    void deleted(quint32 id);
    void icon(quint32 id, const QImage &image, bool big);
    void desktop(quint32 active, bool hasActive, const QList<quint32> &z, bool hasZ);
    void surface(quint64 id, quint16 surfaceId, const QRegion &damage, const QSize &size);
    void primary(const QRegion &damage);
    void moveSize(quint32 id, bool start, quint16 type, int x, int y);
    void minMax(quint32 id, const QSize &minTrack, const QSize &maxTrack);
    void stepAsideFor(quint32 id);
    void desktopSynced();
    void hideClosing(quint32 id);
    void setCursorAll(const QCursor &cursor);
    void sendWorkAreas();

    void realize(quint32 id);
    void process(quint32 id, const QString &image, const QString &appUserModel, quint32 pid);
    void cloak(quint32 id, bool cloaked);
    void giveBack(RailWindow *window);
    void noticeActivation(quint32 active);
    void closeUnanswered(quint32 id, bool end);
    void closeGrace(quint32 id, bool last);
    void notifyUnsaved(quint32 id);
    void reopen(quint32 id);
    void reopenUnclosed(const QString &program);
    void connectionLost();
    void connectionBack();
    bool ownedByShownWindow(const RailOrder &state) const;
    bool overlapsAppWindow(const QRect &rect) const;
    // The monitor a window covers as a full screen window (no frame, the
    // whole of a monitor), or -1.
    int fullScreenMonitor(const RailOrder &state) const;
    QScreen *screenOf(int monitor) const;
    // A window that went full screen in Windows, or left it.
    void updateFullScreen(RailWindow *window, const RailOrder &state);
    RailWindow *parentFor(quint32 id) const;
    RailWindow *takePlaceholder(quint32 id, const QString &title, bool early);
    QString appIdFor(quint32 id) const;

    // The launches under way, by loading window token.
    struct Launch {
        QString id;
        LaunchProgress progress;
        qint64 begunAt = 0;
        QString program;
        QString title;
        QString appId;
        // What the agent said in words, for a launch whose stage is unknown.
        QString agentReason;
        int agentPercent = -1;
        QString agentProgress;
        // The program ended before it showed anything (the agent said so).
        bool ended = false;
        // When the program handed the start to a copy of itself already
        // running in the background (the agent said so), or -1.
        qint64 handedAt = -1;
        // Past its deadline: reported as failed, still watching for the app.
        bool overdue = false;
        // Waiting for a new connection to the session it was started in.
        bool reconnecting = false;
        // The question about a copy of the app already running with no
        // window (#253) is on the loading window ("asking"), or the person
        // said to end it and the agent is at it ("ending").
        QString stuck;
        // A hidden window of the app that Windows was asked to show.
        quint32 hidden = 0;
        bool hiddenChecked = false;
        bool slowChecked = false;
        // What the loading window and the taskbar were last given.
        QString words;
        QString extra;
        QString reason;
        int percent = -2;
        bool slow = false;
    };
    QHash<quint32, Launch> m_launches;
    QHash<QString, quint32> m_launchTokens;
    QElapsedTimer m_clock;
    QTimer m_tick;
    void tick();
    void refreshLaunch(quint32 token);
    void overdue(quint32 token);
    // Looks for a window of the launch's app that Windows keeps hidden and
    // asks Windows to show it; returns it, or 0.
    quint32 checkHidden(quint32 token, bool retry);
    void reportResult(quint32 token, const QString &result, const QString &reason, quint32 window);
    QString launchTag(quint32 token) const;
    // The app's taskbar button: progress while it opens, attention when it
    // needs the person.
    void taskbar(const QString &appId, int percent, bool urgent);
    QHash<QString, QPair<int, bool>> m_taskbar;
    QHash<quint32, qint64> m_createdAt;
    qint64 m_idleSince = -1;

    // A connection gone silent while Windows runs.
    QString m_windowsState;
    qint64 m_probeAt = -1;
    int m_probes = 0;
    bool m_frozen = false;
    qint64 m_frozenAt = -1;
    void watchConnection();
    void setFrozen(bool frozen);

    struct Pending {
        RailOrder state;
        QImage icon;
        bool iconBig = false;
    };

    Client *m_client;
    double m_scale;
    QList<Monitor> m_layout;
    // The layout for the screens now, when Windows has not taken it yet.
    QList<Monitor> m_wanted;
    QHash<QString, QRectF> m_workAreas;
    // Windows has FreeRDP's work area (the whole desktop) and takes ours
    // in its place from now until the connection drops.
    bool m_railStarted = false;
    double m_pointerScale = 0;
    QImage m_pointerImage;
    QPoint m_pointerHotspot;
    void setPointer();
    QHash<quint32, RailWindow *> m_windows;
    // Windows' windows that are known but not on screen (hidden, or a
    // popup still without a window to belong to).
    QHash<quint32, Pending> m_pending;
    QHash<quint32, QString> m_apps;
    QHash<quint32, QPair<quint16, QSize>> m_surfaces;
    QList<quint32> m_zOrder;
    quint32 m_active = 0;
    QCursor m_cursor;

    struct Placeholder {
        QPointer<RailWindow> window;
        QString title;
        QString program;
        // The program as asked for, with its folder.
        QString path;
        QString appId;
        QIcon icon;
        QElapsedTimer age;
        // The connection's own app, asked for when it connected: its window
        // comes after Windows has sent the windows already open.
        bool cold = false;
        // Its app was started through a connection that ended: the window
        // may be open in Windows before this connection's first sync.
        bool handover = false;
    };
    // Whether a loading window may take a window Windows sent with the
    // windows already open when the connection began (one of the program's
    // for a handed over launch; never for the connection's own app).
    bool takesEarly(const Placeholder &p, quint32 id) const;
    QHash<quint32, Placeholder> m_placeholders;
    quint32 m_nextToken = 1;
    // Loading windows already handed to their app, still finishing, and
    // what they were waiting for, in case the window they took goes.
    QHash<quint32, QPointer<RailWindow>> m_loadingByToken;
    struct PlaceOffer {
        QPointer<RailWindow> window;
        QString appId;
        QSize size;
        bool hasPlace = false;
        bool tray = false;
        QPoint at;
        QElapsedTimer age;
    };
    QList<PlaceOffer> m_offers;
    QHash<quint64, QPointer<RailWindow>> m_placeKeys;
    // Loading windows loadingKey has named, so two of one app at one size
    // are each named once.
    QSet<quint64> m_loadingNamed;
    QPoint toLocal(const QRect &frame, bool *ok) const;
    QPoint toRemote(const QPoint &local, const QScreen *screen, bool *ok) const;
    QHash<quint32, Placeholder> m_adopted;
    // Each window's program (file name, lower case), the ones asked about,
    // the ones waiting for the answer before they are shown, and Windows'
    // cloaked (hidden while it prepares them) windows.
    QHash<quint32, QString> m_processes;
    // Each window's program with its folder, as Windows named it.
    QHash<quint32, QString> m_images;
    QSet<quint32> m_askedProcess;
    QSet<quint32> m_deciding;
    QSet<quint32> m_cloaked;
    // Why each window Windows sent is not on screen, as last decided here;
    // the ones shown anyway because Windows lists them as an app's (#253);
    // popups that wait for a window to belong to; and windows Windows has
    // deleted, so a stale handle is told from one never sent.
    QHash<quint32, QString> m_notShown;
    QSet<quint32> m_forced;
    QSet<quint32> m_waitingPopups;
    // Menus and panels opened from a notification area icon: windows of
    // their own here, with no taskbar button. And the last such click: the
    // window its icon belongs to, and when.
    QSet<quint32> m_trayWindows;
    quint32 m_trayOwner = 0;
    QElapsedTimer m_trayClickAt;
    QSet<quint32> m_deleted;
    void notShown(quint32 id, const QString &why);
    void retryWaitingPopups();
    // The apps of the programs being opened, and windows whose app the agent
    // named, which nothing here overrides.
    QHash<QString, QString> m_programApps;
    QHash<QString, QIcon> m_programIcons;
    QSet<quint32> m_agentApps;
    QHash<quint32, quint32> m_pids;

    // Windows closed here that Windows has not closed yet.
    struct Closing {
        QElapsedTimer since;
        QString title;
        quint32 pid = 0;
        QSet<quint32> dialogs;
        bool notified = false;
        bool hidden = false;
        qint64 firstDamage = -1;
        // Never shown: the window of a launch the person cancelled. Its
        // first picture is not a question.
        bool unwanted = false;
        // Its program never asks before closing: it is off the screen at
        // once, and its redrawing while Windows ends it is not a question.
        bool quiet = false;
        // Windows disabled it after the close: a modal question is up.
        bool disabled = false;
        // Still open in Windows well after the close: kept in the background
        // for its unsaved work, or its program was to be ended.
        bool stalled = false;
    };
    QHash<quint32, Closing> m_closing;
    // Programs whose launch the person cancelled on the loading window, with
    // when each cancelled launch stops counting (ms since the epoch).
    QHash<QString, QList<qint64>> m_cancelled;
    // On connecting, Windows first sends every window already open in the
    // session (an app the last connection left, another copy of the same
    // program) and only then starts the connection's app. Those windows are
    // never that app's and say nothing about its launch; an app opened in
    // the session meanwhile can be among them, so other loading windows
    // still take them.
    bool m_synced = false;
    bool m_syncWaiting = false;
    QSet<quint32> m_preexisting;
    bool takeCancelled(const QString &program);
    QHash<quint32, quint32> m_notifications;
    QElapsedTimer m_lostAt;
    QSet<quint32> m_hiddenByLoss;
};
