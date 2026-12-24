import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import WildOS.UI as UI

// The settings Games needs to work: where to look for games, and the accounts and keys that
// bring achievements and more artwork. Everything else Omakade can do has no page yet.
UI.Dialog {
    id: dialog

    signal message(string text)

    readonly property var sources: [
        { title: "Steam", setting: "steamEnabled", library: SteamLibrary },
        { title: "Heroic", setting: "heroicEnabled", library: HeroicLibrary },
        { title: "Lutris", setting: "lutrisEnabled", library: LutrisLibrary },
        { title: "Epic Games", setting: "epicEnabled", library: EpicLibrary },
        { title: "GOG", setting: "gogEnabled", library: HeroicLibrary },
        { title: "Itch.io", setting: "itchEnabled", library: ItchLibrary },
        { title: "Battle.net", setting: "battleNetEnabled", library: BattleNetLibrary },
        { title: "Bottles", setting: "bottlesEnabled", library: BottlesLibrary },
        { title: "Faugus", setting: "faugusEnabled", library: FaugusLibrary },
        { title: "Minecraft", setting: "minecraftEnabled", library: MinecraftLibrary },
        { title: "GeForce NOW", setting: "geforceNowEnabled", library: GeForceNowLibrary },
        { title: "Xbox Cloud Gaming", setting: "xboxCloudEnabled", library: XboxCloudLibrary },
        { title: "Xodus Nexus", setting: "xodusEnabled", library: XodusLibrary },
        { title: "ScummVM", setting: "scummvmEnabled", library: ScummvmLibrary },
        { title: "RetroArch", setting: "retroArchEnabled", library: RetroArchLibrary },
        { title: "Dolphin", setting: "dolphinEnabled", library: DolphinLibrary },
        { title: "PCSX2", setting: "pcsx2Enabled", library: Pcsx2Library },
        { title: "RPCS3", setting: "rpcs3Enabled", library: Rpcs3Library },
        { title: "PPSSPP", setting: "ppssppEnabled", library: PpssppLibrary },
        { title: "Ryujinx", setting: "ryujinxEnabled", library: RyujinxLibrary },
        { title: "Cemu", setting: "cemuEnabled", library: CemuLibrary },
        { title: "melonDS", setting: "melondsEnabled", library: MelondsLibrary },
        { title: "Xenia", setting: "xeniaEnabled", library: XeniaLibrary },
        { title: "shadPS4", setting: "shadps4Enabled", library: Shadps4Library },
        { title: "Lichii", setting: "lichiiEnabled", library: LichiiLibrary },
        { title: "Kyty", setting: "kytyEnabled", library: KytyLibrary },
        { title: qsTr("Native ports"), setting: "nativePortsEnabled", library: NativePortLibrary }
    ]

    title: qsTr("Settings")
    size: "large"
    keepInHistory: false
    onOpened: closeButton.forceActiveFocus()

    component Heading: UI.Label {
        topPadding: 18
        bottomPadding: 6
        font.weight: UI.Style.weightMedium
    }

    component Field: Column {
        id: field
        property string label
        property string note
        property string value
        property bool secret: false
        property bool saved: false
        signal save(string text)
        signal remove()
        width: parent.width
        spacing: 6
        bottomPadding: 10

        UI.Label {
            text: field.label
        }

        Row {
            spacing: 8

            UI.TextField {
                id: input
                width: field.width - saveButton.width - (removeButton.visible ? removeButton.width + 8 : 0) - 8
                text: field.value
                accessibleName: field.label
                revealable: field.secret
                escapeClears: false
                placeholderText: field.saved ? qsTr("Saved") : ""
                onAccepted: saveButton.clicked()
            }

            UI.Button {
                id: saveButton
                text: qsTr("Save")
                enabled: input.text.length > 0 && input.text !== field.value
                onClicked: {
                    field.save(input.text.trim());
                    if (field.secret) {
                        input.clear();
                    }
                }
            }

            UI.Button {
                id: removeButton
                visible: field.saved
                text: qsTr("Remove")
                onClicked: field.remove()
            }
        }

        UI.Label {
            width: parent.width
            visible: text.length > 0
            wrapMode: Text.Wrap
            color: UI.Style.inkMuted
            text: field.note
        }
    }

    Flickable {
        id: scroll
        Layout.fillWidth: true
        Layout.preferredHeight: Math.max(200, Math.min(520, (dialog.parent?.height ?? 700) - 240))
        contentWidth: width
        contentHeight: list.height
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        T.ScrollBar.vertical: UI.ScrollBar {}

        // A control reached with Tab or a controller comes into view.
        Connections {
            target: scroll.Window.window
            enabled: dialog.opened
            function onActiveFocusItemChanged() {
                const item = scroll.Window.window.activeFocusItem;
                for (let up = item; up; up = up.parent) {
                    if (up === list) {
                        const at = item.mapToItem(list, 0, 0).y;
                        if (at < scroll.contentY + 20 || at + item.height > scroll.contentY + scroll.height - 20) {
                            scroll.contentY = Math.max(0, Math.min(scroll.contentHeight - scroll.height, at - scroll.height / 2));
                        }
                        return;
                    }
                }
            }
        }

        Column {
            id: list
            width: scroll.width - 16

            Heading {
                topPadding: 0
                text: qsTr("Look for games in")
            }

            Repeater {
                model: dialog.sources

                UI.SettingRow {
                    id: sourceRow
                    required property var modelData
                    width: parent.width
                    title: modelData.title
                    status: Library.librarySources.includes(modelData.title) ? qsTr("Found") : ""

                    UI.Toggle {
                        anchors.verticalCenter: parent.verticalCenter
                        accessibleName: sourceRow.modelData.title
                        checked: Preferences[sourceRow.modelData.setting]
                        onToggled: {
                            Preferences[sourceRow.modelData.setting] = checked;
                            if (checked && sourceRow.modelData.library) {
                                sourceRow.modelData.library.refresh();
                            }
                        }
                    }
                }
            }

            Heading {
                text: qsTr("Play time")
            }

            UI.SettingRow {
                width: parent.width
                title: qsTr("Record play time")
                description: qsTr("Counts the time in games whose launcher does not. It is kept on this PC.")

                UI.Toggle {
                    anchors.verticalCenter: parent.verticalCenter
                    accessibleName: qsTr("Record play time")
                    checked: Preferences.trackPlaySessions
                    onToggled: Preferences.trackPlaySessions = checked
                }
            }

            Heading {
                visible: SteamAccount !== null
                text: qsTr("Steam account")
            }

            Field {
                visible: SteamAccount !== null
                label: qsTr("Steam ID")
                value: SteamAccount?.steamId ?? ""
                onSave: text => SteamAccount.setSteamId(text)
            }

            Field {
                visible: SteamAccount !== null
                label: qsTr("Steam Web API key")
                note: Say.engine(SteamAccount?.statusText) + "\n" + qsTr("Brings in your achievements and the games you own but have not installed. Get a key at steamcommunity.com/dev/apikey.")
                secret: true
                saved: SteamAccount?.hasApiKey ?? false
                onSave: text => SteamAccount.storeApiKey(text)
                onRemove: SteamAccount.removeApiKey()
            }

            Heading {
                visible: EpicAchievements !== null
                text: qsTr("Epic Games achievements")
            }

            UI.Label {
                width: parent.width
                visible: EpicAchievements !== null
                wrapMode: Text.Wrap
                bottomPadding: 8
                color: UI.Style.inkMuted
                text: Say.engine(EpicAchievements?.statusText) + "\n" + qsTr("Sign in on Epic's page, select all the text it then shows, copy it, and choose Use the copied page.")
            }

            Row {
                visible: EpicAchievements !== null
                spacing: 8

                UI.Button {
                    visible: !(EpicAchievements?.hasApiKey ?? false)
                    text: qsTr("Open Epic's page")
                    onClicked: Qt.openUrlExternally(EpicAchievements.loginUrl)
                }
                UI.Button {
                    visible: !(EpicAchievements?.hasApiKey ?? false)
                    text: qsTr("Use the copied page")
                    onClicked: EpicAchievements.signInFromClipboard()
                }
                UI.Button {
                    visible: EpicAchievements?.hasApiKey ?? false
                    text: qsTr("Sign out")
                    onClicked: EpicAchievements.signOut()
                }
            }

            Heading {
                visible: RetroAchievements !== null
                text: qsTr("RetroAchievements")
            }

            Field {
                visible: RetroAchievements !== null
                label: qsTr("Name")
                value: RetroAchievements?.username ?? ""
                onSave: text => RetroAchievements.setUsername(text)
            }

            Field {
                visible: RetroAchievements !== null
                label: qsTr("Web API key")
                note: Say.engine(RetroAchievements?.statusText)
                secret: true
                saved: RetroAchievements?.hasApiKey ?? false
                onSave: text => RetroAchievements.storeApiKey(text)
                onRemove: RetroAchievements.removeApiKey()
            }

            Heading {
                visible: Metadata !== null
                text: qsTr("Artwork and descriptions")
            }

            Field {
                visible: Metadata !== null
                label: qsTr("SteamGridDB key")
                note: qsTr("Finds covers for games whose launcher has none. Get a key at steamgriddb.com/profile/preferences/api.")
                secret: true
                saved: Metadata?.hasGridKey ?? false
                onSave: text => Metadata.storeGridKey(text)
                onRemove: Metadata.removeGridKey()
            }

            Column {
                visible: Insights !== null
                width: parent.width
                spacing: 6

                UI.Label {
                    text: qsTr("IGDB, for descriptions and genres of games that are not from Steam")
                    width: parent.width
                    wrapMode: Text.Wrap
                }
                UI.TextField {
                    id: igdbId
                    width: parent.width
                    text: Insights?.clientId ?? ""
                    placeholderText: qsTr("Client ID")
                    escapeClears: false
                }
                UI.TextField {
                    id: igdbSecret
                    width: parent.width
                    revealable: true
                    placeholderText: Insights?.hasClientSecret ? qsTr("Client secret, saved") : qsTr("Client secret")
                    escapeClears: false
                }
                Row {
                    spacing: 8

                    UI.Button {
                        text: qsTr("Save")
                        enabled: igdbId.text.length > 0 && igdbSecret.text.length > 0
                        onClicked: {
                            Insights.saveCredentials(igdbId.text.trim(), igdbSecret.text.trim());
                            igdbSecret.clear();
                        }
                    }
                    UI.Button {
                        visible: Insights?.configured ?? false
                        text: qsTr("Remove")
                        onClicked: Insights.removeCredentials()
                    }
                }
                UI.Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    color: UI.Style.inkMuted
                    text: Say.engine(Insights?.statusText)
                }
            }
        }
    }

    buttons: [
        UI.Button {
            id: closeButton
            text: qsTr("Close")
            onClicked: dialog.close()
        }
    ]
}
