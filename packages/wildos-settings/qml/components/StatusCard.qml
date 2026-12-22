import QtQuick
import QtQuick.Layouts
import WildOS.UI as UI

// The tinted card at the top of a page that says, in one sentence, whether
// everything is fine. It turns sand when something needs a look.
Rectangle {
    id: card

    property string iconName: "shield-check"
    property string title
    property string description
    property bool warning: false
    property bool spinning: false
    property int iconCircle: 64
    property int iconSize: 32
    property real iconStroke: 2.2
    property int titleSize: 18
    // Flat, as Updates.dc.html and the Backup and Recovery boards draw it: a
    // neutral card with a 7% white edge, and the state only in a pale circle
    // with the icon in its colour. "success" is the boards' green, "warning"
    // the theme's amber, anything else the accent.
    property bool flat: false
    property string tone: warning ? "warning" : "accent"
    // The design gives the sentence a 1.5 line height on Privacy and the
    // font's own on Updates; 0 keeps the font's.
    property real descriptionLineHeight: 0
    // Drawn in the circle instead of the icon when set (the Updates page's
    // moving icon), in the icon's colour as `iconColor`.
    property Component customIcon: null
    readonly property color iconColor: flat ? tint : UI.Style.textOnAccent
    default property alias actions: actionRow.data

    readonly property color tint: flat && tone === "success" ? UI.Style.success
        : (flat ? tone === "warning" : warning) ? UI.Style.warning : UI.Style.accent

    Layout.fillWidth: true
    implicitHeight: stacked ? layout.implicitHeight + 46 : Math.max(iconCircle + 46, layout.implicitHeight + 46)
    radius: UI.Style.radiusLg
    color: flat ? UI.Style.surfaceSelected : warning ? UI.Style.warningSoft : UI.Style.accentSoft
    border.width: 1
    border.color: flat ? UI.Style.borderSubtle : warning ? Qt.rgba(tint.r, tint.g, tint.b, 0.30) : UI.Style.accentBorder

    FontMetrics {
        id: fontMetrics
        font.family: UI.Style.fontFamily
        font.letterSpacing: UI.Style.tracking(UI.Style.fontBodySm)
        font.pixelSize: UI.Style.fontBodySm
    }

    // The buttons sit beside the text while it keeps a readable width, and
    // move under it when they would squeeze it into a narrow column (a long
    // title, a translation, a window that isn't maximised).
    readonly property bool stacked: actionRow.implicitWidth > 0
        && width - 48 - iconCircle - 40 - actionRow.implicitWidth < 320

    GridLayout {
        id: layout
        anchors.fill: parent
        anchors.leftMargin: 24
        anchors.rightMargin: 24
        anchors.topMargin: card.stacked ? 23 : 0
        anchors.bottomMargin: card.stacked ? 23 : 0
        columns: 3
        columnSpacing: 20
        rowSpacing: 14

        Rectangle {
            Layout.row: 0
            Layout.column: 0
            Layout.rowSpan: card.stacked ? 2 : 1
            Layout.alignment: card.stacked ? Qt.AlignTop : Qt.AlignVCenter
            Layout.preferredWidth: card.iconCircle
            Layout.preferredHeight: card.iconCircle
            radius: card.iconCircle / 2
            color: card.flat ? Qt.rgba(card.tint.r, card.tint.g, card.tint.b, UI.Style.dark ? 0.16 : 0.12) : card.tint

            Loader {
                anchors.centerIn: parent
                active: card.customIcon !== null
                sourceComponent: card.customIcon
            }

            UI.Icon {
                id: statusIcon
                visible: card.customIcon === null
                anchors.centerIn: parent
                name: card.iconName
                size: card.iconSize
                strokeWidth: card.iconStroke
                color: card.flat ? card.tint : UI.Style.textOnAccent

                RotationAnimator {
                    target: statusIcon
                    running: card.spinning
                    from: 0
                    to: 360
                    duration: 1200
                    loops: Animation.Infinite
                    onRunningChanged: if (!running) statusIcon.rotation = 0
                }
            }
        }

        ColumnLayout {
            Layout.row: 0
            Layout.column: 1
            Layout.fillWidth: true
            spacing: 4

            UI.Label {
                Layout.fillWidth: true
                text: card.title
                size: card.titleSize
                font.weight: UI.Style.weightSemiBold
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            UI.Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: card.description
                lineHeightMode: Text.FixedHeight
                lineHeight: card.descriptionLineHeight > 0 ? card.descriptionLineHeight * UI.Style.textScale : Math.ceil(fontMetrics.height)
                color: UI.Style.inkStatus
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }

        Row {
            id: actionRow
            Layout.row: card.stacked ? 1 : 0
            Layout.column: card.stacked ? 1 : 2
            spacing: 8
        }
    }
}
