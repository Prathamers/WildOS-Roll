pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import WildOS.UI as UI
import org.kde.plasma.networkmanagement as PlasmaNM
import org.kde.plasma.plasma5support as P5Support
import org.wildos.shell as WildOS

// Wi-Fi networks, with the cable ports above them, opened from the Wi-Fi
// tile's chevron. The design has no other Wi-Fi screen, so this is where
// people choose and join a network.
FocusScope {
    id: page

    required property var quick
    readonly property var network: quick.network

    // The open network, by name: the list re-sorts as signals change and as
    // a connection is tried again, which moved the buttons to another row (#506).
    property string openNetwork: ""
    onOpenNetworkChanged: {
        if (openNetwork.length > 0) {
            wiredRows.close();
        }
    }
    property string failure: ""
    // "Join a hidden network": a network that does not announce its name.
    property bool joiningHidden: false
    property bool joinBusy: false

    // Quoted for the shell: anything typed stays one argument.
    function quoted(text: string): string {
        return "'" + text.replace(/'/g, "'\\''") + "'";
    }

    function joinHidden(): void {
        joinBusy = true;
        failure = "";
        // NetworkManager probes for the name itself when told it is hidden.
        const password = hiddenPassword.text.length > 0 ? " password " + quoted(hiddenPassword.text) : "";
        joiner.connectSource("nmcli device wifi connect " + quoted(hiddenName.text) + password + " hidden yes");
    }

    P5Support.DataSource {
        id: joiner
        engine: "executable"
        onNewData: (source, data) => {
            disconnectSource(source);
            page.joinBusy = false;
            if (data["exit code"] === 0) {
                page.joiningHidden = false;
                hiddenName.text = "";
                hiddenPassword.text = "";
            } else {
                page.failure = qsTr("Couldn't join that network. Check its name and password, and that it's in range.");
                failureTimer.restart();
            }
        }
    }

    signal back()

    function focusFirst(): void {
        header.backButton.forceActiveFocus(Qt.TabFocusReason);
    }

    // NetworkManager only lists what it has seen lately, so look again every
    // ten seconds while the page is open, as the stock applet does.
    Timer {
        interval: 10000
        repeat: true
        triggeredOnStart: true
        running: page.visible && page.network !== null && page.network.wifiEnabled
        onTriggered: page.network.requestScan()
    }

    Timer {
        id: failureTimer
        interval: 8000
        onTriggered: page.failure = ""
    }

    Connections {
        target: page.network
        function onActivationFailed(message) {
            // NetworkManager's own wording is technical, so say it plainly.
            page.failure = qsTr("That did not work. Check the password and try again.");
            failureTimer.restart();
        }
        function onWiredFailed(title) {
            page.failure = title;
            failureTimer.restart();
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        PageHeader {
            id: header
            Layout.fillWidth: true
            title: "Wi-Fi"
            hasSwitch: true
            switchOn: page.network !== null && page.network.wifiEnabled
            onBack: page.back()
            onSwitchToggled: page.network.setWifiEnabled(!page.network.wifiEnabled)
        }

        Banner {
            Layout.fillWidth: true
            visible: page.network !== null && page.network.portal
            text: qsTr("This network needs you to sign in.")
            actionText: qsTr("Open sign-in page")
            onAction: {
                Qt.openUrlExternally(page.network.networkCheckUrl);
                page.quick.expanded = false;
            }
        }

        AddressBanner {
            Layout.fillWidth: true
            network: page.network
            visible: needed && network.address.problem.wifi
        }

        Banner {
            Layout.fillWidth: true
            visible: page.failure.length > 0
            warning: true
            text: page.failure
        }

        WiredRows {
            id: wiredRows
            Layout.fillWidth: true
            visible: page.network !== null && page.network.wired.count > 0 && !page.joiningHidden
            network: page.network
            onOpened: page.openNetwork = ""
        }

        // A linked phone's instant hotspot, above the networks nearby: one
        // click asks the phone to share its connection and joins it, with
        // no password to type.
        WildOS.LinkedPhone {
            id: linkedPhone
        }

        ListRow {
            Layout.fillWidth: true
            visible: linkedPhone.canHotspot && page.network !== null && page.network.wifiEnabled && !page.joiningHidden
            title: linkedPhone.name
            subtitle: hotspotAsked.running ? qsTr("Asking your phone to share its connection") : qsTr("Instant hotspot, no password needed")
            icon: Component {
                UI.Icon {
                    name: "phone"
                    size: 18
                    strokeWidth: 1.9
                    color: UI.Style.iconInk
                }
            }
            onClicked: {
                linkedPhone.hotspot();
                hotspotAsked.restart();
            }

            Timer {
                id: hotspotAsked
                interval: 15000
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            ListView {
                id: list
                anchors.fill: parent
                // Room for focus rings drawn outside the rows.
                anchors.margins: -4
                leftMargin: 4
                rightMargin: 4
                topMargin: 4
                bottomMargin: 4
                clip: true
                spacing: 4
                visible: page.network !== null && page.network.wifiEnabled && count > 0 && !page.joiningHidden
                model: page.network ? page.network.wifiModel : null
                boundsBehavior: Flickable.StopAtBounds
                keyNavigationEnabled: false
                T.ScrollBar.vertical: UI.ScrollBar {}

                delegate: ListRow {
                    id: row

                    required property int index
                    required property var model

                    readonly property int connState: model.ConnectionState
                    readonly property bool saved: (model.Uuid || "").length > 0
                    readonly property int security: model.SecurityType
                    readonly property bool secured: security !== PlasmaNM.Enums.NoneSecurity
                        && security !== PlasmaNM.Enums.OWE && security !== PlasmaNM.Enums.UnknownSecurity
                    readonly property bool needsPassword: !saved && (security === PlasmaNM.Enums.StaticWep
                        || security === PlasmaNM.Enums.WpaPsk || security === PlasmaNM.Enums.Wpa2Psk
                        || security === PlasmaNM.Enums.SAE)

                    width: ListView.view.width - 8
                    title: model.ItemUniqueName
                    active: connState === PlasmaNM.Enums.Activated
                    expanded: page.openNetwork.length > 0 && page.openNetwork === title
                    subtitle: connState === PlasmaNM.Enums.Activated && page.network.address.missing
                            && page.network.address.problem.uuid === model.Uuid ? qsTr("Connected, no internet")
                        : connState === PlasmaNM.Enums.Activated ? (secured ? qsTr("Connected, secured") : qsTr("Connected"))
                        : connState === PlasmaNM.Enums.Activating ? qsTr("Connecting")
                        : connState === PlasmaNM.Enums.Deactivating ? qsTr("Disconnecting")
                        : saved ? qsTr("Saved")
                        : secured ? qsTr("Secured") : qsTr("Open")
                    icon: Component {
                        WifiGlyph {
                            bars: row.model.Signal >= 70 ? 3 : row.model.Signal >= 45 ? 2 : row.model.Signal >= 20 ? 1 : 0
                            color: UI.Style.iconInk
                            strokeWidth: 1.9
                        }
                    }

                    onClicked: {
                        page.openNetwork = expanded ? "" : title;
                        if (expanded && needsPassword) {
                            password.forceActiveFocus();
                        }
                    }
                    // Where Windows has Forget.
                    onRightClicked: page.openNetwork = title
                    onExpandedChanged: {
                        // Holding the row still while a password is typed
                        // stops the list re-sorting under the pointer.
                        page.network.setHoldUpdates(index, expanded && needsPassword && connState === PlasmaNM.Enums.Deactivated);
                        if (!expanded) {
                            password.text = "";
                        }
                    }
                    Component.onDestruction: {
                        if (expanded && page.network) {
                            page.network.setHoldUpdates(index, false);
                        }
                    }

                    function connect(): void {
                        if (saved) {
                            page.network.activate(model.ConnectionPath, model.DevicePath, model.SpecificPath);
                        } else {
                            page.network.addAndActivate(model.DevicePath, model.SpecificPath, needsPassword ? password.text : "");
                        }
                        page.failure = "";
                        page.openNetwork = "";
                    }

                    UI.TextField {
                        id: password
                        Layout.fillWidth: true
                        Layout.topMargin: 2
                        visible: row.needsPassword && row.connState === PlasmaNM.Enums.Deactivated
                        revealable: true
                        UI.NoPaste {}
                        inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                        placeholderText: qsTr("Password")
                        Accessible.name: qsTr("Password for %1").arg(row.title)
                        onAccepted: {
                            if (connectButton.enabled) {
                                row.connect();
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        UI.Button {
                            size: "small"
                            id: connectButton
                            Layout.fillWidth: true
                            visible: row.connState === PlasmaNM.Enums.Deactivated
                            kind: "primary"
                            text: qsTr("Connect")
                            // WPA needs 8 to 63 characters; WEP keys are shorter.
                            enabled: !password.visible || password.text.length >= (row.security === PlasmaNM.Enums.StaticWep ? 5 : 8)
                            onClicked: row.connect()
                        }

                        UI.Button {
                            size: "small"
                            Layout.fillWidth: true
                            visible: row.connState !== PlasmaNM.Enums.Deactivated
                            text: row.connState === PlasmaNM.Enums.Activating ? qsTr("Cancel") : qsTr("Disconnect")
                            onClicked: {
                                page.network.deactivate(row.model.ConnectionPath, row.model.DevicePath);
                                page.openNetwork = "";
                            }
                        }

                        UI.Button {
                            size: "small"
                            Layout.fillWidth: true
                            visible: row.saved
                            text: qsTr("Forget")
                            onClicked: {
                                page.network.forget(row.model.ConnectionPath);
                                page.openNetwork = "";
                            }
                        }
                    }
                }
            }

            // EmptyStates.dc: why in one line, what to do, and one button. The
            // cable ports above can leave less height than that takes, so it
            // scrolls rather than run over them and the links below (#476).
            Flickable {
                id: emptyArea
                anchors.fill: parent
                visible: !list.visible && !page.joiningHidden
                contentWidth: width
                contentHeight: Math.max(height, empty.implicitHeight)
                interactive: contentHeight > height
                clip: interactive
                boundsBehavior: Flickable.StopAtBounds
                T.ScrollBar.vertical: UI.ScrollBar {}

                Placeholder {
                    id: empty
                    anchors.centerIn: parent
                    width: Math.min(emptyArea.width - 24, 320)
                    room: emptyArea.height
                    iconPath: page.network !== null && page.network.flightMode && !page.network.wifiEnabled ? Icons.flight : Icons.wifi
                    iconFill: page.network !== null && page.network.flightMode && !page.network.wifiEnabled ? "" : Icons.wifiDot
                    heading: page.network === null ? qsTr("Wi-Fi is not available")
                        : !page.network.wifiEnabled && page.network.flightMode ? qsTr("Flight mode is on")
                        : !page.network.wifiEnabled ? qsTr("Wi-Fi is off")
                        : page.network.scanning ? qsTr("Looking for networks") : qsTr("No networks found")
                    explanation: page.network === null ? qsTr("Network management isn't running, so Wi-Fi can't be used right now.")
                        : !page.network.wifiEnabled && page.network.flightMode ? qsTr("Wireless connections are off. Turn off flight mode to use Wi-Fi.")
                        : !page.network.wifiEnabled ? qsTr("Turn it on to see networks nearby.")
                        : qsTr("Move closer to your router, or check it's switched on. You can also plug in a network cable.")
                    actionText: page.network === null ? ""
                        : !page.network.wifiEnabled && page.network.flightMode ? qsTr("Turn off flight mode")
                        : !page.network.wifiEnabled ? qsTr("Turn on Wi-Fi")
                        : qsTr("Search again")
                    busy: page.network !== null && page.network.wifiEnabled && page.network.scanning
                    onAction: {
                        if (!page.network.wifiEnabled && page.network.flightMode) {
                            page.network.setFlightMode(false);
                        } else if (!page.network.wifiEnabled) {
                            page.network.setWifiEnabled(true);
                        } else {
                            page.network.requestScan();
                        }
                    }
                }
            }

            ColumnLayout {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: page.joiningHidden
                spacing: 10

                UI.Label {
                    Layout.fillWidth: true
                    text: qsTr("Join a hidden network")
                    size: 15
                    font.weight: UI.Style.weightSemiBold
                    Accessible.role: Accessible.Heading
                }

                UI.Label {
                    Layout.fillWidth: true
                    text: qsTr("Type the network's name exactly as it was set up on the router.")
                    color: UI.Style.inkMuted
                    wrapMode: Text.WordWrap
                    elide: Text.ElideNone
                }

                UI.TextField {
                    id: hiddenName
                    Layout.fillWidth: true
                    placeholderText: qsTr("Network name")
                    onAccepted: hiddenPassword.forceActiveFocus()
                }

                UI.TextField {
                    id: hiddenPassword
                    Layout.fillWidth: true
                    revealable: true
                    UI.NoPaste {}
                    placeholderText: qsTr("Password, if it has one")
                    inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                    onAccepted: {
                        if (joinButton.enabled) {
                            page.joinHidden();
                        }
                    }
                }

                RowLayout {
                    Layout.alignment: Qt.AlignRight
                    spacing: 8


                    UI.Button {
                        id: joinButton
                        kind: "primary"
                        text: qsTr("Join")
                        busy: page.joinBusy
                        enabled: hiddenName.text.length > 0 && !page.joinBusy
                            && (hiddenPassword.text.length === 0 || hiddenPassword.text.length >= 8)
                        onClicked: page.joinHidden()
                    }
                    UI.Button {
                        text: qsTr("Cancel")
                        onClicked: page.joiningHidden = false
                    }
                }
            }
        }

        UI.PublicNetworkNote {
            Layout.fillWidth: true
            visible: needed && !page.joiningHidden
            onChangeAsked: page.quick.expanded = false
        }

        // The links shrink and end in an ellipsis when both do not fit. At
        // their full width a long translation or a larger text size made
        // this row wider than the flyout, and the page's column grew with
        // it, pushing the header's switch past the edge.
        RowLayout {
            Layout.fillWidth: true
            spacing: 0

            UI.LinkButton {
                Layout.fillWidth: true
                Layout.maximumWidth: implicitWidth
                Layout.leftMargin: -4
                visible: !page.joiningHidden && page.network !== null && page.network.wifiEnabled
                text: qsTr("Join a hidden network")
                onClicked: {
                    page.joiningHidden = true;
                    hiddenName.forceActiveFocus();
                }
            }

            Item {
                Layout.fillWidth: true
            }

            UI.LinkButton {
                Layout.fillWidth: true
                Layout.maximumWidth: implicitWidth
                // The shorter link on the right keeps its words where it can.
                Layout.minimumWidth: Math.min(implicitWidth, parent.width / 2)
                Layout.rightMargin: -4
                text: qsTr("Network settings")
                onClicked: page.quick.openSettings("network")
            }
        }
    }
}
