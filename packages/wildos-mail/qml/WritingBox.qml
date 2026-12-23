import QtQuick
import QtQuick.Templates as T
import WildOS.UI as UI

// Text of several lines that draws its own frame. From the templates, not
// QtQuick.Controls: in Mail that is KDE's text box, which opens a menu of
// its own on the press, under the one UI.TextMenu opens on the release.
T.TextArea {
    id: box

    implicitWidth: Math.max(contentWidth + leftPadding + rightPadding, placeholder.implicitWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(contentHeight, placeholder.visible ? placeholder.implicitHeight : 0) + topPadding + bottomPadding
    padding: 6
    color: UI.Style.ink
    selectionColor: UI.Style.textSelection
    selectedTextColor: UI.Style.ink
    placeholderTextColor: UI.Style.inkPlaceholder
    opacity: enabled ? 1 : UI.Style.disabledOpacity

    Text {
        id: placeholder
        x: box.leftPadding
        y: box.topPadding
        width: box.width - box.leftPadding - box.rightPadding
        visible: box.length === 0 && box.preeditText.length === 0
        text: box.placeholderText
        textFormat: Text.PlainText
        font: box.font
        color: box.placeholderTextColor
        wrapMode: Text.Wrap
    }
}
