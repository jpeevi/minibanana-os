# MiniBanana OS — Nokia 8110 4G (nokia-argon)

Formerly Bananarchy Minimal, this experimental terminal-only profile is based on upstream Bananarchy revision `6785c13328e98667711914c605c0bb57cb1807cf`. The existing full-ROM builder, kernel and bootloader artifacts are unchanged. The minimal builder never writes phone storage.

## Build on x86_64 Ubuntu (no Docker or QEMU)

The launcher uses a temporary, checksum-checked Alpine 3.24.0 x86_64 rootfs and a root chroot in private mount/PID namespaces. It cross-compiles the small keypad bridge and terminal UI using the Ubuntu ARM hard-float compiler. Only trust source trees and package repositories you intend to run as root. The chroot is not a security sandbox. Allow several GB of free disk space in `/var/tmp` and the project directory. Install host prerequisites:

```sh
sudo apt install curl ca-certificates openssh-client util-linux mount coreutils tar gzip sudo gcc-arm-linux-gnueabihf libc6-dev-armhf-cross
```

From the complete project root, use the existing SSH public key, or generate a new passphrase-protected key if necessary:

```sh
./rebuild-minibanana.sh ~/.ssh/bananarchy-minimal.pub
```

The image builder uses upstream patched Linux 6.12.1-msm8916, Argon DTB, matching modules and factory firmware loader. Each image has distinct boot/root UUIDs. Outputs are `images-minimal/minibanana-os-nokia-argon.img` (MBR/ext2/ext4) and `images-minimal/boot-minibanana-os-nokia-argon.img` (diagnostic boot image). Back up the existing installation; verify the new image before considering deployment. Do not overwrite bootloader, modem, calibration or other factory partitions. A spare SD with existing lk2nd is preferred when available. This is not a validated daily-use or recovery OS.

The legacy `rebuild-minimal.sh` launcher still works and produces the new filenames. Existing SSH keys, USB address, partition labels, internal `minimal-*` commands, base OS `ID`/`VERSION_ID`, and the `images-minimal/` directory are unchanged. New builds set hostname `minibanana`, `/etc/issue` and release display name to MiniBanana OS. Use the companion toolkit update, which accepts both old and new identities and ZIP filenames. No bootloader or early boot splash assets are changed.

## Console and keypad

After OpenRC initializes, tty1 starts the fullscreen retro terminal UI (`minimal-tui`). It uses C, ANSI escape sequences and termios, without a graphical framework. The original numbered shell menu remains as a fallback if the new UI fails to launch. The UI measures the terminal size, uses the installed regular-weight Terminus 18-pixel monospace font (approximately 24 columns by 17 rows on Argon), uses the same nine-slot adaptive grid in every menu and confirmation (short lists leave unused slots empty; long lists scroll), and highlights the entire selected row. It temporarily adds original pixel icons in a fixed one-cell column with one space before every unnumbered label, including submenu and WLAN scan results. If the larger font is rejected, it falls back to the existing font and icons, or text markers if augmentation fails. The original font is restored for terminal access and on ordinary exit. Physical font rendering and softkeys still require on-device testing.

- Main and submenus: Up/Down to highlight, center or left softkey to select, digits for direct selection, right softkey or `0` to go back. Call key returns to the main menu (Ctrl+C in the shell). Option `8` opens the local root shell; type `exit` to return.
- Text fields: automatic numeric/text mode, `#` cycles `abc`, `ABC`, `123`, `Abc` (first letter capitalized); the header displays the keypad daemon's reported mode. `2`–`9` cycle letters within 700 ms; wait or press another key to commit. `0` gives space/zero, `1` punctuation/digit, `*` asterisk. The editor supports left/right cursor movement, Down or Backspace to delete, Up for a symbol menu, left softkey/OK to accept, right softkey to cancel. Pending letters are displayed after commit, not during the multi-tap interval. This is multi-tap input, not dictionary-predictive T9.
- Status header: time, battery percentage, WLAN link state, sampled signal when modem is ON, input mode and most recent call/SMS event. Unknown values are shown rather than guessed. Signal is refreshed when entering main or cellular menus. The notification badge is cleared on entry to its corresponding menu; it is not an unread count.
- WLAN scan shows selectable SSIDs; manual entry is also available. Password entry is masked and sent to the phone wrapper over stdin. The wrapper passes a nonempty password to `nmcli` as an argument, which may briefly be visible to local process inspection; use the existing `wifi connect SSID` interactive terminal command if that is a concern. This first UI supports ordinary open/password networks; enterprise and advanced connection workflows remain CLI tasks.
- Lists/results are scrollable, control characters are sanitized, and operations have explicit success/failure screens and confirmations for modem toggle, dialing, SMS and power. Calls and inbox still use numeric IDs shown by the existing backend. Long operations may take time; the screen shows a working message while waiting.
- The keypad grabs only the matrix device; power, lid and other inputs are untouched. Anyone physically holding the phone has unrestricted root shell access; there is no local PIN. USB SSH remains key-only. Display timing, key mappings and font behavior are not yet proven on Argon for this update.

## Main menu and modem power

| Option | Function |
|---|---|
| 1 | Phone, calls, network, mobile data |
| 2 | Messages |
| 3 | Contacts |
| 4 | Connectivity (WLAN, hotspot, repeater, USB tethering) |
| 5 | Toggle modem |
| 6 | Battery, uptime, signal when available |
| 7 | Keypad and CLI help |
| 8 | Terminal (exit returns to menu) |
| 9 | Reboot, power off, reboot to Fastboot, or Recovery via Fastboot, with confirmation |

The Power menu uses the existing `leds-msm8905-torch` reboot-mode module to request `bootloader`, then calls the normal reboot command. If the module or mode parameter is unavailable it reports an error instead of silently doing a normal reboot. The module does not implement a direct recovery target: choose **Reboot to recovery**, confirm, then select Recovery mode in lk2nd (a compatible recovery image must already be installed). No raw partition writes or forced reboot are used. Both special reboot paths require hardware verification.

The modem stack is not enabled in any OpenRC boot runlevel. `minimal-modem on` starts RMTFS, WWAN port activation, UIM selection, ModemManager, q6voiced and notifications in order; `minimal-modem off` stops them in reverse order. RMTFS retains its read-only configuration and existing modem synchronization flag. `minimal-modem status` checks the specific Argon MSS remoteproc (`4080000.remoteproc`) and OpenRC service states: `OFF` requires offline and all six services inactive; `ON` requires the processor running and all six services started; `PARTIAL` or `UNKNOWN` means the expected state could not be confirmed. `ON` does not imply SIM registration or working audio. The main menu toggle does not persist across reboot. Cellular functions are unavailable until the stack is on. Wi-Fi and USB SSH remain independent. The first manual modem start may take time because the existing modem initialization scripts have retry loops; no modem firmware, kernel or calibration changes were made. Actual remoteproc shutdown, boot time, Wi-Fi independence and SIM/call behavior require on-device verification. Do not rely on this OS for essential or emergency calls.

## Connectivity and sharing

Option 4 opens Connectivity: WLAN networks, Mobile hotspot, WLAN repeater, USB tethering, and Connection status. Existing `wifi` CLI command names are unchanged. Sharing is IPv4-only, off on boot, and limited to one active mode at a time. Mobile hotspot requires the modem to be enabled and a working default mobile-data route; it temporarily takes WLAN out of NetworkManager control and restores the previous WLAN profile on stop. WLAN repeater requires an existing 2.4 GHz station connection, a reported concurrent managed/AP interface combination, and successful virtual AP creation on the same channel. If the firmware does not support this, it fails without intentionally disconnecting the upstream station. Both AP modes require an SSID and an 8–63-character ASCII WPA2 passphrase, entered in a masked field. Passphrases are read on stdin and stored only in a restricted temporary hostapd configuration, removed after start or cleanup. No default hotspot password is installed.

USB tethering shares the active mobile or WLAN IPv4 default route via the existing `usb0` gadget and `172.16.42.1` phone address; the existing key-only SSH rule for `172.16.42.0/24` is preserved. While enabled, dnsmasq replaces any existing initramfs DHCP daemon for the `172.16.42.2` client address and advertises router/DNS options. Renew the laptop's DHCP lease if needed. Stopping restores the previous DHCP daemon if it was active. No USB profile reactivation or gadget rebind is performed, but continuous SSH access is not yet verified. AP and USB sharing use a dedicated nftables table and restore the prior IPv4 forwarding setting when stopped. No IPv6 sharing is implemented. Status reports partial/unavailable if the selected route or daemons disappear; stop sharing before changing the upstream. `minimal-sharing status` and `minimal-sharing off` also work from the local terminal. `iw`, `hostapd`, `dnsmasq`, and `nftables` are added to the minimal image; the already installed `font-terminus` is made explicit. No sharing service is enabled in boot runlevels.

Hardware AP/repeater capability, DHCP/DNS/NAT, actual SSH continuity, console-font ioctl and ARM image build remain unverified. The host tests exercise isolated mocked network operations and a 24-column × 17-row PTY, not live network traffic. The numbered shell fallback retains ordinary WLAN operations; sharing is accessible from the TUI or CLI helper.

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

Use `minimal-modem on` to start the modem stack, then `network on` before scanning if the cellular radio is disabled. SIM and supported carrier coverage are required. The wrappers refuse ambiguous modem selection and propagate tool failures. Wi-Fi is managed by NetworkManager with wpa_supplicant. D-Bus call/SMS events update the TUI status marker instead of writing over the screen; no separate ring daemon is provided. Contacts are local (not SIM-synchronized), and SMS is single-line. Calls use ModemManager, upstream q6voiced config and experimental analog mixer routing; remote hangup does not automatically reset the mixer. VoLTE/IMS, emergency calls, automatic ring audio, SIM PIN workflows, multiple simultaneous calls, cellular data stability and all physical telephony functions remain unverified. Carrier support may require IMS, which this profile does not ship. Do not rely on it for emergency or essential calls. The previous no-SIM test detected the modem after two firmware crashes; the crash cause is unresolved. Factory RMTFS writes stay disabled. The upstream modem helpers also contain optional Python paths not shipped in this profile, so their dependent features are not guaranteed.

## Testing and recovery

Host-only tests (require native GCC, static libc and Python 3):

```sh
sh minimal/tests/check.sh
```

A successful host test does not prove an ARM build or a bootable image. On device verify boot into the fullscreen menu with modem `OFF`, keypad modes, submenu navigation, terminal entry/exit, `rc-status`, `phone help`, `wifi scan`, Wi-Fi connection and USB SSH. Verify option 5 starts and stops the exact modem remoteproc and that Wi-Fi remains working; reboot and confirm modem `OFF` again. SIM, calls (both directions/audio), SMS and mobile data can be tested separately. Keep a separate working phone for essential communication. Preserve the previous working image or a backup. Do not flash an unverified new build automatically.

```sh
ssh -i ~/.ssh/bananarchy-minimal root@172.16.42.1
```

Check the new host key fingerprint through a trusted local console before accepting a changed SSH host key. Use `cat /var/log/rc.log`, `rc-status`, `mmcli -L`, `nmcli device status`, and `dmesg` for diagnostics. Redact IMEI, IMSI, ICCID, Wi-Fi credentials, phone numbers and private logs before sharing. Full ARM image build, physical terminal rendering, input, Wi-Fi and telephony verification are pending for this update.
