import QtQuick
import QtQuick.Layouts
import WildOS.Settings
import WildOS.UI as UI

// The one thing about sound no check can tell: whether it is heard. A test
// sound, the question, and the other outputs when the answer is no.
UI.Card {
    id: confirm

    required property var topic
    property bool playing: false
    property bool asked: false
    property bool failed: false

    function play() {
        playing = true;
        failed = false;
        topic.confirmed = "";
        PcCheck.playTestSound(ok => {
            playing = false;
            asked = ok;
            failed = !ok;
        });
    }

    Column {
        width: parent.width

        UI.SettingRow {
            iconName: "play"
            title: confirm.asked ? qsTr("Did you hear it?") : qsTr("Play a test sound")
            description: confirm.failed ? qsTr("The test sound couldn't be played.")
                : confirm.topic.output ? qsTr("Through %1").arg(confirm.topic.nameOf(confirm.topic.output)) : ""

            UI.Button {
                anchors.verticalCenter: parent.verticalCenter
                visible: confirm.asked && confirm.topic.confirmed.length === 0
                text: qsTr("Yes")
                kind: "primary"
                onClicked: confirm.topic.confirmed = "yes"
            }

            UI.Button {
                anchors.verticalCenter: parent.verticalCenter
                visible: confirm.asked && confirm.topic.confirmed.length === 0
                text: qsTr("No")
                onClicked: confirm.topic.confirmed = "no"
            }

            UI.Button {
                anchors.verticalCenter: parent.verticalCenter
                text: confirm.asked ? qsTr("Play again") : qsTr("Play")
                busy: confirm.playing
                onClicked: confirm.play()
            }
        }

        Repeater {
            model: confirm.topic.confirmed === "no" ? confirm.topic.others : []

            UI.SettingRow {
                id: other
                required property var modelData
                readonly property var info: SoundNames.output(modelData, -1)
                iconName: info.icon
                title: info.title
                description: info.caption

                UI.Button {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Try this one")
                    onClicked: confirm.topic.playThrough(other.modelData)(() => confirm.play())
                }
            }
        }
    }
}
