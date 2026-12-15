#!/bin/sh
# Host-only tests; never access phone, real modems, or actual networks.
set -eu
BASE=$(CDPATH='' cd -- "$(dirname -- "$0")/../.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
for script in "$BASE/rebuild-minibanana.sh" "$BASE/rebuild-minimal.sh" "$BASE/scripts/build-minimal-container.sh" "$BASE/scripts/build-minimal-native.sh" "$BASE"/minimal/rootfs/usr/local/bin/* "$BASE"/minimal/rootfs/usr/local/sbin/* "$BASE"/minimal/rootfs/etc/init.d/*; do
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
  *--set-primary-sim-slot=*|*--set-allowed-modes=*|*--3gpp-scan*) [ "${MOCK_NETWORK_FAIL:-0}" = 0 ];;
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
# Exercise the actual modem helper against isolated service and remoteproc mocks.
cp "$BASE/minimal/rootfs/usr/local/sbin/minimal-modem" "$TMP/bin/minimal-modem"
cp "$BASE/minimal/rootfs/usr/local/sbin/minimal-menu" "$TMP/bin/minimal-menu"
export MINIMAL_REMOTEPROC_ROOT="$TMP/remoteproc" MINIMAL_MODEM_LOCK="$TMP/modem.lock" MOCK_SERVICES="$TMP/services"
mkdir -p "$MINIMAL_REMOTEPROC_ROOT/remoteproc0" "$MINIMAL_REMOTEPROC_ROOT/remoteproc1" "$MOCK_SERVICES"
printf '4080000.remoteproc\n' > "$MINIMAL_REMOTEPROC_ROOT/remoteproc0/name"
printf 'a204000.remoteproc\n' > "$MINIMAL_REMOTEPROC_ROOT/remoteproc1/name"
printf 'offline\n' > "$MINIMAL_REMOTEPROC_ROOT/remoteproc0/state"
printf 'running\n' > "$MINIMAL_REMOTEPROC_ROOT/remoteproc1/state"
cat > "$TMP/bin/rc-service" <<'MOCK'
#!/bin/sh
case "$2" in
status) test -f "$MOCK_SERVICES/$1";;
start|stop)
    printf 'service %s %s\n' "$1" "$2" >> "$LOG"
    if [ "$1:$2" = "${MOCK_FAIL:-}" ]; then exit 1; fi
    if [ "$2" = start ]; then touch "$MOCK_SERVICES/$1"; else rm -f "$MOCK_SERVICES/$1"; fi
    if [ "$1" = rmtfs ]; then
        if [ "$2" = start ]; then echo running; else echo offline; fi > "$MINIMAL_REMOTEPROC_ROOT/remoteproc0/state"
    fi;;
*) exit 1;;
esac
MOCK
cat > "$TMP/bin/killall" <<'MOCK'
#!/bin/sh
printf 'mode %s\n' "$*" >> "$LOG"
MOCK
chmod +x "$TMP/bin/rc-service" "$TMP/bin/killall"
[ "$(minimal-modem status)" = OFF ]
: > "$LOG"
minimal-modem toggle
[ "$(minimal-modem status)" = ON ]
minimal-modem toggle
[ "$(minimal-modem status)" = OFF ]
cat > "$TMP/order" <<'ORDER'
service rmtfs start
service msm8909-modem-wwan-port start
service msm-modem-uim-selection start
service modemmanager start
service q6voiced start
service minimal-notify start
service minimal-notify stop
service q6voiced stop
service modemmanager stop
service msm-modem-uim-selection stop
service msm8909-modem-wwan-port stop
service rmtfs stop
ORDER
cmp "$LOG" "$TMP/order"
# New CLI dispatch, off-state guard and propagation of modem rejection.
: > "$LOG"
if phone sim select 1 || network mode 2g4g || network scan-list; then exit 1; fi
[ ! -s "$LOG" ]
minimal-modem on
phone sim select 2
grep -Fxq 'mmcli -m 7 --set-primary-sim-slot=2 --timeout=120' "$LOG"
network mode 2g4g
grep -Fxq 'mmcli -m 7 --set-allowed-modes=2g|4g' "$LOG"
network scan-list
grep -Fxq 'mmcli -m 7 --3gpp-scan -K --timeout=180' "$LOG"
if phone sim select 3 || MOCK_MODEM=two phone sim select 1 || MOCK_NETWORK_FAIL=1 phone sim select 2 || MOCK_NETWORK_FAIL=1 network mode 2g4g || MOCK_NETWORK_FAIL=1 network scan-list; then exit 1; fi
minimal-modem off
printf 'PASS: primary SIM selection, combined radio mode, scan dispatch, offline guard and failure propagation.\n'
[ "$(cat "$MINIMAL_REMOTEPROC_ROOT/remoteproc1/state")" = running ]
if MOCK_FAIL=modemmanager:start minimal-modem on; then echo 'Start failure swallowed' >&2; exit 1; fi
[ "$(minimal-modem status)" = OFF ]
minimal-modem on
if MOCK_FAIL=modemmanager:stop minimal-modem off; then echo 'Stop failure swallowed' >&2; exit 1; fi
[ "$(minimal-modem status)" = PARTIAL ]
[ -e "$MOCK_SERVICES/rmtfs" ]
minimal-modem off
mkdir "$MINIMAL_MODEM_LOCK"
if minimal-modem on; then echo 'Concurrent operation not rejected' >&2; exit 1; fi
rmdir "$MINIMAL_MODEM_LOCK"
# Menu navigation, offline cellular guard, contact editing, Wi-Fi and toggle.
: > "$LOG"
printf '1\n1\n\n0\n3\n2\nAlice Example\n12345\n\n0\n4\n1\n\n0\n5\n\n5\n\n' | minimal-menu > "$TMP/menu-output"
grep -Fq 'MiniBanana OS' "$TMP/menu-output"
grep -Fq '5. Modem [OFF]' "$TMP/menu-output"
grep -Fq '5. Modem [ON]' "$TMP/menu-output"
grep -Fq 'Turn modem on from main menu.' "$TMP/menu-output"
grep -Fxq 'nmcli device wifi list --rescan yes ifname wlan0' "$LOG"
grep -Fxq 'mode -USR2 minimal-keypad' "$LOG"
grep -Fxq 'mode -USR1 minimal-keypad' "$LOG"
contacts find 'Alice Example' | grep -Fq '12345'
[ "$(minimal-modem status)" = OFF ]
! grep -q '^mmcli ' "$LOG"
# Missing remoteproc is not silently reported as OFF.
mv "$MINIMAL_REMOTEPROC_ROOT/remoteproc0" "$TMP/removed-remoteproc"
[ "$(minimal-modem status)" = UNKNOWN ]
if minimal-modem toggle; then echo 'Unknown remoteproc accepted' >&2; exit 1; fi
# Run the builder's actual runlevel setup in an isolated fake rootfs.
ROOTFS="$TMP/rootfs"
export ROOTFS
mkdir -p "$ROOTFS/etc/init.d" "$ROOTFS/etc/runlevels/sysinit" "$ROOTFS/etc/runlevels/boot" "$ROOTFS/etc/runlevels/default" "$ROOTFS/etc/runlevels/hotplugged"
for svc in procfs sysfs devfs dmesg msm-firmware-loader udev udev-trigger udev-settle root fsck localmount seedrng bootmisc hostname loopback modules msm-firmware-loader-unpack sysctl tmpfs dbus networkmanager sshd minimal-keypad rmtfs msm8909-modem-wwan-port msm-modem-uim-selection modemmanager q6voiced minimal-notify; do
    touch "$ROOTFS/etc/init.d/$svc"; chmod +x "$ROOTFS/etc/init.d/$svc"
done
ln -s /etc/init.d/rmtfs "$ROOTFS/etc/runlevels/hotplugged/rmtfs"
ln -s /etc/init.d/modemmanager "$ROOTFS/etc/runlevels/hotplugged/modemmanager"
sed -n '/^enable() {/,/^}/p; /^enable sysinit /,/^# Keep SSH/p' "$BASE/scripts/build-minimal-container.sh" > "$TMP/runlevels.sh"
sh "$TMP/runlevels.sh"
for svc in dbus networkmanager sshd minimal-keypad; do
    [ "$(readlink "$ROOTFS/etc/runlevels/default/$svc")" = "/etc/init.d/$svc" ]
done
for svc in rmtfs msm8909-modem-wwan-port msm-modem-uim-selection modemmanager q6voiced minimal-notify; do
    [ -z "$(find "$ROOTFS/etc/runlevels" -name "$svc" -print)" ]
done
printf 'PASS: modem off-by-default runlevels, start/stop order, failures, lock, menu navigation, keypad modes and Wi-Fi command.\n'

# Exercise the actual builder identity fragment against base release layouts.
sed -n '/^# MiniBanana identity:/,/^# End MiniBanana identity/p' "$BASE/scripts/build-minimal-container.sh" > "$TMP/identity.sh"
for layout in regular relative absolute; do
    ROOTFS="$TMP/identity-$layout"; export ROOTFS
    mkdir -p "$ROOTFS/etc" "$ROOTFS/usr/lib"
    printf '%s\n' 'ID=alpine' 'VERSION_ID=3.24.0' 'NAME="Alpine Linux"' 'PRETTY_NAME="Alpine Linux"' > "$ROOTFS/usr/lib/os-release"
    case $layout in
      regular) cp "$ROOTFS/usr/lib/os-release" "$ROOTFS/etc/os-release" ;;
      relative) ln -s ../usr/lib/os-release "$ROOTFS/etc/os-release" ;;
      absolute) ln -s /usr/lib/os-release "$ROOTFS/etc/os-release" ;;
    esac
    sh "$TMP/identity.sh"
    [ ! -L "$ROOTFS/etc/os-release" ]
    grep -Fxq 'ID=alpine' "$ROOTFS/etc/os-release"
    grep -Fxq 'VERSION_ID=3.24.0' "$ROOTFS/etc/os-release"
    grep -Fxq 'NAME="MiniBanana OS"' "$ROOTFS/etc/os-release"
    grep -Fxq 'PRETTY_NAME="MiniBanana OS"' "$ROOTFS/etc/os-release"
    grep -Fxq 'NAME="Alpine Linux"' "$ROOTFS/usr/lib/os-release"
    grep -Fxq 'minibanana' "$ROOTFS/etc/hostname"
    grep -Fxq '127.0.0.1 localhost minibanana' "$ROOTFS/etc/hosts"
    grep -Fxq 'MiniBanana OS' "$ROOTFS/etc/issue"
done
printf 'PASS: MiniBanana identity and unchanged base release ID/version.\n'

# Test compact font parsing and restoration without a real VT ioctl.
${CC:-cc} -std=gnu11 -Os -Wall -Wextra -Werror "$BASE/minimal/tests/font.c" -Wl,--wrap=ioctl,--wrap=isatty,--wrap=popen,--wrap=pclose -o "$TMP/font-test"
"$TMP/font-test"

# Exercise the new fullscreen terminal layer with an isolated PTY.
${CC:-cc} -std=gnu11 -Os -Wall -Wextra -Werror -static "$BASE/minimal/src/tui.c" -o "$TMP/tui"
python3 "$BASE/minimal/tests/tui.py" "$TMP/tui"

python3 "$BASE/minimal/tests/sharing.py" "$BASE/minimal/rootfs/usr/local/sbin/minimal-sharing"

# Isolate the actual reboot helper by replacing its fixed sysfs parameter path.
# All reboot/module commands are mocked; never reboot the host.
export MOCK_REBOOT_PARAM="$TMP/reboot-mode"
sed 's|^param=/sys/module/leds_msm8905_torch/parameters/next_reboot_mode$|param="$MOCK_REBOOT_PARAM"|' "$BASE/minimal/rootfs/usr/local/sbin/minimal-reboot" > "$TMP/test-reboot"
cat > "$TMP/bin/modprobe" <<'MOCK'
#!/bin/sh
[ "$*" = leds-msm8905-torch ] || exit 1
[ "${MOCK_LOAD_FAIL:-0}" = 0 ] || exit 1
touch "$MOCK_REBOOT_PARAM"
MOCK
cat > "$TMP/bin/reboot" <<'MOCK'
#!/bin/sh
[ "$(cat "$MOCK_REBOOT_PARAM")" = bootloader ] || exit 1
printf 'reboot requested\n' >> "$LOG"
[ "${MOCK_REBOOT_FAIL:-0}" = 0 ]
MOCK
chmod +x "$TMP/bin/modprobe" "$TMP/bin/reboot"
: > "$LOG"
if sh "$TMP/test-reboot" recovery; then exit 1; fi
if MOCK_LOAD_FAIL=1 sh "$TMP/test-reboot" fastboot; then exit 1; fi
[ ! -s "$LOG" ]
sh "$TMP/test-reboot" fastboot
[ "$(cat "$MOCK_REBOOT_PARAM")" = bootloader ]
if MOCK_REBOOT_FAIL=1 sh "$TMP/test-reboot" fastboot; then exit 1; fi
[ -z "$(cat "$MOCK_REBOOT_PARAM")" ]
printf 'PASS: reboot-mode driver loading, unsupported mode refusal, bootloader request and failed reboot cleanup.\n'
