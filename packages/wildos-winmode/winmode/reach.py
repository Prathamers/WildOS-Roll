"""Keeping single Windows apps off the internet (discussion 374).

Every app in Windows mode shares one Windows, so nothing outside it can tell
one app's traffic from another's: firewall.py sees only the virtual PC. The
block is made inside, by Windows' own firewall, with rules guest/internet.ps1
keeps in a group of their own and reads back from the rules in force. An app
counts as blocked only once Windows has said so; anything else is shown as not
in force.

The rules are named after a hash of the app's id and its program's path, never
the text itself, and the list reaches Windows as a JSON file, so no name or
path can clash with another rule or be read as a command.
"""

import copy
import hashlib
import json
import os
import re
import struct
import threading
import time

from gi.repository import GLib

from . import config, dbusutil, qga

FOLDER = r"C:\Program Files\Wild OS"
APPS_FOLDER = "shell:AppsFolder\\"
MOST_APPS = 200
# A check that failed is tried again this often while Windows runs, and one
# that passed is repeated this often while Windows apps are open.
RETRY_S = 60
RECHECK_S = 600
RUN_TIMEOUT = 240
# An app being opened waits this long for a block still to be made.
LAUNCH_TIMEOUT = 45
AUMID = re.compile(r"([A-Za-z0-9.\-]{3,50}_[a-z0-9]{13})![A-Za-z][A-Za-z0-9.\-]{0,63}", re.I)
# % is left out: Windows' firewall reads it as a variable.
PROGRAM = re.compile(r'[A-Za-z]:(\\[^\\/:*?"<>|%\x00-\x1f]+)+\.exe', re.I)
REASONS = ("firewall-off", "missing", "refused", "too-many", "no-answer")

# Folders that hold many makers' programs. A program straight inside one is
# blocked by itself, without the others beside it.
SHARED = re.compile(
    r"|program files( \(x86\))?(\\(common files|windowsapps|wild os))?|programdata"
    r"|users(\\[^\\]+(\\(desktop|downloads|documents|appdata(\\(roaming|locallow|local(\\(programs|temp|microsoft(\\windowsapps)?))?))?))?)?"
    r"|windows(\\.*)?")


def family(aumid):
    """A Store app's package family, from its AUMID."""
    m = AUMID.fullmatch(aumid or "")
    return m.group(1) if m else ""


def package_sid(name):
    """The identity Windows gives a Store app's sandbox, worked out from its
    package family as Windows does (DeriveAppContainerSidFromAppContainerName)."""
    if not name:
        return ""
    digest = hashlib.sha256(name.lower().encode("utf-16-le")).digest()
    return "S-1-15-2-" + "-".join(str(n) for n in struct.unpack("<7I", digest[:28]))


def valid_program(path):
    return (isinstance(path, str) and len(path) <= 400 and bool(PROGRAM.fullmatch(path))
            and not any(part.strip(". ") == "" for part in path.split("\\")[1:]))


def own_folder(target, others):
    """The folder that belongs to this program alone, so the helpers beside
    it are blocked too and an update that adds a new version's folder stays
    covered. "" when the folder is shared: Word's holds Excel as well."""
    if not valid_program(target):
        return ""
    folder = target.rpartition("\\")[0]
    inside = folder[3:].lower()
    if SHARED.fullmatch(inside):
        return ""
    # C:\Tools or D:\Games may hold anything.
    if "\\" not in inside:
        return ""
    start = folder.lower() + "\\"
    if any(o.lower() != target.lower() and o.lower().startswith(start) for o in others):
        return ""
    return folder


def record(app_id, registry):
    """What the system service needs to know to block an app, or None for one
    Windows' firewall can't be told about."""
    app = registry.get(app_id) or {}
    target, aumid = app.get("target", ""), app.get("aumid", "")
    if not family(aumid):
        aumid = ""
    if not valid_program(target):
        if not aumid:
            return None
        target = ""
    others = [a.get("target", "") for a in registry.values()]
    # A Store app's folder is its package's, which Windows itself names.
    return {"id": app_id, "name": app.get("name", app_id), "target": target, "aumid": aumid,
            "folder": "" if aumid else own_folder(target, others)}


def same_program(app_id, registry):
    """Every Start entry that starts the same program as this one, itself
    included. Windows' firewall goes by program, so they are blocked and
    allowed together."""
    app = registry.get(app_id)
    if not app:
        return []

    def keys(a):
        target = a.get("target", "").lower()
        return {k for k in ("" if target.startswith("shell:") else target, family(a.get("aumid", "")).lower()) if k}
    mine = keys(app)
    return [i for i, a in registry.items() if i == app_id or keys(a) & mine]


def updates(registry, known):
    """The records the system service has out of date, after Windows' Start
    menu was read again: a program that moved, or an app an update renamed,
    which takes its block along."""
    out = []
    for app_id, was in known.items():
        if app_id in registry:
            now = record(app_id, registry)
            if now and any(now[k] != was.get(k, "") for k in ("name", "target", "aumid", "folder")):
                out.append(now)
            continue
        for other in registry:
            now = record(other, registry)
            if other not in known and now and (
                    (now["target"] and now["target"].lower() == was.get("target", "").lower())
                    or (now["aumid"] and family(now["aumid"]).lower() == family(was.get("aumid", "")).lower())):
                out.append(dict(now, was=app_id))
                break
    return out


def clean(raw):
    """A record from the person's agent, checked again here because this side
    runs as root. None when it isn't one."""
    if not isinstance(raw, dict) or not re.fullmatch(r"[a-z0-9-]{1,40}", str(raw.get("id", ""))):
        return None
    target, aumid, folder = (raw.get(k) or "" for k in ("target", "aumid", "folder"))
    if (target and not valid_program(target)) or (aumid and not family(aumid)) or not (target or aumid):
        return None
    if folder and folder != own_folder(target, []):
        return None
    return {"name": str(raw.get("name", ""))[:80], "target": target, "aumid": aumid, "folder": folder}


def digest(entry):
    what = [entry.get(k, "") for k in ("target", "aumid", "folder")] + [bool(entry.get("blocked"))]
    return hashlib.sha256(json.dumps(what).encode()).hexdigest()[:16]


def key(app_id):
    return hashlib.sha256(app_id.encode()).hexdigest()[:16]


def wanted(entries):
    """The list guest/internet.ps1 reads, as ASCII."""
    apps = []
    for app_id, e in sorted(entries.items()):
        if e.get("blocked"):
            name = family(e.get("aumid", ""))
            apps.append({"key": key(app_id), "target": e.get("target", ""), "folder": e.get("folder", ""),
                         "family": name, "sid": package_sid(name)})
    return json.dumps({"apps": apps}).encode("ascii")


def results(entries, out):
    """What Windows answered, as {id: {digest, ok, reason, programs}}. An
    answer that can't be read, or that leaves an app out, confirms nothing."""
    try:
        answer = json.loads((out.strip().splitlines() or [""])[-1])
    except ValueError:
        answer = None
    if not isinstance(answer, dict) or answer.get("v") != 1:
        answer = {}
    apps = answer.get("apps") if isinstance(answer.get("apps"), dict) else {}
    found = {}
    for app_id, e in entries.items():
        r = {"digest": digest(e), "ok": False, "reason": "no-answer", "programs": 0}
        if not e.get("blocked"):
            if answer and answer.get("left") == 0 and not answer.get("error"):
                r.update(ok=True, reason="")
            elif answer:
                r["reason"] = "refused"
            found[app_id] = r
            continue
        a = apps.get(key(app_id))
        if isinstance(a, dict):
            programs = a.get("programs")
            r["programs"] = programs if isinstance(programs, int) else 0
            if answer.get("firewall") is not True:
                r["reason"] = "firewall-off"
            elif a.get("ok") is True and a.get("found") is True:
                r.update(ok=True, reason="")
            elif a.get("found") is False:
                r["reason"] = "missing"
            else:
                r["reason"] = a.get("reason") if a.get("reason") in REASONS else "refused"
        found[app_id] = r
    return found


class InternetAccess:
    """The system service's side. state["internet"] holds an entry for each
    app that is blocked, or that Windows has yet to allow again: {name,
    target, aumid, folder, blocked, tried, applied}."""

    def __init__(self, service, log):
        self.service = service
        self.log = log
        self.lock = threading.Lock()
        self.working = False
        self.again = False
        # Whether this start of Windows has confirmed its rules yet.
        self.checked = False
        self.tried_at = -RECHECK_S
        self.seen = set()

    def entries(self):
        e = self.service.state.get("internet")
        return e if isinstance(e, dict) else {}

    def vm(self):
        return self.service.life.vm_state

    @staticmethod
    def settled(entry):
        applied = entry.get("applied") or {}
        return bool(applied.get("ok")) and applied.get("digest") == digest(entry)

    def state_of(self, entry):
        """(state, reason) for Settings. blocked is the only state that says
        the app is kept off the internet."""
        blocked = bool(entry.get("blocked"))
        applied = entry.get("applied") or {}
        current = applied.get("digest") == digest(entry)
        running = self.vm() == "running"
        if blocked and self.settled(entry):
            return ("checking" if running and not self.checked else "blocked"), ""
        if not running:
            return ("pending" if blocked else "unblock-pending"), ""
        if current and not applied.get("ok"):
            return ("failed" if blocked else "unblock-failed"), applied.get("reason", "")
        return ("checking" if blocked else "unblocking"), ""

    def status(self):
        out = {}
        for app_id, e in self.entries().items():
            state, reason = self.state_of(e)
            out[app_id] = {"name": e.get("name", app_id), "state": state, "reason": reason, "target": e.get("target", ""),
                           "aumid": e.get("aumid", ""), "folder": e.get("folder", "")}
        return out

    def change(self, text):
        """The agent's records: with "blocked" they block or allow an app,
        without it they bring one already here up to date. Answers "" or why
        not."""
        try:
            records = json.loads(text)
        except ValueError:
            records = None
        if not isinstance(records, list) or len(records) > MOST_APPS:
            return "That app couldn't be changed."
        entries = copy.deepcopy(self.entries())
        for raw in records:
            app_id = raw.get("id") if isinstance(raw, dict) else None
            if isinstance(raw, dict) and raw.get("blocked") is False and app_id in entries:
                entries[app_id]["blocked"] = False
                if not entries[app_id].get("tried"):
                    # Windows never heard of it.
                    del entries[app_id]
                continue
            new = clean(raw)
            if not new:
                return "Windows can't keep that app off the internet."
            was = raw.get("was")
            if was in entries and app_id not in entries:
                # The old name's rules go when the new ones are made.
                entries[app_id] = dict(entries.pop(was), **new)
            elif app_id in entries:
                entries[app_id].update(new)
            elif raw.get("blocked") is True:
                entries[app_id] = new
            else:
                continue
            if raw.get("blocked") is True:
                entries[app_id]["blocked"] = True
        if len(entries) > MOST_APPS:
            return "That app couldn't be changed."
        if entries != self.entries():
            self.service.state["internet"] = entries
            self.service.save_state()
            self.run()
            self.service.changed()
        return ""

    def stopped(self):
        """Windows is off: its next start has the rules to confirm again."""
        self.checked = False
        self.seen.clear()

    def run(self):
        """Has Windows make and confirm the rules, in the background."""
        svc = self.service
        if self.working:
            self.again = True
            return
        if not self.entries() or self.vm() != "running" or svc.state.get("setting_up"):
            return
        self.working = True
        self.again = False
        svc.life.hold(time.monotonic(), "internet", True)
        entries = self.begin()

        def finished(result):
            self.working = False
            svc.life.hold(time.monotonic(), "internet", False)
            svc.schedule_idle()
            self.merge(entries, result)
            if self.again:
                self.run()
        dbusutil.in_thread(self.apply, entries, RUN_TIMEOUT, done=finished)

    def begin(self):
        self.tried_at = time.monotonic()
        entries = self.entries()
        # Kept before Windows is asked: rules may be there from now on, even
        # if this service ends before it hears back.
        if not all(e.get("tried") for e in entries.values()):
            for e in entries.values():
                e["tried"] = True
            self.service.save_state()
        return copy.deepcopy(entries)

    def apply(self, entries, timeout):
        """From a worker thread."""
        domain = self.service.domain
        with self.lock:
            with open(os.path.join(config.DATA, "guest", "internet.ps1"), "rb") as f:
                script = f.read()
            qga.powershell(domain, f"New-Item -ItemType Directory -Force '{FOLDER}' | Out-Null", timeout)
            qga.write_file(domain, FOLDER + r"\internet.ps1", script)
            qga.write_file(domain, FOLDER + r"\internet.json", wanted(entries))
            try:
                _, out, err = qga.powershell(domain, f"& '{FOLDER}\\internet.ps1'", timeout)
            except qga.GuestTimeout as e:
                qga.kill(domain, e.pid)
                raise
        found = results(entries, out)
        if not all(r["ok"] for r in found.values()):
            self.log("internet access: Windows answered", (out.strip() or err.strip())[-600:])
        return found

    def merge(self, asked, result):
        """On the main loop: what Windows said, for the entries that are
        still as they were asked about."""
        entries = copy.deepcopy(self.entries())
        if isinstance(result, Exception):
            self.log("internet access: not confirmed:", result)
            result = {i: {"digest": digest(e), "ok": False, "reason": "no-answer", "programs": 0} for i, e in asked.items()}
        else:
            self.checked = self.vm() == "running"
        for app_id, r in result.items():
            e = entries.get(app_id)
            if not e or digest(e) != r["digest"]:
                self.again = self.again or bool(e)
                continue
            if r["ok"] and not e.get("blocked"):
                del entries[app_id]
            else:
                e["applied"] = r
        if entries != self.entries():
            self.service.state["internet"] = entries
            self.service.save_state()
        self.service.changed()

    def before_app(self):
        """From the thread that wakes Windows for an app: a block Windows has
        not been told about yet is made before any app can start. Rules it
        already has hold from the moment Windows starts, so they don't keep
        the app waiting."""
        entries = self.entries()
        if all(self.settled(e) for e in entries.values()) or time.monotonic() - self.tried_at < RETRY_S and all(
                (e.get("applied") or {}).get("digest") == digest(e) for e in entries.values()):
            return
        asked = self.begin()
        try:
            result = self.apply(asked, LAUNCH_TIMEOUT)
        except Exception as e:
            result = e
        GLib.idle_add(lambda: (self.merge(asked, result), False)[1])

    def windows_open(self, images):
        """A blocked app's program seen for the first time since Windows
        started has the rules looked at again: an update may have put it in a
        new folder a moment ago."""
        new = {i.lower() for i in images if isinstance(i, str)} - self.seen
        fresh = {i for i in new for e in self.entries().values() if e.get("blocked") and self.belongs(i, e)}
        if fresh:
            self.seen |= fresh
            self.run()

    @staticmethod
    def belongs(image, entry):
        name, _, publisher = family(entry.get("aumid", "")).lower().rpartition("_")
        if name and "\\windowsapps\\" + name + "_" in image and f"__{publisher}\\" in image:
            return True
        folder = entry.get("folder", "").lower()
        return image == entry.get("target", "").lower() or bool(folder) and image.startswith(folder + "\\")

    def slow_check(self):
        entries = self.entries()
        if not entries or self.vm() != "running" or self.working:
            return
        since = time.monotonic() - self.tried_at
        if since > (RECHECK_S if self.checked and all(self.settled(e) for e in entries.values()) else RETRY_S) and (
                self.service.link.connected):
            self.run()
