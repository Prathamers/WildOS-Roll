import QtQuick
import QtQuick.Layouts
import QtQuick.Dialogs
import QtCore
import WildOS.Settings
import WildOS.UI as UI

// Settings > Linked devices (the page id stays "phone", which the taskbar,
// edge widgets and older links open). Every linked phone and PC in a list,
// Link a device to add one, and below the list the one picked: a phone
// with Ring, Send files and its switches (Main.dc on the phone link
// canvas), a PC with Shared clipboard, Send files, Notifications and its
// mirrored folders. With nothing linked, one card that says what linking
// does and starts it.
PageScroll {
    id: page

    property string selectedId: ""
    readonly property var devices: PhoneLink.devices
    readonly property var selected: {
        const list = page.devices;
        for (const d of list) {
            if (d.id === page.selectedId) {
                return d;
            }
        }
        return list.length > 0 ? list[0] : ({});
    }
    readonly property bool hasSelected: selected.id !== undefined
    readonly property bool isPhone: hasSelected && selected.type === "phone"
    readonly property bool isComputer: hasSelected && selected.type === "desktop"
    // The phone parts below read these, as they did when the page had one phone.
    readonly property var phone: isPhone ? selected : ({})
    readonly property bool paired: isPhone
    readonly property bool reachable: hasSelected && selected.reachable === true

    function iconFor(device) {
        if (device.type === "phone") {
            return "phone";
        }
        return device.formFactor === "laptop" ? "laptop" : "desktop";
    }

    function seenText(ms) {
        const seen = new Date(ms);
        const today = new Date();
        today.setHours(0, 0, 0, 0);
        if (seen >= today) {
            return qsTr("today");
        }
        if (seen >= new Date(today.getTime() - 86400000)) {
            return qsTr("yesterday");
        }
        return seen.toLocaleDateString(Qt.locale(), "d MMMM");
    }

    function statusText(device) {
        if (device.reachable === true) {
            if (device.type === "phone") {
                return (device.battery ?? -1) >= 0 ? qsTr("Connected nearby, battery %1%").arg(device.battery) : qsTr("Connected nearby");
            }
            return qsTr("Connected on this network");
        }
        return (device.lastSeen || 0) > 0 ? qsTr("Not connected, last seen %1").arg(page.seenText(device.lastSeen)) : qsTr("Not connected");
    }

    function has(feature) {
        return page.reachable && (page.selected.features || []).indexOf(feature) >= 0;
    }

    Component.onCompleted: PhoneLink.refresh()

    Connections {
        target: PhoneLink
        function onFailed(message) {
            errorNotice.show(qsTr("That did not work"), message, true);
        }
    }

    Notice {
        id: errorNotice
        Layout.fillWidth: true
    }

    // One that is connected anyway (this PC reached it, or a phone on its
    // cable) shows the network is no trouble for it.
    LinkNetworkNotice {
        visible: blocked && page.devices.some(d => d.reachable !== true)
    }

    UI.Card {
        Layout.fillWidth: true
        visible: PhoneLink.loaded && page.devices.length === 0

        ColumnLayout {
            width: parent.width
            spacing: 14

            RowLayout {
                Layout.fillWidth: true
                Layout.margins: 20
                spacing: 18

                PhoneOutline {}

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4

                    UI.Label {
                        text: qsTr("Link your phone or another PC")
                        size: 18
                        font.weight: UI.Style.weightSemiBold
                    }
                    UI.Label {
                        Layout.fillWidth: true
                        text: qsTr("See your phone's notifications, texts and calls here, share the clipboard and files, and use it as a hotspot. Link another Wild OS PC to copy on one and paste on the other, and send files between them. It works straight between the two, with no account.")
                        color: UI.Style.inkMuted
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                    UI.Label {
                        Layout.fillWidth: true
                        text: qsTr("Linked devices is experimental. Phones need Wild OS Mobile, and PCs need to be on a network marked Home.")
                        color: UI.Style.inkMuted
                        size: 12
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }

                UI.Button {
                    kind: "primary"
                    text: qsTr("Link a device")
                    onClicked: pairDialog.start()
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10
        visible: page.devices.length > 0

        RowLayout {
            Layout.fillWidth: true

            SectionTitle {
                Layout.fillWidth: true
                text: qsTr("Your devices")
            }

            UI.Button {
                kind: "primary"
                text: qsTr("Link a device")
                onClicked: pairDialog.start()
            }
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                Repeater {
                    model: page.devices

                    delegate: UI.SettingRow {
                        id: deviceRow
                        required property var modelData
                        readonly property bool current: modelData.id === page.selected.id

                        width: parent.width
                        interactive: true
                        iconName: page.iconFor(modelData)
                        minHeight: 60
                        title: modelData.name || ""
                        description: page.statusText(modelData)
                        Accessible.description: current ? qsTr("Shown below") : ""
                        onClicked: page.selectedId = modelData.id

                        UI.Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: deviceRow.current
                            name: "check"
                            color: UI.Style.accent
                        }
                    }
                }
            }
        }
    }

    UI.Card {
        Layout.fillWidth: true
        visible: page.hasSelected

        RowLayout {
            width: parent.width
            spacing: 18

            Item {
                Layout.leftMargin: 20
                Layout.topMargin: 18
                Layout.bottomMargin: 18
                implicitWidth: 44
                implicitHeight: 60
                visible: page.isPhone
                PhoneOutline {}
            }

            UI.Icon {
                Layout.leftMargin: 20
                Layout.topMargin: 18
                Layout.bottomMargin: 18
                visible: page.isComputer
                name: page.iconFor(page.selected)
                size: 40
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4

                UI.Label {
                    Layout.fillWidth: true
                    text: page.selected.name || ""
                    size: 18
                    font.weight: UI.Style.weightSemiBold
                }

                RowLayout {
                    spacing: 14

                    RowLayout {
                        spacing: 6
                        Rectangle {
                            width: 8
                            height: 8
                            radius: 2
                            color: page.reachable ? UI.Style.accent : UI.Style.inkSubtle
                        }
                        UI.Label {
                            text: page.reachable ? (page.isPhone ? qsTr("Connected nearby") : qsTr("Connected on this network")) : qsTr("Not connected")
                            color: UI.Style.inkMuted
                        }
                    }

                    RowLayout {
                        visible: page.isPhone && page.reachable && (page.phone.battery || -1) >= 0
                        spacing: 6
                        BatteryGlyph {
                            level: page.phone.battery || 0
                            charging: page.phone.charging === true
                        }
                        UI.Label {
                            text: qsTr("%1%").arg(page.phone.battery || 0)
                            color: UI.Style.inkMuted
                        }
                    }

                    UI.Label {
                        text: page.isPhone ? qsTr("Wild OS Mobile") : qsTr("Wild OS")
                        color: UI.Style.inkMuted
                    }
                }
            }

            UI.Button {
                visible: page.isPhone
                text: qsTr("Ring phone")
                enabled: page.has("findmyphone")
                onClicked: PhoneLink.ring(page.phone.id)
            }

            UI.Button {
                text: qsTr("Send files")
                enabled: page.has("share")
                onClicked: sendDialog.open()
            }

            UI.Button {
                Layout.rightMargin: 20
                kind: "text"
                text: page.isPhone ? qsTr("Unpair") : qsTr("Unlink")
                onClicked: unpairDialog.open()
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10
        visible: page.isComputer

        SectionTitle {
            text: qsTr("Between this PC and %1").arg(page.selected.name || "")
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                Repeater {
                    model: [
                        { feature: "clipboard", icon: "copy", title: qsTr("Shared clipboard"),
                          description: qsTr("Copy on one, paste on the other. Passwords and codes stay on the PC they were copied on") },
                        { feature: "share", icon: "send", title: qsTr("Send files"),
                          description: qsTr("No prompt between your own devices") },
                        { feature: "notifications", icon: "bell", title: qsTr("Notifications"),
                          description: qsTr("Show this PC's notifications on %1").arg(page.selected.name || "") }
                    ]

                    delegate: UI.SettingRow {
                        id: pcRow
                        required property var modelData
                        readonly property bool on: (page.selected.enabled || {})[modelData.feature] === true

                        width: parent.width
                        iconName: modelData.icon
                        minHeight: 60
                        title: modelData.title
                        description: modelData.description
                        status: on ? qsTr("On") : qsTr("Off")

                        UI.Toggle {
                            anchors.verticalCenter: parent.verticalCenter
                            checked: pcRow.on
                            Accessible.name: pcRow.modelData.title
                            onToggled: {
                                errorNotice.hide();
                                PhoneLink.setFeature(page.selected.id, pcRow.modelData.feature, checked);
                            }
                        }
                    }
                }

                // Mirrored folders has its own page once it is there.
                UI.SettingRow {
                    width: parent.width
                    visible: Pages.exists("mirroredfolders")
                    iconName: "folder"
                    minHeight: 60
                    chevron: true
                    title: qsTr("Mirrored folders")
                    // The folders shared with this PC, by name.
                    description: {
                        const names = MirroredFolders.folders.length >= 0 && page.selected
                            ? MirroredFolders.foldersWith(page.selected.id) : [];
                        return names.length > 0 ? names.join(", ") : qsTr("Folders kept the same on both PCs");
                    }
                    Component.onCompleted: if (Pages.exists("mirroredfolders")) MirroredFolders.refresh()
                    onClicked: {
                        Navigator.request = "device:" + page.selected.id;
                        Navigator.open("mirroredfolders");
                    }
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10
        visible: page.isPhone

        SectionTitle {
            text: qsTr("Everyday")
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                Repeater {
                    model: [
                        { features: ["notifications"], icon: "bell", title: qsTr("Notifications"),
                          description: qsTr("Phone notifications show here, and you can reply from them") },
                        { features: ["telephony", "sms"], icon: "chat", title: qsTr("Calls and texts"),
                          description: qsTr("Answer calls with this computer's speakers and mic, and send texts") },
                        { features: ["clipboard"], icon: "copy", title: qsTr("Shared clipboard"),
                          description: qsTr("Copy on one, paste on the other. Passwords and codes stay put unless you tap") },
                        { features: ["share"], icon: "folder", title: qsTr("Files and photos"),
                          description: qsTr("New photos and downloads from your phone appear in Files") },
                        { features: ["hotspot"], icon: "hotspot", title: qsTr("Instant hotspot"),
                          description: qsTr("Your phone shows in the network list. No password needed") }
                    ]

                    delegate: UI.SettingRow {
                        id: row
                        required property var modelData
                        readonly property bool on: {
                            // Re-read whenever the phone changes.
                            const enabled = page.phone.enabled || {};
                            return modelData.features.every(f => enabled[f] === true);
                        }

                        width: parent.width
                        iconName: modelData.icon
                        minHeight: 60
                        title: modelData.title
                        description: modelData.description
                        status: on ? qsTr("On") : qsTr("Off")

                        UI.Toggle {
                            anchors.verticalCenter: parent.verticalCenter
                            checked: row.on
                            Accessible.name: row.modelData.title
                            onToggled: {
                                errorNotice.hide();
                                for (const f of row.modelData.features) {
                                    PhoneLink.setFeature(page.phone.id, f, checked);
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10
        visible: page.isPhone

        SectionTitle {
            text: qsTr("Security")
        }

        UI.Card {
            Layout.fillWidth: true

            UI.SettingRow {
                id: approveRow
                property bool on: page.paired && PhoneLink.approver(page.phone.id)

                width: parent.width
                iconName: "fingerprint"
                minHeight: 60
                title: qsTr("Approve with your phone")
                description: qsTr("Admin prompts and sudo can ask for your fingerprint on the phone. Your password always works too.")
                status: on ? qsTr("On") : qsTr("Off")

                Connections {
                    target: PhoneLink
                    function onApproverChanged() {
                        approveRow.on = page.paired && PhoneLink.approver(page.phone.id);
                        approveToggle.checked = approveRow.on;
                    }
                    function onChanged() {
                        approveRow.on = page.paired && PhoneLink.approver(page.phone.id);
                    }
                }

                UI.Toggle {
                    id: approveToggle
                    anchors.verticalCenter: parent.verticalCenter
                    checked: approveRow.on
                    Accessible.name: approveRow.title
                    onToggled: {
                        errorNotice.hide();
                        PhoneLink.setApprover(page.phone.id, checked);
                    }
                }
            }
        }
    }

    component PhoneOutline: Rectangle {
        implicitWidth: 44
        implicitHeight: 60
        width: 40
        height: 57
        x: 2
        y: 1.5
        radius: 8
        color: "#0c0e12"
        border.width: 1.5
        border.color: Qt.rgba(1, 1, 1, 0.55)

        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            y: parent.height - 6.5
            width: 12
            height: 2
            radius: 1
            color: Qt.rgba(1, 1, 1, 0.55)
        }
    }

    component BatteryGlyph: Item {
        property int level: 0
        property bool charging: false
        implicitWidth: 22
        implicitHeight: 11

        Rectangle {
            width: 19.5
            height: 10
            y: 0.5
            radius: 3
            color: "transparent"
            border.width: 1.2
            border.color: Qt.rgba(1, 1, 1, 0.55)

            Rectangle {
                x: 1.6
                y: 1.6
                height: parent.height - 3.2
                width: Math.max(1, (parent.width - 3.2) * Math.min(100, parent.parent.level) / 100)
                radius: 1.6
                color: parent.parent.charging ? UI.Style.accent : UI.Style.ink
            }
        }

        Rectangle {
            x: 20.4
            y: 3.5
            width: 1.4
            height: 4
            radius: 0.7
            color: Qt.rgba(1, 1, 1, 0.55)
        }
    }

    PairDialog {
        id: pairDialog
    }

    FileDialog {
        id: sendDialog
        title: qsTr("Send to %1").arg(page.selected.name || "")
        fileMode: FileDialog.OpenFiles
        currentFolder: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
        onAccepted: {
            errorNotice.hide();
            PhoneLink.sendFiles(page.selected.id, selectedFiles);
        }
    }

    UI.Dialog {
        id: unpairDialog
        title: page.isPhone ? qsTr("Unpair %1?").arg(page.selected.name || "") : qsTr("Unlink %1?").arg(page.selected.name || "")
        text: page.isPhone ? qsTr("This computer and the phone forget each other, on both sides. You can pair them again at any time.")
                           : qsTr("The two PCs forget each other, on both sides. You can link them again at any time.")

        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: unpairDialog.close()
            },
            UI.Button {
                kind: "primary"
                text: page.isPhone ? qsTr("Unpair") : qsTr("Unlink")
                onClicked: {
                    PhoneLink.unpair(page.selected.id);
                    unpairDialog.close();
                }
            }
        ]
    }
}
