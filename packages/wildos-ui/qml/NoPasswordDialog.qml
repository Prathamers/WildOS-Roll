import QtQuick
import QtQuick.Templates as T

// The warning before an account goes without a password: first boot setup,
// Settings > Accounts > Sign-in options, and adding an account in Settings.
// One dialog, so the three say the same thing.
//
// The way back is the main button and has the keyboard. The one that goes
// ahead names what it does, is never the default and never answers Enter,
// and waits a moment, so a double click on whatever opened the dialog can't
// land on it. It still takes Tab and Space, for people without a pointer.
//
// `saferText` is where automatic sign-in is offered, in the words of the
// place that shows this; empty where it is not.
Dialog {
    id: control

    property string saferText
    property string keepText: qsTr("Use a password")
    property string goText: qsTr("Go without a password")
    property bool busy: false
    signal confirmed()

    severity: "warning"
    // A question put to the person, not something that happened.
    keepInHistory: false
    closePolicy: busy ? T.Popup.NoAutoClose : T.Popup.CloseOnEscape
    title: qsTr("No password is very insecure")
    text: qsTr("This is not recommended. Anyone who can touch this PC can open everything on it, and a bad app could take full control without asking.")
        + (saferText.length > 0 ? "\n\n" + saferText : "")

    onOpened: {
        settle.restart();
        keepButton.forceActiveFocus(Qt.PopupFocusReason);
    }
    onAboutToShow: goButton.settled = false

    Timer {
        id: settle
        interval: 800
        onTriggered: goButton.settled = true
    }

    buttons: [
        Button {
            id: keepButton
            kind: "primary"
            text: control.keepText
            enabled: !control.busy
            onClicked: control.close()
        },
        Button {
            id: goButton

            property bool settled: false

            danger: true
            // Alt and a letter would be a second way to press it by accident.
            accessKeys: false
            text: control.goText
            enabled: settled && !control.busy
            busy: control.busy
            onClicked: control.confirmed()
            Keys.onReturnPressed: event => event.accepted = true
            Keys.onEnterPressed: event => event.accepted = true
        }
    ]
}
