pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI

// An attached file looked at without leaving Mail, over the message it came
// with, as in Outlook's reading pane. Pictures, PDFs, Office documents, web
// pages and text are shown; anything else says so and can be opened.
Rectangle {
    id: view

    // Where the files are: a MessageView or a Composer.
    property var mail: null
    property int index: -1
    property bool canSave: true
    readonly property bool opened: index >= 0
    readonly property var files: mail ? mail.attachments : []
    readonly property int place: files.findIndex(f => f.index === index)
    readonly property var file: place >= 0 ? files[place] : ({ name: "", size: "", type: "" })
    property url source

    signal openLink(string url, string text)
    // A PDF can point at files and programs on this PC; only the web and
    // email addresses are followed. text is the link's words, if known.
    function follow(url, text) {
        if (/^(https?|mailto):/i.test(url)) {
            openLink(url, text || "");
        }
    }

    function show(from, number, clicked) {
        mail = from;
        index = number;
        source = from.previewFile(number);
        if (clicked) {
            secondClick.restart();
        }
        forceActiveFocus();
    }
    function step(by) {
        const next = files[place + by];
        if (next) {
            show(mail, next.index, false);
        }
    }
    // Esc and Back put away one layer at a time.
    function back() {
        if (stage.item && stage.item.deeper) {
            stage.item.closeDeeper();
        } else {
            close();
        }
    }
    signal closed()
    signal saved(string path)
    function close() {
        index = -1;
        source = "";
        mail = null;
        closed();
    }
    // Removed from the message being written, or another message is shown.
    onPlaceChanged: {
        if (opened && place < 0) {
            Qt.callLater(() => {
                if (view.opened && view.place < 0) {
                    view.close();
                }
            });
        }
    }

    visible: opened
    color: MailStyle.paneSolid
    border.width: 1
    border.color: UI.Style.borderSubtle
    radius: UI.Style.radiusPanel
    clip: true

    Accessible.role: Accessible.Pane
    Accessible.name: file.name
    Keys.onPressed: function (event) {
        if (event.key === Qt.Key_Left) {
            view.step(-1);
        } else if (event.key === Qt.Key_Right) {
            view.step(1);
        } else if (event.key === Qt.Key_Escape) {
            view.back();
        } else {
            return;
        }
        event.accepted = true;
    }

    AttachmentPreview {
        id: peek
        url: view.source
    }

    // Nothing under the preview takes a click or the wheel.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        hoverEnabled: true
        onWheel: wheel => wheel.accepted = true
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 1
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 10
            Layout.rightMargin: 10
            Layout.topMargin: 8
            Layout.bottomMargin: 8
            spacing: 6

            UI.IconButton {
                iconName: "back"
                tip: qsTr("Back")
                onClicked: view.close()
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 4
                spacing: 0
                UI.Label {
                    Layout.fillWidth: true
                    text: view.file.name
                    size: 14
                    font.weight: UI.Style.weightSemiBold
                    elide: Text.ElideMiddle
                }
                UI.Label {
                    Layout.fillWidth: true
                    text: view.file.size
                    size: 11.5
                    color: UI.Style.inkMuted
                    elide: Text.ElideRight
                }
            }
            UI.IconButton {
                visible: view.files.length > 1
                enabled: view.place > 0
                iconName: "chevron-left"
                tip: qsTr("Previous")
                onClicked: view.step(-1)
            }
            UI.IconButton {
                visible: view.files.length > 1
                enabled: view.place < view.files.length - 1
                iconName: "chevron-right"
                tip: qsTr("Next")
                onClicked: view.step(1)
            }
            UI.IconButton {
                visible: view.canSave
                iconName: "download"
                tip: qsTr("Save to Downloads")
                onClicked: view.mail.saveAttachment(view.index)
            }
            UI.Button {
                text: qsTr("Open")
                iconName: "external"
                size: "small"
                onClicked: view.mail.openAttachment(view.index)
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: UI.Style.borderSubtle
        }

        Loader {
            id: stage
            Layout.fillWidth: true
            Layout.fillHeight: true
            sourceComponent: !view.opened ? null : view.source.toString().length === 0 ? noneComponent : ({
                "": waitingComponent,
                "image": pictureComponent,
                "animated": animatedComponent,
                "pdf": pdfComponent,
                "office": officeComponent,
                "html": pageComponent,
                "message": messageComponent,
                "text": textComponent
            })[peek.kind] ?? noneComponent
        }
    }

    // The second half of a double-click on the tile lands here, as the first
    // brought the preview up over it: it opens the file, as it would have.
    Timer {
        id: secondClick
        interval: Application.styleHints.mouseDoubleClickInterval
    }
    MouseArea {
        anchors.fill: parent
        enabled: secondClick.running
        visible: enabled
        onPressed: {
            secondClick.stop();
            view.mail.openAttachment(view.index);
        }
    }

    Component {
        id: waitingComponent
        Item {
            UI.Spinner {
                anchors.centerIn: parent
                size: 24
            }
        }
    }

    Component {
        id: noneComponent
        Item {
            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(parent.width - 48, 420)
                spacing: 10
                MailIcon {
                    Layout.alignment: Qt.AlignHCenter
                    name: "file"
                    size: 40
                    strokeWidth: 1.4
                    color: UI.Style.inkSubtle
                }
                UI.Label {
                    Layout.fillWidth: true
                    text: qsTr("No preview available.")
                    size: 14
                    color: UI.Style.inkMuted
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
            }
        }
    }

    // Fitted to the space, never blown up past its own size.
    Component {
        id: pictureComponent
        Item {
            Image {
                id: photo
                anchors.centerIn: parent
                width: Math.min(parent.width - 32, implicitWidth / Screen.devicePixelRatio)
                height: Math.min(parent.height - 32, implicitHeight / Screen.devicePixelRatio)
                source: view.source
                // No larger than any screen shows, so a camera's file
                // doesn't take hundreds of megabytes.
                sourceSize: Qt.size(3840, 3840)
                autoTransform: true
                asynchronous: true
                cache: false
                fillMode: Image.PreserveAspectFit
                mipmap: true
            }
            UI.Spinner {
                anchors.centerIn: parent
                visible: photo.status === Image.Loading
                size: 24
            }
            Loader {
                anchors.fill: parent
                active: photo.status === Image.Error
                sourceComponent: noneComponent
            }
        }
    }

    Component {
        id: animatedComponent
        Item {
            AnimatedImage {
                id: animation
                anchors.centerIn: parent
                width: Math.min(parent.width - 32, implicitWidth)
                height: Math.min(parent.height - 32, implicitHeight)
                source: view.source
                fillMode: Image.PreserveAspectFit
                cache: false
            }
            Loader {
                anchors.fill: parent
                active: animation.status === Image.Error
                sourceComponent: noneComponent
            }
        }
    }

    // By address, so Mail starts without the PDF reader.
    component Pages: Loader {
        id: pages
        property url document
        readonly property bool failed: status === Loader.Error || (item !== null && item.failed)
        source: document.toString().length > 0 ? "PdfPages.qml" : ""
        onLoaded: item.source = Qt.binding(() => pages.document)
        Connections {
            target: pages.item
            function onOpenLink(url) {
                view.follow(url);
            }
        }
    }

    Component {
        id: pdfComponent
        Item {
            Pages {
                id: pdf
                objectName: "pages"
                anchors.fill: parent
                document: view.source
                visible: !failed
            }
            Loader {
                anchors.fill: parent
                active: pdf.failed
                sourceComponent: noneComponent
            }
        }
    }

    // Word, Excel and PowerPoint files, and their OpenDocument forms, as
    // the pages LibreOffice lays them out on.
    Component {
        id: officeComponent
        Item {
            OfficePreview {
                id: office
                url: view.source
            }
            Pages {
                id: laidOut
                objectName: "pages"
                anchors.fill: parent
                document: office.status === "ready" ? office.pdf : ""
                visible: !failed
            }
            ColumnLayout {
                anchors.centerIn: parent
                width: parent.width - 32
                spacing: 12
                visible: office.status === "loading"
                UI.Spinner {
                    Layout.alignment: Qt.AlignHCenter
                    size: 24
                }
                UI.Label {
                    Layout.fillWidth: true
                    text: qsTr("Loading preview…")
                    color: UI.Style.inkMuted
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
            }
            Loader {
                anchors.fill: parent
                active: office.status === "failed" || laidOut.failed
                sourceComponent: noneComponent
            }
        }
    }

    // An email attached to this one, with its own files under its heading.
    Component {
        id: messageComponent
        Item {
            id: letter

            // Its own files are looked at over it, in a view like this one.
            readonly property bool deeper: inner.active
            function closeDeeper() {
                inner.active = false;
            }

            MessageView {
                id: enclosed
                key: view.source.toString()
                onAttachmentSaved: path => view.saved(path)
            }
            Flickable {
                id: pageOf
                anchors.fill: parent
                visible: enclosed.ready
                contentWidth: width
                contentHeight: heading.height + body.contentHeight + 48
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                QQC.ScrollBar.vertical: UI.ScrollBar {}

                ColumnLayout {
                    id: heading
                    x: 22
                    width: pageOf.width - 44
                    spacing: 3

                    UI.Label {
                        Layout.fillWidth: true
                        Layout.topMargin: 16
                        Layout.bottomMargin: 6
                        text: enclosed.subject.length > 0 ? enclosed.subject : qsTr("(No subject)")
                        size: 17
                        font.weight: UI.Style.weightSemiBold
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                    UI.Label {
                        Layout.fillWidth: true
                        text: enclosed.fromName === enclosed.fromAddress ? enclosed.fromAddress : enclosed.fromName + " <" + enclosed.fromAddress + ">"
                        size: 13
                        elide: Text.ElideRight
                    }
                    UI.Label {
                        Layout.fillWidth: true
                        visible: enclosed.to.length > 0
                        text: qsTr("To: %1").arg(enclosed.to)
                        size: 12
                        color: UI.Style.inkMuted
                        elide: Text.ElideRight
                    }
                    UI.Label {
                        Layout.fillWidth: true
                        text: enclosed.date
                        size: 12
                        color: UI.Style.inkMuted
                    }
                    Flow {
                        Layout.fillWidth: true
                        Layout.topMargin: 10
                        visible: enclosed.attachments.length > 0
                        spacing: 8
                        Repeater {
                            model: enclosed.attachments
                            delegate: AttachmentTile {
                                id: tile
                                required property var modelData
                                width: 240
                                name: modelData.name
                                type: modelData.type
                                note: modelData.size
                                thumbnail: enclosed.thumbnails[modelData.index] || ""
                                fileFor: () => enclosed.previewFile(modelData.index)
                                onPreview: {
                                    inner.active = true;
                                    inner.item.show(enclosed, modelData.index, true);
                                }
                                onOpenFile: enclosed.openAttachment(modelData.index)
                                menu: [
                                    { text: qsTr("Open"), run: () => enclosed.openAttachment(tile.modelData.index) },
                                    { text: qsTr("Save to Downloads"), run: () => enclosed.saveAttachment(tile.modelData.index) }
                                ]
                            }
                        }
                    }
                    Item {
                        implicitHeight: 14
                    }
                }
                Rectangle {
                    visible: body.paper
                    y: heading.height - 6
                    x: 10
                    width: pageOf.width - 20
                    height: body.contentHeight + 28
                    radius: UI.Style.radiusSm
                    color: "#ffffff"
                }
                HtmlView {
                    id: body
                    readonly property real start: heading.height + 8
                    readonly property real shownTop: Math.min(Math.max(start, pageOf.contentY), start + contentHeight)
                    x: 22
                    y: shownTop
                    width: pageOf.width - 44
                    height: Math.max(0, Math.min(start + contentHeight, pageOf.contentY + pageOf.height) - shownTop)
                    contentY: Math.max(0, pageOf.contentY - start)
                    message: enclosed
                    html: enclosed.html
                    paper: enclosed.paper
                    allowRemote: false
                    surfaceColor: MailStyle.paneSolid
                    textColor: UI.Style.ink
                    linkColor: UI.Style.accent
                    quoteColor: UI.Style.inkMuted
                    fontSize: 14.5 * UI.Style.textScale * MailPrefs.textScale
                    onLinkActivated: (url, text) => view.follow(url, text)
                }
            }
            Loader {
                anchors.fill: parent
                active: enclosed.error.length > 0
                sourceComponent: noneComponent
            }
            Loader {
                id: inner
                anchors.fill: parent
                active: false
                source: "AttachmentView.qml"
                onLoaded: item.closed.connect(() => Qt.callLater(letter.closeDeeper))
                Connections {
                    target: inner.item
                    function onOpenLink(url, text) {
                        view.openLink(url, text);
                    }
                }
            }
        }
    }

    // A web page, drawn the way mail is: no scripts, nothing fetched.
    Component {
        id: pageComponent
        Rectangle {
            color: "#ffffff"
            Flickable {
                id: sheet
                anchors.fill: parent
                contentWidth: width
                contentHeight: page.contentHeight + 32
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                QQC.ScrollBar.vertical: UI.ScrollBar {}

                HtmlView {
                    id: page
                    x: 16
                    y: sheet.contentY + 16 - Math.min(16, sheet.contentY)
                    width: sheet.width - 32
                    height: sheet.height - 16
                    contentY: Math.max(0, sheet.contentY - 16)
                    html: peek.text
                    paper: true
                    allowRemote: false
                    surfaceColor: "#ffffff"
                    fontSize: 14.5 * UI.Style.textScale * MailPrefs.textScale
                    onLinkActivated: (url, text) => view.follow(url, text)
                }
            }
        }
    }

    Component {
        id: textComponent
        Item {
            Flickable {
                id: page
                anchors.fill: parent
                anchors.bottomMargin: note.visible ? note.height : 0
                contentWidth: width
                contentHeight: words.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                QQC.ScrollBar.vertical: UI.ScrollBar {}

                TextEdit {
                    id: words
                    width: page.width
                    padding: 18
                    text: peek.text
                    readOnly: true
                    selectByMouse: true
                    activeFocusOnPress: false
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.Wrap
                    font.family: "JetBrains Mono"
                    font.pixelSize: UI.Style.px(12.5)
                    color: UI.Style.ink
                    selectionColor: UI.Style.textSelection
                    selectedTextColor: UI.Style.ink

                    UI.TextMenu {}
                }
            }
            UI.Label {
                id: note
                anchors.bottom: parent.bottom
                width: parent.width
                height: 30
                visible: peek.truncated
                text: qsTr("Showing the first 200 KB. Open the file to read the rest.")
                color: UI.Style.inkMuted
                size: 12
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
            }
        }
    }
}
