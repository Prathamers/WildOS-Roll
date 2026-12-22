import QtQuick
import QtQuick.Layouts
import WildOS.UI as UI
import WildOS.SystemDialogs.Backend

// The permission prompt (DialogPermission.dc): "Wild OS security" over a
// 20px question, the asking app with its verified state and what it wants
// in one line, the password, "Show more details", and Yes and No side by
// side with Yes first, as Windows' prompt has them. 500 wide, radius 16,
// 22 / 24 padding, 16 apart; the footer 14 / 24 with a hairline above.
//
// For a person without a password there is no box, and Yes alone approves.
// So the keyboard starts on No, as in Windows' prompt, Enter there means No,
// and Yes takes nothing for a moment after the prompt or the person changes:
// a key or a click meant for the window underneath must not approve anything.
Item {
    id: card

    property bool detailsShown: false

    readonly property var who: Agent.people[Agent.person] || ({ text: "", value: "" })
    readonly property bool waiting: Agent.waitSeconds > 0

    function takeFocus() {
        if (Agent.withoutPassword) {
            // As Tab does, so the ring shows where the keyboard is.
            no.forceActiveFocus(Qt.TabFocusReason);
        } else {
            password.forceActiveFocus();
        }
    }

    // Known a moment after the prompt opens, or after another person is
    // picked.
    readonly property bool withoutPassword: Agent.withoutPassword
    onWithoutPasswordChanged: {
        password.text = "";
        settle();
        takeFocus();
    }

    // Yes without a password works only once this is true.
    property bool settled: false
    function settle() {
        settled = false;
        settleTimer.restart();
    }

    Timer {
        id: settleTimer
        interval: 800
        running: true
        onTriggered: card.settled = true
    }

    // An empty password is a fingerprint, for a person with one enrolled
    // (see Agent::fingerprint), unless the reader is already listening, or
    // a security key for a person who added one.
    readonly property bool canSubmit: Agent.withoutPassword ? card.settled
        : (password.text.length > 0 || Agent.passwordUnknown || (Agent.fingerprint && !Agent.listening) || Agent.securityKey) && !card.waiting

    function submit() {
        if (card.canSubmit && !Agent.busy) {
            Agent.submit(Agent.withoutPassword ? "" : password.text);
        }
    }

    width: 500
    implicitHeight: column.implicitHeight

    // From the password box too, which handles it itself.
    Keys.onEscapePressed: Agent.cancel()

    Connections {
        target: Agent
        // A new request, or another try after a wrong password: the field
        // starts empty.
        function onSerialChanged() {
            password.text = "";
            card.detailsShown = false;
            card.settle();
        }
        function onStateChanged() {
            if (!Agent.busy && Agent.error.length > 0) {
                password.selectAll();
                card.takeFocus();
            }
        }
    }

    UI.BoxShadow {
        anchors.fill: parent
        radius: 16
        surfaceColor: UI.Style.glassDialog
        borderWidth: 1
        borderColor: UI.Style.borderGlass
        color: UI.Style.shadowFlyout
        verticalOffset: 30
        blur: 1.0
        blurMax: 64
    }

    ColumnLayout {
        id: column
        width: parent.width
        spacing: 0

        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: 24
            Layout.topMargin: 22
            Layout.bottomMargin: 22
            spacing: 16

            Row {
                spacing: 10

                UI.Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    name: "shield"
                    size: 18
                    color: UI.Style.accentText
                }

                UI.Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Wild OS security")
                    size: 13
                    color: UI.Style.accentText
                }
            }

            UI.Label {
                Layout.fillWidth: true
                text: Agent.appName.length > 0 ? qsTr("Allow %1 to make changes to this computer?").arg(Agent.appName) : qsTr("Allow this app to make changes to this computer?")
                size: 20
                font.weight: UI.Style.weightSemiBold
                lineHeightMode: Text.FixedHeight
                lineHeight: Math.round(UI.Style.px(20) * 1.3)
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                Accessible.role: Accessible.Heading
            }

            Rectangle {
                Layout.fillWidth: true
                implicitHeight: appRow.implicitHeight + 28
                radius: UI.Style.radiusMd
                color: UI.Style.surfaceRaised

                RowLayout {
                    id: appRow
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 14

                    AppPicture {
                        Layout.alignment: Qt.AlignTop
                        iconName: Agent.iconName
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3

                        UI.Label {
                            Layout.fillWidth: true
                            text: Agent.appName.length > 0 ? Agent.appName : qsTr("An app")
                            size: 14
                            font.weight: UI.Style.weightSemiBold
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            UI.Icon {
                                Layout.alignment: Qt.AlignTop
                                Layout.topMargin: 2
                                visible: Agent.trust !== "checking"
                                name: Agent.trust === "verified" ? "check" : "warning"
                                size: 12
                                strokeWidth: Agent.trust === "verified" ? 2.6 : 2.2
                                color: Agent.trust === "verified" ? UI.Style.success : UI.Style.warning
                            }

                            UI.Spinner {
                                visible: Agent.trust === "checking"
                                size: 12
                            }

                            UI.Label {
                                Layout.fillWidth: true
                                text: Agent.trust === "verified" ? qsTr("Verified: part of Wild OS")
                                    : Agent.trust === "unverified" ? qsTr("Not verified. %1").arg(Agent.why)
                                    : qsTr("Checking where it comes from")
                                size: 12
                                color: Agent.trust === "unverified" ? UI.Style.warning : UI.Style.inkAlpha(0.78, 0.72)
                                wrapMode: Text.Wrap
                                elide: Text.ElideNone
                            }
                        }

                        UI.Label {
                            Layout.fillWidth: true
                            text: Agent.purpose
                            size: 12
                            color: UI.Style.inkMuted
                            wrapMode: Text.Wrap
                            elide: Text.ElideNone
                        }
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: Agent.people.length > 1
                spacing: 6

                UI.Label {
                    text: qsTr("Administrator")
                    size: 13
                    font.weight: UI.Style.weightMedium
                }

                UI.ComboBox {
                    Layout.fillWidth: true
                    model: Agent.people
                    currentIndex: Agent.person
                    Accessible.name: qsTr("Administrator")
                    onActivated: index => Agent.choose(index)
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6

                UI.Label {
                    Layout.fillWidth: true
                    visible: Agent.withoutPassword
                    text: Agent.forSelf ? qsTr("Your account has no password, so selecting Yes is all it takes.")
                        : qsTr("%1 has no password, so selecting Yes is all it takes.").arg(card.who.text)
                    size: 13
                    color: UI.Style.inkStatus
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }

                UI.Label {
                    id: passwordLabel
                    visible: !Agent.withoutPassword
                    text: Agent.pin
                        ? (Agent.forSelf ? qsTr("Your password or PIN (%1)").arg(card.who.text)
                           : Agent.people.length > 1 ? qsTr("Password or PIN for %1").arg(card.who.text)
                           : qsTr("Administrator password or PIN (%1)").arg(card.who.text))
                        : Agent.forSelf ? qsTr("Your password (%1)").arg(card.who.text)
                        : Agent.people.length > 1 ? qsTr("Password for %1").arg(card.who.text)
                        : qsTr("Administrator password (%1)").arg(card.who.text)
                    size: 13
                    font.weight: UI.Style.weightMedium
                }

                UI.TextField {
                    id: password
                    UI.NoPaste {}
                    Layout.fillWidth: true
                    visible: !Agent.withoutPassword
                    implicitHeight: 40
                    // Readable only while the eye is held down, as on
                    // Windows. Meanwhile it cannot be copied, by key or
                    // from the menu.
                    echoMode: reveal.visible && reveal.pressed ? TextInput.Normal : TextInput.Password
                    textMenu: echoMode === TextInput.Password
                    trailing: UI.IconButton {
                        id: reveal
                        visible: password.text.length > 0 && !Agent.busy
                        width: 28
                        height: 28
                        radius: UI.Style.radiusXs
                        iconName: "eye"
                        iconSize: 15
                        tip: qsTr("Show password")
                        focusPolicy: Qt.NoFocus
                    }
                    enabled: !card.waiting
                    readOnly: Agent.busy
                    error: Agent.error.length > 0
                    Accessible.name: passwordLabel.text
                    // An empty box and Enter could be a key meant for
                    // another window; with nobody to say whether there is a
                    // password, only Yes itself sends one.
                    onAccepted: {
                        if (text.length > 0 || !Agent.passwordUnknown) {
                            card.submit();
                        }
                    }
                    onTextChanged: {
                        if (text.length > 0) {
                            Agent.typing();
                        }
                    }
                    Keys.onEscapePressed: Agent.cancel()
                    Keys.onPressed: event => {
                        if (echoMode !== TextInput.Password && (event.matches(StandardKey.Copy) || event.matches(StandardKey.Cut))) {
                            event.accepted = true;
                        }
                    }

                    // A click in shown text would put a selection where a
                    // middle click pastes from.
                    MouseArea {
                        width: parent.width - parent.rightPadding
                        height: parent.height
                        visible: password.echoMode !== TextInput.Password
                        acceptedButtons: Qt.AllButtons
                    }
                }

                UI.Label {
                    Layout.fillWidth: true
                    visible: Agent.error.length > 0 || card.waiting
                    text: card.waiting
                        ? (Agent.waitSeconds === 1 ? qsTr("Too many wrong tries. Try again in 1 second.") : qsTr("Too many wrong tries. Try again in %1 seconds.").arg(Agent.waitSeconds))
                        : Agent.error
                    size: 12
                    color: UI.Style.danger
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    Accessible.role: Accessible.AlertMessage
                }

                UI.Label {
                    Layout.fillWidth: true
                    visible: text.length > 0 && Agent.error.length === 0 && !card.waiting
                    text: Agent.info.length > 0 ? Agent.info
                        : Agent.fingerprint && !Agent.busy && !Agent.listening ? qsTr("Or leave it empty and select Yes, then touch the fingerprint reader.")
                        : Agent.securityKey && !Agent.busy ? qsTr("Or plug in your security key, leave this empty and select Yes.")
                        : ""
                    size: 12
                    color: UI.Style.inkMuted
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }

            UI.LinkButton {
                Layout.leftMargin: -4
                text: card.detailsShown ? qsTr("Hide details") : qsTr("Show more details")
                onClicked: card.detailsShown = !card.detailsShown
            }

            GridLayout {
                Layout.fillWidth: true
                visible: card.detailsShown
                columns: 2
                columnSpacing: 12
                rowSpacing: 6

                Repeater {
                    model: card.detailsShown ? Agent.details : []

                    delegate: Item {
                        id: entry
                        required property var modelData
                        required property int index
                        Layout.columnSpan: 2
                        Layout.fillWidth: true
                        implicitHeight: entryRow.implicitHeight

                        RowLayout {
                            id: entryRow
                            width: parent.width
                            spacing: 12

                            UI.Label {
                                Layout.preferredWidth: 76
                                Layout.alignment: Qt.AlignTop
                                text: entry.modelData.label
                                size: 12
                                color: UI.Style.inkMuted
                            }

                            TextEdit {
                                Layout.fillWidth: true
                                text: entry.modelData.value
                                readOnly: true
                                selectByMouse: true
                                wrapMode: TextEdit.WrapAnywhere
                                color: UI.Style.ink
                                selectionColor: UI.Style.textSelection
                                selectedTextColor: UI.Style.ink
                                font.family: UI.Style.fontFamily
                                font.letterSpacing: UI.Style.tracking(UI.Style.px(12))
                                font.pixelSize: UI.Style.px(12)
                                Keys.onPressed: event => {
                                    if (valueMenu.isMenuKey(event)) {
                                        valueMenu.openAtCaret();
                                        event.accepted = true;
                                    }
                                }

                                UI.TextMenu {
                                    id: valueMenu
                                }
                            }
                        }
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: UI.Style.divider
        }

        GridLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            Layout.topMargin: 14
            Layout.bottomMargin: 14
            columns: 2
            columnSpacing: 10
            uniformCellWidths: true

            UI.Button {
                Layout.fillWidth: true
                implicitHeight: 40
                kind: "primary"
                text: qsTr("Yes")
                busy: Agent.busy
                enabled: card.canSubmit
                onClicked: card.submit()
            }

            UI.Button {
                id: no
                Layout.fillWidth: true
                implicitHeight: 40
                text: qsTr("No")
                onClicked: Agent.cancel()
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
            }
        }
    }
}
