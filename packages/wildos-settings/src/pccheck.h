#pragma once

#include <QJSValue>
#include <QObject>
#include <QQmlEngine>
#include <QStringList>
#include <QVariantMap>

#include <functional>

class QNetworkAccessManager;

// The checks and fixes behind Settings > System > Fix a problem that no
// other part of Settings already does. Each one looks at this PC as it is
// now, needs no password (repairPackages apart) and calls back when it
// knows. What the answers mean is decided by the topics in qml/troubleshoot.
class PcCheck : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit PcCheck(QObject *parent = nullptr);

    // {running, networking, wifiOn, wifiSwitch (false when a switch or key
    // on the PC holds Wi-Fi off), driverless (a network card has no driver),
    // vpn: {uuid, name}, devices: [{interface, wifi, state (NMDeviceState),
    // name, uuid}]}, Wi-Fi and Ethernet devices only.
    Q_INVOKABLE QVariantMap network() const;
    Q_INVOKABLE void setNetworking(bool on, const QJSValue &done);
    Q_INVOKABLE void setWifi(bool on, const QJSValue &done);
    // Joins the best saved network this device can.
    Q_INVOKABLE void connectDevice(const QString &interface, const QJSValue &done);
    Q_INVOKABLE void reconnect(const QString &uuid, const QJSValue &done);

    // Whether the internet answers: {result (PcState::verdict), address (of
    // the server asked, for a sign-in page to take over)}. Asks the servers
    // this PC gets its updates from for their front page and sends nothing
    // else. dnsServers are the ones in use, tried when no name is found.
    Q_INVOKABLE void internet(const QStringList &dnsServers, const QJSValue &done);
    // "yes", "no" or "unknown".
    Q_INVOKABLE void router(const QString &address, const QJSValue &done);
    Q_INVOKABLE void answers(const QString &host, int port, const QJSValue &done);

    // Whether PipeWire and its session manager run and reply.
    Q_INVOKABLE void soundService(const QJSValue &done);
    Q_INVOKABLE void restartSound(const QJSValue &done);
    Q_INVOKABLE bool hasSoundCard() const;
    // False when it could not be played at all; only a person knows whether
    // it was heard.
    Q_INVOKABLE void playTestSound(const QJSValue &done);

    // {locked, interrupted, held: [package], keptAway (a hold left by going
    // back to a restore point)}
    Q_INVOKABLE QVariantMap packages() const;
    // Whether every installed package has what it needs. apt installs nothing
    // until it does, which a package added by hand easily causes.
    Q_INVOKABLE void complete(const QJSValue &done);
    // The drives updates need room on and lack it: [{startup, free (bytes)}]
    Q_INVOKABLE QVariantList lowSpace() const;
    // Finishes an install that was cut off and adds what is missing, behind
    // one password prompt.
    // Calls back with "done", "failed" or "cancelled".
    Q_INVOKABLE void repairPackages(const QJSValue &done);

private:
    using Finished = std::function<void(int code, const QString &output)>;
    // code -1: could not start, crashed or ran out of time.
    void run(const QString &program, const QStringList &arguments, int timeout, const Finished &finished);
    void call(const QJSValue &function, const QVariant &argument);
    void whenWifiSettles(int tries, const QJSValue &done);
    void askSound(const std::function<void(bool)> &answer);
    void whenSoundAnswers(int tries, const QJSValue &done);

    QNetworkAccessManager *m_web;
};
