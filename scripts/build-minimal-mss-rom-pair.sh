#!/bin/sh
# Host-only matched ROM preparation; no device access or production outputs.
set -eu
umask 077
BASE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
fail() { echo "ERROR: $*" >&2; exit 1; }
[ "$(id -u)" -ne 0 ] || fail 'Run as your normal user.'
PREPARE=0
if [ "${1:-}" = --prepare-only ]; then PREPARE=1; shift; fi
[ "$#" -eq 2 ] || fail "Usage: $0 [--prepare-only] FULL_PAIR_REPORT_DIRECTORY SSH_PUBLIC_KEY"
[ "$(uname -s):$(uname -m)" = Linux:x86_64 ] || fail 'Requires x86_64 Linux.'
for tool in python3 ssh-keygen sha256sum realpath mktemp; do
  command -v "$tool" >/dev/null || fail "Missing host tool: $tool"
done
PAIR=$(realpath -e -- "$1")
KEY=$(realpath -e -- "$2")
[ -f "$KEY" ] && ssh-keygen -lf "$KEY" >/dev/null || fail 'Invalid SSH public key.'
[ "$(awk 'NF {n++} END {print n+0}' "$KEY")" -eq 1 ] &&
  grep -Eq '^(ssh-ed25519|ssh-rsa|ecdsa-sha2-nistp(256|384|521))[[:space:]]' "$KEY" || fail 'Provide exactly one supported public key.'
WORK=$(mktemp -d "$BASE/../minibanana-mss-rom-pair.XXXXXXXX")
WORK=$(realpath "$WORK")
echo "ROM pair workspace: $WORK"
# Only the user-owned private payload (not the kernel source/workspaces) is
# exposed to the privileged builder. Validate R5 reports and actual bytes.
python3 - "$BASE" "$PAIR" "$WORK" <<'PY'
from pathlib import Path
import hashlib, os, re, shutil, sys
base, pair, work = map(Path, sys.argv[1:])
release = '6.12.1-msm8916'
kernel = 'prebuilt/kernel-' + release
dtb = 'qcom-msm8905-nokia-argon.dtb'
def need(ok, msg):
    if not ok: raise SystemExit('ERROR: ' + msg)
def digest(p):
    need(p.is_file() and not p.is_symlink(), f'Not a regular file: {p}')
    with p.open('rb') as f: return hashlib.file_digest(f, 'sha256').hexdigest()
def check(root, manifest):
    rows = {}
    for line in manifest.read_text().splitlines():
        match = re.fullmatch(r'([0-9a-f]{64})  (.+)', line)
        need(match is not None, f'Malformed manifest: {manifest}')
        h, rel = match.groups()
        p = Path(rel)
        need(not p.is_absolute() and '..' not in p.parts and str(p) not in rows, f'Unsafe manifest path: {rel}')
        target = root / p
        need(target.resolve().is_relative_to(root.resolve()), f'Manifest path escapes root: {rel}')
        need(digest(target) == h, f'Checksum mismatch: {target}')
        rows[str(p)] = h
    need(rows, f'Empty manifest: {manifest}')
    return rows
def same(a,b):
    need(digest(a) == digest(b), f'Pair mismatch: {a.name}')
def copy(src,dst):
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src,dst)
    need(digest(src) == digest(dst), f'Copy mismatch: {dst}')
    dst.chmod(0o644)
def canonical(rel):
    return re.sub(r'(?<=\.ko)\.(zst|xz|gz)$', '', rel)
need(pair.parent.parent == base.parent and re.fullmatch(r'minibanana-mss-control\.[A-Za-z0-9]{8}', pair.parent.name) and re.fullmatch(r'full-pair\.[A-Za-z0-9]{8}',pair.name), 'Expected an R5 full-pair report directory beside the project')
for n in ('toolchain-after-control.sha256','toolchain-after-experiment.sha256'):
    same(pair/'toolchain.sha256', pair/n)
stages = {}
(work/'payload').mkdir()
(work/'out').mkdir()
for role, pattern in [('control','minibanana-mss-control'),('experiment','minibanana-mss-clock')]:
    stage = Path((pair/(role+'.path')).read_text().strip())
    need(stage.is_absolute() and stage == stage.resolve() and stage.parent.parent == base.parent and re.fullmatch(pattern+r'\.[A-Za-z0-9]{8}',stage.parent.name) and re.fullmatch(r'full-modules\.[A-Za-z0-9]{8}',stage.name), f'Invalid {role} stage')
    if role == 'control': need(stage.parent == pair.parent, 'Control report points to another build')
    stages[role] = stage
    original = stage.parent
    check(base, original/'reference/prebuilt.sha256')
    check(base, original/'input.sha256') # only the R5 kernel inputs, not ROM scripts
    old = check(original/'source'/kernel, original/'output.sha256')
    need('dtbs/'+dtb in old, 'Missing verified Argon DTB')
    full = check(stage, stage/'full-build.sha256')
    need(set(full) == {'linux/.config','linux/arch/arm/boot/zImage','linux/System.map','linux/Module.symvers','inventory.txt','exports.txt','dependencies.txt','imports.txt','installed-modules.sha256'}, 'Incomplete R5 build manifest')
    need(not (stage/'depmod.log').read_bytes(), 'R5 depmod diagnostics present')
    same(stage/'linux/.config',original/'kernel-source/linux-6.12.1-msm8916/.config')
    need((stage/'linux/include/config/kernel.release').read_text().strip()==release, 'Incorrect release')
    # The full build reused the source tree; ensure the clock declaration still matches the role.
    clock = (stage/'linux/drivers/clk/qcom/gcc-msm8909.c').read_text()
    anchor = '\t\t\t.name = "gcc_mss_q6_bimc_axi_clk",\n'
    parent = ('\t\t\t.parent_data = gcc_xo_data,\n\t\t\t.num_parents = ARRAY_SIZE(gcc_xo_data),\n' if role=='control' else '\t\t\t.parent_hws = (const struct clk_hw*[]) {\n\t\t\t\t&bimc_ddr_clk_src.clkr.hw,\n\t\t\t},\n\t\t\t.num_parents = 1,\n')
    need(clock.count(anchor+parent)==1, f'Incorrect {role} clock source')
    tree = stage/'root/lib/modules'/release
    modules = check(tree,stage/'installed-modules.sha256')
    actual = set()
    for p in tree.rglob('*'):
        rel = p.relative_to(tree).as_posix()
        if p.is_symlink():
            need(rel in ('build','source'), f'Unexpected symlink in module tree: {rel}')
        elif p.is_file(): actual.add(rel)
        else: need(p.is_dir(), f'Unexpected module-tree file: {rel}')
    need(actual==set(modules), 'Module-tree file inventory differs from R5 manifest')
    inv = (stage/'inventory.txt').read_text().splitlines()
    names = [canonical(p) for p in modules if canonical(p).endswith('.ko')]
    need(len(names)==len(set(names))==len(inv) and set(names)==set(inv) and len(inv)>0, 'R5 module inventory mismatch')
    payload = work/'payload'/role
    for rel in sorted(modules): copy(tree/rel,payload/'modules'/rel)
    for src, name in [('linux/arch/arm/boot/zImage','vmlinuz'),('linux/System.map','System.map'),('linux/.config','kernel-config'),('inventory.txt','inventory.txt'),('installed-modules.sha256','installed-modules.sha256')]:
        copy(stage/src,payload/name)
    copy(original/'source'/kernel/'dtbs'/dtb,payload/dtb)
    # R4 exports the standalone Argon device DTS compiled by dtc, not the
    # kernel-tree DTB. Both R5 variants use that same verified export.
    print(f'PASS: {role}: verified R5 kernel and {len(inv)} modules; staged without build/source symlinks.')
c,e = stages['control'],stages['experiment']
for name in ('input.sha256','reference/prebuilt.sha256','reference/kernel-config','build-info.txt'):
    same(c.parent/name,e.parent/name)
for name in ('inventory.txt','exports.txt','imports.txt','dependencies.txt','linux/.config','linux/modules.builtin','linux/modules.builtin.modinfo'):
    same(c/name,e/name)
need(digest(c/'linux/arch/arm/boot/zImage')!=digest(e/'linux/arch/arm/boot/zImage'),'Identical full-build kernels')
same(work/'payload/control'/dtb,work/'payload/experiment'/dtb)
# Recheck the original production kernel and the exact single source delta in the full trees.
cc=c/'linux/drivers/clk/qcom/gcc-msm8909.c'; ec=e/'linux/drivers/clk/qcom/gcc-msm8909.c'
xo=b'\t\t\t.parent_data = gcc_xo_data,\n\t\t\t.num_parents = ARRAY_SIZE(gcc_xo_data),\n'
ddr=b'\t\t\t.parent_hws = (const struct clk_hw*[]) {\n\t\t\t\t&bimc_ddr_clk_src.clkr.hw,\n\t\t\t},\n\t\t\t.num_parents = 1,\n'
a=b'\t\t\t.name = "gcc_mss_q6_bimc_axi_clk",\n'
need(cc.read_bytes().replace(a+xo,a+ddr,1)==ec.read_bytes(),'Unexpected full-build clock source differences')
copy(c.parent/'reference/prebuilt.sha256',work/'production.sha256')
manifest=work/'payload.sha256'
manifest.write_text(''.join(f'{digest(p)}  {p.relative_to(work/"payload")}\n' for p in sorted((work/'payload').rglob('*')) if p.is_file()))
print('PASS: matched payloads; complete verified module trees and distinct full-build kernels.')
PY
if [ "$PREPARE" -eq 1 ]; then
  echo 'Preparation only: no chroot or ROM generated.'
  exit 0
fi
for tool in curl tar unshare mount chroot mknod arm-linux-gnueabihf-gcc sudo; do
  command -v "$tool" >/dev/null || fail "Missing host tool: $tool"
done
sudo -- /bin/sh "$BASE/scripts/build-minimal-native.sh" "$BASE" "$KEY" "$(id -u)" "$(id -g)" \
  "${BANANARCHY_ALPINE_MIRROR:-}" "${BANANARCHY_PMOS_MIRROR:-}" "$WORK"
(cd "$BASE" && sha256sum -c --quiet "$WORK/production.sha256") || fail 'Production artifact checksum changed.'
(cd "$WORK/out/roms" && sha256sum -c SHA256SUMS) || fail 'ROM pair checksum verification failed.'
echo "PASS: offline ROM pair available at $WORK/out/roms"
echo 'NOT DEPLOYED: review results, toolkit capacity and rollback separately before device testing.'
