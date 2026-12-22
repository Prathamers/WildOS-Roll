import QtQuick
import QtQuick.Layouts
import WildOS.Settings
import WildOS.UI as UI

// Fix a problem, after Windows 11's troubleshooters: pick what isn't
// working, watch each check, read what was found, press Fix where there is
// one. Every check really looks at this PC, all of them run again after a
// fix, and when that leaves the problem there it says so and opens Report a
// problem with the area chosen. The checks are in qml/troubleshoot.
PageScroll {
    id: page

    property var problem: null
    // One level in while a problem is open, so Back returns to the list.
    readonly property int depth: problem ? 2 : 1

    readonly property var topic: loader.item
    readonly property bool confirmed: topic !== null && topic.confirmed === "yes"
    readonly property bool denied: topic !== null && topic.confirmed === "no"

    function back() {
        if (!problem) {
            return false;
        }
        close();
        return true;
    }

    function close() {
        engine.stop();
        problem = null;
        loader.sourceComponent = null;
    }

    function choose(id) {
        close();
        problem = Problems.find(id);
        if (!problem) {
            return;
        }
        const component = Qt.createComponent("WildOS.Settings", problem.component);
        if (component.status !== Component.Ready) {
            console.warn(component.errorString());
            problem = null;
            return;
        }
        loader.sourceComponent = component;
        engine.begin();
    }

    function follow(link) {
        if (link.topic) {
            choose(link.topic);
        } else if (link.url) {
            Qt.openUrlExternally(link.url);
        } else {
            Navigator.open(link.page);
        }
    }

    function takeRequest() {
        if (Navigator.request.startsWith("fix:")) {
            const id = Navigator.request.slice(4);
            Navigator.request = "";
            choose(id);
        }
    }

    Component.onCompleted: takeRequest()

    Connections {
        target: Navigator
        function onRequestChanged() {
            page.takeRequest();
        }
    }

    Loader {
        id: loader
        visible: false
    }

    Troubleshooter {
        id: engine
        topic: loader.item
    }

    UI.Label {
        Layout.fillWidth: true
        visible: page.problem === null
        text: qsTr("Wild OS looks for the cause, says what it found and asks before it changes anything.")
        color: UI.Style.inkMuted
        wrapMode: Text.Wrap
        elide: Text.ElideNone
    }

    UI.Card {
        Layout.fillWidth: true
        visible: page.problem === null

        Column {
            width: parent.width

            Repeater {
                model: Problems.all

                UI.SettingRow {
                    required property var modelData
                    iconName: modelData.icon
                    title: modelData.title
                    description: modelData.description
                    chevron: true
                    onClicked: page.choose(modelData.id)
                }
            }
        }
    }

    StatusCard {
        id: headline
        visible: page.problem !== null
        flat: true
        iconCircle: 56
        iconSize: 28
        iconName: engine.state === "clear" ? (page.denied ? "question" : "checkmark") : page.problem ? page.problem.icon : ""
        iconStroke: engine.state === "clear" && !page.denied ? 2.6 : 2.2
        tone: engine.state === "clear" ? (page.denied ? "warning" : "success") : engine.state === "found" ? "warning" : "accent"
        customIcon: engine.working ? spinner : null
        title: {
            switch (engine.state) {
            case "checking":
                return qsTr("Checking");
            case "fixing":
                return qsTr("Fixing");
            case "found":
                return Object.keys(engine.stuck).length > 0 ? qsTr("That didn't fix it") : qsTr("Found the likely cause");
            default:
                return page.confirmed ? page.topic.confirmedText : engine.solved ? qsTr("That fixed it") : qsTr("No problems found");
            }
        }
        description: {
            switch (engine.state) {
            case "checking":
                return engine.rows.length > 0 ? engine.rows[engine.rows.length - 1].label : "";
            case "clear":
                return page.confirmed || !page.topic ? "" : page.topic.clearText;
            default:
                return page.problem ? page.problem.title : "";
            }
        }

        Component {
            id: spinner
            UI.Spinner {
                size: 28
                color: headline.iconColor
            }
        }

        UI.Button {
            visible: !engine.working
            text: qsTr("Check again")
            onClicked: engine.begin()
        }
    }

    Repeater {
        model: engine.state === "found" || engine.state === "clear" ? engine.findings : []

        StatusCard {
            id: card
            required property var modelData
            readonly property bool stuck: engine.stuck[modelData.id] === true
            flat: true
            iconCircle: 40
            iconSize: 20
            titleSize: 15
            tone: modelData.info ? "accent" : "warning"
            iconName: modelData.icon || "warning"
            title: modelData.title
            description: modelData.text

            UI.Button {
                visible: card.modelData.link !== undefined
                text: card.modelData.link ? card.modelData.link.text : ""
                onClicked: page.follow(card.modelData.link)
            }

            UI.Button {
                visible: card.modelData.fix !== undefined
                text: card.stuck ? qsTr("Try again") : qsTr("Fix")
                kind: card.stuck ? "secondary" : "primary"
                onClicked: engine.fix(card.modelData)
            }
        }
    }

    Loader {
        Layout.fillWidth: true
        active: engine.state === "clear" && page.topic !== null && page.topic.confirm !== null
        visible: active
        sourceComponent: active ? page.topic.confirm : null
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: page.problem !== null && engine.rows.length > 0
        spacing: 10

        SectionTitle {
            text: qsTr("What was checked")
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                Repeater {
                    model: engine.rows

                    UI.SettingRow {
                        id: row
                        required property var modelData
                        title: modelData.label
                        status: modelData.note
                        minHeight: 44

                        leading: Item {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 20
                            height: 20

                            UI.Spinner {
                                anchors.centerIn: parent
                                visible: row.modelData.state === "checking"
                            }

                            UI.Icon {
                                anchors.centerIn: parent
                                visible: row.modelData.state !== "checking"
                                name: row.modelData.state === "ok" ? "check" : row.modelData.state === "info" ? "info" : "warning"
                                size: 18
                                color: row.modelData.state === "ok" ? UI.Style.success : row.modelData.state === "info" ? UI.Style.accent : UI.Style.warning
                            }
                        }
                    }
                }
            }
        }
    }

    UI.Card {
        Layout.fillWidth: true
        visible: !engine.working

        UI.SettingRow {
            width: parent.width
            iconName: "chat"
            title: page.problem ? qsTr("Report a problem") : qsTr("Something else")
            description: page.problem ? qsTr("Still not working? The right part is already chosen, and personal details are removed.") : qsTr("Report a problem")
            external: true
            onClicked: Qt.openUrlExternally("wildos-report:" + (page.problem ? page.problem.part : "other"))
        }
    }
}
