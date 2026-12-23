#!/usr/bin/env python3
"""Writes the messages for the warnings and find tests, one file each.

mails.py <warnings|find> <folder>

in-* go to the Inbox and sent-* to Sent. Headers are written out by hand, as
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


def results(server, said):
    return f'Authentication-Results: {server}; {said}\n'


hop = 'Received: from out.sender.test by mx.good.test; Tue, 22 Dec 2026 12:00:00 +0000\n'

if part == 'warnings':
    for n in range(22):
        mail(f'Filler {n}', f'Person {n} <person{n}@filler.test>', 'Words', html=False)
    mail('Newsletter', 'The Shop <news@shop.co.uk>',
         '<html><body bgcolor="#ffffff"><p><a href="https://click.tracker.com/x1">See the offers</a></p>'
         '<p><a href="https://www.shop.co.uk/new?utm=1">shop.co.uk</a></p></body></html>',
         top=results('mx.good.test', 'spf=pass; dkim=pass; dmarc=pass (p=REJECT) header.from=shop.co.uk') + hop,
         extra='List-Unsubscribe: <https://click.tracker.com/u>\nReply-To: answers@helpdesk.com\n')
    mail('Your account', 'My Bank <help@bank.com>',
         '<html><body><p><a href="https://login.evil.net/a">https://www.bank.com/login</a></p><p><a href="https://www.bank.com/">Our site</a></p></body></html>',
         top=results('mx.good.test', 'spf=fail; dkim=none; dmarc=fail (p=REJECT sp=REJECT dis=NONE) header.from=bank.com') + hop
         + results('mx.good.test', 'dmarc=pass header.from=bank.com'))
    mail('Lower down', 'Shop <hello@lower.com>', 'Hello',
         top=results('mx.good.test', 'spf=pass; dmarc=pass header.from=lower.com') + hop + results('elsewhere.test', 'dmarc=fail (p=REJECT) header.from=lower.com'),
         extra='List-Unsubscribe: <https://lower.com/u>\n')
    mail('In a comment', 'Shop <hello@comment.com>', 'Hello',
         top=results('mx.good.test', 'spf=pass (says dmarc=fail (p=REJECT)) reason="; dmarc=fail"; dmarc=pass header.from=comment.com') + hop,
         extra='List-Unsubscribe: <https://comment.com/u>\n')
    mail('Split', 'Split <hello@split.com>', 'Hello',
         top=results('spf.good.test', 'spf=pass') + results('dmarc.good.test', 'dmarc=fail (p=QUARANTINE) header.from=split.com') + hop)
    mail('Open list', 'Ann Other <ann@members.com>', 'Hello',
         top=results('mx.good.test', 'dmarc=fail (p=NONE sp=NONE dis=NONE) header.from=members.com') + hop, extra='List-Id: <talk.lists.test>\n')
    mail('Named', '"PayPal support@paypal.com" <x91@gmail.com>', 'Hello', extra='Reply-To: collect@evil.net\n')
    mail('Same firm', '"sales@shop.co.uk" <no-reply@mail.shop.co.uk>', 'Hello')
    mail('Group', '"\'bob@firm.com\' via Team" <team@groups.org>', 'Hello', extra='List-Id: <team.groups.org>\n')
    mail('Stranger', 'Nina New <nina@newplace.org>', 'Hello, we have not met.')
    mail('Stranger with a catch', 'Prince <prince@gmail.com>', 'Hello', extra='Reply-To: prince@lawyers.net\n')
    mail('Second letter', 'Pat <pat@twice.org>', 'Hello')
    mail('Second letter again', 'Pat <pat@twice.org>', 'Hello')
    mail('Answer', 'Zoe <zoe@written.org>', 'Hello')
    mail('Friend', 'Fay <fay@contact.org>', 'Hello')
    mail('Colleague', 'Col <col@good.test>', 'Hello')
    mail('To Zoe', 'Me <me@good.test>', 'Hello', to='Zoe <zoe@written.org>', box='sent')
else:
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
