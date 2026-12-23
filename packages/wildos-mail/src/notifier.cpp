#include "notifier.h"

#include <algorithm>
#include <memory>

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>

#include "composer.h"
#include "mailengine.h"
#include "messageview.h"

namespace
{
const QString service = QStringLiteral("org.freedesktop.Notifications");
const QString path = QStringLiteral("/org/freedesktop/Notifications");
// NotificationClosed's reason for a pop-up that timed out. It is still in
// the notification list, where it can be clicked later.
constexpr uint closedExpired = 1;

// Which message each notification is about, shared by the window and the
// background notifier: a notification the background sent is still clicked
// after the window has opened and the background has quit.
QString keysFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + QStringLiteral("/wildos-mail-notifications");
}
}

QHash<uint, QString> Notifier::readKeys()
{
    QHash<uint, QString> keys;
    QFile file(keysFile());
    if (file.open(QIODevice::ReadOnly)) {
        while (!file.atEnd()) {
            const QString line = QString::fromUtf8(file.readLine()).trimmed();
            const qsizetype space = line.indexOf(QLatin1Char(' '));
            bool ok = false;
            const uint id = line.left(space).toUInt(&ok);
            if (space > 0 && ok) {
                keys.insert(id, line.mid(space + 1));
            }
        }
    }
    return keys;
}

void Notifier::writeKeys(const QHash<uint, QString> &keys)
{
    QSaveFile file(keysFile());
    if (!file.open(QIODevice::WriteOnly)) {
        return;
    }
    // Timed-out notifications stay listed until cleared, which tells no one;
    // the newest 200 are plenty.
    QList<uint> ids = keys.keys();
    std::sort(ids.begin(), ids.end());
    const QSet<uint> kept(ids.cend() - std::min<qsizetype>(ids.size(), 200), ids.cend());
    for (auto it = keys.cbegin(); it != keys.cend(); ++it) {
        if (!kept.contains(it.key())) {
            continue;
        }
        file.write(QString::number(it.key()).toUtf8() + ' ' + it.value().toUtf8() + '\n');
    }
    file.commit();
}

QString Notifier::keyFor(uint id) const
{
    const QString key = m_keys.value(id);
    return key.isEmpty() ? readKeys().value(id) : key;
}

Notifier::Notifier(QObject *parent)
    : QObject(parent)
{
    m_enabled = QSettings().value(QStringLiteral("notifications/mail"), true).toBool();
    connect(this, &Notifier::enabledChanged, this, [this]() {
        QSettings().setValue(QStringLiteral("notifications/mail"), m_enabled);
    });
    m_background = QSettings().value(QStringLiteral("notifications/background"), true).toBool();
    connect(this, &Notifier::backgroundChanged, this, [this]() {
        QSettings().setValue(QStringLiteral("notifications/background"), m_background);
    });
    connect(MailEngine::instance(), &MailEngine::newMail, this, &Notifier::onNewMail);
    connect(MailEngine::instance(), &MailEngine::newMailGroup, this, &Notifier::onNewMailGroup);
    QDBusConnection bus = QDBusConnection::sessionBus();
    bus.connect(service, path, service, QStringLiteral("ActionInvoked"), this, SLOT(onAction(uint, QString)));
    bus.connect(service, path, service, QStringLiteral("NotificationReplied"), this, SLOT(onReplied(uint, QString)));
    bus.connect(service, path, service, QStringLiteral("NotificationClosed"), this, SLOT(onClosed(uint, uint)));
    // Sent just before the action: lets the window come forward on Wayland,
    // which otherwise refuses an app that does not have the focus.
    bus.connect(service, path, service, QStringLiteral("ActivationToken"), this, SLOT(onToken(uint, QString)));
}

void Notifier::onNewMail(const QString &key, const QString &from, const QString &subject, const QString &preview)
{
    if (!m_enabled) {
        return;
    }
    QDBusMessage call = QDBusMessage::createMethodCall(service, path, service, QStringLiteral("Notify"));
    const QStringList actions = {QStringLiteral("default"), tr("Open"),
                                 QStringLiteral("inline-reply"), tr("Reply"),
                                 QStringLiteral("read"), tr("Mark as read"),
                                 QStringLiteral("archive"), tr("Archive")};
    const QVariantMap hints = {
        {QStringLiteral("desktop-entry"), QStringLiteral("org.wildos.mail")},
        {QStringLiteral("category"), QStringLiteral("email.arrived")},
        {QStringLiteral("x-kde-reply-placeholder-text"), tr("Type a reply")},
        {QStringLiteral("x-kde-reply-submit-button-text"), tr("Send")},
    };
    QString body = subject.toHtmlEscaped();
    if (!preview.isEmpty()) {
        body += QStringLiteral("\n") + preview.left(160).toHtmlEscaped();
    }
    call << QStringLiteral("Mail") << uint(0) << QStringLiteral("org.wildos.mail") << from << body << actions << hints << int(-1);
    remember(call, key);
}

// Opening it opens the newest; Reply, Mark as read and Archive would only
// reach that one, so they aren't offered.
void Notifier::onNewMailGroup(const QString &key, int count, const QString &senders)
{
    if (!m_enabled) {
        return;
    }
    QDBusMessage call = QDBusMessage::createMethodCall(service, path, service, QStringLiteral("Notify"));
    const QStringList actions = {QStringLiteral("default"), tr("Open")};
    const QVariantMap hints = {
        {QStringLiteral("desktop-entry"), QStringLiteral("org.wildos.mail")},
        {QStringLiteral("category"), QStringLiteral("email.arrived")},
    };
    call << QStringLiteral("Mail") << uint(0) << QStringLiteral("org.wildos.mail") << tr("%n new messages", nullptr, count)
         << senders.left(160).toHtmlEscaped() << actions << hints << int(-1);
    remember(call, key);
}

void Notifier::remember(const QDBusMessage &call, const QString &key)
{
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, key]() {
        QDBusPendingReply<uint> reply = *watcher;
        if (!reply.isError()) {
            m_keys.insert(reply.value(), key);
            QHash<uint, QString> shared = readKeys();
            shared.insert(reply.value(), key);
            writeKeys(shared);
        }
        watcher->deleteLater();
    });
}

void Notifier::onAction(uint id, const QString &action)
{
    const QString key = keyFor(id);
    if (key.isEmpty()) {
        return;
    }
    const QString token = m_tokens.take(id);
    if (action == QLatin1String("default")) {
        // Qt's Wayland window takes the token from here when it asks to be
        // brought forward, and a window started for it inherits it.
        if (!token.isEmpty()) {
            qputenv("XDG_ACTIVATION_TOKEN", token.toUtf8());
        }
        Q_EMIT openRequested(key);
    } else if (action == QLatin1String("read")) {
        MailEngine::instance()->setRead(key, true);
    } else if (action == QLatin1String("archive")) {
        MailEngine::instance()->archive(key);
    }
}

void Notifier::onToken(uint id, const QString &token)
{
    if (!keyFor(id).isEmpty()) {
        m_tokens.insert(id, token);
    }
}

void Notifier::onReplied(uint id, const QString &text)
{
    const QString key = keyFor(id);
    if (!key.isEmpty() && !text.trimmed().isEmpty()) {
        quickReply(key, text);
    }
}

void Notifier::onClosed(uint id, uint reason)
{
    if (reason == closedExpired) {
        return;
    }
    m_keys.remove(id);
    m_tokens.remove(id);
    QHash<uint, QString> shared = readKeys();
    if (shared.remove(id)) {
        writeKeys(shared);
    }
}

// With the words of the reply, which Drafts can't always keep: a draft that
// can't be encrypted isn't written anywhere.
void Notifier::notSent(const QString &key, const QString &why, const QString &text)
{
    QDBusMessage call = QDBusMessage::createMethodCall(service, path, service, QStringLiteral("Notify"));
    const QStringList actions = {QStringLiteral("default"), tr("Open")};
    const QVariantMap hints = {
        {QStringLiteral("desktop-entry"), QStringLiteral("org.wildos.mail")},
        {QStringLiteral("category"), QStringLiteral("email.error")},
    };
    const QString body = (why + QStringLiteral("\n") + text).trimmed().toHtmlEscaped();
    call << QStringLiteral("Mail") << uint(0) << QStringLiteral("org.wildos.mail") << tr("Your reply wasn't sent") << body << actions << hints << int(-1);
    remember(call, key);
}

// A reply typed in the notification goes out as an ordinary reply, with the
// original quoted under it, and the message counts as read.
void Notifier::quickReply(const QString &key, const QString &text)
{
    auto *view = new MessageView(this);
    view->setUnattended();
    connect(view, &MessageView::loaded, this, [this, view, key, text]() {
        if (view->loading()) {
            return;
        }
        if (view->error().isEmpty()) {
            auto *composer = new Composer(this);
            composer->start(view->replyData(QStringLiteral("reply")));
            composer->setProperty("bodyText", text);
            composer->setProperty("bodyHtml", text.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")));
            // It can fail to go (nobody's key for an account that encrypts,
            // say), and there may be no window to say so in.
            auto why = std::make_shared<QString>();
            connect(composer, &Composer::problem, composer, [why](const QString &problem) {
                *why = problem;
            });
            composer->sendProtected({}, [this, composer, key, text, why](bool sent) {
                if (sent) {
                    MailEngine::instance()->setRead(key, true);
                } else {
                    notSent(key, *why, text);
                    composer->touch();
                    composer->flushDraft();
                }
                QTimer::singleShot(30000, composer, &QObject::deleteLater);
            });
        }
        view->deleteLater();
    });
    view->setKey(key);
}
