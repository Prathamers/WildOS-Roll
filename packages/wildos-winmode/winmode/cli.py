r"""wildos-winmode: the command behind Windows apps' Start entries, and the
agent itself.

  wildos-winmode                          set up Windows mode (the wizard, boards 9.1 to 9.7)
  wildos-winmode start-over               stop a setup under way, keeping the downloads, and open the wizard
  wildos-winmode launch <app> [file...]   open an app (Start entries, file types)
  wildos-winmode launch-program <C:\path> [arg...]  open any Windows program (testing)
  wildos-winmode run-installer <file>      run a Windows installer in Windows mode
  wildos-winmode open <file>              open a Windows shortcut (.lnk) in Windows mode
  wildos-winmode desktop                   the whole Windows desktop in a window
  wildos-winmode agent                     the per-user agent (user unit)
  wildos-winmode status [--if-set-up]      the agent's and the system service's status; with
                                           --if-set-up, starts neither on a PC where this
                                           account hasn't set up Windows mode, and never
                                           notifies (the taskbar asks every few seconds)
  wildos-winmode refresh-apps              make Start entries for Windows' apps again
  wildos-winmode windows                   the Windows windows open now
  wildos-winmode idle pause|save           pause or save Windows now, straight to the system service
  wildos-winmode power <action>            pause, save, resume, start, restart or shutdown (the
                                           taskbar panel's buttons); restart and shutdown ask
                                           first when an app may have unsaved work
  wildos-winmode documents                 what is open in Windows and whether it is saved
  wildos-winmode graphics [auto|off|spare:<device>|slice:<device>]  graphics for Windows: what
                                           it has, every choice with its state, and what auto
                                           picks; auto (a slice of Intel's built-in graphics where
                                           that is safe), off, a whole spare device or a slice of
                                           Intel graphics by its address
  wildos-winmode launch-stats [--check]    launch times by state, 50th and 95th percentile;
                                           --check fails when a 95th percentile misses its target
  wildos-winmode timeline [--redact] [last|<id>|<n>]  one launch from both sides, in time order:
                                           the agent's record, its own log, wildos-rdp's and the
                                           system service's lines with that launch's id; a number
                                           goes that many launches back (1 is the last); --redact
                                           takes out the account, PC name and home folder (for
                                           Settings' Copy details)
  wildos-winmode problems                  the recent launches that failed, newest first, as JSON
  wildos-winmode check-iso <file>          whether a Windows 11 ISO can be used instead of the download
  wildos-winmode install-guest             put this package's wild-guest into Windows
  wildos-winmode guest '<json>'            send wild-guest one request (troubleshooting)
"""

import json
import os
import shutil
import subprocess
import sys
import time
from urllib.parse import unquote, urlparse

from gi.repository import Gio, GLib

from . import config, launchers, launchlog, problems


def call(bus_type, interface, method, args=None, signature=None, timeout=600):
    bus = Gio.bus_get_sync(bus_type, None)
    reply = bus.call_sync(config.BUS_NAME, config.OBJECT_PATH, interface, method,
                          GLib.Variant(signature, args) if signature else None, None,
                          Gio.DBusCallFlags.NONE, timeout * 1000, None)
    values = reply.unpack()
    return values[0] if values else None


def agent(method, args=None, signature=None, timeout=600):
    return call(Gio.BusType.SESSION, config.AGENT_INTERFACE, method, args, signature, timeout)


def host(method, args=None, signature=None, timeout=600):
    return call(Gio.BusType.SYSTEM, config.HOST_INTERFACE, method, args, signature, timeout)


def local_path(arg):
    if arg.startswith("file:"):
        return unquote(urlparse(arg).path)
    return os.path.abspath(arg)


def ask(question):
    """Yes or no from the person, in a plain dialog. None when no dialog
    tool is there to ask with."""
    for tool, cmd in (("kdialog", ["kdialog", "--title", "Windows mode", "--yesno", question]),
                      ("zenity", ["zenity", "--question", "--title=Windows mode", "--text", question])):
        if shutil.which(tool):
            return subprocess.run(cmd).returncode == 0
    return None


def tell(sentence):
    print(sentence, file=sys.stderr)
    if shutil.which("notify-send"):
        subprocess.run(["notify-send", "--app-name=Windows mode", "--icon=wildos-windows-app",
                        problems.say("Windows mode"), problems.shown(sentence)])


# The notification of a launch that failed, with Details that opens
# Settings > Windows mode, whose recent problems has this one at the top.
# notify-send waits for the click, so it waits on its own, after this
# command has ended.
DETAILS_SCRIPT = (
    'a=$(notify-send --app-name="Windows mode" --icon=wildos-windows-app --hint=string:desktop-entry:org.wildos.winmode '
    '--action=details="$2" "$3" "$1")\n'
    '[ "$a" = details ] && exec wildos-settings --page windowsmode\n'
)


def tell_failure(sentence, record=None):
    """A launch's failure: its sentence, and a Details button when the
    failure was recorded (#237)."""
    print(sentence, file=sys.stderr)
    if record and record.get("launch"):
        print(f"Details: wildos-winmode timeline {record['launch']}", file=sys.stderr)
    if not shutil.which("notify-send"):
        return
    if not record or not shutil.which("wildos-settings"):
        tell_quietly(sentence)
        return
    title = problems.say("Windows mode")
    if record.get("name"):
        title = problems.say("%1 didn't open", record["name"])
    try:
        subprocess.Popen(["sh", "-c", DETAILS_SCRIPT, "sh", problems.shown(sentence), problems.say("Details"), title], start_new_session=True,
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except OSError:
        tell_quietly(sentence)


def tell_quietly(sentence):
    subprocess.run(["notify-send", "--app-name=Windows mode", "--icon=wildos-windows-app",
                        problems.say("Windows mode"), problems.shown(sentence)])


def failure_record(sentence, path=None, within=300):
    """The agent's record of the launch that just failed with this
    sentence: written before it answered."""
    path = path or os.path.join(config.user_data_dir(), "launches.jsonl")
    now = time.time()
    for rec in reversed(launchlog.read(path, tail=64 * 1024)):
        if rec.get("result") != "failed":
            continue
        try:
            when = time.mktime(time.strptime(rec.get("at") or "", "%Y-%m-%dT%H:%M:%S"))
        except ValueError:
            continue
        if now - when > within:
            return None
        if rec.get("message") == sentence:
            return rec
    return None


def record_unanswered(app, error, path=None):
    """The agent didn't answer a launch at all, so it couldn't record it:
    this command does, so the failure is in Settings' recent problems and
    reports too."""
    path = path or os.path.join(config.user_data_dir(), "launches.jsonl")
    rec = {"launch": os.urandom(4).hex(), "app": app, "name": app, "result": "failed", "reason": "agent_not_answering",
           "failed_stage": "checking", "error": problems.short(error), "message": problems.sentence("agent_not_answering"),
           "at": time.strftime("%Y-%m-%dT%H:%M:%S"), "ended": 0}
    try:
        launchlog.append(path, rec)
    except OSError:
        return None
    return rec


def cmd_launch(app, files):
    files = [local_path(f) for f in files]
    outside = agent("OutsideSharedFolders", (files,), "(as)") if files else []
    if outside:
        names = ", ".join(os.path.basename(f) for f in outside)
        answer = ask(problems.say("Windows apps can only open files in your shared folders. Copy %1 into Documents and open the copy?", names))
        if not answer:
            if answer is None:
                tell("Windows apps can only open files in your shared folders. Move it to Documents, then try again.")
            return 1
        copies = agent("CopyIntoDocuments", (outside,), "(as)")
        if "" in copies:
            tell("The file couldn't be copied to Documents. Check there's space on this PC.")
            return 1
        swap = dict(zip(outside, copies))
        files = [swap.get(f, f) for f in files]
    try:
        sentence = agent("Launch", (app, files), "(sas)")
    except GLib.Error as e:
        print(e.message, file=sys.stderr)
        tell_failure(problems.sentence("agent_not_answering"), record_unanswered(app, e.message))
        return 1
    if sentence:
        tell_failure(sentence, failure_record(sentence))
        return 1
    return 0


# Brief 5.5a: click to first window, at the 95th percentile.
TARGETS = {"warm-paused": 1.0, "cold-paused": 2.0, "saved": 6.0}


def percentile(values, p):
    values = sorted(values)
    if not values:
        return None
    k = (len(values) - 1) * p / 100
    lo = int(k)
    hi = min(lo + 1, len(values) - 1)
    return round(values[lo] + (values[hi] - values[lo]) * (k - lo), 3)


def launch_stats(check, path=None):
    path = path or os.path.join(config.user_data_dir(), "launches.jsonl")
    groups = {}
    try:
        with open(path, encoding="utf-8") as f:
            for line in f:
                try:
                    rec = json.loads(line)
                except ValueError:
                    continue
                groups.setdefault(rec.get("state", "unknown"), []).append(rec)
    except OSError:
        print("No launches recorded yet.")
        return 1 if check else 0
    failed = False
    for state in sorted(groups):
        recs = groups[state]
        row = {"state": state, "launches": len(recs)}
        for mark in ("connection_ready", "process_started", "first_window"):
            vals = [r[mark] for r in recs if isinstance(r.get(mark), (int, float))]
            row[mark] = {"p50": percentile(vals, 50), "p95": percentile(vals, 95)}
        target = TARGETS.get(state)
        if target is not None:
            row["target"] = target
            row["met"] = row["first_window"]["p95"] is not None and row["first_window"]["p95"] < target
            failed = failed or not row["met"]
        print(json.dumps(row))
    return 1 if check and failed else 0


def find_launch(which, records):
    """The record `which` names: last, an id or the start of one, or a
    number of launches back."""
    with_id = [r for r in records if r.get("launch")]
    if not with_id:
        return None
    if which in ("", "last"):
        return with_id[-1]
    if which.isdigit() and len(which) < 4:
        n = int(which)
        return with_id[-n] if 0 < n <= len(with_id) else None
    found = [r for r in with_id if r["launch"].startswith(which.lower())]
    return found[-1] if found else None


def journal_lines(args):
    """(epoch seconds, text) for journalctl's matches; nothing when the
    journal can't be read (the system journal needs the adm group)."""
    try:
        out = subprocess.run(["journalctl", "--no-pager", "-o", "json", *args], capture_output=True, text=True,
                             timeout=30).stdout
    except (OSError, subprocess.SubprocessError):
        return []
    lines = []
    for line in out.splitlines():
        try:
            e = json.loads(line)
            msg = e.get("MESSAGE")
            if isinstance(msg, list):
                msg = bytes(msg).decode("utf-8", "replace")
            lines.append((int(e["__REALTIME_TIMESTAMP"]) / 1e6, msg or ""))
        except (ValueError, KeyError, TypeError):
            continue
    return lines


def log_file_lines(path, tag):
    """Lines of wildos-rdp's connection logs with the launch's tag; their
    own ISO time when they start with one."""
    from datetime import datetime
    out = []
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                if tag not in line:
                    continue
                stamp = None
                try:
                    stamp = datetime.fromisoformat(line.split(" ", 1)[0].rstrip("Z")).timestamp()
                except ValueError:
                    pass
                out.append((stamp, line.rstrip("\n")))
    except OSError:
        pass
    return out


def redact(text, home=None, user=None, host=None):
    """The account, the PC's name and the home folder out of a timeline
    someone may paste into a public issue; any password too, though none
    is ever logged."""
    import getpass
    import re
    import socket
    home = home if home is not None else os.path.expanduser("~")
    try:
        user = user if user is not None else getpass.getuser()
    except (KeyError, OSError):
        user = ""
    host = host if host is not None else socket.gethostname()
    text = re.sub(r"(/p:|password[\"']?\s*[:=]\s*[\"']?)[^\s\"',}]+", r"\1[password]", text, flags=re.I)
    if home and home != "/":
        text = text.replace(home, "~")
    for value, token in ((user, "[user]"), (host, "[pc]")):
        if value and len(value) >= 3:
            text = re.sub(r"(?<![\w-])" + re.escape(value) + r"(?![\w-])", token, text)
    return text


def timeline(which="last", path=None, redacted=False):
    from datetime import datetime
    if redacted:
        import io
        from contextlib import redirect_stdout
        out = io.StringIO()
        with redirect_stdout(out):
            code = timeline(which, path)
        print(redact(out.getvalue()), end="")
        return code
    path = path or os.path.join(config.user_data_dir(), "launches.jsonl")
    rec = find_launch(which, launchlog.read(path))
    if not rec:
        print("No launch like that is recorded. Launches have ids from Wild OS 16 Dec 2026 on.")
        return 1
    lid = rec["launch"]
    tag = f"launch={lid}"
    print(f"Launch {lid}: {rec.get('name') or rec.get('app')}, from {rec.get('from')} via {rec.get('via')}, "
          f"{rec.get('result')}{' (' + rec['reason'] + ')' if rec.get('reason') else ''}"
          f"{', in ' + str(rec['first_window']) + ' s' if rec.get('result') in ('visible', 'visible_late') else ''}, at {rec.get('at')}")
    if rec.get("result") == "visible_late":
        print(f"  opened after it was recorded as failed ({rec.get('reason') or 'unknown'}"
              f"{' at ' + rec['failed_stage'] if rec.get('failed_stage') else ''}, {rec.get('ended')} s from the click)")
    if rec.get("connection_end"):
        print(f"  the connection ended: {rec['connection_end']}")
    if rec.get("result") == "failed":
        if rec.get("failed_stage"):
            print(f"  failed at: {rec['failed_stage']}")
        if rec.get("error"):
            print(f"  error: {rec['error']}")
        if rec.get("message"):
            print(f"  said: {rec['message']}")
    marks = dict(rec.get("stages") or {})
    marks = {f"stage {k}": v for k, v in marks.items()}
    for k in ("woke", "credentials_asked", "connection_started", "process_started", "window_listed", "window_taken",
              "listed_not_shown", "stuck_asked", "stuck_ended", "reopened", "connection_ended", "reconnected", "first_window",
              "ended"):
        if isinstance(rec.get(k), (int, float)):
            marks[k] = rec[k]
    print("  seconds from the click:")
    for k, v in sorted(marks.items(), key=lambda kv: kv[1]):
        print(f"    {v:8.3f}  {k}")
    for k in ("wake_seconds", "wake_queued", "rdp_seconds", "warm"):
        if k in rec:
            print(f"    {k}: {rec[k]}")
    if rec.get("wake_stages"):
        print(f"    wake stages (seconds from the wake's start): {json.dumps(rec['wake_stages'])}")
    stuck = rec.get("stuck")
    if isinstance(stuck, dict):
        # The app was already running in Windows with no window (#253).
        copies = [c for c in stuck.get("copies") or [] if isinstance(c, dict)]
        print(f"  already running in Windows with no window, asked at {stuck.get('at')} s "
              f"({stuck.get('cpu_pct')}% of a processor over {stuck.get('over_s')} s):")
        for c in copies:
            print(f"    {c.get('image') or '?'}: {'since before the click, ' if c.get('before') else ''}{c.get('age_s')} s old, "
                  f"{c.get('processes')} process(es), {c.get('memory_mb')} MB, {c.get('helper_windows') or 0} helper window(s)")
        if stuck.get("asked") is False:
            print("    the window client couldn't ask")
        choice = {"end": "end it and open again", "wait": "keep waiting", "closed": "closed the loading window"}.get(stuck.get("choice"))
        print(f"    answer: {choice} at {stuck.get('choice_at')} s" if choice else "    no answer")
        end = stuck.get("end")
        if isinstance(end, dict):
            if end.get("gone"):
                print(f"    ended: {end.get('ended', 0)} process(es)")
            else:
                print(f"    not ended: {end.get('why') or end.get('error') or ''}"
                      + (f" ({end.get('failed', 0)} refused, {end.get('left', 0)} still running)" if "failed" in end else ""))
    if rec.get("copies_seen"):
        print(f"  copies of the program seen in Windows: {json.dumps(rec['copies_seen'])}")
    handles = []
    for entry in rec.get("listed_windows") or []:
        # A window Windows had on screen that didn't appear here (#253),
        # what the window client knew of it, and what each side did.
        if not isinstance(entry, dict):
            continue
        handle = entry.get("window")
        name = f"{handle & 0xffffffff:08x}" if isinstance(handle, int) else "?"
        if name != "?" and name not in handles:
            handles.append(name)
        rdp, guest = entry.get("rdp") or {}, entry.get("guest") or {}
        print(f"  window {name} on screen in Windows but not here, at {entry.get('at')} s:")
        print(f"    in Windows: {json.dumps(entry.get('windows') or {}, sort_keys=True)}")
        print(f"    window client: {rdp.get('here', 'no answer')}" + (f" ({rdp['why']})" if rdp.get("why") else "")
              + (f"; did: {rdp['did']}" if rdp.get("did") else "") + (f"; {rdp['error']}" if rdp.get("error") else ""))
        did = guest.get("done") or ([guest["why"]] if guest.get("why") else []) or ([guest["error"]] if guest.get("error") else [])
        print(f"    wild-guest: {', '.join(str(d) for d in did) or 'no answer'}")
    window = []
    try:
        at = datetime.fromisoformat(rec["at"]).timestamp()
        window = [f"--since=@{int(at - 1200)}", f"--until=@{int(at + 600)}"]
    except (KeyError, ValueError, TypeError):
        pass
    lines = []
    lines += [(t, "agent  ", m) for t, m in journal_lines(["--user", "-u", "wildos-winmode-agent", "-g", tag, *window])]
    lines += [(t, "rdp    ", m) for t, m in journal_lines(["--user", f"LAUNCH_ID={lid}", *window])]
    if handles:
        # What the window client decided about those windows, launch or not.
        lines += [(t, "rdp    ", m) for t, m in journal_lines(["--user", "SYSLOG_IDENTIFIER=wildos-rdp",
                                                                 *[f"WINDOW={h}" for h in handles], *window])]
    lines += [(t, "system ", m) for t, m in journal_lines(["-u", "wildos-winmoded", "-g", tag, *window])]
    seen = {m for _, _, m in lines}
    logs = sorted(f for f in os.listdir(config.user_data_dir()) if f.startswith("connection.log"))
    for name in logs:
        for t, m in log_file_lines(os.path.join(config.user_data_dir(), name), tag):
            if not any(m.endswith(x) or x.endswith(m) for x in seen):
                lines.append((t, "rdp log", m))
    lines = list(dict.fromkeys(lines))
    if not lines:
        print("  No log lines with this launch's id (the system journal needs an administrator: sudo).")
        return 0
    print("  log:")
    for t, source, m in sorted(lines, key=lambda x: (x[0] is None, x[0] or 0)):
        when = datetime.fromtimestamp(t).strftime("%H:%M:%S.%f")[:-3] if t else "            "
        print(f"    {when}  {source}  {m}")
    return 0


def agent_running():
    bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
    reply = bus.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameHasOwner",
                          GLib.Variant("(s)", (config.BUS_NAME,)), GLib.VariantType("(b)"),
                          Gio.DBusCallFlags.NONE, 2000, None)
    return reply.unpack()[0]


def taskbar_status():
    """The taskbar's Windows mode item asks this every few seconds. Asking
    starts the agent and the system service, which a PC without Windows
    mode must never pay for, so they are only asked once this account has
    Windows apps, while a setup is under way (it carries on after a restart,
    with nothing else to start the agent), or when the agent is up anyway.
    "answering" false means Windows mode is set up but its services didn't
    reply."""
    try:
        if (not os.path.exists(launchers.registry_file()) and not os.path.exists(SETTING_UP)
                and not agent_running()):
            print(json.dumps({"agent": None, "system": None}))
            return 0
        print(json.dumps({"agent": json.loads(agent("Status", timeout=10)),
                          "system": json.loads(host("Status", timeout=10))}))
    except (GLib.Error, ValueError) as e:
        print(json.dumps({"agent": None, "system": None, "answering": False}))
        print(getattr(e, "message", str(e)), file=sys.stderr)
    return 0


SETUP_APP = "/usr/libexec/wildos/wildos-winmode-setup"
# The system service's mark of a setup under way (setup.MARKER).
SETTING_UP = os.path.join(config.STATE_DIR, "setting-up")


def main(argv):
    # Settings, Welcome and App Bridge all open setup by running this with
    # nothing after it.
    if not argv or argv[0] == "setup":
        os.execv(SETUP_APP, [SETUP_APP, *argv[1:]])
    if argv[0] in ("-h", "--help"):
        print(__doc__.strip())
        return 0
    cmd, rest = argv[0], argv[1:]
    try:
        if cmd == "start-over":
            # Through the agent, which the wizard reads, so it opens on the
            # state the cancel left rather than the one before.
            sentence = agent("CancelSetup", timeout=120)
            if sentence:
                tell(sentence)
                return 1
            os.execv(SETUP_APP, [SETUP_APP])
        if cmd == "agent":
            from . import agent as agent_module
            return agent_module.main()
        if cmd == "launch" and rest:
            return cmd_launch(rest[0], rest[1:])
        if cmd == "launch-program" and rest:
            sentence = agent("LaunchProgram", (rest[0], rest[1:]), "(sas)")
            if sentence:
                tell_failure(sentence, failure_record(sentence))
            return 1 if sentence else 0
        # A shortcut Windows apps leave on the shared Desktop: Windows opens
        # it, so it starts whatever it points at.
        if cmd == "open" and len(rest) == 1:
            sentence = agent("RunInstaller", (local_path(rest[0]),), "(s)")
            if sentence:
                tell(sentence)
            return 1 if sentence else 0
        if cmd == "run-installer" and len(rest) == 1:
            sentence = agent("RunInstaller", (local_path(rest[0]),), "(s)")
            if sentence:
                tell(sentence)
            return 1 if sentence else 0
        if cmd == "desktop":
            sentence = agent("OpenDesktop")
            if sentence:
                tell(sentence)
            return 1 if sentence else 0
        if cmd == "status" and "--if-set-up" in rest:
            return taskbar_status()
        if cmd == "status":
            print(json.dumps({"agent": json.loads(agent("Status", timeout=10)),
                              "system": json.loads(host("Status", timeout=10))}, indent=1))
            return 0
        if cmd == "refresh-apps":
            sentence = agent("RefreshApps")
            print(sentence or "done")
            return 1 if sentence else 0
        if cmd == "windows":
            print(json.dumps(json.loads(host("Windows", timeout=10)), indent=1))
            return 0
        if cmd == "launch-stats":
            return launch_stats("--check" in rest)
        if cmd == "timeline":
            redacted = "--redact" in rest
            rest = [r for r in rest if r != "--redact"]
            if len(rest) <= 1:
                return timeline(rest[0] if rest else "last", redacted=redacted)
        if cmd == "problems":
            recs = launchlog.read(os.path.join(config.user_data_dir(), "launches.jsonl"))
            print(json.dumps(problems.recent(recs, limit=20), indent=1))
            return 0
        if cmd == "graphics" and len(rest) <= 1:
            if rest:
                sentence = host("SetOption", ("graphics", rest[0]), "(ss)")
                if sentence:
                    tell(sentence)
                    return 1
            status = json.loads(host("Status", timeout=10)).get("gpu") or {}
            print(json.dumps(status, indent=1))
            if rest and (status.get("next") or {}).get("restart"):
                tell("Restart this PC to finish.")
            return 0
        if cmd == "idle" and rest and rest[0] in ("pause", "save"):
            print(host("Idle", (rest[0],), "(s)"))
            return 0
        if cmd == "power" and len(rest) == 1:
            sentence = agent("Power", (rest[0],), "(s)", timeout=1800)
            if sentence:
                tell(sentence)
            return 1 if sentence else 0
        if cmd == "documents":
            print(json.dumps(json.loads(agent("Documents", timeout=30)), indent=1))
            return 0
        if cmd == "guest" and len(rest) == 1:
            print(host("GuestRequest", (rest[0],), "(s)"))
            return 0
        # The setup wizard's check of a Windows 11 file someone already has,
        # run as them; prints {"ok": ...} as JSON.
        if cmd == "check-iso" and len(rest) == 1:
            from . import isocheck
            return isocheck.main([local_path(rest[0])])
        if cmd == "install-guest":
            print(host("InstallGuestHelper"))
            return 0
    except GLib.Error as e:
        tell("Windows mode isn't answering. Restart the PC, then try again.")
        print(e.message, file=sys.stderr)
        return 1
    print(__doc__.strip(), file=sys.stderr)
    return 2
