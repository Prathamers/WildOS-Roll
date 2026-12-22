import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import WildOS.Settings
import WildOS.UI as UI

// Link a device (Pair-Desktop.dc): first how to start it on the phone, and
// the Wild OS PCs nearby that have Link a device open too, then the six
// digit code both screens show, compared by the person before either side
// trusts the other. The phone finds this computer over Bluetooth and
// connects over the local network, or over a USB cable; a PC picked from
// the list is dialled over the local network. A network that turns both
// away is said at once, and what to check on the other PC once a while has
// passed with nothing found.
T.Dialog {
    id: dialog

    readonly property string pairState: PhoneLink.pairingState
    readonly property bool withPhone: PhoneLink.pairingPeerType !== "desktop"

    readonly property bool searching: pairState === "waiting" && PhoneLink.nearby.length === 0
    // Looking on a network where another PC could answer.
    readonly property bool hunting: visible && searching && !networkNotice.blocked && !networkNotice.offline
    // Long enough with nothing found to say what could be wrong.
    property bool quiet: false
    readonly property string networkName: {
        const open = networkNotice.open;
        const net = open.find(n => n.uuid === NetworkSettings.current.uuid) || open[0] || NetworkSettings.current;
        return net.name || "";
    }

    function start() {
        look();
        open();
    }

    function look() {
        quiet = false;
        if (quietTimer.running) {
            quietTimer.restart();
        }
        PhoneLink.startPairing();
    }

    onHuntingChanged: quiet = false

    Timer {
        id: quietTimer
        interval: 15000
        running: dialog.hunting && !dialog.quiet
        onTriggered: dialog.quiet = true
    }

    // Let in now: the two minutes start again, also when they ran out over
    // the password.
    Connections {
        target: Firewall
        function onDone(what) {
            if (dialog.opened && (what === "trust" || what === "link") && (dialog.pairState === "waiting" || dialog.pairState === "failed")) {
                dialog.look();
            }
        }
    }

    parent: T.Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(480, parent ? parent.width - 48 : 480)
    implicitHeight: implicitContentHeight + topPadding + bottomPadding
    modal: true
    focus: true
    padding: 28
    bottomPadding: 24
    closePolicy: T.Popup.CloseOnEscape

    onClosed: {
        if (pairState !== "done") {
            PhoneLink.cancelPairing();
        }
    }

    Connections {
        target: PhoneLink
        function onPairingChanged() {
            if (PhoneLink.pairingState === "done") {
                dialog.close();
            }
        }
    }

    T.Overlay.modal: Rectangle {
        color: UI.Style.scrim
    }

    background: UI.BoxShadow {
        radius: 14
        surfaceColor: UI.Style.glassDialog
        borderWidth: 1
        borderColor: UI.Style.borderDialog
        color: UI.Style.shadowDialog
        verticalOffset: 30
        blur: 1.0
        blurMax: 64
    }

    contentItem: ColumnLayout {
        spacing: 18

        RowLayout {
            Layout.fillWidth: true
            spacing: 14

            Rectangle {
                Layout.preferredWidth: 30
                Layout.preferredHeight: 43
                Layout.leftMargin: 2
                radius: 6
                color: "#0c0e12"
                border.width: 1.8
                border.color: Qt.rgba(1, 1, 1, 0.55)

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: parent.height - 5.5
                    width: 9
                    height: 1.6
                    radius: 0.8
                    color: Qt.rgba(1, 1, 1, 0.55)
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2

                UI.Label {
                    Layout.fillWidth: true
                    text: dialog.pairState === "code" || dialog.pairState === "confirming"
                        ? qsTr("Link with %1?").arg(PhoneLink.pairingPeer)
                        : dialog.pairState === "failed" ? qsTr("Not linked") : qsTr("Link a device")
                    size: 18
                    font.weight: UI.Style.weightSemiBold
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    Accessible.role: Accessible.Heading
                }
                UI.Label {
                    Layout.fillWidth: true
                    text: dialog.pairState === "code" || dialog.pairState === "confirming"
                        ? qsTr("Connected")
                        : dialog.pairState === "failed" ? "" : qsTr("Waiting for your phone or another PC")
                    visible: text.length > 0
                    color: UI.Style.inkMuted
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: codeColumn.implicitHeight + 38
            radius: 12
            color: UI.Style.tone(0.051)
            border.width: 1
            border.color: UI.Style.tone(0.07)

            ColumnLayout {
                id: codeColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.margins: 18
                spacing: 8

                UI.Label {
                    Layout.alignment: Qt.AlignHCenter
                    visible: dialog.pairState === "code" || dialog.pairState === "confirming"
                    text: PhoneLink.pairingCode
                    size: 44
                    font.weight: Font.Light
                    font.letterSpacing: 3.5
                    font.features: { "tnum": 1 }
                    Accessible.name: qsTr("Code %1").arg(PhoneLink.pairingCode.split("").join(" "))
                }

                UI.Spinner {
                    Layout.alignment: Qt.AlignHCenter
                    visible: dialog.pairState === "waiting"
                    running: visible
                }

                UI.Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: dialog.pairState === "code" ? (dialog.withPhone ? qsTr("Check the same code is showing on your phone")
                                                                          : qsTr("Check the same code is showing on the other PC"))
                        : dialog.pairState === "confirming" ? (dialog.withPhone ? qsTr("Now choose Pair on your phone too")
                                                                                : qsTr("Now choose Codes match on the other PC too"))
                        : dialog.pairState === "failed" ? PhoneLink.pairingError
                        : qsTr("On your phone, open Settings > Computer and choose Pair. Keep Bluetooth on and both on the same Wi-Fi, or connect them with a cable.")
                    color: UI.Style.inkMuted
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }
        }

        LinkNetworkNotice {
            id: networkNotice
            visible: wanted && (dialog.pairState === "waiting" || dialog.pairState === "failed")
            saysOffline: true
            saysSecond: dialog.quiet && dialog.searching
            iconCircle: 36
            iconSize: 18
            titleSize: 14
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            visible: dialog.pairState === "waiting" && !(dialog.searching && (networkNotice.blocked || networkNotice.offline))

            UI.Label {
                Layout.fillWidth: true
                text: qsTr("PCs nearby")
                font.weight: UI.Style.weightSemiBold
            }

            UI.Label {
                Layout.fillWidth: true
                visible: dialog.searching && !dialog.quiet
                text: qsTr("On another Wild OS PC on this network, open Settings > Linked devices and choose Link a device. It shows up here. Both PCs need the network marked Home.")
                color: UI.Style.inkMuted
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            UI.Label {
                Layout.fillWidth: true
                visible: dialog.searching && dialog.quiet
                text: qsTr("Nothing found yet. Check these on the other PC:")
                color: UI.Style.inkMuted
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            Repeater {
                model: dialog.searching && dialog.quiet ? [
                    qsTr("Link a device is open there too, in Settings > Linked devices."),
                    dialog.networkName.length > 0 ? qsTr("It's on the same network as this PC, “%1”.").arg(dialog.networkName) : "",
                    qsTr("That network is marked as Home there too, in Settings > Privacy and security > Firewall.")
                ].filter(line => line.length > 0) : []

                delegate: RowLayout {
                    id: checkRow
                    required property string modelData
                    Layout.fillWidth: true
                    spacing: 8

                    Rectangle {
                        Layout.alignment: Qt.AlignTop
                        Layout.topMargin: 7
                        implicitWidth: 4
                        implicitHeight: 4
                        radius: 2
                        color: UI.Style.inkMuted
                    }

                    UI.Label {
                        Layout.fillWidth: true
                        text: checkRow.modelData
                        color: UI.Style.inkMuted
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }
            }

            Repeater {
                model: PhoneLink.nearby

                delegate: UI.SettingRow {
                    id: nearbyRow
                    required property var modelData
                    Layout.fillWidth: true
                    iconName: "desktop"
                    title: nearbyRow.modelData.name
                    description: nearbyRow.modelData.address

                    UI.Button {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Link")
                        onClicked: PhoneLink.pairWith(nearbyRow.modelData.id)
                    }
                }
            }
        }

        UI.Label {
            Layout.fillWidth: true
            text: qsTr("Pairing stays between these two devices. Nothing goes through the internet, and you can unpair from either side.")
            color: UI.Style.inkMuted
            lineHeight: 1.35
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Item {
                Layout.fillWidth: true
            }

            UI.Button {
                visible: dialog.pairState === "failed"
                kind: "primary"
                text: qsTr("Try again")
                onClicked: dialog.look()
            }

            UI.Button {
                visible: dialog.pairState === "code" || dialog.pairState === "confirming"
                enabled: dialog.pairState === "code"
                busy: dialog.pairState === "confirming"
                kind: "primary"
                text: qsTr("Codes match, pair")
                onClicked: PhoneLink.confirmPairing(true)
            }
            UI.Button {
                text: dialog.pairState === "failed" ? qsTr("Close") : qsTr("Cancel")
                onClicked: dialog.close()
            }
        }
    }
}
