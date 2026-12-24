import QtQuick
import WildOS.UI as UI

// Home: the game in focus on the left and the rows of cards below it. It keeps the column
// of every row, by the row's own name, so coming back to one finds the card left there.
FocusScope {
    id: home

    property real em: 8
    property var rows: []
    property int row: 0
    property var columns: ({})
    property bool selecting: true
    property var pointer
    readonly property string rowKey: rows[row]?.key ?? ""
    readonly property int column: columnOf(rows[row], columns)
    readonly property string gameKey: rows[row]?.games[column]?.key ?? ""
    signal opened()
    signal menuWanted(string key)
    signal favouriteClicked(string key)
    // The card in focus, for a menu opened from the keyboard.
    property Item focusedCard

    // The row in focus is looked up by name after the rows change.
    property string heldRow
    property var heldGames: ({})

    function columnOf(entry, all) {
        return entry ? Math.min(all[entry.key] ?? 0, entry.games.length - 1) : 0;
    }

    function setColumn(key, column) {
        const next = Object.assign({}, columns);
        next[key] = column;
        columns = next;
        const entry = rows.find(r => r.key === key);
        heldGames[key] = entry?.games[column]?.key ?? "";
    }

    function select(newRow, newColumn) {
        row = Math.max(0, Math.min(rows.length - 1, newRow));
        heldRow = rowKey;
        if (newColumn !== undefined && rows[row]) {
            setColumn(rows[row].key, Math.max(0, Math.min(rows[row].games.length - 1, newColumn)));
        }
    }

    function move(key) {
        if (key === Qt.Key_Up) {
            if (row === 0) {
                return false;
            }
            select(row - 1);
        } else if (key === Qt.Key_Down) {
            select(row + 1);
        } else {
            select(row, column + (key === Qt.Key_Right ? 1 : -1));
        }
        return true;
    }

    onRowsChanged: {
        const kept = rows.findIndex(r => r.key === heldRow);
        const next = {};
        for (const entry of rows) {
            // A game moves along its row when it is played, except at the front, where the
            // newest belongs.
            const at = (columns[entry.key] ?? 0) === 0 ? 0 : entry.games.findIndex(g => g.key === heldGames[entry.key]);
            next[entry.key] = at >= 0 ? at : Math.min(columns[entry.key] ?? 0, entry.games.length - 1);
        }
        columns = next;
        row = kept >= 0 ? kept : Math.max(0, Math.min(row, rows.length - 1));
        heldRow = rowKey;
    }

    Item {
        id: shelfArea
        readonly property real rowHeight: 25 * home.em
        // From the bottom, so a taller window shows more artwork above and the same rows.
        y: parent.height - 33 * home.em
        width: parent.width
        height: 33 * home.em
        clip: true

        Item {
            width: parent.width
            y: -home.row * shelfArea.rowHeight
            Behavior on y { Glide {} }

            Repeater {
                model: home.rows.length

                Item {
                    id: shelf
                    required property int index
                    readonly property var entry: home.rows[index] ?? ({ key: "", title: "", games: [] })
                    readonly property bool current: index === home.row
                    readonly property int focusColumn: home.columnOf(entry, home.columns)
                    y: index * shelfArea.rowHeight
                    width: home.width
                    height: shelfArea.rowHeight
                    opacity: index < home.row ? 0 : 1
                    visible: opacity > 0
                    Behavior on opacity { NumberAnimation { duration: UI.Style.reducedMotion ? 0 : 350 } }

                    Txt {
                        x: 5 * home.em
                        em: home.em
                        size: 1.75
                        text: shelf.entry.title
                        height: 1.5 * 1.75 * home.em
                        verticalAlignment: Text.AlignVCenter
                    }

                    Loader {
                        // Only the rows that can be seen, and the next to come, hold pictures.
                        active: Math.abs(shelf.index - home.row) <= 2
                        y: 2.25 * 1.75 * home.em
                        width: parent.width
                        height: 15.75 * home.em

                        sourceComponent: ListView {
                            id: list
                            readonly property real step: 29.5 * home.em
                            readonly property int fits: Math.max(1, Math.floor((width - 8.5 * home.em) / step))
                            orientation: ListView.Horizontal
                            interactive: false
                            spacing: 1.5 * home.em
                            leftMargin: 5 * home.em
                            rightMargin: 5 * home.em
                            cacheBuffer: 2 * step
                            contentX: Math.max(0, Math.min(shelf.focusColumn - 2, count - fits)) * step - leftMargin
                            model: shelf.entry.games.length
                            Behavior on contentX { Glide {} }

                            delegate: GameCard {
                                id: card
                                required property int index
                                em: home.em
                                game: shelf.entry.games[index] ?? ({})
                                tint: ArtColour.revision >= 0 ? ArtColour.of(game.hero || game.cover || "", game.key ?? "") : tint
                                focused: shelf.current && index === shelf.focusColumn && home.selecting
                                showProgress: shelf.entry.key === "recent"

                                onFocusedChanged: if (focused) home.focusedCard = card
                                Component.onCompleted: if (focused) home.focusedCard = card

                                HoverHandler { id: cardHover }

                                MouseArea {
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    onPositionChanged: event => {
                                        if (home.pointer.moved(this, event) && shelf.current) {
                                            home.select(shelf.index, card.index);
                                        }
                                    }
                                    onClicked: event => {
                                        home.select(shelf.index, card.index);
                                        if (event.button === Qt.RightButton) {
                                            home.menuWanted(card.game.key);
                                        } else {
                                            home.opened();
                                        }
                                    }
                                }

                                HeartButton {
                                    anchors { top: parent.top; right: parent.right; margins: 0.9 * home.em }
                                    em: home.em
                                    favourite: card.game?.favourite === true
                                    offered: cardHover.hovered
                                    onClicked: home.favouriteClicked(card.game.key)
                                }
                            }
                        }
                    }
                }
            }
        }

        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            property double last: 0
            onWheel: event => {
                const amount = event.angleDelta.y;
                if (Math.abs(amount) < 8 || Date.now() - last < 380) {
                    return;
                }
                last = Date.now();
                home.select(home.row + (amount < 0 ? 1 : -1));
            }
        }
    }
}
