#pragma once

#include "sharedvideo.h"

#include <KConfigWatcher>

#include <QFileSystemWatcher>
#include <QPointer>
#include <QQuickItem>
#include <QVariantList>
#include <QVideoSink>

#include <memory>

// One screen's part in a video wallpaper: from the picture in the
// wallpaper's settings, what the session is doing and the windows on the
// screen, it decides whether the video plays and passes its frames to
// `sink`. LiveVideo.qml fills the properties in.
class LiveWallpaper : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT

    // The wallpaper's picture, as org.kde.image keeps it.
    Q_PROPERTY(QString picture MEMBER m_picture NOTIFY pictureChanged)
    Q_PROPERTY(QVideoSink *sink MEMBER m_sink NOTIFY inputChanged)
    Q_PROPERTY(bool splash MEMBER m_splash NOTIFY inputChanged)
    Q_PROPERTY(bool locked MEMBER m_locked NOTIFY inputChanged)
    Q_PROPERTY(bool screenOff MEMBER m_screenOff NOTIFY inputChanged)
    Q_PROPERTY(bool covered MEMBER m_covered NOTIFY inputChanged)
    Q_PROPERTY(bool onBattery MEMBER m_onBattery NOTIFY inputChanged)
    Q_PROPERTY(bool powerSaver MEMBER m_powerSaver NOTIFY inputChanged)
    Q_PROPERTY(bool reducedMotion MEMBER m_reducedMotion NOTIFY inputChanged)
    // `sink` holds a frame of this picture's video.
    Q_PROPERTY(bool showing READ showing NOTIFY showingChanged)

public:
    explicit LiveWallpaper(QQuickItem *parent = nullptr);
    ~LiveWallpaper() override;

    bool showing() const { return m_showing; }

    // The windows, as rects, hide this screen's desktop.
    Q_INVOKABLE bool hides(const QVariantList &windows, const QRectF &screen) const;

Q_SIGNALS:
    void pictureChanged();
    void inputChanged();
    void showingChanged();

protected:
    void componentComplete() override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;

private:
    void readPicture();
    void readSettings();
    void readGaming();
    void update();
    void setShowing(bool showing);
    void setSoftware(bool software);
    void askRenderer();

    std::shared_ptr<SharedVideo> m_video;
    QString m_picture;
    QVideoSink *m_sink = nullptr;
    KConfigWatcher::Ptr m_config;
    QFileSystemWatcher m_runtime;
    QMetaObject::Connection m_rendering;
    bool m_splash = false;
    bool m_locked = false;
    bool m_screenOff = false;
    bool m_covered = false;
    bool m_onBattery = false;
    bool m_powerSaver = false;
    bool m_reducedMotion = false;
    bool m_gaming = false;
    bool m_pauseOnBattery = true;
    // Until the window has said what draws it, no video is opened.
    bool m_software = true;
    bool m_showing = false;
};
