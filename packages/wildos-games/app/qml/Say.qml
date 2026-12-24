pragma Singleton
import QtQuick

// The words for times and amounts, each a whole phrase so that it can be translated.
QtObject {
    // What the engine says comes in English. The sentences people meet are listed in
    // enginewords.h for translation, and any other is shown as it is.
    function engine(text: string): string {
        return text ? qsTranslate("Engine", text) : "";
    }

    function daysAgo(seconds: real): int {
        const then = new Date(seconds * 1000);
        const now = new Date();
        return Math.round((new Date(now.getFullYear(), now.getMonth(), now.getDate())
            - new Date(then.getFullYear(), then.getMonth(), then.getDate())) / 86400000);
    }

    function when(seconds: real): string {
        if (!(seconds > 0)) {
            return qsTr("Never");
        }
        const days = daysAgo(seconds);
        return days <= 0 ? qsTr("Today")
            : days === 1 ? qsTr("Yesterday")
            : days < 14 ? qsTr("%n days ago", "", days)
            : days < 60 ? qsTr("%n weeks ago", "", Math.floor(days / 7))
            : days < 365 ? qsTr("%n months ago", "", Math.floor(days / 30.4))
            : days < 730 ? qsTr("Last year")
            : qsTr("%n years ago", "", Math.floor(days / 365));
    }

    function played(seconds: real): string {
        const days = daysAgo(seconds);
        return days <= 0 ? qsTr("Played today")
            : days === 1 ? qsTr("Played yesterday")
            : days < 14 ? qsTr("Played %n days ago", "", days)
            : days < 60 ? qsTr("Played %n weeks ago", "", Math.floor(days / 7))
            : days < 365 ? qsTr("Played %n months ago", "", Math.floor(days / 30.4))
            : days < 730 ? qsTr("Played last year")
            : qsTr("Played %n years ago", "", Math.floor(days / 365));
    }

    function added(seconds: real): string {
        const days = daysAgo(seconds);
        return days <= 0 ? qsTr("Added today")
            : days === 1 ? qsTr("Added yesterday")
            : days < 14 ? qsTr("Added %n days ago", "", days)
            : qsTr("Added %n weeks ago", "", Math.floor(days / 7));
    }

    function shortTime(seconds: real): string {
        return seconds < 3600 ? qsTr("%1 min").arg(Math.max(1, Math.round(seconds / 60)))
            : qsTr("%1 h").arg(Math.round(seconds / 3600));
    }

    function longTime(seconds: real): string {
        const hours = Math.round(seconds / 3600);
        return seconds < 3600 ? qsTr("%1 minutes played").arg(Math.max(1, Math.round(seconds / 60)))
            : hours === 1 ? qsTr("1 hour played") : qsTr("%n hours played", "", hours);
    }
}
