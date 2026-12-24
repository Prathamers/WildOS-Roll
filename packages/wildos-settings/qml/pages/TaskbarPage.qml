import QtQuick
import QtQuick.Effects
import QtQuick.Layouts
import QtQuick.Templates as T
import QtQuick.Window
import WildOS.Settings
import WildOS.UI as UI
import org.kde.plasma.workspace.dbus as DBus

// Taskbar behaviour and items. The panel is changed through Plasma's own
// scripting interface, so the setting takes effect at once and survives
// restarts.
PageScroll {
    id: page

    // Coming back from the widget picker: show what was added.
    Connections {
        target: Qt.application
        function onStateChanged() {
            if (Qt.application.state === Qt.ApplicationActive) {
                System.readAddedTaskbarWidgets();
            }
        }
    }

    Component.onCompleted: {
        System.readTaskbarWinModeStatus();
        System.readTaskbarWidgets();
        System.readAddedTaskbarWidgets();
        readTrayIcons();
        readStartIcon();
        readStartResizable();
    }

    readonly property bool upright: System.taskbarPosition === "left" || System.taskbarPosition === "right"
    readonly property var choices: [
        { mode: 0, title: qsTr("Always show the taskbar"), description: upright ? qsTr("Windows stop beside it") : System.taskbarTop ? qsTr("Windows stop below it") : qsTr("Windows stop above it") },
        { mode: 1, title: qsTr("Hide the taskbar automatically"), description: System.taskbarPosition === "left" ? qsTr("Move the pointer to the left edge of the screen to show it")
            : System.taskbarPosition === "right" ? qsTr("Move the pointer to the right edge of the screen to show it")
            : System.taskbarTop ? qsTr("Move the pointer to the top of the screen to show it") : qsTr("Move the pointer to the bottom of the screen to show it") },
        { mode: 2, title: qsTr("Hide it when a window covers it"), description: qsTr("It stays visible until a window needs the space") }
    ]

    // Clock, battery, input indicator and End task choices live in wildosrc
    // [Taskbar]; the taskbar watches the file and follows straight away.
    property int revision: 0
    function taskbarOption(key, fallback) {
        revision;
        return System.config("wildosrc", "Taskbar", key, fallback === true);
    }
    function setTaskbarOption(key, on) {
        System.setConfig("wildosrc", "Taskbar", key, on);
        revision++;
    }

    // On unless turned off, as Windows 11 lets Task view be hidden.
    readonly property var buttonOptions: [
        { key: "TaskView", title: qsTr("Show Task view"), description: qsTr("The button beside Start that shows all your windows and desktops, as Win+Tab does") },
        { key: "AppsDivider", title: qsTr("Show the line before your apps"), description: qsTr("The divider between Start and the app icons") }
    ]

    // Search beside Start: "off", "icon" or "box".
    readonly property string searchLook: {
        revision;
        return String(System.config("wildosrc", "Taskbar", "Search", "off"));
    }
    // With Start alone the taskbar leaves the line out whatever is chosen.
    readonly property bool startAlone: searchLook === "off" && !taskbarOption("TaskView", true)

    readonly property var clockOptions: [
        { key: "ClockSeconds", title: qsTr("Show seconds in the clock") },
        { key: "ClockLongDate", title: qsTr("Show the full date"), description: qsTr("The day of the week and the month written out") },
        { key: "BatteryPercent", title: qsTr("Show battery percentage"), description: qsTr("Beside the battery icon, on computers with a battery") },
        // Off unless turned on, and like on Windows 11 only there with more
        // than one keyboard or typing method.
        { key: "InputIndicator", title: qsTr("Show the input indicator"), description: qsTr("The keyboard language beside Wi-Fi and sound, when you have more than one") }
    ]

    // Wild OS's own icons in the taskbar corner, each on unless turned off,
    // as Windows 11 lets its own corner icons be hidden. Wi-Fi, sound,
    // battery and the clock always stay, as they do on Windows. The shield
    // still shows when something needs doing, and Updates while an update
    // installs or a restart is needed.
    readonly property var cornerOptions: [
        { key: "SecurityIcon", icon: "shield", title: qsTr("Security"), description: qsTr("The shield. It still shows when something needs your attention") },
        { key: "UpdatesIcon", icon: "update", title: qsTr("Updates"), description: qsTr("It still shows while an update installs or a restart is needed") },
        { key: "PhoneIcon", icon: "phone", title: qsTr("Linked phone"), description: qsTr("Its battery and files, once a phone is linked") },
        { key: "ArrangeIcon", icon: "arrange", title: qsTr("Arranged windows"), description: qsTr("The layout of a desktop whose windows are arranged") }
    ]

    // The icons apps put in the taskbar corner. The taskbar's app icons
    // widget keeps the list of them and where each one goes in its own
    // settings, which are read and written through Plasma's scripting
    // interface like the rest of the panel.
    property var trayPlaces: ({})
    ListModel {
        id: trayIcons
    }
    // Held until they answer, or they are collected before they do.
    property var plasmaReplies: []

    readonly property string trayScript:
        "var t = []; panels().forEach(function (p) { t = t.concat(p.widgets('org.wildos.tray')); });"

    function plasmaScript(script, done) {
        const reply = DBus.SessionBus.asyncCall({
            service: "org.kde.plasmashell",
            path: "/PlasmaShell",
            iface: "org.kde.PlasmaShell",
            member: "evaluateScript",
            arguments: [new DBus.string(script)]
        });
        plasmaReplies.push(reply);
        reply.finished.connect(() => {
            const at = plasmaReplies.indexOf(reply);
            if (at >= 0) {
                plasmaReplies.splice(at, 1);
            }
            if (!reply.isError && done) {
                done(String(reply.value).trim());
            }
        });
    }

    function readTrayIcons() {
        plasmaScript(trayScript + "if (t.length) { t[0].currentConfigGroup = ['General'];"
            + " print(JSON.stringify([String(t[0].readConfig('seenIcons', '')), String(t[0].readConfig('iconPlaces', ''))])); }", answer => {
            if (answer.length === 0) {
                return;
            }
            let icons, places;
            try {
                const parts = JSON.parse(answer);
                icons = parts[0].length > 0 ? JSON.parse(parts[0]) : [];
                places = parts[1].length > 0 ? JSON.parse(parts[1]) : {};
            } catch (e) {
                return;
            }
            if (!Array.isArray(icons) || places === null || typeof places !== "object") {
                return;
            }
            trayPlaces = places;
            showTrayIcons(icons.filter(icon => icon && typeof icon.key === "string" && String(icon.title || "").length > 0));
        });
    }

    function trayIconRow(key) {
        for (let i = 0; i < trayIcons.count; i++) {
            if (trayIcons.get(i).iconKey === key) {
                return i;
            }
        }
        return -1;
    }

    // Rows are changed where they stand, not rebuilt, so a switch with the
    // keyboard on it keeps it. What was chosen here wins over where the
    // taskbar last said the icon was, which can be a moment behind.
    function showTrayIcons(icons) {
        for (let i = trayIcons.count - 1; i >= 0; i--) {
            const key = trayIcons.get(i).iconKey;
            if (!icons.some(icon => icon.key === key)) {
                trayIcons.remove(i);
            }
        }
        icons.forEach(icon => {
            const place = trayPlaces[icon.key];
            const row = {
                iconKey: icon.key,
                iconTitle: String(icon.title),
                iconTheme: String(icon.icon || ""),
                kept: place === "bar" || (place === undefined && icon.bar === true)
            };
            const at = trayIconRow(icon.key);
            if (at < 0) {
                trayIcons.append(row);
            } else {
                trayIcons.set(at, row);
            }
        });
    }

    function setTrayIconOnBar(key, on) {
        const places = Object.assign({}, trayPlaces);
        places[key] = on ? "bar" : "overflow";
        trayPlaces = places;
        const at = trayIconRow(key);
        if (at >= 0) {
            trayIcons.setProperty(at, "kept", on);
        }
        // Quoted twice: once as the text that is saved, once to stand in
        // the script as a string.
        plasmaScript(trayScript + "t.forEach(function (w) { w.currentConfigGroup = ['General'];"
            + " w.writeConfig('iconPlaces', " + JSON.stringify(JSON.stringify(places)) + "); w.reloadConfig(); });",
            () => readTrayIcons());
    }

    // The Start button shows the app grid unless the W logo is chosen. Its
    // icon lives in the Start widget's own settings; the button picks the
    // light or dark drawing itself.
    property string startIcon: "wildos-start"
    readonly property var startIcons: [
        { icon: "wildos-start", title: qsTr("App grid") },
        { icon: "wildos-start-logo", title: qsTr("Wild OS logo") }
    ]
    readonly property string startScript:
        "var s = []; panels().forEach(function (p) { s = s.concat(p.widgets('org.wildos.start')); });"

    function readStartIcon() {
        plasmaScript(startScript + "if (s.length) { s[0].currentConfigGroup = ['General']; print(String(s[0].readConfig('icon', 'wildos-start'))); }",
            answer => {
                if (answer.length > 0) {
                    startIcon = answer;
                }
            });
    }

    function setStartIcon(icon) {
        startIcon = icon;
        plasmaScript(startScript + "s.forEach(function (w) { w.currentConfigGroup = ['General'];"
            + " w.writeConfig('icon', " + JSON.stringify(icon) + "); w.reloadConfig(); });");
    }

    // Off unless chosen: Start's edges were too easy to catch by accident.
    // A size already dragged stays when it goes off.
    property bool startResizable: false

    function readStartResizable() {
        plasmaScript(startScript + "if (s.length) { s[0].currentConfigGroup = ['General']; print(String(s[0].readConfig('resizable', false))); }",
            answer => startResizable = answer === "true");
    }

    function setStartResizable(on) {
        startResizable = on;
        plasmaScript(startScript + "s.forEach(function (w) { w.currentConfigGroup = ['General'];"
            + " w.writeConfig('resizable', " + (on ? "true" : "false") + "); w.reloadConfig(); });");
    }

    // Apps come and go while the page is open.
    Timer {
        interval: 5000
        running: page.visible
        repeat: true
        onTriggered: page.readTrayIcons()
    }

    // Where the taskbar sits and how thick it is. Picking applies straight
    // away; the taskbar's right-click menu and dragging its edge change
    // them too, and the page follows.
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10

        SectionTitle {
            text: qsTr("Size and position")
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                // Top stays on offer only for a taskbar already there, so it
                // can be seen and left.
                UI.SettingRow {
                    title: qsTr("Where it sits")
                    description: qsTr("On the left or right it shows icons only and windows get the full height of the screen")

                    Segmented {
                        anchors.verticalCenter: parent.verticalCenter
                        Accessible.role: Accessible.Grouping
                        Accessible.name: qsTr("Where it sits")
                        options: [{ value: "bottom", text: qsTr("Bottom") }]
                            .concat(System.taskbarPosition === "top" ? [{ value: "top", text: qsTr("Top") }] : [])
                            .concat([{ value: "left", text: qsTr("Left") }, { value: "right", text: qsTr("Right") }])
                        value: System.taskbarPosition
                        onPicked: value => System.taskbarPosition = value
                    }
                }

                Item {
                    width: parent.width
                    height: sizeColumn.implicitHeight + 30

                    ColumnLayout {
                        id: sizeColumn
                        x: 16
                        y: 14
                        width: parent.width - 32
                        spacing: 12

                        UI.Label {
                            Layout.fillWidth: true
                            text: page.upright ? qsTr("How wide the taskbar is. Icons, the tray and the clock scale with it.")
                                : qsTr("How tall the taskbar is. Icons, the tray and the clock scale with it.")
                            size: 12.5
                            color: UI.Style.inkAlpha(0.68, 0.52)
                            wrapMode: Text.Wrap
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 10
                            Accessible.role: Accessible.Grouping
                            Accessible.name: qsTr("Taskbar size")

                            TaskbarSizeCard {
                                size: 40
                                title: qsTr("Small")
                            }

                            TaskbarSizeCard {
                                size: 52
                                title: qsTr("Standard")
                            }

                            TaskbarSizeCard {
                                size: 64
                                title: qsTr("Large")
                            }
                        }

                        UI.Label {
                            Layout.fillWidth: true
                            visible: [40, 52, 64].indexOf(System.taskbarSize) < 0
                            text: qsTr("Dragged to %1 px").arg(System.taskbarSize)
                            size: 12.5
                            color: UI.Style.inkAlpha(0.68, 0.52)
                        }
                    }
                }

                // Without the blur a clearer taskbar would show every shape
                // behind it, so the theme's glass is as clear as it gets.
                UI.SettingRow {
                    title: qsTr("Transparency")
                    description: UI.Style.contrast ? qsTr("High contrast keeps the taskbar solid")
                        : System.transparency ? qsTr("How much of the desktop shows through the taskbar")
                        : qsTr("Turn on Transparency effects in Settings, Personalisation to use this.")
                    status: qsTr("%1%").arg(System.taskbarTransparency)

                    UI.Slider {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 170
                        accessibleName: qsTr("Transparency")
                        enabled: System.transparency && !UI.Style.contrast
                        from: 0
                        to: 100
                        stepSize: 5
                        value: System.taskbarTransparency
                        onMoved: {
                            System.taskbarTransparency = Math.round(value);
                            value = Qt.binding(() => System.taskbarTransparency);
                        }
                    }
                }

                UI.SettingRow {
                    title: page.upright ? qsTr("Resize by dragging its inner edge") : qsTr("Resize by dragging its top edge")
                    description: page.upright ? qsTr("Drag the taskbar's edge left or right to any width and it stays there")
                        : qsTr("Drag the taskbar's edge up or down to any height and it stays there")
                    status: System.taskbarEdgeResize ? qsTr("On") : qsTr("Off")

                    UI.Toggle {
                        anchors.verticalCenter: parent.verticalCenter
                        checked: System.taskbarEdgeResize
                        Accessible.name: page.upright ? qsTr("Resize by dragging its inner edge") : qsTr("Resize by dragging its top edge")
                        onToggled: System.taskbarEdgeResize = checked
                    }
                }

                UI.SettingRow {
                    title: qsTr("Go smaller when it fills up")
                    description: qsTr("If open apps run out of room, the taskbar drops a size until they fit again")
                    status: System.taskbarShrinkWhenFull ? qsTr("On") : qsTr("Off")

                    UI.Toggle {
                        anchors.verticalCenter: parent.verticalCenter
                        checked: System.taskbarShrinkWhenFull
                        Accessible.name: qsTr("Go smaller when it fills up")
                        onToggled: System.taskbarShrinkWhenFull = checked
                    }
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10

        SectionTitle {
            text: qsTr("Taskbar behaviours")
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                Repeater {
                    model: page.choices

                    UI.SettingRow {
                        id: choice
                        required property var modelData
                        readonly property bool selected: System.taskbarHiding === modelData.mode
                        title: modelData.title
                        description: modelData.description
                        interactive: true
                        Accessible.role: Accessible.RadioButton
                        Accessible.checked: selected
                        onClicked: System.setTaskbarHiding(modelData.mode)

                        leading: UI.RadioButton {
                            checked: choice.selected
                            focusPolicy: Qt.NoFocus
                            Accessible.ignored: true
                            onClicked: System.setTaskbarHiding(choice.modelData.mode)
                        }
                    }
                }
            }
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                // Windows 11 keeps Taskbar alignment here, so this is where
                // people look; Personalisation has the same choice. The words
                // are Personalisation's, so they come translated. A taskbar
                // on the left or right has nothing to align.
                UI.SettingRow {
                    visible: !page.upright
                    title: qsTranslate("PersonalisationPage", "Taskbar layout")
                    description: qsTranslate("PersonalisationPage", "Centred like Windows 11, or left-aligned like Windows 10")

                    UI.ComboBox {
                        anchors.verticalCenter: parent.verticalCenter
                        Accessible.name: qsTranslate("PersonalisationPage", "Taskbar layout")
                        model: [
                            { value: true, text: qsTranslate("PersonalisationPage", "Centred") },
                            { value: false, text: qsTranslate("PersonalisationPage", "Left") }
                        ]
                        readonly property var choice: System.taskbarCentred
                        currentIndex: model ? model.findIndex(o => o.value === choice) : -1
                        onActivated: index => System.setTaskbarCentred(model[index].value)
                    }
                }

                // On unless turned off, as on Windows 11. Each other display
                // gets Start, Task view, the apps and the clock.
                UI.SettingRow {
                    id: allDisplays
                    readonly property bool on: {
                        page.revision;
                        return String(System.config("wildosrc", "Taskbar", "AllDisplays", true)) !== "false";
                    }
                    title: qsTr("Show my taskbar on all displays")
                    description: qsTr("Each screen gets Start, Task view, your apps and the clock")
                    status: on ? qsTr("On") : qsTr("Off")

                    UI.Toggle {
                        anchors.verticalCenter: parent.verticalCenter
                        checked: allDisplays.on
                        Accessible.name: qsTr("Show my taskbar on all displays")
                        onToggled: {
                            page.setTaskbarOption("AllDisplays", checked);
                            System.launch("/usr/libexec/wildos/taskbar-screens");
                        }
                    }
                }

                UI.SettingRow {
                    title: qsTr("Show the desktop from the taskbar's far corner")
                    description: qsTr("Click the right end of the taskbar to show the desktop, and again to bring your windows back")
                    status: (System.taskbarShowDesktop) ? qsTr("On") : qsTr("Off")

                    UI.Toggle {
                        anchors.verticalCenter: parent.verticalCenter
                        checked: System.taskbarShowDesktop
                        Accessible.name: qsTr("Show the desktop from the taskbar's far corner")
                        onToggled: System.taskbarShowDesktop = checked
                    }
                }

                UI.SettingRow {
                    title: qsTr("Peek at the desktop")
                    description: qsTr("Rest the pointer on that corner to see the desktop until you move away")
                    status: (System.taskbarPeek) ? qsTr("On") : qsTr("Off")
                    enabled: System.taskbarShowDesktop

                    UI.Toggle {
                        anchors.verticalCenter: parent.verticalCenter
                        checked: System.taskbarPeek
                        Accessible.name: qsTr("Peek at the desktop")
                        onToggled: System.taskbarPeek = checked
                    }
                }
            }
        }

        // Off by default, as on Windows 11: Close window lets an app ask
        // about unsaved work, End task does not.
        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                UI.SettingRow {
                    title: qsTr("End task")
                    description: qsTr("Adds End task to an app's right-click menu on the taskbar, to close an app that isn't responding. Anything unsaved in it is lost.")
                    status: page.taskbarOption("EndTask") ? qsTr("On") : qsTr("Off")

                    UI.Toggle {
                        anchors.verticalCenter: parent.verticalCenter
                        checked: page.taskbarOption("EndTask")
                        Accessible.name: qsTr("End task")
                        onToggled: page.setTaskbarOption("EndTask", checked)
                    }
                }
            }
        }

        SectionTitle {
            text: qsTr("Start")
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                Repeater {
                    model: page.startIcons

                    UI.SettingRow {
                        id: startChoice
                        required property var modelData
                        readonly property bool selected: page.startIcon === modelData.icon
                        title: modelData.title
                        themeIcon: UI.Style.dark ? modelData.icon : modelData.icon + "-light"
                        interactive: true
                        Accessible.role: Accessible.RadioButton
                        Accessible.checked: selected
                        onClicked: page.setStartIcon(modelData.icon)

                        leading: UI.RadioButton {
                            checked: startChoice.selected
                            focusPolicy: Qt.NoFocus
                            Accessible.ignored: true
                            onClicked: page.setStartIcon(startChoice.modelData.icon)
                        }
                    }
                }

                UI.SettingRow {
                    title: qsTr("Let me resize Start")
                    description: qsTr("Drag Start's top or side edge to fit more pinned apps. Off, its edges stay put and Start keeps the size it has")
                    status: page.startResizable ? qsTr("On") : qsTr("Off")

                    UI.Toggle {
                        anchors.verticalCenter: parent.verticalCenter
                        checked: page.startResizable
                        Accessible.name: qsTr("Let me resize Start")
                        onToggled: page.setStartResizable(checked)
                    }
                }
            }
        }

        SectionTitle {
            text: qsTr("Taskbar items")
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                UI.SettingRow {
                    title: qsTr("Search")
                    description: qsTr("Opens Start ready to type. It looks for apps, files and settings on this PC, never on the internet")

                    Segmented {
                        anchors.verticalCenter: parent.verticalCenter
                        Accessible.role: Accessible.Grouping
                        Accessible.name: qsTr("Search")
                        // The rail at the left or right has no room for the box.
                        options: [{ value: "off", text: qsTr("Off") }, { value: "icon", text: qsTr("Icon") }]
                            .concat(page.upright ? [] : [{ value: "box", text: qsTr("Box") }])
                        value: page.upright && page.searchLook === "box" ? "icon" : page.searchLook
                        onPicked: value => {
                            System.setConfig("wildosrc", "Taskbar", "Search", value);
                            page.revision++;
                        }
                    }
                }

                Repeater {
                    model: page.buttonOptions

                    UI.SettingRow {
                        id: buttonRow
                        required property var modelData
                        readonly property bool moot: modelData.key === "AppsDivider" && page.startAlone
                        title: modelData.title
                        description: moot ? qsTr("Hidden while Start is the only button before your apps") : modelData.description
                        status: !moot && page.taskbarOption(modelData.key, true) ? qsTr("On") : qsTr("Off")

                        UI.Toggle {
                            anchors.verticalCenter: parent.verticalCenter
                            enabled: !buttonRow.moot
                            checked: !buttonRow.moot && page.taskbarOption(buttonRow.modelData.key, true)
                            Accessible.name: buttonRow.modelData.title
                            onToggled: page.setTaskbarOption(buttonRow.modelData.key, checked)
                        }
                    }
                }

                UI.SettingRow {
                    iconName: "windowsapps"
                    title: qsTr("Show Windows mode status on the taskbar")
                    description: qsTr("Once Windows mode is set up: whether it's running and the memory it holds")
                    status: (System.taskbarWinModeStatus) ? qsTr("On") : qsTr("Off")

                    UI.Toggle {
                        anchors.verticalCenter: parent.verticalCenter
                        checked: System.taskbarWinModeStatus
                        Accessible.name: qsTr("Show Windows mode status on the taskbar")
                        onToggled: System.setTaskbarWinModeStatus(checked)
                    }
                }

                UI.SettingRow {
                    iconName: "grid"
                    title: qsTr("Widgets on the taskbar")
                    description: qsTr("Lets you add widgets, like network speed or the weather. The taskbar is locked while this is off, so it can't be changed by accident.")
                    status: (System.taskbarWidgets) ? qsTr("On") : qsTr("Off")

                    UI.Toggle {
                        anchors.verticalCenter: parent.verticalCenter
                        checked: System.taskbarWidgets
                        Accessible.name: qsTr("Widgets on the taskbar")
                        onToggled: System.setTaskbarWidgets(checked)
                    }
                }

                UI.SettingRow {
                    visible: System.taskbarWidgets
                    title: qsTr("Add a widget")
                    description: qsTr("Drag a widget from the list onto the taskbar. The ones you add are listed here, to remove them.")

                    UI.Button {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Add widgets")
                        onClicked: System.openWidgetExplorer()
                    }
                }

                Repeater {
                    model: System.taskbarWidgets ? System.addedTaskbarWidgets : []

                    UI.SettingRow {
                        id: widgetRow
                        required property var modelData
                        themeIcon: modelData.icon
                        title: modelData.name

                        UI.Button {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Remove")
                            Accessible.name: qsTr("Remove %1 from the taskbar").arg(widgetRow.modelData.name)
                            onClicked: System.removeTaskbarWidget(widgetRow.modelData.id)
                        }
                    }
                }

                Repeater {
                    model: page.clockOptions

                    UI.SettingRow {
                        id: optionRow
                        required property var modelData
                        title: modelData.title
                        description: modelData.description ?? ""
                        status: page.taskbarOption(modelData.key) ? qsTr("On") : qsTr("Off")

                        UI.Toggle {
                            anchors.verticalCenter: parent.verticalCenter
                            checked: page.taskbarOption(optionRow.modelData.key)
                            Accessible.name: optionRow.modelData.title
                            onToggled: page.setTaskbarOption(optionRow.modelData.key, checked)
                        }
                    }
                }
            }
        }

        SectionTitle {
            text: qsTr("Taskbar corner icons")
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                Repeater {
                    model: page.cornerOptions

                    UI.SettingRow {
                        id: cornerRow
                        required property var modelData
                        iconName: modelData.icon
                        title: modelData.title
                        description: modelData.description
                        status: page.taskbarOption(modelData.key, true) ? qsTr("On") : qsTr("Off")

                        UI.Toggle {
                            anchors.verticalCenter: parent.verticalCenter
                            checked: page.taskbarOption(cornerRow.modelData.key, true)
                            Accessible.name: cornerRow.modelData.title
                            onToggled: page.setTaskbarOption(cornerRow.modelData.key, checked)
                        }
                    }
                }
            }
        }

        SectionTitle {
            visible: trayIcons.count > 0
            text: qsTr("Other taskbar corner icons")
        }

        UI.Label {
            visible: trayIcons.count > 0
            Layout.fillWidth: true
            text: qsTr("Choose which app icons stay on the taskbar. The rest wait behind the arrow.")
            color: UI.Style.inkMuted
            wrapMode: Text.WordWrap
            elide: Text.ElideNone
        }

        UI.Card {
            visible: trayIcons.count > 0
            Layout.fillWidth: true

            Column {
                width: parent.width

                Repeater {
                    model: trayIcons

                    UI.SettingRow {
                        id: iconRow
                        required property string iconKey
                        required property string iconTitle
                        required property string iconTheme
                        required property bool kept
                        themeIcon: iconTheme.length > 0 ? iconTheme : "application-x-executable"
                        title: iconTitle
                        status: kept ? qsTr("On") : qsTr("Off")

                        UI.Toggle {
                            anchors.verticalCenter: parent.verticalCenter
                            checked: iconRow.kept
                            Accessible.name: iconRow.iconTitle
                            onToggled: page.setTrayIconOnBar(iconRow.iconKey, checked)
                        }
                    }
                }
            }
        }
    }

    // One size: the desktop with a window and the taskbar drawn at that
    // height, in proportion, with six app icons on it.
    component TaskbarSizeCard: T.AbstractButton {
        id: card

        required property int size
        required property string title
        readonly property bool chosen: System.taskbarSize === size
        // The preview is about a third of the real thing.
        readonly property real barHeight: size * 0.3

        Layout.fillWidth: true
        Layout.preferredWidth: 1
        implicitHeight: 8 + 78 + 10 + captionRow.implicitHeight + 10
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        Accessible.role: Accessible.RadioButton
        Accessible.name: title
        Accessible.description: qsTr("%1 px").arg(size)
        Accessible.checked: chosen
        onClicked: {
            if (!chosen) {
                System.taskbarSize = size;
            }
        }

        background: Rectangle {
            radius: 12
            color: card.chosen ? Qt.rgba(UI.Style.accent.r, UI.Style.accent.g, UI.Style.accent.b, 0.09)
                : card.hovered ? UI.Style.tone(0.06) : UI.Style.tone(0.03)
            border.width: card.chosen ? 1.5 : 1
            border.color: card.chosen ? UI.Style.accent : UI.Style.tone(0.09)

            UI.FocusRing {
                visible: card.visualFocus
                targetRadius: 12
            }
        }

        contentItem: Item {
            Item {
                id: preview
                x: 8
                y: 8
                width: parent.width - 16
                height: 78
                visible: false
                clip: true

                Rectangle {
                    anchors.fill: parent
                    color: UI.Style.surfaceSunken
                }

                Image {
                    anchors.fill: parent
                    source: System.thumbnail(System.wallpaper)
                    fillMode: Image.PreserveAspectCrop
                    sourceSize.width: 480
                    asynchronous: true
                }

                // A window standing on the taskbar, as a maximised one would:
                // above it along the bottom, beside it on the left or right.
                Rectangle {
                    readonly property bool side: page.upright
                    x: side && System.taskbarPosition === "left" ? bar.width + 10 : 18
                    y: side ? 10 : 14
                    width: side ? parent.width - bar.width - 28 : parent.width - 36
                    height: side ? parent.height - 10 + 8 : parent.height - 14 - bar.height + 8
                    radius: 6
                    color: UI.Style.glassWindow
                    border.width: 1
                    border.color: UI.Style.windowEdge
                }

                Rectangle {
                    id: bar
                    readonly property bool side: page.upright
                    readonly property int thickness: Math.round(card.barHeight)
                    x: side && System.taskbarPosition === "right" ? parent.width - width : 0
                    y: side ? 0 : parent.height - height
                    width: side ? thickness : parent.width
                    height: side ? parent.height : thickness
                    color: UI.Style.taskbarDocked

                    // The hairline on the side facing the desktop.
                    Rectangle {
                        x: bar.side && System.taskbarPosition === "left" ? parent.width - 1 : 0
                        width: bar.side ? 1 : parent.width
                        height: bar.side ? parent.height : 1
                        color: UI.Style.dark ? Qt.rgba(1, 1, 1, 0.10) : Qt.rgba(46 / 255, 48 / 255, 52 / 255, 0.10)
                    }

                    Grid {
                        readonly property int step: Math.max(2, Math.round(card.size * 0.06))
                        // Centred across the bar; upright, the apps start at the top.
                        x: Math.round((parent.width - width) / 2)
                        y: bar.side ? step * 2 : Math.round((parent.height - height) / 2)
                        columns: bar.side ? 1 : 6
                        spacing: step

                        Repeater {
                            model: 6
                            Rectangle {
                                readonly property real side: Math.round(card.size * 0.16)
                                width: side
                                height: side
                                radius: Math.max(2, side * 0.25)
                                color: UI.Style.dark ? Qt.rgba(1, 1, 1, 0.75) : Qt.rgba(46 / 255, 48 / 255, 52 / 255, 0.55)
                            }
                        }
                    }
                }
            }

            Rectangle {
                id: previewMask
                anchors.fill: preview
                radius: 8
                visible: false
                layer.enabled: true
            }

            MultiEffect {
                anchors.fill: preview
                source: preview
                maskEnabled: true
                maskSource: previewMask
            }

            RowLayout {
                id: captionRow
                x: 12
                y: preview.y + preview.height + 10
                width: parent.width - 24
                spacing: 10

                UI.RadioButton {
                    checked: card.chosen
                    focusPolicy: Qt.NoFocus
                    Accessible.ignored: true
                    onClicked: card.clicked()
                }

                UI.Label {
                    Layout.fillWidth: true
                    text: card.title
                    size: 14
                    elide: Text.ElideRight
                }

                UI.Label {
                    text: qsTr("%1 px").arg(card.size)
                    size: 12.5
                    color: UI.Style.inkAlpha(0.68, 0.52)
                }
            }
        }
    }
}
