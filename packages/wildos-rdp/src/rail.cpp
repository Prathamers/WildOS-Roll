#include "rail.h"
#include "pointer.h"
#include "railwindow.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDateTime>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonDocument>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>
#include <QStringList>

#include <freerdp/input.h>
#include <freerdp/rail.h>
#include <freerdp/scancode.h>
#include <freerdp/window.h>

#include <algorithm>
#include <cmath>

namespace
{
constexpr quint32 stateHidden = 0x00;
constexpr quint32 stateMinimized = 0x02;
constexpr quint32 stateMaximized = 0x03;
// How long a loading window waits for its app before giving up. The launch's
// deadline (LaunchProgress) says so far sooner, with a way out; this only
// catches a launch nobody will ever finish.
constexpr int loadingTimeoutMs = 10 * 60 * 1000;
// After the window a loading window took went away, how long before the
// app's other windows are looked at: an app replacing its first window
// (Firefox's) shows the next one within this.
constexpr int hiddenCheckMs = 3000;
// A connection Windows has sent nothing on for this long, while Windows
// runs and its windows are on screen, is asked a question; one that does
// not answer two of them is frozen.
constexpr int quietMs = 15000;
constexpr int probeMs = 7000;
// TCP's own limit on unanswered data while Windows runs: well past any
// pause a busy Windows makes, and short of the hour kept for a paused one.
constexpr int frozenTcpMs = 30000;
constexpr int pausedTcpMs = 60 * 60 * 1000;
// How long a new window waits for the agent to say which app it is,
// so it is shown once, in the right taskbar group.
constexpr int appIdWaitMs = 400;
// How long after a click on a tray icon a menu with no window to belong to
// is taken for that icon's.
constexpr int trayMenuMs = 3000;
// How long a tray icon's menu has to close by itself once something else has
// the keyboard, before it is sent Escape.
constexpr int trayMenuCloseMs = 200;
// How long a new window waits for Windows to say which program it belongs
// to before a loading window is matched to it by name alone.
constexpr int processWaitMs = 1000;
// How long another window of the program a loading window waits for may
// be on screen before the loading window gives way to it.
constexpr int stepAsideMs = 1500;
// How long after a launch is cancelled its app's window is still closed
// as it comes: Windows may have been waking when it was.
constexpr int cancelledForMs = 120 * 1000;
// A start handed to a copy of the app already running in the background
// waits this long for that copy to show something.
constexpr int handedWaitMs = 8000;
// How long after Windows first sends windows the client waits to hear that
// its desktop sync is over.
constexpr int syncWaitMs = 4000;
// After our close: when to say a window with unsaved changes has not
// closed, and when a stuck one with nothing unsaved is ended; how long a
// dropped connection may try to come back before its windows leave the
// screen.
constexpr int closeQuietMs = 5000;
// The close's grace period: a window Windows has neither closed nor drawn
// in again after this leaves the screen (and the taskbar) while Windows is
// still dealing with it. One Windows draws in again stays up a little
// longer, to see whether it closes or is asking something (Windows 11's
// Paint asks inside its own window after about 0.6 s). Either way a normal
// close is over before the first deadline, and a question never flickers.
// From the timings measured with WILDOS_RDP_CLOSE_TIMING (see the log).
constexpr int closeGraceMs = 500;
// Programs with nothing to lose: they never ask before closing, so their
// windows leave the screen the moment they are closed. Explorer redraws a
// folder window as it closes and can take seconds to end it, which would
// otherwise read as a question and keep the window up meanwhile.
const QSet<QString> neverAsk = {
    QStringLiteral("explorer.exe"), QStringLiteral("charmap.exe"), QStringLiteral("calculatorapp.exe"),
    QStringLiteral("calc.exe"), QStringLiteral("systemsettings.exe"), QStringLiteral("taskmgr.exe"),
    QStringLiteral("control.exe"), QStringLiteral("regedit.exe"), QStringLiteral("magnify.exe"),
    QStringLiteral("osk.exe"), QStringLiteral("snippingtool.exe"),
};
constexpr int closeAskingMs = 1200;
constexpr int closeEndMs = 10000;
constexpr int lostHideMs = 2000;
// A Windows window nothing is known about. It must match no desktop entry:
// "wildos-winmode" would give it Windows mode's own icon, the W, where the
// icon Windows sends for the window belongs.
const QString genericAppId = QStringLiteral("windows-app");

// A program's file name in lower case, from a full Windows path or not.
QString exeOf(const QString &path)
{
    return path.section(u'\\', -1).section(u'/', -1).toLower();
}

// The folder a program is in, in lower case with Windows' separators, or
// "" when the path names none.
QString folderOf(const QString &path)
{
    QString p = path.toLower().replace(u'/', u'\\');
    if (p.startsWith(QLatin1String("\\\\?\\"))) {
        p = p.mid(4);
    }
    const qsizetype cut = p.lastIndexOf(u'\\');
    return cut > 0 ? p.left(cut) : QString();
}

// A program in the folder of the program a launch started, or below it: a
// launcher's real program (Macrium Reflect's Reflect.exe starts
// ReflectBin.exe, as administrator, #396). Windows' own folder is left out,
// where every program would be the launch's.
bool besideProgram(const QString &launched, const QString &image)
{
    const QString home = folderOf(launched);
    const QString folder = folderOf(image);
    if (home.isEmpty() || folder.isEmpty() || home.startsWith(QLatin1String("c:\\windows"))) {
        return false;
    }
    return folder == home || folder.startsWith(home + u'\\');
}

// Menus, tooltips and other windows that belong to another and never take
// the keyboard, told apart from apps and dialogs by their styles.
bool isPopup(quint32 style, quint32 exStyle)
{
    const bool captioned = (style & WS_CAPTION) == WS_CAPTION;
    const bool appLike = captioned || (style & (WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) || (exStyle & WS_EX_APPWINDOW);
    const bool toolOrPopup = (exStyle & (WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW)) || (style & WS_POPUP);
    const bool noActivate = (exStyle & WS_EX_NOACTIVATE) && !(exStyle & WS_EX_APPWINDOW);
    return noActivate || (toolOrPopup && !appLike);
}

// A window that could be a full screen one: no title bar, no edge to size
// it by and not maximised (a video, a game, a remote desktop viewer), and
// one that takes clicks and the keyboard. Covering a whole monitor is what
// makes it full screen.
bool fullScreenStyle(quint32 style, quint32 exStyle)
{
    const bool captioned = (style & WS_CAPTION) == WS_CAPTION;
    const bool clickThrough = (exStyle & WS_EX_TRANSPARENT) && (exStyle & WS_EX_LAYERED);
    return !captioned && !(style & (WS_THICKFRAME | WS_MAXIMIZE | WS_CHILD)) && !(exStyle & WS_EX_NOACTIVATE) && !clickThrough;
}

QString tr(const char *text)
{
    return QCoreApplication::translate("Rail", text);
}

// The line under the app's name while it opens.
QString stageWords(LaunchProgress::Stage stage, const QString &app)
{
    switch (stage) {
    case LaunchProgress::Starting: return QCoreApplication::translate("Rail", "Starting Windows");
    case LaunchProgress::Preparing: return QCoreApplication::translate("Rail", "Getting Windows ready");
    case LaunchProgress::SigningIn: return QCoreApplication::translate("Rail", "Signing in to Windows");
    case LaunchProgress::Opening: return QCoreApplication::translate("Rail", "Starting %1 in Windows").arg(app);
    case LaunchProgress::Almost: return QCoreApplication::translate("Rail", "Almost ready");
    case LaunchProgress::Unknown: break;
    }
    return QCoreApplication::translate("Rail", "Starting Windows mode");
}

// Why a stage is taking longer, saying only what is known to be true.
QString slowWords(LaunchProgress::Stage stage, const QString &app, double usual)
{
    QString why;
    switch (stage) {
    case LaunchProgress::Starting: why = QCoreApplication::translate("Rail", "Windows is taking longer than usual to start."); break;
    case LaunchProgress::Preparing: why = QCoreApplication::translate("Rail", "Windows has started and is taking longer than usual to get ready."); break;
    case LaunchProgress::SigningIn: why = QCoreApplication::translate("Rail", "Signing in to Windows is taking longer than usual."); break;
    case LaunchProgress::Opening: why = QCoreApplication::translate("Rail", "Windows is running, and %1 is taking longer than usual to start.").arg(app); break;
    case LaunchProgress::Almost: why = QCoreApplication::translate("Rail", "%1 has started and is taking longer than usual to show its window.").arg(app); break;
    case LaunchProgress::Unknown: why = QCoreApplication::translate("Rail", "%1 is taking longer than usual to open.").arg(app); break;
    }
    if (usual >= 1) {
        why += u' ' + QCoreApplication::translate("Rail", "This usually takes about %1 s on this PC.").arg(qRound(usual));
    }
    return why + u' ' + QCoreApplication::translate("Rail", "%1 will open as soon as it's ready.").arg(app);
}

QString settingsPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) + QStringLiteral("/wildos/windows-mode-windows.ini");
}

QSize rememberedSize(const QString &appId)
{
    QSettings s(settingsPath(), QSettings::IniFormat);
    const QSize size = s.value(appId + QStringLiteral("/size")).toSize();
    if (size.isValid() && size.width() >= 200 && size.height() >= 150) {
        return size;
    }
    const QScreen *screen = QGuiApplication::primaryScreen();
    const QSize avail = screen ? screen->availableGeometry().size() : QSize(1280, 800);
    return QSize(std::min(1100, avail.width() * 7 / 10), std::min(720, avail.height() * 7 / 10));
}

void rememberSize(const QString &appId, const QSize &size)
{
    if (appId.isEmpty() || appId == genericAppId || !size.isValid()) {
        return;
    }
    QSettings s(settingsPath(), QSettings::IniFormat);
    s.setValue(appId + QStringLiteral("/size"), size);
}

// Shows a window with the app id it belongs to; Qt reads the id from the
// application when the window is shown.
void showAs(RailWindow *window, quint32 state)
{
    window->rail()->offerPlace(window, state);
    const QString saved = QGuiApplication::desktopFileName();
    QGuiApplication::setDesktopFileName(window->appId());
    if (window->remoteFullScreen() && state != stateMinimized) {
        window->showFullScreen();
    } else if (state == stateMaximized) {
        window->showMaximized();
    } else if (state == stateMinimized) {
        window->showMinimized();
    } else {
        window->show();
    }
    QGuiApplication::setDesktopFileName(saved);
}
}

Rail::Rail(Client *client, double scale, QObject *parent)
    : QObject(parent)
    , m_client(client)
    , m_scale(scale)
    , m_cursor(Qt::ArrowCursor)
{
    m_clock.start();
    m_tick.setInterval(1000);
    connect(&m_tick, &QTimer::timeout, this, &Rail::tick);
    m_tick.start();
    connect(client, &Client::windowChanged, this, &Rail::order);
    connect(client, &Client::desktopSynced, this, &Rail::desktopSynced);
    connect(client, &Client::windowDeleted, this, &Rail::deleted);
    connect(client, &Client::windowIcon, this, &Rail::icon);
    connect(client, &Client::desktopChanged, this, &Rail::desktop);
    connect(client, &Client::surfaceDamaged, this, &Rail::surface);
    connect(client, &Client::primaryDamaged, this, &Rail::primary);
    connect(client, &Client::localMoveSize, this, &Rail::moveSize);
    connect(client, &Client::minMaxInfo, this, &Rail::minMax);
    connect(client, &Client::windowCloaked, this, &Rail::cloak);
    connect(client, &Client::windowProcess, this, &Rail::process);
    connect(client, &Client::connectionLost, this, &Rail::connectionLost);
    connect(client, &Client::connectionBack, this, &Rail::connectionBack);
    QDBusConnection::sessionBus().connect(QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("/org/freedesktop/Notifications"),
                                          QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("ActionInvoked"), this,
                                          SLOT(notificationAction(uint, QString)));
    connect(client, &Client::pointerImage, this, [this](const QImage &image, const QPoint &hotspot) {
        m_pointerImage = image;
        m_pointerHotspot = hotspot;
        setPointer();
    });
    connect(client, &Client::pointerHidden, this, [this] {
        m_pointerImage = QImage();
        setCursorAll(QCursor(Qt::BlankCursor));
    });
    connect(client, &Client::pointerDefault, this, [this] {
        m_pointerImage = QImage();
        setCursorAll(QCursor(Qt::ArrowCursor));
    });
    connect(client, &Client::railStarted, this, [this] {
        m_railStarted = true;
        sendWorkAreas();
    });
    connect(client, &Client::displayControlReady, this, [this] {
        // A screen changed while Windows could not be told, or the
        // connection came back with the layout it started with.
        if (!m_wanted.isEmpty() && !monitors::same(m_wanted, m_layout)) {
            relayout(m_wanted);
        }
    });
}

void Rail::setPointer()
{
    if (m_pointerImage.isNull()) {
        return;
    }
    // Windows draws the pointer for the monitor it is on there, which is
    // the monitor of the window it is over.
    const double scale = m_pointerScale > 0 ? m_pointerScale : m_scale;
    setCursorAll(pointerCursor(m_pointerImage, m_pointerHotspot, scale));
}

void Rail::pointerOver(double scale)
{
    if (std::abs(scale - m_pointerScale) < 0.01) {
        return;
    }
    m_pointerScale = scale;
    setPointer();
}

bool Rail::layoutCurrent() const
{
    if (!m_wanted.isEmpty() && !monitors::same(m_wanted, m_layout)) {
        return false;
    }
    const QList<QScreen *> screens = QGuiApplication::screens();
    if (screens.size() != m_layout.size()) {
        return false;
    }
    for (const QScreen *s : screens) {
        if (monitors::named(m_layout, s->name()) < 0) {
            return false;
        }
    }
    return true;
}

int Rail::monitorFor(const QScreen *screen) const
{
    if (!screen) {
        return m_layout.isEmpty() ? -1 : 0;
    }
    return monitors::named(m_layout, screen->name());
}

double Rail::scaleFor(const QRect &frame) const
{
    const int i = monitors::at(m_layout, frame);
    return i >= 0 ? m_layout[i].scale : m_scale;
}

double Rail::scaleForScreen(const QScreen *screen) const
{
    const int i = monitorFor(screen);
    return i >= 0 ? m_layout[i].scale : m_scale;
}

void Rail::setWorkAreas(const QHash<QString, QRectF> &areas)
{
    m_workAreas = areas;
    sendWorkAreas();
}

QRect Rail::workAreaFor(int monitor) const
{
    if (monitor < 0 || monitor >= m_layout.size() || !layoutCurrent()) {
        return {};
    }
    const auto it = m_workAreas.constFind(m_layout[monitor].name);
    return it == m_workAreas.cend() ? QRect() : monitors::workArea(m_layout[monitor], *it);
}

void Rail::sendWorkAreas()
{
    if (!m_railStarted) {
        return;
    }
    // One per monitor: Windows takes each for the monitor it is on. A
    // monitor KWin has not described keeps the whole of itself.
    QStringList sent;
    for (int i = 0; i < m_layout.size(); ++i) {
        const QRect area = workAreaFor(i);
        if (area.isValid()) {
            m_client->setWorkArea(area);
            sent.append(QStringLiteral("%1 %2x%3+%4+%5").arg(m_layout[i].name).arg(area.width()).arg(area.height()).arg(area.x()).arg(area.y()));
        }
    }
    if (!sent.isEmpty()) {
        qInfo("wildos-rdp: Windows' work area now %s", qPrintable(sent.join(QStringLiteral(", "))));
    }
}

void Rail::relayout(const QList<Monitor> &layout)
{
    m_wanted = layout;
    if (layout.isEmpty()) {
        return;
    }
    if (monitors::same(layout, m_layout)) {
        // Nothing Windows would notice; a screen swapped for one just like
        // it still has its own name here.
        m_layout = layout;
        return;
    }
    if (!m_client->sendLayout(layout)) {
        qInfo("wildos-rdp: the screens changed (%s); Windows is told when it can take a new layout", qPrintable(monitors::describe(layout)));
        return;
    }
    qInfo("wildos-rdp: Windows' monitors now %s", qPrintable(monitors::describe(layout)));
    m_layout = layout;
    // Windows moves the windows of a monitor that went onto one that is
    // left; each then goes to the monitor of the screen it is on here.
    QTimer::singleShot(1500, this, [this] {
        // Windows may reset each monitor's work area for a new layout.
        sendWorkAreas();
        for (RailWindow *w : std::as_const(m_windows)) {
            w->followScreen();
        }
    });
}

Rail::~Rail()
{
    closeAll();
}

void Rail::setCursorAll(const QCursor &cursor)
{
    m_cursor = cursor;
    for (RailWindow *w : std::as_const(m_windows)) {
        w->setCursor(cursor);
    }
}

quint32 Rail::prepare(const QString &appId, const QString &title, const QString &icon, const QString &program, int delayMs, const QString &launchId,
                      LaunchProgress::Stage stage)
{
    const quint32 token = m_nextToken++;
    auto *window = new RailWindow(this, m_client, appId.isEmpty() ? genericAppId : appId);
    window->setProperty("token", token);
    window->setProperty("launch", token);
    const QIcon themed = icon.startsWith(u'/') ? QIcon(icon) : QIcon::fromTheme(icon);
    if (!themed.isNull()) {
        window->QWindow::setIcon(themed);
    }
    window->startLoading(title, themed, rememberedSize(appId));
    Placeholder p;
    p.window = window;
    p.title = title;
    p.program = exeOf(program);
    p.path = program;
    p.appId = window->appId();
    p.icon = themed;
    if (!p.program.isEmpty() && p.appId != genericAppId) {
        // Every window this program opens belongs to the app, whether the
        // loading window takes it or not.
        m_programApps.insert(p.program, p.appId);
        m_programIcons.insert(p.program, themed);
    }
    // Opening the app again means the person wants it now, whatever they
    // cancelled before.
    m_cancelled.remove(p.program);
    p.age.start();
    m_placeholders.insert(token, p);
    reopenUnclosed(p.program);

    Launch l;
    l.id = launchId.isEmpty() ? QStringLiteral("rdp%1").arg(token) : launchId;
    l.begunAt = m_clock.elapsed();
    l.progress.begin(l.begunAt, stage);
    l.program = p.program;
    l.title = title;
    l.appId = p.appId;
    m_launchTokens.insert(l.id, token);
    m_launches.insert(token, l);
    qInfo("wildos-rdp: launch=%s %s (%s) asked for as loading window %u, stage %s", qPrintable(l.id), qPrintable(title),
          qPrintable(p.program.isEmpty() ? QStringLiteral("program not named") : p.program), token,
          qPrintable(stage == LaunchProgress::Unknown ? QStringLiteral("unknown") : LaunchProgress::idOf(stage)));
    refreshLaunch(token);

    if (delayMs <= 0) {
        showAs(window, 0x05);
    } else {
        // Board 9.12: an app that opens this quickly opens without the
        // loader at all.
        QPointer<RailWindow> guard(window);
        QTimer::singleShot(delayMs, this, [guard] {
            if (guard && guard->loading() && !guard->isVisible()) {
                showAs(guard, 0x05);
            }
        });
    }
    return token;
}

void Rail::setCold(quint32 token)
{
    if (auto it = m_placeholders.find(token); it != m_placeholders.end()) {
        it->cold = true;
    }
}

void Rail::setReconnecting(quint32 token)
{
    auto it = m_placeholders.find(token);
    if (it == m_placeholders.end()) {
        return;
    }
    it->handover = true;
    if (auto l = m_launches.find(token); l != m_launches.end()) {
        l->reconnecting = true;
        qInfo("wildos-rdp: launch=%s connecting to the session again; %s was started through the connection before", qPrintable(l->id),
              qPrintable(l->program.isEmpty() ? l->title : l->program));
        refreshLaunch(token);
    }
}

bool Rail::takesEarly(const Placeholder &p, quint32 id) const
{
    if (!p.cold || !m_preexisting.contains(id)) {
        return true;
    }
    const QString exe = m_processes.value(id);
    return p.handover && !exe.isEmpty() && p.program == exe;
}

void Rail::setProgram(quint32 token, const QString &program)
{
    auto it = m_placeholders.find(token);
    if (it == m_placeholders.end() || program.isEmpty()) {
        return;
    }
    it->program = exeOf(program);
    it->path = program;
    if (auto l = m_launches.find(token); l != m_launches.end()) {
        l->program = it->program;
    }
    if (it->appId != genericAppId) {
        m_programApps.insert(it->program, it->appId);
        m_programIcons.insert(it->program, it->icon);
    }
    reopenUnclosed(it->program);
}

void Rail::reopenUnclosed(const QString &program)
{
    // A window closed here that Windows never closed (the app ignored the
    // close, kept unsaved work, or could not be ended) is still open in
    // Windows with nothing of it on screen. Opening its app again brings it
    // back: an app that runs one copy only brings that window forward, and
    // the loading window would close on a window nobody can see (issue 202,
    // Affinity).
    if (program.isEmpty()) {
        return;
    }
    const QList<quint32> ids = m_closing.keys();
    for (quint32 id : ids) {
        const Closing c = m_closing.value(id);
        if (!c.hidden || !c.stalled || m_processes.value(id) != program || !m_windows.contains(id)) {
            continue;
        }
        log(id, QStringLiteral("closed %1 s ago and still open in Windows; its app is opened again, so it comes back").arg(c.since.elapsed() / 1000));
        reopen(id);
        stepAsideFor(id);
    }
}

bool Rail::update(quint32 token, const QString &stage, const QString &reason, int percent, const QString &progress)
{
    if (token == 0) {
        // The connection's own loading window, which its caller has no
        // token for (it was made from the command line).
        for (auto p = m_placeholders.cbegin(); p != m_placeholders.cend(); ++p) {
            if (p->cold) {
                token = p.key();
            }
        }
    }
    const auto it = m_placeholders.constFind(token);
    RailWindow *w = it != m_placeholders.cend() ? it->window.data() : m_loadingByToken.value(token).data();
    if (!w || !w->loading()) {
        return false;
    }
    auto l = m_launches.find(token);
    if (stage == QLatin1String("almost")) {
        // The app's process is up (an agent from before launch stages).
        if (l != m_launches.end() && l->progress.advance(LaunchProgress::Almost, m_clock.elapsed())) {
            refreshLaunch(token);
        }
    } else if (stage == QLatin1String("handed")) {
        qInfo("wildos-rdp: %s loading window %u: the app handed the start to its copy already running", qPrintable(launchTag(token)), token);
        if (toOpenWindow(token)) {
            return true;
        }
        // That copy answers in its own time and its own way (#320: OneDrive
        // opens its folder in File Explorer, or its sign-in window): the
        // loading window takes whatever new window comes for a moment, and
        // goes quietly if nothing does.
        if (l != m_launches.end() && l->handedAt < 0) {
            l->handedAt = m_clock.elapsed();
            refreshLaunch(token);
        }
        return true;
    } else if (stage == QLatin1String("ended")) {
        qInfo("wildos-rdp: %s loading window %u: the app ended before it opened", qPrintable(launchTag(token)), token);
        if (toOpenWindow(token)) {
            return true;
        }
        const QString title = l != m_launches.end() ? l->title : w->title();
        w->setLoadingEnded(tr("%1 closed before it opened").arg(title), tr("It may have run into a problem. You can try opening it again."));
        if (l != m_launches.end()) {
            l->ended = true;
            reportResult(token, QStringLiteral("failed"), QStringLiteral("closed"), 0);
        }
        return true;
    }
    if (!reason.isEmpty() && l != m_launches.end()) {
        l->agentReason = reason;
        l->agentPercent = percent;
        l->agentProgress = progress;
        refreshLaunch(token);
    }
    return true;
}

bool Rail::toOpenWindow(quint32 token)
{
    // A single-instance app (Signal, Teams) hands a second start to the
    // copy already running and ends: that copy's window is the answer, so
    // the loading window goes instead of staying beside it.
    const auto it = m_placeholders.constFind(token);
    if (it == m_placeholders.cend()) {
        return false;
    }
    const Placeholder p = *it;
    for (RailWindow *o : std::as_const(m_windows)) {
        if (o == p.window || o->loading() || o->isPopup() || !o->isVisible()) {
            continue;
        }
        const bool same = (!p.program.isEmpty() && m_processes.value(o->remoteId()) == p.program) || (p.appId != genericAppId && o->appId() == p.appId)
                          || (!p.title.isEmpty() && o->title() == p.title);
        if (same) {
            log(o->remoteId(), QStringLiteral("already open; loading window %1 closes").arg(token));
            cancel(token, QStringLiteral("window"), o->remoteId());
            o->requestActivate();
            return true;
        }
    }
    return false;
}

bool Rail::launchStage(const QString &launchId, LaunchProgress::Stage stage, double elapsed, double remaining, const QHash<QString, double> &expected)
{
    const quint32 token = m_launchTokens.value(launchId);
    auto l = m_launches.find(token);
    if (!token || l == m_launches.end()) {
        return false;
    }
    const LaunchProgress::Stage before = l->progress.stage();
    l->progress.update(stage, elapsed, remaining, expected, m_clock.elapsed());
    if (l->progress.stage() != before) {
        qInfo("wildos-rdp: launch=%s stage %s at %.2f s since the click, about %d s left", qPrintable(l->id),
              qPrintable(LaunchProgress::idOf(l->progress.stage())), l->progress.sinceClick(m_clock.elapsed()), l->progress.remaining(m_clock.elapsed()));
    }
    refreshLaunch(token);
    return true;
}

bool Rail::launchStuck(const QString &launchId, const QString &state)
{
    const quint32 token = m_launchTokens.value(launchId);
    auto l = m_launches.find(token);
    RailWindow *w = loadingWindow(token);
    if (!token || l == m_launches.end() || !w || !w->loading() || !m_placeholders.contains(token)) {
        return false;
    }
    if (state == QLatin1String("asking")) {
        // A loading window that already says the launch is over keeps
        // saying that.
        if (l->ended || l->overdue) {
            return false;
        }
        l->stuck = state;
        w->setLoadingAsking(tr("%1 is already running").arg(l->title),
                            tr("%1 is already running in Windows but isn't showing a window.").arg(l->title) + u' '
                                + tr("Ending it loses anything it hasn't saved."));
        qInfo("wildos-rdp: launch=%s asks whether to end the copy of %s already running in Windows with no window", qPrintable(l->id),
              qPrintable(l->title));
    } else if (state == QLatin1String("waiting") || state == QLatin1String("reopening")) {
        l->stuck.clear();
        w->clearLoadingAsking();
        if (state == QLatin1String("reopening")) {
            // Opening starts again: its usual time counts from now.
            l->progress.startAgain(m_clock.elapsed());
            l->slowChecked = false;
            qInfo("wildos-rdp: launch=%s the stuck copy was ended; %s is starting again", qPrintable(l->id), qPrintable(l->title));
        }
    } else if (state == QLatin1String("not_ended")) {
        l->stuck.clear();
        l->ended = true;
        w->setLoadingEnded(tr("%1 couldn't be ended").arg(l->title),
                           tr("Windows didn't end it. Shut Windows down in Settings, then try again."));
        qInfo("wildos-rdp: launch=%s the stuck copy of %s couldn't be ended", qPrintable(l->id), qPrintable(l->title));
    } else {
        return false;
    }
    refreshLaunch(token);
    return true;
}

void Rail::stuckChoice(quint32 token, const QString &action)
{
    auto l = m_launches.find(token);
    if (l == m_launches.end() || l->stuck != QLatin1String("asking")) {
        return;
    }
    const bool end = action == QLatin1String("end_and_reopen");
    qInfo("wildos-rdp: launch=%s %s", qPrintable(l->id), end ? "End it and open again" : "Keep waiting");
    if (RailWindow *w = loadingWindow(token)) {
        w->clearLoadingAsking();
    }
    if (end) {
        l->stuck = QStringLiteral("ending");
    } else {
        l->stuck.clear();
    }
    Q_EMIT launchAction(l->id, action);
    refreshLaunch(token);
}

void Rail::advanceLaunches(LaunchProgress::Stage stage, bool connectionOnly)
{
    const qint64 now = m_clock.elapsed();
    for (auto l = m_launches.begin(); l != m_launches.end(); ++l) {
        const auto p = m_placeholders.constFind(l.key());
        // Only the connection's own app waits on the connection; an app
        // opened through it waits on Windows starting it.
        if (connectionOnly && (p == m_placeholders.cend() || !p->cold)) {
            continue;
        }
        if (l->progress.advance(stage, now)) {
            qInfo("wildos-rdp: launch=%s stage %s (seen here) at %.2f s since the click", qPrintable(l->id), qPrintable(LaunchProgress::idOf(stage)),
                  l->progress.sinceClick(now));
            refreshLaunch(l.key());
        }
    }
}

QString Rail::launchTag(quint32 token) const
{
    const auto l = m_launches.constFind(token);
    return l == m_launches.cend() ? QStringLiteral("launch=none") : QStringLiteral("launch=") + l->id;
}

void Rail::loadingShown(quint32 token)
{
    auto it = m_placeholders.find(token);
    if (it != m_placeholders.end() && it->age.isValid()) {
        Q_EMIT loadingVisible(token, it->age.elapsed());
        it->age.invalidate();
    }
}

bool Rail::cancel(quint32 token, const QString &reason, quint32 shown)
{
    auto it = m_placeholders.find(token);
    if (it == m_placeholders.end()) {
        return false;
    }
    Placeholder p = *it;
    m_placeholders.erase(it);
    if (p.window) {
        p.window->hide();
        p.window->deleteLater();
    }
    qInfo("wildos-rdp: %s loading window %u closes: %s", qPrintable(launchTag(token)), token, qPrintable(reason));
    if (reason == QLatin1String("window")) {
        reportResult(token, QStringLiteral("visible"), QString(), shown);
    } else if (reason == QLatin1String("cancelled")) {
        reportResult(token, QStringLiteral("failed"), QStringLiteral("cancelled"), 0);
    } else if (reason == QLatin1String("ended")) {
        reportResult(token, QStringLiteral("failed"), QStringLiteral("connection_lost"), 0);
    } else if (reason == QLatin1String("handed")) {
        reportResult(token, QStringLiteral("handed"), QString(), 0);
    } else if (reason == QLatin1String("timeout") && !m_launches.value(token).overdue) {
        reportResult(token, QStringLiteral("failed"), QStringLiteral("no_window"), 0);
    }
    // Whatever is left of the launch (Try again, or a result already
    // given) ends with its window.
    if (const auto l = m_launches.constFind(token); l != m_launches.cend()) {
        m_launchTokens.remove(l->id);
        taskbar(l->appId, -1, false);
        m_launches.erase(l);
    }
    Q_EMIT loadingFinished(token, reason == QLatin1String("retry") ? QStringLiteral("cancelled") : reason, shown);
    return true;
}

void Rail::cancelledHere(quint32 token)
{
    const auto it = m_placeholders.constFind(token);
    const QString program = it != m_placeholders.cend() ? it->program : QString();
    if (cancel(token, QStringLiteral("cancelled")) && !program.isEmpty()) {
        // Windows may well start the app anyway; its window is closed as it
        // comes rather than appear after the person said no.
        m_cancelled[program].append(QDateTime::currentMSecsSinceEpoch() + cancelledForMs);
    }
}

void Rail::detailsRequested(quint32 token)
{
    if (const auto l = m_launches.constFind(token); l != m_launches.cend()) {
        Q_EMIT launchAction(l->id, QStringLiteral("details"));
    }
    Q_EMIT loadingDetails(token);
}

void Rail::retryRequested(quint32 token)
{
    if (const auto l = m_launches.constFind(token); l != m_launches.cend()) {
        qInfo("wildos-rdp: launch=%s Try again", qPrintable(l->id));
        Q_EMIT launchAction(l->id, QStringLiteral("retry"));
    }
    Q_EMIT loadingRetry(token);
    // The agent opens the app again with a loading window of its own.
    cancel(token, QStringLiteral("retry"));
}

bool Rail::takeCancelled(const QString &program)
{
    auto it = m_cancelled.find(program);
    if (program.isEmpty() || it == m_cancelled.end()) {
        return false;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    it->removeIf([now](qint64 until) { return until < now; });
    const bool taken = !it->isEmpty();
    if (taken) {
        it->removeFirst();
    }
    if (it->isEmpty()) {
        m_cancelled.erase(it);
    }
    return taken;
}

void Rail::connectionEnded(const QString &why)
{
    qInfo("wildos-rdp: the connection ended: %s", qPrintable(why));
    for (auto l = m_launches.cbegin(); l != m_launches.cend(); ++l) {
        qInfo("wildos-rdp: launch=%s the connection to Windows ended while it was waiting: %s", qPrintable(l->id), qPrintable(why));
    }
    closeAll();
}

void Rail::closeAll()
{
    const QList<quint32> tokens = m_placeholders.keys();
    for (quint32 token : tokens) {
        cancel(token, QStringLiteral("ended"));
    }
    // Launches whose window was still handing over.
    const QList<quint32> handing = m_launches.keys();
    for (quint32 token : handing) {
        reportResult(token, QStringLiteral("failed"), QStringLiteral("connection_lost"), 0);
    }
    const QList<quint32> ids = m_windows.keys();
    for (quint32 id : ids) {
        deleted(id);
    }
    m_pending.clear();
    m_notShown.clear();
    m_forced.clear();
    m_waitingPopups.clear();
    m_trayWindows.clear();
    m_trayClickAt.invalidate();
}

void Rail::trayClicked(quint32 owner, const QPoint &at)
{
    bool ok = false;
    const QPoint remote = toRemote(at, nullptr, &ok);
    if (ok) {
        m_client->sendMouse(PTR_FLAGS_MOVE, remote.x(), remote.y());
    }
    m_trayOwner = owner;
    m_trayClickAt.start();
}

RailWindow *Rail::takePlaceholder(quint32 id, const QString &title, bool early)
{
    if (m_placeholders.isEmpty()) {
        return nullptr;
    }
    // The loading window for the program the new window belongs to, when
    // Windows has said which that is; a window of another program is never
    // taken for it. Otherwise the one whose app the title names, or the one
    // waiting longest.
    QList<quint32> tokens = m_placeholders.keys();
    std::sort(tokens.begin(), tokens.end());
    if (early) {
        tokens.removeIf([this, id](quint32 token) { return !takesEarly(m_placeholders.value(token), id); });
    }
    const QString exe = m_processes.value(id);
    quint32 best = 0;
    if (!exe.isEmpty()) {
        for (quint32 token : tokens) {
            if (m_placeholders.value(token).program == exe) {
                best = token;
                break;
            }
        }
    }
    if (!best && !exe.isEmpty() && !m_programApps.contains(exe)) {
        // Another app's program is never a launcher's.
        const QString image = m_images.value(id);
        for (quint32 token : tokens) {
            if (besideProgram(m_placeholders.value(token).path, image)) {
                best = token;
                break;
            }
        }
    }
    if (!best) {
        // Another program can own the app's window (a packaged app's frame
        // host, a launcher that starts the real program); a title naming
        // the app is enough then.
        for (quint32 token : tokens) {
            const QString t = m_placeholders.value(token).title;
            if (!t.isEmpty() && title.contains(t, Qt::CaseInsensitive)) {
                best = token;
                break;
            }
        }
    }
    if (!best && !early) {
        // A start handed to a copy already running: what that copy shows
        // can be another program's window (OneDrive's folder is File
        // Explorer's), so any new window is the answer.
        for (quint32 token : tokens) {
            const auto l = m_launches.constFind(token);
            if (l != m_launches.cend() && l->handedAt >= 0 && m_createdAt.value(id, -1) >= l->begunAt) {
                best = token;
                break;
            }
        }
    }
    if (!best) {
        // Otherwise only loading windows that do not know their program may
        // still be this window's. One that does is never given a window
        // whose program Windows has not named: on reconnecting, a window
        // another app left open would take it.
        tokens.removeIf([this](quint32 token) { return !m_placeholders.value(token).program.isEmpty(); });
    }
    if (!best && !tokens.isEmpty()) {
        best = tokens.first();
    }
    if (!best) {
        return nullptr;
    }
    Placeholder p = m_placeholders.take(best);
    if (!p.window) {
        return nullptr;
    }
    m_adopted.insert(best, p);
    return p.window;
}

QString Rail::appIdFor(quint32 id) const
{
    if (const QString app = m_apps.value(id); !app.isEmpty()) {
        return app;
    }
    const auto it = m_pending.constFind(id);
    if (it != m_pending.cend() && it->state.owner) {
        if (RailWindow *owner = m_windows.value(it->state.owner)) {
            return owner->appId();
        }
    }
    const QString exe = m_processes.value(id);
    if (const QString app = m_programApps.value(exe); !app.isEmpty()) {
        return app;
    }
    // A program nothing is known about still groups its own windows.
    if (!exe.isEmpty()) {
        return QStringLiteral("windows-") + exe.section(u'.', 0, 0);
    }
    return genericAppId;
}

bool Rail::ownedByShownWindow(const RailOrder &s) const
{
    RailWindow *owner = m_windows.value(s.owner);
    return owner && owner->isVisible();
}

RailWindow *Rail::parentFor(quint32 id) const
{
    const RailOrder &s = m_pending.value(id).state;
    if (RailWindow *owner = m_windows.value(s.owner); owner && !owner->isPopup()) {
        return owner;
    }
    // A menu often names no owner: it belongs to the window it opens over,
    // the topmost one first.
    const QPoint origin(s.offset);
    for (quint32 z : m_zOrder) {
        RailWindow *w = m_windows.value(z);
        if (w && !w->isPopup() && w->isVisible() && w->frame().contains(origin)) {
            return w;
        }
    }
    for (RailWindow *w : m_windows) {
        if (!w->isPopup() && w->isVisible() && w->frame().contains(origin)) {
            return w;
        }
    }
    if (RailWindow *active = m_windows.value(m_active); active && !active->isPopup() && active->isVisible()) {
        return active;
    }
    for (RailWindow *w : m_windows) {
        if (!w->isPopup() && w->isVisible()) {
            return w;
        }
    }
    return nullptr;
}

void Rail::desktopSynced()
{
    // Only the first sync counts: after a reconnection the windows Windows
    // sends again are known already, and a new one can be the window of an
    // app opened while the connection was down.
    m_synced = true;
    // A handed over launch has the session's windows now: it is waiting
    // for its app again, not for Windows.
    const QList<quint32> tokens = m_launches.keys();
    for (quint32 token : tokens) {
        auto l = m_launches.find(token);
        if (l != m_launches.end() && l->reconnecting) {
            l->reconnecting = false;
            refreshLaunch(token);
        }
    }
}

void Rail::order(const RailOrder &o)
{
    if (!m_synced && !m_syncWaiting) {
        // A Windows that never says its sync is over is not waited for long.
        m_syncWaiting = true;
        QTimer::singleShot(syncWaitMs, this, &Rail::desktopSynced);
    }
    Pending &p = m_pending[o.id];
    RailOrder &s = p.state;
    if (o.created && !m_synced && !m_windows.contains(o.id)) {
        m_preexisting.insert(o.id);
    }
    if (o.created) {
        s = RailOrder();
        s.id = o.id;
        s.showState = 0x05;
        m_createdAt.insert(o.id, m_clock.elapsed());
    }
    const quint32 f = o.fields;
    if (f & WINDOW_ORDER_FIELD_OWNER) {
        s.owner = o.owner;
    }
    if (f & WINDOW_ORDER_FIELD_STYLE) {
        s.style = o.style;
        s.exStyle = o.exStyle;
    }
    if (f & WINDOW_ORDER_FIELD_SHOW) {
        s.showState = o.showState;
    }
    if (f & WINDOW_ORDER_FIELD_TITLE) {
        s.title = o.title;
    }
    if (f & WINDOW_ORDER_FIELD_WND_OFFSET) {
        s.offset = o.offset;
    }
    if (f & WINDOW_ORDER_FIELD_WND_SIZE) {
        s.size = o.size;
    }
    if (f & (WINDOW_ORDER_FIELD_RESIZE_MARGIN_X | WINDOW_ORDER_FIELD_RESIZE_MARGIN_Y)) {
        s.resizeMargins = o.resizeMargins;
    }
    if (f & WINDOW_ORDER_FIELD_VISIBILITY) {
        s.visibility = o.visibility;
    }
    s.fields |= f;

    if (qEnvironmentVariableIsSet("WILDOS_RDP_DEBUG")) {
        qInfo("window %08x%s fields=%08x style=%08x ex=%08x owner=%08x show=%u rect=%d,%d %dx%d title=%s", o.id, o.created ? " new" : "", f,
              s.style, s.exStyle, s.owner, s.showState, s.offset.x(), s.offset.y(), s.size.width(), s.size.height(), qPrintable(s.title));
    }

    RailWindow *w = m_windows.value(o.id);
    const bool visible = s.showState != stateHidden && s.size.width() > 0 && s.size.height() > 0;
    if (o.created) {
        log(o.id, QStringLiteral("created \"%1\" show %2").arg(s.title).arg(s.showState));
    }
    if (!w) {
        if (visible) {
            realize(o.id);
        } else {
            notShown(o.id, s.showState == stateHidden ? QStringLiteral("hidden by Windows") : QStringLiteral("no size"));
        }
        return;
    }
    if (f & WINDOW_ORDER_FIELD_TITLE) {
        w->setRemoteTitle(s.title);
    }
    if (f & (WINDOW_ORDER_FIELD_WND_OFFSET | WINDOW_ORDER_FIELD_WND_SIZE)) {
        w->setFrame(QRect(s.offset, s.size));
        if (w->isPopup()) {
            if (RailWindow *parent = qobject_cast<RailWindow *>(w->transientParent())) {
                // Measured on the parent's monitor, where the parent is.
                const double scale = parent->scale();
                const QPoint delta = s.offset - parent->frame().topLeft();
                w->setPosition(parent->position() + QPoint(int(std::lround(delta.x() / scale)), int(std::lround(delta.y() / scale))));
            }
        }
    }
    if ((f & (WINDOW_ORDER_FIELD_STYLE | WINDOW_ORDER_FIELD_WND_OFFSET | WINDOW_ORDER_FIELD_WND_SIZE)) && !w->loading() && !m_closing.contains(o.id)) {
        updateFullScreen(w, s);
    }
    if ((f & WINDOW_ORDER_FIELD_STYLE) && (s.style & WS_DISABLED)) {
        if (auto it = m_closing.find(o.id); it != m_closing.end() && !it->disabled) {
            // Disabled by Windows after the close: a modal question is up.
            it->disabled = true;
            log(o.id, QStringLiteral("disabled %1 ms after its close: asking").arg(it->since.elapsed()));
            if (it->hidden && !it->unwanted) {
                reopen(o.id);
            }
        }
    }
    if ((f & WINDOW_ORDER_FIELD_SHOW) && m_closing.contains(o.id)) {
        // Closed here already: it stays off screen whatever Windows says
        // about it, until it goes or the close turns out not to happen.
        w->setShowState(s.showState);
        return;
    }
    if ((f & WINDOW_ORDER_FIELD_SHOW) && w->loading()) {
        // The window a loading window took is being hidden or minimised
        // before the app ever showed in it: not the app's window after all.
        if (s.showState == stateHidden || s.showState == stateMinimized) {
            giveBack(w);
            return;
        }
        w->setShowState(s.showState);
        return;
    }
    if (f & WINDOW_ORDER_FIELD_SHOW) {
        const quint32 before = w->remoteMinimized() ? stateMinimized : 0;
        w->setShowState(s.showState);
        if (s.showState == stateHidden) {
            w->hide();
        } else if (s.showState == stateMinimized) {
            if (!w->isPopup()) {
                w->showMinimized();
            }
        } else if (s.showState == stateMaximized) {
            if (!w->isPopup() && !(w->windowStates() & Qt::WindowMaximized)) {
                w->showMaximized();
            }
        } else {
            if (!w->isVisible()) {
                showAs(w, s.showState);
            } else if (!w->isPopup() && (w->windowStates() & Qt::WindowMaximized) && !w->localMaximisePending()) {
                // A window maximised here that Windows has not maximised
                // yet is not restored by the state Windows still has.
                w->showNormal();
                w->resize(w->logicalSize(s.size));
            } else if (before == stateMinimized) {
                w->requestActivate();
            }
        }
    }
}

void Rail::realize(quint32 id)
{
    Pending &p = m_pending[id];
    const RailOrder &s = p.state;
    if (m_cloaked.contains(id)) {
        notShown(id, QStringLiteral("cloaked by Windows"));
        return;
    }
    if (m_deciding.contains(id)) {
        notShown(id, QStringLiteral("waiting for Windows to name its program"));
        return;
    }
    // A full screen window is never a popup, whatever its styles: a popup
    // here stays above every other window, Wild OS's own included, and
    // cannot fill the screen (issue 92: LogMeIn's full screen view). Nor is
    // a window Windows lists as an app's own that was held back as one
    // (#253: a borderless, see-through main window).
    const int fullMonitor = fullScreenMonitor(s);
    bool popup = fullMonitor < 0 && !m_forced.contains(id) && isPopup(s.style, s.exStyle);
    // What a tray icon opens has no window here to be a popup of, and one
    // that happens to be open is not its own. Its shadow stays out.
    const bool tray = m_trayWindows.contains(id)
        || (popup && m_trayClickAt.isValid() && m_trayClickAt.elapsed() < trayMenuMs && !ownedByShownWindow(s)
            && !(s.exStyle & WS_EX_TRANSPARENT));
    if (tray) {
        popup = false;
        m_trayWindows.insert(id);
        m_trayClickAt.invalidate();
    }
    const QRect rect(s.offset, s.size);
    // Windows 11 draws a window's drop shadow as see-through windows round
    // it; the compositor draws shadows here. A see-through window over an
    // app window is content (a XAML island, an overlay) and is shown.
    if ((s.exStyle & WS_EX_LAYERED) && popup && !overlapsAppWindow(rect)) {
        notShown(id, QStringLiteral("see-through popup beside an app window rather than over one"));
        return;
    }
    RailWindow *parent = nullptr;
    if (popup) {
        parent = parentFor(id);
        if (!parent) {
            notShown(id, QStringLiteral("a popup with no window to belong to yet"));
            m_waitingPopups.insert(id);
            return;
        }
    }
    m_waitingPopups.remove(id);
    // An app's main window is often owned by a hidden window of its own;
    // it is still the app's window, not a dialog of another.
    const bool topLevel = !popup && !tray && !ownedByShownWindow(s);
    const bool appSized = s.size.width() >= 160 && s.size.height() >= 100;
    const bool shown = s.showState == 0x05 || s.showState == stateMaximized;
    // A dialog a closing window opens (Save changes?) is its question: the
    // window stays for it. Popups of a window already hidden belong to
    // nothing on screen.
    quint32 closingOwner = 0;
    if (m_closing.contains(s.owner)) {
        if (popup && m_closing.value(s.owner).hidden) {
            notShown(id, QStringLiteral("a popup of a window closed here"));
            return;
        }
        if (!popup) {
            closingOwner = s.owner;
            m_closing[s.owner].dialogs.insert(id);
            log(id, QStringLiteral("opened by a window that is closing; shown for an answer"));
            if (m_closing.value(s.owner).hidden) {
                reopen(s.owner);
            }
        }
    }
    RailWindow *w = nullptr;
    bool adopted = false;
    // The window of a launch (taken by its loading window, or opened before
    // the loading window was due): never the window of a cancelled one.
    quint32 launch = 0;
    const bool early = m_preexisting.contains(id);
    if (topLevel && appSized && shown && !closingOwner && fullMonitor < 0 && (!m_placeholders.isEmpty() || !m_cancelled.isEmpty())) {
        if (!m_processes.contains(id) && !m_askedProcess.contains(id)) {
            // Which program this is decides which loading window it takes;
            // Windows answers within a few milliseconds.
            m_askedProcess.insert(id);
            m_deciding.insert(id);
            m_client->requestProcess(id);
            QTimer::singleShot(processWaitMs, this, [this, id] {
                if (m_deciding.remove(id)) {
                    log(id, QStringLiteral("no answer about its program; matched by name"));
                    if (m_pending.contains(id) && !m_windows.contains(id)) {
                        realize(id);
                    }
                }
            });
            return;
        }
        w = takePlaceholder(id, s.title, early);
        if (w && !w->isVisible()) {
            // The app opened before its loading window was due (board 9.12):
            // it opens on its own, with the loading window's app id.
            const quint32 token = w->property("token").toUInt();
            QString app = w->appId();
            if (app == genericAppId && m_processes.contains(id)) {
                // A loading window that did not know its app: the program's.
                app = QStringLiteral("windows-") + m_processes.value(id).section(u'.', 0, 0);
            }
            m_adopted.remove(token);
            w->deleteLater();
            w = nullptr;
            m_apps.insert(id, app);
            launch = token;
            log(id, QStringLiteral("opened before loading window %1 was due; %2").arg(token).arg(launchTag(token)));
            Q_EMIT loadingFinished(token, QStringLiteral("window"), id);
        }
        if (w) {
            adopted = true;
            w->adopt(id);
            if (w->appId() == genericAppId && m_processes.contains(id)) {
                // The loading window did not know its app (a program Windows
                // mode has no entry for); Windows has just named the program,
                // which groups its windows and is never the generic W.
                w->setAppId(QStringLiteral("windows-") + m_processes.value(id).section(u'.', 0, 0));
            }
            if (!m_apps.contains(id)) {
                m_apps.insert(id, w->appId());
            }
            launch = w->property("token").toUInt();
            log(id, QStringLiteral("takes over loading window %1 (%2); %3").arg(launch).arg(w->appId(), launchTag(launch)));
            if (auto l = m_launches.find(launch); l != m_launches.end() && l->progress.advance(LaunchProgress::Almost, m_clock.elapsed())) {
                refreshLaunch(launch);
            }
            Q_EMIT loadingFinished(launch, QStringLiteral("window"), id);
        }
    }
    if (!w) {
        w = new RailWindow(this, m_client, appIdFor(id));
        if (launch) {
            // It reports the launch as done once it has drawn on screen.
            w->setProperty("launch", launch);
        }
        if (!m_processes.contains(id) && !m_askedProcess.contains(id) && !popup) {
            m_askedProcess.insert(id);
            m_client->requestProcess(id);
        }
        const QIcon known = m_programIcons.value(m_processes.value(id));
        if (!known.isNull()) {
            w->QWindow::setIcon(known);
        }
    }
    w->setRemoteState(id, s.style, s.exStyle, popup);
    w->setRemoteFullScreen(fullMonitor >= 0, screenOf(fullMonitor));
    w->setOwner(s.owner);
    w->setShowState(s.showState);
    if (tray) {
        w->keepWindowsSize();
    }
    w->setFrame(rect);
    w->setRemoteTitle(s.title);
    if (!p.icon.isNull()) {
        w->setIcon(p.icon, p.iconBig);
    }
    m_windows.insert(id, w);
    m_notShown.remove(id);
    if (const auto known = m_surfaces.constFind(id); known != m_surfaces.cend()) {
        w->surfaceDamaged(known->first, QRect(QPoint(0, 0), known->second), known->second);
    }
    Q_EMIT windowShown(id, s.title);
    if (!popup && !m_waitingPopups.isEmpty()) {
        // A menu or panel that came before any window to belong to has
        // one once this is on screen.
        QTimer::singleShot(appIdWaitMs + 100, this, &Rail::retryWaitingPopups);
    }
    if (adopted) {
        m_loadingByToken.insert(w->property("token").toUInt(), w);
        if (!(s.style & WS_THICKFRAME) && !(s.style & WS_MAXIMIZE)) {
            // Its own size, next time, from the start.
            rememberSize(w->appId(), w->logicalSize(s.size));
        }
        w->beginHandoff();
        return;
    }
    if (!popup && !tray) {
        stepAsideFor(id);
    }
    if (topLevel && appSized && shown && !closingOwner && !launch && takeCancelled(m_processes.value(id))) {
        log(id, QStringLiteral("belongs to a launch cancelled on its loading window; closed without being shown"));
        m_notShown.insert(id, QStringLiteral("closed on sight: its launch was cancelled on its loading window"));
        Closing c;
        c.since.start();
        c.title = s.title;
        c.pid = m_pids.value(id);
        c.hidden = true;
        c.unwanted = true;
        m_closing.insert(id, c);
        m_client->sysCommand(id, SC_CLOSE);
        QTimer::singleShot(closeEndMs, this, [this, id] { closeUnanswered(id, true); });
        return;
    }
    log(id, QStringLiteral("shown as %1 (%2)")
                .arg(popup ? QStringLiteral("a popup") : tray ? QStringLiteral("a tray icon's menu") : fullMonitor >= 0 ? QStringLiteral("a full screen window") : QStringLiteral("a window"), w->appId()));
    if (popup) {
        w->setTransientParent(parent);
        const double scale = parent->scale();
        const QPoint delta = s.offset - parent->frame().topLeft();
        w->setGeometry(QRect(parent->position() + QPoint(int(std::lround(delta.x() / scale)), int(std::lround(delta.y() / scale))),
                             w->logicalSize(s.size)));
        showAs(w, s.showState);
        return;
    }
    if (RailWindow *owner = m_windows.value(s.owner); owner && owner->isVisible()) {
        w->setTransientParent(owner);
    }
    w->resize(w->logicalSize(s.size));
    if (tray || m_apps.contains(id) || ownedByShownWindow(s) || m_programApps.contains(m_processes.value(id))) {
        showAs(w, s.showState);
        return;
    }
    // The agent says which app this is in a moment; showing it once with
    // that app's id puts it straight into the right taskbar group.
    QPointer<RailWindow> guard(w);
    QTimer::singleShot(appIdWaitMs, this, [this, guard, id] {
        if (guard && !guard->isVisible() && m_windows.value(id) == guard) {
            const RailOrder &state = m_pending.value(id).state;
            if (state.showState != stateHidden && !m_cloaked.contains(id)) {
                showAs(guard, state.showState);
            }
        }
    });
}

void Rail::stepAsideFor(quint32 id)
{
    // A window of the program a loading window waits for is on screen but
    // was not the one it took (a first-run question, a small dialog before
    // the main window). The app is up: if the loading window has not taken
    // one by the time this has been showing a moment, it goes, so it never
    // sits there saying the app is still opening.
    const QString exe = m_processes.value(id);
    if (exe.isEmpty()) {
        return;
    }
    QTimer::singleShot(stepAsideMs, this, [this, id, exe] {
        RailWindow *w = m_windows.value(id);
        if (!w || !w->isVisible() || m_closing.contains(id)) {
            return;
        }
        const QList<quint32> tokens = m_placeholders.keys();
        for (quint32 token : tokens) {
            if (m_placeholders.value(token).program == exe && takesEarly(m_placeholders.value(token), id)) {
                log(id, QStringLiteral("is on screen and loading window %1 took nothing; it goes").arg(token));
                cancel(token, QStringLiteral("window"), id);
            }
        }
    });
}

int Rail::fullScreenMonitor(const RailOrder &s) const
{
    if (!fullScreenStyle(s.style, s.exStyle) || s.size.width() <= 0 || s.size.height() <= 0) {
        return -1;
    }
    return monitors::covered(m_layout, QRect(s.offset, s.size));
}

QPoint Rail::toLocal(const QRect &frame, bool *ok) const
{
    const int i = monitors::at(m_layout, frame);
    *ok = i >= 0 && m_layout[i].logical.isValid();
    if (!*ok) {
        return {};
    }
    const Monitor &m = m_layout[i];
    const QPoint d = frame.topLeft() - m.rect.topLeft();
    return m.logical.topLeft() + QPoint(int(std::lround(d.x() / m.scale)), int(std::lround(d.y() / m.scale)));
}

QPoint Rail::toRemote(const QPoint &local, const QScreen *screen, bool *ok) const
{
    int i = -1;
    for (int n = 0; n < m_layout.size(); ++n) {
        if (m_layout[n].logical.contains(local)) {
            i = n;
            break;
        }
    }
    if (i < 0) {
        // Its corner is off every screen (dragged partly off the left):
        // measured from the screen it is on.
        i = monitorFor(screen);
    }
    *ok = i >= 0 && m_layout[i].logical.isValid();
    if (!*ok) {
        return {};
    }
    const Monitor &m = m_layout[i];
    const QPoint d = local - m.logical.topLeft();
    return m.rect.topLeft() + QPoint(int(std::lround(d.x() * m.scale)), int(std::lround(d.y() * m.scale)));
}

void Rail::offerPlace(RailWindow *w, quint32 state)
{
    if (w->isVisible() || w->isPopup()) {
        return;
    }
    m_offers.removeIf([](const PlaceOffer &o) { return !o.window || o.age.elapsed() > 10000; });
    m_offers.removeIf([w](const PlaceOffer &o) { return o.window == w; });
    PlaceOffer o;
    o.window = w;
    o.appId = w->appId();
    o.size = w->size();
    // A loading window, or one Windows shows maximised or full screen, has
    // no place of Windows' own to go to; it is still offered, so moves to
    // it are heard.
    if (w->remoteId() && !w->loading() && w->frame().isValid() && state != 0x03 && !w->remoteFullScreen()) {
        o.at = toLocal(w->frame(), &o.hasPlace);
    }
    o.tray = m_trayWindows.contains(w->remoteId());
    o.age.start();
    m_offers.append(o);
    if (!o.tray) {
        m_placeKeys.insert(w->placeKey(), w);
    }
}

QString Rail::takePlace(const QString &appId, int width, int height)
{
    // The agent can name the window's app between the offer and KWin
    // mapping it, so the size decides when the app id no longer matches.
    auto near = [&](const PlaceOffer &o) {
        return o.window && std::abs(o.size.width() - width) <= 4 && std::abs(o.size.height() - height) <= 4;
    };
    qsizetype found = -1;
    for (qsizetype i = 0; i < m_offers.size(); ++i) {
        if (near(m_offers[i]) && (found < 0 || (m_offers[i].window->appId() == appId && m_offers[found].window->appId() != appId))) {
            found = i;
        }
    }
    if (found < 0) {
        return {};
    }
    const PlaceOffer o = m_offers.takeAt(found);
    QJsonObject out;
    if (o.tray) {
        // No key: a menu moved to fit the screen here stays put in Windows.
        out.insert(QStringLiteral("tray"), true);
    } else {
        out.insert(QStringLiteral("key"), QString::number(o.window->placeKey()));
    }
    if (o.window->loading()) {
        // Centred on the screen the person is using, never at a place kept
        // from an earlier window.
        out.insert(QStringLiteral("loading"), true);
    }
    if (o.hasPlace) {
        out.insert(QStringLiteral("x"), o.at.x());
        out.insert(QStringLiteral("y"), o.at.y());
        if (o.window->remoteId()) {
            log(o.window->remoteId(), QStringLiteral("placed where Windows has it, at %1,%2").arg(o.at.x()).arg(o.at.y()));
        }
    }
    return QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact));
}

quint64 Rail::loadingKey(const QString &appId, int width, int height)
{
    QList<RailWindow *> candidates;
    for (const Placeholder &p : std::as_const(m_placeholders)) {
        if (p.window && p.window->loading()) {
            candidates.append(p.window);
        }
    }
    for (const QPointer<RailWindow> &w : std::as_const(m_loadingByToken)) {
        if (w && w->loading() && !candidates.contains(w)) {
            candidates.append(w);
        }
    }
    m_loadingNamed.removeIf([&candidates](quint64 key) {
        return std::none_of(candidates.cbegin(), candidates.cend(), [key](RailWindow *w) { return w->placeKey() == key; });
    });
    RailWindow *best = nullptr;
    int bestOff = 0;
    int count = 0;
    for (RailWindow *w : std::as_const(candidates)) {
        if (!w->isVisible() || w->appId() != appId) {
            continue;
        }
        ++count;
        int off = std::abs(w->width() - width) + std::abs(w->height() - height);
        if (m_loadingNamed.contains(w->placeKey())) {
            off += 100000;
        }
        if (!best || off < bestOff) {
            best = w;
            bestOff = off;
        }
    }
    // With two of the app's loading windows up, the size tells them apart;
    // with one, it is that one even if KWin gave it another size.
    if (!best || (count > 1 && bestOff % 100000 > 8)) {
        return 0;
    }
    m_loadingNamed.insert(best->placeKey());
    return best->placeKey();
}

void Rail::placed(quint64 key, const QPoint &at)
{
    RailWindow *w = m_placeKeys.value(key);
    if (!w) {
        m_placeKeys.remove(key);
        return;
    }
    // KWin reports every change, a resize by the app included; only a new
    // place here is news for Windows. Sending the same place again would
    // undo a move the app made itself in Windows (Quantower docking a
    // panel), as Windows' moves aren't followed here.
    if (w->hasLocalPosition() && w->localPosition() == at) {
        return;
    }
    w->setLocalPosition(at);
    syncPosition(w);
}

void Rail::syncPosition(RailWindow *w)
{
    // Minimised in Windows, its frame is Windows' small placeholder for it.
    if (!w->remoteId() || w->loading() || w->isPopup() || !w->hasLocalPosition() || !w->frame().isValid() || w->movingHere()
        || w->remoteMinimized()
        || w->remoteFullScreen() || (w->windowStates() & (Qt::WindowMaximized | Qt::WindowMinimized | Qt::WindowFullScreen))
        || m_closing.contains(w->remoteId())) {
        return;
    }
    bool ok = false;
    const QPoint remote = toRemote(w->localPosition(), w->screen(), &ok);
    if (!ok || (remote - w->frame().topLeft()).manhattanLength() <= 2) {
        return;
    }
    log(w->remoteId(), QStringLiteral("moved here: Windows moves it to %1,%2").arg(remote.x()).arg(remote.y()));
    m_client->moveWindow(w->remoteId(), QRect(remote, w->frame().size()));
}

QScreen *Rail::screenOf(int monitor) const
{
    if (monitor < 0 || monitor >= m_layout.size()) {
        return nullptr;
    }
    const QList<QScreen *> screens = QGuiApplication::screens();
    for (QScreen *s : screens) {
        if (s->name() == m_layout[monitor].name) {
            return s;
        }
    }
    return nullptr;
}

void Rail::updateFullScreen(RailWindow *w, const RailOrder &s)
{
    const int monitor = fullScreenMonitor(s);
    if ((monitor >= 0) == w->remoteFullScreen()) {
        return;
    }
    if (monitor < 0 && w->isPopup()) {
        return;
    }
    log(w->remoteId(), monitor >= 0 ? QStringLiteral("went full screen") : QStringLiteral("left full screen"));
    if (w->setRemoteFullScreen(monitor >= 0, screenOf(monitor))) {
        showAs(w, s.showState);
    }
}

bool Rail::overlapsAppWindow(const QRect &rect) const
{
    for (RailWindow *w : m_windows) {
        if (!w->isPopup() && w->isVisible() && w->frame().intersects(rect)) {
            return true;
        }
    }
    return false;
}

void Rail::log(quint32 id, const QString &what) const
{
    // One line for each decision about a window, always: what a test on real
    // hardware needs to tell why a window looks the way it does.
    const RailOrder s = m_pending.value(id).state;
    qInfo("wildos-rdp: window %08x [%s, style %08x ex %08x owner %08x %dx%d] %s", id, qPrintable(m_processes.value(id, QStringLiteral("?"))),
          s.style, s.exStyle, s.owner, s.size.width(), s.size.height(), qPrintable(what));
}

void Rail::notShown(quint32 id, const QString &why)
{
    const QString before = m_notShown.value(id);
    m_notShown.insert(id, why);
    // Windows hides many windows of its own as a matter of course, and its
    // creation line says so already; naming the program takes moments.
    const bool usual = why == QLatin1String("hidden by Windows") || why.startsWith(QLatin1String("waiting for Windows"));
    if (why != before && !usual) {
        log(id, QStringLiteral("not shown: ") + why);
    }
}

void Rail::retryWaitingPopups()
{
    const QSet<quint32> waiting = m_waitingPopups;
    for (quint32 id : waiting) {
        if (m_pending.contains(id) && !m_windows.contains(id)) {
            realize(id);
        } else {
            m_waitingPopups.remove(id);
        }
    }
}

QJsonObject Rail::showListed(const QString &launchId, quint32 id, const QJsonObject &guest)
{
    const QString tag = launchId.isEmpty() ? QStringLiteral("launch=-") : QStringLiteral("launch=") + launchId;
    QString here;
    QString why;
    QString did;
    if (RailWindow *w = m_windows.value(id)) {
        if (w->isVisible() || w->loading()) {
            here = QStringLiteral("on screen");
            did = QStringLiteral("nothing");
        } else if (m_closing.contains(id)) {
            here = QStringLiteral("closed here, still open in Windows");
            did = QStringLiteral("nothing: it was closed");
        } else {
            here = QStringLiteral("known, not on screen");
            showAs(w, m_pending.value(id).state.showState == stateHidden ? 0x05 : m_pending.value(id).state.showState);
            did = QStringLiteral("shown");
        }
    } else if (m_pending.contains(id)) {
        here = QStringLiteral("sent by Windows, not shown");
        why = m_notShown.value(id, QStringLiteral("no rule recorded"));
        RailOrder &s = m_pending[id].state;
        QStringList done;
        if (m_closing.contains(id) || why.startsWith(QLatin1String("closed on sight"))) {
            did = QStringLiteral("nothing: it was closed on purpose");
        } else {
            // Windows lists it as on screen now: what this side last heard
            // is out of date.
            if (m_cloaked.remove(id)) {
                done << QStringLiteral("taken as uncloaked");
            }
            if (s.showState == stateHidden || s.size.width() <= 0 || s.size.height() <= 0) {
                const int width = guest.value(QStringLiteral("width")).toInt();
                const int height = guest.value(QStringLiteral("height")).toInt();
                if (width > 1 && height > 1) {
                    s.showState = guest.value(QStringLiteral("minimized")).toBool() ? stateMinimized : 0x05;
                    if (s.size.width() <= 0 || s.size.height() <= 0) {
                        s.size = QSize(width, height);
                        s.offset = QPoint(guest.value(QStringLiteral("x")).toInt(), guest.value(QStringLiteral("y")).toInt());
                    }
                    done << QStringLiteral("taken as shown");
                }
            }
            m_forced.insert(id);
            if (!m_deciding.contains(id)) {
                m_notShown.remove(id);
                realize(id);
            }
            if (m_windows.contains(id)) {
                done << QStringLiteral("shown as the app's window");
            } else if (m_deciding.contains(id)) {
                // Which program it is decides which loading window it takes.
                done << QStringLiteral("shown once Windows names its program");
            } else {
                done << QStringLiteral("still not shown: ") + m_notShown.value(id, QStringLiteral("no rule recorded"));
                m_client->sysCommand(id, SC_RESTORE);
                done << QStringLiteral("asked Windows to restore it");
            }
            did = done.join(QStringLiteral(", "));
        }
    } else {
        here = m_deleted.contains(id) ? QStringLiteral("deleted by Windows") : QStringLiteral("never sent by Windows");
        // RemoteApp sends a window it has once it is activated or restored.
        m_client->activate(id, true);
        m_client->sysCommand(id, SC_RESTORE);
        did = QStringLiteral("asked Windows to activate and restore it");
    }
    const bool shown = m_windows.contains(id);
    qInfo("wildos-rdp: %s window %08x is on screen in Windows [%s, style %08llx ex %08llx owner %08llx %dx%d at %d,%d%s]; here: %s%s; did: %s",
          qPrintable(tag), id, qPrintable(guest.value(QStringLiteral("app")).toString()), guest.value(QStringLiteral("style")).toVariant().toULongLong(),
          guest.value(QStringLiteral("exstyle")).toVariant().toULongLong(), guest.value(QStringLiteral("owner")).toVariant().toULongLong(),
          guest.value(QStringLiteral("width")).toInt(), guest.value(QStringLiteral("height")).toInt(), guest.value(QStringLiteral("x")).toInt(),
          guest.value(QStringLiteral("y")).toInt(), guest.value(QStringLiteral("onscreen")).toBool(true) ? "" : ", off every monitor",
          qPrintable(here), why.isEmpty() ? "" : qPrintable(QStringLiteral(" (") + why + u')'), qPrintable(did));
    QJsonObject out{{QStringLiteral("here"), here}, {QStringLiteral("did"), did}, {QStringLiteral("shown"), shown}};
    if (!why.isEmpty()) {
        out.insert(QStringLiteral("why"), why);
    }
    return out;
}

void Rail::process(quint32 id, const QString &image, const QString &appUserModel, quint32 pid)
{
    const QString exe = exeOf(image);
    const bool known = m_processes.value(id) == exe && m_pids.value(id) == pid && !m_deciding.contains(id);
    m_processes.insert(id, exe);
    m_images.insert(id, image);
    m_pids.insert(id, pid);
    if (known) {
        // Asked again (the connection's heartbeat): nothing new.
        return;
    }
    if (auto it = m_closing.find(id); it != m_closing.end()) {
        it->pid = pid;
    }
    qInfo("wildos-rdp: window %08x belongs to %s (process %u%s%s)", id, qPrintable(image), pid, appUserModel.isEmpty() ? "" : ", ",
          qPrintable(appUserModel));
    if (m_deciding.remove(id)) {
        if (m_pending.contains(id) && !m_windows.contains(id)) {
            realize(id);
        }
        return;
    }
    // A window shown before its program was known joins that program's app,
    // unless the agent has already said which app it is.
    RailWindow *w = m_windows.value(id);
    if (!w || w->loading() || m_agentApps.contains(id)) {
        return;
    }
    const QString app = m_programApps.value(exe);
    if (!app.isEmpty() && w->appId() != app) {
        m_apps.insert(id, app);
        w->setAppId(app);
        const QIcon icon = m_programIcons.value(exe);
        if (!icon.isNull() && w->icon().isNull()) {
            w->QWindow::setIcon(icon);
        }
    } else if (app.isEmpty() && w->appId() == genericAppId && !exe.isEmpty()) {
        // Its program's own id, even if the generic one was recorded for it
        // while the program was unknown.
        const QString own = QStringLiteral("windows-") + exe.section(u'.', 0, 0);
        m_apps.insert(id, own);
        w->setAppId(own);
    }
    if (!w->isPopup() && w->isVisible()) {
        // Named too late to take the loading window: it gives way instead.
        stepAsideFor(id);
    }
}

void Rail::cloak(quint32 id, bool cloaked)
{
    log(id, cloaked ? QStringLiteral("cloaked") : QStringLiteral("uncloaked"));
    if (cloaked) {
        m_cloaked.insert(id);
        if (RailWindow *w = m_windows.value(id)) {
            if (w->loading()) {
                giveBack(w);
            } else {
                w->hide();
            }
        }
        return;
    }
    m_cloaked.remove(id);
    const RailOrder s = m_pending.value(id).state;
    const bool visible = s.showState != stateHidden && s.size.width() > 0 && s.size.height() > 0;
    if (!visible || m_closing.contains(id)) {
        return;
    }
    if (RailWindow *w = m_windows.value(id)) {
        if (!w->isVisible()) {
            showAs(w, s.showState);
        }
    } else if (m_pending.contains(id)) {
        realize(id);
    }
}

void Rail::giveBack(RailWindow *w)
{
    // The window a loading window took went away or was hidden before the
    // app showed in it: the loading window waits again, so it is never left
    // on the taskbar with nothing of the app in it.
    const quint32 token = w->property("token").toUInt();
    const quint32 id = w->remoteId();
    log(id, QStringLiteral("hidden before its first picture; loading window %1 waits again; %2").arg(token).arg(launchTag(token)));
    m_windows.remove(id);
    m_loadingByToken.remove(token);
    Placeholder p = m_adopted.take(token);
    p.window = w;
    m_placeholders.insert(token, p);
    w->unadopt();
    if (w->windowStates() & Qt::WindowMinimized) {
        w->showNormal();
    }
    if (auto l = m_launches.find(token); l != m_launches.end()) {
        l->progress.reopen(m_clock.elapsed());
        l->hiddenChecked = false;
        refreshLaunch(token);
        // An app that hid its first window (Firefox replaces a first,
        // undrawn one) usually shows the next at once; if it has not by
        // then, one Windows keeps hidden is looked for.
        QTimer::singleShot(hiddenCheckMs, this, [this, token] {
            if (m_placeholders.contains(token)) {
                checkHidden(token, false);
            }
        });
    }
}

void Rail::noticeActivation(quint32 active)
{
    // An app that is already open often only brings its window forward
    // when it is opened again (a second Explorer, a document app showing
    // its one window): no new window comes, and the loading window would
    // wait for ever. When Windows makes an existing window of the program
    // active and nothing new has come a moment later, the loading window
    // closes and that window comes forward.
    const QString exe = m_processes.value(active);
    RailWindow *existing = m_windows.value(active);
    if (exe.isEmpty() || !existing || existing->loading()) {
        return;
    }
    for (auto it = m_placeholders.cbegin(); it != m_placeholders.cend(); ++it) {
        if (it->program != exe) {
            continue;
        }
        const quint32 token = it.key();
        QTimer::singleShot(1500, this, [this, token, active] {
            if (!m_placeholders.contains(token) || m_active != active) {
                return;
            }
            if (const auto c = m_closing.constFind(active); c != m_closing.cend() && c->hidden) {
                // Closed here, but Windows never closed it and has brought
                // it forward for the app opened again: it comes back rather
                // than count as opened while nothing is on screen.
                log(active, QStringLiteral("closed here but still open in Windows, and brought forward; shown again"));
                reopen(active);
            }
            log(active, QStringLiteral("already open and brought forward; loading window %1 closes").arg(token));
            cancel(token, QStringLiteral("window"), active);
            if (RailWindow *w = m_windows.value(active)) {
                w->requestActivate();
            }
        });
    }
}

void Rail::windowDrawn(RailWindow *w)
{
    if (w->loading()) {
        return;
    }
    // The window of a launch is on screen with its first picture: the
    // launch is done.
    if (const quint32 launch = w->property("launch").toUInt(); launch && m_launches.contains(launch) && !m_placeholders.contains(launch)) {
        reportResult(launch, QStringLiteral("visible"), QString(), w->remoteId());
    }
    // An app window of a program is on screen while a loading window for the
    // same program still waits: the app went another way (a second process,
    // a window handed over), so the loading window goes rather than stay on
    // the taskbar with nothing in it, and the app window takes its app id.
    const QString exe = m_processes.value(w->remoteId());
    if (exe.isEmpty()) {
        return;
    }
    const RailOrder s = m_pending.value(w->remoteId()).state;
    if (w->isPopup() || ownedByShownWindow(s) || s.size.width() < 160 || s.size.height() < 100) {
        return;
    }
    const QList<quint32> tokens = m_placeholders.keys();
    for (quint32 token : tokens) {
        const Placeholder p = m_placeholders.value(token);
        if (p.program != exe || !takesEarly(p, w->remoteId())) {
            continue;
        }
        log(w->remoteId(), QStringLiteral("its app is on screen; loading window %1 closes").arg(token));
        if (!m_agentApps.contains(w->remoteId())) {
            m_apps.insert(w->remoteId(), p.appId);
            w->setAppId(p.appId);
            if (!p.icon.isNull() && w->icon().isNull()) {
                w->QWindow::setIcon(p.icon);
            }
        }
        cancel(token, QStringLiteral("window"), w->remoteId());
    }
}

void Rail::handedOver(RailWindow *w)
{
    const quint32 token = w->property("token").toUInt();
    log(w->remoteId(), QStringLiteral("handed over from loading window %1; %2").arg(token).arg(launchTag(token)));
    m_adopted.remove(token);
    m_loadingByToken.remove(token);
    m_loadingNamed.remove(w->placeKey());
    Q_EMIT loadingDone(w->placeKey());
    // On screen with a picture, it is open now; one not drawn yet is open
    // when it has drawn (windowDrawn).
    if (w->hasPicture() && m_launches.contains(token)) {
        reportResult(token, QStringLiteral("visible"), QString(), w->remoteId());
    }
}

void Rail::setWindowApp(quint32 id, const QString &appId)
{
    if (appId.isEmpty()) {
        return;
    }
    m_apps.insert(id, appId);
    m_agentApps.insert(id);
    RailWindow *w = m_windows.value(id);
    if (!w) {
        return;
    }
    if (!w->isVisible()) {
        w->setProperty("appIdPending", false);
        const QString saved = w->appId();
        if (saved != appId) {
            // Not on screen yet: the id is simply taken before showing.
            w->setAppId(appId);
        }
        const RailOrder &state = m_pending.value(id).state;
        if (state.showState != stateHidden) {
            showAs(w, state.showState);
        }
        return;
    }
    w->setAppId(appId);
}

void Rail::deleted(quint32 id)
{
    if (RailWindow *w = m_windows.value(id); w && w->loading()) {
        if (m_closing.contains(id)) {
            // Closed by the person while it was still handing over: that
            // launch is over, its loading window does not wait again.
            const quint32 token = w->property("token").toUInt();
            m_loadingByToken.remove(token);
            m_adopted.remove(token);
            reportResult(token, QStringLiteral("failed"), QStringLiteral("cancelled"), id);
        } else {
            giveBack(w);
        }
    }
    if (const auto c = m_closing.constFind(id); c != m_closing.cend()) {
        log(id, QStringLiteral("deleted %1 ms after its close").arg(c->since.elapsed()));
    } else {
        log(id, QStringLiteral("deleted"));
    }
    m_closing.remove(id);
    m_pids.remove(id);
    m_hiddenByLoss.remove(id);
    for (auto it = m_closing.begin(); it != m_closing.end(); ++it) {
        if (it->dialogs.remove(id)) {
            // The dialog was answered. If its window is still there a moment
            // later, the answer was not to close (Cancel): it comes back.
            const quint32 parent = it.key();
            QTimer::singleShot(1500, this, [this, parent] {
                if (m_closing.contains(parent) && m_windows.contains(parent) && m_closing.value(parent).dialogs.isEmpty()) {
                    reopen(parent);
                }
            });
        }
    }
    m_pending.remove(id);
    m_surfaces.remove(id);
    m_apps.remove(id);
    m_agentApps.remove(id);
    m_processes.remove(id);
    m_images.remove(id);
    m_askedProcess.remove(id);
    m_cloaked.remove(id);
    m_deciding.remove(id);
    m_preexisting.remove(id);
    m_createdAt.remove(id);
    m_notShown.remove(id);
    m_forced.remove(id);
    m_waitingPopups.remove(id);
    if (m_deleted.size() > 2000) {
        m_deleted.clear();
    }
    m_deleted.insert(id);
    RailWindow *w = m_windows.take(id);
    if (!w) {
        return;
    }
    if (!w->isPopup() && w->isVisible() && !m_trayWindows.contains(id)) {
        rememberSize(w->appId(), w->size());
    }
    // Popups of this window go with it.
    for (RailWindow *other : std::as_const(m_windows)) {
        if (other->transientParent() == w) {
            other->hide();
            other->setTransientParent(nullptr);
        }
    }
    m_trayWindows.remove(id);
    if (m_active == id) {
        m_active = 0;
    }
    w->hide();
    w->deleteLater();
    Q_EMIT windowGone(id);
}

void Rail::icon(quint32 id, const QImage &image, bool big)
{
    if (RailWindow *w = m_windows.value(id)) {
        w->setIcon(image, big);
        return;
    }
    if (m_pending.contains(id)) {
        Pending &p = m_pending[id];
        if (big || p.icon.isNull()) {
            p.icon = image;
            p.iconBig = big;
        }
    }
}

void Rail::desktop(quint32 active, bool hasActive, const QList<quint32> &z, bool hasZ)
{
    if (hasZ) {
        m_zOrder = z;
    }
    if (!hasActive) {
        return;
    }
    m_active = active;
    noticeActivation(active);
    RailWindow *w = m_windows.value(active);
    if (w && !w->isPopup() && w->isVisible() && QGuiApplication::focusWindow() != w) {
        w->requestActivate();
    }
}

void Rail::surface(quint64 id, quint16 surfaceId, const QRegion &damage, const QSize &size)
{
    if (const auto seen = m_surfaces.constFind(quint32(id)); seen == m_surfaces.cend() || seen->first != surfaceId) {
        log(quint32(id), QStringLiteral("drawn from surface %1, %2x%3%4")
                             .arg(surfaceId)
                             .arg(size.width())
                             .arg(size.height())
                             .arg(seen == m_surfaces.cend() ? QString() : QStringLiteral(" (was surface %1)").arg(seen->first)));
    }
    m_surfaces.insert(quint32(id), {surfaceId, size});
    if (auto it = m_closing.find(quint32(id)); it != m_closing.end()) {
        const qint64 at = it->since.elapsed();
        if (it->firstDamage < 0) {
            it->firstDamage = at;
            if (qEnvironmentVariableIsSet("WILDOS_RDP_CLOSE_TIMING")) {
                log(quint32(id), QStringLiteral("drew again %1 ms after its close").arg(at));
            }
        }
        if (it->hidden && !it->unwanted && !it->quiet) {
            // A question that came after the grace period: it comes back.
            log(quint32(id), QStringLiteral("drew again %1 ms after its close, while hidden; asking, so it comes back").arg(at));
            reopen(quint32(id));
        }
    }
    RailWindow *w = m_windows.value(quint32(id));
    if (!w) {
        // Windows draws windows it has not shown yet (and ones it never
        // will); the whole surface is read when the window appears.
        m_surfaces.insert(quint32(id), {surfaceId, size});
        return;
    }
    w->surfaceDamaged(surfaceId, damage, size);
}

void Rail::primary(const QRegion &damage)
{
    for (RailWindow *w : std::as_const(m_windows)) {
        w->primaryDamaged(damage);
    }
}

void Rail::moveSize(quint32 id, bool start, quint16 type, int, int)
{
    RailWindow *w = m_windows.value(id);
    if (!w || w->isPopup()) {
        return;
    }
    if (start) {
        w->beginLocalMoveSize(type);
    } else {
        w->endLocalMoveSize();
    }
}

void Rail::minMax(quint32 id, const QSize &minTrack, const QSize &maxTrack)
{
    if (RailWindow *w = m_windows.value(id)) {
        w->setMinMax(minTrack, maxTrack);
    }
}

void Rail::windowActivated(RailWindow *window, bool active)
{
    const quint32 id = window->remoteId();
    if (m_trayWindows.contains(id)) {
        // The app that owns the icon has the keyboard in Windows already;
        // making its menu the active window there would close the menu. Once
        // something else is used here it closes, as it does on Windows.
        if (!active) {
            m_client->activate(m_trayOwner, false);
            QTimer::singleShot(trayMenuCloseMs, this, [this, id] {
                RailWindow *w = m_windows.value(id);
                if (w && w->isVisible() && !qobject_cast<RailWindow *>(QGuiApplication::focusWindow())) {
                    m_client->sendKey(true, false, RDP_SCANCODE_ESCAPE);
                    m_client->sendKey(false, false, RDP_SCANCODE_ESCAPE);
                }
            });
        }
        return;
    }
    if (active) {
        if (window->remoteMinimized()) {
            m_client->sysCommand(id, SC_RESTORE);
        }
        if (m_active != id) {
            m_active = id;
            m_client->activate(id, true);
        }
        return;
    }
    // Deactivated: if the keyboard went to another app on the desktop, not
    // to another Windows window, Windows is told, which closes its menus.
    QTimer::singleShot(0, this, [this, id] {
        QWindow *focus = QGuiApplication::focusWindow();
        if (qobject_cast<RailWindow *>(focus)) {
            return;
        }
        if (m_active == id) {
            m_client->activate(id, false);
            m_active = 0;
        }
    });
}

QJsonObject Rail::placements()
{
    QSettings s(settingsPath(), QSettings::IniFormat);
    // Until 0.1.36 every place a window was given was kept, a maximised or
    // tiled one too (Firefox kept at the top left of the screen): those are
    // forgotten once, and from then on only places the person chose count.
    if (s.value(QStringLiteral("placesVersion")).toInt() < 2) {
        for (const QString &app : s.childGroups()) {
            s.remove(app + QStringLiteral("/place"));
        }
        s.setValue(QStringLiteral("placesVersion"), 2);
    }
    QJsonObject out;
    for (const QString &app : s.childGroups()) {
        const QPoint at = s.value(app + QStringLiteral("/place")).toPoint();
        if (s.contains(app + QStringLiteral("/place"))) {
            out.insert(app, QJsonObject{{QStringLiteral("x"), at.x()}, {QStringLiteral("y"), at.y()}});
        }
    }
    return out;
}

void Rail::savePlacement(const QString &appId, const QPoint &at)
{
    if (!appId.startsWith(QLatin1String("wildos-winmode-")) && !appId.startsWith(QLatin1String("windows-"))) {
        return;
    }
    QSettings s(settingsPath(), QSettings::IniFormat);
    s.setValue(appId + QStringLiteral("/place"), at);
}

void Rail::closeRequested(RailWindow *w)
{
    // Windows is told at once and the window stays exactly as it is for the
    // grace period: most windows are gone well within it; a window asking
    // about unsaved work is never hidden and shown again.
    const quint32 id = w->remoteId();
    if (!id || m_closing.contains(id)) {
        return;
    }
    Closing c;
    c.since.start();
    c.title = w->title();
    c.pid = m_pids.value(id);
    m_closing.insert(id, c);
    log(id, QStringLiteral("closed here; Windows asked to close it"));
    m_client->sysCommand(id, SC_CLOSE);
    if (neverAsk.contains(m_processes.value(id))) {
        m_closing[id].quiet = true;
        log(id, QStringLiteral("its program never asks; hidden at once"));
        hideClosing(id);
        QTimer::singleShot(closeQuietMs, this, [this, id] { closeUnanswered(id, false); });
        QTimer::singleShot(closeEndMs, this, [this, id] { closeUnanswered(id, true); });
        return;
    }
    QTimer::singleShot(closeGraceMs, this, [this, id] { closeGrace(id, false); });
    QTimer::singleShot(closeAskingMs, this, [this, id] { closeGrace(id, true); });
}

void Rail::closeGrace(quint32 id, bool last)
{
    auto it = m_closing.find(id);
    if (it == m_closing.end() || it->hidden || !m_windows.contains(id)) {
        return;
    }
    const bool asked = !it->dialogs.isEmpty() || it->firstDamage >= 0 || it->disabled;
    if (asked && last) {
        // Still there and it drew in itself or opened a dialog: it is
        // asking. It stays, an ordinary open window again.
        log(id, QStringLiteral("asking before it closes (drew again at %1 ms); stays on screen").arg(it->firstDamage));
        m_closing.erase(it);
        return;
    }
    if (asked) {
        return;
    }
    // No word from Windows at all: the window leaves the screen and the
    // taskbar now, and the rest is handled in the background.
    log(id, QStringLiteral("no answer to its close in %1 ms; hidden").arg(closeGraceMs));
    hideClosing(id);
    QTimer::singleShot(closeQuietMs, this, [this, id] { closeUnanswered(id, false); });
    QTimer::singleShot(closeEndMs, this, [this, id] { closeUnanswered(id, true); });
}

void Rail::hideClosing(quint32 id)
{
    auto it = m_closing.find(id);
    RailWindow *w = m_windows.value(id);
    if (it == m_closing.end() || !w) {
        return;
    }
    it->hidden = true;
    for (RailWindow *other : std::as_const(m_windows)) {
        if (other->transientParent() == w) {
            other->hide();
        }
    }
    w->hide();
}

void Rail::closeUnanswered(quint32 id, bool end)
{
    auto it = m_closing.find(id);
    if (it == m_closing.end() || !m_windows.contains(id)) {
        return;
    }
    // A dialog it showed (Save changes?) is the person's to answer.
    for (quint32 dialog : std::as_const(it->dialogs)) {
        if (m_windows.contains(dialog)) {
            return;
        }
    }
    if (end) {
        // Windows has had its time: whatever happens next, the app opened
        // again brings this window back (reopenUnclosed).
        it->stalled = true;
    }
    // Windows apps mark a document with changes that are not saved with an
    // asterisk in the title (Notepad, Paint, most editors).
    const bool unsaved = it->title.contains(u'*');
    if (!end) {
        if (unsaved && !it->notified) {
            it->notified = true;
            notifyUnsaved(id);
        }
        return;
    }
    if (unsaved) {
        // Kept running in the background rather than lose the work.
        return;
    }
    // Nothing unsaved and no answer: the app is stuck. It is ended quietly
    // in Windows, unless its process has other windows still open here.
    for (auto w = m_windows.cbegin(); w != m_windows.cend(); ++w) {
        if (w.key() != id && it->pid && m_pids.value(w.key()) == it->pid && !m_closing.contains(w.key()) && w.value()->isVisible()) {
            log(id, QStringLiteral("did not close; its program has other windows open, so it stays in the background"));
            return;
        }
    }
    log(id, QStringLiteral("did not close in %1 s; asking for its program to be ended").arg(closeEndMs / 1000));
    Q_EMIT closeStalled(id, it->pid, m_processes.value(id));
}

void Rail::notifyUnsaved(quint32 id)
{
    const Closing c = m_closing.value(id);
    RailWindow *w = m_windows.value(id);
    QString app = c.title;
    app.remove(u'*');
    app = app.section(QStringLiteral(" - "), -1).trimmed();
    QDBusMessage call = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("/org/freedesktop/Notifications"),
                                                       QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("Notify"));
    QVariantMap hints;
    if (w) {
        hints.insert(QStringLiteral("desktop-entry"), w->appId());
    }
    call << QCoreApplication::translate("Rail", "Windows mode") << quint32(0) << QString()
         << QCoreApplication::translate("Rail", "%1 hasn't closed").arg(app.isEmpty() ? QCoreApplication::translate("Rail", "The app") : app)
         << QCoreApplication::translate("Rail", "It has changes that aren't saved, so it's still open in the background.")
         << QStringList{QStringLiteral("show"), QCoreApplication::translate("Rail", "Show it")} << hints << qint32(-1);
    QDBusPendingCallWatcher *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, id] {
        QDBusPendingReply<quint32> reply = *watcher;
        if (reply.isValid()) {
            m_notifications.insert(reply.value(), id);
        }
        watcher->deleteLater();
    });
}

void Rail::notificationAction(quint32 notification, const QString &action)
{
    const quint32 id = m_notifications.take(notification);
    if (!id || action != QLatin1String("show")) {
        return;
    }
    reopen(id);
}

void Rail::reopen(quint32 id)
{
    // The close did not happen (the person cancelled it, or asked to see
    // the window again): it comes back as it was.
    m_closing.remove(id);
    RailWindow *w = m_windows.value(id);
    const RailOrder s = m_pending.value(id).state;
    if (w && s.showState != stateHidden && !m_cloaked.contains(id)) {
        log(id, QStringLiteral("still open after its close; shown again"));
        showAs(w, s.showState);
        w->requestActivate();
    }
}

void Rail::connectionLost()
{
    // Reconnecting: windows that would only sit frozen go from the screen
    // if it takes more than a moment, and come back when it is back. Ones
    // already showing that Windows stopped answering stay, saying so.
    m_lostAt.start();
    m_railStarted = false;
    for (quint32 token : m_launches.keys()) {
        refreshLaunch(token);
    }
    QTimer::singleShot(lostHideMs, this, [this] {
        if (!m_lostAt.isValid() || m_frozen) {
            return;
        }
        for (auto it = m_windows.cbegin(); it != m_windows.cend(); ++it) {
            if (it.value()->isVisible()) {
                m_hiddenByLoss.insert(it.key());
                it.value()->hide();
            }
        }
    });
}

void Rail::connectionBack()
{
    m_lostAt.invalidate();
    for (quint32 token : m_launches.keys()) {
        refreshLaunch(token);
    }
    if (m_frozen) {
        qInfo("wildos-rdp: the connection is back after %lld ms frozen", m_clock.elapsed() - m_frozenAt);
        setFrozen(false);
    }
    // A new connection is a new socket, with the system's default timeout.
    if (m_windowsState == QLatin1String("running")) {
        m_client->setTcpTimeout(frozenTcpMs);
    }
    // A reconnection starts from the layout the first connection had;
    // the one for the screens now follows once Windows can take it.
    const QList<Monitor> first = m_client->connectLayout();
    if (!first.isEmpty()) {
        m_layout = first;
        m_client->layoutReset();
    }
    const QSet<quint32> hidden = std::exchange(m_hiddenByLoss, {});
    for (quint32 id : hidden) {
        if (RailWindow *w = m_windows.value(id); w && !m_closing.contains(id)) {
            showAs(w, m_pending.value(id).state.showState);
        }
    }
}

void Rail::reportResult(quint32 token, const QString &result, const QString &reason, quint32 window)
{
    auto l = m_launches.find(token);
    if (l == m_launches.end()) {
        return;
    }
    const double seconds = l->progress.sinceClick(m_clock.elapsed());
    if (result == QLatin1String("visible")) {
        qInfo("wildos-rdp: launch=%s visible: window %08x on screen and taking input, %.2f s after the click", qPrintable(l->id), window, seconds);
    } else {
        qInfo("wildos-rdp: launch=%s failed (%s) %.2f s after the click%s", qPrintable(l->id), qPrintable(reason), seconds,
              window ? qPrintable(QStringLiteral(", window %1").arg(window, 8, 16, QLatin1Char('0'))) : "");
    }
    Q_EMIT launchResult(l->id, result, reason, window, seconds);
    // A launch that missed its deadline keeps watching for its app; every
    // other result is the end of it.
    const bool watching = result == QLatin1String("failed")
                          && (reason == QLatin1String("hidden") || reason == QLatin1String("no_window") || reason == QLatin1String("closed"))
                          && m_placeholders.contains(token);
    if (watching) {
        l->overdue = true;
        return;
    }
    taskbar(l->appId, -1, false);
    m_launchTokens.remove(l->id);
    m_launches.erase(l);
}

void Rail::tick()
{
    const qint64 now = m_clock.elapsed();
    const QList<quint32> tokens = m_launches.keys();
    for (quint32 token : tokens) {
        auto l = m_launches.find(token);
        if (l == m_launches.end()) {
            continue;
        }
        if (now - l->begunAt > loadingTimeoutMs && m_placeholders.contains(token)) {
            cancel(token, QStringLiteral("timeout"));
            continue;
        }
        if (l->handedAt >= 0 && now - l->handedAt >= handedWaitMs && m_placeholders.contains(token)) {
            // The copy already running showed nothing new: it carries on in
            // the background, as it would on Windows.
            if (!toOpenWindow(token)) {
                cancel(token, QStringLiteral("handed"));
            }
            continue;
        }
        // Not while the person is asked about a stuck copy, or it is being
        // ended: the loading window says what is going on.
        if (!l->overdue && !l->ended && l->stuck.isEmpty() && l->handedAt < 0 && now >= l->progress.deadline() && m_placeholders.contains(token)) {
            overdue(token);
            continue;
        }
        refreshLaunch(token);
    }
    watchConnection();
    if (idle()) {
        if (m_idleSince < 0) {
            m_idleSince = now;
        }
    } else {
        m_idleSince = -1;
    }
}

void Rail::refreshLaunch(quint32 token)
{
    auto l = m_launches.find(token);
    if (l == m_launches.end()) {
        return;
    }
    const qint64 now = m_clock.elapsed();
    const LaunchProgress::Stage stage = l->progress.stage();
    const int left = l->progress.remaining(now);
    const bool ending = l->stuck == QLatin1String("ending");
    const bool handed = l->handedAt >= 0;
    const QString words = ending                                  ? tr("Ending %1 in Windows").arg(l->title)
                          : l->reconnecting || m_lostAt.isValid() ? tr("Reconnecting to Windows")
                          : handed                                ? tr("%1 is already running in Windows").arg(l->title)
                                                                  : stageWords(stage, l->title);
    const QString extra = left >= 2 && !ending ? tr("about %1 s left").arg(left) : QString();
    const int percent = l->agentPercent >= 0 ? l->agentPercent : l->progress.percent(now);
    RailWindow *w = loadingWindow(token);
    // The question about a stuck copy stays as it is until it is answered.
    if (w && w->loading() && l->stuck != QLatin1String("asking")) {
        if (words != l->words || extra != l->extra) {
            l->words = words;
            l->extra = extra;
            w->setLoadingStatus(words, extra);
        }
        if (!l->overdue && !l->ended) {
            const bool slow = !ending && l->progress.slow(now);
            if (slow && !l->slowChecked && stage >= LaunchProgress::Opening) {
                // Opening is slow: the app may already have a window that
                // Windows keeps hidden.
                l->slowChecked = true;
                checkHidden(token, false);
            }
            if (slow) {
                const QString reason = stage == LaunchProgress::Unknown && !l->agentReason.isEmpty()
                                           ? l->agentReason
                                           : slowWords(stage, l->title, l->progress.expected(stage));
                // Past its usual time the estimate says nothing: only a
                // measure the agent has (a download) gets a bar.
                if (reason != l->reason || l->agentPercent != l->percent) {
                    l->reason = reason;
                    l->percent = l->agentPercent;
                    w->setLoadingReason(reason, l->agentPercent, l->agentProgress);
                }
            }
            if (slow != l->slow) {
                l->slow = slow;
                if (slow) {
                    qInfo("wildos-rdp: launch=%s %s is taking longer than usual (%.1f s in it)", qPrintable(l->id),
                          qPrintable(stage == LaunchProgress::Unknown ? QStringLiteral("opening") : LaunchProgress::idOf(stage)), l->progress.inStage(now));
                }
                w->setLoadingSlow(slow);
            }
        }
    }
    taskbar(l->appId, l->overdue || l->ended ? -1 : percent, l->overdue || l->ended);
}

void Rail::overdue(quint32 token)
{
    auto l = m_launches.find(token);
    if (l == m_launches.end()) {
        return;
    }
    const quint32 hidden = checkHidden(token, false);
    // Any window of the app, shown or not: Windows has the app running.
    bool running = hidden != 0;
    for (auto p = m_pending.cbegin(); p != m_pending.cend() && !running; ++p) {
        running = !l->program.isEmpty() && m_processes.value(p.key()) == l->program;
    }
    const LaunchProgress::Stage stage = l->progress.stage();
    QString heading;
    QString why;
    if (running) {
        heading = tr("%1 hasn't shown its window").arg(l->title);
        why = tr("%1 is running in Windows, but its window hasn't appeared.").arg(l->title);
    } else {
        heading = tr("%1 hasn't opened").arg(l->title);
        switch (stage) {
        case LaunchProgress::Starting: why = tr("Windows is taking much longer than usual to start."); break;
        case LaunchProgress::Preparing: why = tr("Windows has started, but it is taking much longer than usual to get ready."); break;
        case LaunchProgress::SigningIn: why = tr("Signing in to Windows is taking much longer than usual."); break;
        case LaunchProgress::Opening: why = tr("Windows is running, but %1 hasn't started yet.").arg(l->title); break;
        case LaunchProgress::Almost: why = tr("%1 started, but its window hasn't appeared.").arg(l->title); break;
        case LaunchProgress::Unknown: why = tr("%1 is taking much longer than usual to open.").arg(l->title); break;
        }
    }
    why += u' ' + tr("If it starts, it will still open here. You can also try again.");
    qInfo("wildos-rdp: launch=%s overdue at %.1f s since the click, stage %s: %s", qPrintable(l->id), l->progress.sinceClick(m_clock.elapsed()),
          qPrintable(stage == LaunchProgress::Unknown ? QStringLiteral("unknown") : LaunchProgress::idOf(stage)),
          running ? "the app is running in Windows with nothing shown" : "nothing from the app");
    if (RailWindow *w = loadingWindow(token); w && w->loading()) {
        w->setLoadingEnded(heading, why);
    }
    l->overdue = true;
    refreshLaunch(token);
    reportResult(token, QStringLiteral("failed"), running ? QStringLiteral("hidden") : QStringLiteral("no_window"), hidden);
}

quint32 Rail::checkHidden(quint32 token, bool retry)
{
    auto l = m_launches.find(token);
    if (l == m_launches.end() || !m_placeholders.contains(token)) {
        return 0;
    }
    // A real app window: top level, app sized, with a title bar, made since
    // the launch began, of the launch's program (or, with no program known,
    // named like the app), that Windows has but keeps off the screen.
    quint32 best = 0;
    qint64 bestArea = 0;
    bool asked = false;
    for (auto it = m_pending.cbegin(); it != m_pending.cend(); ++it) {
        const quint32 id = it.key();
        const RailOrder &s = it->state;
        // Windows a new connection is sent first were open before this
        // launch (another copy of the program kept hidden, say).
        if (m_windows.contains(id) || m_closing.contains(id) || m_preexisting.contains(id) || m_createdAt.value(id, -1) < l->begunAt - 1000) {
            continue;
        }
        const bool hidden = s.showState == stateHidden || m_cloaked.contains(id);
        if (!hidden || isPopup(s.style, s.exStyle) || (s.style & WS_CAPTION) != WS_CAPTION || ownedByShownWindow(s)
            || s.size.width() < 160 || s.size.height() < 100) {
            continue;
        }
        if (!m_processes.contains(id)) {
            if (!m_askedProcess.contains(id)) {
                m_askedProcess.insert(id);
                m_client->requestProcess(id);
                asked = true;
            }
            continue;
        }
        const bool ours = l->program.isEmpty() ? (!l->title.isEmpty() && s.title.contains(l->title, Qt::CaseInsensitive))
                                               : m_processes.value(id) == l->program;
        if (!ours) {
            continue;
        }
        // Drawn by Windows already is the surest sign of a real window.
        const qint64 area = qint64(s.size.width()) * s.size.height() * (m_surfaces.contains(id) ? 4 : 1);
        if (area > bestArea) {
            best = id;
            bestArea = area;
        }
    }
    if (!best && asked && !retry) {
        // Windows names a window's program within a few milliseconds.
        QTimer::singleShot(1200, this, [this, token] { checkHidden(token, true); });
        return 0;
    }
    if (best && l->hidden != best) {
        l->hidden = best;
        log(best, QStringLiteral("is %1's window and Windows keeps it hidden; asked Windows to show it; %2")
                      .arg(l->title, launchTag(token)));
        m_client->sysCommand(best, SC_RESTORE);
    }
    return best;
}

void Rail::taskbar(const QString &appId, int percent, bool urgent)
{
    if (appId.isEmpty() || appId == genericAppId) {
        return;
    }
    const QPair<int, bool> now(percent, urgent);
    const auto before = m_taskbar.constFind(appId);
    if ((before == m_taskbar.cend() && percent < 0 && !urgent) || (before != m_taskbar.cend() && *before == now)) {
        return;
    }
    if (percent < 0 && !urgent) {
        m_taskbar.remove(appId);
    } else {
        m_taskbar.insert(appId, now);
    }
    // The Unity launcher API, which the taskbar's buttons follow: progress
    // across the app's button while it opens, and attention when it needs
    // the person.
    QDBusMessage update = QDBusMessage::createSignal(QStringLiteral("/org/wildos/RemoteApp/LauncherEntry"), QStringLiteral("com.canonical.Unity.LauncherEntry"),
                                                     QStringLiteral("Update"));
    QVariantMap properties{{QStringLiteral("progress"), std::clamp(percent, 0, 100) / 100.0},
                           {QStringLiteral("progress-visible"), percent >= 0},
                           {QStringLiteral("urgent"), urgent}};
    update << QStringLiteral("application://%1.desktop").arg(appId) << properties;
    QDBusConnection::sessionBus().send(update);
}

bool Rail::idle() const
{
    if (!m_placeholders.isEmpty() || !m_launches.isEmpty()) {
        return false;
    }
    for (auto it = m_windows.cbegin(); it != m_windows.cend(); ++it) {
        if (!it.value()->isPopup() && (it.value()->isVisible() || m_hiddenByLoss.contains(it.key()))) {
            return false;
        }
    }
    return true;
}

qint64 Rail::idleMs() const
{
    return m_idleSince < 0 ? -1 : m_clock.elapsed() - m_idleSince;
}

QJsonArray Rail::launchesJson() const
{
    QJsonArray out;
    const qint64 now = m_clock.elapsed();
    for (auto l = m_launches.cbegin(); l != m_launches.cend(); ++l) {
        out.append(QJsonObject{{QStringLiteral("id"), l->id},
                               {QStringLiteral("token"), qint64(l.key())},
                               {QStringLiteral("stage"), LaunchProgress::idOf(l->progress.stage())},
                               {QStringLiteral("seconds"), l->progress.sinceClick(now)},
                               {QStringLiteral("overdue"), l->overdue},
                               {QStringLiteral("stuck"), l->stuck},
                               {QStringLiteral("reconnecting"), l->reconnecting || m_lostAt.isValid()},
                               {QStringLiteral("waiting"), m_placeholders.contains(l.key())}});
    }
    return out;
}

void Rail::setWindowsState(const QString &state)
{
    if (state == m_windowsState) {
        return;
    }
    qInfo("wildos-rdp: Windows is %s", qPrintable(state));
    m_windowsState = state;
    // Queued: the timeouts below are set for the new state first.
    QMetaObject::invokeMethod(this, &Rail::windowsStateChanged, Qt::QueuedConnection);
    m_probeAt = -1;
    m_probes = 0;
    if (state == QLatin1String("paused")) {
        // Paused, Windows answers nothing until it resumes; that is not a
        // dropped connection.
        m_client->setTcpTimeout(pausedTcpMs);
        if (m_frozen) {
            setFrozen(false);
        }
    } else if (state == QLatin1String("running")) {
        m_client->setTcpTimeout(frozenTcpMs);
    }
}

void Rail::watchConnection()
{
    bool shown = false;
    quint32 probe = 0;
    for (auto it = m_windows.cbegin(); it != m_windows.cend() && !probe; ++it) {
        if (!it.value()->isPopup() && it.value()->isVisible() && !it.value()->loading() && !m_closing.contains(it.key())) {
            shown = true;
            probe = it.key();
        }
    }
    const qint64 silent = m_client->msSinceHeard();
    if (m_windowsState != QLatin1String("running") || !m_client->running() || m_lostAt.isValid() || !shown || silent < 0 || silent < quietMs) {
        m_probeAt = -1;
        m_probes = 0;
        return;
    }
    const qint64 now = m_clock.elapsed();
    if (m_frozen) {
        // Dropping the connection did not bring it back: try again now and
        // then, while the windows say what is going on.
        if (now - m_frozenAt > 30000) {
            m_frozenAt = now;
            m_client->dropConnection();
        }
        return;
    }
    if (m_probeAt >= 0 && now - m_probeAt < probeMs) {
        return;
    }
    if (m_probes < 2) {
        // An idle app sends nothing; a question about one of its windows
        // gets an answer from Windows itself within milliseconds.
        ++m_probes;
        m_probeAt = now;
        m_client->requestProcess(probe);
        return;
    }
    qWarning("wildos-rdp: Windows has sent nothing for %lld ms and answered nothing while running; reconnecting", silent);
    setFrozen(true);
    m_frozenAt = now;
    if (!m_client->dropConnection()) {
        qWarning("wildos-rdp: the connection could not be dropped to make it again");
    }
}

void Rail::setFrozen(bool frozen)
{
    m_frozen = frozen;
    m_probeAt = -1;
    m_probes = 0;
    for (RailWindow *w : std::as_const(m_windows)) {
        if (!w->isPopup() && !w->loading()) {
            w->setUnresponsive(frozen);
        }
    }
}

void Rail::placementFrom(const QString &appId, const QPoint &at)
{
    // A loading window is centred where the person is, and a maximised or
    // full screen window has no place of its own: neither is the app's
    // place to come back to.
    for (RailWindow *w : std::as_const(m_windows)) {
        if (w->appId() == appId && !w->isPopup() && w->isVisible()
            && (w->loading() || w->remoteFullScreen() || (w->windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen)))) {
            return;
        }
    }
    for (const Placeholder &p : std::as_const(m_placeholders)) {
        if (p.appId == appId && p.window && p.window->isVisible()) {
            return;
        }
    }
    savePlacement(appId, at);
}
