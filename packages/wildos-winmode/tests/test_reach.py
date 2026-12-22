"""Keeping one Windows app off the internet: what is blocked, what Windows is
told, and that nothing counts as blocked until Windows has confirmed it."""

import json
import os
import re
import shutil
import subprocess
import tempfile
import time
import unittest
from unittest import mock

from winmode import qga, reach

HERE = os.path.dirname(os.path.abspath(__file__))
OFFICE = r"C:\Program Files\Microsoft Office\root\Office16"
SLACK = r"C:\Users\wild\AppData\Local\slack\slack.exe"
CALC = "Microsoft.WindowsCalculator_8wekyb3d8bbwe!App"
REGISTRY = {
    "word": {"name": "Word", "target": OFFICE + r"\WINWORD.EXE"},
    "excel": {"name": "Excel", "target": OFFICE + r"\EXCEL.EXE"},
    "slack": {"name": "Slack", "target": SLACK},
    "calculator": {"name": "Calculator", "target": "shell:AppsFolder\\" + CALC, "aumid": CALC},
}


class What(unittest.TestCase):
    def test_a_folder_is_only_blocked_when_it_is_the_apps_own(self):
        own = lambda t, *others: reach.own_folder(t, others)
        self.assertEqual(own(SLACK), SLACK.rpartition("\\")[0])
        self.assertEqual(own(r"C:\Program Files\Adobe\Acrobat DC\Acrobat\Acrobat.exe"), r"C:\Program Files\Adobe\Acrobat DC\Acrobat")
        self.assertEqual(own(OFFICE + r"\WINWORD.EXE", OFFICE + r"\EXCEL.EXE"), "")
        for shared in (r"C:\a.exe", r"C:\Windows\System32\cmd.exe", r"C:\Program Files\a.exe", r"C:\Program Files (x86)\a.exe",
                       r"C:\Users\wild\Desktop\a.exe", r"C:\Users\wild\Downloads\a.exe", r"C:\Users\wild\AppData\Local\a.exe",
                       r"C:\Users\wild\AppData\Local\Programs\a.exe", r"C:\Users\wild\AppData\Local\Microsoft\WindowsApps\a.exe",
                       r"C:\Program Files\Common Files\a.exe", r"D:\Games\a.exe", r"C:\Program Files\Wild OS\a.exe"):
            self.assertEqual(own(shared), "", shared)

    def test_paths_that_could_mean_something_else_are_refused(self):
        self.assertTrue(reach.valid_program(r"C:\Program Files\A & B's $(app)\it;s.exe"))
        for bad in ("", "calc.exe", r"\\server\share\a.exe", r"C:\a\..\b.exe", r"C:\%windir%\a.exe", "C:\\a\n\\b.exe", r"C:\a*.exe",
                    r'C:\a".exe', r"C:\a.bat", "C:\\" + "a" * 500 + ".exe", None, 5):
            self.assertFalse(reach.valid_program(bad), bad)
        self.assertIsNone(reach.record("x", {"x": {"name": "x", "target": r"C:\%a%\b.exe"}}))

    def test_the_store_apps_identity_is_the_one_windows_gives_it(self):
        # Calculator's, as Windows' own firewall lists it.
        self.assertEqual(reach.package_sid(reach.family(CALC)),
                         "S-1-15-2-466767348-3739614953-2700836392-1801644223-4227750657-1087833535-2488631167")
        self.assertEqual(reach.family("x'; Remove-Item"), "")

    def test_entries_for_one_program_go_together(self):
        registry = dict(REGISTRY, safe={"name": "Slack safe mode", "target": SLACK.upper()})
        self.assertEqual(reach.same_program("slack", registry), ["slack", "safe"])
        self.assertEqual(reach.same_program("calculator", registry), ["calculator"])
        self.assertEqual(reach.same_program("gone", registry), [])

    def test_a_moved_or_renamed_program_takes_its_block_along(self):
        known = {"slack": reach.record("slack", REGISTRY)}
        self.assertEqual(reach.updates(REGISTRY, known), [])
        moved = {"slack": {"name": "Slack", "target": r"C:\Program Files\Slack\slack.exe"}}
        self.assertEqual(reach.updates(moved, known)[0]["target"], r"C:\Program Files\Slack\slack.exe")
        renamed = {"slack-5": {"name": "Slack 5", "target": SLACK}}
        self.assertEqual((reach.updates(renamed, known)[0]["id"], reach.updates(renamed, known)[0]["was"]), ("slack-5", "slack"))
        # Uninstalled: nothing to change, the choice is kept.
        self.assertEqual(reach.updates({"word": REGISTRY["word"]}, known), [])

    def test_what_windows_is_sent_holds_no_names(self):
        entry = dict(reach.record("word", REGISTRY), name="'; Remove-Item C:\\ #", blocked=True)
        sent = reach.wanted({"word": entry, "gone": {"target": SLACK, "blocked": False}})
        self.assertNotIn(b"Remove-Item", sent)
        apps = json.loads(sent)["apps"]
        self.assertEqual(len(apps), 1)
        self.assertRegex(apps[0]["key"], "^[0-9a-f]{16}$")
        self.assertNotEqual(reach.key("word"), reach.key("word-2"))


class Life:
    vm_state = "running"

    def hold(self, *args):
        pass


class FakeService:
    domain = "test"

    def __init__(self, entries=None):
        self.state = {"internet": entries} if entries else {}
        self.life = Life()
        self.link = mock.Mock(connected=True)
        self.save_state = mock.Mock()
        self.changed = mock.Mock()
        self.schedule_idle = mock.Mock()


def answer(entries, **changes):
    apps = {reach.key(i): dict({"ok": True, "found": True, "programs": 3, "reason": ""}, **changes.pop(i, {}))
            for i, e in entries.items() if e.get("blocked")}
    return json.dumps(dict({"v": 1, "firewall": True, "left": 0, "error": "", "apps": apps}, **changes))


class InForce(unittest.TestCase):
    def setUp(self):
        self.svc = FakeService()
        self.reach = reach.InternetAccess(self.svc, lambda *a: None)
        self.out = lambda entries: answer(entries)
        self.fail = None
        self.sent = []

        def apply(entries, timeout):
            self.sent.append(entries)
            if self.fail:
                raise self.fail
            return reach.results(entries, self.out(entries))
        self.reach.apply = apply
        self.jobs = []
        p = mock.patch.object(reach.dbusutil, "in_thread", lambda fn, *a, done: self.jobs.append((fn, a, done)))
        p.start()
        self.addCleanup(p.stop)
        p = mock.patch.object(reach.GLib, "idle_add", lambda fn: fn())
        p.start()
        self.addCleanup(p.stop)

    def work(self):
        while self.jobs:
            fn, args, done = self.jobs.pop(0)
            try:
                result = fn(*args)
            except Exception as e:
                result = e
            done(result)

    def block(self, app="slack", on=True):
        return self.reach.change(json.dumps([dict(reach.record(app, REGISTRY), blocked=on)]))

    def state(self, app="slack"):
        return self.reach.status().get(app, {}).get("state")

    def test_blocked_only_once_windows_says_so(self):
        self.assertEqual(self.block(), "")
        self.assertEqual(self.state(), "checking")
        self.work()
        self.assertEqual(self.state(), "blocked")
        self.block(on=False)
        self.assertEqual(self.state(), "unblocking")
        self.work()
        self.assertIsNone(self.state())

    def test_every_way_it_can_fail_is_not_in_force(self):
        cases = {"no-answer": lambda e: "", "firewall-off": lambda e: answer(e, firewall=False),
                 "missing": lambda e: answer(e, slack={"ok": True, "found": False}),
                 "refused": lambda e: answer(e, slack={"ok": False, "reason": "made up"}),
                 "too-many": lambda e: answer(e, slack={"ok": False, "reason": "too-many"})}
        self.block()
        for reason, out in cases.items():
            self.out = out
            self.reach.run()
            self.work()
            s = self.reach.status()["slack"]
            self.assertEqual((s["state"], s["reason"]), ("failed", reason))
        for out in ('{"v":1,"firewall":true,"apps":{}}', "[]", '{"v":2}', "null", '{"v":1,"apps":[]}'):
            self.out = lambda e, out=out: out
            self.reach.run()
            self.work()
            self.assertEqual(self.state(), "failed", out)
        self.fail = TimeoutError("slow")
        self.reach.run()
        self.work()
        self.assertEqual(self.state(), "failed")

    def test_a_block_that_stops_holding_is_no_longer_shown_as_held(self):
        self.block()
        self.work()
        self.out = lambda e: answer(e, firewall=False)
        self.reach.tried_at = time.monotonic() - reach.RECHECK_S - 1
        self.reach.slow_check()
        self.work()
        self.assertEqual(self.state(), "failed")

    def test_windows_off_waits_and_is_made_before_the_app_opens(self):
        self.svc.life.vm_state = "shut off"
        self.block()
        self.assertEqual((self.state(), self.jobs), ("pending", []))
        # Nothing was ever made in Windows, so allowing it again is done.
        self.block(on=False)
        self.assertIsNone(self.state())
        self.block()
        self.svc.life.vm_state = "running"
        self.reach.before_app()
        self.assertEqual(self.state(), "blocked")
        self.reach.before_app()
        self.assertEqual(len(self.sent), 1)

    def test_a_failure_does_not_hold_up_every_launch(self):
        self.fail = RuntimeError("no")
        self.block()
        self.reach.before_app()
        self.reach.before_app()
        self.assertEqual(len(self.sent), 1)
        self.assertEqual(self.state(), "failed")

    def test_each_start_of_windows_confirms_it_again(self):
        self.block()
        self.work()
        self.svc.life.vm_state = "shut off"
        self.reach.stopped()
        self.assertEqual(self.state(), "blocked")
        self.svc.life.vm_state = "running"
        self.assertEqual(self.state(), "checking")
        self.reach.run()
        self.work()
        self.assertEqual(self.state(), "blocked")

    def test_changed_while_windows_was_being_asked(self):
        self.block()
        self.block(on=False)
        self.assertEqual(len(self.jobs), 1)
        self.work()
        self.assertIsNone(self.state())
        self.assertEqual([list(s.values())[0]["blocked"] for s in self.sent], [True, False])

    def test_allowing_again_waits_until_the_rules_are_gone(self):
        self.block()
        self.work()
        self.out = lambda e: answer(e, left=2)
        self.block(on=False)
        self.work()
        self.assertEqual(self.state(), "unblock-failed")
        self.svc.life.vm_state = "shut off"
        self.assertEqual(self.state(), "unblock-pending")

    def test_a_new_program_file_has_the_rules_looked_at_again(self):
        self.block()
        self.work()
        new = SLACK.replace("slack.exe", r"app-4.2\slack.exe")
        self.reach.windows_open([OFFICE + r"\EXCEL.EXE", None])
        self.assertEqual(self.jobs, [])
        self.reach.windows_open([new])
        self.assertEqual(len(self.jobs), 1)
        self.work()
        self.reach.windows_open([new])
        self.assertEqual(self.jobs, [])
        store = r"C:\Program Files\WindowsApps\Microsoft.WindowsCalculator_11.2_x64__8wekyb3d8bbwe\CalculatorApp.exe"
        self.assertTrue(reach.InternetAccess.belongs(store.lower(), {"aumid": CALC}))
        self.assertFalse(reach.InternetAccess.belongs(SLACK.lower(), {"aumid": CALC}))

    def test_a_renamed_app_stays_blocked(self):
        self.block()
        self.work()
        rec = dict(reach.record("slack", REGISTRY), id="slack-5", was="slack")
        self.assertEqual(self.reach.change(json.dumps([rec])), "")
        self.work()
        self.assertEqual(list(self.reach.status()), ["slack-5"])
        self.assertEqual(self.state("slack-5"), "blocked")

    def test_records_that_make_no_sense_change_nothing(self):
        for bad in ("", "{}", "[1]", '[{"id":"../x","blocked":true}]', json.dumps([{"id": "x", "target": "x.exe", "blocked": True}]),
                    json.dumps([{"id": "x", "target": SLACK, "folder": "C:\\Windows", "blocked": True}])):
            self.assertNotEqual(self.reach.change(bad), "", bad)
        self.assertEqual(self.svc.state, {})
        # Bringing an app up to date never blocks one that wasn't.
        self.assertEqual(self.reach.change(json.dumps([reach.record("slack", REGISTRY)])), "")
        self.assertEqual(self.reach.status(), {})

    def test_nothing_is_run_in_a_windows_with_no_blocked_app(self):
        self.reach.run()
        self.reach.before_app()
        self.reach.slow_check()
        self.reach.windows_open([SLACK])
        self.assertEqual((self.jobs, self.sent), ([], []))

    def test_what_is_run_in_windows(self):
        entries = {"slack": dict(reach.record("slack", REGISTRY), blocked=True)}
        r = reach.InternetAccess(self.svc, lambda *a: None)
        files, scripts = {}, []
        with mock.patch.object(reach.config, "DATA", os.path.join(HERE, "..")), \
                mock.patch.object(qga, "write_file", lambda d, p, data: files.update({p: data})), \
                mock.patch.object(qga, "powershell", lambda d, s, t: (scripts.append(s), (0, answer(entries), ""))[1]):
            self.assertTrue(r.apply(entries, 5)["slack"]["ok"])
        self.assertEqual(json.loads(files[reach.FOLDER + r"\internet.json"])["apps"][0]["target"], SLACK)
        self.assertFalse(any("slack" in s for s in scripts))


class Agent(unittest.TestCase):
    def make(self, internet):
        from winmode import agent
        a = agent.Agent.__new__(agent.Agent)
        a.registry = dict(REGISTRY)
        a.host = {"internet": internet, "vm": "running"}
        a.internet_sent, a.internet_told, a.internet_looked = None, set(), -agent.INTERNET_LOOK_S
        a.calls, a.told = [], []
        a.call = lambda method, args=None, signature=None, done=None: a.calls.append((method, json.loads(args[0])))
        a.notify = a.told.append
        a.m_refresh = mock.Mock()
        return a

    def test_a_block_that_fails_is_said_once_until_it_holds(self):
        entry = dict(reach.record("slack", REGISTRY), state="failed", reason="missing")
        a = self.make({"slack": entry})
        a.follow_internet()
        a.follow_internet()
        self.assertEqual(len(a.told), 1)
        self.assertIn("Slack", a.told[0])
        a.m_refresh.assert_called_once()
        entry["state"] = "blocked"
        a.follow_internet()
        entry["state"] = "failed"
        a.follow_internet()
        self.assertEqual(len(a.told), 2)
        self.assertEqual(a.calls, [])

    def test_settings_switch(self):
        a = self.make({})
        a.m_set_app_internet(None, "word", False, mock.Mock())
        method, records = a.calls[0]
        self.assertEqual((method, records[0]["blocked"], records[0]["folder"]), ("InternetAccess", True, ""))
        self.assertNotEqual(a.m_set_app_internet(None, "gone", False, mock.Mock()), "")
        a.registry["odd"] = {"name": "Odd", "target": r"C:\%x%\a.exe"}
        self.assertIsInstance(a.m_set_app_internet(None, "odd", False, mock.Mock()), str)
        self.assertEqual(len(a.calls), 1)
        a = self.make({"gone": {"name": "Gone", "state": "blocked", "target": SLACK + "x"}})
        a.m_set_app_internet(None, "gone", True, mock.Mock())
        self.assertEqual(a.calls[0][1], [{"id": "gone", "blocked": False}])

    def test_status_never_calls_an_unknown_app_blocked(self):
        a = self.make({"slack": {"name": "Slack", "state": "failed", "reason": "refused"}})
        self.assertEqual(a.app_internet("slack")["internet"], "failed")
        self.assertEqual(a.app_internet("word")["internet"], "allowed")


@unittest.skipUnless(shutil.which("pwsh"), "needs PowerShell")
class Rules(unittest.TestCase):
    """guest/internet.ps1 itself, with stand-ins for Windows' firewall."""

    def run_case(self, case, apps, files=(), package=""):
        with tempfile.TemporaryDirectory() as d:
            for f in files:
                os.makedirs(os.path.dirname(os.path.join(d, f)), exist_ok=True)
                open(os.path.join(d, f), "w").close()
            script = os.path.join(d, "internet.ps1")
            shutil.copy(os.path.join(HERE, "..", "guest", "internet.ps1"), script)
            apps = [{k: v.replace("@", d) for k, v in a.items()} for a in apps]
            with open(os.path.join(d, "internet.json"), "w") as f:
                json.dump({"apps": apps}, f)
            env = dict(os.environ, PACKAGE_FOLDER=os.path.join(d, package) if package else "")
            p = subprocess.run(["pwsh", "-NoProfile", "-File", os.path.join(HERE, "internet_rules.ps1"), script, case],
                               capture_output=True, text=True, env=env, timeout=120)
            lines = [json.loads(x) for x in p.stdout.splitlines()]
            self.assertEqual(len(lines), 3, p.stdout + p.stderr)
            return lines

    APP = {"key": "a" * 16, "target": "@/app/it's $(x).exe", "folder": "@/app", "family": "", "sid": ""}
    FILES = ("app/it's $(x).exe", "app/v2/helper.exe", "app/readme.txt")

    def test_made_once_and_confirmed(self):
        first, second, after = self.run_case("", [self.APP], self.FILES)
        self.assertEqual(first, second)
        self.assertEqual(first["apps"]["a" * 16], {"ok": True, "found": True, "programs": 2, "reason": ""})
        self.assertTrue(first["firewall"])
        self.assertEqual((after["first"], after["second"], len(after["rules"])), (2, 0, 3))
        for r in after["rules"]:
            self.assertTrue(r["Name"] == "Mine" or re.fullmatch("WildOS-Internet-a{16}-[0-9a-f]{16}", r["Name"]), r)

    def test_not_confirmed(self):
        for case in ("refuse", "policy"):
            first, _, _ = self.run_case(case, [self.APP], self.FILES)
            self.assertEqual((first["apps"]["a" * 16]["ok"], first["apps"]["a" * 16]["reason"]), (False, "refused"), case)
        self.assertFalse(self.run_case("off", [self.APP], self.FILES)[0]["firewall"])
        self.assertFalse(self.run_case("", [self.APP])[0]["apps"]["a" * 16]["found"])

    def test_a_rule_switched_off_in_windows_is_made_again(self):
        _, second, after = self.run_case("disabled", [self.APP], self.FILES)
        self.assertTrue(second["apps"]["a" * 16]["ok"])
        self.assertEqual(after["second"], 2)

    def test_allowed_again(self):
        first, _, after = self.run_case("stale", [])
        self.assertEqual((first["left"], first["error"], first["apps"]), (0, "", {}))
        self.assertEqual([r["Name"] for r in after["rules"]], ["Mine"])

    def test_a_store_app(self):
        app = {"key": "b" * 16, "target": "", "folder": "", "family": "Some.App_8wekyb3d8bbwe", "sid": "S-1-15-2-1"}
        first, _, after = self.run_case("", [app], ("pkg_1.0/app.exe",), "pkg_1.0")
        self.assertEqual(first["apps"]["b" * 16], {"ok": True, "found": True, "programs": 1, "reason": ""})
        self.assertEqual(sorted(r.get("Package") or "" for r in after["rules"]), ["", "", "S-1-15-2-1"])
        self.assertFalse(self.run_case("", [app])[0]["apps"]["b" * 16]["found"])

    def test_a_damaged_list_confirms_nothing(self):
        first, _, _ = self.run_case("", [dict(self.APP, key="'; x")], self.FILES)
        self.assertEqual((first["error"], first["apps"], first["firewall"]), ("failed", {}, False))


if __name__ == "__main__":
    unittest.main()
