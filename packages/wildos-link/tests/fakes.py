#!/usr/bin/python3
# Stand-ins for what a Wild OS session gives wildos-link, for testing two
# daemons without a desktop: the clipboard panel (org.wildos.clipboard) and a
# notification server (org.freedesktop.Notifications). Every notification is
# logged as one JSON line to the file named by FAKES_LOG. org.wildos.Test
# lets a test press a notification's button, copy and paste.
# With --notifications it stands in for the notification server only, for
# linked-clipboard.sh, which has the real panel in a real session.
import json
import os
import sys

from gi.repository import Gio, GLib

LOG = os.environ.get("FAKES_LOG", "/tmp/fakes.log")

XML = """
<node>
  <interface name="org.wildos.LinkedClipboard">
    <method name="Current"><arg type="ay" direction="out"/><arg type="s" direction="out"/></method>
    <method name="Set"><arg type="ay" direction="in"/><arg type="b" direction="in"/><arg type="b" direction="out"/></method>
    <signal name="Changed"/>
  </interface>
  <interface name="org.freedesktop.Notifications">
    <method name="Notify">
      <arg type="s" direction="in"/><arg type="u" direction="in"/><arg type="s" direction="in"/>
      <arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="as" direction="in"/>
      <arg type="a{sv}" direction="in"/><arg type="i" direction="in"/><arg type="u" direction="out"/>
    </method>
    <method name="CloseNotification"><arg type="u" direction="in"/></method>
    <signal name="ActionInvoked"><arg type="u"/><arg type="s"/></signal>
    <signal name="NotificationClosed"><arg type="u"/><arg type="u"/></signal>
  </interface>
  <interface name="org.wildos.Test">
    <method name="Press"><arg type="u" direction="in"/><arg type="s" direction="in"/></method>
    <method name="Copy"><arg type="s" direction="in"/><arg type="b" direction="in"/></method>
    <method name="Paste"><arg type="s" direction="out"/></method>
  </interface>
</node>
"""

node = Gio.DBusNodeInfo.new_for_xml(XML)
state = {"clip": "", "from": "", "next": 1}
conn = None


def log(entry):
    with open(LOG, "a") as f:
        f.write(json.dumps(entry) + "\n")


def emit(path, iface, name, args):
    conn.emit_signal(None, path, iface, name, args)


def put(text, origin):
    state["clip"] = text
    state["from"] = origin
    log({"clipboard": text})
    emit("/org/wildos/clipboard/Linked", "org.wildos.LinkedClipboard", "Changed", None)


def call(connection, sender, path, iface, method, params, invocation):
    if iface == "org.wildos.LinkedClipboard":
        if method == "Current":
            text = state["clip"].encode() if state["from"] == "app" else b""
            invocation.return_value(GLib.Variant("(ays)", (text, state["from"])))
            return
        if method == "Set":
            text, secret = params.unpack()
            invocation.return_value(GLib.Variant("(b)", (True,)))
            put(bytes(text).decode(), "device")
            return
    if iface == "org.freedesktop.Notifications":
        if method == "Notify":
            app, replaces, icon, title, body, actions, hints, timeout = params.unpack()
            nid = replaces or state["next"]
            if not replaces:
                state["next"] += 1
            log({"id": nid, "app": app, "title": title, "body": body, "actions": actions, "timeout": timeout,
                 "hints": {k: (v if isinstance(v, (str, int, bool)) else str(v)) for k, v in hints.items()}})
            invocation.return_value(GLib.Variant("(u)", (nid,)))
            return
        if method == "CloseNotification":
            log({"closed": params.unpack()[0]})
            invocation.return_value(None)
            return
    if iface == "org.wildos.Test":
        if method == "Press":
            nid, key = params.unpack()
            invocation.return_value(None)
            emit("/org/freedesktop/Notifications", "org.freedesktop.Notifications", "ActionInvoked", GLib.Variant("(us)", (nid, key)))
            emit("/org/freedesktop/Notifications", "org.freedesktop.Notifications", "NotificationClosed", GLib.Variant("(uu)", (nid, 3)))
            return
        if method == "Copy":
            # The real panel says nothing of a secret but that there is
            # nothing to share.
            text, secret = params.unpack()
            invocation.return_value(None)
            put(text, "" if secret else "app")
            return
        if method == "Paste":
            invocation.return_value(GLib.Variant("(s)", (state["clip"],)))
            return
    invocation.return_dbus_error("org.freedesktop.DBus.Error.UnknownMethod", method)


def acquired(connection, name):
    global conn
    conn = connection
    for path, iface in (("/org/wildos/clipboard/Linked", 0), ("/org/freedesktop/Notifications", 1), ("/org/wildos/Test", 2)):
        connection.register_object(path, node.interfaces[iface], call, None, None)


def main():
    loop = GLib.MainLoop()
    names = ["org.freedesktop.Notifications", "org.wildos.Test"]
    if "--notifications" not in sys.argv:
        names.append("org.wildos.clipboard")
    Gio.bus_own_name(Gio.BusType.SESSION, names[0], Gio.BusNameOwnerFlags.NONE, acquired, None, None)
    for name in names[1:]:
        Gio.bus_own_name(Gio.BusType.SESSION, name, Gio.BusNameOwnerFlags.NONE, None, None, None)
    print("fakes up", file=sys.stderr)
    loop.run()


main()
