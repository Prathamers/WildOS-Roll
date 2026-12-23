pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtMultimedia
import QtQuick.Pdf
import WildOS.Files
import WildOS.UI as UI

// An item's own content: the picture fitted to the space, a video or song
// with play controls, a PDF or Office document as scrolling pages, or the
// start of a text file. Quick Look shows it in a window of its own; the
// Preview pane shows it beside the files.
Item {
    id: area

    property url url
    // The folder listing already says it is a picture, so it is shown
    // without the file being looked at again.
    property bool picture: false
    // An ItemInfo for the same item, for its name, icon and details.
    required property var itemInfo
    // In the Preview pane: no sound or video starts by itself, and anything
    // without a preview says so in Windows' words rather than showing a
    // large icon.
    property bool pane: false
    property alias ahead: pictures.ahead

    readonly property string kind: itemInfo.isDir ? "folder" : picture ? "image" : peek.kind
    readonly property Component fallback: pane ? noneComponent : aboutComponent

    function showsAsPicture(mimeType) {
        return peek.showsAsPicture(mimeType);
    }

    function clock(ms) {
        const total = Math.max(0, Math.floor(ms / 1000));
        const h = Math.floor(total / 3600);
        const m = Math.floor(total / 60) % 60;
        const s = String(total % 60).padStart(2, "0");
        return h > 0 ? h + ":" + String(m).padStart(2, "0") + ":" + s : m + ":" + s;
    }

    PreviewSource {
        id: peek
        url: area.picture ? "" : area.url
    }

    PictureView {
        id: pictures
        anchors.fill: parent
        visible: area.kind === "image" && !failed
        current: area.kind === "image" ? area.url : ""
    }

    Loader {
        anchors.fill: parent
        // A picture has its own view above; one that cannot be read gets
        // the fallback like any other file.
        sourceComponent: area.url.toString().length === 0 ? null : area.kind === "image" ? (pictures.failed ? area.fallback : null) : ({
            "": loadingComponent,
            "animated": animatedComponent,
            "pdf": pdfComponent,
            "office": officeComponent,
            "video": videoComponent,
            "audio": audioComponent,
            "text": textComponent
        })[area.kind] ?? area.fallback
    }

    Component {
        id: loadingComponent
        Item {
            UI.Spinner {
                anchors.centerIn: parent
                size: 24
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
                source: area.url
                fillMode: Image.PreserveAspectFit
                cache: false
                smooth: true
            }
            Loader {
                anchors.fill: parent
                active: animation.status === Image.Error
                sourceComponent: area.fallback
            }
        }
    }

    component Pages: Item {
        id: pagesItem
        property url source

        // The view lays pages out in a column wider than itself by its scroll
        // bar and a little more, and centres them on that, so they sit too far
        // right. It starts this far left of the edge to put them back in the
        // middle of the room beside the scroll bar.
        property real bar: 0
        readonly property Item table: pages.children.find(c => c.contentWidth !== undefined && c.forceLayout !== undefined) ?? null

        // The first page fills the width, and keeps doing so as the pane or
        // window is resized.
        function fit() {
            if (pdf.status !== PdfDocument.Ready || width <= 0) {
                return;
            }
            if (table) {
                table.forceLayout();
                const extra = table.contentWidth - pages.width - 2;
                if (extra >= 0 && extra < 40) {
                    bar = extra;
                }
            }
            pages.scaleToWidth(Math.max(1, width - bar - 12), height);
            // The view lays its pages out as the scale changes, before its
            // page width has caught up. A second, near equal scale lays them
            // out again right.
            const scale = pages.renderScale;
            pages.renderScale = scale * 0.999;
            pages.renderScale = scale;
        }
        onWidthChanged: Qt.callLater(fit)
        clip: true

        PdfDocument {
            id: pdf
            source: pagesItem.source
            onStatusChanged: Qt.callLater(pagesItem.fit)
        }
        PdfMultiPageView {
            id: pages
            anchors.fill: parent
            anchors.leftMargin: -(2 * pagesItem.bar + 6)
            document: pdf
            visible: pdf.status === PdfDocument.Ready
            Component.onCompleted: Qt.callLater(pagesItem.fit)
        }
        UI.Spinner {
            anchors.centerIn: parent
            visible: pdf.status === PdfDocument.Loading
            size: 24
        }
        // Locked or damaged files get the fallback.
        Loader {
            anchors.fill: parent
            active: pdf.status === PdfDocument.Error
            sourceComponent: area.fallback
        }
    }

    Component {
        id: pdfComponent
        Pages {
            source: area.url
        }
    }

    // Word, Excel and PowerPoint files, and their OpenDocument forms, as
    // the pages LibreOffice lays them out on.
    Component {
        id: officeComponent
        Item {
            OfficePreview {
                id: office
                url: area.url
            }
            Pages {
                anchors.fill: parent
                visible: office.status === "ready"
                source: office.status === "ready" ? office.pdf : ""
            }
            Column {
                anchors.centerIn: parent
                width: parent.width - 32
                spacing: 12
                visible: office.status === "loading"
                UI.Spinner {
                    anchors.horizontalCenter: parent.horizontalCenter
                    size: 24
                }
                UI.Label {
                    width: parent.width
                    text: qsTr("Loading preview…")
                    color: UI.Style.inkMuted
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
            }
            Loader {
                anchors.fill: parent
                active: office.status === "failed"
                sourceComponent: area.fallback
            }
        }
    }

    // Play, the time so far, a seek bar and the length, under the video or
    // the song's artwork.
    component MediaBar: RowLayout {
        id: bar
        required property MediaPlayer player
        spacing: area.pane ? 6 : 10

        UI.IconButton {
            focusPolicy: Qt.NoFocus
            tip: bar.player.playbackState === MediaPlayer.PlayingState ? qsTr("Pause") : qsTr("Play")
            iconName: "play"
            glyph: bar.player.playbackState === MediaPlayer.PlayingState ? "M9 5v14M15 5v14" : ""
            onClicked: bar.player.playbackState === MediaPlayer.PlayingState ? bar.player.pause() : bar.player.play()
        }
        UI.Label {
            text: area.clock(bar.player.position)
            color: UI.Style.inkMuted
            font.pixelSize: UI.Style.px(12)
            font.features: { "tnum": 1 }
        }
        UI.Slider {
            Layout.fillWidth: true
            focusPolicy: Qt.NoFocus
            accessibleName: qsTr("Position")
            enabled: bar.player.seekable
            from: 0
            to: Math.max(1, bar.player.duration)
            stepSize: 0
            value: bar.player.position
            onMoved: bar.player.position = value
        }
        UI.Label {
            visible: !area.pane
            text: area.clock(bar.player.duration)
            color: UI.Style.inkMuted
            font.pixelSize: UI.Style.px(12)
            font.features: { "tnum": 1 }
        }
    }

    Component {
        id: videoComponent
        Item {
            MediaPlayer {
                id: movie
                source: area.url
                videoOutput: videoOut
                audioOutput: AudioOutput {}
                Component.onCompleted: if (!area.pane) play()
            }
            VideoOutput {
                id: videoOut
                anchors.fill: parent
                anchors.bottomMargin: controls.height + 16
                visible: movie.error === MediaPlayer.NoError
            }
            // Until it plays, the pane shows the video's thumbnail, as
            // Windows shows its first frame.
            FileIcon {
                anchors.centerIn: videoOut
                visible: area.pane && movie.playbackState === MediaPlayer.StoppedState && movie.error === MediaPlayer.NoError
                size: Math.min(videoOut.width, videoOut.height, 220)
                iconName: area.itemInfo.iconName
                url: area.url
                preview: area.itemInfo.preview
                stamp: area.itemInfo.stamp
            }
            MouseArea {
                anchors.fill: videoOut
                onClicked: movie.playbackState === MediaPlayer.PlayingState ? movie.pause() : movie.play()
            }
            MediaBar {
                id: controls
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 12
                player: movie
                visible: movie.error === MediaPlayer.NoError
            }
            Loader {
                anchors.fill: parent
                active: movie.error !== MediaPlayer.NoError
                sourceComponent: area.fallback
            }
        }
    }

    Component {
        id: audioComponent
        Item {
            MediaPlayer {
                id: song
                source: area.url
                audioOutput: AudioOutput {}
                Component.onCompleted: if (!area.pane) play()
            }
            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(parent.width - (area.pane ? 24 : 64), 480)
                spacing: area.pane ? 12 : 18

                FileIcon {
                    Layout.alignment: Qt.AlignHCenter
                    size: area.pane ? Math.min(128, area.width - 48) : 160
                    iconName: area.itemInfo.iconName
                    url: area.url
                    preview: area.itemInfo.preview
                    stamp: area.itemInfo.stamp
                }
                UI.Label {
                    Layout.fillWidth: true
                    text: area.itemInfo.name
                    font.pixelSize: UI.Style.px(area.pane ? 13 : 15)
                    font.weight: UI.Style.weightSemiBold
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                }
                MediaBar {
                    Layout.fillWidth: true
                    player: song
                    visible: song.error === MediaPlayer.NoError
                }
                UI.Label {
                    Layout.fillWidth: true
                    visible: song.error !== MediaPlayer.NoError
                    text: qsTr("This cannot be played here.")
                    color: UI.Style.inkMuted
                    horizontalAlignment: Text.AlignHCenter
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
                contentWidth: Math.max(width, code.implicitWidth)
                contentHeight: code.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: UI.ScrollBar {}
                ScrollBar.horizontal: UI.ScrollBar {}

                TextEdit {
                    id: code
                    width: page.contentWidth
                    padding: area.pane ? 12 : 18
                    text: peek.text
                    readOnly: true
                    selectByMouse: true
                    activeFocusOnPress: false
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.NoWrap
                    font.family: "JetBrains Mono"
                    font.pixelSize: UI.Style.px(area.pane ? 11 : 12)
                    color: UI.Style.ink
                    selectionColor: UI.Style.textSelection
                    selectedTextColor: UI.Style.ink
                    Keys.onPressed: event => {
                        if (codeMenu.isMenuKey(event)) {
                            codeMenu.openAtCaret();
                            event.accepted = true;
                        }
                    }

                    UI.TextMenu {
                        id: codeMenu
                    }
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
                font.pixelSize: UI.Style.px(12)
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
            }
        }
    }

    // The Preview pane's words for anything it cannot show, as File
    // Explorer has them.
    Component {
        id: noneComponent
        Item {
            UI.Label {
                anchors.centerIn: parent
                width: parent.width - 32
                text: qsTr("No preview available.")
                color: UI.Style.inkMuted
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }
        }
    }

    // Folders, and anything with no preview of its own, in Quick Look: a
    // large icon (or the thumbnail KIO makes for it) with what the details
    // pane says.
    Component {
        id: aboutComponent
        Item {
            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(parent.width - 64, 420)
                spacing: 8

                FileIcon {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.bottomMargin: 10
                    size: area.itemInfo.preview ? 220 : 128
                    iconName: area.itemInfo.iconName
                    url: area.url
                    preview: area.itemInfo.preview
                    stamp: area.itemInfo.stamp
                }
                UI.Label {
                    Layout.fillWidth: true
                    text: area.itemInfo.name
                    font.pixelSize: UI.Style.px(17)
                    font.weight: UI.Style.weightSemiBold
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    maximumLineCount: 3
                }
                Repeater {
                    model: [area.itemInfo.type, area.itemInfo.isDir ? area.itemInfo.contains : "", area.itemInfo.size, area.itemInfo.modified.length > 0 ? qsTr("Modified %1").arg(area.itemInfo.modified) : ""]
                    delegate: UI.Label {
                        required property string modelData
                        Layout.fillWidth: true
                        visible: modelData.length > 0
                        text: modelData
                        color: UI.Style.inkMuted
                        horizontalAlignment: Text.AlignHCenter
                    }
                }
            }
        }
    }
}
