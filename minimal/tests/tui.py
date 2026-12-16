#!/usr/bin/env python3
"""PTY regression test, no physical keyboard, font ioctl or network access."""
import os
import base64
import hashlib
import pathlib
import pty
import re
import select
import shlex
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
    mock('minimal-modem', 'case "$1" in status) cat "$MOCK_ROOT/modem";; on|off) if [ "$1" = on ]; then echo ON; else echo OFF; fi > "$MOCK_ROOT/modem.tmp"; mv "$MOCK_ROOT/modem.tmp" "$MOCK_ROOT/modem"; echo Done;; esac\n')
    mock('phone', 'printf "%s\\n" "$*" >> "$MOCK_ROOT/log"\ncase "$1 ${2:-}" in "wifi connect-stdin") IFS= read -r pw; printf "password-length:%s\\n" "${#pw}" >> "$MOCK_ROOT/log";; "network scan-list") cat "$MOCK_ROOT/scan-data"; exit;; esac\necho Done\n')
    # A synthetic public key, with an independently calculated SHA-256 digest.
    key_blob = struct.pack('>I', 11) + b'ssh-ed25519' + struct.pack('>I', 32) + bytes(range(32))
    fingerprint = base64.b64encode(hashlib.sha256(key_blob).digest()).decode().rstrip('=')
    (root/'host-key-output').write_text(f'256 SHA256:{fingerprint} test-host (ED25519)\n')
    mock('ssh-keygen', '[ "$*" = "-l -E sha256 -f /etc/ssh/ssh_host_ed25519_key.pub" ]\n'
         'printf "ssh-keygen %s\\n" "$*" >> "$MOCK_ROOT/log"\ncat "$MOCK_ROOT/host-key-output"\n')
    mock('uptime', 'echo Mock uptime\n')
    mock('minimal-sharing', 'printf \"sharing %s\\n\" \"$*\" >> \"$MOCK_ROOT/log\"\ncase $1 in mobile|repeater) IFS= read -r pw; printf \"sharing-password-length:%s\\n\" \"${#pw}\" >> \"$MOCK_ROOT/log\";; esac\necho Done\n')
    for cmd in ('reboot', 'poweroff', 'minimal-reboot'):
        mock(cmd, 'printf "%s %s\\n" "$(basename "$0")" "$*" >> "$MOCK_ROOT/log"\necho Done\n')
    (root/'wifi-radio').write_text('enabled\n')
    (root/'wifi-signal').write_text(':99\n*:72\n:12\n')
    (root/'modem-list').write_text(' /org/freedesktop/ModemManager1/Modem/7 [QCOM] 0\n')
    def modem_sample(slot=1, rat='lte', strength='85', recent='yes', registration='home', state='registered'):
        (root/'modem-data').write_text(
            f'modem.generic.primary-sim-slot : {slot}\n'
            f'modem.generic.state : {state}\n'
            f'modem.generic.access-technologies.value[1] : {rat}\n'
            f'modem.generic.signal-quality.value : {strength}\n'
            f'modem.generic.signal-quality.recent : {recent}\n'
            f'modem.3gpp.registration-state : {registration}\n')
    modem_sample()
    (root/'scan-data').write_text('modem.3gpp.scan-networks.value[1] : operator-code: 40401, operator-name: Test Carrier, access-technologies: lte, availability: available\n' 'modem.3gpp.scan-networks.value[2] : operator-code: 40401, operator-name: Duplicate, access-technologies: gsm, availability: available\n' 'modem.3gpp.scan-networks.value[3] : operator-code: 40499, operator-name: Forbidden, access-technologies: gsm, availability: forbidden\n')
    mock('nmcli', 'case "$*" in *"radio wifi") cat "$MOCK_ROOT/wifi-radio";; '
         '*"IN-USE,SIGNAL"*) printf "wifi-sample\\n" >> "$MOCK_ROOT/log"; '
         'case "$*" in *"--rescan no"*) cat "$MOCK_ROOT/wifi-signal";; *) exit 1;; esac;; '
         '*) printf "Test WiFi\\nOther\\nTest WiFi\\n";; esac\n')
    mock('mmcli', 'printf "mmcli %s\\n" "$*" >> "$MOCK_ROOT/log"; '
         'case "$*" in "-L --timeout=3") cat "$MOCK_ROOT/modem-list";; '
         '"-m 7 -K --timeout=3") cat "$MOCK_ROOT/modem-data";; *) exit 1;; esac\n')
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
        expect('W72% S'); expect('1:OFF 2:OFF'); expect('Modem [OFF]')
        assert 'mmcli ' not in (root/'log').read_text(), 'Modem queried while off'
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
        send(b'5'); expect('Enable modem'); send(b'1'); expect('Enable modem?'); expect('Cancel'); send(b'1'); expect('Enable modem'); send(b'\x1b'); expect('Modem [OFF]')
        assert 'mmcli ' not in (root/'log').read_text()
        send(b'5'); expect('Enable modem'); send(b'1'); expect('Enable modem?'); send(b'2'); expect('Done'); send(b'\r'); expect('Active SIM [1]'); expect('Network status')
        send(b'2'); expect('SIM 2'); send(b'2'); expect('Switch active SIM?'); send(b'2'); expect('Done'); modem_sample(slot=2); send(b'\r'); expect('Active SIM [2]')
        assert 'sim select 2' in (root/'log').read_text()
        send(b'3'); expect('SIM toggle [N/A]'); send(b'2'); expect('Select this SIM first'); send(b'\r'); expect('SIM toggle [N/A]'); send(b'3'); expect('VoLTE control'); send(b'\r'); expect('SIM toggle [N/A]'); send(b'\x1b'); expect('Active SIM [2]')
        send(b'4'); expect('SIM [active]'); send(b'2'); expect('Scan operators'); send(b'7'); expect('2G or 4G'); expect('4G only'); send(b'2'); expect('Done'); send(b'\r'); expect('Scan operators'); assert 'network mode 2g4g' in (root/'log').read_text()
        send(b'2'); expect('Choose operator'); expect('40401 Test Carrier'); send(b'1'); expect('Register operator?'); send(b'2'); expect('Done'); send(b'\r'); expect('Scan operators'); assert 'network select 40401' in (root/'log').read_text()
        send(b'\x1b'); expect('SIM toggle [N/A]'); send(b'\x1b'); expect('Active SIM [2]'); modem_sample(); send(b'\x1b'); expect('1:4G85%V? 2:--V?'); expect('Modem [ON]')
        send(b'1'); expect('Dial number'); send(b'5'); expect('Scan operators'); send(b'7'); expect('4G only'); send(b'\x1b'); expect('Scan operators'); send(b'\x1b'); expect('Dial number'); send(b'6'); expect('+ Connect'); expect('B Status'); send(b'\x03'); expect('Modem [ON]')
        send(b'2'); expect('New message'); send(b'\x1b'); expect('Modem [ON]')
        send(b'4'); expect('WLAN repeater'); send(b'2'); expect('Start sharing'); send(b'\x03'); expect('Modem [ON]')
        def refresh_home(header, wifi=None):
            send(b'0')
            if wifi: expect(wifi)
            expect(header); expect('Modem [ON]')
        modem_sample(slot=2, rat='edge', strength='100', registration='roaming')
        (root/'wifi-signal').write_text('*:100\n')
        refresh_home('1:--V? 2:2G100%V?', 'W100%')
        modem_sample(slot=1, rat='umts', strength='0')
        refresh_home('1:3G0%V? 2:--V?')
        modem_sample(slot=1, recent='no')
        (root/'wifi-signal').write_text(':99\n')
        refresh_home('1:4G--V? 2:--V?', 'W--')
        modem_sample(slot=2, strength='101')
        (root/'wifi-signal').write_text('*:101\n')
        refresh_home('1:--V? 2:4G--V?', 'W--')
        modem_sample(slot=1, registration='searching')
        (root/'wifi-radio').write_text('disabled\n')
        refresh_home('1:NSV? 2:--V?', 'WOFF')
        modem_sample(slot=0)
        refresh_home('1:--V? 2:--V?')
        modem_sample(slot=1, state='disabled')
        refresh_home('1:OFF 2:OFF')
        modem_sample()
        (root/'modem-list').write_text(' /org/freedesktop/ModemManager1/Modem/7 [QCOM] 0\n /org/freedesktop/ModemManager1/Modem/8 [QCOM] 1\n')
        refresh_home('1:--V? 2:--V?')
        (root/'modem-list').write_text('No modems were found\n')
        refresh_home('1:--V? 2:--V?')
        (root/'modem-list').write_text(' /org/freedesktop/ModemManager1/Modem/7 [QCOM] 0\n')
        (root/'modem-data').unlink()
        refresh_home('1:--V? 2:--V?')
        modem_sample()
        (root/'wifi-radio').write_text('enabled\n')
        (root/'wifi-signal').write_text('*:20\n*:80\n')
        refresh_home('1:4G85%V? 2:--V?', 'W--')
        before = (root/'log').read_text()
        time.sleep(.7)
        assert (root/'log').read_text() == before, 'Unexpected idle network queries'
        print('PASS: numeric WLAN/SIM reception, primary-slot attribution, unknown VoLTE, no service, off, stale/malformed/ambiguous data and no idle network queries.')
        send(b'6'); expect('SSH fingerprint'); expect('B Signal'); send(b'4'); expect('Done'); send(b'\r'); expect('B Signal'); send(b'\x1b'); expect('Modem [ON]')
        send(b'5'); expect('Disable modem'); send(b'1'); expect('Disable modem?'); send(b'2'); expect('Done'); send(b'\r'); expect('Enable modem'); send(b'\x1b'); expect('Modem [OFF]')
        send(b'6'); expect('Device status'); expect('Battery'); expect('Uptime'); expect('SSH fingerprint')
        send(b'1'); expect('Done'); send(b'\r'); expect('SSH fingerprint')
        send(b'2'); expect('Mock uptime'); send(b'\r'); expect('SSH fingerprint')
        send(b'3'); expect('ED25519'); expect('SHA256:')
        for offset in (0, 16, 32):
            expect(fingerprint[offset:offset+16])
        send(b'\r'); expect('SSH fingerprint')
        (root/'host-key-output').unlink()
        send(b'3'); expect('Host key unavailable.'); send(b'\r'); expect('SSH fingerprint')
        (root/'host-key-output').write_text('256 SHA256:invalid test (ED25519)\n')
        send(b'3'); expect('Host key unavailable.'); send(b'\r'); expect('SSH fingerprint')
        send(b'\x1b'); expect('Modem [OFF]')
        assert (root/'log').read_text().count('ssh-keygen -l -E sha256 -f /etc/ssh/ssh_host_ed25519_key.pub\n') == 3
        print('PASS: device status navigation, complete SHA-256 fingerprint and missing/malformed public key handling.')
        send(b'7'); expect('Settings'); expect('About'); send(b'3'); expect('About'); expect('MiniBanana OS'); expect('Nokia 8110 4G'); expect('nokia-argon'); expect('Base version:')
        # The normal binary reads the actual host metadata in this PTY.
        version = pathlib.Path('/etc/os-release').read_text().splitlines()
        version = next((x.split('=',1)[1].strip('"\'') for x in version if x.startswith('VERSION_ID=')), 'Unknown')
        expect(version[:cols-1] if re.fullmatch(r'[A-Za-z0-9._-]{1,63}', version) else 'Unknown')
        expect('Kernel:'); expect(os.uname().release[:cols-1])
        for _ in range(18): send(b'\x1b[B'); time.sleep(.025)
        expect('Linux and LK2nd.'); send(b'\x1b'); expect('Settings'); expect('About'); send(b'\x1b'); expect('Modem [OFF]')
        print('PASS: About navigation, installed base version, running kernel and scrollable credits.')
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
            entries = re.findall(rb'\x1b\[(\d+);1H(\x1b\[7m\x1b\[K)?([P@CW#B*S!>+xUNG]) ([^\x1b]+)', frame)
            assert entries, (title, frame)
            assert [int(e[0]) for e in entries] == grid[:len(entries)], (title, entries, grid)
            assert sum(bool(e[1]) for e in entries) == 1, (title, entries)
            assert all(len(e[3]) <= cols-3 for e in entries), (title, entries)
            if title.startswith('1:'):
                assert len(title) <= cols-1, title
                assert re.fullmatch(r'1:\S+ 2:\S+', title), title
                seen.add('SIM status')
            else:
                seen.add(title)
        expected = {'SIM status', 'Phone', 'Messages', 'Contacts', 'Connectivity', 'WLAN',
                    'Choose network', 'Mobile hotspot', 'WLAN repeater', 'USB tethering',
                    'Network', 'Radio mode', 'Mobile data', 'Symbols', 'Power', 'Device status',
                    'Modem', 'Enable modem?', 'Disable modem?', 'Active SIM', 'SIM 1 settings', 'SIM 2 settings', 'Choose operator', 'Register operator?', 'Recovery via Fastboot?'}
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

    # A separate test-only build injects native evdev records through a pipe;
    # the production binary never accepts this override or opens host PTY inputs.
    lock_binary = str(root/'tui-lock-test')
    source = pathlib.Path(__file__).resolve().parents[1]/'src'/'tui.c'
    subprocess.run(shlex.split(os.environ.get('CC', 'cc')) + [
        '-std=gnu11', '-Os', '-Wall', '-Wextra', '-Werror', '-static',
        '-DMINIMAL_TUI_TEST', str(source), '-o', lock_binary], check=True)
    (root/'modem').write_text('OFF\n')
    (root/'wifi-radio').write_text('enabled\n')
    (root/'wifi-signal').write_text('*:72\n')
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))
    event_read, event_write = os.pipe()
    lid_read, lid_write = os.pipe()
    brightness = root/'brightness'
    brightness.write_text('120\n')
    password_file = root/'lock-password'
    proc = subprocess.Popen([lock_binary], stdin=slave, stdout=slave, stderr=slave,
                            env=dict(env, MINIMAL_TEST_POWER_FD=str(event_read), MINIMAL_TEST_LID_FD=str(lid_read),
                                     MINIMAL_TEST_PASSWORD_FILE=str(password_file), MINIMAL_TEST_BRIGHTNESS_FILE=str(brightness)),
                            pass_fds=(event_read,lid_read))
    os.close(slave)
    os.close(event_read)
    os.close(lid_read)
    buf.clear()
    transcript.clear()

    def event(value, code=116, kind=1, offset=0, fd=None):
        stamp = time.monotonic_ns() - offset*1_000_000
        sec, ns = divmod(stamp, 1_000_000_000)
        os.write(event_write if fd is None else fd, struct.pack('@llHHi', sec, ns//1000, kind, code, value))

    def press():
        event(1); event(2); event(0)

    def quiet(forbidden, duration=.35):
        end = time.monotonic() + duration
        while time.monotonic() < end:
            if select.select([master], [], [], .05)[0]:
                chunk = os.read(master, 8192)
                buf.extend(chunk)
                transcript.extend(chunk)
        assert all(x.encode() not in buf for x in forbidden), bytes(buf[-2000:])

    try:
        expect('1:OFF 2:OFF'); expect('Modem [OFF]')
        # Wrong key, unmatched release, long press, stale input, dropped frame.
        event(1, code=115); event(0, code=115); event(0)
        event(1, offset=1200); event(0)
        event(1, offset=3000); event(0, offset=2900)
        event(1); event(0, code=3, kind=0); event(0); event(0, code=0, kind=0)
        quiet(['LOCKED'])
        def light(value, timeout=3):
            until=time.monotonic()+timeout
            while time.monotonic()<until:
                if brightness.read_text().strip()==str(value): return
                time.sleep(.02)
            raise AssertionError((value,brightness.read_text()))
        def slide(closed, code=0):
            event(int(closed),code,5,fd=lid_write)
            event(0,0,0,fd=lid_write)
        # Force a harmless pre-lock home redraw, as can happen on a clock tick.
        (root/'notice').write_text('CALL\n')
        expect('W72% C'); quiet(['LOCKED'])
        assert b'Modem [OFF]' in buf, 'Expected pending pre-lock menu output'
        before = (root/'log').read_text()
        press(); light(0)
        # Blanking is acknowledged by the brightness fixture. The unlocked
        # menu flushed its redraw before processing the power event, but the
        # PTY may still hold that output. Keep it in the full transcript and
        # start a fresh observation window before injecting locked input.
        while select.select([master], [], [], 0)[0]:
            chunk = os.read(master, 8192)
            buf.extend(chunk)
            transcript.extend(chunk)
        assert all(x not in buf for x in (b'Dial number', b'Add contact', b'Set PIN', b'[ LOCKED ]'))
        buf.clear()
        send(b'1234567890\r\x03\x1b[A\x1b[B#*')
        quiet(['Dial number','Add contact','Toggle modem?','Modem [OFF]','Set PIN','[ LOCKED ]'])
        assert brightness.read_text().strip()=='0', 'Keypad input woke a blanked screen'
        assert (root/'log').read_text()==before
        press(); light(120); expect('Modem [OFF]')
        assert not password_file.exists()
        assert b'Set PIN' not in transcript and b'[ LOCKED ]' not in transcript
        # Cover wake resumes the same submenu, even with a settings-only record.
        send(b'7'); expect('Settings'); send(b'1'); expect('Set PIN'); send(b'4'); expect('5 seconds'); send(b'1'); expect('Timeout [5s]')
        assert password_file.read_text()=='-\nv1 1 1 1 5\n'
        slide(True); light(0); slide(True,10); light(120); expect('Set PIN'); expect('Timeout [5s]')
        assert password_file.read_text()=='-\nv1 1 1 1 5\n'
        slide(False); light(120)
        send(b'4'); expect('10 seconds'); send(b'2'); expect('Timeout [10s]')
        # PIN creation is explicit, through Settings only.
        send(b'1'); expect('New PIN (4-8)'); send(b'12a3\r'); expect('Use 4-8 digits.')
        send(b'\r'); expect('Set PIN'); send(b'1'); expect('New PIN (4-8)'); send(b'123456789\r'); expect('Use 4-8 digits.')
        send(b'\r'); expect('Set PIN'); send(b'1'); expect('New PIN (4-8)'); send(b'1234\r'); expect('Confirm PIN'); send(b'4321\r'); expect('PINs differ.')
        send(b'\r'); expect('Set PIN'); send(b'1'); expect('New PIN (4-8)'); send(b'1234\r'); expect('Confirm PIN'); send(b'1234\r'); expect('PIN saved.',timeout=8)
        send(b'\r'); expect('Change PIN'); send(b'\x03'); expect('Modem [OFF]')
        # After setup, the same power button must require the PIN.
        press(); light(0); press(); light(120); expect('Enter PIN'); send(b'1234\r'); expect('Modem [OFF]',timeout=8)
        print('PASS: no-PIN power and cover wake, settings-only record, explicit PIN setup and authenticated wake.')
        assert password_file.stat().st_mode & 0o777 == 0o600
        assert password_file.read_text().startswith('$6$rounds=100000$')
        assert password_file.read_text().splitlines()[1]=='v1 1 1 1 10'
        slide(False,10)
        # Legacy hash-only password must be authenticated before PIN migration.
        legacy_hash = subprocess.check_output(['/bin/busybox','mkpasswd','-m','sha512','-S','rounds=100000$0123456789abcdef','-P','0'], input=b'legacytest123\n').decode()
        password_file.write_text(legacy_hash)
        slide(True); light(0); slide(True,10); light(120); expect('Enter old password')
        slide(False); light(120)
        send(b'wrongpass\r'); expect('Wait 5 seconds',timeout=8)
        assert password_file.read_text()==legacy_hash
        send(b'legacytest123\r'); quiet(['Modem [OFF]','Set PIN (4-8)'])
        time.sleep(5.2); send(b'\x1b'); time.sleep(.1); send(b'legacytest123\r'); expect('Set PIN (4-8)',timeout=8)
        send(b'12a3\r'); expect('Use 4-8 digits')
        # Blanking midway discards authorization and the uncommitted PIN.
        send(b'5678\r'); expect('Confirm PIN'); press(); light(0); press(); light(120); expect('Enter old password')
        assert password_file.read_text()==legacy_hash
        send(b'legacytest123\r'); expect('Set PIN (4-8)',timeout=8)
        send(b'5678\r'); expect('Confirm PIN'); send(b'5678\r'); expect('Modem [OFF]',timeout=8)
        assert password_file.read_text().splitlines()[1]=='v1 1 1 1 10'
        send(b'3'); expect('Add contact'); send(b'2'); expect('Down: delete'); send(b'Al'); quiet(['Number'])
        press(); light(0); press(); light(120); expect('Enter PIN')
        send(b'5678\r'); expect('Down: delete',timeout=8)
        send(b'ice\r'); expect('Number'); send(b'12345\r'); expect('Done')
        assert 'contacts add Alice 12345' in (root/'log').read_text()
        send(b'\r'); expect('Add contact'); send(b'\x03'); expect('Modem [OFF]')
        send(b'7'); expect('Lock screen'); send(b'1'); expect('Change PIN'); send(b'1'); expect('Current PIN')
        send(b'5678\r'); expect('New PIN (4-8)',timeout=8)
        send(b'12a3\r'); expect('Use 4-8 digits.')
        send(b'\r'); expect('Change PIN'); send(b'1'); expect('Current PIN'); send(b'5678\r'); expect('New PIN (4-8)',timeout=8)
        send(b'012345678\r'); expect('Use 4-8 digits.')
        send(b'\r'); expect('Change PIN'); send(b'1'); expect('Current PIN'); send(b'5678\r'); expect('New PIN (4-8)',timeout=8)
        send(b'01234567\r'); expect('Confirm PIN'); send(b'01234567\r'); expect('PIN saved',timeout=8)
        send(b'\r'); expect('Change PIN'); expect('Cover lock [ON]')
        assert password_file.read_text().splitlines()[1]=='v1 1 1 1 10'
        send(b'2'); expect('Cover lock [OFF]'); send(b'3'); expect('Power lock [OFF]')
        send(b'4'); expect('5 seconds'); send(b'1'); expect('Timeout [5s]')
        assert password_file.read_text().splitlines()[1]=='v1 1 0 0 5'
        send(b'\x03'); expect('Modem [OFF]')
        slide(False,10); slide(True); press(); quiet(['LOCKED']); light(120)
        send(b'7'); expect('Lock screen'); send(b'1'); expect('Cover lock [OFF]'); send(b'2'); expect('Cover lock [ON]')
        send(b'3'); expect('Power lock [ON]'); send(b'\x03'); expect('Modem [OFF]')
        slide(False); light(120); expect('Enter PIN'); send(b'012345678\r'); expect('Wait 5 seconds',timeout=8)
        light(0,timeout=8); press(); light(120); expect('Enter PIN')
        send(b'01234567\r'); expect('Modem [OFF]',timeout=8)
        slide(True); light(0); slide(True,10); light(120); expect('Enter PIN')
        send(b'01234567\r'); expect('Modem [OFF]',timeout=8)
        press(); light(0); press(); light(120); expect('Enter PIN')
        light(0,timeout=8)
        os.close(event_write); event_write=-1; os.close(lid_write); lid_write=-1
        time.sleep(.2); send(b'1'); light(120); expect('Enter PIN')
        send(b'01234567\r'); expect('Modem [OFF]',timeout=8)
        assert all(x not in transcript for x in (b'legacytest123',b'01234567')), 'Credential echoed'
        # Restart with an existing PIN record to prove startup loads its type and settings.
        proc.terminate(); proc.wait(timeout=3); os.close(master)
        master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))
        proc = subprocess.Popen([lock_binary], stdin=slave, stdout=slave, stderr=slave,
                                env=dict(env, MINIMAL_TEST_PASSWORD_FILE=str(password_file),
                                         MINIMAL_TEST_BRIGHTNESS_FILE=str(brightness)))
        os.close(slave); buf.clear()
        expect('Enter PIN'); send(b'01234567\r'); expect('Modem [OFF]',timeout=8)
        send(b'7'); expect('Lock screen'); send(b'1'); expect('Change PIN'); expect('Timeout [5s]')
        send(b'4'); expect('5 seconds'); send(b'5'); expect('Timeout [OFF]')
        assert password_file.read_text().splitlines()[1]=='v1 1 1 1 0'
        assert b'01234567' not in transcript
        print(f'PASS: mocked cover endpoint polarity, backlight, PIN authentication and legacy password migration, retry delay, persistent settings, disabled triggers, timeout and device loss ({cols}x{rows}).')
    finally:
        if event_write >= 0: os.close(event_write)
        if lid_write >= 0: os.close(lid_write)
        proc.terminate()
        try: proc.wait(timeout=3)
        except subprocess.TimeoutExpired: proc.kill(); proc.wait()
        os.close(master)
