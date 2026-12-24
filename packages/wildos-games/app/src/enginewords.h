#pragma once

#include <QtGlobal>

// The engine's own sentences that reach the interface. Say.engine() finds a translation by the
// English, so each has to match the engine's to the letter; games_tests checks that they do.
inline constexpr const char *engineWords[] = {
    QT_TRANSLATE_NOOP("Engine", "Using Steam's local achievement cache"),
    QT_TRANSLATE_NOOP("Engine", "Steam ID saved"),
    QT_TRANSLATE_NOOP("Engine", "Enter your 17-digit Steam ID. It starts with 7656119."),
    QT_TRANSLATE_NOOP("Engine", "A Steam Web API key is 32 hexadecimal characters"),
    QT_TRANSLATE_NOOP("Engine", "Add a Steam Web API key in settings"),
    QT_TRANSLATE_NOOP("Engine", "Steam API key saved securely"),
    QT_TRANSLATE_NOOP("Engine", "Steam API key removed"),
    QT_TRANSLATE_NOOP("Engine", "Steam connection ready"),
    QT_TRANSLATE_NOOP("Engine", "Steam rejected the API key. Replace it in settings."),
    QT_TRANSLATE_NOOP("Engine", "Steam is unreachable. Showing cached achievement data."),
    QT_TRANSLATE_NOOP("Engine", "Not signed in to Epic"),
    QT_TRANSLATE_NOOP("Engine", "Signed in to Epic"),
    QT_TRANSLATE_NOOP("Engine", "Signing in to Epic"),
    QT_TRANSLATE_NOOP("Engine", "Signed out of Epic"),
    QT_TRANSLATE_NOOP("Engine", "Epic is unreachable. Try again when you are online."),
    QT_TRANSLATE_NOOP("Engine", "Add a RetroAchievements Web API key"),
    QT_TRANSLATE_NOOP("Engine", "RetroAchievements username saved"),
    QT_TRANSLATE_NOOP("Engine", "RetroAchievements key saved securely"),
    QT_TRANSLATE_NOOP("Engine", "RetroAchievements key removed"),
    QT_TRANSLATE_NOOP("Engine", "RetroAchievements connection ready"),
    QT_TRANSLATE_NOOP("Engine", "Connect IGDB in settings for game insights"),
    QT_TRANSLATE_NOOP("Engine", "IGDB credentials saved securely"),
    QT_TRANSLATE_NOOP("Engine", "IGDB connection removed"),
    QT_TRANSLATE_NOOP("Engine", "IGDB connection ready"),
    QT_TRANSLATE_NOOP("Engine", "IGDB rejected those credentials"),
    QT_TRANSLATE_NOOP("Engine", "Steam could not open the game. Check that Steam is installed."),
    QT_TRANSLATE_NOOP("Engine", "Steam could not start the installation."),
    QT_TRANSLATE_NOOP("Engine", "Steam could not be asked to uninstall the game."),
    QT_TRANSLATE_NOOP("Engine", "Lutris could not be started. Open Lutris and try again."),
    QT_TRANSLATE_NOOP("Engine", "Heroic could not be started. Open Heroic and try again."),
    QT_TRANSLATE_NOOP("Engine", "Could not start this native game. Check its executable and permissions."),
};
