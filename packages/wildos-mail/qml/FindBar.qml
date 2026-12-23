import QtQuick
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI

// Finds words in the open message: a field, how many places have them, and
// a way to step through those. In a conversation it goes through every
// message unfolded, from the top down.
Rectangle {
    id: bar

    // A function giving the messages on show, [{ view: HtmlView, top }].
    property var places: () => []
    // How far down the pane is scrolled.
    property real scrolled: 0
    property bool opened: false
    readonly property string words: opened ? field.text : ""
    readonly property int total: {
        let n = 0;
        for (const p of places()) {
            n += p.view.findCount;
        }
        return n;
    }
    // Which one is picked out, counted through all the messages.
    property int at: -1
    // Typing on finds the nearest from here, not from wherever the last
    // letter typed led.
    property real from: 0

    readonly property color colour: Qt.alpha(UI.Style.warning, UI.Style.dark ? 0.32 : 0.22)
    readonly property color currentColour: UI.Style.accent
    readonly property color currentInk: UI.Style.textOnAccent

    signal reveal(real y, real height)
    signal closed()

    function open(chosen) {
        from = scrolled;
        opened = true;
        if (chosen.length > 0) {
            field.text = chosen;
        }
        field.forceActiveFocus(Qt.ShortcutFocusReason);
        field.selectAll();
        settle(true);
    }
    function close() {
        opened = false;
        at = -1;
    }
    // Picks the first one from there on. When it is the message that
    // changed, not the words, the one picked out stays if it can, and the
    // pane stays where the person has scrolled it.
    function settle(typed) {
        if (!opened) {
            return;
        }
        const now = typed ? null : where();
        if (now && Math.abs(now.y - from) < 1) {
            pick(at, false);
            return;
        }
        let n = 0;
        let found = total > 0 ? 0 : -1;
        search: for (const p of places()) {
            for (let i = 0; i < p.view.findCount; ++i, ++n) {
                if (p.top + p.view.findRect(i).y >= from) {
                    found = n;
                    break search;
                }
            }
        }
        pick(found, typed);
    }
    function step(by) {
        if (total === 0) {
            field.forceActiveFocus(Qt.ShortcutFocusReason);
            return;
        }
        pick(((at < 0 && by < 0 ? 0 : at) + by + total) % total, true);
        const place = where();
        if (place) {
            from = place.y;
        }
    }
    function where() {
        let n = at;
        for (const p of places()) {
            if (n >= 0 && n < p.view.findCount) {
                const r = p.view.findRect(n);
                return { y: p.top + r.y, height: r.height };
            }
            n -= p.view.findCount;
        }
        return null;
    }
    function pick(which, show) {
        at = which;
        let n = which;
        for (const p of places()) {
            p.view.findCurrent = n >= 0 && n < p.view.findCount ? n : -1;
            n -= p.view.findCount;
        }
        const place = where();
        if (show && place) {
            reveal(place.y, place.height);
        }
    }
    // Once every message has looked for the new words.
    property bool typed: false
    function look() {
        const fresh = typed;
        typed = false;
        settle(fresh);
    }
    onWordsChanged: {
        typed = true;
        Qt.callLater(look);
    }
    onTotalChanged: Qt.callLater(look)

    visible: opened
    width: Math.min(340, parent.width - 36)
    height: 44
    radius: UI.Style.radiusSm
    color: UI.Style.windowOpaque
    border.width: 1
    border.color: UI.Style.borderMenu

    Accessible.role: Accessible.ToolBar
    Accessible.name: qsTr("Find in this message")

    // Nothing under the bar takes a click meant for it.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        hoverEnabled: true
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 6
        anchors.rightMargin: 6
        spacing: 2

        UI.TextField {
            id: field
            Layout.fillWidth: true
            implicitHeight: 32
            placeholderText: qsTr("Find in this message")
            escapeClears: false
            Keys.onReturnPressed: event => bar.step(event.modifiers & Qt.ShiftModifier ? -1 : 1)
            Keys.onEnterPressed: event => bar.step(event.modifiers & Qt.ShiftModifier ? -1 : 1)
            Keys.onEscapePressed: bar.closed()
        }
        UI.Label {
            id: count
            Layout.leftMargin: 6
            Layout.rightMargin: 4
            visible: field.text.length > 0
            size: 12
            color: UI.Style.inkMuted
            text: bar.total === 0 ? qsTr("Nothing found") : qsTr("%1 of %2").arg(bar.at + 1).arg(bar.total)
            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }
        UI.IconButton {
            implicitWidth: 30
            implicitHeight: 30
            iconSize: 14
            enabled: bar.total > 0
            iconName: "chevron-up"
            tip: qsTr("Previous")
            onClicked: bar.step(-1)
        }
        UI.IconButton {
            implicitWidth: 30
            implicitHeight: 30
            iconSize: 14
            enabled: bar.total > 0
            iconName: "chevron-down"
            tip: qsTr("Next")
            onClicked: bar.step(1)
        }
        UI.IconButton {
            implicitWidth: 30
            implicitHeight: 30
            iconSize: 13
            iconName: "close"
            tip: qsTr("Close")
            onClicked: bar.closed()
        }
    }
}
