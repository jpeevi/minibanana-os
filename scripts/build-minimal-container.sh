#!/bin/sh
# Uses the upstream cross-architecture apk/mkinitfs and partition layout.
set -eu
REPO=/bananarchy
ROOTFS=/rootfs
OVERLAY="$REPO/overlay/rootfs"
KVER=6.12.1-msm8916
KERNEL="$REPO/prebuilt/kernel-$KVER"
DEV="$REPO/devices/nokia-argon"
DTB=qcom-msm8905-nokia-argon.dtb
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
mkdir -p "$ROOTFS/etc/apk/keys" "$ROOTFS/lib/apk/db" "$ROOTFS/var/cache/apk"
cp /etc/apk/repositories "$ROOTFS/etc/apk/repositories"
cp "$REPO"/keys/*.rsa.pub "$ROOTFS/etc/apk/keys/"
PKGS=$(awk 'NF && $1 !~ /^#/ {print $1}' "$REPO/scripts/rootfs-packages-minimal.txt")
# Intentional splitting of one-package-per-line manifest, just as upstream.
apk --root "$ROOTFS" --arch armv7 add --initdb --no-scripts $PKGS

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
cp -a "$REPO/minimal/rootfs/." "$ROOTFS/"
chown -R 0:0 "$ROOTFS/usr/local/bin" "$ROOTFS/usr/local/sbin"
chown 0:0 "$ROOTFS/etc/init.d/minimal-keypad" "$ROOTFS/etc/init.d/minimal-notify"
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
cp -a "$OVERLAY/usr/share/alsa/ucm2/." "$ROOTFS/usr/share/alsa/ucm2/"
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
install -Dm644 "$DEV/deviceinfo" "$ROOTFS/etc/deviceinfo"
install -Dm644 "$DEV/deviceinfo" "$ROOTFS/usr/share/deviceinfo/device-nokia-argon"
ln -sfn device-nokia-argon "$ROOTFS/usr/share/deviceinfo/deviceinfo"
BOOT_UUID=$(cat /proc/sys/kernel/random/uuid)
ROOT_UUID=$(cat /proc/sys/kernel/random/uuid)
mkdir -p "$ROOTFS/usr/lib/kernel-cmdline.d"
printf 'pmos.boot_uuid=%s pmos.root_uuid=%s console=tty1 loglevel=3\n' "$BOOT_UUID" "$ROOT_UUID" > "$ROOTFS/usr/lib/kernel-cmdline.d/50-device-nokia-argon.conf"
sed -i "s/a1b2c3d4-8110-4000-8000-000000000001/$BOOT_UUID/g; s/a1b2c3d4-8110-4000-8000-000000000002/$ROOT_UUID/g" "$ROOTFS/etc/fstab"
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
depmod -b "$ROOTFS" "$KVER"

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
STAGE=$(mktemp -d /images/.minimal.XXXXXX)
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
chown "$HOST_UID:$HOST_GID" "$STAGE/"*.img
mv "$STAGE/"*.img /images/
ls -lh /images/minibanana-os-nokia-argon.img /images/boot-minibanana-os-nokia-argon.img
