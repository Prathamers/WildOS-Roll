import QtQuick
import QtCore
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Templates as T
import WildOS.Settings
import WildOS.ScreenSavers as Savers
import WildOS.UI as UI

// Screen saver: which one, when it starts, whether it asks for the password
// afterwards, and the chosen saver's own choices. The choices are written to
// wildosrc [ScreenSaver], which the screen saver in KWin follows as they
// change.
PageScroll {
    id: page

    readonly property var settings: Savers.ScreenSaverSettings
    readonly property string chosen: settings.saver
    readonly property var info: Savers.Savers.find(chosen)
    readonly property var options: (settings.revision, settings.options(chosen))

    function value(key: string, fallback: var): var {
        return options[key] !== undefined ? options[key] : fallback;
    }

    readonly property var intervals: [
        { value: 30, text: qsTr("30 seconds") }, { value: 60, text: qsTr("1 minute") },
        { value: 120, text: qsTr("2 minutes") }, { value: 300, text: qsTr("5 minutes") }
    ]
    readonly property var speeds: [
        { value: "slow", text: qsTr("Slow") }, { value: "normal", text: qsTr("Normal") }, { value: "fast", text: qsTr("Fast") }
    ]
    readonly property var colourSets: [
        { value: "theme", text: qsTr("Follow the theme") }, { value: "wildos", text: qsTr("Wild OS") },
        { value: "sunset", text: qsTr("Sunset") }, { value: "ocean", text: qsTr("Ocean") }, { value: "forest", text: qsTr("Forest") }
    ]

    // Each saver's own choices, as the board lists them.
    readonly property var specs: ({
        wallpapers: [
            { key: "pictures", type: "choice", fallback: "all", title: qsTr("Pictures"),
              choices: [{ value: "all", text: qsTr("All Wild OS wallpapers") }, { value: "current", text: qsTr("Only the one in use") }] },
            { key: "interval", type: "choice", fallback: 60, title: qsTr("Change every"), choices: intervals },
            { key: "clock", type: "toggle", fallback: true, title: qsTr("Clock") }
        ],
        pictures: [
            { key: "folder", type: "folder", fallback: "", title: qsTr("Folder") },
            { key: "interval", type: "choice", fallback: 60, title: qsTr("Change every"), choices: intervals },
            { key: "clock", type: "toggle", fallback: true, title: qsTr("Clock") }
        ],
        wild: [
            { key: "lightsUp", type: "choice", fallback: 30, title: qsTr("Lights up"),
              choices: [{ value: 20, text: qsTr("Every 20 seconds") }, { value: 30, text: qsTr("Every 30 seconds") },
                        { value: 60, text: qsTr("Every minute") }, { value: 120, text: qsTr("Every 2 minutes") },
                        { value: 300, text: qsTr("Every 5 minutes") }, { value: 0, text: qsTr("Never") }] },
            { key: "grid", type: "toggle", fallback: true, title: qsTr("Grid") }
        ],
        aurora: [
            { key: "colours", type: "choice", fallback: "theme", title: qsTr("Colours"), choices: colourSets },
            { key: "speed", type: "segments", fallback: "normal", title: qsTr("Speed"), choices: speeds }
        ],
        mist: [
            { key: "colours", type: "choice", fallback: "theme", title: qsTr("Colours"), choices: colourSets },
            { key: "speed", type: "segments", fallback: "normal", title: qsTr("Speed"), choices: speeds }
        ],
        matrix: [
            { key: "colour", type: "choice", fallback: "green", title: qsTr("Colour"),
              choices: [{ value: "green", text: qsTr("Green") }, { value: "theme", text: qsTr("Theme colour") }] },
            { key: "speed", type: "segments", fallback: "normal", title: qsTr("Speed"), choices: speeds },
            { key: "amount", type: "slider", fallback: 50, title: qsTr("Amount"), description: qsTr("Sparse to dense") }
        ],
        hive: [
            { key: "colour", type: "choice", fallback: "rainbow", title: qsTr("Colour"),
              choices: [{ value: "rainbow", text: qsTr("Rainbow") }, { value: "theme", text: qsTr("Theme colour") }] },
            { key: "temperatures", type: "toggle", fallback: true, title: qsTr("Temperatures"),
              description: qsTr("Processor, graphics card and liquid cooler") }
        ],
        warp: [
            { key: "colour", type: "choice", fallback: "rainbow", title: qsTr("Colour"),
              choices: [{ value: "rainbow", text: qsTr("Rainbow") }, { value: "theme", text: qsTr("Theme colour") }] },
            { key: "speed", type: "segments", fallback: "normal", title: qsTr("Speed"), choices: speeds }
        ],
        sunset: [
            { key: "speed", type: "segments", fallback: "normal", title: qsTr("Speed"), choices: speeds },
            { key: "colour", type: "choice", fallback: "classic", title: qsTr("Colour"),
              choices: [{ value: "classic", text: qsTr("Classic") }, { value: "theme", text: qsTr("Theme colour") }] },
            { key: "hills", type: "toggle", fallback: true, title: qsTr("Hills") }
        ],
        drift: [
            { key: "colours", type: "choice", fallback: "theme", title: qsTr("Colours"), choices: colourSets },
            { key: "speed", type: "segments", fallback: "normal", title: qsTr("Speed"), choices: speeds },
            { key: "amount", type: "slider", fallback: 50, title: qsTr("Amount"), description: qsTr("Sparse to dense") }
        ],
        nightsky: [
            { key: "speed", type: "segments", fallback: "normal", title: qsTr("Speed"), choices: speeds },
            { key: "shootingStars", type: "toggle", fallback: true, title: qsTr("Shooting stars") },
            { key: "lake", type: "toggle", fallback: true, title: qsTr("Lake") }
        ],
        contours: [
            { key: "colours", type: "choice", fallback: "light", title: qsTr("Colours"),
              choices: [{ value: "light", text: qsTr("Light") }, { value: "dark", text: qsTr("Dark") }] },
            { key: "speed", type: "segments", fallback: "normal", title: qsTr("Speed"), choices: speeds },
            { key: "amount", type: "slider", fallback: 50, title: qsTr("Amount"), description: qsTr("Few lines to many") }
        ],
        tide: [
            { key: "sea", type: "choice", fallback: "normal", title: qsTr("Sea"),
              choices: [{ value: "calm", text: qsTr("Calm") }, { value: "normal", text: qsTr("Normal") }, { value: "rough", text: qsTr("Rough") }] },
            { key: "cloud", type: "toggle", fallback: true, title: qsTr("Cloud") }
        ],
        blank: []
    })

    readonly property var startTimes: [1, 2, 3, 5, 10, 15, 20, 30, 45, 60].map(m => ({
        value: m, text: m === 1 ? qsTr("1 minute") : qsTr("%1 minutes").arg(m)
    }))

    RowLayout {
        Layout.fillWidth: true
        spacing: 20

        // The chosen saver, running, in the same frame Lock screen and
        // Background preview in.
        Rectangle {
            Layout.preferredWidth: 320
            Layout.preferredHeight: 180
            radius: UI.Style.radiusMd
            color: "black"
            border.width: 1
            border.color: UI.Style.borderGlass
            clip: true

            Savers.Saver {
                anchors.fill: parent
                anchors.margins: 1
                saver: page.chosen
                small: true
                fps: 24
                running: page.visible
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            spacing: 8

            UI.Label {
                Layout.fillWidth: true
                text: page.info.name
                size: 15
                font.weight: UI.Style.weightSemiBold
            }

            UI.Label {
                Layout.fillWidth: true
                text: page.info.description
                color: UI.Style.inkMuted
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            UI.Button {
                Layout.topMargin: 6
                text: qsTr("Preview")
                Accessible.description: qsTr("Shows the screen saver now, until you press a key or move the mouse")
                onClicked: page.settings.preview(page.chosen)
            }
        }
    }

    UI.Card {
        Layout.fillWidth: true

        Column {
            width: parent.width

            UI.SettingRow {
                iconName: "monitor"
                title: qsTr("Screen saver")
                description: qsTr("Shows after a while without using the keyboard or mouse, never over a video or a game")
                status: page.settings.enabled ? qsTr("On") : qsTr("Off")

                UI.Toggle {
                    anchors.verticalCenter: parent.verticalCenter
                    checked: page.settings.enabled
                    Accessible.name: qsTr("Screen saver")
                    onToggled: page.settings.enabled = checked
                }
            }

            UI.SettingRow {
                title: qsTr("Start after")
                enabled: page.settings.enabled

                UI.ComboBox {
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.name: qsTr("Start after")
                    model: page.startTimes
                    readonly property int choice: page.settings.startAfter
                    currentIndex: model.findIndex(o => o.value === choice)
                    onActivated: index => page.settings.startAfter = model[index].value
                }
            }

            UI.SettingRow {
                title: qsTr("Ask for my password when I come back")
                description: qsTr("The lock screen shows instead of the desktop")
                enabled: page.settings.enabled

                UI.Toggle {
                    anchors.verticalCenter: parent.verticalCenter
                    checked: page.settings.askPassword
                    Accessible.name: qsTr("Ask for my password when I come back")
                    onToggled: page.settings.askPassword = checked
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10

        SectionTitle {
            text: qsTr("Screen savers")
        }

        Item {
            id: grid
            Layout.fillWidth: true
            readonly property int spacing: 12
            readonly property int columns: Math.max(2, Math.floor((width + spacing) / 180))
            readonly property real cell: Math.max(0, (width - spacing * (columns - 1)) / columns)
            implicitHeight: flow.implicitHeight

            Flow {
                id: flow
                width: grid.width
                spacing: grid.spacing

                Repeater {
                    model: Savers.Savers.list

                    SaverTile {
                        required property var modelData
                        width: grid.cell
                        height: Math.round(grid.cell * 9 / 16) + 30
                        saverId: modelData.id
                        name: modelData.name
                        selected: modelData.id === page.chosen
                        live: page.visible
                        onClicked: page.settings.saver = modelData.id
                    }
                }
            }
        }
    }

    UI.Card {
        Layout.fillWidth: true
        visible: (page.specs[page.chosen] || []).length > 0

        Column {
            width: parent.width

            Repeater {
                model: page.specs[page.chosen] || []

                UI.SettingRow {
                    id: row
                    required property var modelData
                    readonly property var current: page.value(modelData.key, modelData.fallback)

                    title: modelData.title
                    description: modelData.type === "folder"
                        ? (current !== "" ? current : qsTr("No folder chosen yet"))
                        : (modelData.description || "")

                    UI.ComboBox {
                        visible: row.modelData.type === "choice"
                        anchors.verticalCenter: parent.verticalCenter
                        Accessible.name: row.modelData.title
                        model: row.modelData.choices || []
                        currentIndex: visible ? model.findIndex(o => o.value === row.current) : -1
                        onActivated: index => page.settings.setOption(page.chosen, row.modelData.key, model[index].value)
                    }

                    Segmented {
                        visible: row.modelData.type === "segments"
                        anchors.verticalCenter: parent.verticalCenter
                        options: row.modelData.choices || []
                        value: row.current
                        onPicked: value => page.settings.setOption(page.chosen, row.modelData.key, value)
                    }

                    UI.Toggle {
                        visible: row.modelData.type === "toggle"
                        anchors.verticalCenter: parent.verticalCenter
                        checked: row.current === true
                        Accessible.name: row.modelData.title
                        onToggled: page.settings.setOption(page.chosen, row.modelData.key, checked)
                    }

                    UI.Slider {
                        visible: row.modelData.type === "slider"
                        anchors.verticalCenter: parent.verticalCenter
                        implicitWidth: 160
                        implicitHeight: 20
                        flat: true
                        from: 0
                        to: 100
                        value: visible ? row.current : 0
                        accessibleName: row.modelData.title
                        onMoved: page.settings.setOption(page.chosen, row.modelData.key, Math.round(value))
                    }

                    UI.Button {
                        visible: row.modelData.type === "folder"
                        anchors.verticalCenter: parent.verticalCenter
                        text: row.current !== "" ? qsTr("Change folder") : qsTr("Choose a folder")
                        onClicked: folderDialog.open()
                    }
                }
            }
        }
    }

    UI.Card {
        Layout.fillWidth: true

        Column {
            width: parent.width

            UI.SettingRow {
                iconName: "battery"
                title: qsTr("Screen and sleep")
                description: qsTr("When the screen turns off, which ends the screen saver")
                chevron: true
                onClicked: Navigator.open("power")
            }

            UI.SettingRow {
                iconName: "lock"
                title: qsTr("Screen lock")
                description: qsTr("When the screen locks and asks for your password")
                chevron: true
                onClicked: Navigator.open("screenlock")
            }
        }
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Choose a folder of pictures")
        currentFolder: StandardPaths.writableLocation(StandardPaths.PicturesLocation)
        onAccepted: page.settings.setOption("pictures", "folder", decodeURIComponent(selectedFolder.toString().replace(/^file:\/\//, "")))
    }
}
