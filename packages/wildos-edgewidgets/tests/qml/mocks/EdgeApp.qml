pragma Singleton

import QtQuick

QtObject {
    property bool editing: false
    property bool locked: false
    property bool gaming: false
    function finishEditing() {
        editing = false;
    }
}
