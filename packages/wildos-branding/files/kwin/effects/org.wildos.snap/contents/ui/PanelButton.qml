import QtQuick
import WildOS.UI as UI

// The cog and the back arrow at the top of the panel. Lit by the pointer, or
// by `active` while a drag holds the pointer over it or the keyboard is on it.
Rectangle {
    id: button

    property string iconName
    property string name
    property bool active: false
    property bool ring: false
    property bool interactive: true
    readonly property alias hovered: hover.hovered

    signal tapped()

    width: 28
    height: 28
    radius: UI.Style.radiusSm
    color: tap.pressed ? UI.Style.surfaceControlPressed : hovered || active ? UI.Style.surfaceHover : UI.Style.surfaceHoverClear

    Behavior on color {
        ColorAnimation { duration: UI.Style.hoverDuration }
    }

    Accessible.role: Accessible.Button
    Accessible.name: name
    Accessible.focusable: true
    Accessible.focused: ring
    Accessible.onPressAction: tapped()

    HoverHandler {
        id: hover
        enabled: button.interactive
    }

    TapHandler {
        id: tap
        enabled: button.interactive
        onTapped: button.tapped()
    }

    UI.Icon {
        anchors.centerIn: parent
        name: button.iconName
        size: 16
        color: UI.Style.iconInk
    }

    UI.FocusRing {
        visible: button.ring
        targetRadius: button.radius
    }
}
