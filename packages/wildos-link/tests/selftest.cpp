// Checks the protocol pieces a working pairing alone does not prove.
#include "../src/crypto.h"
#include "../src/discovery.h"
#include "../src/packet.h"
#include "../src/pairing.h"

#include <QJsonArray>
#include <QDir>
#include <QJsonObject>
#include <QTemporaryDir>

#include <cstdio>

static int failures = 0;

static void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failures += ok ? 0 : 1;
}

int main()
{
    Crypto::Key a = Crypto::generateX25519();
    Crypto::Key b = Crypto::generateX25519();
    const QByteArray transcript = Crypto::canonicalJson(QJsonArray{QJsonObject{{QStringLiteral("z"), 1}, {QStringLiteral("a"), 2}}});
    check(transcript == "[{\"a\":2,\"z\":1}]", "canonical JSON sorts keys and drops spaces");

    const QByteArray ab = Pairing::pairSecretFor(Crypto::agree(a.get(), Crypto::publicRaw(b.get())), transcript);
    const QByteArray ba = Pairing::pairSecretFor(Crypto::agree(b.get(), Crypto::publicRaw(a.get())), transcript);
    check(ab.size() == 32 && ab == ba, "both sides derive the same 32-byte pair secret");
    check(Pairing::pairSecretFor(Crypto::agree(a.get(), Crypto::publicRaw(b.get())), transcript + "x") != ab,
          "a different transcript gives a different secret");
    check(Crypto::agree(a.get(), QByteArray(32, '\0')).isEmpty(), "a low-order X25519 point is refused");

    const QString code = Pairing::codeFor(transcript);
    check(code.size() == 7 && code.at(3) == QLatin1Char(' ') && code == Pairing::codeFor(transcript), "the code is stable and shaped 123 456");
    // Worked value for the phone side to match against.
    std::printf("     code for [{\"a\":2,\"z\":1}] is %s\n", qPrintable(code));

    Crypto::Key phone = Crypto::generateEd25519();
    Crypto::Key other = Crypto::generateEd25519();
    const QByteArray request = Crypto::canonicalJson(QJsonObject{{QStringLiteral("reqId"), QStringLiteral("r1")}, {QStringLiteral("nonce"), QStringLiteral("n")}});
    const QByteArray sig = Crypto::sign(phone.get(), request + "approve");
    check(Crypto::verify(Crypto::publicRaw(phone.get()), request + "approve", sig), "a phone's approval verifies");
    check(!Crypto::verify(Crypto::publicRaw(phone.get()), request + "deny", sig), "the signature does not carry over to another decision");
    check(!Crypto::verify(Crypto::publicRaw(other.get()), request + "approve", sig), "another key's signature is refused");
    QByteArray bent = sig;
    bent[5] = char(bent[5] ^ 1);
    check(!Crypto::verify(Crypto::publicRaw(phone.get()), request + "approve", bent), "a tampered signature is refused");

    const QByteArray pem = Crypto::privatePem(phone.get());
    Crypto::Key again = Crypto::fromPrivatePem(pem);
    check(again && Crypto::publicRaw(again.get()) == Crypto::publicRaw(phone.get()), "the identity key survives being saved");
    const QSslCertificate cert = Crypto::certificate(phone.get(), QStringLiteral("Priya's phone"));
    check(Crypto::certificatePublicRaw(cert) == Crypto::publicRaw(phone.get()), "the TLS certificate carries the identity key");
    check(Crypto::deviceId(Crypto::publicRaw(phone.get())).size() == 32, "device ids are 32 hex characters");

    check(!Packet::parse("{\"type\":\"x\"}").valid(), "a packet without a body is refused");
    check(!Packet::parse("not json").valid(), "a line that is not JSON is refused");
    const Packet round = Packet::parse(Packet::make(QStringLiteral("kdeconnect.ping"), {{QStringLiteral("a"), 1}}).serialise());
    check(round.type == QLatin1String("kdeconnect.ping") && round.body.value(QStringLiteral("a")).toInt() == 1, "packets survive a round trip");

    // Which networks nearby queries go to, against a made-up /sys/class/net.
    QTemporaryDir sysfs;
    const QDir net(sysfs.path());
    for (const char *path : {"enp5s0/device", "wlan0/device", "br-0123456789ab/brif/tap9", "tap9", "br-empty/brif", "br0/brif/enp5s0", "br1/brif/bond0",
                             "bond0/lower_enp5s0"}) {
        net.mkpath(QString::fromLatin1(path));
    }
    const auto inside = [&](const char *name) {
        return Discovery::staysInside(QString::fromLatin1(name), sysfs.path());
    };
    check(!inside("enp5s0") && !inside("wlan0"), "network cards are asked");
    check(inside("docker0") && inside("virbr0") && inside("wildos-win0") && inside("br-0123456789ab") && inside("br-empty"),
          "bridges to containers and virtual machines are not");
    check(!inside("br0") && !inside("br1"), "a bridge with a network card or a bond in it is asked");

    return failures == 0 ? 0 : 1;
}
