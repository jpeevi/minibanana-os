#!/bin/sh
# Isolated native-host ARMv7 kernel experiment; does not alter project artifacts.
# Never deploy the output without separate module-ABI and hardware review.
set -eu
export LC_ALL=C
umask 077

BASE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
PATCH=patches/kernel/0012-msm8909-standby-wifi-wcd-panel-ldo-bms.patch
BUILDER=scripts/build-kernel-audio.sh
KERNEL=prebuilt/kernel-6.12.1-msm8916
KERNEL_TAG=v6.12.1-msm8916
KERNEL_URL="https://github.com/msm8916-mainline/linux/archive/refs/tags/${KERNEL_TAG}.tar.gz"
KERNEL_CODELOAD_URL="https://codeload.github.com/msm8916-mainline/linux/tar.gz/refs/tags/${KERNEL_TAG}"
# Published by the postmarketOS linux-postmarketos-qcom-msm8916 v6.12.1-r0 APKBUILD.
KERNEL_SOURCE_SHA512=e46fecfdab77f26c5127ddfd057d31bdf441da7fbf233cd574b396e762ea8992af65f577c595bab6761d1d339016733eb3ab652bf3a221e8b1f6bad4aa6adef5
PATCHES='
0001-msm8909-qdsp6-voice-sound-nokia-argon-6.12.patch
0003-msm8909-adreno-304-gpu-support.patch
0004-msm8909-power-battery-wifi-audio-pm.patch
0005-msm8909-qdsp6-bt-sco-support.patch
0006-msm8909-battery-wifi-gpu-power.patch
0007-msm8909-bms-fifo-wifi-policy.patch
0008-msm8909-standby-power-icc-wifi-usb-panel.patch
0009-msm8909-deep-standby-rpm-usb-wifi-ddr.patch
0010-msm8909-rpm-lpm-bimc-wcd-ldo-uart.patch
0011-msm8909-boot-icc-opp-usb-audio-fixes.patch
0012-msm8909-standby-wifi-wcd-panel-ldo-bms.patch
0013-msm8909-early-scm-smp-cpufreq.patch
0014-input-core-keypad-debouncer.patch
0015-msm8909-wcd-digital-interpolator-cajon-analog.patch
0016-msm8909-bms-lbc-reconnect-status-fix.patch
0017-msm8909-wcd-conga-mbhc-irq-restore.patch
'
PREPARE=0
VERIFY_EXISTING=
MODE=experiment
PAIR=
COMPARE_CONTROL=
FULL_CONTROL=
FULL_EXPERIMENT=

case "$#:${1:-}" in
  0:) ;;
  1:--prepare-only) PREPARE=1 ;;
  2:--verify-existing) VERIFY_EXISTING=$2; [ -n "$VERIFY_EXISTING" ] || exit 2 ;;
  2:--control) MODE=control; PAIR=$2; [ -n "$PAIR" ] || exit 2 ;;
  2:--prepare-only) [ "$2" = --control ] || exit 2; PREPARE=1; MODE=control ;;
  3:--full-modules) FULL_CONTROL=$2; FULL_EXPERIMENT=$3; [ -n "$FULL_CONTROL" ] && [ -n "$FULL_EXPERIMENT" ] || exit 2 ;;
  3:--compare) COMPARE_CONTROL=$2; PAIR=$3; [ -n "$COMPARE_CONTROL" ] && [ -n "$PAIR" ] || exit 2 ;;
  *) echo "Usage: $0 [--prepare-only [--control] | --verify-existing WORKSPACE | --control EXPERIMENT | --compare CONTROL EXPERIMENT | --full-modules CONTROL EXPERIMENT]" >&2; exit 2 ;;
esac

fail() { echo "ERROR: $*" >&2; exit 1; }
require_cmd() {
  command -v "$1" >/dev/null 2>&1 || fail "Missing host command: $1 (no packages installed by this launcher)"
}

[ "$(id -u)" -ne 0 ] || fail 'Run as your normal user, not root.'
for cmd in python3 sha256sum sha512sum mktemp cp find sort xargs diff; do require_cmd "$cmd"; done

# Fail closed if either reviewed input changes. Re-review a newer version first.
check_inputs() (
  cd "$1"
  printf '%s  %s\n' \
    ca10dd90d5509a0f6c911fdb8fbcf5ad52ff39f1117158687240d853fd678497 "$BUILDER" \
    9c0871ced3851165a5f6e402c29adb2db8caf1a1ae2d98f7927f8dd0dd5398a0 "$PATCH" |
    sha256sum -c -
)
check_inputs "$BASE" || fail 'Kernel builder or patch differs from the reviewed snapshot.'

if [ "$PREPARE" -eq 0 ] && [ -z "$COMPARE_CONTROL" ]; then
  if [ -z "$VERIFY_EXISTING" ]; then
  for cmd in make gcc g++ bc bison flex perl python3 dtc patch curl tar gzip xz zstd \
             readelf modinfo openssl nproc cmp basename sed grep; do
    require_cmd "$cmd"
  done
  [ -r /usr/include/openssl/opensslv.h ] ||
    fail 'Missing OpenSSL development headers (Ubuntu package: libssl-dev).'
  [ -r /usr/include/libelf.h ] ||
    fail 'Missing ELF development headers (Ubuntu package: libelf-dev).'
  else
    for cmd in readelf modinfo zstd cmp basename dirname grep cat; do require_cmd "$cmd"; done
  fi

  if [ -n "${CROSS_COMPILE:-}" ]; then
    CROSS_PREFIX=$CROSS_COMPILE
  elif command -v arm-linux-gnueabihf-gcc >/dev/null 2>&1; then
    CROSS_PREFIX=arm-linux-gnueabihf-
  elif command -v armv7-alpine-linux-musleabihf-gcc >/dev/null 2>&1; then
    CROSS_PREFIX=armv7-alpine-linux-musleabihf-
  else
    fail 'Missing ARMv7 cross compiler. Expected arm-linux-gnueabihf-gcc; no packages installed.'
  fi
  if [ -z "$VERIFY_EXISTING" ]; then
  for suffix in gcc ld as ar nm objcopy objdump strip readelf size addr2line strings ranlib; do
    command -v "${CROSS_PREFIX}${suffix}" >/dev/null 2>&1 ||
      fail "Missing cross-tool: ${CROSS_PREFIX}${suffix}"
  done
  fi
  TARGET=$("${CROSS_PREFIX}gcc" -dumpmachine)
  case "$TARGET" in arm*) ;; *) fail "Cross compiler target is not ARM: $TARGET" ;; esac
  if [ -z "$VERIFY_EXISTING" ]; then
  HOSTCC=${HOSTCC:-gcc}
  require_cmd "$HOSTCC"
  JOBS=${JOBS:-$(nproc)}
  case "$JOBS" in ''|*[!0-9]*) fail "JOBS must be a positive integer: $JOBS" ;; esac
  [ "$JOBS" -gt 0 ] || fail "JOBS must be a positive integer: $JOBS"
  fi
fi

validate_config() {
  reference=$1
  candidate=$2
  report=$3
  plugin_headers=$4
  python3 - "$reference" "$candidate" "$report" "$plugin_headers" <<'PYCONFIG'
from pathlib import Path
import sys

reference_path, candidate_path, report_path, plugin_headers = sys.argv[1:]

def read_config(path):
    values = {}
    for line in Path(path).read_text().splitlines():
        if line.startswith("CONFIG_") and "=" in line:
            key, value = line[7:].split("=", 1)
            values[key] = value
        elif line.startswith("# CONFIG_") and line.endswith(" is not set"):
            values[line[9:-11]] = "n"
    return values

reference = read_config(reference_path)
candidate = read_config(candidate_path)
metadata = {
    "CC_VERSION_TEXT",
    "AS_VERSION",
    "LD_VERSION",
    "CC_CAN_LINK",
    "CC_CAN_LINK_STATIC",
}
changes = []
for key in sorted(set(reference) | set(candidate)):
    before = reference.get(key, "n")
    after = candidate.get(key, "n")
    if before != after:
        changes.append((key, before, after))

accepted = []
errors = []
for key, before, after in changes:
    if key in metadata:
        accepted.append(f"{key}: {before} -> {after} (toolchain metadata/capability)")
        continue
    if key == "GCC_PLUGINS" and before == "y" and after == "n":
        active_plugins = sorted(
            name for name, value in reference.items()
            if name.startswith("GCC_PLUGIN_") and value not in ("n", "0", "")
        )
        randstruct_active = any(
            reference.get(name, "n") == "y"
            for name in ("RANDSTRUCT_FULL", "RANDSTRUCT_PERFORMANCE")
        )
        if plugin_headers == "missing" and not active_plugins and not randstruct_active \
                and reference.get("RANDSTRUCT_NONE", "n") == "y":
            accepted.append(
                "GCC_PLUGINS: y -> n (cross-compiler plugin headers unavailable; "
                "reference enables no GCC plugin feature and RANDSTRUCT_NONE=y)"
            )
            continue
        errors.append(
            "GCC_PLUGINS changed but the no-active-plugin exception is not satisfied "
            f"(plugin headers={plugin_headers}, active plugins={active_plugins}, "
            f"RANDSTRUCT_NONE={reference.get('RANDSTRUCT_NONE', 'n')}, "
            f"RANDSTRUCT_FULL={reference.get('RANDSTRUCT_FULL', 'n')}, "
            f"RANDSTRUCT_PERFORMANCE={reference.get('RANDSTRUCT_PERFORMANCE', 'n')})"
        )
        continue
    errors.append(f"{key}: {before} -> {after}")

lines = [
    "Kernel config compatibility audit",
    f"Reference: {reference_path}",
    f"Resolved:  {candidate_path}",
    f"GCC plugin headers: {plugin_headers}",
    "",
]
if accepted:
    lines.append("Accepted, explicitly bounded differences:")
    lines.extend(f"  {item}" for item in accepted)
else:
    lines.append("No differences.")
if errors:
    lines.extend(["", "REJECTED functional/unapproved differences:"])
    lines.extend(f"  {item}" for item in errors)
Path(report_path).write_text("\n".join(lines) + "\n")
print("\n".join(lines))
if errors:
    raise SystemExit(1)
PYCONFIG
}


verify_clock_source() {
python3 - "$KSRC/drivers/clk/qcom/gcc-msm8909.c" "$MODE" <<'PY'
from pathlib import Path
import re
import sys
text = Path(sys.argv[1]).read_text()
match = re.search(
    r'static struct clk_branch gcc_mss_q6_bimc_axi_clk = \{(?P<body>.*?)\n\};',
    text,
    re.S,
)
if not match:
    raise SystemExit('MSS AXI clock declaration not found after patching')
block = match.group('body')
ddr = '&bimc_ddr_clk_src.clkr.hw' in block
xo = 'parent_data = gcc_xo_data' in block
if sys.argv[2] == 'control':
    if not xo or ddr:
        raise SystemExit('Control source did not retain the original patch XO parent')
else:
    if not ddr or xo:
        raise SystemExit('Experimental source did not retain only the original DDR parent')
PY

}

verify_resolved_config() {
PLUGIN_DIR=$("${CROSS_PREFIX}gcc" -print-file-name=plugin)
if [ "$PLUGIN_DIR" != plugin ] && [ -f "$PLUGIN_DIR/include/plugin-version.h" ]; then
  PLUGIN_HEADERS=present
else
  PLUGIN_HEADERS=missing
fi
validate_config "$WORK/reference/kernel-config" "$KSRC/.config" \
  "$WORK/config-compatibility.txt" "$PLUGIN_HEADERS" ||
  fail "Resolved config has an unapproved functional difference; inspect $WORK/config-compatibility.txt"
grep -q '^# CONFIG_MODVERSIONS is not set$' "$KSRC/.config" ||
  fail 'Unexpected CONFIG_MODVERSIONS setting; module ABI review must be expanded.'
}

verify_exports() {
[ -s "$OUT/vmlinuz" ] && [ -s "$OUT/kernel-config" ] && [ -s "$OUT/System.map" ] &&
  [ -s "$OUT/dtbs/qcom-msm8905-nokia-argon.dtb" ] || fail 'Expected kernel exports missing.'

cmp -s "$KSRC/arch/arm/boot/zImage" "$OUT/vmlinuz" || fail 'Exported zImage differs from compiled kernel.'
cmp -s "$KSRC/System.map" "$OUT/System.map" || fail 'Exported System.map differs from build output.'
(cd "$OUT" && find . -type f -name '*.ko' | sort) > "$WORK/exported-modules.list"
(cd "$BASE/$KERNEL" && find . -type f -name '*.ko' | sort) > "$WORK/reference/modules.list"
[ -s "$WORK/exported-modules.list" ] || fail 'No rebuilt modules exported.'
cmp -s "$WORK/exported-modules.list" "$WORK/reference/modules.list" || {
  diff -u "$WORK/reference/modules.list" "$WORK/exported-modules.list" || true
  fail 'Exported module inventory differs from selected prebuilt module set.'
}
find "$OUT" -type f -name '*.ko' | sort > "$WORK/modules.list"
: > "$WORK/module-verification.txt"
while IFS= read -r ko; do
  readelf -h "$ko" | grep -Eq 'Machine:[[:space:]]+ARM$' || fail "Not an ARM module: $ko"
  readelf -h "$ko" | grep -Eq 'Class:[[:space:]]+ELF32$' || fail "Not an ELF32 module: $ko"
  rel=${ko#"$OUT/"}
  ref="$BASE/$KERNEL/$rel"
  [ -s "$ref" ] || fail "Missing reference module: $rel"
  case "$rel" in
    qdsp6/*) built="$KSRC/sound/soc/qcom/$rel" ;;
    qcom/*) built="$KSRC/sound/soc/$rel" ;;
    codecs/*) built="$KSRC/sound/soc/$rel" ;;
    bluetooth/*|mux/*|spi/*) built="$KSRC/drivers/$rel" ;;
    power/*) built="$KSRC/drivers/power/supply/${rel#*/}" ;;
    wcn36xx/*) built="$KSRC/drivers/net/wireless/ath/$rel" ;;
    drm/msm.ko) built="$KSRC/drivers/gpu/drm/msm/msm.ko" ;;
    drm/panel-mipi-dbi.ko) built="$KSRC/drivers/gpu/drm/tiny/panel-mipi-dbi.ko" ;;
    drm/*) built="$KSRC/drivers/gpu/$rel" ;;
    netfilter/*) built="$KSRC/net/$rel" ;;
    leds/*) built="$TREE/src/leds-msm8905-torch/${rel#*/}" ;;
    camera/*) built="$TREE/src/msm8905-cam/${rel#*/}" ;;
    *) fail "Unexpected module export: $rel" ;;
  esac
  cmp -s "$built" "$ko" || fail "Exported module differs from compiled module: $rel"
  zstd -q -t "$ko.zst" || fail "Invalid compressed module: $rel.zst"
  zstd -q -dc "$ko.zst" | cmp -s - "$ko" || fail "Compressed module differs: $rel.zst"
  actual=$(modinfo -F vermagic "$ko")
  expected=$(modinfo -F vermagic "$ref")
  [ -n "$actual" ] && [ "$actual" = "$expected" ] || fail "Module vermagic differs: $rel"
  actual_depends=$(modinfo -F depends "$ko")
  expected_depends=$(modinfo -F depends "$ref")
  [ "$actual_depends" = "$expected_depends" ] || fail "Module dependencies differ: $rel"
  printf '%s: %s\n' "$rel" "$actual" >> "$WORK/module-verification.txt"
done < "$WORK/modules.list"

cmp -s "$KSRC/.config" "$OUT/kernel-config" || fail 'Exported kernel config differs from the validated resolved config.'
(cd "$OUT" && find . -type f -print0 | sort -z | xargs -0 sha256sum) > "$WORK/output.sha256"
(cd "$BASE" && find "$KERNEL" -type f -print0 | sort -z | xargs -0 sha256sum) \
  > "$WORK/reference/prebuilt-after.sha256"
cmp -s "$WORK/reference/prebuilt.sha256" "$WORK/reference/prebuilt-after.sha256" ||
  fail 'Production prebuilt kernel artifacts changed unexpectedly.'

printf '\n%s kernel outputs: %s\n' "$MODE" "$OUT"
printf 'Module verification: %s\n' "$WORK/module-verification.txt"
printf 'Build source digest: %s\n' "$WORK/kernel-source.sha256"
printf 'Build metadata: %s\n' "$WORK/build-info.txt"
echo 'PASS: ARM ELF32 modules, matching vermagic/dependencies, unchanged config and unchanged production prebuilt artifacts.'
echo 'NOT DEPLOYABLE: full installed module-tree ABI compatibility and physical hardware verification remain outstanding; see pair audit separately.'
}

verify_existing() {
  WORK=$(CDPATH= cd -- "$VERIFY_EXISTING" && pwd -P) || fail 'Existing workspace not found.'
  [ "$(dirname -- "$WORK")" = "$(CDPATH= cd -- "$BASE/.." && pwd -P)" ] ||
    fail 'Workspace must be a sibling of the project.'
  case "$(basename -- "$WORK")" in
    minibanana-mss-clock.????????) MODE=experiment ;;
    minibanana-mss-control.????????) MODE=control ;;
    *) fail 'Invalid experiment/control workspace name.' ;;
  esac
  TREE="$WORK/source"
  OUT="$TREE/$KERNEL"
  KSRC="$WORK/kernel-source/linux-${KERNEL_TAG#v}"
  TARBALL="$WORK/linux-${KERNEL_TAG#v}.tar.gz"
  for dir in "$TREE" "$TREE/prebuilt" "$OUT" "$WORK/reference" "$WORK/kernel-source" "$KSRC"; do
    [ -d "$dir" ] && [ ! -L "$dir" ] || fail "Missing or symlinked workspace directory: $dir"
  done
  # Reports may be replaced, but never follow symlinks when writing them.
  for report in config-compatibility.txt exported-modules.list modules.list module-verification.txt output.sha256 reference/modules.list reference/prebuilt-after.sha256; do
    [ ! -L "$WORK/$report" ] || fail "Symlinked report: $report"
  done
  echo "Verification-only workspace: $WORK (no download or compilation)"
  [ -s "$WORK/reference/prebuilt.sha256" ] || fail 'Missing original production checksum manifest.'
  (cd "$BASE" && sha256sum -c --quiet "$WORK/reference/prebuilt.sha256") || fail 'Production baseline checksum mismatch.'
  cmp -s "$BASE/$KERNEL/kernel-config" "$WORK/reference/kernel-config" || fail 'Reference config differs from production.'
  [ -s "$WORK/input.sha256" ] || fail 'Missing original input checksum manifest.'
  (cd "$BASE" && sha256sum -c --quiet "$WORK/input.sha256") || fail 'Project input checksum mismatch.'
  (cd "$TREE" && grep -Fv "  $PATCH" "$WORK/input.sha256" | sha256sum -c --quiet) || fail 'Copied input checksum mismatch.'
  if [ "$MODE" = control ]; then
    check_inputs "$TREE" || fail 'Control patch checksum mismatch.'
  else
    printf '%s  %s\n' e22ed99bd60d6dcea78de44d9ae1440e220536efd5b2ae6a1794b74f6bc7c63d "$TREE/$PATCH" | sha256sum -c - || fail 'Experimental patch checksum mismatch.'
  fi
  printf '%s  %s\n' "$KERNEL_SOURCE_SHA512" "$TARBALL" | sha512sum -c - || fail 'Kernel source archive checksum mismatch.'
  verify_clock_source
  verify_resolved_config
  [ "$(cat "$KSRC/include/config/kernel.release")" = '6.12.1-msm8916' ] || fail 'Unexpected compiled kernel release.'
  verify_exports
}

if [ -n "$VERIFY_EXISTING" ]; then
  verify_existing
  exit 0
fi

# Require an actual sibling of the expected kind, then reuse R3 artifact checks.
resolve_pair_workspace() (
  pair_path=$(CDPATH= cd -- "$1" && pwd -P) || fail 'Pair workspace not found.'
  [ "$(dirname -- "$pair_path")" = "$(CDPATH= cd -- "$BASE/.." && pwd -P)" ] ||
    fail 'Pair workspace must be a sibling of the project.'
  case "$(basename -- "$pair_path"):$2" in
    minibanana-mss-clock.????????:experiment|minibanana-mss-control.????????:control) ;;
    *) fail "Wrong workspace kind: $pair_path (expected $2)" ;;
  esac
  printf '%s\n' "$pair_path"
)

compare_pair_inputs() (
  control=$1
  experiment=$2
  for manifest in input.sha256 reference/prebuilt.sha256 reference/kernel-config; do
    cmp -s "$control/$manifest" "$experiment/$manifest" || fail "Pair input differs: $manifest"
  done
  csrc="$control/kernel-source/linux-${KERNEL_TAG#v}"
  esrc="$experiment/kernel-source/linux-${KERNEL_TAG#v}"
  cmp -s "$csrc/.config" "$esrc/.config" || fail 'Resolved pair configs differ.'
  cmp -s "$control/build-info.txt" "$experiment/build-info.txt" || fail 'Recorded build settings differ.'
  # Compare every file touched by the applied series, not generated build files.
  # The one accepted source delta is exactly the original patch's clock hunk.
  python3 - "$control/source/patches/kernel" "$csrc" "$esrc" $PATCHES <<'PYPAIR' || fail 'Patched source comparison failed.'
from pathlib import Path
import sys
patch_dir, csrc, esrc = map(Path, sys.argv[1:4])
paths = set()
for name in sys.argv[4:]:
    for line in (patch_dir / name).read_text().splitlines():
        if line.startswith(('--- a/', '+++ b/')):
            path = line[6:].split('\t', 1)[0]
            if Path(path).is_absolute() or '..' in Path(path).parts:
                raise SystemExit(f'Invalid patch path: {path}')
            paths.add(path)
clock = 'drivers/clk/qcom/gcc-msm8909.c'
if clock not in paths:
    raise SystemExit('Clock source missing from patch inventory')
xo = b'\t\t\t.parent_data = gcc_xo_data,\n\t\t\t.num_parents = ARRAY_SIZE(gcc_xo_data),\n'
ddr = (b'\t\t\t.parent_hws = (const struct clk_hw*[]) {\n'
       b'\t\t\t\t&bimc_ddr_clk_src.clkr.hw,\n'
       b'\t\t\t},\n\t\t\t.num_parents = 1,\n')
anchor = b'\t\t\t.name = "gcc_mss_q6_bimc_axi_clk",\n'
for path in sorted(paths):
    c, e = csrc / path, esrc / path
    if not c.is_file() or not e.is_file():
        raise SystemExit(f'Patched source missing: {path}')
    left, right = c.read_bytes(), e.read_bytes()
    if path == clock:
        if left.count(anchor + xo) != 1 or right.count(anchor + ddr) != 1:
            raise SystemExit('Unexpected clock declaration in pair')
        left = left.replace(anchor + xo, anchor + ddr, 1)
    if left != right:
        raise SystemExit(f'Unexpected paired source difference: {path}')
print(f'PASS: {len(paths)} patch-touched source files match except the exact MSS clock parent hunk.')
PYPAIR
  echo 'PASS: recorded build settings, resolved config and input manifests match.'
)

compare_pair_outputs() (
  control=$1
  experiment=$2
  compare_pair_inputs "$control" "$experiment" || fail 'Pair source/config check failed.'
  co="$control/source/$KERNEL"
  eo="$experiment/source/$KERNEL"
  cmp -s "$control/exported-modules.list" "$experiment/exported-modules.list" || fail 'Pair module inventory differs.'
  cmp -s "$control/module-verification.txt" "$experiment/module-verification.txt" || fail 'Pair module verification differs.'
  python3 - "$co" "$eo" <<'PYMODULES' || fail 'Pair module/DTB comparison failed.'
from pathlib import Path
import subprocess
import sys
c, e = map(Path, sys.argv[1:])

def imports(path):
    rows = subprocess.check_output(['readelf', '--wide', '--syms', str(path)], text=True)
    result = set()
    for line in rows.splitlines():
        fields = line.split()
        if len(fields) >= 8 and fields[0].endswith(':') and fields[6] == 'UND':
            result.add((fields[4], fields[7]))
    return result

for module in sorted(c.rglob('*.ko')):
    rel = module.relative_to(c)
    if imports(module) != imports(e / rel):
        raise SystemExit(f'Pair module imports differ: {rel}')
for root in (c, e):
    if not (root / 'dtbs').is_dir():
        raise SystemExit(f'Missing DTB directory: {root}')
left = sorted(p.relative_to(c) for p in (c / 'dtbs').glob('*.dtb'))
right = sorted(p.relative_to(e) for p in (e / 'dtbs').glob('*.dtb'))
if not left or left != right:
    raise SystemExit('Pair DTB inventory differs')
for rel in left:
    if (c / rel).read_bytes() != (e / rel).read_bytes():
        raise SystemExit(f'Pair DTB differs: {rel}')
print('PASS: selected module undefined-symbol sets and exported DTBs match.')
PYMODULES
  if cmp -s "$co/vmlinuz" "$eo/vmlinuz"; then
    fail 'Pair zImages are identical despite the clock-source change.'
  fi
  echo 'PASS: pair audit completed (not a full module ABI check).'
  echo 'LIMIT: R3 did not record historical compiler executable hashes; exact toolchain identity is unproven.'
  echo 'LIMIT: patch-touched sources only; selected modules only; KBUILD_MODPOST_WARN=1 retained.'
  echo 'NOT DEPLOYABLE: complete installed module-tree ABI review and physical verification remain outstanding.'
)

# Full builds deliberately use private copies: the R3/R4 evidence remains intact.
full_module_build() (
  original=$1
  label=$2
  stage=$(mktemp -d "$original/full-modules.XXXXXXXX")
  printf '\n%s full-module workspace: %s\n' "$label" "$stage"
  src="$stage/linux"
  install="$stage/root"
  release=6.12.1-msm8916
  cp -a --reflink=auto -- "$original/kernel-source/linux-${KERNEL_TAG#v}" "$src"
  mkdir -p "$install" "$stage/external"
  # Do not reuse external-module build objects created with warning-only MODPOST.
  for name in leds-msm8905-torch msm8905-cam; do
    mkdir -p "$stage/external/$name"
    cp -- "$original/source/src/$name/Makefile" "$original/source/src/$name/"*.c "$stage/external/$name/"
  done
  # Prevent inherited make options or output paths from weakening or redirecting the build.
  unset MAKEFLAGS MFLAGS MAKEOVERRIDES KBUILD_OUTPUT KBUILD_EXTMOD KBUILD_EXTMOD_OUTPUT KBUILD_EXTRA_SYMBOLS KBUILD_MODPOST_WARN KBUILD_MODPOST_NOFINAL KBUILD_NSDEPS KCONFIG_CONFIG KBUILD_KCONFIG INSTALL_MOD_PATH INSTALL_MOD_DIR INSTALL_MOD_STRIP
  fm_make() {
    make -C "$src" ARCH=arm CROSS_COMPILE="$CROSS_PREFIX" HOSTCC="$HOSTCC" \
      KBUILD_MODPOST_WARN= KBUILD_MODPOST_NOFINAL= KBUILD_EXTRA_SYMBOLS= "$@"
  }
  # Force full symbol-table regeneration, not reuse of partial-module MODPOST results.
  rm -f -- "$src/Module.symvers" "$src/modules-only.symvers" "$src/vmlinux.symvers"
  echo 'Building kernel and all configured in-tree modules with strict MODPOST...'
  fm_make -j "$JOBS" zImage modules
  cmp -s "$original/kernel-source/linux-${KERNEL_TAG#v}/.config" "$src/.config" || fail 'Full build changed configuration.'
  [ "$(cat "$src/include/config/kernel.release")" = "$release" ] || fail 'Unexpected full-build release.'
  for f in Module.symvers modules.order System.map arch/arm/boot/zImage; do
    [ -s "$src/$f" ] || fail "Missing full-build output: $f"
  done
  fm_make INSTALL_MOD_PATH="$install" DEPMOD=true modules_install
  for name in leds-msm8905-torch msm8905-cam; do
    ext="$stage/external/$name"
    echo "Building $name with strict MODPOST against complete Module.symvers..."
    fm_make -j "$JOBS" M="$ext" modules
    [ -s "$ext/$name.ko" ] && [ -f "$ext/Module.symvers" ] || fail "Missing external-module output: $name"
    fm_make M="$ext" INSTALL_MOD_PATH="$install" INSTALL_MOD_DIR="updates/$name" DEPMOD=true modules_install
  done
  tree="$install/lib/modules/$release"
  [ -d "$tree" ] && [ ! -L "$tree" ] || fail 'Missing isolated installed module tree.'
  # Never run depmod against the host root. Its warnings are failures here.
  if ! depmod -a -e -F "$src/System.map" -b "$install" "$release" > "$stage/depmod.log" 2>&1; then
    cat "$stage/depmod.log" >&2
    fail 'Isolated depmod failed.'
  fi
  if [ -s "$stage/depmod.log" ]; then
    cat "$stage/depmod.log" >&2
    fail 'Isolated depmod reported diagnostics; review required.'
  fi
  python3 - "$stage" "$original/source/$KERNEL" <<'PYFULL' || fail 'Complete module audit failed.'
from pathlib import Path
import subprocess
import sys
import tempfile

stage, reference = map(Path, sys.argv[1:])
src = stage / 'linux'
tree = stage / 'root/lib/modules/6.12.1-msm8916'

def canonical(path):
    for suffix in ('.zst', '.xz', '.gz'):
        if path.endswith('.ko' + suffix):
            return path[:-len(suffix)]
    return path

expected = set()
for line in (src / 'modules.order').read_text().splitlines():
    line = line.strip()
    if line.endswith('.o'):
        line = line[:-2] + '.ko'
    p = Path(line)
    if not line.endswith('.ko') or p.is_absolute() or '..' in p.parts:
        raise SystemExit(f'Unexpected modules.order path: {line}')
    expected.add('kernel/' + line)
if not expected:
    raise SystemExit('Empty in-tree module inventory')
for name in ('leds-msm8905-torch', 'msm8905-cam'):
    expected.add(f'updates/{name}/{name}.ko')
files = {}
for p in tree.rglob('*'):
    rel = p.relative_to(tree).as_posix()
    key = canonical(rel)
    if not key.endswith('.ko'):
        continue
    if p.is_symlink() or not p.is_file() or key in files:
        raise SystemExit(f'Invalid or duplicate installed module: {rel}')
    files[key] = p
if files.keys() != expected:
    raise SystemExit(f'Module inventory mismatch: missing={sorted(expected-files.keys())}, extra={sorted(files.keys()-expected)}')
for prior in reference.rglob('*.ko'):
    matches = [key for key in files if Path(key).name == prior.name]
    if len(matches) != 1:
        raise SystemExit(f'Prior selected module not uniquely covered: {prior.name}')

# Normalize depmod compression suffixes and compare a complete dependency graph.
deps = {}
for line in (tree / 'modules.dep').read_text().splitlines():
    left, right = line.split(':', 1)
    key = canonical(left)
    values = sorted(canonical(x) for x in right.split())
    if key in deps or key not in expected or not set(values) <= expected:
        raise SystemExit(f'Invalid dependency entry: {line}')
    deps[key] = values
if deps.keys() != expected:
    raise SystemExit('Incomplete modules.dep inventory')
(stage / 'dependencies.txt').write_text(''.join(f'{k}: {" ".join(deps[k])}\n' for k in sorted(deps)))

# Compare full symbol exports (including export type, namespace and CRC).
exports = set()
for label, path in [('kernel', src / 'Module.symvers')] + [
        (name, stage / 'external' / name / 'Module.symvers')
        for name in ('leds-msm8905-torch', 'msm8905-cam')]:
    for line in path.read_text().splitlines():
        fields = line.split('\t')
        if len(fields) not in (4, 5):
            raise SystemExit(f'Unexpected Module.symvers entry: {line}')
        if label != 'kernel':
            fields[2] = label + '/' + Path(fields[2]).name
        exports.add('\t'.join(fields))
if not exports:
    raise SystemExit('Empty exported symbol inventory')
(stage / 'exports.txt').write_text('\n'.join(sorted(exports)) + '\n')

ref = next(reference.rglob('*.ko'), None)
if ref is None:
    raise SystemExit('Missing prior verified reference module')
vermagic = subprocess.check_output(['modinfo', '-F', 'vermagic', str(ref)], text=True).strip()
if not vermagic.startswith('6.12.1-msm8916 '):
    raise SystemExit('Unexpected reference vermagic')
with tempfile.TemporaryDirectory(dir=stage) as tmp, (stage / 'imports.txt').open('w') as report:
    raw = Path(tmp) / 'module.ko'
    for key, path in sorted(files.items()):
        tool = {'.zst': 'zstd', '.xz': 'xz', '.gz': 'gzip'}.get(path.suffix)
        if tool:
            with raw.open('wb') as dest:
                subprocess.run([tool, '-dc', str(path)], stdout=dest, check=True)
            module = raw
        else:
            module = path
        header = subprocess.check_output(['readelf', '-h', str(module)], text=True)
        if not any(line.split(':', 1)[-1].strip() == 'ELF32' for line in header.splitlines() if 'Class:' in line) or not any(line.split(':', 1)[-1].strip() == 'ARM' for line in header.splitlines() if 'Machine:' in line):
            raise SystemExit(f'Not ARM ELF32: {key}')
        actual = subprocess.check_output(['modinfo', '-F', 'vermagic', str(module)], text=True).strip()
        if actual != vermagic:
            raise SystemExit(f'Vermagic mismatch: {key}')
        rows = subprocess.check_output(['readelf', '--wide', '--syms', str(module)], text=True)
        imports = set()
        for line in rows.splitlines():
            fields = line.split()
            if len(fields) >= 8 and fields[0].endswith(':') and fields[6] == 'UND':
                imports.add((fields[4], fields[7]))
        report.write(key + '\n')
        for binding, symbol in sorted(imports):
            report.write(f'  {binding} {symbol}\n')
(stage / 'inventory.txt').write_text('\n'.join(sorted(expected)) + '\n')
print(f'PASS: {len(expected)} configured and external installed modules; ARM ELF32, vermagic, dependency inventory and symbol audit.')
PYFULL
  cmp -s "$original/kernel-source/linux-${KERNEL_TAG#v}/.config" "$src/.config" || fail 'Configuration changed during module installation.'
  (cd "$BASE" && sha256sum -c --quiet "$original/reference/prebuilt.sha256") || fail 'Production artifacts changed.'
  (cd "$original/source/$KERNEL" && sha256sum -c --quiet "$original/output.sha256") || fail 'Prior exported artifacts changed.'
  (cd "$tree" && find . -type f -print0 | sort -z | xargs -0 sha256sum) > "$stage/installed-modules.sha256"
  (cd "$stage" && sha256sum linux/.config linux/arch/arm/boot/zImage linux/System.map linux/Module.symvers inventory.txt exports.txt dependencies.txt imports.txt installed-modules.sha256) > "$stage/full-build.sha256"
  printf '%s\n' "$stage" > "$result_dir/$label.path"
  echo "PASS: $label strict full-module build and isolated install; reports in $stage"
)

full_module_pair() (
  control=$(resolve_pair_workspace "$FULL_CONTROL" control) || exit 1
  experiment=$(resolve_pair_workspace "$FULL_EXPERIMENT" experiment) || exit 1
  "$BASE/scripts/build-minimal-mss-clock-experiment.sh" --compare "$control" "$experiment" || fail 'Existing pair audit failed.'
  printf 'Kernel release: %s\nHost compiler: %s\nARM compiler: %s (%s)\nJobs: %s\n' \
    '6.12.1-msm8916' "$HOSTCC" "${CROSS_PREFIX}gcc" "$TARGET" "$JOBS" | \
    cmp -s - "$control/build-info.txt" || fail 'Current build settings differ from the recorded pair.'
  result_dir=$(mktemp -d "$control/full-pair.XXXXXXXX")
  printf 'Full module pair report directory: %s\n' "$result_dir"
  # Compare the current executable identities before and after each build. Historical hashes were not recorded.
  tool_manifest() {
    for tool in "$HOSTCC" make "${CROSS_PREFIX}gcc" "${CROSS_PREFIX}ld" "${CROSS_PREFIX}as" "${CROSS_PREFIX}nm" "${CROSS_PREFIX}objcopy" "${CROSS_PREFIX}ar" "${CROSS_PREFIX}strip"; do
      sha256sum "$(command -v "$tool")" || return 1
    done
  }
  tool_manifest > "$result_dir/toolchain.sha256"
  full_module_build "$control" control
  tool_manifest > "$result_dir/toolchain-after-control.sha256"
  cmp -s "$result_dir/toolchain.sha256" "$result_dir/toolchain-after-control.sha256" || fail 'Toolchain changed during control build.'
  full_module_build "$experiment" experiment
  tool_manifest > "$result_dir/toolchain-after-experiment.sha256"
  cmp -s "$result_dir/toolchain.sha256" "$result_dir/toolchain-after-experiment.sha256" || fail 'Toolchain changed during experiment build.'
  cstage=$(cat "$result_dir/control.path")
  estage=$(cat "$result_dir/experiment.path")
  for f in inventory.txt exports.txt dependencies.txt imports.txt linux/.config linux/modules.builtin linux/modules.builtin.modinfo; do
    cmp -s "$cstage/$f" "$estage/$f" || fail "Complete module pair difference: $f (see $cstage and $estage)"
  done
  if cmp -s "$cstage/linux/arch/arm/boot/zImage" "$estage/linux/arch/arm/boot/zImage"; then
    fail 'Full-build kernel images unexpectedly identical.'
  fi
  echo 'PASS: full configured module inventories, exports, imports, dependencies and configurations match.'
  echo 'LIMIT: full builds use private copies; original selected-module outputs are not the complete module trees.'
  echo 'LIMIT: historical compiler identity and exact installed MiniBanana rootfs module inventory are unverified.'
  echo 'NOT DEPLOYABLE: image integration, installed module coverage and physical verification remain outstanding.'
  printf 'Pair reports: %s\n' "$result_dir"
)

if [ -n "$FULL_CONTROL" ]; then
  for cmd in depmod make readelf modinfo zstd xz gzip; do require_cmd "$cmd"; done
  full_module_pair
  exit 0
fi

if [ -n "$PAIR" ]; then
  PAIR=$(resolve_pair_workspace "$PAIR" experiment) || exit 1
  "$BASE/scripts/build-minimal-mss-clock-experiment.sh" --verify-existing "$PAIR" || fail 'Experimental workspace verification failed.'
  if [ -n "$COMPARE_CONTROL" ]; then
    COMPARE_CONTROL=$(resolve_pair_workspace "$COMPARE_CONTROL" control) || exit 1
    "$BASE/scripts/build-minimal-mss-clock-experiment.sh" --verify-existing "$COMPARE_CONTROL" || fail 'Control workspace verification failed.'
    compare_pair_outputs "$COMPARE_CONTROL" "$PAIR"
    exit 0
  fi
  KERNEL_SOURCE_TARBALL="$PAIR/linux-${KERNEL_TAG#v}.tar.gz"
  export KERNEL_SOURCE_TARBALL
fi

# Fresh sibling directory: no production prebuilt files, rootfs, overlay or caches
# are mounted or written. Retain the workspace for inspection after success/failure.
if [ "$MODE" = control ]; then
  WORK=$(mktemp -d "$BASE/../minibanana-mss-control.XXXXXXXX")
else
  WORK=$(mktemp -d "$BASE/../minibanana-mss-clock.XXXXXXXX")
fi
WORK=$(CDPATH= cd -- "$WORK" && pwd -P)
TREE="$WORK/source"
OUT="$TREE/$KERNEL"
mkdir -p "$TREE/scripts" "$TREE/patches/kernel" "$TREE/devices" \
  "$TREE/src" "$OUT" "$WORK/reference" "$WORK/kernel-source"
printf 'Native %s workspace: %s\n' "$MODE" "$WORK"

# Copy only reviewed kernel inputs required by build-kernel-audio.sh.
cp -- "$BASE/$BUILDER" "$TREE/$BUILDER"
cp -- "$BASE"/patches/kernel/*.patch \
  "$BASE/patches/kernel/config-bananarchy-msm8909.armv7" \
  "$TREE/patches/kernel/"
for device in nokia-argon nokia-beatles nokia-coconut nokia-sparkler; do
  mkdir -p "$TREE/devices/$device"
  cp -- "$BASE/devices/$device/"*.dts "$TREE/devices/$device/"
done
for module in leds-msm8905-torch msm8905-cam; do
  mkdir -p "$TREE/src/$module"
  cp -- "$BASE/src/$module/Makefile" "$BASE/src/$module/"*.c "$TREE/src/$module/"
done
check_inputs "$TREE" || fail 'Copied kernel builder or patch changed unexpectedly.'

cp -- "$BASE/$KERNEL/kernel-config" "$WORK/reference/kernel-config"
(cd "$BASE" && find "$KERNEL" -type f -print0 | sort -z | xargs -0 sha256sum) \
  > "$WORK/reference/prebuilt.sha256"
(cd "$TREE" && find scripts patches devices src -type f -print0 | sort -z | xargs -0 sha256sum) \
  > "$WORK/input.sha256"

if [ "$MODE" = control ]; then
  echo 'Control patch: unchanged original Bananarchy patch 0012 (XO parent).'
else
# Remove only the MSS AXI clock-parent hunk from the copied 0012 patch.
# The later probe hunk's new-file line is shifted by +2 because earlier hunks
# in this same file have a net +2 line delta when the clock hunk is omitted.
python3 - "$TREE/$PATCH" <<'PY'
from pathlib import Path
import sys

p = Path(sys.argv[1])
original = p.read_bytes()
hunk = b'''@@ -2151,10 +2153,8 @@
 \t\t.enable_mask = BIT(0),
 \t\t.hw.init = &(struct clk_init_data) {
 \t\t\t.name = "gcc_mss_q6_bimc_axi_clk",
-\t\t\t.parent_hws = (const struct clk_hw*[]) {
-\t\t\t\t&bimc_ddr_clk_src.clkr.hw,
-\t\t\t},
-\t\t\t.num_parents = 1,
+\t\t\t.parent_data = gcc_xo_data,
+\t\t\t.num_parents = ARRAY_SIZE(gcc_xo_data),
 \t\t\t.ops = &clk_branch2_ops,
 \t\t}
 \t}
'''
header = b'@@ -2716,7 +2716,22 @@'
if original.count(hunk) != 1 or original.count(header) != 1:
    raise SystemExit('Unexpected 0012 MSS clock hunk; nothing changed')
updated = original.replace(hunk, b'', 1).replace(
    header, b'@@ -2716,7 +2718,22 @@', 1
)
p.write_bytes(updated)
PY

diff -u "$BASE/$PATCH" "$TREE/$PATCH" > "$WORK/experiment-patch.diff" || [ "$?" -eq 1 ]
sha256sum "$TREE/$PATCH" > "$WORK/experiment-patch.sha256"
echo 'Prepared patch delta: only the MSS AXI parent hunk is omitted; all other 0012 hunks remain.'
fi

if [ "$PREPARE" -eq 1 ]; then
  echo 'Preparation only: no network download, compiler invocation or device action performed.'
  exit 0
fi

echo "Host compiler: $HOSTCC"
echo "ARM cross compiler: ${CROSS_PREFIX}gcc ($TARGET)"
"${CROSS_PREFIX}gcc" --version | sed -n '1p'
echo "Parallel jobs: $JOBS"

TARBALL="$WORK/linux-${KERNEL_TAG#v}.tar.gz"
DOWNLOAD_TMP="$TARBALL.part"
if [ -n "${KERNEL_SOURCE_TARBALL:-}" ]; then
  [ -r "$KERNEL_SOURCE_TARBALL" ] || fail "KERNEL_SOURCE_TARBALL is not readable: $KERNEL_SOURCE_TARBALL"
  echo "[1/6] Using caller-supplied Linux source archive: $KERNEL_SOURCE_TARBALL"
  cp -- "$KERNEL_SOURCE_TARBALL" "$TARBALL"
else
  echo "[1/6] Downloading Linux $KERNEL_TAG source..."
  downloaded=0
  for url in "$KERNEL_CODELOAD_URL" "$KERNEL_URL"; do
    echo "  Trying $url"
    rm -f -- "$DOWNLOAD_TMP"
    if curl --fail --location --show-error --silent --retry 2 --retry-delay 5 \
      --retry-max-time 90 --connect-timeout 20 \
      --proto '=https' --proto-redir '=https' --output "$DOWNLOAD_TMP" "$url"; then
      mv -- "$DOWNLOAD_TMP" "$TARBALL"
      downloaded=1
      break
    fi
    rm -f -- "$DOWNLOAD_TMP"
    echo "  Download endpoint failed; trying the next endpoint." >&2
  done
  [ "$downloaded" -eq 1 ] || fail 'Could not download the tagged kernel source from either GitHub archive endpoint.'
fi
printf '%s  %s\n' "$KERNEL_SOURCE_SHA512" "$TARBALL" | sha512sum -c - ||
  fail 'Kernel source SHA-512 does not match the published postmarketOS source checksum.'
sha256sum "$TARBALL" > "$WORK/kernel-source.sha256"
FIRST_ENTRY=$(tar -tzf "$TARBALL" | sed -n '1p')
case "$FIRST_ENTRY" in
  "linux-${KERNEL_TAG#v}/"*) ;;
  *) fail "Unexpected kernel source archive root: $FIRST_ENTRY" ;;
esac
tar -xzf "$TARBALL" -C "$WORK/kernel-source"
KSRC="$WORK/kernel-source/linux-${KERNEL_TAG#v}"
[ -s "$KSRC/Makefile" ] || fail 'Kernel source Makefile missing after extraction.'
grep -q '^VERSION = 6$' "$KSRC/Makefile" || fail 'Unexpected kernel major version.'
grep -q '^PATCHLEVEL = 12$' "$KSRC/Makefile" || fail 'Unexpected kernel minor version.'
grep -q '^SUBLEVEL = 1$' "$KSRC/Makefile" || fail 'Unexpected kernel patch version.'

# Match the patch order and set used by scripts/build-kernel-audio.sh.

echo '[2/6] Applying the reviewed Bananarchy kernel patch series...'
for name in $PATCHES; do
  echo "  $name"
  (cd "$KSRC" && patch --batch --forward -p1 < "$TREE/patches/kernel/$name")
done

verify_clock_source

# The shipped config is also the project config. Refuse compiler/source config drift
# before the expensive build; do not overwrite either project config file.
cp -- "$TREE/patches/kernel/config-bananarchy-msm8909.armv7" "$KSRC/.config"
kmake() {
  make -C "$KSRC" ARCH=arm CROSS_COMPILE="$CROSS_PREFIX" HOSTCC="$HOSTCC" "$@"
}

echo '[3/6] Resolving and validating the kernel configuration...'
kmake olddefconfig
verify_resolved_config
KERNEL_RELEASE=$(kmake -s kernelrelease)
[ "$KERNEL_RELEASE" = "6.12.1-msm8916" ] ||
  fail "Unexpected kernel release: $KERNEL_RELEASE"
printf 'Kernel release: %s\nHost compiler: %s\nARM compiler: %s (%s)\nJobs: %s\n' \
  "$KERNEL_RELEASE" "$HOSTCC" "${CROSS_PREFIX}gcc" "$TARGET" "$JOBS" \
  > "$WORK/build-info.txt"
if [ -n "$PAIR" ]; then
  compare_pair_inputs "$WORK" "$PAIR" || fail 'Control input/config does not match experiment; compilation not started.'
fi
kmake modules_prepare

build_module() {
  make -C "$KSRC" ARCH=arm CROSS_COMPILE="$CROSS_PREFIX" HOSTCC="$HOSTCC" \
    -j "$JOBS" KBUILD_MODPOST_WARN=1 "$@" modules
}
echo '[4/6] Building the existing selected module set and device trees...'
build_module M=sound/soc/qcom
build_module M=sound/soc/codecs
build_module M=drivers/bluetooth
build_module M=drivers/power/supply
build_module M=drivers/net/wireless/ath/wcn36xx
build_module M=drivers/mux
build_module M=drivers/spi
build_module M=drivers/gpu/drm/msm
make -C "$KSRC" ARCH=arm CROSS_COMPILE="$CROSS_PREFIX" HOSTCC="$HOSTCC" \
  -j "$JOBS" KBUILD_MODPOST_WARN=1 M=drivers/gpu/drm drm_mipi_dbi.ko
build_module M=drivers/gpu/drm/tiny
build_module M=net/netfilter
build_module M="$TREE/src/leds-msm8905-torch"
build_module M="$TREE/src/msm8905-cam"
make -C "$KSRC" ARCH=arm CROSS_COMPILE="$CROSS_PREFIX" HOSTCC="$HOSTCC" \
  -j "$JOBS" qcom/qcom-msm8905-nokia-argon.dtb \
  qcom/qcom-msm8909-nokia-sparkler.dtb qcom/qcom-msm8909-nokia-leo.dtb

echo "[5/6] Building the $MODE ARM zImage..."
kmake -j "$JOBS" zImage

# Export only into this experiment's private workspace. Never touch project prebuilt/overlay.
echo "[6/6] Exporting and checking $MODE outputs..."
mkdir -p "$OUT/qdsp6" "$OUT/qcom" "$OUT/codecs" "$OUT/bluetooth" \
  "$OUT/power" "$OUT/wcn36xx" "$OUT/drm" "$OUT/netfilter" \
  "$OUT/leds" "$OUT/camera" "$OUT/mux" "$OUT/spi" "$OUT/dtbs"
cp -- "$KSRC/arch/arm/boot/zImage" "$OUT/vmlinuz"
cp -- "$KSRC/.config" "$OUT/kernel-config"
cp -- "$KSRC/System.map" "$OUT/System.map"
cp -- "$KSRC/sound/soc/qcom/qdsp6/"*.ko "$OUT/qdsp6/"
cp -- "$KSRC/sound/soc/qcom/snd-soc-qcom-common.ko" \
  "$KSRC/sound/soc/qcom/snd-soc-apq8016-sbc.ko" "$OUT/qcom/"
cp -- "$KSRC/sound/soc/codecs/snd-soc-msm8916-digital.ko" \
  "$KSRC/sound/soc/codecs/snd-soc-msm8916-analog.ko" "$OUT/codecs/"
cp -- "$KSRC/drivers/bluetooth/btqcomsmd.ko" "$OUT/bluetooth/"
cp -- "$KSRC/drivers/power/supply/pm8916_lbc.ko" \
  "$KSRC/drivers/power/supply/pm8916_bms_vm.ko" "$OUT/power/"
cp -- "$KSRC/drivers/net/wireless/ath/wcn36xx/wcn36xx.ko" "$OUT/wcn36xx/"
cp -- "$KSRC/drivers/gpu/drm/msm/msm.ko" \
  "$KSRC/drivers/gpu/drm/drm_mipi_dbi.ko" \
  "$KSRC/drivers/gpu/drm/tiny/panel-mipi-dbi.ko" "$OUT/drm/"
cp -- "$KSRC/net/netfilter/xt_owner.ko" "$KSRC/net/netfilter/nft_redir.ko" "$OUT/netfilter/"
cp -- "$TREE/src/leds-msm8905-torch/leds-msm8905-torch.ko" "$OUT/leds/"
cp -- "$TREE/src/msm8905-cam/msm8905-cam.ko" "$OUT/camera/"
cp -- "$KSRC/drivers/mux/"*.ko "$OUT/mux/"
cp -- "$KSRC/drivers/spi/spi-mux.ko" "$OUT/spi/"

find "$OUT" -type f -name '*.ko' | sort > "$WORK/modules.list"
[ -s "$WORK/modules.list" ] || fail 'No rebuilt modules exported.'
while IFS= read -r ko; do
  zstd -f -q -k "$ko" -o "$ko.zst"
done < "$WORK/modules.list"
for dts in \
  "$TREE/devices/nokia-argon/qcom-msm8905-nokia-argon.dts" \
  "$TREE/devices/nokia-beatles/qcom-msm8905-nokia-beatles.dts" \
  "$TREE/devices/nokia-coconut/qcom-msm8905-nokia-coconut.dts" \
  "$TREE/devices/nokia-sparkler/qcom-msm8909-nokia-sparkler.dts" \
  "$TREE/devices/nokia-sparkler/qcom-msm8909-nokia-leo.dts"; do
  dtb="$OUT/dtbs/$(basename "${dts%.dts}").dtb"
  dtc -I dts -O dtb -o "$dtb" "$dts" 2>/dev/null
done

verify_exports
if [ -n "$PAIR" ]; then
  compare_pair_outputs "$WORK" "$PAIR"
fi
