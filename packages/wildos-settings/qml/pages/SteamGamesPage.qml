import QtQuick
import QtQuick.Layouts
import WildOS.Settings
import WildOS.UI as UI

// Steam and games: the 32-bit switch (the same section as in Privacy and
// security), the performance overlay's own card, gamescope's, and GameMode, which comes
// with it, can be switched off on its own, and needs one launch option per
// game in Steam.
// Then Windows games: Wild OS Proton and the Windows drives games are
// played from, and whether Windows mode shuts down for a game.
PageScroll {
    id: page

    // Steam may have been installed since Settings last looked.
    Component.onCompleted: Compat32.refresh()

    SteamGamingSection {
        title: qsTr("Steam and 32-bit games")
    }

    GameOverlaySection {}

    GamescopeSection {}

    WindowsGamesSection {}

    // The gaming scheduler (wildos-proton's wildos-game-scheduler.service).
    // Game mode reads wildosrc [Gaming] GameScheduler every few seconds, so
    // the switch counts in a game that is already open.
    ColumnLayout {
        id: schedulerSection

        property int revision: 0
        readonly property bool on: revision >= 0 && System.config("wildosrc", "Gaming", "GameScheduler", false)

        Layout.fillWidth: true
        spacing: 10

        SectionTitle {
            text: qsTr("Performance")
        }

        UI.Card {
            Layout.fillWidth: true

            UI.SettingRow {
                width: parent.width
                iconName: "games"
                minHeight: 64
                title: qsTr("Smoother games when the PC is busy")
                description: qsTr("Puts a Steam game ahead of background work, such as updates and downloads, for as long as it is open. This is new, so turn it off if a game runs worse.")
                status: schedulerSection.on ? qsTr("On") : qsTr("Off")

                UI.Toggle {
                    anchors.verticalCenter: parent.verticalCenter
                    checked: schedulerSection.on
                    Accessible.name: qsTr("Smoother games when the PC is busy")
                    onToggled: {
                        System.setConfig("wildosrc", "Gaming", "GameScheduler", checked);
                        schedulerSection.revision++;
                    }
                }
            }
        }
    }

    // Wild OS's game mode reads wildosrc [Gaming] ShutDownWindowsMode as each
    // game starts, so a change counts from the next game. It never shuts
    // Windows down with a Windows app open, so a game start never asks
    // about work in one.
    ColumnLayout {
        id: windowsSection

        property int revision: 0
        readonly property bool shutDown: revision >= 0 && System.config("wildosrc", "Gaming", "ShutDownWindowsMode", true)

        Layout.fillWidth: true
        spacing: 10
        visible: WindowsMode.installed

        SectionTitle {
            text: qsTr("Windows mode")
        }

        UI.Card {
            Layout.fillWidth: true

            UI.SettingRow {
                width: parent.width
                iconName: "games"
                minHeight: 64
                title: qsTr("Shut down Windows mode when a game starts")
                description: qsTr("Only when no Windows apps are open, so the game gets the memory Windows was using. With a Windows app open, Windows mode keeps running.")
                status: windowsSection.shutDown ? qsTr("On") : qsTr("Off")

                UI.Toggle {
                    anchors.verticalCenter: parent.verticalCenter
                    checked: windowsSection.shutDown
                    Accessible.name: qsTr("Shut down Windows mode when a game starts")
                    onToggled: {
                        System.setConfig("wildosrc", "Gaming", "ShutDownWindowsMode", checked);
                        windowsSection.revision++;
                    }
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10
        visible: Compat32.available

        SectionTitle {
            text: qsTr("GameMode")
        }

        UI.Card {
            Layout.fillWidth: true

            UI.SettingRow {
                id: gameModeRow
                readonly property bool usable: Compat32.enabled && !Compat32.locked && Compat32.gameModeInstalled

                width: parent.width
                iconName: "games"
                minHeight: 64
                title: qsTr("Full processor speed while a game runs")
                description: !(Compat32.enabled && !Compat32.locked)
                    ? qsTr("Comes with Steam and 32-bit apps. Turn that on above to use it.")
                    : Compat32.gameMode
                    ? qsTr("On. In Steam, right-click a game, choose Properties and add gamemoderun %command% to its launch options. A few games turn it on by themselves.")
                    : qsTr("Off. Games run at the processor's usual speed.")
                status: usable && Compat32.gameMode ? qsTr("On") : qsTr("Off")

                Connections {
                    target: Compat32
                    // Back to what is set if the change did not take.
                    function onChanged() {
                        gameModeToggle.checked = gameModeRow.usable && Compat32.gameMode;
                    }
                }

                UI.Toggle {
                    id: gameModeToggle
                    anchors.verticalCenter: parent.verticalCenter
                    checked: gameModeRow.usable && Compat32.gameMode
                    enabled: gameModeRow.usable
                    Accessible.name: qsTr("GameMode")
                    onToggled: Compat32.setGameMode(checked)
                }
            }
        }
    }
}
