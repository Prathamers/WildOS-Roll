pragma Singleton

import QtQuick

// Lets any page open another without reaching up through the item tree.
// The window registers itself here when it starts.
QtObject {
    property var window: null
    // Something a page should do once it is open, asked for from outside
    // (wildos-settings --page signin-wallet asks Sign-in options to open
    // its saved passwords dialog, --page update-install asks Updates to
    // install what is waiting). The page clears it when done.
    property string request: ""
    // What a page about one of many things is about: the Windows app whose
    // page "windowsapp" is.
    property string subject: ""

    function open(id) {
        if (window) {
            window.openPage(id);
        }
    }

    // Opens a page scrolled to one of its settings and lights it, as a
    // search result does. setting is the row's English title, as the page
    // writes it, so it is matched in the display language.
    function openSetting(id, setting) {
        if (window) {
            window.openSetting(id, setting);
        }
    }
}
