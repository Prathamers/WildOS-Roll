import QtQuick
import org.kde.bluezqt as BluezQt

// Turns Bluetooth on and off for Home and the Bluetooth page. Off is two
// steps: the adapter powers down, then the radio is blocked, which keeps it
// off after a restart. Blocking it straight away cuts the power on laptops
// with a radio switch of their own (ThinkPads) while the adapter still has
// commands to answer, and the kernel then spends ten seconds resetting it
// (#505). Quick settings does the same in its BluetoothBackend.
Timer {
    id: off

    readonly property var manager: BluezQt.Manager
    property int waited: 0

    function set(enabled: bool): void {
        stop();
        if (enabled) {
            manager.bluetoothBlocked = false;
        }
        for (const adapter of manager.adapters) {
            adapter.powered = enabled;
        }
        if (!enabled) {
            waited = 0;
            start();
        }
    }

    interval: 100
    repeat: true
    onTriggered: {
        waited += interval;
        // An adapter that never answers is blocked all the same.
        if (waited >= 3000 || !manager.adapters.some(adapter => adapter.powered)) {
            stop();
            manager.bluetoothBlocked = true;
        }
    }
}
