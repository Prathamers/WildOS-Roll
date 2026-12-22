import QtQuick
import WildOS.Settings
import WildOS.UI as UI

// Says when the network this PC is on keeps linked devices, and one being
// linked, from reaching it, with the button that lets them in. For Link a
// device and the Linked devices page, which would otherwise wait for
// something the firewall turns away. A phone over Wi-Fi is turned away the
// same as a PC (it dials this one); over its cable it never is.
StatusCard {
    id: notice

    // Also say so with no network at all, and for a second network that is
    // closed while another one is open.
    property bool saysOffline: false
    property bool saysSecond: false

    readonly property var open: Firewall.linkNetworks.filter(n => n.open)
    readonly property var closed: Firewall.linkNetworks.filter(n => !n.open)
    // The network in use first, when there is more than one.
    readonly property var net: closed.find(n => n.uuid === NetworkSettings.current.uuid) || closed[0] || null
    readonly property bool blocked: net !== null && open.length === 0
    readonly property bool offline: Firewall.linkNetworks.length === 0 && (NetworkSettings.current.uuid || "").length === 0
    readonly property bool wanted: blocked || saysOffline && offline || saysSecond && net !== null

    readonly property bool work: net !== null && net.kind === "work"
    readonly property bool isPublic: net !== null && net.kind === "public"
    property string error

    onNetChanged: error = ""

    visible: wanted
    flat: true
    tone: "warning"
    iconName: net === null || net.wifi ? "wifi" : "ethernet"
    title: net === null ? qsTr("This PC isn't on a network")
        : work ? qsTr("Linked devices are off on work networks")
        : isPublic ? qsTr("“%1” is marked as Public").arg(net.name)
        : qsTr("“%1” isn't marked as Home").arg(net.name)
    description: (error.length > 0 ? error + "\n" : "")
        + (net === null ? qsTr("To link another PC, or a phone over Wi-Fi, connect both to the same network. A phone on a cable works without one.")
        : work ? qsTr("“%1” is marked as Work, so other PCs, and phones on Wi-Fi, can't reach this PC. A phone on a cable still can.").arg(net.name)
        : isPublic ? qsTr("Other PCs, and phones on Wi-Fi, can't reach this PC on a public network. Only change that for a network you trust, never in a café or hotel. A phone on a cable still works.")
        : qsTr("Other PCs, and phones on Wi-Fi, can't reach this PC until you mark the network as Home. Only do that on a network you trust. A phone on a cable still works."))

    Connections {
        target: Firewall
        enabled: notice.visible
        function onFailed(message) {
            notice.error = message;
        }
        function onDone(what) {
            notice.error = "";
        }
    }

    UI.Button {
        visible: notice.net !== null
        // The safe answer on a public network is to leave it as it is.
        kind: notice.isPublic ? "secondary" : "primary"
        text: notice.work ? qsTr("Turn on for work networks") : qsTr("Mark as Home")
        enabled: Firewall.available && !Firewall.busy
        busy: Firewall.busyWhat === (notice.work ? "link" : "trust")
        onClicked: {
            notice.error = "";
            if (notice.work) {
                Firewall.setService("link", true, true);
            } else {
                Firewall.setKind(notice.net.uuid, "home");
            }
        }
    }
}
