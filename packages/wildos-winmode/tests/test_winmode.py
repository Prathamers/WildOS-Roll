import base64
import io
import json
import os
import struct
import tempfile
import time
import unittest
import unittest.mock

from winmode import compat, config, firewall, guestlink, launchers, lifecycle, paths, rdp, theme, windows

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.join(HERE, "..", "data")


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


class Lifecycle(unittest.TestCase):
    def test_states_from_libvirt(self):
        self.assertEqual(lifecycle.state_from_vm(""), lifecycle.NOT_INSTALLED)
        self.assertEqual(lifecycle.state_from_vm("", setting_up=True), lifecycle.SETTING_UP)
        self.assertEqual(lifecycle.state_from_vm("running"), lifecycle.RUNNING)
        self.assertEqual(lifecycle.state_from_vm("paused"), lifecycle.PAUSED)
        self.assertEqual(lifecycle.state_from_vm("saved"), lifecycle.SAVED)
        self.assertEqual(lifecycle.state_from_vm("shut off"), lifecycle.STOPPED)
        self.assertEqual(lifecycle.state_from_vm("crashed"), lifecycle.ERROR)
        self.assertEqual(lifecycle.state_from_vm("running", error="boom"), lifecycle.ERROR)

    def test_idle_after_sixty_seconds_without_windows(self):
        life = lifecycle.Lifecycle(60)
        life.update(0, vm_state="running", windows=2)
        self.assertIsNone(life.deadline())
        life.update(10, windows=0)
        self.assertEqual(life.deadline(), 70)
        self.assertFalse(life.due(69.9))
        self.assertTrue(life.due(70))

    def test_a_window_opening_stops_the_timer(self):
        life = lifecycle.Lifecycle(60)
        life.update(0, vm_state="running", windows=0)
        life.update(30, windows=1)
        self.assertIsNone(life.deadline())
        life.update(40, windows=0)
        self.assertEqual(life.deadline(), 100)

    def test_the_connection_does_not_keep_windows_running(self):
        life = lifecycle.Lifecycle(60)
        life.update(0, vm_state="running", windows=0, connection=True)
        self.assertEqual(life.deadline(), 60)

    def test_holds_keep_it_running(self):
        life = lifecycle.Lifecycle(60)
        life.update(0, vm_state="running", windows=0)
        life.hold(5, "launch")
        self.assertIsNone(life.deadline())
        life.hold(8, "launch", False)
        self.assertEqual(life.deadline(), 68)

    def test_no_timer_unless_running(self):
        life = lifecycle.Lifecycle(60)
        life.update(0, vm_state="paused", windows=0)
        self.assertIsNone(life.deadline())

    def test_policy(self):
        gb = 1024 ** 3
        self.assertEqual(lifecycle.idle_action("keep", True, 1, 100), lifecycle.PAUSE)
        self.assertEqual(lifecycle.idle_action("save", False, 90, 100), lifecycle.SAVE)
        self.assertEqual(lifecycle.idle_action("automatic", False, 8 * gb, 16 * gb), lifecycle.PAUSE)
        self.assertEqual(lifecycle.idle_action("automatic", True, 8 * gb, 16 * gb), lifecycle.SAVE)
        self.assertEqual(lifecycle.idle_action("automatic", False, 1 * gb, 16 * gb), lifecycle.SAVE)
        # 3 GB of 16 free used to save Windows to disk (the old quarter).
        self.assertEqual(lifecycle.idle_action("automatic", False, 3 * gb, 16 * gb), lifecycle.PAUSE)
        self.assertEqual(lifecycle.idle_action("automatic", False, 4 * gb, 16 * gb), lifecycle.PAUSE)
        self.assertEqual(lifecycle.idle_action("automatic", False, 8 * gb, 16 * gb, mem_pressure=True), lifecycle.SAVE)
        # "Shut down Windows" in Settings: whatever the memory or power.
        self.assertEqual(lifecycle.idle_action("shutdown", True, 1, 100), lifecycle.SHUTDOWN)
        self.assertEqual(lifecycle.idle_action("shutdown", False, 8 * gb, 16 * gb), lifecycle.SHUTDOWN)
        self.assertIn("shutdown", config.OPTION_KEYS["when_idle"])

    def test_paused_guest_is_saved_when_power_goes(self):
        life = lifecycle.Lifecycle(60)
        life.update(0, vm_state="paused")
        self.assertIsNone(life.reconsider_paused("automatic", False, 8, 16))
        self.assertEqual(life.reconsider_paused("automatic", True, 8, 16), lifecycle.SAVE)
        self.assertIsNone(life.reconsider_paused("keep", True, 8, 16))

    def test_long_pause_goes_to_disk_under_automatic_only(self):
        life = lifecycle.Lifecycle(60)
        life.update(0, vm_state="paused")
        long = lifecycle.SAVE_AFTER_PAUSED
        gb = 1024 ** 3
        self.assertIsNone(life.reconsider_paused("automatic", False, 4 * gb, 16 * gb, paused_seconds=long - 1))
        self.assertEqual(life.reconsider_paused("automatic", False, 4 * gb, 16 * gb, paused_seconds=long), lifecycle.SAVE)
        # Memory aplenty: a long break still comes back from memory.
        self.assertIsNone(life.reconsider_paused("automatic", False, 40 * gb, 64 * gb, paused_seconds=long * 10))
        self.assertIsNone(life.reconsider_paused("automatic", False, 8, 16, paused_seconds=None))
        self.assertIsNone(life.reconsider_paused("keep", False, 8, 16, paused_seconds=long * 10))
        life.update(1, vm_state="running")
        self.assertIsNone(life.reconsider_paused("automatic", False, 8, 16, paused_seconds=long))


class Paths(unittest.TestCase):
    def setUp(self):
        self.home = tempfile.mkdtemp()
        os.makedirs(os.path.join(self.home, ".config"))
        with open(os.path.join(self.home, ".config", "user-dirs.dirs"), "w") as f:
            f.write('XDG_DOCUMENTS_DIR="$HOME/Dokumente"\nXDG_DOWNLOAD_DIR="$HOME/Downloads"\n')
        for d in ("Dokumente/Work", "Downloads", "Elsewhere"):
            os.makedirs(os.path.join(self.home, d))

    def test_user_folders_map_to_the_drive(self):
        m = paths.folder_map(["Documents", "Downloads"], "/var/lib/wildos/winmode/share", self.home)
        self.assertEqual(m["Documents"], os.path.join(self.home, "Dokumente"))
        f = os.path.join(self.home, "Dokumente", "Work", "Budget 2027.xlsx")
        self.assertEqual(paths.to_guest(f, m), "Z:\\Documents\\Work\\Budget 2027.xlsx")
        self.assertIsNone(paths.to_guest(os.path.join(self.home, "Elsewhere", "a.docx"), m))
        self.assertIsNone(paths.to_guest(os.path.join(self.home, "Dokumente2", "a.docx"), m))

    def test_a_share_root_in_the_home_folder_holds_the_folders(self):
        root = os.path.join(self.home, "winmode-proof")
        m = paths.folder_map(["Documents"], root, self.home)
        self.assertEqual(m["Documents"], os.path.join(root, "Documents"))

    def test_copy_into_picks_a_free_name(self):
        src = os.path.join(self.home, "Elsewhere", "a.docx")
        with open(src, "w") as f:
            f.write("x")
        dest = os.path.join(self.home, "Dokumente")
        self.assertEqual(os.path.basename(paths.copy_into(src, dest)), "a.docx")
        self.assertEqual(os.path.basename(paths.copy_into(src, dest)), "a (2).docx")


class Launchers(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        os.environ["XDG_DATA_HOME"] = os.path.join(self.dir, "data")
        os.environ["XDG_CONFIG_HOME"] = os.path.join(self.dir, "config")

    def test_office_apps_get_their_ids_and_types(self):
        a = launchers.describe({"name": "Word", "target": r"C:\Program Files\Microsoft Office\root\Office16\WINWORD.EXE"})
        self.assertEqual(a["id"], "word")
        self.assertIn("application/vnd.openxmlformats-officedocument.wordprocessingml.document", a["mime"])
        b = launchers.describe({"name": "Invoice Maker 2", "target": r"C:\Program Files\IM\im.exe"})
        self.assertEqual(b["id"], "invoice-maker-2")
        self.assertEqual(b["mime"], [])

    def test_entry(self):
        a = launchers.describe({"name": "Excel", "target": r"C:\X\EXCEL.EXE"})
        text = launchers.entry_text(a, "wildos-winmode-excel")
        self.assertIn("Exec=wildos-winmode launch excel %F\n", text)
        self.assertIn("StartupWMClass=wildos-winmode-excel\n", text)
        self.assertIn("X-WildOS-Engine=windows-mode\n", text)
        self.assertNotIn("X-WildOS-WindowsMode", text)

    def test_windows_map_to_apps_by_program(self):
        reg = {"word": {"target": r"C:\Program Files\Microsoft Office\root\Office16\WINWORD.EXE"},
               "invoice": {"target": r"C:\Program Files\IM\im.exe"}}
        self.assertEqual(launchers.app_id_for_image(r"c:\program files\microsoft office\root\office16\winword.exe", reg), "word")
        self.assertEqual(launchers.app_id_for_image(r"D:\Other\IM.EXE", reg), "invoice")
        self.assertEqual(launchers.app_id_for_image(r"C:\Program Files\Microsoft Office\root\Office16\EXCEL.EXE", reg), "excel")
        self.assertEqual(launchers.app_id_for_image(r"C:\Tools\New Thing.exe", reg), "new-thing")
        self.assertTrue(launchers.is_shell(r"C:\Windows\System32\rdpinit.exe"))
        self.assertFalse(launchers.is_shell(r"C:\X\WINWORD.EXE"))

    def test_open_windows_for_the_taskbar_panel(self):
        reg = {"word": {"name": "Word", "target": r"C:\O\WINWORD.EXE"}}
        ws = [{"image": r"C:\O\WINWORD.EXE", "title": "Quarterly report.docx - Word", "owner": 0},
              {"image": r"C:\O\WINWORD.EXE", "title": "Save As", "owner": 4242},
              {"image": r"C:\Windows\System32\rdpinit.exe", "title": "", "owner": 0},
              {"image": r"C:\Tools\notepad.exe", "title": "Notepad", "owner": 0}]
        self.assertEqual(launchers.open_windows(ws, reg), [
            {"id": "word", "name": "Word", "icon": "wildos-winmode-word", "title": "Quarterly report.docx", "installed": True},
            {"id": "notepad", "name": "Notepad", "icon": "wildos-windows-app", "title": "", "installed": False}])
        self.assertEqual(launchers.document_title("Budget 2027.xlsx - Excel", "Excel"), "Budget 2027.xlsx")
        self.assertEqual(launchers.document_title("Report - Draft - Word", "Microsoft Word"), "Report - Draft")
        self.assertEqual(launchers.document_title("Pay - Slip", "Invoices"), "Pay - Slip")

    def test_last_app(self):
        reg = {"word": {}, "excel": {}}
        self.assertEqual(launchers.last_app(reg, "excel", {"word": 9}), "excel")
        self.assertEqual(launchers.last_app(reg, "gone", {"word": 9, "excel": 2, "gone": 50}), "word")
        self.assertIsNone(launchers.last_app(reg, None, {}))

    def test_write_all_makes_and_removes_entries(self):
        reg = launchers.write_all([{"name": "Word", "target": r"C:\O\WINWORD.EXE"}, {"name": "Old", "target": r"C:\O\old.exe"}])
        apps = os.path.join(self.dir, "data", "applications")
        self.assertTrue(os.path.exists(os.path.join(apps, "wildos-winmode-old.desktop")))
        reg = launchers.write_all([{"name": "Word", "target": r"C:\O\WINWORD.EXE"}])
        self.assertEqual(sorted(reg), ["word"])
        self.assertFalse(os.path.exists(os.path.join(apps, "wildos-winmode-old.desktop")))
        self.assertTrue(os.path.exists(os.path.join(apps, "wildos-winmode-word.desktop")))

    def test_icon_from_ico(self):
        from PIL import Image
        img = Image.new("RGBA", (48, 48), (200, 30, 30, 255))
        buf = io.BytesIO()
        img.save(buf, "ICO", sizes=[(16, 16), (48, 48)])
        png = launchers.icon_png(base64.b64encode(buf.getvalue()).decode())
        self.assertEqual(Image.open(io.BytesIO(png)).size, (256, 256))
        self.assertIsNone(launchers.icon_png("not base64 at all"))

    def test_store_apps_get_entries_and_icons(self):
        # wild-guest sends a Store app's logo as a one-image .ico holding
        # the PNG (Icons.FromPng), 0 in the entry meaning 256.
        from PIL import Image

        def ico_of_png(size):
            buf = io.BytesIO()
            Image.new("RGBA", (size, size), (0, 120, 212, 255)).save(buf, "PNG")
            png = buf.getvalue()
            side = 0 if size >= 256 else size
            return base64.b64encode(struct.pack("<HHHBBBBHHII", 0, 1, 1, side, side, 0, 0, 1, 32, len(png), 22) + png).decode()

        for size in (256, 176, 44):
            self.assertEqual(Image.open(io.BytesIO(launchers.icon_png(ico_of_png(size)))).size, (256, 256))
        outlook = {"name": "Outlook (new)", "aumid": "Microsoft.OutlookForWindows_8wekyb3d8bbwe!Microsoft.OutlookforWindows",
                   "target": r"C:\Program Files\WindowsApps\Microsoft.OutlookForWindows_1.2025.1.0_x64__8wekyb3d8bbwe\olk.exe",
                   "arguments": "", "icon": ico_of_png(256)}
        shared = {"name": "Teams Classroom", "aumid": "Contoso.Teams_abcdefghjkmnp!Classroom",
                  "target": r"shell:AppsFolder\Contoso.Teams_abcdefghjkmnp!Classroom", "arguments": ""}
        reg = launchers.write_all([{"name": "Word", "target": r"C:\O\WINWORD.EXE"}, outlook, shared])
        self.assertEqual(sorted(reg), ["outlook-new", "teams-classroom", "word"])
        self.assertEqual(reg["outlook-new"]["aumid"], outlook["aumid"])
        apps = os.path.join(self.dir, "data", "applications")
        with open(os.path.join(apps, "wildos-winmode-outlook-new.desktop")) as f:
            text = f.read()
        self.assertIn("Exec=wildos-winmode launch outlook-new %F\n", text)
        self.assertIn("Icon=wildos-winmode-outlook-new\n", text)
        self.assertNotIn("MimeType", text)
        # The Store updates an app into a folder of a new version; its
        # windows still belong to the app.
        newer = r"C:\Program Files\WindowsApps\Microsoft.OutlookForWindows_1.2026.3.0_x64__8wekyb3d8bbwe\olk.exe"
        self.assertEqual(launchers.app_id_for_image(newer, reg), "outlook-new")
        # A frame-hosted app's window belongs to ApplicationFrameHost;
        # wild-guest reports the app inside it by AUMID.
        self.assertEqual(launchers.app_id_for_aumid("contoso.teams_abcdefghjkmnp!classroom", reg), "teams-classroom")
        self.assertIsNone(launchers.app_id_for_aumid("Other.App_abcdefghjkmnp!App", reg))
        self.assertIsNone(launchers.app_id_for_aumid(None, reg))

    def test_mime_defaults_merge(self):
        path = os.path.join(self.dir, "mimeapps.list")
        with open(path, "w") as f:
            f.write("[Added Associations]\ntext/plain=kate.desktop;\n\n[Default Applications]\ntext/plain=kate.desktop;\n"
                    "application/msword=libreoffice-writer.desktop;\n")
        shipped = launchers.shipped_defaults(os.path.join(DATA, "mimeapps.list"))
        self.assertEqual(shipped["application/msword"], "wildos-winmode-word.desktop")
        reg = {"word": {}}
        launchers.set_defaults(reg, True, shipped, path)
        text = read(path)
        self.assertIn("application/msword=wildos-winmode-word.desktop;", text)
        self.assertNotIn("libreoffice-writer", text)
        self.assertIn("text/plain=kate.desktop;", text)
        self.assertNotIn("excel", text)
        launchers.set_defaults(reg, False, shipped, path)
        text = read(path)
        self.assertNotIn("wildos-winmode", text)
        self.assertIn("[Added Associations]\ntext/plain=kate.desktop;", text)

    def test_mime_defaults_without_a_file(self):
        path = os.path.join(self.dir, "new", "mimeapps.list")
        launchers.set_defaults({"word": {}}, True, {"application/msword": "wildos-winmode-word.desktop"}, path)
        self.assertEqual(read(path), "[Default Applications]\napplication/msword=wildos-winmode-word.desktop;\n")


class Guest(unittest.TestCase):
    def test_lines(self):
        self.assertEqual(guestlink.parse_line(b'{"type":"hello","version":"1"}')["version"], "1")
        self.assertIsNone(guestlink.parse_line(b"[1,2]"))
        self.assertIsNone(guestlink.parse_line(b'{"no":"type"}'))
        self.assertIsNone(guestlink.parse_line(b"\xff\xfe"))
        self.assertIsNone(guestlink.parse_line(b"x" * (guestlink.MAX_LINE + 1)))

    def test_a_hello_in_any_reply_connects(self):
        # After a reconnect the first hello can be lost; the ping's reply is
        # a hello too, and must count.
        states = []
        link = guestlink.GuestLink(lambda msg: None, states.append)
        link.sock = object()
        link._dispatch(b'{"type":"hello","version":"2","id":7}')
        self.assertTrue(link.connected)
        self.assertEqual(states, [True])
        link.sock = None

    def test_rail_class(self):
        self.assertEqual(windows.rail_handle(("RAIL", "RAIL:000301C4")), 0x301C4)
        self.assertIsNone(windows.rail_handle(("wildos-winmode-word", "wildos-winmode-word")))
        self.assertIsNone(windows.rail_handle(None))


class RemoteApp(unittest.TestCase):
    def test_arguments_carry_no_secret_and_any_file_name(self):
        args = rdp.arguments("192.168.207.10", 3389, "wild", "PC-W", "Word", r"C:\O\WINWORD.EXE", [r"Z:\Documents\a, b.docx"])
        self.assertNotIn("/p:", " ".join(args))
        app = [a for a in args if a.startswith("/app:")][0]
        self.assertEqual(app.count(","), 2)
        encoded = app.split("cmd:--start ", 1)[1]
        start = json.loads(base64.b64decode(encoded))
        self.assertEqual(len(start.pop("once")), 16)
        self.assertEqual(start, {"path": r"C:\O\WINWORD.EXE", "args": [r"Z:\Documents\a, b.docx"]})
        self.assertIn("/d:PC-W", args)
        self.assertNotIn("/wm-class", " ".join(args))

    def test_a_file_name_cannot_add_arguments(self):
        # Arguments go one per line on standard input.
        name = "x\n/drive:all,/\r\n.exe"
        args = rdp.arguments("192.168.207.10", 3389, "wild\n/drive:x,/", "PC\n/v:evil", name, r"C:\a.exe", [])
        self.assertTrue(all("\n" not in a and "\r" not in a for a in args))
        self.assertFalse(any(a.startswith("/drive") for a in args))
        app = [a for a in args if a.startswith("/app:")][0]
        self.assertEqual(app.count(","), 2)


NL = chr(10)


class NativeClient(unittest.TestCase):
    """wildos-rdp, Wild OS's own RemoteApp client, and its fallback."""

    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.client = os.path.join(self.dir, "wildos-rdp")
        # Stands in for the client: keeps its arguments and what it is given
        # on standard input.
        with open(self.client, "w") as f:
            f.write('#!/bin/sh\nprintf "%s\\n" "$@" > "$0.argv"\ncat > "$0.stdin"\n')
        os.chmod(self.client, 0o755)

    def test_the_desktop_opens_in_wildos_rdp(self):
        conn = rdp.Connection(lambda o: None, lambda: None, os.path.join(self.dir, "log", "d.log"), desktop=True)
        conn.native_client = self.client
        conn.start(["/v:192.168.207.10:3389", "/u:wild", "/title:Windows desktop"], "secret")
        self.wait(conn)
        self.assertEqual(read(self.client + ".argv").split(NL)[:2], ["--desktop", "/args-from:stdin"])
        self.assertNotIn("secret", read(self.client + ".argv"))
        self.assertEqual(read(self.client + ".stdin").splitlines()[-1], "/p:secret")

    def test_loading_arguments_are_one_line_each(self):
        args = rdp.loading_arguments("wildos-winmode-word", "Word\n/drive:all,/", "wildos-winmode-word", "Slow, really",
                                     r"C:\O\WINWORD.EXE")
        self.assertEqual(args[:2], ["--app-id", "wildos-winmode-word"])
        self.assertTrue(all("\n" not in a for a in args))
        # The name is the value of --title, never an argument of its own.
        self.assertEqual(args[args.index("--title") + 1], "Word /drive:all,/")
        self.assertEqual(args[args.index("--reason") + 1], "Slow, really")
        # The program its first window is matched by.
        self.assertEqual(args[-2:], ["--program", r"C:\O\WINWORD.EXE"])

    def wait(self, conn):
        conn.proc.wait(5)

    def test_preparing_a_session_signs_in_only(self):
        args = rdp.prepare_arguments("192.168.207.10", 3389, "wild", "PC", drive="/srv/share")
        # It must never take the session back from the connection an app
        # opens with.
        self.assertNotIn("+auto-reconnect", args)
        self.assertIn("/drive:wildos,/srv/share", args)
        self.assertFalse(any("secret" in a for a in args))
        ended = []
        proc = rdp.prepare_session(args, "secret", os.path.join(self.dir, "log", "p.log"), ended.append, native=self.client)
        proc.wait(5)
        argv = read(self.client + ".argv").split(NL)
        self.assertEqual(argv[:2], ["--prepare-session", "/args-from:stdin"])
        self.assertNotIn("secret", read(self.client + ".argv"))
        self.assertEqual(read(self.client + ".stdin").splitlines()[-1], "/p:secret")

    def test_spawned_early_then_given_the_connection(self):
        changes = []
        conn = rdp.Connection(changes.append, lambda: None, os.path.join(self.dir, "log", "c.log"))
        conn.native_client = self.client
        self.assertTrue(conn.spawn("wildos-winmode-word", "Word", "wildos-winmode-word"))
        self.assertFalse(conn.open)
        self.assertTrue(conn.running)
        self.assertFalse(conn.spawn("x", "y", "z"))
        conn.start(["/v:192.168.207.10:3389", "/u:wild"], "secret")
        self.assertTrue(changes == [True])
        self.wait(conn)
        argv = read(self.client + ".argv").split("\n")
        self.assertIn("--app-id", argv)
        self.assertEqual(argv[-2], "/args-from:stdin")
        self.assertNotIn("secret", read(self.client + ".argv"))
        lines = read(self.client + ".stdin").splitlines()
        self.assertEqual(lines, ["/v:192.168.207.10:3389", "/u:wild", "/p:secret"])

    def test_the_connection_before_keeps_its_log(self):
        path = os.path.join(self.dir, "log", "c.log")
        conn = rdp.Connection(lambda o: None, lambda: None, path)
        conn.native_client = self.client
        conn.spawn("a", "A", "")
        conn.abandon()
        self.wait(conn)
        with open(path, "a") as f:
            f.write("why the first one ended\n")
        conn.spawn("b", "B", "")
        conn.abandon()
        self.wait(conn)
        self.assertIn("why the first one ended", read(path + ".1"))
        self.assertNotIn("why the first one ended", read(path))

    def test_abandoned_before_connecting(self):
        conn = rdp.Connection(lambda o: None, lambda: None, os.path.join(self.dir, "log", "c.log"))
        conn.native_client = self.client
        conn.spawn("wildos-winmode-word", "Word", "")
        conn.abandon()
        self.wait(conn)
        self.assertEqual(read(self.client + ".stdin"), "")
        self.assertFalse(conn.open)

    def test_the_desktop_is_never_started_early(self):
        conn = rdp.Connection(lambda o: None, lambda: None, os.path.join(self.dir, "c.log"), desktop=True)
        self.assertFalse(conn.spawn("a", "b", "c"))
        self.assertIsNone(conn.proc)

    def test_slow_reasons_say_only_what_is_known(self):
        from winmode import agent
        self.assertIn("starting up from off", agent.slow_reason("Stopped", "Word"))
        self.assertIn("Word will open", agent.slow_reason("Saved", "Word"))
        self.assertEqual(agent.slow_reason("Running", "Word"), "")
        for text in (agent.slow_reason("Stopped", "Word"), agent.slow_reason("Saved", "Word")):
            # No technical words on screen, and no long dashes (the regex
            # escapes for U+2014 and U+2013).
            self.assertNotRegex(text, "VM|RDP|\\u2014|\\u2013")


class Reliability(unittest.TestCase):
    """Opening and closing that must never hang."""

    def test_ending_a_stuck_program_names_only_that_process(self):
        from winmode import system
        script = system.end_program_script(4242, r"C:\Windows\System32\notepad.exe")
        self.assertIn("Get-Process -Id 4242", script)
        self.assertIn("SessionId -ne 0", script)
        self.assertIn(r"-ieq 'C:\Windows\System32\notepad.exe'", script)
        # A quote in the path cannot end the string early, curly ones too.
        script = system.end_program_script(4242, "C:\\a'b\u2019c.exe")
        self.assertIn("'C:\\a''b\u2019\u2019c.exe'", script)
        for pid, image in ((0, "x.exe"), (4, "x.exe"), ("x", "x.exe"), (100, ""), (100, "a\nb.exe")):
            self.assertIsNone(system.end_program_script(pid, image))

    def test_refreshing_the_menus_never_holds_the_agent(self):
        # kbuildsycoca6 can take seconds; the agent's main loop must go on
        # answering meanwhile.
        from unittest import mock
        from winmode import launchers
        slow = lambda *a, **k: time.sleep(2)
        with mock.patch.object(launchers.subprocess, "run", slow):
            t = time.monotonic()
            launchers.refresh_menus()
            self.assertLess(time.monotonic() - t, 0.5)

    def test_a_program_that_ends_before_its_window_ends_the_wait(self):
        from unittest import mock
        from winmode import agent
        a = self.bare_agent()
        a.watched, a.ended_launches, a.windows = [], [], []
        updates = []
        a.remote = type("Remote", (), {"update": lambda self, token, stage="": updates.append((token, stage))})()
        answers = []
        a.call_json = lambda method, args=None, signature=None, done=None, timeout=600: done(answers.pop(0))
        polls = []
        with mock.patch.object(agent.GLib, "timeout_add", lambda ms, fn: polls.append(fn)):
            a.watch_launch({"token": 7, "closed": False}, r"C:\Games\Voxel.exe", [], "MagicaVoxel", "voxel")
        poll = polls[0]
        # Not yet started: not running is no news.
        answers.append({"type": "running", "running": False})
        poll()
        answers.append({"type": "running", "running": True})
        poll()
        for _ in range(agent.LAUNCH_GONE_POLLS):
            answers.append({"type": "running", "running": False})
            poll()
        self.assertEqual(updates, [(7, "ended")])
        self.assertEqual(a.ended_launches[0]["name"], "MagicaVoxel")

    def test_try_again_opens_the_same_program_again(self):
        from unittest import mock
        from winmode import agent
        a = self.bare_agent()
        cancelled, launched = [], []
        a.remote = type("Remote", (), {"cancel": lambda self, token: cancelled.append(token)})()
        a.launch = lambda path, args, name, app_id, done: launched.append((path, args, name, app_id))
        # The client's own loading window (token 0 here, 1 to the client).
        a.ended_launches = [{"window": {"token": 0}, "path": "C:/Games/Voxel.exe", "args": ["-x"], "name": "MagicaVoxel",
                             "app_id": "voxel"}]
        with mock.patch.object(agent.GLib, "timeout_add", lambda ms, fn: fn()):
            a.remote_retry(1)
        self.assertEqual(cancelled, [1])
        self.assertEqual(launched, [("C:/Games/Voxel.exe", ["-x"], "MagicaVoxel", "voxel")])
        self.assertEqual(a.ended_launches, [])

    def test_only_the_launch_result_stops_the_watch(self):
        # 16 Dec: Firefox's first window was taken over and then hidden, any
        # new window had ended the watch, and nothing noticed after that.
        from unittest import mock
        from winmode import agent
        a = self.bare_agent()
        a.watched, a.ended_launches, a.windows = [], [], [{"hwnd": 1}]
        a.remote = type("Remote", (), {"update": lambda self, token, stage="": self.fail("no update")})()
        launch = {"id": "ab12cd34", "result": None, "t0": 0}
        polls = []
        with mock.patch.object(agent.GLib, "timeout_add", lambda ms, fn: polls.append(fn)):
            a.watch_launch({"token": 7, "closed": False}, r"C:\Windows\notepad.exe", [], "Notepad", "notepad", launch)
        a.windows.append({"hwnd": 2})
        a.call_json = lambda method, args=None, signature=None, done=None, timeout=600: done({"type": "running", "running": True})
        self.assertTrue(polls[0]())
        launch["result"] = "visible"
        self.assertFalse(polls[0]())
        self.assertEqual(a.watched, [])

    def bare_agent(self):
        from winmode import agent
        a = agent.Agent.__new__(agent.Agent)
        a.queue, a.waking, a.pending, a.windows, a.loading = [], False, {}, [], {}
        a.removing, a.preparing = False, None
        a.calls = []
        a.call_json = lambda method, args=None, signature=None, done=None, timeout=600: a.calls.append((method, done))
        a.learned, a.stage_timer = {}, None
        a.remote = Remote()
        return a

    def test_graphics_reaches_settings_and_back(self):
        # Settings reads Status from this agent, not the system service, so
        # the graphics row was hidden everywhere and its choice refused.
        a = self.bare_agent()
        sent = []
        a.call = lambda method, args, sig, done: sent.append((method, args))
        defer = type("Defer", (), {"done": lambda self, r: None})()
        self.assertIs(a.m_set_option(None, "graphics", "off", defer), defer)
        self.assertEqual(sent, [("SetOption", ("graphics", "off"))])

    def test_a_launch_waiting_for_a_session_that_ended_reconnects(self):
        # The last app closed just as this one opened: Windows signed the
        # session out and the connection ended. The launch must open a new
        # connection, not wait 90 s for a session nothing will bring.
        a = self.bare_agent()
        a.conn = type("Conn", (), {"running": False, "open": False})()
        done = []
        a.launch_in_session(r"C:\Windows\notepad.exe", [], "Notepad", "notepad", 0.0, done.append, {"from": "running"})
        self.assertEqual([c[0] for c in a.calls], ["WakeLaunch"])
        self.assertEqual(len(a.queue), 1)
        self.assertEqual(a.queue[0][2], "Notepad")
        self.assertEqual(done, [])

    def test_a_launch_in_a_live_session_goes_to_wild_guest(self):
        a = self.bare_agent()
        a.conn = type("Conn", (), {"running": True, "open": True})()
        a.launch_in_session(r"C:\Windows\notepad.exe", [], "Notepad", "notepad", 0.0, lambda m: None, {"from": "running"})
        self.assertEqual([c[0] for c in a.calls], ["Launch"])


class Defer:
    def __init__(self):
        self.out = []

    def done(self, value):
        self.out.append(value)


class Remote:
    """wildos-rdp's bus interface, as the agent sees it, recording calls."""

    def __init__(self):
        self.sent = []

    def __getattr__(self, name):
        return lambda *args, **kw: self.sent.append((name, args))


class Client:
    def __init__(self, running=False):
        self.running, self.started, self.stopped, self.closed = running, [], 0, 0

    def start(self, args, password):
        self.started.append(args)
        self.running = True

    def stop_now(self):
        self.stopped += 1
        self.running = False

    def close(self):
        self.closed += 1
        self.running = False


class Desktop(unittest.TestCase):
    """Settings' Windows desktop, and removing Windows mode (issue 12)."""

    def agent(self, desktop_running=False):
        from winmode import agent
        a = agent.Agent.__new__(agent.Agent)
        a.removing, a.preparing, a.queue, a.activation = False, None, [], None
        a.host = {"guest_address": "192.168.207.10", "rdp_port": 3389, "account": "wild"}
        a.conn, a.desktop = Client(), Client(desktop_running)
        a.call_json = lambda method, args=None, signature=None, done=None, timeout=600: done({"ok": True})
        a.credentials = lambda done: done({"account": "wild", "password": "pw", "domain": ""})
        a.drive_folder = lambda: None
        a.changed = lambda: None
        a.hide_starting = lambda: None
        return a

    def test_the_desktop_opens(self):
        a, d = self.agent(), Defer()
        a.m_open_desktop(None, d)
        self.assertEqual(d.out, [""])
        self.assertEqual(len(a.desktop.started), 1)

    def test_a_desktop_left_running_after_its_window_closed_opens_again(self):
        # FreeRDP was seen to stay running after its window closed, and the
        # button then did nothing until the PC restarted.
        a, d = self.agent(desktop_running=True), Defer()
        a.m_open_desktop(None, d)
        self.assertEqual(d.out, [""])
        self.assertEqual(a.desktop.stopped, 1)
        self.assertEqual(len(a.desktop.started), 1)

    def test_restarting_windows_mode_ends_the_desktop_too(self):
        a = self.agent(desktop_running=True)
        a.refresh_host = lambda then=None: None
        a.reopen_windows = lambda within=90: None
        a.prepare_session = lambda: None
        a.power(lambda message: None, "restart")
        self.assertEqual(a.desktop.closed, 1)
        self.assertEqual(a.conn.closed, 1)

    def test_removing_forgets_the_apps_password_and_certificate(self):
        from unittest import mock
        from winmode import agent
        a, d = self.agent(), Defer()
        forgotten, calls = [], []
        a.keyring = type("K", (), {"forget": lambda self, account: forgotten.append(account)})()
        a.call = lambda method, args=None, signature=None, done=None, timeout=600: (calls.append(method), done(""))
        a.refresh_host = lambda then=None: then and then()
        with tempfile.TemporaryDirectory() as tmp, mock.patch.dict(os.environ, {"XDG_DATA_HOME": tmp, "XDG_CONFIG_HOME": tmp}), \
                mock.patch.object(agent.launchers, "remove_all") as remove_all, \
                mock.patch.object(agent.dbusutil, "in_thread", lambda fn, *args, done=None: fn(*args)):
            cert = rdp.certificate_path("192.168.207.10", 3389)
            os.makedirs(os.path.dirname(cert))
            open(cert, "w").close()
            a.m_remove(None, d)
            self.assertFalse(os.path.exists(cert))
        self.assertEqual(calls, ["Remove"])
        self.assertEqual(d.out, [""])
        remove_all.assert_called_once()
        self.assertEqual(forgotten, ["wild"])
        self.assertEqual(a.desktop.closed, 1)
        self.assertFalse(a.removing)

    def test_a_refused_removal_changes_nothing_here(self):
        from unittest import mock
        from winmode import agent
        a, d = self.agent(), Defer()
        a.call = lambda method, args=None, signature=None, done=None, timeout=600: done("It needs an administrator's password.")
        a.refresh_host = lambda then=None: None
        with mock.patch.object(agent.launchers, "remove_all") as remove_all:
            a.m_remove(None, d)
        remove_all.assert_not_called()
        self.assertEqual(d.out, ["It needs an administrator's password."])
        self.assertFalse(a.removing)

    def test_nothing_opens_while_windows_is_being_removed(self):
        from winmode import agent
        a = self.agent()
        a.removing = True
        out = []
        a.launch(r"C:\Windows\notepad.exe", [], "Notepad", "notepad", out.append)
        self.assertEqual(out, [agent.REMOVING])
        self.assertEqual(a.m_open_desktop(None, Defer()), agent.REMOVING)

    def test_a_new_windows_certificate_is_trusted_once_per_setup(self):
        from unittest import mock
        a = self.agent()
        with tempfile.TemporaryDirectory() as tmp, mock.patch.dict(os.environ, {"XDG_DATA_HOME": tmp, "XDG_CONFIG_HOME": tmp}):
            cert = rdp.certificate_path("192.168.207.10", 3389)
            os.makedirs(os.path.dirname(cert))
            a.host["setup"] = {"finished": 1000}
            open(cert, "w").close()
            a.trust_current_windows()
            self.assertFalse(os.path.exists(cert))
            # The certificate the next connection trusts stays trusted.
            open(cert, "w").close()
            a.trust_current_windows()
            self.assertTrue(os.path.exists(cert))
            # Set up again: the old one goes.
            a.host["setup"] = {"finished": 2000}
            a.trust_current_windows()
            self.assertFalse(os.path.exists(cert))

    def test_the_service_deletes_windows_but_keeps_this_pcs_choices(self):
        from unittest import mock
        from winmode import config, setup, system, virsh
        with tempfile.TemporaryDirectory() as tmp:
            disk = os.path.join(tmp, "windows.qcow2")
            other = os.path.join(os.path.dirname(tmp), os.path.basename(tmp) + "-elsewhere.qcow2")
            for f in (disk, other, os.path.join(tmp, "domain.xml")):
                open(f, "w").close()
            for folder in ("cache", "secrets"):
                os.makedirs(os.path.join(tmp, folder))
                open(os.path.join(tmp, folder, "x"), "w").close()
            svc = system.Service.__new__(system.Service)
            svc.domain, svc.cfg = "wildos-windows", {"when_idle": "automatic"}
            svc.busy_action, svc.saving, svc.upkeep_running = None, False, False
            svc.internet = mock.Mock(working=False)
            svc.state = {"owner_uid": 1000, "tune": "1", "kept": {"at": 1}, "file_sharing": True, "when_idle": "save"}
            svc.save_state = lambda: None
            cancelled = []
            svc.setup = type("S", (), {"cancel": lambda self: cancelled.append(True)})()
            svc.usb = type("U", (), {"remembered": {"a": 1}, "save": lambda self: None})()
            try:
                with mock.patch.object(config, "STATE_DIR", tmp), mock.patch.object(setup, "CACHE", os.path.join(tmp, "cache")), \
                        mock.patch.object(setup, "SECRETS", os.path.join(tmp, "secrets")), \
                        mock.patch.object(virsh, "disk_files", lambda d: [disk, other]), \
                        mock.patch.object(virsh, "state", lambda d: ""):
                    self.assertEqual(svc.remove_windows(), "")
                # Only files in Windows mode's own folder are ever deleted.
                self.assertTrue(os.path.exists(other))
            finally:
                os.remove(other)
            self.assertEqual(cancelled, [True])
            self.assertFalse(os.path.exists(disk))
            self.assertFalse(os.path.exists(os.path.join(tmp, "domain.xml")))
            self.assertFalse(os.path.exists(os.path.join(tmp, "cache")))
            self.assertFalse(os.path.exists(os.path.join(tmp, "secrets")))
            self.assertEqual(svc.state, {"file_sharing": True, "when_idle": "automatic"})
            self.assertEqual(svc.usb.remembered, {})

    def test_removing_asks_for_an_administrator_every_time(self):
        policy = read(os.path.join(DATA, "org.wildos.winmode.policy"))
        block = policy.split('id="org.wildos.winmode.remove"', 1)[1].split("</action>", 1)[0]
        self.assertIn("<allow_active>auth_admin</allow_active>", block)

    def test_windows_keeps_its_own_account_for_windows_mode(self):
        tune = read(os.path.join(DATA, "..", "guest", "tune.ps1"))
        self.assertIn("'NoConnectedUser' 1", tune)
        self.assertIn("'DevicePasswordLessBuildVersion' 0", tune)


class SharedFolders(unittest.TestCase):
    """Settings' folders Windows apps can see (issue 93): the choice was
    refused, so the dialog came back empty and nothing changed."""

    def agent(self, home):
        from winmode import agent, config
        a = agent.Agent.__new__(agent.Agent)
        a.host, a.options = {"folders": ["Documents", "Downloads", "Pictures", "Desktop"]}, {}
        a.changed = lambda: None
        data = os.path.join(home, "data")
        a.drive_folder = lambda: paths.drive_folder(a.shared_folders(), data, home, os.path.join(home, ".config"))
        self.cfg = os.path.join(home, "winmode.json")
        self._old = config.user_config_file
        config.user_config_file = lambda: self.cfg
        self.addCleanup(setattr, config, "user_config_file", self._old)
        return a, os.path.join(data, "drive")

    def test_settings_shows_what_setup_shared(self):
        with tempfile.TemporaryDirectory() as home:
            a, _ = self.agent(home)
            self.assertEqual(a.shared_folders(), ["Documents", "Downloads", "Pictures", "Desktop"])

    def test_a_new_choice_is_kept_and_reaches_the_drive(self):
        with tempfile.TemporaryDirectory() as home:
            for name in ("Documents", "Downloads", "Pictures", "Desktop", "Music", "Videos"):
                os.makedirs(os.path.join(home, name))
            a, drive = self.agent(home)
            self.assertEqual(a.m_set_option(None, "folders", "Videos,Documents,Music", None), "")
            self.assertEqual(a.shared_folders(), ["Documents", "Music", "Videos"])
            self.assertEqual(sorted(os.listdir(drive)), ["Documents", "Music", "Videos"])
            self.assertEqual(json.loads(read(self.cfg))["folders"], ["Documents", "Music", "Videos"])

    def test_sharing_nothing_is_a_choice(self):
        with tempfile.TemporaryDirectory() as home:
            a, drive = self.agent(home)
            self.assertEqual(a.m_set_option(None, "folders", "", None), "")
            self.assertEqual(a.shared_folders(), [])
            self.assertEqual(os.listdir(drive), [])

    def test_only_the_offered_folders(self):
        with tempfile.TemporaryDirectory() as home:
            a, _ = self.agent(home)
            self.assertNotEqual(a.m_set_option(None, "folders", "Documents,../..", None), "")
            self.assertNotIn("folders", a.options)


class RecycleBinOnShare(unittest.TestCase):
    """Windows' recycle bin on the shared Desktop was "corrupted" at every
    sign-in and kept Calculator from opening (issue 233). Windows no longer
    keeps one there, and what an old one held goes to Wild OS's Trash."""

    def info(self, path, original, version=2):
        filetime = 133000000000000000
        name = original.encode("utf-16-le") + b"\0\0"
        if version == 2:
            body = struct.pack("<qqqi", 2, 5, filetime, len(name) // 2) + name
        else:
            body = struct.pack("<qqq", 1, 5, filetime) + name.ljust(520, b"\0")
        with open(path, "wb") as f:
            f.write(body)

    def test_deleted_files_go_to_trash_with_their_names(self):
        with tempfile.TemporaryDirectory() as home:
            desktop = os.path.join(home, "Desktop")
            sid = os.path.join(desktop, "$RECYCLE.BIN", "S-1-5-21-1-2-3-1001")
            os.makedirs(os.path.join(sid, "$RAB12CD"))
            with open(os.path.join(sid, "$RAB12CD", "inside.txt"), "w") as f:
                f.write("x")
            self.info(os.path.join(sid, "$IAB12CD"), "\\\\tsclient\\wildos\\Desktop\\Old project")
            with open(os.path.join(sid, "$R1X2Y3Z.txt"), "w") as f:
                f.write("notes")
            self.info(os.path.join(sid, "$I1X2Y3Z.txt"), "Z:\\Desktop\\notes.txt", version=1)
            with open(os.path.join(sid, "$RQQQQQQ.png"), "w") as f:
                f.write("orphan")
            with open(os.path.join(desktop, "$RECYCLE.BIN", "desktop.ini"), "w") as f:
                f.write("[.ShellClassInfo]")
            self.info(os.path.join(sid, "$IEVIL00.txt"), "Z:\\Desktop\\..\\..\\etc\\passwd")
            with open(os.path.join(sid, "$REVIL00.txt"), "w") as f:
                f.write("e")

            data = os.path.join(home, "data")
            for name in ("Desktop", "Documents"):
                os.makedirs(os.path.join(home, name), exist_ok=True)
            env = {k: v for k, v in os.environ.items() if k != "XDG_DATA_HOME"}
            with unittest.mock.patch.dict(os.environ, env, clear=True):
                paths.drive_folder(["Desktop", "Documents"], data, home, os.path.join(home, ".config"))

            self.assertFalse(os.path.exists(os.path.join(desktop, "$RECYCLE.BIN")))
            trash = os.path.join(home, ".local", "share", "Trash")
            self.assertEqual(sorted(os.listdir(os.path.join(trash, "files"))),
                             ["$RQQQQQQ.png", "Old project", "notes.txt", "passwd"])
            self.assertEqual(read(os.path.join(trash, "files", "Old project", "inside.txt")), "x")
            info = read(os.path.join(trash, "info", "Old project.trashinfo"))
            self.assertIn("Path=" + desktop.replace(" ", "%20") + "/Old%20project\n", info)
            self.assertRegex(info, r"DeletionDate=2022-\d\d-\d\dT")
            self.assertIn("Path=" + desktop + "/notes.txt\n", read(os.path.join(trash, "info", "notes.txt.trashinfo")))
            # A path out of the folder is put back at its top.
            self.assertIn("Path=" + desktop + "/passwd\n", read(os.path.join(trash, "info", "passwd.trashinfo")))

    def test_a_name_in_trash_already_gets_another(self):
        with tempfile.TemporaryDirectory() as home:
            trash = os.path.join(home, "Trash")
            for d in ("files", "info"):
                os.makedirs(os.path.join(trash, d))
            for i in range(2):
                src = os.path.join(home, f"$R{i}.txt")
                with open(src, "w") as f:
                    f.write(str(i))
                self.assertTrue(paths.trash_item(src, os.path.join(home, "Desktop", "a.txt"), None, trash))
            self.assertEqual(sorted(os.listdir(os.path.join(trash, "files"))), ["a.2.txt", "a.txt"])

    def test_windows_clutter_is_added_to_what_the_folder_hides(self):
        # Issue 304: Explorer's Thumbs.db:encryptable showed on the desktop.
        with tempfile.TemporaryDirectory() as home:
            desktop = os.path.join(home, "Desktop")
            os.makedirs(desktop)
            with open(os.path.join(desktop, ".hidden"), "w") as f:
                f.write("mine.txt\nThumbs.db")
            paths.hide_windows_clutter(desktop)
            paths.hide_windows_clutter(desktop)
            self.assertEqual(read(os.path.join(desktop, ".hidden")).splitlines(),
                             ["mine.txt", "Thumbs.db", "$RECYCLE.BIN", "desktop.ini", "Thumbs.db:encryptable"])

    def test_only_the_known_folders(self):
        with tempfile.TemporaryDirectory() as home:
            music = os.path.join(home, "Music", "$RECYCLE.BIN")
            os.makedirs(music)
            with unittest.mock.patch.dict(os.environ, {"XDG_DATA_HOME": os.path.join(home, "share")}):
                paths.drive_folder(["Music"], os.path.join(home, "data"), home, os.path.join(home, ".config"))
            self.assertTrue(os.path.isdir(music))

    def test_windows_is_told_not_to_keep_one(self):
        setup = read(os.path.join(HERE, "..", "guest", "setup.ps1"))
        self.assertIn("BitBucket\\KnownFolder", setup)
        self.assertIn("'NukeOnDelete' 1", setup)
        guest = read(os.path.join(HERE, "..", "guest", "wild-guest", "RecycleBin.cs"))
        for folder_id in ("{B4BFCC3A-DB2C-424C-B029-7FE99A87C641}", "{FDD39AD0-238F-46AF-ADB4-6C85480369C7}",
                          "{374DE290-123F-4565-9164-39C4925E467B}", "{33E28130-4E1E-4676-835A-98395C3BC3BB}"):
            self.assertIn(folder_id, setup)
            self.assertIn(folder_id, guest)
        self.assertIn("RecycleBin.OffForShare(", read(os.path.join(HERE, "..", "guest", "wild-guest", "Session.cs")))


class WindowsAppProblems(unittest.TestCase):
    """Windows' records of hung and crashed apps reach the log (issue 93)."""

    def test_hangs_and_crashes_are_described(self):
        from winmode import system
        latest, lines = system.app_problem_lines(
            "1795458000000|1002|EXCEL.EXE|\r\n1795458060000|1000|POWERPNT.EXE|mso20win32client.dll\r\njunk\r\n")
        self.assertEqual(latest, 1795458060000)
        self.assertEqual(len(lines), 2)
        self.assertTrue(lines[0].startswith("Windows: EXCEL.EXE stopped responding at "))
        self.assertTrue(lines[1].endswith(" in mso20win32client.dll"))

    def test_nothing_new(self):
        from winmode import system
        self.assertEqual(system.app_problem_lines(""), (0, []))

    def test_the_script_takes_only_a_number(self):
        from winmode import system
        self.assertIn("FromUnixTimeMilliseconds(1795458000000)", system.app_problems_script("1795458000000"))
        with self.assertRaises(ValueError):
            system.app_problems_script("1; Remove-Item C:\\")


class PcShutdown(unittest.TestCase):
    def svc(self, windows=(), restart=False):
        from types import SimpleNamespace
        from winmode import system
        calls = []
        s = SimpleNamespace(setup=SimpleNamespace(thread=None), busy_action=None, saving=False, domain="w", state={},
                            all_windows=lambda: list(windows), save_ok=lambda: True, restart_wanted=lambda: restart,
                            do_save=lambda: calls.append("save"), save_state=lambda: None,
                            stop_windows=lambda wait: calls.append("shutdown"))
        return system, s, calls

    def run_with(self, state, **kw):
        from unittest import mock
        system, s, calls = self.svc(**kw)
        with mock.patch.object(system.virsh, "state", lambda d: state):
            system.Service.shut_down_windows(s)
        return calls, s

    def test_nothing_open_is_saved_so_the_next_start_is_quick(self):
        for state in ("running", "paused"):
            calls, s = self.run_with(state)
            self.assertEqual(calls, ["save"])
            self.assertNotIn("kept", s.state)

    def test_apps_open_are_kept(self):
        calls, s = self.run_with("running", windows=[{"hwnd": 1}])
        self.assertEqual(calls, ["save"])
        self.assertIn("kept", s.state)

    def test_a_setup_under_way_is_saved_by_setup_itself(self):
        import threading
        from unittest import mock
        system, s, calls = self.svc()
        stop = threading.Event()
        s.setup.thread = threading.Thread(target=stop.wait, daemon=True)
        s.setup.thread.start()
        s.setup.pc_shutting_down = lambda budget: calls.append(("setup", budget))
        try:
            with mock.patch.object(system.virsh, "state", lambda d: "running"):
                system.Service.shut_down_windows(s)
        finally:
            stop.set()
        self.assertEqual(calls, [("setup", system.PC_SHUTDOWN_BUDGET)])

    def test_a_new_memory_limit_still_shuts_down(self):
        self.assertEqual(self.run_with("paused", restart=True)[0], ["shutdown"])

    def test_needs_restart(self):
        from types import SimpleNamespace
        from unittest import mock
        from winmode import system
        s = SimpleNamespace(domain="w")
        for out, want in (("True 0\r\n", "an update"), ("False 8", "8 days"), ("False 2", None), ("", None)):
            with mock.patch.object(system.qga, "powershell", lambda d, script, t, out=out: (0, out, "")):
                got = system.Service.windows_needs_restart(s)
            if want is None:
                self.assertIsNone(got)
            else:
                self.assertIn(want, got)


class GuestUpdate(unittest.TestCase):
    def test_outdated_until_this_packages_copy_is_recorded(self):
        import hashlib
        from types import SimpleNamespace
        from winmode import system
        with tempfile.NamedTemporaryFile(delete=False) as f:
            f.write(b"wild-guest")
        try:
            s = SimpleNamespace(cfg={"guest_exe": f.name}, state={})
            s.guest_exe_digest = lambda: system.Service.guest_exe_digest(s)
            self.assertTrue(system.Service.guest_outdated(s))
            s.state["guest_exe"] = hashlib.sha256(b"wild-guest").hexdigest()[:16]
            self.assertFalse(system.Service.guest_outdated(s))
            s.cfg["guest_exe"] = f.name + ".missing"
            self.assertFalse(system.Service.guest_outdated(s))
        finally:
            os.unlink(f.name)

    def test_updated_when_idle_before_pausing(self):
        from types import SimpleNamespace
        from unittest import mock
        from winmode import system
        calls = []
        life = lifecycle.Lifecycle(60)
        life.update(0, vm_state="running", windows=0)
        s = SimpleNamespace(life=life, busy_action=None, upkeep_running=False, guest_update_tried=-3600.0, domain="w",
                            cfg={"idle_seconds": 60}, state={"when_idle": "automatic"}, idle_timer=1,
                            restart_wanted=lambda: False, guest_outdated=lambda: True,
                            update_guest=lambda: calls.append("update"), run_idle=lambda a: calls.append(a),
                            power=SimpleNamespace(on_battery=False))
        with mock.patch.object(system.time, "monotonic", lambda: 100.0), \
                mock.patch.object(system.virsh, "state", lambda d: "running"):
            system.Service.idle_fired(s)
            self.assertEqual(calls, ["update"])
            # Tried a minute ago and failed: the idle policy goes ahead.
            s.guest_update_tried = 40.0
            with mock.patch.object(system.hostinfo, "meminfo", lambda: (8, 16)), \
                    mock.patch.object(system.hostinfo, "under_pressure", lambda: False):
                system.Service.idle_fired(s)
        self.assertEqual(calls, ["update", "pause"])


class Trim(unittest.TestCase):
    def target(self, available_gib, total_gib, pressure=False):
        from types import SimpleNamespace
        from unittest import mock
        from winmode import system
        gib = 1024 * 1024
        set_to = []
        s = SimpleNamespace(domain="w")
        with mock.patch.object(system.virsh, "memory_stats", lambda d: {"actual": 2 * gib, "usable": gib // 2}),                 mock.patch.object(system.virsh, "defined_memory", lambda d, inactive=False: 8 * gib * 1024),                 mock.patch.object(system.virsh, "set_memory", lambda d, kib: set_to.append(kib)),                 mock.patch.object(system.hostinfo, "meminfo", lambda: (available_gib * gib * 1024, total_gib * gib * 1024)),                 mock.patch.object(system.hostinfo, "under_pressure", lambda: pressure):
            return system.Service.set_trim(s) // gib

    def test_roomy_host_gives_windows_everything(self):
        # 40 of 64 GB free: Windows keeps its file cache.
        self.assertEqual(self.target(40, 64), 8)

    def test_tight_host_trims_to_use(self):
        # 8 of 16 GB free, 6 GB of it promised to Windows: what it uses
        # (1.5 GB) plus 512 MB.
        self.assertEqual(self.target(8, 16), 2)

    def test_pressure_trims_even_with_room(self):
        self.assertEqual(self.target(40, 64, pressure=True), 2)


class WindowsMemory(unittest.TestCase):
    # The reporter's own 16 GB Windows, idle, read with virsh dommemstat:
    # QEMU's resident memory was above the limit, Windows used about 5 GB.
    REPORTED = {"actual": 16777216, "unused": 10994208, "available": 16757144, "usable": 11361758, "rss": 16848712}

    def test_in_use_is_what_windows_counts(self):
        from winmode import virsh
        self.assertEqual(virsh.windows_in_use(self.REPORTED), 16757144 - 11361758)

    def test_ballooned_pages_are_not_in_use(self):
        from winmode import virsh
        # Trimmed to 3 GB of 16: Windows still sees 16 GB, the balloon
        # holds 13 of it.
        stats = {"actual": 3 * 1048576, "available": 16757144, "usable": 1048576}
        self.assertEqual(virsh.windows_in_use(stats), 2 * 1048576)

    def test_unknown_until_the_balloon_driver_reports(self):
        from winmode import virsh
        self.assertIsNone(virsh.windows_in_use({"actual": 16777216, "rss": 16848712}))
        self.assertIsNone(virsh.windows_in_use({}))

    def service(self, stats):
        from types import SimpleNamespace
        from unittest import mock
        from winmode import system
        events = []
        s = SimpleNamespace(domain="w", memory=16 * 2 ** 30, memory_reading=False, memory_read_at=-100.0,
                            stats_period_asked=False, windows_used=None, windows_used_announced=None,
                            windows_total=None, changed=lambda: events.append("changed"))
        s.read_windows_memory = lambda announce=False: system.Service.read_windows_memory(s, announce)

        def in_thread(fn, done=None):
            try:
                result = fn()
            except Exception as e:
                result = e
            done(result)
        patches = [mock.patch.object(system.dbusutil, "in_thread", in_thread),
                   mock.patch.object(system.virsh, "memory_stats", lambda d: dict(stats)),
                   mock.patch.object(system.virsh, "defined_memory", lambda d, inactive=True: 16 * 2 ** 30),
                   mock.patch.object(system.virsh, "set_stats_period", lambda d, sec: events.append(("period", sec)))]
        for p in patches:
            p.start()
            self.addCleanup(p.stop)
        return s, events

    def test_status_shows_use_within_the_limit(self):
        from winmode import system
        s, events = self.service(self.REPORTED)
        system.Service.read_windows_memory(s, announce=True)
        mem = system.Service.windows_memory(s, "running")
        self.assertEqual(mem["total_bytes"], 16 * 2 ** 30)
        self.assertEqual(mem["used_bytes"], (16757144 - 11361758) * 1024)
        self.assertLess(mem["used_bytes"], mem["total_bytes"])
        self.assertEqual(events, ["changed"])

    def test_nothing_when_not_running(self):
        from winmode import system
        s, _ = self.service(self.REPORTED)
        self.assertIsNone(system.Service.windows_memory(s, "saved"))
        self.assertIsNone(system.Service.windows_memory(s, "shut off"))

    def test_old_virtual_pc_is_asked_for_figures_once(self):
        from winmode import system
        s, events = self.service({"actual": 16777216, "rss": 16848712})
        system.Service.read_windows_memory(s)
        self.assertIsNone(system.Service.windows_memory(s, "running"))
        s.memory_read_at = -100.0
        system.Service.read_windows_memory(s)
        self.assertEqual(events, [("period", system.STATS_PERIOD)])

    def test_reads_are_spaced_out(self):
        from unittest import mock
        from winmode import system
        s, _ = self.service(self.REPORTED)
        calls = []
        with mock.patch.object(system.virsh, "memory_stats", lambda d: calls.append(d) or dict(self.REPORTED)):
            for _ in range(5):
                system.Service.windows_memory(s, "running")
        self.assertEqual(len(calls), 1)

    def test_template_asks_for_balloon_figures(self):
        self.assertIn("<stats period=", read(os.path.join(DATA, "templates", "domain.xml.in")))


class OfficeLater(unittest.TestCase):
    def run_watch(self, state, answer, started_ago=60):
        from types import SimpleNamespace
        from unittest import mock
        from winmode import system
        life = lifecycle.Lifecycle(60)
        life.update(0, vm_state="running", windows=0)
        events = []
        svc = SimpleNamespace(state=state, life=life, domain="w", office_checking=False,
                              save_state=lambda: events.append("saved"), schedule_idle=lambda: events.append("idle"),
                              changed=lambda: events.append("changed"))
        if "office_install" in state:
            state["office_install"]["started"] = int(system.time.time()) - started_ago
        with mock.patch.object(system.qga, "powershell", lambda d, s, t: (0, answer, "")),                 mock.patch.object(system.dbusutil, "in_thread", lambda work, done: done(work())):
            system.Service.watch_office(svc, "running")
        return svc, events

    def test_windows_kept_running_while_office_installs(self):
        svc, events = self.run_watch({"office_install": {}}, "False 1")
        self.assertIn("office", svc.life.busy_reasons)
        self.assertIn("office_install", svc.state)

    def test_finished_install_lets_windows_rest(self):
        svc, events = self.run_watch({"office_install": {}}, "True 0")
        self.assertNotIn("office", svc.life.busy_reasons)
        self.assertEqual(svc.state.get("office"), "installed")
        self.assertIn("changed", events)

    def test_a_stuck_install_is_given_up(self):
        from winmode import system
        svc, events = self.run_watch({"office_install": {}}, "False 1", started_ago=system.OFFICE_LIMIT + 1)
        self.assertNotIn("office_install", svc.state)
        self.assertEqual(svc.state.get("office"), "failed")


class CredentialsOnce(unittest.TestCase):
    def test_callers_at_once_share_one_new_password(self):
        from types import SimpleNamespace
        from unittest import mock
        from winmode import agent
        asked, got = [], []
        keyring = agent.Keyring()
        keyring.tool = None
        a = SimpleNamespace(host={"account": "wild"}, keyring=keyring, credential_waiters=None,
                            trust_current_windows=lambda: None,
                            call_json=lambda m, done=None, timeout=0: asked.append(done))
        with mock.patch.object(agent.dbusutil, "in_thread", lambda fn, *args, done=None: (done or (lambda r: r))(fn(*args))):
            agent.Agent.credentials(a, got.append)
            agent.Agent.credentials(a, got.append)
            self.assertEqual(len(asked), 1)
            asked[0]({"account": "wild", "password": "new"})
        self.assertEqual([g["password"] for g in got], ["new", "new"])
        self.assertEqual(keyring.memory["wild"], "new")

    def test_late_keyring_answer_does_not_replace_a_newer_password(self):
        from winmode import agent
        k = agent.Keyring()
        k.memory["wild"] = "newer"
        self.assertEqual(k.memory.setdefault("wild", "older"), "newer")


class ActivationRecord(unittest.TestCase):
    def test_activation_found_later_is_recorded(self):
        from types import SimpleNamespace
        from unittest import mock
        from winmode import system
        state = {"setup": {"licence": {"source": "firmware", "last5": "VQWVD", "activated": False, "refused": True}}}
        s = SimpleNamespace(state=state, domain="w", save_state=lambda: None, changed=lambda: None)
        with mock.patch.object(system.qga, "powershell", lambda d, sc, t: (0, "1 3V66T", "")),                 mock.patch.object(system.dbusutil, "in_thread", lambda work, done: done(work())):
            system.Service.check_activation(s)
        lic = state["setup"]["licence"]
        self.assertEqual((lic["activated"], lic["last5"], lic["source"]), (True, "3V66T", "key"))
        self.assertNotIn("refused", lic)

    def test_not_asked_again_straight_away(self):
        from types import SimpleNamespace
        from unittest import mock
        from winmode import system
        asked = []
        s = SimpleNamespace(state={"setup": {"licence": {"activated": True}}, "activation_checked": system.time.time()},
                            domain="w", save_state=lambda: None, changed=lambda: None)
        with mock.patch.object(system.dbusutil, "in_thread", lambda work, done: asked.append(1)):
            system.Service.check_activation(s)
        self.assertEqual(asked, [])


class AnyFolder(unittest.TestCase):
    def test_any_folder_and_drives(self):
        from winmode import paths
        with tempfile.TemporaryDirectory() as home:
            m = paths.folder_map(["Documents", "/srv/Projects", "/mnt/data/Projects", paths.DRIVES, "/srv/bad:name?"],
                                 None, home, media="/media/alex")
        self.assertEqual(m["Documents"], os.path.join(home, "Documents"))
        self.assertEqual(m["Projects"], "/srv/Projects")
        self.assertEqual(m["Projects (2)"], "/mnt/data/Projects")
        self.assertEqual(m["Drives"], "/media/alex")
        self.assertEqual(m["badname"], "/srv/bad:name?")

    def test_paths_reach_windows_by_their_names(self):
        from winmode import paths
        m = {"Projects": "/srv/Projects"}
        self.assertEqual(paths.to_guest("/srv/Projects/plan.docx", m), r"Z:\Projects\plan.docx")

    def test_what_can_be_shared(self):
        from winmode import agent
        with tempfile.TemporaryDirectory() as d:
            self.assertTrue(agent.shareable(d))
            self.assertTrue(agent.shareable("Documents"))
            self.assertTrue(agent.shareable("Drives"))
            self.assertFalse(agent.shareable(os.path.join(d, "missing")))
        for bad in ("/", "/etc", "/proc/1", "/usr/share", "relative/path"):
            self.assertFalse(agent.shareable(bad), bad)

    def test_device_arguments(self):
        from winmode import rdp
        saved = dict(rdp.DEVICES)
        try:
            rdp.DEVICES.update(printers=True, microphone=True, camera=False)
            self.assertEqual(rdp.device_arguments(), ["/printer", "/microphone:sys:pulse"])
        finally:
            rdp.DEVICES.update(saved)


class Upkeep(unittest.TestCase):
    def run_upkeep_with(self, state, scripts=(("prompts", "1"), ("speed", "1"), ("opengl", "3"), ("tune", "2"))):
        from types import SimpleNamespace
        from unittest import mock
        from winmode import system
        ran = []
        svc = SimpleNamespace(state=state, upkeep_running=False,
                              run_upkeep=lambda name, script, version: ran.append((name, version)))
        with tempfile.TemporaryDirectory() as d:
            os.makedirs(os.path.join(d, "guest"))
            for name, version in scripts:
                with open(os.path.join(d, "guest", name + ".ps1"), "w", encoding="utf-8") as f:
                    f.write(f"param()\n$version = '{version}'\n")
            with mock.patch.object(system.config, "DATA", d):
                system.Service.guest_upkeep(svc)
        return ran

    def test_a_windows_set_up_before_tune_is_left_alone(self):
        self.assertEqual(self.run_upkeep_with({"prompts": "1", "speed": "1", "opengl": "3"}), [])

    def test_a_windows_set_up_with_tune_gets_newer_versions(self):
        self.assertEqual(self.run_upkeep_with({"prompts": "1", "speed": "1", "opengl": "3", "tune": "1"}), [("tune", "2")])
        self.assertEqual(self.run_upkeep_with({"prompts": "1", "speed": "1", "opengl": "3", "tune": "2"}), [])

    def test_every_windows_gets_prompts_beside_the_app(self):
        self.assertEqual(self.run_upkeep_with({"opengl": "3"}), [("prompts", "1")])
        self.assertEqual(self.run_upkeep_with({}), [("prompts", "1")])

    def test_the_guide_reaches_windows_set_up_by_wild_os_only(self):
        scripts = (("prompts", "1"), ("speed", "1"), ("opengl", "3"), ("guide", "1"))
        done = {"prompts": "1", "speed": "1", "opengl": "3"}
        self.assertEqual(self.run_upkeep_with(dict(done), scripts), [("guide", "1")])
        self.assertEqual(self.run_upkeep_with(dict(done, guide="1"), scripts), [])
        self.assertEqual(self.run_upkeep_with(dict(done, existing=True), scripts), [])

    def test_the_guide_script_has_a_version(self):
        with open(os.path.join(os.path.dirname(__file__), "..", "guest", "guide.ps1"), encoding="utf-8") as f:
            self.assertRegex(f.read(), r"(?m)^\$version = '\d+'$")

    def test_every_windows_gets_sixty_frames(self):
        self.assertEqual(self.run_upkeep_with({"prompts": "1", "opengl": "3"}), [("speed", "1")])


class Theme(unittest.TestCase):
    def test_dark_and_accent(self):
        d = tempfile.mkdtemp()
        p = os.path.join(d, "kdeglobals")
        with open(p, "w") as f:
            f.write("[General]\nAccentColor=61,174,233\n\n[Colors:Window]\nBackgroundNormal=32,35,38\n")
        self.assertEqual(theme.read(p), {"dark": True, "accent": "#3daee9"})
        with open(p, "w") as f:
            f.write("[Colors:Window]\nBackgroundNormal=239,240,241\n[Colors:Selection]\nBackgroundNormal=1,2,3\n")
        self.assertEqual(theme.read(p), {"dark": False, "accent": "#010203"})
        self.assertEqual(theme.read(os.path.join(d, "missing")), {"dark": False, "accent": ""})


class Firewall(unittest.TestCase):
    def test_file_sharing_opening_is_only_for_the_guest(self):
        plain = firewall.rules("virbr-wildos", "192.168.207.1", "192.168.207.10")
        self.assertNotIn("445", plain)
        smb = firewall.rules("virbr-wildos", "192.168.207.1", "192.168.207.10", True)
        self.assertIn('iifname "virbr-wildos" ip saddr 192.168.207.10 ip daddr 192.168.207.1 tcp dport 445 accept', smb)
        self.assertLess(smb.index("dport 445"), smb.index('iifname "virbr-wildos" counter drop'))


def pe_with_version(product, company):
    """A minimal PE file with just a version resource."""
    import struct
    strings = "".join(f"{k}\0{v}\0" for k, v in (("CompanyName", company), ("ProductName", product))).encode("utf-16-le")
    block = b"\0" * 8 + "VS_VERSION_INFO\0".encode("utf-16-le") + strings
    res = bytearray(0x200)
    def directory(off, entries):
        struct.pack_into("<IIHHHH", res, off, 0, 0, 0, 0, 0, len(entries))
        for i, (name, target) in enumerate(entries):
            struct.pack_into("<II", res, off + 16 + i * 8, name, target)
    directory(0, [(16, 0x80000000 | 0x20)])
    directory(0x20, [(1, 0x80000000 | 0x40)])
    directory(0x40, [(0x409, 0x60)])
    struct.pack_into("<IIII", res, 0x60, 0x1000 + 0x80, len(block), 0, 0)
    res[0x80:0x80 + len(block)] = block
    hdr = bytearray(0x200)
    hdr[0:2] = b"MZ"
    struct.pack_into("<I", hdr, 0x3C, 0x40)
    hdr[0x40:0x44] = b"PE\0\0"
    struct.pack_into("<HH", hdr, 0x44, 0x8664, 1)
    struct.pack_into("<H", hdr, 0x54, 240)
    opt = 0x58
    struct.pack_into("<H", hdr, opt, 0x20B)
    struct.pack_into("<II", hdr, opt + 112 + 16, 0x1000, len(res))
    sec = opt + 240
    hdr[sec:sec + 5] = b".rsrc"
    struct.pack_into("<IIII", hdr, sec + 8, len(res), 0x1000, len(res), 0x200)
    return bytes(hdr) + bytes(res)


class Router(unittest.TestCase):
    def setUp(self):
        self.entries = compat.load_db(os.path.join(DATA, "compat"))
        self.dir = tempfile.mkdtemp()

    def program(self, name, product, company):
        p = os.path.join(self.dir, name)
        with open(p, "wb") as f:
            f.write(pe_with_version(product, company))
        return p

    def test_version_information(self):
        info = compat.identify(self.program("x.exe", "Invoice Maker", "Acme Ltd"), check_signature=False)
        self.assertEqual(info["kind"], "exe")
        self.assertEqual(info["product"], "Invoice Maker")
        self.assertEqual(info["company"], "Acme Ltd")

    def test_calling_apps_and_steam_are_native(self):
        for name in ("Microsoft Teams", "Zoom", "Slack", "Discord", "WhatsApp", "Steam"):
            e = [x for x in self.entries if x["name"] == name]
            self.assertEqual(len(e), 1, name)
            self.assertEqual(e[0]["engine"], "native", name)
        for name in ("Microsoft Teams", "Zoom", "Slack", "Discord", "WhatsApp"):
            self.assertTrue([x for x in self.entries if x["name"] == name][0].get("calls"), name)

    def test_anti_cheat_is_unsupported_with_a_reason(self):
        info = compat.identify(self.program("RiotClientInstaller.exe", "Riot Client", "Riot Games, Inc."), check_signature=False)
        e = compat.lookup(info, self.entries)
        self.assertEqual(e["engine"], "unsupported")
        d = compat.decide(info, e, {"memory": 16 * 1024 ** 3, "installed": True, "state": "ready"})
        self.assertEqual(d["action"], "unsupported")
        self.assertTrue(d["reason"])

    def test_unknown_programs_run_in_windows_mode(self):
        info = compat.identify(self.program("InvoiceMaker-Setup.exe", "Invoice Maker", "Acme Ltd"), check_signature=False)
        self.assertIsNone(compat.lookup(info, self.entries))
        host = {"memory": 16 * 1024 ** 3, "installed": True, "state": "ready"}
        self.assertEqual(compat.decide(info, None, host)["action"], "windows-mode")
        self.assertEqual(compat.decide(info, None, dict(host, edition="home"))["action"], "home")
        self.assertEqual(compat.decide(info, None, dict(host, memory=4 * 1024 ** 3))["action"], "cannot")
        self.assertEqual(compat.decide(info, None, dict(host, state="none"))["action"], "setup")
        self.assertEqual(compat.decide(info, None, dict(host, state="failed"))["action"], "setup")
        # Windows mode too busy to answer is not Windows mode not set up.
        self.assertEqual(compat.decide(info, None, dict(host, state="unknown"))["action"], "windows-mode")
        self.assertEqual(compat.decide(info, None, dict(host, state=""))["action"], "windows-mode")
        self.assertEqual(compat.decide(info, None, dict(host, installed=False, state="unknown"))["action"], "setup")

    def test_empty_files_are_identified(self):
        path = os.path.join(self.dir, "empty.exe")
        open(path, "wb").close()
        self.assertEqual(compat.identify(path, check_signature=False)["kind"], "not-windows")

    def test_native_programs_still_say_whether_windows_mode_can_take_them(self):
        info = compat.identify(self.program("WhatsApp Installer.exe", "WhatsApp", "WhatsApp LLC"), check_signature=False)
        e = compat.lookup(info, self.entries)
        self.assertEqual(e["engine"], "native")
        host = {"memory": 16 * 1024 ** 3, "installed": True, "state": "ready"}
        d = compat.decide(info, e, host)
        self.assertEqual(d["action"], "native")
        self.assertEqual(d["windows"], "windows-mode")
        self.assertEqual(compat.decide(info, e, dict(host, state="none"))["windows"], "setup")
        self.assertEqual(compat.decide(info, e, dict(host, edition="home"))["windows"], "home")

    def test_not_a_program(self):
        p = os.path.join(self.dir, "notes.exe")
        with open(p, "wb") as f:
            f.write(b"hello")
        info = compat.identify(p, check_signature=False)
        self.assertEqual(compat.decide(info, None, {})["action"], "not-windows")

    def test_most_specific_match_wins(self):
        entries = [{"id": "a", "engine": "native", "match": {"words": ["acme"]}},
                   {"id": "b", "engine": "unsupported", "match": {"product": ["Invoice Maker"]}},
                   {"id": "c", "engine": "windows-mode", "match": {"sha256": ["ABC"]}}]
        info = {"file": "x.exe", "product": "Invoice Maker", "company": "Acme", "sha256": "abc"}
        self.assertEqual(compat.lookup(info, entries)["id"], "c")
        self.assertEqual(compat.lookup(dict(info, sha256="zzz"), entries)["id"], "b")
        self.assertEqual(compat.lookup(dict(info, sha256="zzz", product="Other"), entries)["id"], "a")


if __name__ == "__main__":
    unittest.main()


class Setup(unittest.TestCase):
    @staticmethod
    def msdm(key):
        body = bytearray(b"MSDM" + b"\0" * 32)
        body += (1).to_bytes(4, "little") + bytes(4) + (1).to_bytes(4, "little") + bytes(4) + (29).to_bytes(4, "little")
        body += key.encode()
        body[4:8] = len(body).to_bytes(4, "little")
        body[9] = (256 - sum(body) % 256) % 256
        return bytes(body)

    def test_apt_status_lines_become_progress(self):
        from winmode import setup
        self.assertEqual(setup.apt_progress("dlstatus:3:42.7:Retrieving file 3 of 40"),
                         "Downloading the parts Windows mode runs on, 42%")
        self.assertEqual(setup.apt_progress("pmstatus:qemu-system-x86:80:Installing qemu"),
                         "Installing the parts Windows mode runs on, 80%")
        self.assertIsNone(setup.apt_progress("E: Could not get lock /var/lib/dpkg/lock-frontend"))
        self.assertIsNone(setup.apt_progress("dlstatus:junk"))

    def test_the_latest_apt_progress_is_shown(self):
        from winmode import setup
        log = ("Reading package lists...\ndlstatus:1:10:a\ndlstatus:2:60:b\n"
               "E: something\npmstatus:qemu:30:Unpacking\nSetting up qemu\n")
        self.assertEqual(setup.latest_apt_progress(log), "Installing the parts Windows mode runs on, 30%")
        self.assertIsNone(setup.latest_apt_progress("Reading package lists...\n"))
        self.assertIsNone(setup.latest_apt_progress(""))

    def test_firmware_key(self):
        from winmode import setup
        key = "VK7JG-NPHTM-C97JM-9MPGT-3V66T"
        self.assertEqual(setup.parse_msdm(self.msdm(key)), key)
        broken = bytearray(self.msdm(key))
        broken[60] ^= 1
        self.assertIsNone(setup.parse_msdm(bytes(broken)))
        self.assertIsNone(setup.parse_msdm(b"SLIC" + bytes(81)))

    def test_key_shape(self):
        from winmode import setup
        self.assertTrue(setup.key_shape_ok("VK7JG-NPHTM-C97JM-9MPGT-3V66T"))
        self.assertFalse(setup.key_shape_ok("VK7JG-NPHTM-C97JM-9MPGT-3V66"))
        self.assertFalse(setup.key_shape_ok("AAAAA-BBBBB-CCCCC-DDDDD-EEEEE"))
        self.assertFalse(setup.key_shape_ok("NNBCD-FGHJK-MPQRT-VWXY2-34678"))

    def test_office_plan(self):
        from winmode import setup
        self.assertIn('Product ID="O365BusinessRetail"', setup.office_config("business", "en-GB"))
        self.assertIn('Product ID="O365HomePremRetail"', setup.office_config("anything", "en-GB"))
        self.assertNotIn('ExcludeApp ID="Excel"', setup.office_config("personal", "en-GB"))

    def test_office_by_product_key(self):
        from winmode import setup
        self.assertIn('Product ID="HomeBusiness2024Retail"', setup.office_config("key", "en-GB"))

    def started(self, request):
        """The record a first setup leaves from this request, with nothing
        installed: no virtual PC, no download, no worker."""
        from winmode import setup

        class Svc:
            cfg = {"domain": "wildos-windows"}

            def __init__(self):
                self.state = {}

            def save_state(self):
                pass

            def notify(self):
                pass

        tmp = tempfile.mkdtemp()
        saved = (setup.virsh.state, setup.SECRETS, setup.MARKER, setup.forget_windows_iso)
        setup.virsh.state = lambda domain: ""
        setup.SECRETS, setup.MARKER = os.path.join(tmp, "secrets"), os.path.join(tmp, "setting-up")
        setup.forget_windows_iso = lambda own=False: None
        try:
            s = setup.Setup(Svc())
            s.launch = lambda: None
            return s.start(request, 1000), s
        finally:
            setup.virsh.state, setup.SECRETS, setup.MARKER, setup.forget_windows_iso = saved

    def test_licence_terms_must_be_accepted(self):
        base = {"licence": {"source": "firmware"}, "options": {"office": True}}
        why, s = self.started(dict(base))
        self.assertEqual(why, "Accept Microsoft's licence terms first.")
        self.assertEqual(s.rec, {})
        # Office chosen: its terms too.
        why, _ = self.started(dict(base, terms={"windows": True}))
        self.assertEqual(why, "Accept Microsoft's licence terms first.")
        why, _ = self.started(dict(base, options={"office": False}, terms={"windows": True}))
        self.assertEqual(why, "")

    def test_accepted_terms_are_kept_with_the_setup(self):
        why, s = self.started({"licence": {"source": "firmware"}, "options": {"office": True, "officePlan": "key"},
                               "terms": {"windows": True, "office": True}, "background": True})
        self.assertEqual(why, "")
        self.assertEqual({k: v for k, v in s.rec["terms"].items() if k != "at"}, {"windows": True, "office": True})
        self.assertGreater(s.rec["terms"]["at"], 0)
        self.assertEqual(s.rec["options"]["officePlan"], "key")
        st = s.status()
        self.assertTrue(st["background"])
        self.assertEqual(st["terms"]["windows"], True)

    @unittest.skipUnless(hasattr(os, "setpriority") and os.path.exists("/proc/self/task"), "Linux only")
    def test_setup_runs_on_spare_capacity(self):
        import ctypes
        import threading
        from winmode import setup
        seen = {}

        def work():
            setup.spare_capacity()
            tid = threading.get_native_id()
            seen["nice"] = os.getpriority(os.PRIO_PROCESS, tid)
            seen["io"] = ctypes.CDLL(None, use_errno=True).syscall(252, 1, tid) >> 13
        t = threading.Thread(target=work)
        t.start()
        t.join()
        self.assertEqual(seen["nice"], 19)
        self.assertEqual(seen["io"], 3)
        # Only that thread: the service's own stays as it was.
        self.assertNotEqual(os.getpriority(os.PRIO_PROCESS, threading.get_native_id()), 19)

    def test_office_follows_host_language(self):
        from winmode import setup
        uk = setup.office_config("personal", "en-GB")
        self.assertIn('<Language ID="en-gb"/>', uk)
        self.assertIn('<Product ID="ProofingTools">', uk)
        self.assertIn('<Language ID="MatchOS"/>', uk)
        # A language the Office Deployment Tool doesn't know would stop the
        # install, so it falls back to Windows' own.
        odd = setup.office_config("personal", "cy-GB")
        self.assertNotIn("cy-gb", odd)
        self.assertNotIn("ProofingTools", odd)
        self.assertIn('<Language ID="MatchOS"/>', odd)

    def test_templates_fill_every_field(self):
        from winmode import setup
        here = os.path.join(os.path.dirname(__file__), "..", "data", "templates")
        orig = setup.TEMPLATES
        setup.TEMPLATES = here
        try:
            with self.assertRaises(RuntimeError):
                setup.render("network.xml.in", {"NAME": "n"})
            text = setup.render("network.xml.in", {"NAME": "n", "BRIDGE": "b", "GW": "1.2.3.1", "GUEST_IP": "1.2.3.4",
                                                   "GUEST_MAC": "52:54:00:00:00:01"})
            self.assertIn("<name>n</name>", text)
        finally:
            setup.TEMPLATES = orig

    def test_progress(self):
        from winmode import setup

        class Svc:
            cfg = {}
            state = {"setup": {"running": True, "stage": "install", "options": {"office": False},
                               "licence": {"source": "none"},
                               "stages": {"media": {"state": "done"}, "install": {"state": "active", "percent": 50}}}}

        s = setup.Setup(Svc())
        st = s.status()
        self.assertEqual([x["id"] for x in st["stages"]], ["media", "install", "activate", "tune"])
        # media 25 of 85 done, install half of 45: 47.5 of 85
        self.assertEqual(st["percent"], 56)
        self.assertEqual(st["stages"][2]["title"], "Activation")
        self.assertTrue(st["left"].startswith("About "))


class LaunchLoadingWindow(unittest.TestCase):
    """Which program a launch's loading window waits for."""

    def opened(self, app_id, path):
        from winmode import agent
        a = agent.Agent.__new__(agent.Agent)
        a.removing, a.activation, a.queue, a.watched = False, None, [], []
        a.host, a.windows, a.pending, a.learned, a.stage_timer = {"state": "Running"}, [], {}, {}, None
        a.conn, a.remote = type("Conn", (), {"open": True, "running": True})(), Remote()
        a.end_preparing = lambda: None
        a.show_starting = lambda name, app: None
        a.wake_then_launch = lambda: None
        a.watch_launch = lambda *args: None
        a.watch_installer = lambda path: None
        a.watch_stuck = lambda launch: None
        seen = []
        a.open_app_window = lambda app, name, program="", *rest: seen.append(program) or {"token": 0, "closed": False,
                                                                                        "spawned": False}
        a.launch(path, [], "Setup", app_id, lambda message: None)
        return seen[0]

    def test_an_installer_takes_whichever_window_comes_first(self):
        # A first stage that relaunches itself from Temp, or msiexec's own
        # window, isn't the program that was started.
        self.assertEqual(self.opened("installer", r"Z:\Downloads\DiscordSetup.exe"), "")

    def test_an_app_waits_for_its_own_program(self):
        self.assertEqual(self.opened("word", r"C:\Program Files\Microsoft Office\root\Office16\WINWORD.EXE"),
                         r"C:\Program Files\Microsoft Office\root\Office16\WINWORD.EXE")


class InstallerKeepsWindowsRunning(unittest.TestCase):
    """An installer working with no window on screen isn't paused under it."""

    def watch(self, answers):
        from unittest import mock
        from winmode import agent
        a = agent.Agent.__new__(agent.Agent)
        kept, timers = [], []
        a.call = lambda method, args=None, signature=None, done=None, timeout=600: kept.append((method, args))
        a.call_json = lambda method, args, signature, done, timeout=600: done(answers.pop(0))
        with mock.patch.object(agent.GLib, "timeout_add_seconds", lambda s, fn: timers.append(fn)):
            a.watch_installer(r"Z:\Downloads\setup.exe")
            while timers and answers:
                timers.pop(0)()
        return kept, timers

    def test_each_yes_keeps_windows_running_and_two_noes_end_it(self):
        yes, no = {"type": "running", "running": True}, {"type": "running", "running": False}
        kept, timers = self.watch([yes, yes, no, yes, no, no])
        self.assertEqual(kept, [("KeepRunning", (60,))] * 3)
        self.assertEqual(timers, [])

    def test_an_installer_not_yet_started_is_waited_for(self):
        no, yes = {"type": "running", "running": False}, {"type": "running", "running": True}
        kept, _ = self.watch([no, no, yes])
        self.assertEqual(kept, [("KeepRunning", (60,))])

    def test_the_service_hold_ends_by_itself(self):
        from unittest import mock
        from winmode import lifecycle, system
        svc = system.Service.__new__(system.Service)
        svc.life, svc.installer_timer = lifecycle.Lifecycle(60), None
        svc.schedule_idle = lambda: None
        timers = []
        with mock.patch.object(system.GLib, "timeout_add_seconds", lambda s, fn: timers.append((s, fn)) or len(timers)), \
                mock.patch.object(system.GLib, "source_remove", lambda t: None):
            svc.m_keep_running(None, 600)
            self.assertTrue(svc.life.busy())
            self.assertEqual(timers[0][0], system.INSTALLER_HOLD_MAX)
            timers[0][1]()
            self.assertFalse(svc.life.busy())
            svc.m_keep_running(None, 60)
            svc.m_keep_running(None, 0)
            self.assertFalse(svc.life.busy())


class DesktopKeepsWindowsRunning(unittest.TestCase):
    """Issue 304: the whole Windows desktop has no app windows of its own,
    so Windows was paused under it a minute after it opened. Start stopped
    answering, and the desktop vanished when the connection gave up."""

    def service(self):
        from winmode import lifecycle, system
        svc = system.Service.__new__(system.Service)
        svc.life, svc.desktop_timer = lifecycle.Lifecycle(60), None
        svc.schedule_idle = lambda: None
        return svc

    def test_the_desktop_alone_keeps_windows_running(self):
        from unittest import mock
        from winmode import lifecycle, system
        svc = self.service()
        timers = []
        with mock.patch.object(system.GLib, "timeout_add_seconds", lambda s, fn: timers.append((s, fn)) or len(timers)), \
                mock.patch.object(system.GLib, "source_remove", lambda t: None):
            svc.life.update(0, vm_state="running", windows=0)
            self.assertTrue(svc.life.due(61))
            svc.m_desktop_open(None, 120)
            self.assertFalse(svc.life.due(10_000))
            svc.m_desktop_open(None, 0)
            self.assertFalse(svc.life.busy())

    def test_a_hold_nobody_renews_ends_by_itself(self):
        from unittest import mock
        from winmode import system
        svc = self.service()
        timers = []
        with mock.patch.object(system.GLib, "timeout_add_seconds", lambda s, fn: timers.append((s, fn)) or len(timers)), \
                mock.patch.object(system.GLib, "source_remove", lambda t: None):
            svc.m_desktop_open(None, 86400)
            self.assertEqual(timers[0][0], system.DESKTOP_HOLD_MAX)
            timers[0][1]()
            self.assertFalse(svc.life.busy())

    def test_the_agent_renews_while_the_desktop_is_open(self):
        from unittest import mock
        from winmode import agent
        a = agent.Agent.__new__(agent.Agent)
        calls, timers = [], []
        a.call = lambda method, args=None, signature=None, done=None, timeout=600: calls.append((method, args))
        a.m_refresh = lambda sender: None
        a.desktop = mock.Mock(running=True, ended_badly=lambda: None)
        with mock.patch.object(agent.GLib, "timeout_add_seconds", lambda s, fn: timers.append(fn) or len(timers)):
            a.desktop_changed(True)
            self.assertTrue(timers[0]())
            self.assertEqual(calls, [("DesktopOpen", (120,))] * 2)
            a.desktop.running = False
            self.assertFalse(timers[0]())
            a.desktop_changed(False)
        self.assertEqual(calls[-1], ("DesktopOpen", (0,)))

    def test_a_desktop_that_ended_by_itself_offers_report_a_problem(self):
        import tempfile
        from unittest import mock
        from winmode import agent
        a = agent.Agent.__new__(agent.Agent)
        a.call = lambda *args, **kw: None
        a.desktop = mock.Mock(running=False, ended_badly=lambda: "exit 1")
        with tempfile.TemporaryDirectory() as runtime, mock.patch.dict(os.environ, {"XDG_RUNTIME_DIR": runtime}), \
                mock.patch.object(agent.GLib, "timeout_add_seconds", lambda s, fn: 1):
            a.desktop_changed(False)
            folder = os.path.join(runtime, "wildos-report", "crashes")
            notes = os.listdir(folder)
            self.assertEqual(len(notes), 1)
            self.assertTrue(notes[0].endswith(".crash"))
            note = read(os.path.join(folder, notes[0]))
        self.assertIn("comm=wildos-rdp\n", note)
        self.assertIn("exe=/usr/libexec/wildos/wildos-rdp\n", note)
        self.assertIn("signal=exit 1\n", note)

    def test_how_the_desktop_ended(self):
        from winmode import rdp
        c = rdp.Connection(lambda o: None, lambda: None, "/nonexistent/desktop.log", desktop=True)
        for status, ended_here, want in ((0, False, None), (1 << 8, False, "exit 1"), (11, False, "signal 11"),
                                         (1 << 8, True, None), (None, False, None)):
            c.exit_status, c.ended_here = status, ended_here
            self.assertEqual(c.ended_badly(), want)


class UninstallApp(unittest.TestCase):
    """Settings' Uninstall for a Windows app (wild-guest's Uninstall.cs)."""

    def agent(self, answers):
        from winmode import agent
        a = agent.Agent.__new__(agent.Agent)
        a.removing = False
        a.registry = {"steam": {"name": "Steam", "target": r"C:\Program Files (x86)\Steam\steam.exe"}}
        a.installers, a.installed_since_refresh = {}, False
        a.asked, a.launched, a.refreshed = [], [], 0

        def call_json(method, args=None, signature=None, done=None, timeout=600):
            a.asked.append((method, args))
            done(answers[method])
        a.call_json = call_json
        a.m_refresh = lambda sender, defer=None: setattr(a, "refreshed", a.refreshed + 1)

        def launch(path, args, name, app_id, done):
            a.launched.append((path, args, name, app_id))
            done("")
        a.launch = launch
        return a

    def answer(self, d):
        import json
        return json.loads(d.out[0])

    def test_a_program_opens_its_own_uninstaller_unsplit(self):
        a, d = self.agent({"Wake": {"ok": True},
                           "Uninstall": {"type": "uninstaller", "name": "Steam",
                                         "program": r"C:\Program Files (x86)\Steam\uninstall.exe", "arguments": ""}}), Defer()
        a.m_uninstall_app(None, "steam", d)
        self.assertEqual(a.asked[1], ("Uninstall", (r"C:\Program Files (x86)\Steam\steam.exe",)))
        self.assertEqual(a.launched, [(r"C:\Program Files (x86)\Steam\uninstall.exe", [], "Steam", "installer")])
        self.assertIn("uninstall", a.installers)
        self.assertTrue(a.installed_since_refresh)
        self.assertEqual(self.answer(d)["state"], "opened")

    def test_msi_arguments_are_split_windows_style(self):
        a, d = self.agent({"Wake": {"ok": True},
                           "Uninstall": {"type": "uninstaller", "name": "X", "program": "MsiExec.exe",
                                         "arguments": '/X{23C28AD0-2B29-414F-89FA-C8CB0BE36CFD} NAME="a b"'}}), Defer()
        a.m_uninstall_app(None, "steam", d)
        self.assertEqual(a.launched[0][1], ["/X{23C28AD0-2B29-414F-89FA-C8CB0BE36CFD}", "NAME=a b"])

    def test_a_store_app_is_removed_and_start_refreshed(self):
        a, d = self.agent({"Wake": {"ok": True}, "Uninstall": {"type": "uninstalled"}}), Defer()
        a.m_uninstall_app(None, "steam", d)
        self.assertEqual(self.answer(d)["state"], "removed")
        self.assertEqual(a.refreshed, 1)
        self.assertEqual(a.launched, [])

    def test_no_uninstaller_says_where_to_go(self):
        a, d = self.agent({"Wake": {"ok": True}, "Uninstall": {"type": "error", "error": "no-uninstaller"}}), Defer()
        a.m_uninstall_app(None, "steam", d)
        out = self.answer(d)
        self.assertEqual(out["state"], "failed")
        self.assertIn("Windows' own Settings", out["message"])

    def test_windows_that_will_not_start_is_said(self):
        a, d = self.agent({"Wake": {"ok": False, "message": "No room."}}), Defer()
        a.m_uninstall_app(None, "steam", d)
        self.assertEqual(self.answer(d), {"state": "failed", "message": "No room."})
        self.assertEqual([m for m, _ in a.asked], ["Wake"])

    def test_an_app_already_gone_counts_as_removed(self):
        import json
        a = self.agent({})
        self.assertEqual(json.loads(a.m_uninstall_app(None, "nothing", Defer()))["state"], "removed")


class MicrosoftAccountActivation(unittest.TestCase):
    """Settings' Use a licence on my Microsoft account (issue 56): a second
    account just for it, the policy lifted meanwhile, everything put back
    afterwards, even after an interruption."""

    def service(self, licence_status="0", fail_create=False, cleanup="done", ping=True):
        from types import SimpleNamespace
        from unittest import mock
        from winmode import activation
        saved, ran, passwords, setup_saves = [], [], [], []
        svc = SimpleNamespace(domain="w", cfg={"account": "wild"}, state={})
        svc.save_state = lambda: saved.append(json.loads(json.dumps(svc.state)))
        svc.setup = SimpleNamespace(rec={"licence": {"source": "none", "activated": False}},
                                    save=lambda **kw: setup_saves.append(kw))

        def powershell(domain, script, timeout=60):
            if "SoftwareLicensingProduct" in script:
                ran.append("status")
                return 0, licence_status + "\r\n", ""
            if "New-LocalUser" in script:
                ran.append("create")
                # The record is on disk before Windows changes.
                self.assertEqual(saved[-1]["activation"]["stage"], "creating")
                return (1, "", "boom") if fail_create else (0, "sid S-1-5-21-1-2-3-1002\r\n", "")
            if "Remove-LocalUser" in script:
                ran.append("cleanup")
                return 0, cleanup + "\r\n", ""
            raise AssertionError(script)

        for p in (mock.patch.object(activation.qga, "powershell", powershell),
                  mock.patch.object(activation.qga, "set_password", lambda d, account, pw: passwords.append((account, pw))),
                  mock.patch.object(activation.qga, "ping", lambda d, t=3: ping)):
            p.start()
            self.addCleanup(p.stop)
        act = activation.Activation(svc, lambda: "Secret123a7Q")
        return act, svc, ran, passwords, saved, setup_saves

    def test_the_account_is_made_and_its_password_set_off_the_command_line(self):
        from winmode import activation
        act, svc, ran, passwords, saved, _ = self.service()
        out = act.start()
        self.assertEqual(out, {"account": "activate", "password": "Secret123a7Q"})
        self.assertEqual(ran, ["status", "create"])
        self.assertEqual(passwords, [("activate", "Secret123a7Q")])
        self.assertEqual(svc.state["activation"]["stage"], "open")
        self.assertEqual(svc.state["activation"]["sid"], "S-1-5-21-1-2-3-1002")
        self.assertNotIn("Secret123a7Q", activation.create_script("activate", "wild"))
        self.assertNotIn("Secret123a7Q", json.dumps(saved))
        self.assertFalse(act.needs_cleanup())

    def test_an_activated_windows_needs_no_account(self):
        act, svc, ran, passwords, _, setup_saves = self.service(licence_status="1")
        out = act.start()
        self.assertTrue(out["activated"])
        self.assertEqual(ran, ["status"])
        self.assertEqual(passwords, [])
        self.assertNotIn("activation", svc.state)
        # Activated before this started: the licence's source stays as it was.
        self.assertEqual(setup_saves, [{"licence": {"source": "none", "activated": True}}])

    def test_activated_during_it_is_recorded_as_the_accounts(self):
        act, svc, ran, _, _, setup_saves = self.service()
        act.start()
        ran.clear()
        self.assertFalse(act.check())
        self.assertEqual(setup_saves, [])
        act.license_status = lambda: 1
        self.assertTrue(act.check())
        self.assertEqual(setup_saves, [{"licence": {"source": "account", "activated": True}}])

    def test_ending_removes_the_record_only_once_windows_is_put_back(self):
        act, svc, ran, _, _, _ = self.service()
        act.start()
        self.assertEqual(act.end(), "")
        self.assertNotIn("activation", svc.state)
        self.assertEqual(ran[-1], "cleanup")
        self.assertFalse(act.needs_cleanup())

    def test_a_clean_up_that_did_not_finish_is_tried_again(self):
        act, svc, ran, _, _, _ = self.service(cleanup="left profile")
        act.start()
        self.assertIn("tries again", act.end())
        self.assertIn("activation", svc.state)
        self.assertTrue(act.needs_cleanup())

    def test_windows_not_running_keeps_the_record_for_later(self):
        act, svc, ran, _, _, _ = self.service(ping=False)
        svc.state["activation"] = {"stage": "open", "account": "activate", "sid": "S-1-5-21-9", "started": time.time()}
        self.assertIn("next time it starts", act.end())
        self.assertIn("activation", svc.state)
        self.assertNotIn("cleanup", ran)
        self.assertTrue(act.needs_cleanup())

    def test_a_failed_start_cleans_up_what_it_made(self):
        act, svc, ran, passwords, _, _ = self.service(fail_create=True)
        out = act.start()
        self.assertIn("couldn't add the account", out["message"])
        self.assertEqual(ran, ["status", "create", "cleanup"])
        self.assertEqual(passwords, [])
        self.assertNotIn("activation", svc.state)

    def test_a_record_from_an_earlier_run_is_cleaned_up(self):
        act, svc, _, _, _, _ = self.service()
        svc.state["activation"] = {"stage": "open", "account": "activate", "sid": "S-1-5-21-9", "started": time.time()}
        # Found at start-up: this run of the service didn't start it.
        self.assertTrue(act.needs_cleanup())
        act.owned = True
        self.assertFalse(act.needs_cleanup())
        # Past its hour, even this run's own is ended.
        svc.state["activation"]["started"] = time.time() - 3700
        self.assertTrue(act.needs_cleanup())

    def test_a_new_start_clears_a_leftover_first(self):
        act, svc, ran, _, _, _ = self.service()
        svc.state["activation"] = {"stage": "ending", "account": "activate", "sid": "S-1-5-21-9", "started": time.time()}
        act.start()
        self.assertEqual(ran, ["cleanup", "status", "create"])
        self.assertEqual(svc.state["activation"]["stage"], "open")
        self.assertTrue(act.owned)

    def test_windows_modes_own_account_is_never_used(self):
        from winmode import activation
        self.assertFalse(activation.safe_name("wild", "wild"))
        self.assertFalse(activation.safe_name("WILD", "wild"))
        self.assertFalse(activation.safe_name("a'b", "wild"))
        self.assertTrue(activation.safe_name("activate", "wild"))
        script = activation.cleanup_script("activate", "S-1-5-21-9", "wild")
        self.assertIn("$keep = 'wild'", script)
        self.assertIn("'refused'; exit 1", script)
        self.assertIn("throw 'refusing the Windows mode account'", activation.create_script("activate", "wild"))

    def test_the_policy_goes_back_before_anything_else(self):
        from winmode import activation
        script = activation.cleanup_script("activate", "S-1-5-21-9", "wild")
        restore = script.index("-Name 'NoConnectedUser' -Value 1")
        self.assertLess(restore, script.index("logoff.exe"))
        self.assertLess(restore, script.index("Remove-LocalUser"))
        self.assertLess(script.index("Remove-Item -Force 'C:\\ProgramData\\WildOS\\activation.json'"), script.index("logoff.exe"))
        create = activation.create_script("activate", "wild")
        self.assertIn("-Name 'NoConnectedUser' -Value 0", create)
        # The marker tune.ps1 honours is written before the policy is lifted.
        self.assertLess(create.index("activation.json"), create.index("'NoConnectedUser' -Value 0"))
        self.assertIn("S-1-5-32-544", create)

    def test_tune_leaves_the_policy_alone_while_activating(self):
        tune = read(os.path.join(DATA, "..", "guest", "tune.ps1"))
        gate = tune.index('$activation = Get-Item "$stateDir\\activation.json"')
        policy = tune.index("'NoConnectedUser' 1")
        self.assertLess(gate, policy)
        self.assertIn("if (-not $activation -or $activation.LastWriteTime -lt (Get-Date).AddDays(-1)) {", tune[gate:policy])
        # The new version reaches Windows through upkeep, but the long
        # capabilities check stays keyed to its own version.
        self.assertIn("$version = '6'", tune)
        self.assertIn("$featuresVersion = '2'", tune)
        self.assertIn('$state.features -ne "$featuresVersion/$buildId"', tune)

    def test_tune_lets_onedrive_run(self):
        # #320: the policy ended OneDrive as it started; version 6 clears it
        # where earlier versions set it, and nothing sets it again.
        tune = read(os.path.join(DATA, "..", "guest", "tune.ps1"))
        self.assertIn("Clear-Policy \"$p\\OneDrive\" 'DisableFileSyncNGSC'", tune)
        self.assertNotIn("Set-Policy \"$p\\OneDrive\"", tune)


class AccountActivationAgent(unittest.TestCase):
    def agent(self, start_reply=None):
        from winmode import agent
        a = agent.Agent.__new__(agent.Agent)
        a.removing, a.preparing, a.queue, a.windows = False, None, [], []
        a.host = {"guest_address": "192.168.207.10", "rdp_port": 3389, "account": "wild"}
        a.conn, a.desktop, a.activation_desktop = Client(True), Client(True), Client()
        a.activation = a.activation_account = a.activation_result = a.activation_timer = None
        a.activation_tidied = False
        a.asked, a.forgotten, a.reopened = [], [], []
        a.keyring = type("K", (), {"memory": {}, "put": lambda self, k, v: None,
                                   "forget": lambda self, k: a.forgotten.append(k)})()
        a.replies = {"ActivationStart": start_reply or {"account": "activate", "password": "pw2", "domain": "WILDPC"},
                     "ActivationCheck": {"activated": False, "active": True}}

        def call_json(method, args=None, signature=None, done=None, timeout=600):
            a.asked.append(method)
            done(a.replies[method])
        a.call_json = call_json
        a.call = lambda method, args=None, signature=None, done=None, timeout=600: (a.asked.append(method), done(""))
        a.end_preparing = lambda: None
        a.changed = lambda: None
        a.refresh_host = lambda then=None: None
        a.reopen_windows = lambda within=90: a.reopened.append(within)
        a.windows_state_sent, a.preconnect_for, a.options, a.pending = None, None, {}, {}
        a.remote = Remote()
        return a

    def run_in(self, fn):
        from unittest import mock
        from winmode import agent
        with mock.patch.object(agent.dbusutil, "in_thread", lambda fn, *args, done=None: fn(*args)), \
                mock.patch.object(agent.GLib, "timeout_add_seconds", lambda s, fn: 7), \
                mock.patch.object(agent.GLib, "source_remove", lambda t: None):
            return fn()

    def start(self, a):
        d = Defer()
        self.run_in(lambda: a.m_activate_with_account(None, d))
        return d

    def test_the_desktop_opens_signed_in_to_the_account_for_activating(self):
        a = self.agent()
        d = self.start(a)
        self.assertEqual(d.out, [""])
        self.assertEqual(a.activation, "open")
        self.assertEqual(a.conn.stopped, 1)
        self.assertEqual(a.desktop.stopped, 1)
        args = a.activation_desktop.started[0]
        self.assertIn("/u:activate", args)
        self.assertIn("/d:WILDPC", args)
        self.assertIn("/title:Activate Windows", args)
        # Not the person's shared folders.
        self.assertFalse(any(x.startswith("/drive:") for x in args))
        self.assertEqual(a.m_activation_password(None), "pw2")

    def test_nothing_else_takes_the_session_meanwhile(self):
        from winmode import agent
        a = self.agent()
        self.start(a)
        out = []
        a.launch(r"C:\Windows\notepad.exe", [], "Notepad", "notepad", out.append)
        self.assertEqual(out, [agent.ACTIVATING])
        self.assertEqual(a.m_open_desktop(None, Defer()), agent.ACTIVATING)

    def test_closing_the_window_ends_it_and_forgets_the_password(self):
        a = self.agent()
        self.start(a)
        self.run_in(lambda: a.activation_desktop_changed(False))
        self.assertEqual(a.asked[-2:], ["ActivationCheck", "ActivationEnd"])
        self.assertIsNone(a.activation)
        self.assertEqual(a.forgotten, ["activate"])
        self.assertEqual(a.activation_result, {"activated": False, "message": ""})
        self.assertEqual(a.m_activation_password(None), "")
        self.assertEqual(a.reopened, [60])

    def test_done_counts_an_activation_windows_reports_late(self):
        a = self.agent()
        self.start(a)
        a.replies["ActivationCheck"] = {"activated": True, "active": True}
        d = Defer()
        self.run_in(lambda: a.m_end_activation(None, d))
        self.assertEqual(d.out, [""])
        self.assertTrue(a.activation_result["activated"])

    def test_activated_ends_it_by_itself(self):
        a = self.agent()
        self.start(a)
        a.replies["ActivationCheck"] = {"activated": True, "active": True}
        self.run_in(a.check_activation)
        self.assertEqual(a.asked[-1], "ActivationEnd")
        self.assertTrue(a.activation_result["activated"])

    def test_already_activated_opens_nothing(self):
        a = self.agent({"activated": True, "message": "Windows is already activated."})
        d = self.start(a)
        self.assertEqual(d.out, [""])
        self.assertIsNone(a.activation)
        self.assertTrue(a.activation_result["already"])
        self.assertEqual(a.activation_desktop.started, [])
        self.assertEqual(a.conn.stopped, 0)

    def test_a_service_refusal_is_said(self):
        a = self.agent({"message": "No room."})
        d = self.start(a)
        self.assertEqual(d.out, ["No room."])
        self.assertIsNone(a.activation)

    def test_an_activation_from_before_the_agent_restarted_is_ended_once(self):
        from winmode import agent
        a = self.agent()
        st = {"state": "Running", "activation": {"stage": "open"}}
        a.call_json = lambda method, args=None, signature=None, done=None, timeout=600: (a.asked.append(method), done(st))
        a.set_windows = lambda ws: None
        a.end_connection_if_gone = lambda s: None
        for _ in range(2):
            self.run_in(lambda: agent.Agent.refresh_host(a))
            a.activation = None
        self.assertEqual(a.asked.count("ActivationEnd"), 1)


class TrayIconWakesWindows(unittest.TestCase):
    """A Windows app's tray icon clicked while Windows is paused (#435)."""

    def test_wake(self):
        from unittest import mock
        from gi.repository import GLib
        from winmode import agent
        a = agent.Agent.__new__(agent.Agent)
        a.removing = a.activation = None
        a.call_json, a.refresh_host = mock.Mock(), mock.Mock()
        bus = mock.Mock()
        rdp.RemoteApp(bus, on_wake=a.remote_wake)
        signal = bus.signal_subscribe.call_args[0][-1]
        signal(None, "", "", "", "WakeWanted", GLib.Variant("()", ()))
        self.assertEqual(a.call_json.call_args[0], ("Wake",))
        a.call_json.call_args[1]["done"]({})
        a.refresh_host.assert_called_once_with()
        a.removing = True
        signal(None, "", "", "", "WakeWanted", GLib.Variant("()", ()))
        self.assertEqual(a.call_json.call_count, 1)


class WindowsDesktopInStart(unittest.TestCase):
    """"Open the Windows desktop" on Windows mode's Start entry (D336)."""

    def setUp(self):
        from unittest import mock
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.entry = os.path.join(self.tmp.name, "applications", launchers.MODE_ENTRY)
        for patch in (mock.patch.dict(os.environ, {"XDG_DATA_HOME": self.tmp.name}), mock.patch.object(launchers, "refresh_menus")):
            started = patch.start()
            self.addCleanup(patch.stop)
        self.refreshed = started

    def offer(self, on):
        return launchers.offer_desktop(on, os.path.join(DATA, launchers.MODE_ENTRY), os.path.join(DATA, "windows-desktop-action.ini"))

    def test_the_action_comes_and_goes(self):
        import configparser
        self.assertFalse(self.offer(False))
        self.assertTrue(self.offer(True))
        self.assertFalse(self.offer(True))
        c = configparser.RawConfigParser(interpolation=None, strict=True)
        c.optionxform = str
        c.read_string(read(self.entry))
        self.assertEqual(c["Desktop Entry"]["Actions"], "WindowsDesktop;")
        self.assertEqual(c["Desktop Entry"]["Exec"], "wildos-winmode")
        self.assertEqual(c["Desktop Entry"]["TryExec"], "wildos-winmode")
        self.assertEqual(c["Desktop Action WindowsDesktop"]["Exec"], "wildos-winmode desktop")
        self.assertEqual(c["Desktop Action WindowsDesktop"]["Name[de]"], "Windows-Desktop öffnen")
        self.assertTrue(self.offer(False))
        self.assertFalse(os.path.exists(self.entry))
        self.assertEqual(self.refreshed.call_count, 2)

    def test_an_entry_the_person_made_is_left_alone(self):
        os.makedirs(os.path.dirname(self.entry))
        with open(self.entry, "w", encoding="utf-8") as f:
            f.write("[Desktop Entry]\nName=Mine\n")
        self.assertFalse(self.offer(True))
        self.assertFalse(self.offer(False))
        self.assertIn("Name=Mine", read(self.entry))

    def test_only_offered_once_windows_is_set_up(self):
        from unittest import mock
        from winmode import agent
        a = agent.Agent.__new__(agent.Agent)
        a.removing, a.desktop_offered = False, None
        with mock.patch.object(agent.launchers, "offer_desktop") as offer:
            def said(state):
                offer.reset_mock()
                a.offer_desktop(state)
                return offer.call_args and offer.call_args.args[0]
            self.assertIs(said({"state": "NotInstalled", "vm": ""}), False)
            self.assertIsNone(said({"state": "SettingUp", "vm": "running", "setup": {"running": True, "stage": "windows"}}))
            self.assertIs(said({"state": "Paused", "vm": "paused", "setup": {"running": False, "stage": "done"}}), True)
            self.assertIsNone(said({"state": "Running", "vm": "running"}))
            # virsh not answering for a moment is no reason to take it away.
            self.assertIsNone(said({"state": "Error", "vm": ""}))
            self.assertIs(said({"state": "NotInstalled", "vm": ""}), False)


class AccountActivationService(unittest.TestCase):
    def test_cleanup_resumes_once_windows_runs(self):
        from types import SimpleNamespace
        from winmode import system
        ended = []
        s = SimpleNamespace(busy_action=None, activation=SimpleNamespace(needs_cleanup=lambda: True),
                            end_activation=lambda done=None: ended.append(True))
        system.Service.resume_activation_cleanup(s)
        self.assertEqual(ended, [True])
        s.busy_action = "save"
        system.Service.resume_activation_cleanup(s)
        self.assertEqual(ended, [True])

    def test_the_title_stays_one_argument(self):
        args = rdp.desktop_arguments("h", 3389, "activate", "", title="Activate, Windows")
        self.assertIn("/title:Activate  Windows", args)
