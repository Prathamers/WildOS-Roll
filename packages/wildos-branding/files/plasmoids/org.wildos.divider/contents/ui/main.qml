import QtQuick
import QtQuick.Layouts
import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import WildOS.UI as UI
import org.wildos.shell as WildOS

// The 1px dividers in the design's taskbar: 28 px tall after Start in the
// apps pill, 24 px tall after the security chip in the status pill. The
// panel already puts 4 px between widgets, so sideMargin is what the design
// adds on top of that. On a rail at the left or right the line lies across
// the bar instead, 0.42 of its width long with a tenth of its width above
// and below, as the rail design has it.
PlasmoidItem {
    Plasmoid.backgroundHints: PlasmaCore.Types.NoBackground
    preferredRepresentation: fullRepresentation
    // Only the apps divider (the 28 px one) can be turned off, in Settings >
    // Personalisation > Taskbar; the status pill keeps its line. With Start
    // alone before the apps there is nothing to set apart, so it goes too.
    readonly property bool startAlone: WildOS.TaskbarStyle.taskView === false && (WildOS.TaskbarStyle.search ?? "off") === "off"
    Plasmoid.status: Plasmoid.configuration.lineHeight > 24 && (WildOS.TaskbarStyle.appsDivider === false || startAlone)
        ? PlasmaCore.Types.HiddenStatus : PlasmaCore.Types.ActiveStatus

    // The taskbar's size: the line and its margins scale with it.
    readonly property real s: WildOS.TaskbarStyle.scale
    readonly property int sideMargin: Math.round(Plasmoid.configuration.sideMargin * s)
    readonly property bool vertical: WildOS.TaskbarStyle.vertical
    readonly property int railMargin: Math.round(0.1 * WildOS.TaskbarStyle.height)
    Layout.minimumWidth: vertical ? 0 : 1 + sideMargin * 2
    Layout.maximumWidth: vertical ? Number.POSITIVE_INFINITY : 1 + sideMargin * 2
    Layout.minimumHeight: vertical ? 1 + railMargin * 2 : 0
    Layout.maximumHeight: vertical ? 1 + railMargin * 2 : Number.POSITIVE_INFINITY

    fullRepresentation: Item {
        id: line
        readonly property real s: WildOS.TaskbarStyle.scale

        Rectangle {
            anchors.centerIn: parent
            // The status divider sits between the Updates icon (5 px from its
            // slot's edge) and Quick settings (15 px of pill padding before
            // Wi-Fi), so centring it in its own slot left it 10 px from one
            // icon and 20 px from the other. 5 px to the right makes both 15.
            // Keyed off its 24 px height so taskbars already set up get it.
            // The rail stacks the icons without that pill padding, so there
            // it stays centred.
            anchors.horizontalCenterOffset: !WildOS.TaskbarStyle.vertical && Plasmoid.configuration.lineHeight <= 24 ? Math.round(5 * line.s) : 0
            width: WildOS.TaskbarStyle.vertical ? Math.round(0.42 * WildOS.TaskbarStyle.height) : 1
            height: WildOS.TaskbarStyle.vertical ? 1 : Math.round(Plasmoid.configuration.lineHeight * line.s)
            color: Plasmoid.configuration.lineHeight > 24 ? UI.Style.borderControl : UI.Style.borderGlass
        }
    }
}
