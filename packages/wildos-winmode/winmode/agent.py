"""The Windows mode agent: one per person, in their session (brief section 3).

It owns what belongs to the person rather than the PC: the one RemoteApp
connection and its password (kept in their keyring), taskbar grouping of
the windows it brings, the Start entries and file types for Windows apps,
and pushing their light or dark look to Windows. Everything that touches
the guest itself goes through the system service (system.py).

Served on the session bus as org.wildos.WindowsMode1, the interface
Settings already reads (wildos-settings, windowsmode.h): Status is one JSON
object, Changed says to read it again, and calls that can fail answer with
a sentence to show, or nothing.
"""

import json
import os
import shutil
import signal
import subprocess
import sys
import time

from gi.repository import Gio, GLib

from . import config, dbusutil, documents, launchers, launchlog, msdl, paths, problems, rdp, reach, theme, xsmp

XML = """
<node>
  <interface name="org.wildos.WindowsMode1">
    <method name="Status"><arg type="s" direction="out"/></method>
    <method name="Launch">
      <arg name="app" type="s" direction="in"/>
      <arg name="files" type="as" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="LaunchProgram">
      <arg name="path" type="s" direction="in"/>
      <arg name="args" type="as" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="UninstallApp">
      <arg name="app" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="RunInstaller">
      <arg name="path" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="OutsideSharedFolders">
      <arg name="files" type="as" direction="in"/>
      <arg type="as" direction="out"/>
    </method>
    <method name="CopyIntoDocuments">
      <arg name="files" type="as" direction="in"/>
      <arg type="as" direction="out"/>
    </method>
    <method name="Power">
      <arg name="action" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="Documents"><arg type="s" direction="out"/></method>
    <method name="RefreshApps"><arg type="s" direction="out"/></method>
    <method name="SetOption">
      <arg name="key" type="s" direction="in"/>
      <arg name="value" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="SetAppInternet">
      <arg name="app" type="s" direction="in"/>
      <arg name="allowed" type="b" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="SetProductKey">
      <arg name="key" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="CheckUpdates"><arg type="s" direction="out"/></method>
    <method name="OpenDesktop"><arg type="s" direction="out"/></method>
    <method name="ActivateWithAccount"><arg type="s" direction="out"/></method>
    <method name="EndActivation"><arg type="s" direction="out"/></method>
    <method name="ActivationPassword"><arg type="s" direction="out"/></method>
    <method name="Repair"><arg type="s" direction="out"/></method>
    <method name="Remove"><arg type="s" direction="out"/></method>
    <method name="StartSetup">
      <arg name="request" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="PauseSetup"><arg type="s" direction="out"/></method>
    <method name="ResumeSetup"><arg type="s" direction="out"/></method>
    <method name="CancelSetup"><arg type="s" direction="out"/></method>
    <method name="ChooseIso">
      <arg name="path" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="OpenDownloadPage"><arg type="s" direction="out"/></method>
    <method name="Firmware"><arg type="s" direction="out"/></method>
    <method name="ShowSetupProgress"/>
    <signal name="Changed"/>
  </interface>
</node>
"""

NOT_YET = "This isn't available yet."
REMOVING = "Windows mode is being removed."
ACTIVATING = ("Windows is open for activation. Finish in the Windows desktop, or press Cancel in Settings, "
              "then try again.")
# How often Windows is asked whether it is activated while the person works
# through Microsoft's troubleshooter.
ACTIVATION_CHECK_SECONDS = 10
# A blocked app that has moved is looked for in Windows' Start menu this
# often.
INTERNET_LOOK_S = 600
# How long a launch waits for a new connection's session to be up.
SESSION_WAIT = 90
# Seconds after sign-in before Windows is started ahead of time.
PRESTART_DELAY = 45
# Seconds after the agent starts before Windows apps kept as Wild OS shut
# down are brought back.
KEPT_DELAY = 5
# The question before Windows (or Wild OS) shuts down waits for the person;
# the system dialog takes the safe choice itself after 60 seconds.
ASK_TIMEOUT = 600
# Windows' own restart and shutdown can take minutes with updates.
POWER_TIMEOUT = 900
# Keeping Windows apps' work as the session ends: a save that takes longer
# carries on, but the session's end no longer waits for it.
LEAVE_SAVE_TIMEOUT = 75
# A launch is watched every 1.5 s for up to two minutes; its program gone
# on three polls in a row (4.5 s, longer than any launcher takes to hand
# over) with no new window means it ended before it opened.
LAUNCH_WATCH_MS = 1500
LAUNCH_WATCH_POLLS = 80
LAUNCH_GONE_POLLS = 3
# An installer is asked after every 20 s whether it, or a program it started,
# is still running; each yes keeps Windows running for a minute more, so an
# installer working with no window on screen isn't paused or shut down
# halfway. Two noes in a row, or an hour, end the watch.
INSTALLER_POLL_S = 20
INSTALLER_KEEP_S = 60
INSTALLER_WATCH_S = 3600
# While a launch waits for its app's window the service is told so this
# often, each time for a minute: Windows was paused under a launch still
# signing in, a minute after Windows had woken for it (#391).
LAUNCH_KEEP_S = 30
# A launch stops holding Windows up after this long without a result.
LAUNCH_KEEP_MAX_S = 5 * 60
# While the whole Windows desktop is open, the service is told so this often,
# each time for twice as long, so Windows isn't paused under it (#304) and a
# hold this agent can no longer renew ends by itself.
DESKTOP_RENEW_S = 60
# A waiting launch's stage goes to its loading window again this often.
STAGE_RESEND_MS = 5000
# A launch wildos-rdp never answered for is let go after this long (its
# own loading window gives up after ten minutes).
LAUNCH_FORGET_S = 15 * 60
# A finished launch is kept this long, so a later result for it (the app
# showed after its loading window said it failed) still counts.
RESULT_KEEP_S = 10 * 60
# A launch whose connection ends after its app was started in Windows
# connects again and keeps waiting for the window (#237: Affinity's window
# came a minute after its launch was recorded as failed): at most this many
# times, and only this long after the click. Past that, wildos-rdp's own
# deadline says the app is late, as for any launch.
HANDOVER_TRIES = 2
HANDOVER_WITHIN_S = 120
# How long after wildos-rdp said its connection was lost the process may
# take to end before the launch is recorded as failed anyway.
HANDOVER_EXIT_S = 10
# A window of a launch's app that Windows lists as on screen but that has
# not appeared here after this long (#253: Affinity's, listed 38 s in and
# never shown) is looked into: wildos-rdp says why and shows it, and
# wild-guest brings it out in Windows. Tried this many times, this far
# apart, for at most this many of the launch's windows.
LISTED_GRACE_MS = 5000
LISTED_AGAIN_MS = 8000
LISTED_TRIES = 3
LISTED_MAX = 8
# An app that was already running in Windows before the click, with no
# window at all, takes every later start of itself when it runs one copy
# only, and nothing ever shows (#253: Affinity had hung while it started).
# Its copies are looked at when the launch begins and every STUCK_PROBE_MS
# from STUCK_FIRST_MS; once STUCK_AFTER_S have passed with still no window
# of the program, hidden ones included, and its copies idle (at most
# STUCK_IDLE_PCT of one processor between two looks STUCK_SPAN_S or more
# apart), the loading window asks whether to end them and open the app
# again. Never ended without that yes: a copy may hold unsaved work.
# Looked for until STUCK_WATCH_S after the click; a few looks are kept in
# the launch's record.
STUCK_FIRST_MS = 9000
STUCK_PROBE_MS = 3000
STUCK_AFTER_S = 15
STUCK_SPAN_S = 2.5
STUCK_IDLE_PCT = 2.0
STUCK_WATCH_S = 180
STUCK_PROBES_KEPT = 12
# After Windows becomes ready with no connection, the connection opens in
# the background this long later, unless something else opened one.
PRECONNECT_DELAY_S = 3
SECRET_ATTRS = ["service", "org.wildos.WindowsMode1", "account"]
# The Office apps a setup with Office brings, as boards 9.13 and 9.14 name
# them, by their Start entries' ids.
OFFICE_APPS = [("word", "Word"), ("excel", "Excel"), ("powerpoint", "PowerPoint"), ("outlook", "Outlook")]


class Answer:
    """Stands in for a D-Bus caller's Deferred when the agent asks itself:
    then(value) gets the answer, on the main loop."""

    def __init__(self, then):
        self.then = then

    def done(self, value):
        GLib.idle_add(lambda: (self.then(value), False)[1])

    def error(self, message):
        self.done(message)


def log(*parts):
    print(*parts, file=sys.stderr, flush=True)


def report_crash(comm, exe, why):
    """Offers Report a problem as a crashed program does: wildos-report's
    crash watcher picks up a note in this account's runtime folder and says
    "Windows mode closed unexpectedly", and the report then carries the
    Windows desktop's log. A connection that drops ends wildos-rdp with an
    error rather than a crash, so systemd-coredump never writes one."""
    runtime = os.environ.get("XDG_RUNTIME_DIR") or f"/run/user/{os.getuid()}"
    folder = os.path.join(runtime, "wildos-report", "crashes")
    stamp = int(time.time() * 1_000_000)
    name = f"{stamp}-{os.getpid()}"
    try:
        os.makedirs(folder, mode=0o700, exist_ok=True)
        part = os.path.join(runtime, "wildos-report", f".{name}")
        with open(part, "w") as f:
            f.write(f"comm={comm}\nexe={exe}\nsignal={why}\npid=0\ntime={stamp}\n")
        os.replace(part, os.path.join(folder, f"{name}.crash"))
    except OSError as e:
        log("couldn't offer Report a problem:", e)


def split_arguments(text):
    """A Start menu shortcut's arguments as a list, Windows-style: quotes
    group, backslashes stay."""
    out, cur, quoted, any_char = [], [], False, False
    for ch in text or "":
        if ch == '"':
            quoted, any_char = not quoted, True
        elif ch.isspace() and not quoted:
            if cur or any_char:
                out.append("".join(cur))
            cur, any_char = [], False
        else:
            cur.append(ch)
    if cur or any_char:
        out.append("".join(cur))
    return out


def wake_key(came_from, via):
    return f"{came_from}/{via}"


# Until this PC has timed each path itself: a cold start of Windows and its
# sign-in, restoring from disk, and opening the connection to a Windows that
# is already awake.
DEFAULT_WAKE = {
    # Measured on an XPS 13 9310: 82 s to Remote Desktop, 108 s to Word.
    "stopped/new connection": 90,
    "saved/new connection": 15,
    "paused/new connection": 8,
    "running/new connection": 8,
}


def slow_reason(lifecycle, name):
    """Why opening an app is taking longer (board 9.13), from what the agent
    knows: how Windows was when the app was opened. Empty when nothing is
    known, and wildos-rdp says it plainly in its own words."""
    if lifecycle in ("Stopped", "NotInstalled", None):
        return (f"Windows is starting up from off, which takes a minute or two and only happens now and then. "
                f"{name} will open as soon as it's ready.")
    if lifecycle == "Saved":
        return f"Windows mode is being brought back from where it was saved. {name} will open as soon as it's ready."
    return ""


def app_window(w):
    """Whether a window Windows lists could be an app's own window, worth
    bringing out when it doesn't appear: app sized, and not a tool window
    (a splash, a menu, a shadow) unless it asks for a taskbar button. One
    shown as the app's window would take its loading window and end the
    launch."""
    try:
        exstyle = int(w.get("exstyle") or 0)
        big = int(w.get("width") or 0) >= 160 and int(w.get("height") or 0) >= 100
    except (TypeError, ValueError):
        return False
    return big and (not w.get("tool") or bool(exstyle & 0x40000))


def describe_listed(w):
    """How Windows has a window, for the log: what decides whether
    RemoteApp's client shows it. Never its title."""
    def num(k):
        try:
            return int(w.get(k) or 0)
        except (TypeError, ValueError):
            return 0
    parts = [w.get("class") or "?"]
    if "style" in w:
        parts.append(f"style {num('style'):08x} ex {num('exstyle'):08x}")
    if num("owner"):
        parts.append(f"owned by {num('owner'):08x}")
    parts.append(f"{num('width')}x{num('height')}" + (f" at {num('x')},{num('y')}" if "x" in w else ""))
    parts += [word for key, word in (("tool", "tool window"), ("minimized", "minimised"), ("cloaked", "cloaked")) if w.get(key)]
    if w.get("onscreen") is False:
        parts.append("off every monitor")
    return ", ".join(parts)


def launch_state(rec):
    """The target a launch is held to (brief 5.5a): warm or cold when Windows
    was paused or running, saved or stopped otherwise."""
    came_from = rec.get("from")
    if came_from in ("saved", "stopped"):
        return came_from
    return ("warm" if rec.get("warm") else "cold") + "-" + (came_from or "running")


# Settings' "Camera and microphone" for Windows apps: ask (Wild OS asks when
# a Windows app starts using one, as for any app), always or never. Printers
# have a switch of their own. A change reaches the next connection.
CAMERA_MIC = ("ask", "always", "never")
MAX_FOLDERS = 24
# Folders that hold the running system rather than anyone's files.
SYSTEM_FOLDERS = ("/proc", "/sys", "/dev", "/run", "/boot", "/etc", "/usr", "/bin", "/sbin", "/lib", "/var/lib")


def shareable(entry):
    """A folder Settings may share: one of the person's named folders,
    every plugged-in drive, or a folder of their own choosing that exists
    and isn't part of the running system."""
    if entry in config.FOLDER_CHOICES or entry == paths.DRIVES:
        return True
    if not isinstance(entry, str) or not entry.startswith("/") or "\n" in entry:
        return False
    real = os.path.realpath(entry)
    if real == "/" or any(real == f or real.startswith(f + "/") for f in SYSTEM_FOLDERS):
        return real.startswith("/run/media/")
    return os.path.isdir(real) and os.access(real, os.R_OK)


def signs_in(creds):
    """Credentials a connection can use: a password, or the blank one an
    existing Windows' account may have."""
    return bool(creds.get("password")) or (creds.get("blank") is True and creds.get("password") == "")


class Keyring:
    """The Windows account's password in the person's keyring (KWallet
    serves the Secret Service on Wild OS), through libsecret's secret-tool.
    Without a keyring it is only kept in memory, and a new one is set the
    next time the agent starts."""

    def __init__(self):
        self.memory = {}
        self.tool = shutil.which("secret-tool")

    def usable(self):
        """Only a keyring that already exists. Asking KWallet for one that
        doesn't makes it ask the person to create one (the Blowfish or GPG
        dialog), which happens after an automatic first sign-in, when
        pam_kwallet had no password to make it with. Without one the
        password stays in memory and a new one is set next time."""
        if not self.tool:
            return False
        data = os.environ.get("XDG_DATA_HOME") or os.path.join(os.path.expanduser("~"), ".local", "share")
        return os.path.exists(os.path.join(data, "kwalletd", "kdewallet.kwl"))

    def get(self, account):
        if account in self.memory:
            return self.memory[account]
        if self.usable():
            try:
                p = subprocess.run([self.tool, "lookup", *SECRET_ATTRS, account], capture_output=True, text=True, timeout=10)
                if p.returncode == 0 and p.stdout:
                    # A password set while KWallet was slow to answer is
                    # newer than the one it hands back, and wins.
                    return self.memory.setdefault(account, p.stdout.rstrip("\n"))
            except (OSError, subprocess.TimeoutExpired):
                pass
        return None

    def put(self, account, password):
        self.memory[account] = password
        if self.usable():
            try:
                subprocess.run([self.tool, "store", "--label", "Windows mode", *SECRET_ATTRS, account],
                               input=password, text=True, capture_output=True, timeout=10)
            except (OSError, subprocess.TimeoutExpired):
                pass

    def forget(self, account):
        self.memory.pop(account, None)
        if self.usable():
            try:
                subprocess.run([self.tool, "clear", *SECRET_ATTRS, account], capture_output=True, timeout=10)
            except (OSError, subprocess.TimeoutExpired):
                pass


class Agent:
    def __init__(self, session, system):
        self.session = session
        self.system_bus = system
        self.options = config.read_json(config.user_config_file(), {}) or {}
        self.options.setdefault("open_files", True)
        self.registry = launchers.load_registry()
        self.keyring = Keyring()
        rdp.DEVICES.update(self.devices())
        self.credential_waiters = None
        self.host = {}
        # What follow_internet last sent, asked Windows and told the person.
        self.internet_sent = None
        self.internet_looked = -INTERNET_LOOK_S
        self.internet_told = set()
        self.windows = []
        self.queue = []
        # The sign-in-only connection after Windows starts ahead of time.
        self.preparing = None
        self.waking = False
        self.removing = False
        # Whether Start offers the Windows desktop, once this agent has said.
        self.desktop_offered = None
        # Launches by id, until a while after their result (new_launch).
        self.pending = {}
        self.stage_timer = None
        self.windows_state_sent = None
        launches = launchlog.read(os.path.join(config.user_data_dir(), "launches.jsonl"))
        # This PC's usual time for each stage of a launch, by starting point.
        self.learned = launchlog.learn(launches)
        self.last_launch = launches[-1] if launches else None
        # Settings' recent problems: the last failed launches (#237).
        self.problems = problems.recent(launches)
        self.last_app = None
        self.refreshed = False
        # A connection opened ahead of the first app, with none in it, and
        # the last wake it was opened after.
        self.preconnected = False
        self.preconnect_for = None
        self.last_wake_seen = None
        # Installers handed over by RunInstaller, by program name: once their
        # windows have all closed, Windows' Start menu is read again so the
        # new app gets its Start entry.
        self.installers = {}
        # An installer was run since the Start menu was last read. Some hand
        # over to a second program and close, so their own windows never
        # show; the menu is then read once every Windows app has closed.
        self.installed_since_refresh = False
        self.history = config.read_json(os.path.join(config.user_data_dir(), "history.json"), {}) or {}
        self.wake_times = config.read_json(os.path.join(config.user_data_dir(), "wake-times.json"), {}) or {}
        # Times "Show progress" was asked for (the setup notification, or
        # Start's "Setting up" button): the taskbar's Windows mode item opens
        # its panel each time this goes up.
        self.progress_requests = 0
        # Notifications with buttons, by id: what each button does.
        self.notification_actions = {}
        session.signal_subscribe("org.freedesktop.Notifications", "org.freedesktop.Notifications", None,
                                 "/org/freedesktop/Notifications", None, Gio.DBusSignalFlags.NONE, self.notification_signal)
        # The windows already open when the "Starting Windows" card went up.
        self.starting = None
        self.starting_timer = None
        self.conn = rdp.Connection(self.connection_changed, self.auth_failed,
                                   os.path.join(config.user_data_dir(), "connection.log"), on_exit=self.connection_exited)
        # Anything installed from the whole Windows desktop gets its Start
        # entry once the desktop closes.
        self.desktop = rdp.Connection(self.desktop_changed, self.auth_failed,
                                      os.path.join(config.user_data_dir(), "desktop.log"), desktop=True)
        # Activating with a Microsoft account (issue 56): the desktop signed
        # in to the account made for it, what stage it is at (starting, open
        # or ending) and how the last one went.
        self.activation_desktop = rdp.Connection(self.activation_desktop_changed, lambda: None,
                                                 os.path.join(config.user_data_dir(), "activation.log"), desktop=True)
        self.activation = None
        self.activation_account = None
        self.activation_result = None
        self.activation_timer = None
        self.activation_tidied = False
        # wildos-rdp's windows for apps being opened, by token, and its
        # interface on the session bus.
        self.loading = {}
        self.remote = rdp.RemoteApp(session, on_window=self.remote_window, on_window_gone=self.remote_window_gone,
                                    on_loading=self.remote_loading,
                                    on_details=self.remote_details, on_close_stalled=self.remote_close_stalled,
                                    on_retry=self.remote_retry, on_result=self.remote_result, on_action=self.remote_action,
                                    on_appeared=self.remote_appeared, on_wake=self.remote_wake)
        # Launches still waiting for their first window, watched for a
        # program that ends before it shows one.
        self.watched = []
        # Those whose program ended, for Try again.
        self.ended_launches = []
        self.export = dbusutil.Exported(session, config.OBJECT_PATH, XML, config.AGENT_INTERFACE, {
            "Status": (self.m_status, "s", False),
            "Launch": (self.m_launch, "s", False),
            "LaunchProgram": (self.m_launch_program, "s", False),
            "RunInstaller": (self.m_run_installer, "s", False),
            "UninstallApp": (self.m_uninstall_app, "s", False),
            "OutsideSharedFolders": (self.m_outside, "as", False),
            "CopyIntoDocuments": (self.m_copy, "as", False),
            "RefreshApps": (self.m_refresh, "s", False),
            "Power": (self.m_power, "s", False),
            "Documents": (self.m_documents, "s", False),
            "SetOption": (self.m_set_option, "s", False),
            "SetAppInternet": (self.m_set_app_internet, "s", False),
            "SetProductKey": (self.m_set_product_key, "s", False),
            "CheckUpdates": (lambda sender: NOT_YET, "s", False),
            "OpenDesktop": (self.m_open_desktop, "s", False),
            "ActivateWithAccount": (self.m_activate_with_account, "s", False),
            "EndActivation": (self.m_end_activation, "s", False),
            "ActivationPassword": (self.m_activation_password, "s", False),
            "Repair": (lambda sender: NOT_YET, "s", False),
            "Remove": (self.m_remove, "s", False),
            "StartSetup": (self.m_start_setup, "s", False),
            "PauseSetup": (lambda sender, defer: self.setup_control("pause", "", defer), "s", False),
            "ResumeSetup": (lambda sender, defer: self.setup_control("resume", "", defer), "s", False),
            "CancelSetup": (lambda sender, defer: self.setup_control("cancel", "", defer), "s", False),
            "ChooseIso": (lambda sender, path, defer: self.setup_control("iso", path, defer), "s", False),
            "OpenDownloadPage": (self.m_open_download_page, "s", False),
            "Firmware": (self.m_firmware, "s", False),
            "ShowSetupProgress": (self.m_show_setup_progress, None, False),
        })
        system.signal_subscribe(config.BUS_NAME, config.HOST_INTERFACE, None, config.OBJECT_PATH, None,
                                Gio.DBusSignalFlags.NONE, self.host_signal)
        self.tagger = None
        if os.environ.get("DISPLAY"):
            try:
                from . import windows
                self.tagger = windows.Tagger(self.lookup_window, self.window_tagged, self.rail_seen)
            except Exception as e:
                log("window grouping is off:", e)
        # Asked before the first call is answered (none is until this
        # returns), so a just-started agent never reports "not set up" on a PC
        # that is.
        self.refresh_host_now()
        self.watch_theme()
        GLib.timeout_add_seconds(5, lambda: (self.push_warm(), False)[1])
        # Shortly after sign-in, once the desktop and its startup apps have
        # settled, Windows is started ahead of time (with a small share of the
        # processor) and signed in to, so the first Windows app opens from
        # memory into a session that is ready. The service declines when
        # Settings says to start Windows only for an app, on battery, without
        # enough free memory, or when Windows is already up.
        GLib.timeout_add_seconds(PRESTART_DELAY, lambda: (self.prestart(), False)[1])
        # Work kept as Wild OS last shut down (board 9.9) comes back a moment
        # after sign-in, once the desktop is up.
        GLib.timeout_add_seconds(KEPT_DELAY, lambda: (self.reopen_kept(), False)[1])
        # Asked as the session ends, like an app with unsaved work.
        self.leaving = xsmp.LeaveWatcher(log)
        self.session_end = xsmp.Client(session, self.windows_open, self.ask_before_leaving, log)

    def prestart(self):
        if self.host.get("kept") or self.removing or self.activation:
            return
        def done(reply):
            if isinstance(reply, GLib.Error):
                log("starting Windows ahead of time:", reply.message)
                return
            try:
                result = json.loads(reply or "{}")
            except ValueError:
                return
            if result.get("ok"):
                if self.preconnect_wanted():
                    self.preconnect()
                else:
                    self.prepare_session()
        self.call("Prestart", done=done, timeout=600)

    def preconnect_wanted(self):
        return self.options.get("preconnect", True) is not False

    def preconnect_soon(self, last):
        """Windows has just been woken (the service's last action is a new
        wake, so Remote Desktop answers and your own Windows' console is
        signed out) and nothing is connected: the connection opens in the
        background, signed in with no app, so the first app opens through
        it in about a second instead of paying for a new connection (1.5 to
        5 s measured). It then stays like any connection after its last app
        closes, kept by wild-guest's keeper, through pauses. Costs one idle
        wildos-rdp: about 30 MB of its own, plus a picture of the whole
        desktop at 4 bytes a pixel (16 MB at 3840 x 1080). Never on a
        Windows that is only "running" because it is still booting."""
        if not isinstance(last, dict) or last.get("action") != "wake":
            return
        at, first = last.get("at"), self.last_wake_seen is None
        if at == self.last_wake_seen:
            return
        self.last_wake_seen = at
        # Just started: that wake was before this agent.
        if first:
            return
        if self.host.get("vm") != "running" or self.preconnect_for or not self.preconnect_wanted():
            return

        def go():
            self.preconnect_for = None
            self.preconnect()
            return False
        self.preconnect_for = GLib.timeout_add_seconds(PRECONNECT_DELAY_S, go)

    def preconnect(self):
        busy = (self.conn.running or self.waking or self.queue or self.removing or self.activation or self.desktop.running
                or self.activation_desktop.running or any(not launch["result"] for launch in self.pending.values())
                or (self.host.get("setup") or {}).get("running") or self.host.get("action")
                or self.host.get("vm") != "running" or not self.host.get("guest_address"))
        if busy:
            return
        self.end_preparing()

        def go(creds):
            # Asked again: a launch may have started meanwhile.
            if not signs_in(creds) or self.conn.running or self.waking or self.queue or self.desktop.running:
                return
            args = rdp.resume_arguments(self.host.get("guest_address"), self.host.get("rdp_port", 3389), creds["account"],
                                        creds.get("domain", ""), drive=self.drive_folder())
            try:
                self.conn.start(args, creds["password"])
            except OSError as e:
                log("couldn't connect ahead of the first app:", e)
                return
            self.preconnected = True
            log("connected to Windows ahead of the first app")
        self.credentials(go)

    def prepare_session(self):
        """Windows was started ahead of time: it is signed in to as well, and
        the session left disconnected, so the first app takes it over in a
        couple of seconds instead of waiting for Windows to sign in and start
        its shell (about three seconds more, measured). Only while no
        connection is open or opening."""
        if self.conn.running or self.preparing is not None or self.activation:
            return

        def go(creds):
            if not signs_in(creds) or self.conn.running:
                return
            args = rdp.prepare_arguments(self.host.get("guest_address"), self.host.get("rdp_port", 3389), creds["account"],
                                         creds.get("domain", ""), drive=self.drive_folder())

            def ended(ok):
                self.preparing = None
                log("session prepared" if ok else "preparing the session didn't finish")
            try:
                self.preparing = rdp.prepare_session(args, creds["password"], os.path.join(config.user_data_dir(), "prepare.log"),
                                                     ended, native=self.conn.native_client)
            except OSError as e:
                log("couldn't prepare the session:", e)
        if self.host.get("guest_address"):
            self.credentials(go)
        else:
            self.refresh_host(lambda: self.credentials(go) if self.host.get("guest_address") else None)

    def end_preparing(self):
        """A launch needs the session now: the sign-in-only connection ends
        (the session stays, disconnected) so it cannot hold it."""
        if self.preparing is not None and self.preparing.poll() is None:
            try:
                os.killpg(self.preparing.pid, signal.SIGTERM)
            except OSError:
                pass

    # The system service.
    def call(self, method, args=None, signature=None, done=None, timeout=600):
        params = GLib.Variant(signature, args) if signature else None

        def finished(conn, res):
            try:
                value = conn.call_finish(res).unpack()
                value = value[0] if value else None
            except GLib.Error as e:
                value = GLib.Error(e.message)
            if done:
                done(value)

        self.system_bus.call(config.BUS_NAME, config.OBJECT_PATH, config.HOST_INTERFACE, method, params, None,
                             Gio.DBusCallFlags.NONE, timeout * 1000, None, finished)

    def call_json(self, method, args=None, signature=None, done=None, timeout=600):
        def parsed(value):
            if isinstance(value, GLib.Error):
                # The service didn't answer at all (not there, crashed or
                # too slow), as against answering with an error.
                done({"ok": False, "error": value.message, "unanswered": True})
                return
            try:
                done(json.loads(value) if isinstance(value, str) else {})
            except ValueError:
                done({"ok": False, "error": "unreadable answer"})
        self.call(method, args, signature, parsed if done else None, timeout)

    def host_signal(self, conn, sender, path, iface, signal, params):
        if signal == "WakeStage":
            self.wake_stage(params.unpack()[0])
            return
        if signal == "WindowsChanged":
            try:
                self.set_windows(json.loads(params.unpack()[0]))
            except ValueError:
                pass
        self.refresh_host()

    def refresh_host_now(self):
        try:
            value = self.system_bus.call_sync(config.BUS_NAME, config.OBJECT_PATH, config.HOST_INTERFACE, "Status", None,
                                              GLib.VariantType("(s)"), Gio.DBusCallFlags.NONE, 10000, None).unpack()[0]
            st = json.loads(value)
        except (GLib.Error, ValueError) as e:
            log("Windows mode's service didn't answer:", e)
            self.refresh_host()
            return
        if isinstance(st, dict) and "state" in st:
            self.host = st
            if isinstance(st.get("windows"), list):
                self.windows = st["windows"]

    def refresh_host(self, then=None):
        def got(st):
            if isinstance(st, dict) and "state" in st:
                was = (self.host.get("setup") or {}).get("running")
                rdp.AVC444 = bool((st.get("gpu") or {}).get("devices"))
                if self.host.get("office_installing") and not st.get("office_installing"):
                    GLib.timeout_add_seconds(5, lambda: (self.m_refresh(None), False)[1])
                self.host = st
                if was and not (st.get("setup") or {}).get("running") and st.get("state") != "NotInstalled":
                    self.setup_finished()
                if isinstance(st.get("windows"), list):
                    self.set_windows(st["windows"])
                self.offer_desktop(st)
                self.end_connection_if_gone(st)
                self.send_windows_state()
                self.follow_internet()
                self.preconnect_soon(st.get("last"))
                if st.get("activation") and not self.activation and not self.activation_tidied:
                    self.activation_tidied = True
                    # Started before this agent did (it restarted part way):
                    # nothing here can finish it, so it is tidied up.
                    log("an activation from before this agent started is being ended")
                    self.finish_activation("restarted")
            self.changed()
            if then:
                then()
        self.call_json("Status", done=got, timeout=10)

    def offer_desktop(self, st):
        """"Open the Windows desktop" on Windows mode's Start entry, while
        there is a Windows to open."""
        setup = st.get("setup") or {}
        ready = (bool(st.get("vm")) and st.get("state") not in ("NotInstalled", "SettingUp") and not self.removing
                 and not setup.get("running") and setup.get("stage", "done") == "done")
        # A Windows that is there but can't be read just now keeps it.
        gone = st.get("state") == "NotInstalled" or self.removing or bool(setup.get("running"))
        if ready == gone or self.desktop_offered == ready:
            return
        try:
            launchers.offer_desktop(ready)
            self.desktop_offered = ready
        except OSError as e:
            log("the Windows desktop's Start action:", e)

    def wake_stage(self, text):
        """The system service reached a stage of waking Windows: every launch
        waiting for that wake is at it now."""
        try:
            info = json.loads(text)
        except ValueError:
            return
        if not isinstance(info, dict) or not self.waking:
            return
        now = time.monotonic()
        for item in self.queue:
            launch = self.pending.get(item[6])
            if not launch:
                continue
            if info.get("from") in ("running", "paused", "saved", "stopped"):
                launch["from"] = info["from"]
            self.set_stage(launch, info.get("stage"), now)

    def windows_state(self):
        """running, paused or stopping, for wildos-rdp, which only takes a
        silent connection for a frozen one while Windows runs."""
        if self.host.get("action") in ("save", "keep", "shutdown", "restart"):
            return "stopping"
        return "running" if self.host.get("vm") == "running" else "paused"

    def send_windows_state(self):
        state = self.windows_state()
        if self.conn.running and state != self.windows_state_sent:
            self.windows_state_sent = state
            self.remote.set_windows_state(state)

    def end_connection_if_gone(self, st):
        """A connection to a Windows that is being saved to disk, or is off,
        ends here. Left to itself it reconnects once Windows is back, and
        Remote Desktop then starts the connection's first app again: a
        second copy of whatever was opened first. Windows' own windows come
        back through a new connection (reopen_windows)."""
        if st.get("action") in ("save", "keep", "shutdown", "restart") or st.get("vm") == "saved":
            if self.conn.open and not self.waking:
                log("Windows is going to disk or off: ending the connection")
                self.conn.close()

    def changed(self):
        self.export.emit("Changed")

    # Windows and the connection.
    def set_windows(self, ws):
        self.windows = ws
        if self.tagger:
            self.tagger.scan()
        now = time.monotonic()
        # Any new window but the RemoteApp shell's own means Windows is up and
        # the app (or the installer, which has no app of its own) is showing.
        if self.starting is not None and any(w.get("hwnd") not in self.starting and self.app_for(w) != "" for w in ws):
            self.hide_starting()
        stems = {launchers.exe_stem(w.get("image")) for w in ws}
        for stem, seen in list(self.installers.items()):
            if stem in stems:
                self.installers[stem] = True
            elif seen:
                del self.installers[stem]
                GLib.timeout_add_seconds(5, lambda: (self.m_refresh(None), False)[1])
        if self.installed_since_refresh and not any(self.app_for(w) != "" for w in ws):
            self.installed_since_refresh = False
            GLib.timeout_add_seconds(5, lambda: (self.m_refresh(None), False)[1])
        # The guest lists windows once a second, so a window it lists may
        # well be on screen already: the screen's own time is used when the
        # window has been seen there.
        for w in ws:
            seen = self.tagger.seen_at_handle(w.get("hwnd")) if self.tagger else None
            self.window_appeared(self.app_for(w), w.get("hwnd"), seen or now, "window on screen" if seen else "window listed")
        self.reopen_if_needed()

    # Launches (brief 5.5a, reworked 16 Dec 2026). Each has an id that both
    # sides write in their logs; its stages go to its loading window as they
    # happen; and its result is recorded in launches.jsonl only from
    # wildos-rdp's LaunchResult: the app's window on screen, drawn and
    # taking input, or why not. A window that only appeared in Windows' own
    # list, or was taken over and then hidden, is not an opened app.
    # Each record has, in seconds from the click: the stages' starts,
    # connection_started, process_started (wild-guest started the app),
    # window_listed and window_taken when known, and first_window (visible)
    # or ended (failed). "wildos-winmode timeline" prints one.
    def new_launch(self, path, args, name, app_id, started):
        lid = os.urandom(4).hex()
        came_from = {"Running": "running", "Paused": "paused", "Saved": "saved"}.get(self.host.get("state"), "stopped")
        launch = {"id": lid, "path": path, "args": list(args), "name": name, "app_id": app_id, "t0": started,
                  "since_ms": int((time.time() - (time.monotonic() - started)) * 1000),
                  "from": came_from, "via": "session" if self.conn.open else "new connection", "stage": None,
                  "stage_at": started, "stages": {}, "info": {}, "window": None, "result": None, "done_at": None,
                  "known": {w.get("hwnd") for w in self.windows if self.app_for(w) == app_id}}
        self.pending[lid] = launch
        self.hold_for_launches()
        return launch

    def hold_for_launches(self):
        """Keeps Windows running while any launch is still waiting for its
        app's window; the service's own launch hold ends 20 s after the
        wake, long before a slow first start is over."""
        if getattr(self, "launch_keep", None):
            return

        def renew():
            now = time.monotonic()
            if not any(not launch["result"] and now - launch["t0"] < LAUNCH_KEEP_MAX_S for launch in self.pending.values()):
                self.launch_keep = None
                return False
            self.call("KeepRunning", (INSTALLER_KEEP_S,), "(u)")
            return True
        self.launch_keep = GLib.timeout_add_seconds(LAUNCH_KEEP_S, renew)

    def launch_log(self, launch, *parts):
        log(f"launch={launch['id']}", f"+{time.monotonic() - launch['t0']:.3f}s", *parts)

    def mark(self, launch, name, value=None, now=None):
        if launch and name not in launch["info"]:
            launch["info"][name] = value if value is not None else round((now or time.monotonic()) - launch["t0"], 3)
            if value is None:
                self.launch_log(launch, name)

    def first_stage(self, launch):
        if launch["from"] != "running":
            return "starting"
        return "opening" if launch["via"] == "session" else "signing_in"

    def set_stage(self, launch, stage, now=None):
        """A launch moved on: recorded, and its loading window told. Stages
        never go back."""
        if not launch or launch["result"] or stage not in launchlog.STAGES:
            return
        current = launch["stage"]
        if current and launchlog.STAGES.index(stage) <= launchlog.STAGES.index(current):
            return
        now = now or time.monotonic()
        launch["stage"], launch["stage_at"] = stage, now
        launch["stages"][stage] = round(now - launch["t0"], 3)
        self.launch_log(launch, "stage", stage)
        self.send_stage(launch)

    def send_stage(self, launch):
        if not launch["stage"] or launch["result"]:
            return
        now = time.monotonic()
        k = launchlog.key(launch["from"], launch["via"])
        left = launchlog.remaining(self.learned, k, launch["stage"], now - launch["stage_at"])
        self.remote.launch_stage(launch["id"], launch["stage"], now - launch["t0"], left, launchlog.expected(self.learned, k))
        self.resend_stages()

    def resend_stages(self):
        """Every 5 s while a launch waits, its stage again: the first ones go
        to a wildos-rdp that may not be on the bus yet, and the time left is
        counted afresh."""
        if self.stage_timer:
            return

        def tick():
            now = time.monotonic()
            waiting = [launch for launch in self.pending.values() if not launch["result"] and launch["stage"]]
            for launch in waiting:
                if now - launch["t0"] > LAUNCH_FORGET_S:
                    # Recorded, so a launch that never came to anything
                    # still shows in Settings' recent problems (#237).
                    self.launch_log(launch, "no result from wildos-rdp; forgotten")
                    self.finish_launch(launch, "failed", "no_result",
                                       error=f"no result from wildos-rdp after {LAUNCH_FORGET_S // 60} min")
                    self.pending.pop(launch["id"], None)
                else:
                    self.send_stage(launch)
            if not any(not launch["result"] for launch in self.pending.values()):
                self.stage_timer = None
                return False
            return True
        self.stage_timer = GLib.timeout_add(STAGE_RESEND_MS, tick)

    def remote_appeared(self):
        """A wildos-rdp took the bus name: whatever it was sent before then
        is sent again."""
        self.windows_state_sent = None
        self.send_windows_state()
        for launch in list(self.pending.values()):
            self.send_stage(launch)

    def remote_wake(self):
        """A Windows app's tray icon was clicked while Windows is paused.
        wildos-rdp passes the click on once it hears Windows runs."""
        if self.removing or self.activation:
            return
        self.call_json("Wake", done=lambda reply: self.refresh_host())

    def launch_for_app(self, app_id):
        """The oldest launch of an app still waiting for its result."""
        waiting = [launch for launch in self.pending.values() if launch["app_id"] == app_id and not launch["result"]]
        return min(waiting, key=lambda launch: launch["t0"]) if waiting else None

    def window_appeared(self, app_id, handle, now, how):
        """A new window of a launched app, in Windows' list or taken by
        wildos-rdp: for the timeline, and a listed one is watched for
        coming through (#253)."""
        launch = self.launch_for_app(app_id)
        if launch and handle not in launch["known"]:
            self.mark(launch, "window_taken" if how == "window on screen" else "window_listed", now=now)
            if how == "window listed":
                self.watch_listed(launch, handle)
        elif how == "window listed" and handle:
            # Listed after its launch was reported late: the client still
            # watches for it, and so does this.
            late = self.failed_launch_for_app(app_id, handle)
            if late and late.get("reason") in ("no_window", "hidden"):
                self.watch_listed(late, handle)
        if how == "window on screen":
            failed = self.failed_launch_for_app(app_id, handle)
            if failed:
                # Shown through another connection than its loading
                # window's (one made after the launch's ended), so
                # wildos-rdp never tied it to the launch (#237).
                self.finish_launch(failed, "visible", window_id=handle)

    def shown_here(self):
        """Handles of the windows wildos-rdp has put on screen."""
        return self.__dict__.setdefault("shown_handles", set())

    def watch_listed(self, launch, handle):
        listed = launch.setdefault("listed", [])
        if handle in listed or len(listed) >= LISTED_MAX or handle in self.shown_here():
            return
        listed.append(handle)
        launch.setdefault("listed_at", {})[handle] = time.monotonic()
        if not launch.get("listed_timer"):
            launch["listed_timer"] = GLib.timeout_add(LISTED_GRACE_MS, lambda: self.check_listed(launch))

    def check_listed(self, launch):
        """A window of the launch's app that Windows lists as on screen and
        that still isn't here: wildos-rdp says what it knows of it (never
        sent by Windows, or held back here and by which rule) and shows it,
        then wild-guest makes sure it is shown, restored, on a monitor and
        in front in Windows, which makes Windows send it again. Both go in
        the launch's record and log."""
        launch["listed_timer"] = None
        shown = self.shown_here()
        # Only while nothing of the app is on screen here: a window that is
        # (its main one, say) has the app's menus and shadows listed too.
        if launch.get("result") == "visible" or launch.get("retried") or launch.get("listed_tries", 0) >= LISTED_TRIES \
                or any(h in shown for h in launch.get("listed", [])):
            return False
        now = {w.get("hwnd"): w for w in self.windows}
        # Still on screen in Windows, and for a while: wildos-rdp shows a
        # window within a second or so when nothing holds it back.
        since = launch.get("listed_at", {})
        due = time.monotonic() - LISTED_GRACE_MS / 1000 + 0.05
        listed = [h for h in launch.get("listed", []) if h in now and h not in shown and app_window(now[h])]
        waiting = [now[h] for h in listed if since.get(h, 0) <= due]
        if len(waiting) < len(listed):
            launch["listed_timer"] = GLib.timeout_add(LISTED_GRACE_MS, lambda: self.check_listed(launch))
        if not waiting:
            return False
        # The main window rather than a dialog: one with no owner, then the
        # biggest.
        w = max(waiting, key=lambda w: (not w.get("owner"), int(w.get("width") or 0) * int(w.get("height") or 0)))
        handle = int(w["hwnd"])
        launch["listed_tries"] = launch.get("listed_tries", 0) + 1
        seconds = round(time.monotonic() - launch["t0"], 3)
        self.mark(launch, "listed_not_shown")
        entry = {"at": seconds, "window": handle, "windows": {k: w.get(k) for k in (
            "app", "class", "title", "style", "exstyle", "owner", "tool", "width", "height", "x", "y", "cloaked", "minimized", "onscreen")
            if k in w}}
        if entry["windows"].get("title"):
            # A document's name stays out of the record.
            entry["windows"]["title"] = "(set)"
        launch["info"].setdefault("listed_windows", []).append(entry)
        self.launch_log(launch, f"window {handle:08x} is on screen in Windows ({describe_listed(w)}) but not here; "
                                "asking wildos-rdp why, and Windows to bring it out")

        def asked_windows(reply):
            reply = reply if isinstance(reply, dict) else {}
            entry["guest"] = {k: reply[k] for k in ("shown", "why", "done", "error") if k in reply}
            for k in ("before", "after"):
                # How Windows had it then, without its title.
                if isinstance(reply.get(k), dict):
                    entry["guest"][k] = {f: v for f, v in reply[k].items() if f not in ("title", "image")}
            if reply.get("why") == "visible" and "done" not in reply:
                said = "this Windows has an older wild-guest that only shows hidden windows"
            elif reply.get("done"):
                said = ", ".join(str(d) for d in reply["done"])
            else:
                said = reply.get("why") or reply.get("error") or "no answer"
            self.launch_log(launch, f"Windows, for window {handle:08x}: {said}")

        def answered(view):
            view = view if isinstance(view, dict) else {"here": "unknown", "error": "no answer from wildos-rdp"}
            entry["rdp"] = view
            self.launch_log(launch, f"wildos-rdp, for window {handle:08x}: here {view.get('here')}"
                                    + (f" ({view['why']})" if view.get("why") else "")
                                    + (f"; did: {view['did']}" if view.get("did") else "")
                                    + (f"; {view['error']}" if view.get("error") else ""))
            self.call_json("GuestRequest", (json.dumps({"type": "show", "surface": True, "hwnd": handle, "program": launch["path"]}),),
                           "(s)", asked_windows, timeout=10)
            if launch.get("listed_tries", 0) < LISTED_TRIES and not launch.get("listed_timer"):
                launch["listed_timer"] = GLib.timeout_add(LISTED_AGAIN_MS, lambda: self.check_listed(launch))

        self.remote.show_listed(launch["id"], handle, json.dumps(w), answered)
        return False

    # A copy of the app already running in Windows with no window (#253).
    def watch_stuck(self, launch):
        """Looks at the copies of the launch's program in Windows: now,
        while the click is fresh (what ran before it, and how much processor
        time it had used), then every few seconds while the launch waits."""
        launch["stuck_probe"] = {"last": None, "seen": []}
        if self.conn.open and self.host.get("state") == "Running":
            self.probe_copies(launch)

        def tick():
            if self.stuck_over(launch):
                return False
            if time.monotonic() - launch["t0"] >= STUCK_FIRST_MS / 1000 - 0.05:
                self.probe_copies(launch)
            return True
        GLib.timeout_add(STUCK_PROBE_MS, tick)

    def stuck_over(self, launch):
        probe = launch.get("stuck_probe") or {}
        return bool(launch["result"] or launch.get("retried") or "stuck" in launch["info"] or probe.get("off")
                    or time.monotonic() - launch["t0"] > STUCK_WATCH_S)

    def probe_copies(self, launch, then=None):
        """Asks wild-guest about the program's copies; `then` runs once it
        has answered, whatever it said."""
        probe = launch["stuck_probe"]
        if then:
            probe.setdefault("then", []).append(then)
        if probe.get("asking"):
            return

        def answered(reply):
            probe["asking"] = False
            try:
                heard(reply)
            finally:
                for fn in probe.pop("then", []):
                    fn()

        def heard(reply):
            if self.stuck_over(launch):
                return
            if not isinstance(reply, dict) or reply.get("type") != "copies":
                error = str((reply or {}).get("error") if isinstance(reply, dict) else "")
                if "unknown type" in error:
                    probe["off"] = True
                    self.launch_log(launch, "this Windows has an older wild-guest that can't list a program's copies")
                # Otherwise (no session yet, say) the next look asks again.
                return
            self.copies_seen(launch, reply, time.monotonic())

        probe["asking"] = True
        self.call_json("GuestRequest", (json.dumps({"type": "copies", "path": launch["path"], "since": launch["since_ms"]}),),
                       "(s)", answered, timeout=10)

    def copies_seen(self, launch, reply, now):
        """What wild-guest said of the program's copies: kept for the
        record, and once the launch has waited long enough with a copy from
        before the click, no window of the program at all and nothing
        running, the person is asked."""
        probe = launch["stuck_probe"]
        copies = [c for c in reply.get("copies") or [] if isinstance(c, dict)]
        before = [c for c in copies if c.get("before")]
        windows = sum(len(c.get("windows") or []) for c in copies)
        cpu = {(c.get("pid"), c.get("started_ms")): int(c.get("cpu_ms") or 0) for c in copies}
        last, probe["last"] = probe.get("last"), {"at": now, "cpu": cpu, "copies": copies}
        pct, span = None, None
        if last and now - last["at"] >= STUCK_SPAN_S and set(last["cpu"]) >= {(c.get("pid"), c.get("started_ms")) for c in before}:
            span = now - last["at"]
            pct = sum(max(0, ms - last["cpu"].get(k, ms)) for k, ms in cpu.items()) / (span * 1000) * 100
        seconds = round(now - launch["t0"], 3)
        seen = {"at": seconds, "before": len(before), "after": len(copies) - len(before), "windows": windows}
        if pct is not None:
            seen["cpu_pct"] = round(pct, 1)
        if reply.get("why"):
            seen["why"] = reply["why"]
        if len(probe["seen"]) < STUCK_PROBES_KEPT and (not probe["seen"] or {**probe["seen"][-1], "at": 0} != {**seen, "at": 0}):
            probe["seen"].append(seen)
            launch["info"]["copies_seen"] = probe["seen"]
        if not before or seconds < STUCK_AFTER_S or pct is None:
            return
        if windows:
            why = f"{windows} window(s)"
        elif pct > STUCK_IDLE_PCT:
            why = f"busy, {pct:.1f}% of a processor"
        else:
            self.ask_stuck(launch, copies, pct, span)
            return
        if not probe.get("not_asked"):
            probe["not_asked"] = True
            self.launch_log(launch, f"{len(before)} copy(ies) of {launch['name']} running in Windows since before the click; "
                                    f"not asking about ending them: {why}")

    def ask_stuck(self, launch, copies, pct, span):
        seconds = round(time.monotonic() - launch["t0"], 3)
        launch["stuck_copies"] = [{"pid": c.get("pid"), "started_ms": c.get("started_ms")} for c in copies]
        launch["info"]["stuck"] = {
            "at": seconds, "cpu_pct": round(pct, 2), "over_s": round(span, 1),
            "copies": [{k: c.get(k) for k in ("image", "before", "age_s", "processes", "memory_mb", "helper_windows")} for c in copies]}
        self.mark(launch, "stuck_asked")
        olds = [c for c in copies if c.get("before")]
        self.launch_log(launch, f"{len(olds)} copy(ies) of {launch['name']} running in Windows since before the click "
                                f"({', '.join(str(c.get('age_s')) + ' s' for c in olds)} old, "
                                f"{sum(int(c.get('memory_mb') or 0) for c in copies)} MB) with no window and "
                                f"{pct:.1f}% of a processor over {span:.1f} s; asking whether to end and open again")

        def told(ok):
            if not ok:
                launch["info"]["stuck"]["asked"] = False
                self.launch_log(launch, "wildos-rdp couldn't ask (an older one, or the loading window has gone)")
        self.remote.launch_stuck(launch["id"], "asking", told)

    def stuck_answered(self, launch, action):
        stuck = launch["info"].get("stuck")
        if not stuck or stuck.get("choice") or launch["result"]:
            return
        stuck["choice"] = "end" if action == "end_and_reopen" else "wait"
        stuck["choice_at"] = round(time.monotonic() - launch["t0"], 3)
        if action != "end_and_reopen":
            self.launch_log(launch, "keep waiting, the person said")
            return
        self.launch_log(launch, "end it and open again, the person said; asking Windows to end it")

        def ended(reply):
            reply = reply if isinstance(reply, dict) else {}
            stuck["end"] = {k: reply[k] for k in ("gone", "ended", "failed", "left", "why", "error") if k in reply}
            if launch["result"]:
                return
            if reply.get("gone"):
                self.mark(launch, "stuck_ended")
                self.launch_log(launch, f"Windows ended {reply.get('ended', 0)} process(es); opening {launch['name']} again")
                self.reopen_after_end(launch)
            elif reply.get("why") == "window":
                self.launch_log(launch, f"{launch['name']} has a window now; nothing was ended, still waiting")
                self.remote.launch_stuck(launch["id"], "waiting")
            else:
                said = reply.get("error") or reply.get("why") or (f"{reply.get('failed', 0)} refused, {reply.get('left', 0)} still running"
                                                                  if reply else "no answer")
                self.launch_log(launch, f"Windows couldn't end it: {said}")
                self.remote.launch_stuck(launch["id"], "not_ended")
                self.finish_launch(launch, "failed", "no_window",
                                   error=f"already running in Windows with no window, and couldn't be ended: {said}")
        self.call_json("GuestRequest", (json.dumps({"type": "end", "path": launch["path"], "copies": launch.get("stuck_copies") or []}),),
                       "(s)", ended, timeout=30)

    def reopen_after_end(self, launch):
        """The app again, in the same loading window and launch."""
        self.mark(launch, "reopened")
        self.remote.launch_stuck(launch["id"], "reopening")
        path, args, name, app_id = launch["path"], launch["args"], launch["name"], launch["app_id"]

        def done(message):
            if message:
                self.close_app_window(launch["window"])
                failure = launch.get("failure") or {}
                self.finish_launch(launch, "failed", failure.get("kind") or "not_started", message=message,
                                   error=failure.get("error", ""), stage=failure.get("stage", ""))
                self.tell_failure(message)
        if launch["window"]:
            self.watched = [w for w in self.watched if w.get("launch") != launch["id"]]
            self.watch_launch(launch["window"], path, args, name, app_id, launch)
        self.launch_in_session(path, args, name, app_id, launch["t0"], done, wake={}, lid=launch["id"])

    def handed_to_stuck(self, launch):
        """Whether the copies last seen include one from before the click,
        and none of them has a window."""
        last = (launch.get("stuck_probe") or {}).get("last")
        copies = last["copies"] if last else []
        return any(c.get("before") for c in copies) and not any(c.get("windows") for c in copies)

    def handed_to_resident(self, launch):
        """Whether the copies last seen include one from before the click
        that has a window of its own, shown or kept hidden: an app at work
        in the background that took the start over."""
        last = (launch.get("stuck_probe") or {}).get("last")
        copies = last["copies"] if last else []
        return any(c.get("before") and c.get("windows") for c in copies)

    def failed_launch_for_app(self, app_id, handle):
        """The launch of an app that was recorded as failed in the last few
        minutes and whose window is only now on screen: the newest launch
        of that app, not retried or cancelled, with the window new since it
        began."""
        if not app_id:
            return None
        ours = [launch for launch in self.pending.values() if launch["app_id"] == app_id]
        if not ours:
            return None
        newest = max(ours, key=lambda launch: launch["t0"])
        if (newest["result"] != "failed" or newest.get("reason") == "cancelled" or newest.get("retried")
                or handle in newest["known"] or not newest["done_at"] or time.monotonic() - newest["done_at"] > RESULT_KEEP_S):
            return None
        return newest

    def remote_result(self, lid, result, reason, window_id, seconds):
        launch = self.pending.get(lid)
        if not launch:
            log(f"launch={lid} {result} {reason} from wildos-rdp, for a launch this agent doesn't know")
            return
        if result == "failed" and reason == "connection_lost" and not launch["result"]:
            if launch.get("handover") == "connecting" and time.monotonic() - launch.get("handover_at", 0) < 3:
                # The connection that ended saying so, after its end was
                # already seen.
                return
            if self.may_hand_over(launch):
                launch["handover"] = "waiting"
                self.launch_log(launch, "wildos-rdp lost the connection while it was opening; connecting again once it has ended")
                if self.conn.running:
                    self.lost_awhile(launch)
                else:
                    self.hand_over(launch)
                return
        stuck = launch["info"].get("stuck")
        if stuck and not stuck.get("choice") and result == "failed" and reason == "cancelled":
            stuck["choice"] = "closed"
            stuck["choice_at"] = round(time.monotonic() - launch["t0"], 3)
            self.launch_log(launch, "the question about the copy with no window was closed")
        had = launch["result"]
        self.finish_launch(launch, result, reason, window_id, seconds)
        if result == "handed" and not had and launch["result"] == "handed":
            # Its copy running in the background took the start and showed
            # nothing: on Windows its icon in the notification area would
            # be the sign it is there.
            self.notify(problems.sentence("already_running", launch["name"]))
        if result == "failed" and reason == "hidden" and window_id:
            self.show_hidden(launch, window_id)
        if result == "failed" and reason == "cancelled":
            self.drop_cancelled(launch)

    def show_hidden(self, launch, window_id):
        """The app's main window exists in Windows but Windows keeps it
        hidden (Firefox, 16 Dec): wild-guest shows it, if it is that app's
        own window. wildos-rdp then takes it and says visible."""
        def answered(reply):
            self.launch_log(launch, f"asked Windows to show hidden window {int(window_id):08x}:", json.dumps(reply))
        self.call_json("GuestRequest", (json.dumps({"type": "show", "hwnd": int(window_id), "program": launch["path"]}),),
                       "(s)", answered, timeout=10)

    def drop_cancelled(self, launch):
        """Cancelled while still waiting for Windows to wake: it never starts
        (a client spawned later would not know it was cancelled)."""
        for item in list(self.queue):
            if item[6] == launch["id"]:
                self.queue.remove(item)
                self.launch_log(launch, "cancelled before Windows was awake; not started")
                item[5]("")

    def fail(self, launch, kind, error="", stage=""):
        """Why a launch is about to fail, for its record: set before its
        done(message) runs (#237)."""
        if launch:
            launch["failure"] = {"kind": kind, "error": problems.short(error), "stage": stage}

    def connection_tail(self):
        path = getattr(self.conn, "log_path", "")
        try:
            with open(path, "rb") as f:
                f.seek(max(0, os.path.getsize(path) - 16384))
                return f.read().decode("utf-8", "replace")
        except (OSError, TypeError):
            return ""

    def connection_problem(self):
        """(kind, line) from the end of the connection's log, when FreeRDP
        said why it gave up."""
        return problems.connection_error(self.connection_tail())

    # A launch's connection ending is not the launch failing (#237). The
    # app was already started in Windows, which carries on without the
    # connection, so a new one is made and the launch keeps waiting for
    # the app's window, its loading window saying Windows is being
    # reconnected to. Only a connection ended here on purpose (Windows going
    # to disk, the whole desktop taking the session, Windows mode being
    # removed), a refused sign-in, or one tried too often or for too long
    # still fails. A launch whose own connection ended while it was still
    # signing in (#253: the first connection after Windows came back from
    # disk, 34 s into signing in) connects again asking for the same app.
    def may_hand_over(self, launch):
        if not launch or launch["result"] or launch.get("retried"):
            return False
        # Once wild-guest has said it started the app, or when the launch
        # made the connection that asks Windows for it: wild-guest starts
        # that request's app once only, however often it is connected with.
        started = "process_started" in launch["info"] or launch.get("connect_args")
        if not started or launch.get("handovers", 0) >= HANDOVER_TRIES:
            return False
        if time.monotonic() - launch["t0"] > HANDOVER_WITHIN_S:
            return False
        if getattr(self.conn, "ended_here", False) or self.removing or self.activation:
            return False
        desktop = getattr(self, "desktop", None)
        if desktop is not None and desktop.running:
            return False
        return self.connection_problem()[0] != "auth_failed"

    def hand_over(self, launch):
        """Connects to Windows again for a launch whose connection ended,
        with its loading window up at once."""
        launch["handovers"] = launch.get("handovers", 0) + 1
        launch["handover"], launch["handover_at"] = "connecting", time.monotonic()
        why = problems.connection_end(self.connection_tail())
        self.mark(launch, "connection_ended")
        if why and "connection_end" not in launch["info"]:
            launch["info"]["connection_end"] = why
        started = "process_started" in launch["info"]
        self.launch_log(launch, "the connection to Windows ended while it was opening" + (f" ({why})" if why else "") +
                        ("; its app was started, so Windows mode connects again and keeps waiting for its window" if started else
                         "; Windows mode connects again, asking for its app once more"))
        app_id, name = launch["app_id"], launch["name"]
        known = app_id in self.registry
        window = launch["window"] or {"app": app_id, "launch": launch["id"]}
        self.loading.pop(window.get("token"), None)
        window.update(token=0, spawned=False, closed=False)
        launch["window"] = window
        program = "" if app_id == "installer" else launch["path"]
        if self.conn.open:
            # Another launch has connected meanwhile: the window comes
            # through that connection.
            self.open_app_window(app_id, name, program, launch, window=window)
            launch["handover"] = None
            self.start_if_missing(launch)
            return
        if self.conn.running:
            # Another launch is connecting (one handed over with this, or a
            # new one): the window comes through its connection once open,
            # and if that ends first, this is handed over again.
            def later():
                if launch["result"] or launch.get("handover") != "connecting" or not self.conn.running:
                    return False
                if not self.conn.open:
                    return True
                self.open_app_window(app_id, name, program, launch, window=window)
                launch["handover"] = None
                self.start_if_missing(launch)
                return False
            GLib.timeout_add(500, later)
            return
        window["spawned"] = self.conn.spawn(launchers.PREFIX + app_id if known else "", name,
                                            launchers.PREFIX + app_id if known else "", "", program,
                                            launch_id=launch["id"], stage=launch["stage"] or "", reconnecting=True)
        self.end_preparing()
        tries = launch["handovers"]

        def woke(reply):
            if launch["result"] or launch["handovers"] != tries:
                return
            if not reply.get("ok"):
                kind = "service_not_answering" if reply.get("unanswered") else reply.get("kind") or problems.kind_of(reply.get("error"))
                self.launch_log(launch, f"reconnecting: wake failed: {kind}:", reply.get("error"))
                self.close_app_window(window)
                self.finish_launch(launch, "failed", kind, error=reply.get("error", ""), stage=reply.get("stage", ""))
                return
            self.credentials(lambda creds: self.reconnect(launch, creds) if launch["handovers"] == tries else None)
        self.call_json("WakeLaunch", (launch["id"],), "(s)", done=woke)

    def start_if_missing(self, launch):
        """A launch handed over before Windows said its app started, now
        going through another launch's connection, which never asked for
        it: wild-guest starts it in the session, unless a copy started
        since the click (Windows may have carried on signing in without
        the connection and started it)."""
        if "process_started" in launch["info"] or not launch.get("connect_args"):
            return

        def answered(reply):
            if launch["result"]:
                return
            if isinstance(reply, dict) and reply.get("type") == "running" and (reply.get("started") or reply.get("running")):
                self.launch_log(launch, "its app started in Windows after all; waiting for its window")
                return
            self.launch_log(launch, "starting its app through the connection that is open")
            self.launch_in_session(launch["path"], launch["args"], launch["name"], launch["app_id"], launch["t0"],
                                   lambda _message: None, None, launch["id"])
        self.call_json("GuestRequest", (json.dumps({"type": "running", "path": launch["path"], "since": launch["since_ms"]}),),
                       "(s)", answered, timeout=10)

    def reconnect(self, launch, creds):
        window = launch["window"]
        if launch["result"]:
            return
        if not signs_in(creds):
            why = creds.get("error") or creds.get("message") or "no password in the keyring or from the system service"
            self.close_app_window(window)
            self.finish_launch(launch, "failed", "no_password", error=why, stage="signing_in")
            return
        if self.conn.open:
            self.open_app_window(launch["app_id"], launch["name"], "" if launch["app_id"] == "installer" else launch["path"],
                                 launch, window=window)
            launch["handover"] = None
            self.start_if_missing(launch)
            return
        if "process_started" not in launch["info"] and launch.get("connect_args"):
            # The same request as the connection that ended, its app's start
            # included: wild-guest starts it only if that one didn't get to.
            args = launch["connect_args"]
        else:
            args = rdp.resume_arguments(self.host.get("guest_address"), self.host.get("rdp_port", 3389), creds["account"],
                                        creds.get("domain", ""), drive=self.drive_folder())
        try:
            self.conn.start(args, creds["password"])
        except OSError as e:
            self.close_app_window(window)
            self.finish_launch(launch, "failed", "client_failed", error=f"wildos-rdp: {e}", stage=launch["stage"] or "")
            return
        launch["handover"] = None
        self.mark(launch, "reconnected")
        self.send_windows_state()
        self.send_stage(launch)

    def lost_awhile(self, launch):
        """wildos-rdp said its connection was lost and should end in a
        moment; one that doesn't leaves the launch failed after all."""
        def check():
            if launch.get("handover") == "waiting" and not launch["result"]:
                launch["handover"] = None
                self.finish_launch(launch, "failed", "connection_lost")
            return False
        GLib.timeout_add_seconds(HANDOVER_EXIT_S, check)

    def finish_launch(self, launch, result, reason="", window_id=0, seconds=None, message="", error="", stage=""):
        """The launch's result, recorded. A later one (failed, then the app
        showed after all) is recorded again and counts instead. A failure
        is recorded with its kind (reason), the stage it was at, the error
        behind it when known, and the sentence the person was shown, and
        is said in the journal too (#237)."""
        now = time.monotonic()
        again = launch["result"] is not None
        # Only the app showing after all changes a result: a second failure
        # (the cancel that follows a failed start, say) says nothing new.
        if again and (launch["result"] == result or result != "visible"):
            return
        earlier = launch.get("record") or {}
        launch["result"], launch["done_at"], launch["reason"] = result, now, reason
        launch["handover"] = None
        # The app showed after its launch was recorded as failed: the record
        # says so (#237), keeping why it was thought to have failed.
        late = again and result == "visible"
        out = dict(launch["info"], launch=launch["id"], app=launch["app_id"], name=launch["name"], **{"from": launch["from"]},
                   via=launch["via"], result="visible_late" if late else result, stages=dict(launch["stages"]),
                   at=time.strftime("%Y-%m-%dT%H:%M:%S"))
        if result == "visible":
            out["first_window"] = round(now - launch["t0"], 3)
            out["seen_by"] = "visible"
            if window_id:
                out["window"] = int(window_id)
            if late:
                for k in ("reason", "failed_stage", "ended", "error"):
                    if k in earlier:
                        out[k] = earlier[k]
        else:
            if reason == "connection_lost" and not error:
                # FreeRDP's log says more than "it ended": a refused sign-in
                # or a connection that never got through.
                kind, line = self.connection_problem()
                if kind:
                    reason, error = kind, line
                # wildos-rdp's own log is only kept for a few connections,
                # so why it ended goes in the record (#253 came without it).
                why = problems.connection_end(self.connection_tail())
                if why and "connection_end" not in out:
                    out["connection_end"] = why
            if result == "handed":
                reason = "already_running"
            out["reason"] = reason or "unknown"
            out["ended"] = round(now - launch["t0"], 3)
            out["failed_stage"] = stage or launch["stage"] or ""
            out["message"] = message or problems.sentence(out["reason"], launch["name"])
            if error:
                out["error"] = problems.short(error)
        if isinstance(seconds, (int, float)) and seconds >= 0:
            out["rdp_seconds"] = round(seconds, 3)
        if again:
            out["supersedes"] = True
        out["state"] = launch_state(out)
        if result == "visible":
            self.launch_log(launch, "result", out["result"], f"window {int(window_id):08x}" if window_id else "",
                            *([f"(recorded as failed, {earlier.get('reason')}, at {earlier.get('ended')} s)"] if late else []))
        else:
            self.launch_log(launch, "result", result, out["reason"], "at", out["failed_stage"] or "-",
                            *([f"error: {out['error']}"] if out.get("error") else []), f"said: {out['message']}")
        launch["record"] = out
        self.last_launch = out
        self.hide_starting()
        self.watched = [w for w in self.watched if w.get("launch") != launch["id"]]
        path = os.path.join(config.user_data_dir(), "launches.jsonl")
        try:
            launchlog.append(path, out)
        except OSError as e:
            log("launches.jsonl:", e)
        if result == "visible" and not late:
            self.wake_times[wake_key(launch["from"], launch["via"])] = out["first_window"]
            try:
                config.write_json(os.path.join(config.user_data_dir(), "wake-times.json"), self.wake_times)
            except OSError:
                pass
            self.learned = launchlog.learn(launchlog.read(path))
        if result != "visible" or again:
            self.problems = problems.recent(launchlog.read(path))
        for lid, other in list(self.pending.items()):
            if other["done_at"] and now - other["done_at"] > RESULT_KEEP_S:
                del self.pending[lid]
        self.changed()

    def connection_exited(self):
        """wildos-rdp ended: any launch it was showing that has no result
        ended with it (wildos-rdp says so itself first when it can)."""
        for launch in list(self.pending.values()):
            window = launch["window"] or {}
            if launch["result"]:
                continue
            if not (window.get("spawned") or window.get("token") or launch["info"].get("connection_started") or launch.get("handover")):
                continue
            if self.may_hand_over(launch):
                self.hand_over(launch)
            else:
                launch["handover"] = None
                self.finish_launch(launch, "failed", "connection_lost")

    def count_launch(self, app_id):
        if app_id and app_id in self.registry:
            self.last_app = app_id
            self.history[app_id] = self.history.get(app_id, 0) + 1
            try:
                config.write_json(os.path.join(config.user_data_dir(), "history.json"), self.history)
            except OSError:
                pass
            self.push_warm()

    def push_warm(self):
        """The apps to keep warm: Office's first when installed, then the
        most launched, as many as Windows mode's memory allows (about one
        for each 2 GB, at most four)."""
        office = ["word", "excel", "powerpoint", "outlook"]
        ids = sorted(self.registry, key=lambda i: (i not in office, -self.history.get(i, 0), office.index(i) if i in office else 0))
        memory = self.host.get("memory_bytes") or 4 * 1024 ** 3
        limit = max(1, min(4, int(memory // (2 * 1024 ** 3))))
        apps = [{"id": i, "path": self.registry[i]["target"]} for i in ids[:limit]]
        self.call("SetWarm", (json.dumps({"apps": apps, "limit": limit}),), "(s)")
        return False

    def app_for(self, window):
        if not isinstance(window, dict):
            return None
        by_aumid = launchers.app_id_for_aumid(window.get("aumid"), self.registry)
        if by_aumid:
            return by_aumid
        image = window.get("image")
        if not image:
            return None
        return "" if launchers.is_shell(image) else launchers.app_id_for_image(image, self.registry)

    def lookup_window(self, handle, done):
        for w in self.windows:
            if w.get("hwnd") == handle:
                done(self.app_for(w))
                return

        def got(reply):
            done(self.app_for(reply.get("window") if isinstance(reply, dict) else None))

        self.call_json("Window", (handle,), "(t)", got, timeout=10)

    def rail_seen(self, seen_at):
        """The connection's first window on an X11 desktop: not a sign the
        session is ready for an app (it was taken as one, and so equalled
        first_window in every record)."""

    def window_tagged(self, xid, handle, app_id, seen_at):
        self.window_appeared(app_id, handle, seen_at or time.monotonic(), "window on screen")

    def desktop_changed(self, is_open):
        if is_open:
            self.hold_for_desktop()
            return
        self.call("DesktopOpen", (0,), "(u)")
        GLib.timeout_add_seconds(5, lambda: (self.m_refresh(None), False)[1])
        why = self.desktop.ended_badly()
        if why:
            log(f"the Windows desktop closed by itself ({why}); its log is desktop.log")
            report_crash("wildos-rdp", rdp.NATIVE_CLIENT, why)

    def hold_for_desktop(self):
        """Keeps Windows running while the whole desktop is open: its own
        taskbar and desktop aren't app windows, and Windows was paused under
        it a minute after it opened."""
        if not self.desktop.running:
            return False
        self.call("DesktopOpen", (2 * DESKTOP_RENEW_S,), "(u)")
        if not getattr(self, "desktop_renew", None):
            def renew():
                if self.hold_for_desktop() is False:
                    self.desktop_renew = None
                    return False
                return True
            self.desktop_renew = GLib.timeout_add_seconds(DESKTOP_RENEW_S, renew)
        return True

    def connection_changed(self, is_open):
        log("connection", "open" if is_open else "closed")
        if not is_open:
            self.preconnected = False
            self.windows_state_sent = None
        self.call("ConnectionChanged", (is_open,), "(b)")
        self.changed()

    def auth_failed(self):
        log("Windows refused the stored password; a new one is set next time")
        account = self.host.get("account", "wild")
        self.keyring.memory.pop(account, None)
        dbusutil.in_thread(self.keyring.forget, account)

    def devices(self):
        """Which of this PC's devices reach Windows apps through the
        connection, from Settings' camera and microphone choice and the
        printers switch."""
        camera_mic = self.options.get("devices") if self.options.get("devices") in CAMERA_MIC else "ask"
        on = camera_mic != "never"
        return {"printers": self.options.get("printers", True) is not False, "microphone": on, "camera": on}

    def shared_folders(self):
        """The person's own choice from Settings, else setup's defaults."""
        chosen = self.options.get("folders")
        if isinstance(chosen, list):
            named = [f for f in config.FOLDER_CHOICES if f in chosen]
            # Any other folder or every plugged-in drive, while it can still
            # be shared (a folder deleted since is left out).
            return named + [f for f in chosen if f not in named and isinstance(f, str) and shareable(f)]
        return self.host.get("folders") or config.load()["folders"]

    def guest_paths(self, files):
        mapping = paths.folder_map(self.shared_folders(), self.host.get("share_root", ""))
        drive = self.host.get("drive", "Z")
        return [paths.to_guest(f, mapping, drive) for f in files], mapping

    def launch(self, path, args, name, app_id, done):
        """Starts a Windows program. Windows is woken first (resumed,
        restored or started; immediate when it is running). With the
        connection open the program starts inside the session through
        wild-guest; otherwise the connection opens with it.

        With wildos-rdp the app's window is on screen at once, with the
        loading W, and becomes the app when Windows shows it (boards 9.11 to
        9.13); the "Starting Windows" card is then not needed."""
        if self.removing:
            done(REMOVING)
            return
        if self.activation:
            done(ACTIVATING)
            return
        started = time.monotonic()
        self.end_preparing()
        launch = self.new_launch(path, args, name, app_id, started)
        self.launch_log(launch, "open", repr(name), f"app {app_id or '-'}", f"from {launch['from']}", f"via {launch['via']}")
        first = self.first_stage(launch)
        # An installer's window often belongs to another program than the
        # one started (a first stage that relaunches itself from Temp as
        # administrator, msiexec's own), so its loading window takes the
        # first window that comes, not only one of that program's.
        window = self.open_app_window(app_id, name, "" if app_id == "installer" else path, launch, first)
        launch["window"] = window
        if not window:
            self.show_starting(name, app_id)
        self.set_stage(launch, first, started)
        finish = done

        def done(message):
            if message:
                self.hide_starting()
                self.close_app_window(window)
                failure = launch.get("failure") or {}
                self.finish_launch(launch, "failed", failure.get("kind") or "not_started", message=message,
                                   error=failure.get("error", ""), stage=failure.get("stage", ""))
            finish(message)

        self.queue.append((path, args, name, app_id, started, done, launch["id"]))
        self.wake_then_launch()
        self.watch_launch(window, path, args, name, app_id, launch)
        if app_id == "installer":
            self.watch_installer(path)
        else:
            self.watch_stuck(launch)

    def watch_installer(self, path):
        """Keeps Windows running while an installer it started is at work
        (wild-guest's running follows the programs an installer hands over
        to). Until the installer has been seen running, a no is the launch
        still on its way, which the launch's own hold covers."""
        w = {"since_ms": int(time.time() * 1000), "started": time.monotonic(), "seen": False, "noes": 0}

        def answered(reply):
            running = isinstance(reply, dict) and reply.get("type") == "running" and reply.get("running")
            if running:
                w["seen"], w["noes"] = True, 0
                self.call("KeepRunning", (INSTALLER_KEEP_S,), "(u)")
            elif w["seen"] or time.monotonic() - w["started"] > 3 * INSTALLER_POLL_S:
                w["noes"] += 1
            if w["noes"] >= 2 or time.monotonic() - w["started"] > INSTALLER_WATCH_S:
                return
            GLib.timeout_add_seconds(INSTALLER_POLL_S, poll)

        def poll():
            self.call_json("GuestRequest", (json.dumps({"type": "running", "path": path, "since": w["since_ms"]}),), "(s)",
                           answered, timeout=10)
            return False
        GLib.timeout_add_seconds(INSTALLER_POLL_S, poll)

    def watch_launch(self, window, path, args, name, app_id, launch=None):
        """A program that ends before it shows a window (it crashed, or gave
        up) would leave its loading window saying it is still opening. Once
        the program has been seen running in Windows (or wild-guest says it
        started it), its being gone for a few seconds while its launch has
        no result ends the wait: the loading window says it closed before it
        opened, and offers Try again. Only the launch's own result ends the
        watch (another program's window used to, and a launch whose first
        window was hidden again went unwatched)."""
        w = {"window": window, "path": path, "args": args, "name": name, "app_id": app_id,
             "launch": launch["id"] if launch else "", "since_ms": int(time.time() * 1000), "seen": False, "gone": 0,
             "polls": 0}
        self.watched.append(w)

        def poll():
            if w not in self.watched:
                return False
            w["polls"] += 1
            if window["closed"] or (launch and launch["result"]) or w["polls"] > LAUNCH_WATCH_POLLS:
                self.watched.remove(w)
                return False

            def answered(reply):
                if w not in self.watched or not isinstance(reply, dict) or reply.get("type") != "running":
                    return
                if reply.get("running"):
                    w["seen"], w["gone"] = True, 0
                    return
                # Started and already gone before it was ever seen running
                # (wild-guest notes every start).
                if reply.get("started"):
                    w["seen"] = True
                if w["seen"]:
                    w["gone"] += 1
                if w["gone"] >= LAUNCH_GONE_POLLS:
                    self.watched.remove(w)
                    if launch and not self.stuck_over(launch) and launch.get("stuck_probe") is not None \
                            and launch["stuck_probe"].get("last") is None:
                        # Nothing seen of its copies yet: looked at first.
                        self.probe_copies(launch, then=gone)
                    else:
                        gone()

            def gone():
                if launch and launch["result"]:
                    return
                if launch and self.handed_to_stuck(launch):
                    # It handed itself to a copy already running with no
                    # window (#253): that copy is what is awaited, and the
                    # person is asked about it if it stays so.
                    self.launch_log(launch, name, "ended in Windows, handing over to a copy that was already running "
                                                  "with no window; still waiting")
                    return
                if launch and self.handed_to_resident(launch):
                    # An app that runs one copy and lives in Windows'
                    # notification area (#320: OneDrive, also Teams, Discord,
                    # Steam) passes every later start to that copy and ends
                    # at once. That copy answers as it does on Windows (its
                    # window, a folder, nothing), so wildos-rdp waits a moment
                    # for whatever it shows instead of saying it closed.
                    self.mark(launch, "handed_over")
                    self.launch_log(launch, name, "ended in Windows, handing over to the copy already running in the "
                                                  "background; waiting for what it shows")
                    self.remote.update(window["token"], "handed")
                    return
                self.ended_launches = self.ended_launches[-4:] + [w]
                if launch:
                    self.launch_log(launch, name, "ended in Windows before it showed a window")
                else:
                    log(name, "ended before it showed a window")
                self.remote.update(window["token"], "ended")

            self.call_json("GuestRequest", (json.dumps({"type": "running", "path": path, "since": w["since_ms"]}),), "(s)",
                           answered, timeout=10)
            return True
        GLib.timeout_add(LAUNCH_WATCH_MS, poll)

    def remote_action(self, lid, action):
        """Try again on a loading window: the same app, as a new launch.
        wildos-rdp closes the old window itself. Or the answer to the
        question about a copy already running with no window."""
        launch = self.pending.get(lid)
        if action in ("end_and_reopen", "keep_waiting") and launch:
            self.stuck_answered(launch, action)
            return
        if action != "retry" or not launch or launch.get("retried"):
            return
        launch["retried"] = True
        self.launch_log(launch, "try again")
        self.ended_launches = [w for w in self.ended_launches if w.get("launch") != lid]
        self.launch(launch["path"], launch["args"], launch["name"], launch["app_id"], self.tell_failure)

    def remote_retry(self, token):
        """Try again from a wildos-rdp that doesn't send LaunchAction: the same
        launch, in a new loading window. A newer one sends both, so this
        waits a moment and leaves it to LaunchAction when that came."""
        def later():
            for w in list(self.ended_launches):
                if w["window"]["token"] == token or (token and not w["window"]["token"]):
                    launch = self.pending.get(w.get("launch"))
                    if launch and launch.get("retried"):
                        return False
                    self.ended_launches.remove(w)
                    if launch:
                        launch["retried"] = True
                    self.remote.cancel(token)
                    self.launch(w["path"], w["args"], w["name"], w["app_id"], self.tell_failure)
                    return False
            return False
        GLib.timeout_add(300, later)

    def wake_then_launch(self):
        """Wakes Windows, then starts every queued launch: inside the
        session when the connection is open, or with a new connection."""
        if self.waking:
            return
        self.waking = True
        lid = self.queue[0][6] if self.queue else ""

        def woke(reply):
            if reply.get("unanswered") and "UnknownMethod" in str(reply.get("error")):
                # A system service from before WakeLaunch.
                self.call_json("Wake", done=woke)
                return
            self.waking = False
            pending, self.queue = self.queue, []
            now = time.monotonic()
            for item in pending:
                launch = self.pending.get(item[6])
                if not launch:
                    continue
                if reply.get("from"):
                    launch["from"] = reply["from"]
                for k in ("seconds", "queued"):
                    if isinstance(reply.get(k), (int, float)):
                        launch["info"]["wake_" + k] = reply[k]
                if isinstance(reply.get("stages"), dict):
                    launch["info"]["wake_stages"] = reply["stages"]
                self.mark(launch, "woke", now=now)
            if not reply.get("ok"):
                if reply.get("unanswered"):
                    kind = "service_not_answering"
                else:
                    kind = reply.get("kind") or problems.kind_of(reply.get("error"))
                message = reply.get("message") or problems.sentence(kind)
                for item in pending:
                    self.fail(self.pending.get(item[6]), kind, reply.get("error", ""), reply.get("stage", ""))
                    item[5](message)
                log(f"launch={lid}" if lid else "", f"wake failed: {kind} at {reply.get('stage') or '-'}:", reply.get("error"))
                return
            if self.conn.open:
                for item in pending:
                    self.launch_in_session(*item[:6], wake=reply, lid=item[6])
                return
            self.queue = pending
            # Where Windows is comes from the service; an agent that started
            # before it could answer asks again first, rather than connect
            # to nowhere.
            def connect():
                for item in self.queue:
                    self.mark(self.pending.get(item[6]), "credentials_asked")
                self.credentials(lambda creds: self.open_connection(creds, reply))
            if self.host.get("guest_address"):
                connect()
            else:
                self.refresh_host(connect)

        self.call_json("WakeLaunch", (lid,), "(s)", done=woke)

    def open_app_window(self, app_id, name, program="", launch=None, stage="", window=None):
        """wildos-rdp's window for an app being opened: through the running
        client when the connection is open, or by starting the client now
        when it is not, so the window is there while Windows wakes. Returns
        what close_app_window() needs. A launch queued behind another that
        is starting the client gets its window once the client connects
        (with window, the dict it already has)."""
        known = app_id in self.registry
        desktop_id = launchers.PREFIX + app_id if known else ""
        icon = launchers.PREFIX + app_id if known else ""
        lid = launch["id"] if launch else ""
        if window is None:
            window = {"token": 0, "spawned": False, "closed": False, "app": app_id, "launch": lid}
        if self.conn.open:
            # Board 9.12: an app that opens within half a second of the click
            # (Windows awake, the app warm) opens without the loader.
            warm = self.host.get("state") == "Running"

            def got(token):
                window["token"] = token or 0
                if window["closed"]:
                    self.remote.cancel(window["token"])
                elif window["token"]:
                    self.loading[window["token"]] = window
                if launch:
                    self.send_stage(launch)
            self.remote.prepare(desktop_id, name, icon, program, 500 if warm else 0, got, launch_id=lid)
        elif not self.conn.running:
            # Said only when it is true: Windows is off or on disk. The
            # stage says the rest.
            reason = slow_reason(self.host.get("state"), name)
            window["spawned"] = self.conn.spawn(desktop_id, name, icon, reason, program, launch_id=lid, stage=stage)
        return window

    def close_app_window(self, window):
        if not window or window["closed"]:
            return
        window["closed"] = True
        if window["spawned"]:
            self.conn.abandon()
        self.remote.cancel(window["token"])
        self.remote.cancel_launch(window.get("launch"))

    def remote_window(self, window_id, title):
        """A window from wildos-rdp: which app it is decides its taskbar
        group. Its arrival is not the launch's end (LaunchResult is)."""
        now = time.monotonic()
        shown = self.shown_here()
        if len(shown) > 4000:
            shown.clear()
        shown.add(window_id)

        def found(app_id):
            if app_id:
                self.remote.set_window_app(window_id, launchers.PREFIX + app_id)
                self.window_appeared(app_id, window_id, now, "window on screen")
        self.lookup_window(window_id, found)

    def remote_window_gone(self, window_id):
        self.shown_here().discard(window_id)

    def remote_loading(self, token, reason, window_id):
        window = self.loading.pop(token, None)
        if window and reason == "cancelled":
            # Cancel on board 9.13: the person stopped waiting. Windows keeps
            # going; the app simply opens without its loader if it still comes.
            window["closed"] = True
            log(f"launch={window.get('launch') or '-'}", "cancelled from its window:", window["app"])

    def remote_close_stalled(self, window_id, pid, program):
        """A window closed on the desktop that Windows did not close, with
        nothing unsaved in it (wildos-rdp only asks then): its program is
        ended in the background, so nothing frozen is left behind."""
        log("window", hex(window_id), "did not close; ending", program, pid)
        self.call("EndProgram", (pid, program), "(us)", lambda r: log("end program:", r), timeout=60)

    def remote_details(self, token):
        try:
            subprocess.Popen(["wildos-settings", "--page", "windowsmode"], start_new_session=True,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        except OSError as e:
            log("Settings couldn't open:", e)

    def show_starting(self, name, app_id):
        """The card that says Windows is starting (wildos-system-dialogs),
        whenever the app will wait more than a moment for Windows. The
        estimate is the last time the same path took on this PC."""
        lifecycle = self.host.get("state")
        if lifecycle == "Running" and self.conn.open:
            return
        came_from = {"Running": "running", "Paused": "paused", "Saved": "saved"}.get(lifecycle, "stopped")
        key = wake_key(came_from, "session" if self.conn.open else "new connection")
        seconds = self.wake_times.get(key) or DEFAULT_WAKE.get(key, 1)
        if seconds < 3 or self.starting is not None:
            return
        self.starting = {w.get("hwnd") for w in self.windows}
        icon = launchers.PREFIX + app_id if app_id in self.registry else ""
        self.dialogs("ShowWindowsStarting", GLib.Variant("(ssib)", (name, icon, int(round(seconds)), came_from == "stopped")))
        # Never left up by a launch that opens no window of its own.
        self.starting_timer = GLib.timeout_add_seconds(int(seconds * 3) + 60, lambda: (self.hide_starting(), False)[1])

    def hide_starting(self):
        if self.starting is None:
            return
        self.starting = None
        if self.starting_timer:
            GLib.source_remove(self.starting_timer)
            self.starting_timer = None
        self.dialogs("HideWindowsStarting", None)

    def dialogs(self, method, args):
        self.session.call("org.wildos.SystemDialogs", "/Dialogs", "org.wildos.SystemDialogs", method, args, None,
                          Gio.DBusCallFlags.NO_AUTO_START, 2000, None, None, None)

    def launch_in_session(self, path, args, name, app_id, started, done, wake, lid=None):
        launch = self.pending.get(lid)
        if launch:
            launch["via"] = "session"
            if not launch["window"] or not (launch["window"]["token"] or launch["window"]["spawned"]):
                launch["window"] = self.open_app_window(app_id, name, "" if app_id == "installer" else path, launch,
                                                        window=launch["window"])
            # A connection that only just opened is still signing in.
            self.set_stage(launch, "signing_in" if self.conn.started and
                           GLib.get_monotonic_time() - self.conn.started < 3_000_000 else "opening")

        # A connection that has only just opened is still signing in, and the
        # session helper starts after that: a cold sign-in can take a good
        # while, so the launch waits for the session up to a time limit.
        deadline = time.monotonic() + SESSION_WAIT

        def attempt():
            if launch and launch["result"] == "failed" and launch.get("reason") == "cancelled":
                done("")
                return
            if not self.conn.running:
                # The connection ended while this launch waited for its session
                # (the last app was closed just as this one was opened, and
                # Windows signed the session out): it opens again, with this
                # app, rather than wait for a session nothing will bring.
                log(f"launch={lid or '-'}", "the connection ended before", name, "could open; opening it again")
                self.queue.append((path, args, name, app_id, started, done, lid))
                self.wake_then_launch()
                return

            def got(reply):
                if reply.get("type") == "launched":
                    self.mark(launch, "process_started")
                    self.mark(launch, "warm", bool(reply.get("warm")))
                    self.set_stage(launch, "opening")
                    done("")
                elif reply.get("error") in ("no-session", "not-connected", "timeout") and time.monotonic() < deadline:
                    GLib.timeout_add(250, lambda: (attempt(), False)[1])
                else:
                    log(f"launch={lid or '-'}", "launch failed:", reply)
                    waited = reply.get("error") in ("no-session", "not-connected", "timeout")
                    self.fail(launch, "session_timeout" if waited else "launch_failed",
                              (f"still {reply.get('error')} after {SESSION_WAIT} s" if waited else json.dumps(reply)),
                              "signing_in" if waited else "opening")
                    done(problems.sentence("session_timeout" if waited else "launch_failed", name))
            self.call_json("Launch", (path, args, ""), "(sass)", got, timeout=110)
        attempt()

    def drive_folder(self):
        try:
            return paths.drive_folder(self.shared_folders(), config.user_data_dir())
        except OSError as e:
            log("shared folders:", e)
            return None

    def m_set_product_key(self, sender, key, defer):
        def done(reply):
            self.refresh_host()
            defer.done(reply if isinstance(reply, str) else "Windows mode's background service didn't answer.")
        # Windows may have to start from off before the key can go in.
        self.call("SetProductKey", (key,), "(s)", done, timeout=840)
        return defer

    def m_open_desktop(self, sender, defer):
        """The whole Windows desktop, for things only it can do (Windows'
        own settings, an installer that needs it). The app connection
        closes first: the desktop takes the one session over."""
        def woke(reply):
            if not reply.get("ok"):
                defer.done(reply.get("message") or "Windows mode couldn't start. Try again, or restart the PC.")
                return

            def signed(creds):
                if not signs_in(creds):
                    defer.done("Windows mode couldn't sign in to Windows. Restart the PC, then try again.")
                    return
                self.conn.stop_now()
                self.end_preparing()
                # Asked again while one is still running: either its window
                # closed and FreeRDP never exited (seen after Windows showed
                # an error), which used to leave the button doing nothing
                # until the PC restarted, or it is open behind other windows.
                # Either way a new one takes the session over in front.
                if self.desktop.running:
                    log("the Windows desktop's last connection was still running; starting a new one")
                    self.desktop.stop_now()
                args = rdp.desktop_arguments(self.host.get("guest_address"), self.host.get("rdp_port", 3389),
                                             creds["account"], creds.get("domain", ""), drive=self.drive_folder())
                try:
                    self.desktop.start(args, creds["password"])
                except OSError as e:
                    defer.done(f"The Windows desktop couldn't open. ({e.strerror})")
                    return
                defer.done("")
            self.credentials(signed)

        if self.removing:
            return REMOVING
        if self.activation:
            return ACTIVATING
        self.call_json("Wake", done=woke)
        return defer

    def m_activate_with_account(self, sender, defer):
        """Settings' Use a licence on my Microsoft account: the service makes
        a second Windows account just for this (activation.py), and the whole
        desktop opens signed in to it for Microsoft's troubleshooter. The
        app connection and any Windows desktop close first, since Windows
        shows one session at a time; their apps keep running and come back
        afterwards."""
        if self.removing:
            return REMOVING
        if self.activation:
            return ""
        self.activation = "starting"
        self.activation_result = None
        self.changed()

        def started(reply):
            if not reply.get("password"):
                self.activation = None
                if reply.get("activated"):
                    self.activation_result = {"activated": True, "already": True, "message": ""}
                    self.refresh_host()
                    defer.done("")
                    return
                self.changed()
                defer.done(reply.get("message") or "Windows mode's background service didn't answer. Restart the PC, then try again.")
                return
            account = reply["account"]
            self.activation_account = account
            self.keyring.memory[account] = reply["password"]
            dbusutil.in_thread(self.keyring.put, account, reply["password"])
            self.conn.stop_now()
            self.end_preparing()
            self.desktop.stop_now()
            if self.activation_desktop.running:
                self.activation_desktop.stop_now()
            args = rdp.desktop_arguments(self.host.get("guest_address"), self.host.get("rdp_port", 3389), account,
                                         reply.get("domain", ""), title="Activate Windows")
            self.activation = "open"
            try:
                self.activation_desktop.start(args, reply["password"])
            except OSError as e:
                self.finish_activation("failed")
                defer.done(f"The Windows desktop couldn't open. ({e.strerror})")
                return
            self.activation_timer = GLib.timeout_add_seconds(ACTIVATION_CHECK_SECONDS, self.check_activation)
            self.refresh_host()
            defer.done("")

        # Windows may have to start from off, then the account is made.
        self.call_json("ActivationStart", done=started, timeout=840)
        return defer

    def check_activation(self):
        if self.activation != "open":
            self.activation_timer = None
            return False

        def got(reply):
            if self.activation != "open":
                return
            if reply.get("activated"):
                log("Windows says it is activated")
                self.finish_activation("activated")
            elif reply.get("active") is False:
                # The service ended it itself: its hour was up.
                self.finish_activation("expired")
        self.call_json("ActivationCheck", done=got, timeout=90)
        return True

    def activation_desktop_changed(self, is_open):
        if not is_open and self.activation == "open":
            self.finish_activation("closed")

    def m_end_activation(self, sender, defer):
        """Done or Cancel in Settings."""
        if self.activation in (None, "starting"):
            return ""
        self.finish_activation("done", defer.done)
        return defer

    def m_activation_password(self, sender):
        """For the one time Windows asks for the account's current password
        (turning it into a Microsoft account), and only while it exists."""
        if self.activation != "open" or not self.activation_account:
            return ""
        return self.keyring.memory.get(self.activation_account, "")

    def finish_activation(self, why, done=None):
        """The desktop closes and the service signs the account out, deletes
        it and its profile and protects Windows mode's own account again.
        Windows is asked once more first, so Done pressed straight after
        the troubleshooter still counts."""
        if self.activation == "ending":
            if done:
                done("")
            return
        self.activation = "ending"
        if self.activation_timer:
            GLib.source_remove(self.activation_timer)
            self.activation_timer = None
        self.activation_desktop.close()
        self.changed()
        account = self.activation_account

        def ended(reply, activated):
            message = reply if isinstance(reply, str) else \
                "Windows mode's background service didn't answer. It removes the extra account by itself when it next starts."
            self.activation = None
            self.activation_account = None
            if account:
                dbusutil.in_thread(self.keyring.forget, account)
            self.activation_result = {"activated": activated, "message": message}
            log("activation ended:", why, "activated" if activated else "not activated", message)
            self.refresh_host()
            self.reopen_windows(within=60)
            if done:
                done("")

        def checked(reply):
            activated = bool(reply.get("activated")) or why == "activated"
            self.call("ActivationEnd", done=lambda r: ended(r, activated), timeout=420)

        if why in ("activated", "restarted", "failed"):
            checked({"activated": why == "activated"})
        else:
            self.call_json("ActivationCheck", done=checked, timeout=90)

    def credentials(self, done):
        """The account and its password: from the keyring (secret-tool, which
        KWallet can keep waiting for seconds, so off the main loop) or else
        from the service.

        One lookup at a time: preparing the session at sign-in, bringing
        kept apps back and a launch all ask at once, and two of them each
        asking the service set two passwords in turn, so Wild OS kept one
        and Windows the other, and the next connection was refused."""
        account = self.host.get("account", "wild")
        self.trust_current_windows()
        if self.host.get("existing"):
            # The person's own Windows: its account's own password, which
            # Windows mode never changes and keeps with the system service
            # only. It may be blank.
            self.call_json("Credentials", done=done, timeout=30)
            return
        if self.credential_waiters is not None:
            self.credential_waiters.append(done)
            return
        self.credential_waiters = [done]

        def answer(reply):
            waiters, self.credential_waiters = self.credential_waiters or [], None
            for w in waiters:
                w(reply)

        def looked_up(pw):
            if isinstance(pw, str) and pw:
                answer({"account": account, "password": pw, "domain": self.host.get("computer_name", "")})
                return

            def got(reply):
                if reply.get("password"):
                    self.keyring.memory[reply["account"]] = reply["password"]
                    dbusutil.in_thread(self.keyring.put, reply["account"], reply["password"])
                answer(reply)
            self.call_json("Credentials", done=got, timeout=120)
        if account in self.keyring.memory:
            looked_up(self.keyring.memory[account])
        else:
            dbusutil.in_thread(self.keyring.get, account,
                               done=lambda pw: looked_up(None if isinstance(pw, Exception) else pw))

    def trust_current_windows(self):
        """Each setup makes a new Windows with a certificate of its own, which
        FreeRDP would refuse as changed. The certificate trusted for the
        last Windows is forgotten once per setup, by the time it finished,
        before the first connection to the new one."""
        finished = (self.host.get("setup") or {}).get("finished")
        if not finished or not self.host.get("guest_address"):
            return
        marker = os.path.join(config.user_data_dir(), "certificate-for.json")
        if (config.read_json(marker, {}) or {}).get("finished") == finished:
            return
        if rdp.forget_certificate(self.host["guest_address"], self.host.get("rdp_port", 3389)):
            log("forgot the certificate of the Windows set up before this one")
        try:
            config.write_json(marker, {"finished": finished})
        except OSError as e:
            log("certificate:", e)

    def m_remove(self, sender, defer):
        """Settings' Remove Windows mode: Windows and everything in it go,
        with its Start entries, file types and saved sign-in, and Windows
        mode is back to not set up, ready to set up again. The service asks
        for an administrator's password and does the deleting; documents
        are in the person's own folders, which Windows only borrowed."""
        if self.removing:
            return REMOVING
        self.removing = True
        self.changed()
        self.queue = []
        self.conn.close()
        self.desktop.close()
        self.end_preparing()
        self.hide_starting()

        def removed(reply):
            if reply is None or isinstance(reply, GLib.Error):
                self.removing = False
                self.refresh_host()
                defer.done("Windows mode's background service didn't answer. Restart the PC, then try again.")
                return
            if reply:
                self.removing = False
                self.refresh_host()
                defer.done(reply)
                return
            self.forget_windows()
            self.removing = False
            self.refresh_host(lambda: defer.done(""))
        # The administrator's password is asked for first, and may take a while.
        self.call("Remove", None, None, removed, timeout=1800)
        return defer

    def forget_windows(self):
        """What this person's side kept about the Windows that was removed."""
        account = self.host.get("account", "wild")
        try:
            launchers.remove_all()
        except OSError as e:
            log("Start entries:", e)
        self.registry = {}
        self.windows = []
        self.pending = {}
        self.learned = {}
        self.last_launch = None
        self.last_app = None
        self.history = {}
        self.wake_times = {}
        self.installers = {}
        self.installed_since_refresh = False
        self.refreshed = False
        for name in ("history.json", "wake-times.json", "launches.jsonl", "certificate-for.json"):
            try:
                os.remove(os.path.join(config.user_data_dir(), name))
            except OSError:
                pass
        if self.host.get("guest_address"):
            rdp.forget_certificate(self.host["guest_address"], self.host.get("rdp_port", 3389))
        dbusutil.in_thread(self.keyring.forget, account)
        log("Windows was removed; Windows mode is ready to set up again")

    def open_connection(self, creds, wake):
        pending, self.queue = self.queue, []
        self.waking = False
        if not pending:
            return
        if not signs_in(creds):
            why = creds.get("error") or creds.get("message") or "no password in the keyring or from the system service"
            log("no password to sign in with:", why)
            for item in pending:
                self.fail(self.pending.get(item[6]), "no_password", why, "signing_in")
                item[5](problems.sentence("no_password"))
            return
        path, args, name, app_id, started, done, lid = pending[0]
        launch = self.pending.get(lid)
        if launch:
            launch["via"] = "new connection"
        self.mark(launch, "connection_started")
        rdp_args = rdp.arguments(self.host.get("guest_address"), self.host.get("rdp_port", 3389), creds["account"], creds.get("domain", ""),
                                 name, path, args, drive=self.drive_folder())
        if launch and path:
            launch["connect_args"] = rdp_args
        try:
            self.conn.start(rdp_args, creds["password"])
        except OSError as e:
            self.fail(launch, "client_failed", f"wildos-rdp: {e}", "signing_in")
            done(f"Windows mode couldn't open {name}. ({e.strerror})")
            return
        self.set_stage(launch, "signing_in")
        self.send_windows_state()
        done("")
        for item in pending[1:]:
            self.launch_in_session(*item[:6], wake=wake, lid=item[6])
        if not self.refreshed:
            self.refreshed = True
            GLib.timeout_add_seconds(30, lambda: (self.m_refresh(None), False)[1])

    # D-Bus methods.
    def status(self):
        h = self.host
        setup = h.get("setup") or {}
        state = {"NotInstalled": "none", "SettingUp": "setup", "Error": "failed"}.get(h.get("state"), "ready" if h else "")
        if setup.get("running"):
            state = "failed" if setup.get("failed") else "setup"
        elif setup and setup.get("stage") != "done" and state == "ready":
            # A virtual PC is there but setup never finished with it (setup
            # was stopped part way): not ready, and the wizard offers to
            # start over.
            state = "failed"
        open_ids = {self.app_for(w) for w in self.windows}
        options = dict(setup.get("options") or {})
        # In Settings' words (board 9.8).
        options["whenIdle"] = {"keep": "memory", "save": "disk"}.get(h.get("when_idle"), h.get("when_idle"))
        options["startWindows"] = h.get("start_windows") or "signin"
        options["folders"] = self.shared_folders()
        options["devices"] = self.options.get("devices") if self.options.get("devices") in CAMERA_MIC else "ask"
        options["printers"] = self.devices()["printers"]
        return {
            "state": state,
            # Board 9.5's progress while setting up (setup.py).
            "stages": setup.get("stages") or [],
            "percent": setup.get("percent", 0),
            "left": setup.get("left", ""),
            "paused": bool(setup.get("paused")),
            "problem": setup.get("problem"),
            "notice": setup.get("notice"),
            "licence": setup.get("licence") or {},
            "options": options,
            "apps": [{"id": i, "name": a["name"], "icon": launchers.PREFIX + i, "open": i in open_ids, **self.app_internet(i)}
                        for i, a in sorted(self.registry.items(), key=lambda kv: kv[1]["name"].lower())],
            # Apps no longer in Windows' Start menu that stay blocked, so one
            # installed again later is still kept off the internet.
            "keptOffline": [{"id": i, "name": e.get("name", i), **self.app_internet(i)}
                            for i, e in sorted((h.get("internet") or {}).items()) if i not in self.registry],
            "lifecycle": h.get("state"),
            "diskBytes": h.get("disk_bytes") or 0,
            "memoryPending": bool(h.get("memory_pending")),
            # What Windows itself uses out of the memory it was given, as its
            # own Task Manager counts it (0 when not known), and what Windows
            # mode takes from this PC, which includes QEMU's own and can be
            # above memoryTotal.
            "memoryUsed": (h.get("windows_memory") or {}).get("used_bytes") or 0,
            "memoryTotal": (h.get("windows_memory") or {}).get("total_bytes") or h.get("memory_bytes") or 0,
            "memoryHeld": (h.get("qemu") or {}).get("rss_bytes") or 0,
            # Graphics for Windows, from the system service (gpu_status).
            "gpu": h.get("gpu") or {},
            "vm": h.get("vm"),
            "connection": self.conn.open,
            "windows": len(self.windows),
            # Whether a Windows app that could hold work is open, the same
            # test as the question before Wild OS shuts down: a game start
            # only shuts Windows down when this is false, so it never asks.
            "appsOpen": self.windows_open(),
            "openFiles": bool(self.options.get("open_files")),
            "idleIn": h.get("idle_in"),
            "lastLaunch": self.last_launch,
            # Settings' "Last app opened in X s", with its stages:
            # {launch, app, result, reason, seconds, from, at, stages: [{stage, seconds}]}.
            "lastLaunchSummary": launchlog.summary(self.last_launch),
            # Settings' "Recent problems", newest first: [{launch, app, at,
            # reason, stage, message}] (problems.recent).
            "recentProblems": getattr(self, "problems", []),
            "lastHostAction": h.get("last"),
            # For the taskbar's Windows mode panel.
            "starting": self.waking or self.starting is not None,
            "openApps": launchers.open_windows(self.windows, self.registry),
            "lastApp": self.app_summary(launchers.last_app(self.registry, self.last_app, self.history)),
            "progressRequests": self.progress_requests,
            "removing": self.removing,
            # Settings' Microsoft account activation: starting, open, ending
            # or "", and how the last one went ({activated, message}).
            "activation": {"state": self.activation or "", "result": self.activation_result},
        }

    def app_internet(self, app_id):
        """An app's internet access for Settings: allowed, or how far its
        block has got (reach.InternetAccess.state_of), and the other Start
        entries for the same program, which share it."""
        e = (self.host.get("internet") or {}).get(app_id) or {}
        same = [self.registry[i]["name"] for i in reach.same_program(app_id, self.registry) if i != app_id]
        return {"internet": e.get("state", "allowed"), "internetReason": e.get("reason", ""), "sameProgram": same}

    def follow_internet(self):
        """Keeps the system service's blocks on the programs Windows' Start
        menu has now, and says so when one stops holding."""
        known = self.host.get("internet")
        if not isinstance(known, dict):
            return
        changed = reach.updates(self.registry, known) if self.registry else []
        # Sent once: a record the service won't take isn't offered again.
        if changed and changed != self.internet_sent:
            self.internet_sent = changed
            self.call("InternetAccess", (json.dumps(changed),), "(s)")
        for app_id, e in known.items():
            if e.get("state") != "failed":
                if e.get("state") == "blocked":
                    self.internet_told.discard(app_id)
                continue
            if app_id not in self.registry:
                continue
            if e.get("reason") == "missing" and time.monotonic() - self.internet_looked > INTERNET_LOOK_S:
                # Its program moved: the Start menu says where to.
                self.internet_looked = time.monotonic()
                self.m_refresh(None)
            if app_id not in self.internet_told:
                self.internet_told.add(app_id)
                self.notify(problems.sentence("may_go_online", e.get("name", app_id)))
        self.internet_told &= set(known)

    def m_set_app_internet(self, sender, app_id, allowed, defer):
        """Settings' switch for one app. "" once the choice is kept; whether
        Windows holds it yet is in the status."""
        known = self.host.get("internet") or {}
        ids = reach.same_program(app_id, self.registry) or ([app_id] if app_id in known else [])
        if not ids:
            return "That Windows app isn't installed any more."
        records = []
        for i in ids:
            r = {"id": i} if allowed else reach.record(i, self.registry)
            if r is None:
                return "Windows can't keep that app off the internet."
            records.append(dict(r, blocked=not allowed))
        self.call("InternetAccess", (json.dumps(records),), "(s)",
                  lambda r: defer.done(r if isinstance(r, str) else "That setting couldn't be changed."))
        return defer

    def app_summary(self, app_id):
        app = self.registry.get(app_id)
        return {"id": app_id, "name": app["name"]} if app else None

    def m_status(self, sender):
        return json.dumps(self.status())

    def m_launch(self, sender, app_id, files, defer):
        app = self.registry.get(app_id)
        if not app:
            return "That Windows app isn't installed any more."
        self.count_launch(app_id)
        guest, _ = self.guest_paths(files)
        if any(g is None for g in guest):
            return "Windows apps can only open files in your shared folders. Move it to Documents, then try again."
        args = split_arguments(app.get("arguments", "")) + guest
        self.launch(app["target"], args, app["name"], app_id, defer.done)
        return defer

    def m_launch_program(self, sender, path, args, defer):
        app_id = launchers.app_id_for_image(path, self.registry)
        self.launch(path, list(args), launchers.exe_stem(path) or "Windows app", app_id, defer.done)
        return defer

    def m_uninstall_app(self, sender, app_id, defer):
        """Settings' Uninstall for a Windows app. A Store app is removed
        inside Windows at once; any other program's own uninstaller opens
        in a window like an installer, and its Start entry goes once that
        window closes. The answer is JSON: "removed" (gone already),
        "opened" (its uninstaller is on screen) or a message."""
        def answer(state, message=""):
            defer.done(json.dumps({"state": state, "message": message}))

        if self.removing:
            return json.dumps({"state": "failed", "message": REMOVING})
        app = self.registry.get(app_id)
        if not app:
            return json.dumps({"state": "removed", "message": ""})
        name = app.get("name") or "That app"
        deadline = time.monotonic() + SESSION_WAIT

        def found(reply):
            kind = reply.get("type")
            if kind == "uninstalled" or reply.get("error") == "not-installed":
                self.m_refresh(None)
                answer("removed")
            elif kind == "uninstaller" and reply.get("program"):
                program = reply["program"]
                self.installers[launchers.exe_stem(program)] = False
                self.installed_since_refresh = True
                self.launch(program, split_arguments(reply.get("arguments", "")), name, "installer",
                            lambda message: answer("failed", message) if message else answer("opened"))
            elif reply.get("error") in ("not-connected", "timeout") and time.monotonic() < deadline:
                # Windows has only just started: wild-guest connects soon.
                GLib.timeout_add_seconds(2, lambda: (ask(), False)[1])
            elif reply.get("error") == "no-uninstaller":
                answer("failed", f"Windows doesn't list an uninstaller for {name}. Open the Windows desktop from Windows mode "
                       "in Settings and remove it in Windows' own Settings.")
            else:
                log("uninstall failed:", reply)
                answer("failed", f"{name} couldn't be uninstalled. Try again.")

        def ask():
            self.call_json("Uninstall", (app["target"],), "(s)", found, timeout=210)

        def woke(reply):
            if not reply.get("ok"):
                answer("failed", reply.get("message") or "Windows mode couldn't start. Try again, or restart the PC.")
                return
            ask()

        self.call_json("Wake", done=woke)
        return defer

    def m_run_installer(self, sender, host_path, defer):
        """App Bridge and wild-run hand Windows installers here: the file is
        copied into the shared Downloads folder unless Windows can already
        see it, then run in Windows mode."""
        if not os.path.isfile(host_path):
            return "That file isn't there any more."
        guest, mapping = self.guest_paths([host_path])
        if guest[0] is None:
            downloads = mapping.get("Downloads")
            if not downloads:
                return "Windows mode can't see your Downloads folder. Check the shared folders in Settings."
            try:
                copy = paths.copy_into(host_path, downloads)
            except OSError:
                return "The installer couldn't be copied to Downloads. Check there's space on this PC."
            guest = [paths.to_guest(copy, mapping, self.host.get("drive", "Z"))]
        name = os.path.basename(host_path)
        self.installers["msiexec" if name.lower().endswith(".msi") else launchers.exe_stem(name)] = False
        self.installed_since_refresh = True
        if name.lower().endswith(".msi"):
            self.launch(r"C:\Windows\System32\msiexec.exe", ["/i", guest[0]], name, "installer", defer.done)
        else:
            self.launch(guest[0], [], name, "installer", defer.done)
        return defer

    def m_outside(self, sender, files):
        guest, _ = self.guest_paths(files)
        return [f for f, g in zip(files, guest) if g is None]

    def m_copy(self, sender, files):
        _, mapping = self.guest_paths(files)
        docs = mapping.get("Documents")
        out = []
        for f in files:
            try:
                out.append(paths.copy_into(f, docs) if docs else "")
            except OSError:
                out.append("")
        return out

    def m_refresh(self, sender, defer=None):
        def finish(apps):
            if not isinstance(apps, list):
                msg = "Windows mode couldn't list its apps. Try again when Windows mode is running."
            else:
                self.registry = launchers.write_all(apps)
                launchers.set_defaults(self.registry, bool(self.options.get("open_files")))
                self.push_warm()
                self.follow_internet()
                msg = ""
                self.changed()
            if defer:
                defer.done(msg)

        def got(reply):
            apps = reply.get("apps")
            if isinstance(apps, list):
                finish(apps)
                return
            # A Windows with many programs, each icon carrying every size,
            # makes a list too big for one message: it never arrives. The
            # list comes without icons instead, and each icon on its own.
            self.apps_one_by_one = True
            self.call_json("Apps", (False,), "(b)", got_plain, timeout=60)

        def got_plain(reply):
            apps = reply.get("apps")
            if isinstance(apps, list):
                self.fill_icons(apps, finish)
            else:
                finish(None)

        if getattr(self, "apps_one_by_one", False):
            self.call_json("Apps", (False,), "(b)", got_plain, timeout=60)
        else:
            self.call_json("Apps", (True,), "(b)", got, timeout=180)
        return defer

    def fill_icons(self, apps, done):
        """Asks for each program's icon in turn, then hands the list on.
        Store apps keep the icon they were given last time (write_all)."""
        todo = [a for a in apps if isinstance(a, dict) and not a.get("aumid")
                and str(a.get("target", "")).lower().endswith(".exe")]

        def next_one():
            if not todo:
                done(apps)
                return
            app = todo.pop(0)

            def got(reply):
                if isinstance(reply.get("icon"), str):
                    app["icon"] = reply["icon"]
                next_one()
            self.call_json("ProgramIcon", (app["target"],), "(s)", got, timeout=30)
        next_one()

    # Setting up (boards 9.1 to 9.7). The wizard asks here; the system
    # service does the work and owns Windows mode afterwards.
    def m_start_setup(self, sender, request, defer):
        try:
            req = json.loads(request)
        except ValueError:
            return "That request couldn't be read."
        self.setup_open_files = bool((req.get("options") or {}).get("openFiles", True))

        def started(reply):
            # From first run, which goes straight to the desktop (board 9.11):
            # the notification says what is happening and where to follow it.
            if reply == "" and req.get("background"):
                office = bool((req.get("options") or {}).get("office"))
                self.refresh_host(lambda: self.notify_setting_up(office))
            else:
                self.refresh_host()
            defer.done(reply if isinstance(reply, str) else "Windows mode's background service didn't answer.")
        self.call("SetupStart", (json.dumps(req),), "(s)", started, timeout=120)
        return defer

    def setup_control(self, action, argument, defer):
        def done(reply):
            # Read again before answering, so whatever asks next (the wizard
            # after Start over) sees the state the action left. Asked without
            # waiting, like every call to the service: the agent never stops
            # answering while the service is busy.
            self.refresh_host(lambda: defer.done(reply if isinstance(reply, str)
                                                 else "Windows mode's background service didn't answer."))
        self.call("SetupControl", (action, argument), "(ss)", done, timeout=900)
        return defer

    def m_open_download_page(self, sender):
        try:
            subprocess.Popen(["xdg-open", msdl.PAGE], start_new_session=True,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        except OSError:
            return "A web browser couldn't be opened."
        return ""

    def m_firmware(self, sender, defer):
        self.call("Firmware", None, None, lambda r: defer.done(r if isinstance(r, str) else "{}"), timeout=120)
        return defer

    # Pause, Save to disk, Resume, Start, Restart and Shut down (the taskbar's
    # Windows mode panel), and the question before Windows or Wild OS shuts
    # down with work open (board 9.9).
    def m_power(self, sender, action, defer):
        """"" when done, or a sentence to show. Restart and Shut down ask
        first when an app has unsaved changes, or might (an app whose state
        Windows can't tell): Go back leaves everything as it is; for Shut
        down, Save to disk instead keeps the work and frees the memory."""
        if action not in ("pause", "save", "resume", "start", "restart", "shutdown"):
            return "That isn't something Windows mode can do."

        def answered(choice):
            if choice == "back":
                defer.done("")
            elif choice == "error":
                defer.done("Windows mode couldn't check for unsaved work, so Windows was left as it is.")
            else:
                self.power(lambda message: defer.done(message), "save" if choice == "keep" else action)

        def checked(docs):
            if not documents.needs_asking(docs):
                self.power(defer.done, action)
            else:
                self.ask("windows-" + action, docs, answered)

        if action in ("restart", "shutdown"):
            self.documents_now(checked)
        else:
            self.power(defer.done, action)
        return defer

    def power(self, done, action):
        failed = {"pause": "Windows couldn't be paused.", "save": "Windows couldn't be saved to disk.",
                  "resume": "Windows couldn't be resumed.", "start": "Windows couldn't start.",
                  "restart": "Windows couldn't restart.", "shutdown": "Windows couldn't shut down."}

        def finished(reply):
            self.refresh_host()
            if not reply.get("ok"):
                log(action, "failed:", reply.get("kind") or "-", "at", reply.get("stage") or "-", reply.get("error"))
                done(reply.get("message") or failed.get(action, "That didn't work.") + " Try again, or restart the PC.")
                return
            if action in ("resume", "start", "restart"):
                self.reopen_windows()
            if action in ("start", "restart"):
                self.prepare_session()
            if reply.get("forced"):
                done("Windows didn't finish shutting down, so Windows mode switched it off.")
                return
            done("")

        # The connection ends first: it would otherwise reconnect to the
        # restored or restarted Windows by itself (end_connection_if_gone).
        # So does the whole desktop's, and one stuck after its window closed
        # goes with it, so a restart of Windows mode clears it.
        if action in ("save", "restart", "shutdown"):
            self.conn.close()
            self.desktop.close()
            self.end_preparing()
        self.call_json("Power", (action,), "(s)", finished, timeout=POWER_TIMEOUT)

    def reopen_windows(self, within=90):
        """Windows' own windows back on the desktop after a resume: through
        the open connection if it lived through the pause, or through a new
        one that asks for no app. Waits for wild-guest's window list, which
        follows a restore by a few seconds."""
        self.reopen_until = time.monotonic() + within
        self.reopen_if_needed()

    def reopen_if_needed(self):
        if time.monotonic() > getattr(self, "reopen_until", 0) or self.conn.running or self.waking:
            return
        if not any(self.app_for(w) != "" for w in self.windows):
            return
        self.reopen_until = 0

        def go(creds):
            if not signs_in(creds) or self.conn.running:
                return
            args = rdp.resume_arguments(self.host.get("guest_address"), self.host.get("rdp_port", 3389), creds["account"],
                                        creds.get("domain", ""), drive=self.drive_folder())
            try:
                self.conn.start(args, creds["password"])
                log("Windows apps open in Windows are back on the desktop")
            except OSError as e:
                log("couldn't bring Windows apps back:", e)
        self.credentials(go)

    def reopen_kept(self):
        """Windows apps kept as Wild OS last shut down, signed out or
        restarted: Windows is restored and its windows come back."""
        if not self.host.get("kept") or self.waking:
            return
        log("bringing back the Windows apps kept when Wild OS last shut down")
        self.power(lambda message: message and log("reopening kept work:", message), "resume")

    def windows_open(self):
        """Whether the session's end should ask (board 9.9): any Windows app
        open that could hold work."""
        return bool(documents.documents(self.windows, None, self.app_name))

    def app_name(self, image):
        app = self.registry.get(launchers.app_id_for_image(image, self.registry) or "")
        return app["name"] if app else None

    def documents_now(self, done, timeout=20, unanswered=None):
        """What is open in Windows, with what is unsaved (documents.py).
        unanswered(), when given, runs instead when the service doesn't
        answer in time."""
        def got(reply):
            if unanswered and reply.get("unanswered"):
                unanswered()
                return
            windows = reply.get("windows") if isinstance(reply.get("windows"), list) else self.windows
            done(documents.documents(windows, reply.get("office"), self.app_name))
        self.call_json("Documents", done=got, timeout=timeout)

    def m_documents(self, sender, defer):
        self.documents_now(lambda docs: defer.done(json.dumps(docs)))
        return defer

    def ask(self, action, docs, answered):
        """Board 9.9 through wildos-dialogs; answered(keep, discard, back,
        or error when it couldn't be asked)."""
        payload = json.dumps([{"app": d["app"], "document": d["document"], "unsaved": d["unsaved"]} for d in docs])

        def finished(conn, res):
            try:
                choice = conn.call_finish(res).unpack()[0]
            except GLib.Error as e:
                log("the question about open Windows apps couldn't be asked:", e.message)
                choice = "error"
            answered(choice)

        self.session.call("org.wildos.SystemDialogs", "/Dialogs", "org.wildos.SystemDialogs", "AskWindowsShutdown",
                          GLib.Variant("(ss)", (action, payload)), GLib.VariantType("(s)"), Gio.DBusCallFlags.NONE,
                          ASK_TIMEOUT * 1000, None, finished)

    def ask_before_leaving(self, finish):
        """Wild OS is shutting down, restarting or signing out with Windows
        apps open: board 9.9. Keep my work saves Windows to disk as it is
        (the next sign-in brings it back), Close without saving shuts it
        down, Go back calls the session's end off. finish(cancel)."""
        action = self.leaving.current()
        words = {"restart": "restart", "signout": "sign out"}.get(action, "shut down")

        def kept(reply):
            if reply.get("ok"):
                finish(False)
                return
            if reply.get("unanswered"):
                # Never hold a sign-out for a service that doesn't answer;
                # one still saving carries on, and the PC's own shutdown
                # waits for it.
                log("Windows mode's service didn't answer in time; letting the session end:", reply.get("error"))
                finish(False)
                return
            log("keeping Windows apps' work failed:", reply.get("error"))
            self.notify(f"Windows mode couldn't keep your Windows apps, so Wild OS didn't {words}. "
                        "Save your work in them, then try again.")
            finish(True)
            self.power(lambda message: None, "resume")

        def answered(choice):
            if choice == "back":
                finish(True)
            elif choice == "discard":
                self.conn.close()
                self.call_json("Power", ("shutdown",), "(s)", lambda reply: None, timeout=POWER_TIMEOUT)
                finish(False)
            else:
                # Keep, the default after 60 seconds, and the safe choice
                # when the question couldn't be asked at all.
                self.conn.close()
                self.call_json("Power", ("keep",), "(s)", kept, timeout=LEAVE_SAVE_TIMEOUT)

        def checked(docs):
            if docs:
                self.ask(action, docs, answered)
            else:
                finish(False)

        def no_service():
            # Nothing can be kept without it, so nothing is promised.
            log("Windows mode's service didn't answer; not asking about Windows apps")
            finish(False)
        self.documents_now(checked, timeout=8, unanswered=no_service)

    def m_show_setup_progress(self, sender):
        self.progress_requests += 1
        self.changed()

    def notify_actions(self, title, body, actions, icon="wildos-windows-app"):
        """A notification with buttons: actions is [(key, words, then)], the
        first button left of the second, as Plasma lays them out."""
        flat = [part for key, words, _ in actions for part in (key, words)]

        def sent(conn, res):
            try:
                nid = conn.call_finish(res).unpack()[0]
            except GLib.Error as e:
                log("notification:", e.message)
                return
            self.notification_actions[nid] = {key: then for key, _, then in actions}
            log("told:", title)

        self.session.call("org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify",
                          GLib.Variant("(susssasa{sv}i)", ("Windows mode", 0, icon, title, body, flat,
                                                          {"desktop-entry": GLib.Variant("s", "org.wildos.winmode")}, -1)),
                          GLib.VariantType("(u)"), Gio.DBusCallFlags.NONE, 5000, None, sent)

    def notification_signal(self, conn, sender, path, iface, signal, params):
        if signal == "ActionInvoked":
            nid, key = params.unpack()
            then = self.notification_actions.pop(nid, {}).get(key)
            if then:
                then()
        elif signal == "NotificationClosed":
            self.notification_actions.pop(params.unpack()[0], None)

    def notify_setting_up(self, office):
        """Board 9.11. The time is the service's own estimate, which is
        longer than the boards' 25 minutes until setups have been timed."""
        left = str((self.host.get("setup") or {}).get("left") or "")
        when = ("in " + left[0].lower() + left[1:].removesuffix(" left")) if left.startswith("About ") else "soon"
        what = "Word, Excel, PowerPoint and Outlook" if office else "Windows apps"
        self.notify_actions("Setting up Windows mode",
                            f"Carry on using Wild OS. {what} will be ready {when}. Follow along from Windows mode on the taskbar.",
                            [("show-progress", "Show progress", lambda: self.m_show_setup_progress(None)),
                             ("ok", "OK", lambda: None)])

    def notify_ready(self, office):
        """Board 9.14: once, when everything is installed."""
        def show_start():
            self.session.call("org.kde.plasmashell", "/PlasmaShell", "org.kde.PlasmaShell", "activateLauncherMenu",
                              None, None, Gio.DBusCallFlags.NONE, 5000, None, None)

        def open_word():
            self.m_launch(None, "word", [], Answer(lambda message: message and self.notify(message)))

        apps = [(i, n) for i, n in OFFICE_APPS if i in self.registry] if office else []
        if apps:
            # The board's row of app icons waits on the notification popup,
            # which shows no pictures in the text.
            names = [n for _, n in apps]
            listed = names[0] if len(names) == 1 else ", ".join(names[:-1]) + " and " + names[-1]
            body = (f"{listed} {'is' if len(names) == 1 else 'are'} in Start. "
                    f"Open {'it' if len(names) == 1 else 'one'} and sign in once with your Microsoft account.")
        else:
            body = "Windows apps you install appear in Start."
        actions = [("show-start", "Show in Start", show_start)]
        if any(i == "word" for i, _ in apps):
            actions.append(("open-word", "Open Word", open_word))
        self.notify_actions("Windows mode is ready", body, actions)

    def tell_failure(self, message):
        """A launch the agent started itself (Try again on a loading window)
        that failed: no command is waiting to say so, so the agent does,
        with Details as the command's own notification has (#237)."""
        if message:
            self.notify_actions(problems.say("Windows mode"), problems.shown(message), [("details", problems.say("Details"), lambda: self.remote_details(0))])

    def notify(self, text):
        self.session.call("org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify",
                          GLib.Variant("(susssasa{sv}i)", ("Windows mode", 0, "wildos-windows-app", problems.say("Windows mode"), problems.shown(text), [], {}, -1)),
                          None, Gio.DBusCallFlags.NONE, 5000, None, None)

    def setup_finished(self):
        """Windows is ready: its apps get Start entries, files open in them
        if the person chose that in setup, and one notification says so. The
        choice is read back from the setup record, so it holds when the
        agent was started again (a restart) part way through setup."""
        options = (self.host.get("setup") or {}).get("options") or {}
        self.options["open_files"] = bool(options.get("openFiles", getattr(self, "setup_open_files", self.options.get("open_files", True))))
        try:
            config.write_json(config.user_config_file(), self.options)
        except OSError:
            pass

        def refreshed(message):
            self.notify_ready(bool(options.get("office")))
        GLib.timeout_add_seconds(5, lambda: (self.m_refresh(None, Answer(refreshed)), False)[1])

    def m_set_option(self, sender, key, value, defer):
        if key == "openFiles":
            self.options["open_files"] = value in ("true", "1", "yes")
            config.write_json(config.user_config_file(), self.options)
            launchers.set_defaults(self.registry, self.options["open_files"])
            self.changed()
            return ""
        if key == "whenIdle":
            mapped = {"memory": "keep", "disk": "save"}.get(value, value)
            self.call("SetOption", ("when_idle", mapped), "(ss)",
                      lambda r: defer.done(r if isinstance(r, str) else "That setting couldn't be changed."))
            return defer
        if key == "folders":
            # A JSON list now (paths can hold commas); Settings before this
            # sent the names joined with commas.
            try:
                chosen = json.loads(value) if value.startswith("[") else [f for f in value.split(",") if f]
            except ValueError:
                return "That folder can't be shared with Windows."
            if not isinstance(chosen, list) or len(chosen) > MAX_FOLDERS or not all(shareable(f) for f in chosen):
                return "That folder can't be shared with Windows."
            named = [f for f in config.FOLDER_CHOICES if f in chosen]
            self.options["folders"] = named + [f for f in chosen if f not in named and f not in config.FOLDER_CHOICES]
            try:
                config.write_json(config.user_config_file(), self.options)
            except OSError:
                return "Windows mode couldn't save that. Try again."
            # The drive Windows sees is a folder of links, so a change
            # reaches an open connection straight away.
            self.drive_folder()
            self.changed()
            return ""
        if key in ("devices", "printers"):
            if key == "devices" and value not in CAMERA_MIC or key == "printers" and value not in ("on", "off"):
                return "That setting isn't available."
            self.options[key] = value if key == "devices" else value == "on"
            rdp.DEVICES.update(self.devices())
            try:
                config.write_json(config.user_config_file(), self.options)
            except OSError:
                return "Windows mode couldn't save that. Try again."
            self.changed()
            return ""
        if key in ("memoryGb", "graphics", "startWindows"):
            # The system service changes the virtual PC itself.
            self.call("SetOption", (key, value), "(ss)",
                      lambda r: defer.done(r if isinstance(r, str) else "That setting couldn't be changed."))
            return defer
        return "That setting isn't available."

    # Theme.
    def watch_theme(self):
        self.theme_timer = None
        f = Gio.File.new_for_path(theme.kdeglobals_path())
        try:
            self.theme_monitor = f.monitor_file(Gio.FileMonitorFlags.WATCH_MOVES, None)
            self.theme_monitor.connect("changed", lambda *a: self.theme_soon())
        except GLib.Error:
            self.theme_monitor = None
        self.push_theme()

    def theme_soon(self):
        if self.theme_timer:
            GLib.source_remove(self.theme_timer)
        self.theme_timer = GLib.timeout_add(800, self.push_theme)

    def push_theme(self):
        self.theme_timer = None
        self.call("SetTheme", (json.dumps(theme.read()),), "(s)")
        return False


def main():
    loop = GLib.MainLoop()
    session = Gio.bus_get_sync(Gio.BusType.SESSION, None)
    system = Gio.bus_get_sync(Gio.BusType.SYSTEM, None)
    # The object exists before the name does: D-Bus delivers the call that
    # started the agent as soon as the name is taken, and it must find it.
    agent = Agent(session, system)
    Gio.bus_own_name_on_connection(session, config.BUS_NAME, Gio.BusNameOwnerFlags.NONE,
                                   lambda conn, name: log(f"wildos-winmode agent: serving {name}"),
                                   lambda conn, name: loop.quit())
    GLib.unix_signal_add(GLib.PRIORITY_HIGH, 15, loop.quit)
    dbusutil.exit_when_unused(loop)
    loop.run()
    # FreeRDP runs in a process group of its own; left behind, it would keep
    # its windows on screen and hold up systemd stopping the agent.
    agent.conn.stop_now()
    agent.desktop.stop_now()
    agent.activation_desktop.stop_now()
    # Held until here, so it lives as long as the loop.
    del agent
    return 0
