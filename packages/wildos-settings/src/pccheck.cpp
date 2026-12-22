#include "pccheck.h"

#include "netshared.h"
#include "pcstate.h"

#include <NetworkManagerQt/ActiveConnection>
#include <NetworkManagerQt/Device>
#include <NetworkManagerQt/Manager>

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QHostInfo>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QProcess>
#include <QSslError>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTcpSocket>
#include <QTimer>

#include <sys/stat.h>

#include <algorithm>
#include <memory>

namespace
{
constexpr int answerTimeout = 8000;
// Past this a name is as good as not found: browsers have given up too.
constexpr int nameTimeout = 12000;
constexpr int dnsTimeout = 4000;
// A frozen PipeWire leaves whoever asks it waiting for ever.
constexpr int soundTimeout = 5000;
// nmcli's own limit for joining a network, in seconds, a little past the
// 45 that NetworkManager gives a router to hand out an address.
constexpr int joinSeconds = 50;
// apt stops half way through an update when the disk fills up. A build of
// Wild OS with its restore point stays under the first; a kernel with its
// start-up files under the second.
constexpr qint64 systemRoom = 2LL << 30;
constexpr qint64 startupRoom = 200LL << 20;

const QString repairHelper = QStringLiteral("/usr/libexec/wildos/settings-update-repair");
const QString goBackHold = QStringLiteral("/etc/apt/preferences.d/wildos-hold-back");

QString readAll(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

// A network card on the PCI bus that nothing drives: there, but no adapter
// as far as NetworkManager can tell.
bool cardWithoutDriver()
{
    const QDir bus(QStringLiteral("/sys/bus/pci/devices"));
    for (const QString &device : bus.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString path = bus.filePath(device);
        if (readAll(path + QStringLiteral("/class")).startsWith(QLatin1String("0x02")) && !QFile::exists(path + QStringLiteral("/driver"))) {
            return true;
        }
    }
    return false;
}
}

PcCheck::PcCheck(QObject *parent)
    : QObject(parent)
    , m_web(new QNetworkAccessManager(this))
{
    m_web->setProxy(QNetworkProxy::NoProxy);
    m_web->setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
}

void PcCheck::call(const QJSValue &function, const QVariant &argument)
{
    QJSEngine *engine = qjsEngine(this);
    if (!engine || !function.isCallable()) {
        return;
    }
    const QJSValue result = function.call({engine->toScriptValue(argument)});
    if (result.isError()) {
        qWarning().noquote() << "Fix a problem:" << result.toString();
    }
}

void PcCheck::run(const QString &program, const QStringList &arguments, int timeout, const Finished &finished)
{
    auto process = new QProcess(this);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    process->setProcessEnvironment(environment);
    process->setStandardInputFile(QProcess::nullDevice());
    connect(process, &QProcess::finished, this, [process, finished](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        finished(status == QProcess::NormalExit ? code : -1, QString::fromUtf8(process->readAllStandardOutput()));
    });
    connect(process, &QProcess::errorOccurred, this, [process, finished](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
            finished(-1, QString());
        }
    });
    QTimer::singleShot(timeout, process, &QProcess::kill);
    process->start(program, arguments);
}

QVariantMap PcCheck::network() const
{
    QVariantList devices;
    bool wifi = false;
    for (const auto &device : NetworkManager::networkInterfaces()) {
        const bool wireless = device->type() == NetworkManager::Device::Wifi;
        if (!device->managed() || (!wireless && device->type() != NetworkManager::Device::Ethernet)) {
            continue;
        }
        wifi = wifi || wireless;
        const auto active = device->activeConnection();
        devices.append(QVariantMap{
            {QStringLiteral("interface"), device->interfaceName()},
            {QStringLiteral("wifi"), wireless},
            {QStringLiteral("state"), int(device->state())},
            {QStringLiteral("name"), active ? active->id() : QString()},
            {QStringLiteral("uuid"), active ? active->uuid() : QString()},
        });
    }
    QVariantMap vpn;
    for (const auto &active : NetworkManager::activeConnections()) {
        if (active->state() == NetworkManager::ActiveConnection::Activated
            && (active->vpn() || active->type() == NetworkManager::ConnectionSettings::WireGuard)) {
            vpn = {{QStringLiteral("uuid"), active->uuid()}, {QStringLiteral("name"), active->id()}};
        }
    }
    return {
        {QStringLiteral("running"), NetworkManager::status() != NetworkManager::Unknown},
        {QStringLiteral("networking"), NetworkManager::isNetworkingEnabled()},
        {QStringLiteral("wifi"), wifi},
        {QStringLiteral("wifiOn"), NetworkManager::isWirelessEnabled()},
        {QStringLiteral("wifiSwitch"), NetworkManager::isWirelessHardwareEnabled()},
        {QStringLiteral("driverless"), devices.isEmpty() && cardWithoutDriver()},
        {QStringLiteral("vpn"), vpn},
        {QStringLiteral("devices"), devices},
    };
}

void PcCheck::setNetworking(bool on, const QJSValue &done)
{
    run(QStringLiteral("nmcli"), {QStringLiteral("networking"), on ? QStringLiteral("on") : QStringLiteral("off")}, answerTimeout,
        [this, done](int code, const QString &) {
            if (code != 0) {
                call(done, false);
                return;
            }
            whenWifiSettles(15, done);
        });
}

void PcCheck::setWifi(bool on, const QJSValue &done)
{
    run(QStringLiteral("nmcli"), {QStringLiteral("radio"), QStringLiteral("wifi"), on ? QStringLiteral("on") : QStringLiteral("off")}, answerTimeout,
        [this, done](int code, const QString &) {
            if (code != 0) {
                call(done, false);
                return;
            }
            whenWifiSettles(15, done);
        });
}

// Wi-Fi that was just switched on looks for networks for a few seconds
// before it joins the one it knows, and checking at once would find it
// not connected.
void PcCheck::whenWifiSettles(int tries, const QJSValue &done)
{
    QTimer::singleShot(1000, this, [this, tries, done] {
        const QVariantList devices = network().value(QStringLiteral("devices")).toList();
        const bool joined = std::any_of(devices.cbegin(), devices.cend(), [](const QVariant &device) {
            return device.toMap().value(QStringLiteral("state")).toInt() == int(NetworkManager::Device::Activated);
        });
        if (joined || tries <= 0) {
            call(done, true);
        } else {
            whenWifiSettles(tries - 1, done);
        }
    });
}

void PcCheck::connectDevice(const QString &interface, const QJSValue &done)
{
    run(QStringLiteral("nmcli"),
        {QStringLiteral("-w"), QString::number(joinSeconds), QStringLiteral("device"), QStringLiteral("connect"), interface},
        (joinSeconds + 5) * 1000, [this, done](int code, const QString &) {
            call(done, code == 0);
        });
}

void PcCheck::reconnect(const QString &uuid, const QJSValue &done)
{
    run(QStringLiteral("nmcli"),
        {QStringLiteral("-w"), QString::number(joinSeconds), QStringLiteral("connection"), QStringLiteral("up"), QStringLiteral("uuid"), uuid},
        (joinSeconds + 5) * 1000, [this, done](int code, const QString &) {
            call(done, code == 0);
        });
}

void PcCheck::internet(const QStringList &dnsServers, const QJSValue &done)
{
    struct Look {
        QStringList hosts;
        QList<PcState::Answer> answers;
        int waiting = 0;
        QString portal;
    };
    auto look = std::make_shared<Look>();
    look->hosts = PcState::updateHosts(readAll(QStringLiteral("/etc/apt/sources.list.d/wildos.sources")),
                                       readAll(QStringLiteral("/var/lib/flatpak/repo/config")));
    look->answers.resize(look->hosts.size());
    look->waiting = int(look->hosts.size());

    const auto finish = [this, look, done](bool dnsServerAnswers) {
        call(done, QVariantMap{{QStringLiteral("result"), PcState::verdict(look->answers, dnsServerAnswers)}, {QStringLiteral("address"), look->portal}});
    };
    if (look->hosts.isEmpty()) {
        QTimer::singleShot(0, this, [finish] {
            finish(false);
        });
        return;
    }
    const auto answered = [this, look, dnsServers, finish] {
        if (--look->waiting > 0) {
            return;
        }
        const bool named = std::any_of(look->answers.cbegin(), look->answers.cend(), [](const PcState::Answer &a) {
            return a.found;
        });
        if (named || dnsServers.isEmpty()) {
            finish(false);
            return;
        }
        // No name was found: whether the DNS servers can be reached at all
        // says whether it is them or the whole line. 853 is DNS over TLS.
        auto left = std::make_shared<int>(int(dnsServers.size()) * 2);
        auto reached = std::make_shared<bool>(false);
        for (const QString &server : dnsServers) {
            for (const quint16 port : {quint16(53), quint16(853)}) {
                auto socket = new QTcpSocket(this);
                socket->setProxy(QNetworkProxy::NoProxy);
                const auto end = [socket, left, reached, finish](bool ok) {
                    socket->disconnect();
                    socket->abort();
                    socket->deleteLater();
                    *reached = *reached || ok;
                    if (--*left == 0) {
                        finish(*reached);
                    }
                };
                connect(socket, &QTcpSocket::connected, this, [end] {
                    end(true);
                });
                connect(socket, &QTcpSocket::errorOccurred, this, [end] {
                    end(false);
                });
                QTimer::singleShot(dnsTimeout, socket, [end] {
                    end(false);
                });
                socket->connectToHost(server, port);
            }
        }
    };

    for (int i = 0; i < look->hosts.size(); ++i) {
        const QString host = look->hosts.at(i);
        const auto ask = [this](const QString &address) {
            QNetworkRequest request{QUrl(address)};
            request.setTransferTimeout(answerTimeout);
            // Nothing about this PC goes along, not even its language.
            request.setHeader(QNetworkRequest::UserAgentHeader, QByteArrayLiteral("Mozilla/5.0"));
            request.setRawHeader("Accept-Language", "*");
            request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
            request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
            request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
            return m_web->head(request);
        };
        auto late = new QTimer(this);
        const int lookup = QHostInfo::lookupHost(host, this, [this, look, answered, ask, host, i, late](const QHostInfo &info) {
            late->stop();
            late->deleteLater();
            if (info.error() != QHostInfo::NoError || info.addresses().isEmpty()) {
                answered();
                return;
            }
            look->answers[i].found = true;
            QNetworkReply *secure = ask(QStringLiteral("https://%1/").arg(host));
            connect(secure, &QNetworkReply::sslErrors, this, [look, i](const QList<QSslError> &errors) {
                for (const QSslError &error : errors) {
                    if (error.error() == QSslError::CertificateNotYetValid || error.error() == QSslError::CertificateExpired) {
                        look->answers[i].certificateDate = true;
                    }
                }
            });
            connect(secure, &QNetworkReply::finished, this, [this, look, answered, ask, host, i, secure] {
                secure->deleteLater();
                // Any status will do: it came over a connection only the
                // real server could have made.
                if (secure->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() > 0) {
                    look->answers[i].secure = true;
                    answered();
                    return;
                }
                const QString address = QStringLiteral("http://%1/").arg(host);
                QNetworkReply *plain = ask(address);
                connect(plain, &QNetworkReply::finished, this, [look, answered, address, host, i, plain] {
                    plain->deleteLater();
                    const int status = plain->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                    if (status > 0) {
                        look->answers[i].plain = true;
                        look->answers[i].elsewhere = PcState::answeredElsewhere(status, QString::fromLatin1(plain->rawHeader("Location")), host);
                        if (look->answers[i].elsewhere && look->portal.isEmpty()) {
                            look->portal = address;
                        }
                    }
                    answered();
                });
            });
        });
        late->setSingleShot(true);
        connect(late, &QTimer::timeout, this, [late, lookup, answered] {
            QHostInfo::abortHostLookup(lookup);
            late->deleteLater();
            answered();
        });
        late->start(nameTimeout);
    }
}

void PcCheck::router(const QString &address, const QJSValue &done)
{
    run(QStringLiteral("ip"), {QStringLiteral("neigh"), QStringLiteral("show"), address}, answerTimeout, [this, done](int, const QString &output) {
        call(done, PcState::routerAnswers(output));
    });
}

void PcCheck::answers(const QString &host, int port, const QJSValue &done)
{
    auto socket = new QTcpSocket(this);
    socket->setProxy(QNetworkProxy::NoProxy);
    const auto end = [this, socket, done](bool ok) {
        socket->disconnect();
        socket->abort();
        socket->deleteLater();
        call(done, ok);
    };
    connect(socket, &QTcpSocket::connected, this, [end] {
        end(true);
    });
    connect(socket, &QTcpSocket::errorOccurred, this, [end] {
        end(false);
    });
    QTimer::singleShot(answerTimeout, socket, [end] {
        end(false);
    });
    socket->connectToHost(host, quint16(port));
}

void PcCheck::soundService(const QJSValue &done)
{
    askSound([this, done](bool ok) {
        call(done, ok);
    });
}

void PcCheck::askSound(const std::function<void(bool)> &answer)
{
    run(QStringLiteral("systemctl"),
        {QStringLiteral("--user"), QStringLiteral("is-active"), QStringLiteral("pipewire.service"), QStringLiteral("pipewire-pulse.service"),
         QStringLiteral("wireplumber.service")},
        soundTimeout, [this, answer](int, const QString &states) {
            // is-active is content with one of the three, and says nothing
            // about a server that runs but is stuck, so that one is asked.
            if (states.split(QLatin1Char('\n')).count(QStringLiteral("active")) != 3) {
                answer(false);
                return;
            }
            run(QStringLiteral("wpctl"), {QStringLiteral("status")}, soundTimeout, [answer](int asked, const QString &output) {
                // wpctl lists its own session manager among the clients.
                answer(asked == 0 && output.contains(QLatin1String("WirePlumber")));
            });
        });
}

void PcCheck::restartSound(const QJSValue &done)
{
    const QStringList units{QStringLiteral("pipewire.service"), QStringLiteral("pipewire-pulse.service"), QStringLiteral("wireplumber.service")};
    // One that crashed several times in a row is not started again until its
    // failures are forgotten.
    run(QStringLiteral("systemctl"), QStringList{QStringLiteral("--user"), QStringLiteral("reset-failed")} + units, soundTimeout,
        [this, units, done](int, const QString &) {
            run(QStringLiteral("systemctl"), QStringList{QStringLiteral("--user"), QStringLiteral("restart")} + units, 30000,
                [this, done](int, const QString &) {
                    whenSoundAnswers(10, done);
                });
        });
}

// A service that was started says so before it answers anyone.
void PcCheck::whenSoundAnswers(int tries, const QJSValue &done)
{
    QTimer::singleShot(1000, this, [this, tries, done] {
        askSound([this, tries, done](bool ok) {
            if (ok || tries <= 0) {
                call(done, ok);
            } else {
                whenSoundAnswers(tries - 1, done);
            }
        });
    });
}

bool PcCheck::hasSoundCard() const
{
    const QString cards = readAll(QStringLiteral("/proc/asound/cards"));
    return !cards.isEmpty() && !cards.contains(QLatin1String("no soundcards"));
}

void PcCheck::playTestSound(const QJSValue &done)
{
    QString file;
    for (const QString &theme : {QStringLiteral("wildos"), QStringLiteral("ocean")}) {
        if (file.isEmpty()) {
            file = QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("sounds/%1/stereo/message-new-instant.oga").arg(theme));
        }
    }
    run(QStringLiteral("pw-play"), {file}, 10000, [this, done](int code, const QString &) {
        call(done, code == 0);
    });
}

QVariantMap PcCheck::packages() const
{
    const QString dpkg = QStringLiteral("/var/lib/dpkg/");
    const auto found = PcState::packages(dpkg + QStringLiteral("status"), dpkg + QStringLiteral("updates"));
    QList<quint64> inodes;
    for (const QString &name : {QStringLiteral("lock-frontend"), QStringLiteral("lock")}) {
        struct stat info;
        if (stat(QFile::encodeName(dpkg + name).constData(), &info) == 0) {
            inodes.append(info.st_ino);
        }
    }
    return {
        {QStringLiteral("locked"), PcState::locked(readAll(QStringLiteral("/proc/locks")), inodes)},
        {QStringLiteral("interrupted"), found.interrupted()},
        {QStringLiteral("held"), found.held},
        {QStringLiteral("keptAway"), QFile::exists(goBackHold)},
    };
}

void PcCheck::complete(const QJSValue &done)
{
    // Simulating takes no lock, so it works without a password and beside
    // an install.
    run(QStringLiteral("apt-get"), {QStringLiteral("-s"), QStringLiteral("check")}, 30000, [this, done](int code, const QString &) {
        call(done, code != 100);
    });
}

QVariantList PcCheck::lowSpace() const
{
    QVariantList low;
    const auto look = [&low](const QString &path, qint64 needed, bool startup) {
        const QStorageInfo drive(path);
        if (drive.isValid() && drive.isReady() && drive.bytesTotal() > 0 && drive.bytesAvailable() < needed) {
            low.append(QVariantMap{{QStringLiteral("startup"), startup}, {QStringLiteral("free"), drive.bytesAvailable()}});
        }
    };
    look(QStringLiteral("/"), systemRoom, false);
    // Only when it is a partition of its own; otherwise it is the same room.
    if (QStorageInfo(QStringLiteral("/boot")).rootPath() == QLatin1String("/boot")) {
        look(QStringLiteral("/boot"), startupRoom, true);
    }
    return low;
}

void PcCheck::repairPackages(const QJSValue &done)
{
    // No parent: closing Settings would otherwise end pkexec half way, and
    // wait for it as it did.
    auto process = new QProcess;
    connect(process, &QProcess::finished, this, [this, process, done](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        const bool finished = status == QProcess::NormalExit;
        if (finished && (code == 126 || code == 127)) {
            call(done, QStringLiteral("cancelled"));
            return;
        }
        if (!finished || code != 0) {
            qWarning().noquote() << "settings-update-repair:" << process->readAllStandardError().trimmed();
        }
        call(done, finished && code == 0 ? QStringLiteral("done") : QStringLiteral("failed"));
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
            call(done, QStringLiteral("failed"));
        }
    });
    process->start(QStringLiteral("pkexec"), {repairHelper});
}
