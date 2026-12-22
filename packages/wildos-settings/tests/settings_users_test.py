#!/usr/bin/env python3
"""data/settings-users: an account gets no password only when that was asked
for by name, and automatic sign-in checks the password of every account that
has one. The account tools are stand-ins that write down how they were called.

Run it with python3."""
import os
import subprocess
import tempfile
import unittest

SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'data', 'settings-users')
TOOL = '#!/bin/sh\necho "$(basename "$0") $*" >> "$LOG"\n'
SHADOW = {'blank': '', 'normal': '$y$hash', 'locked': '!$y$hash', 'lockblank': '!'}


class SettingsUsers(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.dir = folder.name
        for name in ('useradd', 'userdel'):
            self.tool(name, TOOL)
        self.tool('passwd', TOOL + 'exit "${PASSWD_EXIT:-0}"\n')
        self.tool('chpasswd', TOOL + 'cat >> "$LOG"\n')
        self.tool('keys', TOOL + '[ "$1" != store ] || exit "${STORE_EXIT:-0}"\n')
        people = ''.join(f'passwd:{n}) echo "{n}:x:{1000 + i}:1000::/home/{n}:/bin/bash" ;;\n'
                         f'shadow:{n}) echo \'{n}:{p}:20000:0:99999:7:::\' ;;\n'
                         for i, (n, p) in enumerate(SHADOW.items()))
        ids = ''.join(f'passwd:{1000 + i}) echo "{n}:x:{1000 + i}:1000::/home/{n}:/bin/bash" ;;\n'
                      for i, n in enumerate(SHADOW))
        self.tool('getent', '#!/bin/sh\ncase "$1:$2" in\n' + people + ids +
                  'group:console|group:audio|group:sudo) echo "$2:x:1:" ;;\n*) exit 2 ;;\nesac\n')
        with open(SCRIPT, encoding='utf-8') as f:
            text = f.read()
        for old, new in (('/etc/sddm.conf.d', self.dir + '/sddm.conf.d'),
                         ('/usr/libexec/wildos/wildos-wallet-keys', self.dir + '/keys')):
            self.assertIn(old, text)
            text = text.replace(old, new)
        self.script = os.path.join(self.dir, 'settings-users')
        with open(self.script, 'w', encoding='utf-8') as f:
            f.write(text)

    def tool(self, name, text):
        path = os.path.join(self.dir, name)
        with open(path, 'w', encoding='utf-8') as f:
            f.write(text)
        os.chmod(path, 0o755)

    def run_it(self, *args, uid='1001', stdin='', **env):
        self.log = os.path.join(self.dir, 'log')
        with open(self.log, 'w', encoding='utf-8'):
            pass
        done = subprocess.run(['sh', self.script, *args], input=stdin, capture_output=True, text=True,
                              env={'PATH': self.dir + ':/usr/sbin:/usr/bin:/sbin:/bin', 'PKEXEC_UID': uid,
                                   'LOG': self.log, **env})
        with open(self.log, encoding='utf-8') as f:
            self.calls = f.read()
        return done.returncode

    def test_add_with_a_password(self):
        self.assertEqual(self.run_it('add', 'sam', 'standard', 'Sam', stdin='long enough\n'), 0)
        self.assertIn('sam:long enough', self.calls)
        self.assertNotIn('--delete', self.calls)

    def test_an_empty_or_short_password_is_a_mistake(self):
        for text in ('', '\n', 'short\n'):
            self.assertNotEqual(self.run_it('add', 'sam', 'standard', 'Sam', stdin=text), 0)
            self.assertEqual(self.calls, '')

    def test_add_without_a_password(self):
        self.assertEqual(self.run_it('add', 'sam', 'admin', 'Sam', 'without-password'), 0)
        self.assertIn('passwd --quiet --delete sam', self.calls)
        self.assertNotIn('chpasswd', self.calls)

    def test_only_those_words_mean_no_password(self):
        for word in ('without', 'no', 'WITHOUT-PASSWORD'):
            self.assertNotEqual(self.run_it('add', 'sam', 'standard', 'Sam', word), 0)
            self.assertEqual(self.calls, '')

    def test_a_failure_leaves_no_account_behind(self):
        self.assertNotEqual(self.run_it('add', 'sam', 'standard', 'Sam', 'without-password', PASSWD_EXIT='1'), 0)
        self.assertIn('userdel --remove sam', self.calls)

    def autologin(self, name, **env):
        code = self.run_it('autologin', name, uid=str(1000 + list(SHADOW).index(name)), **env)
        return code, os.path.exists(self.dir + '/sddm.conf.d/95-wildos-autologin.conf')

    def test_automatic_sign_in_without_a_password(self):
        self.assertEqual(self.autologin('blank', STORE_EXIT='1'), (0, True))
        self.assertNotIn('store', self.calls)

    def test_automatic_sign_in_checks_every_other_account(self):
        for name in ('normal', 'locked', 'lockblank'):
            self.assertEqual(self.autologin(name, STORE_EXIT='1'), (4, False), name)
            self.assertIn(f'keys store {name}', self.calls)
        self.assertEqual(self.autologin('normal'), (0, True))


if __name__ == '__main__':
    unittest.main()
