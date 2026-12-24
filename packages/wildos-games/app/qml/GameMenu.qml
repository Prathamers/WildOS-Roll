import QtQuick
import WildOS.UI as UI

// What can be done with one game, on a right click or from the dots by its buttons. It keeps
// the game it was opened for, whatever the pointer passes over while it is open.
UI.Menu {
    id: menu

    property var game: ({})
    property bool running: false
    property bool detailed: false
    readonly property bool installed: game?.installed !== false
    readonly property string source: game?.source ?? ""
    // Steam takes its own games off the PC. The top bit marks games added to it by hand.
    readonly property bool removable: installed && source === "Steam" && Number(game?.appId) < 0x80000000
    signal playChosen()
    signal detailsChosen()
    signal favouriteChosen()
    signal hideChosen()
    signal sourceChosen()
    signal uninstallChosen()

    component Row: UI.MenuItem {
        height: visible ? implicitHeight : 0
    }

    Row {
        bold: true
        iconName: menu.running ? "stop" : menu.installed ? "play" : "download"
        text: menu.running ? qsTr("Stop") : menu.installed ? qsTr("Play") : qsTr("Install")
        shortcutText: qsTr("Enter")
        onTriggered: menu.playChosen()
    }
    Row {
        visible: !menu.detailed
        iconName: "info"
        text: qsTr("Details")
        shortcutText: qsTr("Space")
        onTriggered: menu.detailsChosen()
    }
    UI.MenuSeparator {}
    Row {
        iconName: "star"
        text: menu.game?.favourite ? qsTr("Remove from favourites") : qsTr("Add to favourites")
        shortcutText: "F"
        onTriggered: menu.favouriteChosen()
    }
    Row {
        iconName: menu.game?.hidden ? "eye" : "eye-off"
        text: menu.game?.hidden ? qsTr("Show in library") : qsTr("Hide from library")
        onTriggered: menu.hideChosen()
    }
    Row {
        iconName: "external"
        text: qsTr("Open in %1").arg(menu.source)
        onTriggered: menu.sourceChosen()
    }
    UI.MenuSeparator {
        visible: menu.removable
        height: visible ? implicitHeight : 0
    }
    Row {
        visible: menu.removable
        enabled: !menu.running
        danger: true
        iconName: "trash"
        text: qsTr("Uninstall")
        onTriggered: menu.uninstallChosen()
    }
}
