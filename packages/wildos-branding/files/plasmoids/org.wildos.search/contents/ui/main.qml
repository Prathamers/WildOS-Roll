import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import QtQuick.Window
import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import WildOS.UI as UI
import org.wildos.shell as WildOS

// Search beside Start, as an icon or as a box, off unless chosen in
// Settings > Personalisation > Taskbar. It opens Start with its search box
// ready to type in, which looks only on this PC. As an icon it shares
// Start's 46 px square, hover fill and press dip.
PlasmoidItem {
    id: root

    Plasmoid.backgroundHints: PlasmaCore.Types.NoBackground
    readonly property string look: WildOS.TaskbarStyle.search ?? "off"
    // The rail at the left or right has no room for the box.
    readonly property bool box: look === "box" && !WildOS.TaskbarStyle.vertical
    Plasmoid.status: look === "off" ? PlasmaCore.Types.HiddenStatus : PlasmaCore.Types.ActiveStatus
    Plasmoid.icon: "edit-find"
    preferredRepresentation: fullRepresentation
    toolTipMainText: qsTr("Search")
    toolTipSubText: "Win+S"

    // The taskbar's size: 1 at Standard, everything here in proportion.
    readonly property real s: WildOS.TaskbarStyle.scale

    readonly property int itemWidth: Math.round((box ? 200 : 46) * s)

    Layout.minimumWidth: itemWidth
    Layout.maximumWidth: itemWidth

    function openSettings(): void {
        WildOS.AppLauncher.start(root, "org.wildos.settings", ["wildos-settings", "--page", "taskbar"]);
    }

    fullRepresentation: MouseArea {
        id: button

        Layout.minimumWidth: root.itemWidth
        Layout.preferredWidth: root.itemWidth
        Layout.minimumHeight: Math.round(46 * root.s)
        Layout.preferredHeight: Math.round(46 * root.s)

        // Start on the same taskbar answers (StartButton). It is told of
        // the press as well, as that already closes it when it is open.
        readonly property string screenName: Screen.name
        function search(): void {
            WildOS.ShellRequests.openRequested("search", screenName);
        }

        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        activeFocusOnTab: true
        Accessible.name: qsTr("Search")
        Accessible.role: Accessible.Button
        Accessible.onPressAction: button.search()
        onPressed: mouse => {
            label.hideImmediately();
            if (mouse.button === Qt.LeftButton) {
                WildOS.ShellRequests.openRequested("searchpressed", screenName);
            }
        }
        onClicked: mouse => {
            if (mouse.button === Qt.RightButton) {
                openMenu(mouse.x, mouse.y);
            } else {
                button.search();
            }
        }

        Keys.onReturnPressed: button.search()
        Keys.onEnterPressed: button.search()
        Keys.onSpacePressed: button.search()
        Keys.onMenuPressed: openMenu(width / 2, height / 2)

        // It opens in a window of its own, above the taskbar, as the
        // taskbar is too short to hold it. On a rail at the left or right it
        // opens beside the bar instead, level with where it was clicked.
        function openMenu(px: real, py: real): void {
            menu.entries = [
                { text: qsTr("Search"), icon: "search", shortcut: "Win+S", run: () => button.search() },
                { text: qsTr("Taskbar settings"), icon: "menu-settings", run: () => root.openSettings() }
            ];
            if (WildOS.TaskbarStyle.vertical) {
                const at = WildOS.TaskbarStyle.popupPosition(button, menu.implicitWidth, menu.implicitHeight, px, py);
                menu.x = Math.round(at.x);
                menu.y = Math.round(at.y);
            } else {
                const scene = button.mapToItem(null, 0, 0);
                menu.x = Math.round(px - menu.implicitWidth / 2);
                menu.y = Math.round(-scene.y - 12 - menu.implicitHeight);
            }
            menu.open();
        }

        UI.Menu {
            id: menu
            popupType: T.Popup.Window
            minimumWidth: 220
        }

        // This widget is its own button, with no compact form for the
        // taskbar to hang a hover label on, so it brings its own: the same
        // plain label every other taskbar item shows, in Plasma's tooltip
        // because only that can leave the taskbar's window.
        PlasmaCore.ToolTipArea {
            id: label
            anchors.fill: parent
            mainText: root.toolTipMainText
            textFormat: Text.PlainText
            location: Plasmoid.location
            // Rounded up and never shortened, or the last letters are cut.
            mainItem: Item {
                implicitWidth: Math.ceil(tipLabel.implicitWidth)
                implicitHeight: Math.ceil(tipLabel.implicitHeight)

                UI.Label {
                    id: tipLabel
                    leftPadding: 8
                    rightPadding: 8
                    topPadding: 6
                    bottomPadding: 6
                    size: 12
                    elide: Text.ElideNone
                    text: root.toolTipMainText
                }
            }
        }

        Rectangle {
            anchors.centerIn: parent
            width: root.box ? parent.width - Math.round(6 * root.s) : Math.round(40 * root.s)
            height: Math.round((root.box ? 36 : 40) * root.s)
            radius: root.box ? height / 2 : 8 * root.s
            border.width: root.box ? 1 : 0
            border.color: UI.Style.borderControl
            // Fades in on hover and clears at once, so moving along a list
            // never lights two items. It comes before the colour so it sees
            // the change in hover first.
            Behavior on color {
                enabled: button.containsMouse
                ColorAnimation { duration: UI.Style.hoverDuration }
            }
            color: button.pressed ? UI.Style.surfacePressed : button.containsMouse ? UI.Style.surfaceHover : root.box ? UI.Style.layer(0.05, false, 0.04) : UI.Style.surfaceHoverClear

            // Clicking never focuses the button, so this only shows when
            // the keyboard reached it.
            UI.FocusRing {
                visible: button.activeFocus
            }
        }

        property real glyphScale: 1

        onPressedChanged: {
            if (pressed && !UI.Style.reducedMotion) {
                dip.restart();
            }
        }

        SequentialAnimation {
            id: dip
            NumberAnimation { target: button; property: "glyphScale"; to: 0.86; duration: Math.round(UI.Style.motionFast / 3); easing: UI.Style.easeOut }
            NumberAnimation { target: button; property: "glyphScale"; to: 1; duration: UI.Style.motionFast - Math.round(UI.Style.motionFast / 3); easing: UI.Style.easeOut }
        }

        UI.Icon {
            id: glyph
            anchors.verticalCenter: parent.verticalCenter
            x: root.box ? Math.round(16 * root.s) : Math.round((parent.width - width) / 2)
            name: "search"
            size: Math.round((root.box ? 16 : 22) * root.s)
            color: root.box ? UI.Style.inkMuted : UI.Style.ink
            scale: button.glyphScale
        }

        UI.Label {
            visible: root.box
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: glyph.right
            anchors.leftMargin: Math.round(10 * root.s)
            anchors.right: parent.right
            anchors.rightMargin: Math.round(16 * root.s)
            text: qsTr("Search")
            size: 13 * root.s
            color: UI.Style.inkMuted
            elide: Text.ElideRight
        }
    }
}
