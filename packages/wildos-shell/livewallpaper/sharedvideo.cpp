#include "sharedvideo.h"
#include "livepicture.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>
#include <QThreadPool>
#include <QUrl>
#include <QVideoFrame>

extern "C" {
#include <libavutil/cpu.h>
}
#include <malloc.h>

#include <algorithm>

using LiveRules::Show;

namespace
{
const QString tool = QStringLiteral("/usr/libexec/wildos/live-wallpaper");

// How long the video stays open once nobody sees it. Short enough to hand
// its memory to a game or a big app, long enough that maximising a window
// for a moment doesn't open it again.
constexpr int unseenMs = 30000;
// A drive pulled out, or a file cut short where its first seconds play.
constexpr int noFramesMs = 10000;
constexpr int lookMs = 15000;
constexpr int tryMs = 30000;
constexpr int briefMs = 60000;
}

std::shared_ptr<SharedVideo> SharedVideo::forFile(const QString &path)
{
    static QHash<QString, std::weak_ptr<SharedVideo>> videos;
    if (auto video = videos.value(path).lock()) {
        return video;
    }
    std::shared_ptr<SharedVideo> video(new SharedVideo(path));
    videos.insert(path, video);
    return video;
}

SharedVideo::SharedVideo(const QString &path)
    : m_path(path)
    , m_guard(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + QStringLiteral("/wildos-live-wallpaper-")
                  + LivePicture::keyFor(path, 0, 0),
              QCoreApplication::applicationPid())
{
    m_unseen.setSingleShot(true);
    m_unseen.setInterval(unseenMs);
    connect(&m_unseen, &QTimer::timeout, this, [this] {
        close(State::Closed);
    });
    m_noFrames.setSingleShot(true);
    m_noFrames.setInterval(noFramesMs);
    connect(&m_noFrames, &QTimer::timeout, this, [this] {
        lost("it stopped giving frames");
    });
    m_look.setInterval(lookMs);
    connect(&m_look, &QTimer::timeout, this, &SharedVideo::lookForFile);
    // Quitting is not a crash.
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        close(State::Refused);
    });
}

SharedVideo::~SharedVideo()
{
    close(State::Closed);
}

void SharedVideo::want(QObject *screen, QVideoSink *sink, Show show)
{
    m_screens.insert(screen, {sink, show});
    update();
}

void SharedVideo::leave(QObject *screen)
{
    m_screens.remove(screen);
    // What drew that screen can go any moment now.
    followScreen();
    update();
}

// Hardware decoding hands a screen its frames without a copy when the
// decoder knows what draws it. With several screens the first one gets
// that, and the others a copy.
void SharedVideo::followScreen()
{
    if (!m_sink) {
        return;
    }
    QRhi *rhi = nullptr;
    for (const Screen &screen : std::as_const(m_screens)) {
        if (screen.sink && screen.show != Show::Still) {
            rhi = screen.sink->rhi();
        }
        if (rhi) {
            break;
        }
    }
    if (m_sink->rhi() != rhi) {
        m_sink->setRhi(rhi);
    }
}

bool SharedVideo::wanted(Show show) const
{
    for (const Screen &screen : m_screens) {
        if (screen.show == show) {
            return true;
        }
    }
    return false;
}

void SharedVideo::update()
{
    const bool playing = wanted(Show::Playing);
    if (m_state == State::Missing) {
        if (playing && !m_look.isActive()) {
            m_look.start();
            lookForFile();
        } else if (!playing) {
            m_look.stop();
        }
        return;
    }
    if (playing && m_state == State::Closed) {
        tryFile();
        return;
    }
    if (m_state != State::Open) {
        return;
    }
    if (playing) {
        m_unseen.stop();
        if (m_player->playbackState() != QMediaPlayer::PlayingState) {
            m_noFrames.start();
            m_player->play();
        } else {
            // A screen that has just been uncovered shows the frame there is
            // rather than wait for the next.
            passFrame();
        }
        return;
    }
    m_noFrames.stop();
    m_player->pause();
    if (wanted(Show::Held)) {
        m_unseen.stop();
        passFrame();
    } else if (!wanted(Show::Unseen)) {
        close(State::Closed);
    } else if (!m_unseen.isActive()) {
        m_unseen.start();
    }
}

// A broken or half copied video can crash or hang the decoder, so another
// process plays its first moments before plasmashell opens it. Its own exit
// code says why not (main.cpp).
void SharedVideo::tryFile()
{
    m_state = State::Trying;
    m_try = new QProcess(this);
    QProcess *process = m_try;
    process->setStandardInputFile(QProcess::nullDevice());
    process->setStandardOutputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QProcess::nullDevice());
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        tried(status == QProcess::NormalExit ? code : -1);
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
            tried(-1);
        }
    });
    QTimer::singleShot(tryMs, process, &QProcess::kill);
    process->start(tool, {QStringLiteral("check"), m_path});
}

void SharedVideo::tried(int code)
{
    if (m_state != State::Trying) {
        return;
    }
    if (code == 0) {
        // Covered or locked in the meantime: tried again when it's wanted.
        m_state = State::Closed;
        if (wanted(Show::Playing)) {
            open();
        }
        return;
    }
    m_state = code == 3 ? State::Missing : State::Refused;
    qWarning("Live wallpaper: %s, so the still picture stays.", code == 3 ? "the video isn't there" : "the video can't be played");
    update();
}

void SharedVideo::open()
{
    if (!m_guard.begin(m_path)) {
        qWarning("Live wallpaper: plasmashell ended twice with this video open, so the still picture stays.");
        m_state = State::Refused;
        return;
    }
    m_state = State::Open;
    m_opened.start();
    // Without a hardware decoder FFmpeg takes a thread for each processor,
    // and every thread holds frames: 4K on 24 of them came to over a
    // gigabyte. Four keep up with 4K.
    av_cpu_force_count(std::min(4, QThread::idealThreadCount()));
    m_sink = std::make_unique<QVideoSink>();
    // The decoder's thread sends the frames; they are passed on from this
    // one, and only the newest if this one was busy.
    connect(m_sink.get(), &QVideoSink::videoFrameChanged, this, &SharedVideo::passFrame, Qt::QueuedConnection);

    // No audio output, so the sound isn't even decoded.
    m_player = std::make_unique<QMediaPlayer>();
    m_player->setLoops(QMediaPlayer::Infinite);
    m_player->setVideoSink(m_sink.get());
    connect(m_player.get(), &QMediaPlayer::errorOccurred, this, [this] {
        lost("the player gave up on it");
    }, Qt::QueuedConnection);
    connect(m_player.get(), &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
        if (status == QMediaPlayer::LoadedMedia && m_resume > 0) {
            m_player->setPosition(m_resume);
            m_resume = 0;
        }
    });
    followScreen();
    m_player->setSource(QUrl::fromLocalFile(m_path));
    update();
}

void SharedVideo::close(State state)
{
    m_unseen.stop();
    m_noFrames.stop();
    m_look.stop();
    if (m_try) {
        m_try->disconnect(this);
        m_try->kill();
        m_try->deleteLater();
    }
    if (m_player) {
        m_resume = m_player->position();
        m_player->disconnect(this);
        m_sink->disconnect(this);
        m_player.reset();
        m_sink.reset();
        m_guard.end();
        // The screens' own last frames keep the decoder's memory alive.
        for (const Screen &screen : std::as_const(m_screens)) {
            if (screen.sink) {
                screen.sink->setVideoFrame({});
            }
        }
        Q_EMIT closed();
        // The decoder's threads leave tens of megabytes of freed frames with
        // the allocator, and closing is for giving memory back. The screens
        // drop their last frames a moment later.
        QTimer::singleShot(2000, qApp, [] {
            malloc_trim(0);
        });
    }
    m_state = state;
}

void SharedVideo::lost(const char *why)
{
    if (m_state != State::Open) {
        return;
    }
    qWarning("Live wallpaper: %s, so the still picture is back.", why);
    // Gone, or there but broken further in: it is looked for again, but not
    // for ever when it never lasts.
    m_losses = m_opened.elapsed() < briefMs ? m_losses + 1 : 1;
    close(m_losses < 3 ? State::Missing : State::Refused);
    m_resume = 0;
    update();
}

void SharedVideo::lookForFile()
{
    // On another thread: a drive that is waking up can take seconds.
    QThreadPool::globalInstance()->start([path = m_path, self = QPointer<SharedVideo>(this)] {
        const bool there = QFileInfo::exists(path);
        QMetaObject::invokeMethod(qApp, [self, there] {
            if (self && there && self->m_state == State::Missing) {
                self->m_look.stop();
                self->m_state = State::Closed;
                self->update();
            }
        }, Qt::QueuedConnection);
    });
}

void SharedVideo::passFrame()
{
    if (m_state != State::Open) {
        return;
    }
    const QVideoFrame frame = m_sink->videoFrame();
    if (!frame.isValid()) {
        return;
    }
    if (m_player->playbackState() == QMediaPlayer::PlayingState) {
        m_noFrames.start();
    }
    followScreen();
    // Emitting can bring a screen back here, which changes the list.
    const auto screens = m_screens;
    for (auto it = screens.cbegin(); it != screens.cend(); ++it) {
        const Screen &screen = it.value();
        if (!screen.sink || (screen.show != Show::Playing && screen.show != Show::Held)) {
            continue;
        }
        screen.sink->setVideoFrame(frame);
        Q_EMIT shown(it.key());
    }
}
