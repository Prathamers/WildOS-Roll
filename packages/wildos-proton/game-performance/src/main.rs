//! Wild OS's game mode: while a game runs, the processor stays on
//! Performance and nothing pops up over the game, as Windows does.
//!
//! Windows gives a running game the processor's full speed; on Linux the
//! power profile stays on Balanced, which on a hybrid chip such as a 12th gen
//! Core costs frame rate in busy scenes. GameMode can't help here: games under
//! Proton run inside Steam's container, where its launcher and library don't
//! reach.
//!
//! Steam starts every game through its "reaper" process, outside the
//! container, with "SteamLaunch AppId=<id>" on its command line. While one
//! exists this holds the Performance profile through power-profiles-daemon,
//! the same hold a video call or a game asking for it would take; it is let
//! go when the last game closes, or by the daemon itself if this process ever
//! dies.
//!
//! Games from Heroic, Lutris and umu-launcher count as well; game_from and
//! from_heroic say how each is told apart.
//!
//! While a game runs it also holds back notifications (the notification
//! server's own inhibit, as a full-screen video does, let go the same way),
//! unless Settings > Notifications has "When playing a game" off (wildosrc
//! [DoNotDisturb] WhenGaming, read on every check so the switch counts at
//! once), and leaves $XDG_RUNTIME_DIR/wildos-gaming in place, which the shell
//! checks before the Sticky Keys prompt (wildos-shell) and the Caps Lock and
//! Num Lock card (wildos-overlays) show anything.
//!
//! When a game starts it also shuts Windows mode down if it is running or
//! paused with no Windows app open, so the game gets the memory Windows
//! holds, unless wildosrc [Gaming] ShutDownWindowsMode is false (Settings >
//! Gaming). With a Windows app open it is left running, so starting a game
//! never asks about the work in Windows apps. Wild OS Proton's launcher asks
//! first, before the game itself starts, by leaving game-starting in
//! ~/.cache/wildos-proton, the one folder both sides of Steam's container
//! see: this renames it game-starting.wait while Windows shuts down and
//! removes it when done, and the launcher waits for that. A native game
//! has no such step, so Windows is shut down as it starts.
//!
//! With wildosrc [Gaming] GameScheduler on (Settings > Gaming) it also starts
//! wildos-game-scheduler.service while a game runs: scx_lavd, a processor
//! scheduler that puts the game ahead of background work. A polkit rule lets
//! the person at the PC start that one unit without a password. The kernel
//! goes back to its own scheduler when the unit stops, or if it stalls.
//!
//! It starts wildos-game-memory.service the same way, always: 2 MB memory
//! pages for everything while a game runs, which wildos-base otherwise keeps
//! for apps that ask and the Best performance power mode.
//!
//! It runs all session on every PC, so it is a small native program that
//! sleeps between checks rather than an interpreter with a main loop.

use std::ffi::OsStr;
use std::fs;
use std::os::fd::RawFd;
use std::os::unix::ffi::OsStrExt;
use std::os::unix::fs::MetadataExt;
use std::path::PathBuf;
use std::time::{Duration, Instant};

use dbus::arg::PropMap;
use dbus::channel::{BusType, Channel};
use dbus::message::MessageType;
use dbus::Message;

const POLL: Duration = Duration::from_secs(3);
const TIMEOUT: Duration = Duration::from_millis(5000);
const HOLD_TIMEOUT: Duration = Duration::from_secs(60);
const PPD: (&str, &str) = ("org.freedesktop.UPower.PowerProfiles", "/org/freedesktop/UPower/PowerProfiles");
const NOTIFY: (&str, &str) = ("org.freedesktop.Notifications", "/org/freedesktop/Notifications");
const WINMODE: (&str, &str) = ("org.wildos.WindowsMode1", "/org/wildos/WindowsMode1");
const SYSTEMD: (&str, &str) = ("org.freedesktop.systemd1", "/org/freedesktop/systemd1");
const SCHEDULER: &str = "wildos-game-scheduler.service";
const MEMORY: &str = "wildos-game-memory.service";
const MEMORY_ON: &str = "/run/wildos-game-memory";
// Windows mode's shutdown waits for Windows itself, up to its own limit.
const WINDOWS_TIMEOUT: Duration = Duration::from_secs(900);
// How long a game is held back for Windows at most.
const GAME_WAIT: Duration = Duration::from_secs(170);

fn uid() -> u32 {
    unsafe { libc::getuid() }
}

fn marker() -> PathBuf {
    let dir = std::env::var_os("XDG_RUNTIME_DIR").unwrap_or_else(|| format!("/run/user/{}", uid()).into());
    PathBuf::from(dir).join("wildos-gaming")
}

fn home() -> PathBuf {
    if let Some(home) = std::env::var_os("HOME") {
        return home.into();
    }
    unsafe {
        let pw = libc::getpwuid(libc::getuid());
        if !pw.is_null() && !(*pw).pw_dir.is_null() {
            let dir = std::ffi::CStr::from_ptr((*pw).pw_dir).to_bytes();
            return OsStr::from_bytes(dir).into();
        }
    }
    PathBuf::from("~")
}

fn config() -> PathBuf {
    match std::env::var_os("XDG_CONFIG_HOME") {
        Some(dir) if !dir.is_empty() => PathBuf::from(dir),
        _ => home().join(".config"),
    }
    .join("wildosrc")
}

fn cache_dir() -> PathBuf {
    match std::env::var_os("XDG_CACHE_HOME") {
        Some(dir) if !dir.is_empty() => PathBuf::from(dir),
        _ => home().join(".cache"),
    }
    .join("wildos-proton")
}

fn starting() -> PathBuf {
    cache_dir().join("game-starting")
}

fn starting_wait() -> PathBuf {
    cache_dir().join("game-starting.wait")
}

/// A true or false value from the text of wildosrc, `default` when it isn't
/// there or says anything else.
fn switch(text: &str, group: &str, key: &str, default: bool) -> bool {
    let mut in_group = false;
    for line in text.split(['\n', '\r']) {
        let line = line.trim();
        if let Some(name) = line.strip_prefix('[') {
            in_group = name.strip_suffix(']') == Some(group);
        } else if in_group {
            let (name, value) = line.split_once('=').unwrap_or((line, ""));
            if name.trim() == key {
                return match value.trim().to_lowercase().as_str() {
                    "true" => true,
                    "false" => false,
                    _ => default,
                };
            }
        }
    }
    default
}

fn setting(group: &str, key: &str, default: bool) -> bool {
    match fs::read(config()) {
        Ok(data) => switch(&String::from_utf8_lossy(&data), group, key, default),
        Err(_) => default,
    }
}

/// On unless set to false.
fn shut_windows_for_games() -> bool {
    setting("Gaming", "ShutDownWindowsMode", true)
}

/// Off unless set to true.
fn scheduler_for_games() -> bool {
    setting("Gaming", "GameScheduler", false)
}

/// A top-level value from Windows mode's Status, which is flat JSON: the
/// text after `"key":`, without quotes for a string.
fn json_value<'a>(text: &'a str, key: &str) -> Option<&'a str> {
    let at = text.find(&format!("\"{key}\""))? + key.len() + 2;
    let rest = text[at..].trim_start().strip_prefix(':')?.trim_start();
    if let Some(quoted) = rest.strip_prefix('"') {
        return quoted.split('"').next();
    }
    rest.split([',', '}']).next().map(str::trim)
}

/// Whether Windows mode's Status says Windows can be shut down for a game:
/// running or paused with no Windows app open. Shut down or saved to disk,
/// Windows holds no memory; while it is being set up or removed it must not
/// be stopped. With an app open its shutdown would ask about the work in it
/// every time a game starts, so the game goes ahead and Windows stays. A
/// Windows mode too old to say whether apps are open is left alone too.
fn windows_idle(status: &str) -> bool {
    let lifecycle = json_value(status, "lifecycle").unwrap_or("");
    json_value(status, "state") == Some("ready")
        && json_value(status, "removing") != Some("true")
        && (lifecycle == "Running" || lifecycle == "Paused")
        && json_value(status, "appsOpen") == Some("false")
}

/// The last part of a path, or the whole of a bare name.
fn file_name(arg: &[u8]) -> &[u8] {
    arg.rsplit(|&b| b == b'/').next().unwrap_or(arg)
}

/// The game a process's command line shows is running: Steam's app id, or the
/// launcher that started it.
fn game_from(args: &[&[u8]]) -> Option<String> {
    let first = *args.first()?;
    if first.ends_with(b"reaper") && args.contains(&b"SteamLaunch".as_slice()) {
        let app = args.iter().find_map(|a| a.strip_prefix(b"AppId="))?;
        return Some(String::from_utf8_lossy(app).into_owned());
    }
    // Lutris keeps this wrapper around for as long as the game runs. It
    // renames itself after the game where it can, and otherwise shows as the
    // script Python was given.
    if first.starts_with(b"lutris-wrapper: ") || args.iter().take(3).any(|a| file_name(a) == b"lutris-wrapper") {
        return Some("lutris".into());
    }
    // umu-run waits for its game too. It also installs winetricks verbs.
    if let Some(at) = args.iter().take(3).position(|a| file_name(a) == b"umu-run") {
        if args.get(at + 1).is_some_and(|a| !a.is_empty() && *a != b"winetricks") {
            return Some("umu".into());
        }
    }
    None
}

/// Whether an environment is one Heroic gives a game. Its helper for Epic
/// games leaves as soon as the game has started, so the game's own processes
/// are all there is to go by.
fn from_heroic(environ: &[u8]) -> bool {
    environ.split(|&b| b == 0).any(|v| v.strip_prefix(b"HEROIC_APP_NAME=").is_some_and(|name| !name.is_empty()))
}

fn running_game() -> Option<String> {
    let uid = uid();
    let entries = fs::read_dir("/proc").ok()?;
    let mut mine = Vec::new();
    let mut heroic = false;
    for entry in entries.flatten() {
        let name = entry.file_name();
        let pid = name.to_string_lossy();
        if pid.is_empty() || !pid.bytes().all(|b| b.is_ascii_digit()) {
            continue;
        }
        let path = entry.path();
        match fs::metadata(&path) {
            Ok(meta) if meta.uid() == uid => {}
            _ => continue,
        }
        let Ok(cmdline) = fs::read(path.join("cmdline")) else { continue };
        let args: Vec<&[u8]> = cmdline.split(|&b| b == 0).collect();
        if let Some(game) = game_from(&args) {
            return Some(game);
        }
        heroic |= file_name(args[0]) == b"heroic";
        mine.push(path);
    }
    // Environments are only worth reading while Heroic is open.
    (heroic && mine.iter().any(|p| fs::read(p.join("environ")).is_ok_and(|e| from_heroic(&e)))).then(|| "heroic".into())
}

/// On unless set to false, as Windows has it.
fn quiet_while_gaming() -> bool {
    setting("DoNotDisturb", "WhenGaming", true)
}

/// A HoldProfile call whose reply hasn't come yet: its serial and when to
/// stop waiting for it.
struct Pending {
    serial: u32,
    until: Instant,
}

enum Wake {
    Check,
    Stop,
}

struct GameMode {
    system: Channel,
    session: Channel,
    app: Option<String>,
    profile: Option<u32>,
    hold: Option<Pending>,
    quiet: Option<u32>,
    // Whether the gaming scheduler was asked for, so it is asked for once a
    // game: one that stopped by itself is not started again under the game.
    scheduler: bool,
    // Windows mode's Power("shutdown") still out.
    windows: Option<Pending>,
    // When the launcher's request was taken, while it waits.
    held_back: Option<Instant>,
    // inotify on the launcher's folder, so its request is answered at once
    // rather than at the next check; -1 without.
    launches: RawFd,
}

fn call(bus: &Channel, target: (&str, &str), method: &str, args: impl FnOnce(Message) -> Message) -> Result<Message, dbus::Error> {
    let msg = Message::new_method_call(target.0, target.1, target.0, method).expect("valid D-Bus names");
    bus.send_with_reply_and_block(args(msg), TIMEOUT)
}

impl GameMode {
    fn take(&mut self, app: &str) {
        if self.app.is_some() {
            return;
        }
        self.app = Some(app.to_owned());
        // Before the game has filled its memory: pages already handed out
        // small are only gathered into large ones slowly.
        self.unit("StartUnit", MEMORY);
        self.shut_windows();
        // power-profiles-daemon can take many seconds to answer while it
        // switches profile, so the reply is waited for alongside the checks
        // instead of given up on: a hold it grants after a caller stops
        // listening would never be let go. A call still out covers this game.
        if self.hold.is_none() {
            let reason = format!("Steam game {app}");
            let msg = Message::new_method_call(PPD.0, PPD.1, PPD.0, "HoldProfile")
                .expect("valid D-Bus names")
                .append3("performance", reason, "org.wildos.proton");
            if let Ok(serial) = self.system.send(msg) {
                self.hold = Some(Pending { serial, until: Instant::now() + HOLD_TIMEOUT });
            }
        }
        let _ = fs::write(marker(), format!("{app}\n"));
    }

    /// The answer to HoldProfile. With no power-profiles-daemon, or no
    /// Performance profile on this PC, the profile is left alone. A hold
    /// granted once the game has closed, or while stopping, goes straight back.
    fn held(&mut self, reply: Message) {
        self.hold = None;
        if reply.msg_type() != MessageType::MethodReturn {
            return;
        }
        let Ok(cookie) = reply.read1::<u32>() else { return };
        if self.app.is_some() && self.profile.is_none() {
            self.profile = Some(cookie);
        } else {
            self.release(cookie);
        }
    }

    fn release(&self, cookie: u32) {
        let _ = call(&self.system, PPD, "ReleaseProfile", |m| m.append1(cookie));
    }

    fn drop(&mut self) {
        if self.app.take().is_none() {
            return;
        }
        // First, as changing the power profile back can take seconds.
        self.schedule(false);
        self.unit("StopUnit", MEMORY);
        if let Some(cookie) = self.profile.take() {
            self.release(cookie);
        }
        self.unhush();
        let _ = fs::remove_file(marker());
    }

    /// Asks Windows mode to shut down if it is running or paused; true while
    /// that is under way.
    fn shut_windows(&mut self) -> bool {
        if self.windows.is_some() {
            return true;
        }
        if !shut_windows_for_games() {
            return false;
        }
        let owned = call(&self.session, ("org.freedesktop.DBus", "/org/freedesktop/DBus"), "NameHasOwner", |m| m.append1(WINMODE.0))
            .ok()
            .and_then(|r| r.read1::<bool>().ok())
            .unwrap_or(false);
        if !owned {
            return false;
        }
        let Some(status) = call(&self.session, WINMODE, "Status", |m| m).ok().and_then(|r| r.read1::<String>().ok()) else {
            return false;
        };
        if !windows_idle(&status) {
            return false;
        }
        let mut msg = Message::new_method_call(WINMODE.0, WINMODE.1, WINMODE.0, "Power").expect("valid D-Bus names").append1("shutdown");
        msg.set_auto_start(false);
        match self.session.send(msg) {
            Ok(serial) => {
                eprintln!("wildos-game-performance: shutting Windows mode down for a game");
                self.windows = Some(Pending { serial, until: Instant::now() + WINDOWS_TIMEOUT });
                true
            }
            Err(_) => false,
        }
    }

    /// Wild OS Proton's launcher asking before a game starts: taken as
    /// game-starting.wait while Windows shuts down, let go when it is done.
    fn launcher(&mut self) {
        if starting().exists() {
            if self.shut_windows() && fs::rename(starting(), starting_wait()).is_ok() {
                self.held_back = Some(Instant::now());
            } else {
                let _ = fs::remove_file(starting());
            }
        }
        if let Some(since) = self.held_back {
            if self.windows.is_none() || since.elapsed() >= GAME_WAIT {
                self.held_back = None;
                let _ = fs::remove_file(starting_wait());
            }
        }
    }

    fn hush(&mut self) {
        let Some(app) = &self.app else { return };
        if self.quiet.is_some() {
            return;
        }
        let reason = format!("Steam game {app}");
        self.quiet = call(&self.session, NOTIFY, "Inhibit", |m| m.append3("steam", reason, PropMap::new()))
            .ok()
            .and_then(|reply| reply.read1::<u32>().ok());
    }

    fn unhush(&mut self) {
        if let Some(cookie) = self.quiet.take() {
            let _ = call(&self.session, NOTIFY, "UnInhibit", |m| m.append1(cookie));
        }
    }

    fn schedule(&mut self, on: bool) {
        if self.scheduler == on {
            return;
        }
        self.scheduler = on;
        self.unit(if on { "StartUnit" } else { "StopUnit" }, SCHEDULER);
    }

    fn unit(&self, method: &str, unit: &str) {
        let msg = Message::new_method_call(SYSTEMD.0, SYSTEMD.1, "org.freedesktop.systemd1.Manager", method)
            .expect("valid D-Bus names")
            .append2(unit, "replace");
        if let Err(e) = self.system.send_with_reply_and_block(msg, TIMEOUT) {
            eprintln!("wildos-game-performance: {method} {unit}: {}", e.message().unwrap_or("failed"));
        }
    }

    fn check(&mut self) {
        self.launcher();
        match running_game() {
            Some(app) if !app.is_empty() => {
                self.take(&app);
                self.schedule(scheduler_for_games());
                if quiet_while_gaming() {
                    self.hush();
                } else {
                    self.unhush();
                }
            }
            _ => self.drop(),
        }
    }

    /// Reads what the system bus has sent, taking in the HoldProfile reply if
    /// it is there; false once the bus is gone.
    fn read_system(&mut self) -> bool {
        let alive = self.system.read_write(Some(Duration::ZERO)).is_ok();
        while let Some(msg) = self.system.pop_message() {
            if self.hold.as_ref().is_some_and(|p| msg.get_reply_serial() == Some(p.serial)) {
                self.held(msg);
            }
        }
        if self.hold.as_ref().is_some_and(|p| Instant::now() >= p.until) {
            self.hold = None;
        }
        alive && self.system.is_connected()
    }

    /// Whether both buses are still there. Nothing else is listened for, but
    /// whatever a bus sends is read off so it doesn't pile up in memory.
    fn connected(&mut self) -> bool {
        let system = self.read_system();
        let session = self.session.read_write(Some(Duration::ZERO)).is_ok() && self.session.is_connected();
        while let Some(msg) = self.session.pop_message() {
            if self.windows.as_ref().is_some_and(|p| msg.get_reply_serial() == Some(p.serial)) {
                self.windows = None;
            }
        }
        if self.windows.as_ref().is_some_and(|p| Instant::now() >= p.until) {
            self.windows = None;
        }
        system && session
    }

    /// Waits until `until`, or until SIGTERM or SIGINT (`signals`, a
    /// signalfd) or the system bus going away asks to stop, taking in a
    /// HoldProfile reply whenever it comes. With no `signals`, waits only
    /// for a reply still out.
    fn wait(&mut self, signals: Option<RawFd>, until: Instant) -> Wake {
        let bus = self.system.watch().fd;
        loop {
            if !self.read_system() {
                return Wake::Stop;
            }
            let now = Instant::now();
            let end = match (signals, &self.hold) {
                (Some(_), _) => until,
                (None, Some(p)) => p.until,
                (None, None) => return Wake::Check,
            };
            if now >= end {
                return Wake::Check;
            }
            let end = self.hold.as_ref().map_or(end, |p| end.min(p.until));
            let left = (end.saturating_duration_since(now).as_nanos().div_ceil(1_000_000)).clamp(1, i32::MAX as u128) as i32;
            let watching = signals.is_some();
            let mut fds = [
                libc::pollfd { fd: bus, events: libc::POLLIN, revents: 0 },
                libc::pollfd { fd: signals.unwrap_or(-1), events: libc::POLLIN, revents: 0 },
                libc::pollfd { fd: if watching { self.launches } else { -1 }, events: libc::POLLIN, revents: 0 },
                libc::pollfd {
                    fd: if watching && self.windows.is_some() { self.session.watch().fd } else { -1 },
                    events: libc::POLLIN,
                    revents: 0,
                },
            ];
            unsafe { libc::poll(fds.as_mut_ptr(), fds.len() as libc::nfds_t, left) };
            if fds[1].revents & libc::POLLIN != 0 {
                let mut info = [0u8; std::mem::size_of::<libc::signalfd_siginfo>()];
                unsafe { libc::read(fds[1].fd, info.as_mut_ptr().cast(), info.len()) };
                return Wake::Stop;
            }
            if fds[2].revents & libc::POLLIN != 0 {
                let mut events = [0u8; 4096];
                while unsafe { libc::read(self.launches, events.as_mut_ptr().cast(), events.len()) } > 0 {}
                return Wake::Check;
            }
            if fds[3].revents & libc::POLLIN != 0 {
                return Wake::Check;
            }
        }
    }
}

fn watch_launches() -> RawFd {
    let dir = cache_dir();
    let _ = fs::create_dir_all(&dir);
    let Ok(path) = std::ffi::CString::new(dir.as_os_str().as_bytes()) else { return -1 };
    unsafe {
        let fd = libc::inotify_init1(libc::IN_NONBLOCK | libc::IN_CLOEXEC);
        if fd >= 0 && libc::inotify_add_watch(fd, path.as_ptr(), libc::IN_CLOSE_WRITE | libc::IN_MOVED_TO) < 0 {
            libc::close(fd);
            return -1;
        }
        fd
    }
}

fn connect(bus: BusType) -> Channel {
    match Channel::get_private(bus) {
        Ok(mut channel) => {
            channel.set_watch_enabled(true);
            channel
        }
        Err(e) => {
            eprintln!("wildos-game-performance: {}", e.message().unwrap_or("could not connect to D-Bus"));
            std::process::exit(1);
        }
    }
}

fn main() {
    // Blocked and read from a signalfd, so a stop always runs the release
    // below rather than killing the process mid-call.
    let signals = unsafe {
        let mut set: libc::sigset_t = std::mem::zeroed();
        libc::sigemptyset(&mut set);
        libc::sigaddset(&mut set, libc::SIGTERM);
        libc::sigaddset(&mut set, libc::SIGINT);
        libc::sigprocmask(libc::SIG_BLOCK, &set, std::ptr::null_mut());
        libc::signalfd(-1, &set, libc::SFD_CLOEXEC)
    };

    let mut hold = GameMode {
        system: connect(BusType::System),
        session: connect(BusType::Session),
        app: None,
        profile: None,
        hold: None,
        quiet: None,
        scheduler: false,
        windows: None,
        held_back: None,
        launches: watch_launches(),
    };
    let _ = fs::remove_file(starting_wait());
    // A marker left by a crash would keep the shell quiet with no game open.
    let _ = fs::remove_file(marker());
    // Nor should its scheduler stay on. Asked only when one is loaded.
    if fs::read_to_string("/sys/kernel/sched_ext/state").is_ok_and(|s| s.trim() != "disabled") {
        hold.unit("StopUnit", SCHEDULER);
    }
    if PathBuf::from(MEMORY_ON).exists() {
        hold.unit("StopUnit", MEMORY);
    }

    let mut next = Instant::now();
    loop {
        // A bus going away ends the session's hold the way a stop does.
        if !hold.connected() {
            break;
        }
        hold.check();
        next += POLL;
        let now = Instant::now();
        if next < now {
            next = now + POLL;
        }
        if let Wake::Stop = hold.wait(Some(signals), next) {
            break;
        }
    }
    hold.drop();
    // A hold granted after this point would outlive the game, so a reply
    // still out is waited for and handed back.
    hold.wait(None, Instant::now());
}

#[cfg(test)]
mod tests {
    use super::{from_heroic, game_from, switch, windows_idle};

    const RUNNING: &str = r#"{"state": "ready", "lifecycle": "Running", "removing": false, "windows": 2, "appsOpen": false}"#;

    #[test]
    fn games_are_told_from_other_programs() {
        let game = |line: &str| {
            let args: Vec<&[u8]> = line.split('|').map(str::as_bytes).collect();
            game_from(&args)
        };
        assert_eq!(game("/home/a/.steam/ubuntu12_32/reaper|SteamLaunch|AppId=2215430|--|x"), Some("2215430".into()));
        assert_eq!(game("lutris-wrapper: Celeste"), Some("lutris".into()));
        assert_eq!(game("/usr/bin/python3|/app/share/lutris/bin/lutris-wrapper|Celeste|0|0|x"), Some("lutris".into()));
        assert_eq!(game("python3|/usr/bin/umu-run|/games/game.exe"), Some("umu".into()));
        assert_eq!(game("umu-run|winetricks|vcrun2022"), None);
        assert_eq!(game("umu-run|"), None);
        assert_eq!(game("/usr/bin/python3|/usr/bin/lutris"), None);
        assert_eq!(game("vim|a|b|/usr/bin/umu-run|x"), None);
        assert_eq!(game(""), None);
    }

    #[test]
    fn heroic_marks_its_games() {
        assert!(from_heroic(b"HOME=/home/a\0HEROIC_APP_NAME=Quail\0"));
        assert!(!from_heroic(b"HOME=/home/a\0HEROIC_APP_NAME=\0"));
        assert!(!from_heroic(b"X=HEROIC_APP_NAME=Quail\0"));
    }

    #[test]
    fn switches_are_read_from_their_own_group() {
        let text = "[Other]\nGameScheduler=true\n\n[Gaming]\nShutDownWindowsMode = False\n[DoNotDisturb]\nWhenGaming=false\n";
        assert!(!switch(text, "Gaming", "GameScheduler", false));
        assert!(!switch(text, "Gaming", "ShutDownWindowsMode", true));
        assert!(!switch(text, "DoNotDisturb", "WhenGaming", true));
        assert!(switch("[Gaming]\r\nGameScheduler=true\r\n", "Gaming", "GameScheduler", false));
        assert!(switch("", "Gaming", "ShutDownWindowsMode", true));
        assert!(!switch("[Gaming]\nGameScheduler=\n", "Gaming", "GameScheduler", false));
    }

    #[test]
    fn idle_windows_is_shut_down() {
        assert!(windows_idle(RUNNING));
        assert!(windows_idle(&RUNNING.replace("Running", "Paused")));
    }

    #[test]
    fn an_open_app_keeps_windows_running() {
        assert!(!windows_idle(&RUNNING.replace("\"appsOpen\": false", "\"appsOpen\": true")));
        assert!(!windows_idle(&RUNNING.replace(", \"appsOpen\": false", "")));
    }

    #[test]
    fn windows_off_or_busy_is_left_alone() {
        assert!(!windows_idle(&RUNNING.replace("Running", "Saved")));
        assert!(!windows_idle(&RUNNING.replace("\"ready\"", "\"setup\"")));
        assert!(!windows_idle(&RUNNING.replace("\"removing\": false", "\"removing\": true")));
    }
}
