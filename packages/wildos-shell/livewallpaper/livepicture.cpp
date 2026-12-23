#include "livepicture.h"

#include <QCryptographicHash>
#include <QFileInfo>
#include <QStandardPaths>
#include <QUrl>

namespace LivePicture
{
QString root()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/wildos/live-wallpapers");
}

QString videoFor(const QString &picture)
{
    const QString path = picture.startsWith(QLatin1String("file:")) ? QUrl(picture).toLocalFile() : picture;
    if (!path.contains(QLatin1String("/wildos/live-wallpapers/"))) {
        return {};
    }
    // The link is read, never followed: the video can be on a drive that
    // isn't there.
    return QFileInfo(QFileInfo(path).path() + QStringLiteral("/video")).symLinkTarget();
}

QString keyFor(const QString &video, qint64 size, qint64 modified)
{
    const QByteArray what = video.toUtf8() + '\n' + QByteArray::number(size) + '\n' + QByteArray::number(modified);
    return QString::fromLatin1(QCryptographicHash::hash(what, QCryptographicHash::Sha256).toHex().left(16));
}

QString pictureFor(const QString &key, const QString &video)
{
    QString name = QFileInfo(video).completeBaseName();
    if (name.isEmpty()) {
        name = QStringLiteral("video");
    }
    // A file's name can be 255 bytes, and a video's extension may be shorter.
    while (name.toUtf8().size() > 240) {
        name.chop(1);
    }
    return root() + QLatin1Char('/') + key + QLatin1Char('/') + name + QStringLiteral(".jpg");
}

bool networkFilesystem(const QByteArray &type)
{
    static const QList<QByteArray> types{"nfs",       "nfs4",        "cifs",          "smb3",         "smbfs",     "9p",
                                         "ceph",      "afs",         "davfs",         "fuse.sshfs",   "fuse.rclone", "fuse.davfs",
                                         "fuse.davfs2", "fuse.kio-fuse", "fuse.gvfsd-fuse", "fuse.curlftpfs", "fuse.s3fs", "fuse.glusterfs"};
    return types.contains(type);
}

QStringList unused(const QStringList &kept, const QList<QByteArray> &settings)
{
    QStringList list;
    for (const QString &key : kept) {
        const QByteArray name = key.toLatin1();
        bool used = false;
        for (const QByteArray &text : settings) {
            used = used || text.contains(name);
        }
        if (!used) {
            list << key;
        }
    }
    return list;
}
}
