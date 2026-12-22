import QtQuick
import org.kde.plasma.private.volume
import WildOS.Settings
import WildOS.UI as UI

// Why there is no sound: the service, something to play through, where it
// plays, how loud, and apps that were muted by themselves. Whether anything
// is heard is for the person to say (SoundConfirm).
Topic {
    id: topic

    clearText: confirmed === "no" ? qsTr("This PC is playing it. Check the power, cable and volume of the speakers or headphones themselves.")
        : output ? qsTr("Sound should come from %1. Play a test sound to be sure.").arg(nameOf(output)) : ""
    confirmedText: qsTr("Sound is working")
    confirm: SoundConfirm {
        topic: topic
    }

    property var outputs: []
    property var cards: []
    property var playing: []
    readonly property var output: outputs.find(s => s && s.default)
        || (PreferredDevice.sink && PreferredDevice.sink.name !== "auto_null" ? PreferredDevice.sink : null)
    // The others that could be playing instead.
    readonly property var others: outputs.filter(s => s && s !== output && plugged(s))

    function nameOf(sink) {
        return SoundNames.output(sink, -1).title;
    }

    function plugged(sink) {
        const port = SoundNames.activePort(sink);
        return !port || port.availability !== Port.Unavailable;
    }

    component Collector: Instantiator {
        signal listed(var list)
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
            listed(list);
        }
        onObjectAdded: collect()
        onObjectRemoved: collect()
    }

    // The same devices and apps the Sound page lists.
    PulseObjectFilterModel {
        id: sinks
        filterOutInactiveDevices: true
        filterVirtualDevices: true
        sourceModel: SinkModel {}
    }

    PulseObjectFilterModel {
        id: streams
        filters: [ { role: "VirtualStream", value: false } ]
        sourceModel: SinkInputModel {}
    }

    Collector {
        model: sinks
        onListed: list => {
            topic.outputs = list;
            if (UI.SoundOutputs.followSwitch(topic.pendingSwitch, list)) {
                topic.pendingSwitch = null;
            }
        }
    }

    Collector {
        model: CardModel {}
        onListed: list => topic.cards = list
    }

    Collector {
        model: streams
        onListed: list => topic.playing = list
    }

    property var pendingSwitch: null

    Timer {
        id: waiter
        property var ready: null
        property var then: null
        property int left: 0
        interval: 250
        repeat: true
        onTriggered: {
            if (ready() || --left <= 0) {
                stop();
                then();
            }
        }
    }

    function wait(seconds, ready, then) {
        waiter.ready = ready;
        waiter.then = then;
        waiter.left = seconds * 4;
        waiter.restart();
    }

    steps: [
        { label: qsTr("Sound service"), run: service },
        { label: qsTr("Speakers and headphones"), run: devices },
        { label: qsTr("Where sound plays"), run: place },
        { label: qsTr("Volume"), run: volume },
        { label: qsTr("Apps playing now"), run: apps }
    ]

    function service(report) {
        PcCheck.soundService(ok => report(ok ? {} : { findings: [{ id: "service", blocks: true, icon: "sound-off",
            title: qsTr("The sound service isn't working"),
            text: qsTr("Fix starts it again. Anything playing stops for a moment."),
            fix: done => PcCheck.restartSound(done) }] }));
    }

    function devices(report) {
        // The list fills in a moment after the page asks for it, or after
        // the service was started again.
        wait(8, () => outputs.length > 0, () => {
            if (outputs.length > 0) {
                report({ note: outputs.map(nameOf).join(", ") });
                return;
            }
            const idle = UI.SoundOutputs.idleOutputs(cards);
            if (idle.length > 0) {
                report({ findings: [{ id: "idle", blocks: true, icon: "sound-off", title: qsTr("The sound card is set not to play"),
                    text: qsTr("Fix plays it through %1.").arg(idle[0].name),
                    fix: done => {
                        pendingSwitch = UI.SoundOutputs.switchProfile(idle[0].card, idle[0].position, outputs);
                        wait(5, () => outputs.length > 0, () => done(outputs.length > 0));
                    } }] });
                return;
            }
            report({ findings: [PcCheck.hasSoundCard()
                ? { id: "outputs", blocks: true, icon: "headphones", title: qsTr("No speakers or headphones found"),
                    text: qsTr("Plug some in or connect them over Bluetooth"), link: { text: "Bluetooth", page: "bluetooth" } }
                : { id: "card", blocks: true, icon: "sound-off", title: qsTr("No sound card found"),
                    text: qsTr("Devices shows what it needs."),
                    link: { text: qsTr("Devices"), page: "hardware" } }] });
        });
    }

    function place(report) {
        if (output && plugged(output)) {
            report({ note: nameOf(output) });
            return;
        }
        // Without an output, something other than a device was made the
        // default, such as an effects app that is no longer there.
        const next = output ? others[0] : outputs[0];
        report({ findings: [{ id: "place", blocks: true, icon: "headphones", title: qsTr("Sound goes to something that isn't plugged in"),
            text: next ? qsTr("Fix plays it through %1.").arg(nameOf(next)) : qsTr("Plug some in or connect them over Bluetooth"),
            link: { text: qsTr("Sound"), page: "sound" }, fix: next ? playThrough(next) : undefined }] });
    }

    function playThrough(sink) {
        return done => {
            sink.default = true;
            wait(3, () => output === sink, () => done(output === sink));
        };
    }

    function percent(volume) {
        return Math.round(volume / PulseAudio.NormalVolume * 100);
    }

    function volume(report) {
        const level = percent(output.volume);
        if (!output.muted && level > 5) {
            report({ note: qsTr("%1%").arg(level) });
            return;
        }
        const device = output;
        report({ findings: [{ id: "volume", icon: "sound-off", title: device.muted ? qsTr("Sound is muted") : qsTr("The volume is almost at zero"),
            text: qsTr("Fix turns %1 back up.").arg(nameOf(device)),
            fix: done => {
                device.muted = false;
                if (level <= 5) {
                    device.volume = Math.round(PulseAudio.NormalVolume * 0.4);
                }
                wait(2, () => !device.muted && percent(device.volume) > 5, () => done(true));
            } }] });
    }

    function appName(stream) {
        return String(SoundNames.props(stream)["application.name"] || (stream.client ? stream.client.name : "") || stream.name);
    }

    function apps(report) {
        const quiet = playing.filter(s => s && (s.muted || percent(s.volume) === 0));
        if (quiet.length === 0) {
            report({});
            return;
        }
        const names = quiet.map(appName).filter((name, i, all) => all.indexOf(name) === i).join(", ");
        report({ findings: [{ id: "apps", icon: "sound-off", title: qsTr("%1 is muted").arg(names),
            text: qsTr("Fix switches it back on."),
            fix: done => {
                for (const s of quiet) {
                    s.muted = false;
                    if (percent(s.volume) === 0) {
                        s.volume = PulseAudio.NormalVolume;
                    }
                }
                wait(2, () => quiet.every(s => !s || !s.muted), () => done(true));
            } }] });
    }
}
