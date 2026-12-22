import QtQuick
import QtCore

// What the lock screen shows, from Personalisation > Lock screen: the
// [LockScreen] group of wildosrc, where a missing key means the look the lock
// screen always had. Only read, never written. A value that is neither true
// nor false counts as not set, except for notifications, where the more
// private answer is to show none.
//
// Nothing the lock screen needs to be unlocked is decided here, and
// LockScreenUi does without this file if it cannot be loaded.
Item {
    id: options

    // Plasma's own two settings (kscreenlockerrc), which stand until the same
    // thing is chosen in Settings.
    property bool plasmaClock: true
    property bool plasmaMedia: true

    readonly property bool clock: choice("Clock", plasmaClock)
    readonly property bool date: choice("Date", plasmaClock)
    readonly property bool weather: choice("Weather", false)
    readonly property bool notifications: chosen("Notifications") === "" || chosen("Notifications") === "true"
    readonly property bool media: choice("Media", plasmaMedia)
    readonly property bool network: choice("Network", true)
    readonly property bool battery: choice("Battery", true)

    function chosen(key: string): string {
        return String(store.value(key, "")).trim().toLowerCase();
    }

    function choice(key: string, fallback: bool): bool {
        const value = chosen(key);
        return value === "true" ? true : value === "false" ? false : fallback;
    }

    Settings {
        id: store
        location: StandardPaths.writableLocation(StandardPaths.GenericConfigLocation) + "/wildosrc"
        category: "LockScreen"
    }
}
