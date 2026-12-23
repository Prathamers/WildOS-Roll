#include "livewallpaper.h"
#include "livepicture.h"
#include "rules.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QFileInfo>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QStandardPaths>

namespace
{
QString runtimeFolder()
{
    return QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
}

// On the render thread. Mesa's llvmpipe and the like draw on the processor.
bool drawnByProcessor(QQuickWindow *window)
{
    if (window->rendererInterface()->graphicsApi() == QSGRendererInterface::Software) {
        return true;
    }
    QOpenGLContext *context = QOpenGLContext::currentContext();
    if (!context) {
        return false;
    }
    const auto *name = reinterpret_cast<const char *>(context->functions()->glGetString(GL_RENDERER));
    const QByteArray renderer = QByteArray(name ? name : "").toLower();
    return renderer.contains("llvmpipe") || renderer.contains("softpipe") || renderer.contains("swiftshader") || renderer.contains("software");
}
}

LiveWallpaper::LiveWallpaper(QQuickItem *parent)
    : QQuickItem(parent)
    , m_config(KConfigWatcher::create(KSharedConfig::openConfig(QStringLiteral("wildosrc"))))
{
    connect(this, &LiveWallpaper::pictureChanged, this, &LiveWallpaper::readPicture);
    connect(this, &LiveWallpaper::inputChanged, this, &LiveWallpaper::update);
    connect(m_config.data(), &KConfigWatcher::configChanged, this, [this](const KConfigGroup &group) {
        if (group.name() == QLatin1String("LiveWallpaper")) {
            readSettings();
        }
    });
    readSettings();
    // wildos-game-performance leaves wildos-gaming there while a game runs.
    if (m_runtime.addPath(runtimeFolder())) {
        connect(&m_runtime, &QFileSystemWatcher::directoryChanged, this, &LiveWallpaper::readGaming);
        readGaming();
    }
}

LiveWallpaper::~LiveWallpaper()
{
    if (m_video) {
        m_video->leave(this);
    }
}

bool LiveWallpaper::hides(const QVariantList &windows, const QRectF &screen) const
{
    QList<QRect> rects;
    for (const QVariant &window : windows) {
        rects << window.toRectF().toRect();
    }
    return LiveRules::covered(rects, screen.toRect());
}

void LiveWallpaper::componentComplete()
{
    QQuickItem::componentComplete();
    readPicture();
}

void LiveWallpaper::itemChange(ItemChange change, const ItemChangeData &value)
{
    if (change == ItemSceneChange) {
        disconnect(m_rendering);
        if (value.window) {
            askRenderer();
        }
    }
    QQuickItem::itemChange(change, value);
}

void LiveWallpaper::askRenderer()
{
    QQuickWindow *window = this->window();
    m_rendering = connect(window, &QQuickWindow::beforeRendering, this, [this, window] {
        const bool software = drawnByProcessor(window);
        QMetaObject::invokeMethod(this, [this, software] {
            disconnect(m_rendering);
            setSoftware(software);
        }, Qt::QueuedConnection);
    }, Qt::DirectConnection);
    window->update();
}

void LiveWallpaper::setSoftware(bool software)
{
    if (software != m_software) {
        m_software = software;
        update();
    }
}

void LiveWallpaper::readPicture()
{
    if (!isComponentComplete()) {
        return;
    }
    const QString path = LivePicture::videoFor(m_picture);
    std::shared_ptr<SharedVideo> video = path.isEmpty() ? nullptr : SharedVideo::forFile(path);
    if (video == m_video) {
        return;
    }
    // At once, so the old video isn't over the new picture.
    setShowing(false);
    if (m_video) {
        m_video->disconnect(this);
        m_video->leave(this);
    }
    m_video = video;
    if (m_video) {
        connect(m_video.get(), &SharedVideo::shown, this, [this](QObject *screen) {
            if (screen == this) {
                setShowing(true);
            }
        });
        connect(m_video.get(), &SharedVideo::closed, this, [this] {
            setShowing(false);
        });
    }
    update();
}

void LiveWallpaper::readSettings()
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    config->reparseConfiguration();
    const bool pause = config->group(QStringLiteral("LiveWallpaper")).readEntry("PauseOnBattery", true);
    if (pause != m_pauseOnBattery) {
        m_pauseOnBattery = pause;
        update();
    }
}

void LiveWallpaper::readGaming()
{
    const bool gaming = QFileInfo::exists(runtimeFolder() + QStringLiteral("/wildos-gaming"));
    if (gaming != m_gaming) {
        m_gaming = gaming;
        update();
    }
}

void LiveWallpaper::update()
{
    if (!m_video || !isComponentComplete()) {
        return;
    }
    const LiveRules::Now now{
        .software = m_software,
        .reducedMotion = m_reducedMotion,
        .splash = m_splash,
        .locked = m_locked,
        .screenOff = m_screenOff,
        .covered = m_covered,
        .gaming = m_gaming,
        .onBattery = m_onBattery,
        .powerSaver = m_powerSaver,
        .pauseOnBattery = m_pauseOnBattery,
    };
    const LiveRules::Show show = LiveRules::decide(now);
    if (show == LiveRules::Show::Still) {
        setShowing(false);
    }
    m_video->want(this, m_sink, show);
}

void LiveWallpaper::setShowing(bool showing)
{
    if (showing != m_showing) {
        m_showing = showing;
        Q_EMIT showingChanged();
    }
}
