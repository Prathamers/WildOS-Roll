pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects
import WildOS.UI as UI
import org.kde.plasma.private.mpris as Mpris
import org.wildos.edgewidgets

// Whatever is playing, from MPRIS on the session bus through Plasma's media
// module: the player Plasma treats as current, the one the media keys and
// the lock screen control. Art, title and artist, a level meter, previous,
// play or pause, next, and how far through the track is. In a card the art,
// blurred and darkened, fills the plate, and the meter and the bar take a
// colour from it.
// The meter is decoration: it moves only while something plays and
// `animate` is true, and is never driven by the sound itself.
EdgeWidget {
    id: widget

    title: qsTr("Now playing")
    iconName: "music"
    stripWidth: 250
    implicitHeight: topPadding + bottomPadding + column.implicitHeight

    property Item player: null
    readonly property var current: player ? player.model : null
    readonly property var container: current ? current.container : null
    readonly property bool playing: current !== null && current.playbackStatus === Mpris.PlaybackStatus.Playing
    readonly property bool hasTrack: current !== null && current.playbackStatus > Mpris.PlaybackStatus.Stopped
    readonly property real length: container ? Number(container.length) || 0 : 0
    readonly property real position: container ? Number(container.position) || 0 : 0

    readonly property string trackName: !current ? qsTr("Nothing playing")
        : current.track.length > 0 ? current.track
        : hasTrack ? qsTr("Untitled") : qsTr("Nothing playing")
    readonly property string artistName: current ? (current.artist || current.identity || "") : ""

    readonly property alias art: cover
    readonly property bool hasArt: cover.status === Image.Ready
    property color picked: "#c9cdd6"
    readonly property color colour: lively && hasArt ? legibleText(picked) : accent

    // Minutes and seconds of a time in microseconds, as players show it.
    function clock(time: real): string {
        const seconds = Math.max(0, Math.floor(time / 1000000));
        const pad = n => String(n).padStart(2, "0");
        const hours = Math.floor(seconds / 3600);
        const minutes = Math.floor(seconds / 60) % 60;
        return (hours > 0 ? hours + ":" + pad(minutes) : minutes) + ":" + pad(seconds % 60);
    }

    backdrop: small ? (hasTrack ? coverBackdrop : null) : strip || !hasArt ? null : artBackdrop

    smallFace: Component {
        NowPlayingSmall {
            owner: widget
        }
    }
    largeFace: Component {
        NowPlayingLarge {
            owner: widget
        }
    }

    // A small widget is the cover itself, darker where the names are.
    Component {
        id: coverBackdrop

        Item {
            AlbumArt {
                anchors.fill: parent
                owner: widget
                radius: 0
                shadow: false
            }
            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0) }
                    GradientStop { position: 0.3; color: Qt.rgba(0, 0, 0, 0.06) }
                    GradientStop { position: 1; color: Qt.rgba(0, 0, 0, 0.74) }
                }
            }
        }
    }

    Component {
        id: artBackdrop

        Rectangle {
            color: "#14161e"

            Image {
                id: wide
                anchors.fill: parent
                anchors.margins: -30
                fillMode: Image.PreserveAspectCrop
                sourceSize: Qt.size(156, 156)
                source: cover.source
                visible: false
            }
            MultiEffect {
                anchors.fill: wide
                source: wide
                autoPaddingEnabled: false
                blurEnabled: true
                blur: 1
                blurMax: 64
                saturation: 0.3
                opacity: 0.4
            }
        }
    }

    // Read here for every size, and drawn by what shows it.
    Image {
        id: cover
        width: 104
        height: 104
        asynchronous: true
        fillMode: Image.PreserveAspectCrop
        sourceSize: widget.large ? Qt.size(560, 560) : widget.small ? Qt.size(280, 280) : Qt.size(156, 156)
        source: widget.current ? widget.current.artUrl : ""
        visible: false
        onStatusChanged: {
            if (status === Image.Ready) {
                grabToImage(result => widget.picked = ArtColour.pick(result.image), Qt.size(32, 32));
            }
        }
    }

    Repeater {
        model: Mpris.MultiplexerModel {}

        delegate: Item {
            id: entry
            required property var model
            Component.onCompleted: widget.player = entry
            Component.onDestruction: {
                if (widget.player === entry) {
                    widget.player = null;
                }
            }
        }
    }

    // MPRIS players report the position only when asked; once a second
    // while the bar can be seen moving.
    Timer {
        running: widget.playing && widget.animate && widget.length > 0
        repeat: true
        interval: 1000
        onTriggered: {
            if (widget.container && typeof widget.container.updatePosition === "function") {
                widget.container.updatePosition();
            }
        }
    }

    Column {
        id: column
        visible: widget.regular
        width: parent.width
        height: widget.strip ? parent.height : implicitHeight
        spacing: widget.spacing

        Row {
            id: top
            width: parent.width
            spacing: 10

            AlbumArt {
                id: artBox
                width: widget.strip ? 42 : 52
                height: width
                radius: widget.strip ? 8 : 9
                shadow: !widget.strip
                owner: widget
            }

            Column {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - artBox.width - meter.width - parent.spacing * 2
                spacing: 1

                UI.Label {
                    color: EdgeInk.ink
                    width: parent.width
                    size: 13.5
                    font.weight: UI.Style.weightMedium
                    text: widget.trackName
                }
                UI.Label {
                    width: parent.width
                    visible: text.length > 0
                    size: 12
                    color: EdgeInk.sub
                    text: widget.artistName
                }
            }

            LevelMeter {
                id: meter
                anchors.verticalCenter: parent.verticalCenter
                playing: widget.playing
                animate: widget.animate
                colour: widget.colour
            }
        }

        // The strip pushes the controls to the bottom, as the model does.
        Row {
            id: controls
            width: parent.width
            spacing: 12
            enabled: widget.current !== null && widget.current.canControl !== false && !widget.editing

            MediaControls {
                id: buttons
                anchors.verticalCenter: parent.verticalCenter
                owner: widget
            }

            EdgeBar {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - buttons.width - parent.spacing
                height: widget.strip ? 5 : 6
                visible: widget.length > 0
                value: widget.length > 0 ? widget.position / widget.length : 0
                colour: widget.colour
            }
        }

        TrackTimes {
            visible: !widget.strip && widget.length > 0
            width: parent.width
            owner: widget
        }
    }
}
