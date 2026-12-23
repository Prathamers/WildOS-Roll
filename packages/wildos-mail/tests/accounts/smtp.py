#!/usr/bin/env python3
"""A small outgoing mail server: signs in one person and keeps what it is sent.

smtp.py <address> <port> <ssl|starttls|none> <cert> <key> <user> <password> <mechanisms> <folder>

Mechanisms is a list such as PLAIN,LOGIN, or - for a server that lets anyone
send. Each message is written to the folder, named after the port.
"""
import base64
import os
import socket
import ssl
import sys
import threading

address, port, security, cert, key, user, password, mechanisms, folder = sys.argv[1:]
context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.load_cert_chain(cert, key)


lock = threading.Lock()


def serve(conn):
    if security == 'ssl':
        conn = context.wrap_socket(conn, server_side=True)
    secure = security != 'starttls'
    reader = conn.makefile('rb')

    def say(text):
        conn.sendall(text.encode() + b'\r\n')

    def ask(prompt):
        say('334 ' + prompt)
        return base64.b64decode(reader.readline()).decode()

    def signed_in(name, secret):
        with open(os.path.join(folder, 'smtp-users'), 'a') as f:
            f.write(name + '\n')
        good = name == user and secret == password
        say('235 ok' if good else '535 5.7.8 no')
        return good

    say('220 test ESMTP')
    allowed = mechanisms == '-'
    people = []
    while line := reader.readline():
        text = line.decode().strip()
        word = text.upper()
        if word.startswith('EHLO'):
            say('250-test')
            if not secure:
                say('250-STARTTLS')
            elif mechanisms != '-':
                say('250-AUTH ' + mechanisms.replace(',', ' '))
            say('250 8BITMIME')
        elif word == 'STARTTLS' and not secure:
            say('220 go')
            conn = context.wrap_socket(conn, server_side=True)
            reader = conn.makefile('rb')
            secure = True
        elif word.startswith('AUTH PLAIN') and 'PLAIN' in mechanisms:
            given = text.split()[2:]
            both = base64.b64decode(given[0]).decode() if given else ask('')
            allowed = signed_in(*both.split('\0')[1:])
        elif word.startswith('AUTH LOGIN') and 'LOGIN' in mechanisms:
            name = ask('VXNlcm5hbWU6')
            allowed = signed_in(name, ask('UGFzc3dvcmQ6'))
        elif word == 'DATA' and allowed:
            say('354 go')
            body = b''
            while (part := reader.readline()) != b'.\r\n':
                body += part
            with open(os.path.join(folder, f'sent-{port}.eml'), 'wb') as f:
                f.write(body)
            # Every message and who it was for, for tests that send several.
            with lock:
                n = len([x for x in os.listdir(folder) if x.startswith(f'all-{port}-')])
                with open(os.path.join(folder, f'all-{port}-{n:02}-' + '+'.join(people)), 'wb') as f:
                    f.write(body)
                with open(os.path.join(folder, f'count-{port}'), 'w') as f:
                    f.write(str(n + 1))
            people = []
            say('250 kept')
        elif word == 'QUIT':
            say('221 bye')
            break
        elif word.startswith(('MAIL', 'RCPT')):
            if word.startswith('RCPT'):
                people.append(text[text.index('<') + 1:text.index('>')])
            say('250 ok' if allowed else '530 sign in first')
        else:
            say('250 ok' if word in ('RSET', 'NOOP') else '500 what')
    conn.close()


def guarded(conn):
    try:
        serve(conn)
    except (OSError, ValueError):
        pass


listener = socket.create_server((address, int(port)))
while True:
    threading.Thread(target=guarded, args=(listener.accept()[0],), daemon=True).start()
