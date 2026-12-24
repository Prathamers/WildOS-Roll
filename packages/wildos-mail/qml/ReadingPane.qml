import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI

// The reading pane (MailMicrosoft.dc): subject, sender, the pictures
// notice, attachments, the message and the reply buttons under it.
Rectangle {
    id: pane

    // Moving to another message keeps the one on screen until the next is
    // ready, then swaps them in one frame and fades only the body in, as
    // Outlook does. Stepping through the list swaps with no fade at all.
    property real bodyOpacity: 1
    NumberAnimation {
        id: bodyFade
        target: pane
        property: "bodyOpacity"
        from: 0
        to: 1
        duration: UI.Style.motionFast
        easing: UI.Style.easeOut
    }
    // Designed mail is turned dark in dark mode, as in Outlook; "Switch
    // background" puts a sender back on their light design.
    readonly property bool darkSheet: UI.Style.dark && message.paper && !message.lightSheet
    property string lastShown: ""
    property bool lastReady: false
    Connections {
        target: message
        function onLoaded() {
            const fresh = message.shownKey !== pane.lastShown;
            if (fresh) {
                keyScroll.stop();
                flick.contentY = 0;
            }
            if (message.ready && (fresh || !pane.lastReady)) {
                if (message.quick) {
                    bodyFade.stop();
                    pane.bodyOpacity = 1;
                } else {
                    bodyFade.restart();
                }
            }
            pane.lastShown = message.shownKey;
            pane.lastReady = message.ready;
        }
    }

    // Find in this message (F4, as in Outlook, where Ctrl+F forwards).
    readonly property bool finding: findBar.opened
    readonly property bool canFind: hasMessage && !previewing && aside === 0
    function openFind() {
        if (!canFind) {
            return;
        }
        const chosen = html.selectedText();
        findBar.open(chosen.indexOf("\n") < 0 && chosen.length < 100 ? chosen : "");
    }
    function closeFind() {
        findBar.close();
        html.forceActiveFocus();
    }
    // Everything unfolded here that has words, from the top down, and where
    // each starts.
    function findPlaces() {
        const list = [{ view: html, top: html.bodyTop }];
        for (let i = 0; i < cards.count; ++i) {
            const card = cards.itemAt(i);
            if (card && card.body) {
                list.push({ view: card.body, top: card.body.start });
            }
        }
        return list;
    }
    Shortcut {
        sequence: "F4"
        enabled: pane.visible && pane.canFind
        onActivated: pane.finding ? findBar.step(1) : pane.openFind()
    }
    Shortcut {
        sequence: "Shift+F4"
        enabled: pane.visible && pane.canFind
        onActivated: pane.finding ? findBar.step(-1) : pane.openFind()
    }

    // The keys Windows readers page and scroll with, eased the way the
    // mouse wheel is (220 ms, Style.easeOut).
    NumberAnimation {
        id: keyScroll
        target: flick
        property: "contentY"
        duration: UI.Style.reducedMotion ? 0 : 220
        easing: UI.Style.easeOut
    }
    function scrollBy(delta) {
        const end = Math.max(0, flick.contentHeight - flick.height);
        const from = keyScroll.running ? keyScroll.to : flick.contentY;
        const to = Math.max(0, Math.min(end, from + delta));
        keyScroll.stop();
        keyScroll.from = flick.contentY;
        keyScroll.to = to;
        keyScroll.start();
    }
    // A screen at a time, keeping a line of the last one in view.
    function scrollPage(forward) {
        scrollBy((forward ? 1 : -1) * Math.max(40, flick.height * 0.9));
    }
    Keys.onPressed: function (event) {
        if (!pane.showing || pane.previewing || (event.modifiers & (Qt.AltModifier | Qt.MetaModifier))) {
            return;
        }
        // Keys the reply being written here doesn't use stay with it.
        const typing = pane.Window.activeFocusItem;
        if (typing && typing.cursorPosition !== undefined && !typing.readOnly) {
            return;
        }
        const ctrl = event.modifiers & Qt.ControlModifier;
        switch (event.key) {
        case Qt.Key_Space:
            if (ctrl) {
                return;
            }
            pane.scrollPage(!(event.modifiers & Qt.ShiftModifier));
            break;
        case Qt.Key_PageDown:
            pane.scrollPage(true);
            break;
        case Qt.Key_PageUp:
            pane.scrollPage(false);
            break;
        case Qt.Key_Down:
            pane.scrollBy(40);
            break;
        case Qt.Key_Up:
            pane.scrollBy(-40);
            break;
        case Qt.Key_Home:
            pane.scrollBy(-flick.contentHeight);
            break;
        case Qt.Key_End:
            pane.scrollBy(flick.contentHeight);
            break;
        default:
            return;
        }
        event.accepted = true;
    }

    property alias view: message
    // The message shown: the list's selection, or one fixed message in its
    // own window.
    property string messageKey: MailEngine.selected
    // With conversations on, a conversation's row shows every message in
    // it, newest first and open at the top, the older ones folded under it
    // (Outlook's default). The newest is the message the pane is built
    // around; the others are cards of their own.
    readonly property var conversation: MailEngine.messages.threadRevision >= 0 ? MailEngine.messages.conversationOf(pane.messageKey) : []
    readonly property string primaryKey: conversation.length > 0 ? conversation[0] : messageKey
    readonly property bool stacked: conversation.length > 1
    onConversationChanged: syncOlder()
    ListModel {
        id: older
    }
    // The folded cards follow the conversation one card at a time, so a
    // reply arriving doesn't fold up the ones open.
    function syncOlder() {
        const keys = pane.conversation.slice(1);
        for (let i = older.count - 1; i >= 0; --i) {
            if (keys.indexOf(older.get(i).key) < 0) {
                older.remove(i);
            }
        }
        for (let i = 0; i < keys.length; ++i) {
            if (i < older.count && older.get(i).key === keys[i]) {
                continue;
            }
            let from = -1;
            for (let j = i + 1; j < older.count; ++j) {
                if (older.get(j).key === keys[i]) {
                    from = j;
                    break;
                }
            }
            if (from >= 0) {
                older.move(from, i, 1);
            } else {
                older.insert(i, { key: keys[i] });
            }
        }
    }

    // Where a reply is written inline (Main.qml moves the compose pane
    // here): under the open message's header, or at the top of a
    // conversation. replyGrow runs 0 to 1 as it opens.
    readonly property Item replySlot: stacked ? topSlot : bodySlot
    property real replyHeight: 0
    property real replyGrow: 0
    // A reply takes the place of the message it answers, which is under its
    // words already; in a conversation the messages stay below it.
    readonly property real replyRoom: Math.max(380, flick.height - bodySlot.y - 44)
    readonly property real aside: stacked ? 0 : replyGrow
    // Brings the reply into view as it opens.
    function revealReply() {
        keyScroll.stop();
        flick.contentY = Math.max(0, Math.min(pane.replySlot.y - 12, flick.contentHeight - flick.height));
    }

    // source is the message answered: the open one, or one unfolded in a
    // conversation.
    signal reply(string mode, var source)
    // A draft opened from Drafts: carry on writing it.
    signal editDraft()
    signal moreMenu(real x, real y, Item from)
    // text is what the message shows for the link.
    signal openLink(string url, string text)
    // Add to contacts, from the sender's menu.
    signal addContact(string name, string address)
    // An invitation's Forward: the .ics to attach to a new message.
    signal forwardInvitation(url file, string title)
    signal saved(string path)
    // The back arrow of a narrow window, where the message takes the list's
    // place.
    property bool showBack: false
    signal back()

    radius: UI.Style.radiusPanel
    color: MailStyle.pane
    border.width: 1
    border.color: UI.Style.borderSubtle
    clip: true

    MessageView {
        id: message
        key: pane.primaryKey
        onAttachmentSaved: function (path) {
            pane.saved(path);
        }
    }

    // An attachment being looked at over the message. Another message, or a
    // reply opening here, puts it away.
    readonly property bool previewing: attachmentView.opened
    function previewAttachment(source, index) {
        attachmentView.show(source, index, true);
    }
    function closePreview() {
        attachmentView.close();
    }
    function previewBack() {
        attachmentView.back();
    }
    onPrimaryKeyChanged: {
        closePreview();
        findBar.close();
    }
    onAsideChanged: {
        if (aside > 0) {
            findBar.close();
        }
    }
    onReplyGrowChanged: {
        if (replyGrow > 0 && previewing) {
            closePreview();
        }
    }

    // The whole message is in: what printing and the menus need.
    readonly property bool hasMessage: message.ready && message.error.length === 0
    // Something to show, if only the header from the list while the body
    // is on its way.
    readonly property bool showing: message.shownKey.length > 0 && message.error.length === 0

    signal printFailed()

    function print() {
        if (hasMessage && !html.print()) {
            pane.printFailed();
        }
    }

    // Nothing selected (MailMsStates.dc).
    ColumnLayout {
        anchors.centerIn: parent
        visible: message.key.length === 0
        spacing: 6

        MailIcon {
            Layout.alignment: Qt.AlignHCenter
            name: "mail"
            size: 40
            strokeWidth: 1.4
            color: UI.Style.inkSubtle
        }
        UI.Label {
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("Select a message to read")
            size: 15
            font.weight: UI.Style.weightSemiBold
        }
        UI.Label {
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("Nothing is selected")
            size: 13
            color: UI.Style.inkMuted
        }
    }

    ColumnLayout {
        anchors.centerIn: parent
        width: parent.width - 80
        visible: message.key.length > 0 && !message.loading && message.error.length > 0
        spacing: 8

        UI.Label {
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("This message couldn't be opened")
            size: 15
            font.weight: UI.Style.weightSemiBold
        }
        UI.Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: MailEngine.online ? message.error : qsTr("It hasn't been downloaded yet. It will open once you're back online.")
            size: 13
            color: UI.Style.inkMuted
        }
        UI.LinkButton {
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("Try again")
            size: 13
            onClicked: message.reload()
        }
    }

    Flickable {
        id: flick
        anchors.fill: parent
        visible: pane.showing
        contentWidth: width
        contentHeight: pane.stacked ? olderCards.y + olderCards.height + 24 : header.height + (html.contentHeight + footer.height + 24) * (1 - pane.aside)
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        QQC.ScrollBar.vertical: UI.ScrollBar {}

        ColumnLayout {
            id: header
            width: flick.width
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 16
                Layout.leftMargin: pane.showBack ? 56 : 22
                Layout.rightMargin: 22
                Layout.bottomMargin: 10
                spacing: 10

                UI.Label {
                    Layout.fillWidth: true
                    text: message.subject.length > 0 ? message.subject : qsTr("(No subject)")
                    size: 19
                    font.weight: UI.Style.weightSemiBold
                    wrapMode: Text.WordWrap
                }
                Rectangle {
                    visible: message.accountName.length > 0
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 4
                    implicitWidth: tag.implicitWidth + 16
                    implicitHeight: tag.implicitHeight + 4
                    radius: 4
                    color: UI.Style.accentChip

                    UI.Label {
                        id: tag
                        anchors.centerIn: parent
                        text: message.accountName
                        size: 11.5
                        color: UI.Style.accentText
                    }
                }
            }

            // The message's categories, read again whenever a row changes,
            // as categorising happens from the list and the menus.
            CategoryTags {
                id: openTags
                property int revision: 0
                Layout.fillWidth: true
                Layout.leftMargin: 22
                Layout.rightMargin: 22
                Layout.bottomMargin: 10
                model: openTags.revision >= 0 && message.shownKey.length > 0 ? MailEngine.messages.categoriesOf(message.shownKey) : []
                Connections {
                    target: MailEngine.messages
                    function onDataChanged() {
                        openTags.revision++;
                    }
                    function onCategoriesChanged() {
                        openTags.revision++;
                    }
                }
            }

            // A reply being written in a conversation, at the top of it.
            Item {
                id: topSlot
                Layout.fillWidth: true
                Layout.leftMargin: 14
                Layout.rightMargin: 14
                Layout.bottomMargin: implicitHeight > 0 ? 12 : 0
                implicitHeight: pane.stacked ? pane.replyHeight * pane.replyGrow : 0
                clip: true
            }

            Details {
                id: primaryDetails
                Layout.fillWidth: true
                mail: message
                onReply: function (mode) {
                    pane.reply(mode, message);
                }
                onMoreMenu: function (x, y, from) {
                    pane.moreMenu(x, y, from);
                }
                onEditDraft: pane.editDraft()
                onWriteTo: address => pane.openLink("mailto:" + address, address)
                onAddContact: (name, address) => pane.addContact(name, address)
                onPreview: function (index) {
                    pane.previewAttachment(message, index);
                }
                onForwardInvitation: function (file, title) {
                    pane.forwardInvitation(file, title);
                }
            }

            // A reply being written, under the message it answers and above
            // its words, as in Outlook.
            Item {
                id: bodySlot
                Layout.fillWidth: true
                Layout.leftMargin: 14
                Layout.rightMargin: 14
                Layout.topMargin: implicitHeight > 0 ? 12 : 0
                implicitHeight: pane.stacked ? 0 : pane.replyHeight * pane.replyGrow
                clip: true
            }

            Item {
                Layout.fillWidth: true
                implicitHeight: 20
            }
        }


        // Something to look at once the wait is long enough to notice: the
        // shape of a message, pulsing, until the real one is in.
        Column {
            id: skeleton
            x: 26
            y: header.height
            width: Math.min(flick.width - 52, 560)
            spacing: 12
            visible: opacity > 0
            opacity: message.slow && !message.ready ? 1 : 0
            Behavior on opacity {
                NumberAnimation {
                    duration: UI.Style.motionFast
                    easing: UI.Style.easeOut
                }
            }

            Repeater {
                model: [1, 0.92, 0.97, 0.6, 0.85]
                delegate: Rectangle {
                    required property real modelData
                    width: skeleton.width * modelData
                    height: 12
                    radius: 6
                    color: UI.Style.surfaceTile
                    opacity: pulse.value
                }
            }

            QtObject {
                id: pulse
                property real value: 1
            }
            SequentialAnimation {
                running: skeleton.visible && !UI.Style.reducedMotion
                loops: Animation.Infinite
                NumberAnimation {
                    target: pulse
                    property: "value"
                    from: 1
                    to: 0.45
                    duration: 600
                    easing.type: Easing.InOutSine
                }
                NumberAnimation {
                    target: pulse
                    property: "value"
                    from: 0.45
                    to: 1
                    duration: 600
                    easing.type: Easing.InOutSine
                }
            }
        }

        // Designed mail sits on white paper, as its sender saw it.
        Rectangle {
            visible: message.paper && !pane.darkSheet && html.contentHeight > 0 && pane.aside < 1
            opacity: pane.bodyOpacity * (1 - pane.aside)
            x: 14
            y: header.height - 6
            width: flick.width - 28
            height: html.contentHeight + 32
            radius: UI.Style.radiusSm
            color: "#ffffff"
        }

        // The message itself. It stays in view while the pane scrolls and
        // draws the part of the message that is on screen.
        HtmlView {
            id: html
            readonly property real bodyTop: header.height + (paper ? 10 : 0)
            x: paper ? 30 : 26
            width: Math.min(flick.width - x * 2, message.paper ? 100000 : 680)
            // Never past the message's end, where a conversation's older
            // messages follow.
            readonly property real shownTop: Math.min(Math.max(bodyTop, flick.contentY), bodyTop + contentHeight)
            y: shownTop
            height: Math.max(0, Math.min(bodyTop + contentHeight, flick.contentY + flick.height) - shownTop)
            contentY: Math.max(0, flick.contentY - bodyTop)
            visible: pane.aside < 1
            opacity: pane.bodyOpacity * (1 - pane.aside)
            message: message
            html: message.html
            paper: message.paper && !pane.darkSheet
            darken: message.paper && pane.darkSheet
            surfaceColor: MailStyle.paneSolid
            allowRemote: message.showPictures
            textColor: UI.Style.ink
            linkColor: UI.Style.accent
            quoteColor: UI.Style.inkMuted
            selectionColor: Qt.rgba(UI.Style.accent.r, UI.Style.accent.g, UI.Style.accent.b, html.paper ? 0.28 : 0.36)
            fontSize: 14.5 * UI.Style.textScale * MailPrefs.textScale
            findText: findBar.words
            findColor: findBar.colour
            findCurrentColor: findBar.currentColour
            findCurrentInk: findBar.currentInk
            onLinkActivated: function (url, text) {
                pane.openLink(url, text);
            }
            onContextRequested: function (link, x, y) {
                bodyMenu.link = link;
                bodyMenu.linkText = html.hoveredLinkText;
                bodyMenu.popup(html, x, y);
            }
        }

        // Selecting past the top or bottom scrolls the message, as on Windows.
        Timer {
            interval: 16
            repeat: true
            running: html.dragScroll !== 0
            onTriggered: flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height, flick.contentY + html.dragScroll))
        }

        RowLayout {
            id: footer
            y: html.bodyTop + html.contentHeight + (html.paper ? 34 : 6)
            x: 26
            spacing: 8
            visible: pane.hasMessage && pane.aside < 1
            opacity: pane.bodyOpacity * (1 - pane.aside)

            UI.Button {
                text: qsTr("Reply")
                iconName: "back"
                size: "small"
                onClicked: pane.reply("reply", message)
            }
            UI.Button {
                text: qsTr("Reply all")
                size: "small"
                onClicked: pane.reply("replyAll", message)
            }
            UI.Button {
                text: qsTr("Forward")
                iconName: "forward"
                size: "small"
                onClicked: pane.reply("forward", message)
            }
        }

        // The rest of a conversation, newest first.
        Column {
            id: olderCards
            visible: pane.stacked
            y: footer.y + footer.height + 18
            width: flick.width

            Repeater {
                id: cards
                model: older
                delegate: Card {
                    width: olderCards.width
                    contentTop: olderCards.y + y
                    view: flick
                    finder: findBar
                    onFind: pane.openFind()
                    onReply: function (mode, source) {
                        pane.reply(mode, source);
                    }
                    onOpenLink: function (url, text) {
                        pane.openLink(url, text);
                    }
                    onAddContact: (name, address) => pane.addContact(name, address)
                    onForwardInvitation: function (file, title) {
                        pane.forwardInvitation(file, title);
                    }
                    onSaved: function (path) {
                        pane.saved(path);
                    }
                    onPreview: function (source, index) {
                        pane.previewAttachment(source, index);
                    }
                }
            }
        }
    }

    UI.Menu {
        id: bodyMenu
        property string link
        property string linkText
        entries: [
            { text: qsTr("Copy"), icon: "copy", enabled: html.hasSelection, run: () => html.copy() },
            { text: qsTr("Select all"), run: () => html.selectAll() },
            { separator: true },
            { text: qsTr("Open link"), icon: "external", enabled: bodyMenu.link.length > 0, run: () => pane.openLink(bodyMenu.link, bodyMenu.linkText) },
            { text: qsTr("Copy link address"), icon: "link", enabled: bodyMenu.link.length > 0, run: () => message.copyToClipboard(bodyMenu.link.replace(/^mailto:/, "")) },
            { separator: true },
            { text: qsTr("Find in this message"), shortcut: "F4", run: () => pane.openFind() },
            { text: qsTr("Copy the message's text"), icon: "copy", run: () => message.copyText() }
        ]
    }

    // Stays put while the message scrolls under it, on the pane's own
    // colour so text never shows through.
    Rectangle {
        visible: pane.showBack
        x: 10
        y: 10
        width: 38
        height: 36
        radius: UI.Style.radiusSm
        color: UI.Style.windowOpaque
        z: 5

        UI.IconButton {
            anchors.centerIn: parent
            iconName: "back"
            tip: qsTr("Back to the list")
            onClicked: pane.back()
        }
    }

    // Where a link really goes, before it is clicked.
    Rectangle {
        visible: html.hoveredLink.length > 0
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 8
        width: Math.min(linkText.implicitWidth + 16, parent.width - 16)
        height: 26
        radius: UI.Style.radiusXs
        color: UI.Style.windowOpaque
        border.width: 1
        border.color: UI.Style.borderMenu

        UI.Label {
            id: linkText
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            verticalAlignment: Text.AlignVCenter
            text: html.hoveredLink
            size: 12
            elide: Text.ElideMiddle
        }
    }

    FindBar {
        id: findBar
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.rightMargin: 18
        anchors.topMargin: 10
        z: 6
        places: pane.findPlaces
        scrolled: flick.contentY
        onReveal: function (y, height) {
            // Clear of the bar itself and of the bottom edge.
            if (y < flick.contentY + 60 || y + height > flick.contentY + flick.height - 24) {
                pane.scrollBy(y - flick.height / 3 - (keyScroll.running ? keyScroll.to : flick.contentY));
            }
        }
        onClosed: pane.closeFind()
    }

    AttachmentView {
        id: attachmentView
        anchors.fill: parent
        z: 10
        onSaved: path => pane.saved(path)
        onOpenLink: function (url, text) {
            pane.openLink(url, text);
        }
    }

    // An older message of a conversation: one line with its sender, first
    // words and time, which unfolds into the whole message. Its MessageView
    // is only made when it is first unfolded.
    component Card: Item {
        id: card
        required property string key
        property Flickable view
        property FindBar finder
        readonly property HtmlView body: full.item ? full.item.words : null
        // Where the card starts in the pane's scrolling content.
        property real contentTop: 0
        readonly property var info: MailEngine.messages.threadRevision >= 0 ? MailEngine.messages.brief(card.key) : ({})
        // Unread messages come unfolded, as in Outlook.
        property bool unfolded: false
        Component.onCompleted: unfolded = info.unread === true
        signal reply(string mode, var source)
        signal openLink(string url, string text)
        signal addContact(string name, string address)
        signal find()
        signal preview(var source, int index)
        signal forwardInvitation(url file, string title)
        signal saved(string path)

        implicitHeight: (unfolded && full.item ? full.item.height : folded.height) + 1

        Rectangle {
            x: 14
            width: parent.width - 28
            height: 1
            color: UI.Style.borderSubtle
        }

        Rectangle {
            id: folded
            visible: !card.unfolded
            x: 14
            y: 1
            width: parent.width - 28
            height: 58
            radius: UI.Style.radiusSm
            color: foldedMouse.containsMouse ? MailStyle.paneHover : "transparent"

            MouseArea {
                id: foldedMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                Accessible.role: Accessible.Button
                Accessible.name: (card.info.from || "") + ", " + (card.info.time || "")
                onClicked: card.unfolded = true
            }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 12

                SenderBadge {
                    size: 32
                    initials: card.info.initials || ""
                    colourIndex: card.info.avatar || 0
                    image: SenderImages.revision >= 0 ? SenderImages.imageFor(card.info.fromAddress || "", false) : ""
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    UI.Label {
                        Layout.fillWidth: true
                        text: card.info.from || ""
                        size: 13.5
                        font.weight: card.info.unread ? UI.Style.weightBold : UI.Style.weightSemiBold
                        elide: Text.ElideRight
                    }
                    UI.Label {
                        Layout.fillWidth: true
                        text: card.info.preview || ""
                        size: 12.5
                        color: UI.Style.inkMuted
                        elide: Text.ElideRight
                        maximumLineCount: 1
                    }
                }
                UI.Label {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 2
                    text: card.info.time || ""
                    size: 12
                    color: UI.Style.inkMuted
                }
            }
        }

        Loader {
            id: full
            y: 1
            width: card.width
            active: card.unfolded
            visible: card.unfolded
            sourceComponent: Item {
                id: opened
                readonly property HtmlView words: body
                height: foot.y + foot.height + 16

                MessageView {
                    id: cardMail
                    key: card.key
                    onAttachmentSaved: function (path) {
                        card.saved(path);
                    }
                }

                Details {
                    id: cardDetails
                    y: 8
                    width: parent.width
                    mail: cardMail
                    canMore: false
                    foldable: true
                    onFold: card.unfolded = false
                    onWriteTo: address => card.openLink("mailto:" + address, address)
                    onAddContact: (name, address) => card.addContact(name, address)
                    onPreview: function (index) {
                        card.preview(cardMail, index);
                    }
                    onReply: function (mode) {
                        card.reply(mode, cardMail);
                    }
                    onForwardInvitation: function (file, title) {
                        card.forwardInvitation(file, title);
                    }
                }

                readonly property real bodyTop: cardDetails.y + cardDetails.height + 16 + (body.paper ? 10 : 0)
                Rectangle {
                    visible: cardMail.paper && !cardDetails.darkSheet && body.contentHeight > 0
                    x: 14
                    y: opened.bodyTop - 6 - (body.paper ? 10 : 0)
                    width: parent.width - 28
                    height: body.contentHeight + 32
                    radius: UI.Style.radiusSm
                    color: "#ffffff"
                }
                // Drawn like the open message: only the part on screen.
                HtmlView {
                    id: body
                    readonly property real start: card.contentTop + 1 + opened.bodyTop
                    readonly property real shownTop: card.view ? Math.min(Math.max(start, card.view.contentY), start + contentHeight) : start
                    x: paper ? 30 : 26
                    width: Math.min(opened.width - x * 2, cardMail.paper ? 100000 : 680)
                    y: shownTop - card.contentTop - 1
                    height: card.view ? Math.max(0, Math.min(start + contentHeight, card.view.contentY + card.view.height) - shownTop) : 0
                    contentY: Math.max(0, shownTop - start)
                    message: cardMail
                    html: cardMail.html
                    paper: cardMail.paper && !cardDetails.darkSheet
                    darken: cardMail.paper && cardDetails.darkSheet
                    surfaceColor: MailStyle.paneSolid
                    allowRemote: cardMail.showPictures
                    textColor: UI.Style.ink
                    linkColor: UI.Style.accent
                    quoteColor: UI.Style.inkMuted
                    selectionColor: Qt.rgba(UI.Style.accent.r, UI.Style.accent.g, UI.Style.accent.b, body.paper ? 0.28 : 0.36)
                    fontSize: 14.5 * UI.Style.textScale * MailPrefs.textScale
                    findText: card.finder ? card.finder.words : ""
                    findColor: card.finder.colour
                    findCurrentColor: card.finder.currentColour
                    findCurrentInk: card.finder.currentInk
                    onLinkActivated: function (url, text) {
                        card.openLink(url, text);
                    }
                    onContextRequested: function (link, x, y) {
                        cardMenu.link = link;
                        cardMenu.linkText = body.hoveredLinkText;
                        cardMenu.popup(body, x, y);
                    }
                }

                RowLayout {
                    id: foot
                    y: opened.bodyTop + body.contentHeight + (body.paper ? 34 : 6)
                    x: 26
                    spacing: 8
                    visible: cardDetails.hasMessage

                    UI.Button {
                        text: qsTr("Reply")
                        iconName: "back"
                        size: "small"
                        onClicked: card.reply("reply", cardMail)
                    }
                    UI.Button {
                        text: qsTr("Reply all")
                        size: "small"
                        onClicked: card.reply("replyAll", cardMail)
                    }
                    UI.Button {
                        text: qsTr("Forward")
                        iconName: "forward"
                        size: "small"
                        onClicked: card.reply("forward", cardMail)
                    }
                }

                UI.Menu {
                    id: cardMenu
                    property string link
                    property string linkText
                    entries: [
                        { text: qsTr("Copy"), icon: "copy", enabled: body.hasSelection, run: () => body.copy() },
                        { text: qsTr("Select all"), run: () => body.selectAll() },
                        { separator: true },
                        { text: qsTr("Open link"), icon: "external", enabled: cardMenu.link.length > 0, run: () => card.openLink(cardMenu.link, cardMenu.linkText) },
                        { text: qsTr("Copy link address"), icon: "link", enabled: cardMenu.link.length > 0, run: () => cardMail.copyToClipboard(cardMenu.link.replace(/^mailto:/, "")) },
                        { separator: true },
                        { text: qsTr("Find in this message"), shortcut: "F4", run: () => card.find() },
                        { text: qsTr("Copy the message's text"), icon: "copy", run: () => cardMail.copyText() }
                    ]
                }
            }
        }
    }

    // A message's sender and the buttons to answer it, then the notices and
    // attachments above its words: for the open message, and for each one
    // unfolded in a conversation.
    component Details: ColumnLayout {
        id: details
        required property MessageView mail
        // Designed mail is turned dark in dark mode, as in Outlook; "Switch
        // background" puts a sender back on their light design.
        readonly property bool darkSheet: UI.Style.dark && mail.paper && !mail.lightSheet
        property bool canMore: true
        // In a conversation, a click on the sender folds the message up.
        property bool foldable: false
        readonly property bool hasMessage: mail.ready && mail.error.length === 0
        signal reply(string mode)
        signal moreMenu(real x, real y, Item from)
        signal editDraft()
        signal writeTo(string address)
        signal addContact(string name, string address)
        signal preview(int index)
        signal forwardInvitation(url file, string title)
        signal fold()
        spacing: 0

        Connections {
            target: details.mail
            function onUnsubscribeFinished(done, openUrl) {
                if (!done && openUrl.length > 0) {
                    Qt.openUrlExternally(openUrl);
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            implicitHeight: senderRow.implicitHeight + 24
            radius: UI.Style.radiusSm
            color: UI.Style.surfaceRest

            MouseArea {
                anchors.fill: parent
                enabled: details.foldable
                cursorShape: details.foldable ? Qt.PointingHandCursor : Qt.ArrowCursor
                onClicked: details.fold()
            }

            RowLayout {
                id: senderRow
                anchors.fill: parent
                anchors.margins: 12
                spacing: 12

                TapHandler {
                    acceptedButtons: Qt.RightButton
                    enabled: details.mail.fromAddress.indexOf("@") > 0
                    onTapped: eventPoint => {
                        // The name and picture, not the space beside them.
                        if (eventPoint.position.x <= fromLabel.mapToItem(senderRow, 0, 0).x + Math.max(fromLabel.implicitWidth, 60)) {
                            senderMenu.popup(senderRow, eventPoint.position.x, eventPoint.position.y);
                        }
                    }
                }
                UI.Menu {
                    id: senderMenu
                    entries: [
                        { text: qsTr("New message"), icon: "mail", run: () => details.writeTo(details.mail.fromAddress) },
                        { text: qsTr("Add to contacts"), icon: "account", run: () => details.addContact(details.mail.fromName, details.mail.fromAddress) },
                        { separator: true },
                        { text: qsTr("Copy"), icon: "copy", run: () => details.mail.copyToClipboard(details.mail.fromAddress) }
                    ]
                }

                SenderBadge {
                    id: senderBadge
                    size: 40
                    // Opening a details.mail never asks for a logo; the list
                    // already did when the sender showed there.
                    image: SenderImages.revision >= 0 ? SenderImages.imageFor(details.mail.fromAddress, false) : ""
                    Component.onCompleted: refresh()
                    function refresh() {
                        initials = MailEngine.initialsOf(details.mail.fromName.length > 0 ? details.mail.fromName : details.mail.fromAddress);
                        colourIndex = MailEngine.colourOf(details.mail.fromAddress);
                    }
                    Connections {
                        target: details.mail
                        function onLoaded() {
                            senderBadge.refresh();
                        }
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2

                    UI.Label {
                        id: fromLabel
                        Layout.fillWidth: true
                        text: details.mail.fromName
                        size: 14
                        font.weight: UI.Style.weightSemiBold
                        elide: Text.ElideRight

                        UI.Tooltip {
                            visible: fromHover.hovered && !senderMenu.opened
                            text: details.mail.fromAddress
                            // By the name, not halfway along the row.
                            x: Math.min(fromLabel.implicitWidth, fromLabel.width) / 2 - width / 2
                        }
                        HoverHandler {
                            id: fromHover
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        UI.Label {
                            Layout.fillWidth: true
                            visible: details.mail.ready
                            text: qsTr("To: %1").arg(details.mail.to) + (details.mail.cc.length > 0 ? qsTr("   Cc: %1").arg(details.mail.cc) : "")
                            size: 12
                            color: UI.Style.inkMuted
                            elide: Text.ElideRight
                        }
                        // From the list's own header (List-Unsubscribe),
                        // as Outlook and Gmail offer it.
                        UI.LinkButton {
                            visible: details.mail.ready && details.mail.canUnsubscribe
                            enabled: !details.mail.unsubscribed
                            text: details.mail.unsubscribed ? qsTr("Unsubscribed") : qsTr("Unsubscribe")
                            size: 12
                            onClicked: unsubscribeConfirm.open()
                        }
                    }
                }

                ColumnLayout {
                    spacing: 2

                    Row {
                        Layout.alignment: Qt.AlignRight
                        CommandButton {
                            visible: details.mail.ready && details.mail.paper && UI.Style.dark
                            iconOnly: true
                            iconName: details.darkSheet ? "sun" : "moon"
                            tip: qsTr("Switch background")
                            onClicked: details.mail.lightSheet = !details.mail.lightSheet
                        }
                        CommandButton {
                            enabled: details.hasMessage
                            iconOnly: true
                            iconName: "reply"
                            tip: qsTr("Reply")
                            onClicked: details.reply("reply")
                        }
                        CommandButton {
                            enabled: details.hasMessage
                            iconOnly: true
                            iconName: "reply-all"
                            tip: qsTr("Reply all")
                            onClicked: details.reply("replyAll")
                        }
                        CommandButton {
                            enabled: details.hasMessage
                            iconOnly: true
                            iconName: "forward"
                            tip: qsTr("Forward")
                            onClicked: details.reply("forward")
                        }
                        CommandButton {
                            id: moreButton
                            visible: details.canMore
                            iconOnly: true
                            iconName: "more"
                            tip: qsTr("More actions")
                            onClicked: details.moreMenu(0, height + 4, moreButton)
                        }
                    }
                    UI.Label {
                        Layout.alignment: Qt.AlignRight
                        text: details.mail.date
                        size: 12
                        color: UI.Style.inkMuted
                    }
                }
            }
        }

        SenderNotice {
            visible: warning.length > 0 || note.length > 0
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.topMargin: visible ? 10 : 0
            warning: details.mail.senderWarning
            note: details.mail.senderNote
        }

        InvitationCard {
            onForwardRequested: function (file, title) {
                details.forwardInvitation(file, title);
            }
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.topMargin: visible ? 10 : 0
            ics: details.hasMessage ? details.mail.calendarData : ""
            messageKey: details.mail.shownKey
            accountId: details.mail.shownKey.split("\u001f")[0]
            myEmail: {
                const a = MailEngine.account(accountId);
                return a && a.email ? a.email : "";
            }
        }

        // A draft reads as Outlook shows one, with the way back into it.
        Rectangle {
            visible: details.hasMessage && MailEngine.isDraft(details.mail.shownKey)
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.topMargin: 10
            implicitHeight: draftNotice.implicitHeight + 16
            radius: UI.Style.radiusXs
            color: UI.Style.accentSoft
            border.width: 1
            border.color: Qt.alpha(UI.Style.accent, 0.3)

            RowLayout {
                id: draftNotice
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 10

                MailIcon {
                    name: "edit"
                    size: 15
                    color: UI.Style.accentText
                }
                UI.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    size: 12.5
                    text: qsTr("This message hasn't been sent.")
                }
                UI.LinkButton {
                    text: qsTr("Edit draft")
                    size: 13
                    onClicked: details.editDraft()
                }
            }
        }

        // Signed and encrypted mail. Not made for the rest.
        Loader {
            active: Object.keys(details.mail.protection).length > 0
            visible: active && item !== null && item.needed
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.topMargin: 10
            sourceComponent: ProtectionNote {
                mail: details.mail
            }
        }

        // A read receipt the sender asked for, answered as Outlook asks:
        // send one or don't. Never sent without the person saying so.
        Rectangle {
            visible: details.mail.receiptRequested
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.topMargin: 10
            implicitHeight: receiptNotice.implicitHeight + 16
            radius: UI.Style.radiusXs
            color: UI.Style.accentSoft
            border.width: 1
            border.color: Qt.alpha(UI.Style.accent, 0.3)

            RowLayout {
                id: receiptNotice
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 10

                MailIcon {
                    name: "read-unread"
                    size: 15
                    color: UI.Style.accentText
                }
                UI.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    size: 12.5
                    text: qsTr("%1 asked for a read receipt. Do you want to send one?").arg(details.mail.fromName || details.mail.fromAddress)
                }
                UI.LinkButton {
                    text: qsTr("Send receipt")
                    size: 13
                    onClicked: details.mail.answerReceipt(true)
                }
                UI.LinkButton {
                    text: qsTr("Don't send")
                    size: 13
                    onClicked: details.mail.answerReceipt(false)
                }
            }
        }

        // Pictures from the web wait for the person (MailMicrosoft.dc).
        Rectangle {
            visible: details.mail.remoteImages > 0
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.topMargin: 10
            implicitHeight: notice.implicitHeight + 16
            radius: UI.Style.radiusXs
            color: details.mail.showPictures ? UI.Style.successSoft : UI.Style.warningSoft
            border.width: 1
            border.color: details.mail.showPictures ? Qt.alpha(UI.Style.success, 0.3) : Qt.alpha(UI.Style.warning, 0.3)

            RowLayout {
                id: notice
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 10

                MailIcon {
                    name: "shield"
                    size: 15
                    color: details.mail.showPictures ? UI.Style.success : UI.Style.warning
                }
                UI.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    size: 12.5
                    text: !details.mail.showPictures ? qsTr("Pictures from the web are blocked so the sender can't track when you read this.")
                        : details.mail.trackers === 1 ? qsTr("Pictures are showing. 1 tracker is still blocked.")
                        : details.mail.trackers > 1 ? qsTr("Pictures are showing. %1 trackers are still blocked.").arg(details.mail.trackers)
                        : qsTr("Pictures are showing. The sender can tell you opened this.")
                }
                UI.LinkButton {
                    visible: !details.mail.showPictures
                    text: qsTr("Show pictures")
                    size: 13
                    onClicked: details.mail.showPictures = true
                }
                // Outlook's safe senders: this sender, or everyone at
                // their domain, without asking again.
                CommandButton {
                    visible: details.mail.fromAddress.indexOf("@") > 0
                    implicitHeight: 26
                    implicitWidth: 26
                    iconOnly: true
                    iconName: "chevron-down"
                    tip: qsTr("More actions")
                    menu: picturesMenu
                }
            }

            UI.Menu {
                id: picturesMenu
                entries: details.mail.picturesTrusted
                    ? [{ text: qsTr("Stop always showing pictures from %1").arg(details.mail.fromAddress), run: () => details.mail.distrustPictures() }]
                    : [{ text: qsTr("Always show pictures from %1").arg(details.mail.fromAddress), run: () => details.mail.trustPictures(false) },
                       { text: qsTr("Always show pictures from %1").arg(details.mail.senderDomain), run: () => details.mail.trustPictures(true) }]
            }
        }

        Flow {
            visible: details.mail.attachments.length > 0
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.topMargin: 12
            spacing: 8

            Repeater {
                model: details.mail.attachments

                delegate: AttachmentTile {
                    id: tile
                    required property var modelData
                    width: 250
                    name: modelData.name
                    type: modelData.type
                    note: modelData.size
                    thumbnail: details.mail.thumbnails[modelData.index] || ""
                    fileFor: () => details.mail.previewFile(modelData.index)
                    onPreview: details.preview(modelData.index)
                    onOpenFile: details.mail.openAttachment(modelData.index)
                    menu: [
                        { text: qsTr("Preview"), run: () => details.preview(tile.modelData.index) },
                        { text: qsTr("Open"), run: () => details.mail.openAttachment(tile.modelData.index) },
                        { text: qsTr("Save to Downloads"), run: () => details.mail.saveAttachment(tile.modelData.index) },
                        { separator: true },
                        { text: qsTr("Save all to Downloads"), enabled: details.mail.attachments.length > 1, run: () => details.mail.saveAllAttachments() }
                    ]
                }
            }
        }

        UI.Dialog {
            id: unsubscribeConfirm
            title: qsTr("Unsubscribe from %1?").arg(details.mail.fromName || details.mail.fromAddress)
            text: qsTr("Mail will ask the sender to take you off this mailing list.")
            buttons: [
                UI.Button {
                    kind: "primary"
                    text: qsTr("Unsubscribe")
                    onClicked: {
                        details.mail.unsubscribe();
                        unsubscribeConfirm.close();
                    }
                },
                UI.Button {
                    text: qsTr("Cancel")
                    onClicked: unsubscribeConfirm.close()
                }
            ]
        }
    }
}
