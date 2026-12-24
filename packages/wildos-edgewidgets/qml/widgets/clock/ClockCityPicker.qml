pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import WildOS.UI as UI
import org.wildos.edgewidgets

// Picking the Clock widget's other cities: up to four, from the same time
// zone list and search as Settings > Time and language > Date and time.
// A window of its own, since a strip is too short to hold a list and the
// widgets' layer takes no typing.
UI.AppWindow {
    id: picker

    // Zone ids, as saved.
    property var chosen: []
    signal picked(var list)

    readonly property int most: 4
    readonly property var zones: WorldClock.timeZones()
    readonly property var shown: {
        const words = search.text.toLowerCase().split(/\s+/).filter(word => word.length > 0);
        if (words.length === 0) {
            return zones;
        }
        return zones.filter(zone => {
            const names = (zone.text + " " + zone.value.replace(/_/g, " ")).toLowerCase();
            return words.every(word => names.includes(word));
        });
    }

    function add(zone: string): void {
        if (chosen.indexOf(zone) >= 0 || chosen.length >= most) {
            return;
        }
        picked(chosen.concat([zone]));
    }

    function remove(zone: string): void {
        picked(chosen.filter(z => z !== zone));
    }

    width: 400
    height: 500
    minimumWidth: 320
    minimumHeight: 360
    rememberSize: false
    deep: true
    title: qsTr("Clock cities")

    Shortcut {
        sequence: "Escape"
        onActivated: picker.close()
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: picker.maximised ? 0 : 1
        spacing: 0

        UI.TitleBar {
            Layout.fillWidth: true
            frame: picker.frame
            title: picker.title
            buttons.showMaximise: false
            buttons.showMinimise: false
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 16
            Layout.topMargin: 4
            spacing: 12

            UI.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: UI.Style.inkMuted
                text: qsTr("Show the time in up to four other places. The regular clock shows the first two and the large one all of them.")
            }

            Repeater {
                model: picker.chosen

                RowLayout {
                    id: chosenRow
                    required property string modelData
                    Layout.fillWidth: true
                    spacing: 8

                    UI.Icon {
                        name: "globe"
                        size: 16
                        color: UI.Style.iconMuted
                    }
                    UI.Label {
                        Layout.fillWidth: true
                        text: WorldClock.city(chosenRow.modelData)
                    }
                    UI.Label {
                        color: UI.Style.inkMuted
                        font.features: { "tnum": 1 }
                        text: WorldClock.timeIn(chosenRow.modelData, UI.TimeFormat.shortFormat)
                    }
                    UI.IconButton {
                        iconName: "close"
                        iconSize: 14
                        tip: qsTr("Remove %1").arg(WorldClock.city(chosenRow.modelData))
                        onClicked: picker.remove(chosenRow.modelData)
                    }
                }
            }

            UI.SearchField {
                id: search
                Layout.fillWidth: true
                enabled: picker.chosen.length < picker.most
                placeholderText: picker.chosen.length < picker.most ? qsTr("Search time zones") : qsTr("Remove a place to add another")
                Component.onCompleted: forceActiveFocus()
                onAccepted: {
                    if (picker.shown.length > 0) {
                        picker.add(picker.shown[0].value);
                        text = "";
                    }
                }
            }

            ListView {
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                enabled: picker.chosen.length < picker.most
                opacity: enabled ? 1 : UI.Style.disabledOpacity
                model: picker.shown
                boundsBehavior: Flickable.StopAtBounds

                T.ScrollBar.vertical: UI.ScrollBar {}

                delegate: Rectangle {
                    id: row
                    required property var modelData
                    readonly property bool taken: picker.chosen.indexOf(modelData.value) >= 0
                    width: list.width
                    height: 36
                    radius: UI.Style.radiusXs
                    color: rowMouse.pressed ? UI.Style.surfacePressed : rowMouse.containsMouse ? UI.Style.surfaceHover : "transparent"

                    UI.Label {
                        anchors.left: parent.left
                        anchors.right: tick.left
                        anchors.leftMargin: 10
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        size: 13
                        text: row.modelData.text
                        color: row.taken ? UI.Style.inkMuted : UI.Style.ink
                    }

                    UI.Icon {
                        id: tick
                        anchors.right: parent.right
                        anchors.rightMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        visible: row.taken
                        name: "check"
                        size: 14
                        color: UI.Style.accentText
                    }

                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: picker.add(row.modelData.value)
                    }
                }
            }
        }
    }
}
