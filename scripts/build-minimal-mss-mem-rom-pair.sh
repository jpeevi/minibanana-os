#!/bin/sh
# Host-only matched Boot ROM AHB experiment; no device access or production outputs.
# Reuse the verified R5 control and the ownership-corrected paired builder.
set -eu
umask 077
BASE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
fail() { echo "ERROR: $*" >&2; exit 1; }
[ "$(id -u)" -ne 0 ] || fail 'Run as your normal user.'
PREPARE=0
if [ "${1:-}" = --prepare-only ]; then PREPARE=1; shift; fi
[ "$#" -eq 2 ] || fail "Usage: $0 [--prepare-only] MEM_EXPERIMENT_WORKSPACE SSH_PUBLIC_KEY"
[ "$(uname -s):$(uname -m)" = Linux:x86_64 ] || fail 'Requires x86_64 Linux.'
for tool in python3 ssh-keygen sha256sum realpath mktemp; do
  command -v "$tool" >/dev/null || fail "Missing host tool: $tool"
done
MEM=$(realpath -e -- "$1")
PAIR="$BASE/../minibanana-mss-control.n5fCgisj/full-pair.3sZIIqaA"
PAIR=$(realpath -e -- "$PAIR")
# Refuse stale or changed launchers instead of overwriting user source.
(cd "$BASE" && sha256sum -c - <<'PINS'
c5496a7198707d9ada01094ab5bfa96aea8a8a61598d78411c61fd7211cbe0fc  scripts/build-minimal-native.sh
387d1c0b7aebadb2632739a2c677ce8640c77ce1c4b9a09f84f5647742a3dc9e  scripts/build-minimal-container.sh
PINS
) || fail 'Expected ownership-corrected integration builders differ; review before continuing.'
KEY=$(realpath -e -- "$2")
[ -f "$KEY" ] && ssh-keygen -lf "$KEY" >/dev/null || fail 'Invalid SSH public key.'
[ "$(awk 'NF {n++} END {print n+0}' "$KEY")" -eq 1 ] &&
  grep -Eq '^(ssh-ed25519|ssh-rsa|ecdsa-sha2-nistp(256|384|521))[[:space:]]' "$KEY" || fail 'Provide exactly one supported public key.'
WORK=$(mktemp -d "$BASE/../minibanana-mss-rom-pair.XXXXXXXX")
WORK=$(realpath "$WORK")
echo "ROM pair workspace: $WORK"
# Only the user-owned private payload (not the kernel source/workspaces) is
# exposed to the privileged builder. Validate R5 reports and actual bytes.
python3 - "$BASE" "$PAIR" "$MEM" "$WORK" <<'PY'
from pathlib import Path
import hashlib, os, re, shutil, sys
base, pair, mem, work = map(Path, sys.argv[1:])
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
need(mem.parent == base.parent and re.fullmatch(r'minibanana-mss-mem\.[A-Za-z0-9]{8}', mem.name), 'Expected a mem experiment workspace beside project')
for n in ('toolchain-after-control.sha256','toolchain-after-experiment.sha256'):
    same(pair/'toolchain.sha256', pair/n)
for n in ('toolchain.sha256','toolchain-after.sha256'):
    same(pair/'toolchain.sha256', mem/n)
for p,h in [(pair/'toolchain.sha256','70351a398d5c854172f04ea2e369e70243c027ca2ca73d50f000f1bcc8629446'),
            (pair.parent/'input.sha256','e17d4062dd0975c947a3d04cc7692bfe1bd3657c5b62db94b68fe11ce552ea35'),
            (pair.parent/'reference/prebuilt.sha256','995506310a1e43836c660ee6c7b7d68d879a8a6fe5f196327882329f60f03f45'),
            (pair.parent/'output.sha256','942f999b802eb553067e47842272c892ec7a188f74109f335a306b57170b5ccd')]:
    need(digest(p)==h, f'Prior R5 manifest mismatch: {p}')
check(base, pair.parent/'input.sha256')
check(base, pair.parent/'reference/prebuilt.sha256')
check(pair.parent/'source', pair.parent/'input.sha256')
same(pair.parent/'build-info.txt', mem/'build-info.txt')
stages = {}
(work/'payload').mkdir()
(work/'out').mkdir()
for role, pattern in [('control','minibanana-mss-control'),('experiment','minibanana-mss-mem')]:
    stage = Path(((pair if role=='control' else mem)/(role+'.path')).read_text().strip())
    need(stage.is_absolute() and stage == stage.resolve() and stage.parent.parent == base.parent and re.fullmatch(pattern+r'\.[A-Za-z0-9]{8}',stage.parent.name) and re.fullmatch(r'full-modules\.[A-Za-z0-9]{8}',stage.name), f'Invalid {role} stage')
    need(stage.parent == (pair.parent if role=='control' else mem), f'{role} report points to another build')
    if role=='control':
        need(digest(stage/'full-build.sha256')=='c599d7cf7970bc2251d9d62f48e2d034afd5bd7420d084c8db0afa3580ef41d5','Prior R5 control build manifest mismatch')
    stages[role] = stage
    original = pair.parent # both variants reuse the verified control DTB and inputs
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
    parent = '\t\t\t.parent_data = gcc_xo_data,\n\t\t\t.num_parents = ARRAY_SIZE(gcc_xo_data),\n'
    need(clock.count(anchor+parent)==1, f'Incorrect {role} XO clock source')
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
    need(len(names)==len(set(names))==len(inv) and set(names)==set(inv) and len(inv)==580, 'R5 module inventory mismatch')
    payload = work/'payload'/role
    for rel in sorted(modules): copy(tree/rel,payload/'modules'/rel)
    for src, name in [('linux/arch/arm/boot/zImage','vmlinuz'),('linux/System.map','System.map'),('linux/.config','kernel-config'),('inventory.txt','inventory.txt'),('installed-modules.sha256','installed-modules.sha256')]:
        copy(stage/src,payload/name)
    copy(original/'source'/kernel/'dtbs'/dtb,payload/dtb)
    # R4 exports the standalone Argon device DTS compiled by dtc, not the
    # kernel-tree DTB. Both R5 variants use that same verified export.
    print(f'PASS: {role}: verified R5 kernel and {len(inv)} modules; staged without build/source symlinks.')
c,e = stages['control'],stages['experiment']
for name in ('inventory.txt','exports.txt','imports.txt','dependencies.txt','linux/.config','linux/modules.builtin','linux/modules.builtin.modinfo'):
    same(c/name,e/name)
need(digest(c/'linux/arch/arm/boot/zImage')!=digest(e/'linux/arch/arm/boot/zImage'),'Identical full-build kernels')
same(work/'payload/control'/dtb,work/'payload/experiment'/dtb)
# Recheck every patch-touched source against the control, allowing only the
# precisely scoped MSM8909 descriptor transformation (same as build helper).
path='drivers/remoteproc/qcom_q6v5_mss.c'
clock='drivers/clk/qcom/gcc-msm8909.c'
paths=set()
for patch in sorted((c.parent/'source/patches/kernel').glob('*.patch')):
    if patch.name.startswith('0002-'): continue
    for line in patch.read_text().splitlines():
        if line.startswith(('--- a/','+++ b/')):
            name=line[6:].split('\t',1)[0]
            need(not Path(name).is_absolute() and '..' not in Path(name).parts, 'Unsafe patch path')
            paths.add(name)
need({path,clock} <= paths, 'Modem source absent from patch inventory')
old=b'\t.proxy_clk_names = (char*[]){\n\t\t"xo",\n\t\t"mem",\n\t\tNULL\n\t},\n\t.active_clk_names = (char*[]){\n\t\t"iface",\n\t\t"bus",\n\t\tNULL\n\t},\n'
new=b'\t.proxy_clk_names = (char*[]){\n\t\t"xo",\n\t\tNULL\n\t},\n\t.active_clk_names = (char*[]){\n\t\t"iface",\n\t\t"bus",\n\t\t"mem",\n\t\tNULL\n\t},\n'
source=(c/'linux'/path).read_bytes()
def descriptor(name):
    matches=list(re.finditer(rb'static const struct rproc_hexagon_res\s+'+name+rb'\s*=\s*\{.*?\n\};',source,re.S))
    need(len(matches)==1 and matches[0].group().count(old)==1, f'Unexpected control descriptor: {name!r}')
    return matches[0]
argon=descriptor(b'msm8909_mss')
descriptor(b'msm8916_mss')
updated=source[:argon.start()]+argon.group().replace(old,new,1)+source[argon.end():]
for name in sorted(paths):
    a,b=(c/'linux'/name,e/'linux'/name)
    same(a,c.parent/'kernel-source/linux-6.12.1-msm8916'/name)
    need(b.is_file() and not b.is_symlink(), f'Missing experiment source: {name}')
    need(b.read_bytes()==(updated if name==path else a.read_bytes()),f'Unexpected source delta: {name}')
print(f'PASS: {len(paths)} patch-touched files; only MSM8909 mem lifecycle changed, XO and MSM8916 unchanged.')
# Independently compare staged control payload with its recorded ROM manifest.
control_payload=work/'payload/control'
control_record=''.join(f'{digest(control_payload/name)}  {name}\n' for name in ('vmlinuz','System.map','kernel-config',dtb,'installed-modules.sha256'))
need(hashlib.sha256(control_record.encode()).hexdigest()=='ec29d0286a612fdc42ee237d66726f0c5cbd440d4e1b8faf725bb5d9613854c9','Control payload differs from previously tested ROM')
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
(cd "$BASE" && sha256sum -c --quiet - <<'PINS'
c5496a7198707d9ada01094ab5bfa96aea8a8a61598d78411c61fd7211cbe0fc  scripts/build-minimal-native.sh
387d1c0b7aebadb2632739a2c677ce8640c77ce1c4b9a09f84f5647742a3dc9e  scripts/build-minimal-container.sh
PINS
) || fail 'Integration builder changed during build.' 
(cd "$WORK/out/roms" && sha256sum -c SHA256SUMS) || fail 'ROM pair checksum verification failed.'
# This is a fresh shared rootfs, not a byte-for-byte copy of the previous rootfs.
# Compare the package database digest to the previous pair, without claiming
# that a matching package database proves all userspace bytes are identical.
if printf '%s  %s\n' 76dc44e4de2da40492d346795724b9799ca9419499b63b39a1685258db21aa49 "$WORK/out/roms/base-package-db.sha256" | sha256sum -c --quiet -; then
  echo 'PASS: package database digest matches previous paired ROMs.'
else
  echo 'REVIEW: package database differs from prior pair; new paired control must be re-tested before comparison.'
fi
echo 'Fresh rootfs: repeat paired control test before attributing any difference to mem lifecycle.'
echo "PASS: offline ROM pair available at $WORK/out/roms"
echo 'NOT DEPLOYED: review results, toolkit capacity and rollback separately before device testing.'
