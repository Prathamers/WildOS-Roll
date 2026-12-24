import QtQuick
import org.kde.plasma.plasma5support as P5Support
import org.kde.plasma.private.weather as Weather
import WildOS.UI as UI
import org.wildos.edgewidgets

// The weather for one place from Plasma's weather engine, the provider and
// caching the top bar's Weather uses (org.wildos.topbar WeatherSource):
// connected only while there is a place, refreshed every 30 minutes, as
// Plasma's Weather widget does. A place found by coordinates (Vietnam's
// districts and wards) comes from Open-Meteo instead, in the same shape.
Item {
    id: weather

    property string weatherSource: ""
    // "c" or "f" from the widget's own setting; empty follows the measurement
    // units chosen in Settings > Language and region.
    property string unit: ""
    readonly property bool fahrenheit: unit === "f" || (unit !== "c" && UI.RegionFormat.fahrenheit)
    readonly property bool byCoordinates: weatherSource.startsWith("wildos-openmeteo|")
    readonly property var report: weatherSource.length === 0 ? null
        : byCoordinates ? openMeteo.report : weatherEngine.data[weatherSource] || null
    // Some providers' stations report no reading for a while (BBC's for
    // Lisbon often does); today's forecast stands in for it then.
    readonly property bool observed: report !== null && report["Temperature"] !== undefined && report["Temperature"] !== ""
        && !isNaN(parseFloat(report["Temperature"]))
    readonly property var today: dayTokens(0)
    readonly property bool ready: observed || (today.length === 6 && temperatureText(today[3] !== "N/A" ? today[3] : today[4]).length > 0)

    // KUnitConversion's Celsius and Fahrenheit. Plasma's default gives the
    // UK Fahrenheit, as its measurement system is imperial.
    readonly property int displayUnit: fahrenheit ? 6002 : 6001
    readonly property int reportUnit: report ? Number(report["Temperature Unit"]) || -1 : -1

    readonly property string temperature: observed ? temperatureText(report["Temperature"])
        : ready ? temperatureText(today[3] !== "N/A" ? today[3] : today[4]) : ""
    readonly property string conditions: {
        const now = report ? String(report["Current Conditions"] || "") : "";
        if (now.length > 0 && now !== "N/A") {
            return now;
        }
        return today.length === 6 && today[2] !== "N/A" ? today[2] : "";
    }
    readonly property string place: report ? String(report["Place"] || "") : ""
    readonly property string creditUrl: report ? String(report["Credit Url"] || "") : ""
    readonly property string iconName: {
        const icon = report ? String(report["Condition Icon"] || "") : "";
        if (icon.length > 0 && icon !== "weather-none-available") {
            return icon;
        }
        const today = dayTokens(0);
        return today.length === 6 && today[1] !== "N/U" ? today[1] : "";
    }

    // The days after today: [{ name, high, low, highest,
    // lowest, iconName }], at most four. highest and lowest are numbers in the
    // report's own unit, NaN when the provider leaves one out.
    readonly property var days: {
        const list = [];
        if (!report) {
            return list;
        }
        for (let i = 1; i <= 4; i++) {
            const t = dayTokens(i);
            if (t.length !== 6) {
                break;
            }
            // Some providers leave the high out at night; the low stands in.
            const high = temperatureText(t[3]) || temperatureText(t[4]);
            list.push({ name: dayName(t[0]), high: high.replace(/[CF]$/, ""), low: temperatureText(t[4]).replace(/[CF]$/, ""), highest: parseFloat(t[3]), lowest: parseFloat(t[4]), iconName: t[1] });
        }
        return list;
    }

    // The hours from this one on: [{ now, hour, temperature, iconName }], at
    // most six; hour is that of the place. Only Open-Meteo gives them:
    // Plasma's providers report whole days.
    readonly property var hours: {
        const from = clock.time - 3600000;
        return (report && report["Hours"] || []).filter(hour => hour.time > from).slice(0, 6).map((hour, i) => ({
            now: i === 0,
            hour: hour.hour,
            temperature: temperatureText(hour.temperature).replace(/[CF]$/, ""),
            iconName: hour.icon
        }));
    }
    Timer {
        id: clock

        property real time: Date.now()

        running: weather.report !== null && weather.report["Hours"] !== undefined
        repeat: true
        interval: 60000
        onTriggered: time = Date.now()
    }

    // Plasma's weather providers name the days in English ("Fri"), whatever
    // the display language; these are put in it, as the Open-Meteo days are.
    function dayName(name: string): string {
        const english = ["sunday", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday"];
        const word = name.trim().toLowerCase();
        const day = english.findIndex(d => word === d || word === d.slice(0, 3));
        return day >= 0 ? EdgeLocale.dayName(day, Locale.ShortFormat) : name;
    }

    // "Day|icon|summary|high|low|chance of rain"
    function dayTokens(n: int): var {
        return report ? String(report["Short Forecast Day " + n] || "").split("|") : [];
    }

    function temperatureText(value: var): string {
        const n = parseFloat(value);
        if (isNaN(n)) {
            return "";
        }
        // Plasma writes "14 °C"; the degrees go tight to the number, and the
        // letter stays so it is clear which scale is in use.
        return Weather.Util.temperatureToDisplayString(displayUnit, n, reportUnit, true, false).replace(/\s+°/, "°");
    }

    P5Support.DataSource {
        id: weatherEngine
        engine: "weather"
        connectedSources: weather.weatherSource.length > 0 && !weather.byCoordinates ? [weather.weatherSource] : []
        interval: 30 * 60 * 1000
    }

    OpenMeteoReport {
        id: openMeteo
        weatherSource: weather.byCoordinates ? weather.weatherSource : ""
    }
}
