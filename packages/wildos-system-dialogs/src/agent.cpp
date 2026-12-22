#include "agent.h"

#include "session.h"

#include <PolkitQt1/Subject>

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>

#include <cerrno>
#include <grp.h>
#include <pwd.h>
#include <signal.h>
#include <unistd.h>

namespace
{
const QString objectPath = QStringLiteral("/org/wildos/PolicyKit1/AuthenticationAgent");
constexpr int triesBeforeWait = 3;
constexpr int triesBeforeNo = 6;
constexpr int waitLength = 30;
// pam_unix waits two seconds, give or take a quarter, before a wrong
// password fails; a failure well inside that never reached it.
constexpr int quickFailureMs = 1000;
constexpr int brokenRunsBeforeStop = 3;

QString fullNameOf(const passwd *pw)
{
    const QString gecos = QString::fromLocal8Bit(pw->pw_gecos).section(QLatin1Char(','), 0, 0).trimmed();
    return gecos.isEmpty() ? QString::fromLocal8Bit(pw->pw_name) : gecos;
}
}

Agent::Agent(QObject *parent)
    : PolkitQt1::Agent::Listener(parent)
{
    m_wait.setInterval(1000);
    connect(&m_wait, &QTimer::timeout, this, [this] {
        if (--m_waitSeconds <= 0) {
            m_waitSeconds = 0;
            m_wait.stop();
            m_error.clear();
        }
        Q_EMIT stateChanged();
    });
    m_retry.setSingleShot(true);
    m_retry.setInterval(5000);
    connect(&m_retry, &QTimer::timeout, this, &Agent::start);
    // polkit's agent library registers again by itself when polkitd comes
    // back, but every request it was holding went with the old one.
    m_polkitWatcher.setConnection(QDBusConnection::systemBus());
    m_polkitWatcher.addWatchedService(QStringLiteral("org.freedesktop.PolicyKit1"));
    m_polkitWatcher.setWatchMode(QDBusServiceWatcher::WatchForOwnerChange);
    connect(&m_polkitWatcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this](const QString &, const QString &oldOwner, const QString &) {
        if (!oldOwner.isEmpty()) {
            polkitGone();
        }
    });
}

Agent::~Agent()
{
    if (m_active && m_request.result) {
        m_request.result->setCompleted();
    }
}

void Agent::start()
{
    bool registered = false;
    // The rig has no logind; it names the one process to answer for.
    const qint64 processPid = qEnvironmentVariableIntValue("WILDOS_POLKIT_PROCESS");
    if (processPid > 0) {
        registered = registerListener(PolkitQt1::UnixProcessSubject(processPid), objectPath);
    } else {
        const QString id = SessionInfo::id();
        registered = id.isEmpty() ? registerListener(PolkitQt1::UnixSessionSubject(getpid()), objectPath)
                                  : registerListener(PolkitQt1::UnixSessionSubject(id), objectPath);
    }
    if (!registered) {
        qWarning("wildos-dialogs: polkit did not accept the permission prompt yet, trying again");
        m_retry.start();
        return;
    }
    // Tells pam_wildos_phone that this session's prompt answers its
    // question. A prompt from before phone approvals were installed, still
    // running until the next sign-in, would show the question as a text box
    // and never reach the fingerprint reader.
    QFile marker(QStringLiteral("/run/user/%1/wildos-phone-prompts").arg(getuid()));
    if (marker.open(QIODevice::WriteOnly)) {
        marker.close();
    }
}

void Agent::initiateAuthentication(const QString &actionId, const QString &message, const QString &, const PolkitQt1::Details &details,
                                   const QString &cookie, const PolkitQt1::Identity::List &identities, PolkitQt1::Agent::AsyncResult *result)
{
    Request request;
    request.actionId = actionId;
    // Policy files are in English; tools/i18n.py gathers their messages here.
    // Another program's is found under no such name and stays as it came.
    request.message = QCoreApplication::translate("PolicyMessage", message.simplified().toUtf8().constData());
    if (request.message == message.simplified()) {
        request.message = message;
    }
    for (const QString &key : details.keys()) {
        request.details.insert(key, details.lookup(key));
    }
    if (qEnvironmentVariableIsSet("WILDOS_DIALOGS_DEBUG")) {
        qInfo() << "wildos-dialogs: request" << actionId << request.details;
    }
    request.cookie = cookie;
    request.identities = identities;
    request.result = result;
    if (m_active) {
        m_queue.enqueue(request);
    } else {
        begin(request);
    }
}

bool Agent::initiateAuthenticationFinish()
{
    return true;
}

// polkit-qt does not say which request polkit called off. With one
// showing and none waiting it is that one. Otherwise it is the ones whose
// app has gone; failing that, all of them are closed, since a request
// polkit no longer holds turns down every password and the apps can ask
// again.
void Agent::cancelAuthentication()
{
    if (m_queue.isEmpty()) {
        cancel();
        return;
    }
    const bool activeGone = m_active && askerGone(m_request);
    const qsizetype waiting = m_queue.size();
    completeQueued(&Agent::askerGone);
    if (activeGone) {
        cancel();
    } else if (m_queue.size() == waiting) {
        completeQueued([](const Request &) { return true; });
        cancel();
    }
}

void Agent::completeQueued(const std::function<bool(const Request &)> &which)
{
    QQueue<Request> keep;
    while (!m_queue.isEmpty()) {
        Request request = m_queue.dequeue();
        if (which(request)) {
            if (request.result) {
                request.result->setCompleted();
            }
        } else {
            keep.enqueue(request);
        }
    }
    m_queue = keep;
}

// The program that asked polkit, or failing that the one it asked for, has
// exited. A process of another account still answers kill() with EPERM.
bool Agent::askerGone(const Request &request)
{
    QString pid = request.details.value(QStringLiteral("polkit.caller-pid"));
    if (pid.isEmpty()) {
        pid = request.details.value(QStringLiteral("polkit.subject-pid"));
    }
    bool ok = false;
    const int number = pid.toInt(&ok);
    return ok && number > 0 && ::kill(number, 0) != 0 && errno == ESRCH;
}

void Agent::polkitGone()
{
    completeQueued([](const Request &) { return true; });
    if (m_active && !m_demo) {
        if (m_request.result) {
            m_request.result->setCompleted();
        }
        finish();
    }
}

void Agent::begin(const Request &request)
{
    m_request = request;
    m_cancelled = false;
    m_failures = 0;
    m_quickFailures = 0;
    m_brokenRuns = 0;
    m_hasPending = false;
    m_pending.clear();
    m_waitSeconds = 0;
    m_wait.stop();
    m_error.clear();
    m_busy = false;
    m_trust = QStringLiteral("checking");
    m_verdict = {};
    m_verdict.purpose = Verifier::purposeOf(request.actionId, request.details.value(QStringLiteral("program")));
    // Until the check is done the prompt would otherwise read "Allow  to
    // make changes".
    m_verdict.appName = Verifier::quickName(request.actionId, request.details, &m_verdict.iconName);
    ++m_serial;
    Q_EMIT serialChanged();

    // Groups (the sudo group, for "an administrator") stand for their
    // members; the person signed in comes first when they are one.
    m_people.clear();
    const auto add = [this](const passwd *pw) {
        if (!pw) {
            return;
        }
        for (const Person &known : std::as_const(m_people)) {
            if (known.uid == pw->pw_uid) {
                return;
            }
        }
        m_people.append({uint(pw->pw_uid), QString::fromLocal8Bit(pw->pw_name), fullNameOf(pw)});
    };
    for (const PolkitQt1::Identity &identity : std::as_const(request.identities)) {
        const QString text = identity.toString();
        if (text.startsWith(QLatin1String("unix-user:"))) {
            const QByteArray who = text.mid(10).toLocal8Bit();
            bool numeric = false;
            const uint uid = QString::fromLocal8Bit(who).toUInt(&numeric);
            add(numeric ? getpwuid(uid) : getpwnam(who.constData()));
        } else if (text.startsWith(QLatin1String("unix-group:"))) {
            const QByteArray name = text.mid(11).toLocal8Bit();
            bool numeric = false;
            const uint gid = QString::fromLocal8Bit(name).toUInt(&numeric);
            const group *gr = numeric ? getgrgid(gid) : getgrnam(name.constData());
            if (!gr) {
                continue;
            }
            const gid_t groupId = gr->gr_gid;
            QList<QByteArray> members;
            for (char **member = gr->gr_mem; member && *member; ++member) {
                members << QByteArray(*member);
            }
            for (const QByteArray &member : std::as_const(members)) {
                add(getpwnam(member.constData()));
            }
            setpwent();
            while (const passwd *pw = getpwent()) {
                if (pw->pw_gid == groupId && pw->pw_uid >= 1000 && pw->pw_uid < 60000) {
                    add(pw);
                }
            }
            endpwent();
        }
    }
    const uint me = getuid();
    for (int i = 0; i < m_people.size(); ++i) {
        if (m_people.at(i).uid == me) {
            m_people.move(i, 0);
            break;
        }
    }
    m_person = 0;

    m_active = true;
    Q_EMIT requestChanged();
    Q_EMIT personChanged();
    Q_EMIT stateChanged();
    Q_EMIT activeChanged();

    const int serial = m_serial;
    QPointer<Agent> self(this);
    QThread *thread = QThread::create([self, serial, actionId = request.actionId, message = request.message, details = request.details] {
        const Verdict verdict = Verifier::check(actionId, message, details);
        QMetaObject::invokeMethod(qApp, [self, serial, verdict] {
            if (!self || self->m_serial != serial || !self->m_active) {
                return;
            }
            self->m_verdict = verdict;
            self->m_trust = verdict.verified ? QStringLiteral("verified") : QStringLiteral("unverified");
            Q_EMIT self->requestChanged();
        });
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();

    m_info.clear();
    m_autoFinger = true;
    checkFingerprint();
    checkPassword();
}

// Whether the person chosen has a password, and only then the sessions that
// need no Yes of their own (see agent.h).
void Agent::checkPassword()
{
    dropSession();
    dropPhoneSession();
    m_password = Password::Checking;
    Q_EMIT personChanged();
    if (m_people.isEmpty()) {
        startSession();
        return;
    }
    const uint uid = m_people.at(m_person).uid;
    QDBusMessage get = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.Accounts"), QStringLiteral("/org/freedesktop/Accounts/User%1").arg(uid),
                                                      QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
    get << QStringLiteral("org.freedesktop.Accounts.User") << QStringLiteral("PasswordMode");
    auto watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(get, 5000), this);
    const int serial = m_serial;
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, serial, uid] {
        watcher->deleteLater();
        if (!m_active || serial != m_serial || m_person >= m_people.size() || m_people.at(m_person).uid != uid) {
            return;
        }
        const QDBusPendingReply<QDBusVariant> mode = *watcher;
        // act_user_get_password_mode: 0 a password, 1 one chosen at the next
        // sign-in, 2 none.
        m_password = mode.isError() ? Password::Unknown : mode.value().variant().toInt() == 2 ? Password::None : Password::Set;
        if (m_password == Password::None) {
            m_hasPending = false;
            m_pending.clear();
            m_busy = false;
            Q_EMIT stateChanged();
        }
        Q_EMIT personChanged();
        // Holds back by itself unless there is a password, or one was typed.
        startSession();
        if (m_password == Password::Set) {
            startPhoneSession();
        }
    });
}

namespace
{
// pam_wildos_phone's question, word for word.
const QString PhoneQuestion = QStringLiteral("Approve on your phone? Type y, or press Enter to use your password:");

bool isPhoneQuestion(const QString &text)
{
    return text.trimmed() == PhoneQuestion;
}

// A phone key in the system's approvers list for this account.
bool phoneApproves(uint uid)
{
    const QDir dir(QStringLiteral("/etc/wildos/link-approvers/%1").arg(uid));
    return QFile::exists(QStringLiteral("/usr/libexec/wildos/wildos-link-approve")) && !dir.entryList({QStringLiteral("*.pub")}, QDir::Files).isEmpty();
}
}

void Agent::startSession()
{
    dropSession();
    // Yes sets m_hasPending first, so without it this is a session starting
    // by itself, which only a person with a password may have.
    if (!m_people.isEmpty() && m_password != Password::Set && !m_hasPending) {
        return;
    }
    m_prompted = false;
    m_listening = false;
    m_answered = false;
    m_sessionMessage.clear();
    m_fingerEnd = FingerEnd::None;
    if (m_people.isEmpty()) {
        setError(tr("No account on this computer can allow this."));
        return;
    }
    const Person &who = m_people.at(m_person);
    m_session = new PolkitQt1::Agent::Session(PolkitQt1::UnixUserIdentity(who.uid), m_request.cookie, m_request.result, this);
    connect(m_session, &PolkitQt1::Agent::Session::request, this, [this](const QString &text, bool echo) {
        // The phone has its own session; this one goes straight on to the
        // password or finger.
        if (isPhoneQuestion(text)) {
            m_session->setResponse(QString());
            return;
        }
        m_prompted = true;
        m_promptEcho = echo;
        m_brokenRuns = 0;
        if (m_hasPending) {
            m_hasPending = false;
            answer(m_pending);
            m_pending.clear();
        } else {
            listen();
        }
    });
    connect(m_session, &PolkitQt1::Agent::Session::completed, this, &Agent::onCompleted);
    connect(m_session, &PolkitQt1::Agent::Session::showError, this, [this](const QString &text) {
        onMessage(text.trimmed(), true);
    });
    connect(m_session, &PolkitQt1::Agent::Session::showInfo, this, [this](const QString &text) {
        onMessage(text.trimmed(), false);
    });
    m_session->initiate();
}

// The phone's session: answers "y", then waits for the phone. Only for
// you, as the phone can only speak for its own account.
void Agent::startPhoneSession()
{
    dropPhoneSession();
    if (m_demo || m_people.isEmpty() || m_people.at(m_person).uid != getuid() || !phoneApproves(getuid())) {
        return;
    }
    m_phoneSession = new PolkitQt1::Agent::Session(PolkitQt1::UnixUserIdentity(getuid()), m_request.cookie, nullptr, this);
    connect(m_phoneSession, &PolkitQt1::Agent::Session::request, this, [this](const QString &text, bool) {
        if (!isPhoneQuestion(text)) {
            // The phone module stepped aside (not in reach): this session
            // has nothing more to offer.
            dropPhoneSession();
            return;
        }
        m_phoneWaiting = true;
        m_phoneSession->setResponse(QStringLiteral("y"));
        if (m_error.isEmpty()) {
            m_info = fingerprint() ? tr("Approve on your phone, touch the fingerprint reader, or type your password.")
                                   : tr("Approve on your phone, or type your password.");
        }
        Q_EMIT stateChanged();
    });
    connect(m_phoneSession, &PolkitQt1::Agent::Session::showError, this, [this](const QString &text) {
        if (text.trimmed() == QLatin1String("Not approved on your phone.")) {
            m_error = tr("Not approved on your phone. You can still type your password.");
            m_info.clear();
            Q_EMIT stateChanged();
        }
    });
    connect(m_phoneSession, &PolkitQt1::Agent::Session::completed, this, [this](bool gained) {
        const bool wasWaiting = m_phoneWaiting;
        dropPhoneSession();
        if (gained && m_active) {
            if (m_request.result) {
                m_request.result->setCompleted();
            }
            finish();
            return;
        }
        if (wasWaiting && m_info.startsWith(tr("Approve on your phone"))) {
            m_info.clear();
            Q_EMIT stateChanged();
        }
    });
    m_phoneSession->initiate();
}

void Agent::dropPhoneSession()
{
    m_phoneWaiting = false;
    if (m_phoneSession) {
        m_phoneSession->disconnect(this);
        m_phoneSession->deleteLater();
        m_phoneSession = nullptr;
    }
}

// Deleting the session sends its helper SIGTERM (polkit's finalize), and
// with it goes a pam_fprintd still waiting for a finger; fprintd releases
// the reader when the helper's bus connection closes.
void Agent::dropSession()
{
    if (m_session) {
        m_session->disconnect(this);
        m_session->deleteLater();
        m_session = nullptr;
    }
}

// Answers polkit's password question with an empty password, which the
// wildos-fingerprint PAM profile takes as "use my finger", while leaving
// the field free to type in.
void Agent::listen()
{
    if (!m_session || !m_prompted || m_promptEcho || !m_autoFinger || !fingerprint() || m_busy || m_hasPending || m_waitSeconds > 0 || m_demo) {
        return;
    }
    m_prompted = false;
    m_listening = true;
    m_fingerEnd = FingerEnd::None;
    m_listenClock.start();
    m_info = tr("Touch the fingerprint reader, or type your password.");
    m_session->setResponse(QString());
    Q_EMIT stateChanged();
}

// A fresh session for a typed password; the one waiting on the reader goes.
void Agent::stopListening()
{
    m_autoFinger = false;
    if (!m_listening) {
        return;
    }
    m_info.clear();
    m_error.clear();
    startSession();
    Q_EMIT stateChanged();
}

void Agent::typing()
{
    if (m_active && !m_demo) {
        stopListening();
    }
}

void Agent::setError(const QString &text)
{
    m_error = text;
    m_info.clear();
    Q_EMIT stateChanged();
}

// Settings > Accounts > Sign-in options keeps the list of added keys
// readable by everyone (it holds names, never secrets), beside the file
// pam_u2f reads.
bool Agent::securityKey() const
{
    if (withoutPassword() || m_person < 0 || m_person >= m_people.size()) {
        return false;
    }
    QFile file(QStringLiteral("/etc/wildos/security-keys/keys.json"));
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QString login = m_people.at(m_person).login;
    const QJsonArray keys = QJsonDocument::fromJson(file.readAll()).object().value(QLatin1String("keys")).toArray();
    for (const QJsonValue &key : keys) {
        if (key.toObject().value(QLatin1String("user")).toString() == login) {
            return true;
        }
    }
    return false;
}

// wildos-pin keeps how many digits a PIN has where anyone can see it (for
// signing in as the last digit goes in), so that is also how the prompt
// knows there is one.
bool Agent::pin() const
{
    if (withoutPassword() || m_person < 0 || m_person >= m_people.size()) {
        return false;
    }
    const QString login = m_people.at(m_person).login;
    return !login.isEmpty() && !login.contains(QLatin1Char('/'))
        && QFile::exists(QStringLiteral("/var/lib/wildos/pin/%1.length").arg(login));
}

// pam_fprintd speaks for the reader: "Place your right index finger on the
// fingerprint reader", "Swipe ... across", "Failed to match fingerprint",
// "Verification timed out". Its asks are instructions, not errors, and its
// words are fprintd's.
void Agent::onMessage(const QString &text, bool error)
{
    // pam_u2f's cue, while it waits for the key to be touched.
    if (!error && text.contains(QLatin1String("touch the device"), Qt::CaseInsensitive)) {
        m_error.clear();
        m_info = tr("Touch your security key.");
        Q_EMIT stateChanged();
        return;
    }
    if (!text.contains(QLatin1String("finger"), Qt::CaseInsensitive) && !text.contains(QLatin1String("Verification"))) {
        if (!text.contains(QLatin1String("Authentication failure"), Qt::CaseInsensitive)) {
            m_sessionMessage = text;
        }
        setError(text);
        return;
    }
    const bool swipe = text.contains(QLatin1String("swipe"), Qt::CaseInsensitive);
    if (text.contains(QLatin1String("timed out"), Qt::CaseInsensitive)) {
        m_fingerEnd = FingerEnd::TimedOut;
        m_error = tr("No finger was read in time. Type your password, or leave it empty and try again.");
        m_info.clear();
    } else if (text.contains(QLatin1String("match"), Qt::CaseInsensitive)) {
        m_fingerEnd = FingerEnd::NoMatch;
        m_error = tr("That fingerprint wasn't recognised. Try again.");
        m_info.clear();
    } else if (!error) {
        // After a finger that didn't match, pam_fprintd asks again at once;
        // the mismatch stays on screen until the next touch.
        m_info = m_listening ? (swipe ? tr("Swipe your finger across the fingerprint reader, or type your password.")
                                      : tr("Touch the fingerprint reader, or type your password."))
            : swipe ? tr("Swipe your finger across the fingerprint reader.")
                    : tr("Touch the fingerprint reader.");
    } else {
        // The reader gave up (unplugged, or no touch in time).
        m_fingerEnd = FingerEnd::Broken;
        m_error = tr("The fingerprint reader didn't answer. Type your password instead.");
        m_info.clear();
    }
    Q_EMIT stateChanged();
}

// Only your own fingers can be looked up: fprintd asks polkit before it
// tells anyone about another account's. A person chosen from the list who
// is not you just types their password. Adding or removing a finger is
// asked for while Settings holds the reader, so a finger can't answer that
// one.
// Settings > Accounts > Sign-in options' "Admin prompts" switch, the admin=
// line fingerprint-turn also reads. Off, the PAM side turns the empty
// password down, so listening for a finger would only cost a failed try.
static bool fingerprintForAdmin()
{
    QFile conf(QStringLiteral("/etc/wildos/fingerprint.conf"));
    if (!conf.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return true;
    }
    bool on = true;
    while (!conf.atEnd()) {
        const QByteArray line = conf.readLine().trimmed();
        const qsizetype equals = line.indexOf('=');
        if (equals > 0 && line.left(equals).trimmed() == "admin") {
            on = line.mid(equals + 1).trimmed() != "off";
        }
    }
    return on;
}

void Agent::checkFingerprint()
{
    m_fingerprint = false;
    Q_EMIT personChanged();
    if (m_request.actionId.startsWith(QLatin1String("net.reactivated.fprint.")) || !fingerprintForAdmin()) {
        return;
    }
    const QString service = QStringLiteral("net.reactivated.Fprint");
    const QDBusMessage manager = QDBusMessage::createMethodCall(service, QStringLiteral("/net/reactivated/Fprint/Manager"),
                                                                QStringLiteral("net.reactivated.Fprint.Manager"), QStringLiteral("GetDefaultDevice"));
    auto watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(manager, 5000), this);
    const int serial = m_serial;
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, service, serial] {
        watcher->deleteLater();
        const QDBusPendingReply<QDBusObjectPath> device = *watcher;
        if (device.isError() || serial != m_serial) {
            return;
        }
        QDBusMessage list = QDBusMessage::createMethodCall(service, device.value().path(), QStringLiteral("net.reactivated.Fprint.Device"),
                                                          QStringLiteral("ListEnrolledFingers"));
        list << QString();
        auto listed = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(list, 5000), this);
        connect(listed, &QDBusPendingCallWatcher::finished, this, [this, listed, serial] {
            listed->deleteLater();
            const QDBusPendingReply<QStringList> fingers = *listed;
            if (serial == m_serial && !fingers.isError() && !fingers.value().isEmpty()) {
                m_fingerprint = true;
                Q_EMIT personChanged();
                // Polkit may have asked for the password already.
                listen();
            }
        });
    });
}

void Agent::onCompleted(bool gained)
{
    if (!m_active) {
        return;
    }
    if (gained || m_cancelled) {
        if (m_request.result) {
            m_request.result->setCompleted();
        }
        finish();
        return;
    }
    // A finger nobody was asked for is not a wrong password. No touch in
    // time: listen again, unless the reader gave that answer at once,
    // which would only spin. Fingers that didn't match after
    // pam_fprintd's own tries, or a reader that failed: the password, or
    // an empty one with Yes to try again.
    if (m_listening) {
        m_listening = false;
        m_info.clear();
        if (m_fingerEnd == FingerEnd::TimedOut && m_listenClock.elapsed() >= 5000) {
            m_error.clear();
        } else {
            m_autoFinger = false;
            if (m_fingerEnd == FingerEnd::NoMatch) {
                m_error = tr("That fingerprint wasn't recognised. Type your password, or leave it empty and select Yes to try again.");
            } else if (m_fingerEnd == FingerEnd::TimedOut) {
                m_error = tr("The fingerprint reader didn't answer. Type your password instead.");
            }
        }
        Q_EMIT stateChanged();
        startSession();
        return;
    }
    m_info.clear();
    if (!m_answered) {
        // The helper ended before it was given anything: polkit's side
        // failed, not the person. Started again a few times, then left for
        // the next Yes, with any password already typed kept for it.
        ++m_brokenRuns;
        m_error = !m_sessionMessage.isEmpty() ? m_sessionMessage : tr("Wild OS couldn't check passwords just now. Select Yes to try again.");
        dropSession();
        if (m_brokenRuns < brokenRunsBeforeStop) {
            const int serial = m_serial;
            QTimer::singleShot(1000, this, [this, serial] {
                if (m_active && serial == m_serial && !m_session) {
                    startSession();
                }
            });
        } else {
            m_busy = false;
            m_hasPending = false;
            m_pending.clear();
        }
        Q_EMIT stateChanged();
        return;
    }
    m_busy = false;
    m_hasPending = false;
    if (!m_answeredEmpty && m_answeredClock.elapsed() < quickFailureMs) {
        // Not the password (see agent.h). An app that has gone needs no
        // answer; otherwise the next try runs on a fresh helper, and a
        // second one like it means polkit has let the request go.
        if (askerGone(m_request)) {
            if (m_request.result) {
                m_request.result->setCompleted();
            }
            finish();
            return;
        }
        ++m_quickFailures;
        if (!m_sessionMessage.isEmpty()) {
            m_error = m_sessionMessage;
        } else if (m_quickFailures >= 2) {
            m_error = tr("This request can't be approved any more, whatever the password. Select No, then try again in the app that asked.");
        } else {
            m_error = tr("Wild OS couldn't check that password, so it wasn't counted as wrong. Try again.");
        }
        Q_EMIT stateChanged();
        startSession();
        return;
    }
    m_quickFailures = 0;
    if (m_password == Password::None) {
        // Turned down without a password, so there is one after all: added
        // or locked since the prompt opened. Asked for from here on.
        m_password = Password::Set;
        Q_EMIT personChanged();
        setError(!m_sessionMessage.isEmpty() ? m_sessionMessage : tr("This account has a password now. Type it to go on."));
        startSession();
        return;
    }
    ++m_failures;
    if (m_failures >= triesBeforeNo) {
        if (m_request.result) {
            m_request.result->setCompleted();
        }
        finish();
        return;
    }
    if (m_failures % triesBeforeWait == 0) {
        m_waitSeconds = waitLength;
        m_error = tr("Too many wrong tries.");
        m_wait.start();
    } else if (!m_sessionMessage.isEmpty()) {
        m_error = m_sessionMessage;
    } else {
        m_error = tr("That password isn't right. Try again.");
    }
    Q_EMIT stateChanged();
    // Polkit's helper answers once per session, so another try needs a
    // fresh one.
    startSession();
}

void Agent::finish()
{
    dropSession();
    dropPhoneSession();
    m_listening = false;
    m_autoFinger = false;
    m_wait.stop();
    m_active = false;
    m_busy = false;
    m_hasPending = false;
    m_pending.clear();
    m_request = {};
    Q_EMIT stateChanged();
    Q_EMIT activeChanged();
    if (!m_queue.isEmpty()) {
        QTimer::singleShot(300, this, [this] {
            // One whose app went while it waited would only be refused.
            completeQueued(&Agent::askerGone);
            if (!m_active && !m_queue.isEmpty()) {
                begin(m_queue.dequeue());
            }
        });
    }
}

void Agent::choose(int index)
{
    if (index < 0 || index >= m_people.size() || index == m_person) {
        return;
    }
    m_person = index;
    m_failures = 0;
    m_busy = false;
    m_hasPending = false;
    m_pending.clear();
    m_error.clear();
    m_info.clear();
    Q_EMIT personChanged();
    Q_EMIT stateChanged();
    if (!m_demo) {
        checkPassword();
    }
}

void Agent::submit(const QString &password)
{
    if (!m_active || m_waitSeconds > 0 || m_busy) {
        return;
    }
    // Yes for a person without a password sends nothing. Text means it was
    // typed for something else.
    if (withoutPassword() && !password.isEmpty()) {
        return;
    }
    if (m_demo) {
        if (password == QLatin1String("wrong")) {
            ++m_failures;
            m_error = tr("That password isn't right. Try again.");
            Q_EMIT stateChanged();
        } else {
            m_active = false;
            Q_EMIT activeChanged();
        }
        return;
    }
    // The finger is already being listened for; a typed password takes
    // over from it.
    if (m_listening) {
        if (password.isEmpty()) {
            return;
        }
        stopListening();
    }
    m_busy = true;
    m_error.clear();
    m_info.clear();
    Q_EMIT stateChanged();
    if (m_password == Password::Checking) {
        // Text typed before it is known that there is a password to check:
        // for a person without one it would approve, so it waits.
        m_pending = password;
        m_hasPending = true;
        return;
    }
    if (m_session && m_prompted) {
        answer(password);
    } else {
        m_pending = password;
        m_hasPending = true;
        // A helper that failed on its own was left for this Yes.
        if (!m_session) {
            m_brokenRuns = 0;
            startSession();
            if (!m_session) {
                m_busy = false;
                m_hasPending = false;
                m_pending.clear();
                Q_EMIT stateChanged();
            }
        }
    }
}

void Agent::answer(const QString &password)
{
    m_prompted = false;
    m_answered = true;
    m_answeredEmpty = password.isEmpty();
    m_answeredClock.start();
    m_session->setResponse(password);
}

void Agent::cancel()
{
    if (!m_active) {
        return;
    }
    if (m_demo) {
        m_active = false;
        Q_EMIT activeChanged();
        return;
    }
    m_cancelled = true;
    if (m_session) {
        m_session->cancel();
    }
    // The session normally reports back from cancel(); when it was never
    // started there is nothing to report.
    if (m_active) {
        if (m_request.result) {
            m_request.result->setCompleted();
        }
        finish();
    }
}

QVariantList Agent::details() const
{
    QVariantList list;
    const auto add = [&list](const QString &label, const QString &value) {
        if (!value.isEmpty()) {
            list.append(QVariantMap{{QStringLiteral("label"), label}, {QStringLiteral("value"), value}});
        }
    };
    add(tr("Action"), m_request.actionId);
    const QString commandLine = !m_verdict.commandLine.isEmpty() ? m_verdict.commandLine : m_request.details.value(QStringLiteral("command_line"));
    add(tr("Program"), !commandLine.isEmpty() ? commandLine : m_verdict.program);
    const QString pid = m_request.details.value(QStringLiteral("polkit.subject-pid"));
    add(tr("Asked by"), m_verdict.caller.isEmpty() ? QString() : pid.isEmpty() ? m_verdict.caller : tr("%1 (process %2)").arg(m_verdict.caller, pid));
    add(tr("Package"), m_verdict.package.isEmpty() ? QString() : m_verdict.origin.isEmpty() ? m_verdict.package : tr("%1, from %2").arg(m_verdict.package, m_verdict.origin));
    add(tr("Publisher"), m_verdict.vendor);
    return list;
}

QVariantList Agent::people() const
{
    QVariantList list;
    for (const Person &who : m_people) {
        list.append(QVariantMap{{QStringLiteral("text"), who.fullName}, {QStringLiteral("value"), who.login}});
    }
    return list;
}

bool Agent::forSelf() const
{
    return m_person < m_people.size() && m_people.at(m_person).uid == getuid();
}

void Agent::demo(const QString &kind)
{
    m_demo = true;
    m_request = {};
    m_request.actionId = kind == QLatin1String("unverified") ? QStringLiteral("org.freedesktop.policykit.exec") : QStringLiteral("org.freedesktop.packagekit.system-update");
    if (kind == QLatin1String("unverified")) {
        m_request.details.insert(QStringLiteral("command_line"), QStringLiteral("/home/alex/Downloads/printer-setup.sh --install"));
        m_request.details.insert(QStringLiteral("polkit.subject-pid"), QStringLiteral("4182"));
        m_verdict.appName = QStringLiteral("printer-setup.sh");
        m_verdict.iconName = QStringLiteral("application-x-shellscript");
        m_verdict.purpose = QStringLiteral("Wants to run printer-setup.sh as administrator, with full access to this computer.");
        m_verdict.why = QStringLiteral("The script isn't part of Wild OS.");
        m_verdict.caller = QStringLiteral("/usr/bin/bash");
        m_trust = QStringLiteral("unverified");
    } else {
        m_request.details.insert(QStringLiteral("polkit.subject-pid"), QStringLiteral("2214"));
        m_verdict.appName = QStringLiteral("Updates");
        m_verdict.iconName = QStringLiteral("wildos-updates");
        m_verdict.purpose = QStringLiteral("Wants to install a security update for the system.");
        m_verdict.caller = QStringLiteral("/usr/bin/wildos-settings");
        m_verdict.package = QStringLiteral("wildos-settings");
        m_verdict.origin = QStringLiteral("Wild OS");
        m_verdict.vendor = QStringLiteral("The PackageKit Project");
        m_trust = QStringLiteral("verified");
    }
    m_people = {{uint(getuid()), QStringLiteral("alex"), QStringLiteral("Alex")}};
    if (kind == QLatin1String("admins")) {
        m_people = {{60001, QStringLiteral("sam"), QStringLiteral("Sam Carter")}, {60002, QStringLiteral("jo"), QStringLiteral("Jo Carter")}};
    }
    m_person = 0;
    m_password = kind == QLatin1String("nopassword") ? Password::None : Password::Set;
    m_error = kind == QLatin1String("wrong") ? tr("That password isn't right. Try again.") : QString();
    m_waitSeconds = 0;
    m_active = true;
    ++m_serial;
    Q_EMIT serialChanged();
    Q_EMIT requestChanged();
    Q_EMIT personChanged();
    Q_EMIT stateChanged();
    Q_EMIT activeChanged();
}
