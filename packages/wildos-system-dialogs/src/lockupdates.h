#pragma once

#include <QString>

// The one line about updates on the lock screen (wildos-branding's
// LockUpdates.qml): what happens to updates while the person is away, going
// by the choices in Settings > Updates. It is a promise to someone walking
// away from the PC, so it is only made when everything it depends on is
// known; anything that could not be found out counts against it.
namespace LockUpdates
{
struct State {
    // Paused in Settings, or a start-up that never updates (recovery, a
    // restore point, the live session).
    bool held = true;
    // An installed update waits for a restart.
    bool restartPending = false;

    // "Install updates automatically", and what the background install
    // needs to find anything: the daily check left on, a connection, and
    // neither battery power nor a metered connection.
    bool autoInstall = false;
    bool checksOn = false;
    bool online = false;
    bool pluggedIn = false;
    bool unmetered = false;

    // "Restart when no one is using the PC", with active hours neither now
    // nor about to begin, and nothing else that holds such a restart back:
    // a Snooze, a game or music, someone else signed in.
    bool autoRestart = false;
    bool outsideActiveHours = false;
    bool nothingHoldsRestart = false;

    // Left alone, the PC goes to sleep, and nothing happens after that. Read
    // for a PC that is plugged in, as nothing is promised on battery.
    bool sleeps = true;
    // The background install has started, which is in time all the same.
    bool installing = false;
};

// "", "install", "install-restart", "restart" or "ready", the words
// LockUpdates.qml knows.
inline QString line(const State &s)
{
    if (s.held) {
        return {};
    }
    const bool restarts = s.autoRestart && s.outsideActiveHours && s.nothingHoldsRestart && s.pluggedIn && !s.sleeps;
    if (s.restartPending) {
        return restarts ? QStringLiteral("restart") : QStringLiteral("ready");
    }
    if (!s.autoInstall || !s.checksOn || !s.online || !s.pluggedIn || !s.unmetered || (s.sleeps && !s.installing)) {
        return {};
    }
    return restarts ? QStringLiteral("install-restart") : QStringLiteral("install");
}

// Fills in what is asked of the system: the install choice, the daily
// check, power, network and sleep.
void read(State *state);

// Asks for a check for updates now the screen is locked. The service
// decides whether one is due. Never asks for a password: without the polkit
// rule that allows it, nothing happens.
void check();

// What the lock screen reads, with the time, so a line nobody keeps up to
// date goes away by itself. An empty line takes it away at once.
void write(const QString &line);
}
