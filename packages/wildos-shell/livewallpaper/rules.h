#pragma once

#include <QList>
#include <QRect>

// When a video wallpaper plays. Nothing here touches the screen or the
// session, so the tests can go through every case.
namespace LiveRules
{
struct Now {
    // The processor draws this desktop (no graphics card, a virtual
    // machine): decoding a video as well would slow everything else down.
    bool software = false;
    // Settings > Accessibility > Reduce motion.
    bool reducedMotion = false;
    // The sign-in splash is still up.
    bool splash = false;
    bool locked = false;
    bool screenOff = false;
    bool covered = false;
    bool gaming = false;
    bool onBattery = false;
    bool powerSaver = false;
    bool pauseOnBattery = true;
};

enum class Show {
    // The still picture, with no video opened for it.
    Still,
    // Nobody can see this screen's desktop: paused, and closed after a while.
    Unseen,
    // Paused on the frame it had reached, to save the battery.
    Held,
    Playing,
};

Show decide(const Now &now);

// The windows leave nothing of the desktop to see on `screen` but the strips
// above and below them that the taskbar and the top bar sit on.
bool covered(const QList<QRect> &windows, const QRect &screen);
}
