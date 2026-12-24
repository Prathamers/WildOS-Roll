import QtQuick
import QtQuick.Layouts
import WildOS.Settings
import WildOS.UI as UI

// Windows games on the Steam and games page: Wild OS Proton, which sets each
// game up the way it runs on Windows (mod loaders, the C++ runtime, HDR),
// and the Windows drives whose games Steam plays without copying them.
ColumnLayout {
    id: section

    readonly property bool ready: WindowsGames.installed.length > 0
    readonly property bool downloading: WindowsGames.progress >= 0

    Layout.fillWidth: true
    spacing: 10
    visible: WindowsGames.available

    Component.onCompleted: WindowsGames.refresh()

    SectionTitle {
        text: qsTr("Windows games")
    }

    UI.Card {
        Layout.fillWidth: true

        Column {
            width: parent.width

            UI.SettingRow {
                iconName: "games"
                minHeight: 64
                title: qsTr("Wild OS Proton")
                description: !WindowsGames.steamInstalled
                    ? qsTr("Install Steam from the Store and open it once first.")
                    : section.downloading
                    ? (WindowsGames.unpacking ? qsTr("Setting it up…") : qsTr("Downloading… %1%").arg(WindowsGames.progress))
                    : section.ready
                    ? qsTr("Installed. Mods load, games start with a current Microsoft C++ runtime, and HDR works on an HDR screen, with nothing to type in Steam.")
                    : qsTr("Runs Windows games the way they run on Windows: mods load, HDR works on an HDR screen, and known problems are fixed for you. A %1 MB download.").arg(WindowsGames.sizeMB)
                status: section.ready ? qsTr("Installed") : ""

                // Not the button's own tip, which goes once clicked and after
                // six seconds: this one is read, and a click keeps it up.
                UI.IconButton {
                    id: why

                    property bool held: false

                    anchors.verticalCenter: parent.verticalCenter
                    compact: true
                    iconName: "info"
                    Accessible.name: qsTr("Why Wild OS has its own Proton")
                    Accessible.description: whyTip.text
                    onClicked: held = !held
                    onHoveredChanged: if (!hovered) held = false
                    onActiveFocusChanged: if (!activeFocus) held = false

                    UI.Tooltip {
                        id: whyTip
                        timeout: -1
                        text: qsTr("Proton is what lets Steam run Windows games. Wild OS Proton is GE-Proton, a community version with extra game fixes, set up by us so mods and HDR just work. You can still choose Valve's Proton for any game.")
                        visible: why.hovered || why.held || why.visualFocus
                    }
                }

                UI.Button {
                    visible: !section.ready && !section.downloading
                    anchors.verticalCenter: parent.verticalCenter
                    kind: "primary"
                    text: qsTr("Install")
                    enabled: WindowsGames.steamInstalled
                    onClicked: {
                        gamesError.text = "";
                        WindowsGames.install();
                    }
                }

                UI.ProgressBar {
                    visible: section.downloading
                    anchors.verticalCenter: parent.verticalCenter
                    width: 160
                    from: 0
                    to: 100
                    value: WindowsGames.unpacking ? 100 : WindowsGames.progress
                }
            }

            UI.SettingRow {
                visible: section.ready
                title: qsTr("Use it for every Windows game")
                description: WindowsGames.useByDefault && !WindowsGames.defaultApplied && WindowsGames.steamRunning
                    ? qsTr("Steam picks this up once you close it.")
                    : qsTr("Steam runs every Windows game with Wild OS Proton unless you choose another in a game's Properties.")
                status: useToggle.checked ? qsTr("On") : qsTr("Off")

                UI.Toggle {
                    id: useToggle
                    anchors.verticalCenter: parent.verticalCenter
                    checked: WindowsGames.useByDefault
                    Accessible.name: qsTr("Use Wild OS Proton for every Windows game")
                    onToggled: WindowsGames.setUseByDefault(checked)
                }
            }

            UI.SettingRow {
                visible: section.ready
                title: qsTr("HDR in games")
                description: qsTr("While HDR is on in Display, games that support it can use it. Turn HDR on in the game's own settings too.")
                status: hdrToggle.checked ? qsTr("On") : qsTr("Off")

                UI.Toggle {
                    id: hdrToggle
                    anchors.verticalCenter: parent.verticalCenter
                    checked: WindowsGames.hdr
                    Accessible.name: qsTr("HDR in games")
                    onToggled: WindowsGames.setHdr(checked)
                }
            }
        }
    }

    SectionTitle {
        visible: WindowsGames.drives.length > 0
        text: qsTr("Games installed in Windows")
    }

    UI.Label {
        visible: WindowsGames.drives.length > 0
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        size: 13
        color: UI.Style.inkMuted
        text: qsTr("Steam plays the games on these drives without copying them, with their Windows settings and saves. Games you install or remove in Windows show up here the next time you sign in.")
    }

    UI.Card {
        visible: WindowsGames.drives.length > 0
        Layout.fillWidth: true

        Column {
            width: parent.width

            Repeater {
                model: WindowsGames.drives

                UI.SettingRow {
                    id: driveRow
                    required property var modelData
                    readonly property bool busy: WindowsGames.driveBusy === modelData.uuid

                    width: parent.width
                    iconName: "drive"
                    title: modelData.name
                    description: !modelData.startup
                        ? qsTr("Not used for games.")
                        : modelData.games.length === 0
                        ? qsTr("No Steam games installed on it.")
                        : modelData.games.join(", ")
                    status: modelData.startup && modelData.games.length > 0
                        ? qsTr("%n game(s) in Steam", "", modelData.games.length) : ""

                    UI.Button {
                        anchors.verticalCenter: parent.verticalCenter
                        text: driveRow.modelData.startup ? qsTr("Stop using") : qsTr("Use for games")
                        busy: driveRow.busy
                        enabled: WindowsGames.driveBusy.length === 0
                        onClicked: {
                            gamesError.text = "";
                            if (driveRow.modelData.startup) {
                                WindowsGames.stopDrive(driveRow.modelData.uuid);
                            } else {
                                WindowsGames.useDrive(driveRow.modelData.uuid);
                            }
                        }
                    }
                }
            }
        }
    }

    Connections {
        target: WindowsGames
        function onChanged() {
            useToggle.checked = WindowsGames.useByDefault;
            hdrToggle.checked = WindowsGames.hdr;
        }
        function onFailed(message) { gamesError.text = message }
    }

    UI.Label {
        id: gamesError
        visible: text.length > 0
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        size: 13
        color: UI.Style.warning
    }
}
