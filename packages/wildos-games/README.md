# Games

One place for the games on this PC, whichever launcher they came from. The window is the game you are looking at: its artwork, a Play button, how long you have played, and rows of everything else underneath.

Games is built on [Omakade](https://github.com/btsouth/omakade) by Tyler South. Omakade finds the games, fetches their artwork, starts them, and keeps play time, achievements and controllers working. Wild OS replaced its interface and the parts that needed Omarchy and Hyprland. Both are free software under the GNU General Public License, version 3 or later. Omakade's own notices are in `engine/COPYRIGHT` and `engine/LICENSE`.

## Layout

| Path | What is in it |
| --- | --- |
| `app/qml/` | The interface, drawn with WildOS.UI |
| `app/src/` | What the interface needs beyond Omakade: Home's rows, the colour taken from each game's artwork, light copies of black logos, and the Steam store's short descriptions |
| `engine/` | Omakade 2.0.1, commit 899f87e, with the changes below |
| `engine/tests/`, `tests/` | Omakade's tests of its engine, and ours |
| `data/` | Icon, Start menu entry and Store details |

Names inside `engine/`, such as `OmakadeApp` and the `omakade_core` target, are Omakade's on purpose, so that its later versions can still be merged.

## Changed in the engine

- Programs, folders, services and D-Bus names say `wildos-games` or `org.wildos.games`, so Games and Omakade can both be installed.
- Omakade's QML interface, its Omarchy theme, its Omarchy plugin and the test program for its windows are gone.
- Notifications go to the desktop's own notification service.
- Displays are read from Qt instead of `hyprctl`.
- Game Mode silences notifications and pauses the night light through Plasma.
- Stop never touches KWin, Plasma's desktop or Xwayland.
- It builds with Qt 6.8 and LayerShellQt 6.3, which Debian 13 has.
- Steam games that are not installed are listed without a Web API key. `SteamLicences` reads the licences, packages and app details the Steam client keeps on the PC.
- `SteamArtwork` fetches the store's full size backgrounds and covers, and picks a screenshot for the background, as games come into view, and keeps them in `~/.cache/wildos-games/steam-art`. Only the numbers of games are sent.

## In the engine, not in the interface

| Feature | On Wild OS |
| --- | --- |
| Collections and tags, Year in Review, save backup and sync | The engine works, nothing opens them yet |
| Game Mode | Runs on the current display. Moving to another display or workspace needs a KWin version |
| In-game guide and Ask | Need an overlay of our own. Omakade draws theirs in Omarchy's shell |
| Highlights | Needs the screen from KWin, and `gpu-screen-recorder` |

## Building and testing

`WILDOS_ONLY="wildos-games" ./build-iso.sh --packages` from the top of the repository builds the package. For the tests, configure with `-DBUILD_TESTING=ON` and run `ctest`.
