import QtQuick
import QtQuick.Templates as T

// The design's switch (Personalisation.dc, Settings.dc): 42 by 24, an
// outlined pill with an ink knob when off, accent filled with an on-accent
// knob when on. As on Windows, the 13px knob grows a little under the
// pointer, stretches while held and follows the pointer when dragged.
// From wildos-settings Toggle and wildos-welcome Toggle, whose `locked`
// state is kept: a locked switch stays hoverable so
// `lockedReason` can say why it cannot change, which a disabled control
// could not. Text, if set, sits to the left like the "On" / "Off" label in
// Windows Settings rows; it may give an access key ("&Wi-Fi", see Button).
//
// A switch with no text, or whose text is only "On" or "Off", says what it
// turns on through `accessibleName`; on the right of a ListRow it takes the
// row's title by itself.
//
// Bind `checked` to the backend and write it back in onToggled; the binding
// survives the click.
T.Switch {
    id: control

    property string accessibleName
    property bool locked: false
    property string lockedReason
    property bool previewHover: false
    property bool previewFocus: false
    property bool accessKeys: true

    readonly property bool lit: (hovered || previewHover) && enabled && !locked

    implicitWidth: (text.length > 0 ? label.implicitWidth + spacing : 0) + 42
    implicitHeight: 24
    spacing: 12
    padding: 0
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    checkable: !locked
    opacity: enabled && !locked ? 1 : Style.disabledOpacity
    Accessible.name: accessibleName.length > 0 ? accessibleName : label.plainText
    Accessible.description: locked ? lockedReason : ""

    // Qt Quick's buttons take Alt and the key marked in their text, but on
    // a check box, radio button or switch they only report a click, so the
    // control changes here, as it does on Windows. A click from the pointer
    // or Space comes after a press and is left alone.
    property bool pressedFirst: false
    onPressed: pressedFirst = true
    onCanceled: pressedFirst = false
    onClicked: {
        if (!pressedFirst && checkable && accessKeys && text.indexOf("&") >= 0 && AccessKeys.index(text) >= 0) {
            forceActiveFocus(Qt.ShortcutFocusReason);
            toggle();
            toggled();
        }
        pressedFirst = false;
    }

    indicator: Rectangle {
        id: track
        x: control.width - width
        anchors.verticalCenter: parent.verticalCenter
        width: 42
        height: 24
        radius: 12
        // Fades both ways in Fluent's 83ms.
        Behavior on color {
            ColorAnimation { duration: Style.hoverDuration }
        }
        color: control.checked ? (control.down ? Style.accentPressed : control.lit ? Style.accentHover : Style.accent)
            : control.down ? Style.surfaceControlPressed : control.lit ? Style.surfaceHover : Style.surfaceHoverClear
        border.width: control.checked ? 0 : 1.5
        border.color: Style.toggleOffBorder

        Rectangle {
            id: knob
            readonly property real size: control.down || control.lit ? 15 : 13
            readonly property real inset: (track.height - height) / 2
            width: size + (control.down ? 3 : 0)
            height: size
            radius: height / 2
            y: inset
            // visualPosition follows a drag, and settles on 0 or 1 when the
            // switch is let go: the knob travels in WinUI's 167ms on the
            // standard curve, and grows and stretches in 83ms.
            x: inset + control.visualPosition * (track.width - width - 2 * inset)
            color: control.checked ? Style.accentDot : Style.toggleOffKnob
            Behavior on x {
                enabled: !control.pressed
                NumberAnimation { duration: Style.motionFast; easing: Style.easeStandard }
            }
            Behavior on width {
                NumberAnimation { duration: Style.motionFaster; easing: Style.easeStandard }
            }
            Behavior on height {
                NumberAnimation { duration: Style.motionFaster; easing: Style.easeStandard }
            }
        }

        FocusRing {
            visible: control.visualFocus || control.previewFocus
            targetRadius: 12
        }
    }

    contentItem: AccessLabel {
        id: label
        visible: control.text.length > 0
        source: control.text
        keys: control.accessKeys
        rightPadding: 54
        horizontalAlignment: Text.AlignRight
    }

    LazyTooltip {
        text: control.lockedReason
        shown: control.locked && control.hovered && control.lockedReason.length > 0
    }
}
