import QtQuick

// A small widget's content: its lines spread over the square, the first at
// the top and the last at the bottom.
Column {
    id: tile

    spacing: {
        let used = 0;
        let count = 0;
        for (const line of children) {
            if (line.visible) {
                used += line.height;
                ++count;
            }
        }
        return count > 1 ? (height - used) / (count - 1) : 0;
    }
}
