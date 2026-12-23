import QtQml
import QtQuick
import QtQuick.Controls

import org.kde.plasma.workspace.components as PW
import org.kde.plasma.private.keyboardindicator as KeyboardIndicator
import org.kde.plasma.private.sessions
import org.kde.breeze.components as Breeze
import WildOS.UI as UI

import "components"
import "components/messages.js" as Messages

// Wild OS lock screen. The behaviour follows Plasma's own lock screen line for
// line (authenticator handling, grace lock, fade out when idle, virtual
// keyboard, media controls, sleep, hibernate, switch user, battery and the
// on-screen display); only the look is Wild OS. Visual spec: Lock.dc.html.
Item {
    id: lockScreenUi

    property Item lockRoot

    readonly property bool hasConfig: typeof config !== "undefined" && config !== null
    readonly property Item backdrop: typeof wallpaper !== "undefined" ? wallpaper : null
    readonly property string userImageUrl: kscreenlocker_userImage !== ""
        ? "file://" + kscreenlocker_userImage.split("/").map(encodeURIComponent).join("/")
        : ""

    // What is shown besides the sign-in block, which nothing here touches.
    // The options and every part they switch are loaded on their own, so a
    // damaged file or a part that fails leaves a lock screen that unlocks as
    // always. Parts wait for the options, so one that is off never starts.
    readonly property bool optionsRead: options.status === Loader.Ready || options.status === Loader.Error
    readonly property var shown: options.item !== null ? options.item
        : { clock: true, date: true, weather: false, notifications: true, media: true, network: true, battery: true }

    Loader {
        id: options
        source: "LockOptions.qml"
        onLoaded: {
            item.plasmaClock = Qt.binding(() => !lockScreenUi.hasConfig || config.alwaysShowClock !== false);
            item.plasmaMedia = Qt.binding(() => !lockScreenUi.hasConfig || config.showMediaControls !== false);
        }
    }

    // Set when PAM explains that signing in is blocked for now, so the
    // failure that follows does not claim the password was wrong.
    property bool blocked: false
    // What the PAM module that blocked it said, in plain words.
    property string blockedMessage: ""

    // kscreenlocker runs the fingerprint (/etc/pam.d/kde-fingerprint) beside
    // the password and lists it in authenticatorTypes (Fingerprint is bit
    // 1) while pam_fprintd waits for a finger. fprintd turns it down at
    // once when there is no reader or no finger enrolled, so the hint waits
    // a second rather than flash on every lock.
    readonly property bool fingerprintOffered: (authenticator.authenticatorTypes & 1) !== 0
    property bool fingerprintReady: false
    onFingerprintOfferedChanged: {
        if (fingerprintOffered) {
            fingerprintSince = Date.now();
            fingerprintTimer.restart();
        } else {
            fingerprintTimer.stop();
            fingerprintReady = false;
        }
    }

    Timer {
        id: fingerprintTimer
        interval: 1000
        onTriggered: lockScreenUi.fingerprintReady = lockScreenUi.fingerprintOffered
    }

    // pam_fprintd stops listening after 30 seconds without a touch, and
    // after three touches that don't match. Nothing started it again unless
    // the pointer happened to wake the screen, so a PC left locked for a
    // minute no longer took a finger. It is started again each time it
    // stops, for as long as the screen is locked.
    //
    // Not when it stopped at once, which is fprintd saying there is no
    // reader, no finger enrolled or fingerprint unlock is off. And three
    // rounds of touches that don't match (nine touches) end it until the
    // password is typed, as Windows does, so the reader can't be tried
    // without limit.
    property double fingerprintSince: 0
    property int fingerprintMisses: 0

    function fingerprintStopped() {
        const lasted = fingerprintSince > 0 ? Date.now() - fingerprintSince : 0;
        fingerprintSince = 0;
        if (lasted < 1500) {
            return;
        }
        if (lasted < 25000) {
            fingerprintMisses += 1;
            if (fingerprintMisses >= 3) {
                return;
            }
        }
        fingerprintRestart.restart();
    }

    Timer {
        id: fingerprintRestart
        interval: 400
        onTriggered: authenticator.startAuthenticating()
    }

    // The reader listens from the moment the screen locks, as on Windows.
    // Before, only a key press or the pointer started it, so a finger on the
    // reader did nothing until Enter was pressed. A short wait lets the lock
    // screen finish starting first.
    //
    // kscreenlocker makes a new lock screen for a monitor that comes back, as
    // a TV or HDMI monitor does each time it wakes, but signs in only once. An
    // account without a password was let through before this one was here, and
    // nothing answers its password box any more.
    Timer {
        interval: 300
        running: true
        onTriggered: {
            if (authenticator.unlocked) {
                lockScreenUi.offerUnlock();
            } else {
                authenticator.startAuthenticating();
            }
        }
    }

    // Signed in without being asked for anything: one Unlock button in place
    // of the password box.
    property bool unlockOffered: false

    function offerUnlock() {
        if (unlockOffered) {
            return;
        }
        unlockOffered = true;
        mainStack.replace(null, Qt.resolvedUrl("NoPasswordUnlock.qml"), {
            backdrop: Qt.binding(() => lockScreenUi.backdrop),
            screenHeight: Qt.binding(() => lockScreenRoot.height),
            topEdge: Qt.binding(() => clock.y + clock.height + 48),
            userName: kscreenlocker_userName,
            userImage: lockScreenUi.userImageUrl,
        }, StackView.Immediate);
        mainStack.forceActiveFocus();
    }

    function showHideKeyboard() {
        if (unlockOffered) {
            return;
        }
        if (inputPanel.keyboardActive) {
            mainBlock.mainPasswordBox.forceActiveFocus();
            inputPanel.showHide();
        } else {
            showKeyboard();
        }
    }

    function showKeyboard() {
        if (unlockOffered) {
            return;
        }
        // KWin brings its keyboard up when a text box starts taking input;
        // Qt's show does nothing over Wayland. So the password box gives up
        // focus and takes it again, which also sends the keys typed on the
        // keyboard to it. Taken back at once, Qt would tell KWin nothing.
        // Done even when KWin says the keyboard is up: at locking that can
        // still be the desktop's, which doesn't show over this screen.
        mainBlock.mainPasswordBox.focus = false;
        Qt.callLater(() => {
            mainBlock.mainPasswordBox.forceActiveFocus();
            if (inputPanel.state !== "visible") {
                inputPanel.showHide();
            }
        });
    }

    function showMessage(msg) {
        if (!msg)
            return;
        if (lockRoot.notification === msg) {
            lockRoot.notificationRepeated();
        } else {
            lockRoot.notification = msg;
        }
    }

    function handlePamMessage(msg) {
        // pam_u2f, waiting for a security key added in Settings.
        if (/touch the device/i.test(String(msg || ""))) {
            showMessage(qsTr("Touch your security key"));
            notificationRemoveTimer.restart();
            return;
        }
        const plain = Messages.translate(msg);
        if (plain.length === 0)
            return;
        blocked = true;
        blockedMessage = plain;
        showMessage(plain);
        notificationRemoveTimer.restart();
    }

    Connections {
        target: authenticator

        function onFailed(kind) {
            // A finger that doesn't match is retried by pam_fprintd itself,
            // and smartcards are not part of Wild OS, so only the password's
            // failures reach the screen. 1 is the fingerprint.
            if (kind == 1)
                lockScreenUi.fingerprintStopped();
            if (kind != 0)
                return;
            lockScreenUi.showMessage(lockScreenUi.blocked ? lockScreenUi.blockedMessage
                : mainBlock.pinMode ? Messages.wrongPin() : Messages.wrongPassword());
            mainBlock.passwordHint = lockScreenUi.blocked || mainBlock.pinMode ? "" : UI.System.passwordHint();
            graceLockTimer.restart();
            notificationRemoveTimer.restart();
            mainBlock.shake();
        }

        function onSucceeded() {
            if (authenticator.hadPrompt) {
                Qt.quit();
            } else {
                lockScreenUi.offerUnlock();
            }
        }

        function onInfoMessageChanged() {
            lockScreenUi.handlePamMessage(authenticator.infoMessage);
        }

        function onErrorMessageChanged() {
            lockScreenUi.handlePamMessage(authenticator.errorMessage);
        }

        // The prompt text itself ("Password: ") is already said by the
        // placeholder, so it is not repeated under the pill.

        function onPromptForSecretChanged(msg) {
            mainBlock.mainPasswordBox.forceActiveFocus();
        }
    }

    SessionManagement {
        id: sessionManagement
    }

    Connections {
        target: sessionManagement
        function onAboutToSuspend() {
            lockRoot.clearPassword();
        }
    }

    KeyboardIndicator.KeyState {
        id: capsLockState
        key: Qt.Key_CapsLock
    }

    PW.KeyboardLayoutSwitcher {
        id: keyboardLayoutSwitcher
        width: 0
        height: 0
        acceptedButtons: Qt.NoButton
    }

    Rectangle {
        anchors.fill: parent
        color: UI.Style.wallpaperDim
    }

    MouseArea {
        id: lockScreenRoot

        property bool uiVisible: false
        property bool seenPositionChange: false
        property bool blockUI: inputPanel.keyboardActive || (containsMouse && (mainStack.depth > 1 || mainBlock.mainPasswordBox.text.length > 0))
        // Breeze's loader lifts the sign-in block by the keyboard's height,
        // which Qt only knows over the older text input protocol. When it
        // doesn't, the password box rises above the top half of the screen,
        // which the on-screen keyboard stays below.
        property real keyboardLift: inputPanel.keyboardActive && inputPanel.item && inputPanel.item.height <= 0
            ? Math.min(0, Math.round(height / 2) - mainBlock.visibleBoundary) : 0
        Behavior on keyboardLift { NumberAnimation { duration: UI.Style.motionNormal; easing: UI.Style.easeOut } }

        x: parent.x
        y: parent.y
        width: parent.width
        height: parent.height
        hoverEnabled: true
        cursorShape: uiVisible ? Qt.ArrowCursor : Qt.BlankCursor
        drag.filterChildren: true
        onPressed: uiVisible = true
        onPositionChanged: {
            uiVisible = seenPositionChange;
            seenPositionChange = true;
        }
        onUiVisibleChanged: {
            if (blockUI) {
                fadeoutTimer.running = false;
            } else if (uiVisible) {
                fadeoutTimer.restart();
            }
            authenticator.startAuthenticating();
        }
        onBlockUIChanged: {
            if (blockUI) {
                fadeoutTimer.running = false;
                uiVisible = true;
            } else {
                fadeoutTimer.restart();
            }
        }
        // Typing on the on-screen keyboard takes the pointer off this window,
        // and the password box has to stay. The keyboard can open under the
        // pointer a moment before KWin says it is up, so that is checked a
        // little later.
        onExited: exitCheck.restart()
        Timer {
            id: exitCheck
            interval: 300
            onTriggered: {
                if (!lockScreenRoot.containsMouse && !inputPanel.keyboardActive) {
                    lockScreenRoot.uiVisible = false;
                }
            }
        }
        Keys.onEscapePressed: {
            // Back to the clock, as on Windows. Anything else would wake the
            // sign-in block again.
            if (uiVisible) {
                uiVisible = false;
                if (inputPanel.keyboardActive) {
                    inputPanel.showHide();
                }
                lockRoot.clearPassword();
            }
        }
        Keys.onPressed: event => {
            uiVisible = true;
            event.accepted = false;
        }

        Timer {
            id: fadeoutTimer
            interval: 10000
            onTriggered: {
                if (!lockScreenRoot.blockUI) {
                    lockScreenRoot.uiVisible = false;
                    mainBlock.optionsOpen = false;
                }
            }
        }
        Timer {
            id: notificationRemoveTimer
            interval: 3000
            onTriggered: {
                lockRoot.notification = "";
                lockScreenUi.blocked = false;
            }
        }
        Timer {
            id: graceLockTimer
            interval: 3000
            onTriggered: {
                lockRoot.clearPassword();
                authenticator.startAuthenticating();
            }
        }

        opacity: 0
        Component.onCompleted: launchAnimation.start()
        NumberAnimation {
            id: launchAnimation
            target: lockScreenRoot
            property: "opacity"
            from: 0
            to: 1
            duration: UI.Style.motionSlow
            easing: UI.Style.easeOut
        }

        Loader {
            id: clock
            active: lockScreenUi.optionsRead
            source: "components/LockClock.qml"
            onLoaded: {
                item.showTime = Qt.binding(() => lockScreenUi.shown.clock);
                item.showDate = Qt.binding(() => lockScreenUi.shown.date);
                item.showWeather = Qt.binding(() => lockScreenUi.shown.weather);
                item.availableWidth = Qt.binding(() => lockScreenRoot.width - 64);
            }
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.round(lockScreenRoot.height * 96 / 900) + mainStack.y + lockScreenRoot.keyboardLift
            opacity: y < 0 ? 0 : 1
            Behavior on opacity { NumberAnimation { duration: UI.Style.motionNormal; easing: UI.Style.easeOut } }
            // Moves up with the sign-in block as it rises into view, as the
            // clock on Windows' lock screen does, and settles back down when
            // the controls fade away again.
            transform: Translate {
                y: -mainStack.opacity * UI.Style.travelMedium
            }
        }

        Loader {
            id: notices
            active: lockScreenUi.optionsRead && lockScreenUi.shown.notifications
            source: "components/LockNotices.qml"
            anchors.horizontalCenter: parent.horizontalCenter
            y: clock.y + (clock.height > 0 ? clock.height + 20 : 0)
            onLoaded: {
                item.backdrop = Qt.binding(() => lockScreenUi.backdrop);
                item.availableHeight = Qt.binding(() => mainStack.y + mainBlock.contentTop - notices.y - 20);
            }
            transform: Translate {
                y: -mainStack.opacity * UI.Style.travelMedium
            }
        }

        StackView {
            id: mainStack

            anchors.left: parent.left
            anchors.right: parent.right
            height: lockScreenRoot.height
            focus: true
            visible: opacity > 0
            opacity: lockScreenRoot.uiVisible ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: UI.Style.motionSlow; easing: UI.Style.easeOut } }
            // The sign-in block rises the last few pixels as it fades in, and
            // sinks as it fades away again.
            transform: [
                Translate {
                    y: (1 - mainStack.opacity) * UI.Style.travelMedium
                },
                Translate {
                    y: lockScreenRoot.keyboardLift
                }
            ]

            initialItem: MainBlock {
                id: mainBlock

                backdrop: lockScreenUi.backdrop
                screenHeight: lockScreenRoot.height
                topEdge: Math.round(lockScreenRoot.height * 96 / 900) + clock.height + 48
                lockScreenUiVisible: lockScreenRoot.uiVisible
                enabled: !graceLockTimer.running

                userName: kscreenlocker_userName
                userImage: lockScreenUi.userImageUrl
                capsLockOn: capsLockState.locked
                fingerprintReady: lockScreenUi.fingerprintReady
                notificationMessage: lockRoot.notification
                canSwitchUser: sessionManagement.canSwitchUser
                layoutSwitcher: keyboardLayoutSwitcher
                // On unless turned off, as Windows shows what is playing on
                // its lock screen.
                showMediaControls: lockScreenUi.optionsRead && lockScreenUi.shown.media

                StackView.onStatusChanged: {
                    // Prepare for being shown again after another page.
                    if (StackView.status === StackView.Activating) {
                        mainPasswordBox.clear();
                        mainPasswordBox.focus = true;
                        lockRoot.notification = "";
                    }
                }

                onPasswordResult: password => authenticator.respond(password)
                onSwitchUserRequested: sessionManagement.switchUser()

                Connections {
                    target: lockRoot
                    function onClearPassword() {
                        mainBlock.mainPasswordBox.forceActiveFocus();
                        mainBlock.mainPasswordBox.text = "";
                        mainBlock.mainPasswordBox.text = Qt.binding(() => PasswordSync.password);
                    }
                    function onNotificationRepeated() {
                        mainBlock.playHighlightAnimation();
                    }
                }
            }
        }

        Breeze.VirtualKeyboardLoader {
            id: inputPanel

            z: 1

            screenRoot: lockScreenRoot
            mainStack: mainStack
            mainBlock: mainBlock
            passwordField: mainBlock.mainPasswordBox
        }

        Loader {
            z: 2
            active: lockRoot.viewVisible
            source: "LockOsd.qml"
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 96
        }

        // Whether updates install while the person is away. With the
        // notifications, as it is one, and there from the moment the screen
        // locks, for someone about to walk off. Makes way for the sign-in
        // block on a small screen and for the on-screen keyboard.
        Loader {
            id: updates
            active: lockScreenUi.optionsRead && lockScreenUi.shown.notifications
            source: "components/LockUpdates.qml"
            anchors.horizontalCenter: parent.horizontalCenter
            y: lockScreenRoot.height - 48 - Math.round(height / 2)
            opacity: inputPanel.keyboardActive || (lockScreenRoot.uiVisible && mainBlock.contentBottom + 12 > y) ? 0 : 1
            Behavior on opacity { NumberAnimation { duration: UI.Style.motionNormal; easing: UI.Style.easeOut } }
            onLoaded: item.availableWidth = Qt.binding(() => lockScreenRoot.width - 2 * (footer.width + 28 + 20))
        }

        Row {
            id: footer

            anchors.right: parent.right
            anchors.rightMargin: 28
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 26
            spacing: 10
            visible: opacity > 0
            opacity: lockScreenRoot.uiVisible ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: UI.Style.motionSlow; easing: UI.Style.easeOut } }

            // Loaded on its own, so a computer without the network status
            // parts still locks and unlocks exactly as before.
            Loader {
                active: lockScreenUi.optionsRead && lockScreenUi.shown.network
                visible: status === Loader.Ready
                source: "NetworkStatus.qml"
                onLoaded: item.backdrop = Qt.binding(() => lockScreenUi.backdrop)
            }

            Loader {
                active: lockScreenUi.optionsRead && lockScreenUi.shown.battery
                visible: item !== null && item.present
                source: "BatteryStatus.qml"
                onLoaded: item.backdrop = Qt.binding(() => lockScreenUi.backdrop)
            }

            RoundButton {
                id: keyboardButton
                visible: inputPanel.status === Loader.Ready && !lockScreenUi.unlockOffered
                backdrop: lockScreenUi.backdrop
                checked: inputPanel.keyboardActive
                iconName: "accessibility"
                label: inputPanel.keyboardActive ? qsTr("Hide on-screen keyboard") : qsTr("Show on-screen keyboard")
                focusPolicy: Qt.TabFocus
                onClicked: lockScreenUi.showHideKeyboard()
            }

            RoundButton {
                id: powerButton

                // As on Windows: sleep, shut down and restart from the lock
                // screen. Shut down and restart go through the session
                // manager, as from Start, so apps are closed properly.
                readonly property var actions: {
                    const list = [];
                    if (lockRoot.suspendToRamSupported) {
                        list.push({ text: qsTr("Sleep"), icon: "moon", run: () => lockRoot.suspendToRam() });
                    }
                    if (lockRoot.suspendToDiskSupported) {
                        list.push({ text: qsTr("Hibernate"), icon: "hibernate", run: () => lockRoot.suspendToDisk() });
                    }
                    if (sessionManagement.canShutdown) {
                        list.push({ text: qsTr("Shut down"), icon: "power", run: () => sessionManagement.requestShutdown(SessionManagement.ConfirmationMode.Skip) });
                    }
                    if (sessionManagement.canReboot) {
                        list.push({ text: qsTr("Restart"), icon: "restart", run: () => sessionManagement.requestReboot(SessionManagement.ConfirmationMode.Skip) });
                    }
                    return list;
                }

                visible: actions.length > 0
                backdrop: lockScreenUi.backdrop
                iconName: "power"
                label: qsTr("Power")
                checked: powerMenu.opened
                focusPolicy: Qt.TabFocus
                onClicked: powerMenu.opened ? powerMenu.close() : powerMenu.open()

                UI.Menu {
                    id: powerMenu
                    x: powerButton.width - width
                    y: -height - 10
                }

                // Support for each action is reported after start-up, so the
                // rows follow a live list rather than being fixed items.
                Instantiator {
                    model: powerButton.actions
                    delegate: UI.MenuItem {
                        required property var modelData
                        // The power menu's rows are 40px (PowerMenu.dc).
                        implicitHeight: 40
                        text: modelData.text
                        iconName: modelData.icon
                        onTriggered: modelData.run()
                    }
                    onObjectAdded: (index, object) => powerMenu.insertItem(index, object)
                    onObjectRemoved: (index, object) => powerMenu.removeItem(object)
                }
            }
        }
    }

    // The accessibility shortcuts from Settings > Accessibility. The lock
    // screen lets only KWin's magnifier keys through as global shortcuts, so
    // the rest are caught here and run the same switches as on the desktop.
    UI.AccessShortcuts {
        id: access
        onKeyboardRequested: {
            if (inputPanel.status !== Loader.Ready)
                return;
            lockScreenUi.showHideKeyboard();
        }
    }

    // Someone who uses the on-screen keyboard gets it here straight away.
    Timer {
        running: access.keyboardOn
        interval: 300
        onTriggered: {
            if (inputPanel.status === Loader.Ready) {
                lockScreenUi.showKeyboard();
            }
        }
    }
}
