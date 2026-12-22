pragma Singleton

import QtQuick
import org.kde.plasma.private.volume

// What sound devices are called, for the Sound page and Fix a problem, so
// both say "Speakers" for the same thing. Devices are plasma-pa's objects.
// The words are the Sound page's own, in its translations.
QtObject {
    function props(object) {
        return object && object.properties ? object.properties : {};
    }

    function activePort(device) {
        if (!device || !device.ports) {
            return null;
        }
        const i = device.activePortIndex;
        return i >= 0 && i < device.ports.length ? device.ports[i] : null;
    }

    function isBluetooth(device) {
        const p = props(device);
        return p["device.bus"] === "bluetooth" || p["device.api"] === "bluez5";
    }

    // What a Bluetooth or USB device is, from the form factor it reports.
    function kindOf(device) {
        switch (device.formFactor) {
        case "headphone":
            return "Headphones";
        case "headset":
        case "hands-free":
            return "Headset";
        case "speaker":
        case "portable":
            return "Speaker";
        case "car":
            return "Car";
        default:
            return "";
        }
    }

    // kindOf's words as shown; kindOf's own stay English for the checks.
    function kindName(kind) {
        switch (kind) {
        case "Headphones":
            return qsTranslate("SoundPage", "Headphones");
        case "Headset":
            return qsTranslate("SoundPage", "Headset");
        case "Speaker":
            return qsTranslate("SoundPage", "Speaker");
        case "Car":
            return qsTranslate("SoundPage", "Car");
        default:
            return "";
        }
    }

    // A card's words as the design has them: what it is on top ("Speakers",
    // "Headphones", "External display"), how it is connected underneath.
    function output(sink, battery) {
        const p = props(sink);
        const port = activePort(sink);
        const portName = port ? port.name : "";
        const description = sink.description || sink.name || qsTranslate("SoundPage", "Unknown device");
        if (isBluetooth(sink)) {
            const kind = kindOf(sink);
            return {
                title: kind ? kindName(kind) : qsTranslate("SoundPage", "Headphones"),
                caption: battery >= 0 ? qsTranslate("SoundPage", "Bluetooth, %1% battery").arg(battery) : "Bluetooth",
                icon: kind === "Speaker" || kind === "Car" ? "sound" : "headphones"
            };
        }
        if (/hdmi|displayport/i.test(portName) || (port && port.type === Port.HDMI) || /hdmi|displayport/i.test(description)) {
            return {
                title: qsTranslate("SoundPage", "External display"),
                caption: /displayport/i.test(portName + " " + description) && !/hdmi/i.test(portName) ? "DisplayPort" : "HDMI",
                icon: "display"
            };
        }
        if (p["device.bus"] === "usb") {
            const kind = kindOf(sink);
            return {
                title: kind ? kindName(kind) : description,
                caption: "USB",
                icon: kind === "Headphones" || kind === "Headset" ? "headphones" : "sound"
            };
        }
        if (/headphone/i.test(portName) || (port && port.type === Port.Headphones)) {
            return { title: qsTranslate("SoundPage", "Headphones"), caption: qsTranslate("SoundPage", "Headphone jack"), icon: "headphones" };
        }
        if (/lineout/i.test(portName) || (port && port.type === Port.Line)) {
            return { title: qsTranslate("SoundPage", "Line out"), caption: qsTranslate("SoundPage", "Built-in"), icon: "sound" };
        }
        if (/speaker/i.test(portName) || sink.formFactor === "internal" || (port && port.type === Port.Speaker)) {
            return { title: qsTranslate("SoundPage", "Speakers"), caption: qsTranslate("SoundPage", "Built-in"), icon: "sound" };
        }
        return { title: description, caption: qsTranslate("SoundPage", "Sound output"), icon: "sound" };
    }
}
