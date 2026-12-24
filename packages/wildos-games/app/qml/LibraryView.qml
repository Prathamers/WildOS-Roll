import QtQuick
import WildOS.UI as UI

// Library: every game as a cover, with the filters above.
FocusScope {
    id: view

    property real em: 8
    property color tint: "#8fb5ff"
    property bool selecting: true
    property int filterFocus: -1
    property var pointer
    property string filter: "all"
    readonly property var filters: {
        const list = [
            { key: "all", title: qsTr("All") },
            { key: "installed", title: qsTr("Installed") },
            { key: "favourites", title: qsTr("Favourites") }
        ];
        for (const source of Library.librarySources) {
            list.push({ key: "source:" + source, title: source });
        }
        // Only there while something is hidden, as the way to bring it back.
        if (Shelves.hiddenCount > 0) {
            list.push({ key: "hidden", title: qsTr("Hidden") });
        }
        return list;
    }
    readonly property alias index: grid.currentIndex
    readonly property alias columns: grid.columns
    property string gameKey
    signal opened()
    signal menuWanted(string key)
    signal favouriteClicked(string key)
    readonly property Item focusedCard: grid.currentItem

    function apply(key) {
        filter = key;
        Library.mode = key === "favourites" ? 1 : key === "hidden" ? 3 : 0;
        Library.availability = key === "installed" ? 0 : 1;
        Library.sourceFilter = key.startsWith("source:") ? key.slice(7) : "";
        toStart();
    }

    function toStart() {
        grid.currentIndex = grid.count > 0 ? 0 : -1;
        slide.stop();
        grid.contentY = grid.originY - grid.topMargin;
        refreshKey();
    }

    function refreshKey() {
        gameKey = grid.currentIndex >= 0 && grid.count > 0 ? Shelves.keyOf(Library.get(grid.currentIndex)) : "";
    }

    function select(index) {
        if (grid.count === 0) {
            return;
        }
        grid.currentIndex = Math.max(0, Math.min(grid.count - 1, index));
        refreshKey();
    }

    // Brings the chosen cover fully into view, with its outline.
    function reveal() {
        const top = Math.floor(grid.currentIndex / grid.columns) * grid.cellHeight + grid.originY;
        const from = slide.running ? slide.to : grid.contentY;
        let to = from;
        if (top - grid.topMargin < from) {
            to = top - grid.topMargin;
        } else if (top + grid.cellHeight > from + grid.height - em) {
            to = top + grid.cellHeight - grid.height + em;
        }
        if (to !== from) {
            slide.stop();
            slide.to = to;
            slide.start();
        }
    }

    function move(key) {
        const step = key === Qt.Key_Right ? 1 : key === Qt.Key_Left ? -1 : key === Qt.Key_Down ? grid.columns : -grid.columns;
        if (key === Qt.Key_Up && grid.currentIndex < grid.columns) {
            return false;
        }
        select(grid.currentIndex + step);
        reveal();
        return true;
    }

    Connections {
        target: Library
        function onModelReset() { Qt.callLater(view.keepPlace) }
        function onRowsInserted() { Qt.callLater(view.keepPlace) }
        function onRowsRemoved() { Qt.callLater(view.keepPlace) }
        function onLayoutChanged() { Qt.callLater(view.keepPlace) }
        // The source whose games are all gone leaves the filters, and must not stay chosen.
        function onLibrarySourcesChanged() { view.checkFilter() }
    }

    Connections {
        target: Shelves
        function onHiddenCountChanged() { view.checkFilter() }
    }

    function checkFilter() {
        if (!filters.some(f => f.key === filter)) {
            apply("all");
        }
    }

    function keepPlace() {
        if (grid.count > 0 && grid.currentIndex < 0) {
            grid.currentIndex = 0;
        }
        refreshKey();
    }

    Flickable {
        id: filterBar
        x: 5 * view.em
        y: 11 * view.em
        width: parent.width - 10 * view.em - countLabel.width - 3 * view.em
        height: filterRow.height
        contentWidth: filterRow.width
        clip: contentWidth > width
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.HorizontalFlick

        Row {
            id: filterRow
            spacing: 2.6 * view.em

            Repeater {
                id: filterItems
                model: view.filters

                PlainTab {
                    required property var modelData
                    required property int index
                    em: view.em
                    size: 1.6
                    pad: 0.3
                    restOpacity: 0.6
                    text: modelData.title
                    line: view.tint
                    current: view.filter === modelData.key
                    selected: view.filterFocus === index
                    onSelectedChanged: {
                        if (!selected) {
                            return;
                        }
                        if (x < filterBar.contentX) {
                            filterBar.contentX = x;
                        } else if (x + width > filterBar.contentX + filterBar.width) {
                            filterBar.contentX = x + width - filterBar.width;
                        }
                    }
                    onClicked: view.apply(modelData.key)
                }
            }
        }
    }

    Txt {
        id: countLabel
        anchors.right: parent.right
        anchors.rightMargin: 5 * view.em
        anchors.verticalCenter: filterBar.verticalCenter
        em: view.em
        size: 1.5
        opacity: 0.6
        text: grid.count === 0 ? qsTr("No games") : grid.count === 1 ? qsTr("1 game") : qsTr("%n games, most recent first", "", grid.count)
    }

    Item {
        y: 16.4 * view.em
        width: parent.width
        height: parent.height - y
        clip: true

        GridView {
            id: grid
            readonly property real gapX: 1.6 * view.em
            readonly property real gapY: 1.8 * view.em
            // Seven at the design's shape, and more of the same size in a wider window.
            readonly property int columns: Math.max(1, Math.floor((view.width - 10 * view.em + gapX) / (coverWidth + gapX) + 0.01))
            readonly property real coverWidth: (150 * view.em - 6 * gapX) / 7
            // As wide as its covers and no wider, and clipped by the item around it, so that the
            // outline of a cover at the edge shows whole.
            x: 5 * view.em
            width: columns * cellWidth + 1
            height: parent.height
            topMargin: 1.6 * view.em
            bottomMargin: 4 * view.em
            cellWidth: coverWidth + gapX
            cellHeight: 1.5 * coverWidth + gapY
            cacheBuffer: Math.max(0, 2 * cellHeight)
            boundsBehavior: Flickable.StopAtBounds
            currentIndex: -1
            highlightFollowsCurrentItem: false
            model: Library

            NumberAnimation {
                id: slide
                target: grid
                property: "contentY"
                duration: UI.Style.reducedMotion ? 0 : 250
                easing.type: Easing.OutQuad
            }

            delegate: Cover {
                id: cover
                required property int index
                required property var model
                em: view.em
                width: grid.coverWidth
                height: 1.5 * grid.coverWidth
                title: model.title ?? ""
                key: Shelves.keyOf({ source: model.source, runner: model.runner, appId: model.appId })
                picture: ({ hero: model.heroPath, cover: model.coverPath })
                tint: ArtColour.revision >= 0 ? ArtColour.of(model.heroPath || model.coverPath || "", key) : tint
                installed: model.installed !== false
                playedSeconds: model.playtimeSeconds ?? 0
                focused: GridView.isCurrentItem && view.selecting

                HoverHandler { id: coverHover }

                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onPositionChanged: event => {
                        if (view.pointer.moved(this, event)) {
                            view.select(cover.index);
                        }
                    }
                    onClicked: event => {
                        view.select(cover.index);
                        if (event.button === Qt.RightButton) {
                            view.menuWanted(cover.key);
                        } else {
                            view.opened();
                        }
                    }
                }

                HeartButton {
                    anchors { top: parent.top; right: parent.right; margins: 0.9 * view.em }
                    em: view.em
                    favourite: cover.model.favorite === true
                    offered: coverHover.hovered
                    onClicked: view.favouriteClicked(cover.key)
                }
            }
        }
    }

    Txt {
        x: 5 * view.em
        y: 19.8 * view.em
        em: view.em
        size: 1.8
        opacity: 0.7
        visible: grid.count === 0
        text: qsTr("No games match that.")
    }
}
