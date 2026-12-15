#!/usr/bin/env python3
"""PTY regression test, no physical keyboard, font ioctl or network access."""
import os
import pathlib
import pty
import re
import select
import subprocess
import sys
import tempfile
import time
import fcntl
import struct
import termios

binary = os.path.abspath(sys.argv[1])
with tempfile.TemporaryDirectory() as tmp:
    root = pathlib.Path(tmp)
    (root / 'mode').write_text('123\n')
    (root / 'modem').write_text('OFF\n')
    (root / 'notice').write_text('SMS\n')
    def mock(name, code):
        path = root / name
        path.write_text('#!/bin/sh\nset -eu\n' + code)
        path.chmod(0o755)
    mock('killall', 'case "$1" in -USR1) echo 123;; -USR2) echo abc;; esac > "$MINIMAL_KEYPAD_MODE_FILE"\n')
    mock('minimal-modem', 'case "$1" in status) cat "$MOCK_ROOT/modem";; toggle) if grep -q OFF "$MOCK_ROOT/modem"; then echo ON; else echo OFF; fi > "$MOCK_ROOT/modem.tmp"; mv "$MOCK_ROOT/modem.tmp" "$MOCK_ROOT/modem"; echo Done;; esac\n')
    mock('phone', 'printf "%s\\n" "$*" >> "$MOCK_ROOT/log"\ncase "$1 $2" in "wifi connect-stdin") IFS= read -r pw; printf "password-length:%s\\n" "${#pw}" >> "$MOCK_ROOT/log";; esac\necho Done\n')
    mock('minimal-sharing', 'printf \"sharing %s\\n\" \"$*\" >> \"$MOCK_ROOT/log\"\ncase $1 in mobile|repeater) IFS= read -r pw; printf \"sharing-password-length:%s\\n\" \"${#pw}\" >> \"$MOCK_ROOT/log\";; esac\necho Done\n')
    for cmd in ('reboot', 'poweroff', 'minimal-reboot'):
        mock(cmd, 'printf "%s %s\\n" "$(basename "$0")" "$*" >> "$MOCK_ROOT/log"\necho Done\n')
    mock('nmcli', 'printf "Test WiFi\\nOther\\nTest WiFi\\n"\n')
    env = dict(os.environ, PATH=tmp+':'+os.environ['PATH'], MOCK_ROOT=tmp,
               MINIMAL_KEYPAD_MODE_FILE=str(root/'mode'), MINIMAL_NOTIFICATION_FILE=str(root/'notice'))
    master, slave = pty.openpty()
    rows, cols = map(int, os.environ.get('TUI_TEST_SIZE', '17x24').split('x'))
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))
    proc = subprocess.Popen([binary], stdin=slave, stdout=slave, stderr=slave, env=env)
    os.close(slave)
    buf = bytearray()
    transcript = bytearray()
    def expect(text, timeout=4):
        needle = text.encode()
        end = time.monotonic()+timeout
        while needle not in buf:
            if time.monotonic()>end:
                raise AssertionError(f'Missing {text!r}: {bytes(buf[-2000:])!r}')
            if select.select([master], [], [], .1)[0]:
                chunk = os.read(master, 8192)
                buf.extend(chunk)
                transcript.extend(chunk)
        del buf[:buf.index(needle)+len(needle)]
    def send(s):
        os.write(master,s)
    try:
        expect('Modem [OFF]')
        send(b'1'); expect('Dial number'); send(b'1'); expect('Turn on modem from main')
        send(b'\r'); expect('Dial number'); send(b'\x1b'); expect('Modem [OFF]')
        send(b'3'); expect('Add contact'); send(b'2'); expect('Down: delete')
        send(b'\x1b[A'); expect('Symbols'); expect('> +'); send(b'\x1b[A'); expect('> Space'); send(b'\x1b'); expect('Down: delete')
        (root/'mode').write_text('ABC\n'); expect('ABC')
        send(b'Alice'); send(b'\x1b[D'); send(b'\x1b[B'); send(b'X\r'); expect('Number'); send(b'12345\r'); expect('Done')
        send(b'\r'); expect('Add contact'); send(b'\x03'); expect('Modem [OFF]')
        assert 'contacts add AliXe 12345' in (root/'log').read_text(), (root/'log').read_text()
        send(b'4'); expect('WLAN networks'); send(b'1'); expect('Scan networks'); send(b'1'); expect('Test WiFi'); send(b'\r'); expect('Password (empty=open)'); send(b'pass1234\r'); expect('Done')
        send(b'\r'); expect('Scan networks'); send(b'\x1b'); expect('WLAN networks'); send(b'\x1b'); expect('Modem [OFF]')
        assert 'wifi connect-stdin Test WiFi' in (root/'log').read_text()
        assert 'password-length:8' in (root/'log').read_text()
        send(b'4'); expect('WLAN repeater'); send(b'3'); expect('Start sharing'); send(b'1'); expect('Hotspot name'); send(b'Bananarchy\r'); expect('Password (8-63 chars)'); send(b'pass1234\r'); expect('Start hotspot?'); send(b'2'); expect('Done'); send(b'\r'); expect('Stop sharing'); send(b'\x1b'); expect('WLAN repeater'); send(b'4'); expect('Start sharing'); send(b'1'); expect('Enable USB sharing?'); send(b'2'); expect('Done'); send(b'\r'); expect('Stop sharing'); send(b'\x03'); expect('Modem [OFF]')
        assert 'sharing repeater Bananarchy' in (root/'log').read_text()
        assert 'sharing-password-length:8' in (root/'log').read_text()
        assert 'sharing usb' in (root/'log').read_text()
        send(b'5'); expect('Cancel'); send(b'\r'); expect('Modem [OFF]')
        send(b'5'); expect('Cancel'); send(b'\x1b[B\r'); expect('Done'); send(b'\r'); expect('Modem [ON]')
        send(b'1'); expect('Dial number'); send(b'5'); expect('Scan operators'); send(b'7'); expect('# 4G'); send(b'\x1b'); expect('Scan operators'); send(b'\x1b'); expect('Dial number'); send(b'6'); expect('+ Connect'); expect('B Status'); send(b'\x03'); expect('Modem [ON]')
        send(b'2'); expect('New message'); send(b'\x1b'); expect('Modem [ON]')
        send(b'4'); expect('WLAN repeater'); send(b'2'); expect('Start sharing'); send(b'\x03'); expect('Modem [ON]')
        send(b'5'); expect('Cancel'); send(b'2'); expect('Done'); send(b'\r'); expect('Modem [OFF]')
        send(b'9'); expect('Power off'); send(b'\x1b'); expect('Modem [OFF]')
        send(b'9'); expect('Reboot to fastboot'); send(b'4'); expect('Cancel'); send(b'1'); expect('Modem [OFF]')
        assert 'minimal-reboot' not in (root/'log').read_text()
        send(b'9'); expect('Reboot to recovery'); send(b'3'); expect('Recovery via Fastboot?'); expect('Yes, pick recovery'); send(b'2'); expect('Done'); send(b'\r'); expect('Modem [OFF]')
        send(b'9'); expect('Reboot to fastboot'); send(b'4'); expect('Reboot to fastboot?'); send(b'2'); expect('Done'); send(b'\r'); expect('Modem [OFF]')
        assert (root/'log').read_text().count('minimal-reboot fastboot\n') == 2
        send(b'9'); expect('Power off'); send(b'1'); expect('Reboot?'); send(b'2'); expect('Done'); send(b'\r'); expect('Modem [OFF]')
        send(b'9'); expect('Power off'); send(b'2'); expect('Power off?'); send(b'2'); expect('Done'); send(b'\r'); expect('Modem [OFF]')
        assert 'reboot \n' in (root/'log').read_text() and 'poweroff \n' in (root/'log').read_text()
        # Every list uses the same one-cell icon, gap and viewport row grid.
        assert b'P Phone' in transcript, 'Main menu label or fallback icon missing'
        assert b'P Dial number' in transcript, 'Submenu label missing'
        assert b'U Reboot to fastboot' in transcript, 'Power menu label missing'
        numbered_row = rb'\x1b\[\d+;1H(?:\x1b\[7m\x1b\[K)?. [1-9]\. '
        assert not re.search(numbered_row, transcript), 'Visible menu number found'
        # Inspect completed ANSI frames, including dynamically populated lists.
        # The reverse-video erase spans the entire selected row; normal rows
        # share the same origin, icon and gap. No list can intrude on softkeys.
        frames = bytes(transcript).split(b'\x1b[0;32;40m\x1b[2J\x1b[H\x1b[?25l')[1:-1]
        seen = set()
        room = rows - 7
        slots = min(room, 9)
        grid = [6 + (i * (room - 1) // (slots - 1) if slots > 1 else 0) for i in range(slots)]
        for frame in frames:
            if b'\x1b[7mSelect\x1b[' not in frame:
                continue
            title = re.search(rb'\x1b\[3;1H\x1b\[K([^\x1b]+)', frame).group(1).decode()
            entries = re.findall(rb'\x1b\[(\d+);1H(\x1b\[7m\x1b\[K)?([P@CW#B*S!>+xU]) ([^\x1b]+)', frame)
            assert entries, (title, frame)
            assert [int(e[0]) for e in entries] == grid[:len(entries)], (title, entries, grid)
            assert sum(bool(e[1]) for e in entries) == 1, (title, entries)
            assert all(len(e[3]) <= cols-3 for e in entries), (title, entries)
            seen.add(title)
        expected = {'MiniBanana OS', 'Phone', 'Messages', 'Contacts', 'Connectivity', 'WLAN',
                    'Choose network', 'Mobile hotspot', 'WLAN repeater', 'USB tethering',
                    'Network', 'Radio mode', 'Mobile data', 'Symbols', 'Power',
                    'Toggle modem?', 'Recovery via Fastboot?'}
        assert expected <= seen, (expected-seen, seen)
        print(f'PASS: consistent icon column, spacing, highlights and viewport bounds across {len(seen)} menus ({cols}x{rows}).')
        print('PASS: unnumbered TUI labels, icons and numeric shortcuts.')
        print('PASS: power menu cancel, normal reboot, poweroff, Fastboot and Recovery-via-Fastboot dispatch (mocked).')
        print('PASS: PTY main/submenu navigation, offline guard, mode display update, cursor/delete, contact save, Wi-Fi scan/select/password, Home/Back, confirmation and modem toggle.')
    finally:
        proc.terminate()
        try: proc.wait(timeout=3)
        except subprocess.TimeoutExpired: proc.kill(); proc.wait()
        os.close(master)
