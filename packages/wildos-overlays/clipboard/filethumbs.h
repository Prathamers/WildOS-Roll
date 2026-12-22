#pragma once

#include <QImage>
#include <QQuickAsyncImageProvider>
#include <QString>

class QByteArray;

// Small pictures of copied picture files, for the clipboard history:
// image://clipboardfile/<percent-encoded path>. Everything that touches the
// file happens on a thread of its own, and files on network drives are left
// alone, so an unreachable server never holds up the panel. A file it will
// not show, or that has gone since, gives an error and the history shows
// its name only.
class FileThumbs : public QQuickAsyncImageProvider
{
public:
    static constexpr qint64 maxBytes = 64 * 1024 * 1024;
    static constexpr qint64 maxPixels = 100 * 1000 * 1000;

    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;

    // By its name: a picture format whose reader is safe and quick.
    static bool isPicture(const QString &path);
    // By the list of mounts (/proc/self/mountinfo), without touching the
    // path itself, which could wait for a server.
    static bool isRemote(const QString &path, const QByteArray &mountInfo);
    static QImage read(const QString &path, const QSize &size);
};
