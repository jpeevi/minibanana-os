# MiniBanana OS

**Minimal Linux. Classic phone experience.**

MiniBanana OS is an experimental, keypad-first Linux system for the Nokia 8110 4G (`nokia-argon`). Formerly Bananarchy Minimal, it builds on [Bananarchy](https://code.luxferre.top/luxferre/bananarchy) by Luxferre to provide a lightweight, terminal-only feature-phone experience without a graphical desktop.

## Features

- Retro fullscreen terminal UI with pixel-style icons, softkeys and physical keypad navigation.
- Configurable fullscreen TUI lock: short power press or keypad-cover closure blanks the backlight; opening the cover or pressing power wakes the previous screen directly when no credential is configured, or the authentication screen when one is set. Settings > Lock screen offers optional numeric 4–8 digit PIN setup, independent cover/power triggers and a locked-screen timeout (no default credential). New PIN creation is restricted to Settings, except authenticated legacy-password migration. This is not system-wide authentication.
- Settings > Display offers configurable inactivity dimming (default 30 seconds), screen timeout (default 60 seconds), keypad wake and brightness. The optional PIN still applies after automatic sleep.
- Notes and Browser are direct Home menu entries after Power; Browser offers manual HTTPS addresses and a built-in Google bookmark. The original nine numeric shortcuts are retained.
- Settings > About shows the device, installed base version, running kernel and architecture, and upstream credits.
- Multi-tap text entry, local contacts, phone and messaging interfaces, battery and numeric WLAN/primary-SIM reception in a dual-slot status header (unavailable and unverified VoLTE values are marked unknown).
- Manual modem control: OFF at every boot; startup verifies ModemManager readiness and attempts rollback on failure or interruption; the minimal UIM startup skips upstream detached registration and redundant USB gadget setup; the modem menu exposes only Enable modem while off, and SIM selection, radio modes and operator selection while on.
- Verbose command results use a compact 12-pixel Terminus font when supported; menus, lock screen and the root terminal retain their original fonts.
- WLAN management (only Enable WLAN when off; connection options when on), on-demand mobile hotspot, conditional WLAN repeating and IPv4 USB tethering.
- Local Linux terminal and public-key-only root SSH over USB. Device status > SSH fingerprint shows the full ED25519 SHA-256 host-key fingerprint for verification without the phone terminal.
- Alpine-based ARMv7 userspace, OpenRC and the inherited patched Linux 6.12.1-msm8916 kernel.
- Native Linux-host image builder without Docker or QEMU, with a numbered shell-menu fallback on the phone.

These features are implemented, but physical-device validation is ongoing. Multi-tap input is not predictive T9, and WLAN repeating depends on firmware support for concurrent station/AP operation.

## Target device

| Item | Target |
| --- | --- |
| Phone | Nokia 8110 4G |
| Codename | `nokia-argon` |
| Architecture | ARMv7, hard-float |
| Display | 240 × 320, physical keypad |
| Bootloader requirement | Existing compatible LK2nd installation |
| Hostname | `minibanana` |

Other Bananarchy-supported phones are outside the scope of MiniBanana OS.

## Build

Use a trusted source checkout on x86_64 Ubuntu. The builder uses a temporary Alpine chroot with private mount/PID namespaces, requires elevated privileges and is not a security sandbox.

Install host dependencies:

```sh
sudo apt install curl ca-certificates openssh-client util-linux mount coreutils tar gzip sudo gcc-arm-linux-gnueabihf libc6-dev-armhf-cross
```

From the repository root, with your existing SSH **public** key:

```sh
./rebuild-minibanana.sh ~/.ssh/bananarchy-minimal.pub
```

The legacy `rebuild-minimal.sh` launcher remains available. The builder does not write phone storage.

| Output in `images-minimal/` | Purpose |
| --- | --- |
| `minibanana-os-nokia-argon.img` | Main userdata ROM image |
| `boot-minibanana-os-nokia-argon.img` | Diagnostic boot image, not a userdata ROM |

See [MINIMAL.md](./MINIMAL.md) for the complete build guide, controls, command reference and limitations.

### Experimental matched MSS ROM pair

After the separate native MSS clock control/experiment full-module pair passes, use `scripts/build-minimal-mss-rom-pair.sh` with its `full-pair.*` report directory and the existing SSH public key. It uses the native builder once for a shared base rootfs and generates separately verified images in a new sibling workspace, not `images-minimal/`. See [MINIMAL.md](./MINIMAL.md#matched-rom-pair-host-only) for prerequisites, checks and limitations. This does not install either ROM or establish modem reliability.

## MiniBanana OS Toolkit

The companion [MiniBanana OS Toolkit](https://github.com/jpeevi/minibanana-toolkit) provides ROM inspection, preparation, installation safeguards and device diagnostics. It supports both MiniBanana OS and the previous Bananarchy Minimal image identity.

The normal installation workflow targets userdata only. Installing a ROM replaces existing userdata, including personal data. Retain a known-working image and back up important files. Do not overwrite the bootloader, modem, calibration or other factory partitions.

## Security and limitations

- USB SSH is key-only; the builder installs the owner's public key and the toolkit does not patch SSH configuration.
- The minimal builder copies project overlays without inheriting checkout owners or writable group/other permissions. It preserves unrelated package metadata and checks overlay paths, privileged parents and SSH-key ownership in the staging tree and resulting ext4 image. Rebuild earlier images with inherited host ownership; do not reuse their preparation receipts.
- Physical access grants access to the local root terminal; the TUI PIN is not a system-wide access control.
- Factory modem storage remains read-only through the RMTFS configuration.
- A physical SIM initialization test reproduced a GSM modem firmware crash; suppressing the detached startup worker addresses the observed service lifecycle defect, not the firmware fault. Automatic carrier registration after this change is unverified.
- Cellular and sharing services are disabled at boot. SIM registration, calls and audio, SMS, mobile data, live sharing and the new image's physical boot and rendering still require hardware verification.
- This is an experimental system, not a validated daily-use or recovery OS. Do not depend on it for essential or emergency communication.

## Modem investigation — 16 December 2026

The Nokia Argon GSM firmware crash remains unresolved: requesting DMS online reproduced `rfgsm_msm_init` error 157 from `rxlm_update_stat`, including without a SIM. Matched native kernel/ROM experiments restoring the MSS AXI clock parent and, separately, retaining the Boot ROM AHB clock both reproduced the fault. Neither experimental clock change is a production fix or should be merged into the normal kernel.

The final passive hardware diagnostic passed: all 18 file-backed loadable modem segments matched their ELF program headers and sizes; the absent segments are zero-fill and the one-byte segment is non-loadable. The loader's `dirname` warning is cosmetic on Argon (no `firmware-name` property, correct runtime firmware path). RMTFS 1.3-r0 ran non-verbosely with `-s -P -r`, returned no logged errors, and both read-only DMS queries succeeded. The modem reported `shutting-down` mode and firmware revision `MPSS.JO.3.0.c4-00102-8909_GEN_PACK-1`. No new fatal IRQ or crash log entries appeared; graceful shutdown and independent SSH checks confirmed MSS offline, RMTFS stopped and factory mounts read-only. The SSCTL shutdown timeout and WCNSS sysmon warnings remain; neither is established as the cause.

Passive initialization does not establish online RF, NV/calibration integrity or modem hardware health. Investigation is suspended pending actionable reference evidence; keep the modem OFF by default, preserve read-only RMTFS and factory partitions, and do not repeat speculative activation or clock changes. The matched experimental ROMs are not daily-use releases.

## Testing

Run the host regression suite from the repository root (native GCC with static libc and Python 3 required):

```sh
sh minimal/tests/check.sh
```

Verification recorded on 15 December 2026, for OS commit `3f1d2ac` and companion toolkit commit `e0db588`:

| Check | Result |
| --- | --- |
| OS host regression suite | Passed |
| Terminal UI layout checks (22 menus) | Passed |
| Modem control and sharing tests | Passed with mocked hardware operations |
| ARMv7 image build | Passed |
| Boot/root filesystem and image layout checks | Passed |
| Companion toolkit regression suite | 62/62 passed, including real filesystem integration |
| Physical-device verification of the rebranded image | Pending |

Host tests and a successful build do not establish physical-device reliability.

## Heritage and acknowledgements

MiniBanana OS exists because of the substantial work of **[Luxferre](https://luxferre.top)** and the **[Bananarchy project](https://code.luxferre.top/luxferre/bananarchy)**. It is a separate minimal profile, derived from Bananarchy revision `6785c13328e98667711914c605c0bb57cb1807cf`, rather than a replacement for upstream Bananarchy or its full desktop distribution.

We acknowledge the upstream kernel, device support, bootloader work, modem integration, build infrastructure and documentation that make this project possible. We also thank the Alpine Linux, postmarketOS/Nura, Linux and LK2nd contributors and the maintainers of the other third-party components used in the system.

The original Bananarchy documentation remains available in this repository for reference and historical continuity:

- [The Bananarchy Manifesto](./MANIFESTO.md) — upstream vision and philosophy, by Luxferre.
- [Upstream manual](./MANUAL.md), [SDK](./SDK.md) and [changelog](./CHANGELOG.md) — documentation for the original full-ROM distribution, not MiniBanana OS release claims.
- [Original upstream project](https://code.luxferre.top/luxferre/bananarchy) — upstream source and releases.

As stated in the original project credits, the Bananarchy-specific components were initially created by Luxferre and released into the public domain without warranties. Alpine Linux, postmarketOS/Nura and other third-party components retain their respective licensing terms. This project does not claim ownership of upstream work or change those terms.
