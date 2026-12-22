#include "filethumbs.h"

#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QThreadPool>
#include <QUrl>

#include <algorithm>
#include <array>

namespace
{
QThreadPool *pool()
{
    // Never deleted: a thread waiting for a dead drive would hold up the end
    // of the session.
    static QThreadPool *const threads = [] {
        auto *p = new QThreadPool;
        p->setMaxThreadCount(2);
        return p;
    }();
    return threads;
}

class Response : public QQuickImageResponse
{
public:
    Response(const QString &path, const QSize &size)
    {
        pool()->start([this, path, size] {
            m_image = FileThumbs::read(path, size);
            Q_EMIT finished();
        });
    }

    QQuickTextureFactory *textureFactory() const override
    {
        return QQuickTextureFactory::textureFactoryForImage(m_image);
    }

    QString errorString() const override
    {
        return m_image.isNull() ? QStringLiteral("No picture to show") : QString();
    }

private:
    QImage m_image;
};

QByteArray unescaped(QByteArray field)
{
    return field.replace("\\040", " ").replace("\\011", "\t").replace("\\012", "\n").replace("\\134", "\\");
}
}

QQuickImageResponse *FileThumbs::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    return new Response(QUrl::fromPercentEncoding(id.toUtf8()), requestedSize);
}

bool FileThumbs::isPicture(const QString &path)
{
    static constexpr std::array types{"png", "jpg", "jpeg", "jfif", "gif", "bmp", "webp", "avif", "heic", "heif", "tif", "tiff", "jxl", "ico"};
    const QString suffix = path.mid(path.lastIndexOf(QLatin1Char('.')) + 1).toLower();
    return std::any_of(types.begin(), types.end(), [&suffix](const char *type) {
        return suffix == QLatin1String(type);
    });
}

bool FileThumbs::isRemote(const QString &path, const QByteArray &mountInfo)
{
    const QByteArray wanted = QFile::encodeName(path);
    QByteArray best;
    QByteArray type;
    for (const QByteArray &line : mountInfo.split('\n')) {
        // 36 35 98:0 /root /mount/point options... - type source options
        const QList<QByteArray> fields = line.split(' ');
        const qsizetype dash = fields.indexOf("-");
        if (dash < 5 || fields.size() <= dash + 1) {
            continue;
        }
        const QByteArray point = unescaped(fields.at(4));
        const bool holds = point == "/" || wanted == point || wanted.startsWith(point + '/');
        // The later of two mounts on one folder is the one in use.
        if (holds && point.size() >= best.size()) {
            best = point;
            type = fields.at(dash + 1);
        }
    }
    static constexpr std::array remote{"nfs", "nfs4", "cifs", "smb3", "smbfs", "afs", "ceph", "9p", "davfs", "autofs"};
    return type.startsWith("fuse.") || type == "fuse" || std::any_of(remote.begin(), remote.end(), [&type](const char *name) {
               return type == name;
           });
}

QImage FileThumbs::read(const QString &path, const QSize &size)
{
    if (!path.startsWith(QLatin1Char('/')) || !isPicture(path)) {
        return {};
    }
    QFile mounts(QStringLiteral("/proc/self/mountinfo"));
    if (!mounts.open(QIODevice::ReadOnly) || isRemote(path, mounts.readAll())) {
        return {};
    }
    const QFileInfo info(path);
    if (!info.isFile() || info.size() > maxBytes) {
        return {};
    }
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize full = reader.size();
    if (full.isValid()) {
        if (qint64(full.width()) * full.height() > maxPixels) {
            return {};
        }
        // Wide enough for the card; its height follows.
        const int width = size.width() > 0 ? size.width() : 720;
        if (full.width() > width) {
            reader.setScaledSize(QSize(width, std::max(1, int(qint64(full.height()) * width / full.width()))));
        }
    }
    return reader.read();
}
