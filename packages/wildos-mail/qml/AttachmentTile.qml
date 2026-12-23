import QtQuick
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI

// One attached file, in a message being read or written: a small picture of
// a photo or the kind of file, its name and a line under it. As in Outlook,
// a click previews it, a double-click opens it and the arrow or a
// right-click has the rest.
Rectangle {
    id: tile

    property string name
    property string type
    property string note
    property color noteColor: UI.Style.inkMuted
    property string thumbnail
    property alias menu: tileMenu.entries
    default property alias trailing: extra.data

    // Gives the file itself, for dragging it out to a folder or another app.
    property var fileFor: null

    signal preview()
    signal openFile()

    readonly property string ending: {
        const at = name.lastIndexOf(".");
        const text = at > 0 ? name.slice(at + 1).toUpperCase() : "";
        return /^[A-Z0-9]{2,4}$/.test(text) ? text : "";
    }

    height: 52
    radius: UI.Style.radiusXs
    color: mouse.containsMouse || activeFocus ? MailStyle.paneHover : "transparent"
    border.width: 1
    border.color: activeFocus ? UI.Style.accent : UI.Style.borderSubtle

    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: name + ", " + note
    Accessible.onPressAction: preview()
    Keys.onPressed: function (event) {
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
            tile.preview();
        } else if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && event.modifiers & Qt.ShiftModifier)) {
            tileMenu.popup(tile, 0, tile.height + 4);
        } else {
            return;
        }
        event.accepted = true;
    }

    // Always a copy: the message keeps its attachment.
    Drag.dragType: Drag.Automatic
    Drag.supportedActions: Qt.CopyAction
    Drag.proposedAction: Qt.CopyAction
    Drag.onDragFinished: Drag.active = false
    function dragData() {
        const file = fileFor ? fileFor().toString() : "";
        return file.length > 0 ? { "text/uri-list": file + "\r\n", "application/x-wildos-mail-attachment": tile.name } : null;
    }

    MouseArea {
        id: mouse
        property point from
        onPressed: function (event) {
            from = Qt.point(event.x, event.y);
            if (event.button === Qt.LeftButton && tile.fileFor) {
                tile.grabToImage(result => tile.Drag.imageSource = result.url);
            }
        }
        onPositionChanged: function (event) {
            if (!(event.buttons & Qt.LeftButton) || tile.Drag.active || !tile.fileFor
                || Math.abs(event.x - from.x) + Math.abs(event.y - from.y) < Application.styleHints.startDragDistance) {
                return;
            }
            const data = tile.dragData();
            if (data) {
                tile.Drag.hotSpot = from;
                tile.Drag.mimeData = data;
                tile.Drag.active = true;
            }
        }
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: Qt.PointingHandCursor
        onClicked: function (event) {
            if (event.button === Qt.RightButton) {
                tileMenu.popup();
            } else {
                tile.preview();
            }
        }
        onDoubleClicked: function (event) {
            if (event.button === Qt.LeftButton) {
                tile.openFile();
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 8
        anchors.rightMargin: 6
        spacing: 10

        Rectangle {
            implicitWidth: 36
            implicitHeight: 36
            radius: UI.Style.radiusXs
            color: UI.Style.accentChip
            clip: true

            Image {
                id: picture
                anchors.fill: parent
                source: tile.thumbnail
                visible: status === Image.Ready
                fillMode: Image.PreserveAspectCrop
                smooth: true
                mipmap: true
            }
            UI.Label {
                anchors.centerIn: parent
                visible: !picture.visible && tile.ending.length > 0 && !tile.type.startsWith("image/")
                text: tile.ending
                size: 10
                font.weight: UI.Style.weightBold
                color: UI.Style.accentText
            }
            MailIcon {
                anchors.centerIn: parent
                visible: !picture.visible && (tile.ending.length === 0 || tile.type.startsWith("image/"))
                name: tile.type.startsWith("image/") ? "picture" : "file"
                size: 18
                color: UI.Style.accentText
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0
            UI.Label {
                Layout.fillWidth: true
                text: tile.name
                size: 13
                elide: Text.ElideMiddle
            }
            UI.Label {
                Layout.fillWidth: true
                text: tile.note
                size: 11.5
                color: tile.noteColor
                elide: Text.ElideRight
            }
        }
        RowLayout {
            id: extra
            spacing: 0
            UI.IconButton {
                iconName: "chevron-down"
                iconSize: 12
                tip: qsTr("More options")
                implicitWidth: 26
                implicitHeight: 26
                onClicked: tileMenu.popup(tile, 0, tile.height + 4)
            }
        }
    }

    UI.Menu {
        id: tileMenu
    }
}
