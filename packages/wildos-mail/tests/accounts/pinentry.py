#!/usr/bin/env python3
"""Stands in for the system's passphrase prompt: notes each time it is asked
in /tmp/prompts and answers as /tmp/pinentry-answer says: a passphrase, or
CANCEL. While it says WAIT the prompt stays up."""
import sys
import time


def say(text):
    print(text, flush=True)


say('OK ready')
for line in sys.stdin:
    word = line.split()[0].upper() if line.split() else ''
    if word == 'GETPIN':
        with open('/tmp/prompts', 'a') as f:
            f.write('asked\n')
        while (answer := open('/tmp/pinentry-answer').read().strip()) == 'WAIT':
            time.sleep(0.1)
        if answer == 'CANCEL':
            say('ERR 83886179 Operation cancelled <Pinentry>')
            continue
        say('D ' + answer)
        say('OK')
    elif word == 'GETINFO' and 'pid' in line:
        import os
        say(f'D {os.getpid()}')
        say('OK')
    elif word == 'BYE':
        say('OK')
        break
    else:
        say('OK')
