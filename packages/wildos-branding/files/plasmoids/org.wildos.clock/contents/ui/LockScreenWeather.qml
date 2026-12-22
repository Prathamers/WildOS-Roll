import QtQuick
import QtCore

// The weather for the lock screen, kept up to date from here because the lock
// screen itself never goes online and the clock is always on the taskbar.
// Does nothing until it is turned on in Personalisation > Lock screen
// ([LockScreen] in wildosrc), which is looked at once a minute.
Item {
    id: feed

    property date now: new Date()

    property bool wanted: false
    property string source: ""
    property string unit: ""
    property int minute: -1

    function readOptions(): void {
        options.sync();
        // Encoded by Settings: a place has commas, which this format would
        // split it at.
        let place = "";
        try {
            place = decodeURIComponent(String(options.value("WeatherSource", "")));
        } catch (e) {
            place = "";
        }
        source = place;
        unit = String(options.value("WeatherUnit", ""));
        wanted = String(options.value("Weather", "")) === "true" && place.length > 0;
    }

    onNowChanged: {
        const minute = Math.floor(now.getTime() / 60000);
        if (minute !== feed.minute) {
            feed.minute = minute;
            readOptions();
        }
    }

    Component.onCompleted: readOptions()

    Settings {
        id: options
        location: StandardPaths.writableLocation(StandardPaths.GenericConfigLocation) + "/wildosrc"
        category: "LockScreen"
    }

    Loader {
        active: feed.wanted
        source: "../../../org.wildos.topbar/contents/ui/bar/readings/LockWeather.qml"
        onLoaded: {
            item.unit = Qt.binding(() => feed.unit);
            item.weatherSource = Qt.binding(() => feed.source);
        }
    }
}
