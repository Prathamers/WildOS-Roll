#pragma once

#include <QList>
#include <QString>
#include <QStringList>

// What Fix a problem reads and decides, kept apart from the objects that do
// the reading (PcCheck) so the tests can hand it broken states.
namespace PcState
{
// What dpkg has on record.
struct Packages {
    // Left between unpacked and set up, by an install that was cut off.
    QStringList unfinished;
    // dpkg's own journal was never merged, so apt refuses to do anything.
    bool journal = false;
    // Kept at their version by hand (apt-mark hold).
    QStringList held;

    bool interrupted() const { return journal || !unfinished.isEmpty(); }
};
Packages packages(const QString &statusFile, const QString &updatesDir);

// Whether /proc/locks lists a lock on one of these inodes. Only root can
// open dpkg's lock files, but anyone can see that one is held. The device
// numbers are left out: Btrfs gives stat() others than the kernel lists.
bool locked(const QString &procLocks, const QList<quint64> &inodes);

// The servers updates come from that are reached directly. A source that
// goes through Tor is left out, or testing it would give away what Tor hides.
QStringList updateHosts(const QString &sources, const QString &flatpakConfig);

// One server, asked for its front page with and without encryption.
struct Answer {
    bool found = false; // its name has an address
    bool secure = false; // answered over HTTPS, as itself
    bool certificateDate = false; // its certificate is not valid today
    bool plain = false; // something answered over HTTP
    bool elsewhere = false; // and it was not the server
};
// "online", "portal", "clock", "names" (the DNS servers are there, or the
// router is, but find nothing), "line" (nothing past the router answers),
// "blocked" (names are found, nothing answers) or "unknown" (nothing to ask).
QString verdict(const QList<Answer> &answers, bool dnsServerAnswers);

// Whether an answer over HTTP to a server that only ever sends people on to
// its own HTTPS address came from a sign-in page instead.
bool answeredElsewhere(int status, const QString &location, const QString &host);

// "no" when the kernel asked for the router's hardware address and nobody
// had it, "yes" when it knows it, "unknown" otherwise (ip neigh show).
QString routerAnswers(const QString &neighbour);
}
