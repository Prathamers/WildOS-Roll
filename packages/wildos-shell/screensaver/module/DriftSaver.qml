import QtQuick
import WildOS.UI as UI
import WildOS.ScreenSavers
import "Palettes.js" as Palettes

// Drift: fine strands of light following a slow current.
SaverBase {
    id: saver

    clip: true

    // Three colours, which a strand goes between as it turns. "Wild OS" is
    // the design's own blue, violet and pink; the theme's are the same three
    // turned to its colour, as Aurora's are; the rest come from Aurora's
    // sets.
    readonly property var colours: {
        const choice = option("colours", "theme");
        const own = [[143, 181, 255], [176, 147, 245], [247, 109, 165]];
        const picks = { sunset: [4, 1, 2], ocean: [4, 2, 0], forest: [2, 1, 3] };
        if (picks[choice]) {
            return picks[choice].map(i => Palettes.sets[choice].dark[i]);
        }
        const accent = UI.Style.systemAccent;
        if (choice === "wildos" || accent.hslHue < 0 || accent.hslSaturation < 0.12) {
            return own;
        }
        return own.map(c => {
            const x = Palettes.toHsl(c);
            const hue = x[0] + accent.hslHue - Palettes.wildBlueHue;
            return Palettes.hsl(hue - Math.floor(hue), x[1], x[2]);
        });
    }

    function colour(i: int): color {
        const c = colours[i];
        return Qt.rgba(c[0] / 255, c[1] / 255, c[2] / 255, 1);
    }

    Rectangle {
        anchors.fill: parent
        color: "#05060a"
    }

    Strands {
        anchors.fill: parent
        time: saver.time
        speed: saver.speed
        // The middle of the slider is the design's 1,600.
        amount: 200 + 28 * Math.max(0, Math.min(100, saver.option("amount", 50)))
        first: saver.colour(0)
        middle: saver.colour(1)
        last: saver.colour(2)
    }
}
