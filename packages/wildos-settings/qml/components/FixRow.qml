import QtQuick
import WildOS.Settings
import WildOS.UI as UI

// Fix a problem's way in from the page of the thing that doesn't work.
UI.SettingRow {
    // Which one, by its id in Problems.
    required property string topic

    iconName: "wand"
    title: qsTr("Fix a problem")
    description: Problems.find(topic).description
    chevron: true
    onClicked: Navigator.open("fix:" + topic)
}
