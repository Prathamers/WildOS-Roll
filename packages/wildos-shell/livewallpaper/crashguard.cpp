#include "crashguard.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace
{
constexpr int allowed = 1;
}

CrashGuard::CrashGuard(const QString &file, qint64 pid)
    : m_file(file)
    , m_pid(pid)
{
}

bool CrashGuard::begin(const QString &video)
{
    int crashes = 0;
    QFile note(m_file);
    if (note.open(QIODevice::ReadOnly)) {
        const QJsonObject last = QJsonDocument::fromJson(note.readAll()).object();
        if (last.value(QStringLiteral("video")).toString() == video) {
            crashes = last.value(QStringLiteral("crashes")).toInt();
            if (last.value(QStringLiteral("open")).toBool() && last.value(QStringLiteral("pid")).toInteger() != m_pid) {
                ++crashes;
            }
        }
        note.close();
    }
    const bool open = crashes <= allowed;
    QSaveFile file(m_file);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject{{QStringLiteral("video"), video},
                                             {QStringLiteral("pid"), m_pid},
                                             {QStringLiteral("open"), open},
                                             {QStringLiteral("crashes"), crashes}})
                       .toJson(QJsonDocument::Compact));
        file.commit();
    }
    return open;
}

void CrashGuard::end()
{
    QFile note(m_file);
    if (!note.open(QIODevice::ReadOnly)) {
        return;
    }
    QJsonObject last = QJsonDocument::fromJson(note.readAll()).object();
    note.close();
    // The count stays: a video that crashed once and was then paused has
    // still crashed once.
    last.insert(QStringLiteral("open"), false);
    QSaveFile file(m_file);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(last).toJson(QJsonDocument::Compact));
        file.commit();
    }
}
