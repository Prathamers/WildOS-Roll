#!/usr/bin/env python3
"""data/updates-background away: when the screen is locked, a check is made
only when one is allowed and due, and installs only what "Install updates
automatically" installs. Everything it would run is written down instead.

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


class Away(unittest.TestCase):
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
        if command == ['on_ac_power']:
            return mock.Mock(returncode=self.answers['ac'])
        if command[0] == 'busctl':
            return mock.Mock(returncode=0, stdout='u %d\n' % self.answers[command[-1]])
        self.ran.append(command)
        return mock.Mock(returncode=0)

    def write(self, path, text=''):
        with open(path, 'w', encoding='utf-8') as f:
            f.write(text)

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
                due = not paused and enabled and not battery and metered not in (1, 3) and state == 70 and not recent
                if not due:
                    self.assertEqual(self.ran, [])
                elif auto:
                    self.assertEqual(self.ran, [INSTALL])
                else:
                    self.assertEqual([c[:2] for c in self.ran], [['apt-get', 'update']])

    def test_locking_again_and_again_checks_once(self):
        for _ in range(5):
            ub.away()
        self.assertEqual(len(self.ran), 1)

    def test_a_time_to_come_does_not_stop_checks(self):
        self.last = time.time() + 90000
        ub.away()
        self.assertEqual(len(self.ran), 1)


if __name__ == '__main__':
    unittest.main()
