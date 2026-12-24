import WildOS.UI as UI
import org.wildos.edgewidgets

// The weather as a line icon: sun, moon, cloud, rain or snow.
UI.Glyph {
    property string condition
    readonly property string raised: "M7 15a4 4 0 0 1-.5-8 5.5 5.5 0 0 1 10.7 1.3A3.5 3.5 0 0 1 17.5 15z"

    width: 14
    height: 18
    viewHeight: 24 * height / width
    color: EdgeInk.ink
    path: /snow|hail|freezing/.test(condition) ? raised + "M8 19h.01M12 21.5h.01M16 19h.01"
        : /showers|rain|storm|drizzle/.test(condition) ? raised + "M8 18.500l-1 3M12.5 18.500l-1 3M17 18.500l-1 3"
        : /(clear|few-clouds).*night/.test(condition) ? "M20 14.5A8 8 0 1 1 9.5 4a6.5 6.5 0 0 0 10.5 10.5z"
        : /clear|few-clouds/.test(condition) ? "M8 12a4 4 0 1 0 8 0a4 4 0 1 0-8 0M12 2.5v2M12 19.5v2M2.5 12h2M19.5 12h2M5.3 5.3l1.4 1.4M17.3 17.3l1.4 1.4M5.3 18.7l1.4-1.4M17.3 6.7l1.4-1.4"
        : condition.length > 0 && condition !== "N/U" ? "M7 18a4 4 0 0 1-.5-8 5.5 5.5 0 0 1 10.7 1.3A3.5 3.5 0 0 1 17.5 18z" : ""
}
