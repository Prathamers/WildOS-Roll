import QtQuick
import QtQuick.Window
import WildOS.UI as UI

// The Games window. The whole of it is the game in focus: its artwork behind, its name and
// buttons on the left, and either Home's rows, the Library's covers or the game's details in
// front. Every size is a fraction of the window's width, in `em`, a 160th of it.
//
// Omakade's engine calls some of these functions and properties by name (see
// engine/src/app/OmakadeApp.cpp), which is why a few carry its words, such as couchMode for
// full screen.
UI.AppWindow {
    id: window

    readonly property real em: Math.min(width, height * 16 / 9) / 160

    // home, library or details, and which of the first two details came from.
    property string view: "home"
    property string origin: "home"
    property string detailsKey
    // Where the arrow keys are: in the page, on the bar at the top or on the filters.
    property string zone: "page"
    property int navIndex: 0

    readonly property string gameKey: view === "details" ? detailsKey : view === "library" ? library.gameKey : home.gameKey
    readonly property var game: Shelves.revision >= 0 && gameKey.length > 0 ? Shelves.game(gameKey) : ({})
    readonly property var words: Shelves.revision >= 0 && gameKey.length > 0 ? Shelves.words(gameKey) : ({})
    readonly property string artwork: String(game.hero || game.cover || "")
    readonly property color gameColour: ArtColour.revision >= 0 ? ArtColour.of(artwork, gameKey) : "#8fb5ff"
    property color tint: gameColour
    Behavior on tint { ColorAnimation { duration: 400 } }
    readonly property bool gameRunning: Shelves.running.includes(gameKey)

    // Set while a game starts, and until it is seen to run.
    property string startingKey
    // From Play until the game is up. Steam can take a minute or more, and the button says so
    // after the dimmed screen has gone.
    property string pendingKey
    readonly property bool gameStarting: !gameRunning && gameKey.length > 0
        && (pendingKey === gameKey || Shelves.preparing.includes(gameKey))
    property real startedAt: 0

    property bool couchMode: visibility === Window.FullScreen
    property int pendingStartupScans: 0
    property bool gameModePlaceholderVisible: false
    property int visibilityBeforeFullScreen: Window.Windowed
    property int visibilityBeforeGameMode: Window.Windowed

    // Fits a small laptop's screen the first time too.
    width: Math.min(1440, Screen.desktopAvailableWidth * 0.92)
    height: Math.min(810, Screen.desktopAvailableHeight * 0.92)
    minimumWidth: 1040
    minimumHeight: 585
    visible: !ColdGameModeRequested
    title: qsTr("Games")
    deep: true
    transparency: false

    // The mouse chooses only when it moves. Rows sliding under a still pointer, as they do
    // with the arrow keys, must not take the choice from the keys.
    QtObject {
        id: pointerWatch
        property point last: Qt.point(-1, -1)

        function moved(item, event): bool {
            if (window.openPopup) {
                return false;
            }
            const at = item.mapToGlobal(event.x, event.y);
            const first = last.x < 0;
            const did = Math.abs(at.x - last.x) + Math.abs(at.y - last.y) > 1;
            last = at;
            if (did && !first) {
                window.zone = "page";
            }
            return did && !first;
        }
    }

    function toggleFullScreen() {
        if (visibility === Window.FullScreen) {
            visibility = visibilityBeforeFullScreen;
        } else {
            visibilityBeforeFullScreen = visibility === Window.Maximized ? Window.Maximized : Window.Windowed;
            visibility = Window.FullScreen;
        }
    }

    function showView(name) {
        view = name;
        origin = name;
        zone = "page";
        rest.forceActiveFocus();
    }

    function openDetails(key = gameKey) {
        if (key.length === 0) {
            return;
        }
        origin = view === "details" ? origin : view;
        detailsKey = key;
        view = "details";
        zone = "page";
        rest.forceActiveFocus();
        loadAchievements(key);
        Shelves.lookAt(key, true);
    }

    function closeDetails() {
        view = origin;
        zone = "page";
        rest.forceActiveFocus();
    }

    function loadAchievements(key) {
        const copy = Shelves.installation(key);
        const id = copy.appId ?? "";
        const from = { "Steam": ["", SteamAccount], "RetroArch": ["", RetroAchievements],
            "Xodus Nexus": ["xodus:", XboxAchievements], "Epic Games": ["epic:", EpicAchievements] }[copy.source];
        if (DemoMode) {
            return;
        }
        Achievements.load(from ? from[0] + id : "");
        if (from && from[1]) {
            from[1].refreshAchievementsIfStale(id);
        }
    }

    function playOrStop(key = gameKey) {
        if (key.length === 0 || startingKey.length > 0) {
            return;
        }
        // Pressed again while it starts: nothing came of it, so Play comes back.
        if (pendingKey === key && !Shelves.running.includes(key)) {
            pendingKey = "";
            return;
        }
        const name = Shelves.game(key).title;
        if (Shelves.running.includes(key)) {
            stopDialog.key = key;
            stopDialog.name = name;
            stopDialog.open();
            return;
        }
        start(key, name, Shelves.installation(key));
    }

    // Opens at the pointer, or by the item given when there is none.
    function openGameMenu(key, item = null) {
        if (!key || startingKey.length > 0) {
            return;
        }
        gameMenu.key = key;
        gameMenu.game = Shelves.game(key);
        if (item) {
            gameMenu.popup(item, 0, item.height + 4);
            gameMenu.currentIndex = 0;
        } else {
            gameMenu.popup();
        }
    }

    function setHidden(key) {
        const was = Shelves.game(key);
        Shelves.toggleHidden(key);
        // Without the name, which can be too long for the message to fit.
        showToast(was.hidden ? qsTr("Back in your library") : qsTr("Moved to Hidden in your library"));
        if (view === "details") {
            closeDetails();
        }
    }

    function openInSource(key) {
        const copy = Shelves.installation(key);
        if (!Launcher.manage(copy.source, copy.appId, copy.flatpak || false, copy.runner || "", copy.launchTarget || "")) {
            showToast(Say.engine(Launcher.lastError));
        }
    }

    function start(key, name, copy) {
        const installed = copy.installed !== false;
        const installing = !installed && copy.source === "Steam";
        const managing = !installed && copy.source === "Heroic";
        starting.message = installed ? qsTr("Starting %1").arg(name) : qsTr("Installing %1").arg(name);
        starting.runnerColour = gameColour;
        startingKey = key;
        startedAt = Date.now();
        pendingKey = installed ? key : "";
        pendingWatch.restart();
        saveWarning = "";
        startingWatch.restart();
        if (DemoMode) {
            return;
        }
        Launcher.setKeepLaunchLogs(!Preferences.closeAfterLaunch);
        const okay = installing ? Launcher.install(copy.source, copy.appId)
            : managing ? Launcher.manage(copy.source, copy.appId, copy.flatpak || false, copy.runner || "", "")
            : Launcher.launch(copy.source, copy.appId, copy.flatpak || false, copy.runner || "",
                copy.installPath || "", copy.launchTarget || "", copy.system || "");
        Launcher.setKeepLaunchLogs(true);
        if (!okay) {
            startingKey = "";
            pendingKey = "";
            showToast(Say.engine(Launcher.lastError) || qsTr("%1 could not be started. Try again.").arg(name));
            return;
        }
        if (saveWarning.length > 0) {
            showToast(saveWarning);
        }
        if (installed) {
            Library.recordLaunchByIdentity(copy.source, copy.runner || "", copy.appId);
            if (Preferences.closeAfterLaunch && saveWarning.length === 0) {
                Qt.callLater(Qt.quit);
            }
        }
    }

    property string saveWarning

    function toggleFavourite() {
        if (gameKey.length > 0) {
            Shelves.toggleFavourite(gameKey);
        }
    }

    function showToast(message) {
        toast.show(message);
    }

    function lookAgain() {
        for (const source of settings.sources) {
            if (source.library && Preferences[source.setting]) {
                source.library.refresh();
            }
        }
        showToast(qsTr("Looking for your games"));
    }

    // Everything the keys and a controller do. The two share this, so they always agree.
    function act(what): bool {
        if (startingKey.length > 0) {
            if (what === "back") {
                startingKey = "";
            }
            return true;
        }
        if (what === "fullscreen") {
            toggleFullScreen();
            return true;
        }
        if (zone === "bar") {
            return actOnBar(what);
        }
        if (zone === "filters") {
            return actOnFilters(what);
        }
        switch (what) {
        case Qt.Key_Up:
        case Qt.Key_Down:
        case Qt.Key_Left:
        case Qt.Key_Right:
            if (view === "home" && home.rows.length > 0 && home.move(what)) {
                return true;
            }
            if (view === "library" && library.index >= 0 && library.move(what)) {
                return true;
            }
            if (what === Qt.Key_Up || (what === Qt.Key_Down && view === "library")) {
                zone = view === "library" ? "filters" : "bar";
                library.filterFocus = zone === "filters" ? library.filters.findIndex(f => f.key === library.filter) : -1;
                navIndex = origin === "library" ? 1 : 0;
            }
            return true;
        case "play":
            playOrStop();
            return true;
        case "details":
            view === "details" ? closeDetails() : openDetails();
            return true;
        case "favourite":
            toggleFavourite();
            return true;
        case "menu":
            openGameMenu(gameKey, view === "library" ? library.focusedCard : view === "home" ? home.focusedCard : details.moreButton);
            return true;
        case "back":
            if (view === "details") {
                closeDetails();
            } else if (view === "library") {
                showView("home");
            }
            return true;
        }
        return false;
    }

    function actOnBar(what): bool {
        if (what === Qt.Key_Left || what === Qt.Key_Right) {
            navIndex = Math.max(0, Math.min(3, navIndex + (what === Qt.Key_Right ? 1 : -1)));
        } else if (what === Qt.Key_Down || what === "back") {
            zone = view === "library" && what === Qt.Key_Down ? "filters" : "page";
            library.filterFocus = zone === "filters" ? 0 : -1;
        } else if (what === "play" || what === "details") {
            const index = navIndex;
            zone = "page";
            if (index === 0) {
                showView("home");
            } else if (index === 1) {
                showView("library");
            } else if (index === 2) {
                search.take();
            } else {
                openMenu();
            }
        }
        return true;
    }

    function actOnFilters(what): bool {
        const list = library.filters;
        if (what === Qt.Key_Left || what === Qt.Key_Right) {
            library.filterFocus = Math.max(0, Math.min(list.length - 1, library.filterFocus + (what === Qt.Key_Right ? 1 : -1)));
        } else if (what === "play" || what === "details") {
            library.apply(list[library.filterFocus].key);
        } else if (what === Qt.Key_Up) {
            library.filterFocus = -1;
            zone = "bar";
            navIndex = 1;
        } else {
            library.filterFocus = -1;
            zone = "page";
        }
        return true;
    }

    onZoneChanged: if (zone !== "filters") library.filterFocus = -1

    function openMenu() {
        userMenu.popup(userChip, 0, userChip.height + 4);
    }

    readonly property var openPopup: settings.opened ? settings : about.opened ? about : stopDialog.opened ? stopDialog : uninstallDialog.opened ? uninstallDialog : gameMenu.opened ? gameMenu : userMenu.opened ? userMenu : null

    // To the next row that can be chosen, past the lines between them and the rows left out.
    function stepInMenu(menu, by) {
        for (let i = menu.currentIndex + by; i >= 0 && i < menu.count; i += by) {
            const row = menu.itemAt(i);
            if (row?.visible && row.enabled && row instanceof UI.MenuItem) {
                menu.currentIndex = i;
                return;
            }
        }
    }

    // The shapes on a PlayStation controller rather than their names, which are in English.
    function buttonSign(name) {
        return { CROSS: "✕", CIRCLE: "○", SQUARE: "□", TRIANGLE: "△" }[name] ?? name;
    }

    // Inside a dialog a controller walks from control to control and presses them.
    function actInPopup(what) {
        if (what === "back") {
            openPopup.close();
            return;
        }
        const item = activeFocusItem;
        if (openPopup === userMenu || openPopup === gameMenu) {
            const menu = openPopup;
            if (what === "menu") {
                menu.close();
            } else if (what === Qt.Key_Up || what === Qt.Key_Down) {
                stepInMenu(menu, what === Qt.Key_Down ? 1 : -1);
            } else if (what === "play") {
                const chosen = menu.itemAt(menu.currentIndex);
                menu.close();
                if (chosen?.enabled) {
                    chosen.triggered();
                }
            }
        } else if (what === Qt.Key_Up || what === Qt.Key_Left) {
            item?.nextItemInFocusChain(false)?.forceActiveFocus(Qt.BacktabFocusReason);
        } else if (what === Qt.Key_Down || what === Qt.Key_Right) {
            item?.nextItemInFocusChain(true)?.forceActiveFocus(Qt.TabFocusReason);
        } else if (what === "play" && typeof item?.click === "function") {
            item.click();
        }
    }

    function controllerDid(what) {
        if (!Controller.inputEnabled || !window.active) {
            return;
        }
        if (openPopup) {
            actInPopup(what);
        } else if (search.editing && what === "back") {
            search.dismissed();
        } else if (search.editing && (what === "play" || what === Qt.Key_Down)) {
            search.confirmed();
        } else if (!search.editing) {
            act(what);
        }
    }

    Connections {
        target: Controller
        function onFocusDirectionRequested(key) { window.controllerDid(key) }
        function onAcceptRequested() { window.controllerDid("play") }
        function onBackRequested() { window.controllerDid("back") }
        function onFavoriteRequested() { window.controllerDid("favourite") }
        function onToolbarRequested() { window.controllerDid("details") }
        function onStartRequested() { window.controllerDid("menu") }
        function onSelectRequested() { window.controllerDid("fullscreen") }
    }

    Connections {
        target: Launcher
        function onGameClosedEarly(closed) {
            window.startingKey = "";
            window.pendingKey = "";
            window.showToast(closed.reason === "notOpened" && closed.message ? Say.engine(closed.message)
                : qsTr("The game closed right after it started."));
        }
    }

    // Says while a game starts that its saves could not be copied first.
    Connections {
        target: SaveBackups
        function onWarning(message) { window.saveWarning = message }
    }

    Connections {
        target: Shelves
        function onRunningChanged() {
            if (Shelves.running.includes(window.pendingKey)) {
                window.pendingKey = "";
            }
            window.settleStart();
        }
        function onStopFailed() { window.showToast(qsTr("%1 did not stop. Close it in its own window.").arg(stopDialog.name)) }
        function onRevisionChanged() { window.factsRevision++ }
    }

    // The dimmed screen stays long enough to read, then until the game is up. Some
    // launchers never say, so it does not wait for ever. The recorder counts a game once it
    // has run for ten seconds and looks every five, and Play must not come back before that.
    function settleStart() {
        if (startingKey.length === 0) {
            return;
        }
        const waited = Date.now() - startedAt;
        if (waited < 1900) {
            return;
        }
        if (DemoMode || Shelves.running.includes(startingKey) || !window.active || waited > 20000) {
            startingKey = "";
        }
    }

    Timer {
        id: pendingWatch
        interval: 180000
        onTriggered: window.pendingKey = ""
    }

    Timer {
        id: startingWatch
        interval: 500
        repeat: true
        running: window.startingKey.length > 0
        onTriggered: {
            // The recorder writes a game down within seconds; the engine alone looks less often.
            SessionRecorderStatus?.refreshNowPlaying();
            window.settleStart();
        }
    }

    property int factsRevision: 0
    readonly property var facts: factsRevision >= 0 && view === "details" ? Shelves.details(detailsKey) : ({})
    readonly property var latest: factsRevision >= 0 && view === "details" ? Shelves.latestAchievements() : []

    onGameKeyChanged: lookTimer.restart()
    Timer {
        id: lookTimer
        interval: 500
        onTriggered: if (window.gameKey.length > 0) Shelves.lookAt(window.gameKey, window.view === "details")
    }

    onActiveChanged: if (active) focusCurrentSurface()
    Component.onCompleted: {
        Library.consolePortalsEnabled = false;
        Library.sortMode = 1;
        library.apply("all");
        rest.forceActiveFocus();
    }

    // Called by the engine.
    function focusCurrentSurface() {
        if (!openPopup && !search.editing) {
            rest.forceActiveFocus();
        }
    }
    function activateCouchMode() {
        if (visibility !== Window.FullScreen) {
            toggleFullScreen();
        }
    }
    function toggleCouchMode() { toggleFullScreen() }
    function toggleGameMode() { GameMode.toggle() }
    function captureGameModeDesktopMode() { visibilityBeforeGameMode = visibility }
    function prepareGameModeLayout(retained) {}
    function cancelGameModeLayout() {}
    function captureGameModeNavigation() {}
    function parkGameModeNavigation() {}
    function enterGameMode() {
        visibility = Window.FullScreen;
        focusCurrentSurface();
    }
    function resumeGameMode() { enterGameMode() }
    function leaveGameMode(retained) {
        if (retained !== true || !GameMode.temporaryWindow()) {
            visibility = visibilityBeforeGameMode;
        }
    }
    function endGameMode() { visibility = visibilityBeforeGameMode }
    function playFromRequest(copy) { return false }

    FocusScope {
        id: stage
        anchors.fill: parent
        focus: true

        // Holds the keyboard whenever nothing else does. A focus scope on its own would hand
        // it back to whichever field had it last.
        Item {
            id: rest
            focus: true
        }

        Keys.onPressed: event => {
            if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && event.modifiers === Qt.ShiftModifier)) {
                event.accepted = window.act("menu");
                return;
            }
            const plain = !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier));
            let what;
            if (event.key === Qt.Key_F11) {
                what = "fullscreen";
            } else if (event.key === Qt.Key_F && event.modifiers === Qt.ControlModifier) {
                search.take();
                event.accepted = true;
                return;
            } else if (!plain) {
                return;
            } else if ([Qt.Key_Up, Qt.Key_Down, Qt.Key_Left, Qt.Key_Right].includes(event.key)) {
                what = event.key;
            } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                what = event.isAutoRepeat ? undefined : "play";
            } else if (event.key === Qt.Key_Space) {
                what = event.isAutoRepeat ? undefined : "details";
            } else if (event.key === Qt.Key_F) {
                what = event.isAutoRepeat ? undefined : "favourite";
            } else if (event.key === Qt.Key_Escape || event.key === Qt.Key_Backspace) {
                what = "back";
                // With no window buttons in full screen, Escape at Home is a way out of it.
                if (event.key === Qt.Key_Escape && window.view === "home" && window.zone === "page" && window.couchMode) {
                    what = "fullscreen";
                }
            }
            if (what !== undefined) {
                event.accepted = window.act(what);
            }
        }

        // Rounded with the window, since the artwork runs to its edges.
        Item {
            id: picture
            anchors.fill: parent
            layer.enabled: !window.maximised
            layer.effect: RoundedCorners { radius: UI.Style.windowRadius }

            Rectangle {
                anchors.fill: parent
                color: "#07080b"
            }

            Backdrop {
                anchors.fill: parent
                game: window.game
                tint: window.gameColour
                drifting: window.active && window.startingKey.length === 0 && window.view !== "library"
            }

            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0.90) }
                    GradientStop { position: 0.30; color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0.62) }
                    GradientStop { position: 0.58; color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0.12) }
                    GradientStop { position: 0.75; color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0) }
                }
            }

            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    GradientStop { position: 0; color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0.78) }
                    GradientStop { position: 0.08; color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0.52) }
                    GradientStop { position: 0.20; color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0) }
                    GradientStop { position: 0.40; color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0) }
                    GradientStop { position: 0.54; color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0.25) }
                    GradientStop { position: 0.76; color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0.80) }
                    GradientStop { position: 1; color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0.97) }
                }
            }

            // Details has small text on the right too.
            Rectangle {
                anchors.fill: parent
                opacity: window.view === "details" ? 1 : 0
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: UI.Style.reducedMotion ? 0 : 500 } }
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.55; color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0) }
                    GradientStop { position: 0.80; color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0.62) }
                    GradientStop { position: 1; color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0.75) }
                }
            }

            Rectangle {
                anchors.fill: parent
                color: window.view === "library" ? Qt.rgba(9 / 255, 10 / 255, 14 / 255, 0.90)
                    : window.view === "details" ? Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0.38)
                    : Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0)
                Behavior on color { ColorAnimation { duration: UI.Style.reducedMotion ? 0 : 500 } }
            }
        }

        UI.TitleBar {
            id: titleBar
            width: parent.width
            tall: true
            frame: window.frame
            buttons.visible: !window.couchMode
        }

        component Page: Item {
            property bool shown: false
            anchors.fill: parent
            opacity: shown ? 1 : 0
            visible: opacity > 0
            enabled: shown
            Behavior on opacity { NumberAnimation { duration: UI.Style.reducedMotion ? 0 : 350 } }
        }

        Page {
            shown: window.view === "home"

            Hero {
                x: 5 * window.em
                y: 13.5 * window.em
                width: 66 * window.em
                visible: home.rows.length > 0
                em: window.em
                game: window.game
                words: window.words
                tint: window.tint
                running: window.gameRunning
                starting: window.gameStarting
                onPlayClicked: window.playOrStop()
                onDetailsClicked: window.openDetails()
                onFavouriteClicked: window.toggleFavourite()
                onMoreClicked: button => window.openGameMenu(window.gameKey, button)
            }

            HomeView {
                id: home
                anchors.fill: parent
                em: window.em
                rows: Shelves.rows
                selecting: window.zone === "page"
                pointer: pointerWatch
                onOpened: window.openDetails()
                onMenuWanted: key => window.openGameMenu(key)
                onFavouriteClicked: key => Shelves.toggleFavourite(key)
            }

            // Light artwork can be behind it, and it is too small to read on that.
            Rectangle {
                anchors.centerIn: hint
                width: hint.width + 1.6 * window.em
                height: hint.height + 0.8 * window.em
                radius: height / 2
                visible: hint.visible
                color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, 0.5)
            }

            Txt {
                id: hint
                anchors.right: parent.right
                anchors.rightMargin: 5 * window.em
                y: 9.24 * window.em
                em: window.em
                size: 1.3
                opacity: 0.75
                visible: home.rows.length > 0
                text: Controller.connected
                    ? qsTr("%1 to play, %2 for details, %3 for favourite, %4 for more").arg(window.buttonSign(Controller.primaryGlyph)).arg(window.buttonSign(Controller.toolbarGlyph)).arg(window.buttonSign(Controller.favoriteGlyph)).arg(Controller.startGlyph)
                    : qsTr("Arrow keys to browse, Enter to play, Space for details")
            }

            Column {
                visible: home.rows.length === 0
                x: 5 * window.em
                anchors.verticalCenter: parent.verticalCenter
                width: 62 * window.em
                spacing: 1.8 * window.em

                Txt {
                    em: window.em
                    size: 5
                    text: window.pendingStartupScans > 0 ? qsTr("Looking for your games") : qsTr("No games yet")
                }

                Txt {
                    em: window.em
                    size: 1.75
                    width: parent.width
                    visible: window.pendingStartupScans === 0
                    wrapMode: Text.Wrap
                    opacity: 0.9
                    text: qsTr("Games shows what Steam, Heroic, Lutris and your other launchers have on this PC. Install a game in one of them and it appears here.")
                }

                Row {
                    visible: window.pendingStartupScans === 0
                    spacing: window.em

                    HeroButton {
                        em: window.em
                        solid: true
                        text: qsTr("Look again")
                        onClicked: window.lookAgain()
                    }

                    HeroButton {
                        em: window.em
                        text: qsTr("Choose sources")
                        onClicked: settings.open()
                    }
                }
            }
        }

        Page {
            shown: window.view === "library"

            LibraryView {
                id: library
                anchors.fill: parent
                em: window.em
                tint: window.tint
                selecting: window.zone === "page" && !search.editing
                pointer: pointerWatch
                onOpened: window.openDetails()
                onMenuWanted: key => window.openGameMenu(key)
                onFavouriteClicked: key => Shelves.toggleFavourite(key)
            }
        }

        Page {
            shown: window.view === "details"

            DetailsView {
                id: details
                anchors.fill: parent
                em: window.em
                game: window.game
                words: window.words
                facts: window.facts
                latest: window.latest
                tint: window.tint
                running: window.gameRunning
                starting: window.gameStarting
                onBackClicked: window.closeDetails()
                onPlayClicked: window.playOrStop()
                onFavouriteClicked: window.toggleFavourite()
                onMoreClicked: button => window.openGameMenu(window.gameKey, button)
            }
        }

        Item {
            id: bar
            width: parent.width
            height: 8 * window.em

            Row {
                x: 5 * window.em
                height: parent.height
                spacing: 4.5 * window.em

                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: window.em

                    Mark {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 3.4 * window.em
                        height: width
                    }

                    Txt {
                        anchors.verticalCenter: parent.verticalCenter
                        em: window.em
                        size: 2.3
                        font.weight: UI.Style.weightLight
                        font.letterSpacing: 0.023 * window.em
                        text: qsTr("Games")
                    }
                }

                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 3.2 * window.em

                    PlainTab {
                        em: window.em
                        text: qsTr("Home")
                        current: window.origin === "home"
                        selected: window.zone === "bar" && window.navIndex === 0
                        onClicked: window.showView("home")
                    }

                    PlainTab {
                        em: window.em
                        text: qsTr("Library")
                        current: window.origin === "library"
                        selected: window.zone === "bar" && window.navIndex === 1
                        onClicked: window.showView("library")
                    }
                }
            }

            Row {
                anchors.right: parent.right
                // Clear of the window's own buttons, which full screen does without.
                anchors.rightMargin: window.couchMode ? 5 * window.em : Math.max(5 * window.em, titleBar.buttons.width + 2 * window.em)
                height: parent.height
                spacing: 4.5 * window.em

                Item {
                    anchors.verticalCenter: parent.verticalCenter
                    width: search.width
                    height: search.height

                    SearchBox {
                        id: search
                        em: window.em
                        onEdited: {
                            if (window.view !== "library") {
                                window.view = "library";
                                window.origin = "library";
                            }
                            window.zone = "page";
                            Library.searchText = text;
                            library.apply("all");
                        }
                        onDismissed: {
                            text = "";
                            Library.searchText = "";
                            library.toStart();
                            window.showView("home");
                        }
                        onConfirmed: window.showView("library")
                    }

                    Ring {
                        em: window.em
                        gap: 0.14
                        thickness: 0.18
                        targetRadius: 0.7 * window.em
                        visible: window.zone === "bar" && window.navIndex === 2
                    }
                }

                Item {
                    id: userChip
                    anchors.verticalCenter: parent.verticalCenter
                    width: chipRow.width
                    height: chipRow.height
                    activeFocusOnTab: true
                    opacity: chipMouse.containsMouse || userMenu.opened ? 1 : 0.92
                    Accessible.role: Accessible.ButtonMenu
                    Accessible.name: qsTr("Menu")
                    Accessible.onPressAction: window.openMenu()
                    Keys.onReturnPressed: window.openMenu()
                    Keys.onSpacePressed: window.openMenu()

                    Row {
                        id: chipRow
                        spacing: 0.9 * window.em

                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 2.3 * 1.5 * window.em
                            height: width
                            radius: 0.5 * 1.5 * window.em
                            color: Qt.rgba(1, 1, 1, chipMouse.containsMouse ? 0.22 : 0.14)

                            Txt {
                                anchors.centerIn: parent
                                em: window.em
                                font.weight: UI.Style.weightMedium
                                text: Shelves.userName.charAt(0).toUpperCase()
                            }
                        }

                        Txt {
                            anchors.verticalCenter: parent.verticalCenter
                            em: window.em
                            text: Shelves.userName
                            width: Math.min(implicitWidth, 16 * window.em)
                            elide: Text.ElideRight
                        }
                    }

                    Ring {
                        em: window.em
                        gap: 0.5
                        thickness: 0.18
                        targetRadius: 0.5 * window.em
                        visible: userChip.activeFocus || (window.zone === "bar" && window.navIndex === 3)
                    }

                    MouseArea {
                        id: chipMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: window.openMenu()
                    }
                }
            }
        }

        StartingScreen {
            id: starting
            anchors.fill: parent
            radius: window.maximised ? 0 : UI.Style.windowRadius
            em: window.em
            shown: window.startingKey.length > 0
        }

        UI.Toast {
            id: toast
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 3 * window.em
        }
    }

    UI.Menu {
        id: userMenu
        onClosed: rest.forceActiveFocus()

        UI.MenuItem {
            iconName: "fullscreen"
            text: window.couchMode ? qsTr("Leave full screen") : qsTr("Full screen")
            shortcutText: "F11"
            onTriggered: window.toggleFullScreen()
        }
        UI.MenuItem {
            iconName: "refresh"
            text: qsTr("Look for new games")
            onTriggered: window.lookAgain()
        }
        UI.MenuItem {
            iconName: "menu-settings"
            text: qsTr("Settings")
            onTriggered: settings.open()
        }
        UI.MenuItem {
            iconName: "info"
            text: qsTr("About Games")
            onTriggered: about.open()
        }
    }

    GameMenu {
        id: gameMenu
        property string key
        running: Shelves.running.includes(key)
        detailed: window.view === "details"
        onClosed: rest.forceActiveFocus()
        onPlayChosen: window.playOrStop(key)
        onDetailsChosen: window.openDetails(key)
        onFavouriteChosen: Shelves.toggleFavourite(key)
        onHideChosen: window.setHidden(key)
        onSourceChosen: window.openInSource(key)
        onUninstallChosen: {
            uninstallDialog.appId = game.appId;
            uninstallDialog.name = game.title;
            uninstallDialog.open();
        }
    }

    UI.Dialog {
        id: uninstallDialog
        property string appId
        property string name
        title: qsTr("Uninstall %1?").arg(name)
        text: qsTr("Steam removes the game from this PC. It stays in your library, and you can install it again at any time.")
        onClosed: rest.forceActiveFocus()
        onOpened: cancelUninstall.forceActiveFocus()

        buttons: [
            UI.Button {
                id: cancelUninstall
                text: qsTr("Cancel")
                onClicked: uninstallDialog.close()
            },
            UI.Button {
                text: qsTr("Uninstall")
                danger: true
                onClicked: {
                    uninstallDialog.close();
                    if (!Launcher.uninstall("Steam", uninstallDialog.appId)) {
                        window.showToast(Say.engine(Launcher.lastError));
                    }
                }
            }
        ]
    }

    SettingsDialog {
        id: settings
        onClosed: rest.forceActiveFocus()
        onMessage: text => window.showToast(text)
    }

    AboutDialog {
        id: about
        onClosed: rest.forceActiveFocus()
    }

    UI.Dialog {
        id: stopDialog
        property string key
        property string name
        title: qsTr("Stop %1?").arg(name)
        text: qsTr("The game closes now. Anything it has not saved is lost.")
        onClosed: rest.forceActiveFocus()
        onOpened: keepButton.forceActiveFocus()

        buttons: [
            UI.Button {
                id: keepButton
                text: qsTr("Keep playing")
                onClicked: stopDialog.close()
            },
            UI.Button {
                text: qsTr("Stop")
                danger: true
                onClicked: {
                    stopDialog.close();
                    if (!Shelves.stop(stopDialog.key)) {
                        window.showToast(qsTr("%1 could not be stopped from here. Close it in its own window.").arg(stopDialog.name));
                    }
                }
            }
        ]
    }
}
