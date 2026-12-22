#include "telephony.h"

#include "callaudio.h"
#include "clipboard.h"
#include "packet.h"
#include "service.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSslSocket>

namespace
{
const QString Server = QStringLiteral("org.freedesktop.Notifications");
const QString ServerPath = QStringLiteral("/org/freedesktop/Notifications");
}

Telephony::Telephony(Service *service, Clipboard *clipboard)
    : QObject(service)
    , m_service(service)
    , m_clipboard(clipboard)
{
    connect(service, &Service::PacketReceived, this, [this](const QString &type, const QString &id, const QString &body) {
        onPacket(type, id, body);
    });
    QDBusConnection bus = QDBusConnection::sessionBus();
    bus.connect(Server, ServerPath, Server, QStringLiteral("ActionInvoked"), this, SLOT(onActionInvoked(uint, QString)));
    bus.connect(Server, ServerPath, Server, QStringLiteral("NotificationReplied"), this, SLOT(onReplied(uint, QString)));
    bus.connect(Server, ServerPath, Server, QStringLiteral("NotificationClosed"), this, SLOT(onClosed(uint, uint)));
}

QString Telephony::deviceName(const QString &deviceId) const
{
    const DeviceRecord *device = m_service->store()->device(deviceId);
    return device ? device->name : tr("your phone");
}

uint Telephony::notify(uint replaces, const QString &title, const QString &body, const QStringList &actions, const QVariantMap &hints)
{
    QVariantMap all = hints;
    all.insert(QStringLiteral("desktop-entry"), QStringLiteral("org.wildos.Settings"));
    QDBusInterface server(Server, ServerPath, Server);
    const QDBusReply<uint> reply = server.call(QStringLiteral("Notify"), tr("Phone"), replaces, QStringLiteral("phone"), title, body, actions, all, -1);
    return reply.isValid() ? reply.value() : 0;
}

void Telephony::onPacket(const QString &type, const QString &deviceId, const QString &body)
{
    const QJsonObject object = QJsonDocument::fromJson(body.toUtf8()).object();
    if (type == QLatin1String("kdeconnect.sms.messages")) {
        for (const QJsonValue &message : object.value(QStringLiteral("messages")).toArray()) {
            const QJsonObject m = message.toObject();
            // Type 1 is a text that came in; only unread ones pop up.
            if (m.value(QStringLiteral("type")).toInt(1) == 1 && !m.value(QStringLiteral("read")).toBool()) {
                showText(deviceId, m);
            }
        }
    } else if (type == QLatin1String("kdeconnect.telephony")) {
        const QString event = object.value(QStringLiteral("event")).toString();
        const QString callId = object.value(QStringLiteral("callId")).toString(object.value(QStringLiteral("phoneNumber")).toString());
        if (event == QLatin1String("ringing") && !object.value(QStringLiteral("isCancel")).toBool()) {
            showCall(deviceId, object);
        } else {
            endCall(deviceId, callId);
        }
    }
}

void Telephony::showText(const QString &deviceId, const QJsonObject &message)
{
    const QJsonObject from = message.value(QStringLiteral("addresses")).toArray().first().toObject();
    const QString address = from.value(QStringLiteral("address")).toString().left(64);
    const QString name = from.value(QStringLiteral("name")).toString().left(64);
    const QString text = message.value(QStringLiteral("body")).toString().left(2000);
    if (address.isEmpty() || text.isEmpty()) {
        return;
    }
    const QString origin = tr("Texts, from %1").arg(deviceName(deviceId));
    if (message.value(QStringLiteral("sensitive")).toBool()) {
        const uint id = notify(0, tr("Verification code"), tr("Hidden here. Copying it keeps it on this computer for 30 seconds."),
                               {QStringLiteral("copy"), tr("Copy code"), QStringLiteral("show"), tr("Show")},
                               {{QStringLiteral("x-kde-origin-name"), origin}});
        if (id) {
            m_shown.insert(id, {deviceId, QStringLiteral("code"), address, text, {}});
        }
        return;
    }
    const uint id = notify(0, name.isEmpty() ? address : name, text.toHtmlEscaped(), {QStringLiteral("inline-reply"), tr("Reply")},
                           {{QStringLiteral("x-kde-origin-name"), origin},
                            {QStringLiteral("x-kde-reply-placeholder-text"), tr("Reply to %1").arg(name.isEmpty() ? address : name)},
                            {QStringLiteral("x-kde-reply-submit-button-text"), tr("Send")}});
    if (id) {
        m_shown.insert(id, {deviceId, QStringLiteral("text"), address, {}, {}});
    }
}

void Telephony::showCall(const QString &deviceId, const QJsonObject &event)
{
    const QString number = event.value(QStringLiteral("phoneNumber")).toString().left(64);
    const QString name = event.value(QStringLiteral("contactName")).toString().left(64);
    const QString callId = event.value(QStringLiteral("callId")).toString(number);
    for (auto it = m_shown.cbegin(); it != m_shown.cend(); ++it) {
        if (it->kind == QLatin1String("call") && it->deviceId == deviceId && it->callId == callId) {
            return;
        }
    }
    const QString caller = name.isEmpty() ? (number.isEmpty() ? tr("Unknown caller") : number) : name;
    const uint id = notify(0, caller, tr("Calling %1").arg(deviceName(deviceId)),
                           {QStringLiteral("decline"), tr("Decline"), QStringLiteral("phone"), tr("On phone"), QStringLiteral("answer"), tr("Answer")},
                           {{QStringLiteral("urgency"), QVariant::fromValue(uchar(2))}, {QStringLiteral("category"), QStringLiteral("call.incoming")},
                            {QStringLiteral("resident"), true}});
    if (id) {
        m_shown.insert(id, {deviceId, QStringLiteral("call"), number, {}, callId, caller});
    }
}

void Telephony::endCall(const QString &deviceId, const QString &callId)
{
    stopAudio(callId);
    for (auto it = m_shown.begin(); it != m_shown.end(); ++it) {
        if (it->kind == QLatin1String("call") && it->deviceId == deviceId && (callId.isEmpty() || it->callId == callId)) {
            const uint id = it.key();
            m_shown.erase(it);
            QDBusInterface(Server, ServerPath, Server).call(QDBus::NoBlock, QStringLiteral("CloseNotification"), id);
            return;
        }
    }
}

void Telephony::onActionInvoked(uint id, const QString &key)
{
    const auto it = m_shown.find(id);
    if (it == m_shown.end()) {
        return;
    }
    const Shown shown = it.value();
    if (shown.kind == QLatin1String("code")) {
        if (key == QLatin1String("copy")) {
            m_clipboard->copyHere(shown.text, true);
        } else if (key == QLatin1String("show")) {
            // The same notification, now with the text and only Copy.
            notify(id, tr("Verification code"), shown.text.toHtmlEscaped(), {QStringLiteral("copy"), tr("Copy code")}, {});
        }
        return;
    }
    if (shown.kind == QLatin1String("oncall")) {
        if (key == QLatin1String("hangup")) {
            m_service->sendPacket(shown.deviceId, Packet::make(QStringLiteral("wildos.call.control"),
                                                                {{QStringLiteral("callId"), shown.callId}, {QStringLiteral("action"), key}}));
            stopAudio(shown.callId);
        }
        return;
    }
    if (shown.kind == QLatin1String("call")) {
        m_shown.erase(it);
        if (key == QLatin1String("decline") || key == QLatin1String("answer")) {
            m_service->sendPacket(shown.deviceId, Packet::make(QStringLiteral("wildos.call.control"), {
                {QStringLiteral("callId"), shown.callId},
                {QStringLiteral("action"), key},
                {QStringLiteral("audio"), QStringLiteral("desktop")},
            }));
        }
        if (key == QLatin1String("answer")) {
            startAudio(shown.deviceId, shown.callId, shown.caller);
        }
        QDBusInterface(Server, ServerPath, Server).call(QDBus::NoBlock, QStringLiteral("CloseNotification"), id);
    }
}

void Telephony::startAudio(const QString &deviceId, const QString &callId, const QString &caller)
{
    const uint id = notify(0, caller, tr("On the call, through this computer"), {QStringLiteral("hangup"), tr("Hang up")},
                           {{QStringLiteral("resident"), true}, {QStringLiteral("category"), QStringLiteral("call")}});
    if (id) {
        m_shown.insert(id, {deviceId, QStringLiteral("oncall"), {}, {}, callId, caller});
    }
    m_calls.insert(callId, {nullptr, id, deviceId});
    m_service->openStream(deviceId, Packet::make(QStringLiteral("wildos.call.audio"), {{QStringLiteral("callId"), callId}}),
                          [this, callId](QSslSocket *socket) {
                              auto it = m_calls.find(callId);
                              if (!socket || it == m_calls.end()) {
                                  if (socket) {
                                      socket->deleteLater();
                                  }
                                  return;
                              }
                              auto *audio = new CallAudio(socket, true, this);
                              it->audio = audio;
                              connect(audio, &CallAudio::finished, this, [this, callId] {
                                  stopAudio(callId);
                              });
                              audio->start();
                          });
}

void Telephony::stopAudio(const QString &callId)
{
    const auto it = m_calls.find(callId);
    if (it == m_calls.end()) {
        return;
    }
    const Call call = it.value();
    m_calls.erase(it);
    if (call.audio) {
        call.audio->disconnect(this);
        call.audio->stop();
        call.audio->deleteLater();
    }
    if (call.notification) {
        m_shown.remove(call.notification);
        QDBusInterface(Server, ServerPath, Server).call(QDBus::NoBlock, QStringLiteral("CloseNotification"), call.notification);
    }
}

void Telephony::onReplied(uint id, const QString &text)
{
    const auto it = m_shown.constFind(id);
    if (it == m_shown.cend() || it->kind != QLatin1String("text") || text.trimmed().isEmpty()) {
        return;
    }
    m_service->sendPacket(it->deviceId, Packet::make(QStringLiteral("kdeconnect.sms.request"), {
        {QStringLiteral("sendSms"), true},
        {QStringLiteral("addresses"), QJsonArray{QJsonObject{{QStringLiteral("address"), it->address}}}},
        {QStringLiteral("messageBody"), text.left(2000)},
    }));
}

void Telephony::onClosed(uint id, uint)
{
    // A closed code's notification forgets the code with it. The on-call
    // one stays usable until the call ends.
    const auto it = m_shown.constFind(id);
    if (it != m_shown.cend() && it->kind != QLatin1String("oncall")) {
        m_shown.remove(id);
    }
}
