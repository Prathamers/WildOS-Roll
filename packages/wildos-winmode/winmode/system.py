"""winmoded: the Windows mode system service (brief section 3).

A small root service that owns libvirt, the disk image and the guest's
channels. It runs the lifecycle state machine and idle policy (5.6), keeps
the guest's clock right after a pause or restore, and relays wild-guest's
window list. Sleep and shutdown handling (logind's delay inhibitor, board
9.9) are here too. The per-user agent (agent.py) reaches it on the
system bus; polkit lets the active local user in (org.wildos.winmode.use).
"""

import hashlib
import json
import os
import pwd
import re
import secrets
import shutil
import socket
import subprocess
import sys
import threading
import time

from gi.repository import Gio, GLib

from . import (activation, config, cpus, dbusutil, existing, gpu, documents, firewall, guestlink, hostinfo, lifecycle, paths,
               problems, qga, reach, setup, usb, virsh)

XML = """
<node>
  <interface name="org.wildos.WindowsMode1.Host">
    <method name="Status"><arg type="s" direction="out"/></method>
    <method name="Wake"><arg type="s" direction="out"/></method>
    <method name="WakeLaunch">
      <arg name="launch" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="Prestart"><arg type="s" direction="out"/></method>
    <method name="Idle">
      <arg name="mode" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="Power">
      <arg name="action" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="Documents"><arg type="s" direction="out"/></method>
    <method name="Launch">
      <arg name="path" type="s" direction="in"/>
      <arg name="args" type="as" direction="in"/>
      <arg name="cwd" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="Windows"><arg type="s" direction="out"/></method>
    <method name="Window">
      <arg name="hwnd" type="t" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="Apps">
      <arg name="icons" type="b" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="ProgramIcon">
      <arg name="path" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="Uninstall">
      <arg name="path" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="SetTheme">
      <arg name="theme" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="SetOption">
      <arg name="key" type="s" direction="in"/>
      <arg name="value" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="InternetAccess">
      <arg name="apps" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="SetWarm">
      <arg name="warm" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="ConnectionChanged">
      <arg name="open" type="b" direction="in"/>
    </method>
    <method name="KeepRunning">
      <arg name="seconds" type="u" direction="in"/>
    </method>
    <method name="DesktopOpen">
      <arg name="seconds" type="u" direction="in"/>
    </method>
    <method name="Credentials"><arg type="s" direction="out"/></method>
    <method name="InstallGuestHelper"><arg type="s" direction="out"/></method>
    <method name="SetupStart">
      <arg name="request" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="SetupControl">
      <arg name="action" type="s" direction="in"/>
      <arg name="argument" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="Firmware"><arg type="s" direction="out"/></method>
    <method name="SetProductKey">
      <arg name="key" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="ActivationStart"><arg type="s" direction="out"/></method>
    <method name="ActivationCheck"><arg type="s" direction="out"/></method>
    <method name="ActivationEnd"><arg type="s" direction="out"/></method>
    <method name="EndProgram">
      <arg name="pid" type="u" direction="in"/>
      <arg name="image" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="GuestRequest">
      <arg name="message" type="s" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <method name="Remove"><arg type="s" direction="out"/></method>
    <method name="UsbDevices"><arg type="s" direction="out"/></method>
    <method name="SetUsbDevice">
      <arg name="port" type="s" direction="in"/>
      <arg name="use" type="b" direction="in"/>
      <arg type="s" direction="out"/>
    </method>
    <signal name="Changed"/>
    <signal name="WindowsChanged"><arg name="windows" type="s"/></signal>
    <signal name="UsbChanged"/>
    <signal name="WakeStage"><arg name="info" type="s"/></signal>
  </interface>
</node>
"""

LAUNCH_HOLD = "launch"
# An installer Wild OS started is still at work in Windows, perhaps with no
# window on screen (an online installer fetching the rest, the moment
# between its stages): Windows is not paused, saved or shut down under it.
# The agent renews it while the installer runs; a hold it stops renewing
# ends by itself.
INSTALLER_HOLD = "installer"
INSTALLER_HOLD_MAX = 120
# The whole Windows desktop is open (Settings' Windows desktop). Its own
# taskbar and desktop are not app windows, so with nothing else open
# Windows used to be paused under it a minute after it opened: Start and
# everything else stopped answering, and the next clicks went unanswered
# until the connection gave up and the desktop vanished (#304). The agent
# renews it while the desktop is open; one it stops renewing ends by
# itself.
DESKTOP_HOLD = "desktop"
DESKTOP_HOLD_MAX = 300
# A product key going in: Windows has to stay running until it is done.
LICENCE_HOLD = "licence"
# How long to wait before trying again to restart Windows for a new memory
# limit when the last try didn't finish.
MEMORY_RETRY = 600
PRESTART_HOLD = "prestart"
# How long Windows started ahead of time stays up for the agent to sign in
# to it (measured: about 6 seconds just after a boot).
PRESTART_SIGN_IN_SECONDS = 45
# From the moment Windows runs until wild-guest's first window list, the
# window count is unknown, not zero: an app may well be open.
WINDOW_LIST_HOLD = "window list"
# A wild-guest that never reports must not keep Windows awake for good.
WINDOW_LIST_WAIT = 600
# Resume, Start, Restart and Shut down from the taskbar's panel, and keep
# (saved to disk as Wild OS shuts down, signs out or restarts, board 9.9).
POWER_HOLD = "power"
POWER_ACTIONS = ("resume", "start", "restart", "shutdown", "keep")
# How long a clean Windows shutdown may take before Windows is switched
# off instead, which is reported.
SHUTDOWN_WAIT = 90
# The share of logind's InhibitDelayMaxSec (60 s, data/logind) that saving
# or shutting Windows down may use when the PC itself shuts down.
PC_SHUTDOWN_BUDGET = 50
# Windows is saved rather than shut down as the PC shuts down, so it only
# restarts when restart_windows does it: on mains, with no app open, once
# an update waits for a restart or a week after the last one. Asked at
# most this often, as asking takes a few seconds of the guest agent.
UPDATE_CHECK_EVERY = 3600
UPDATE_RESTART_DAYS = 7
# A restart that installs updates can take a while to shut down.
UPDATE_RESTART_WAIT = 900
# log_boot_times: a minute after a cold start, once it has settled.
BOOT_TIMES_AFTER = 60
BOOT_TIMES_SCRIPT = r"""$boot = (Get-CimInstance Win32_OperatingSystem).LastBootUpTime
function Since($pid_) { if ($pid_) { try { [math]::Round(((Get-Process -Id $pid_).StartTime - $boot).TotalSeconds, 1) } catch { '?' } } else { 'off' } }
$ts = (Get-CimInstance Win32_Service -Filter "Name='TermService'")
$qga = (Get-CimInstance Win32_Service -Filter "Name='QEMU-GA'")
$console = @(Get-Process explorer -ErrorAction SilentlyContinue | Where-Object SessionId -ne 0 | Sort-Object StartTime | Select-Object -First 1)
$c = if ($console) { [math]::Round(($console[0].StartTime - $boot).TotalSeconds, 1) } else { 'none' }
"TermService $(Since $ts.ProcessId) ($($ts.StartMode)), guest agent $(Since $qga.ProcessId), first desktop $c"
"""
NEEDS_RESTART_SCRIPT = (
    r"$p = (Test-Path 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\WindowsUpdate\Auto Update\RebootRequired') -or "
    r"(Test-Path 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Component Based Servicing\RebootPending'); "
    r"$d = [int][math]::Floor(((Get-Date) - (Get-CimInstance Win32_OperatingSystem).LastBootUpTime).TotalDays); "
    r'"$p $d"')
# Removing Windows mode needs an administrator every time.
REMOVE_ACTION = "org.wildos.winmode.remove"
# What a removal keeps of the service's own state: choices about this PC
# rather than about the Windows that was on it.
KEPT_ON_REMOVE = ("file_sharing",)


def log(*parts):
    print(*parts, file=sys.stderr, flush=True)


def keep_start_choice(state):
    """Before Start Windows was its own choice, Save to disk and Shut down
    never started Windows ahead of time. They keep that, written down, so
    a later change to what happens when no app is open leaves it be."""
    if "start_windows" not in state and state.get("when_idle") in ("save", "shutdown"):
        state["start_windows"] = "app"


def end_program_script(pid, image):
    """PowerShell that ends process `pid` if it is still `image` in a
    person's session; None for anything that cannot be named safely."""
    try:
        pid = int(pid)
    except (TypeError, ValueError):
        return None
    if pid <= 4 or not image or len(image) > 260 or any(ch < " " for ch in image):
        return None
    # PowerShell takes the curly single quotes as quotes too.
    quoted = image
    for q in ("'", "‘", "’", "‚", "‛"):
        quoted = quoted.replace(q, q + q)
    return (f"$p = Get-Process -Id {pid} -ErrorAction SilentlyContinue; "
            f"if ($p -and $p.SessionId -ne 0 -and $p.Path -ieq '{quoted}') "
            f"{{ Stop-Process -Id {pid} -Force; 'ended' }} else {{ 'not running' }}")


def app_problems_script(since_ms):
    """PowerShell listing the Windows programs that stopped responding (event
    1002) or crashed (1000) since `since_ms` (Unix ms), one per line:
    ms|id|program|module, oldest first. Windows keeps the why there, and a
    problem report only sees Wild OS's own log."""
    since_ms = max(0, int(since_ms))
    return ("$since = [DateTimeOffset]::FromUnixTimeMilliseconds(%d).UtcDateTime.ToLocalTime(); "
            "Get-WinEvent -FilterHashtable @{LogName='Application'; Id=1000,1002; StartTime=$since} "
            "-MaxEvents 20 -ErrorAction SilentlyContinue | Sort-Object TimeCreated | ForEach-Object { "
            "$v = $_.Properties | ForEach-Object { [string]$_.Value }; "
            "$mod = if ($_.Id -eq 1000) { $v[3] } else { '' }; "
            "'{0}|{1}|{2}|{3}' -f ([DateTimeOffset]$_.TimeCreated).ToUnixTimeMilliseconds(), $_.Id, $v[0], $mod }" % since_ms)


def app_problem_lines(out):
    """(latest ms, log lines) from app_problems_script's output."""
    latest, lines = 0, []
    for row in out.splitlines():
        parts = row.strip().split("|")
        if len(parts) != 4 or not parts[0].isdigit():
            continue
        ms, event, program, module = int(parts[0]), parts[1], parts[2], parts[3]
        latest = max(latest, ms)
        at = time.strftime("%H:%M:%S", time.localtime(ms / 1000))
        if event == "1002":
            lines.append(f"Windows: {program} stopped responding at {at} and was ended")
        else:
            lines.append(f"Windows: {program} crashed at {at}" + (f" in {module}" if module else ""))
    return latest, lines


def random_password():
    # The old builder's alphabet, without look-alike characters, and a fixed
    # tail that meets Windows' complexity rule.
    alphabet = "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789"
    return "".join(secrets.choice(alphabet) for _ in range(24)) + "a7Q"


def app_windows(windows):
    """The windows that count as a Windows app being open: visible and not
    a tool window. Owned windows (dialogs) count too, since a dialog left
    open is still work in progress."""
    return [w for w in windows if isinstance(w, dict) and w.get("visible", True) and not w.get("tool")]


def has_virtiofs(xml):
    """Whether a domain definition carries a virtiofs shared folder."""
    return bool(re.search(r"<filesystem\b[^>]*>(?:(?!</filesystem>).)*<driver\b[^>]*type=['\"]virtiofs['\"]", xml, re.S))


def drop_virtiofs(xml):
    """The definition without its virtiofs shared folders, and without the
    shared memory backing that only virtiofs needed (it kept Windows'
    memory from going back to Wild OS)."""
    xml = re.sub(r"\s*<filesystem\b(?:(?!</filesystem>).)*<driver\b[^>]*type=['\"]virtiofs['\"](?:(?!</filesystem>).)*</filesystem>",
                 "", xml, flags=re.S)
    return re.sub(r"\s*<memoryBacking>(?:(?!</memoryBacking>).)*<access mode=['\"]shared['\"]/>(?:(?!</memoryBacking>).)*</memoryBacking>",
                  "", xml, flags=re.S)


# Windows' own word on activation (check_activation): its licence status
# (1 is activated) and the last five characters of its key.
ACTIVATION_SCRIPT = r"""$p = Get-CimInstance SoftwareLicensingProduct -Filter "ApplicationId='55c92734-d682-4d71-983e-d6ec3f16059f' and PartialProductKey is not null" | Select-Object -First 1
if ($p) { "{0} {1}" -f $p.LicenseStatus, $p.PartialProductKey }
"""
# sign_out_console: waits for the account's start-up sign-in on Windows' own
# screen and signs it out. A desktop session is told by its shell processes,
# which reads the same in every Windows language. When the sign-in screen
# has stayed up for 10 s with no session, Windows isn't signing in by itself
# (a second account, say) and there is nothing to wait for.
CONSOLE_SIGN_OUT = r"""$deadline = (Get-Date).AddSeconds(45)
$screen = $null
while ((Get-Date) -lt $deadline) {
    $mine = @(Get-Process explorer, sihost, userinit -IncludeUserName -ErrorAction SilentlyContinue |
        Where-Object { $_.SessionId -ne 0 -and ($_.UserName -split '\\')[-1] -eq '@ACCOUNT@' })
    if ($mine) {
        $ids = @($mine | ForEach-Object SessionId | Sort-Object -Unique)
        foreach ($id in $ids) { & logoff.exe $id }
        $gone = (Get-Date).AddSeconds(20)
        while ((Get-Date) -lt $gone -and @(Get-Process -IncludeUserName -ErrorAction SilentlyContinue |
               Where-Object { $ids -contains $_.SessionId -and ($_.UserName -split '\\')[-1] -eq '@ACCOUNT@' }).Count) {
            Start-Sleep -Milliseconds 300
        }
        "signed out session $($ids -join ', ')"
        exit 0
    }
    if (Get-Process LogonUI -ErrorAction SilentlyContinue) {
        if (-not $screen) { $screen = Get-Date }
        elseif (((Get-Date) - $screen).TotalSeconds -ge 10) { 'no sign-in by itself'; exit 0 }
    } else { $screen = $null }
    Start-Sleep -Milliseconds 300
}
'none within 45 s'
"""
NOT_ACTIVATED_CHECK_EVERY = 600
ACTIVATED_CHECK_EVERY = 6 * 3600
# Windows mode's own addition to the start-up line (prepare_graphics), sorting
# after Standard's 40_wildos.cfg.
GPU_BOOT_FILE = "/etc/default/grub.d/91_wildos_winmode_graphics.cfg"
GPU_BOOT_TEXT = """# Written by Wild OS Windows mode: the IOMMU covers the built-in graphics,
# so Windows can have a share of them. Setting Windows mode's graphics to
# off ("wildos-winmode graphics off") takes this away again.
GRUB_CMDLINE_LINUX="$(printf '%s\\n' "$GRUB_CMDLINE_LINUX" | sed 's/intel_iommu=on,igfx_off/intel_iommu=on/g')"
"""
# And its driver choice: Intel graphics that can only make slices on xe,
# where i915 runs it by default (driver_for).
GPU_DRIVER_FILE = "/etc/modprobe.d/91-wildos-winmode-xe.conf"
GPU_DRIVER_HEAD = """# Written by Wild OS Windows mode: this Intel graphics runs on the xe
# driver, which can share a slice of it with Windows. Setting Windows mode's
# graphics to anything else takes this away again.
"""
# Microsoft 365 installing after setup keeps Windows running (watch_office),
# for at most this long.
OFFICE_HOLD = "office"
OFFICE_LIMIT = 5400
# Windows' processor share while it boots ahead of time (the default is 100).
BACKGROUND_CPU_WEIGHT = 20
# And at most this much processor in all while doing so.
BACKGROUND_CORES = 2
# Windows' share of memory follows what it uses (trim_memory), in KiB. An
# idle Windows uses 1.2 to 1.5 GB; measured on Debian 13's libvirt, it barely
# pages at what it uses plus 512 MB, and every MB the balloon takes comes
# back to Wild OS. The old 1.5 GB headroom and 3 GB floor held about 1 GB
# more than that for nothing.
TRIM_HEADROOM_KIB = 512 * 1024
# But "uses" leaves out Windows' file cache, which is where the programs it
# has opened before live, so trimming to it made every launch read Word back
# in from disk. Windows keeps everything while the host would still have
# plenty available afterwards (lifecycle.memory_plenty).
TRIM_FLOOR_KIB = 1536 * 1024
TRIM_STEP_KIB = 256 * 1024
TRIM_AFTER = 60
# How long a pause or save waits for the balloon to reach its last trim:
# the less Windows holds, the less a save writes and a restore reads.
TRIM_SETTLE = 15
# Windows' own memory figures for status (read_windows_memory): read at most
# this often, as Task Manager and the taskbar panel ask every second and each
# read starts a virsh. The balloon driver reports every STATS_PERIOD s, as
# domain.xml.in asks.
MEMORY_READ_EVERY = 5
STATS_PERIOD = 10
# A move in what Windows uses this big tells Settings, which only refreshes
# when the service says something changed.
MEMORY_ANNOUNCE_KIB = 256 * 1024
# Guest scripts brought up to date in an existing Windows when wild-guest
# connects (guest_upkeep), in this order, each by the $version line inside it.
UPKEEP_SCRIPTS = ("prompts", "speed", "gpu-driver", "opengl", "tune", "guide")
TUNE_DIR = r"C:\Program Files\Wild OS"


class Service:
    def __init__(self, bus):
        self.bus = bus
        self.cfg = config.load()
        self.domain = self.cfg["domain"]
        saved = config.read_json(config.state_file(), {}) or {}
        self.state = saved if isinstance(saved, dict) else {}
        self.state.setdefault("when_idle", self.cfg["when_idle"])
        keep_start_choice(self.state)
        self.memory = virsh.defined_memory(self.domain)
        self.last_wake = 0.0
        self.life = lifecycle.Lifecycle(self.cfg["idle_seconds"])
        self.windows = {}
        self.error = None
        self.busy_action = None
        # A save to disk under way, which winmoded's own stop waits for.
        self.saving = False
        # The live Windows still carries the old virtiofs share (save_ok).
        self.old_share = False
        # logind's delay lock (hold_shutdown) and whether the PC is on its
        # way down.
        self.inhibitor = None
        self.pc_shutting_down = False
        self.memory_tried = -MEMORY_RETRY
        self.update_checked = -UPDATE_CHECK_EVERY
        self.guest_update_tried = -3600.0
        self.idle_timer = None
        self.installer_timer = None
        self.desktop_timer = None
        self.window_list_timer = None
        self.upkeep_running = False
        self.office_checking = False
        # Unknown at first (a boot ahead of time may have been under way when
        # this service restarted), so the first wake sets it.
        self.cpu_weight_full = False
        self.trimming = False
        self.graphics_reading = False
        # What Windows itself uses, in KiB (virsh.windows_in_use), for status.
        self.windows_used = None
        self.windows_used_announced = None
        # The memory the running Windows started with, in bytes: a new limit
        # from Settings only applies at its next start.
        self.windows_total = None
        self.memory_reading = False
        self.memory_read_at = -MEMORY_READ_EVERY
        self.stats_period_asked = False
        self.auth_cache = {}
        # Taken from the main loop (claim) and from wake's worker thread.
        self.bind_lock = threading.Lock()
        self.link = guestlink.GuestLink(self.guest_event, self.guest_state)
        self.usb = usb.UsbManager(self)
        self.internet = reach.InternetAccess(self, log)
        self.export = dbusutil.Exported(bus, config.OBJECT_PATH, XML, config.HOST_INTERFACE, {
            "Status": (self.m_status, "s", False),
            "Wake": (self.m_wake, "s", True),
            "WakeLaunch": (self.m_wake_launch, "s", True),
            "Prestart": (self.m_prestart, "s", True),
            "Idle": (self.m_idle, "s", True),
            "Power": (self.m_power, "s", True),
            "Documents": (self.m_documents, "s", True),
            "Launch": (self.m_launch, "s", True),
            "Windows": (self.m_windows, "s", True),
            "Window": (self.m_window, "s", True),
            "Apps": (self.m_apps, "s", True),
            "ProgramIcon": (self.m_program_icon, "s", True),
            "Uninstall": (self.m_uninstall, "s", True),
            "SetTheme": (self.m_set_theme, "s", True),
            "SetOption": (self.m_set_option, "s", True),
            "InternetAccess": (self.m_internet_access, "s", True),
            "SetWarm": (self.m_set_warm, "s", True),
            "ConnectionChanged": (self.m_connection, None, True),
            "KeepRunning": (self.m_keep_running, None, True),
            "DesktopOpen": (self.m_desktop_open, None, True),
            "Credentials": (self.m_credentials, "s", True),
            "InstallGuestHelper": (self.m_install_guest, "s", True),
            "GuestRequest": (self.m_guest_request, "s", True),
            "EndProgram": (self.m_end_program, "s", True),
            "SetupStart": (self.m_setup_start, "s", True),
            "SetupControl": (self.m_setup_control, "s", True),
            "Firmware": (self.m_firmware, "s", True),
            "SetProductKey": (self.m_set_product_key, "s", True),
            "ActivationStart": (self.m_activation_start, "s", True),
            "ActivationCheck": (self.m_activation_check, "s", True),
            "ActivationEnd": (self.m_activation_end, "s", True),
            "Remove": (self.m_remove, "s", True),
            "UsbDevices": (self.usb.m_devices, "s", True),
            "SetUsbDevice": (self.usb.m_set, "s", True),
        }, authorize=self.authorize)
        self.power = hostinfo.Power(bus, self.host_changed)
        self.pressure = hostinfo.PressureWatch(self.host_changed)
        virsh.started.append(self.libvirt_started)
        self.watch_libvirt()
        if virsh.state(self.domain) != "":
            ok, why = firewall.apply(self.cfg, self.state.get("file_sharing", False))
            if not ok:
                log("firewall:", why)
        self.setup = setup.Setup(self)
        self.activation = activation.Activation(self, random_password)
        self.refresh()
        self.setup_changed()
        self.setup.resume_after_restart()
        self.usb.start()
        GLib.timeout_add_seconds(30, self.slow_check)
        bus.signal_subscribe("org.freedesktop.login1", "org.freedesktop.login1.Manager", "PrepareForShutdown",
                             "/org/freedesktop/login1", None, Gio.DBusSignalFlags.NONE, self.preparing_shutdown)

    def preparing_shutdown(self, conn, sender, path, iface, signal, params):
        self.pc_shutting_down = bool(params.unpack()[0])
        if self.pc_shutting_down:
            def work():
                try:
                    self.shut_down_windows()
                finally:
                    GLib.idle_add(lambda: (self.hold_shutdown(False), False)[1])
            threading.Thread(target=work, name="shutdown", daemon=True).start()
        else:
            # Shutting down was called off: held again while Windows runs,
            # and a setup the shutdown stopped carries on.
            self.refresh()
            self.setup.shutdown_called_off()

    def hold_shutdown(self, on):
        """logind's delay lock while Windows runs: the PC's shutdown waits
        for Windows to be saved or shut down (up to InhibitDelayMaxSec, 60 s
        with Wild OS's logind drop-in) instead of libvirt-guests switching
        it off part way through a save."""
        if on and self.inhibitor is None and not self.pc_shutting_down:
            try:
                reply, fds = self.bus.call_with_unix_fd_list_sync(
                    "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "Inhibit",
                    GLib.Variant("(ssss)", ("shutdown", "Windows mode", "Keeping Windows apps' work", "delay")),
                    GLib.VariantType("(h)"), Gio.DBusCallFlags.NONE, 5000, None, None)
                self.inhibitor = fds.get(reply.unpack()[0])
            except GLib.Error as e:
                log("couldn't hold the PC's shutdown for Windows:", e.message)
        elif not on and self.inhibitor is not None:
            os.close(self.inhibitor)
            self.inhibitor = None

    def shut_down_windows(self):
        """The PC is shutting down, restarting or updating. With Windows apps
        open the person was asked as the session ended (board 9.9, the
        agent), unless the PC was shut down some other way, so the safe
        choice is taken here: Windows saved to disk as it is, and the next
        sign-in reopens it. With nothing open it is saved to disk too, so
        the first app after the PC starts again loads it back in seconds
        instead of waiting a minute or two for Windows to boot (measured on
        an XPS 13: 104 s). Windows still restarts for its updates, in the
        background (restart_windows). It shuts down cleanly only when a new
        memory limit or a fresh sign-in needs it. A save or shutdown the
        person chose is let finish first. A setup in progress stops and
        saves Windows itself (Setup.pc_shutting_down), within the same time,
        and carries on after the restart."""
        if self.state.get("existing"):
            # The person's own Windows is never saved (save_ok): its
            # partition may be changed by Wild OS or by that Windows started
            # on its own before the save came back. Shut down, setup or not;
            # setup carries on from Windows' next start.
            log("the PC is shutting down: shutting Windows down")
            self.stop_windows(PC_SHUTDOWN_BUDGET)
            return
        if self.setup.thread and self.setup.thread.is_alive():
            self.setup.pc_shutting_down(PC_SHUTDOWN_BUDGET)
            return
        deadline = time.monotonic() + PC_SHUTDOWN_BUDGET
        while (self.busy_action or self.saving) and time.monotonic() < deadline:
            time.sleep(0.2)
        state = virsh.state(self.domain)
        if state not in ("running", "paused"):
            return
        if self.all_windows() and self.save_ok():
            log("the PC is shutting down with Windows apps open: saving Windows to disk so nothing is lost")
            try:
                self.do_save()
                self.state["kept"] = {"at": int(time.time())}
                self.save_state()
                return
            except virsh.VirshError as e:
                log("saving Windows as the PC shuts down:", e)
        elif self.save_ok() and not self.restart_wanted():
            log("the PC is shutting down: saving Windows to disk, so its first app afterwards is quick")
            try:
                self.do_save()
                return
            except virsh.VirshError as e:
                log("saving Windows as the PC shuts down:", e)
        log("the PC is shutting down: shutting Windows down")
        self.stop_windows(max(5, deadline - time.monotonic()))

    def stop_windows(self, wait=SHUTDOWN_WAIT):
        """Shuts Windows down cleanly, as its own Shut down would: through the
        guest agent, which closes apps without asking (Wild OS asked first),
        or the power button when the agent can't be reached. A saved
        Windows is loaded back first, so it shuts down properly rather than
        losing the save as a power cut would. Switched off if it hasn't
        finished in `wait` seconds; returns True then, so it can be said."""
        st = virsh.state(self.domain)
        if st in ("", "shut off"):
            return False
        if st == "saved":
            self.wake()
        elif st == "paused":
            virsh.resume(self.domain)
        deadline = time.monotonic() + wait
        try:
            # libvirt answers only once Windows has switched itself off, so
            # running out of time here means Windows is still shutting down.
            virsh.run("shutdown", self.domain, "--mode", "agent", timeout=max(5, int(wait)))
        except virsh.VirshError as e:
            if "took longer" not in str(e) and virsh.state(self.domain) == "running":
                log("shutting Windows down through its agent:", e)
                virsh.run("shutdown", self.domain, "--mode", "acpi", check=False, timeout=20)
        while time.monotonic() < deadline:
            if virsh.state(self.domain) in ("shut off", ""):
                return False
            time.sleep(0.5)
        log(f"Windows didn't shut down in {round(wait)} s: switching it off")
        virsh.run("destroy", self.domain, check=False, timeout=15)
        return True

    def save_state(self):
        try:
            config.write_json(config.state_file(), self.state, 0o600)
        except OSError as e:
            log("state:", e)

    def changed(self):
        self.export.emit("Changed")

    def notify(self):
        """From the setup worker's thread: setup's progress changed."""
        GLib.idle_add(self.setup_changed)

    def setup_changed(self):
        # Windows is never paused or saved while it is being set up.
        running = bool((self.state.get("setup") or {}).get("running"))
        self.life.hold(time.monotonic(), "setup", running)
        self.schedule_idle()
        self.changed()
        return False

    def new_guest_password(self):
        """The Windows account's first password, for the answer file. Nobody
        keeps it: the person's agent sets a new one through the guest agent
        the first time it connects (Credentials) and keeps that one."""
        return random_password()

    # Authorisation: root always; anyone else through polkit, which lets
    # the active local user in without a password.
    def authorize(self, sender, reply):
        cached = self.auth_cache.get(sender)
        if cached and cached[1] > time.monotonic():
            reply(cached[0])
            return

        def got_uid(conn, res):
            try:
                uid = conn.call_finish(res).unpack()[0]
            except GLib.Error:
                reply(False)
                return
            if uid == 0:
                self.auth_cache[sender] = (True, time.monotonic() + 60)
                reply(True)
                return
            subject = ("system-bus-name", {"name": GLib.Variant("s", sender)})
            self.bus.call("org.freedesktop.PolicyKit1", "/org/freedesktop/PolicyKit1/Authority",
                          "org.freedesktop.PolicyKit1.Authority", "CheckAuthorization",
                          GLib.Variant("((sa{sv})sa{ss}us)", (subject, config.POLKIT_ACTION, {}, 1, "")),
                          GLib.VariantType("((bba{ss}))"), Gio.DBusCallFlags.NONE, 60000, None, got_polkit)

        asked = time.monotonic()

        def got_polkit(conn, res):
            try:
                ok = bool(conn.call_finish(res).unpack()[0][0])
            except GLib.Error as e:
                log("polkit:", e.message)
                ok = False
            # A launch's Wake waits for this once a minute; said when slow,
            # as one cause of the unexplained seconds before a connection.
            took = time.monotonic() - asked
            if took > 0.5:
                log(f"polkit took {took:.2f} s to answer")
            self.auth_cache[sender] = (ok, time.monotonic() + 60)
            reply(ok)

        self.bus.call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetConnectionUnixUser",
                      GLib.Variant("(s)", (sender,)), GLib.VariantType("(u)"), Gio.DBusCallFlags.NONE, 5000, None, got_uid)

    def sender_uid(self, sender):
        try:
            return self.bus.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                      "GetConnectionUnixUser", GLib.Variant("(s)", (sender,)), GLib.VariantType("(u)"),
                                      Gio.DBusCallFlags.NONE, 5000, None).unpack()[0]
        except GLib.Error:
            return None

    # One person's Windows mode. Windows Pro gives its account one remote
    # session and a new connection takes it over, and the shared drive holds
    # one person's folders, so the first person to use it owns it. Root (the
    # command line, setup) is let through.
    def claim(self, sender):
        """None if the caller may use Windows mode, else why not."""
        uid = self.sender_uid(sender)
        if uid is None:
            return "Windows mode couldn't tell who is asking."
        if uid == 0:
            return None
        owner = self.state.get("owner_uid")
        if owner is None:
            # Nothing to own until Windows mode is set up.
            if virsh.state(self.domain) == "":
                return None
            self.state["owner_uid"] = uid
            self.save_state()
            log(f"Windows mode now belongs to uid {uid}")
            return None
        if owner != uid:
            try:
                name = pwd.getpwuid(owner).pw_gecos.split(",")[0] or pwd.getpwuid(owner).pw_name
            except KeyError:
                name = "another account"
            return f"Windows mode on this PC is set up for {name}."
        return None

    def runtime_installed(self):
        """From setup's thread, once the virtual PC package is in: until then
        there was no virsh to watch."""
        GLib.idle_add(lambda: (self.events is None and self.watch_libvirt(), False)[1])

    def following_wanted(self, st):
        """Whether libvirt needs watching. While Windows is shut off or saved
        to disk, and not being set up, only Wild OS starts it again, through
        virsh.start (which says so), so the event stream's virsh process and
        the two virsh runs every 30 s are left out until then."""
        if st not in ("shut off", "saved"):
            return True
        return bool(self.setup.rec.get("running") or (self.setup.thread and self.setup.thread.is_alive()))

    def follow_libvirt(self, st):
        if self.following_wanted(st):
            if self.events is None:
                self.watch_libvirt()
        elif self.events is not None:
            events, self.events = self.events, None
            events.terminate()
            try:
                events.wait(5)
            except subprocess.TimeoutExpired:
                events.kill()

    def libvirt_started(self):
        """From virsh.start or virsh.resume, on any thread."""
        GLib.idle_add(lambda: (self.refresh(), False)[1])

    # What libvirt and logind say.
    def watch_libvirt(self):
        """virsh event streams lifecycle events, so state changes arrive as
        they happen with nothing polling."""
        try:
            # No --all: virsh refuses it alongside --event, so the watcher used
            # to exit at once and only launches and wakes ever saw a change.
            self.events = subprocess.Popen(["virsh", "-q", "-c", virsh.URI, "event", "--loop", "--event", "lifecycle"],
                                           stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        except OSError:
            self.events = None
            return
        os.set_blocking(self.events.stdout.fileno(), False)
        proc = self.events

        def readable(fd, cond):
            try:
                data = os.read(fd, 4096)
            except BlockingIOError:
                return True
            if not data:
                # Unless follow_libvirt ended it on purpose.
                if self.events is proc:
                    self.events = None
                    GLib.timeout_add_seconds(5, lambda: (self.events is None and self.watch_libvirt(), False)[1])
                return False
            self.refresh()
            return True

        GLib.io_add_watch(self.events.stdout.fileno(), GLib.PRIORITY_DEFAULT, GLib.IO_IN | GLib.IO_HUP, readable)

    def host_changed(self):
        since = self.state.get("since") or {}
        paused_for = time.time() - since["at"] if since.get("state") == "paused" and since.get("at") else None
        action = self.life.reconsider_paused(self.state["when_idle"], self.power.on_battery, *hostinfo.meminfo(),
                                             hostinfo.under_pressure(), paused_for, existing=bool(self.state.get("existing")))
        if (action == lifecycle.SHUTDOWN and not self.busy_action and not self.life.busy_reasons
                and time.monotonic() - self.memory_tried > MEMORY_RETRY):
            log("your own Windows is paused, and Wild OS is on battery or needs the memory: shutting it down")
            self.restart_for_memory("to give its memory back")
        # A wake or anything else holding Windows awake comes first.
        if action == lifecycle.SAVE and self.save_ok() and not self.busy_action and not self.life.busy_reasons:
            log("paused long enough, or the host needs the memory or is on battery: saving the paused guest to disk")
            self.run_idle(lifecycle.SAVE)
        # Under "Shut down Windows" a paused Windows (paused before the choice
        # was made, or by the taskbar's Pause) is shut down too: the idle
        # timer only counts while Windows runs, so nothing else would.
        if (self.state["when_idle"] == "shutdown" and self.life.vm_state == "paused" and not self.busy_action
                and not self.life.busy_reasons and (paused_for is None or paused_for >= lifecycle.SHUTDOWN_AFTER)
                and time.monotonic() - self.memory_tried > MEMORY_RETRY):
            log("paused, with Windows set to shut down when not in use: shutting it down")
            self.restart_for_memory("as chosen in Settings")

    def slow_check(self):
        """Every 30 s: the Automatic policy's inputs, the guest channel, and
        the window list, read afresh in case an update was lost (the guest
        drops what it cannot send while the channel reconnects)."""
        self.host_changed()
        if self.events is None and not self.following_wanted(self.life.vm_state):
            st = self.life.vm_state
        else:
            st = virsh.state(self.domain)
        self.watch_office(st)
        try:
            self.watch_graphics()
        except Exception as e:
            log("graphics for Windows: couldn't check the kernel's log:", repr(e))
        if st != self.life.vm_state and not self.busy_action:
            # A lifecycle event that never came.
            self.refresh()
        if self.restart_wanted() and not self.busy_action:
            if st == "shut off":
                # Off already: the next start takes the new limit.
                self.state["memory_pending"] = False
                self.state["restart_pending"] = False
                self.save_state()
                self.changed()
            elif st in ("paused", "saved") and time.monotonic() - self.memory_tried > MEMORY_RETRY:
                # A shutdown that timed out (Windows busy updating, say) is
                # tried again, as nothing else would bring it round.
                self.restart_for_memory()
        if st in ("running", "paused"):
            self.read_windows_memory(announce=True)
        if st == "running":
            self.trim_memory()
            self.resume_activation_cleanup()
            if not self.link.connected:
                self.connect_guest()
            else:
                self.link.request({"type": "windows"}, self.guest_event)
            self.internet.slow_check()
        return True

    def trim_memory(self):
        """Windows keeps the memory it was given even when it isn't using
        it (free page reporting only works with Linux guests), which left a
        16 GB PC with 8 GB tied up and the desktop in swap. So while no
        Windows app is open, every 30 s the balloon is set to what Windows
        uses plus headroom, and Windows goes into its pause holding only
        that, unless the host has plenty to spare (memory_plenty), when Windows
        keeps its file cache and its next app starts from memory. Never while an app is open: Windows only grows into what the
        balloon hands back, a step every 30 s, so whatever the limit, a
        trimmed Windows worked like a 4 GB PC. The first app window and
        every launch (wake) give it everything back."""
        if self.busy_action or self.life.busy() or time.monotonic() - self.last_wake < TRIM_AFTER or self.trimming:
            return
        # Three virsh calls, in a thread: on the main loop they held up a
        # launch's Wake or Credentials that arrived meanwhile (a running
        # Windows with no app open is exactly when this runs, and when a
        # launch over a new connection starts).
        self.trimming = True

        def work():
            if not self.life.busy():
                self.set_trim()

        def finished(result):
            self.trimming = False
            if isinstance(result, Exception):
                log("memory:", result)
        dbusutil.in_thread(work, done=finished)

    def set_trim(self):
        """Sets the balloon to what Windows uses plus headroom and returns
        that target in KiB, or None when Windows' figures are not in."""
        try:
            stats = virsh.memory_stats(self.domain)
        except virsh.VirshError:
            return None
        actual, usable = stats.get("actual"), stats.get("usable")
        ceiling = virsh.defined_memory(self.domain, inactive=False) // 1024
        if not actual or usable is None or not ceiling:
            return None
        used = actual - usable
        available, total = hostinfo.meminfo()
        after = available - (ceiling - actual) * 1024
        if lifecycle.memory_plenty(after, total) and not hostinfo.under_pressure():
            target = ceiling
        else:
            target = max(TRIM_FLOOR_KIB, min(ceiling, used + TRIM_HEADROOM_KIB))
        # Small moves cost more than they save; growing is never held back.
        if target < actual - TRIM_STEP_KIB or target > actual:
            try:
                virsh.set_memory(self.domain, target)
            except virsh.VirshError as e:
                log("memory:", e)
                return None
        return target

    def read_windows_memory(self, announce=False):
        """Reads what Windows itself uses, in a thread, at most every
        MEMORY_READ_EVERY s; status shows the last reading. A Windows whose
        balloon driver isn't reporting (a virtual PC defined without a stats
        period) is asked to, once. With announce, a big enough move since
        the last one announced emits Changed."""
        if self.memory_reading or time.monotonic() - self.memory_read_at < MEMORY_READ_EVERY:
            return
        self.memory_reading = True
        self.memory_read_at = time.monotonic()

        def work():
            if not self.windows_total:
                self.windows_total = virsh.defined_memory(self.domain, inactive=False) or None
            stats = virsh.memory_stats(self.domain)
            used = virsh.windows_in_use(stats)
            if used is None and stats.get("actual") and not self.stats_period_asked:
                self.stats_period_asked = True
                log("memory: Windows' balloon driver isn't reporting its figures, so it is asked to every",
                    STATS_PERIOD, "s")
                virsh.set_stats_period(self.domain, STATS_PERIOD)
            return used

        def finished(result):
            self.memory_reading = False
            if isinstance(result, Exception):
                log("memory: couldn't read what Windows uses:", result)
                return
            self.windows_used = result
            last = self.windows_used_announced
            if announce and result is not None and (last is None or abs(result - last) >= MEMORY_ANNOUNCE_KIB):
                self.windows_used_announced = result
                self.changed()
        dbusutil.in_thread(work, done=finished)

    def windows_memory(self, st):
        """{used_bytes, total_bytes}: what Windows uses out of the memory it
        was given, as Windows' own Task Manager shows it, or None when it is
        not running or its figures are not in yet."""
        if st not in ("running", "paused"):
            return None
        self.read_windows_memory()
        total = self.windows_total or self.memory
        if self.windows_used is None or not total:
            return None
        return {"used_bytes": min(self.windows_used * 1024, total), "total_bytes": total}

    def settle_trim(self):
        """Before a pause or a save: one last trim, then a few seconds for
        the balloon to get there. Gives up at once if an app is opened."""
        target = self.set_trim()
        if target is None:
            return
        deadline = time.monotonic() + TRIM_SETTLE
        while time.monotonic() < deadline and not self.life.busy():
            try:
                if virsh.memory_stats(self.domain).get("actual", 0) <= target + TRIM_STEP_KIB:
                    return
            except virsh.VirshError:
                return
            time.sleep(1)

    def watch_office(self, st):
        """Microsoft 365 installing after setup (setup.start_office): Windows
        is kept running until it is done, then Start entries are made again
        (the agent sees "office" go from installing). Checked every 30 s."""
        job = self.state.get("office_install")
        held = OFFICE_HOLD in self.life.busy_reasons
        if not job:
            if held:
                self.life.hold(time.monotonic(), OFFICE_HOLD, False)
                self.schedule_idle()
            return
        if not held:
            self.life.hold(time.monotonic(), OFFICE_HOLD, True)
        if st != "running" or self.office_checking:
            return
        self.office_checking = True

        def work():
            _, out, _ = qga.powershell(self.domain, f"Test-Path '{setup.WORD}'; "
                                       "(Get-Process setup -ErrorAction SilentlyContinue).Count", 30)
            return out.split()

        def finished(result):
            self.office_checking = False
            if isinstance(result, Exception) or not result:
                return
            installed, running = result[0] == "True", len(result) > 1 and result[1] != "0"
            late = time.time() - job.get("started", 0) > OFFICE_LIMIT
            if running and not late:
                return
            log("Microsoft 365", "installed" if installed else "didn't install" if not late else "took too long; stopped watching it")
            self.state.pop("office_install", None)
            self.state["office"] = "installed" if installed else "failed"
            self.save_state()
            self.life.hold(time.monotonic(), OFFICE_HOLD, False)
            self.schedule_idle()
            self.changed()

        dbusutil.in_thread(work, done=finished)

    def match_cpus(self):
        """Windows' processors, their pinning and its disk thread
        (cpus.plan), brought in line with the host at every cold start:
        turning hyper-threading on or off in Settings changes the host, and
        a Windows set up before pinning existed gets it here. A saved
        Windows keeps its shape until it next starts from scratch."""
        p = cpus.current_plan()
        try:
            xml = virsh.dumpxml(self.domain, inactive=True)
        except virsh.VirshError as e:
            log("processor count:", e)
            return
        shaped = cpus.safe_disk(cpus.shape_xml(xml, p))
        if shaped == xml:
            self.graphics_safely()
            return
        path = os.path.join(config.STATE_DIR, "domain.xml")
        with open(path, "w") as f:
            f.write(shaped)
        try:
            virsh.run("define", path)
        except virsh.VirshError as e:
            log("processor shape:", e)
            return
        log(f"Windows now gets {p['vcpus']} processor threads ({p['threads']} per core), "
            + (f"on host threads {p['pins']}" if p["pins"] else "unpinned"))
        self.graphics_safely()

    def graphics_safely(self):
        """prepare_graphics at a cold start, which must never keep Windows
        from starting: anything unexpected means no graphics device this
        time, and is logged."""
        try:
            self.prepare_graphics()
        except Exception as e:
            log("graphics for Windows: left out this time:", repr(e))
            self.state["gpu"] = {"route": "none", "devices": [], "why": f"something went wrong ({e})"}
            try:
                xml = virsh.dumpxml(self.domain, inactive=True)
                if gpu.held_devices(xml):
                    path = os.path.join(config.STATE_DIR, "domain.xml")
                    with open(path, "w") as f:
                        f.write(gpu.with_devices(xml, []))
                    virsh.run("define", path)
            except (OSError, virsh.VirshError) as e2:
                log("graphics for Windows:", e2)

    def prepare_graphics(self):
        """At every cold start: which graphics route Windows gets (gpu.choose
        from the person's setting, Automatic by default), the device made
        ready for it (a slice made, or the spare card taken from Wild OS's
        driver) and the definition carrying exactly that device. A device
        it held before and doesn't now goes back to Wild OS."""
        found = gpu.adapters()
        blocked = set(self.state.get("gpu_blocked") or {})
        route = gpu.choose(found, self.state.get("graphics"), hostinfo.meminfo()[1], gpu.iommu_on(),
                           gpu.igfx_translated(), blocked)
        self.boot_line_for(route)
        self.driver_for(route, found)
        hand, watch = [], []
        if route["route"] != "none" and not route["restart"]:
            try:
                if route["route"] == "slice":
                    gpu.make_slice(route["device"])
                hand, watch = gpu.handed(route, found)
                for dev in hand:
                    gpu.bind_vfio(dev)
            except (OSError, StopIteration) as e:
                log("graphics for Windows:", e)
                hand, watch = [], []
                route = dict(route, route="none", why=f"the device wouldn't get ready ({e})")
        before = (self.state.get("gpu") or {})
        for dev in before.get("devices") or []:
            if dev in hand:
                continue
            try:
                if before.get("route") == "slice":
                    gpu.remove_slices(before.get("parent") or dev)
                else:
                    gpu.release(dev)
            except OSError as e:
                log(f"giving {dev} back to Wild OS:", e)
        try:
            xml = virsh.dumpxml(self.domain, inactive=True)
            changed = gpu.with_devices(xml, hand)
            if gpu.held_devices(changed) != gpu.held_devices(xml):
                path = os.path.join(config.STATE_DIR, "domain.xml")
                with open(path, "w") as f:
                    f.write(changed)
                virsh.run("define", path)
        except virsh.VirshError as e:
            log("graphics for Windows:", e)
            hand, watch = [], []
        self.state["gpu"] = {"route": route["route"] if hand else "none", "devices": hand, "watch": watch,
                             "parent": route["device"] if route["route"] == "slice" else None,
                             "why": route["why"], "restart": route["restart"], "spare": route["spare"],
                             "watched_to": time.time()}
        self.save_state()
        log("graphics for Windows:", route["route"] if hand else "none", "-", route["why"]
            + (" (from the PC's next restart)" if route["restart"] else ""))

    def boot_line_for(self, route):
        """Intel's built-in graphics can only be sliced or handed over with
        the IOMMU covering it, which Standard leaves off for speed
        (igfx_off). A route that needs it puts it back from the PC's next
        restart; any other route takes that away again."""
        builtin = route["route"] in ("slice", "spare") and (route["device"] or "").startswith("0000:00:02.")
        want = builtin
        have = os.path.exists(GPU_BOOT_FILE)
        if want == have:
            return
        try:
            if want:
                with open(GPU_BOOT_FILE, "w") as f:
                    f.write(GPU_BOOT_TEXT)
            else:
                os.remove(GPU_BOOT_FILE)
            subprocess.run(["update-grub"], capture_output=True, timeout=300)
            log("graphics for Windows:", "the IOMMU covers the built-in graphics" if want else "built-in graphics back to Standard",
                "from the PC's next restart")
        except (OSError, subprocess.SubprocessError) as e:
            log("graphics for Windows: couldn't change the start-up line:", e)

    def driver_for(self, route, found):
        """A slice of Intel graphics that i915 runs needs xe instead, from
        the PC's next restart; kept while that slice is the route, taken
        away with any other."""
        try:
            with open(GPU_DRIVER_FILE) as f:
                have = f.read()
        except OSError:
            have = ""
        card = next((a for a in found if a["address"] == route.get("device")), None) if route["route"] == "slice" else None
        text = GPU_DRIVER_HEAD + gpu.xe_force(card["id"]) if card else ""
        want = text if card and ("driver" in (route.get("needs") or []) or have == text) else ""
        if want == have:
            return
        try:
            if want:
                with open(GPU_DRIVER_FILE, "w") as f:
                    f.write(want)
            else:
                os.remove(GPU_DRIVER_FILE)
            log("graphics for Windows:", f"{card['id']} runs on xe" if want else "Intel graphics back on its usual driver",
                "from the PC's next restart")
        except OSError as e:
            log("graphics for Windows: couldn't change the graphics driver:", e)
            return
        # A driver that shows the screens starts from the initramfs, which
        # carries modprobe.d with it.
        if any(a["id"].startswith("8086:") and (a["screens"] or a["boot"]) for a in found) and shutil.which("dracut"):
            threading.Thread(target=subprocess.run, args=(["dracut", "--force", "--regenerate-all"],),
                             kwargs={"capture_output": True, "timeout": 1800}, daemon=True).start()

    def watch_graphics(self):
        """Every 30 s while Windows holds a graphics device: the kernel's log
        since the last look, for the faults that froze a Tiger Lake laptop
        (gpu.FAULTS). One is enough: the device is never used for Windows
        again on this PC, and Windows restarts without it as soon as no
        Windows app is open."""
        held = self.state.get("gpu") or {}
        if not held.get("devices") or virsh.state(self.domain) not in ("running", "paused"):
            return
        if self.graphics_reading:
            return
        since = held.get("watched_to") or time.time()
        now = time.time()
        self.graphics_reading = True

        def work():
            try:
                return subprocess.run(["journalctl", "-k", "-o", "cat", "--no-pager", f"--since=@{int(since)}"],
                                      capture_output=True, text=True, timeout=20).stdout
            except (OSError, subprocess.SubprocessError):
                return None

        def finished(out):
            self.graphics_reading = False
            if isinstance(out, str):
                self.graphics_faults(held, out, now)
        # The kernel's log is read off the main loop, which answers launches.
        dbusutil.in_thread(work, done=finished)

    def graphics_faults(self, held, out, now):
        held["watched_to"] = now
        hits = gpu.faults(out, held.get("watch") or held["devices"])
        if not hits:
            return
        ids = {a["id"] for a in gpu.adapters() if a["address"] in (held.get("watch") or []) or a["address"] == held.get("parent")}
        blocked = dict(self.state.get("gpu_blocked") or {})
        for ident in ids or {"unknown"}:
            blocked[ident] = {"at": int(now), "why": hits[0][:300]}
        self.state["gpu_blocked"] = blocked
        self.state["restart_pending"] = True
        self.save_state()
        log("graphics for Windows: the device misbehaved, so Windows stops using it:", hits[0][:300])
        self.changed()

    def full_memory(self):
        """Everything Windows started with, back from the balloon. Not the
        definition's limit: a new one waiting for Windows' next start is
        more than libvirt lets the running Windows have, and asking for it
        gave nothing back at all."""
        limit = virsh.defined_memory(self.domain, inactive=False)
        if limit:
            try:
                virsh.set_memory(self.domain, limit // 1024)
            except virsh.VirshError as e:
                log("memory:", e)

    # State.
    def refresh(self):
        st = virsh.state(self.domain)
        prev = self.life.vm_state
        now = time.monotonic()
        self.life.update(now, vm_state=st)
        if st != prev:
            self.note_since(prev, st)
            if (st in ("running", "paused")) != (prev in ("running", "paused")):
                # Started or stopped: the last start's figures no longer apply.
                self.windows_used = self.windows_used_announced = self.windows_total = None
            if st in ("running", "paused") and prev not in ("running", "paused"):
                try:
                    self.old_share = has_virtiofs(virsh.dumpxml(self.domain))
                except virsh.VirshError:
                    self.old_share = False
        self.hold_shutdown(st in ("running", "paused"))
        if st == "running":
            if prev != "running":
                self.await_window_list(True)
            self.connect_guest()
        elif prev == "running" and st != "running":
            self.await_window_list(False)
            self.link.close()
            if st != "paused":
                self.set_windows({})
        if st not in ("running", "paused"):
            self.internet.stopped()
        self.schedule_idle()
        self.follow_libvirt(st)
        if st != prev:
            self.usb.vm_changed(st)
            self.changed()

    def note_since(self, prev, st):
        """When Windows went into the state it is in, for the panel's "Paused
        for 12 minutes" and "Shut down 2 hours ago". A service that has only
        just started cannot know, unless the state is still the one it
        recorded before (Windows shut down as the PC did, say)."""
        since = self.state.get("since") or {}
        if prev == "":
            if since.get("state") == st:
                return
            self.state["since"] = {"state": st, "at": None}
        else:
            self.state["since"] = {"state": st, "at": int(time.time())}
        # Work kept for the next sign-in is gone once Windows is anything
        # but saved: reopened, or shut down by hand.
        if st != "saved" and prev == "saved":
            self.state.pop("kept", None)
        self.save_state()

    def note_timing(self, result):
        """How long the last start from off and restore from disk took, to
        Remote Desktop answering: what the panel says the next one takes."""
        came_from = result.get("from") if isinstance(result, dict) else None
        key = {"stopped": "start", "shut off": "start", "saved": "restore"}.get(came_from)
        if key and isinstance(result.get("seconds"), (int, float)):
            self.state["timings"] = dict(self.state.get("timings") or {}, **{key: round(result["seconds"], 1)})

    def await_window_list(self, waiting):
        if self.window_list_timer:
            GLib.source_remove(self.window_list_timer)
            self.window_list_timer = None
        if waiting:
            def gave_up():
                self.window_list_timer = None
                log(f"wild-guest sent no window list in {WINDOW_LIST_WAIT} s; going by what is known")
                self.await_window_list(False)
                return False
            self.window_list_timer = GLib.timeout_add_seconds(WINDOW_LIST_WAIT, gave_up)
        self.life.hold(time.monotonic(), WINDOW_LIST_HOLD, waiting)
        self.schedule_idle()

    def connect_guest(self):
        if self.link.sock is not None:
            if not self.link.connected:
                self.link.request({"type": "hello"}, self.link._hello, timeout=5)
            return
        path = virsh.channel_path(self.domain, "org.wildos.guest.0")
        if path:
            self.link.connect(path)

    def guest_state(self, connected):
        log("wild-guest", "connected" if connected else "disconnected",
            (self.link.hello or {}).get("version", "") if connected else "")
        if connected:
            edition = (self.link.hello or {}).get("edition")
            if isinstance(edition, str) and edition != self.state.get("edition"):
                self.state["edition"] = edition[:40]
                self.save_state()
            theme = self.state.get("theme")
            if theme:
                self.link.send(dict(theme, type="theme"))
            warm = self.state.get("warm")
            if warm:
                self.link.send(dict(warm, type="warm"))
            self.link.request({"type": "windows"}, self.guest_event)
            self.resume_activation_cleanup()
            self.guest_upkeep()
            self.check_activation()
            self.internet.run()
        self.changed()

    def check_activation(self):
        """Whether Windows is activated, from Windows itself: setup records
        what it saw then, and someone activating later with a key of their
        own (or Microsoft's troubleshooter) left Settings saying "not
        activated" for good. Asked when wild-guest connects, at most every
        ten minutes while not activated and every six hours once it is."""
        lic = (self.state.get("setup") or {}).get("licence")
        if lic is None or self.state.get("setting_up"):
            return
        every = ACTIVATED_CHECK_EVERY if lic.get("activated") else NOT_ACTIVATED_CHECK_EVERY
        if time.time() - self.state.get("activation_checked", 0) < every:
            return
        self.state["activation_checked"] = time.time()

        def work():
            _, out, _ = qga.powershell(self.domain, ACTIVATION_SCRIPT, 60)
            return (out.strip().splitlines() or [""])[-1].split()

        def finished(result):
            if isinstance(result, Exception) or len(result) != 2 or not result[0].isdigit():
                return
            activated = result[0] == "1"
            setup_rec = dict(self.state.get("setup") or {})
            lic = dict(setup_rec.get("licence") or {})
            if lic.get("activated") == activated and (not activated or lic.get("last5") == result[1]):
                self.save_state()
                return
            lic["activated"] = activated
            if activated:
                if lic.get("last5") and lic["last5"] != result[1]:
                    # Activated with a key other than the one setup used:
                    # the person's own.
                    lic["source"] = "key"
                lic["last5"] = result[1]
                lic.pop("refused", None)
            setup_rec["licence"] = lic
            self.state["setup"] = setup_rec
            self.save_state()
            log("Windows is", "activated" if activated else "not activated", f"(key ending {result[1]})")
            self.changed()

        dbusutil.in_thread(work, done=finished)

    def guest_upkeep(self):
        """Guest scripts newer than the ones this Windows has had run in it
        when wild-guest connects, in the background, one after another.

        prompts.ps1 puts Windows' administrator prompts beside the app that
        asked, in every Windows mode (issue 92).

        tune.ps1 keeps Windows lean. Only a Windows that setup gave it to
        (state["tune"] set by Setup.finish) gets newer versions this way; a
        Windows set up before it existed is left as it is, because the
        clean-up removes apps and features its owner may already be using.

        guide.ps1 puts "Wild OS guide" on the Windows desktop (issue 290).

        A Windows set up before guest/opengl.ps1 existed (or whose setup
        could not download Mesa) gets it the first time wild-guest connects,
        in the background. Programs only see it from Windows' next sign-in:
        GALLIUM_DRIVER reaches new sign-ins only, and apps start from the
        session's own environment. Without it Mesa picks its Direct3D 12
        driver, which crashes MagicaVoxel just like OpenGL 1.1 did. The PC's
        next restart was meant to bring that sign-in, but this runs as
        Windows starts, so the download often finished after the session
        had signed in, and every app stayed on the old environment until
        the restart after that. Windows now shuts down cleanly the next
        time no Windows app is open, as for a new memory limit."""
        if self.state.get("setting_up") or self.upkeep_running:
            return
        for name in UPKEEP_SCRIPTS:
            if name == "tune" and not self.state.get("tune"):
                continue
            # Mesa's OpenGL would replace the graphics card's own for every
            # program, on the PC's own hardware too.
            if name == "opengl" and self.state.get("existing"):
                continue
            # The owner's own desktop and Edge stay as they had them.
            if name == "guide" and self.state.get("existing"):
                continue
            devices = (self.state.get("gpu") or {}).get("devices")
            if name == "gpu-driver" and not devices:
                continue
            try:
                with open(os.path.join(config.DATA, "guest", name + ".ps1"), encoding="utf-8") as f:
                    script = f.read()
            except OSError as e:
                log(f"{name}:", e)
                continue
            m = re.search(r"^\$version = '([^']+)'", script, re.M)
            # The graphics driver runs again for a different device.
            want = m.group(1) + ("@" + ",".join(devices) if name == "gpu-driver" else "") if m else None
            if want and self.state.get(name) != want:
                self.run_upkeep(name, script, want)
                return

    def run_upkeep(self, name, script, version):
        """One upkeep script, in the background. tune.ps1 has to stay inside
        Windows (its start-up task runs it at every boot), so it is copied
        in and run from there; opengl.ps1 runs once and is gone."""
        self.upkeep_running = True
        self.life.hold(time.monotonic(), "upkeep", True)

        def work():
            if name == "tune":
                # Setup copied tune.ps1 off its disc, and Windows marks files
                # from a disc read-only, so replacing it was refused (#491).
                qga.powershell(self.domain, f"New-Item -ItemType Directory -Force '{TUNE_DIR}' | Out-Null; "
                               f"Get-Item '{TUNE_DIR}\\tune.ps1' -ErrorAction SilentlyContinue | "
                               "ForEach-Object { $_.IsReadOnly = $false }", 60)
                qga.write_file(self.domain, TUNE_DIR + r"\tune.ps1", script.encode("utf-8"))
                # Removing Windows capabilities alone took ten minutes once.
                code, out, err = qga.powershell(self.domain, f"& '{TUNE_DIR}\\tune.ps1' -Install", 1800)
            else:
                code, out, err = qga.powershell(self.domain, script, 600)
            return code, out.strip(), err.strip()

        def finished(result):
            self.upkeep_running = False
            self.life.hold(time.monotonic(), "upkeep", False)
            self.schedule_idle()
            if isinstance(result, Exception) or result[0] != 0:
                # Tried again when wild-guest next connects.
                log(f"{name}: not done:", result if isinstance(result, Exception) else (result[1] + result[2])[-300:])
                return
            # The script's own last line; PowerShell's warnings go to the error
            # stream and must not be mistaken for it.
            last = result[1].splitlines()[-1] if result[1] else "done"
            log(f"{name}:", last, version)
            self.state[name] = version
            if name == "gpu-driver" and last.strip() == "installed":
                # Remote Desktop's hardware drawing reaches new sessions.
                self.state["restart_pending"] = True
            if name == "opengl" and last.strip() == "installed":
                self.state["restart_pending"] = True
                if virsh.state(self.domain) in ("paused", "saved") and not self.busy_action:
                    self.restart_for_memory()
            self.save_state()
            self.guest_upkeep()

        dbusutil.in_thread(work, done=finished)

    def guest_event(self, msg):
        t = msg.get("type")
        if t == "windows":
            session = msg.get("session")
            ws = msg.get("windows")
            if isinstance(ws, list):
                windows = dict(self.windows)
                if session is None:
                    windows = {}
                else:
                    windows[session] = ws
                self.set_windows(windows)
                if WINDOW_LIST_HOLD in self.life.busy_reasons:
                    self.await_window_list(False)
        elif t == "session" and msg.get("state") == "down":
            windows = dict(self.windows)
            windows.pop(msg.get("session"), None)
            self.set_windows(windows)

    def all_windows(self):
        return [w for ws in self.windows.values() for w in app_windows(ws)]

    def set_windows(self, windows):
        before = self.all_windows()
        self.windows = windows
        after = self.all_windows()
        self.life.update(time.monotonic(), windows=len(after))
        if after and not before:
            # An app opened from inside Windows (the Windows desktop, or a
            # program starting another) never went through wake.
            self.full_memory()
        self.internet.windows_open([w.get("image") for w in after])
        self.schedule_idle()
        if before != after:
            self.export.emit("WindowsChanged", "(s)", json.dumps(after))
            self.changed()

    def schedule_idle(self):
        if self.idle_timer:
            GLib.source_remove(self.idle_timer)
            self.idle_timer = None
        d = self.life.deadline()
        if d is None:
            return
        wait = max(0, d - time.monotonic())
        self.idle_timer = GLib.timeout_add(int(wait * 1000) + 50, self.idle_fired)

    def restart_wanted(self):
        """A new memory limit, or Windows' sign-in needing to start afresh
        (opengl), both waiting for a clean shutdown while no app is open."""
        return bool(self.state.get("memory_pending") or self.state.get("restart_pending"))

    def restart_for_memory(self, why="for its new memory limit or a fresh sign-in"):
        """Shuts Windows down cleanly so the next app starts it with the new
        memory limit, or a fresh sign-in. Only when no Windows app is open."""
        self.busy_action = "shutdown"
        self.memory_tried = time.monotonic()

        def work():
            st = virsh.state(self.domain)
            if st == "paused":
                virsh.resume(self.domain)
            elif st == "saved":
                # Loaded back first, so Windows shuts down properly rather
                # than losing the save as a power cut would.
                self.wake()
            elif st == "shut off":
                return True
            virsh.run("shutdown", self.domain)
            deadline = time.monotonic() + 180
            while time.monotonic() < deadline:
                if virsh.state(self.domain) == "shut off":
                    return True
                time.sleep(2)
            return False

        def finished(result):
            self.busy_action = None
            if result is True:
                self.state["memory_pending"] = False
                self.state["restart_pending"] = False
                log("Windows shut down", why)
            else:
                log("Windows didn't shut down", why + ":", result)
            self.save_state()
            self.refresh()

        dbusutil.in_thread(work, done=finished)

    def idle_fired(self):
        self.idle_timer = None
        if self.life.due(time.monotonic()) and not self.busy_action and self.restart_wanted():
            log(f"no Windows app open for {self.cfg['idle_seconds']} s: shutting down for the new memory limit or a fresh sign-in")
            self.restart_for_memory()
            return False
        if (self.life.due(time.monotonic()) and not self.busy_action and not self.upkeep_running
                and time.monotonic() - self.guest_update_tried >= 3600
                and virsh.state(self.domain) == "running" and self.guest_outdated()):
            log(f"no Windows app open for {self.cfg['idle_seconds']} s: updating wild-guest inside Windows first")
            self.update_guest()
            return False
        if self.life.due(time.monotonic()) and not self.busy_action:
            choose = lifecycle.existing_idle_action if self.state.get("existing") else lifecycle.idle_action
            action = choose(self.state["when_idle"], self.power.on_battery, *hostinfo.meminfo(), hostinfo.under_pressure())
            if action == lifecycle.SHUTDOWN:
                if virsh.state(self.domain) not in ("running", "paused"):
                    return False
                left = lifecycle.SHUTDOWN_AFTER - (time.monotonic() - self.life.idle_since)
                if left > 0:
                    self.idle_timer = GLib.timeout_add(int(left * 1000) + 50, self.idle_fired)
                    return False
                why = "as chosen in Settings" if self.state["when_idle"] == "shutdown" else "to give its memory back"
                log(f"no Windows app open for {lifecycle.SHUTDOWN_AFTER} s: shutting Windows down, {why}")
                self.restart_for_memory(why)
                return False
            log(f"no Windows app open for {self.cfg['idle_seconds']} s: {action}"
                + (" (your own Windows stays in memory, never on disk)" if self.state.get("existing") else ""))
            self.run_idle(action)
        return False

    def run_idle(self, action, done=None):
        # A Windows still carrying the old virtiofs share would not load
        # back from disk (that is what failed on real hardware), so until
        # its next cold start takes the share out it is paused instead.
        if action == lifecycle.SAVE and not self.save_ok():
            action = lifecycle.PAUSE
            if virsh.state(self.domain) == "paused":
                return
        self.busy_action = action
        # Said at once: the agent ends its connection as a save starts, or
        # the connection would reconnect to the restored Windows by itself
        # and Windows would start its first app again.
        self.changed()

        def work():
            t0 = time.monotonic()
            if (virsh.state(self.domain) == "running" and not self.power.on_battery
                    and time.monotonic() - self.update_checked >= UPDATE_CHECK_EVERY):
                self.update_checked = time.monotonic()
                why = self.windows_needs_restart()
                if why:
                    return ("restart", why)
            if virsh.state(self.domain) == "running":
                self.settle_trim()
            if action == lifecycle.PAUSE:
                virsh.suspend(self.domain)
            else:
                self.do_save()
            return time.monotonic() - t0

        def finished(result):
            self.busy_action = None
            if isinstance(result, tuple):
                self.restart_windows(result[1])
                if done:
                    done(result)
                return
            if isinstance(result, Exception):
                self.error = str(result)
                log(f"{action} failed:", result)
            else:
                self.error = None
                self.state["last"] = {"action": action, "seconds": round(result, 2), "at": int(time.time())}
                self.save_state()
            self.refresh()
            self.changed()
            if done:
                done(result)

        dbusutil.in_thread(work, done=finished)

    def windows_needs_restart(self):
        """Why Windows should restart now, or None: an update waiting for a
        restart, or UPDATE_RESTART_DAYS since the last one. Windows is
        saved rather than shut down as the PC shuts down, so without this
        it would never restart to finish its updates."""
        try:
            code, out, _ = qga.powershell(self.domain, NEEDS_RESTART_SCRIPT, 30)
            pending, days = out.strip().splitlines()[-1].split()
            days = int(days)
        except (virsh.VirshError, ValueError, IndexError, TimeoutError) as e:
            log("couldn't ask Windows whether it needs a restart:", e)
            return None
        if pending == "True":
            return "an update is waiting for a restart"
        if days >= UPDATE_RESTART_DAYS:
            return f"it last restarted {days} days ago"
        return None

    def restart_windows(self, why):
        """Restarts Windows while no app is open and the PC is on mains:
        a clean shutdown, which finishes installing any update, then a
        start in the background like the one at sign-in, so the next app
        still finds it ready. An app opened meanwhile waits for it, as it
        would for a start from off."""
        log(f"no Windows app open: restarting Windows in the background, as {why}")
        self.busy_action = "restart"
        # Not idle while it boots and signs in (see m_prestart).
        self.life.hold(time.monotonic(), PRESTART_HOLD, True)
        self.changed()

        def work():
            virsh.run("shutdown", self.domain, check=False)
            deadline = time.monotonic() + UPDATE_RESTART_WAIT
            while virsh.state(self.domain) != "shut off":
                if time.monotonic() > deadline:
                    raise RuntimeError("Windows didn't shut down to restart")
                time.sleep(2)
            try:
                return self.wake(background=True)
            finally:
                self.set_cpu_weight(100)

        def finished(result):
            self.busy_action = None
            if isinstance(result, Exception):
                log("restarting Windows:", result)
            else:
                log(f"Windows restarted in {result.get('seconds')} s")

            def release():
                self.life.hold(time.monotonic(), PRESTART_HOLD, False)
                self.schedule_idle()
                return False
            GLib.timeout_add_seconds(PRESTART_SIGN_IN_SECONDS, release)
            self.refresh()
            self.changed()

        dbusutil.in_thread(work, done=finished)

    def save_ok(self):
        """Whether Windows can go to disk now: set up, and not carrying the
        virtiofs share of Windows modes set up before 2026-11-08, which
        drop_old_share takes out at the next cold start."""
        return (virsh.state(self.domain) != "" and not self.old_share and not self.gpu_held()
                and not self.state.get("existing"))

    def gpu_status(self):
        """Graphics for Windows: what the running Windows has (prepare_graphics
        at its last cold start) and, as "next", what its next cold start
        would give it, so a change of setting, or an update, shows its
        answer at once."""
        held = self.state.get("gpu") or {}
        out = {k: v for k, v in held.items() if k in ("route", "devices", "why", "restart", "spare")}
        out.setdefault("route", "none")
        out.setdefault("devices", [])
        try:
            found = gpu.adapters()
            nxt = gpu.choose(found, self.state.get("graphics"), hostinfo.meminfo()[1], gpu.iommu_on(),
                             gpu.igfx_translated(), set(self.state.get("gpu_blocked") or {}))
            out["next"] = {k: nxt[k] for k in ("route", "device", "why", "restart", "needs")}
            out["spare"] = nxt["spare"]
            # Every choice with its state, and what Automatic would give.
            memory, iommu, igfx = hostinfo.meminfo()[1], gpu.iommu_on(), gpu.igfx_translated()
            blocked = set(self.state.get("gpu_blocked") or {})
            out["options"] = gpu.options(found, memory, iommu, igfx, blocked)
            auto = gpu.choose(found, {"mode": "auto"}, memory, iommu, igfx, blocked)
            out["auto"] = {k: auto[k] for k in ("route", "device", "restart")}
            # Automatic never hands over a whole device or switches drivers,
            # so where it gives nothing it names the choice that would work.
            # Bringing a built-in graphics that shows no screen under the
            # IOMMU costs Wild OS nothing.
            if auto["route"] == "none":
                ok = [o for o in out["options"] if o["status"] != "unavailable"]
                out["auto"]["suggest"] = (ok[0]["route"] + ":" + ok[0]["address"]) if ok else None
            # Settings and setup show devices by name, not PCI address.
            out["names"] = {a["address"]: gpu.name(a) for a in found}
        except Exception as e:
            out["next"] = {"route": "none", "device": None, "why": f"couldn't check ({e})", "restart": False, "needs": []}
        out["setting"] = self.state.get("graphics") or {"mode": "auto"}
        out["blocked"] = sorted(self.state.get("gpu_blocked") or {})
        return out

    def gpu_held(self):
        """Whether the Windows that is running holds a graphics device:
        its memory can't be written to disk then (the device's own state
        isn't in the save), so it pauses instead, and shuts down with the
        PC."""
        return bool((self.state.get("gpu") or {}).get("devices"))

    def do_save(self, timeout=300):
        """virsh managedsave. Windows is paused first, so the save writes its
        memory once instead of chasing pages it keeps changing, and nothing
        it does after the decision (an app saving, an update installing)
        is half done in the image. --running brings it back running.

        A shutdown that stops winmoded meanwhile waits for this (main())."""
        self.saving = True
        try:
            if virsh.state(self.domain) == "running":
                virsh.suspend(self.domain)
            self.usb.give_back_for_save()
            virsh.run("managedsave", self.domain, "--running", timeout=timeout)
        finally:
            self.saving = False

    def drop_old_share(self):
        """Takes the virtiofs shared folder out of the definition of a Windows
        set up before the folders moved to the RemoteApp connection. With it
        attached a save to disk would not load back. Only from switched
        off: the running Windows keeps the definition it started with."""
        try:
            xml = virsh.dumpxml(self.domain, inactive=True)
        except virsh.VirshError as e:
            log("old shared folder:", e)
            return
        if not has_virtiofs(xml):
            return
        path = os.path.join(config.STATE_DIR, "domain.xml")
        with open(path, "w") as f:
            f.write(drop_virtiofs(xml))
        virsh.run("define", path)
        self.old_share = False
        log("took the old virtiofs shared folder out of Windows; saving to disk works from now on")

    def match_identity(self):
        """Your own Windows sees this PC's firmware identity word for word,
        processor ID included, as setup now writes it; a Windows set up
        before that gets it at its next start. Apps that tie what they keep
        to the PC then find it in both places. Only from switched off."""
        try:
            xml = virsh.dumpxml(self.domain, inactive=True)
        except virsh.VirshError as e:
            log("the PC's identity for Windows:", e)
            return
        want = existing.identity_xml(xml, existing.smbios(), setup.xml_escape)
        if "<sysinfo type='smbios'>" not in xml or re.sub(r"\s+", "", want) == re.sub(r"\s+", "", xml):
            return
        path = os.path.join(config.STATE_DIR, "domain.xml")
        with open(path, "w") as f:
            f.write(want)
        virsh.run("define", path)
        log("Windows sees this PC's own serial numbers and processor ID now")

    def reopen_guest_channel(self):
        """After a restore the guest channel has a new host end, which
        wild-guest only notices when told (its service control code 128)."""
        try:
            qga.run(self.domain, r"C:\Windows\System32\sc.exe", ["control", "WildGuest", "128"], 10)
        except (virsh.VirshError, ValueError, KeyError, TimeoutError) as e:
            log("telling wild-guest to reopen its channel:", e)
        GLib.idle_add(lambda: (self.link.close(), self.connect_guest(), False)[2])

    def wait_rdp(self, seconds):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            try:
                with socket.create_connection((self.cfg["guest_address"], self.cfg["rdp_port"]), timeout=1):
                    return True
            except OSError:
                time.sleep(0.2)
        return False

    def log_boot_times(self):
        """Once, a minute after Windows started from off: when it booted,
        when Remote Desktop's service and the guest agent started, and when
        the console signed in, in seconds from the boot. Remote Desktop
        answers about 14 s after the guest agent on every cold start; this
        says where that goes before anything is changed for it."""
        if virsh.state(self.domain) != "running":
            return
        try:
            code, out, err = qga.powershell(self.domain, BOOT_TIMES_SCRIPT, 60)
            log("Windows' cold start, seconds from boot:", (out or err).strip()[-300:] or code)
        except (virsh.VirshError, TimeoutError, ValueError, KeyError) as e:
            log("Windows' cold start times:", e)

    def set_cpu_weight(self, weight):
        """Windows' share of the processor when it competes with the desktop
        (cgroup weight; 100 is everyone's default). Starting ahead of time
        it is also held to BACKGROUND_CORES of processor in all: a share
        only matters when the desktop is busy too, so an idle laptop let a
        background boot run every core flat out and the fans with it."""
        quota = -1 if weight >= 100 else BACKGROUND_CORES * 100000
        self.cpu_weight_full = weight >= 100
        virsh.run("schedinfo", self.domain, "--live", f"cpu_shares={weight}", "global_period=100000",
                  f"global_quota={quota}", check=False, timeout=10)

    def wake(self, background=False, progress=None):
        """_wake, and when it fails, the step it failed at goes with the
        error (its "stage"), for the launch's record (#237)."""
        where = ["checking"]
        try:
            return self._wake(background, progress, where)
        except Exception as e:
            try:
                e.wake_stage = where[0]
            except AttributeError:
                pass
            raise

    def _wake(self, background, progress, where):
        """Gets the guest running and ready for a RemoteApp connection:
        resume, restore or boot, then the clock, the guest agent and
        Remote Desktop (brief 5.6, Resume). In the background (started ahead
        of time) it boots with a small share of the processor, so the
        desktop that has just started is not slowed by it.

        progress(stage, seconds, came_from), from this thread, as each
        stage begins: the loading window says what is really happening
        while a cold start takes its minute, not only once it is over."""
        t0 = time.monotonic()
        self.last_wake = t0
        st = virsh.state(self.domain)
        came_from = {"running": "running", "paused": "paused", "saved": "saved", "shut off": "stopped"}.get(st, st)
        if st == "":
            raise RuntimeError("Windows mode isn't set up on this PC")

        def stage(name):
            if progress:
                try:
                    progress(name, round(time.monotonic() - t0, 2), came_from)
                except Exception as e:
                    log("wake stage:", e)
        if st != "running":
            stage("starting")
        if st == "saved" and self.state.get("existing"):
            # Never made by Windows mode for the person's own Windows: its
            # partition may have changed since, so it starts afresh.
            log("dropping a saved copy of Windows' memory: its partition may have changed since")
            virsh.run("managedsave-remove", self.domain, check=False)
            st = "shut off"
        if st == "paused":
            where[0] = "resuming"
            virsh.resume(self.domain)
        elif st in ("saved", "shut off"):
            where[0] = "preparing_start"
            firewall.apply(self.cfg, self.state.get("file_sharing", False))
            if self.state.get("existing"):
                # Wild OS lets go of Windows' partition first; Busy says what
                # is still using it.
                existing.attach(self.state["existing"])
            if st == "shut off":
                self.match_cpus()
                self.drop_old_share()
                if self.state.get("existing"):
                    self.match_identity()
            where[0] = "restoring" if st == "saved" else "starting"
            try:
                virsh.start(self.domain)
                if background:
                    self.set_cpu_weight(BACKGROUND_CPU_WEIGHT)
            except virsh.VirshError as e:
                if st != "saved":
                    raise
                # A save that will not load back must not keep Windows from
                # starting at all: it starts afresh, as after a power cut,
                # and only what was open in it is lost.
                log("the saved Windows would not load; starting it afresh:", e)
                virsh.run("managedsave-remove", self.domain, check=False)
                # Its processors may be why: pinned to threads the host has
                # since lost (hyper-threading switched off).
                self.match_cpus()
                virsh.start(self.domain)
                st, came_from = "shut off", "stopped"
                self.state["restore_failed_at"] = int(time.time())
                self.save_state()
        elif st != "running":
            raise RuntimeError(f"Windows is {st}")
        # Where a wake's time goes, in seconds from its start, for
        # launch-stats.
        stages = {"started": round(time.monotonic() - t0, 2)}
        # An app is about to start: all the memory first, which it keeps
        # until no app is open (trim_memory). A restored Windows comes back
        # with the balloon it was saved with.
        if st in ("running", "paused", "saved"):
            where[0] = "memory"
            self.full_memory()
        resumed = time.monotonic() - t0
        if st != "running":
            where[0] = "guest_agent"
            if not qga.wait(self.domain, 30 if st != "shut off" else 240):
                raise RuntimeError("Windows didn't respond after starting")
            stages["guest_agent"] = round(time.monotonic() - t0, 2)
            stage("preparing")
            try:
                qga.set_time(self.domain)
            except (virsh.VirshError, ValueError, KeyError) as e:
                log("guest-set-time:", e)
            if st == "saved":
                self.reopen_guest_channel()
            stages["clock"] = round(time.monotonic() - t0, 2)
        stage("signing_in")
        where[0] = "remote_desktop"
        if not self.wait_rdp(30 if st != "shut off" else 240):
            raise RuntimeError("Windows isn't accepting the connection")
        stages["remote_desktop"] = round(time.monotonic() - t0, 2)
        where[0] = "internet_access"
        self.internet.before_app()
        if st == "shut off" and self.state.get("existing"):
            self.sign_out_console()
            stages["console_signed_out"] = round(time.monotonic() - t0, 2)
        if st == "shut off":
            # Off the launch's path: what the cold start spent its time on
            # inside Windows, for the Remote Desktop readiness question.
            GLib.timeout_add_seconds(BOOT_TIMES_AFTER, lambda: (dbusutil.in_thread(self.log_boot_times), False)[1])
        return {"ok": True, "from": came_from, "seconds": round(time.monotonic() - t0, 2), "resume_seconds": round(resumed, 2),
                "stages": stages}

    def wake_failure(self, error):
        """Why a wake failed, for the launch's record and the person (#237):
        the kind of failure, the step it failed at, the error itself, a
        sentence to show, and the free memory and disk space then. A
        Windows that QEMU paused on a write error, or a full disk where
        the error says nothing clearer, is a full disk."""
        text = problems.short(error, 600)
        kind = problems.kind_of(text)
        facts = {}
        available, total = hostinfo.meminfo()
        if total:
            facts["memory_available_mb"] = available // 2 ** 20
        if getattr(self, "memory", 0):
            facts["windows_memory_mb"] = int(self.memory) // 2 ** 20
        try:
            facts["disk_free_mb"] = shutil.disk_usage(config.STATE_DIR).free // 2 ** 20
        except OSError:
            pass
        try:
            facts["vm"] = virsh.run("domstate", "--reason", self.domain, timeout=10, check=False)
        except virsh.VirshError:
            pass
        if kind in ("start_failed", "guest_agent_timeout", "timeout") and (
                "ioerror" in facts.get("vm", "") or 0 <= facts.get("disk_free_mb", 1 << 30) < 1024):
            kind = "disk_full"
        if isinstance(error, existing.Busy):
            # Its own words already say what to close.
            message = str(error)
        else:
            message = problems.sentence(kind)
        return {"ok": False, "error": text, "kind": kind, "stage": getattr(error, "wake_stage", "") or "checking",
                "message": message, "facts": facts}

    def sign_out_console(self):
        """Windows signs a PC's only account in by itself at start-up when it
        has no password. That desktop session sits on the virtual PC's own
        screen, nobody sees it, and the account can have only one session:
        the first app's RemoteApp connection then can't sign in (Windows
        asks whether to bump the other session, and nobody can answer). So
        the session is signed out as soon as it appears, inside Wild OS
        only, before any app connects. Started natively, Windows still signs
        in by itself as before."""
        try:
            with open(os.path.join(setup.SECRETS, setup.EXISTING_PASSWORD)) as f:
                if f.read():
                    return
        except OSError:
            return
        account = self.state["existing"].get("account", "")
        if not re.fullmatch(r"[^'\\\r\n]+", account):
            return
        try:
            code, out, err = qga.powershell(self.domain, CONSOLE_SIGN_OUT.replace("@ACCOUNT@", account), 90)
            log("the desktop Windows signed in to by itself:", (out or err).strip()[-200:] or code)
        except (virsh.VirshError, TimeoutError) as e:
            log("the desktop Windows signed in to by itself:", e)

    def qemu_usage(self):
        """QEMU's CPU time and memory, for Task Manager: a root process that
        the person's own tools may not be allowed to see in /proc."""
        try:
            with open(f"/run/libvirt/qemu/{self.domain}.pid") as f:
                pid = int(f.read().strip())
            with open(f"/proc/{pid}/stat") as f:
                fields = f.read().rsplit(")", 1)[1].split()
            ticks = os.sysconf("SC_CLK_TCK")
            cpu = (int(fields[11]) + int(fields[12])) / ticks
            rss = 0
            with open(f"/proc/{pid}/status") as f:
                for line in f:
                    if line.startswith("VmRSS:"):
                        rss = int(line.split()[1]) * 1024
            # QEMU names each virtual processor's thread "CPU n/KVM", so
            # their count is the processors Windows has now, which a saved
            # Windows can hold at an older number than match_cpus sets.
            vcpus = 0
            for task in os.listdir(f"/proc/{pid}/task"):
                try:
                    with open(f"/proc/{pid}/task/{task}/comm") as f:
                        vcpus += f.read().startswith("CPU ")
                except OSError:
                    pass
            return {"pid": pid, "cpu_seconds": round(cpu, 2), "rss_bytes": rss, "vcpus": vcpus}
        except (OSError, ValueError, IndexError):
            return None

    # D-Bus methods.
    def status(self):
        # libvirt's events keep this current; asking virsh on every call
        # would start a process each time Task Manager refreshes.
        st = self.life.vm_state or virsh.state(self.domain)
        d = self.life.deadline()
        return {
            "state": lifecycle.state_from_vm(st, self.state.get("setting_up", False), self.error if st in ("", "crashed") else None),
            "vm": st,
            "windows": self.all_windows(),
            "connection": self.life.connection,
            "busy": sorted(self.life.busy_reasons),
            "idle_in": None if d is None else max(0, round(d - time.monotonic(), 1)),
            "when_idle": self.state["when_idle"],
            "start_windows": self.start_windows(),
            "on_battery": self.power.on_battery,
            "guest": {"connected": self.link.connected, "version": (self.link.hello or {}).get("version"),
                      "sessions": (self.link.hello or {}).get("sessions")},
            "edition": self.state.get("edition"),
            "last": self.state.get("last"),
            # {state, at}: since when Windows has been as it is (note_since).
            "since": self.state.get("since"),
            # {start, restore}: seconds the last of each took (note_timing).
            "timings": self.state.get("timings") or {},
            # Saved as Wild OS shut down with apps open, for the next sign-in
            # to reopen.
            "kept": bool(self.state.get("kept")) and st == "saved",
            "action": self.busy_action,
            "save_to_disk": self.save_ok(),
            "memory_pending": bool(self.state.get("memory_pending")),
            "office_installing": bool(self.state.get("office_install")),
            # {route, devices, why, restart, spare}: graphics for Windows
            # (prepare_graphics), with the setting and devices ruled out.
            "gpu": self.gpu_status(),
            "error": self.error,
            "computer_name": self.cfg["computer_name"] or self.state.get("computer_name", ""),
            "account": (self.state.get("existing") or {}).get("account") or self.cfg["account"],
            "existing": bool(self.state.get("existing")),
            "guest_address": self.cfg["guest_address"],
            "rdp_port": self.cfg["rdp_port"],
            "drive": self.cfg["drive"],
            "memory_bytes": self.memory,
            "disk_bytes": paths.used_bytes(setup.DISK),
            "idle_seconds": self.cfg["idle_seconds"],
            # QEMU's own figures: rss_bytes is what Windows mode takes from
            # this PC (Windows' memory, its video memory and QEMU's own), so
            # it can be above memory_bytes and is never shown as "of" it.
            "qemu": self.qemu_usage() if st in ("running", "paused") else None,
            "windows_memory": self.windows_memory(st),
            "share_root": self.cfg["share_root"],
            "folders": self.cfg["folders"],
            "setup": self.setup.status(),
            "activation": self.activation.status(),
            # {id: {name, state, reason, ...}}: apps kept off the internet
            # (reach.InternetAccess.state_of).
            "internet": self.internet.status(),
        }

    def m_status(self, sender):
        return json.dumps(self.status())

    def m_wake(self, sender, defer):
        return self.m_wake_launch(sender, "", defer=defer)

    def m_wake_launch(self, sender, launch, defer):
        """Wake for a launch the agent names: WakeStage carries its id, so
        the agent can tell the loading window of that launch which stage
        Windows is at as it gets there."""
        arrived = time.monotonic()
        launch = launch if isinstance(launch, str) and re.fullmatch(r"[0-9a-f]{1,32}", launch or "") else ""
        if self.state.get("setting_up"):
            # Setup owns the virtual PC until it finishes; a Windows app
            # opened meanwhile would otherwise get "couldn't start".
            return json.dumps({"ok": False, "error": "setting up", "kind": "setting_up", "stage": "checking",
                               "message": problems.sentence("setting_up")})
        why = self.claim(sender)
        if why:
            log(f"wake refused{' launch=' + launch if launch else ''}: {why}")
            return json.dumps({"ok": False, "error": why, "kind": "other_account", "stage": "checking", "message": why})
        now = time.monotonic()
        self.life.hold(now, LAUNCH_HOLD, True)
        self.schedule_idle()

        def finished(result):
            # The agent opens its connection next; the hold stays a little
            # longer so the guest is not paused in between.
            GLib.timeout_add_seconds(20, lambda: (self.release_launch(), False)[1])
            if isinstance(result, Exception):
                self.refresh()
                reply = self.wake_failure(result)
                log(f"wake failed{' launch=' + launch if launch else ''}: {reply['kind']} at {reply['stage']}:",
                    reply["error"], json.dumps(reply["facts"]))
                defer.done(json.dumps(reply))
                return
            # Answered before refresh(), which asks virsh again: the launch
            # waits for nothing it doesn't need.
            result["queued"] = round(result.pop("_queued", 0.0), 2)
            defer.done(json.dumps(result))
            self.state["last"] = {"action": "wake", "seconds": result["seconds"], "from": result["from"], "at": int(time.time())}
            self.note_timing(result)
            self.save_state()
            if launch or result["seconds"] > 1 or result["queued"] > 0.5:
                log(f"woke{' launch=' + launch if launch else ''} from {result['from']} in {result['seconds']} s "
                    f"(waited {result['queued']} s first)", json.dumps(result.get("stages") or {}))
            self.refresh()

        def progress(stage, seconds, came_from):
            info = json.dumps({"launch": launch, "stage": stage, "seconds": seconds, "from": came_from})
            GLib.idle_add(lambda: (self.export.emit("WakeStage", "(s)", info), False)[1])

        def work():
            # A pause or save already under way finishes first.
            while self.busy_action:
                time.sleep(0.1)
            # Someone is waiting now: a boot started ahead of time gets the
            # whole processor again (one virsh call, so only when it may not
            # have it).
            if not self.cpu_weight_full and virsh.state(self.domain) == "running":
                self.set_cpu_weight(100)
            result = self.wake(progress=progress)
            # From the call's arrival to the wake's own start: a busy main
            # loop, a pause finishing, the processor share.
            result["_queued"] = time.monotonic() - arrived - result["seconds"]
            return result

        dbusutil.in_thread(work, done=finished)
        return defer

    def start_windows(self):
        """signin or app, as chosen in Settings. Unchosen, the person's own
        Windows waits for an app: starting it takes its partition away
        from Wild OS, which shouldn't happen behind their back."""
        chosen = self.state.get("start_windows")
        if chosen in config.OPTION_KEYS["start_windows"]:
            return chosen
        return "app" if self.state.get("existing") else "signin"

    def prestart_blocker(self):
        """Why Windows shouldn't be started ahead of time now, or None. Only
        when Settings says to start it with the PC, on mains, with room for
        it to stay paused in memory afterwards (where the Automatic idle
        policy would otherwise save it straight to disk), and only from
        switched off or saved. What happens when no app is open is a
        separate choice: Save to disk then still leaves a Windows that
        loads back in seconds instead of booting."""
        st = virsh.state(self.domain)
        if st not in ("shut off", "saved"):
            return f"it is {st or 'not set up'}"
        if self.state.get("setting_up"):
            return "it is being set up"
        if self.start_windows() == "app":
            return "it is set to start when a Windows app opens"
        if self.power.on_battery:
            return "the PC is on battery"
        if hostinfo.under_pressure():
            return "memory is under pressure"
        available, total = hostinfo.meminfo()
        if total and available - self.memory < lifecycle.memory_floor(total):
            return "there isn't enough free memory"
        if self.busy_action:
            return "something else is under way"
        return None

    def m_prestart(self, sender, defer):
        """Called by the session agent once sign-in has settled, so the first
        Windows app opens from memory instead of a cold start. The guest
        then idles into the paused state like any other."""
        why = self.claim(sender)
        if why:
            return json.dumps({"ok": False, "error": why})
        blocker = self.prestart_blocker()
        if blocker:
            log("not starting Windows ahead of time:", blocker)
            return json.dumps({"ok": False, "skipped": blocker})
        log("starting Windows ahead of time")
        # Not idle while it boots, nor while the agent signs in to it after:
        # paused halfway through signing in, Windows did not answer when it
        # was woken next.
        self.life.hold(time.monotonic(), PRESTART_HOLD, True)

        def release():
            self.life.hold(time.monotonic(), PRESTART_HOLD, False)
            self.schedule_idle()
            return False

        def finished(result):
            GLib.timeout_add_seconds(PRESTART_SIGN_IN_SECONDS, release)
            self.refresh()
            self.schedule_idle()
            if isinstance(result, Exception):
                defer.done(json.dumps({"ok": False, "error": str(result)}))
            else:
                defer.done(json.dumps(result))

        def work():
            try:
                return self.wake(background=True)
            finally:
                self.set_cpu_weight(100)

        dbusutil.in_thread(work, done=finished)
        return defer

    def release_launch(self):
        self.life.hold(time.monotonic(), LAUNCH_HOLD, False)
        self.schedule_idle()

    def m_idle(self, sender, mode, defer):
        """Pause or save now: Pause now and Save to disk in the taskbar's
        Windows mode panel, and the command line."""
        if mode not in (lifecycle.PAUSE, lifecycle.SAVE):
            return json.dumps({"ok": False, "error": "mode is pause or save"})
        st = virsh.state(self.domain)
        if self.busy_action:
            return json.dumps({"ok": False, "error": "busy", "message": "Windows mode is busy. Try again in a moment."})
        if mode == lifecycle.SAVE and not self.save_ok():
            return json.dumps({"ok": False, "error": "old shared folder",
                               "message": "Windows mode can save to disk once Windows has restarted. Restart it from here first."})
        # A paused Windows can still go to disk, which frees its memory.
        if st != "running" and not (st == "paused" and mode == lifecycle.SAVE):
            return json.dumps({"ok": False, "error": "not running"})
        self.run_idle(mode, done=lambda r: defer.done(json.dumps(
            {"ok": False, "error": str(r)} if isinstance(r, Exception) else {"ok": True, "seconds": round(r, 2)})))
        return defer

    def m_power(self, sender, action, defer):
        """The panel's Resume, Start, Restart and Shut down, and keep: saved
        to disk because Wild OS is shutting down or signing out with
        Windows apps open, which the next sign-in reopens. Answers
        {ok, from, seconds, forced (switched off after SHUTDOWN_WAIT)} or
        {ok: false, error, message}. The agent asks about unsaved work
        before Restart and Shut down; this does what it is told."""
        if action in (lifecycle.PAUSE, lifecycle.SAVE):
            return self.m_idle(sender, action, defer)
        if action not in POWER_ACTIONS:
            return json.dumps({"ok": False, "error": "unknown action"})
        if self.state.get("setting_up"):
            return json.dumps({"ok": False, "error": "setting up", "message": "Windows mode is still being set up."})
        why = self.claim(sender)
        if why:
            return json.dumps({"ok": False, "error": why, "message": why})
        if action == "keep" and not self.save_ok() and virsh.state(self.domain) in ("running", "paused"):
            return json.dumps({"ok": False, "error": "old shared folder"})
        self.life.hold(time.monotonic(), POWER_HOLD, True)
        self.schedule_idle()

        def work():
            # A pause or save already under way finishes first.
            while self.busy_action:
                time.sleep(0.1)
            self.busy_action = action
            GLib.idle_add(lambda: (self.changed(), False)[1])
            t0 = time.monotonic()
            came_from = virsh.state(self.domain)
            out = {"ok": True, "from": came_from}
            if action in ("resume", "start"):
                out.update(self.wake())
            elif action == "keep":
                if came_from in ("running", "paused"):
                    self.do_save()
                self.state["kept"] = {"at": int(time.time())}
                self.save_state()
            else:
                out["forced"] = self.stop_windows()
                if action == "restart":
                    # From off it is a cold start, so a new memory limit or
                    # processor count comes with it.
                    self.state["memory_pending"] = False
                    self.state["restart_pending"] = False
                    self.wake()
            out["seconds"] = round(time.monotonic() - t0, 2)
            return out

        def finished(result):
            self.busy_action = None
            self.life.hold(time.monotonic(), POWER_HOLD, False)
            if action in ("start", "restart") and not isinstance(result, Exception):
                # Signed in to by the agent next, as after a start ahead of
                # time; paused halfway through signing in, Windows did not
                # answer when it was woken.
                self.life.hold(time.monotonic(), PRESTART_HOLD, True)
                GLib.timeout_add_seconds(PRESTART_SIGN_IN_SECONDS, lambda: (
                    self.life.hold(time.monotonic(), PRESTART_HOLD, False), self.schedule_idle(), False)[2])
            if isinstance(result, Exception):
                reply = {"ok": False, "error": str(result)}
                if action in ("resume", "start", "restart"):
                    # Why, in words, when it is known; the agent's own
                    # sentence for the action otherwise (#237).
                    reply = self.wake_failure(result)
                    if reply["kind"] == "start_failed":
                        reply.pop("message")
                log(f"{action} failed:", problems.short(result, 600),
                    *([f"({reply['kind']} at {reply['stage']})", json.dumps(reply["facts"])] if "kind" in reply else []))
            else:
                self.state["last"] = {"action": action, "seconds": result["seconds"], "at": int(time.time()),
                                      "forced": bool(result.get("forced"))}
                if result.get("forced"):
                    log(f"{action}: Windows was switched off after it didn't shut down in {SHUTDOWN_WAIT} s")
                self.save_state()
                if action in ("resume", "start"):
                    self.note_timing(result)
                reply = result
            self.refresh()
            self.schedule_idle()
            self.changed()
            defer.done(json.dumps(reply))

        dbusutil.in_thread(work, done=finished)
        return defer

    def m_documents(self, sender, defer):
        """What is open in Windows, for the question before it shuts down:
        wild-guest's Office documents (with Office's own Saved state) and
        window list. A wild-guest from before "documents" answers with an
        error, and the window list alone is used."""
        if not self.link.connected or virsh.state(self.domain) != "running":
            return json.dumps({"office": None, "windows": self.all_windows()})

        def got(reply):
            if reply.get("type") == "documents":
                defer.done(json.dumps({"office": reply.get("office"), "windows": reply.get("windows") or self.all_windows()}))
            else:
                defer.done(json.dumps({"office": None, "windows": self.all_windows()}))
        self.link.request({"type": "documents"}, got, timeout=12)
        return defer

    def guest_request(self, msg, defer, timeout=15):
        if not self.link.connected:
            self.connect_guest()
            return json.dumps({"type": "error", "error": "not-connected"})
        self.link.request(msg, lambda reply: defer.done(json.dumps(reply)), timeout=timeout)
        return defer

    def m_launch(self, sender, path, args, cwd, defer):
        msg = {"type": "launch", "path": path, "args": list(args)}
        if cwd:
            msg["cwd"] = cwd
        # wild-guest holds a launch from the shared drive until the drive is
        # there, up to a minute and a half on a slow PC; ending the wait
        # sooner would have the agent ask again and start the program twice.
        return self.guest_request(msg, defer, 100)

    def m_windows(self, sender):
        return json.dumps(self.all_windows())

    def m_window(self, sender, hwnd, defer):
        return self.guest_request({"type": "window", "hwnd": hwnd}, defer, 5)

    def m_apps(self, sender, icons, defer):
        return self.guest_request({"type": "apps", "icons": bool(icons)}, defer, 120)

    def m_program_icon(self, sender, path, defer):
        """One program's icon, for when the whole app list with every icon
        is more than one message can carry."""
        return self.guest_request({"type": "icon", "path": path}, defer, 20)

    def m_uninstall(self, sender, path, defer):
        """Removes a Store app in Windows, or finds another program's own
        uninstaller for the agent to open (wild-guest's Uninstall.cs)."""
        return self.guest_request({"type": "uninstall", "path": path}, defer, 200)

    def m_set_theme(self, sender, theme_json):
        try:
            theme = json.loads(theme_json)
            theme = {"dark": bool(theme.get("dark")), "accent": str(theme.get("accent", ""))[:7]}
        except (ValueError, AttributeError):
            return "That theme couldn't be read."
        if theme == self.state.get("theme"):
            return ""
        self.state["theme"] = theme
        self.save_state()
        if self.link.connected:
            self.link.send(dict(theme, type="theme"))
        return ""

    def m_internet_access(self, sender, apps_json):
        """Keeps Windows apps off the internet, or lets them back on."""
        return self.claim(sender) or self.internet.change(apps_json)

    def m_set_warm(self, sender, warm_json):
        """Which apps wild-guest keeps warm (brief 5.5a), from the agent:
        {"apps": [{"id", "path"}], "limit": n}."""
        try:
            warm = json.loads(warm_json)
            apps = [{"id": str(a.get("id", ""))[:40], "path": str(a["path"])[:400]} for a in warm.get("apps", [])[:8]]
            warm = {"apps": apps, "limit": max(0, min(int(warm.get("limit", 0)), 6))}
        except (ValueError, AttributeError, KeyError, TypeError):
            return "That list couldn't be read."
        if warm != self.state.get("warm"):
            self.state["warm"] = warm
            self.save_state()
            if self.link.connected:
                self.link.send(dict(warm, type="warm"))
        return ""

    def m_set_option(self, sender, key, value):
        if key == "memoryGb":
            return self.set_memory(value)
        if key == "graphics":
            # It can change the PC's start-up line, so only Windows mode's
            # owner (or root) may.
            return self.claim(sender) or self.set_graphics(value)
        if key == "whenIdle":
            key = "when_idle"
        if key == "startWindows":
            key = "start_windows"
        allowed = config.OPTION_KEYS.get(key)
        if not allowed or value not in allowed:
            return "That setting isn't available."
        self.state[key] = value
        self.save_state()
        self.changed()
        # A Windows already paused in memory follows the new choice now
        # (shut down or saved), rather than at the next app it opens.
        if key == "when_idle":
            self.schedule_idle()
        return ""

    def set_graphics(self, value):
        """auto, off, spare:<device address> or slice:<device address>.
        Windows gets it by starting from off, like a new memory limit; a
        route needing the IOMMU over the built-in graphics, or Intel
        graphics on xe, also waits for the PC's next restart."""
        mode, _, device = value.partition(":")
        if value in ("auto", "off"):
            setting = {"mode": value}
        elif mode in ("spare", "slice") and re.fullmatch(r"[0-9a-f]{4}:[0-9a-f]{2}:[0-9a-f]{2}\.[0-7]", device):
            setting = {"mode": mode, "device": device}
        else:
            return "That setting isn't available."
        self.state["graphics"] = setting
        if virsh.state(self.domain) != "":
            self.state["restart_pending"] = True
        self.save_state()
        found = gpu.adapters()
        route = gpu.choose(found, setting, hostinfo.meminfo()[1], gpu.iommu_on(), gpu.igfx_translated(),
                           set(self.state.get("gpu_blocked") or {}))
        self.boot_line_for(route)
        self.driver_for(route, found)
        self.changed()
        return ""

    def set_memory(self, value):
        """Settings' memory limit. The virtual PC's definition changes now,
        and Windows only gets it by starting from off: a paused Windows (no
        app open) is shut down now, a running one when it next goes idle,
        instead of being paused."""
        try:
            gb = int(value)
        except ValueError:
            return "That setting isn't available."
        host = os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES")
        if gb < 4 or gb > 32 or (gb > 4 and gb * 1024 ** 3 > host * 0.75):
            return "That's more memory than this PC can spare."
        if virsh.state(self.domain) != "":
            kib = str(gb * 1024 * 1024)
            try:
                virsh.run("setmaxmem", self.domain, kib, "--config")
                virsh.run("setmem", self.domain, kib, "--config")
            except virsh.VirshError as e:
                log("memory:", e)
                return "Windows mode couldn't change its memory. Try again."
            self.memory = virsh.defined_memory(self.domain)
            st = virsh.state(self.domain)
            # A saved Windows loads back with the memory it was saved with,
            # whatever the definition now says, so it needs the same clean
            # restart as a running one.
            if st in ("running", "paused", "saved"):
                self.state["memory_pending"] = True
                if st in ("paused", "saved") and not self.busy_action:
                    self.restart_for_memory()
        rec = self.state.get("setup") or {}
        self.state["setup"] = dict(rec, options=dict(rec.get("options") or {}, memoryGb=gb))
        self.save_state()
        self.changed()
        return ""

    def m_keep_running(self, sender, seconds):
        """Keeps Windows running for an installer for this long (0 ends it)."""
        seconds = max(0, min(int(seconds), INSTALLER_HOLD_MAX))
        if self.installer_timer:
            GLib.source_remove(self.installer_timer)
            self.installer_timer = None
        if seconds:
            self.installer_timer = GLib.timeout_add_seconds(seconds, self.installer_hold_ended)
        self.life.hold(time.monotonic(), INSTALLER_HOLD, bool(seconds))
        self.schedule_idle()

    def installer_hold_ended(self):
        self.installer_timer = None
        self.life.hold(time.monotonic(), INSTALLER_HOLD, False)
        self.schedule_idle()
        return False

    def m_desktop_open(self, sender, seconds):
        """Keeps Windows running under the whole Windows desktop for this
        long (0: it closed)."""
        seconds = max(0, min(int(seconds), DESKTOP_HOLD_MAX))
        if self.desktop_timer:
            GLib.source_remove(self.desktop_timer)
            self.desktop_timer = None
        if seconds:
            self.desktop_timer = GLib.timeout_add_seconds(seconds, self.desktop_hold_ended)
        if bool(seconds) != (DESKTOP_HOLD in self.life.busy_reasons):
            log("the Windows desktop is open: Windows stays running" if seconds else "the Windows desktop closed")
        self.life.hold(time.monotonic(), DESKTOP_HOLD, bool(seconds))
        self.schedule_idle()

    def desktop_hold_ended(self):
        self.desktop_timer = None
        log("the Windows desktop stopped saying it is open")
        self.life.hold(time.monotonic(), DESKTOP_HOLD, False)
        self.schedule_idle()
        return False

    def m_connection(self, sender, is_open):
        self.life.update(time.monotonic(), connection=bool(is_open))
        self.schedule_idle()
        self.changed()
        if not is_open:
            dbusutil.in_thread(self.log_app_problems)

    def log_app_problems(self):
        """Puts Windows' own records of apps that hung or crashed into this
        log as the connection closes, so a problem report shows them. The
        first look goes back a day."""
        if virsh.state(self.domain) != "running":
            return
        since = self.state.get("app_problems_since") or int((time.time() - 86400) * 1000)
        try:
            _, out, _ = qga.powershell(self.domain, app_problems_script(since + 1), timeout=60)
        except Exception as e:
            log("Windows' app problems:", e)
            return
        latest, lines = app_problem_lines(out)
        for line in lines:
            log(line)
        if latest:
            GLib.idle_add(lambda: (self.state.update(app_problems_since=latest), self.save_state(), False)[2])

    def m_credentials(self, sender, defer):
        """A new password for the Windows account, set through the guest
        agent and handed to the person's agent, which keeps it in their
        keyring (brief section 4). Nothing keeps a copy here."""
        why = self.claim(sender)
        if why:
            defer.error(why)
            return defer
        account = self.cfg["account"]
        if self.state.get("existing"):
            # The person's own account and password, never changed.
            try:
                with open(os.path.join(setup.SECRETS, setup.EXISTING_PASSWORD)) as f:
                    pw = f.read()
            except OSError:
                defer.error("Windows mode doesn't have your Windows password. Set Windows mode up again.")
                return defer
            defer.done(json.dumps({"account": self.state["existing"]["account"], "password": pw, "blank": pw == "",
                                   "domain": self.state["existing"].get("computer", "")}))
            return defer

        def work():
            if virsh.state(self.domain) != "running":
                self.wake()
            pw = random_password()
            qga.set_password(self.domain, account, pw)
            # A PC set up by the earlier proof script keeps its copy in step, so
            # that still connects.
            legacy = os.path.join(config.STATE_DIR, "secrets", "guest-password")
            if os.path.exists(legacy):
                with open(legacy, "w") as f:
                    f.write(pw)
            return pw

        def finished(result):
            if isinstance(result, Exception):
                defer.error(f"couldn't set the Windows password: {result}")
            else:
                defer.done(json.dumps({"account": account, "password": result,
                                       "domain": self.cfg["computer_name"] or self.state.get("computer_name", "")}))

        dbusutil.in_thread(work, done=finished)
        return defer

    def m_setup_start(self, sender, request, defer):
        """Sets up Windows mode for whoever asked, who then owns it."""
        try:
            req = json.loads(request)
            if not isinstance(req, dict):
                raise ValueError
        except ValueError:
            return "That request couldn't be read."
        uid = self.sender_uid(sender)
        if uid is None:
            return "Windows mode couldn't tell who is asking."
        owner = self.state.get("owner_uid")
        if uid != 0 and owner is not None and owner != uid:
            return self.claim(sender) or "Windows mode on this PC is set up for another account."
        if uid != 0:
            self.state["owner_uid"] = uid
            self.save_state()

        def work():
            return self.setup.start(req, uid)

        dbusutil.in_thread(work, done=lambda r: defer.done(f"Windows mode couldn't start setting up. ({r})"
                                                         if isinstance(r, Exception) else r))
        return defer

    def m_setup_control(self, sender, action, argument, defer):
        """pause, resume, cancel, or iso with a file's path."""
        actions = {"pause": lambda: self.setup.pause() or "", "resume": lambda: self.setup.resume() or "",
                   "cancel": lambda: self.setup.cancel() or "", "iso": lambda: self.setup.choose_iso(argument)}
        if action not in actions:
            return "That isn't something setup can do."
        dbusutil.in_thread(actions[action], done=lambda r: defer.done(str(r) if isinstance(r, Exception) else r))
        return defer

    def m_set_product_key(self, sender, key, defer):
        """Settings' Add a key (board 9.8): installs a Windows product key,
        or this PC's own built-in one when the key is "firmware", and
        activates. "" when Windows is activated, or why not. Windows is
        usually paused when nobody has an app open, and the key can only go
        in while it runs, so it is woken first and kept awake until done."""
        why = self.claim(sender)
        if why:
            return why
        self.life.hold(time.monotonic(), LICENCE_HOLD, True)
        self.schedule_idle()

        def work():
            while self.busy_action:
                time.sleep(0.1)
            try:
                self.wake()
            except (RuntimeError, virsh.VirshError) as e:
                log("waking Windows for a product key:", e)
                return "Windows mode couldn't start Windows to add the key. Try again, or restart the PC."
            return self.setup.set_key(key)

        def finished(result):
            self.life.hold(time.monotonic(), LICENCE_HOLD, False)
            self.schedule_idle()
            self.refresh()
            defer.done(str(result) if isinstance(result, Exception) else result)

        dbusutil.in_thread(work, done=finished)
        return defer

    def m_activation_start(self, sender, defer):
        """Settings' Use a licence on my Microsoft account (activation.py):
        Windows woken, the account for it made and the policy lifted.
        {account, password, domain} for the desktop, or {message}."""
        why = self.claim(sender)
        if why:
            return json.dumps({"message": why})
        if self.activation.ending:
            return json.dumps({"message": "The last activation is still being tidied up. Try again in a minute."})
        self.life.hold(time.monotonic(), activation.HOLD, True)
        self.schedule_idle()

        def work():
            while self.busy_action:
                time.sleep(0.1)
            try:
                self.wake()
            except (RuntimeError, virsh.VirshError) as e:
                log("waking Windows for activation:", e)
                return {"message": "Windows mode couldn't start Windows. Try again, or restart the PC."}
            return self.activation.start()

        def finished(result):
            if isinstance(result, Exception):
                log("activation:", result)
                result = {"message": "Windows mode couldn't add the account for activating. Try again, or restart the PC."}
            if "password" in result:
                result["domain"] = self.cfg["computer_name"] or self.state.get("computer_name", "")
            else:
                self.life.hold(time.monotonic(), activation.HOLD, False)
                self.schedule_idle()
            self.refresh()
            self.changed()
            defer.done(json.dumps(result))

        dbusutil.in_thread(work, done=finished)
        return defer

    def m_activation_check(self, sender, defer):
        why = self.claim(sender)
        if why:
            return json.dumps({"activated": False, "active": False})
        dbusutil.in_thread(self.activation.check, done=lambda r: (self.changed(), defer.done(json.dumps({
            "activated": r is True, "active": bool(self.activation.rec)})))[1])
        return defer

    def m_activation_end(self, sender, defer):
        """Done or Cancel, the desktop closing, or Windows saying it is
        activated: "" once the account is gone and the policy is back."""
        why = self.claim(sender)
        if why:
            return why
        self.end_activation(defer.done)
        return defer

    def end_activation(self, done=None):
        def work():
            while self.activation.ending:
                time.sleep(0.2)
            return self.activation.end()

        def finished(result):
            if isinstance(result, Exception):
                log("activation clean-up:", result)
                result = "Windows mode couldn't remove the account for activating yet. It tries again by itself."
            if not self.activation.rec:
                self.life.hold(time.monotonic(), activation.HOLD, False)
                self.schedule_idle()
            self.changed()
            if done:
                done(result)

        dbusutil.in_thread(work, done=finished)

    def resume_activation_cleanup(self):
        """An activation this run of the service didn't start (Wild OS or
        Windows mode restarted part way), or one past its hour: the account
        goes and the policy comes back as soon as Windows runs."""
        if self.activation.needs_cleanup() and not self.busy_action:
            log("finishing the clean-up after activating with a Microsoft account")
            self.end_activation()

    def m_firmware(self, sender, defer):
        """Board 9.1's licence row: whether this PC's firmware has a key and
        Windows is still on its disks. The key itself never leaves here."""
        dbusutil.in_thread(setup.firmware, done=lambda r: defer.done(
            json.dumps({"error": str(r)} if isinstance(r, Exception) else r)))
        return defer

    def m_end_program(self, sender, pid, image, defer):
        """Ends a Windows program that did not close when its window was
        closed on the desktop. Only that process, only if it still runs the
        program the window said it belonged to, and only in a person's
        session, never one of Windows' own (session 0)."""
        why = self.claim(sender)
        if why:
            defer.error(why)
            return defer
        script = end_program_script(pid, image)
        if not script:
            return "not a program that can be ended"

        def work():
            code, out, err = qga.powershell(self.domain, script, timeout=30)
            return (out or err).strip()

        def finished(result):
            if isinstance(result, Exception):
                log("ending a program that did not close:", result)
                defer.done(f"couldn't end it: {result}")
            else:
                log(f"ending process {pid} ({image}) that did not close:", result)
                defer.done(result)

        dbusutil.in_thread(work, done=finished)
        return defer

    def m_guest_request(self, sender, message, defer):
        """Any wild-guest request, answered with its reply: for tests and
        troubleshooting."""
        try:
            msg = json.loads(message)
        except ValueError:
            return json.dumps({"type": "error", "error": "not JSON"})
        if not isinstance(msg, dict) or not isinstance(msg.get("type"), str):
            return json.dumps({"type": "error", "error": "not a request"})
        return self.guest_request(msg, defer, 30)

    def m_remove(self, sender, defer):
        """Settings' Remove Windows mode, through the person's agent: after an
        administrator's password, Windows, its disk, its saved memory and
        firmware settings, the downloads and secrets setup kept, and the
        record of it all are deleted, and Windows mode is back to not set
        up. The shared folders are the person's own and are not touched.
        "" when done, else a sentence to show."""
        why = self.claim(sender)
        if why:
            return why

        def allowed(ok):
            if not ok:
                defer.done("Windows mode wasn't removed. It needs an administrator's password.")
                return
            log("removing Windows mode")
            self.life.hold(time.monotonic(), "remove", True)
            dbusutil.in_thread(self.remove_windows, done=finished)

        def finished(result):
            self.life.hold(time.monotonic(), "remove", False)
            self.refresh()
            self.setup_changed()
            if isinstance(result, Exception):
                log("removing Windows mode:", repr(result))
                defer.done("Windows mode couldn't be removed completely. Restart the PC, then try again.")
                return
            defer.done(result)

        self.check_admin(sender, REMOVE_ACTION, allowed)
        return defer

    def remove_windows(self):
        """From a worker thread. Whatever Windows was doing is ended, not
        saved: it is about to be deleted."""
        deadline = time.monotonic() + 120
        while (self.busy_action or self.saving or self.upkeep_running or self.internet.working) and time.monotonic() < deadline:
            time.sleep(0.2)
        try:
            disks = [d for d in virsh.disk_files(self.domain) if d.startswith(config.STATE_DIR + os.sep)]
        except virsh.VirshError:
            disks = []
        rec = self.state.get("existing")
        if rec and virsh.state(self.domain) in ("running", "paused"):
            # The person's own Windows keeps everything open in it.
            self.stop_windows()
        # Stops a setup under way and deletes the virtual PC with its saved
        # memory and firmware settings, its disk and setup's secrets.
        self.setup.cancel()
        if virsh.state(self.domain) != "":
            # A definition with snapshots refuses a plain undefine.
            virsh.run("destroy", self.domain, check=False)
            virsh.run("undefine", self.domain, "--nvram", "--managed-save", "--snapshots-metadata", check=False)
        if virsh.state(self.domain) != "":
            return "Windows mode couldn't delete Windows. Restart the PC, then try again."
        for path in disks + [os.path.join(config.STATE_DIR, name) for name in ("domain.xml", "usb-device.xml")]:
            try:
                os.remove(path)
            except OSError:
                pass
        for folder in (setup.CACHE, setup.SECRETS):
            shutil.rmtree(folder, ignore_errors=True)
        if rec:
            # Windows itself stays on its partition, as it was, with the
            # partition given back to Wild OS.
            existing.forget(rec)
        self.usb.remembered = {}
        self.usb.save()
        self.windows = {}
        self.error = None
        self.memory = 0
        kept = {k: self.state[k] for k in KEPT_ON_REMOVE if k in self.state}
        self.state.clear()
        self.state.update(kept, when_idle=self.cfg["when_idle"])
        self.save_state()
        log("Windows mode was removed")
        return ""

    def check_admin(self, sender, action, reply):
        """Asks polkit for `action`, letting it show the password prompt."""
        uid = self.sender_uid(sender)
        if uid == 0:
            reply(True)
            return

        def got(conn, res):
            try:
                ok = bool(conn.call_finish(res).unpack()[0][0])
            except GLib.Error as e:
                log("polkit:", e.message)
                ok = False
            reply(ok)

        subject = ("system-bus-name", {"name": GLib.Variant("s", sender)})
        self.bus.call("org.freedesktop.PolicyKit1", "/org/freedesktop/PolicyKit1/Authority",
                      "org.freedesktop.PolicyKit1.Authority", "CheckAuthorization",
                      GLib.Variant("((sa{sv})sa{ss}us)", (subject, action, {}, 1, "")),
                      GLib.VariantType("((bba{ss}))"), Gio.DBusCallFlags.NONE, 300000, None, got)

    def guest_exe_digest(self):
        try:
            with open(self.cfg["guest_exe"], "rb") as f:
                return hashlib.sha256(f.read()).hexdigest()[:16]
        except OSError:
            return None

    def guest_outdated(self):
        """Whether the wild-guest inside Windows is older than this
        package's. Setup and an install record which one went in; a Windows
        from before this was recorded gets the package's once."""
        digest = self.guest_exe_digest()
        return bool(digest) and self.state.get("guest_exe") != digest

    def update_guest(self):
        """Puts this package's wild-guest into Windows, only while no app is
        open (from idle_fired): the service and the session helper restart,
        and so does the connection, which a new app opens again. Before
        this, a wild-guest fix reached only new setups."""
        self.upkeep_running = True
        self.guest_update_tried = time.monotonic()
        self.life.hold(time.monotonic(), "upkeep", True)
        digest = self.guest_exe_digest()

        def work():
            with open(self.cfg["guest_exe"], "rb") as f:
                data = f.read()
            target = r"C:\Program Files\Wild OS\wild-guest.exe"
            qga.write_file(self.domain, target + ".new", data)
            code, out, err = qga.powershell(self.domain, INSTALL_GUEST_PS, 90)
            return code, (out + err).strip()[-300:]

        def finished(result):
            self.upkeep_running = False
            self.life.hold(time.monotonic(), "upkeep", False)
            if isinstance(result, Exception) or result[0] != 0:
                # Tried again an hour on (guest_update_tried).
                log("wild-guest: not updated:", result if isinstance(result, Exception) else result[1])
            else:
                log("wild-guest: updated to", digest)
                self.state["guest_exe"] = digest
                self.save_state()
            self.schedule_idle()

        dbusutil.in_thread(work, done=finished)

    def m_install_guest(self, sender, defer):
        """Puts this package's wild-guest into Windows and restarts it: the
        setup payload carries it for new installs, this updates one that
        exists."""
        exe = self.cfg["guest_exe"]
        self.life.hold(time.monotonic(), "install", True)

        def work():
            with open(exe, "rb") as f:
                data = f.read()
            if virsh.state(self.domain) != "running":
                self.wake()
            target = r"C:\Program Files\Wild OS\wild-guest.exe"
            qga.powershell(self.domain, "New-Item -ItemType Directory -Force 'C:\\Program Files\\Wild OS' | Out-Null", 60)
            qga.write_file(self.domain, target + ".new", data)
            code, out, err = qga.powershell(self.domain, INSTALL_GUEST_PS, 90)
            if code == 0:
                self.state["guest_exe"] = hashlib.sha256(data).hexdigest()[:16]
                self.save_state()
            return {"ok": code == 0, "output": (out + err).strip()[-2000:]}

        def finished(result):
            self.life.hold(time.monotonic(), "install", False)
            self.schedule_idle()
            defer.done(json.dumps({"ok": False, "error": str(result)} if isinstance(result, Exception) else result))

        dbusutil.in_thread(work, done=finished)
        return defer


# The same registration setup.ps1 does, for a guest that already exists.
INSTALL_GUEST_PS = r"""
$ErrorActionPreference = 'Stop'
$dir = 'C:\Program Files\Wild OS'
# A running program can be renamed but not replaced, and the service
# restarts itself if stopped, so the old copy is moved aside instead.
Get-ChildItem "$dir\wild-guest.*.old" -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
if (Test-Path "$dir\wild-guest.exe") { Rename-Item -Force "$dir\wild-guest.exe" ("wild-guest.{0}.old" -f (Get-Date -Format yyyyMMddHHmmss)) }
Rename-Item -Force "$dir\wild-guest.exe.new" 'wild-guest.exe'
if (-not (Get-Service WildGuest -ErrorAction SilentlyContinue)) {
    New-Service -Name WildGuest -DisplayName 'Wild OS guest helper' -BinaryPathName "`"$dir\wild-guest.exe`" --service" -StartupType Automatic | Out-Null
    sc.exe failure WildGuest reset= 60 actions= restart/2000/restart/5000/restart/30000 | Out-Null
}
Get-Process wild-guest -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
Start-Service WildGuest -ErrorAction SilentlyContinue
(Get-Service WildGuest).Status.ToString()
"""


def main():
    loop = GLib.MainLoop()
    bus = Gio.bus_get_sync(Gio.BusType.SYSTEM, None)
    # The object exists before the name does: D-Bus delivers the call that
    # started this service as soon as the name is taken, and it must find it.
    service = Service(bus)

    def lost(conn, name):
        log(f"winmoded: lost {name}")
        loop.quit()

    Gio.bus_own_name_on_connection(bus, config.BUS_NAME, Gio.BusNameOwnerFlags.NONE,
                                   lambda conn, name: log(f"winmoded: serving {name}"), lost)
    GLib.unix_signal_add(GLib.PRIORITY_HIGH, 15, loop.quit)
    dbusutil.exit_when_unused(loop)
    loop.run()
    # Stopped as the PC shuts down while Windows is being saved: half a save
    # would not load back, so it is let finish (systemd allows 120 s and,
    # with KillMode=mixed, leaves virsh running meanwhile).
    deadline = time.monotonic() + 110
    while service.saving and time.monotonic() < deadline:
        time.sleep(0.2)
    # Held until here, so it lives as long as the loop.
    del service
    return 0
