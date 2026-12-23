#pragma once

#include "crashguard.h"
#include "rules.h"

#include <QElapsedTimer>
#include <QHash>
#include <QMediaPlayer>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVideoSink>

#include <memory>

class QProcess;

// One video, decoded once however many screens show it. Each screen says
// what it wants (LiveRules::Show) and is handed the frames while it plays.
class SharedVideo : public QObject
{
    Q_OBJECT

public:
    static std::shared_ptr<SharedVideo> forFile(const QString &path);
    ~SharedVideo() override;

    // `sink` is the screen's VideoOutput; `screen` tells the screens apart.
    void want(QObject *screen, QVideoSink *sink, LiveRules::Show show);
    void leave(QObject *screen);

Q_SIGNALS:
    // A frame went to this screen's sink.
    void shown(QObject *screen);
    // The video is closed: every screen goes back to the still picture.
    void closed();

private:
    enum class State {
        Closed,
        // Being tried by live-wallpaper, away from plasmashell.
        Trying,
        Open,
        // Deleted, or on a drive that isn't connected.
        Missing,
        // It can't be played, so it is left alone.
        Refused,
    };
    struct Screen {
        QPointer<QVideoSink> sink;
        LiveRules::Show show = LiveRules::Show::Still;
    };

    explicit SharedVideo(const QString &path);

    bool wanted(LiveRules::Show show) const;
    void update();
    void tryFile();
    void tried(int code);
    void open();
    void close(State state);
    void lost(const char *why);
    void lookForFile();
    void followScreen();
    void passFrame();

    const QString m_path;
    CrashGuard m_guard;
    State m_state = State::Closed;
    QHash<QObject *, Screen> m_screens;
    std::unique_ptr<QMediaPlayer> m_player;
    std::unique_ptr<QVideoSink> m_sink;
    QPointer<QProcess> m_try;
    // Where to pick up after the video was closed because nobody saw it.
    qint64 m_resume = 0;
    QElapsedTimer m_opened;
    int m_losses = 0;
    QTimer m_unseen;
    QTimer m_noFrames;
    QTimer m_look;
};
