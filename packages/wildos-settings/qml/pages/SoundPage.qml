import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.bluezqt as BluezQt
import org.kde.plasma.private.volume
import WildOS.Settings
import WildOS.UI as UI

// Sound, after Windows 11 (SettingsSound.dc): where sound plays and how
// loud, the microphone with a live level, then every app playing sound with
// its own volume and output. Everything goes through plasma-pa, the same
// service the taskbar's volume uses, so both always agree.
//
// The page is built again on every visit and mixer rows come and go with
// the apps, so all of it is bindings to plasma-pa's objects: nothing is set
// up once in a handler and then lost when an item is recreated.
PageScroll {
    id: page

    function percent(volume) {
        return Math.round(volume / PulseAudio.NormalVolume * 100);
    }

    function toVolume(value) {
        return Math.round(value / 100 * PulseAudio.NormalVolume);
    }

    // The battery of a Bluetooth output, from BlueZ's Battery1 through
    // BluezQt; -1 when the device does not report one. Reading the device
    // list and its battery here keeps the card's text bound to both.
    function batteryOf(device) {
        const p = SoundNames.props(device);
        const address = String(p["api.bluez5.address"] || p["device.string"] || "").toUpperCase();
        if (address.length === 0) {
            return -1;
        }
        const devices = BluezQt.Manager.devices;
        for (let i = 0; i < devices.length; ++i) {
            const d = devices[i];
            if (d && d.address.toUpperCase() === address) {
                return d.battery ? d.battery.percentage : -1;
            }
        }
        return -1;
    }

    function outputInfo(sink) {
        return SoundNames.output(sink, batteryOf(sink));
    }

    // The microphone's name for the drop-down ("Headphones") and for the
    // sentence above the level ("Headphones microphone").
    function inputInfo(source) {
        const p = SoundNames.props(source);
        const port = SoundNames.activePort(source);
        const portName = port ? port.name : "";
        const description = source.description || source.name || qsTr("Unknown device");
        if (SoundNames.isBluetooth(source)) {
            const kind = SoundNames.kindOf(source);
            const title = kind === "Speaker" || kind === "Car" || kind === "" ? qsTr("Headphones") : SoundNames.kindName(kind);
            return { title: title, phrase: qsTr("%1 microphone").arg(title) };
        }
        if (p["device.bus"] === "usb") {
            return { title: description, phrase: description };
        }
        if (/headset/i.test(portName)) {
            return { title: qsTr("Headset"), phrase: qsTr("Headset microphone") };
        }
        if (/internal|builtin/i.test(portName) || source.formFactor === "internal") {
            return { title: qsTr("Built-in"), phrase: qsTr("Built-in microphone") };
        }
        if (/mic/i.test(portName)) {
            return { title: qsTr("Microphone jack"), phrase: qsTr("Plugged-in microphone") };
        }
        return { title: description, phrase: description };
    }

    // Short names, with a device's full description where two would read
    // the same (two pairs of Bluetooth headphones).
    function labels(list, info) {
        const titles = list.map(d => info(d).title);
        return list.map((d, i) => titles.indexOf(titles[i]) !== titles.lastIndexOf(titles[i]) ? (d.description || titles[i]) : titles[i]);
    }

    function options(list, info) {
        const names = labels(list, info);
        return list.map((d, i) => ({ value: d.index, text: names[i] }));
    }

    function byIndex(list, index) {
        return list.find(d => d.index === index) || null;
    }

    function byName(list, name) {
        return list.find(d => d.name === name) || null;
    }

    // The channels of a device on one side ("left" or "right"), by
    // PulseAudio's own names (front-left, rear-left, side-left), so a
    // surround system's balance moves every speaker on that side.
    function sideChannels(device, side) {
        const raw = device && device.rawChannels ? device.rawChannels : [];
        const list = [];
        for (let i = 0; i < raw.length; ++i) {
            if (String(raw[i]).indexOf(side) >= 0) {
                list.push(i);
            }
        }
        return list;
    }

    function hasBalance(device) {
        return sideChannels(device, "left").length > 0 && sideChannels(device, "right").length > 0;
    }

    function sideLevel(device, side) {
        const volumes = device && device.channelVolumes ? device.channelVolumes : [];
        let level = 0;
        for (const i of sideChannels(device, side)) {
            level = Math.max(level, percent(volumes[i] || 0));
        }
        return Math.min(100, level);
    }

    function setSideLevel(device, side, value) {
        for (const i of sideChannels(device, side)) {
            device.setChannelVolume(i, toVolume(value));
        }
    }

    // A sound card keeps each speaker layout of an output as its own
    // profile (HDMI: hdmi-stereo, hdmi-surround for 5.1, hdmi-surround71,
    // each with an -extraN for the card's other HDMI outputs). Profiles
    // that are the same output and the same inputs in another layout are
    // that output's speaker setups, as Windows lists them under Speaker
    // setup.
    function speakerLayout(profileName) {
        const parts = String(profileName).split("+");
        const out = parts.find(p => p.startsWith("output:"));
        if (!out) {
            return null;
        }
        const rest = parts.filter(p => p !== out).join("+");
        let m = /^output:hdmi-(stereo|surround71|surround)(-extra\d+)?$/.exec(out);
        if (m) {
            return { family: "hdmi" + (m[2] || "") + "|" + rest,
                     layout: m[1] === "stereo" ? "stereo" : m[1] === "surround" ? "5.1" : "7.1" };
        }
        m = /^output:analog-(stereo|surround-51|surround-71)$/.exec(out);
        if (m) {
            return { family: "analog|" + rest,
                     layout: m[1] === "stereo" ? "stereo" : m[1] === "surround-51" ? "5.1" : "7.1" };
        }
        return null;
    }

    function layoutName(layout) {
        switch (layout) {
        case "5.1":
            return qsTr("5.1 surround");
        case "7.1":
            return qsTr("7.1 surround");
        default:
            return qsTr("Stereo");
        }
    }

    readonly property var outputCard: output ? byIndex(cards, output.cardIndex) : null

    // [{ layout, text, position }] for the current output, position being
    // the profile's place in the card's list (what activeProfileIndex
    // takes); empty when the output has only one layout.
    readonly property var speakerSetups: {
        const card = outputCard;
        if (!card || !card.profiles) {
            return [];
        }
        const profiles = card.profiles;
        const active = profiles[card.activeProfileIndex];
        const current = active ? speakerLayout(active.name) : null;
        if (!current) {
            return [];
        }
        const list = [];
        for (const layout of ["stereo", "5.1", "7.1"]) {
            for (let i = 0; i < profiles.length; ++i) {
                const p = profiles[i];
                const l = speakerLayout(p.name);
                if (l && l.family === current.family && l.layout === layout
                        && (i === card.activeProfileIndex || p.availability !== Profile.Unavailable)) {
                    list.push({ layout: layout, text: layoutName(layout), position: i });
                    break;
                }
            }
        }
        return list.length > 1 ? list : [];
    }

    // Another layout is another output to PipeWire, so without this the
    // sound could move to a different card as the profile changes.
    property var pendingSwitch: null

    // Switches the card to another profile and plays through the output it
    // brings, once that turns up.
    function switchProfile(card, position) {
        const pending = UI.SoundOutputs.switchProfile(card, position, outputs);
        if (pending) {
            pendingSwitch = pending;
        }
    }

    function setSpeakerSetup(position) {
        switchProfile(outputCard, position);
    }

    function followSpeakerSetup() {
        if (UI.SoundOutputs.followSwitch(pendingSwitch, outputs)) {
            pendingSwitch = null;
        }
    }

    // Outputs a sound card has that its current profile leaves out, each
    // shaped like an output so its card reads the same as once it plays,
    // as the taskbar's sound flyout lists them too.
    readonly property var idleOutputs: UI.SoundOutputs.idleOutputs(cards).map(o => ({
        idle: true,
        index: -1,
        name: "",
        description: o.port ? o.port.description : String(o.profile.description).split(" + ")[0],
        properties: o.card.properties,
        ports: o.port ? [o.port] : [],
        activePortIndex: 0,
        formFactor: "",
        card: o.card,
        position: o.position
    }))

    // Physical devices only, as the volume flyout lists them.
    PulseObjectFilterModel {
        id: sinks
        filterOutInactiveDevices: true
        filterVirtualDevices: true
        sourceModel: SinkModel {}
    }

    PulseObjectFilterModel {
        id: sources
        filterOutInactiveDevices: true
        filterVirtualDevices: true
        sourceModel: SourceModel {}
    }

    // Apps' playback streams, without the ones PipeWire makes for itself,
    // as the volume flyout lists them.
    PulseObjectFilterModel {
        id: streams
        filters: [ { role: "VirtualStream", value: false } ]
        sourceModel: SinkInputModel {}
    }

    // The saved volume and output for notification and alert sounds, which
    // the KDE sound module shows as Notification Sounds. plasma-pa makes this
    // entry itself when the sound server has none yet.
    PulseObjectFilterModel {
        id: restores
        filters: [ { role: "Name", value: "sink-input-by-media-role:event" } ]
        sourceModel: StreamRestoreModel {}
    }

    property var outputs: []
    property var inputs: []
    property var playing: []
    property var eventSounds: null

    readonly property var outputOptions: options(outputs, outputInfo)

    component Collector: Instantiator {
        delegate: QtObject {
            required property var model
            readonly property var object: model.PulseObject
        }
        function collect() {
            const list = [];
            for (let i = 0; i < count; ++i) {
                const o = objectAt(i);
                if (o && o.object) {
                    list.push(o.object);
                }
            }
            return list;
        }
    }

    Collector {
        model: sinks
        onObjectAdded: {
            page.outputs = collect();
            page.followSpeakerSetup();
        }
        onObjectRemoved: page.outputs = collect()
    }

    property var cards: []

    Collector {
        model: CardModel {}
        onObjectAdded: page.cards = collect()
        onObjectRemoved: page.cards = collect()
    }

    Collector {
        model: sources
        onObjectAdded: page.inputs = collect()
        onObjectRemoved: page.inputs = collect()
    }

    Collector {
        model: streams
        onObjectAdded: page.playing = collect()
        onObjectRemoved: page.playing = collect()
    }

    Collector {
        model: restores
        onObjectAdded: page.eventSounds = collect()[0] || null
        onObjectRemoved: page.eventSounds = collect()[0] || null
    }

    // The default output and microphone, as Windows lists them here. Plasma's
    // preferred device is whichever is busy, so an app playing through
    // another output (OBS, a game, a call) moved the highlight to that one,
    // and picking the real default looked like it did nothing (#355). The
    // preferred device is left for a default that is not a physical one,
    // such as Mono audio.
    readonly property var output: {
        const chosen = outputs.find(s => s && s.default);
        if (chosen) {
            return chosen;
        }
        return PreferredDevice.sink && PreferredDevice.sink.name !== "auto_null" ? PreferredDevice.sink : null;
    }
    readonly property var input: inputs.find(s => s && s.default) || PreferredDevice.source

    // Makes a device the default and keeps it as the one picked. The device
    // playing now is not always the one picked: with that unplugged,
    // PipeWire plays through the next best until it is back. plasma-pa does
    // nothing when asked to make the current device the default, so picking
    // it again would not keep it; wpctl records it as the one picked.
    function makeDefault(device) {
        if (!device) {
            return;
        }
        if (!device.default) {
            device.default = true;
            return;
        }
        const id = parseInt(SoundNames.props(device)["object.id"]);
        if (id >= 0) {
            System.launch("wpctl", ["set-default", String(id)]);
        }
    }
    // The microphone is only opened while someone tests it, never just
    // because the page is open.
    property bool testingMic: false

    // Windows mode's apps all play through its one FreeRDP connection,
    // whose PulseAudio backend names itself "freerdp" (rdpsnd_pulse.c) and
    // runs as wildos-rdp (wildos-winmode rdp.py), so they are one stream and
    // one row.
    function isWindows(stream) {
        const p = SoundNames.props(stream);
        const binary = String(p["application.process.binary"] || "");
        return p["application.name"] === "freerdp" || /freerdp/i.test(binary)
            || (stream.client !== null && stream.client !== undefined && stream.client.name === "freerdp");
    }

    function appName(stream) {
        const p = SoundNames.props(stream);
        return String(p["application.name"] || (stream.client ? stream.client.name : "") || stream.name || qsTr("App"));
    }

    // One row per app, as Windows has it: a browser with three tabs playing
    // is one Brave, and all of Windows mode is one Windows apps.
    readonly property var groups: {
        const list = [];
        const found = {};
        for (const s of playing) {
            if (!s) {
                continue;
            }
            const windows = isWindows(s);
            const p = SoundNames.props(s);
            const key = windows ? "windows" : "app:" + String(p["application.process.binary"] || appName(s));
            if (found[key] === undefined) {
                found[key] = list.length;
                list.push({ key: key, windows: windows, name: windows ? qsTr("Windows apps") : appName(s), streams: [] });
            }
            list[found[key]].streams.push(s);
        }
        return list;
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10

        SectionTitle {
            text: qsTr("Output")
        }

        GridLayout {
            Layout.fillWidth: true
            visible: page.outputs.length + page.idleOutputs.length > 0
            columns: 3
            columnSpacing: 10
            rowSpacing: 10

            Repeater {
                model: page.outputs.concat(page.idleOutputs)

                OutputCard {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.preferredWidth: 100
                    Layout.minimumWidth: 0
                    device: modelData
                }
            }
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                UI.SettingRow {
                    visible: page.output === null && page.idleOutputs.length === 0
                    iconName: "sound"
                    title: qsTr("No speakers or headphones found")
                    description: qsTr("Plug some in or connect them over Bluetooth")
                }

                UI.SettingRow {
                    id: volumeRow
                    visible: page.output !== null
                    title: qsTr("Volume")
                    minHeight: 50

                    readonly property int level: page.output ? Math.min(100, page.percent(page.output.volume)) : 0

                    UI.Slider {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 260
                        flat: true
                        accessibleName: qsTr("Output volume")
                        dimmed: page.output !== null && page.output.muted
                        value: volumeRow.level
                        onMoved: {
                            const device = page.output;
                            if (!device) {
                                return;
                            }
                            device.volume = page.toVolume(value);
                            if (device.muted && value > 0) {
                                device.muted = false;
                            }
                        }
                    }

                    Percent {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("%1%").arg(volumeRow.level)
                    }
                }

                // Windows keeps these in the device's properties as Left
                // channel and Right channel; each is that side's own level.
                Repeater {
                    model: page.output !== null && page.hasBalance(page.output)
                        ? [{ side: "left", title: qsTr("Left channel"), note: qsTr("Balance for the left speaker or earbud") },
                           { side: "right", title: qsTr("Right channel"), note: qsTr("Balance for the right speaker or earbud") }] : []

                    UI.SettingRow {
                        id: sideRow
                        required property var modelData
                        title: modelData.title
                        description: modelData.note

                        readonly property int level: page.output ? page.sideLevel(page.output, modelData.side) : 0

                        UI.Slider {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 260
                            flat: true
                            accessibleName: sideRow.modelData.title
                            dimmed: page.output !== null && page.output.muted
                            value: sideRow.level
                            onMoved: {
                                if (page.output) {
                                    page.setSideLevel(page.output, sideRow.modelData.side, Math.round(value));
                                }
                            }
                        }

                        Percent {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("%1%").arg(sideRow.level)
                        }
                    }
                }

                UI.SettingRow {
                    visible: page.speakerSetups.length > 0
                    iconName: "sound"
                    title: qsTr("Speaker setup")
                    description: qsTr("The speakers this output plays to. A home cinema receiver or a TV with surround can take 5.1 or 7.1.")

                    UI.ComboBox {
                        anchors.verticalCenter: parent.verticalCenter
                        Accessible.name: qsTr("Speaker setup")
                        model: page.speakerSetups
                        currentIndex: page.outputCard ? page.speakerSetups.findIndex(o => o.position === page.outputCard.activeProfileIndex) : -1
                        onActivated: index => page.setSpeakerSetup(page.speakerSetups[index].position)
                    }
                }

                UI.SettingRow {
                    id: mediaRow
                    title: qsTr("Show media controls with the volume")
                    description: qsTr("When you change the volume while something is playing, show what is playing above the volume bar")
                    status: shown ? qsTr("On") : qsTr("Off")

                    property bool shown: System.config("wildosrc", "Sound", "MediaWithVolume", true)

                    UI.Toggle {
                        anchors.verticalCenter: parent.verticalCenter
                        checked: mediaRow.shown
                        Accessible.name: mediaRow.title
                        onToggled: {
                            mediaRow.shown = checked;
                            System.setConfig("wildosrc", "Sound", "MediaWithVolume", checked);
                        }
                    }
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10

        SectionTitle {
            text: qsTr("Input")
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                UI.SettingRow {
                    title: qsTr("Microphone")
                    description: !page.input ? qsTr("No microphone found")
                        : page.testingMic ? qsTr("%1. Listening, speak to test it.").arg(page.inputInfo(page.input).phrase)
                        : page.inputInfo(page.input).phrase
                    minHeight: 54

                    // The level of whatever the microphone hears, only while
                    // a test runs: with no target the monitor opens no
                    // stream. Leaving the page ends it too.
                    VolumeMonitor {
                        id: micLevel
                        target: page.testingMic ? page.input : null
                    }

                    Timer {
                        running: page.testingMic
                        interval: 15000
                        onTriggered: page.testingMic = false
                    }

                    Row {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: page.input !== null && page.testingMic
                        spacing: 3
                        Accessible.role: Accessible.Indicator
                        Accessible.name: qsTr("Microphone level")

                        // Peaks are linear, so ordinary speech would barely
                        // light the first bars; the square root spreads it
                        // across the meter as Windows' does.
                        readonly property int lit: page.input && !page.input.muted
                            ? Math.round(Math.sqrt(Math.max(0, Math.min(1, micLevel.volume))) * 14) : 0

                        Repeater {
                            model: 14

                            Rectangle {
                                required property int index
                                width: 5
                                height: 14
                                radius: 2
                                color: index < parent.lit ? UI.Style.accent : UI.Style.tone(0.14)
                            }
                        }
                    }

                    UI.Button {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: page.input !== null
                        text: page.testingMic ? qsTr("Stop") : qsTr("Test")
                        Accessible.name: page.testingMic ? qsTr("Stop testing the microphone") : qsTr("Test the microphone")
                        onClicked: page.testingMic = !page.testingMic
                    }

                    UI.ComboBox {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: page.inputs.length > 0
                        Accessible.name: qsTr("Microphone")
                        model: page.options(page.inputs, page.inputInfo)
                        readonly property var choice: page.input ? page.input.index : -1
                        currentIndex: model ? model.findIndex(o => o.value === choice) : -1
                        onActivated: index => {
                            page.makeDefault(page.byIndex(page.inputs, model[index].value));
                        }
                    }
                }

                // How loud the microphone records, as Windows' Input volume.
                UI.SettingRow {
                    id: inputVolumeRow
                    visible: page.input !== null
                    title: qsTr("Input volume")
                    minHeight: 50

                    readonly property int level: page.input ? Math.min(100, page.percent(page.input.volume)) : 0

                    UI.Slider {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 260
                        flat: true
                        accessibleName: qsTr("Input volume")
                        dimmed: page.input !== null && page.input.muted
                        value: inputVolumeRow.level
                        onMoved: {
                            const device = page.input;
                            if (!device) {
                                return;
                            }
                            device.volume = page.toVolume(value);
                            if (device.muted && value > 0) {
                                device.muted = false;
                            }
                        }
                    }

                    Percent {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("%1%").arg(inputVolumeRow.level)
                    }
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10

        // A title and description make the heading a place Settings can
        // scroll to and light up, for a search and for the taskbar's Open
        // volume mixer.
        SectionTitle {
            readonly property string title: text
            readonly property string description: mixerDescription.text

            text: qsTr("Volume mixer")
        }

        UI.Label {
            id: mixerDescription
            Layout.fillWidth: true
            text: qsTr("Set the volume and output for each app on its own. Apps appear here while they're playing sound.")
            size: 12
            color: UI.Style.inkMuted
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }

        UI.Card {
            Layout.fillWidth: true
            visible: page.groups.length > 0 || page.eventSounds !== null

            Column {
                width: parent.width

                Repeater {
                    model: page.groups

                    AppRow {
                        required property var modelData
                        group: modelData
                    }
                }

                SystemSoundsRow {
                    visible: page.eventSounds !== null
                    entry: page.eventSounds
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10

        SectionTitle {
            text: qsTr("Sounds")
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                UI.SettingRow {
                    iconName: "sound"
                    title: qsTr("Sound scheme")
                    description: qsTr("The sounds for notifications, warnings, devices and more")

                    UI.ComboBox {
                        anchors.verticalCenter: parent.verticalCenter
                        Accessible.name: qsTr("Sound scheme")
                        model: [
                            { value: "wildos", text: "Wild OS" },
                            { value: "ocean", text: "Ocean (KDE)" },
                            { value: "none", text: qsTr("No sounds") }
                        ]
                        currentIndex: model.findIndex(o => o.value === SoundTheme.scheme)
                        onActivated: index => SoundTheme.setScheme(model[index].value)
                    }
                }

                UI.SettingRow {
                    iconName: "power"
                    title: qsTr("Play a sound when Wild OS starts")
                    description: qsTr("When the desktop appears after you sign in")
                    status: SoundTheme.startupSound ? qsTr("On") : qsTr("Off")
                    enabled: SoundTheme.scheme !== "none"

                    UI.Toggle {
                        anchors.verticalCenter: parent.verticalCenter
                        checked: SoundTheme.startupSound
                        Accessible.name: qsTr("Play a sound when Wild OS starts")
                        onToggled: {
                            SoundTheme.setStartupSound(checked);
                            if (checked) {
                                SoundTheme.preview("desktop-login");
                            }
                        }
                    }
                }

                UI.SettingRow {
                    iconName: "power"
                    title: qsTr("Play a sound when Wild OS shuts down")
                    description: qsTr("When you sign out, restart or shut down. Wild OS waits for it to finish, which adds about 3 seconds.")
                    status: SoundTheme.shutdownSound ? qsTr("On") : qsTr("Off")
                    enabled: SoundTheme.scheme !== "none"

                    UI.Toggle {
                        anchors.verticalCenter: parent.verticalCenter
                        checked: SoundTheme.shutdownSound
                        Accessible.name: qsTr("Play a sound when Wild OS shuts down")
                        onToggled: {
                            SoundTheme.setShutdownSound(checked);
                            if (checked) {
                                SoundTheme.preview("desktop-logout");
                            }
                        }
                    }
                }
            }
        }
    }

    UI.Card {
        Layout.fillWidth: true

        FixRow {
            topic: "sound"
        }
    }

    // The percentage beside a slider keeps its place as the digits change.
    component Percent: UI.Label {
        width: 34
        Layout.preferredWidth: 34
        size: 12
        color: UI.Style.inkMuted
        font.features: ({ "tnum": 1 })
    }

    // One output device as a card (SettingsSound.dc): the default one has
    // the accent edge and a tick. Choosing one makes it the default, so apps
    // that have no output of their own move to it, as in the volume flyout.
    // Choosing the default again keeps it as the one picked.
    component OutputCard: T.AbstractButton {
        id: card

        property var device: null
        readonly property var info: device ? page.outputInfo(device) : ({ title: "", caption: "", icon: "sound" })
        readonly property bool chosen: device !== null && !device.idle && page.output !== null && page.output.index === device.index

        implicitHeight: 62
        padding: 0
        leftPadding: 14
        rightPadding: 14
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        Accessible.role: Accessible.RadioButton
        Accessible.name: info.title
        Accessible.description: info.caption
        Accessible.checked: chosen

        onClicked: {
            if (!device) {
                return;
            }
            if (device.idle) {
                page.switchProfile(device.card, device.position);
            } else {
                page.makeDefault(device);
            }
        }

        background: Rectangle {
            radius: UI.Style.radiusMd
            // Fades in on hover and clears at once, so moving along a list
            // never lights two items. It comes before the colour so it sees
            // the change in hover first.
            Behavior on color {
                enabled: card.hovered
                ColorAnimation { duration: UI.Style.hoverDuration }
            }
            color: card.chosen ? UI.Style.accentSoft : card.down ? UI.Style.surfacePressed : card.hovered ? UI.Style.surfaceHover : UI.Style.surfaceRest
            border.width: card.chosen ? 2 : 1
            border.color: card.chosen ? UI.Style.accent : UI.Style.borderField

            UI.FocusRing {
                visible: card.visualFocus
                targetRadius: UI.Style.radiusMd
            }
        }

        contentItem: RowLayout {
            spacing: 12

            Rectangle {
                Layout.preferredWidth: 34
                Layout.preferredHeight: 34
                radius: 9
                color: UI.Style.surfaceTile

                UI.Icon {
                    anchors.centerIn: parent
                    name: card.info.icon
                    size: 18
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 2

                UI.Label {
                    Layout.fillWidth: true
                    text: card.info.title
                    size: 13
                    font.weight: UI.Style.weightSemiBold
                }

                UI.Label {
                    Layout.fillWidth: true
                    text: card.info.caption
                    size: 11
                    color: UI.Style.inkMuted
                }
            }

            // A tick as well as the accent edge, so the default reads at a
            // glance among several outputs that look alike.
            UI.Icon {
                visible: card.chosen
                name: "check"
                size: 16
                color: UI.Style.accent
            }
        }
    }

    // The parts every mixer row shares: a 30px tile, the name over a
    // second line in a 200px column, mute, a 200px slider, the percentage
    // and the output drop-down on the right (SettingsSound.dc).
    component MixerRow: Item {
        id: row

        property string title
        property string subtitle
        property bool windowsMode: false
        property bool muted: false
        property int level: 0
        property int deviceIndex: -1
        default property alias tile: tileBox.data

        signal volumeMoved(int value)
        signal muteClicked()
        signal deviceChosen(int index)

        width: parent ? parent.width : 0
        implicitHeight: Math.max(56, layout.implicitHeight + 16)

        Rectangle {
            visible: row.y > 0
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: UI.Style.divider
        }

        RowLayout {
            id: layout
            anchors.fill: parent
            anchors.leftMargin: 18
            anchors.rightMargin: 18
            spacing: 14

            Item {
                id: tileBox
                Layout.preferredWidth: 30
                Layout.preferredHeight: 30
            }

            ColumnLayout {
                Layout.preferredWidth: 200
                Layout.maximumWidth: 200
                spacing: 2

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    UI.Label {
                        Layout.fillWidth: !row.windowsMode
                        Layout.maximumWidth: 200
                        text: row.title
                        size: 13
                    }

                    UI.Chip {
                        visible: row.windowsMode
                        text: qsTr("Windows mode")
                    }

                    Item {
                        visible: row.windowsMode
                        Layout.fillWidth: true
                    }
                }

                UI.Label {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: row.subtitle
                    size: 11
                    color: UI.Style.inkMuted
                }
            }

            UI.IconButton {
                Layout.preferredWidth: 30
                Layout.preferredHeight: 30
                radius: 7
                iconName: row.muted ? "sound-off" : "sound"
                iconSize: 16
                tip: row.muted ? qsTr("Unmute %1").arg(row.title) : qsTr("Mute %1").arg(row.title)
                onClicked: row.muteClicked()
            }

            UI.Slider {
                Layout.preferredWidth: 200
                flat: true
                accessibleName: qsTr("%1 volume").arg(row.title)
                dimmed: row.muted
                value: row.level
                onMoved: row.volumeMoved(Math.round(value))
            }

            Percent {
                text: qsTr("%1%").arg(row.level)
            }

            Item {
                Layout.fillWidth: true
            }

            UI.ComboBox {
                visible: page.outputOptions.length > 0
                Accessible.name: qsTr("%1 output device").arg(row.title)
                model: page.outputOptions
                currentIndex: model ? model.findIndex(o => o.value === row.deviceIndex) : -1
                onActivated: index => row.deviceChosen(model[index].value)
            }
        }
    }

    // An app, or all of Windows mode, with every stream it has open. The
    // first stream speaks for the row; a change goes to all of them, so a
    // second tab never plays louder than the slider says.
    component AppRow: MixerRow {
        id: app

        property var group: ({ streams: [], windows: false, name: "" })
        readonly property var lead: group.streams.length > 0 ? group.streams[0] : null
        readonly property bool paused: group.streams.length > 0 && group.streams.every(s => s && s.corked)

        // What the app is playing, unless it only names itself.
        readonly property string mediaName: {
            const shown = group.streams.find(s => s && !s.corked) || lead;
            if (!shown) {
                return "";
            }
            const text = String(SoundNames.props(shown)["media.name"] || shown.name || "");
            return /^(playback|audio ?stream|output|sound|audio|simple ?dsp)$/i.test(text.trim()) || text === group.name ? "" : text;
        }

        // The Windows apps that are open now, from Windows mode's service.
        readonly property string openWindowsApps: {
            if (!group.windows) {
                return "";
            }
            const apps = WindowsMode.status.apps || [];
            return apps.filter(a => a.open).map(a => a.name).join(", ");
        }

        title: group.name
        windowsMode: group.windows
        subtitle: group.windows
            ? (openWindowsApps.length > 0 ? qsTr("%1. Share one volume").arg(openWindowsApps) : qsTr("All Windows apps share one volume"))
            : paused ? qsTr("Paused") : mediaName
        muted: lead !== null && lead.muted
        level: lead ? Math.min(100, page.percent(lead.volume)) : 0
        deviceIndex: lead ? lead.deviceIndex : -1

        onVolumeMoved: value => {
            for (const s of group.streams) {
                if (!s) {
                    continue;
                }
                s.volume = page.toVolume(value);
                if (s.muted && value > 0) {
                    s.muted = false;
                }
            }
        }
        onMuteClicked: {
            const mute = !muted;
            for (const s of group.streams) {
                if (s) {
                    s.muted = mute;
                }
            }
        }
        // Moving the streams is PipeWire's own per-stream routing; it
        // remembers the choice for the app next time.
        onDeviceChosen: index => {
            for (const s of group.streams) {
                if (s && s.deviceIndex !== index) {
                    s.deviceIndex = index;
                }
            }
        }

        Rectangle {
            anchors.fill: parent
            visible: app.group.windows
            radius: 8
            color: "#3b3d41"

            Grid {
                anchors.centerIn: parent
                columns: 2
                spacing: 2

                Repeater {
                    model: 4

                    Rectangle {
                        width: 6
                        height: 6
                        color: "#8fb4ff"
                    }
                }
            }
        }

        UI.ThemeIcon {
            id: appIcon
            anchors.fill: parent
            visible: !app.group.windows && valid
            name: app.lead ? app.lead.iconName : ""
            fallback: app.lead ? String(SoundNames.props(app.lead)["application.icon_name"] || SoundNames.props(app.lead)["application.process.binary"] || "") : ""
        }

        Rectangle {
            anchors.fill: parent
            visible: !app.group.windows && !appIcon.valid
            radius: 8
            color: UI.Style.tone(0.10)

            UI.Icon {
                anchors.centerIn: parent
                name: "music"
                size: 15
            }
        }
    }

    // Notifications and alerts: plasma-pa's saved entry for the "event"
    // role, which every notification sound plays under. Its output is a
    // device name; none means the default output.
    component SystemSoundsRow: MixerRow {
        id: sounds

        property var entry: null
        readonly property var target: entry && entry.device ? page.byName(page.outputs, entry.device) : null

        title: qsTr("System sounds")
        subtitle: qsTr("Notifications and alerts")
        muted: entry !== null && entry.muted
        level: entry ? Math.min(100, page.percent(entry.volume)) : 0
        deviceIndex: target ? target.index : page.output ? page.output.index : -1

        onVolumeMoved: value => {
            if (!entry) {
                return;
            }
            entry.volume = page.toVolume(value);
            if (entry.muted && value > 0) {
                entry.muted = false;
            }
        }
        onMuteClicked: if (entry) entry.muted = !entry.muted
        onDeviceChosen: index => {
            const sink = page.byIndex(page.outputs, index);
            if (entry && sink) {
                entry.device = sink.name;
            }
        }

        Rectangle {
            anchors.fill: parent
            radius: 8
            color: UI.Style.tone(0.10)

            UI.Icon {
                anchors.centerIn: parent
                name: "bell"
                size: 15
            }
        }
    }
}
