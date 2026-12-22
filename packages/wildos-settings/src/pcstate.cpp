#include "pcstate.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include <algorithm>

namespace PcState
{
Packages packages(const QString &statusFile, const QString &updatesDir)
{
    Packages found;
    static const QRegularExpression number(QStringLiteral("^[0-9]+$"));
    const QStringList journal = QDir(updatesDir).entryList(QDir::Files);
    found.journal = std::any_of(journal.cbegin(), journal.cend(), [](const QString &name) {
        return number.match(name).hasMatch();
    });

    QFile file(statusFile);
    if (!file.open(QIODevice::ReadOnly)) {
        return found;
    }
    static const QSet<QByteArray> unfinished{"half-installed", "unpacked", "half-configured", "triggers-awaited", "triggers-pending"};
    QString name;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine();
        if (line.startsWith("Package: ")) {
            name = QString::fromUtf8(line.mid(9)).trimmed();
        } else if (line.startsWith("Status: ")) {
            const QList<QByteArray> words = line.mid(8).trimmed().split(' ');
            if (words.size() != 3) {
                continue;
            }
            if (unfinished.contains(words.at(2)) || words.at(1) == "reinstreq") {
                found.unfinished.append(name);
            }
            if (words.at(0) == "hold" && words.at(2) == "installed") {
                found.held.append(name);
            }
        }
    }
    // Both architectures of a library have an entry each.
    found.unfinished.removeDuplicates();
    found.held.removeDuplicates();
    return found;
}

bool locked(const QString &procLocks, const QList<quint64> &inodes)
{
    static const QRegularExpression held(QStringLiteral("^\\d+: \\S+\\s+\\S+\\s+\\S+\\s+-?\\d+\\s+[0-9a-f]+:[0-9a-f]+:(\\d+)\\s"),
                                         QRegularExpression::MultilineOption);
    auto it = held.globalMatch(procLocks);
    while (it.hasNext()) {
        if (inodes.contains(it.next().captured(1).toULongLong())) {
            return true;
        }
    }
    return false;
}

QStringList updateHosts(const QString &sources, const QString &flatpakConfig)
{
    QStringList hosts;
    const auto add = [&hosts](const QString &text, const QRegularExpression &address) {
        auto it = address.globalMatch(text);
        while (it.hasNext()) {
            const QString host = it.next().captured(1).toLower();
            if (!hosts.contains(host)) {
                hosts.append(host);
            }
        }
    };
    static const QRegularExpression source(QStringLiteral("^URIs:\\s*https://([^/\\s:]+)"), QRegularExpression::MultilineOption);
    static const QRegularExpression remote(QStringLiteral("^url=https://([^/\\s:]+)"), QRegularExpression::MultilineOption);
    add(sources, source);
    add(flatpakConfig, remote);
    return hosts.mid(0, 2);
}

QString verdict(const QList<Answer> &answers, bool dnsServerAnswers)
{
    if (answers.isEmpty()) {
        return QStringLiteral("unknown");
    }
    const auto any = [&answers](bool Answer::*what) {
        return std::any_of(answers.cbegin(), answers.cend(), [what](const Answer &a) {
            return a.*what;
        });
    };
    if (any(&Answer::secure)) {
        return QStringLiteral("online");
    }
    if (any(&Answer::elsewhere)) {
        return QStringLiteral("portal");
    }
    if (any(&Answer::certificateDate)) {
        return QStringLiteral("clock");
    }
    if (any(&Answer::found)) {
        return QStringLiteral("blocked");
    }
    return dnsServerAnswers ? QStringLiteral("names") : QStringLiteral("line");
}

bool answeredElsewhere(int status, const QString &location, const QString &host)
{
    if (status == 511) {
        return true;
    }
    if (status < 300 || status >= 400) {
        // A page of its own where the server only sends people on, but not
        // an error, which a proxy or the server itself gives when it is ill.
        return status >= 200 && status < 300;
    }
    const QString target = QUrl(location).host();
    // The servers name themselves in full; "/login" is somebody else's.
    return target.compare(host, Qt::CaseInsensitive) != 0;
}

QString routerAnswers(const QString &neighbour)
{
    if (neighbour.contains(QLatin1String("FAILED")) || neighbour.contains(QLatin1String("INCOMPLETE"))) {
        return QStringLiteral("no");
    }
    return neighbour.contains(QLatin1String("lladdr")) ? QStringLiteral("yes") : QStringLiteral("unknown");
}
}
