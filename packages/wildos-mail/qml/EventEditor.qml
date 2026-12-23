import QtCore
import QtQuick
import QtQuick.Dialogs
import QtQuick.Templates as T
import QtQuick.Controls as QQC
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI
import "Formats.js" as Formats

// A new event or one being changed (CalMsNew.dc), in place of the days: the
// title, who's invited, when, how often, where, the reminder, the calendar
// and notes, with the chosen day beside the form so a clash shows before
// saving.
Rectangle {
    id: editor

    // The event being changed, from CalendarEngine.event(); empty for a new one.
    property var original: ({})
    property string calendarUid
    property date startTime: new Date()
    property date endTime: new Date()
    property bool allDay: false
    property bool busy: true
    property bool isPrivate: false
    property string repeat: "none"
    property int reminder: 15
    property string meetingLink: ""
    property string category: ""
    // The event's own time zone, empty for the calendar's.
    property string zoneId: ""
    property bool showZone: false
    // [{name, index}] kept from the event, then [{name, url}] added.
    property var attachments: []
    property var dayEvents: []
    property date shownDay: startTime

    signal closed()

    readonly property bool editing: original.key !== undefined
    readonly property bool repeatOfSeries: editing && original.recurring === true

    function start(event, defaults) {
        original = event || {};
        const now = new Date();
        if (editing) {
            title.text = original.title === qsTr("(No title)") ? "" : original.title;
            people.people = (original.people || []).filter(p => !p.me).map(p => p.name ? p.name + " <" + p.email + ">" : p.email);
            location.text = original.location || "";
            notes.text = original.description || "";
            calendarUid = original.calendarUid;
            allDay = original.allDay === true;
            startTime = new Date(original.start);
            endTime = allDay ? new Date(new Date(original.end).getTime() - 86400000) : new Date(original.end);
            busy = original.busy !== false;
            isPrivate = original.private === true;
            repeat = original.repeat || "none";
            reminder = original.reminder === undefined ? -1 : original.reminder;
            meetingLink = original.meetingLink || "";
            category = original.category || "";
            zoneId = original.timeZone || "";
            if (zoneId && original.zoneStart) {
                startTime = new Date(original.zoneStart);
                endTime = new Date(original.zoneEnd);
            }
            attachments = (original.attachments || []).map((a, i) => ({ name: a.name, size: a.size, index: i }));
        } else {
            title.text = (defaults && defaults.title) || "";
            people.setText((defaults && defaults.attendees) ? defaults.attendees.join(", ") : "");
            location.text = "";
            notes.text = (defaults && defaults.notes) || "";
            calendarUid = CalendarEngine.defaultCalendar;
            allDay = defaults && defaults.allDay === true;
            const s = defaults && defaults.start ? new Date(defaults.start) : new Date(now.getFullYear(), now.getMonth(), now.getDate(), now.getHours() + 1);
            startTime = s;
            endTime = allDay ? s : new Date(s.getTime() + prefs.defaultLength * 60000);
            busy = true;
            isPrivate = false;
            repeat = "none";
            reminder = allDay ? -1 : prefs.defaultReminder;
            meetingLink = "";
            category = "";
            zoneId = "";
            attachments = [];
        }
        showZone = zoneId.length > 0;
        shownDay = startTime;
        title.forceActiveFocus();
    }
    function save(wholeSeries) {
        const s = startTime;
        let e = endTime;
        if (!allDay && e <= s) {
            e = new Date(s.getTime() + 30 * 60000);
        }
        CalendarEngine.saveEvent({
            key: original.key || "",
            calendarUid: calendarUid,
            title: title.text.trim().length > 0 ? title.text.trim() : qsTr("(No title)"),
            start: s,
            end: e,
            allDay: allDay,
            location: location.text,
            description: notes.text,
            reminder: reminder,
            repeat: repeat,
            attendees: people.people.concat(people.text.length > 0 && people.people.length === 0 ? [people.text] : []).map(a => people.addressOf(a)),
            busy: busy,
            private: isPrivate,
            meetingLink: meetingLink.trim(),
            category: category,
            timeZone: allDay ? "" : zoneId,
            attachments: attachments.map(a => a.url ? { url: a.url } : { index: a.index }),
            wholeSeries: wholeSeries
        });
        closed();
    }
    // A link someone could join from: any web address will do.
    readonly property bool linkUsable: /^https?:\/\/\S+\.\S+/.test(meetingLink.trim())
    function attach(files) {
        const added = files.map(f => {
            const path = decodeURIComponent(String(f));
            return { name: path.substring(path.lastIndexOf("/") + 1), url: String(f) };
        });
        attachments = attachments.concat(added);
    }
    function withDate(day, time) {
        return new Date(day.getFullYear(), day.getMonth(), day.getDate(), time.getHours(), time.getMinutes());
    }
    function timeChoices(from) {
        const list = [];
        for (let m = 0; m < 24 * 60; m += 15) {
            list.push({ value: m, text: Formats.time(new Date(2000, 0, 1, Math.floor(m / 60), m % 60)) });
        }
        return list;
    }
    readonly property var times: timeChoices()
    function minutesOf(d) {
        return d.getHours() * 60 + d.getMinutes();
    }
    function indexFor(d) {
        const m = minutesOf(d);
        return Math.min(times.length - 1, Math.round(m / 15));
    }

    onShownDayChanged: CalendarEngine.loadDay(shownDay)
    Connections {
        target: CalendarEngine
        function onDayLoaded(day, events) {
            if (day.getFullYear() === editor.shownDay.getFullYear() && day.getMonth() === editor.shownDay.getMonth() && day.getDate() === editor.shownDay.getDate()) {
                editor.dayEvents = events.filter(e => e.key !== editor.original.key);
            }
        }
    }

    radius: UI.Style.radiusPanel
    color: MailStyle.pane
    border.width: 1
    border.color: UI.Style.borderSubtle
    clip: true

    FileDialog {
        id: attachDialog
        title: qsTr("Attach files")
        fileMode: FileDialog.OpenFiles
        onAccepted: editor.attach(selectedFiles)
    }

    Settings {
        id: prefs
        category: "calendar"
        property int defaultLength: 60
        property int defaultReminder: 15
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Save, Discard, Busy, Repeat, Private.
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 14
            spacing: 6
            UI.Button {
                id: saveButton
                kind: "primary"
                size: "small"
                text: qsTr("Save")
                iconName: "check"
                onClicked: editor.repeatOfSeries ? seriesMenu.popup(saveButton, 0, saveButton.height + 4) : editor.save(true)
            }
            UI.Button {
                size: "small"
                text: qsTr("Discard")
                iconName: "trash"
                onClicked: editor.closed()
            }
            Rectangle {
                implicitWidth: 1
                implicitHeight: 22
                Layout.leftMargin: 6
                Layout.rightMargin: 6
                color: UI.Style.borderSubtle
            }
            CommandButton {
                text: editor.busy ? qsTr("Busy") : qsTr("Free")
                iconName: "clock"
                tip: qsTr("Whether this time shows as busy to people who can see your calendar")
                onClicked: editor.busy = !editor.busy
            }
            CommandButton {
                id: repeatButton
                text: qsTr("Repeat")
                iconName: "repeat"
                onClicked: repeatMenu.popup(repeatButton, 0, repeatButton.height + 4)
            }
            CommandButton {
                text: editor.isPrivate ? qsTr("Private") : qsTr("Not private")
                iconName: "lock"
                tip: qsTr("Private events show only as busy to people you share this calendar with")
                onClicked: editor.isPrivate = !editor.isPrivate
            }
            CommandButton {
                text: qsTr("Time zone")
                iconName: "globe"
                enabled: !editor.allDay
                tip: qsTr("Set the start and end in another time zone")
                onClicked: {
                    editor.showZone = !editor.showZone;
                    if (!editor.showZone) {
                        editor.zoneId = "";
                    }
                }
            }
            CommandButton {
                text: qsTr("Attach")
                iconName: "paperclip"
                tip: qsTr("Add files to this event. Invitations carry them.")
                onClicked: attachDialog.open()
            }
            Item {
                Layout.fillWidth: true
            }
            UI.IconButton {
                iconName: "close"
                tip: qsTr("Close")
                onClicked: editor.closed()
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: UI.Style.borderSubtle
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // The form.
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.margins: 24
                spacing: 14

                UI.Label {
                    text: qsTr("Title")
                    size: 13
                    color: UI.Style.inkMuted
                    Layout.bottomMargin: -9
                }
                // The template, not KDE's field, which has a menu of its own.
                T.TextField {
                    id: title
                    implicitHeight: contentHeight + topPadding + bottomPadding
                    topPadding: 6
                    selectionColor: UI.Style.textSelection
                    selectedTextColor: UI.Style.ink
                    Layout.fillWidth: true
                    placeholderText: qsTr("Add a title")
                    placeholderTextColor: UI.Style.inkPlaceholder
                    color: UI.Style.ink
                    font.family: UI.Style.fontFamily
                    font.letterSpacing: UI.Style.tracking(UI.Style.px(20))
                    font.pixelSize: UI.Style.px(20)
                    font.weight: UI.Style.weightSemiBold
                    leftPadding: 0
                    bottomPadding: 10
                    background: Rectangle {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: title.activeFocus ? 2 : 1
                        color: title.activeFocus ? UI.Style.accent : UI.Style.borderSubtle
                    }
                    UI.Label {
                        y: title.topPadding
                        visible: title.length === 0 && title.preeditText.length === 0
                        text: title.placeholderText
                        size: 20
                        font.weight: UI.Style.weightSemiBold
                        color: UI.Style.inkPlaceholder
                    }
                    Keys.onReturnPressed: editor.save(true)
                    Keys.onPressed: event => {
                        if (titleMenu.isMenuKey(event)) {
                            titleMenu.openAtCaret();
                            event.accepted = true;
                        }
                    }

                    UI.TextMenu {
                        id: titleMenu
                    }
                }

                // A field with its name above it, as the event board labels
                // them (Title, Starts, Meeting link, Category).
                component FormRow: ColumnLayout {
                    id: formRow
                    property string label
                    default property alias content: holder.data
                    Layout.fillWidth: true
                    spacing: 5
                    UI.Label {
                        text: formRow.label
                        size: 13
                        color: UI.Style.inkMuted
                    }
                    RowLayout {
                        id: holder
                        Layout.fillWidth: true
                        spacing: 10
                    }
                }

                FormRow {
                    label: qsTr("People")
                    RecipientField {
                        id: people
                        Layout.fillWidth: true
                        label: ""
                        placeholder: qsTr("Invite people")
                    }
                }
                // A calendar on this PC has nobody to send invitations as.
                UI.Label {
                    readonly property var calendar: CalendarEngine.calendars.find(c => c.uid === editor.calendarUid) || {}
                    visible: (people.people.length > 0 || people.text.length > 0) && !calendar.email
                    Layout.fillWidth: true
                    Layout.topMargin: -8
                    text: qsTr("Only Google and CalDAV calendars send invitations. On this calendar the people are noted on the event but not told.")
                    size: 12
                    color: UI.Style.inkMuted
                    wrapMode: Text.WordWrap
                }

                FormRow {
                    label: qsTr("Starts and ends")
                    QQC.Button {
                        id: dateButton
                        implicitWidth: 180
                        implicitHeight: 36
                        onClicked: datePopup.open()
                        background: Rectangle {
                            radius: UI.Style.radiusXs
                            color: dateButton.hovered ? UI.Style.surfaceHover : UI.Style.surfaceControl
                            border.width: 1
                            border.color: UI.Style.borderField
                        }
                        contentItem: RowLayout {
                            UI.Label {
                                Layout.fillWidth: true
                                leftPadding: 4
                                text: Formats.dayAndShortDate(editor.startTime)
                                size: 13
                            }
                            MailIcon {
                                name: "chevron-down"
                                size: 12
                                color: UI.Style.iconMuted
                            }
                        }
                        PeekPopup {
                            id: datePopup
                            y: parent.height + 4
                            width: 260
                            padding: 12
                            contentItem: MiniMonth {
                                month: new Date(editor.startTime.getFullYear(), editor.startTime.getMonth(), 1)
                                rangeFrom: new Date(editor.startTime.getFullYear(), editor.startTime.getMonth(), editor.startTime.getDate())
                                rangeTo: new Date(editor.startTime.getFullYear(), editor.startTime.getMonth(), editor.startTime.getDate() + 1)
                                onPicked: function (day) {
                                    const length = editor.endTime - editor.startTime;
                                    editor.startTime = editor.withDate(day, editor.startTime);
                                    editor.endTime = new Date(editor.startTime.getTime() + length);
                                    editor.shownDay = day;
                                    datePopup.close();
                                }
                            }
                        }
                    }
                    UI.ComboBox {
                        visible: !editor.allDay
                        implicitWidth: Formats.twelveHour() ? 116 : 96
                        model: editor.times
                        currentIndex: editor.indexFor(editor.startTime)
                        onActivated: function (i) {
                            const length = editor.endTime - editor.startTime;
                            const m = editor.times[i].value;
                            const s = editor.startTime;
                            editor.startTime = new Date(s.getFullYear(), s.getMonth(), s.getDate(), Math.floor(m / 60), m % 60);
                            editor.endTime = new Date(editor.startTime.getTime() + length);
                        }
                    }
                    UI.Label {
                        visible: !editor.allDay
                        text: qsTr("to")
                        size: 13
                        color: UI.Style.inkMuted
                    }
                    UI.ComboBox {
                        visible: !editor.allDay
                        implicitWidth: Formats.twelveHour() ? 116 : 96
                        model: editor.times
                        currentIndex: editor.indexFor(editor.endTime)
                        onActivated: function (i) {
                            const m = editor.times[i].value;
                            const s = editor.startTime;
                            let e = new Date(s.getFullYear(), s.getMonth(), s.getDate(), Math.floor(m / 60), m % 60);
                            // Past midnight means the next day.
                            if (e <= s) {
                                e = new Date(e.getTime() + 86400000);
                            }
                            editor.endTime = e;
                        }
                    }
                    UI.Toggle {
                        Layout.leftMargin: 8
                        checked: editor.allDay
                        onToggled: {
                            editor.allDay = checked;
                            if (!checked && editor.endTime <= editor.startTime) {
                                const s = editor.startTime;
                                editor.startTime = new Date(s.getFullYear(), s.getMonth(), s.getDate(), 9, 0);
                                editor.endTime = new Date(editor.startTime.getTime() + prefs.defaultLength * 60000);
                            }
                        }
                    }
                    UI.Label {
                        text: qsTr("All day")
                        size: 13
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                }

                FormRow {
                    label: qsTr("Time zone")
                    visible: editor.showZone && !editor.allDay
                    UI.ComboBox {
                        id: zoneBox
                        implicitWidth: 300
                        // Until the full list is made, the event's own zone stands in.
                        readonly property var choices: [{ id: "", name: qsTr("%1, this calendar's").arg(CalendarEngine.timeZoneName) }]
                            .concat(zoneLoader.loaded ? zoneLoader.zones : editor.zoneId ? [{ id: editor.zoneId, name: CalendarEngine.zoneLabel(editor.zoneId) }] : [])
                        model: choices
                        textRole: "name"
                        currentIndex: Math.max(0, choices.findIndex(z => z.id === editor.zoneId))
                        onActivated: function (i) {
                            editor.zoneId = choices[i].id;
                        }
                        Accessible.name: qsTr("Time zone")
                    }
                    UI.Label {
                        Layout.fillWidth: true
                        visible: editor.zoneId.length > 0
                        text: qsTr("Times above are in this zone.")
                        size: 12
                        color: UI.Style.inkMuted
                        elide: Text.ElideRight
                    }
                    // The list of zones is long; it is made once, on first use.
                    QtObject {
                        id: zoneLoader
                        property var zones: []
                        property bool loaded: false
                    }
                    Connections {
                        target: zoneBox.popup
                        function onAboutToShow() {
                            if (!zoneLoader.loaded) {
                                zoneLoader.zones = CalendarEngine.zoneList();
                                zoneLoader.loaded = true;
                            }
                        }
                    }
                }

                FormRow {
                    label: qsTr("Repeat")
                    UI.ComboBox {
                        id: repeatBox
                        implicitWidth: 220
                        readonly property var choices: [
                            { value: "none", text: qsTr("Doesn't repeat") },
                            { value: "daily", text: qsTr("Every day") },
                            { value: "weekdays", text: qsTr("Every weekday") },
                            { value: "weekly", text: qsTr("Every week on %1").arg(Formats.names().toString(editor.startTime, "dddd")) },
                            { value: "monthly", text: qsTr("Every month on the %1").arg(editor.startTime.getDate()) },
                            { value: "yearly", text: qsTr("Every year on %1").arg(Formats.dayAndMonth(editor.startTime)) }
                        ].concat(editor.repeat === "other" ? [{ value: "other", text: qsTr("As set in another app") }] : [])
                        model: choices
                        currentIndex: Math.max(0, choices.findIndex(c => c.value === editor.repeat))
                        onActivated: function (i) {
                            editor.repeat = choices[i].value;
                        }
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                }

                FormRow {
                    label: qsTr("Location")
                    UI.TextField {
                        id: location
                        Layout.fillWidth: true
                        placeholderText: qsTr("Add a place")
                    }
                }

                FormRow {
                    label: qsTr("Meeting link")
                    UI.TextField {
                        id: linkField
                        Layout.fillWidth: true
                        placeholderText: qsTr("Paste a link")
                        text: editor.meetingLink
                        onTextEdited: editor.meetingLink = text
                        Accessible.name: qsTr("Meeting link")
                    }
                    UI.Button {
                        kind: "primary"
                        size: "small"
                        text: qsTr("Join")
                        enabled: editor.linkUsable
                        onClicked: Qt.openUrlExternally(editor.meetingLink.trim())
                    }
                }
                UI.Label {
                    Layout.fillWidth: true
                    Layout.topMargin: -8
                    text: qsTr("Paste a Teams, Meet or Zoom link. Invites carry it, and a Join button shows on the event and its reminder.")
                    size: 12
                    color: UI.Style.inkMuted
                    wrapMode: Text.WordWrap
                }

                FormRow {
                    label: qsTr("Category")
                    Rectangle {
                        implicitWidth: 12
                        implicitHeight: 12
                        radius: 3
                        visible: editor.category.length > 0
                        color: categoryBox.choices[categoryBox.currentIndex] ? categoryBox.choices[categoryBox.currentIndex].color : "transparent"
                    }
                    UI.ComboBox {
                        id: categoryBox
                        implicitWidth: 200
                        // Re-read when Manage categories changes the shared list.
                        readonly property var choices: MailEngine.messages.categories.length >= 0
                            ? [{ name: qsTr("No category"), color: "" }].concat(CalendarEngine.categories()) : []
                        model: choices
                        textRole: "name"
                        currentIndex: Math.max(0, choices.findIndex((c, i) => i > 0 && c.name === editor.category))
                        onActivated: function (i) {
                            editor.category = i === 0 ? "" : choices[i].name;
                        }
                        Accessible.name: qsTr("Category")
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                }

                FormRow {
                    label: qsTr("Reminder and calendar")
                    UI.ComboBox {
                        implicitWidth: 200
                        readonly property var choices: [
                            { value: -1, text: qsTr("No reminder") },
                            { value: 0, text: qsTr("When it starts") },
                            { value: 5, text: qsTr("5 minutes before") },
                            { value: 15, text: qsTr("15 minutes before") },
                            { value: 30, text: qsTr("30 minutes before") },
                            { value: 60, text: qsTr("1 hour before") },
                            { value: 120, text: qsTr("2 hours before") },
                            { value: 1440, text: qsTr("1 day before") },
                            { value: 10080, text: qsTr("1 week before") }
                        ]
                        model: choices
                        currentIndex: Math.max(0, choices.findIndex(c => c.value === editor.reminder))
                        onActivated: function (i) {
                            editor.reminder = choices[i].value;
                        }
                    }
                    UI.ComboBox {
                        id: calendarBox
                        implicitWidth: 220
                        readonly property var choices: CalendarEngine.calendars.filter(c => !c.readOnly).map(c => ({ value: c.uid, text: c.name + (c.groupUid ? "  ·  " + c.group : ""), color: c.color }))
                        model: choices
                        currentIndex: Math.max(0, choices.findIndex(c => c.value === editor.calendarUid))
                        onActivated: function (i) {
                            editor.calendarUid = choices[i].value;
                        }
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                }

                FormRow {
                    label: qsTr("Attachments")
                    visible: editor.attachments.length > 0
                    Flow {
                        Layout.fillWidth: true
                        spacing: 8
                        Repeater {
                            model: editor.attachments
                            delegate: Rectangle {
                                id: chip
                                required property var modelData
                                required property int index
                                implicitWidth: chipRow.implicitWidth + 20
                                implicitHeight: 32
                                radius: UI.Style.radiusXs
                                color: chipMouse.pressed ? UI.Style.surfacePressed : chipMouse.containsMouse ? UI.Style.surfaceHover : UI.Style.surfaceControl
                                border.width: chipMouse.activeFocus ? 2 : 1
                                border.color: chipMouse.activeFocus ? UI.Style.accent : UI.Style.borderField
                                RowLayout {
                                    id: chipRow
                                    anchors.verticalCenter: parent.verticalCenter
                                    x: 10
                                    spacing: 8
                                    MailIcon {
                                        name: "file"
                                        size: 14
                                        color: UI.Style.iconMuted
                                    }
                                    UI.Label {
                                        text: chip.modelData.name
                                        size: 12.5
                                        elide: Text.ElideMiddle
                                        Layout.maximumWidth: 220
                                    }
                                    UI.IconButton {
                                        iconName: "close"
                                        tip: qsTr("Remove")
                                        implicitWidth: 22
                                        implicitHeight: 22
                                        onClicked: editor.attachments = editor.attachments.filter((a, i) => i !== chip.index)
                                    }
                                }
                                MouseArea {
                                    id: chipMouse
                                    anchors.fill: parent
                                    anchors.rightMargin: 30
                                    hoverEnabled: true
                                    activeFocusOnTab: true
                                    cursorShape: Qt.PointingHandCursor
                                    Accessible.role: Accessible.Button
                                    Accessible.name: qsTr("Open %1").arg(chip.modelData.name)
                                    function openIt() {
                                        if (chip.modelData.url) {
                                            Qt.openUrlExternally(chip.modelData.url);
                                        } else if (editor.original.key) {
                                            CalendarEngine.openAttachment(editor.original.key, chip.modelData.index);
                                        }
                                    }
                                    onClicked: openIt()
                                    Keys.onReturnPressed: openIt()
                                    Keys.onSpacePressed: openIt()
                                }
                            }
                        }
                    }
                }

                FormRow {
                    label: qsTr("Notes")
                    Layout.fillHeight: true
                    QQC.ScrollView {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumHeight: 90
                        WritingBox {
                            id: notes
                            wrapMode: TextEdit.Wrap
                            color: UI.Style.ink
                            font.family: UI.Style.fontFamily
                            font.letterSpacing: UI.Style.tracking(UI.Style.px(13))
                            font.pixelSize: UI.Style.px(13)
                            placeholderText: qsTr("Add notes")
                            placeholderTextColor: UI.Style.inkPlaceholder
                            padding: 12
                            background: Rectangle {
                                radius: UI.Style.radiusXs
                                color: UI.Style.surfaceSunken
                                border.width: 1
                                border.color: notes.activeFocus ? UI.Style.accent : UI.Style.borderField
                            }
                            Keys.onPressed: event => {
                                if (notesMenu.isMenuKey(event)) {
                                    notesMenu.openAtCaret();
                                    event.accepted = true;
                                }
                            }

                            UI.TextMenu {
                                id: notesMenu
                            }
                        }
                    }
                }
            }

            Rectangle {
                Layout.fillHeight: true
                implicitWidth: 1
                color: UI.Style.borderSubtle
            }

            // The day, with this event drawn among the others.
            ColumnLayout {
                Layout.preferredWidth: 300
                Layout.fillHeight: true
                Layout.margins: 12
                spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    UI.IconButton {
                        iconName: "chevron-left"
                        tip: qsTr("Previous day")
                        onClicked: editor.shownDay = new Date(editor.shownDay.getFullYear(), editor.shownDay.getMonth(), editor.shownDay.getDate() - 1)
                    }
                    UI.Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: Formats.weekdayAndDay(editor.shownDay)
                        size: 13
                        font.weight: UI.Style.weightSemiBold
                    }
                    UI.IconButton {
                        iconName: "chevron-right"
                        tip: qsTr("Next day")
                        onClicked: editor.shownDay = new Date(editor.shownDay.getFullYear(), editor.shownDay.getMonth(), editor.shownDay.getDate() + 1)
                    }
                }

                // A clash, or none.
                Rectangle {
                    id: clashBar
                    readonly property bool sameDay: editor.shownDay.toDateString() === editor.startTime.toDateString()
                    readonly property var clashes: {
                        if (!sameDay || editor.allDay) {
                            return [];
                        }
                        const s = editor.minutesOf(editor.startTime);
                        const e = s + (editor.endTime - editor.startTime) / 60000;
                        return editor.dayEvents.filter(x => !x.allDay && x.busy && x.startMinute < e && x.endMinute > s);
                    }
                    visible: sameDay && !editor.allDay
                    Layout.fillWidth: true
                    implicitHeight: 32
                    radius: UI.Style.radiusXs
                    color: clashes.length > 0 ? UI.Style.warningSoft : UI.Style.successSoft
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 8
                        MailIcon {
                            name: clashBar.clashes.length > 0 ? "clock" : "check"
                            size: 14
                            color: clashBar.clashes.length > 0 ? UI.Style.warning : UI.Style.success
                        }
                        UI.Label {
                            Layout.fillWidth: true
                            text: clashBar.clashes.length > 0 ? qsTr("Overlaps %1").arg(clashBar.clashes[0].title) : qsTr("You're free at this time")
                            size: 12
                            elide: Text.ElideRight
                        }
                    }
                }

                Flickable {
                    id: dayHours
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    readonly property real hour: 50
                    contentHeight: 24 * hour
                    contentY: Math.max(0, Math.min(contentHeight - height, (editor.allDay ? 8 : editor.startTime.getHours() - 1) * hour))
                    boundsBehavior: Flickable.StopAtBounds

                    Repeater {
                        model: 24
                        delegate: Item {
                            required property int index
                            y: index * dayHours.hour
                            width: dayHours.width
                            height: dayHours.hour
                            UI.Label {
                                width: 40
                                y: -6
                                visible: index > 0
                                text: Formats.hour(index)
                                size: 11
                                color: UI.Style.inkSubtle
                            }
                            Rectangle {
                                x: 46
                                width: parent.width - 46
                                height: 1
                                color: UI.Style.borderSubtle
                            }
                        }
                    }
                    Repeater {
                        model: editor.dayEvents.filter(e => !e.allDay)
                        delegate: Rectangle {
                            required property var modelData
                            x: 50
                            y: modelData.startMinute / 60 * dayHours.hour + 1
                            width: dayHours.width - 54
                            height: Math.max(18, (modelData.endMinute - modelData.startMinute) / 60 * dayHours.hour - 3)
                            radius: 4
                            color: Qt.rgba(Qt.color(modelData.color).r, Qt.color(modelData.color).g, Qt.color(modelData.color).b, 0.36)
                            clip: true
                            Rectangle {
                                width: 3
                                height: parent.height
                                color: modelData.color
                            }
                            Column {
                                x: 9
                                y: 3
                                UI.Label {
                                    text: modelData.title
                                    size: 12
                                    font.weight: UI.Style.weightSemiBold
                                }
                                UI.Label {
                                    text: modelData.rangeText
                                    size: 11
                                    color: UI.Style.inkMuted
                                }
                            }
                        }
                    }
                    // This event, dashed.
                    Rectangle {
                        visible: clashBar.sameDay && !editor.allDay
                        x: 50
                        y: editor.minutesOf(editor.startTime) / 60 * dayHours.hour + 1
                        width: dayHours.width - 54
                        height: Math.max(18, (editor.endTime - editor.startTime) / 3600000 * dayHours.hour - 3)
                        radius: 4
                        color: UI.Style.accentSoft
                        border.width: 1.5
                        border.color: UI.Style.accent
                        Column {
                            x: 9
                            y: 3
                            UI.Label {
                                text: title.text.length > 0 ? title.text : qsTr("New event")
                                size: 12
                                font.weight: UI.Style.weightSemiBold
                            }
                            UI.Label {
                                text: qsTr("%1 to %2").arg(Formats.time(editor.startTime)).arg(Formats.time(editor.endTime))
                                size: 11
                                color: UI.Style.inkMuted
                            }
                        }
                    }
                }
            }
        }
    }

    UI.Menu {
        id: repeatMenu
        entries: repeatBox.choices.map(c => ({ text: c.text, checked: c.value === editor.repeat, run: () => { editor.repeat = c.value; } }))
    }
    UI.Menu {
        id: seriesMenu
        entries: [
            { text: qsTr("Save this one only"), run: () => editor.save(false) },
            { text: qsTr("Save the whole series"), run: () => editor.save(true) }
        ]
    }

    Shortcut {
        sequence: "Ctrl+S"
        enabled: editor.visible
        onActivated: editor.save(true)
    }
    Shortcut {
        sequence: "Escape"
        enabled: editor.visible
        onActivated: editor.closed()
    }
}
