pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import WildOS.UI as UI

// The cable ports, opened from the Ethernet tile. A PC without Wi-Fi has no
// other place in quick settings for them.
FocusScope {
    id: page

    required property var quick
    readonly property var network: quick.network
    property string failure: ""

    signal back()

    function focusFirst(): void {
        header.backButton.forceActiveFocus(Qt.TabFocusReason);
    }

    Timer {
        id: failureTimer
        interval: 8000
        onTriggered: page.failure = ""
    }

    Connections {
        target: page.network
        function onWiredFailed(title) {
            page.failure = title;
            failureTimer.restart();
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        PageHeader {
            id: header
            Layout.fillWidth: true
            title: "Ethernet"
            onBack: page.back()
        }

        AddressBanner {
            Layout.fillWidth: true
            network: page.network
            visible: needed && !network.address.problem.wifi
        }

        Banner {
            Layout.fillWidth: true
            visible: page.failure.length > 0
            warning: true
            text: page.failure
        }

        WiredRows {
            Layout.fillWidth: true
            network: page.network
        }

        Item {
            Layout.fillHeight: true
        }

        // Shrinks to fit rather than widening the page past the flyout.
        UI.LinkButton {
            Layout.fillWidth: true
            Layout.maximumWidth: implicitWidth
            Layout.alignment: Qt.AlignRight
            Layout.rightMargin: -4
            text: qsTr("Network settings")
            onClicked: page.quick.openSettings("network")
        }
    }
}
