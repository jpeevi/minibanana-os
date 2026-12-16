#!/bin/sh
# Uses the upstream cross-architecture apk/mkinitfs and partition layout.
set -eu
# Rootfs creation must not depend on the invoking host user or umask.
umask 022
[ "$(id -u):$(id -g)" = 0:0 ] || { echo "Root builder required" >&2; exit 1; }
REPO=/bananarchy
ROOTFS=/rootfs
OVERLAY="$REPO/overlay/rootfs"
KVER=6.12.1-msm8916
KERNEL="$REPO/prebuilt/kernel-$KVER"
DEV="$REPO/devices/nokia-argon"
DTB=qcom-msm8905-nokia-argon.dtb
PAIR=${MINIBANANA_MSS_PAIR:-0}
case "$PAIR" in 0|1) ;; *) exit 1 ;; esac
if [ "$PAIR" = 1 ]; then
  [ -d /mss-payload/control ] && [ -d /mss-payload/experiment ] || exit 1
fi
ALPINE_MIRROR="${BANANARCHY_ALPINE_MIRROR:-https://dl-cdn.alpinelinux.org/alpine}"
PMOS_MIRROR="${BANANARCHY_PMOS_MIRROR:-https://mirror.nura.eco/postmarketos/v26.06}"
cat > /etc/apk/repositories <<REPOS
$PMOS_MIRROR
$ALPINE_MIRROR/edge/main
$ALPINE_MIRROR/edge/community
$ALPINE_MIRROR/edge/testing
REPOS
cp "$REPO"/keys/*.rsa.pub /etc/apk/keys/
apk add --no-cache busybox-static kmod postmarketos-mkinitfs boot-deploy \
  mkbootimg devicepkg-utils e2fsprogs e2fsprogs-extra util-linux sfdisk \
  coreutils glib android-tools zstd openssl python3 >/dev/null
if [ "$PAIR" = 1 ]; then
  for tool in debugfs modprobe depmod; do
    command -v "$tool" >/dev/null || { echo "Missing chroot tool: $tool" >&2; exit 1; }
  done
fi
mkdir -p "$ROOTFS/etc/apk/keys" "$ROOTFS/lib/apk/db" "$ROOTFS/var/cache/apk"
cp /etc/apk/repositories "$ROOTFS/etc/apk/repositories"
cp "$REPO"/keys/*.rsa.pub "$ROOTFS/etc/apk/keys/"
PKGS=$(awk 'NF && $1 !~ /^#/ {print $1}' "$REPO/scripts/rootfs-packages-minimal.txt")
# Intentional splitting of one-package-per-line manifest, just as upstream.
apk --root "$ROOTFS" --arch armv7 add --initdb --no-scripts $PKGS
# The host launcher may have created this private staging directory as 0700.
chmod 0755 "$ROOTFS"

# Merge project-owned trees without importing checkout directory metadata.
# Existing package directories are never chowned or chmodded. Refuse unsafe
# directory metadata or type conflicts instead of following destination links.
copy_root_tree() {
  python3 - "$1" "$2" <<'PYTREE'
from pathlib import Path
import os, shutil, stat, sys
source, target = map(Path, sys.argv[1:])
owner = (os.geteuid(), os.getegid())
def require(ok, msg):
    if not ok: raise SystemExit('ERROR: overlay: ' + msg)
def merge(src, dst):
    info = src.lstat()
    mode = info.st_mode
    try: old = dst.lstat()
    except FileNotFoundError: old = None
    if stat.S_ISDIR(mode):
        if old is None:
            dst.mkdir(mode=0o755)
            dst.chmod(0o755)
            old = dst.lstat()
        require(stat.S_ISDIR(old.st_mode) and (old.st_uid, old.st_gid) == owner
                and not old.st_mode & 0o022, 'unsafe destination directory: ' + str(dst))
        for child in sorted(src.iterdir()): merge(child, dst / child.name)
    else:
        require(stat.S_ISREG(mode) or stat.S_ISLNK(mode), 'unsupported source: ' + str(src))
        if old is not None:
            require(stat.S_ISREG(old.st_mode) or stat.S_ISLNK(old.st_mode), 'type conflict: ' + str(dst))
            dst.unlink()
        if stat.S_ISLNK(mode):
            dst.symlink_to(os.readlink(src))
        else:
            shutil.copyfile(src, dst)
            dst.chmod(stat.S_IMODE(mode) & 0o755)
            os.utime(dst, ns=(info.st_atime_ns, info.st_mtime_ns))
        # The source owner is intentionally never copied.
        new = dst.lstat()
        require((new.st_uid, new.st_gid) == owner, 'unexpected destination owner: ' + str(dst))
merge(source, target)
PYTREE
}

# Audit the overlay paths and their privileged parents, both in the staging
# tree and in the actual ext4 image. Do not change unrelated package metadata.
audit_root_overlay() {
  python3 - "$ROOTFS" "$REPO/minimal/rootfs" "$OVERLAY/usr/share/alsa/ucm2" "${1:-}" <<'PYAUDIT'
from pathlib import Path
import os, re, stat, subprocess, sys
root, minimal, ucm = map(Path, sys.argv[1:4]); image = sys.argv[4]
owner = (os.geteuid(), os.getegid())
paths = {}
def require(ok, msg):
    if not ok: raise SystemExit('ERROR: rootfs ownership audit: ' + msg)
def add(path, kind, link=None):
    paths[path] = (kind, link)
    for parent in path.parents:
        paths.setdefault(parent, ('directory', None))
def collect(src, prefix):
    for entry in src.iterdir():
        rel = prefix / entry.name; mode = entry.lstat().st_mode
        if stat.S_ISDIR(mode):
            add(rel, 'directory'); collect(entry, rel)
        elif stat.S_ISLNK(mode): add(rel, 'symlink', os.readlink(entry))
        else:
            require(stat.S_ISREG(mode), 'unsupported overlay entry: ' + str(entry))
            add(rel, 'regular')
collect(minimal, Path('/'))
add(Path('/usr/share/alsa/ucm2'), 'directory')
collect(ucm, Path('/usr/share/alsa/ucm2'))
for name in 'wifi call calls answer hangup sms inbox network data signal battery contacts help'.split():
    add(Path('/usr/local/bin') / name, 'symlink', 'phone')
for name in ('minimal-keypad', 'minimal-tui'):
    add(Path('/usr/local/sbin') / name, 'regular')
add(Path('/etc/init.d/functions.sh'), 'symlink', '/usr/libexec/rc/sh/functions.sh')
add(Path('/usr/libexec/rc/sh/functions.sh'), 'regular')
add(Path('/root/.ssh/authorized_keys'), 'regular')
add(Path('/etc/ssh/sshd_config'), 'regular')
for path, (kind, link) in sorted(paths.items(), key=lambda row: (len(row[0].parts), str(row[0]))):
    actual = root / str(path).lstrip('/')
    info = actual.lstat()
    actual_kind = 'directory' if stat.S_ISDIR(info.st_mode) else 'symlink' if stat.S_ISLNK(info.st_mode) else 'regular' if stat.S_ISREG(info.st_mode) else 'other'
    mode = stat.S_IMODE(info.st_mode)
    require(actual_kind == kind and (info.st_uid, info.st_gid) == owner, str(path) + ': wrong type or owner')
    require(kind == 'symlink' or not mode & 0o022, str(path) + ': group/other writable')
    require(link is None or os.readlink(actual) == link, str(path) + ': link target mismatch')
    if path == Path('/'):
        require(mode == 0o755, '/: expected 0755')
    if path == Path('/root/.ssh/authorized_keys'):
        require(mode == 0o600, str(path) + ': expected 0600')
    if image:
        result = subprocess.run(['debugfs', '-R', 'stat ' + str(path), image],
                                text=True, capture_output=True, check=True).stdout
        metadata = re.search(r'Type:\s+(\w+)\s+Mode:\s+([0-7]+)', result)
        ids = re.search(r'User:\s+(\d+)\s+Group:\s+(\d+)', result)
        require(metadata is not None and ids is not None, str(path) + ': missing image inode metadata')
        require(metadata.group(1) == kind and int(metadata.group(2), 8) == mode
                and tuple(map(int, ids.groups())) == owner, str(path) + ': image inode metadata differs')
        if link is not None:
            # These overlay links are short; debugfs reports their inline target.
            require('Fast link dest: "' + link + '"' in result, str(path) + ': image link target differs')
print(f'PASS: {len(paths)} root-owned overlay/privileged paths, safe permissions and symlinks' + (' in assembled root filesystem.' if image else ' in staging rootfs.'))
PYAUDIT
}

# No full UI overlay: install only the exact upstream boot and modem files.
copy_overlay() {
  for rel in "$@"; do
    mkdir -p "$ROOTFS/$(dirname "$rel")"
    cp -a "$OVERLAY/$rel" "$ROOTFS/$rel"
    chown 0:0 "$ROOTFS/$rel"
    chmod go-w "$ROOTFS/$rel"
  done
}
copy_overlay etc/inittab etc/fstab etc/conf.d/msm-modem-uim-selection \
  etc/conf.d/udev-settle etc/init.d/modemmanager \
  etc/init.d/msm8909-modem-wwan-port etc/init.d/msm-modem-uim-selection \
  usr/libexec/msm-modem-uim-selection usr/bin/bananarchy-dpm.sh \
  usr/share/dbus-1/system-services/org.freedesktop.ModemManager1.service \
  etc/NetworkManager/dispatcher.d/pre-up.d/10-bananarchy-dpm.sh \
  usr/lib/NetworkManager/system-connections/USB_Networking.nmconnection \
  usr/share/initramfs/init.sh usr/share/initramfs/init_functions.sh \
  etc/boot-deploy/hooks/10-initramfs-depmod.sh
install -Dm644 "$REPO/prebuilt/bananarchy-daemons/usr/lib/libmm-wds-bind.so" "$ROOTFS/usr/lib/libmm-wds-bind.so"
install -Dm644 "$OVERLAY/lib/firmware/qcom/a300_pm4.fw" "$ROOTFS/lib/firmware/qcom/a300_pm4.fw"
install -Dm644 "$OVERLAY/lib/firmware/qcom/a300_pfp.fw" "$ROOTFS/lib/firmware/qcom/a300_pfp.fw"
chmod 600 "$ROOTFS/usr/lib/NetworkManager/system-connections/USB_Networking.nmconnection"
chmod 755 "$ROOTFS/etc/NetworkManager/dispatcher.d/pre-up.d/10-bananarchy-dpm.sh"
mkdir -p "$ROOTFS/etc/NetworkManager/conf.d"
# Let NetworkManager manage Wi-Fi using its wpa_supplicant D-Bus backend.
# Preserve the USB profile and avoid global network changes.
cat > "$ROOTFS/etc/NetworkManager/conf.d/90-minimal.conf" <<'NMEOF'
[device-minimal-wifi]
match-device=type:wifi
managed=1
wifi.backend=wpa_supplicant
NMEOF
# Copy only the minimal terminal/phone layer, never the full GUI overlay.
copy_root_tree "$REPO/minimal/rootfs" "$ROOTFS"
install -m755 /minimal-keypad "$ROOTFS/usr/local/sbin/minimal-keypad"
install -m755 /minimal-tui "$ROOTFS/usr/local/sbin/minimal-tui"
for name in wifi call calls answer hangup sms inbox network data signal battery contacts help; do
  ln -sfn phone "$ROOTFS/usr/local/bin/$name"
done
# Keep local console separate from the key-only USB SSH policy.
sed -i 's|^tty1::respawn:.*|tty1::respawn:/sbin/getty -n -l /usr/local/sbin/minimal-console 38400 tty1|' "$ROOTFS/etc/inittab"
# Restore upstream voice daemon configuration and analog mixer definitions.
copy_overlay etc/conf.d/q6voiced usr/share/q6voiced/q6voiced.conf
mkdir -p "$ROOTFS/usr/share/alsa/ucm2"
copy_root_tree "$OVERLAY/usr/share/alsa/ucm2" "$ROOTFS/usr/share/alsa/ucm2"
# /run is tmpfs at boot. Make the mountpoint before the firmware service runs.
sed -i '/^start() {/a\  mkdir -p /run/msm-firmware-loader || return 1' "$ROOTFS/etc/init.d/msm-firmware-loader"
grep -Fq 'mkdir -p /run/msm-firmware-loader' "$ROOTFS/etc/init.d/msm-firmware-loader"
# Protect factory NV data exactly as in the verified minimal boot.
printf '\nrmtfs_avoid_writing="true"\n' >> "$ROOTFS/etc/conf.d/rmtfs"
# MiniBanana UIM startup: keep cellular and USB lifecycle ownership separate.
# The inherited helper sources this configuration itself. Preserve foreground
# provisioning, but never spawn its detached registration worker during boot.
cat >> "$ROOTFS/etc/conf.d/msm-modem-uim-selection" <<'UIMEOF'

# MiniBanana OS: minimal-modem owns cellular services; USB is independent.
export BANANARCHY_SKIP_BG_REGISTER=1
export BANANARCHY_SKIP_USB_GADGET=1
UIMEOF
# End MiniBanana UIM startup.
# Keep errors visible during modem bring-up.
printf '%s\n' 'modemmanager_opts="--log-level=INFO"' > "$ROOTFS/etc/conf.d/modemmanager"

# Production uses the unchanged upstream replacement set. Paired mode instead
# installs the full R5 module tree separately into each cloned base rootfs.
if [ "$PAIR" = 0 ]; then
# Match kernel image and replacement modules to the same upstream ABI.
MODROOT="$ROOTFS/lib/modules/$KVER/kernel"
[ -d "$MODROOT" ] || { echo "Kernel package ABI mismatch: expected $KVER" >&2; exit 1; }
install -Dm755 "$KERNEL/vmlinuz" "$ROOTFS/boot/vmlinuz"
install -Dm644 "$KERNEL/System.map" "$ROOTFS/boot/System.map"
install -Dm644 "$KERNEL/kernel-config" "$ROOTFS/boot/config"
# Preserve every upstream patched module, not just the modules expected to load.
# Modem/display bring-up must not silently fall back to a mismatched module.
install_modules() {
  src=$1 dest=$2
  mkdir -p "$MODROOT/$dest"
  for module in "$KERNEL/$src/"*.ko.zst; do
    name=${module##*/}
    rm -f "$MODROOT/$dest/${name%.zst}" "$MODROOT/$dest/${name%.zst}.gz" "$MODROOT/$dest/${name%.zst}.xz"
    install -m644 "$module" "$MODROOT/$dest/$name"
  done
}
# DRM contains three modules with different target directories; move exactly.
for spec in 'msm.ko.zst:drivers/gpu/drm/msm' 'drm_mipi_dbi.ko.zst:drivers/gpu/drm' 'panel-mipi-dbi.ko.zst:drivers/gpu/drm/tiny'; do
  name=${spec%%:*}; dest=${spec#*:}
  mkdir -p "$MODROOT/$dest"
  rm -f "$MODROOT/$dest/${name%.zst}" "$MODROOT/$dest/${name%.zst}.gz" "$MODROOT/$dest/${name%.zst}.xz"
  install -m644 "$KERNEL/drm/$name" "$MODROOT/$dest/$name"
done
install_modules power drivers/power/supply
install_modules mux drivers/mux
install_modules spi drivers/spi
install_modules netfilter net/netfilter
install_modules qcom sound/soc/qcom
install_modules qdsp6 sound/soc/qcom/qdsp6
install_modules codecs sound/soc/codecs
install_modules bluetooth drivers/bluetooth
install_modules leds drivers/leds
install_modules camera drivers/media/platform/qcom/camss
install_modules wcn36xx drivers/net/wireless/ath/wcn36xx
# Upstream stores this extra module at the kernel artifact directory root.
if [ -d "$MODROOT/drivers/input/misc" ]; then
  rm -f "$MODROOT/drivers/input/misc/pm8xxx-vibrator.ko" "$MODROOT/drivers/input/misc/pm8xxx-vibrator.ko.xz" "$MODROOT/drivers/input/misc/pm8xxx-vibrator.ko.gz"
  install -m644 "$KERNEL/pm8xxx-vibrator.ko.zst" "$MODROOT/drivers/input/misc/pm8xxx-vibrator.ko.zst"
fi
install -Dm644 "$KERNEL/dtbs/$DTB" "$ROOTFS/boot/$DTB"
install -Dm644 "$KERNEL/dtbs/$DTB" "$ROOTFS/boot/dtbs/$DTB"
fi
install -Dm644 "$DEV/deviceinfo" "$ROOTFS/etc/deviceinfo"
install -Dm644 "$DEV/deviceinfo" "$ROOTFS/usr/share/deviceinfo/device-nokia-argon"
ln -sfn device-nokia-argon "$ROOTFS/usr/share/deviceinfo/deviceinfo"
assign_boot_uuids() {
BOOT_UUID=$(cat /proc/sys/kernel/random/uuid)
ROOT_UUID=$(cat /proc/sys/kernel/random/uuid)
mkdir -p "$ROOTFS/usr/lib/kernel-cmdline.d"
printf 'pmos.boot_uuid=%s pmos.root_uuid=%s console=tty1 loglevel=3\n' "$BOOT_UUID" "$ROOT_UUID" > "$ROOTFS/usr/lib/kernel-cmdline.d/50-device-nokia-argon.conf"
sed -i "s/a1b2c3d4-8110-4000-8000-000000000001/$BOOT_UUID/g; s/a1b2c3d4-8110-4000-8000-000000000002/$ROOT_UUID/g" "$ROOTFS/etc/fstab"
}
if [ "$PAIR" = 0 ]; then assign_boot_uuids; fi
install -Dm644 "$DEV/nokia,argon-gc9305-v2-panel.bin" "$ROOTFS/lib/firmware/nokia,argon-gc9305-v2-panel.bin"
install -Dm644 "$DEV/00-nokia-argon-display.files" "$ROOTFS/usr/share/mkinitfs/files/00-nokia-argon-display.files"
MODULE_LIST=/usr/share/mkinitfs/modules/00-device-nokia-argon.modules
install -Dm644 "$DEV/modules-initfs" "$ROOTFS$MODULE_LIST"
printf '%s:%s\n' "$MODULE_LIST" /usr/lib/modules/initramfs.load > "$ROOTFS/usr/share/mkinitfs/files/00-device-nokia-argon-modules.files"
install -Dm644 "$REPO/devices/common-msm8909/70-nokia-argon-keypad.rules" "$ROOTFS/usr/lib/udev/rules.d/70-nokia-argon-keypad.rules"
printf '%s\n' af_packet ipv6 panel_mipi_dbi msm rpmsg_wwan_ctrl uinput > "$ROOTFS/etc/modules"

# apk --no-scripts skips BusyBox's link-install trigger. Use the target
# packages' own applet manifests, not upstream's reduced UI-overlay lists.
# This also avoids executing ARM binaries on the x86_64 builder.
for bb in busybox-extras busybox; do
  [ -f "$ROOTFS/bin/$bb" ] || { echo "Missing target binary: $bb" >&2; exit 1; }
  list="$ROOTFS/etc/busybox-paths.d/$bb"
  [ -s "$list" ] || { echo "Missing target applet manifest: $list" >&2; exit 1; }
  while IFS= read -r applet || [ -n "$applet" ]; do
    [ -n "$applet" ] || continue
    applet=/${applet#/}
    case "$applet" in
      /bin/*|/sbin/*|/usr/bin/*|/usr/sbin/*|/linuxrc) ;;
      *) echo "Unexpected applet path: $applet" >&2; exit 1 ;;
    esac
    case "${applet##*/}" in bash) continue ;; ''|.|..) exit 1 ;; esac
    case "${applet%/*}" in /bin|/sbin|/usr/bin|/usr/sbin|'') ;; *) exit 1 ;; esac
    mkdir -p "$ROOTFS${applet%/*}"
    [ -e "$ROOTFS$applet" ] || [ -L "$ROOTFS$applet" ] || ln -s "/bin/$bb" "$ROOTFS$applet"
  done < "$list"
done
# Check the actual commands missing from the on-device boot log.
for applet in dirname cut head awk readlink; do
  found=no
  for dest in bin sbin usr/bin usr/sbin; do
    if [ -L "$ROOTFS/$dest/$applet" ] || [ -x "$ROOTFS/$dest/$applet" ]; then
      found=yes; break
    fi
  done
  [ "$found" = yes ] || { echo "Missing required applet: $applet" >&2; exit 1; }
done
ln -sfn /bin/busybox "$ROOTFS/sbin/init"
ln -sfn /bin/busybox "$ROOTFS/bin/sh"
# No shared default password. Random unknown password leaves root usable for
# key-only SSH; a console password can be set after the first SSH login.
PW_HASH=$(openssl passwd -6 "$(openssl rand -hex 32)")
python3 - "$ROOTFS" "$PW_HASH" <<'PYEOF'
import pathlib, sys
root, pw = pathlib.Path(sys.argv[1]), sys.argv[2]
paths = {name: root / 'etc' / name for name in ('passwd', 'group', 'shadow')}
rows = {name: p.read_text().splitlines() for name, p in paths.items()}
for user, uid, gid, home in [('messagebus', 102, 103, '/dev/null'), ('polkitd', 105, 110, '/var/empty'), ('sshd', 74, 74, '/var/empty')]:
    if not any(r.split(':')[0] == user for r in rows['group']):
        used = {int(r.split(':')[2]) for r in rows['group']}
        while gid in used: gid += 1
        rows['group'].append(f'{user}:x:{gid}:')
    else:
        gid = next(int(r.split(':')[2]) for r in rows['group'] if r.split(':')[0] == user)
    if not any(r.split(':')[0] == user for r in rows['passwd']):
        used = {int(r.split(':')[2]) for r in rows['passwd']}
        while uid in used: uid += 1
        rows['passwd'].append(f'{user}:x:{uid}:{gid}:{user}:{home}:/sbin/nologin')
    if not any(r.split(':')[0] == user for r in rows['shadow']):
        rows['shadow'].append(f'{user}:!:::::::')
assert any(r.startswith('root:') for r in rows['shadow']), 'missing root account'
rows['shadow'] = ['root:' + pw + ':' + ':'.join(r.split(':')[2:]) if r.startswith('root:') else r for r in rows['shadow']]
for name, p in paths.items(): p.write_text('\n'.join(rows[name]) + '\n')
PYEOF
chown 0:42 "$ROOTFS/etc/shadow"
chmod 640 "$ROOTFS/etc/shadow"
mkdir -p "$ROOTFS/root/.ssh" "$ROOTFS/etc/ssh" "$ROOTFS/var/empty" "$ROOTFS/run/openrc" "$ROOTFS/dev/pts" "$ROOTFS/dev/shm" "$ROOTFS/var/lib/bananarchy"
chmod 700 "$ROOTFS/root" "$ROOTFS/root/.ssh"
install -m600 /minimal-key.pub "$ROOTFS/root/.ssh/authorized_keys"
# Default-deny root SSH outside the USB interface's local address; key only.
cat > "$ROOTFS/etc/ssh/sshd_config" <<'SSHEOF'
HostKey /etc/ssh/ssh_host_ed25519_key
PubkeyAuthentication yes
PasswordAuthentication no
KbdInteractiveAuthentication no
PermitRootLogin no
AllowUsers root
DisableForwarding yes
Match LocalAddress 172.16.42.1 Address 172.16.42.0/24
    PermitRootLogin prohibit-password
SSHEOF
# OpenRC's sshd generates a unique host key on first boot if missing.
# MiniBanana identity: preserve the base release ID and version.
release="$ROOTFS/etc/os-release"
if [ -L "$release" ]; then
  case "$(readlink "$release")" in
    ../usr/lib/os-release|/usr/lib/os-release) release="$ROOTFS/usr/lib/os-release" ;;
    *) echo 'Unexpected os-release link' >&2; exit 1 ;;
  esac
fi
[ -f "$release" ] && [ ! -L "$release" ] || { echo 'Missing base OS release' >&2; exit 1; }
awk '!/^(NAME|PRETTY_NAME)=/ {print} END {print "NAME=\"MiniBanana OS\""; print "PRETTY_NAME=\"MiniBanana OS\""}' "$release" > "$ROOTFS/etc/.minibanana-os-release"
chmod 644 "$ROOTFS/etc/.minibanana-os-release"
mv -f "$ROOTFS/etc/.minibanana-os-release" "$ROOTFS/etc/os-release"
printf '%s\n' minibanana > "$ROOTFS/etc/hostname"
cat > "$ROOTFS/etc/hosts" <<'HOSTSEOF'
127.0.0.1 localhost minibanana
::1 localhost
HOSTSEOF
printf '%s\n' 'MiniBanana OS' > "$ROOTFS/etc/issue"
# End MiniBanana identity
tr -d '-' < /proc/sys/kernel/random/uuid > "$ROOTFS/etc/machine-id"
mkdir -p "$ROOTFS/tmp" "$ROOTFS/var/tmp"
chmod 1777 "$ROOTFS/tmp" "$ROOTFS/var/tmp"
chmod 555 "$ROOTFS/var/empty"
: > "$ROOTFS/dev/null"
chmod 666 "$ROOTFS/dev/null"
if [ -e "$ROOTFS/sbin/losetup" ] && [ ! -e "$ROOTFS/usr/sbin/losetup" ]; then
  ln -sf /sbin/losetup "$ROOTFS/usr/sbin/losetup"
fi
if [ -e "$ROOTFS/usr/libexec/dbus-daemon-launch-helper" ]; then
  gid=$(awk -F: '$1 == "messagebus" {print $3}' "$ROOTFS/etc/group")
  chown "0:$gid" "$ROOTFS/usr/libexec/dbus-daemon-launch-helper"
  chmod 4750 "$ROOTFS/usr/libexec/dbus-daemon-launch-helper"
fi

# Clean runlevels: no display manager or graphical session.
for level in sysinit boot default shutdown; do
  mkdir -p "$ROOTFS/etc/runlevels/$level"
  find "$ROOTFS/etc/runlevels/$level" -mindepth 1 -maxdepth 1 -type l -delete
done
enable() {
  level=$1; shift
  for svc in "$@"; do
    [ -e "$ROOTFS/etc/init.d/$svc" ] || { echo "Required OpenRC service missing: $svc" >&2; exit 1; }
    ln -s "/etc/init.d/$svc" "$ROOTFS/etc/runlevels/$level/$svc"
  done
}
# Do not discard the OpenRC infrastructure when dropping the UI runlevels.
# Firmware loading needs sysfs/devfs; bootmisc and tmpfs need localmount,
# which in turn needs fsck/root. Seed entropy before first-boot SSH keygen.
enable sysinit procfs sysfs devfs dmesg msm-firmware-loader udev udev-trigger udev-settle
enable boot root fsck localmount seedrng bootmisc hostname loopback modules msm-firmware-loader-unpack sysctl tmpfs
enable default dbus networkmanager sshd minimal-keypad
# RMTFS owns modem remoteproc power via -s. Keep the entire cellular
# stack manual, including package-provided runlevel links elsewhere.
for svc in rmtfs msm8909-modem-wwan-port msm-modem-uim-selection modemmanager q6voiced minimal-notify; do
  [ -x "$ROOTFS/etc/init.d/$svc" ] || { echo "Missing manual service: $svc" >&2; exit 1; }
  find "$ROOTFS/etc/runlevels" -mindepth 2 -maxdepth 2 -type l -name "$svc" -delete
done
# Keep SSH independent of the potentially slow cellular setup, as before.
# OpenRC logs the boot/default runlevels after devfs is available. The log
# lives on the root filesystem so it can be inspected after a failed boot.
mkdir -p "$ROOTFS/var/log"
printf '%s\n' 'rc_parallel="YES"' 'rc_logger="YES"' 'rc_log_path="/var/log/rc.log"' >> "$ROOTFS/etc/rc.conf"
enable shutdown killprocs mount-ro savecache
# Fail before building images if required services are not in their runlevels.
for spec in sysinit:procfs sysinit:sysfs sysinit:devfs boot:root boot:fsck boot:localmount boot:seedrng boot:bootmisc boot:tmpfs default:sshd default:minimal-keypad default:networkmanager; do
  level=${spec%%:*}; svc=${spec#*:}
  [ "$(readlink "$ROOTFS/etc/runlevels/$level/$svc")" = "/etc/init.d/$svc" ] &&
    [ -x "$ROOTFS/etc/init.d/$svc" ] || { echo "Invalid OpenRC service: $spec" >&2; exit 1; }
done
# Catch missing dependencies before generating images.
for binary in /bin/busybox /usr/sbin/ModemManager /usr/bin/mmcli /usr/bin/qmicli /usr/sbin/sshd /usr/bin/nmcli /usr/bin/amixer /usr/bin/dbus-monitor /usr/local/bin/phone /usr/local/sbin/minimal-keypad /usr/local/sbin/minimal-tui /usr/local/sbin/minimal-menu /usr/local/sbin/minimal-modem /usr/local/sbin/minimal-sharing /usr/local/sbin/minimal-reboot; do
  [ -x "$ROOTFS$binary" ] || { echo "Missing runtime binary: $binary" >&2; exit 1; }
done
# Sharing dependencies and regular console font must survive the image build.
for binary in iw hostapd dnsmasq nft; do
  [ -x "$ROOTFS/usr/sbin/$binary" ] || [ -x "$ROOTFS/sbin/$binary" ] || [ -x "$ROOTFS/usr/bin/$binary" ] || { echo "Missing sharing tool: $binary" >&2; exit 1; }
done
[ -r "$ROOTFS/usr/share/consolefonts/ter-118n.psf.gz" ] || { echo 'Missing regular Terminus console font' >&2; exit 1; }
if [ ! -f "$ROOTFS/usr/lib/ModemManager/libmm-plugin-qcom-soc.so" ] && ! grep -qaF mm_builtin_plugins_load "$ROOTFS/usr/sbin/ModemManager"; then
  echo 'Missing Qualcomm SoC ModemManager plugin' >&2; exit 1
fi
audit_root_overlay
# Paired mode must replace every packaged kernel module, not overlay a subset.
install_pair_kernel() {
  payload=$1
  python3 - "$ROOTFS" "$payload" "$KVER" <<'PYMOD'
from pathlib import Path
import re, shutil, sys
root, payload = map(Path, sys.argv[1:3]); release=sys.argv[3]
def need(ok,msg):
    if not ok: raise SystemExit('ERROR: '+msg)
def norm(p):
    return re.sub(r'(?<=\.ko)\.(zst|xz|gz)$','',p.name).replace('-','_')
def mods(p):
    return [f for f in p.rglob('*') if norm(f).endswith('.ko') and (f.is_file() or f.is_symlink())]
# Resolve usr-merge paths without allowing a host-side escape.
base=(root/'lib/modules').resolve()
other=root/'usr/lib/modules'
need(not other.exists() or other.resolve()==base, 'Multiple independent packaged module trees')
need(base.is_relative_to(root.resolve()) and base.is_dir(), 'Missing packaged module directory')
need(set(p.name for p in base.iterdir())=={release}, 'Unexpected packaged kernel release(s)')
tree=base/release
need(tree.is_dir() and not tree.is_symlink(), 'Unexpected package module tree')
source=payload/'modules'
old=mods(tree); new=mods(source)
need(old and new, 'Empty package or replacement module inventory')
newnames=[norm(p) for p in new]
need(len(newnames)==len(set(newnames)), 'Ambiguous replacement module names')
builtin={norm(Path(l)) for l in (source/'modules.builtin').read_text().splitlines()}
missing=sorted({norm(p) for p in old}-set(newnames)-builtin)
need(not missing, 'Packaged module coverage missing: '+', '.join(missing))
print(f'PASS: all {len(old)} packaged module paths covered by replacement modules or built-ins; installing {len(new)} R5 modules.')
shutil.rmtree(tree)
shutil.copytree(source,tree)
# No old packaged kernel, DTB or initramfs can be selected by boot-deploy.
boot=root/'boot'
need(boot.is_dir() and not boot.is_symlink(), 'Unexpected /boot directory')
shutil.rmtree(boot); boot.mkdir(mode=0o755)
PYMOD
  install -Dm755 "$payload/vmlinuz" "$ROOTFS/boot/vmlinuz"
  install -Dm644 "$payload/System.map" "$ROOTFS/boot/System.map"
  install -Dm644 "$payload/kernel-config" "$ROOTFS/boot/config"
  install -Dm644 "$payload/$DTB" "$ROOTFS/boot/$DTB"
  install -Dm644 "$payload/$DTB" "$ROOTFS/boot/dtbs/$DTB"
  if ! depmod -a -e -F "$ROOTFS/boot/System.map" -b "$ROOTFS" "$KVER" > /tmp/mss-depmod.log 2>&1 || [ -s /tmp/mss-depmod.log ]; then
    cat /tmp/mss-depmod.log >&2; echo 'Paired rootfs depmod failed or reported diagnostics.' >&2; exit 1
  fi
  # Confirm the early boot and ordinary boot module names resolve in this root.
  for module in $(cat "$DEV/modules-initfs" "$ROOTFS/etc/modules"); do
    modprobe -n -d "$ROOTFS" -S "$KVER" "$module" || { echo "Missing required module: $module" >&2; exit 1; }
  done
}

# Check bytes in the initramfs, not just its name or vermagic. The existing
# hook regenerates the initramfs dependency index; validate its complete closure.
audit_pair_boot() {
  payload=$1
  python3 - "$ROOTFS" "$payload" "$KVER" "$DTB" "$DEV/modules-initfs" <<'PYBOOT'
from pathlib import Path
import gzip, lzma, re, struct, subprocess, sys
root,payload=map(Path,sys.argv[1:3]); release,dtb=sys.argv[3:5]
required=Path(sys.argv[5]).read_text().split()
def need(ok,msg):
    if not ok: raise SystemExit('ERROR: '+msg)
def canonical(name):
    return re.sub(r'(?<=\.ko)\.(zst|xz|gz)$','',name)
def norm(name): return Path(canonical(name)).name.replace('-','_')
def unpack(name,data):
    if name.endswith('.zst'): return subprocess.run(['zstd','-dc'],input=data,stdout=subprocess.PIPE,check=True).stdout
    if name.endswith('.xz'): return lzma.decompress(data)
    if name.endswith('.gz'): return gzip.decompress(data)
    return data
source=payload/'modules'
module_map={canonical(p.relative_to(source).as_posix()):p for p in source.rglob('*') if p.is_file() and canonical(p.name).endswith('.ko')}
# Boot generator must use precisely the full-build kernel and matching DTB.
boot=root/'boot'; z=(payload/'vmlinuz').read_bytes(); d=(payload/dtb).read_bytes()
need((boot/'vmlinuz').read_bytes()==z and (boot/dtb).read_bytes()==d and (boot/'dtbs'/dtb).read_bytes()==d,'Boot file mismatch')
need((boot/'System.map').read_bytes()==(payload/'System.map').read_bytes() and (boot/'config').read_bytes()==(payload/'kernel-config').read_bytes(),'Boot metadata mismatch')
archives=[boot/'initramfs']
if (boot/'initramfs-extra').is_file(): archives.append(boot/'initramfs-extra')
main=set()
for archive in archives:
    data=gzip.decompress(archive.read_bytes()); pos=0; files={}; trailer=False
    while pos+110<=len(data):
        h=data[pos:pos+110]; need(h[:6] in (b'070701',b'070702'),'Invalid initramfs cpio header')
        size=int(h[54:62],16); n=int(h[94:102],16); end=pos+110+n
        need(n>0 and end<=len(data) and data[end-1:end]==b'\0','Invalid cpio name')
        name=data[pos+110:end-1].decode(); name=name.removeprefix('./')
        start=(end+3)&~3; pos=(start+size+3)&~3
        need(start+size<=len(data),'Truncated cpio entry')
        if name=='TRAILER!!!': trailer=True; break
        need(not name.startswith('/') and '..' not in Path(name).parts and name not in files,'Invalid or duplicate cpio path: '+name)
        files[name]=data[start:start+size]
    need(trailer and not any(data[pos:]),'Invalid or trailing initramfs data')
    bases=['usr/lib/modules/'+release+'/', 'lib/modules/'+release+'/']
    found={}
    for name,raw in files.items():
        if not canonical(name).endswith('.ko'): continue
        prefix=next((p for p in bases if name.startswith(p)),None)
        need(prefix is not None,'Unexpected initramfs module release/path: '+name)
        key=canonical(name[len(prefix):]); p=module_map.get(key)
        need(p is not None and key not in found,'Unmatched or duplicate initramfs module: '+name)
        need(unpack(name,raw)==unpack(p.name,p.read_bytes()),'Initramfs module bytes differ: '+name)
        found[key]=name
    for prefix in bases:
        subset={name for name in found.values() if name.startswith(prefix)}
        if not subset: continue
        dep=files.get(prefix+'modules.dep',b''); need(dep,'Missing initramfs modules.dep')
        entries=set()
        for line in dep.decode().splitlines():
            left,right=line.split(':',1); name=prefix+left
            need(name in subset and name not in entries and all(prefix+x in subset for x in right.split()),'Incomplete initramfs dependency closure: '+line)
            entries.add(name)
        need(entries==subset,'Incomplete initramfs dependency inventory')
    if archive==archives[0]: main=set(norm(k) for k in found)
    print(f'PASS: {archive.name}: {len(found)} exact matching modules and dependency closure.')
builtin={norm(l) for l in (source/'modules.builtin').read_text().splitlines()}
need(all(norm(n+'.ko') in main|builtin for n in required),'Required early modules missing from main initramfs')
# Android legacy boot header v0: kernel payload must be zImage+Argon DTB,
# ramdisk must match the separately generated initramfs (or concatenated extra).
b=(boot/'boot.img').read_bytes()
need(b[:8]==b'ANDROID!' and len(b)>=2048,'Invalid Android boot image')
ks,_,rs,_,ss,_,_,page,version=struct.unpack_from('<9I',b,8)
need(page==2048 and version==0 and ss==0 and ks>0 and rs>0,'Unexpected boot header geometry')
k=b[page:page+ks]; offset=page+((ks+page-1)//page)*page; r=b[offset:offset+rs]
need(k==z+d,'Boot image does not contain exact zImage + Argon DTB')
ramdisks=[archives[0].read_bytes(),b''.join(a.read_bytes() for a in archives)]
need(r in ramdisks and len(r)==rs,'Boot image ramdisk differs from generated initramfs')
print('PASS: Android boot image kernel, DTB and ramdisk bytes verified.')
PYBOOT
}

finish_image() (
DEST=$1
payload=${2:-}
if [ -z "$payload" ]; then depmod -b "$ROOTFS" "$KVER"; fi

# Native x86_64 mkinitfs helper sequence from rebuild-image.sh.
rm -rf "$ROOTFS/tmp/hostbin"
mkdir -p "$ROOTFS/tmp/hostbin"
cp /bin/busybox.static "$ROOTFS/tmp/hostbin/busybox.static"
for app in $(/bin/busybox.static --list); do
  ln -sf /tmp/hostbin/busybox.static "$ROOTFS/tmp/hostbin/$app"
done
for bin in \
  /sbin/depmod \
  /usr/sbin/mkinitfs \
  /usr/bin/boot-deploy \
  /usr/bin/generate-kernel-cmdline \
  /usr/bin/mkbootimg \
  /usr/bin/mkbootimg-osm0sis \
  /usr/bin/zstd; do
  if [ -e "$bin" ]; then
    rm -f "$ROOTFS/tmp/hostbin/$(basename "$bin")"
    cp -L "$bin" "$ROOTFS/tmp/hostbin/"
  fi
done
rm -f "$ROOTFS/tmp/hostbin/df"
cat > "$ROOTFS/tmp/hostbin/df" <<EOF
#!/tmp/hostbin/sh
printf "Filesystem 1024-blocks Used Available Capacity Mounted on\n/dev/root 52428800 5242880 47185920 10%% /\n"
EOF
chmod +x "$ROOTFS/tmp/hostbin/df"
mkdir -p "$ROOTFS/proc/1/root"
cp /lib/ld-musl-x86_64.so.1 "$ROOTFS/lib/"
cp -a /usr/lib/libgcc_s.so* "$ROOTFS/tmp/hostbin/" 2>/dev/null || true
cp -aL /lib/libz.so* /usr/lib/libz.so* /usr/lib/libzstd.so* /usr/lib/liblzma.so* /lib/libcrypto.so* /usr/lib/libcrypto.so* "$ROOTFS/tmp/hostbin/" 2>/dev/null || true
ln -sf /tmp/hostbin/busybox.static "$ROOTFS/bin/sh"

chroot_rc=0
chroot "$ROOTFS" /tmp/hostbin/busybox.static sh -e -c "
  export PATH=/tmp/hostbin:/usr/sbin:/usr/bin:/sbin:/bin
  export LD_LIBRARY_PATH=/tmp/hostbin:/lib:/usr/lib
  /tmp/hostbin/mkinitfs
" || chroot_rc=$?

ln -sf /bin/busybox "$ROOTFS/bin/sh"
rm -rf "$ROOTFS/tmp/hostbin" "$ROOTFS/lib/ld-musl-x86_64.so.1" "$ROOTFS/proc/1"
if [ "$chroot_rc" -ne 0 ]; then
  exit "$chroot_rc"
fi
# Fail closed if the generated SD boot entry does not select this image's own
# partitions. Otherwise identical pmOS labels may select an internal ROM.
[ -s "$ROOTFS/boot/boot.img" ] && [ -s "$ROOTFS/boot/initramfs" ] && [ -s "$ROOTFS/boot/extlinux/extlinux.conf" ] || { echo 'Incomplete boot output' >&2; exit 1; }
for arg in "pmos.boot_uuid=$BOOT_UUID" "pmos.root_uuid=$ROOT_UUID"; do
  grep -Fq "$arg" "$ROOTFS/boot/extlinux/extlinux.conf" || { echo "Missing boot partition selector: $arg" >&2; exit 1; }
done
if [ -n "$payload" ]; then
  audit_pair_boot "$payload"
  [ "$(sha256sum "$ROOTFS/lib/apk/db/installed" | cut -d' ' -f1)" = "$BASE_PACKAGE_DIGEST" ] || { echo 'Shared package database changed.' >&2; exit 1; }
fi
rm -rf "$ROOTFS/var/cache/apk"
mkdir -p "$ROOTFS/var/cache/apk"
rm -f "$ROOTFS/var/log"/apk.log*
# Same MBR/ext2/ext4 layout and sizing policy as the original image builder.
BOOT_MB=256
ROOT_MB=$(( ($(du -sk "$ROOTFS" | awk '{print $1}') / 1024) * 125 / 100 + 160 ))
BOOT_IMG=/tmp/minimal-boot.ext2
ROOT_IMG=/tmp/minimal-root.ext4
truncate -s "${BOOT_MB}M" "$BOOT_IMG"
mke2fs -t ext2 -F -q -L pmOS_boot -U "$BOOT_UUID" -d "$ROOTFS/boot" "$BOOT_IMG"
mv "$ROOTFS/boot" /tmp/minimal-saved-boot
mkdir -p "$ROOTFS/boot"
truncate -s "${ROOT_MB}M" "$ROOT_IMG"
mke2fs -t ext4 -O ^metadata_csum -F -q -L pmOS_root -i 8192 -U "$ROOT_UUID" -d "$ROOTFS" "$ROOT_IMG"
e2fsck -fn "$BOOT_IMG"
e2fsck -fn "$ROOT_IMG"
audit_root_overlay "$ROOT_IMG"
STAGE=$(mktemp -d "$DEST/.minimal.XXXXXX")
trap 'rm -rf "$STAGE"' EXIT HUP INT TERM
RAW_IMG="$STAGE/minibanana-os-nokia-argon.img"
truncate -s "$((1 + BOOT_MB + ROOT_MB))M" "$RAW_IMG"
sfdisk --quiet "$RAW_IMG" <<SFEOF
label: dos
unit: sectors

start=2048, size=$((BOOT_MB * 2048)), type=83, bootable
start=$((2048 + BOOT_MB * 2048)), type=83
SFEOF
dd if="$BOOT_IMG" of="$RAW_IMG" bs=1M seek=1 conv=notrunc,sparse status=none
dd if="$ROOT_IMG" of="$RAW_IMG" bs=1M seek=$((1 + BOOT_MB)) conv=notrunc,sparse status=none
sfdisk --verify "$RAW_IMG"
cp /tmp/minimal-saved-boot/boot.img "$STAGE/boot-minibanana-os-nokia-argon.img"
chmod 600 "$STAGE/"*.img
chown "$HOST_UID:$HOST_GID" "$STAGE/"*.img
if [ -n "$payload" ]; then
  # Verify assembled partitions byte-for-byte and extract the actual rootfs
  # module tree and boot files from ext filesystems for an independent check.
  python3 - "$RAW_IMG" "$BOOT_IMG" "$ROOT_IMG" "$ROOTFS" "$payload" "$KVER" "$BOOT_UUID" "$ROOT_UUID" <<'PYIMAGE'
from pathlib import Path
import hashlib, re, struct, subprocess, sys, tempfile, uuid as uuidlib
raw,boot,root,tree,payload=map(Path,sys.argv[1:6]); release,bu,ru=sys.argv[6:]
def need(ok,msg):
    if not ok: raise SystemExit('ERROR: '+msg)
def digest(p):
    with p.open('rb') as f: return hashlib.file_digest(f,'sha256').digest()
def mod(p): return re.search(r'\.ko(?:\.(?:zst|xz|gz))?$',p.name) is not None
with raw.open('rb') as f:
    mbr=f.read(512); need(mbr[510:512]==b'\x55\xaa','Invalid MBR')
    parts=[struct.unpack_from('<B3xB3xII',mbr,446+i*16) for i in range(4)]
    need(parts[0][0]==128 and parts[1][0]==0 and parts[0][1]==parts[1][1]==0x83 and not any(mbr[478:510]),'Unexpected partition table')
    end=2048
    for part,image in zip(parts,[boot,root]):
        _,_,start,count=part; size=image.stat().st_size
        need(start==end and count*512==size,'Unexpected partition geometry')
        f.seek(start*512); h=hashlib.sha256(); remain=size
        while remain:
            data=f.read(min(remain,1024*1024)); need(data,'Truncated partition'); h.update(data); remain-=len(data)
        need(h.digest()==digest(image),'Assembled partition bytes differ'); end+=count
    need(raw.stat().st_size==end*512,'Unexpected image length')
for image,uuid in [(boot,bu),(root,ru)]:
    with image.open('rb') as f:
        f.seek(1024); superblock=f.read(120)
    need(len(superblock)==120 and superblock[56:58]==b'\x53\xef' and str(uuidlib.UUID(bytes=superblock[104:120]))==uuid,'Ext partition superblock/UUID mismatch')
with tempfile.TemporaryDirectory() as tmp:
    dest=Path(tmp); modroot=(tree/'lib/modules'/release).resolve().relative_to(tree.resolve())
    subprocess.run(['debugfs','-R',f'rdump /{modroot} {dest}',str(root)],check=True)
    extracted=dest/release
    expected={p.relative_to(payload/'modules').as_posix():digest(p) for p in (payload/'modules').rglob('*') if p.is_file() and mod(p)}
    actual={p.relative_to(extracted).as_posix():digest(p) for p in extracted.rglob('*') if p.is_file() and mod(p)}
    need(expected and actual==expected,'On-image module bytes or inventory mismatch')
    for name in ['vmlinuz','System.map','config','boot.img','initramfs','extlinux/extlinux.conf'] + (['initramfs-extra'] if Path('/tmp/minimal-saved-boot/initramfs-extra').is_file() else []):
        target=dest/Path(name).name
        subprocess.run(['debugfs','-R',f'dump /{name} {target}',str(boot)],check=True)
        need(digest(target)==digest(Path('/tmp/minimal-saved-boot')/name),'Boot filesystem file differs: '+name)
    target=dest/'fstab'
    subprocess.run(['debugfs','-R',f'dump /etc/fstab {target}',str(root)],check=True)
    rows=target.read_text().splitlines()
    need(any(l.split()[:2]==['UUID='+ru,'/'] for l in rows) and any(l.split()[:2]==['UUID='+bu,'/boot'] for l in rows),'Rootfs fstab UUID mismatch')
print(f'PASS: assembled MBR, ext filesystems, UUIDs and {len(expected)} exact on-image modules.')
PYIMAGE
  printf 'boot_uuid=%s\nroot_uuid=%s\n' "$BOOT_UUID" "$ROOT_UUID" > "$STAGE/partition-uuids.txt"
  (cd "$payload" && sha256sum vmlinuz System.map kernel-config "$DTB" installed-modules.sha256) > "$STAGE/kernel-payload.sha256"
  chown "$HOST_UID:$HOST_GID" "$STAGE/kernel-payload.sha256"
  mv "$STAGE/kernel-payload.sha256" "$DEST/"
  chown "$HOST_UID:$HOST_GID" "$STAGE/partition-uuids.txt"
  mv "$STAGE/partition-uuids.txt" "$DEST/"
fi
mv "$STAGE/"*.img "$DEST/"
ls -lh "$DEST/minibanana-os-nokia-argon.img" "$DEST/boot-minibanana-os-nokia-argon.img"
# The second paired build must not see old boot or filesystem staging files.
if [ -n "$payload" ]; then rm -rf /tmp/minimal-saved-boot "$BOOT_IMG" "$ROOT_IMG"; fi
)

if [ "$PAIR" = 0 ]; then
  finish_image /images
else
  # One package resolution and common base. Only kernel/module/boot integration
  # and UUIDs differ. Publish neither image until both have passed offline checks.
  pair_stage=$(mktemp -d /images/.mss-pair.XXXXXXXX)
  trap 'rm -rf "$pair_stage"' EXIT
  trap 'exit 129' HUP
  trap 'exit 130' INT
  trap 'exit 143' TERM
  BASE_PACKAGE_DIGEST=$(sha256sum "$ROOTFS/lib/apk/db/installed" | cut -d' ' -f1)
  printf '%s\n' "$BASE_PACKAGE_DIGEST" > "$pair_stage/base-package-db.sha256"
  for role in control experiment; do
    echo "===== Building paired $role ROM ====="
    ROOTFS=/rootfs-$role
    mkdir "$ROOTFS" "$pair_stage/$role"
    cp -a /rootfs/. "$ROOTFS/"
    payload=/mss-payload/$role
    install_pair_kernel "$payload"
    assign_boot_uuids
    finish_image "$pair_stage/$role" "$payload"
    rm -rf "$ROOTFS"
  done
  [ "$(cat "$pair_stage/control/partition-uuids.txt" "$pair_stage/experiment/partition-uuids.txt" | cut -d= -f2 | sort -u | wc -l)" -eq 4 ] || { echo 'Duplicate partition UUIDs' >&2; exit 1; }
  (cd "$pair_stage" && sha256sum base-package-db.sha256 control/* experiment/* > SHA256SUMS)
  chown -R "$HOST_UID:$HOST_GID" "$pair_stage"
  [ ! -e /images/roms ] || exit 1
  mv "$pair_stage" /images/roms
  echo 'PASS: both ROMs built from one rootfs; separate complete module trees and verified images.'
fi
