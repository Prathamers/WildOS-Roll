import QtQuick
import QtQuick.Layouts
import org.kde.plasma.private.battery
import WildOS.Settings
import WildOS.UI as UI

// What the lock screen shows, in [LockScreen] of wildosrc, which its
// LockOptions.qml reads each time the screen locks. A missing key means what
// it always showed. Whether notifications say what they are about is not kept
// here: that is Quiet lock screen in Advanced protection, and this changes
// the same choice.
Item {
    id: card

    implicitHeight: box.implicitHeight

    property int revision: 0

    // As LockOptions.qml reads them, down to a damaged value counting as
    // not set.
    function chosen(key: string): string {
        return String(System.config("wildosrc", "LockScreen", key, "")).trim().toLowerCase();
    }
    function choice(key: string, fallback: bool): bool {
        const value = revision >= 0 ? chosen(key) : "";
        return value === "true" ? true : value === "false" ? false : fallback;
    }
    // Plasma's own setting for the same thing, where nothing is chosen here.
    function plasma(key: string): bool {
        return System.config("kscreenlockerrc", "Greeter/LnF/General", key, true);
    }
    function set(key: string, value: var): void {
        System.setConfig("wildosrc", "LockScreen", key, value);
        revision++;
    }

    readonly property bool clock: choice("Clock", plasma("alwaysShowClock"))
    readonly property bool date: choice("Date", plasma("alwaysShowClock"))
    readonly property bool weather: choice("Weather", false)
    readonly property bool media: choice("Media", plasma("showMediaControls"))
    readonly property bool network: choice("Network", true)
    readonly property bool battery: choice("Battery", true)
    readonly property bool hasBattery: batteryControl.hasInternalBatteries

    readonly property bool notificationsOn: revision >= 0 && ["", "true"].includes(chosen("Notifications"))
    // "off", "quiet" or "full"
    readonly property string notifications: !notificationsOn ? "off" : Advanced.values.quiet_lock === "off" ? "full" : "quiet"

    readonly property string weatherPlace: revision >= 0 ? System.config("wildosrc", "LockScreen", "WeatherPlace", "") : ""
    readonly property string weatherUnit: revision >= 0 ? System.config("wildosrc", "LockScreen", "WeatherUnit", "") : ""
    readonly property string weatherSource: {
        try {
            return revision >= 0 ? decodeURIComponent(System.config("wildosrc", "LockScreen", "WeatherSource", "")) : "";
        } catch (e) {
            return "";
        }
    }

    // Weather was switched on or its place changed, and the reading for the
    // lock screen is new.
    signal weatherSaved()

    // The place the weather widget or the top bar shows, so it is not asked
    // for twice.
    function knownPlace(): var {
        const widget = key => System.config("wildosedgewidgetsrc", "Widget/weather", key, "");
        if (widget("Source").length > 0) {
            return { source: widget("Source"), place: widget("Place"), unit: widget("Unit") };
        }
        try {
            const layout = JSON.parse(System.config("wildosrc", "TopBar", "Layout", ""));
            for (const region in layout) {
                for (const item of Array.isArray(layout[region]) ? layout[region] : []) {
                    if (item && item.type === "weather" && item.source) {
                        return { source: String(item.source), place: String(item.place || ""), unit: String(item.unit || "") };
                    }
                }
            }
        } catch (e) {
            // No layout saved, or not one this can read.
        }
        return null;
    }

    function useWeather(choice: var): void {
        System.setConfig("wildosrc", "LockScreen", "WeatherSource", encodeURIComponent(choice.source));
        System.setConfig("wildosrc", "LockScreen", "WeatherPlace", choice.place);
        System.setConfig("wildosrc", "LockScreen", "WeatherUnit", choice.unit || "");
        set("Weather", true);
    }

    function switchWeather(on: bool): void {
        if (!on || weatherSource.length > 0) {
            set("Weather", on);
            return;
        }
        const known = knownPlace();
        if (known !== null) {
            useWeather(known);
        } else {
            placeDialog.open();
        }
    }

    // "quiet" or "full" while the admin password for it is asked for.
    property string awaiting: ""

    function setNotifications(value: string): void {
        if (value === "off") {
            set("Notifications", false);
            return;
        }
        const quiet = value === "quiet";
        if ((Advanced.values.quiet_lock !== "off") === quiet) {
            set("Notifications", true);
            return;
        }
        // They come back on only once the other half of the choice is made,
        // so a password that is not given never shows more than before.
        awaiting = value;
        Advanced.set("quiet_lock", quiet);
    }

    Connections {
        target: Advanced
        function onChanged() {
            if (card.awaiting.length > 0 && !Advanced.busy) {
                const now = Advanced.values.quiet_lock === "off" ? "full" : "quiet";
                if (now === card.awaiting) {
                    card.set("Notifications", true);
                }
                card.awaiting = "";
            }
            notificationsBox.follow();
        }
    }

    BatteryControlModel {
        id: batteryControl
    }

    WeatherPlaceDialog {
        id: placeDialog
        onPicked: choice => card.useWeather(choice)
    }

    // Fetches the weather and saves it for the lock screen, as the taskbar
    // does from then on, so it is there the first time the screen locks.
    Loader {
        id: feed
        active: card.weather && card.weatherSource.length > 0
        source: "file:///usr/share/plasma/plasmoids/org.wildos.topbar/contents/ui/bar/readings/LockWeather.qml"
        onLoaded: {
            item.unit = Qt.binding(() => card.weatherUnit);
            item.weatherSource = Qt.binding(() => card.weatherSource);
        }

        Connections {
            target: feed.item
            ignoreUnknownSignals: true
            function onSaved() {
                card.weatherSaved();
            }
        }
    }

    component PartRow: UI.SettingRow {
        id: row

        property bool on
        // What goes before the switch.
        property alias extra: extraRow.data
        property bool extraShown: false
        signal switched(bool on)

        function follow(): void {
            toggle.checked = Qt.binding(() => row.on);
        }

        status: on ? qsTr("On") : qsTr("Off")

        Row {
            id: extraRow
            anchors.verticalCenter: parent.verticalCenter
            visible: row.extraShown
        }

        UI.Toggle {
            id: toggle
            anchors.verticalCenter: parent.verticalCenter
            checked: row.on
            Accessible.name: row.title
            onToggled: {
                row.switched(checked);
                row.follow();
            }
        }
    }

    UI.Card {
        id: box
        width: parent.width

        Column {
            width: parent.width

            PartRow {
                title: qsTr("Clock")
                description: qsTr("12 or 24 hours, as in Time and language")
                on: card.clock
                onSwitched: on => card.set("Clock", on)
            }

            PartRow {
                title: qsTr("Date")
                on: card.date
                onSwitched: on => card.set("Date", on)
            }

            PartRow {
                title: qsTr("Weather")
                description: card.weather && card.weatherPlace.length > 0
                    ? qsTr("For %1. The lock screen shows the temperature and conditions, never the place.").arg(card.weatherPlace)
                    : qsTr("The temperature and conditions, never the place")
                on: card.weather
                onSwitched: on => card.switchWeather(on)

                // No word here while the button is, which would part it from
                // its switch.
                status: card.weather ? "" : qsTr("Off")
                extraShown: card.weather
                extra: UI.Button {
                    size: "small"
                    text: qsTr("Change the place")
                    onClicked: placeDialog.open()
                }
            }

            UI.SettingRow {
                title: qsTr("Notifications")
                description: card.notifications === "off" ? qsTr("Nothing shows on the lock screen when one arrives")
                    : card.notifications === "quiet" ? qsTr("Shows how many arrived and from which apps, never what they say")
                    : qsTr("Anyone who can see the screen can read them")

                UI.ComboBox {
                    id: notificationsBox
                    anchors.verticalCenter: parent.verticalCenter
                    enabled: !Advanced.busy
                    Accessible.name: qsTr("Notifications")
                    // Without the helper the content stays as it is.
                    model: [
                        { value: "off", text: qsTr("Off") },
                        { value: "quiet", text: qsTr("Hide what they say") },
                        { value: "full", text: qsTr("Show what they say") }
                    ].filter(o => Advanced.available || o.value === "off" || (o.value === "full") === (Advanced.values.quiet_lock === "off"))

                    function follow(): void {
                        currentIndex = Qt.binding(() => model ? model.findIndex(o => o.value === card.notifications) : -1);
                    }
                    Component.onCompleted: follow()
                    onActivated: index => {
                        card.setNotifications(model[index].value);
                        follow();
                    }
                }
            }

            PartRow {
                title: qsTr("Now playing")
                description: qsTr("Music and videos, with buttons to pause and skip")
                on: card.media
                onSwitched: on => card.set("Media", on)
            }

            PartRow {
                title: qsTr("Network")
                description: qsTr("Whether this PC is connected, never to what")
                on: card.network
                onSwitched: on => card.set("Network", on)
            }

            PartRow {
                visible: card.hasBattery
                title: qsTr("Battery")
                on: card.battery
                onSwitched: on => card.set("Battery", on)
            }
        }
    }
}
