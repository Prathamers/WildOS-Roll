import QtQuick
import QtQuick.Layouts
import WildOS.Settings
import WildOS.UI as UI

// A section such as System: one row per page inside it, as Windows 11 lists
// Display, Sound and the rest. Gaming's Anti-cheat row also says where the
// PC stands (AcGaming.dc), so it is checked whenever Gaming opens.
PageScroll {
    id: page

    readonly property string pageId: Navigator.window ? Navigator.window.currentId : ""
    readonly property bool showsAntiCheat: Pages.children(pageId).indexOf("anticheat") >= 0
    readonly property string antiCheatStatus: {
        switch (AntiCheat.state) {
        case "ready":
            return qsTr("Ready");
        case "cant":
        case "legacy":
            return qsTr("Not available on this PC");
        case "waiting":
            return qsTr("Restart to finish");
        case "needs":
            return Format.count(AntiCheat.fixCount, qsTr("1 thing to fix"), qsTr("%n things to fix", "", AntiCheat.fixCount));
        default:
            return "";
        }
    }

    Component.onCompleted: {
        if (showsAntiCheat) {
            AntiCheat.refresh();
        }
    }

    AcPalette {
        id: colours
    }

    // Games is ours but comes from the Store, whose page offers Install, or Open once it is
    // on this PC.
    UI.Card {
        Layout.fillWidth: true
        visible: page.pageId === "gaming"

        UI.SettingRow {
            width: parent.width
            iconName: "store"
            title: qsTr("Games")
            description: qsTr("All your games from every launcher in one place. Get it from the Store")
            external: true
            onClicked: Qt.openUrlExternally("appstream://org.wildos.games")
        }
    }

    UI.Card {
        Layout.fillWidth: true

        Column {
            width: parent.width

            Repeater {
                model: Pages.children(page.pageId)

                UI.SettingRow {
                    required property string modelData
                    readonly property var info: Pages.page(modelData)
                    readonly property bool antiCheat: modelData === "anticheat"
                    iconName: info.icon
                    title: info.title
                    description: info.description || ""
                    status: antiCheat ? page.antiCheatStatus : ""
                    statusColor: antiCheat && AntiCheat.state === "needs" ? colours.amberText : UI.Style.inkMuted
                    chevron: !info.window
                    external: info.window !== undefined
                    onClicked: Navigator.open(modelData)
                }
            }
        }
    }
}
