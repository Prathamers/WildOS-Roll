import QtQuick
import QtCore
import WildOS.UI as UI

// The weather beside the date: an icon, the temperature and a few words,
// never the place, as anyone who walks past can read it. Nothing is asked
// for from here. It shows the last reading the desktop saved
// (org.wildos.topbar's readings/LockWeather.qml), and nothing at all when
// there is none or it is too old to be about now. The file is only believed
// as far as it makes sense.
Item {
    id: weather

    // The room there is; the words go first when it is short.
    property real availableWidth: Infinity

    readonly property bool present: reading !== null
    property var reading: null

    readonly property int maximumAge: 2 * 60 * 60 * 1000
    readonly property var icons: {
        const base = "M4 14.899A7 7 0 1 1 15.71 8h1.79a4.5 4.5 0 0 1 2.5 8.242";
        return {
            "sun": "M8 12a4 4 0 1 0 8 0a4 4 0 1 0 -8 0M12 2v2M12 20v2M4.93 4.93l1.41 1.41M17.66 17.66l1.41 1.41M2 12h2M20 12h2M6.34 17.66l-1.41 1.41M19.07 4.93l-1.41 1.41",
            "moon": "M12 3a6 6 0 0 0 9 9 9 9 0 1 1-9-9Z",
            "cloud": "M17.5 19H9a7 7 0 1 1 6.71-9h1.79a4.5 4.5 0 1 1 0 9Z",
            "cloud-sun": "M12 2v2M4.93 4.93l1.41 1.41M20 12h2M19.07 4.93l-1.41 1.41M15.947 12.65a4 4 0 0 0-5.925-4.128M13 22H7a5 5 0 1 1 4.9-6H13a3 3 0 0 1 0 6Z",
            "cloud-moon": "M13 16a3 3 0 1 1 0 6H7a5 5 0 1 1 4.9-6ZM10.1 9A6 6 0 0 1 16 4a4.24 4.24 0 0 0 6 6 6 6 0 0 1-3 5.197",
            "cloud-rain": base + "M16 14v6M8 14v6M12 16v6",
            "cloud-drizzle": base + "M8 19v1M8 14v1M16 19v1M16 14v1M12 21v1M12 16v1",
            "cloud-snow": base + "M8 15h.01M8 19h.01M12 17h.01M12 21h.01M16 15h.01M16 19h.01",
            "cloud-fog": base + "M16 17H7M17 21H9",
            "cloud-lightning": "M6 16.326A7 7 0 1 1 15.71 8h1.79a4.5 4.5 0 0 1 .5 8.973M13 12l-3 5h4l-3 5"
        };
    }

    function read(): void {
        store.sync();
        const text = key => String(store.value(key, "")).trim();
        const age = Date.now() - parseFloat(text("time"));
        const celsius = parseFloat(text("celsius"));
        // A clock put right since may leave a reading a little ahead.
        if (!(age > -5 * 60 * 1000 && age < maximumAge) || !(celsius > -100 && celsius < 70)) {
            reading = null;
            return;
        }
        const degrees = Math.round(text("fahrenheit") === "true" ? celsius * 1.8 + 32 : celsius);
        const icon = text("icon");
        reading = {
            // Math.round can give -0, which would be written "-0".
            temperature: Number(degrees === 0 ? 0 : degrees).toLocaleString(Qt.locale(UI.RegionFormat.numeric), "f", 0) + "°",
            conditions: text("conditions").replace(/[\u0000-\u001f\u007f-\u009f\u200e\u200f\u2028-\u202e\u2066-\u2069]+/g, " ").slice(0, 48),
            path: Object.prototype.hasOwnProperty.call(icons, icon) ? icons[icon] : icons["cloud-sun"]
        };
    }

    implicitWidth: row.implicitWidth
    implicitHeight: row.implicitHeight
    Accessible.role: Accessible.StaticText
    Accessible.name: reading === null ? "" : [reading.temperature, reading.conditions].filter(s => s.length > 0).join(", ")

    Settings {
        id: store
        location: StandardPaths.writableLocation(StandardPaths.GenericCacheLocation) + "/wildos/lock-weather"
        category: "Weather"
    }

    // The desktop goes on fetching while the screen is locked.
    Timer {
        interval: 60000
        running: true
        repeat: true
        triggeredOnStart: true
        onTriggered: weather.read()
    }

    component Words: Text {
        font.family: UI.Style.fontFamily
        font.letterSpacing: UI.Style.tracking(UI.Style.px(22))
        font.pixelSize: UI.Style.px(22)
        font.weight: UI.Style.weightRegular
        textFormat: Text.PlainText
        color: UI.Style.inkOnWallpaper
        Accessible.ignored: true
    }

    Row {
        id: row
        spacing: 8

        UI.Glyph {
            id: glyph
            anchors.verticalCenter: parent.verticalCenter
            width: UI.Style.px(22)
            height: width
            strokeWidth: 1.8
            color: UI.Style.inkOnWallpaper
            path: weather.reading !== null ? weather.reading.path : ""
        }

        Words {
            id: temperature
            text: weather.reading !== null ? weather.reading.temperature : ""
        }

        Words {
            id: conditions
            visible: text.length > 0
                && glyph.width + temperature.implicitWidth + implicitWidth + 2 * row.spacing <= weather.availableWidth
            text: weather.reading !== null ? weather.reading.conditions : ""
        }
    }
}
