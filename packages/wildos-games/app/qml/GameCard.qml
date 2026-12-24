import QtQuick
import WildOS.UI as UI

// A landscape card in one of Home's rows.
Item {
    id: card

    property real em: 8
    property var game: ({})
    property color tint: "#8fb5ff"
    property bool focused: false
    property bool showProgress: false
    readonly property int progress: game?.achievementsTotal > 0
        ? Math.round(100 * game.achievementsUnlocked / game.achievementsTotal) : 0

    width: 28 * em
    height: 15.75 * em
    z: focused ? 1 : 0
    scale: focused ? 1.06 : 1
    Accessible.role: Accessible.ListItem
    Accessible.name: game?.title ?? ""

    onGameChanged: want()
    Component.onCompleted: want()

    function want() {
        if (game?.key) {
            Shelves.want(game.key, "card");
        }
    }

    Behavior on scale { NumberAnimation { duration: UI.Style.reducedMotion ? 0 : 250; easing.type: Easing.OutQuad } }

    Artwork {
        id: art
        anchors.fill: parent
        onCard: true
        game: card.game
        tint: card.tint
        corner: 0.8 * card.em
        dimmed: card.game?.installed === false
    }

    Rectangle {
        anchors.fill: parent
        visible: !art.showsName
        radius: 0.8 * card.em
        gradient: Gradient {
            GradientStop { position: 0.38; color: "transparent" }
            GradientStop { position: 1; color: Qt.rgba(0, 0, 0, 0.78) }
        }
    }

    Image {
        id: logo
        readonly property real ratio: implicitHeight > 0 ? implicitWidth / implicitHeight : 1
        x: 1.1 * card.em
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 1.3 * card.em
        source: LogoArt.revision >= 0 ? LogoArt.of(card.game?.logo ?? "") : ""
        visible: !art.showsName && status === Image.Ready && implicitHeight > 0
        asynchronous: true
        mipmap: true
        sourceSize.width: 512
        height: Math.min(5 * card.em, 15 * card.em / ratio)
        width: height * ratio
    }

    Txt {
        em: card.em
        size: 2
        visible: !art.showsName && logo.status !== Image.Loading && !logo.visible
        x: 1.1 * card.em
        width: parent.width - 2 * x
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 1.1 * card.em
        text: card.game?.title ?? ""
        elide: Text.ElideRight
    }

    // Clipped by a window of its own height, so its ends follow the card's corners.
    Item {
        visible: card.showProgress && card.progress > 0
        anchors.bottom: parent.bottom
        width: parent.width
        height: 0.4 * card.em
        clip: true

        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: card.height
            radius: 0.8 * card.em
            color: Qt.rgba(1, 1, 1, 0.22)
        }

        Item {
            width: parent.width * card.progress / 100
            height: parent.height
            clip: true

            Rectangle {
                anchors.bottom: parent.bottom
                width: card.width
                height: card.height
                radius: 0.8 * card.em
                color: card.tint
            }
        }
    }

    Ring {
        em: card.em
        visible: card.focused
    }
}
