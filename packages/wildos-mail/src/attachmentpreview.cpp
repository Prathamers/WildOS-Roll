#include "attachmentpreview.h"
#include "officepreview.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QMimeDatabase>
#include <QPointer>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QTemporaryDir>
#include <QThreadPool>

#include <atomic>

namespace
{
// Enough for any text people read in a preview.
constexpr qint64 textLimit = 200 * 1024;
// A web page cut short loses its end, so it gets more room.
constexpr qint64 pageLimit = 2 * 1024 * 1024;
// Twice the tile's picture, for sharp screens.
constexpr int thumbnailSize = 96;

struct Result {
    QString kind;
    QString text;
    bool truncated = false;
};

QString decoded(const QByteArray &bytes)
{
    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString text = utf8.decode(bytes);
    // Older Windows text files aren't UTF-8; Latin-1 shows them close enough
    // to read.
    return utf8.hasError() ? QString::fromLatin1(bytes) : text;
}

Result inspect(const QString &path)
{
    const QMimeType mime = QMimeDatabase().mimeTypeForFile(path);
    const QString name = mime.name();
    if (name == QLatin1String("application/pdf")) {
        return {QStringLiteral("pdf"), {}};
    }
    if (name == QLatin1String("image/gif") || name == QLatin1String("image/webp")) {
        return {QStringLiteral("animated"), {}};
    }
    if (name.startsWith(QLatin1String("image/")) && QImageReader::supportedMimeTypes().contains(name.toLatin1())) {
        return {QStringLiteral("image"), {}};
    }
    // Before text: RTF is text to the MIME database, but people expect to
    // see it laid out.
    if (OfficePreview::handles(name)) {
        return {QStringLiteral("office"), {}};
    }
    if (name == QLatin1String("message/rfc822") || path.endsWith(QLatin1String(".eml"), Qt::CaseInsensitive)) {
        return {QStringLiteral("message"), {}};
    }
    // Text to the MIME database too, but only of use in the app that opens
    // them.
    static const QStringList opened = {QStringLiteral("text/calendar"), QStringLiteral("text/vcard"),
                                       QStringLiteral("application/pgp-signature"), QStringLiteral("application/pgp-encrypted")};
    if (opened.contains(name) || name.startsWith(QLatin1String("video/")) || name.startsWith(QLatin1String("audio/"))) {
        return {QStringLiteral("other"), {}};
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {QStringLiteral("other"), {}};
    }
    const bool page = name == QLatin1String("text/html") || name == QLatin1String("application/xhtml+xml");
    QByteArray data = file.read(page ? pageLimit : textLimit);
    if (data.isEmpty() || data.left(8192).contains('\0')) {
        return {QStringLiteral("other"), {}};
    }
    Result r{page ? QStringLiteral("html") : QStringLiteral("text"), {}, file.size() > data.size()};
    // Cut at the last whole line, so a character split by the limit never
    // shows up as a replacement mark.
    if (const qsizetype end = data.lastIndexOf('\n'); r.truncated && end > 0) {
        data.truncate(end);
    }
    r.text = decoded(data);
    return r;
}
}

QString Previews::dir()
{
    static const QTemporaryDir kept = [] {
        const QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        QDir().mkpath(cache);
        return QTemporaryDir(cache + QStringLiteral("/preview-XXXXXX"));
    }();
    return kept.isValid() ? kept.path() : QString();
}

namespace
{
// Asking about an ordinary file mustn't make the folder.
std::atomic_bool secretMade = false;
}

QString Previews::secretDir()
{
    static const QTemporaryDir kept = [] {
        const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
        // Without one there is nowhere safe, and so no preview.
        return QTemporaryDir((runtime.isEmpty() ? QStringLiteral("/nowhere") : runtime) + QStringLiteral("/wildos-mail-XXXXXX"));
    }();
    static const QString path = kept.isValid() ? QFileInfo(kept.path()).canonicalFilePath() : QString();
    secretMade = !path.isEmpty();
    return path;
}

bool Previews::isSecret(const QString &path)
{
    return secretMade && path.startsWith(secretDir() + QLatin1Char('/'));
}

QString Previews::place(const QString &name, const QByteArray &data, bool secret)
{
    const QString base = secret ? secretDir() : dir();
    if (base.isEmpty()) {
        return {};
    }
    // The same file looked at again is the one made last time, which is also
    // what lets an Office document convert only once.
    const QString folder = base + QLatin1Char('/') + QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex().left(24));
    QString file = QFileInfo(name).fileName();
    if (file.isEmpty() || file == QLatin1String(".") || file == QLatin1String("..")) {
        file = QStringLiteral("file");
    }
    const QString path = folder + QLatin1Char('/') + file;
    if (QFileInfo(path).size() == data.size() && QFileInfo::exists(path)) {
        return path;
    }
    QDir().mkpath(folder);
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size()) {
        return {};
    }
    return path;
}

bool Previews::hasThumbnail(const QString &mimeType)
{
    static const QStringList types = {QStringLiteral("image/jpeg"), QStringLiteral("image/png"), QStringLiteral("image/gif"),
                                      QStringLiteral("image/webp"), QStringLiteral("image/bmp")};
    return types.contains(mimeType.toLower());
}

QString Previews::thumbnail(const QByteArray &data, const QString &mimeType)
{
    if (!hasThumbnail(mimeType)) {
        return {};
    }
    QBuffer in;
    in.setData(data);
    in.open(QIODevice::ReadOnly);
    QImageReader reader(&in);
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    if (size.isValid()) {
        // The shorter side fills the tile's square, but a long thin banner
        // doesn't get to be thousands of pixels long.
        const QSize filled = size.scaled(thumbnailSize, thumbnailSize, Qt::KeepAspectRatioByExpanding);
        if (filled.width() < size.width() && filled.width() < 2000 && filled.height() < 2000) {
            reader.setScaledSize(filled);
        }
    }
    QImage image = reader.read();
    if (image.isNull()) {
        return {};
    }
    image = image.scaled(thumbnailSize, thumbnailSize, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    image = image.copy((image.width() - thumbnailSize) / 2, (image.height() - thumbnailSize) / 2, thumbnailSize, thumbnailSize);
    QByteArray png;
    QBuffer out(&png);
    out.open(QIODevice::WriteOnly);
    image.save(&out, "PNG");
    return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
}

void AttachmentPreview::setUrl(const QUrl &url)
{
    if (url == m_url) {
        return;
    }
    m_url = url;
    m_kind.clear();
    m_text.clear();
    m_truncated = false;
    const int generation = ++m_generation;
    Q_EMIT urlChanged();
    Q_EMIT changed();
    if (url.isEmpty()) {
        return;
    }
    QPointer<AttachmentPreview> self(this);
    QThreadPool::globalInstance()->start([path = url.toLocalFile(), self, generation] {
        const Result r = inspect(path);
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, generation, r] {
            if (!self || self->m_generation != generation) {
                return;
            }
            self->m_kind = r.kind;
            self->m_text = r.text;
            self->m_truncated = r.truncated;
            Q_EMIT self->changed();
        }, Qt::QueuedConnection);
    });
}
