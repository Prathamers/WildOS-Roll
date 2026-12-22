import QtQuick
import org.kde.plasma.workspace.components as PW
import org.kde.plasma.private.battery
import WildOS.UI as UI

import "components"

// The battery's charge, in the corner beside the network.
Item {
    id: battery

    property Item backdrop: null
    // Not `visible`, which also says whether the parent is shown.
    readonly property bool present: batteryControl.hasInternalBatteries

    width: batteryRow.implicitWidth + 28
    height: 44
    Accessible.role: Accessible.StaticText
    Accessible.name: qsTr("Battery at %1%").arg(batteryControl.percent)

    BatteryControlModel {
        id: batteryControl
    }

    Glass {
        anchors.fill: parent
        backdrop: battery.backdrop
        tint: UI.Style.glassOnWallpaper
        blurRadius: 64
    }

    Row {
        id: batteryRow
        anchors.centerIn: parent
        spacing: 6

        PW.BatteryIcon {
            anchors.verticalCenter: parent.verticalCenter
            width: 20
            height: 20
            pluggedIn: batteryControl.pluggedIn
            hasBattery: batteryControl.hasCumulative
            percent: batteryControl.percent
        }

        UI.Label {
            anchors.verticalCenter: parent.verticalCenter
            text: batteryControl.percent + "%"
            color: UI.Style.inkOnWallpaper
        }
    }
}
