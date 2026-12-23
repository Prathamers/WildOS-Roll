#pragma once

#include <QString>

// A video that takes plasmashell down would do it again as soon as it is
// back, and the desktop would never come up. While a video is open a note in
// the runtime folder says which one and by which plasmashell. A plasmashell
// that finds another's note knows that one ended with the video open; the
// second time in a session, the video stays shut and the still picture shows.
class CrashGuard
{
public:
    CrashGuard(const QString &file, qint64 pid);

    // About to open this video. False when it must not be.
    bool begin(const QString &video);
    // It is closed again, with plasmashell still here.
    void end();

private:
    QString m_file;
    qint64 m_pid;
};
