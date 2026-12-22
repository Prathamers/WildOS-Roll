pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import WildOS.UI as UI

// Choosing the place for the lock screen's weather, typed in and picked from
// what is found, as for the top bar's Weather and the widget. The search is
// the top bar's own (readings/WeatherLocator.qml). Where the PC is is never
// looked up or sent.
UI.Dialog {
    id: dialog

    // { source, place }
    signal picked(var choice)

    readonly property var locator: locatorLoader.item
    property int current: 0
    property bool resolving: false
    property bool unresolved: false

    title: qsTr("Weather for which place?")
    iconName: "location"
    text: qsTr("Only the place you type here is sent to the weather service, nothing else about where you are.")

    onOpened: {
        field.clear();
        current = 0;
        resolving = false;
        unresolved = false;
        field.forceActiveFocus();
    }

    // Plasma names a result "Place, region (Provider)".
    function parts(name: string): var {
        const open = name.lastIndexOf(" (");
        const where = open > 0 ? name.slice(0, open) : name;
        const provider = open > 0 ? name.slice(open + 2, name.length - 1) : "";
        const comma = where.indexOf(",");
        return {
            title: comma > 0 ? where.slice(0, comma).trim() : where,
            subtitle: [comma > 0 ? where.slice(comma + 1).trim() : "", provider].filter(s => s.length > 0).join(", ")
        };
    }

    function pick(place: var): void {
        if (place.vn) {
            // Put on the map first; only the place picked is looked up.
            resolving = true;
            unresolved = false;
            locator.resolve(place, source => {
                dialog.resolving = false;
                if (!dialog.opened) {
                    return;
                }
                if (source.length === 0) {
                    dialog.unresolved = true;
                    return;
                }
                dialog.finish(source, place.title);
            });
            return;
        }
        // A source is "provider|weather|place, region|id".
        const name = String(place.source).split("|")[2] || place.name;
        finish(place.source, name.split(",")[0].trim());
    }

    function finish(source: string, place: string): void {
        picked({ source: source, place: place });
        close();
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10

        Loader {
            id: locatorLoader
            active: dialog.visible
            visible: false
            source: "file:///usr/share/plasma/plasmoids/org.wildos.topbar/contents/ui/bar/readings/WeatherLocator.qml"
        }

        UI.SearchField {
            id: field
            Layout.fillWidth: true
            placeholderText: qsTr("Find a place")
            Accessible.name: placeholderText
            onTextChanged: {
                dialog.current = 0;
                dialog.unresolved = false;
                delay.restart();
            }
            onAccepted: {
                const found = dialog.locator ? dialog.locator.results : [];
                if (found.length > 0) {
                    dialog.pick(found[Math.min(dialog.current, found.length - 1)]);
                }
            }
            onDownPressed: dialog.current = Math.min(list.count - 1, dialog.current + 1)
            Keys.onUpPressed: dialog.current = Math.max(0, dialog.current - 1)
            onEscapePressed: dialog.close()

            // Each provider is asked over the network; a pause in typing
            // asks once instead of on every letter.
            Timer {
                id: delay
                interval: 500
                onTriggered: {
                    if (dialog.locator) {
                        dialog.locator.search(field.text);
                    }
                }
            }
        }

        // One height whatever is found, so the dialog doesn't jump about.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 232

            UI.Label {
                width: parent.width
                visible: text.length > 0
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                color: UI.Style.inkMuted
                text: {
                    const l = dialog.locator;
                    if (dialog.resolving) {
                        return qsTr("Finding it on the map");
                    }
                    if (dialog.unresolved) {
                        return qsTr("That place isn't on the map yet. Try its district or province.");
                    }
                    if (!l || field.text.trim().length === 0 || l.results.length > 0) {
                        return "";
                    }
                    if (l.searching) {
                        return qsTr("Searching");
                    }
                    return l.searchedFor === field.text.trim()
                        ? qsTr("No places found. Check the spelling, or try a larger town nearby.") : "";
                }
            }

            ListView {
                id: list
                anchors.fill: parent
                visible: count > 0 && !dialog.resolving && !dialog.unresolved
                clip: true
                spacing: 2
                boundsBehavior: Flickable.StopAtBounds
                model: dialog.locator && field.text.trim().length > 0 ? dialog.locator.results : []
                currentIndex: dialog.current
                onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)

                T.ScrollBar.vertical: UI.ScrollBar {}

                delegate: Rectangle {
                    id: row
                    required property var modelData
                    required property int index
                    readonly property var named: dialog.parts(String(modelData.name))
                    width: list.width
                    height: Math.max(46, words.implicitHeight + 10)
                    radius: UI.Style.radiusXs
                    color: rowMouse.pressed ? UI.Style.surfacePressed
                         : rowMouse.containsMouse || dialog.current === index ? UI.Style.surfaceHover : "transparent"
                    Accessible.role: Accessible.Button
                    Accessible.name: [named.title, named.subtitle].filter(s => s.length > 0).join(", ")
                    Accessible.onPressAction: dialog.pick(modelData)

                    Column {
                        id: words
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 1

                        UI.Label {
                            width: parent.width
                            text: row.named.title
                        }
                        UI.Label {
                            width: parent.width
                            visible: text.length > 0
                            size: 12
                            color: UI.Style.inkMuted
                            text: row.named.subtitle
                        }
                    }

                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: dialog.pick(row.modelData)
                    }
                }
            }
        }
    }

    buttons: UI.Button {
        text: qsTr("Cancel")
        onClicked: dialog.close()
    }
}
