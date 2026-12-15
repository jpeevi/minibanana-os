#!/usr/bin/env python3
"""Run the real sharing helper against isolated command mocks, no network changes."""
import os
import pathlib
import subprocess
import sys
import tempfile

helper = os.path.abspath(sys.argv[1])
with tempfile.TemporaryDirectory() as td:
    root = pathlib.Path(td)
    binpath = root / 'bin'
    binpath.mkdir()
    (root / 'proc').mkdir()
    (root / 'forward').write_text('0\n')
    (root / 'upstream').write_text('wlan0\n')
    (root / 'caps').write_text('yes\n')
    mock = binpath / 'mock'
    mock.write_text(r'''#!/bin/sh
set -eu
b=${0##*/}; r=$MOCK_ROOT
printf '%s %s\n' "$b" "$*" >> "$r/log"
case "$b:$*" in
'ip:-4 route get 1.1.1.1') printf '1.1.1.1 via 10.0.0.1 dev %s src 10.0.0.2\n' "$(cat "$r/upstream")";;
'ip:-4 route show match '*) echo 'default via 10.0.0.1 dev wlan0';;
'ip:-4 route show root '*) :;;
'ip:-4 -o addr show dev usb0') echo '2: usb0 inet 172.16.42.1/16 scope global usb0';;
'ip:-4 -o addr show dev wlan0') echo '3: wlan0 inet 192.168.50.1/24 scope global wlan0';;
'ip:link show dev wlanap0') exit 1;;
'iw:list') echo 'Supported interface modes:'; echo '   * managed'; echo '   * AP'; echo 'valid interface combinations:'; if grep -q yes "$r/caps"; then echo '   * #{ managed } <= 1, #{ AP } <= 1,'; echo '     total <= 2, #channels <= 1'; else echo '   * #{ managed, AP } <= 1, total <= 1'; fi;;
'iw:dev wlan0 link') echo 'freq: 2437';;
'iw:dev wlan0 info'|'iw:dev wlanap0 info') echo 'type AP';;
'iw:dev '*) :;;
'nft:list table inet minimal_sharing') test -f "$r/nft";;
'nft:-f -') cat > "$r/rules"; touch "$r/nft";;
'nft:delete table inet minimal_sharing') rm "$r/nft";;
'nmcli:-g GENERAL.CON-UUID device show wlan0') echo 'previous-uuid';;
'nmcli:'*) :;;
'hostapd:'*) test "${FAIL:-}" != hostapd; cp "$4" "$r/hostapd-copy";;
'dnsmasq:'*) test "${FAIL:-}" != dnsmasq;;
'pidof:unudhcpd') exit 1;;
'ip:'*) :;;
*) exit 1;;
esac
''')
    mock.chmod(0o755)
    for name in ['ip','iw','nft','nmcli','hostapd','dnsmasq','pidof']:
        (binpath/name).symlink_to(mock)
    state = root/'state'
    env = dict(os.environ, PATH=str(binpath)+':'+os.environ['PATH'], MOCK_ROOT=td,
               MINIMAL_SHARING_RUN=str(state), MINIMAL_SHARING_FORWARD=str(root/'forward'), MINIMAL_SHARING_PROC=str(root/'proc'))
    def run(*args, password='', fail='', expected=0):
        result = subprocess.run([helper,*args], input=password, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(env,FAIL=fail), timeout=10)
        assert (result.returncode==0)==(expected==0), (args,result.returncode,result.stdout)
        return result.stdout
    def off():
        assert 'Sharing OFF' in run('off')
        assert (root/'forward').read_text()=='0\n'
        assert not (root/'nft').exists()
        assert not (state/'mode').exists()
    assert 'Sharing OFF' in run('status')
    assert 'mobile data' in run('mobile','Test',password='abcdefgh\n',expected=1)
    (root/'caps').write_text('no\n')
    assert 'concurrent' in run('repeater','Test',password='abcdefgh\n',expected=1)
    assert not (state/'mode').exists()
    (root/'caps').write_text('yes\n')
    assert 'Password' in run('repeater','Test',password='short\n',expected=1)
    assert 'started' in run('repeater','Test',password='abcdefgh\n')
    assert (root/'forward').read_text()=='1\n'
    assert 'channel=6' in (root/'hostapd-copy').read_text()
    assert 'ssid2=54657374' in (root/'hostapd-copy').read_text()
    assert 'abcdefgh' not in (root/'log').read_text()
    assert not (state/'hostapd.conf').exists()
    assert 'Stop current sharing' in run('usb',expected=1)
    assert 'PARTIAL' in run('status') # fake daemons do not have real PIDs
    assert 'policy drop' in (root/'rules').read_text()
    off()
    assert 'iw dev wlanap0 del' in (root/'log').read_text()
    assert 'DHCP/DNS start failed' in run('repeater','Test',password='abcdefgh\n',fail='dnsmasq',expected=1)
    assert not (state/'mode').exists() and not (root/'nft').exists()
    assert 'started' in run('usb')
    rules=(root/'rules').read_text()
    assert 'iifname "usb0" ip saddr 172.16.42.0/24 tcp dport 22 accept' in rules
    assert 'iifname "usb0" oifname "wlan0"' in rules
    assert '172.16.42.2,172.16.42.2,255.255.0.0,1h' in (root/'log').read_text()
    assert 'ip addr add 172.16.42' not in (root/'log').read_text()
    off()
    (root/'upstream').write_text('wwan0\n')
    assert 'started' in run('mobile','Test',password='abcdefgh\n')
    off()
    assert 'nmcli device set wlan0 managed yes' in (root/'log').read_text()
    assert 'connection up uuid previous-uuid' in (root/'log').read_text()
    assert 'WLAN AP start failed' in run('mobile','Test',password='abcdefgh\n',fail='hostapd',expected=1)
    assert not (state/'mode').exists() and not (root/'nft').exists()
    print('PASS: sharing controller: upstream guard, AP capability check, secure config, exclusive mode, USB address and SSH rule, forwarding/NAT rules, mobile restoration and failure rollback (mocked).')
