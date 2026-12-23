#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

// A wallpaper made from a video is a still picture from it, kept in
//
//   ~/.local/share/wildos/live-wallpapers/<key>/<the video's name>.jpg
//
// beside a link called "video" to the video itself. Everything that reads or
// sets the wallpaper (Settings, the pair for light and dark mode, the lock
// screen, the screen savers, Plasma's own dialogs) sees an ordinary picture,
// and only the picture wallpaper plays the video over it. Anything that goes
// wrong with the video leaves the picture.
namespace LivePicture
{
// Where they are kept.
QString root();

// The video a picture (a path or a file:// address) was made from; empty for
// any other picture. The video itself may be gone.
QString videoFor(const QString &picture);

// The folder's name for a video: another one once the file has changed.
QString keyFor(const QString &video, qint64 size, qint64 modified);

// Where that video's picture goes.
QString pictureFor(const QString &key, const QString &video);

// A file on another computer: reading it can block for minutes when the
// network goes, and plasmashell would hang with it.
bool networkFilesystem(const QByteArray &type);

// The folders in `kept` that none of the settings files' contents name.
QStringList unused(const QStringList &kept, const QList<QByteArray> &settings);
}
