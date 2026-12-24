import QtQuick
import WildOS.UI as UI

// The game in focus: where it is from, its name or logo, a line about it and its buttons.
Column {
    id: hero

    property real em: 8
    property var game: ({})
    property var words: ({})
    property color tint: "#8fb5ff"
    property bool running: false
    property bool starting: false
    property bool detailed: false
    readonly property bool installed: game?.installed !== false
    signal playClicked()
    signal detailsClicked()
    signal favouriteClicked()
    signal moreClicked(var button)
    readonly property alias moreButton: more

    spacing: 1.5 * em

    Row {
        width: parent.width

        Txt {
            id: from
            em: hero.em
            size: 1.5
            text: hero.running ? qsTr("Running now") : hero.starting ? qsTr("Starting") : hero.game?.source ?? ""
            color: hero.tint
            font.weight: UI.Style.weightMedium
        }

        Txt {
            em: hero.em
            size: 1.5
            width: Math.min(implicitWidth, hero.width - from.width)
            opacity: 0.78
            elide: Text.ElideRight
            text: {
                const parts = [];
                if (hero.words?.genre) {
                    parts.push(hero.words.genre);
                }
                if (!hero.running) {
                    if (hero.game?.lastPlayed > 0) {
                        parts.push(Say.played(hero.game.lastPlayed));
                    } else if (hero.game?.added > 0) {
                        parts.push(Say.added(hero.game.added));
                    }
                }
                // The mark at the front keeps the dots between the parts when they are in Arabic.
                return parts.length > 0 ? "\u200e" + parts.map(p => " · " + p + "\u200e").join("") : "";
            }
        }
    }

    Item {
        width: parent.width
        height: logo.visible ? logo.height : name.height

        // Read once at a size that suits every window, so the shape is known before layout.
        Image {
            id: logo
            readonly property real ratio: implicitHeight > 0 ? implicitWidth / implicitHeight : 1
            readonly property real roomWide: (hero.detailed ? 46 : 42) * hero.em
            readonly property real roomHigh: (hero.detailed ? 15 : 13) * hero.em
            source: LogoArt.revision >= 0 ? LogoArt.of(hero.game?.logo ?? "") : ""
            visible: status === Image.Ready && implicitHeight > 0
            asynchronous: true
            mipmap: true
            sourceSize.width: 1280
            height: Math.min(roomHigh, roomWide / ratio)
            width: height * ratio
            Accessible.role: Accessible.Heading
            Accessible.name: hero.game?.title ?? ""
        }

        Txt {
            id: name
            readonly property real full: hero.detailed ? 8 : 7
            em: hero.em
            // A long name keeps to two lines by stepping down.
            size: text.length > 44 ? full * 0.55 : text.length > 24 ? full * 0.72 : full
            visible: !logo.visible
            // The logo is a moment behind its game, and the name must not flash before it.
            opacity: logo.status === Image.Loading ? 0 : 1
            width: parent.width
            text: hero.game?.title ?? ""
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
            lineHeight: 0.98
            style: Text.Raised
            styleColor: Qt.rgba(0, 0, 0, 0.45)
            Accessible.role: Accessible.Heading
        }
    }

    Txt {
        em: hero.em
        size: 1.75
        visible: text.length > 0
        width: Math.min(parent.width, 31 * 1.75 * hero.em)
        text: hero.words?.tagline ?? ""
        wrapMode: Text.Wrap
        maximumLineCount: 3
        elide: Text.ElideRight
        lineHeight: 1.12
        opacity: 0.9
    }

    Row {
        topPadding: 0.4 * hero.em
        spacing: hero.em

        HeroButton {
            em: hero.em
            solid: true
            opacity: hero.starting ? 0.7 : 1
            glyph: hero.running ? "stop" : hero.installed ? "play" : "install"
            text: hero.running ? qsTr("Stop") : hero.starting ? qsTr("Starting") : hero.installed ? qsTr("Play") : qsTr("Install")
            onClicked: hero.playClicked()
        }

        HeroButton {
            em: hero.em
            visible: !hero.detailed
            text: qsTr("Details")
            onClicked: hero.detailsClicked()
        }

        HeroButton {
            em: hero.em
            square: true
            glyph: "heart"
            filled: hero.game?.favourite === true
            text: filled ? qsTr("Remove from favourites") : qsTr("Add to favourites")
            onClicked: hero.favouriteClicked()
        }

        HeroButton {
            id: more
            em: hero.em
            square: true
            glyph: "more"
            text: qsTr("More")
            onClicked: hero.moreClicked(more)
        }
    }

    Txt {
        em: hero.em
        size: 1.4
        visible: !hero.detailed
        opacity: 0.72
        text: {
            const parts = [hero.game?.playedSeconds > 0 ? Say.longTime(hero.game.playedSeconds) : qsTr("Not played yet")];
            if (hero.game?.achievementsTotal > 0) {
                parts.push(qsTr("%1 of %2 achievements").arg(hero.game.achievementsUnlocked).arg(hero.game.achievementsTotal));
            }
            return parts.join(" · ");
        }
    }

    Txt {
        em: hero.em
        size: 1.55
        visible: hero.detailed && text.length > 0
        width: Math.min(parent.width, 36 * 1.55 * hero.em)
        text: hero.words?.description ?? ""
        wrapMode: Text.Wrap
        maximumLineCount: 7
        elide: Text.ElideRight
        lineHeight: 1.24
        opacity: 0.82
    }
}
