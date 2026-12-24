#pragma once

#include <KConfigGroup>
#include <KSharedConfig>

#include <QDateTime>
#include <QRegularExpression>
#include <QString>

// When updates may happen, as Settings > Updates sets it through
// settings-update-schedule: a pause until a date, and active hours that a
// restart for updates stays out of. Read the same way by updates-background
// (the root side) and the restart prompt in wildos-system-dialogs.
namespace UpdateSchedule
{
inline const QString scheduleFile = QStringLiteral("/etc/wildos/updates-schedule");
inline const QString learnedFile = QStringLiteral("/var/lib/wildos/active-hours");
inline const QString autoInstallFile = QStringLiteral("/etc/wildos/updates-auto-install");
// How the last automatic install went (updates-background), and what last
// held up an automatic restart (wildos-dialogs, gone after a restart).
inline const QString lastInstallFile = QStringLiteral("/var/lib/wildos/updates-last-install");
inline const QString heldFileName = QStringLiteral("/wildos-update-held");
// The learned hours count once the PC has been on for two days of hourly
// samples; until then active hours are Windows' default, 08:00 to 17:00.
constexpr int enoughSamples = 48;
constexpr int defaultStart = 8;
constexpr int defaultEnd = 17;

inline KConfigGroup group(const QString &file, const QString &name)
{
    return KConfigGroup(KSharedConfig::openConfig(file, KConfig::SimpleConfig), name);
}

// Invalid when updates are not paused, or the pause has run out.
inline QDateTime pausedUntil()
{
    KSharedConfig::openConfig(scheduleFile, KConfig::SimpleConfig)->reparseConfiguration();
    const qint64 until = group(scheduleFile, QStringLiteral("Updates")).readEntry("PausedUntil", qint64(0));
    const QDateTime when = QDateTime::fromSecsSinceEpoch(until);
    return until > 0 && when > QDateTime::currentDateTime() ? when : QDateTime();
}

inline bool automatic()
{
    KSharedConfig::openConfig(scheduleFile, KConfig::SimpleConfig)->reparseConfiguration();
    return group(scheduleFile, QStringLiteral("Updates")).readEntry("ActiveHours", QString()).trimmed() == QLatin1String("auto");
}

struct Hours {
    int start = defaultStart;
    int end = defaultEnd;
    // Automatic, and enough has been learned to go on.
    bool learned = false;
};

inline bool parse(const QString &text, Hours *hours)
{
    static const QRegularExpression pattern(QStringLiteral("^\\s*(\\d{1,2})-(\\d{1,2})\\s*$"));
    const auto match = pattern.match(text);
    if (!match.hasMatch()) {
        return false;
    }
    const int start = match.captured(1).toInt();
    const int end = match.captured(2).toInt();
    if (start > 23 || end > 23 || start == end) {
        return false;
    }
    hours->start = start;
    hours->end = end;
    return true;
}

inline Hours activeHours()
{
    Hours hours;
    if (automatic()) {
        KSharedConfig::openConfig(learnedFile, KConfig::SimpleConfig)->reparseConfiguration();
        const KConfigGroup learned = group(learnedFile, QStringLiteral("Learned"));
        if (learned.readEntry("Samples", 0) >= enoughSamples
            && parse(learned.readEntry("Start", QString()) + QLatin1Char('-') + learned.readEntry("End", QString()), &hours)) {
            hours.learned = true;
        }
        return hours;
    }
    KSharedConfig::openConfig(scheduleFile, KConfig::SimpleConfig)->reparseConfiguration();
    parse(group(scheduleFile, QStringLiteral("Updates")).readEntry("ActiveHours", QString()), &hours);
    return hours;
}

inline bool inside(int hour, const Hours &hours)
{
    return hours.start < hours.end ? hour >= hours.start && hour < hours.end : hour >= hours.start || hour < hours.end;
}
}
