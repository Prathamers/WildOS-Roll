import QtQuick
import org.wildos.edgewidgets

// Weather by coordinates from Open-Meteo, for places Plasma's providers
// don't know (Vietnam's districts and wards, VietnamPlaces). Plasma's weather
// engine can't serve such a place, so this fetches it and writes the same
// report Plasma's engine gives, so everything that shows weather reads both
// the same way. Asked only while live, every 30 minutes, as for Plasma's.
Item {
    id: openMeteo

    // "wildos-openmeteo|lat|lon|name"
    property string weatherSource: ""
    property bool live: true
    property var report: null

    readonly property var parts: weatherSource.split("|")
    readonly property bool ours: parts.length >= 4 && parts[0] === "wildos-openmeteo"

    // Later, once the bindings above have caught up with the new source.
    onWeatherSourceChanged: {
        report = null;
        Qt.callLater(fetch);
    }
    onLiveChanged: Qt.callLater(fetch)
    Component.onCompleted: Qt.callLater(fetch)

    Timer {
        interval: 30 * 60 * 1000
        repeat: true
        running: openMeteo.live && openMeteo.ours
        onTriggered: openMeteo.fetch()
    }

    // WMO weather codes to Breeze's weather icons and a few words.
    function describe(code: int, day: bool): var {
        const night = day ? "" : "-night";
        if (code === 0) {
            return { icon: day ? "weather-clear" : "weather-clear-night", text: qsTr("Clear") };
        }
        if (code === 1) {
            return { icon: "weather-few-clouds" + night, text: qsTr("Mostly clear") };
        }
        if (code === 2) {
            return { icon: "weather-clouds" + night, text: qsTr("Partly cloudy") };
        }
        if (code === 3) {
            return { icon: "weather-overcast", text: qsTr("Cloudy") };
        }
        if (code === 45 || code === 48) {
            return { icon: "weather-fog", text: qsTr("Fog") };
        }
        if (code >= 51 && code <= 55) {
            return { icon: "weather-showers-scattered" + (day ? "-day" : "-night"), text: qsTr("Drizzle") };
        }
        if (code === 56 || code === 57 || code === 66 || code === 67) {
            return { icon: "weather-freezing-rain", text: qsTr("Freezing rain") };
        }
        if (code === 61 || code === 80) {
            return { icon: "weather-showers-scattered" + (day ? "-day" : "-night"), text: qsTr("Light rain") };
        }
        if (code === 63 || code === 65 || code === 81 || code === 82) {
            return { icon: "weather-showers", text: qsTr("Rain") };
        }
        if (code === 71 || code === 77 || code === 85) {
            return { icon: "weather-snow-scattered" + (day ? "-day" : "-night"), text: qsTr("Light snow") };
        }
        if (code === 73 || code === 75 || code === 86) {
            return { icon: "weather-snow", text: qsTr("Snow") };
        }
        if (code >= 95) {
            return { icon: "weather-storm", text: qsTr("Thunderstorms") };
        }
        return { icon: "weather-none-available", text: "" };
    }

    function fetch(): void {
        if (!live || !ours) {
            return;
        }
        const source = weatherSource;
        const request = new XMLHttpRequest();
        request.onreadystatechange = () => {
            if (request.readyState !== XMLHttpRequest.DONE || source !== openMeteo.weatherSource) {
                return;
            }
            let data = null;
            try {
                data = request.status === 200 ? JSON.parse(request.responseText) : null;
            } catch (e) {
                data = null;
            }
            if (data && data.current && data.daily) {
                openMeteo.report = build(data);
            }
        };
        request.open("GET", "https://api.open-meteo.com/v1/forecast?latitude=" + parts[1] + "&longitude=" + parts[2]
            + "&current=temperature_2m,relative_humidity_2m,weather_code,is_day"
            + "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
            + "&hourly=temperature_2m,weather_code,is_day&forecast_hours=8"
            + "&timezone=auto&forecast_days=5");
        request.send();
    }

    function build(data: var): var {
        const now = describe(Number(data.current.weather_code), data.current.is_day === 1);
        const result = {
            "Place": parts.slice(3).join("|"),
            // KUnitConversion's Celsius, as Plasma's engine reports it.
            "Temperature Unit": 6001,
            "Temperature": data.current.temperature_2m,
            "Humidity": data.current.relative_humidity_2m,
            "Current Conditions": now.text,
            "Condition Icon": now.icon,
            "Credit Url": "https://open-meteo.com/"
        };
        // The hours are written in the place's own time, with how far that is
        // from UTC beside them.
        const hourly = data.hourly;
        result["Hours"] = !hourly ? [] : hourly.time.map((time, i) => ({
            time: Date.parse(time + ":00Z") - (Number(data.utc_offset_seconds) || 0) * 1000,
            hour: Number(time.slice(11, 13)),
            temperature: hourly.temperature_2m[i],
            icon: describe(Number(hourly.weather_code[i]), hourly.is_day[i] === 1).icon
        }));
        const daily = data.daily;
        for (let i = 0; i < daily.time.length; ++i) {
            const day = describe(Number(daily.weather_code[i]), true);
            const date = new Date(daily.time[i] + "T12:00:00");
            const name = i === 0 ? qsTr("Today") : EdgeLocale.dayName(date.getDay(), Locale.ShortFormat);
            const chance = daily.precipitation_probability_max[i];
            result["Short Forecast Day " + i] = [name, day.icon, day.text || "N/A",
                daily.temperature_2m_max[i], daily.temperature_2m_min[i],
                chance === null || chance === undefined ? "N/A" : chance].join("|");
        }
        return result;
    }
}
