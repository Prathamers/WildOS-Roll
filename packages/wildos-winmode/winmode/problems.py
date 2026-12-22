"""Why Windows or a Windows app didn't start, in a word the records keep
and a sentence a person can act on (#237). Each failure gets a kind; the
kind goes in launches.jsonl and the journal with the technical error, and
the sentence goes on screen. Settings words each kind itself, translated;
the sentences here are the agent's own, for notifications and the journal.
No D-Bus, so it can be tested on its own."""

import re
import subprocess
import time

# Error text from libvirt, QEMU, the guest agent or the service, and the
# kind it means. The first match counts, so the specific come first.
PATTERNS = (
    ("disk_full", r"No space left on device|ENOSPC|Disk quota exceeded"),
    ("out_of_memory", r"Cannot allocate memory|cannot set up guest memory|[Oo]ut of memory|ENOMEM|"
                      r"failed to allocate|Not enough memory|oom-kill"),
    ("no_virtualisation", r"/dev/kvm|KVM is not available|requires KVM|kvm.*Permission denied|"
                          r"unsupported configuration: .*virt type 'kvm'"),
    ("libvirt_down", r"[Ff]ailed to connect socket|libvirt-sock|failed to connect to the hypervisor|"
                     r"virtqemud.*(?:not|isn't) running|Cannot recv data"),
    ("drive_busy", r"^Windows can't start while"),
    ("not_set_up", r"isn't set up on this PC|[Dd]omain not found|failed to get domain"),
    ("guest_agent_timeout", r"didn't respond after starting|[Gg]uest agent is not (?:responding|connected)"),
    ("remote_desktop_timeout", r"isn't accepting the connection"),
    ("timeout", r"timed out|took longer than|TimeoutExpired|TimeoutError"),
)

# FreeRDP's own words in connection.log for a connection that never got
# going, and the kind each means. Lines naming these are the error worth
# keeping; the Kerberos lines every connection writes are not.
AUTH_WORDS = ("LOGON_FAILURE", "AUTHENTICATION_FAILED", "ERRCONNECT_LOGON_FAILURE", "STATUS_LOGON_FAILURE",
              "ERRCONNECT_PASSWORD", "ERRCONNECT_ACCOUNT")
CONNECT_WORDS = ("ERRCONNECT_CONNECT_FAILED", "ERRCONNECT_CONNECT_TRANSPORT_FAILED", "ERRCONNECT_TLS_CONNECT_FAILED",
                 "ERRCONNECT_DNS_NAME_NOT_FOUND", "ERRCONNECT_SECURITY_NEGO_CONNECT_FAILED", "ERRCONNECT_POST_CONNECT_FAILED",
                 "ERRCONNECT_CONNECT_UNDEFINED", "ERRCONNECT_SERVER_DENIED_CONNECTION", "Connection refused",
                 "No route to host")
# Said at every ordinary end of a connection.
HARMLESS = ("ERRCONNECT_CONNECT_CANCELLED", "ERRINFO_RPC_INITIATED_DISCONNECT_BY_USER", "ERRINFO_LOGOFF_BY_USER",
            "ERRINFO_RPC_INITIATED_DISCONNECT", "ERRINFO_SUCCESS")

# Launches the person ended themselves: not a problem to list.
NOT_PROBLEMS = ("cancelled",)

# The kinds' sentences. {name} is the app.
SENTENCES = {
    "setting_up": "Windows mode is still being set up. Windows apps open once it's finished.",
    "busy": "Windows mode is busy. Try again in a moment.",
    "not_set_up": "Windows mode isn't set up on this PC. Set it up again from Settings.",
    "other_account": "Windows mode on this PC is set up for another account.",
    "out_of_memory": "Windows couldn't start because this PC is short of free memory. Close some apps, then try again.",
    "disk_full": "Windows couldn't start because this PC's disk is full. Free up some space, then try again.",
    "no_virtualisation": "Windows couldn't start because virtualisation isn't available. "
                         "Check it's switched on in the PC's firmware settings.",
    "libvirt_down": "The part of Wild OS that runs Windows isn't answering. Restart the PC, then try again.",
    "drive_busy": "Windows couldn't start because Wild OS is using its drive. Close anything open from it, then try again.",
    "guest_agent_timeout": "Windows started but stopped responding. Try again, or restart the PC.",
    "remote_desktop_timeout": "Windows started but isn't letting Wild OS connect yet. Try again in a minute.",
    "timeout": "Windows took too long to start. Try again, or restart the PC.",
    "start_failed": "Windows couldn't start. Try again, or restart the PC.",
    "agent_not_answering": "Windows mode isn't answering. Restart the PC, then try again.",
    "service_not_answering": "Windows mode isn't answering. Restart the PC, then try again.",
    "no_password": "Windows mode couldn't sign in to Windows. Restart the PC, then try again.",
    "auth_failed": "Windows didn't accept Windows mode's sign-in. Try again, and Windows mode signs in afresh.",
    "connect_failed": "Wild OS couldn't connect to Windows. Try again, or restart the PC.",
    "client_failed": "Wild OS couldn't open the window for {name}. Try again, or restart the PC.",
    "launch_failed": "Windows couldn't start {name}. Try again.",
    "session_timeout": "Windows signed in but wasn't ready to open {name} in time. Try again.",
    "connection_lost": "The connection to Windows ended while {name} was opening. Try again.",
    "hidden": "{name} started, but Windows kept its window hidden.",
    "no_window": "{name} didn't show a window.",
    "closed": "{name} closed before it opened. It may have run into a problem.",
    "cancelled": "Opening {name} was cancelled.",
    "already_running": "{name} is already running in Windows, in the background, and didn't open a window this time.",
    "may_go_online": "{name} may still be able to go online. See Windows apps in Settings.",
    "no_result": "{name} didn't open, and Windows mode never heard why.",
    "not_started": "{name} didn't open. Try again, or restart the PC.",
}


def kind_of(error):
    """The kind an error's text means, or start_failed."""
    text = str(error or "")
    for kind, pattern in PATTERNS:
        if re.search(pattern, text):
            return kind
    return "start_failed"


def sentence(kind, name=""):
    return SENTENCES.get(kind, SENTENCES["not_started"]).format(name=name or "The Windows app")


def say(text, *values):
    """In the person's language (wildos-text), or in English without it.
    Records and the journal keep the English; only what is shown changes."""
    try:
        out = subprocess.run(["wildos-text", text, *values], capture_output=True, timeout=10)
        if out.returncode == 0:
            return out.stdout.decode("utf-8", "replace").rstrip("\n")
    except (OSError, subprocess.SubprocessError):
        pass
    return re.sub(r"%([1-9])", lambda m: values[int(m[1]) - 1] if int(m[1]) <= len(values) else m[0], text)


def shown(text):
    """One of the sentences above, or of the commands', as it goes on
    screen: found again by its own words, with the app's name set aside."""
    for template in SENTENCES.values():
        words = template.split("{name}")
        m = re.fullmatch("(.+?)".join(re.escape(w) for w in words), text or "", re.S)
        if m:
            name = [say("The Windows app") if n == "The Windows app" else n for n in m.groups()[:1]]
            return say(template.replace("{name}", "%1"), *name)
    return say(text) if text else text


def short(error, limit=300):
    """An error's text on one line, its first part only: virsh and QEMU can
    say a page."""
    text = " ".join(str(error or "").split())
    return text if len(text) <= limit else text[:limit - 3] + "..."


def connection_error(tail):
    """(kind, line) from the end of a connection's log: why FreeRDP gave up,
    when it said. (None, "") when nothing in it explains an end."""
    found = None
    for line in (tail or "").splitlines():
        if any(w in line for w in HARMLESS):
            continue
        if any(w in line for w in AUTH_WORDS):
            found = ("auth_failed", line)
        elif any(w in line for w in CONNECT_WORDS):
            found = ("connect_failed", line)
    if not found:
        return None, ""
    return found[0], short(found[1])


def connection_end(tail):
    """Why wildos-rdp's connection ended, as it said in its log ("Windows
    ended it (ERRINFO_...)", "ended here"), or "" when it didn't say."""
    found = ""
    for line in (tail or "").splitlines():
        m = re.search(r"wildos-rdp: the connection ended: (.+)$", line)
        if m:
            found = m.group(1).strip()
    return short(found, 200)


def recent(records, limit=5, now=None, within_days=14):
    """The last failed launches for Settings, newest first: {launch, app,
    at, reason, stage, message}. A launch the person cancelled is left out,
    and so is one that later opened after all (read keeps the last line of
    each launch)."""
    now = now or time.time()
    out = []
    for rec in reversed(records):
        if not isinstance(rec, dict) or rec.get("result") != "failed" or rec.get("reason") in NOT_PROBLEMS:
            continue
        at = rec.get("at") or ""
        try:
            when = time.mktime(time.strptime(at, "%Y-%m-%dT%H:%M:%S"))
        except (TypeError, ValueError):
            continue
        if now - when > within_days * 86400:
            break
        name = rec.get("name") or rec.get("app") or ""
        out.append({"launch": rec.get("launch", ""), "app": name, "at": at, "reason": rec.get("reason", "unknown"),
                    "stage": rec.get("failed_stage", ""), "message": rec.get("message") or sentence(rec.get("reason"), name)})
        if len(out) >= limit:
            break
    return out
