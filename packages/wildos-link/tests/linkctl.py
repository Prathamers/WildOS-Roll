#!/usr/bin/python3
# The org.wildos.Link calls gdbus cannot make for the two-PC test, those
# that take a file descriptor and one at an exact moment:
#   linkctl.py send <deviceId> <path>     SendPayload as Files' Send to does
#   linkctl.py offer <nearbyId> <path>    OfferFile, to a PC not linked
#   linkctl.py pairat <nearbyId> <time>   PairWith, at that Unix time
import json
import os
import sys
import time

from gi.repository import Gio, GLib

bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
verb, target, path = sys.argv[1:4]
if verb == "pairat":
    time.sleep(max(0, float(path) - time.time()))
    bus.call_sync("org.wildos.Link", "/org/wildos/Link", "org.wildos.Link", "PairWith", GLib.Variant("(s)", (target,)), None,
                  Gio.DBusCallFlags.NONE, 10000, None)
    sys.exit()
fd = os.open(path, os.O_RDONLY)
fds = Gio.UnixFDList.new()
index = fds.append(fd)
size = os.path.getsize(path)
name = os.path.basename(path)
if verb == "send":
    method, args = "SendPayload", GLib.Variant("(ssshx)",
                                                (target, "kdeconnect.share.request", json.dumps({"filename": name}), index, size))
else:
    method, args = "OfferFile", GLib.Variant("(shxs)", (target, index, size, name))
reply, _ = bus.call_with_unix_fd_list_sync("org.wildos.Link", "/org/wildos/Link", "org.wildos.Link", method, args, None,
                                           Gio.DBusCallFlags.NONE, 10000, fds, None)
print(reply.unpack()[0])
