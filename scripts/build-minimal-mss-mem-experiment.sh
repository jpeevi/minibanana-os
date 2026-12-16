#!/bin/sh
# Isolated MiniBanana experiment, using the R5 control/full-module audit.
# Preserve upstream Bananarchy sources and production artifacts.
set -eu
export LC_ALL=C
umask 077
BASE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
HOME_ROOT=$(CDPATH= cd -- "$BASE/.." && pwd -P)
CONTROL="$HOME_ROOT/minibanana-mss-control.n5fCgisj"
FULL="$CONTROL/full-modules.jdFOy26I"
PAIR="$CONTROL/full-pair.3sZIIqaA"
KERNEL=prebuilt/kernel-6.12.1-msm8916
KERNEL_TAG=v6.12.1-msm8916
PATCH=patches/kernel/0012-msm8909-standby-wifi-wcd-panel-ldo-bms.patch
CROSS_PREFIX=arm-linux-gnueabihf-
HOSTCC=gcc
fail() { echo "ERROR: $*" >&2; exit 1; }
[ "$#" -eq 0 ] || fail 'No arguments expected; this helper targets the recorded R5 control only.'
[ "$(id -u)" -ne 0 ] || fail 'Run as normal user, not root.'
[ -f "$BASE/AGENTS.md" ] || fail 'Project AGENTS.md missing.'
for cmd in python3 sha256sum sha512sum mktemp cp find sort xargs diff cmp make gcc arm-linux-gnueabihf-gcc depmod modinfo readelf zstd xz gzip; do
    command -v "$cmd" >/dev/null 2>&1 || fail "Missing command: $cmd (no packages installed)"
done
for dir in "$CONTROL" "$FULL" "$PAIR" "$CONTROL/source" "$CONTROL/kernel-source" "$CONTROL/kernel-source/linux-${KERNEL_TAG#v}" "$FULL/linux"; do
    [ -d "$dir" ] && [ ! -L "$dir" ] || fail "Missing or symlinked directory: $dir"
done
pin() { printf '%s  %s\n' "$1" "$2" | sha256sum -c -; }
# Pin the manifests independently preserved in the uploaded evidence bundle.
pin e17d4062dd0975c947a3d04cc7692bfe1bd3657c5b62db94b68fe11ce552ea35 "$CONTROL/input.sha256"
pin 995506310a1e43836c660ee6c7b7d68d879a8a6fe5f196327882329f60f03f45 "$CONTROL/reference/prebuilt.sha256"
pin 942f999b802eb553067e47842272c892ec7a188f74109f335a306b57170b5ccd "$CONTROL/output.sha256"
pin c599d7cf7970bc2251d9d62f48e2d034afd5bd7420d084c8db0afa3580ef41d5 "$FULL/full-build.sha256"
pin 70351a398d5c854172f04ea2e369e70243c027ca2ca73d50f000f1bcc8629446 "$PAIR/toolchain.sha256"
(cd "$BASE" && sha256sum -c --quiet "$CONTROL/input.sha256" && sha256sum -c --quiet "$CONTROL/reference/prebuilt.sha256") || fail 'Current project inputs differ from control.'
(cd "$CONTROL/source" && sha256sum -c --quiet "$CONTROL/input.sha256") || fail 'Copied control inputs differ.'
(cd "$CONTROL/source/$KERNEL" && sha256sum -c --quiet "$CONTROL/output.sha256") || fail 'Selected control artifacts differ.'
(cd "$FULL" && sha256sum -c --quiet full-build.sha256) || fail 'Full control build artifacts differ.'
(cd "$FULL/root/lib/modules/6.12.1-msm8916" && sha256sum -c --quiet "$FULL/installed-modules.sha256") || fail 'Full control modules differ.'
printf '%s  %s\n' e46fecfdab77f26c5127ddfd057d31bdf441da7fbf233cd574b396e762ea8992af65f577c595bab6761d1d339016733eb3ab652bf3a221e8b1f6bad4aa6adef5 "$CONTROL/linux-${KERNEL_TAG#v}.tar.gz" | sha512sum -c -
TOOLCHAIN() {
    for tool in "$HOSTCC" make "${CROSS_PREFIX}gcc" "${CROSS_PREFIX}ld" "${CROSS_PREFIX}as" "${CROSS_PREFIX}nm" "${CROSS_PREFIX}objcopy" "${CROSS_PREFIX}ar" "${CROSS_PREFIX}strip"; do
        path=$(command -v "$tool") || return 1
        sha256sum "$path" || return 1
    done
}
WORK=$(mktemp -d "$HOME_ROOT/minibanana-mss-mem.XXXXXXXX")
printf 'Experiment workspace: %s\n' "$WORK"
TOOLCHAIN > "$WORK/toolchain.sha256"
cmp -s "$WORK/toolchain.sha256" "$PAIR/toolchain.sha256" || fail 'Compiler/tool identities differ from R5 full control build.'
TARGET=$("${CROSS_PREFIX}gcc" -dumpmachine)
JOBS=$(sed -n 's/^Jobs: //p' "$CONTROL/build-info.txt")
case "$JOBS" in ''|*[!0-9]*) fail 'Invalid recorded job count.' ;; esac
[ "$JOBS" -gt 0 ] || fail 'Invalid recorded job count.'
printf 'Kernel release: %s\nHost compiler: %s\nARM compiler: %s (%s)\nJobs: %s\n' \
    '6.12.1-msm8916' "$HOSTCC" "${CROSS_PREFIX}gcc" "$TARGET" "$JOBS" | cmp -s - "$CONTROL/build-info.txt" || fail 'Recorded build settings differ.'
cp -- "$CONTROL/build-info.txt" "$WORK/"
cmp -s "$CONTROL/kernel-source/linux-${KERNEL_TAG#v}/.config" "$FULL/linux/.config" || fail 'Control configurations differ.'
mkdir -p "$WORK/source/patches/kernel"
cp -- "$CONTROL/source/$PATCH" "$WORK/source/$PATCH"
# Match the R5 strict full-build procedure, starting from the same selected build.
# All mutations are confined to WORK; the original control is only read.

full_module_build() (
  original=$1
  label=$2
  stage=$(mktemp -d "$WORK/full-modules.XXXXXXXX")
  printf '\n%s full-module workspace: %s\n' "$label" "$stage"
  src="$stage/linux"
  install="$stage/root"
  release=6.12.1-msm8916
  cp -a --reflink=auto -- "$original/kernel-source/linux-${KERNEL_TAG#v}" "$src"
  # Verify baseline source and create the one-variable experiment.
  python3 - "$original/kernel-source/linux-${KERNEL_TAG#v}" "$FULL/linux" "$src" "$original/source/patches/kernel" "$WORK/source/$PATCH" "$WORK" <<'PYMEM'
from pathlib import Path
import re
import sys
import difflib
control, full, trial, patches, patch, work = map(Path, sys.argv[1:])
path = 'drivers/remoteproc/qcom_q6v5_mss.c'
clock = 'drivers/clk/qcom/gcc-msm8909.c'
# Same applied series as R5; 0002 is a device DTS patch, not a Linux source patch.
paths = set()
for p in sorted(patches.glob('*.patch')):
    if p.name.startswith('0002-'):
        continue
    for line in p.read_text().splitlines():
        if line.startswith(('--- a/', '+++ b/')):
            name = line[6:].split('\t', 1)[0]
            if Path(name).is_absolute() or '..' in Path(name).parts:
                raise SystemExit('Unsafe patch path')
            paths.add(name)
if not {path, clock} <= paths:
    raise SystemExit('Expected modem paths absent from patch inventory')
for name in sorted(paths):
    a, b, c = (p / name for p in (control, full, trial))
    if not all(p.is_file() for p in (a, b, c)) or a.read_bytes() != b.read_bytes() or a.read_bytes() != c.read_bytes():
        raise SystemExit(f'Baseline source mismatch: {name}')
# Verify that the actual source retains XO and that both descriptors still use proxy mem.
clk = (trial / clock).read_bytes()
anchor = b'\t\t\t.name = "gcc_mss_q6_bimc_axi_clk",\n\t\t\t.parent_data = gcc_xo_data,\n\t\t\t.num_parents = ARRAY_SIZE(gcc_xo_data),\n'
if clk.count(anchor) != 1:
    raise SystemExit('Unexpected MSS AXI clock parent')
old = b'\t.proxy_clk_names = (char*[]){\n\t\t"xo",\n\t\t"mem",\n\t\tNULL\n\t},\n\t.active_clk_names = (char*[]){\n\t\t"iface",\n\t\t"bus",\n\t\tNULL\n\t},\n'
new = b'\t.proxy_clk_names = (char*[]){\n\t\t"xo",\n\t\tNULL\n\t},\n\t.active_clk_names = (char*[]){\n\t\t"iface",\n\t\t"bus",\n\t\t"mem",\n\t\tNULL\n\t},\n'
source = (trial / path).read_bytes()
def descriptor(name):
    m = list(re.finditer(rb'static const struct rproc_hexagon_res\s+' + name + rb'\s*=\s*\{.*?\n\};', source, re.S))
    if len(m) != 1 or m[0].group().count(old) != 1:
        raise SystemExit(f'Unexpected clock descriptor: {name!r}')
    return m[0]
argon = descriptor(b'msm8909_mss')
other = descriptor(b'msm8916_mss')
# 0012 has two identical hunks in source order. Omit only the Argon/8909 hunk.
raw = patch.read_bytes()
section = b'diff --git a/' + path.encode() + b' b/' + path.encode() + b'\n'
if raw.count(section) != 1:
    raise SystemExit('Unexpected 0012 remoteproc section')
start = raw.index(section)
end = raw.index(b'diff --git ', start + len(section))
chunk = raw[start:end]
hunks = list(re.finditer(rb'^@@ .*? @@[^\n]*\n.*?(?=^@@ |\Z)', chunk, re.M | re.S))
if len(hunks) != 2:
    raise SystemExit('Unexpected 0012 remoteproc hunk count')
# Check both hunks actually encode precisely the expected old->proxy move.
for h in hunks:
    lines = h.group().splitlines(keepends=True)[1:]
    before = b''.join(x[1:] for x in lines if x[:1] in (b' ', b'-'))
    after = b''.join(x[1:] for x in lines if x[:1] in (b' ', b'+'))
    if before.count(new) != 1 or after.count(old) != 1 or before.replace(new, old, 1) != after:
        raise SystemExit('Unexpected 0012 clock hunk content')
selected = hunks[0 if argon.start() < other.start() else 1]
updated_patch = raw[:start] + chunk[:selected.start()] + chunk[selected.end():] + raw[end:]
updated = source[:argon.start()] + argon.group().replace(old, new, 1) + source[argon.end():]
if updated == source or updated.count(new) < 1:
    raise SystemExit('No effective experiment change')
patch.write_bytes(updated_patch)
(trial / path).write_bytes(updated)
for name in sorted(paths):
    expected = updated if name == path else (control / name).read_bytes()
    if (trial / name).read_bytes() != expected:
        raise SystemExit(f'Unexpected experiment source delta: {name}')
(work / 'source-delta.txt').write_text(''.join(difflib.unified_diff(source.decode().splitlines(True), updated.decode().splitlines(True), fromfile='control/'+path, tofile='experiment/'+path)))
print(f'PASS: {len(paths)} patch-touched files checked; only MSM8909 mem clock restored. MSM8916 and XO unchanged.')
PYMEM
  diff -u "$original/source/$PATCH" "$WORK/source/$PATCH" > "$WORK/experiment-patch.diff" || [ "$?" -eq 1 ]
  sha256sum "$WORK/source/$PATCH" > "$WORK/experiment-patch.sha256"
  cat "$WORK/source-delta.txt"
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
  printf '%s\n' "$stage" > "$WORK/experiment.path"
  echo "PASS: $label strict full-module build and isolated install; reports in $stage"
)

full_module_build "$CONTROL" experiment
STAGE=$(cat "$WORK/experiment.path")
for f in inventory.txt exports.txt dependencies.txt imports.txt linux/.config linux/modules.builtin linux/modules.builtin.modinfo; do
    cmp -s "$FULL/$f" "$STAGE/$f" || fail "Complete module comparison differs: $f"
done
if cmp -s "$FULL/linux/arch/arm/boot/zImage" "$STAGE/linux/arch/arm/boot/zImage"; then
    fail 'Kernel images unexpectedly identical.'
fi
TOOLCHAIN > "$WORK/toolchain-after.sha256"
cmp -s "$WORK/toolchain.sha256" "$WORK/toolchain-after.sha256" || fail 'Toolchain changed during build.'
(cd "$FULL" && sha256sum -c --quiet full-build.sha256) || fail 'Control build artifacts changed.'
(cd "$BASE" && sha256sum -c --quiet "$CONTROL/input.sha256" && sha256sum -c --quiet "$CONTROL/reference/prebuilt.sha256") || fail 'Production inputs or artifacts changed.'
(cd "$STAGE" && sha256sum -c --quiet full-build.sha256) || fail 'Experiment build artifact verification failed.'
(cd "$STAGE/root/lib/modules/6.12.1-msm8916" && sha256sum -c --quiet "$STAGE/installed-modules.sha256") || fail 'Experiment installed module verification failed.'
cat "$WORK/source-delta.txt"
echo 'PASS: strict full kernel/module build and complete module comparison against R5 control.'
echo 'LIMIT: toolchain manifest covers recorded executables, not every compiler input; source checks cover patch-touched files.'
echo 'NOT DEPLOYABLE: separate ROM integration and hardware verification required.'
printf 'Experiment workspace: %s\nExperiment full build: %s\n' "$WORK" "$STAGE"
