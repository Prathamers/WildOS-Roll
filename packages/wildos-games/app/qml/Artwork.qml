import QtQuick
import QtQuick.Effects

// One game's picture: wide where the source has one, its cover blurred behind where it has
// not, and a plain tint where there is no picture at all.
Item {
    id: art

    property var game: ({})
    property bool wide: true
    // On a card: the store's banner, which has the game's name on it, where there is one.
    property bool onCard: false
    // Behind everything: a scene from the game where there is one, decoded at its full size
    // because it fills a window of any size.
    property bool behind: false
    readonly property bool showsName: onCard && !!game?.banner && heroUsable
    property color tint: "#8fb5ff"
    property real corner: 0
    // Cards and covers are kept at twice the size they are drawn. Rounding their corners and
    // growing the one in focus each draw the picture again, which softens it at its exact size.
    readonly property real spare: corner > 0 ? 2 : 1
    readonly property real pixels: spare * Screen.devicePixelRatio
    readonly property string hero: String((onCard ? game?.banner : behind ? game?.scene : "") || game?.hero || "")
    readonly property string cover: game?.cover ? String(game.cover) : ""
    readonly property bool heroUsable: hero.length > 0 && heroImage.status !== Image.Error
    readonly property bool coverUsable: cover.length > 0 && coverImage.status !== Image.Error
    // Whether what shows is the game's own picture in the shape asked for, title included.
    readonly property bool proper: wide ? heroUsable : coverUsable
    readonly property bool settled: heroImage.status !== Image.Loading && coverImage.status !== Image.Loading

    Rectangle {
        anchors.fill: parent
        radius: art.corner
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.darker(art.tint, 2.6) }
            GradientStop { position: 1; color: Qt.darker(art.tint, 6) }
        }
    }

    Item {
        id: picture
        anchors.fill: parent
        // Square corners need no second drawing.
        visible: art.corner <= 0
        layer.enabled: art.corner > 0
        layer.smooth: true
        layer.textureSize: Qt.size(Math.ceil(width * art.pixels), Math.ceil(height * art.pixels))

        Image {
            id: coverImage
            anchors.fill: parent
            source: art.wide ? (art.heroUsable ? "" : art.cover) : art.cover
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            retainWhileLoading: true
            sourceSize.width: Math.ceil((art.wide ? 0.3 : 1) * art.width * art.pixels)
            layer.enabled: art.wide && status === Image.Ready
            layer.effect: MultiEffect {
                autoPaddingEnabled: false
                blurEnabled: true
                blur: 1
                blurMax: 48
            }
        }

        Image {
            id: heroImage
            anchors.fill: parent
            source: art.wide ? art.hero : (art.coverUsable ? "" : art.hero)
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            retainWhileLoading: true
            mipmap: art.behind
            sourceSize: art.behind ? undefined
                : Qt.size(Math.ceil(art.width * art.pixels), Math.ceil(art.height * art.pixels))
        }
    }

    Rectangle {
        id: shape
        anchors.fill: parent
        radius: art.corner
        visible: false
        layer.enabled: true
    }

    MultiEffect {
        anchors.fill: parent
        source: picture
        visible: art.corner > 0 && (art.heroUsable || art.coverUsable)
        autoPaddingEnabled: false
        maskEnabled: true
        maskSource: shape
        maskThresholdMin: 0.5
        maskSpreadAtMin: 1
    }

    property bool dimmed: false

    // Not installed: a little darker by a sheet of black, with its colours kept. Draining them
    // made most of a library look washed out.
    Rectangle {
        anchors.fill: parent
        radius: art.corner
        visible: art.dimmed
        color: Qt.rgba(0, 0, 0, 0.32)
    }
}
