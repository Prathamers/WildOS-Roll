#!/usr/bin/env python3
"""data/updates-background: when the screen is locked, a check is made only
when one is allowed and due, and installs only what "Install updates
automatically" installs; how an install went is written down. Everything it would run is written down instead.

Run it with python3."""
import importlib.machinery
import importlib.util
import itertools
import os
import tempfile
import time
import unittest
from unittest import mock

SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'data', 'updates-background')
loader = importlib.machinery.SourceFileLoader('updates_background', SCRIPT)
loader.path = SCRIPT
spec = importlib.util.spec_from_loader('updates_background', loader)
ub = importlib.util.module_from_spec(spec)
with mock.patch('sys.dont_write_bytecode', True):
    loader.exec_module(ub)

INSTALL = ['systemctl', 'start', '--no-block', 'wildos-auto-update.service']


class Base(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.dir = folder.name
        self.auto = os.path.join(self.dir, 'auto')
        self.schedule = os.path.join(self.dir, 'schedule')
        self.stamp = os.path.join(self.dir, 'run', 'stamp')
        self.last = 0
        real = os.stat
        self.answers = {'enabled': 0, 'ac': 0, 'Metered': 4, 'State': 70}
        for name, value in (('AUTO_INSTALL', self.auto), ('SCHEDULE', self.schedule), ('AWAY_STAMP', self.stamp)):
            self.patch(ub, name, value)
        # The PC running the test has checks of its own.
        self.patch(ub.os, 'stat', lambda p, *a, **k: real(p, *a, **k) if not str(p).startswith('/var/lib/apt')
                   else mock.Mock(st_mtime=self.last))
        self.patch(ub.subprocess, 'run', self.run_command)
        self.ran = []

    def patch(self, where, name, value):
        patcher = mock.patch.object(where, name, value)
        patcher.start()
        self.addCleanup(patcher.stop)

    def run_command(self, command, **_):
        if command[:2] == ['systemctl', 'is-enabled']:
            return mock.Mock(returncode=self.answers['enabled'])
        if command[-1] == 'OnBattery':
            return mock.Mock(returncode=0, stdout='b %s\n' % ('true' if self.answers['ac'] else 'false'))
        if command[0] == 'busctl':
            return mock.Mock(returncode=0, stdout='u %d\n' % self.answers[command[-1]])
        self.ran.append(command)
        return mock.Mock(returncode=0)

    def write(self, path, text=''):
        with open(path, 'w', encoding='utf-8') as f:
            f.write(text)


class Away(Base):
    def test_every_combination(self):
        for auto, paused, enabled, battery, metered, state, recent in itertools.product(
                (True, False), (True, False), (True, False), (True, False), (0, 1, 2, 3, 4), (20, 70), (True, False)):
            with self.subTest(auto=auto, paused=paused, enabled=enabled, battery=battery, metered=metered, state=state, recent=recent):
                self.ran = []
                for path in (self.auto, self.stamp):
                    if os.path.exists(path):
                        os.remove(path)
                if auto:
                    self.write(self.auto)
                self.write(self.schedule, '[Updates]\nPausedUntil=%d\n' % (time.time() + (900 if paused else -900)))
                self.answers = {'enabled': 0 if enabled else 1, 'ac': 1 if battery else 0, 'Metered': metered, 'State': state}
                self.last = time.time() - (600 if recent else 7200)
                self.assertEqual(ub.away(), 0)
                due = not paused and enabled and not battery and metered not in (1, 3) and state == 70
                if due and auto:
                    # Fresh lists say nothing about updates still waiting.
                    self.assertEqual(self.ran, [INSTALL])
                elif not due or recent:
                    self.assertEqual(self.ran, [])
                else:
                    self.assertEqual([c[:2] for c in self.ran], [['apt-get', 'update']])

    def test_locking_again_and_again_checks_once(self):
        for _ in range(5):
            ub.away()
        self.assertEqual(len(self.ran), 1)

    def test_locking_after_an_install_waits_an_hour(self):
        self.write(self.auto)
        ub.write_file(self.stamp, '')
        ub.away()
        self.assertEqual(self.ran, [])
        os.utime(self.stamp, (time.time() - 3700,) * 2)
        ub.away()
        self.assertEqual(self.ran, [INSTALL])

    def test_a_time_to_come_does_not_stop_checks(self):
        self.last = time.time() + 90000
        ub.away()
        self.assertEqual(len(self.ran), 1)


class Install(Base):
    """What install leaves for Settings > Updates to show."""

    def setUp(self):
        super().setUp()
        self.last_install = os.path.join(self.dir, 'last')
        self.log = os.path.join(self.dir, 'log')
        self.write(self.auto)
        self.write(self.log, 'old line\n')
        self.runs = []
        self.waits = []
        self.packages = ['a 1\n', 'a 1\n']
        for name, value in (('LAST_INSTALL', self.last_install), ('UPGRADE_LOG', self.log), ('RUN_DIR', os.path.join(self.dir, 'run')),
                            ('REBOOT_REQUIRED', os.path.join(self.dir, 'reboot'))):
            self.patch(ub, name, value)
        self.patch(ub.time, 'sleep', self.waits.append)

    def run_command(self, command, **_):
        if command[0] == 'unattended-upgrade':
            said, code = self.runs.pop(0)
            with open(self.log, 'a', encoding='utf-8') as f:
                f.write(said)
            return mock.Mock(returncode=code)
        if command[0] == 'dpkg-query':
            return mock.Mock(returncode=0, stdout=self.packages.pop(0))
        if command[0] == 'apt-config':
            return mock.Mock(returncode=0, stdout='APT::Periodic::Unattended-Upgrade "1";\n')
        return super().run_command(command)

    def result(self):
        return dict(ub.read_ini(self.last_install)['Install'])

    def test_installed(self):
        self.packages = ['wildos-shell 1\n', 'wildos-shell 2\n']
        self.runs = [('', 0)]
        self.assertEqual(ub.install(), 0)
        self.assertEqual((self.result()['Result'], self.result()['Changed']), ('installed', '1'))
        self.assertTrue(os.path.exists(ub.REBOOT_REQUIRED))
        self.assertTrue(os.path.exists(self.stamp))

    def test_nothing(self):
        self.runs = [('', 0)]
        ub.install()
        self.assertEqual(self.result()['Result'], 'nothing')

    def test_waits_for_apt(self):
        busy = ('2026-12-24 09:00:00,000 ERROR Lock could not be acquired (another package manager running?)\n', 1)
        self.runs = [busy, busy, ('', 0)]
        self.assertEqual(ub.install(), 0)
        self.assertEqual(self.waits, [ub.LOCK_WAIT] * 2)
        self.assertEqual(self.result()['Result'], 'nothing')

    def test_failure_says_why_and_is_tried_again(self):
        self.runs = [('2026-12-24 09:00:00,000 ERROR Cache has broken packages, exiting\n', 1)]
        self.assertEqual(ub.install(), 1)
        self.assertEqual((self.result()['Result'], self.result()['Detail']), ('failed', 'Cache has broken packages, exiting'))
        self.assertFalse(os.path.exists(self.stamp))

    def test_held(self):
        for answers, result in (({'State': 20}, 'offline'), ({'ac': 1}, 'battery'), ({'Metered': 3}, 'metered')):
            with self.subTest(result):
                self.answers = {'enabled': 0, 'ac': 0, 'Metered': 4, 'State': 70, **answers}
                ub.install()
                self.assertEqual(self.result()['Result'], result)


class SignedIn(unittest.TestCase):
    def ask(self, *sessions):
        def run(command, **_):
            if command[1] == 'list-sessions':
                return mock.Mock(returncode=0, stdout=''.join('%d 1000 x\n' % i for i in range(len(sessions))))
            return mock.Mock(returncode=0, stdout=sessions[int(command[2])])
        with mock.patch.object(ub.subprocess, 'run', run):
            return ub.signed_in()

    def test_who_counts(self):
        self.assertFalse(self.ask('Class=greeter\nState=active\n', 'Class=manager\nState=active\n'))
        self.assertFalse(self.ask('Class=user\nState=closing\n'))
        self.assertTrue(self.ask('Class=user\nState=closing\n', 'Class=user\nState=online\n'))
        self.assertTrue(self.ask(''))


if __name__ == '__main__':
    unittest.main()
