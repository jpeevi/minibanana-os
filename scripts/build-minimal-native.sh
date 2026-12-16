#!/bin/sh
# Ubuntu/Linux host launcher for the existing Alpine image builder.
# Requires trusted project sources: a root chroot is not a security sandbox.
set -eu
{ [ "$#" -eq 6 ] || [ "$#" -eq 7 ]; } && [ "$(id -u)" -eq 0 ] || { echo 'Run rebuild-minibanana.sh as your normal user.' >&2; exit 2; }
BASE=$1 KEY=$2 HOST_UID=$3 HOST_GID=$4 ALPINE_MIRROR=$5 PMOS_MIRROR=$6
PAIR=${7:-}
if [ -n "$PAIR" ]; then
  [ "$HOST_UID" -ne 0 ] && [ "$PAIR" = "$(realpath -e "$PAIR")" ] &&
    [ "$(dirname "$PAIR")" = "$(dirname "$(realpath "$BASE")")" ] || { echo 'Invalid pair workspace.' >&2; exit 1; }
  case "$(basename "$PAIR")" in minibanana-mss-rom-pair.????????) ;; *) exit 1 ;; esac
  for d in "$PAIR" "$PAIR/payload" "$PAIR/out"; do
    [ -d "$d" ] && [ ! -L "$d" ] && [ "$(stat -c %u "$d")" = "$HOST_UID" ] || exit 1
  done
  [ -z "$(ls -A "$PAIR/out")" ] || { echo 'Pair output directory is not empty.' >&2; exit 1; }
  (cd "$PAIR/payload" && sha256sum -c --quiet ../payload.sha256)
fi
# Check before downloading anything. Never fall back to modifying host mounts.
if ! unshare --mount --pid --fork --kill-child --propagation private /bin/true; then
  echo 'Cannot create private mount/PID namespaces. Use a normal Linux host with sudo; no host-mount fallback is used.' >&2
  exit 1
fi
# Match the upstream Docker builder's Alpine 3.24 branch, not latest-stable.
RELEASE=3.24.0
ARCHIVE=alpine-minirootfs-$RELEASE-x86_64.tar.gz
URL=https://dl-cdn.alpinelinux.org/alpine/v3.24/releases/x86_64/$ARCHIVE
WORK=$(mktemp -d /var/tmp/bananarchy-minimal.XXXXXXXX)
cleanup() {
  # Namespace mounts are private and disappear when the namespace exits.
  # Do not traverse a different filesystem during cleanup.
  rm -rf --one-file-system -- "$WORK"
}
trap cleanup EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM
mkdir "$WORK/alpine"
printf '%s\n' "Downloading Alpine $RELEASE x86_64 minirootfs..."
fetch() {
  curl --fail --location --show-error --silent --retry 3 --connect-timeout 20 \
    --proto '=https' --proto-redir '=https' --output "$2" "$1"
}
fetch "$URL" "$WORK/$ARCHIVE"
fetch "$URL.sha256" "$WORK/$ARCHIVE.sha256"
# Read only the expected digest; never interpret a remote checksum filename.
EXPECTED=$(awk 'NR == 1 {print $1}' "$WORK/$ARCHIVE.sha256")
[ "${#EXPECTED}" -eq 64 ] && printf '%s\n' "$EXPECTED" | grep -Eq '^[a-fA-F0-9]{64}$' || { echo 'Invalid Alpine SHA-256 checksum.' >&2; exit 1; }
printf '%s  %s\n' "$EXPECTED" "$WORK/$ARCHIVE" | sha256sum -c -
tar --numeric-owner -xzpf "$WORK/$ARCHIVE" -C "$WORK/alpine"
A=$WORK/alpine
[ -x "$A/bin/busybox" ] && [ -x "$A/sbin/apk" ] || { echo 'Invalid Alpine minirootfs.' >&2; exit 1; }
# Keep host DNS usable (the build intentionally shares the host network).
rm -f "$A/etc/resolv.conf"
cp -L /etc/resolv.conf "$A/etc/resolv.conf"
install -m 0444 "$KEY" "$A/minimal-key.pub"
# Cross-compile just the small evdev/uinput bridge on the Ubuntu host.
# Static ARM hard-float ELF avoids adding a compiler or glibc to the phone.
arm-linux-gnueabihf-gcc -std=gnu11 -Os -Wall -Wextra -Werror -static \
  "$BASE/minimal/src/keypad.c" -o "$A/minimal-keypad"
arm-linux-gnueabihf-gcc -std=gnu11 -Os -Wall -Wextra -Werror -static \
  "$BASE/minimal/src/tui.c" -o "$A/minimal-tui"
chmod 0755 "$A/minimal-keypad" "$A/minimal-tui"
mkdir -p "$A/bananarchy" "$A/images" "$A/proc" "$A/dev" "$A/tmp" "$A/rootfs"
chmod 1777 "$A/tmp"
if [ -n "$PAIR" ]; then mkdir "$A/mss-payload"; fi
# No access to host disks, USB devices or the host's full /dev tree.
for entry in 'null 3' 'zero 5' 'random 8' 'urandom 9'; do
  set -- $entry
  rm -f "$A/dev/$1"
  mknod -m 666 "$A/dev/$1" c 1 "$2"
done
ln -sfn /proc/self/fd "$A/dev/fd"
ln -sfn /proc/self/fd/0 "$A/dev/stdin"
ln -sfn /proc/self/fd/1 "$A/dev/stdout"
ln -sfn /proc/self/fd/2 "$A/dev/stderr"
printf '%s\n' 'Starting the MiniBanana OS Alpine/ARMv7 image builder (no Docker)...'
# Separate mount/PID namespace; only source (read-only) and output are bound.
# No target ARM executables are needed by the existing x86_64 build sequence.
unshare --mount --pid --fork --kill-child --propagation private /bin/sh -eu -c '
  a=$1; base=$2; uid=$3; gid=$4; alpine_mirror=$5; pmos_mirror=$6; pair=$7
  mount --bind "$base" "$a/bananarchy"
  mount -o remount,bind,ro,nosuid,nodev "$a/bananarchy"
  output="$base/images-minimal"
  mode=0
  if [ -n "$pair" ]; then
    output="$pair/out"; mode=1
    mount --bind "$pair/payload" "$a/mss-payload"
    mount -o remount,bind,ro,nosuid,nodev,noexec "$a/mss-payload"
  fi
  mount --bind "$output" "$a/images"
  mount -o remount,bind,nosuid,nodev "$a/images"
  mount -t proc -o nosuid,nodev,noexec proc "$a/proc"
  exec chroot "$a" /bin/busybox env -i \
    PATH=/usr/sbin:/usr/bin:/sbin:/bin HOME=/root LC_ALL=C \
    HOST_UID="$uid" HOST_GID="$gid" MINIBANANA_MSS_PAIR="$mode" \
    BANANARCHY_ALPINE_MIRROR="$alpine_mirror" BANANARCHY_PMOS_MIRROR="$pmos_mirror" \
    /bin/sh -eu /bananarchy/scripts/build-minimal-container.sh
' native-builder "$A" "$BASE" "$HOST_UID" "$HOST_GID" "$ALPINE_MIRROR" "$PMOS_MIRROR" "$PAIR"
