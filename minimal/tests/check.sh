#!/bin/sh
# Host-only tests; never access phone, real modems, or actual networks.
set -eu
BASE=$(CDPATH='' cd -- "$(dirname -- "$0")/../.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
for script in "$BASE/rebuild-minibanana.sh" "$BASE/rebuild-minimal.sh" "$BASE/scripts/build-minimal-container.sh" "$BASE/scripts/build-minimal-native.sh" "$BASE"/minimal/rootfs/usr/local/bin/* "$BASE"/minimal/rootfs/usr/local/sbin/* "$BASE"/minimal/rootfs/etc/init.d/*; do
    sh -n "$script"
done
# Exercise the actual rootfs overlay copy/audit functions without apk/chroot.
# Dirty host modes (and, when run as root, host UID/GID) must not leak into
# the image. Existing package metadata and unrelated symlinks must survive.
sed -n '/^copy_root_tree() {/,/^}/p; /^audit_root_overlay() {/,/^}/p' \
    "$BASE/scripts/build-minimal-container.sh" > "$TMP/root-overlay.sh"
(
    set -eu
    . "$TMP/root-overlay.sh"
    umask 022
    REPO="$TMP/overlay-source"
    OVERLAY="$REPO/overlay/rootfs"
    ROOTFS="$TMP/overlay-target"
    mkdir -p "$REPO/minimal" "$OVERLAY/usr/share/alsa" "$ROOTFS/etc/init.d" \
        "$ROOTFS/usr/share/alsa/ucm2" "$ROOTFS/usr/libexec/rc/sh" "$ROOTFS/root/.ssh" "$ROOTFS/etc/ssh"
    cp -R "$BASE/minimal/rootfs" "$REPO/minimal/"
    cp -R "$BASE/overlay/rootfs/usr/share/alsa/ucm2" "$OVERLAY/usr/share/alsa/"
    chmod -R g+w "$REPO"
    if [ "$(id -u)" -eq 0 ]; then chown -R 1000:1000 "$REPO"; fi
    chmod 750 "$ROOTFS/etc/init.d"
    touch "$ROOTFS/usr/share/alsa/ucm2/package-only.conf"
    chmod 640 "$ROOTFS/usr/share/alsa/ucm2/package-only.conf"
    ln -s package-only.conf "$ROOTFS/usr/share/alsa/ucm2/package-link.conf"
    # Overwrite a destination symlink without writing through it.
    touch "$TMP/overlay-sentinel"
    ln -s "$TMP/overlay-sentinel" "$ROOTFS/etc/init.d/minimal-keypad"
    # Include a source link to test link ownership and exact target retention.
    ln -s phone "$REPO/minimal/rootfs/usr/local/bin/fixture-link"
    (umask 077; copy_root_tree "$REPO/minimal/rootfs" "$ROOTFS")
    (umask 077; copy_root_tree "$OVERLAY/usr/share/alsa/ucm2" "$ROOTFS/usr/share/alsa/ucm2")
    [ "$(stat -c '%u:%g:%a' "$ROOTFS/usr/local")" = "$(id -u):$(id -g):755" ]
    [ "$(stat -c %a "$ROOTFS/etc/init.d")" = 750 ]
    [ "$(stat -c %a "$ROOTFS/usr/share/alsa/ucm2/package-only.conf")" = 640 ]
    [ "$(readlink "$ROOTFS/usr/share/alsa/ucm2/package-link.conf")" = package-only.conf ]
    [ ! -s "$TMP/overlay-sentinel" ] && [ ! -L "$ROOTFS/etc/init.d/minimal-keypad" ]
    [ "$(stat -c %a "$ROOTFS/usr/local/bin/phone")" = 755 ]
    [ "$(stat -c %a "$ROOTFS/usr/share/alsa/ucm2/msm8916/HiFi.conf")" = 644 ]
    [ "$(readlink "$ROOTFS/usr/local/bin/fixture-link")" = phone ]
    for name in wifi call calls answer hangup sms inbox network data signal battery contacts help; do
        ln -s phone "$ROOTFS/usr/local/bin/$name"
    done
    touch "$ROOTFS/usr/local/sbin/minimal-keypad" "$ROOTFS/usr/local/sbin/minimal-tui" \
        "$ROOTFS/usr/libexec/rc/sh/functions.sh" "$ROOTFS/root/.ssh/authorized_keys" "$ROOTFS/etc/ssh/sshd_config"
    chmod 600 "$ROOTFS/root/.ssh/authorized_keys"
    ln -s /usr/libexec/rc/sh/functions.sh "$ROOTFS/etc/init.d/functions.sh"
    audit_root_overlay
    chmod 775 "$ROOTFS/usr/local"
    if audit_root_overlay; then echo 'Unsafe directory mode accepted' >&2; exit 1; fi
    if copy_root_tree "$REPO/minimal/rootfs" "$ROOTFS"; then echo 'Unsafe destination directory accepted' >&2; exit 1; fi
    chmod 755 "$ROOTFS/usr/local"
    if [ "$(id -u)" -eq 0 ]; then
        chown 1000:1000 "$ROOTFS/etc"
        if audit_root_overlay; then echo 'Host-owned /etc accepted' >&2; exit 1; fi
        chown 0:0 "$ROOTFS/etc"
        if command -v mke2fs >/dev/null && command -v debugfs >/dev/null; then
            truncate -s 16M "$TMP/overlay.ext4"
            mke2fs -q -F -t ext4 -d "$ROOTFS" "$TMP/overlay.ext4"
            audit_root_overlay "$TMP/overlay.ext4"
            debugfs -w -R 'set_inode_field /usr/local uid 1000' "$TMP/overlay.ext4" >/dev/null 2>&1
            if audit_root_overlay "$TMP/overlay.ext4"; then echo 'Unsafe image owner accepted' >&2; exit 1; fi
        else
            echo 'SKIP: image metadata fixture requires mke2fs and debugfs'
        fi
    else
        echo 'SKIP: changed-UID and ext4 image fixture checks require root'
    fi
    echo 'PASS: overlay copy, package metadata preservation and unsafe metadata rejection.'
)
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
  '-L'|'-L --timeout=3')
    if [ "${MOCK_QUERY_HANG:-0}" = 1 ]; then exec /bin/sleep 60; fi
    case ${MOCK_MODEM:-one} in
    error) exit 1;;
    late) if [ ! -f "$MOCK_READY_MARK" ]; then touch "$MOCK_READY_MARK"; echo 'No modems were found'; else echo ' /org/freedesktop/ModemManager1/Modem/7 [QCOM] 0'; fi;;
    none) echo 'No modems were found';;
    two) printf ' /org/freedesktop/ModemManager1/Modem/7 [QCOM] 0\n /org/freedesktop/ModemManager1/Modem/8 [QCOM] 0\n';;
    *) echo ' /org/freedesktop/ModemManager1/Modem/7 [QCOM] 0';;
  esac;;
  '-m 7 -K --timeout=3')
    [ "${MOCK_DETAIL_FAIL:-0}" = 0 ] || exit 1
    printf 'modem.generic.state : %s\n' "${MOCK_MM_STATE:-disabled}";;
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
    if [ "$2" = stop ] && [ "${MOCK_VERIFY_LOCK:-0}" = 1 ]; then [ -d "$MINIMAL_MODEM_LOCK" ] || exit 1; fi
    if [ "$2" = start ]; then touch "$MOCK_SERVICES/$1"; else rm -f "$MOCK_SERVICES/$1"; fi
    if [ "$1" = rmtfs ]; then
        if [ "$2" = start ]; then echo running; else echo offline; fi > "$MINIMAL_REMOTEPROC_ROOT/remoteproc0/state"
    fi
    if [ "$1:$2" = modemmanager:start ] && [ -n "${MOCK_INTERRUPT:-}" ]; then kill -s "$MOCK_INTERRUPT" "$PPID"; fi;;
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
grep '^service ' "$LOG" > "$TMP/actual-order"
cmp "$TMP/actual-order" "$TMP/order"
grep -Fxq 'mmcli -L --timeout=3' "$LOG"
grep -Fxq 'mmcli -m 7 -K --timeout=3' "$LOG"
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
# Accelerate readiness retries; the actual query timeout is also exercised.
cat > "$TMP/bin/sleep" <<'MOCK'
#!/bin/sh
exit 0
MOCK
chmod +x "$TMP/bin/sleep"
export MOCK_READY_MARK="$TMP/modem-ready"
: > "$LOG"
MOCK_MODEM=late minimal-modem on
[ "$(grep -Fxc 'mmcli -L --timeout=3' "$LOG")" -eq 2 ]
[ "$(minimal-modem status)" = ON ]
[ "$(MOCK_MM_STATE=locked minimal-modem status)" = ON ]
[ "$(MOCK_MODEM=none minimal-modem status)" = PARTIAL ]
[ "$(MOCK_MODEM=two minimal-modem status)" = PARTIAL ]
[ "$(MOCK_MM_STATE=failed minimal-modem status)" = PARTIAL ]
[ "$(MOCK_MM_STATE=initializing minimal-modem status)" = PARTIAL ]
[ "$(MOCK_DETAIL_FAIL=1 minimal-modem status)" = PARTIAL ]
[ "$(MOCK_QUERY_HANG=1 minimal-modem status)" = PARTIAL ]
minimal-modem off
for condition in none two error; do
    : > "$LOG"
    if MOCK_MODEM="$condition" MOCK_VERIFY_LOCK=1 minimal-modem on > "$TMP/ready-output" 2>&1; then echo 'Unready modem accepted' >&2; exit 1; fi
    grep -Fq 'ModemManager readiness not verified' "$TMP/ready-output"
    grep -Fq 'Modem rollback verified: OFF' "$TMP/ready-output"
    [ "$(grep -Fxc 'mmcli -L --timeout=3' "$LOG")" -eq 10 ]
    [ "$(minimal-modem status)" = OFF ]
    [ ! -e "$MINIMAL_MODEM_LOCK" ]
done
if MOCK_DETAIL_FAIL=1 minimal-modem on > "$TMP/ready-output" 2>&1; then exit 1; fi
[ "$(minimal-modem status)" = OFF ]
if MOCK_MM_STATE=failed MOCK_FAIL=modemmanager:stop minimal-modem on > "$TMP/ready-output" 2>&1; then exit 1; fi
grep -Fq 'Modem rollback not verified' "$TMP/ready-output"
[ "$(minimal-modem status)" = PARTIAL ]
[ -e "$MOCK_SERVICES/rmtfs" ]
[ ! -e "$MINIMAL_MODEM_LOCK" ]
minimal-modem off
for sig in INT TERM HUP; do
    rc=0
    MOCK_INTERRUPT="$sig" MOCK_VERIFY_LOCK=1 minimal-modem on > "$TMP/interrupt-output" 2>&1 || rc=$?
    case "$sig" in INT) [ "$rc" -eq 130 ];; *) [ "$rc" -eq 143 ];; esac
    grep -Fq 'Modem rollback verified: OFF' "$TMP/interrupt-output"
    [ "$(minimal-modem status)" = OFF ]
    [ ! -e "$MINIMAL_MODEM_LOCK" ]
done
rm "$TMP/bin/sleep"
printf 'PASS: modem readiness retries, absent/ambiguous/unresponsive/failed modem, reverse rollback, rollback failure, INT/TERM/HUP and lock retention.\n'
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
# The fallback menu may query readiness while ON, but never cellular commands
# while OFF or registration/telephony merely to display readiness.
if grep '^mmcli ' "$LOG" | grep -vE '^mmcli (-L --timeout=3|-m 7 -K --timeout=3)$'; then exit 1; fi
: > "$LOG"
[ "$(minimal-modem status)" = OFF ]
[ ! -s "$LOG" ]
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

# Exercise the actual builder UIM configuration and upstream boot dispatch.
# Only the configuration loader and boot branch are executed; all hardware,
# USB and registration functions are replaced with isolated trace stubs.
ROOTFS="$TMP/uim-rootfs"; export ROOTFS
mkdir -p "$ROOTFS/etc/conf.d"
UIM_CONF="$ROOTFS/etc/conf.d/msm-modem-uim-selection"
UIM_HELPER="$BASE/overlay/rootfs/usr/libexec/msm-modem-uim-selection"
cp "$BASE/overlay/rootfs/etc/conf.d/msm-modem-uim-selection" "$UIM_CONF"
# Preserve existing preferences, including non-default values.
printf '%s\n' 'sim_wait_time=11' 'preferred_sim_slot=2' >> "$UIM_CONF"
cp "$UIM_CONF" "$TMP/uim-upstream.conf"
sed -n '/^# MiniBanana UIM startup:/,/^# End MiniBanana UIM startup\./p' "$BASE/scripts/build-minimal-container.sh" > "$TMP/uim-config.sh"
sh "$TMP/uim-config.sh"
# Use the real config loader and boot dispatch; no upstream helper functions
# that could access devices are included in this executable fixture.
sed -n '/^#!\//,/^QMICLI_MODEM=""$/p' "$UIM_HELPER" > "$TMP/uim-boot.sh"
cat >> "$TMP/uim-boot.sh" <<'MOCK'
modprobe() { printf 'module %s\n' "$*" >> "$UIM_TRACE"; }
cat() {
    [ "$*" = /sys/devices/soc0/machine ] || return 1
    printf '%s\n' MSM8905
}
is_cellular_blocked() { return 1; }
ensure_usb_network_gadget() { echo usb >> "$UIM_TRACE"; }
provision_slot() { printf 'provision %s wait=%s\n' "$*" "$SIM_WAIT_TIME" >> "$UIM_TRACE"; }
spawn_enable_and_register() { printf 'register %s\n' "$*" >> "$UIM_TRACE"; }
MOCK
sed -n '/^cmd="${1:-boot}"$/,/^  status)/{ /^  status)/d; p; }' "$UIM_HELPER" >> "$TMP/uim-boot.sh"
printf '%s\n' esac >> "$TMP/uim-boot.sh"
sh -n "$TMP/uim-boot.sh"
printf '%s\n' '#!/bin/sh' 'exit 0' > "$TMP/bin/systemd-notify"
chmod +x "$TMP/bin/systemd-notify"
# Negative control: unmodified upstream configuration retains both actions.
# Explicit zero values make the tests independent of the host environment.
export UIM_TRACE="$TMP/uim-trace"
BANANARCHY_UIM_CONF_FILE="$TMP/uim-upstream.conf" BANANARCHY_SKIP_BG_REGISTER=0 BANANARCHY_SKIP_USB_GADGET=0 sh "$TMP/uim-boot.sh" boot
printf '%s\n' 'module rpmsg_wwan_ctrl' usb 'provision 2 10 wait=11' 'register 2 0' > "$TMP/uim-expected"
cmp "$TMP/uim-expected" "$UIM_TRACE"
# Minimal image configuration must override inherited defaults, preserving
# SIM slot/wait settings and the foreground provisioning call.
: > "$UIM_TRACE"
BANANARCHY_UIM_CONF_FILE="$UIM_CONF" BANANARCHY_SKIP_BG_REGISTER=0 BANANARCHY_SKIP_USB_GADGET=0 sh "$TMP/uim-boot.sh" boot
printf '%s\n' 'module rpmsg_wwan_ctrl' 'provision 2 10 wait=11' > "$TMP/uim-expected"
cmp "$TMP/uim-expected" "$UIM_TRACE"
printf 'PASS: minimal UIM boot preserves foreground provisioning and skips detached registration and USB setup (mocked).\n'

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
python3 "$BASE/minimal/tests/apps.py"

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
