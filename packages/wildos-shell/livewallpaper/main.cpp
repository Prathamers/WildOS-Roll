// live-wallpaper: the parts of a video wallpaper that must not happen inside
// plasmashell.
//
//   live-wallpaper check VIDEO    plays its first moments
//   live-wallpaper prepare VIDEO  the same, and makes the still picture
//                                 from it (livepicture.h), whose path it
//                                 prints
//   live-wallpaper set VIDEO      the same, and makes that every screen's
//                                 wallpaper
//
// Exits with 0, or 2 when the video can't be played, 3 when there is no such
// file, 4 when it is on another computer and 1 when anything else failed.
#include "livepicture.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QMediaPlayer>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <QVideoFrame>
#include <QVideoSink>

namespace
{
enum Outcome { Done = 0, Failed = 1, Unplayable = 2, NotThere = 3, OnNetwork = 4 };

// Enough to know the decoder follows it, over in about a second.
constexpr int framesTried = 12;
constexpr int patienceMs = 12000;
constexpr QSize largestPicture(3840, 2160);

// How light a picture is, 0 to 255. Many videos fade in from black, which
// would make a black lock screen.
int brightness(const QImage &image)
{
    const QImage small = image.scaled(32, 32, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8);
    int total = 0;
    for (int y = 0; y < small.height(); ++y) {
        for (int x = 0; x < small.width(); ++x) {
            total += small.constScanLine(y)[x];
        }
    }
    return small.isNull() ? 0 : total / (small.width() * small.height());
}

class Attempt : public QObject
{
public:
    Attempt(const QString &video, bool wantPicture)
        : m_wantPicture(wantPicture)
    {
        m_player.setVideoSink(&m_sink);
        // A clip shorter than the frames tried goes round.
        m_player.setLoops(QMediaPlayer::Infinite);
        connect(&m_sink, &QVideoSink::videoFrameChanged, this, &Attempt::frame, Qt::QueuedConnection);
        connect(&m_player, &QMediaPlayer::errorOccurred, this, [this] {
            finish(false);
        }, Qt::QueuedConnection);
        connect(&m_player, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
            // Music in the same kinds of file, and a single picture, which
            // would go round as fast as it could be decoded.
            if (status == QMediaPlayer::LoadedMedia && (!m_player.hasVideo() || (m_player.duration() > 0 && m_player.duration() < 200))) {
                finish(false);
            }
        }, Qt::QueuedConnection);
        QTimer::singleShot(patienceMs, this, [this] {
            finish(m_frames > 0 && !m_wantPicture);
        });
        m_player.setSource(QUrl::fromLocalFile(video));
        m_player.play();
    }

    bool played() const { return m_played; }
    QImage picture() const { return m_picture; }

private:
    void frame()
    {
        const QVideoFrame frame = m_sink.videoFrame();
        if (m_over || !frame.isValid() || frame.size().isEmpty()) {
            return;
        }
        ++m_frames;
        // The first frame, so the video starts where the picture was. When
        // that is dark, the lightest of a few further in.
        if (m_wantPicture && !m_waitingForSeek && (m_frames == 1 || m_looking)) {
            const QImage image = frame.toImage();
            const int light = brightness(image);
            if (!image.isNull() && light > m_light) {
                m_light = light;
                m_picture = image;
            }
            m_looking = m_light < 24 && m_place < 3 && m_player.duration() > 0;
            if (m_looking) {
                static constexpr double places[] = {0.1, 0.3, 0.6};
                m_waitingForSeek = true;
                m_player.setPosition(qint64(m_player.duration() * places[m_place++]));
                // Frames from before the jump are still on their way.
                QTimer::singleShot(400, this, [this] {
                    m_waitingForSeek = false;
                });
            }
        }
        if (m_frames >= framesTried && !m_looking) {
            finish(true);
        }
    }

    void finish(bool played)
    {
        if (!m_over) {
            m_over = true;
            m_played = played && (!m_wantPicture || !m_picture.isNull());
            qApp->quit();
        }
    }

    QMediaPlayer m_player;
    QVideoSink m_sink;
    QImage m_picture;
    const bool m_wantPicture;
    bool m_over = false;
    bool m_played = false;
    bool m_looking = false;
    bool m_waitingForSeek = false;
    int m_frames = 0;
    int m_place = 0;
    int m_light = -1;
};

QByteArray contents(const QString &name)
{
    QFile file(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QLatin1Char('/') + name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// The pictures of videos nobody uses any more. One made in the last hour is
// kept: Settings may not have put it in the settings yet.
void clearOut()
{
    QDir root(LivePicture::root());
    QStringList kept;
    const auto folders = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &folder : folders) {
        if (folder.lastModified().secsTo(QDateTime::currentDateTime()) > 3600) {
            kept << folder.fileName();
        }
    }
    const QStringList unused = LivePicture::unused(kept, {contents(QStringLiteral("plasma-org.kde.plasma.desktop-appletsrc")),
                                                          contents(QStringLiteral("wildosrc")), contents(QStringLiteral("kscreenlockerrc"))});
    for (const QString &key : unused) {
        QDir(root.filePath(key)).removeRecursively();
    }
}

QString keep(const QImage &image, const QFileInfo &video)
{
    const QString path = LivePicture::pictureFor(LivePicture::keyFor(video.filePath(), video.size(), video.lastModified().toSecsSinceEpoch()),
                                                 video.filePath());
    const QString folder = QFileInfo(path).path();
    if (!QDir().mkpath(folder)) {
        return {};
    }
    const QString link = folder + QStringLiteral("/video");
    if (!QFileInfo(link).isSymLink() && !QFile::link(video.filePath(), link)) {
        return {};
    }
    QSaveFile file(path);
    const bool large = image.width() > largestPicture.width() || image.height() > largestPicture.height();
    const QImage picture = large ? image.scaled(largestPicture, Qt::KeepAspectRatio, Qt::SmoothTransformation) : image;
    if (!file.open(QIODevice::WriteOnly) || !picture.convertToFormat(QImage::Format_RGB32).save(&file, "JPG", 92) || !file.commit()) {
        return {};
    }
    return path;
}

bool setWallpaper(const QString &picture)
{
    QString url = QUrl::fromLocalFile(picture).toString(QUrl::FullyEncoded);
    url.replace(QLatin1Char('\''), QLatin1String("%27"));
    QDBusMessage message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.plasmashell"), QStringLiteral("/PlasmaShell"),
                                                          QStringLiteral("org.kde.PlasmaShell"), QStringLiteral("evaluateScript"));
    message << QStringLiteral("desktops().forEach(function (d) {"
                              "d.wallpaperPlugin = 'org.kde.image';"
                              "d.currentConfigGroup = ['Wallpaper', 'org.kde.image', 'General'];"
                              "d.writeConfig('Image', '")
            + url + QStringLiteral("'); d.reloadConfig(); });");
    return QDBusConnection::sessionBus().call(message).type() != QDBusMessage::ErrorMessage;
}
}

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    const QStringList arguments = app.arguments();
    const QString command = arguments.value(1);
    const bool check = command == QLatin1String("check");
    if (arguments.size() != 3 || (!check && command != QLatin1String("prepare") && command != QLatin1String("set"))) {
        return Failed;
    }
    const QFileInfo video(QFileInfo(arguments.at(2)).absoluteFilePath());
    if (!video.isFile()) {
        return NotThere;
    }
    if (LivePicture::networkFilesystem(QStorageInfo(video.filePath()).fileSystemType())) {
        return OnNetwork;
    }

    Attempt attempt(video.filePath(), !check);
    app.exec();
    if (!attempt.played()) {
        return Unplayable;
    }
    if (check) {
        return Done;
    }
    clearOut();
    const QString picture = keep(attempt.picture(), video);
    if (picture.isEmpty()) {
        return Failed;
    }
    QTextStream(stdout) << picture << Qt::endl;
    if (command == QLatin1String("set") && !setWallpaper(picture)) {
        return Failed;
    }
    return Done;
}
