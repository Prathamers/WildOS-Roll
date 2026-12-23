import QtQuick
import QtQuick.Pdf
import WildOS.UI as UI

// A PDF as scrolling pages, for AttachmentView. A file of its own so Mail
// only loads the PDF reader once there is a PDF to show. The same as Files'
// preview (PreviewArea.qml).
Item {
    id: item

    property url source
    // Locked or damaged.
    readonly property bool failed: pdf.status === PdfDocument.Error
    readonly property bool shown: pdf.status === PdfDocument.Ready
    readonly property int pageCount: pdf.pageCount

    signal openLink(string url)

    // The view lays pages out in a column wider than itself by its scroll bar
    // and a little more, and centres them on that, so they sit too far right.
    // It starts this far left of the edge to put them back in the middle of
    // the room beside the scroll bar.
    property real bar: 0
    readonly property Item table: pages.children.find(c => c.contentWidth !== undefined && c.forceLayout !== undefined) ?? null

    // The first page fills the width, and keeps doing so as the window is
    // resized.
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
        // The view lays its pages out as the scale changes, before its page
        // width has caught up. A second, near equal scale lays them out again
        // right.
        const scale = pages.renderScale;
        pages.renderScale = scale * 0.999;
        pages.renderScale = scale;
    }
    onWidthChanged: Qt.callLater(fit)
    clip: true

    PdfDocument {
        id: pdf
        source: item.source
        onStatusChanged: Qt.callLater(item.fit)
    }
    PdfMultiPageView {
        id: pages
        anchors.fill: parent
        anchors.leftMargin: -(2 * item.bar + 6)
        document: pdf
        visible: item.shown
        Component.onCompleted: Qt.callLater(item.fit)
    }
    // The view opens a page's web links by itself, without asking. This takes
    // the click first where there is a link, and leaves the rest to the view.
    function linkAt(within, x, y) {
        for (let i = within.children.length - 1; i >= 0; --i) {
            const c = within.children[i];
            if (!c.visible) {
                continue;
            }
            const q = item.mapToItem(c, x, y);
            if (c.link !== undefined && c.rectangle !== undefined && c.contains(q)) {
                return c;
            }
            const found = item.linkAt(c, x, y);
            if (found) {
                return found;
            }
        }
        return null;
    }
    MouseArea {
        property var link: null
        anchors.fill: parent
        onPressed: function (mouse) {
            const found = item.linkAt(pages, mouse.x, mouse.y);
            link = found ? { page: found.page, location: found.location, zoom: found.zoom, url: found.url.toString() } : null;
            mouse.accepted = link !== null;
        }
        onClicked: {
            if (link.page >= 0) {
                pages.goToLocation(link.page, link.location, link.zoom);
            } else {
                item.openLink(link.url);
            }
        }
    }
    UI.Spinner {
        anchors.centerIn: parent
        visible: pdf.status === PdfDocument.Loading
        size: 24
    }
}
