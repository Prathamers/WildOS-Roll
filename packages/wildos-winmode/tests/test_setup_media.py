"""What setup does when the parts Windows mode runs on won't install, when
the Windows download is checked, and when Windows Setup is slow to start:
the cases behind GitHub discussions 181 and 183."""

import json
import os
import shutil
import subprocess
import tempfile
import time
import unittest
import xml.etree.ElementTree as ET

from winmode import setup

# apt-get's own words, from a Debian 13 container with the Wild OS stable
# repository and no trixie-backports.
UNRESOLVABLE = """Reading package lists...
Building dependency tree...
Reading state information...
Solving dependencies...
Some packages could not be installed. This may mean that you have
requested an impossible situation or if you are using the unstable
distribution that some required packages have not yet been created
or been moved out of Incoming.
The following information may help to resolve the situation:

The following packages have unmet dependencies:
 libfreerdp-client3-3 : Depends: libsso-mib0 (>= 0.5.0) but it is not installable
E: Unable to correct problems, you have held broken packages.
"""
FETCH = """Err:12 https://deb.debian.org/debian trixie/main amd64 qemu-system-x86 amd64 1:10.0.12+ds-0+deb13u1
  404  Not Found [IP: 151.101.2.132 443]
E: Failed to fetch https://deb.debian.org/debian/pool/main/q/qemu/qemu-system-x86_10.0.12.deb  404  Not Found
E: Unable to fetch some archives, maybe run apt-get update or try with --fix-missing?
"""
CLOCK = """E: Release file for https://deb.debian.org/debian/dists/trixie-updates/InRelease is not valid yet (invalid for another 3h 2min 1s). Updates for this repository will not be applied.
"""


def done(out="", code=0):
    return subprocess.CompletedProcess(["apt-get"], code, out, "")


class Svc:
    def __init__(self):
        self.cfg = {"domain": "wildos-windows", "account": "wild", "share_root": "/nonexistent-share"}
        self.state = {"setup": {"running": True, "options": {"office": False}, "licence": {"source": "none"},
                                "stages": {}, "done": []}}
        self.installed = False

    def save_state(self):
        pass

    def notify(self):
        pass

    def runtime_installed(self):
        self.installed = True


class AptReasons(unittest.TestCase):
    def test_a_part_the_sources_cant_provide_is_named(self):
        kind, line = setup.apt_reason(UNRESOLVABLE)
        self.assertEqual(kind, "unresolvable")
        self.assertEqual(line, "libfreerdp-client3-3 : Depends: libsso-mib0 (>= 0.5.0) but it is not installable")

    def test_a_failed_download_is_named(self):
        kind, line = setup.apt_reason(FETCH)
        self.assertEqual(kind, "fetch")
        self.assertTrue(line.startswith("Err:12 ") or line.startswith("E: Failed to fetch"), line)

    def test_a_wrong_clock_counts_as_a_download_problem(self):
        self.assertEqual(setup.apt_reason(CLOCK)[0], "fetch")

    def test_anything_else_gives_the_last_error(self):
        kind, line = setup.apt_reason("Setting up x...\nE: Sub-process /usr/bin/dpkg returned an error code (1)\n")
        self.assertEqual((kind, line), ("other", "E: Sub-process /usr/bin/dpkg returned an error code (1)"))
        self.assertEqual(setup.apt_reason(""), ("other", ""))


class Runtime(unittest.TestCase):
    """runtime() with apt-get answering from a script."""

    def setUp(self):
        self.saved = (setup.runtime_installed, setup.online, setup.subprocess.run, setup.log_file)
        setup.runtime_installed = lambda: False
        setup.online = lambda: True
        setup.log_file = lambda text: self.logged.append(text)
        real_run = subprocess.run

        def run(cmd, *a, **kw):
            if cmd[:1] == ["systemctl"]:
                return subprocess.CompletedProcess(cmd, 3, "", "")
            return real_run(cmd, *a, **kw)
        setup.subprocess.run = run
        self.logged = []
        self.svc = Svc()
        self.s = setup.Setup(self.svc)
        self.answers = []
        self.asked = []

        def apt(args, env, timeout, refresh=False, progress=False):
            self.asked.append("update" if "update" in args else "install")
            return self.answers.pop(0)
        self.s.apt = apt

    def tearDown(self):
        setup.runtime_installed, setup.online, setup.subprocess.run, setup.log_file = self.saved

    def test_parts_that_cant_be_installed_stop_with_apts_reason(self):
        self.answers = [done(), done(UNRESOLVABLE, 100)]
        with self.assertRaises(setup.Problem) as e:
            self.s.runtime()
        self.assertEqual(e.exception.kind, "failed")
        self.assertFalse(e.exception.retry)
        self.assertIn("libsso-mib0", e.exception.detail)
        self.assertEqual(setup.problem_record(e.exception)["detail"], e.exception.detail)
        # apt's whole answer is kept in setup.log.
        self.assertTrue(any("unmet dependencies" in text for text in self.logged))

    def test_stale_lists_show_why_the_refresh_failed(self):
        self.answers = [done(CLOCK, 100), done(UNRESOLVABLE, 100)]
        with self.assertRaises(setup.Problem) as e:
            self.s.runtime()
        self.assertEqual(e.exception.kind, "download")
        self.assertIn("libsso-mib0", e.exception.detail)
        self.assertIn("not valid yet", e.exception.detail)

    def test_a_failed_download_refreshes_the_lists_and_tries_once_more(self):
        self.answers = [done(), done(FETCH, 100), done(), done()]
        self.s.runtime()
        self.assertEqual(self.asked, ["update", "install", "update", "install"])
        self.assertTrue(self.svc.installed)

    def test_a_download_that_keeps_failing_says_which(self):
        self.answers = [done(), done(FETCH, 100), done(), done(FETCH, 100)]
        with self.assertRaises(setup.Problem) as e:
            self.s.runtime()
        self.assertEqual(e.exception.kind, "download")
        self.assertIn("404", e.exception.detail)

    def test_problems_card_carries_the_detail(self):
        self.s.save(stage="media")
        self.s.fail_with(setup.Problem("failed", "Some of the parts...", retry=False, detail="x : Depends: y"))
        self.assertEqual(self.s.status()["problem"]["detail"], "x : Depends: y")


class Signature(unittest.TestCase):
    """windows_iso() on a finished download in a temporary cache."""

    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.saved = (setup.CACHE, setup.WINDOWS_ISO, setup.is_iso, setup._sha256, setup.log_file)
        setup.CACHE = self.tmp
        setup.WINDOWS_ISO = os.path.join(self.tmp, "windows.iso")
        setup.is_iso = lambda path: os.path.exists(path)
        setup.log_file = lambda text: None
        self.iso = os.path.join(self.tmp, "windows.iso")
        with open(self.iso, "wb") as f:
            f.write(b"Windows 11" * 1000)
        self.meta_path = os.path.join(self.tmp, "windows-iso.json")
        with open(self.meta_path, "w") as f:
            json.dump({"url": "https://example.invalid/w.iso", "file": "w.iso", "fetched": time.time(),
                       "sha256": setup.hashlib.sha256(b"Windows 11" * 1000).hexdigest()}, f)
        self.s = setup.Setup(Svc())
        self.hashed = 0
        real = self.saved[3]

        def counted(*a, **kw):
            self.hashed += 1
            return real(*a, **kw)
        setup._sha256 = counted

    def tearDown(self):
        setup.CACHE, setup.WINDOWS_ISO, setup.is_iso, setup._sha256, setup.log_file = self.saved
        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_a_checked_download_isnt_hashed_again_after_going_back(self):
        self.s.windows_iso()
        self.assertEqual(self.hashed, 1)
        self.assertTrue(self.s.done("windows-iso"))
        # The install failed twice and setup went back to the media stage.
        self.s.unmark("windows-iso")
        self.s.windows_iso()
        self.assertEqual(self.hashed, 1)
        self.assertTrue(self.s.done("windows-iso"))

    def test_a_changed_download_is_checked_again(self):
        self.s.windows_iso()
        self.s.unmark("windows-iso")
        with open(self.iso, "ab") as f:
            f.write(b"!")
        with self.assertRaises(setup.Problem):
            # Fails Microsoft's signature, is deleted, and the fresh link
            # is asked for from Microsoft (refused here: no network).
            setup.msdl.fetch, saved = (lambda lang: (_ for _ in ()).throw(setup.msdl.Refused("test"))), setup.msdl.fetch
            try:
                self.s.windows_iso()
            finally:
                setup.msdl.fetch = saved
        self.assertEqual(self.hashed, 2)
        self.assertFalse(os.path.exists(self.iso))

    def test_hashing_shows_how_far_it_is(self):
        shown = []
        clock = [0.0]
        saved = setup.time.monotonic

        def tick():
            clock[0] += 1.5
            return clock[0]
        setup.time.monotonic = tick
        try:
            with open(self.iso, "wb") as f:
                f.truncate(64 * 1024 * 1024)
            setup._sha256(self.iso, None, lambda d, t: shown.append((d, t)))
        finally:
            setup.time.monotonic = saved
        self.assertTrue(shown)
        self.assertTrue(all(t == 64 * 1024 * 1024 and 0 < d <= t for d, t in shown))
        self.s.save(stage="media")
        self.s.check_signature(self.iso)
        self.assertEqual(self.s.rec["stages"]["media"]["percent"], 89)


class Drivers(unittest.TestCase):
    """virtio_iso(): dl.wildos.io's copy first, Fedora's when that fails
    (issues 306 and 312)."""

    GOOD = b"virtio drivers" * 1000

    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.saved = (setup.CACHE, setup.is_iso, setup.log_file, setup._virtio_mirror, setup._redirect)
        setup.CACHE = self.tmp
        setup.is_iso = lambda path: os.path.exists(path)
        setup.log_file = lambda text: None
        setup._redirect = lambda url: None
        self.s = setup.Setup(Svc())
        self.fetched = []
        self.serve = {}

        def download(url, target, *a, **kw):
            self.fetched.append(url)
            if url not in self.serve:
                raise setup.Problem("download", "unreachable")
            with open(target, "wb") as f:
                f.write(self.serve[url])
        self.s.download = download
        self.mirror = {"url": "https://dl.wildos.io/winmode/virtio-win-0.1.302.iso",
                       "sha256": setup.hashlib.sha256(self.GOOD).hexdigest()}
        setup._virtio_mirror = lambda: self.mirror
        self.fedora = setup.VIRTIO_BASE + "/stable-virtio/virtio-win.iso"

    def tearDown(self):
        setup.CACHE, setup.is_iso, setup.log_file, setup._virtio_mirror, setup._redirect = self.saved
        shutil.rmtree(self.tmp, ignore_errors=True)

    def iso(self):
        with open(os.path.join(self.tmp, "virtio-win.iso"), "rb") as f:
            return f.read()

    def test_the_mirror_is_used_when_it_matches(self):
        self.serve[self.mirror["url"]] = self.GOOD
        self.s.virtio_iso()
        self.assertEqual(self.fetched, [self.mirror["url"]])
        self.assertEqual(self.iso(), self.GOOD)

    def test_a_copy_that_doesnt_match_falls_back_to_fedora(self):
        self.serve[self.mirror["url"]] = b"tampered" * 1000
        self.serve[self.fedora] = self.GOOD
        self.s.virtio_iso()
        self.assertEqual(self.fetched, [self.mirror["url"], self.fedora])
        self.assertEqual(self.iso(), self.GOOD)

    def test_an_unreachable_mirror_falls_back_to_fedora(self):
        self.serve[self.fedora] = self.GOOD
        self.s.virtio_iso()
        self.assertEqual(self.fetched, [self.mirror["url"], self.fedora])

    def test_no_manifest_goes_straight_to_fedora(self):
        self.mirror = None
        self.serve[self.fedora] = self.GOOD
        self.s.virtio_iso()
        self.assertEqual(self.fetched, [self.fedora])

    def test_a_manifest_pointing_elsewhere_is_refused(self):
        saved = setup.urllib.request.urlopen

        class Reply:
            def __init__(self, body):
                self.body = body

            def __enter__(self):
                return self

            def __exit__(self, *a):
                return False

            def read(self, n):
                return self.body
        try:
            for body in (b'{"url": "https://evil.example/x.iso", "sha256": "' + b"0" * 64 + b'"}',
                         b'{"url": "https://dl.wildos.io/winmode/x.iso", "sha256": "short"}',
                         b"not json"):
                setup.urllib.request.urlopen = lambda req, timeout=None, b=body: Reply(b)
                self.assertIsNone(self.saved[3]())
            setup.urllib.request.urlopen = lambda req, timeout=None: Reply(
                b'{"url": "https://dl.wildos.io/winmode/x.iso", "sha256": "' + b"a" * 64 + b'"}')
            self.assertEqual(self.saved[3](), {"url": "https://dl.wildos.io/winmode/x.iso", "sha256": "a" * 64})
        finally:
            setup.urllib.request.urlopen = saved

    def test_the_drivers_show_progress_once_windows_has_downloaded(self):
        quiet_seen = []

        def download(url, target, *a, quiet=False, **kw):
            # Windows' own download finishes while this one runs.
            quiet_seen.append(quiet())
            self.s.drivers_quiet.clear()
            quiet_seen.append(quiet())
            with open(target, "wb") as f:
                f.write(self.GOOD)
        self.s.download = download
        self.s.drivers_quiet = setup.threading.Event()
        self.s.drivers_quiet.set()
        self.s.virtio_iso(quiet=self.s.drivers_quiet.is_set)
        self.assertEqual(quiet_seen, [True, False])


class SlowDisks(unittest.TestCase):
    def test_hard_disk_through_a_partition(self):
        saved = setup._block_device, setup._read, setup.os.path.realpath
        setup._block_device = lambda path: os.makedev(8, 2)
        setup.os.path.realpath = lambda p: "/sys/devices/pci0000:00/ata1/block/sda/sda2" if p.startswith("/sys/dev/block/") else p
        answers = {"/sys/devices/pci0000:00/ata1/block/sda/queue/rotational": "1"}
        setup._read = lambda p: answers.get(p, "")
        try:
            self.assertTrue(setup.slow_disk("/var/lib/wildos/winmode/windows.qcow2"))
            answers["/sys/devices/pci0000:00/ata1/block/sda/queue/rotational"] = "0"
            self.assertFalse(setup.slow_disk("/var/lib/wildos/winmode/windows.qcow2"))
        finally:
            setup._block_device, setup._read, setup.os.path.realpath = saved

    def test_btrfs_is_followed_to_its_device(self):
        tmp = tempfile.mkdtemp()
        try:
            info = os.path.join(tmp, "mountinfo")
            with open(info, "w") as f:
                f.write("44 1 0:36 /@ / rw,noatime shared:1 - btrfs /dev/null rw,ssd\n"
                        "56 44 0:28 / /run rw,nosuid shared:13 - tmpfs tmpfs rw\n")
            self.assertEqual(setup._block_device("/var/lib", info), os.stat("/dev/null").st_rdev)
            self.assertEqual(setup._block_device("/run", info), os.stat("/run").st_dev)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


class SlowStart(unittest.TestCase):
    """step_install() on a fake clock, with Windows Setup reading from its
    disc but not yet writing much to its disk."""

    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.saved = (setup.DISK, setup.virsh.state, setup.virsh.run, setup.virsh.read_bytes, setup.qga.ping,
                      setup.time.time, setup.time.sleep, setup.slow_disk, setup.log_file)
        setup.DISK = os.path.join(self.tmp, "windows.qcow2")
        open(setup.DISK, "wb").close()
        self.clock = [1_000_000.0]
        setup.time.time = lambda: self.clock[0]
        setup.time.sleep = lambda s: self.clock.__setitem__(0, self.clock[0] + s)
        setup.virsh.state = lambda d: "running"
        self.resets = []
        setup.virsh.run = lambda *a, **kw: self.resets.append(self.clock[0]) if a[0] == "reset" else ""
        self.read = 0
        setup.virsh.read_bytes = lambda d, dev: self.read
        self.answer_at = None
        setup.qga.ping = lambda d, t: self.answer_at is not None and self.clock[0] >= self.answer_at
        setup.slow_disk = lambda path: False
        self.logged = []
        setup.log_file = self.logged.append
        self.shots = []
        self.saved_more = (setup.virsh.screenshot, setup.virsh.io_bytes, setup._virtio_mirror, setup.VIRTIO,
                           setup.CACHE, setup.config.STATE_DIR)
        setup.virsh.screenshot = lambda d, path: self.shots.append(path)
        setup.virsh.io_bytes = lambda d, dev: None
        setup._virtio_mirror = lambda: None
        setup.CACHE = setup.config.STATE_DIR = self.tmp
        setup.VIRTIO = os.path.join(self.tmp, "virtio-win.iso")
        self.s = setup.Setup(Svc())
        self.s.prepare_start = lambda domain: "running"
        self.s.press_to_boot = lambda domain: None
        self.s.setup_language = lambda: "en-GB"
        self.s.save(setup_language="en-GB")

    def tearDown(self):
        (setup.DISK, setup.virsh.state, setup.virsh.run, setup.virsh.read_bytes, setup.qga.ping,
         setup.time.time, setup.time.sleep, setup.slow_disk, setup.log_file) = self.saved
        (setup.virsh.screenshot, setup.virsh.io_bytes, setup._virtio_mirror, setup.VIRTIO, setup.CACHE,
         setup.config.STATE_DIR) = self.saved_more
        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_a_missed_key_is_pressed_again(self):
        with self.assertRaises(setup.Problem):
            self.s.step_install()
        self.assertEqual(len(self.resets), setup.BOOT_TRIES - 1)
        self.assertLess(self.resets[0] - 1_000_000, setup.BOOT_WAIT + 60)

    def test_a_hard_disk_gets_longer(self):
        setup.slow_disk = lambda path: True
        with self.assertRaises(setup.Problem):
            self.s.step_install()
        self.assertGreater(self.resets[0] - 1_000_000, setup.SLOW_BOOT_WAIT)

    def test_an_installer_still_loading_isnt_restarted(self):
        self.read = 600 * 1000 ** 2
        self.answer_at = 1_000_000 + 2 * setup.BOOT_WAIT
        self.s.step_install()
        self.assertEqual(self.resets, [])
        self.assertTrue(self.s.done("install"))

    def test_an_installer_that_never_gets_further_is_restarted_in_the_end(self):
        self.read = 600 * 1000 ** 2
        with self.assertRaises(setup.Problem):
            self.s.step_install()
        self.assertGreater(self.resets[0] - 1_000_000, 3 * setup.BOOT_WAIT)

    def loads(self):
        """Each start reads the installer's 645 MB and then nothing."""
        self.read = 645 * 1000 ** 2
        run = setup.virsh.run

        def reset(*a, **kw):
            run(*a, **kw)
            if a[0] == "reset":
                self.read += 645 * 1000 ** 2
        setup.virsh.run = reset

    def test_one_that_loads_and_stops_twice_says_so(self):
        # Issue 426: hours at 25%, with the same stop every fifteen minutes.
        self.loads()
        with self.assertRaises(setup.Problem) as e:
            self.s.step_install()
        self.assertEqual(e.exception.text, setup.SETUP_STUCK)
        self.assertFalse(e.exception.retry)
        self.assertEqual(len(self.resets), 1)
        self.assertEqual(len(self.shots), 2)
        # Try again begins from the installer, not from the stuck Windows.
        self.assertIsNone(self.s.rec.get("install_started"))

    def test_an_answer_file_for_another_language_is_made_again(self):
        # Issue 451: Windows Setup on its language page, start after start.
        self.loads()
        self.s.save(setup_language=None)
        with self.assertRaises(setup.Redo):
            self.s.step_install()
        self.assertEqual(self.resets, [])
        self.assertEqual(len(self.shots), 1)

    def test_an_own_file_that_stops_suggests_the_download(self):
        self.loads()
        self.s.save(iso={"path": "/x.iso"})
        with self.assertRaises(setup.Problem) as e:
            self.s.step_install()
        self.assertEqual(e.exception.text, setup.SETUP_STUCK_OWN)

    def test_a_key_missed_after_a_restart_isnt_taken_for_loading(self):
        self.read = 645 * 1000 ** 2
        with self.assertRaises(setup.Problem) as e:
            self.s.step_install()
        self.assertIn("didn't start", e.exception.text)
        self.assertLess(self.resets[1] - self.resets[0], setup.BOOT_WAIT + 60)

    def test_a_restored_windows_that_had_loaded_isnt_called_a_missed_key(self):
        self.s.save(install_started=1_000_000, booted_at=1_000_000, boot_tries=1, setup_loaded=True)
        self.read = 1000 ** 2
        with self.assertRaises(setup.Problem):
            self.s.step_install()
        self.assertGreater(self.resets[0] - 1_000_000, 3 * setup.BOOT_WAIT)

    def test_a_different_drivers_disc_is_fetched_again_once(self):
        self.loads()
        with open(setup.VIRTIO, "wb") as f:
            f.write(b"half a disc")
        setup._virtio_mirror = lambda: {"url": "", "sha256": "0" * 64}
        with self.assertRaises(setup.Redo):
            self.s.step_install()
        self.assertFalse(os.path.exists(setup.VIRTIO))
        with open(setup.VIRTIO, "wb") as f:
            f.write(b"half a disc")
        with self.assertRaises(setup.Problem):
            self.s.step_install()

    def test_a_slow_pc_still_busy_at_the_limit_gets_longer(self):
        with open(setup.DISK, "wb") as f:
            f.truncate(0)
        setup.disk_used, saved = (lambda path: 5 * 1000 ** 3), setup.disk_used
        clock, setup.time.monotonic = setup.time.monotonic, lambda: self.clock[0]
        try:
            setup.virsh.io_bytes = lambda d, dev: int((self.clock[0] - 999_000) * 1000 ** 2)
            self.answer_at = 1_000_000 + setup.INSTALL_LIMIT + 3600
            self.s.step_install()
            self.assertTrue(self.s.done("install"))
            self.s = setup.Setup(Svc())
            self.s.prepare_start = lambda domain: "running"
            self.answer_at = None
            began = self.clock[0]
            with self.assertRaises(setup.Problem):
                self.s.step_install()
            self.assertGreater(self.clock[0] - began, setup.INSTALL_BUSY_LIMIT)
        finally:
            setup.disk_used, setup.time.monotonic = saved, clock


class AnswerFile(unittest.TestCase):
    def answers(self, pc, disc):
        tmp = tempfile.mkdtemp()
        saved = (setup.SECRETS, setup.TEMPLATES, setup.host_locale, setup.isocheck.setup_languages, setup.log_file)
        setup.SECRETS = tmp
        setup.TEMPLATES = os.path.join(os.path.dirname(__file__), "..", "data", "templates")
        setup.host_locale = lambda: (pc, "0809:00000809", "GMT Standard Time")
        setup.isocheck.setup_languages = lambda path: disc
        setup.log_file = lambda text: None
        try:
            with open(os.path.join(tmp, "key"), "w") as f:
                f.write(setup.GENERIC_PRO_KEY + "\n")
            svc = Svc()
            svc.new_guest_password = lambda: "Passw0rd"
            s = setup.Setup(svc)
            self.assertEqual(s.answer_file(tmp), pc)
            root = ET.parse(os.path.join(tmp, "autounattend.xml")).getroot()
        finally:
            (setup.SECRETS, setup.TEMPLATES, setup.host_locale, setup.isocheck.setup_languages, setup.log_file) = saved
            shutil.rmtree(tmp, ignore_errors=True)
        ns = "{urn:schemas-microsoft-com:unattend}"
        found = {}
        for part in root.findall(ns + "settings"):
            for name in ("UILanguage", "SystemLocale", "UserLocale"):
                found[part.get("pass"), name] = {n.text for n in part.iter(ns + name)}
        return s.rec["setup_language"], found

    def test_setup_is_asked_for_a_language_the_disc_has(self):
        used, found = self.answers("en-GB", ["en-US"])
        self.assertEqual(used, "en-US")
        for name in ("UILanguage", "SystemLocale", "UserLocale"):
            self.assertEqual(found["windowsPE", name], {"en-US"})
        self.assertEqual(found["oobeSystem", "UILanguage"], {"en-US"})
        # Dates and numbers stay this PC's.
        self.assertEqual(found["oobeSystem", "UserLocale"], {"en-GB"})
        self.assertEqual(found["oobeSystem", "SystemLocale"], {"en-GB"})

    def test_the_pcs_own_language_when_the_disc_has_it_or_cant_be_read(self):
        for disc in (["en-GB"], []):
            used, found = self.answers("en-GB", disc)
            self.assertEqual(used, "en-GB")
            self.assertEqual(found["windowsPE", "UILanguage"], {"en-GB"})


class OldProcessors(unittest.TestCase):
    def setUp(self):
        self.saved = setup._read

    def tearDown(self):
        setup._read = self.saved

    def test_current_windows_needs_sse42_and_popcnt(self):
        # D416's iMac: a Core 2 Duo, where Windows Setup loaded three times
        # in half a minute and never got further.
        core2 = "flags\t\t: fpu vme sse sse2 ssse3 cx16 sse4_1 lahf_lm\n"
        for text, build, runs in ((core2, 26300, False), (core2, 22631, True), ("", 26300, True),
                                  (core2.replace("sse4_1", "sse4_1 sse4_2 popcnt"), 26300, True)):
            setup._read = lambda path, t=text: t
            self.assertEqual(setup.cpu_runs(build), runs)


class SetupLog(unittest.TestCase):
    def test_lines_are_kept_with_the_time_and_rotated(self):
        tmp = tempfile.mkdtemp()
        saved = setup.LOG, setup.LOG_LIMIT
        setup.LOG, setup.LOG_LIMIT = os.path.join(tmp, "setup.log"), 100
        try:
            setup.log_file("apt-get install failed (100):\n    E: Unable to correct problems")
            with open(setup.LOG) as f:
                lines = f.read().splitlines()
            self.assertEqual(len(lines), 2)
            self.assertRegex(lines[0], r"^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d apt-get install failed \(100\):$")
            self.assertEqual(os.stat(setup.LOG).st_mode & 0o777, 0o644 & ~_umask())
            setup.log_file("x" * 200)
            setup.log_file("after")
            self.assertTrue(os.path.exists(setup.LOG + ".1"))
            with open(setup.LOG) as f:
                self.assertTrue(f.read().endswith(" after\n"))
        finally:
            setup.LOG, setup.LOG_LIMIT = saved
            shutil.rmtree(tmp, ignore_errors=True)


def _umask():
    mask = os.umask(0)
    os.umask(mask)
    return mask


if __name__ == "__main__":
    unittest.main()
