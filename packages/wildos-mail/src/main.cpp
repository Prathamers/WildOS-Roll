#include <QColor>
#include <QQmlComponent>
#include <QElapsedTimer>
#include <QCommandLineParser>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QSettings>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <QProcessEnvironment>

#include <memory>

#include "nowebloads.h"
#include "accounts.h"
#include "composer.h"
#include "dataservice.h"
#include "googlesignin.h"
#include "mailengine.h"
#include "mailtray.h"
#include "notifier.h"
#include "reminders.h"
#include "workoffline.h"

#include <QCoreApplication>
#include <QDate>
#include <sys/types.h>
#include <cstdlib>
#include <csignal>
#include <QTimer>
#include <QDBusReply>
#include <QDBusServiceWatcher>
#include <QGuiApplication>
#include <QThread>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QPointer>
#include <QProcess>
#include <QSessionManager>
#include <QStandardPaths>
#include <QTranslator>
#include <QSocketNotifier>
#include <sys/socket.h>
#include <unistd.h>

namespace
{
const QString serviceName = QStringLiteral("org.wildos.Mail");
const QString objectPath = QStringLiteral("/Mail");
const QString calendarService = QStringLiteral("org.wildos.Calendar");
const QString calendarPath = QStringLiteral("/Calendar");
const QString remindersService = QStringLiteral("org.wildos.CalendarReminders");
const QString backgroundService = QStringLiteral("org.wildos.MailBackground");
const QString backgroundPath = QStringLiteral("/MailBackground");

bool registered(const QString &name)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    return bus.isConnected() && bus.interface()->isServiceRegistered(name);
}

void callOpen(const QString &service, const QString &path, const QString &arg)
{
    auto message = QDBusMessage::createMethodCall(service, path, service, QStringLiteral("open"));
    message << arg;
    QDBusConnection::sessionBus().call(message);
}

void raise(QQmlApplicationEngine *engine)
{
    const auto roots = engine->rootObjects();
    if (auto window = roots.isEmpty() ? nullptr : qobject_cast<QQuickWindow *>(roots.constFirst())) {
        if (window->visibility() == QWindow::Minimized) {
            window->showNormal();
        }
        window->show();
        window->raise();
        window->requestActivate();
    }
}

// mailto:someone@example.com?subject=Hi&cc=...&body=... as composer fields.
QVariantMap fromMailto(const QString &arg)
{
    QVariantMap data;
    const QUrl url(arg);
    if (url.scheme() != QLatin1String("mailto")) {
        return data;
    }
    QStringList to = url.path().split(QLatin1Char(','), Qt::SkipEmptyParts);
    const QUrlQuery query(url);
    for (const auto &[key, value] : query.queryItems(QUrl::FullyDecoded)) {
        const QString k = key.toLower();
        if (k == QLatin1String("to")) {
            to << value.split(QLatin1Char(','), Qt::SkipEmptyParts);
        } else if (k == QLatin1String("cc")) {
            data.insert(QStringLiteral("cc"), value.split(QLatin1Char(','), Qt::SkipEmptyParts));
        } else if (k == QLatin1String("subject")) {
            data.insert(QStringLiteral("subject"), value);
        } else if (k == QLatin1String("body")) {
            data.insert(QStringLiteral("body"), value);
        }
    }
    data.insert(QStringLiteral("to"), to);
    return data;
}
}

// The same for Calendar: opening it again, or a reminder's Open, which
// names an event and its day.
class CalendarRemote : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.wildos.Calendar")

public:
    explicit CalendarRemote(QQmlApplicationEngine *engine)
        : QObject(engine)
        , m_engine(engine)
    {
    }

public Q_SLOTS:
    Q_SCRIPTABLE void open(const QString &arg)
    {
        if (GoogleSignIn::isRedirect(arg)) {
            if (!GoogleSignIn::instance()->waiting()) {
                return;
            }
            GoogleSignIn::instance()->handleRedirect(arg);
        }
        raise(m_engine);
    }
    Q_SCRIPTABLE void showEvent(const QString &key, const QString &day)
    {
        const auto roots = m_engine->rootObjects();
        if (!roots.isEmpty() && !key.isEmpty()) {
            QMetaObject::invokeMethod(roots.constFirst(), "showEvent", Q_ARG(QVariant, key),
                                      Q_ARG(QVariant, QVariant::fromValue(QDate::fromString(day, Qt::ISODate))));
        }
        raise(m_engine);
    }

private:
    QQmlApplicationEngine *m_engine;
};

// The copy of Mail that runs while its window is closed: it answers only
// "quit", which Mail sends when its window opens.
class BackgroundRemote : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.wildos.MailBackground")

public:
    using QObject::QObject;

public Q_SLOTS:
    // Mail's window is opening and needs the accounts: let go of the name
    // at once and leave without waiting for server calls under way (an
    // IMAP command can take a minute to time out). Camel's caches are
    // SQLite, which survives a process ending mid-write.
    Q_SCRIPTABLE void quit()
    {
        QDBusConnection::sessionBus().unregisterService(backgroundService);
        QTimer::singleShot(0, []() {
            std::_Exit(0);
        });
    }
};

namespace
{
// Quit Mail in the tray icon's menu holds until Mail is opened again or the
// next sign-in: nothing may start the background copy before then. Kept in
// the runtime folder, which goes with the session, with the session's id in
// case that folder outlives it.
QString quitMarkPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + QStringLiteral("/wildos-mail-quit");
}

bool quitThisSession()
{
    QFile mark(quitMarkPath());
    if (!mark.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray session = mark.readAll().trimmed();
    const QByteArray current = qgetenv("XDG_SESSION_ID");
    return session.isEmpty() || current.isEmpty() || session == current;
}

void markQuit(bool quit)
{
    if (!quit) {
        QFile::remove(quitMarkPath());
        return;
    }
    QFile mark(quitMarkPath());
    if (mark.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        mark.write(qgetenv("XDG_SESSION_ID"));
    }
}

// A click on the tray icon passes on its activation token, so the window
// comes forward instead of only flashing on the taskbar.
void takeActivationToken(MailTray *tray)
{
    const QString token = tray->activationToken();
    if (!token.isEmpty()) {
        qputenv("XDG_ACTIVATION_TOKEN", token.toUtf8());
    }
}

// New mail notifications while Mail is closed: on in Settings (both the
// notification and its "while Mail is closed" switch) and at least one
// account. A PC with no mail account never runs it.
bool backgroundWanted()
{
    QSettings settings;
    return settings.value(QStringLiteral("notifications/mail"), true).toBool()
        && settings.value(QStringLiteral("notifications/background"), true).toBool()
        && !AccountStore().accounts().isEmpty();
}

// The session ending (systemd stops the app's unit) or kill: quit through
// the event loop instead of dying, so drafts being written reach the server.
void quitOnSignals(QCoreApplication *app)
{
    static int fds[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
        return;
    }
    auto *notifier = new QSocketNotifier(fds[1], QSocketNotifier::Read, app);
    QObject::connect(notifier, &QSocketNotifier::activated, app, [notifier]() {
        notifier->setEnabled(false);
        QCoreApplication::quit();
    });
    struct sigaction action = {};
    action.sa_handler = [](int) {
        const char byte = 1;
        [[maybe_unused]] const auto written = ::write(fds[0], &byte, 1);
    };
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    for (const int sig : {SIGTERM, SIGINT, SIGHUP}) {
        ::sigaction(sig, &action, nullptr);
    }
}

// Only one copy of Mail may have the accounts open at a time: both would
// write the same mail cache. Mail's window asks the background copy to quit
// and waits for it to be gone before starting its own. Returns the copy to
// wait for, or 0 when none is running.
uint askBackgroundToQuit()
{
    if (!registered(backgroundService)) {
        return 0;
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    const QDBusReply<uint> pid = bus.interface()->servicePid(backgroundService);
    const QDBusMessage quit = QDBusMessage::createMethodCall(backgroundService, backgroundPath, backgroundService, QStringLiteral("quit"));
    if (!pid.isValid() || pid.value() == 0) {
        bus.call(quit);
        return 0;
    }
    bus.asyncCall(quit);
    return pid.value();
}

void waitForBackground(uint pid)
{
    // Gone means the process has ended, not only that it gave up its name:
    // two copies must never have the mail cache open at once.
    const QString proc = QStringLiteral("/proc/%1").arg(pid);
    QElapsedTimer waited;
    waited.start();
    // Events keep flowing while it goes, so the splash appears if this is
    // slow.
    while (QFileInfo::exists(proc) && waited.elapsed() < 3000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QThread::msleep(3);
    }
    if (QFileInfo::exists(proc)) {
        ::kill(pid_t(pid), SIGKILL);
        while (QFileInfo::exists(proc) && waited.elapsed() < 5000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(10);
        }
    }
}

// Mail's window from the background notifier. Not a child of this process:
// that would inherit QT_QPA_PLATFORM=offscreen and open a window nobody can
// see, which then took every later launch as the one Mail running, and it
// would live in the notifier's unit, which ends as soon as a window opens.
// Started as its own app unit instead, as Start starts apps.
void openWindow(const QStringList &arguments)
{
    const QString unit = QStringLiteral("app-org.wildos.mail@%1.service").arg(QUuid::createUuid().toString(QUuid::Id128));
    QStringList run{QStringLiteral("--user"), QStringLiteral("--quiet"), QStringLiteral("--collect"),
                    QStringLiteral("--unit=") + unit};
    // A notification's click passes on its token, so the window opens in
    // front instead of behind what is in use.
    const QString token = qEnvironmentVariable("XDG_ACTIVATION_TOKEN");
    if (!token.isEmpty()) {
        run << QStringLiteral("--setenv=XDG_ACTIVATION_TOKEN=") + token;
        qunsetenv("XDG_ACTIVATION_TOKEN");
    }
    run << QStringLiteral("--") << QCoreApplication::applicationFilePath();
    run += arguments;
    if (QProcess::startDetached(QStringLiteral("systemd-run"), run)) {
        return;
    }
    QProcess window;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove(QStringLiteral("QT_QPA_PLATFORM"));
    window.setProcessEnvironment(env);
    window.setProgram(QCoreApplication::applicationFilePath());
    window.setArguments(arguments);
    window.startDetached();
}

// wildos-mail --background: no window; watches every account's Inbox and
// shows the same new mail notifications as the open window, from sign-in
// and whenever Mail's window closes, until the window opens again. It also
// answers other programs' questions about mail, events, contacts and tasks
// (DataService). --data starts it for those questions alone, when D-Bus is
// asked for org.wildos.Mail.Data and no copy of Mail is running; it then
// shows notifications only if they're wanted in the background.
int runBackground(int argc, char *argv[], bool forData)
{
    // Nothing is drawn; the notification server shows the notifications,
    // and the taskbar the tray icon and its menu. A QApplication for the
    // menu, which is a widget even when only its items are handed over.
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("wildos-mail"));
    app.setOrganizationDomain(QStringLiteral("wildos.io"));
    app.setDesktopFileName(QStringLiteral("org.wildos.mail"));
    app.setQuitOnLastWindowClosed(false);
    // No QML here to load WildOS.UI, which loads every app's translations
    // for the others.
    auto *translator = new QTranslator(&app);
    if (translator->load(QLocale(), QStringLiteral("wildos-mail"), QStringLiteral("_"), QStringLiteral("/usr/share/wildos/translations"))) {
        QCoreApplication::installTranslator(translator);
    } else {
        delete translator;
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    // After Quit Mail, a program asking for mail still gets what is kept on
    // this PC, but nothing connects and nothing shows.
    const bool quit = quitThisSession();
    const bool notify = backgroundWanted() && !quit;
    if (!bus.isConnected() || registered(serviceName) || registered(backgroundService) || (!notify && !forData)) {
        return 0;
    }
    if (quit) {
        WorkOffline::instance()->holdForThisRun();
    }
    bus.registerObject(backgroundPath, new BackgroundRemote(&app), QDBusConnection::ExportScriptableSlots);
    if (!bus.registerService(backgroundService)) {
        return 0;
    }
    // Mail's window started some other way: it has the accounts now.
    QDBusServiceWatcher watcher(serviceName, bus, QDBusServiceWatcher::WatchForRegistration);
    QObject::connect(&watcher, &QDBusServiceWatcher::serviceRegistered, &app, &QCoreApplication::quit);
    DataService data(&app);
    data.publish(false);
    std::unique_ptr<Notifier> notifier;
    if (notify) {
        notifier = std::make_unique<Notifier>();
        QObject::connect(notifier.get(), &Notifier::openRequested, &app, [](const QString &key) {
            openWindow({QStringLiteral("--message"), key});
        });
    }
    std::unique_ptr<MailTray> tray;
    if (!quit) {
        tray = std::make_unique<MailTray>();
        MailTray *t = tray.get();
        QObject::connect(t, &MailTray::openRequested, &app, [t]() {
            takeActivationToken(t);
            openWindow({});
        });
        // As quit() above: at once, without waiting for server calls.
        QObject::connect(t, &MailTray::quitRequested, &app, []() {
            markQuit(true);
            QDBusConnection::sessionBus().unregisterService(backgroundService);
            std::_Exit(0);
        });
    }
    // New mail is noticed in the Inbox view, as in the window.
    MailEngine::instance()->openFolder({}, QStringLiteral("inbox"));
    // At sign-in the network is often still coming up and the first tries
    // fail; look again soon rather than at the next minute's check.
    QTimer::singleShot(10000, &app, []() {
        MailEngine::instance()->refresh();
    });
    return app.exec();
}

// wildos-calendar --reminders: no window, just the reminders, from sign-in.
int runReminders(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("wildos-mail"));
    app.setOrganizationDomain(QStringLiteral("wildos.io"));
    if (registered(remindersService)) {
        return 0;
    }
    Reminders reminders;
    if (!reminders.start()) {
        return 1;
    }
    QDBusConnection::sessionBus().registerService(remindersService);
    // Started just before an app saves an event, it can look before the
    // event is in, so it looks again before deciding to go.
    QTimer::singleShot(std::chrono::seconds(20), &app, [&reminders] {
        if (!reminders.needed()) {
            qInfo("Calendar reminders: no account and no reminders, so not staying in memory");
            QCoreApplication::quit();
        }
    });
    return app.exec();
}

int runCalendar(int argc, char *argv[])
{
    // A QApplication, not a QGuiApplication: only then does the KDE
    // platform theme hand open and save dialogs to the Wild OS file dialog.
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("wildos-mail"));
    app.setOrganizationDomain(QStringLiteral("wildos.io"));
    app.setApplicationDisplayName(QStringLiteral("Calendar"));
    app.setApplicationVersion(QStringLiteral(WILDOS_MAIL_VERSION));
    app.setDesktopFileName(QStringLiteral("org.wildos.calendar"));
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("org.wildos.calendar")));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Wild OS Calendar"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption event(QStringLiteral("event"), QStringLiteral("An event to open."), QStringLiteral("key"));
    const QCommandLineOption day(QStringLiteral("day"), QStringLiteral("The day it is on, as YYYY-MM-DD."), QStringLiteral("date"));
    parser.addOption(event);
    parser.addOption(day);
    parser.addOption(QCommandLineOption(QStringLiteral("calendar")));
    parser.addOption(QCommandLineOption(QStringLiteral("new-window")));
    parser.process(app);

    if (registered(calendarService)) {
        auto message = QDBusMessage::createMethodCall(calendarService, calendarPath, calendarService, QStringLiteral("showEvent"));
        message << parser.value(event) << parser.value(day);
        QDBusConnection::sessionBus().call(message);
        return 0;
    }

    QQmlApplicationEngine engine;
    NoWebLoads::guard(&engine);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, []() {
        QCoreApplication::exit(1);
    }, Qt::QueuedConnection);
    engine.loadFromModule("WildOS.Mail", "CalendarMain");

    auto *remote = new CalendarRemote(&engine);
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        bus.registerObject(calendarPath, remote, QDBusConnection::ExportScriptableSlots);
        bus.registerService(calendarService);
    }
    if (parser.isSet(event)) {
        remote->showEvent(parser.value(event), parser.value(day));
    }
    // Reminders start at sign-in; started here too in case that was missed.
    if (!registered(remindersService)) {
        QProcess::startDetached(QCoreApplication::applicationFilePath(), {QStringLiteral("--reminders")});
    }
    return app.exec();
}
}

// The launch splash, for a background copy that is slow to go. Nothing can
// be drawn while the window itself is built, so a start with nothing to
// wait for goes without one. Returns null if it could not be made.
QObject *showSplash(QQmlApplicationEngine *engine, bool calendar)
{
    QQmlComponent component(engine, QStringLiteral("WildOS.UI"), QStringLiteral("LoadingSplash"));
    const QString icons = QStringLiteral("file:///usr/share/icons/hicolor/scalable/apps/");
    QVariantMap properties = calendar
        ? QVariantMap{
              {QStringLiteral("appName"), QCoreApplication::translate("Splash", "Calendar")},
              {QStringLiteral("iconSource"), QUrl(icons + QStringLiteral("org.wildos.calendar.svg"))},
              {QStringLiteral("accent"), QColor(QStringLiteral("#ff8a6e"))},
              {QStringLiteral("accentDeep"), QColor(QStringLiteral("#d9362b"))},
              {QStringLiteral("status"), QCoreApplication::translate("Splash", "Opening your calendar")},
              {QStringLiteral("noteStart"), QCoreApplication::translate("Splash", "Google, iCloud and CalDAV calendars")},
              {QStringLiteral("noteEnd"), QCoreApplication::translate("Splash", "Reminders from sign-in")},
          }
        : QVariantMap{
              {QStringLiteral("appName"), QCoreApplication::translate("Splash", "Mail")},
              {QStringLiteral("iconSource"), QUrl(icons + QStringLiteral("org.wildos.mail.svg"))},
              {QStringLiteral("accent"), QColor(QStringLiteral("#3fb6ff"))},
              {QStringLiteral("accentDeep"), QColor(QStringLiteral("#0a63d1"))},
              {QStringLiteral("status"), QCoreApplication::translate("Splash", "Opening your inbox")},
              {QStringLiteral("noteStart"), QCoreApplication::translate("Splash", "Gmail, iCloud and other IMAP accounts")},
          };
    // Only a slow start shows it, and then only as long as it is slow: a
    // start that is quick opens straight on the window.
    properties.insert(QStringLiteral("showDelay"), 400);
    properties.insert(QStringLiteral("minimumTime"), 0);
    QObject *splash = component.createWithInitialProperties(properties);
    if (!qobject_cast<QQuickWindow *>(splash)) {
        delete splash;
        return nullptr;
    }
    return splash;
}

// Set when Mail, closed for ten minutes, ends and hands notifications to
// the background copy.
bool handOverOnQuit = false;

// Mail's window and everything drawn in it. Closing it with background
// notifications on only hides it (Main.qml), so it comes back at once. Left
// hidden for ten minutes Mail ends and the background copy carries on
// (the accounts watched, notifications shown) at its usual small memory.
class WindowHost : public QObject
{
public:
    explicit WindowHost(QObject *parent)
        : QObject(parent)
    {
        m_release.setSingleShot(true);
        m_release.setInterval(std::chrono::minutes(10));
        connect(&m_release, &QTimer::timeout, this, &WindowHost::release);
    }

    ~WindowHost() override
    {
        m_engine.reset();
    }

    // The window, built first if it was let go.
    QObject *root()
    {
        if (!m_engine) {
            build(QSettings().value(QStringLiteral("Window/section")).toString() == QLatin1String("calendar"), false);
        }
        const auto roots = m_engine->rootObjects();
        return roots.isEmpty() ? nullptr : roots.constFirst();
    }

    void raise()
    {
        if (auto *window = qobject_cast<QQuickWindow *>(root())) {
            if (window->visibility() == QWindow::Minimized) {
                window->showNormal();
            }
            window->show();
            window->raise();
            window->requestActivate();
        }
    }

    // As Office apps do, a slow start shows Mail's splash (board 12.5): the
    // window is built hidden behind it and shown as it fades.
    void build(bool calendarSplash, bool first)
    {
        m_engine = std::make_unique<QQmlApplicationEngine>();
        NoWebLoads::guard(m_engine.get());
        QObject::connect(m_engine.get(), &QQmlApplicationEngine::objectCreationFailed, this, []() {
            QCoreApplication::exit(1);
        }, Qt::QueuedConnection);
        const uint background = first ? askBackgroundToQuit() : 0;
        QObject *splash = nullptr;
        if (background != 0) {
            splash = showSplash(m_engine.get(), calendarSplash);
            // Reads and compiles the window while the copy goes. Nothing in
            // it is made yet, so no account is opened early.
            const QQmlComponent window(m_engine.get(), QStringLiteral("WildOS.Mail"), QStringLiteral("Main"));
            waitForBackground(background);
        }
        if (splash) {
            m_engine->setInitialProperties({{QStringLiteral("visible"), false}});
        }
        m_engine->loadFromModule("WildOS.Mail", "Main");
        m_engine->setInitialProperties({});
        auto *window = qobject_cast<QWindow *>(m_engine->rootObjects().value(0));
        if (splash) {
            if (window) {
                QObject::connect(splash, SIGNAL(finished()), window, SLOT(show()));
                QObject::connect(splash, SIGNAL(finished()), window, SLOT(requestActivate()));
            }
            QObject::connect(splash, SIGNAL(finished()), splash, SLOT(deleteLater()));
            QMetaObject::invokeMethod(splash, "finish");
        }
        if (window) {
            connect(window, &QWindow::visibleChanged, this, [this](bool visible) {
                if (visible) {
                    m_release.stop();
                } else {
                    m_release.start();
                }
                if (m_tray) {
                    m_tray->setWindowShown(visible);
                }
            });
        }
    }

    void setTray(MailTray *tray)
    {
        m_tray = tray;
        auto *window = m_engine ? qobject_cast<QWindow *>(m_engine->rootObjects().value(0)) : nullptr;
        // Built behind the splash, the window may not be shown yet: it will
        // be, so it counts as shown.
        tray->setWindowShown(window != nullptr);
    }

private:
    void release()
    {
        QObject *window = m_engine ? m_engine->rootObjects().value(0) : nullptr;
        QVariant can;
        if (!window || !QMetaObject::invokeMethod(window, "canRelease", Q_RETURN_ARG(QVariant, can)) || !can.toBool()) {
            // A message being written or a window of its own still open:
            // asked again later.
            if (window && !window->property("visible").toBool()) {
                m_release.start();
            }
            return;
        }
        // Mail ends and the small background copy takes over, so a Mail
        // left closed costs no more memory than before it stayed warm.
        handOverOnQuit = true;
        QCoreApplication::quit();
    }

    std::unique_ptr<QQmlApplicationEngine> m_engine;
    QTimer m_release;
    // Ends before the window does when Mail quits.
    QPointer<MailTray> m_tray;
};

// Opening Mail again (or a mailto: link) brings the window forward instead
// of starting a second one, building it again if it was let go.
class Remote : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.wildos.Mail")

public:
    explicit Remote(WindowHost *host)
        : QObject(host)
        , m_host(host)
    {
    }

public Q_SLOTS:
    Q_SCRIPTABLE void open(const QString &arg)
    {
        // Google sends the browser back here after "Sign in with Google";
        // Mail comes forward only if the sign-in was its own.
        if (GoogleSignIn::isRedirect(arg)) {
            const bool mine = GoogleSignIn::instance()->waiting();
            GoogleSignIn::instance()->handleRedirect(arg);
            if (mine) {
                m_host->raise();
            }
            return;
        }
        QObject *root = m_host->root();
        const QVariantMap mailto = fromMailto(arg);
        if (root && !mailto.isEmpty()) {
            QMetaObject::invokeMethod(root, "compose", Q_ARG(QVariant, mailto));
        }
        m_host->raise();
    }
    // A new-mail notification's Open, from the copy of Mail that watches
    // the Inbox while this window is closed.
    Q_SCRIPTABLE void showMessage(const QString &key)
    {
        QObject *root = m_host->root();
        if (root && !key.isEmpty()) {
            QMetaObject::invokeMethod(root, "showMessage", Q_ARG(QVariant, key));
        }
        m_host->raise();
    }
    // wildos-mail --people or --tasks, or a task's reminder: that tab.
    Q_SCRIPTABLE void showSection(const QString &section)
    {
        if (QObject *root = m_host->root()) {
            QMetaObject::invokeMethod(root, "showSection", Q_ARG(QVariant, section));
        }
        m_host->raise();
    }
    // Calendar's launcher, or a reminder's Open: the Calendar tab, at the
    // event if one is named.
    Q_SCRIPTABLE void showCalendar(const QString &key, const QString &day)
    {
        if (QObject *root = m_host->root()) {
            QMetaObject::invokeMethod(root, "showCalendar", Q_ARG(QVariant, key),
                                      Q_ARG(QVariant, QVariant::fromValue(QDate::fromString(day, Qt::ISODate))));
        }
        m_host->raise();
    }

private:
    WindowHost *m_host;
};

int main(int argc, char *argv[])
{
    // Qt 6.8's QML garbage collector works in slices between frames, and a
    // big mailbox syncing crashed Mail inside it (QV4::Heap::Base::mark,
    // known Qt 6.8 bugs). Collecting in one go avoids that path.
    if (!qEnvironmentVariableIsSet("QV4_GC_TIMELIMIT")) {
        qputenv("QV4_GC_TIMELIMIT", "0");
    }
    // One program: wildos-calendar is a link to it, and opens Mail's window
    // on its Calendar tab; --new-window gives Calendar a window of its own
    // (the rail's Open in new window), --reminders runs without a window.
    bool calendar = QFileInfo(QString::fromLocal8Bit(argv[0])).fileName() == QLatin1String("wildos-calendar");
    for (int i = 1; i < argc; ++i) {
        if (qstrcmp(argv[i], "--reminders") == 0) {
            return runReminders(argc, argv);
        }
        if (qstrcmp(argv[i], "--background") == 0 || qstrcmp(argv[i], "--data") == 0) {
            return runBackground(argc, argv, qstrcmp(argv[i], "--data") == 0);
        }
        if (qstrcmp(argv[i], "--new-window") == 0) {
            return runCalendar(argc, argv);
        }
        calendar = calendar || qstrcmp(argv[i], "--calendar") == 0;
    }

    // A QApplication, not a QGuiApplication: only then does the KDE
    // platform theme hand open and save dialogs to the Wild OS file dialog.
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("wildos-mail"));
    app.setOrganizationDomain(QStringLiteral("wildos.io"));
    app.setApplicationDisplayName(QStringLiteral("Mail"));
    app.setApplicationVersion(QStringLiteral(WILDOS_MAIL_VERSION));
    app.setDesktopFileName(QStringLiteral("org.wildos.mail"));
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("org.wildos.mail")));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Wild OS Mail"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("mailto"), QStringLiteral("A mailto: link to start a message from."));
    const QCommandLineOption calendarOption(QStringLiteral("calendar"), QStringLiteral("Open on the Calendar tab."));
    const QCommandLineOption event(QStringLiteral("event"), QStringLiteral("An event to open in Calendar."), QStringLiteral("key"));
    const QCommandLineOption day(QStringLiteral("day"), QStringLiteral("The day it is on, as YYYY-MM-DD."), QStringLiteral("date"));
    const QCommandLineOption peopleOption(QStringLiteral("people"), QStringLiteral("Open on the People tab."));
    const QCommandLineOption tasksOption(QStringLiteral("tasks"), QStringLiteral("Open on the Tasks tab."));
    parser.addOption(calendarOption);
    parser.addOption(event);
    parser.addOption(day);
    parser.addOption(peopleOption);
    parser.addOption(tasksOption);
    const QCommandLineOption messageOption(QStringLiteral("message"), QStringLiteral("A message to open, from a notification."), QStringLiteral("key"));
    parser.addOption(messageOption);
    parser.process(app);
    const QString arg = parser.positionalArguments().value(0);
    calendar = calendar || parser.isSet(calendarOption) || parser.isSet(event);
    const QString section = parser.isSet(peopleOption) ? QStringLiteral("people") : parser.isSet(tasksOption) ? QStringLiteral("tasks") : QString();

    QDBusConnection bus = QDBusConnection::sessionBus();
    // Google's answer to a sign-in goes to whichever of Mail and Calendar
    // started it (each ignores one it didn't), and never opens a window.
    if (GoogleSignIn::isRedirect(arg)) {
        if (registered(serviceName)) {
            callOpen(serviceName, objectPath, arg);
        }
        if (registered(calendarService)) {
            callOpen(calendarService, calendarPath, arg);
        }
        return 0;
    }
    if (registered(serviceName)) {
        if (parser.isSet(messageOption)) {
            auto message = QDBusMessage::createMethodCall(serviceName, objectPath, serviceName, QStringLiteral("showMessage"));
            message << parser.value(messageOption);
            bus.call(message);
        } else if (!section.isEmpty()) {
            auto message = QDBusMessage::createMethodCall(serviceName, objectPath, serviceName, QStringLiteral("showSection"));
            message << section;
            bus.call(message);
        } else if (calendar) {
            auto message = QDBusMessage::createMethodCall(serviceName, objectPath, serviceName, QStringLiteral("showCalendar"));
            message << parser.value(event) << parser.value(day);
            bus.call(message);
        } else {
            callOpen(serviceName, objectPath, arg);
        }
        return 0;
    }

    // Mail opens on the tab it was closed on (Main.qml), so when nothing
    // asks for another the splash is that tab's too.
    const bool lastWasCalendar = section.isEmpty() && arg.isEmpty()
        && QSettings().value(QStringLiteral("Window/section")).toString() == QLatin1String("calendar");
    // Opening Mail undoes Quit Mail.
    markQuit(false);
    WindowHost host(nullptr);
    host.build(calendar || lastWasCalendar, true);
    MailTray tray;
    host.setTray(&tray);
    QObject::connect(&tray, &MailTray::openRequested, &host, [&host, &tray]() {
        takeActivationToken(&tray);
        host.raise();
    });
    // Drafts are saved as on signing out, and Mail ends without handing
    // over to the background copy.
    QObject::connect(&tray, &MailTray::quitRequested, &app, []() {
        markQuit(true);
        Composer::flushAll();
        handOverOnQuit = false;
        QCoreApplication::quit();
    });

    auto *remote = new Remote(&host);
    if (bus.isConnected()) {
        bus.registerObject(objectPath, remote, QDBusConnection::ExportScriptableSlots);
        bus.registerService(serviceName);
        (new DataService(&app))->publish(true);
    }
    if (!arg.isEmpty()) {
        remote->open(arg);
    }
    if (calendar) {
        remote->showCalendar(parser.value(event), parser.value(day));
    } else if (!section.isEmpty()) {
        remote->showSection(section);
    }
    if (parser.isSet(messageOption)) {
        remote->showMessage(parser.value(messageOption));
    }
    // Reminders start at sign-in; started here too in case that was missed.
    if (!registered(remindersService)) {
        QProcess::startDetached(QCoreApplication::applicationFilePath(), {QStringLiteral("--reminders")});
    }
    // Drafts Mail had saved on this PC but not yet on the server when it
    // last ended, once the accounts have had a moment to connect.
    QTimer::singleShot(std::chrono::seconds(5), &app, []() {
        Composer::recoverDrafts();
    });
    // With new mail notifications on, closing the window only hides it
    // (Main.qml): the accounts stay connected, notifications carry on, and
    // opening Mail again just shows it. Otherwise Mail ends with its last
    // window, as before.
    app.setQuitOnLastWindowClosed(false);
    QObject::connect(&app, &QGuiApplication::lastWindowClosed, &app, []() {
        if (!backgroundWanted()) {
            QCoreApplication::quit();
        }
    });
    quitOnSignals(&app);
    QObject::connect(&app, &QGuiApplication::commitDataRequest, &app, [](QSessionManager &) {
        Composer::flushAll();
    });
    const int result = app.exec();
    bus.unregisterService(serviceName);
    if (handOverOnQuit && backgroundWanted()) {
        QProcess::startDetached(QCoreApplication::applicationFilePath(), {QStringLiteral("--background")});
    }
    return result;
}

#include "main.moc"
