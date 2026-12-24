#include "windowsmode.h"

#include "accesscore.h"

#include <QClipboard>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusReply>
#include <QDBusServiceWatcher>
#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMimeData>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

namespace
{
const QString service = QStringLiteral("org.wildos.WindowsMode1");
const QString path = QStringLiteral("/org/wildos/WindowsMode1");
}

WindowsMode::WindowsMode(QObject *parent)
    : QObject(parent)
{
    if (!installed()) {
        return;
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    bus.connect(service, path, service, QStringLiteral("Changed"), this, SLOT(refresh()));
    auto *watcher = new QDBusServiceWatcher(service, bus, QDBusServiceWatcher::WatchForRegistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, &WindowsMode::refresh);
    // Asking for the status starts the service. Until Windows mode is set
    // up there is nothing to show but "Not set up", which an empty status
    // shows too, so it stays asleep until it is running or set up.
    if (setUp() || bus.interface()->isServiceRegistered(service)) {
        refresh();
    }
}

bool WindowsMode::borderSupported() const
{
    return AccessCore::windowsBorderSupported();
}

bool WindowsMode::border() const
{
    return AccessCore::windowsBorder();
}

void WindowsMode::setBorder(bool on)
{
    AccessCore::setWindowsBorder(on);
    Q_EMIT borderChanged();
}

QColor WindowsMode::borderColour() const
{
    return AccessCore::windowsBorderColour();
}

void WindowsMode::setBorderColour(const QColor &colour)
{
    AccessCore::setWindowsBorderColour(colour);
    Q_EMIT borderChanged();
}

bool WindowsMode::setUp()
{
    // What the service itself checks before it quits when unused
    // (wildos-winmode, dbusutil.exit_when_unused).
    return QFile::exists(QStringLiteral("/var/lib/wildos/winmode/domain.xml"))
        || QFile::exists(QStringLiteral("/var/lib/wildos/winmode/setting-up"));
}

QDBusInterface *WindowsMode::serviceInterface() const
{
    if (!m_service && installed()) {
        m_service = new QDBusInterface(service, path, service, QDBusConnection::sessionBus(), const_cast<WindowsMode *>(this));
    }
    return m_service;
}

bool WindowsMode::installed() const
{
    return !QStandardPaths::findExecutable(QStringLiteral("wildos-winmode")).isEmpty();
}

void WindowsMode::refresh()
{
    if (!installed()) {
        return;
    }
    // Not through serviceInterface(): making that waits for the service to
    // describe itself, and so to start, while Settings is opening.
    auto *watcher = new QDBusPendingCallWatcher(
        QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(service, path, service, QStringLiteral("Status"))), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        const QDBusPendingReply<QString> reply = *watcher;
        m_status = reply.isError() ? QVariantMap() : QJsonDocument::fromJson(reply.value().toUtf8()).object().toVariantMap();
        Q_EMIT statusChanged();
    });
}

QString WindowsMode::call(const QString &method, const QVariantList &args, int timeoutMs)
{
    if (!serviceInterface()) {
        return tr("Windows mode isn't installed on this PC.");
    }
    serviceInterface()->setTimeout(timeoutMs);
    const QDBusMessage reply = serviceInterface()->callWithArgumentList(QDBus::Block, method, args);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        return tr("Windows mode didn't answer. Restart the PC, then try again.");
    }
    return reply.arguments().value(0).toString();
}

QVariantList WindowsMode::memoryChoices() const
{
    qint64 total = 0;
    QFile meminfo(QStringLiteral("/proc/meminfo"));
    if (meminfo.open(QIODevice::ReadOnly)) {
        for (const QByteArray &line : meminfo.readAll().split('\n')) {
            if (line.startsWith("MemTotal:")) {
                total = line.mid(9).trimmed().split(' ').value(0).toLongLong() * 1024;
            }
        }
    }
    // As the service allows: at least Windows 11's 4 GB, at most three
    // quarters of the PC's memory.
    QVariantList choices;
    for (int gb : {4, 6, 8, 12, 16, 24, 32}) {
        if (gb == 4 || gb * 1024.0 * 1024 * 1024 <= total * 0.75) {
            choices << QVariantMap{{QStringLiteral("value"), gb}, {QStringLiteral("text"), tr("Up to %1 GB").arg(gb)}};
        }
    }
    return choices;
}

QString WindowsMode::setOption(const QString &key, const QString &value)
{
    return call(QStringLiteral("SetOption"), {key, value});
}

void WindowsMode::setProductKey(const QString &key)
{
    if (!serviceInterface()) {
        Q_EMIT productKeyDone(tr("Windows mode isn't installed on this PC."));
        return;
    }
    if (m_activating) {
        return;
    }
    m_activating = true;
    Q_EMIT activatingChanged();
    // Windows may have to start first, and activation then waits on
    // Microsoft's servers, so Settings carries on meanwhile.
    serviceInterface()->setTimeout(900000);
    auto *watcher = new QDBusPendingCallWatcher(serviceInterface()->asyncCall(QStringLiteral("SetProductKey"), key), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        const QDBusPendingReply<QString> reply = *watcher;
        m_activating = false;
        Q_EMIT activatingChanged();
        Q_EMIT productKeyDone(reply.isError() ? tr("Windows mode didn't answer. Restart the PC, then try again.") : reply.value());
    });
}

void WindowsMode::setAppInternet(const QString &app, bool allowed)
{
    if (!serviceInterface()) {
        Q_EMIT appInternetDone(app, tr("Windows mode isn't installed on this PC."));
        return;
    }
    serviceInterface()->setTimeout(25000);
    auto *watcher = new QDBusPendingCallWatcher(serviceInterface()->asyncCall(QStringLiteral("SetAppInternet"), app, allowed), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, app] {
        watcher->deleteLater();
        const QDBusPendingReply<QString> reply = *watcher;
        // The service's own reasons are in English only.
        Q_EMIT appInternetDone(app, reply.isError() ? tr("Windows mode didn't answer. Restart the PC, then try again.")
            : reply.value().isEmpty() ? QString() : tr("Something went wrong. Nothing was changed."));
        refresh();
    });
}

QVariantMap WindowsMode::internetAccess(const QVariantMap &app) const
{
    // The states of wildos-winmode's reach.InternetAccess.state_of.
    const QString state = app.value(QStringLiteral("internet")).toString();
    const QString reason = app.value(QStringLiteral("internetReason")).toString();
    const auto words = [](bool wanted, const QString &status, const QString &text, bool warning = false) {
        return QVariantMap{{QStringLiteral("wanted"), wanted}, {QStringLiteral("status"), status},
                           {QStringLiteral("text"), text}, {QStringLiteral("warning"), warning}};
    };
    if (state.isEmpty() || state == QLatin1String("allowed")) {
        return words(true, {}, {});
    }
    if (state == QLatin1String("blocked")) {
        return words(false, tr("No internet"), tr("Blocked by the firewall inside Windows."));
    }
    if (state == QLatin1String("checking")) {
        return words(false, tr("Checking"), tr("Waiting for Windows to confirm the change."));
    }
    if (state == QLatin1String("pending")) {
        return words(false, tr("Not blocked"), tr("Windows isn't running. The block is made when it starts, before the app opens."));
    }
    if (state == QLatin1String("unblocking")) {
        return words(true, tr("Checking"), tr("Waiting for Windows to confirm the change."));
    }
    if (state == QLatin1String("unblock-pending")) {
        return words(true, tr("No internet"), tr("Windows isn't running. The app can go online again once it starts."));
    }
    if (state == QLatin1String("unblock-failed")) {
        return words(true, tr("No internet"), tr("Windows hasn't removed the block yet. Wild OS keeps trying while Windows runs."), true);
    }
    // Anything else, a state this version doesn't know included, is not a
    // block to rely on.
    QString text = tr("Windows didn't confirm the block, so this app may still go online. Wild OS keeps trying while Windows runs.");
    if (reason == QLatin1String("firewall-off")) {
        text = tr("The firewall inside Windows is off, so this app can still go online. Turn it on in the Windows desktop.");
    }
    return words(false, tr("Not blocked"), text, true);
}

void WindowsMode::power(const QString &action)
{
    if (!serviceInterface() || !m_powerAction.isEmpty()) {
        return;
    }
    m_powerAction = action;
    Q_EMIT powerActionChanged();
    // Shutting down waits for Windows, and for the person's answer when an
    // app has unsaved work, so the call may run for a long time.
    serviceInterface()->setTimeout(1800000);
    auto *watcher = new QDBusPendingCallWatcher(serviceInterface()->asyncCall(QStringLiteral("Power"), action), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        const QDBusPendingReply<QString> reply = *watcher;
        m_powerAction.clear();
        Q_EMIT powerActionChanged();
        Q_EMIT powerDone(reply.isError() ? tr("Windows mode didn't answer. Restart the PC, then try again.") : reply.value());
        refresh();
    });
}

bool WindowsMode::keyShapeValid(const QString &key) const
{
    static const QRegularExpression shape(QStringLiteral("^([BCDFGHJKMNPQRTVWXY2346789]{5}-?){4}[BCDFGHJKMNPQRTVWXY2346789]{5}$"));
    return shape.match(key.trimmed().toUpper().remove(QLatin1Char(' '))).hasMatch();
}

QString WindowsMode::checkUpdates()
{
    return call(QStringLiteral("CheckUpdates"));
}

QString WindowsMode::openDesktop()
{
    return call(QStringLiteral("OpenDesktop"));
}

void WindowsMode::activateWithAccount()
{
    // Windows may start from off first, then the account is made.
    callAsync(QStringLiteral("ActivateWithAccount"), 900000, &WindowsMode::accountActivationDone);
}

void WindowsMode::endAccountActivation()
{
    // Signing the account out and deleting its profile takes a minute.
    callAsync(QStringLiteral("EndActivation"), 480000, &WindowsMode::accountActivationDone);
}

QString WindowsMode::activationPassword()
{
    return serviceInterface() ? call(QStringLiteral("ActivationPassword")) : QString();
}

void WindowsMode::callAsync(const QString &method, int timeoutMs, void (WindowsMode::*done)(const QString &))
{
    if (!serviceInterface()) {
        Q_EMIT(this->*done)(tr("Windows mode isn't installed on this PC."));
        return;
    }
    serviceInterface()->setTimeout(timeoutMs);
    auto *watcher = new QDBusPendingCallWatcher(serviceInterface()->asyncCall(method), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, done] {
        watcher->deleteLater();
        const QDBusPendingReply<QString> reply = *watcher;
        Q_EMIT(this->*done)(reply.isError() ? tr("Windows mode didn't answer. Restart the PC, then try again.") : reply.value());
        refresh();
    });
}

QString WindowsMode::repair()
{
    return call(QStringLiteral("Repair"), {}, 180000);
}

// Windows mode's agent keeps the password it set in the keyring under these
// attributes (wildos-winmode, agent.py SECRET_ATTRS). Without a keyring it
// only holds it in memory, and there is nothing to show.
QString WindowsMode::windowsPassword(const QString &account) const
{
    const QString tool = QStandardPaths::findExecutable(QStringLiteral("secret-tool"));
    if (tool.isEmpty() || account.isEmpty()) {
        return QString();
    }
    QProcess p;
    p.start(tool, {QStringLiteral("lookup"), QStringLiteral("service"), QStringLiteral("org.wildos.WindowsMode1"),
                   QStringLiteral("account"), account});
    if (!p.waitForFinished(10000) || p.exitCode() != 0) {
        return QString();
    }
    return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
}

void WindowsMode::copySecret(const QString &text) const
{
    auto *mime = new QMimeData;
    mime->setText(text);
    mime->setData(QStringLiteral("x-kde-passwordManagerHint"), QByteArrayLiteral("secret"));
    QGuiApplication::clipboard()->setMimeData(mime);
}

void WindowsMode::remove()
{
    if (!serviceInterface()) {
        Q_EMIT removeDone(tr("Windows mode isn't installed on this PC."));
        return;
    }
    if (m_removing) {
        return;
    }
    m_removing = true;
    Q_EMIT removingChanged();
    // The administrator's password is asked for first, so the call waits
    // on the person as well as on Windows being deleted.
    serviceInterface()->setTimeout(1800000);
    auto *watcher = new QDBusPendingCallWatcher(serviceInterface()->asyncCall(QStringLiteral("Remove")), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        const QDBusPendingReply<QString> reply = *watcher;
        m_removing = false;
        Q_EMIT removingChanged();
        Q_EMIT removeDone(reply.isError() ? tr("Windows mode didn't answer. Restart the PC, then try again.") : reply.value());
        refresh();
    });
}

void WindowsMode::openSetup()
{
    QProcess::startDetached(QStringLiteral("wildos-winmode"), {});
}

QString WindowsMode::size(double bytes) const
{
    // Also catches a missing figure, which QML hands over as NaN.
    if (!(bytes > 0)) {
        return {};
    }
    const QLocale locale = QLocale::system();
    const double gb = bytes / 1e9;
    return gb >= 1 ? tr("%1 GB").arg(locale.toString(gb, 'f', 1)) : tr("%1 MB").arg(qRound(bytes / 1e6));
}

void WindowsMode::copyLaunchDetails(const QString &launchId)
{
    static const QRegularExpression shape(QStringLiteral("^[0-9a-f]{1,32}$"));
    if (!shape.match(launchId).hasMatch()) {
        Q_EMIT detailsCopied(launchId, tr("That launch isn't recorded."));
        return;
    }
    // The journal can take a few seconds to search, so it runs on its own.
    auto *p = new QProcess(this);
    connect(p, &QProcess::finished, this, [this, p, launchId](int code, QProcess::ExitStatus status) {
        p->deleteLater();
        const QString text = QString::fromUtf8(p->readAllStandardOutput()).trimmed();
        if (status != QProcess::NormalExit || code != 0 || text.isEmpty()) {
            Q_EMIT detailsCopied(launchId, tr("The details couldn't be read."));
            return;
        }
        QGuiApplication::clipboard()->setText(text + QLatin1Char('\n'));
        Q_EMIT detailsCopied(launchId, QString());
    });
    connect(p, &QProcess::errorOccurred, this, [this, p, launchId](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            p->deleteLater();
            Q_EMIT detailsCopied(launchId, tr("The details couldn't be read."));
        }
    });
    p->start(QStringLiteral("wildos-winmode"), {QStringLiteral("timeline"), QStringLiteral("--redact"), launchId});
}

bool WindowsMode::sendReport() const
{
    const QString program = QStandardPaths::findExecutable(QStringLiteral("wildos-report"));
    return !program.isEmpty() && QProcess::startDetached(program, {QStringLiteral("--part"), QStringLiteral("windows")});
}
