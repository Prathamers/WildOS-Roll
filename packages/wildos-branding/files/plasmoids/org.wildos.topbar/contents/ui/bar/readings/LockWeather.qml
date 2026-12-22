import QtQuick
import QtCore
import "Format.js" as Format

// Keeps the weather for the lock screen, which never goes online: fetches it
// as the top bar's Weather does and saves the last reading, with when it came
// in, for the lock screen to show (its components/LockWeather.qml). The place
// is not written down with it, only a sum that tells when it has changed. Run by the taskbar's clock, and by Settings
// while Personalisation > Lock screen is open, so the choice shows at once.
Item {
    id: keeper

    property alias weatherSource: source.weatherSource
    property alias unit: source.unit

    signal saved()

    // A reading for the place before is not the weather here.
    onWeatherSourceChanged: {
        const sum = Qt.md5(weatherSource);
        if (weatherSource.length === 0 || String(store.value("sum", "")) === sum) {
            return;
        }
        store.setValue("sum", sum);
        store.setValue("time", "0");
        store.sync();
        saved();
    }

    function save(): void {
        if (isNaN(source.celsius)) {
            return;
        }
        store.setValue("celsius", source.celsius.toFixed(1));
        store.setValue("fahrenheit", source.fahrenheit ? "true" : "false");
        store.setValue("icon", Format.weatherIcon(source.iconName));
        store.setValue("conditions", source.conditions === "N/A" ? "" : source.conditions);
        store.setValue("time", String(Date.now()));
        store.sync();
        saved();
    }

    WeatherSource {
        id: source
        live: true
        onRefreshed: keeper.save()
        onFahrenheitChanged: {
            store.setValue("fahrenheit", fahrenheit ? "true" : "false");
            store.sync();
            keeper.saved();
        }
    }

    Settings {
        id: store
        location: StandardPaths.writableLocation(StandardPaths.GenericCacheLocation) + "/wildos/lock-weather"
        category: "Weather"
    }
}
