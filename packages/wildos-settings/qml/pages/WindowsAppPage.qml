import QtQuick
import QtQuick.Layouts
import WildOS.Settings
import WildOS.UI as UI

// What one app in Windows mode can reach. The internet is the only thing that
// can be held back for one app: the firewall inside Windows goes by program.
// Folders and devices are shared with that Windows as a whole, so this page
// says so and leads to where they are chosen.
PageScroll {
    id: page

    // Read once: the subject can move on before this page goes.
    property string appId
    // One binding for both lists: a second would be a step behind it, and the
    // page would take an app found only there for one that has gone.
    readonly property var app: {
        const installed = (WindowsMode.status.apps || []).find(a => a.id === appId);
        const kept = (WindowsMode.status.keptOffline || []).find(a => a.id === appId);
        return installed || (kept ? Object.assign({ kept: true }, kept) : { id: appId, name: "", gone: true });
    }
    readonly property var access: WindowsMode.internetAccess(app)
    property string message

    Component.onCompleted: appId = Navigator.subject

    // Allowed again while no longer installed: nothing is left to show.
    onAppChanged: {
        if (appId.length > 0 && app.gone && WindowsMode.state === "ready") {
            Navigator.open("windowsapps");
        }
    }

    Connections {
        target: WindowsMode
        function onAppInternetDone(app, result) {
            if (app === page.appId) {
                page.message = result;
            }
        }
        // The switch shows what the service has, not only what was asked.
        function onStatusChanged() {
            internet.checked = Qt.binding(() => page.access.wanted);
        }
    }

    UI.Card {
        Layout.fillWidth: true

        Column {
            width: parent.width

            UI.SettingRow {
                minHeight: 68
                iconTile: true
                iconName: "windowsapps"
                themeIcon: page.app.icon || ""
                title: page.app.name
                description: page.app.kept ? qsTr("No longer installed. It stays offline if you install it again.")
                    : qsTr("Runs in Windows mode")

                UI.Button {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !page.app.kept && !page.app.gone
                    text: qsTr("Uninstall")
                    onClicked: Navigator.open("uninstall:wildos-winmode-" + page.appId)
                }
            }

            UI.SettingRow {
                iconName: "globe"
                title: qsTr("Internet")
                description: page.access.text
                descriptionColor: page.access.warning ? UI.Style.warning : UI.Style.inkMuted
                status: page.access.status || qsTr("On")
                statusColor: page.access.warning ? UI.Style.warning : UI.Style.inkMuted

                UI.Toggle {
                    id: internet
                    anchors.verticalCenter: parent.verticalCenter
                    checked: page.access.wanted
                    onToggled: {
                        page.message = "";
                        WindowsMode.setAppInternet(page.appId, checked);
                    }
                }
            }
        }
    }

    UI.Label {
        Layout.fillWidth: true
        visible: page.message.length > 0
        text: page.message
        color: UI.Style.warning
        wrapMode: Text.Wrap
        elide: Text.ElideNone
    }

    UI.Label {
        Layout.fillWidth: true
        visible: (page.app.sameProgram || []).length > 0
        text: qsTr("This also applies to %1, which is the same program.").arg((page.app.sameProgram || []).join(", "))
        color: UI.Style.inkMuted
        wrapMode: Text.Wrap
        elide: Text.ElideNone
    }

    UI.Label {
        Layout.fillWidth: true
        text: qsTr("This blocks the app's own programs. Parts of Windows it uses, such as web pages inside the app, may still go online, and a program run as administrator in Windows can undo it.")
        color: UI.Style.inkMuted
        wrapMode: Text.Wrap
        elide: Text.ElideNone
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10

        SectionTitle {
            text: qsTr("Shared by every Windows app")
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                UI.SettingRow {
                    iconName: "folder"
                    title: qsTr("Files and folders")
                    description: qsTr("Every app in Windows mode can open the folders you share, so this can't be set for one app.")
                    chevron: true
                    onClicked: Navigator.openSetting("windowsmode", "Folders Windows apps can see")
                }

                UI.SettingRow {
                    iconName: "camera"
                    title: qsTr("Camera and microphone")
                    description: qsTr("Chosen for all Windows apps together")
                    chevron: true
                    onClicked: Navigator.openSetting("windowsmode", "Camera and microphone")
                }

                UI.SettingRow {
                    iconName: "printer"
                    title: qsTr("Printers")
                    description: qsTr("Chosen for all Windows apps together")
                    chevron: true
                    onClicked: Navigator.openSetting("windowsmode", "Printers")
                }
            }
        }
    }
}
