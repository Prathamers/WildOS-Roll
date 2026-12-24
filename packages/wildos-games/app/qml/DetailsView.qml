import QtQuick
import WildOS.UI as UI

// Details: the same artwork, with what is known about the game on the right and its
// captures along the bottom.
FocusScope {
    id: view

    property real em: 8
    property var game: ({})
    property var words: ({})
    property var facts: ({})
    property var latest: []
    property color tint: "#8fb5ff"
    property bool running: false
    property bool starting: false
    readonly property int achievementsUnlocked: Achievements.total > 0 ? Achievements.unlocked : game?.achievementsUnlocked ?? 0
    readonly property int achievementsTotal: Achievements.total > 0 ? Achievements.total : game?.achievementsTotal ?? 0
    signal backClicked()
    signal playClicked()
    signal favouriteClicked()
    signal moreClicked(var button)
    readonly property Item moreButton: hero.moreButton

    component Fact: Column {
        property alias label: name.text
        property alias value: amount.text
        width: (side.width - 2 * 2.4 * view.em) / 3
        spacing: 0.3 * view.em

        Txt {
            id: name
            em: view.em
            size: 1.35
            width: parent.width
            // Some languages need more room than the column has.
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: Math.max(1, 1 * view.em)
            elide: Text.ElideRight
            opacity: 0.65
        }

        Txt {
            id: amount
            em: view.em
            size: 2.5
            width: parent.width
            elide: Text.ElideRight
            font.weight: UI.Style.weightLight
        }
    }

    PlainTab {
        x: 5 * view.em
        y: 9.45 * view.em
        em: view.em
        size: 1.5
        pad: 0.3
        restOpacity: 0.8
        text: qsTr("← Back")
        Accessible.role: Accessible.Button
        Accessible.name: qsTr("Back")
        onClicked: view.backClicked()
    }

    Hero {
        id: hero
        x: 5 * view.em
        y: 14 * view.em
        width: 62 * view.em
        em: view.em
        detailed: true
        game: view.game
        words: view.words
        tint: view.tint
        running: view.running
        starting: view.starting
        onPlayClicked: view.playClicked()
        onFavouriteClicked: view.favouriteClicked()
        onMoreClicked: button => view.moreClicked(button)
    }

    Column {
        id: side
        anchors.right: parent.right
        anchors.rightMargin: 5 * view.em
        y: 14.5 * view.em
        width: 56 * view.em
        spacing: 3 * view.em

        Grid {
            columns: 3
            columnSpacing: 2.4 * view.em
            rowSpacing: 2 * view.em

            Fact {
                label: qsTr("Time played")
                value: view.game?.playedSeconds > 0 ? Say.shortTime(view.game.playedSeconds) : qsTr("None yet")
            }
            Fact {
                label: qsTr("Last played")
                value: Say.when(view.game?.lastPlayed ?? 0)
            }
            Fact {
                label: qsTr("Achievements")
                value: view.achievementsTotal > 0 ? qsTr("%1 of %2").arg(view.achievementsUnlocked).arg(view.achievementsTotal) : qsTr("None")

                Item {
                    visible: view.achievementsTotal > 0
                    width: parent.width
                    height: 1 * view.em

                    Rectangle {
                        id: meter
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: 0.4 * view.em
                        radius: 0.2 * view.em
                        color: Qt.rgba(1, 1, 1, 0.2)

                        Rectangle {
                            width: parent.width * view.achievementsUnlocked / Math.max(1, view.achievementsTotal)
                            height: parent.height
                            radius: parent.radius
                            color: view.tint
                        }
                    }
                }
            }
            Fact {
                label: qsTr("Size on disk")
                value: view.game?.installed === false ? qsTr("Not installed") : view.facts?.size || qsTr("Not known")
            }
            Fact {
                label: qsTr("Source")
                value: view.game?.source ?? ""
            }
            Fact {
                label: qsTr("Runs with")
                value: view.facts?.runsWith ?? ""
            }
        }

        Column {
            width: parent.width
            visible: view.latest.length > 0

            Txt {
                em: view.em
                size: 1.5
                opacity: 0.9
                font.weight: UI.Style.weightMedium
                bottomPadding: 0.7 * 1.5 * view.em
                text: qsTr("Latest achievements")
            }

            Repeater {
                model: view.latest

                Item {
                    id: achievement
                    required property var modelData
                    width: side.width
                    height: title.implicitHeight + 1.8 * view.em

                    Rectangle {
                        width: parent.width
                        height: 1
                        color: Qt.rgba(1, 1, 1, 0.14)
                    }

                    Txt {
                        id: title
                        anchors.verticalCenter: parent.verticalCenter
                        em: view.em
                        size: 1.5
                        width: parent.width - date.width - 2 * view.em
                        elide: Text.ElideRight
                        text: achievement.modelData.title
                    }

                    Txt {
                        id: date
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        em: view.em
                        size: 1.5
                        opacity: 0.6
                        text: achievement.modelData.when > 0 ? Say.when(achievement.modelData.when) : ""
                    }
                }
            }
        }
    }

    Column {
        id: strip
        readonly property var captures: view.facts?.captures ?? []
        visible: captures.length > 0
        x: 5 * view.em
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 4.5 * view.em
        spacing: 0.7 * 1.5 * view.em

        Txt {
            em: view.em
            size: 1.5
            opacity: 0.9
            font.weight: UI.Style.weightMedium
            text: qsTr("Captures")
        }

        Row {
            spacing: 1.4 * view.em

            Repeater {
                model: strip.captures

                Item {
                    id: capture
                    required property var modelData
                    width: (150 - 4 * 1.4) / 5 * view.em
                    height: width * 9 / 16
                    activeFocusOnTab: true
                    Accessible.role: Accessible.Button
                    Accessible.name: qsTr("Open this capture")
                    Accessible.onPressAction: open()
                    Keys.onReturnPressed: open()
                    Keys.onSpacePressed: open()

                    function open() {
                        Qt.openUrlExternally("file://" + encodeURI(modelData.path).replace(/#/g, "%23").replace(/\?/g, "%3F"));
                    }

                    Artwork {
                        anchors.fill: parent
                        game: ({ hero: capture.modelData.image })
                        tint: view.tint
                        corner: 0.7 * view.em
                    }

                    Ring {
                        em: view.em
                        gap: 0.14
                        thickness: 0.18
                        targetRadius: 0.7 * view.em
                        visible: capture.activeFocus || hover.hovered
                    }

                    HoverHandler { id: hover }
                    TapHandler { onTapped: capture.open() }
                }
            }
        }
    }
}
