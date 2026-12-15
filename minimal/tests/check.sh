#!/bin/sh
# Host-only tests; never access phone, real modems, or actual networks.
set -eu
BASE=$(CDPATH='' cd -- "$(dirname -- "$0")/../.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
for script in "$BASE/rebuild-minimal.sh" "$BASE/scripts/build-minimal-container.sh" "$BASE/scripts/build-minimal-native.sh" "$BASE"/minimal/rootfs/usr/local/bin/* "$BASE"/minimal/rootfs/usr/local/sbin/* "$BASE"/minimal/rootfs/etc/init.d/*; do
    sh -n "$script"
done
${CC:-cc} -std=gnu11 -Os -Wall -Wextra -Werror "$BASE/minimal/src/keypad.c" -o "$TMP/keypad"
"$TMP/keypad" --self-test
mkdir -p "$TMP/bin" "$TMP/home"
export PATH="$TMP/bin:$PATH" HOME="$TMP/home" LOG="$TMP/commands" LC_ALL=C
cp "$BASE/minimal/rootfs/usr/local/bin/phone" "$TMP/bin/phone"
for name in wifi call calls answer hangup sms inbox network data signal contacts; do ln -s phone "$TMP/bin/$name"; done
cat > "$TMP/bin/mmcli" <<'MOCK'
#!/bin/sh
printf 'mmcli %s\n' "$*" >> "$LOG"
case "$*" in
  '-L') case ${MOCK_MODEM:-one} in
    none) echo 'No modems were found';;
    two) printf ' /org/freedesktop/ModemManager1/Modem/7 [QCOM] 0\n /org/freedesktop/ModemManager1/Modem/8 [QCOM] 0\n';;
    *) echo ' /org/freedesktop/ModemManager1/Modem/7 [QCOM] 0';;
  esac;;
  *--voice-create-call=*) echo 'Successfully created new call: /org/freedesktop/ModemManager1/Call/4';;
  *--messaging-create-sms=*) echo 'Successfully created new SMS: /org/freedesktop/ModemManager1/SMS/9';;
  '-o 4 --start') [ "${MOCK_CALL_FAIL:-0}" = 0 ];;
  *) :;;
esac
MOCK
cat > "$TMP/bin/nmcli" <<'MOCK'
#!/bin/sh
printf 'nmcli %s\n' "$*" >> "$LOG"
MOCK
cat > "$TMP/bin/amixer" <<'MOCK'
#!/bin/sh
cat >/dev/null
printf 'amixer %s\n' "$*" >> "$LOG"
MOCK
chmod +x "$TMP/bin/"*
phone help | grep -Fq 'wifi scan'
wifi connect 'Test SSID'
grep -Fxq 'nmcli --ask device wifi connect Test SSID ifname wlan0' "$LOG"
network select 40401
grep -Fxq 'mmcli -m 7 --3gpp-register-in-operator=40401 --timeout=120' "$LOG"
call +12345
grep -Fxq 'mmcli -o 4 --start' "$LOG"
if MOCK_CALL_FAIL=1 call +12345; then echo 'call error swallowed' >&2; exit 1; fi
grep -Fxq 'mmcli -m 7 --voice-delete-call=4' "$LOG"
printf 'Test message\n' | sms +12345
grep -Fxq 'mmcli -s 9 --send' "$LOG"
contacts add 'Test Name' +12345
contacts find Test | grep -Fq 'Test Name'
if MOCK_MODEM=none calls; then echo 'missing modem not rejected' >&2; exit 1; fi
if MOCK_MODEM=two calls; then echo 'ambiguous modem not rejected' >&2; exit 1; fi
if call '1,number=2'; then echo 'invalid number not rejected' >&2; exit 1; fi
if network select '12x'; then echo 'invalid operator not rejected' >&2; exit 1; fi
if data on 'bad,apn'; then echo 'invalid APN not rejected' >&2; exit 1; fi
printf 'PASS: shell syntax, native keypad compilation/self-test, mocked phone CLI and failure handling.\n'
