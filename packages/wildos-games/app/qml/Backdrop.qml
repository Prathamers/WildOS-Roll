import QtQuick
import WildOS.UI as UI

// The artwork of the game in focus, filling the window. A new game fades in over the last
// one once its picture is ready, and the whole drifts slowly while the window is in use.
Item {
    id: backdrop

    property var game: ({})
    property color tint: "#8fb5ff"
    property bool drifting: true
    property int front: 0
    // What is on screen or loading behind it, as the game's key and its picture.
    property string chosen
    property string asked
    property bool changing: false
    // Games known to have no scene of their own, which are not waited for again.
    property var plain: ({})

    clip: true

    function idOf(game): string {
        return (game?.key ?? "") + "\n" + String(game?.scene || game?.hero || game?.cover || "");
    }

    function show() {
        const id = idOf(game);
        if (layers.count < 2 || fade.running || id === chosen) {
            return;
        }
        if (!game?.scene) {
            plain[game?.key ?? ""] = true;
        }
        const back = layers.itemAt(1 - front);
        chosen = id;
        changing = true;
        back.game = game;
        back.tint = tint;
        startWhenReady();
    }

    // The new picture is drawn unseen for a moment first. Handing one this large to the
    // graphics card takes longer than a frame, which would show as a stutter in the fade.
    function startWhenReady() {
        if (changing && !fade.running && layers.itemAt(1 - front).settled) {
            layers.itemAt(1 - front).opacity = 0.004;
            prime.restart();
        }
    }

    onGameChanged: {
        const id = idOf(game);
        if (id === asked) {
            return;
        }
        asked = id;
        // A scene can be on its way still. The last game's picture stays up for it, so that
        // the main artwork does not come and go.
        const waiting = game?.source === "Steam" && !game?.scene && !plain[game?.key ?? ""];
        settle.interval = chosen.length === 0 ? 0 : waiting ? 1500 : 140;
        settle.restart();
    }
    onTintChanged: {
        if (chosen.length > 0 && idOf(game) === chosen) {
            layers.itemAt(changing ? 1 - front : front).tint = tint;
        }
    }

    // Holding an arrow key passes many games; only the one stopped at is loaded.
    Timer {
        id: settle
        onTriggered: backdrop.show()
    }

    Timer {
        id: prime
        interval: 80
        onTriggered: {
            const back = layers.itemAt(1 - backdrop.front);
            if (backdrop.changing && back.settled) {
                fade.target = back;
                fade.start();
            }
        }
    }

    NumberAnimation {
        id: fade
        property: "opacity"
        from: 0.004
        to: 1
        duration: UI.Style.reducedMotion ? 0 : 700
        easing.type: Easing.InOutQuad
        onFinished: {
            const old = layers.itemAt(backdrop.front);
            backdrop.front = 1 - backdrop.front;
            backdrop.changing = false;
            old.opacity = 0;
            // Another game may have been chosen during the fade.
            if (!settle.running) {
                backdrop.show();
            }
        }
    }

    Item {
        id: drift
        x: -0.03 * parent.width
        y: -0.03 * parent.height
        width: 1.06 * parent.width
        height: 1.06 * parent.height
        property real amount: 0
        transform: [
            Scale {
                origin.x: drift.width / 2
                origin.y: drift.height / 2
                xScale: 1 + 0.07 * drift.amount
                yScale: xScale
            },
            Translate { x: -0.012 * drift.width * drift.amount }
        ]

        SequentialAnimation on amount {
            running: !UI.Style.reducedMotion
            paused: running && !backdrop.drifting
            loops: Animation.Infinite
            NumberAnimation { from: 0; to: 1; duration: 36000; easing.type: Easing.InOutSine }
            NumberAnimation { from: 1; to: 0; duration: 36000; easing.type: Easing.InOutSine }
        }

        Repeater {
            id: layers
            model: 2

            Artwork {
                required property int index
                anchors.fill: parent
                behind: true
                // The one coming in covers the one that is there.
                z: backdrop.front === index ? 0 : 1
                opacity: 0
                onSettledChanged: if (index !== backdrop.front) backdrop.startWhenReady()
            }
        }
    }
}
