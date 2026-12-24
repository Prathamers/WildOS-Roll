import QtQuick
import QtQuick.Layouts
import WildOS.Settings
import WildOS.UI as UI

// Personalisation > Widgets: the stacks of widgets along the screen edges
// (wildos-edgewidgets). Which widgets go where is chosen on the desktop
// itself, in edit mode; this page turns them on and sets their look.
PageScroll {
    id: page

    UI.Card {
        Layout.fillWidth: true

        Column {
            width: parent.width

            UI.SettingRow {
                title: qsTr("Show widgets")
                description: qsTr("Clock, weather, your calendar and live readings in stacks along the edges of the screen")
                status: EdgeWidgets.enabled ? qsTr("On") : qsTr("Off")
                leading: PathIcon {
                    name: "edge-widgets"
                    size: 20
                }

                UI.Toggle {
                    anchors.verticalCenter: parent.verticalCenter
                    checked: EdgeWidgets.enabled
                    Accessible.name: qsTr("Show widgets")
                    onToggled: EdgeWidgets.enabled = checked
                }
            }

            UI.SettingRow {
                title: qsTr("Choose widgets")
                description: qsTr("Drag widgets onto any edge, move them between edges or take them away. You can also right-click the desktop and choose Edit widgets.")
                leading: PathIcon {
                    name: "layout-grid"
                    size: 20
                }

                UI.Button {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Edit widgets")
                    onClicked: EdgeWidgets.edit()
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10

        SectionTitle {
            text: qsTr("Look and place")
        }

        UI.Card {
            Layout.fillWidth: true
            enabled: EdgeWidgets.enabled

            Column {
                width: parent.width

                UI.SettingRow {
                    title: qsTr("Style")
                    description: qsTr("Cards sit on a backing plate like the rest of Wild OS; bare widgets sit straight on the wallpaper")

                    UI.ComboBox {
                        anchors.verticalCenter: parent.verticalCenter
                        Accessible.name: qsTr("Style")
                        model: [
                            { value: "cards", text: qsTr("Cards") },
                            { value: "bare", text: qsTr("Bare") }
                        ]
                        readonly property string choice: EdgeWidgets.style
                        currentIndex: model ? model.findIndex(o => o.value === choice) : -1
                        onActivated: index => EdgeWidgets.style = model[index].value
                    }
                }

                UI.SettingRow {
                    title: qsTr("Widget colours")
                    description: qsTr("A colour for each reading that changes as it runs hot or fills up, or your theme colour for everything")

                    UI.ComboBox {
                        anchors.verticalCenter: parent.verticalCenter
                        Accessible.name: qsTr("Widget colours")
                        model: [
                            { value: "lively", text: qsTr("Lively") },
                            { value: "theme", text: qsTr("Theme colour only") }
                        ]
                        readonly property string choice: EdgeWidgets.colours
                        currentIndex: model ? model.findIndex(o => o.value === choice) : -1
                        onActivated: index => EdgeWidgets.colours = model[index].value
                    }
                }

                UI.SettingRow {
                    title: qsTr("Windows and widgets")
                    description: qsTr("Windows can go over the widgets, or stop at them so the widgets always show")

                    UI.ComboBox {
                        anchors.verticalCenter: parent.verticalCenter
                        Accessible.name: qsTr("Windows and widgets")
                        model: [
                            { value: false, text: qsTr("Windows cover them") },
                            { value: true, text: qsTr("Windows stop at them") }
                        ]
                        readonly property bool choice: EdgeWidgets.reserve
                        currentIndex: model ? model.findIndex(o => o.value === choice) : -1
                        onActivated: index => EdgeWidgets.reserve = model[index].value
                    }
                }
            }
        }
    }

    UI.Label {
        Layout.fillWidth: true
        text: qsTr("Readings come from this PC and Wild OS's own apps. Only Weather goes online, to fetch the forecast for the place you type.")
        size: 12
        color: UI.Style.inkMuted
        wrapMode: Text.Wrap
    }
}
