#include "summary.h"

#include <QHash>
#include <QList>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>

namespace
{
constexpr int lineLength = 200;

QStringList aboutLines(const QString &about)
{
    static const QStringList keys{QStringLiteral("Kernel:"), QStringLiteral("Processor:"), QStringLiteral("Graphics:"), QStringLiteral("Memory:"),
                                  QStringLiteral("Start-up:")};
    QStringList lines;
    for (const QString &line : about.split(QLatin1Char('\n'))) {
        if (std::any_of(keys.begin(), keys.end(), [&line](const QString &key) { return line.startsWith(key); })) {
            lines << line.trimmed();
        }
    }
    return lines;
}

// Which program stopped and how, then where, from coredumpctl's notes and
// the trace under them.
QStringList crashLines(const QString &crash)
{
    static const QRegularExpression wanted(QStringLiteral("^\\s*(Signal|Timestamp|Command Line):|^PID:|^#\\d"));
    QStringList lines;
    int frames = 0;
    for (const QString &line : crash.split(QLatin1Char('\n'))) {
        if (!wanted.match(line).hasMatch() || (line.startsWith(QLatin1Char('#')) && ++frames > 12)) {
            continue;
        }
        lines << line.trimmed();
        if (lines.size() >= 20) {
            break;
        }
    }
    return lines;
}

int weight(const QString &line)
{
    static const QRegularExpression crashed(QStringLiteral("segfault|SIGSEGV|dumped core|terminated abnormally|status=\\d+/(SEGV|ABRT)|oom-kill|Out of memory"));
    static const QRegularExpression wrong(QStringLiteral("fail|error|timed out|timeout|critical|is not a type|cannot|refused|denied"),
                                          QRegularExpression::CaseInsensitiveOption);
    // Every PC logs these with nothing wrong.
    static const QRegularExpression usual(QStringLiteral(
        "audit|^upowerd: value|Error opening rules directory|session implementation|CreateMonitor|org\\.kde\\.runners\\.baloo|P2PDeviceConfig"
        "|^systemd: (Starting|Started|Finished|Stopping|Stopped) |/usr/libexec/wildos/[\\w-]+ failed: exit code 1"
        "|beginning transaction \\(timeout in|eglSwapBuffers|utmpx|chargethresholdhelper|inotify_add_watch\\(/\\.snapshots\\)"));
    if (usual.match(line).hasMatch()) {
        return 0;
    }
    if (crashed.match(line).hasMatch()) {
        return 3;
    }
    if (!wrong.match(line).hasMatch()) {
        return 0;
    }
    return line.startsWith(QLatin1String("kernel:")) || line.contains(QLatin1String("Failed to start")) ? 2 : 1;
}

QStringList logLines(const QString &logs)
{
    struct Seen {
        QString first;
        QString message;
        int times = 1;
        int weight = 0;
    };
    static const QRegularExpression stamped(QStringLiteral("^\\d\\d:\\d\\d:\\d\\d\\s+(.+)$"));
    // The same trouble again with another number in it is the same line.
    static const QRegularExpression numbers(QStringLiteral("\\d+"));
    QList<Seen> seen;
    QHash<QString, qsizetype> places;
    for (const QString &line : logs.split(QLatin1Char('\n'))) {
        const auto match = stamped.match(line);
        if (!match.hasMatch()) {
            continue;
        }
        const QString message = match.captured(1);
        const int w = weight(message);
        if (w == 0) {
            continue;
        }
        QString key = message;
        key.replace(numbers, QStringLiteral("0"));
        if (const auto it = places.constFind(key); it != places.constEnd()) {
            ++seen[*it].times;
            continue;
        }
        places.insert(key, seen.size());
        seen << Seen{line.left(8), message, 1, w};
    }
    std::stable_sort(seen.begin(), seen.end(), [](const Seen &a, const Seen &b) { return a.weight > b.weight; });
    QStringList lines;
    for (const Seen &s : std::as_const(seen)) {
        lines << s.first + QLatin1Char(' ') + s.message + (s.times > 1 ? QStringLiteral(" (%1 times)").arg(s.times) : QString());
    }
    return lines;
}
}

QString Summary::details(const QString &about, const QString &crash, const QString &logs, int budget)
{
    const QString open = QStringLiteral("<details><summary>From this PC</summary>\n\n```text\n");
    const QString close = QStringLiteral("```\n\n</details>");
    int left = budget - int(open.size() + close.size());
    QString text;
    for (const QStringList &part : {aboutLines(about), crashLines(crash), logLines(logs)}) {
        bool first = true;
        for (QString line : part) {
            if (line.size() > lineLength) {
                line = line.left(lineLength) + QStringLiteral("...");
            }
            // Nothing in a log may end the block it is shown in.
            line.replace(QLatin1String("```"), QLatin1String("'''"));
            const bool gap = first && !text.isEmpty();
            const int size = int(line.size()) + 1 + (gap ? 1 : 0);
            if (size > left) {
                break;
            }
            text += (gap ? QStringLiteral("\n") : QString()) + line + QLatin1Char('\n');
            left -= size;
            first = false;
        }
    }
    return text.isEmpty() ? QString() : open + text + close;
}
