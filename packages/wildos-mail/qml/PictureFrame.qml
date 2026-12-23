import QtQuick
import WildOS.Mail
import WildOS.UI as UI

// The frame round the picture chosen in a message, with a corner at each end
// to drag it bigger or smaller. A picture is chosen when it is all that is
// selected in the text, so typing, Delete, Cut and Copy act on it as on any
// other selection.
Item {
    id: frame

    property Item editor
    property Formatter formatter

    // Goes up as the text changes, for the bindings that read it.
    property int edits: 0
    readonly property var picture: edits >= 0 && editor.selectionEnd - editor.selectionStart === 1 ? formatter.pictureAt(editor.selectionStart) : ({})
    readonly property bool chosen: picture.position !== undefined
    readonly property bool dragging: grip !== null
    property Item grip: null

    signal resized()

    function frameOf(p) {
        const line = editor.positionToRectangle(p.position);
        return Qt.rect(p.rightToLeft ? line.x - p.width : line.x, line.y + p.drop, p.width, p.height);
    }
    // The picture under a point in the text, or -1.
    function at(x, y) {
        const near = editor.positionAt(x, y);
        for (const position of [near, near - 1]) {
            const p = formatter.pictureAt(position);
            if (p.position === undefined) {
                continue;
            }
            const r = frameOf(p);
            if (x >= r.x && x <= r.x + r.width && y >= r.y && y <= r.y + r.height) {
                return position;
            }
        }
        return -1;
    }
    function choose(position) {
        editor.forceActiveFocus();
        editor.select(position, position + 1);
    }
    // As wide as asked, never past its own pixels, in proportion.
    function fit(position, width) {
        const p = formatter.pictureAt(position);
        if (p.position === undefined) {
            return;
        }
        const w = Math.min(width, p.naturalWidth);
        formatter.sizePicture(position, w, Math.max(1, Math.round(w * p.naturalHeight / p.naturalWidth)));
        resized();
    }
    readonly property real room: editor.width - editor.leftPadding - editor.rightPadding

    function cancel() {
        if (grip) {
            formatter.sizePicture(picture.position, grip.startWidth, grip.startHeight, true);
            grip = null;
        }
    }

    readonly property rect place: chosen && editor.contentHeight >= 0 && editor.width >= 0 ? frameOf(picture) : Qt.rect(0, 0, 0, 0)
    x: place.x
    y: place.y
    width: place.width
    height: place.height
    visible: chosen

    Connections {
        target: frame.editor
        function onTextChanged() {
            frame.edits++;
        }
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: -1
        color: "transparent"
        border.width: 2
        border.color: UI.Style.accent
    }
    Repeater {
        model: [{ x: 0, y: 0 }, { x: 1, y: 0 }, { x: 0, y: 1 }, { x: 1, y: 1 }]
        delegate: Rectangle {
            id: corner
            required property var modelData
            property int startWidth
            property int startHeight
            x: modelData.x * frame.width - width / 2
            y: modelData.y * frame.height - height / 2
            width: 12
            height: 12
            radius: 6
            color: UI.Style.accent
            border.width: 2
            border.color: UI.Style.textOnAccent

            MouseArea {
                anchors.fill: parent
                anchors.margins: -6
                // Or the message scrolls under the pointer instead.
                preventStealing: true
                cursorShape: corner.modelData.x === corner.modelData.y ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
                property point from
                property bool moved: false
                onPressed: mouse => {
                    from = mapToItem(frame.editor, mouse.x, mouse.y);
                    corner.startWidth = frame.picture.width;
                    corner.startHeight = frame.picture.height;
                    moved = false;
                    frame.grip = corner;
                }
                onPositionChanged: mouse => {
                    if (frame.grip !== corner || !frame.chosen) {
                        return;
                    }
                    const now = mapToItem(frame.editor, mouse.x, mouse.y);
                    const w = corner.startWidth;
                    const h = corner.startHeight;
                    const right = (now.x - from.x) * (corner.modelData.x ? 1 : -1);
                    const down = (now.y - from.y) * (corner.modelData.y ? 1 : -1);
                    // How far along the corner's own diagonal the pointer is.
                    const scale = 1 + (right * w + down * h) / (w * w + h * h);
                    const width = Math.round(Math.max(24, Math.min(w * scale, Math.max(w, frame.room))));
                    frame.formatter.sizePicture(frame.picture.position, width, Math.max(1, Math.round(width * h / w)), moved);
                    moved = true;
                }
                onReleased: {
                    if (frame.grip === corner && moved) {
                        frame.resized();
                    }
                    frame.grip = null;
                }
                onCanceled: frame.cancel()
            }
        }
    }
}
