"""Tests for container-space. The move itself runs on a real Btrfs folder when
the tests are on one; mounting is played by a link.

    python3 -I packages/wildos-recovery/tests/test_container_space.py [folder on Btrfs]
"""

import importlib.machinery
import importlib.util
import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
loader = importlib.machinery.SourceFileLoader("container_space", os.path.join(HERE, "..", "files", "container-space"))
spec = importlib.util.spec_from_loader("container_space", loader)
cs = importlib.util.module_from_spec(spec)
loader.exec_module(cs)

BASE = sys.argv.pop(1) if len(sys.argv) > 1 else None
ROOT = "UUID=1a9e / btrfs subvol=/@,defaults,noatime,compress=zstd:1 0 0\n"


class Move(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=BASE)
        self.addCleanup(tmp.cleanup)
        self.t = tmp.name
        if subprocess.run(["stat", "-f", "-c", "%T", self.t], capture_output=True, text=True).stdout.strip() != "btrfs":
            self.skipTest("not on Btrfs")
        self.folder = os.path.join(self.t, "docker")
        os.makedirs(os.path.join(self.folder, "overlay2/a/diff"), mode=0o710)
        for n in range(20):
            with open(os.path.join(self.folder, "overlay2/a/diff", str(n)), "w") as f:
                f.write("x" * 100000 + str(n))
        os.link(os.path.join(self.folder, "overlay2/a/diff/0"), os.path.join(self.folder, "hard"))
        os.symlink("overlay2/a", os.path.join(self.folder, "soft"))
        os.chmod(self.folder, 0o710)
        cs.TOP = os.path.join(self.t, "top")
        cs.FSTAB = os.path.join(self.t, "fstab")
        cs.PLACES = ((self.folder, "@docker", ("docker.service",)),)
        with open(cs.FSTAB, "w") as f:
            f.write("# comment\n" + ROOT)
        self.under = os.path.join(cs.TOP, "@" + self.folder)
        os.makedirs(os.path.dirname(self.under))
        self.busy = "inactive"
        self.fail_at = None
        self.ran = []
        self.real_run, self.real_out, self.real_ismount = cs.run, cs.out, cs.os.path.ismount
        self.addCleanup(self.restore)
        cs.run, cs.out = self.run_cmd, self.out_cmd
        cs.os.path.ismount = os.path.islink
        self.islink = os.path.islink
        cs.os.path.islink = lambda p: False if p == self.folder else self.islink(p)
        cs.os.path.ismount = lambda p: self.islink(p) if p == self.folder else self.real_ismount(p)

    def restore(self):
        cs.run, cs.out, cs.os.path.ismount = self.real_run, self.real_out, self.real_ismount
        cs.os.path.islink = self.islink

    def run_cmd(self, *cmd):
        self.ran.append(cmd)
        if self.fail_at and self.fail_at in cmd:
            raise subprocess.CalledProcessError(1, cmd)
        if cmd[0] == "mount":
            if cmd[1] == self.folder:
                os.rename(self.folder, self.under)
                os.symlink(os.path.join(cs.TOP, "@docker"), self.folder)
            return
        if cmd[:3] == ("btrfs", "subvolume", "delete"):
            subprocess.run(["find", cmd[3], "-delete"], check=True)
            return
        if cmd[:3] == ("btrfs", "filesystem", "sync"):
            return
        self.real_run(*cmd)

    def out_cmd(self, *cmd):
        if cmd[0] == "systemctl":
            return self.busy
        return "btrfs" if "FSTYPE" in cmd else "/dev/sda3[/@]"

    def main(self):
        umount = cs.subprocess.run
        cs.subprocess.run = lambda c, **k: None if c[0] == "umount" else umount(c, **k)
        try:
            cs.main()
        finally:
            cs.subprocess.run = umount

    def fstab(self):
        with open(cs.FSTAB) as f:
            return f.read()

    def check_moved(self):
        self.assertTrue(self.islink(self.folder))
        with open(os.path.join(self.folder, "overlay2/a/diff/7")) as f:
            self.assertEqual(f.read(), "x" * 100000 + "7")
        self.assertEqual(os.stat(os.path.join(self.folder, "hard")).st_nlink, 2)
        self.assertEqual(os.readlink(os.path.join(self.folder, "soft")), "overlay2/a")
        self.assertEqual(os.stat(self.folder).st_mode & 0o777, 0o710)
        self.assertEqual(os.stat(os.path.join(cs.TOP, "@docker")).st_ino, 256)
        self.assertEqual(os.listdir(self.under), [])
        self.assertEqual(self.fstab().count("@docker"), 1)
        self.assertIn(f"UUID=1a9e {self.folder} btrfs subvol=/@docker,defaults,noatime,compress=zstd:1,nofail 0 0\n",
                      self.fstab())
        self.assertTrue(self.fstab().startswith("# comment\n" + ROOT))

    def test_moves_once(self):
        self.main()
        self.check_moved()
        before = len(self.ran)
        self.main()
        self.check_moved()
        self.assertEqual([c[0] for c in self.ran[before:]], ["mount"])

    def test_picks_up_after_being_cut_short_at_every_step(self):
        for step in ("create", "cp", "sync"):
            self.fail_at = step
            with self.assertRaises(SystemExit):
                self.main()
            self.assertFalse(self.islink(self.folder))
            self.assertTrue(os.path.exists(os.path.join(self.folder, "hard")))
        self.fail_at = None
        self.main()
        self.check_moved()

    def test_a_failed_mount_throws_the_copy_away(self):
        self.fail_at = self.folder
        with self.assertRaises(SystemExit):
            self.main()
        self.assertFalse(os.path.exists(os.path.join(cs.TOP, "@docker")))
        with open(os.path.join(self.folder, "later"), "w") as f:
            f.write("made after the failure")
        self.fail_at = None
        self.main()
        self.check_moved()
        self.assertTrue(os.path.exists(os.path.join(self.folder, "later")))

    def test_leaves_a_folder_in_use(self):
        self.busy = "active"
        self.main()
        self.assertFalse(self.islink(self.folder))
        self.assertNotIn("@docker", self.fstab())

    def test_leaves_somebody_elses_subvolume(self):
        os.mkdir(os.path.join(cs.TOP, "@docker"))
        self.main()
        self.assertFalse(self.islink(self.folder))
        self.assertNotIn("@docker,", self.fstab())

    def test_leaves_the_btrfs_driver(self):
        os.makedirs(os.path.join(self.folder, "btrfs/subvolumes"))
        subprocess.run(["btrfs", "subvolume", "create", os.path.join(self.folder, "btrfs/subvolumes/l")],
                       check=True, capture_output=True)
        self.main()
        self.assertFalse(self.islink(self.folder))

    def test_leaves_a_line_the_person_wrote(self):
        with open(cs.FSTAB, "a") as f:
            f.write(f"/dev/sdb1 {self.folder} ext4 defaults 0 2\n")
        self.main()
        self.assertFalse(self.islink(self.folder))
        self.assertEqual(self.ran, [])


if __name__ == "__main__":
    unittest.main()
