#pragma once

#include <KConfigWatcher>

#include <QObject>
#include <QQmlEngine>

#include <memory>
#include <optional>

class KModifierKeyInfo;
class LockWatcher;

// Whether Caps Lock and Num Lock are on, for the indicator in the middle of
// the screen. It asks the compositor (KWin's key state protocol on Wayland,
// XKB through KModifierKeyInfo under X11), so it sees every keyboard, not
// just key presses in this process.
//
// On Wayland the protocol is read here rather than through KModifierKeyInfo,
// which says both are off until KWin's first answer and then reports that
// answer as a change, so "Num Lock on" showed at every sign-in (#414).
class KeyState : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(bool capsLock READ capsLock NOTIFY capsLockChanged)
    Q_PROPERTY(bool numLock READ numLock NOTIFY numLockChanged)

public:
    explicit KeyState(QObject *parent = nullptr);
    ~KeyState() override;

    bool capsLock() const { return m_caps.value_or(false); }
    bool numLock() const { return m_num.value_or(false); }

Q_SIGNALS:
    void capsLockChanged();
    void numLockChanged();
    // Only real changes, never the state read at start-up, and none while a
    // Steam game runs (wildos-proton's game mode marker): games use Num Lock
    // and Caps Lock as keys, and the card over them took their focus. None
    // either while Settings > Keyboard has the message switched off: wildosrc
    // [Keyboard] LockKeysMessage, on unless it says otherwise.
    void toggled(bool capsLock, bool on);

private:
    void readSettings();
    void update(bool capsLock, bool on);

    KModifierKeyInfo *m_info = nullptr;
    std::unique_ptr<LockWatcher> m_watcher;
    KConfigWatcher::Ptr m_config;
    bool m_message = true;
    // Unset until the compositor has said.
    std::optional<bool> m_caps;
    std::optional<bool> m_num;
};
