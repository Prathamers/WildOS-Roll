#!/usr/bin/env python3
"""A NetworkManager that is only its D-Bus side, for wiredports_test.

Runs on the private system bus the test starts. Installed under the name
nmcli as well, where it hands its arguments to the running mock. It connects
cable ports by the same rules as the real one: a port with a cable in takes
a saved connection that connects by itself, belongs to it and is not in use,
and a port nothing at all fits gets a new one. "device disconnect" holds
until the cable or the port goes away or NetworkManager restarts, and what was
in use there doesn't move to another port by itself until then either.

  mock_networkmanager.py serve
  mock_networkmanager.py test <words>     add, carrier, unplug, restart, ...
"""
import os
import sys
import uuid

import dbus
import dbus.mainloop.glib
import dbus.service

NM = "org.freedesktop.NetworkManager"
ROOT = "/org/freedesktop/NetworkManager"
DEV, WIRED, ACTIVE = NM + ".Device", NM + ".Device.Wired", NM + ".Connection.Active"
CON, IP4 = NM + ".Settings.Connection", NM + ".IP4Config"
MOCK = "io.wildos.test.Mock"


def mac_bytes(text):
    return dbus.ByteArray(bytes(int(x, 16) for x in text.split(":")))


class Object(dbus.service.Object):
    def __init__(self, nm, path):
        self.path = path
        super().__init__(nm.bus, path)

    @dbus.service.signal("org.freedesktop.DBus.Properties", signature="sa{sv}as")
    def PropertiesChanged(self, interface, changed, gone):
        pass


class Device(Object):
    @dbus.service.signal(DEV, signature="uuu")
    def StateChanged(self, new, old, reason):
        pass


class Connection(Object):
    settings = None

    @dbus.service.method(CON, out_signature="a{sa{sv}}")
    def GetSettings(self):
        return self.settings()

    @dbus.service.signal(CON)
    def Updated(self):
        pass


class Settings(Object):
    @dbus.service.signal(NM + ".Settings", signature="o")
    def NewConnection(self, path):
        pass


class Tree(dbus.service.Object):
    def __init__(self, nm):
        self.nm = nm
        super().__init__(nm.bus, "/org/freedesktop")

    @dbus.service.method("org.freedesktop.DBus.ObjectManager", out_signature="a{oa{sa{sv}}}")
    def GetManagedObjects(self):
        return self.nm.tree()


class Manager(Object):
    def __init__(self, bus):
        self.bus = bus
        self.may = "yes"
        self.devices, self.profiles, self.next, self.log = {}, {}, 1, []
        super().__init__(self, ROOT)
        self.objects = Tree(self)
        self.settings = Settings(self, ROOT + "/Settings")

    @dbus.service.signal(NM, signature="o")
    def DeviceAdded(self, path):
        pass

    @dbus.service.signal(NM, signature="o")
    def DeviceRemoved(self, path):
        pass

    @dbus.service.signal(NM)
    def CheckPermissions(self):
        pass

    @dbus.service.method(NM, out_signature="a{ss}")
    def GetPermissions(self):
        return {NM + ".settings.modify.system": self.may, NM + ".network-control": "yes"}

    def path_for(self, kind):
        self.next += 1
        return "%s/%s/%d" % (ROOT, kind, self.next)

    def tree(self):
        out = {}
        for d in self.devices.values():
            up = d["active"]
            device = {"Interface": d["name"], "DeviceType": dbus.UInt32(1), "Managed": True, "State": dbus.UInt32(d["state"]),
                      "Udi": d["udi"], "HwAddress": d["mac"],
                      "ActiveConnection": dbus.ObjectPath(d["path"] + "/active" if up else "/"),
                      "Ip4Config": dbus.ObjectPath(d["path"] + "/ip4" if d["state"] == 100 else "/"), "Ip6Config": dbus.ObjectPath("/")}
            out[d["path"]] = {DEV: device, WIRED: {"Carrier": d["carrier"], "PermHwAddress": d["mac"]}}
            if up:
                out[d["path"] + "/active"] = {ACTIVE: {"Uuid": up, "Id": self.profiles[up]["id"], "Vpn": False}}
            if d["state"] == 100:
                route = {"dest": "0.0.0.0", "prefix": dbus.UInt32(0), "next-hop": "192.168.1.1", "metric": dbus.UInt32(self.metric(d))}
                local = {"dest": "192.168.1.0", "prefix": dbus.UInt32(24), "metric": dbus.UInt32(1)}
                out[d["path"] + "/ip4"] = {IP4: {"RouteData": dbus.Array([local, route], signature="a{sv}")}}
        for p in self.profiles.values():
            out[p["path"]] = {CON: {"Flags": dbus.UInt32(0), "Unsaved": False}}
        # A VPN over the top: its own device, with a route ahead of any port.
        if "vpn" in self.log:
            out[ROOT + "/Devices/999"] = {DEV: {"Interface": "wg0", "DeviceType": dbus.UInt32(29), "Managed": True, "State": dbus.UInt32(100)}}
        return dbus.Dictionary({dbus.ObjectPath(k): v for k, v in out.items()}, signature="oa{sa{sv}}")

    def metric(self, d):
        own = self.profiles[d["active"]]["metric"]
        return own if own >= 0 else 100 + list(self.devices).index(d["name"])

    def fits(self, p, d):
        return p["interface"] in ("", d["name"]) and p["mac"] in ("", d["mac"]) and d["mac"] not in p["denied"]

    def set_state(self, d, state, reason=0):
        old, d["state"] = d["state"], state
        d["object"].StateChanged(state, old, reason)

    def add_profile(self, name, interface="", autoconnect=True, mac=""):
        u = str(uuid.uuid4())
        p = {"uuid": u, "id": name, "interface": interface, "mac": mac, "denied": [], "autoconnect": autoconnect, "metric": -1, "metric6": -1,
             "timestamp": 0, "blocked": False, "path": self.path_for("Settings")}
        self.profiles[u] = p
        p["object"] = Connection(self, p["path"])

        def settings():
            wired = {}
            if p["mac"]:
                wired["mac-address"] = mac_bytes(p["mac"])
            if p["denied"]:
                wired["mac-address-blacklist"] = dbus.Array(p["denied"], signature="s")
            c = {"id": p["id"], "uuid": u, "type": "802-3-ethernet", "timestamp": dbus.UInt64(p["timestamp"])}
            if p["interface"]:
                c["interface-name"] = p["interface"]
            if not p["autoconnect"]:
                c["autoconnect"] = False
            return dbus.Dictionary({"connection": c, "802-3-ethernet": dbus.Dictionary(wired, signature="sv"),
                                    "ipv4": {"method": "auto", "route-metric": dbus.Int64(p["metric"])},
                                    "ipv6": {"method": "auto", "route-metric": dbus.Int64(p["metric6"])}}, signature="sa{sv}")
        p["object"].settings = settings
        self.settings.NewConnection(p["path"])
        return p

    def activate(self, d, p):
        for other in self.devices.values():
            if other["active"] == p["uuid"] and other is not d:
                other["active"] = ""
                self.set_state(other, 30, 60)
        d["active"], d["blocked"], p["blocked"] = p["uuid"], False, False
        self.next += 1
        p["timestamp"] = self.next
        self.set_state(d, 100)

    def settle(self):
        for d in self.devices.values():
            if not d["carrier"]:
                d["active"], d["blocked"] = "", False
                if d["state"] != 20:
                    self.set_state(d, 20, 40)
                continue
            if d["state"] == 20:
                self.set_state(d, 30, 40)
            if d["active"] or d["blocked"]:
                continue
            fitting = [p for p in self.profiles.values() if self.fits(p, d)]
            if not fitting:
                fitting = [self.add_profile("Wired connection %d" % (len(self.profiles) + 1), d["name"])]
            used = {o["active"] for o in self.devices.values()}
            ready = sorted((p for p in fitting if p["autoconnect"] and not p["blocked"] and p["uuid"] not in used), key=lambda p: -p["timestamp"])
            if ready:
                self.activate(d, ready[0])

    @dbus.service.method(MOCK, in_signature="as", out_signature="is")
    def Nmcli(self, args):
        args = [str(a) for a in args]
        self.log.append(" ".join(args))
        if args[0] == "-w":
            args = args[2:]
        out = ""
        if args[:2] in (["connection", "modify"], ["connection", "add"]) and self.may != "yes":
            return 1, ""
        if args[:2] == ["connection", "add"]:
            w = dict(zip(args[2::2], args[3::2]))
            p = self.add_profile(w["con-name"], w["ifname"], w["connection.autoconnect"] == "yes")
            out = "Connection '%s' (%s) successfully added." % (p["id"], p["uuid"])
        elif args[:2] == ["connection", "modify"]:
            p = self.profiles[args[2]]
            for k, v in zip(args[3::2], args[4::2]):
                if k == "connection.autoconnect":
                    p["autoconnect"], p["blocked"] = v == "yes", False
                elif k == "connection.interface-name":
                    p["interface"] = v
                elif k == "+802-3-ethernet.mac-address-blacklist":
                    p["denied"].append(v)
                elif k == "ipv4.route-metric":
                    p["metric"] = int(v)
                elif k == "ipv6.route-metric":
                    p["metric6"] = int(v)
                else:
                    return 2, "unknown property " + k
            p["object"].Updated()
        elif args[:2] == ["connection", "up"]:
            p, d = self.profiles[args[3]], self.devices[args[5]]
            if not self.fits(p, d) or not d["carrier"]:
                return 4, ""
            self.activate(d, p)
        elif args[:2] == ["device", "disconnect"]:
            d = self.devices[args[2]]
            if not d["active"]:
                return 6, ""
            self.profiles[d["active"]]["blocked"] = True
            d["active"], d["blocked"] = "", True
            self.set_state(d, 30, 39)
        elif args[:2] == ["device", "reapply"]:
            self.devices[args[2]]["object"].PropertiesChanged(DEV, {}, [])
            self.PropertiesChanged(NM, {}, [])
        else:
            return 2, "not something the mock knows"
        self.settle()
        return 0, out

    @dbus.service.method(MOCK, in_signature="as", out_signature="s")
    def Test(self, args):
        """add NAME MAC UDI [no-cable] | profile NAME [INTERFACE] | carrier NAME 0|1 |
        unplug NAME | restart | vpn | may yes|auth | show | log"""
        what, args = str(args[0]), [str(a) for a in args[1:]]
        if what == "add":
            d = {"name": args[0], "mac": args[1], "udi": args[2], "carrier": len(args) < 4, "state": 30, "active": "", "blocked": False,
                 "path": self.path_for("Devices")}
            d["object"] = Device(self, d["path"])
            self.devices[args[0]] = d
            self.DeviceAdded(d["path"])
        elif what == "profile":
            self.add_profile(args[0], args[1] if len(args) > 1 else "")
        elif what == "carrier":
            self.devices[args[0]]["carrier"] = args[1] == "1"
            self.devices[args[0]]["object"].PropertiesChanged(WIRED, {"Carrier": args[1] == "1"}, [])
        elif what == "unplug":
            d = self.devices.pop(args[0])
            d["object"].remove_from_connection()
            self.DeviceRemoved(d["path"])
        elif what == "restart":
            for p in self.profiles.values():
                p["blocked"] = False
            for d in self.devices.values():
                d["active"], d["blocked"] = "", False
                self.set_state(d, 30, 0)
        elif what == "vpn":
            self.log.append("vpn")
            self.DeviceAdded(ROOT + "/Devices/999")
        elif what == "may":
            self.may = args[0]
            self.CheckPermissions()
        elif what == "log":
            return "\n".join(self.log)
        elif what == "show":
            return "\n".join("%s %s %s" % (d["name"], self.profiles[d["active"]]["id"] if d["active"] else "-",
                                           self.metric(d) if d["active"] else "-") for d in self.devices.values())
        self.settle()
        return ""


if __name__ == "__main__":
    if os.path.basename(sys.argv[0]) == "nmcli":
        code, text = dbus.SystemBus().get_object(NM, ROOT).Nmcli(sys.argv[1:], dbus_interface=MOCK)
        print(text)
        sys.exit(int(code))
    if sys.argv[1] == "test":
        print(dbus.SystemBus().get_object(NM, ROOT).Test(sys.argv[2:], dbus_interface=MOCK))
        sys.exit()
    from gi.repository import GLib
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SystemBus()
    manager = Manager(bus)
    name = dbus.service.BusName(NM, bus)
    print("ready", flush=True)
    GLib.MainLoop().run()
