import QtQuick
import QtQuick.Effects
import WildOS.UI
import org.wildos.edgewidgets

// The root of every widget's Widget.qml. The core sizes it and sets the
// first group of properties; the widget sets the second and puts its
// content inside, which lands in the padded area over the plate.
//
// As a card (left or right stack) the core makes it as wide as the stack
// and as tall as `implicitHeight`. As a strip (top or bottom) it is
// `stripWidth` wide and the strip's height tall. Lay content out to the
// item's own width and height, not to stackWidth or stripHeight.
//
// A widget may come small and large as well (registry.js): `smallFace` and
// `largeFace` are then its content at those sizes, and what it puts inside
// shows only while `regular` is true. A small one is a square half a stack
// wide, or the height of a strip; a large one is a card as tall as its face.
//
// By default implicitHeight is the padding plus the implicitHeight of the
// first item put inside, so a widget whose content is one ColumnLayout
// needs to set nothing. Look and sizes follow the model's `.w` rules.
Item {
    id: widget

    // Set by the core.
    property string shape: "card"
    property string size: "regular"
    property real stackWidth: 232
    property real stripHeight: 110
    // Every animation, and every timer that only drives drawing, runs only
    // while this is true.
    property bool animate: false
    // On screen, unlocked and with no game running, whether or not motion is
    // reduced: for a timer that shows something new, as the clock's seconds.
    property bool showing: false
    // Edit mode: content shows but takes no clicks.
    property bool editing: false
    // The Bare style: no plate, the widget sits on the wallpaper.
    property bool bare: false

    // Set by the widget.
    property string title
    property string iconName
    property real stripWidth: 200
    property bool available: true
    property bool online: false
    property Component smallFace: null
    property Component largeFace: null
    // A picture that fills the plate behind the content (Weather's sky, Now
    // playing's album art). It is clipped to the plate, and the ink over it
    // is light in either scheme. A bare widget has no plate to fill.
    property Component backdrop: null
    readonly property bool pictured: backdrop !== null && !bare

    readonly property bool strip: shape === "strip"
    readonly property bool small: size === "small"
    readonly property bool large: size === "large"
    readonly property bool regular: !small && !large
    readonly property real largeHeight: topPadding + bottomPadding + face.implicitHeight
    readonly property bool overclock: Theme.themeId === "overclock"

    readonly property real topPadding: small ? 10 : strip ? 9 : 11
    readonly property real bottomPadding: topPadding
    readonly property real leftPadding: small ? 11 : strip ? 12 : 13
    readonly property real rightPadding: leftPadding
    readonly property real availableWidth: Math.max(0, width - leftPadding - rightPadding)
    readonly property real availableHeight: Math.max(0, height - topPadding - bottomPadding)
    // The gap between rows of content.
    readonly property real spacing: strip ? 4 : 6

    // The model's colours, from the theme: --tx, --sub, --faint, --track,
    // --accent and the deeper accent its gradients end on. A bare widget
    // sits on the wallpaper, not on a light plate, so it keeps the dark
    // scheme's light ink and accent in light mode too, the way desktop icon
    // labels stay white in a light Windows; dark ink on a photo is lost.
    readonly property bool wallpaperInk: (bare || pictured) && !Style.dark
    readonly property bool inkOnDark: Style.dark || wallpaperInk
    readonly property color ink: wallpaperInk ? "#ffffff" : Style.ink
    readonly property color sub: wallpaperInk ? Qt.rgba(1, 1, 1, Style.legible(0.786)) : Style.inkMuted
    readonly property color faint: wallpaperInk ? Qt.rgba(1, 1, 1, Style.legible(0.545)) : Style.inkSubtle
    readonly property color iconInk: wallpaperInk ? Qt.rgba(238 / 255, 241 / 255, 248 / 255, Style.legible(0.75)) : Style.iconMuted
    readonly property color track: wallpaperInk ? Qt.rgba(1, 1, 1, 0.12) : Style.surfaceTrack
    readonly property color accent: wallpaperInk ? Style.lift(Style.systemAccent, 4.5) : Style.accent
    readonly property color warning: wallpaperInk ? "#f2c46b" : Style.warning
    readonly property color accentDeep: Qt.darker(accent, inkOnDark ? 1.5 : 1.15)

    // Settings > Personalisation > Widgets > Widget colours: a colour for
    // each reading, or the theme's accent for everything.
    readonly property bool lively: EdgeConfig.lively
    readonly property color memoryColour: reading("#b79cff")
    readonly property color graphicsColour: reading("#5ee6a8")
    readonly property color downColour: reading("#62d2ff")
    readonly property color upColour: reading("#ff8cc3")
    readonly property color batteryColour: reading("#5ee6a8")
    readonly property color diskColour: reading("#4fd6c4")
    readonly property color cautionColour: reading("#ffc266")
    readonly property color dangerColour: reading("#ff6b6b")
    readonly property color dayColour: reading("#ffc266")
    readonly property color nightColour: reading("#9db8ff")

    // The colours are drawn for a dark plate. On a light one they are
    // deepened, as the accent is, until they stand out from it: 3:1 for a
    // bar or an icon, 4.5:1 for text. The plate is a little darker than the
    // white Style.deepen measures against, hence the higher figures.
    function reading(colour: color): color {
        return !lively ? accent : legibleMark(colour);
    }
    function legibleMark(colour: color): color {
        return inkOnDark ? colour : Style.deepen(colour, 0.62, Math.min(0.5, colour.hslLightness), 3.5);
    }
    // For text in a colour that may be any at all, such as a calendar's.
    // With no plate the wallpaper may be nearly as light as the text, so a
    // bare widget's goes most of the way to white.
    function legibleText(colour: color): color {
        return inkOnDark ? Style.lift(colour, bare ? 11 : pictured ? 7 : 5.5) : Style.deepen(colour, 0.7, Math.min(0.45, colour.hslLightness), 5.2);
    }

    // The heat scale, 0 cool to 1 hot, for a reading that can be too high.
    readonly property var heatStops: ["#62d2ff", "#5ee6a8", "#ffc266", "#ff6b6b"].map(c => Qt.color(c))
    readonly property var heatMarks: heatStops.map(c => legibleMark(c))
    readonly property var heatTexts: heatStops.map(c => legibleText(c))
    function blend(stops: var, amount: real): color {
        if (!lively) {
            return accent;
        }
        const at = Math.max(0, Math.min(1, amount)) * (stops.length - 1);
        const i = Math.min(stops.length - 2, Math.floor(at));
        const a = stops[i];
        const b = stops[i + 1];
        const k = at - i;
        return Qt.rgba(a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k, 1);
    }
    function heat(amount: real): color {
        return blend(heatMarks, amount);
    }
    function heatText(amount: real): color {
        return blend(heatTexts, amount);
    }

    // Everything inside, inline components included, reads these as
    // EdgeInk.ink and so on.
    EdgeInk.ink: ink
    EdgeInk.sub: sub
    EdgeInk.faint: faint
    EdgeInk.icon: iconInk
    EdgeInk.track: track
    EdgeInk.accent: accent
    EdgeInk.warning: warning
    EdgeInk.dark: inkOnDark

    // Text sizes at 1x: the heading line, the big reading, the line under
    // it.
    readonly property real headingSize: 11.5
    readonly property real bigSize: strip ? 23 : 27
    readonly property real subSize: 12

    default property alias content: body.data

    implicitWidth: strip ? stripWidth : stackWidth - 16
    implicitHeight: strip ? stripHeight - 16 : topPadding + bottomPadding + (body.children.length > 1 ? body.children[1].implicitHeight : 0)

    BoxShadow {
        id: plate
        anchors.fill: parent
        visible: !widget.bare
        radius: 12
        surfaceColor: Style.glassFloat
        borderWidth: 1
        borderColor: widget.overclock ? Qt.alpha(Style.accent, 0.28) : Style.borderGlass

        // Overclock trades the drop shadow for its red glow.
        color: widget.overclock ? Qt.alpha(Style.accent, 0.14) : Qt.rgba(0, 0, 0, 0.18)
        verticalOffset: widget.overclock ? 0 : 8
        blur: 1.0
        blurMax: widget.overclock ? 22 : 24
    }

    Loader {
        id: picture
        anchors.fill: parent
        active: widget.pictured
        sourceComponent: widget.backdrop
        visible: false
        layer.enabled: active
    }
    Rectangle {
        id: pictureShape
        anchors.fill: parent
        radius: 12
        visible: false
        layer.enabled: picture.active
    }
    MultiEffect {
        anchors.fill: parent
        visible: picture.active
        source: picture
        maskEnabled: true
        maskSource: pictureShape
        maskThresholdMin: 0.5
        maskSpreadAtMin: 1
    }
    Rectangle {
        anchors.fill: parent
        visible: picture.active
        radius: 12
        color: "transparent"
        border.width: 1
        border.color: widget.overclock ? Qt.alpha(Style.accent, 0.28) : Qt.rgba(1, 1, 1, 0.16)
    }

    Item {
        id: body
        x: widget.leftPadding
        y: widget.topPadding
        width: widget.availableWidth
        height: widget.availableHeight

        // Text on the wallpaper or a picture needs a soft shadow to read on
        // whatever is behind it. Its ink is always light, so the shadow is
        // always dark.
        layer.enabled: widget.bare || widget.pictured
        layer.effect: MultiEffect {
            shadowEnabled: true
            shadowColor: Qt.rgba(0, 0, 0, 0.45)
            shadowVerticalOffset: 1
            shadowHorizontalOffset: 0
            shadowBlur: 0.5
            blurMax: 16
        }

        Loader {
            id: face
            width: parent.width
            height: widget.small ? parent.height : implicitHeight
            sourceComponent: widget.small ? widget.smallFace : widget.large ? widget.largeFace : null
        }
    }
}
