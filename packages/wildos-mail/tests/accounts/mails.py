#!/usr/bin/env python3
"""Writes the messages for the find test, one file each.

mails.py <find> <folder>

in-* go to the Inbox. Headers are written out by hand, as
their order matters: a server puts its own above the ones already there.
"""
import os
import sys

part, folder = sys.argv[1:]
os.makedirs(folder, exist_ok=True)
number = 0


def mail(subject, sender, body, top='', extra='', to='me@good.test', box='in', html=True):
    global number
    number += 1
    lines = f'''{top}From: {sender}
To: {to}
Subject: {subject}
Date: Tue, 22 Dec 2026 {12 + number // 60}:{number % 60:02}:00 +0000
Message-ID: <{part}{number}@mail.test>
{extra}MIME-Version: 1.0
Content-Type: text/{'html' if html else 'plain'}; charset=utf-8

{body}
'''
    with open(f'{folder}/{box}-{number:03}', 'wb') as f:
        f.write(lines.replace('\n', '\r\n').encode())


if part == 'find':
    filler = ''.join(f'<p>Line {n} with nothing much in it.</p>' for n in range(60))
    mail('Plain', 'Ann <ann@good.test>',
         f'<html><body><p>The <b>zeb</b>ra and a ZEBRA.</p>{filler}<p>A z\u00e9bra, far down, in a long line that goes on and on until it has to wrap '
         'somewhere before the end of the pane, a striped horse that is not a horse at all but a striped horse.</p>'
         '<p>not a zeb</p><p>ra here</p><p style="display:none">hidden zebra</p></body></html>')
    mail('Designed', 'Shop <shop@good.test>',
         f'<html><body bgcolor="#ffffff"><div style="font-size:1px;height:1px;overflow:hidden">zebra for the list</div>'
         f'<table width="600" bgcolor="#ffe0b0"><tr><td><h1 style="text-transform:uppercase">Zebra sale</h1><p>Every <a href="https://good.test/">zebra</a> must go.</p></td></tr></table>'
         f'<p>A sentence that takes one line in a wide pane and two of them once the pane is made a good deal narrower.</p>'
         f'{filler}<table bgcolor="#203050"><tr><td style="color:#ffffff">Last zebra</td></tr></table></body></html>')
    mail('Trip', 'Ann <ann@good.test>', f'<html><body><p>First, about the zebra.</p><p><a href="https://evil.net/">www.bank.com</a></p>{filler}</body></html>')
    mail('Re: Trip', 'Cat <cat@good.test>', '<html><body><p>Second, the zebra again: zebra.</p></body></html>',
         extra=f'In-Reply-To: <find{number}@mail.test>\nReferences: <find{number}@mail.test>\n')
