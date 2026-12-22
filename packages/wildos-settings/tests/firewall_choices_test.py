#!/usr/bin/python3
"""What settings-firewall keeps for each choice, against files of its own.
Runs without root and loads no rules.

    python3 -I firewall_choices_test.py
"""

import importlib.machinery
import importlib.util
import json
import os
import sys
import tempfile
import unittest

HELPER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "data", "settings-firewall")
A, B = "aaaaaaaa-0000-0000-0000-000000000001", "bbbbbbbb-0000-0000-0000-000000000002"


def load():
    sys.dont_write_bytecode = True
    loader = importlib.machinery.SourceFileLoader("settings_firewall", HELPER)
    module = importlib.util.module_from_spec(importlib.util.spec_from_loader("settings_firewall", loader))
    loader.exec_module(module)
    return module


def net(uuid=A, kind="802-3-ethernet", dev="lan0", shared=False):
    return {"uuid": uuid, "name": "Net", "type": kind, "device": dev, "shared": shared,
            "v4": ["192.168.1.0/24"], "v6": [], "gateways": ["192.168.1.1"]}


class Choices(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.fw = fw = load()
        for name in ("CONFIG", "SESSION", "STATE", "LOCK", "MARK", "LEVEL_FILE", "EXTRA_DIR"):
            setattr(fw, name, os.path.join(self.dir.name, name))
        self.nets = [net()]
        self.rules = ""
        self.units = []
        fw.active_networks = lambda: self.nets
        fw.nft_load = self.loaded
        fw.history = lambda what, **data: None
        fw.network_name = lambda uuid: "Net"
        fw.systemctl = lambda *args: self.units.append(args) or True
        fw.shutil.which = lambda name: "/usr/sbin/" + name
        fw.os.makedirs = lambda path, exist_ok=False: None
        # Every server installed.
        real = os.path.exists
        self.addCleanup(setattr, fw.os.path, "exists", real)
        self.addCleanup(setattr, fw.os, "makedirs", os.makedirs)
        fw.os.path.exists = lambda p: str(p).startswith("/usr/") or real(p)

    def loaded(self, text):
        self.rules = text
        return True, ""

    def run_helper(self, *args):
        sys.argv = ["settings-firewall", *args]
        try:
            self.fw.main()
        except SystemExit as e:
            return e.code or 0
        return 0

    def config(self):
        with open(self.fw.CONFIG, encoding="utf-8") as f:
            return json.load(f)

    def state(self):
        with open(self.fw.STATE, encoding="utf-8") as f:
            return json.load(f)["networks"][0]

    def test_older_choices_stay(self):
        with open(self.fw.CONFIG, "w", encoding="utf-8") as f:
            json.dump({"enabled": True, "discovery": True, "networks": {A: "home", B: "public"},
                       "services": {"files": True, "remote": False, "ssh": False},
                       "rules": [{"id": "0123abcd", "name": "Game", "port": 25565, "proto": "tcp", "scope": "network"}]}, f)
        self.assertEqual(self.run_helper("apply"), 0)
        self.assertEqual(self.state()["trust"], "home")
        self.assertFalse(self.state()["ask"])
        self.assertIn("tcp dport 445", self.rules)
        self.assertIn("tcp dport 25565", self.rules)
        # At work neither comes along by itself.
        self.assertEqual(self.run_helper("trust", A, "work"), 0)
        self.assertEqual(self.config()["networks"], {A: "work", B: "public"})
        self.assertNotIn("tcp dport 445", self.rules)
        self.assertNotIn("tcp dport 25565", self.rules)
        self.assertEqual(self.run_helper("rule", "0123abcd", "on", "work"), 0)
        self.assertIn("tcp dport 25565", self.rules)

    def test_who_is_asked(self):
        for network, ask in ((net(), True), (net(kind="802-11-wireless"), True), (net(kind="bluetooth"), False), (net(kind="gsm"), False),
                             (net(shared=True), False)):
            self.nets = [network]
            self.run_helper("apply")
            self.assertEqual(self.state()["ask"], ask, network)
        self.fw.usb_link = lambda dev: True
        self.nets = [net()]
        self.run_helper("apply")
        self.assertFalse(self.state()["ask"])

    def test_no_address_is_not_asked(self):
        for v4, gateways, global6, ask in (([], [], False, False), (["169.254.0.0/16"], [], False, False), (["10.0.0.0/24"], [], False, True),
                                           ([], ["fe80::1"], False, False), (["169.254.0.0/16"], ["fe80::1"], False, False),
                                           ([], [], True, False), ([], ["fe80::1"], True, True)):
            self.nets = [dict(net(), v4=v4, gateways=gateways, global6=global6)]
            self.run_helper("apply")
            self.assertEqual(self.state()["ask"], ask, (v4, gateways, global6))

    def test_closed_without_an_answer(self):
        self.run_helper("apply")
        self.assertIn("5353", self.rules)
        self.assertEqual(self.run_helper("keep-public", A, "closed"), 0)
        self.assertNotIn("5353", self.rules)
        self.assertEqual((self.state()["trust"], self.state()["ask"]), ("unanswered", True))
        self.assertEqual(self.run_helper("keep-public", A, "chosen"), 0)
        self.assertEqual((self.state()["trust"], self.state()["ask"]), ("public", False))

    def test_keep_public_never_undoes_a_choice(self):
        for kind in ("home", "work", "public"):
            self.run_helper("trust", A, kind)
            self.assertNotEqual(self.run_helper("keep-public", A, "closed"), 0)
            self.assertEqual(self.config()["networks"][A], kind)

    def test_services_are_kept_apart(self):
        self.run_helper("trust", A, "work")
        self.assertEqual(self.run_helper("service", "files", "on", "work"), 0)
        self.assertIn("tcp dport 445", self.rules)
        self.assertFalse(self.config()["services"]["files"])
        self.run_helper("service", "files", "on")
        self.units.clear()
        self.run_helper("service", "files", "off", "work")
        self.assertNotIn("tcp dport 445", self.rules)
        self.assertEqual(self.units, [], "home still wants the server")
        self.run_helper("service", "files", "off")
        self.assertIn(("disable", "--now", "smbd.service"), self.units)

    def test_linked_devices_at_work(self):
        self.run_helper("trust", A, "work")
        self.assertNotIn("1716", self.rules)
        self.assertEqual(self.run_helper("service", "link", "on", "work"), 0)
        self.assertIn("tcp dport 1716", self.rules)
        self.assertNotIn("1719", self.rules)
        self.assertNotEqual(self.run_helper("service", "link", "on"), 0)

    def test_link_word_says_what_the_rules_do(self):
        # What Settings > Linked devices goes by, against the rules, also at
        # Maximum protection.
        for level in ("standard", "maximum"):
            with open(self.fw.LEVEL_FILE, "w", encoding="utf-8") as f:
                f.write(level)
            for trust in ("", "unanswered", "public", "work", "work+", "home"):
                cfg = {"networks": {A: trust.rstrip("+")} if trust else {}, "work": {"link": trust == "work+"}}
                with open(self.fw.CONFIG, "w", encoding="utf-8") as f:
                    json.dump(cfg, f)
                self.assertEqual(self.run_helper("apply"), 0)
                self.assertEqual(self.state()["link"], "open" if trust in ("work+", "home") else "closed", (level, trust))
                for port in ("tcp dport 1716", "tcp dport 1717", "udp dport 1718"):
                    self.assertEqual(port in self.rules, self.state()["link"] == "open", (level, trust, port))

    def test_link_word_is_for_networks_to_meet_on(self):
        for network in (net(kind="bluetooth"), net(shared=True), dict(net(), v4=[])):
            self.nets = [network]
            self.run_helper("apply")
            self.assertEqual(self.state()["link"], "", network)
        self.nets = [net()]
        self.fw.usb_link = lambda dev: True
        self.run_helper("apply")
        self.assertEqual(self.state()["link"], "")
        self.assertIn("tcp dport 1717", self.rules, "a phone's cable is always let in")

    def test_port_added_at_work(self):
        self.run_helper("trust", A, "work")
        self.assertEqual(self.run_helper("allow", "Web", "8080", "tcp", "network", "-", "forever", "work"), 0)
        self.assertIn("tcp dport 8080", self.rules)
        self.run_helper("trust", A, "home")
        self.assertNotIn("tcp dport 8080", self.rules)

    def test_nonsense_is_refused(self):
        for args in (("trust", A, "office"), ("keep-public", A, "home"), ("keep-public", "../x", "chosen"), ("service", "files", "on", "home")):
            self.assertNotEqual(self.run_helper(*args), 0, args)


if __name__ == "__main__":
    unittest.main()
