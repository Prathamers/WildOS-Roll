pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import WildOS.UI as UI

// The cable ports, above the Wi-Fi networks and on the Ethernet tile's page.
// They look and open as the networks do.
ColumnLayout {
    id: rows

    required property var network
    readonly property var wired: network ? network.wired : null

    property int openRow: -1
    // The page opened one of its own rows, or closed.
    function close(): void {
        openRow = -1;
    }

    signal opened()

    spacing: 4

    // By number, so a port changing its state keeps its row.
    Repeater {
        model: rows.wired ? rows.wired.count : 0

        ListRow {
            id: row

            required property int index
            readonly property var port: rows.wired.ports[index] || ({})
            readonly property bool noInternet: port.state === "connected" && rows.network.address.missing
                && rows.network.address.problem.device === port.interface
            readonly property bool canAct: port.canConnect === true || port.canDisconnect === true

            Layout.fillWidth: true
            title: port.title || ""
            active: port.state === "connected"
            expanded: rows.openRow === index
            // The row has one line, too short in most languages for how long
            // the port stays off, so that is told in full once opened.
            subtitle: noInternet ? qsTr("Connected, no internet") : port.state === "off" ? qsTr("Not connected") : port.text || ""
            icon: Component {
                UI.Glyph {
                    path: Icons.ethernetPort
                    color: UI.Style.iconInk
                    strokeWidth: 1.9
                }
            }
            onClicked: {
                rows.openRow = expanded ? -1 : index;
                if (rows.openRow >= 0) {
                    rows.opened();
                }
            }

            UI.Label {
                Layout.fillWidth: true
                visible: row.port.state === "off"
                text: row.port.text || ""
                size: 12
                color: UI.Style.inkMuted
                wrapMode: Text.WordWrap
                elide: Text.ElideNone
            }

            // Which of two it is, where a name like "USB Ethernet" is not enough.
            UI.Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: row.port.model || ""
                size: 12
                color: UI.Style.inkMuted
                wrapMode: Text.WordWrap
                elide: Text.ElideNone
            }

            UI.Button {
                size: "small"
                Layout.fillWidth: true
                visible: row.canAct
                enabled: rows.wired !== null && rows.wired.busy.length === 0
                kind: row.port.canConnect ? "primary" : "secondary"
                text: row.port.canConnect ? qsTr("Connect") : row.port.state === "connecting" ? qsTr("Cancel") : qsTr("Disconnect")
                onClicked: {
                    if (row.port.canConnect) {
                        rows.wired.connectPort(row.port.interface);
                    } else {
                        rows.wired.disconnectPort(row.port.interface);
                    }
                    rows.close();
                }
            }
        }
    }
}
