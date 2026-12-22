#include "keystate.h"

#include "qwayland-keystate.h"

#include <KConfigGroup>
#include <KModifierKeyInfo>
#include <KSharedConfig>

#include <QFileInfo>
#include <QGuiApplication>
#include <QWaylandClientExtensionTemplate>

#include <functional>

namespace
{
bool gaming()
{
    return QFileInfo::exists(qEnvironmentVariable("XDG_RUNTIME_DIR") + QStringLiteral("/wildos-gaming"));
}
}

// Version 4 adds the destructor; the keys watched here are in all versions.
class LockWatcher : public QWaylandClientExtensionTemplate<LockWatcher>, public QtWayland::org_kde_kwin_keystate
{
public:
    explicit LockWatcher(std::function<void(bool capsLock, bool on)> report)
        : QWaylandClientExtensionTemplate<LockWatcher>(4)
        , m_report(std::move(report))
    {
        connect(this, &QWaylandClientExtension::activeChanged, this, [this] {
            if (isActive()) {
                fetchStates();
            }
        });
        initialize();
    }

    ~LockWatcher() override
    {
        if (isActive() && qGuiApp && QtWayland::org_kde_kwin_keystate::version() >= ORG_KDE_KWIN_KEYSTATE_DESTROY_SINCE_VERSION) {
            destroy();
        }
    }

protected:
    void org_kde_kwin_keystate_stateChanged(uint32_t key, uint32_t state) override
    {
        if (key == key_capslock || key == key_numlock) {
            m_report(key == key_capslock, state == state_locked);
        }
    }

private:
    std::function<void(bool, bool)> m_report;
};

KeyState::KeyState(QObject *parent)
    : QObject(parent)
    , m_config(KConfigWatcher::create(KSharedConfig::openConfig(QStringLiteral("wildosrc"))))
{
    connect(m_config.data(), &KConfigWatcher::configChanged, this, [this](const KConfigGroup &group) {
        if (group.name() == QLatin1String("Keyboard")) {
            readSettings();
        }
    });
    readSettings();
    if (QGuiApplication::platformName().startsWith(QLatin1String("wayland"))) {
        m_watcher = std::make_unique<LockWatcher>([this](bool capsLock, bool on) {
            update(capsLock, on);
        });
        return;
    }
    m_info = new KModifierKeyInfo(this);
    m_caps = m_info->isKeyLocked(Qt::Key_CapsLock);
    m_num = m_info->isKeyLocked(Qt::Key_NumLock);
    connect(m_info, &KModifierKeyInfo::keyLocked, this, [this](Qt::Key key, bool locked) {
        if (key == Qt::Key_CapsLock || key == Qt::Key_NumLock) {
            update(key == Qt::Key_CapsLock, locked);
        }
    });
}

KeyState::~KeyState() = default;

void KeyState::readSettings()
{
    m_message = m_config->config()->group(QStringLiteral("Keyboard")).readEntry("LockKeysMessage", true);
}

void KeyState::update(bool capsLock, bool on)
{
    std::optional<bool> &known = capsLock ? m_caps : m_num;
    if (known == on) {
        return;
    }
    // The first answer is how the key already was, not a press of it.
    const bool pressed = known.has_value();
    const bool changed = known.value_or(false) != on;
    known = on;
    if (changed) {
        Q_EMIT capsLock ? capsLockChanged() : numLockChanged();
    }
    if (pressed && m_message && !gaming()) {
        Q_EMIT toggled(capsLock, on);
    }
}
