#!/usr/bin/env python3
"""Offline browser transport/parser checks and a PTY for the new local apps."""
import contextlib
import importlib.util
import io
import os
import pathlib
import pty
import select
import shlex
import stat
import struct
import subprocess
import sys
import tempfile
import termios
import fcntl
import time
import unittest.mock

sys.dont_write_bytecode = True
base = pathlib.Path(__file__).resolve().parents[1]
helper = base / 'rootfs/usr/local/share/minibanana/browser.py'
spec = importlib.util.spec_from_file_location('text_browser', helper)
web = importlib.util.module_from_spec(spec)
spec.loader.exec_module(web)
for url in ('http://example.test', 'file:///etc/passwd', 'ftp://example.test', 'https://user@example.test', 'https://example.test\n', 'https://', 'https://example.test:99999'):
    try:
        web.https_url(url)
    except ValueError:
        pass
    else:
        raise AssertionError(url)
assert web.https_url('https://example.test/path#top') == 'https://example.test/path'
page = web.TextPage('https://example.test/a/')
page.feed('<head>hidden</head><h1>Hello</h1><script>bad()</script><p>Text &amp; more <a href="../b">Next</a> <a href="file:///etc/passwd">Local</a></p><style>hidden</style>')
page.close()
output = io.StringIO()
with contextlib.redirect_stdout(output):
    page.output()
assert 'LINK https://example.test/b\tNext' in output.getvalue()
assert 'Text & more' in output.getvalue() and '[1]' in output.getvalue()
assert all(x not in output.getvalue() for x in ('bad()', 'hidden', 'file:///'))
page = web.TextPage('https://example.test/')
page.feed('<a href="/x">x</a>' * 100 + 'x' * 100000)
assert len(page.links) == web.MAX_LINKS and page.length <= web.MAX_TEXT
redirect = web.HTTPSRedirect()
from urllib.request import Request
try:
    redirect.redirect_request(Request('https://example.test'), None, 302, 'redirect', {}, 'http://example.test')
except ValueError:
    pass
else:
    raise AssertionError('HTTP redirect accepted')
assert redirect.redirect_request(Request('https://example.test'), None, 302, 'redirect', {}, 'https://example.test/b').full_url == 'https://example.test/b'
# Mock the actual opener and CA context; no socket/network is used.
from email.message import Message
class Response(io.BytesIO):
    def __init__(self, body, kind):
        super().__init__(body)
        self.headers = Message()
        self.headers['Content-Type'] = kind
    def geturl(self):
        return 'https://example.test/final'
for content, kind, expected in ((b'Hello world', 'text/plain', 'Hello world'), (b'<h1>Hello</h1>', 'text/html', 'Hello'), (b'x'*(web.MAX_BODY+1), 'text/html', None), (b'GIF', 'image/gif', None)):
    with unittest.mock.patch.object(web.urllib.request, 'build_opener') as build, unittest.mock.patch.object(web.ssl, 'create_default_context') as tls:
        build.return_value.open.return_value = Response(content, kind)
        out = io.StringIO()
        try:
            with contextlib.redirect_stdout(out):
                web.fetch('https://example.test/')
        except ValueError:
            assert expected is None
        else:
            assert expected is not None and expected in out.getvalue() and 'https://example.test/final' in out.getvalue()
        tls.assert_called_once_with(cafile='/etc/ssl/certs/ca-certificates.crt')
print('PASS: HTTPS URL validation, no HTTP redirects, text/link rendering, type/body/output limits and CA context (offline mocks).', flush=True)

with tempfile.TemporaryDirectory() as tmp:
    root = pathlib.Path(tmp)
    binary = root / 'tui'
    subprocess.run(shlex.split(os.environ.get('CC','cc')) + ['-std=gnu11','-Os','-Wall','-Wextra','-Werror','-static','-DMINIMAL_TUI_TEST','-DMINIMAL_TEST_IDLE_UNIT_MS=100',str(base/'src/tui.c'),'-o',str(binary)], check=True)
    def mock(name, code):
        f=root/name
        f.write_text('#!/bin/sh\nset -eu\n'+code+'\n'); f.chmod(0o755)
    (root/'mode').write_text('123\n'); (root/'radio').write_text('disabled\n')
    mock('killall', 'case "$1" in -USR1) echo 123;; -USR2) echo abc;; esac > "$MINIMAL_KEYPAD_MODE_FILE"')
    mock('minimal-modem','echo OFF')
    mock('nmcli','case "$*" in *"radio wifi") cat "$FIXTURE/radio";; *"IN-USE,SIGNAL"*) echo "*:72";; *) exit 1;; esac')
    mock('phone','case "$*" in "wifi on") echo enabled > "$FIXTURE/radio";; "wifi off") echo disabled > "$FIXTURE/radio";; esac; echo Done')
    mock('browser', '''printf '%s\\n' "$1" >> "$FIXTURE/browser-log"
case "$1" in https://example.test) printf 'LINK https://example.test/next\\tNext page\\nPAGE\\nTest article\\n';; https://example.test/next) printf 'PAGE\\nSecond article\\n';; https://www.google.com) printf 'PAGE\\nGoogle bookmark page\\n';; *) exit 1;; esac''')
    brightness=root/'brightness'; brightness.write_text('120\n')
    maximum=root/'max'; maximum.write_text('200\n')
    settings=root/'display'; settings.write_text('v1 0 0 0\n'); settings.chmod(0o600)
    password=root/'password'; notes=root/'notes'
    env=dict(os.environ,PATH=str(root)+':'+os.environ['PATH'],FIXTURE=str(root),MINIMAL_KEYPAD_MODE_FILE=str(root/'mode'),MINIMAL_NOTIFICATION_FILE=str(root/'notice'),MINIMAL_TEST_PASSWORD_FILE=str(password),MINIMAL_TEST_DISPLAY_FILE=str(settings),MINIMAL_TEST_NOTES_DIR=str(notes),MINIMAL_TEST_BRIGHTNESS_FILE=str(brightness),MINIMAL_TEST_MAX_BRIGHTNESS_FILE=str(maximum),MINIMAL_TEST_BROWSER_HELPER=str(root/'browser'))
    proc=None; master=None; buf=bytearray()
    def start():
        global proc,master
        master,slave=pty.openpty(); fcntl.ioctl(slave,termios.TIOCSWINSZ,struct.pack('HHHH',17,24,0,0))
        proc=subprocess.Popen([binary],stdin=slave,stdout=slave,stderr=slave,env=env); os.close(slave); buf.clear()
    def stop():
        global proc,master
        if proc is not None:
            proc.terminate(); proc.wait(timeout=4); os.close(master); proc=None
    def expect(text, timeout=5):
        needle=text.encode(); end=time.monotonic()+timeout
        while needle not in buf:
            if time.monotonic()>end: raise AssertionError((text,bytes(buf[-1600:])))
            if select.select([master],[],[],.05)[0]: buf.extend(os.read(master,8192))
        del buf[:buf.index(needle)+len(needle)]
    def send(data): os.write(master,data)
    def light(n,timeout=5):
        end=time.monotonic()+timeout
        while time.monotonic()<end:
            if brightness.read_text().strip()==str(n): return
            if select.select([master],[],[],.05)[0]: buf.extend(os.read(master,8192))
        raise AssertionError((n,brightness.read_text(),bytes(buf[-500:])))
    def home_app(name):
        # The original nine shortcuts keep their positions. Up wraps to Browser;
        # the next Up selects Notes, both directly from the Home menu.
        send(b'\x1b[A'); expect('\x1b[7m\x1b[KG Browser')
        if name == 'Notes':
            send(b'\x1b[A'); expect('\x1b[7m\x1b[KN Notes'); expect('G Browser')
        send(b'\r')
    try:
        start(); expect('Modem [OFF]')
        send(b'4'); expect('WLAN networks'); send(b'1'); expect('Enable WLAN')
        assert b'Scan networks' not in buf
        send(b'1'); expect('Done'); send(b'\r'); expect('Disable WLAN')
        send(b'5'); expect('Done'); send(b'\r'); expect('Enable WLAN')
        (root/'radio').write_text('unknown\n'); send(b'\x1b'); expect('WLAN networks'); send(b'1'); expect('Retry status')
        send(b'\x03'); expect('Modem [OFF]')
        print('PASS: WLAN off/on/unknown menu state and toggle refresh (mocked).',flush=True)
        home_app('Notes'); expect('New note'); send(b'1'); expect('Down: delete'); send(b'Hello note\r'); expect('Hello note')
        note=notes/'01.txt'; assert note.read_text()=='Hello note' and stat.S_IMODE(note.stat().st_mode)==0o600 and stat.S_IMODE(notes.stat().st_mode)==0o700
        send(b'2'); expect('Delete'); send(b'1'); expect('Hello note'); send(b'\r'); expect('Hello note'); send(b'2'); expect('Delete'); send(b'2'); expect('Down: delete'); send(b'!\r'); expect('Hello note!'); assert note.read_text()=='Hello note!'
        send(b'2'); expect('Delete'); send(b'2'); expect('Down: delete'); send(b'X\x1b'); expect('Hello note!'); assert note.read_text()=='Hello note!'
        send(b'\x03'); expect('Modem [OFF]'); stop(); start(); expect('Modem [OFF]'); home_app('Notes'); expect('Hello note!')
        send(b'2'); expect('Delete'); send(b'3'); expect('Delete note?'); send(b'2'); expect('New note'); assert not note.exists()
        # Symlink is not followed by the note reader.
        sentinel=root/'sentinel'; sentinel.write_text('private sentinel'); sentinel.chmod(0o600); note.symlink_to(sentinel); send(b'\x1b'); expect('Modem [OFF]'); home_app('Notes'); expect('[Unreadable note]'); send(b'2'); expect('Unable to read note'); assert sentinel.read_text()=='private sentinel'; note.unlink()
        send(b'\x03'); expect('Modem [OFF]'); print('PASS: notes create/view/edit/cancel/delete/persistence/private modes and symlink refusal.',flush=True)
        home_app('Browser'); expect('Enter URL'); expect('G Google')
        assert not (root/'browser-log').exists(), 'Browser start must not fetch automatically'
        send(b'1'); expect('Web address'); send(b'\x1b'); expect('Enter URL'); expect('G Google')
        assert not (root/'browser-log').exists(), 'Cancelled address must not fetch'
        send(b'1'); expect('Web address'); send(b'example.test\r'); expect('Test article'); send(b'\r'); expect('Open link'); send(b'1'); expect('Next page'); send(b'1'); expect('Second article'); send(b'\r'); expect('Back page'); send(b'3'); expect('Test article'); send(b'\r'); expect('Read page'); send(b'\x1b'); expect('Enter URL'); expect('G Google')
        send(b'2'); expect('Google bookmark page'); send(b'\r'); expect('Read page'); send(b'\x1b'); expect('G Google'); send(b'\x1b'); expect('Modem [OFF]')
        assert (root/'browser-log').read_text().splitlines()==['https://example.test','https://example.test/next','https://example.test','https://www.google.com']
        home_app('Browser'); expect('G Google'); send(b'\x03'); expect('Modem [OFF]')
        print('PASS: direct Home apps, Browser URL cancellation, Google bookmark, page/link/history navigation, Back and Home (mocked renderer).',flush=True)
        send(b'7'); expect('Display'); send(b'4'); expect('Brightness [Current]'); send(b'3'); expect('100%'); send(b'3'); expect('Brightness [50%]'); light(100)
        send(b'1'); expect('10 seconds'); send(b'2'); expect('Auto dim [10s]'); send(b'2'); expect('30 seconds'); send(b'2'); expect('Timeout [30s]')
        assert settings.read_text()=='v1 10 30 50\n' and stat.S_IMODE(settings.stat().st_mode)==0o600
        send(b'\x03'); expect('Modem [OFF]'); light(50); light(0); buf.clear(); send(b'1'); light(100); expect('Modem [OFF]'); assert b'Dial number' not in buf
        stop(); start(); expect('Modem [OFF]'); light(100); light(50); light(0); buf.clear(); send(b'\x1b[A'); light(100); expect('Modem [OFF]'); assert b'Dial number' not in buf
        stop(); print('PASS: display settings, persisted brightness, timed dim/blank, consumed keypad wake and restart.',flush=True)
        # Authentication is still required after an automatic sleep.
        hashed=subprocess.check_output(['/bin/busybox','mkpasswd','-m','sha512','-S','rounds=100000$0123456789abcdef','-P','0'],input=b'1234\n').decode()
        password.write_text(hashed+'v1 1 1 1 10\n'); password.chmod(0o600)
        start(); expect('Enter PIN'); send(b'1234\r'); expect('Modem [OFF]',8); light(0); buf.clear(); send(b'1'); light(100); expect('Enter PIN'); send(b'1234\r'); expect('Modem [OFF]',8)
        print('PASS: automatic sleep requires configured PIN on wake.',flush=True)
    finally:
        stop()
