import org.wildos.shell as WildOS

// Says when any desktop's layout changes, which KWin's QML has no way to
// hear from D-Bus by itself. On its own and loaded by file name, so without
// wildos-shell the snap layouts still work.
WildOS.ArrangedWindows {}
