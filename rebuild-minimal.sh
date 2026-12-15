#!/bin/sh
# Independent Nokia 8110 4G console/modem image. Never writes phone storage.
set -eu
BASE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
if [ "$#" -ne 1 ]; then
  echo "Usage: $0 /path/to/ssh-public-key.pub" >&2
  exit 2
fi
KEY=$(realpath "$1")
[ -f "$KEY" ] || { echo 'SSH public key not found' >&2; exit 1; }
# Require an actual public key, not a private key or an authorized_keys command.
command -v ssh-keygen >/dev/null || { echo 'Install openssh-client first.' >&2; exit 1; }
ssh-keygen -lf "$KEY" >/dev/null
[ "$(awk 'NF {n++} END {print n+0}' "$KEY")" -eq 1 ] || { echo 'Provide exactly one public key.' >&2; exit 1; }
grep -Eq '^(ssh-ed25519|ssh-rsa|ecdsa-sha2-nistp(256|384|521))[[:space:]]' "$KEY" || { echo 'Unsupported public key format.' >&2; exit 1; }
[ "$(uname -m)" = x86_64 ] || { echo 'This profile requires an x86_64 Linux host.' >&2; exit 1; }
[ "$(uname -s)" = Linux ] || { echo 'This profile requires a Linux host.' >&2; exit 1; }
for tool in curl tar sha256sum unshare mount chroot mktemp mknod realpath arm-linux-gnueabihf-gcc; do
  command -v "$tool" >/dev/null || { echo "Missing host tool: $tool" >&2; exit 1; }
done
[ -f "$BASE/scripts/build-minimal-container.sh" ] && [ -f "$BASE/scripts/rootfs-packages-minimal.txt" ] && [ -f "$BASE/prebuilt/kernel-6.12.1-msm8916/vmlinuz" ] || { echo 'Extract this update into the complete Bananarchy source tree, including the phase 1 files.' >&2; exit 1; }
mkdir -p "$BASE/images-minimal"
# Pass only the intended inputs to the privileged launcher. The public key is
# the only file from the user's home directory used by the builder.
if [ "$(id -u)" -ne 0 ]; then
  command -v sudo >/dev/null || { echo 'sudo is required for the Alpine chroot.' >&2; exit 1; }
  exec sudo -- /bin/sh "$BASE/scripts/build-minimal-native.sh" "$BASE" "$KEY" "$(id -u)" "$(id -g)" "${BANANARCHY_ALPINE_MIRROR:-}" "${BANANARCHY_PMOS_MIRROR:-}"
fi
exec /bin/sh "$BASE/scripts/build-minimal-native.sh" "$BASE" "$KEY" "$(id -u)" "$(id -g)" "${BANANARCHY_ALPINE_MIRROR:-}" "${BANANARCHY_PMOS_MIRROR:-}"
