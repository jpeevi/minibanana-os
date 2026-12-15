# Bananarchy Minimal — Nokia 8110 4G (nokia-argon)

Experimental terminal-only profile based on upstream revision `6785c13328e98667711914c605c0bb57cb1807cf`. The existing full-ROM builder, kernel and bootloader artifacts are unchanged. The minimal builder never writes phone storage.

## Build on x86_64 Ubuntu (no Docker or QEMU)

The launcher uses a temporary, checksum-checked Alpine 3.24.0 x86_64 rootfs and a root chroot in private mount/PID namespaces. It cross-compiles the small keypad bridge using the Ubuntu ARM hard-float compiler. Only trust source trees and package repositories you intend to run as root. The chroot is not a security sandbox. Allow several GB of free disk space in `/var/tmp` and the project directory. Install host prerequisites:

```sh
sudo apt install curl ca-certificates openssh-client util-linux mount coreutils tar gzip sudo gcc-arm-linux-gnueabihf libc6-dev-armhf-cross
```

From the complete project root, use the existing SSH public key, or generate a new passphrase-protected key if necessary:

```sh
./rebuild-minimal.sh ~/.ssh/bananarchy-minimal.pub
```

The image builder uses upstream patched Linux 6.12.1-msm8916, Argon DTB, matching modules and factory firmware loader. Each image has distinct boot/root UUIDs. Outputs are `images-minimal/bananarchy-minimal-nokia-argon.img` (MBR/ext2/ext4) and `images-minimal/boot-bananarchy-minimal-nokia-argon.img` (diagnostic boot image). Back up the existing installation; verify the new image before considering deployment. Do not overwrite bootloader, modem, calibration or other factory partitions. A spare SD with existing lk2nd is preferred when available. This is not a validated daily-use or recovery OS.

## Console and keypad

After OpenRC initializes, tty1 is cleared and a local root BusyBox shell starts. This means anyone physically holding the phone has unrestricted shell access; there is no local lock or PIN. USB SSH remains key-only and restricted by the existing local address and source subnet. The display may show startup messages before the shell clears it. The following multi-tap mapping is based on the Argon device tree and must be verified on hardware:

- `2`–`9`: cycle letters on repeated presses within 700 ms; wait or press another key to commit.
- `0`: space/zero; `1`: punctuation/digit; `*`: asterisk; `#`: cycle lowercase → uppercase → numeric → lowercase. No on-screen mode indicator or pending-character preview yet.
- D-pad: normal movement; center: Enter; backspace: normal deletion; left softkey: Tab; right softkey: Escape; call key: Ctrl+C (terminal interrupt, not direct dialing).
- US console layout assumed. Only the matrix keypad is grabbed; power, lid and other physical inputs are left untouched. SSH remains available if the keypad fails.

## Phone commands

| Command | Purpose |
|---|---|
| `phone help` | Show commands |
| `wifi on`, `wifi scan`, `wifi connect "SSID"` | Enable, list, connect; prompts for Wi-Fi password without placing it in arguments |
| `wifi status`, `wifi disconnect`, `wifi off` | Inspect and control Wi-Fi |
| `network on`, `network scan`, `network select 40401`, `network auto` | Enable cellular, scan, register by MCC/MNC, return to automatic selection |
| `network mode 2g`, `network mode 3g`, `network mode 4g`, `network mode 2g3g`, `network mode auto` | Request supported radio modes; modem may reject unsupported combinations |
| `network status`, `network off`, `signal` | Inspect/disable cellular and display signal |
| `call NUMBER`, `calls`, `answer CALL_ID`, `hangup CALL_ID` | Create/start, list, accept and end calls; use IDs reported by `calls` |
| `phone audio-reset` | Reset the experimental earpiece/microphone route after a remote hangup or audio failure |
| `sms NUMBER`, `inbox`, `inbox SMS_ID` | Prompt for a single-line message, list/read SMS |
| `data on APN`, `data status`, `data off` | Control the dedicated `minimal-cellular` profile; use your carrier's APN |
| `battery`, `contacts list`, `contacts add "NAME" NUMBER`, `contacts find NAME` | Battery and local contact file |

Use `network on` before scanning if the modem is disabled. SIM and supported carrier coverage are required. The wrappers refuse ambiguous modem selection and propagate tool failures. Wi-Fi is managed by NetworkManager with wpa_supplicant. D-Bus call/SMS object notifications write a short alert to tty1, but no separate ring daemon or SMS contents are rendered. Contacts are local (not SIM-synchronized), and SMS is single-line. Calls use ModemManager, upstream q6voiced config and experimental analog mixer routing; remote hangup does not automatically reset the mixer. VoLTE/IMS, emergency calls, automatic ring audio, SIM PIN workflows, multiple simultaneous calls, cellular data stability and all physical telephony functions remain unverified. Carrier support may require IMS, which this profile does not ship. Do not rely on it for emergency or essential calls. The previous no-SIM test detected the modem after two firmware crashes; the crash cause is unresolved. Factory RMTFS writes stay disabled. The upstream modem helpers also contain optional Python paths not shipped in this profile, so their dependent features are not guaranteed.

## Testing and recovery

Host-only tests (require native GCC):

```sh
sh minimal/tests/check.sh
```

A successful host test does not prove an ARM build or a bootable image. On device verify display, keypad modes and shell entry, `rc-status`, `phone help`, `wifi scan`, Wi-Fi connection, USB SSH, then insert a SIM to test cellular registration, calls (both directions/audio), SMS and mobile data. Keep a separate working phone for essential communication. Preserve the previous working image or a backup. Do not flash an unverified new build automatically.

```sh
ssh -i ~/.ssh/bananarchy-minimal root@172.16.42.1
```

Check the new host key fingerprint through a trusted local console before accepting a changed SSH host key. Use `cat /var/log/rc.log`, `rc-status`, `mmcli -L`, `nmcli device status`, and `dmesg` for diagnostics. Redact IMEI, IMSI, ICCID, Wi-Fi credentials, phone numbers and private logs before sharing. Full ARM image build, physical terminal rendering, input, Wi-Fi and telephony verification are pending for this update.
