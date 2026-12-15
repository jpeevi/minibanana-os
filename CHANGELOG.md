# Bananarchy Linux changelog

This file tracks public release builds of **Bananarchy Linux**.

Release versions follow the `<year-letter><MM><DD>` format (where `2026` is `a`, followed by the two-digit month and day).

**Current device builds (`a1205` — codename `airtrain`)** — available in the [shared download folder](https://drive.google.com/drive/folders/1jS68CQbKJPrNM7MZgV64qi6penY5g1nM?usp=sharing):
- **Nokia 8110 4G (`nokia-argon`)** — `bananarchy-nokia-argon-a1205-airtrain.zip`
- **Nokia 2720 Flip (`nokia-beatles`)** — `bananarchy-nokia-beatles-a1205-airtrain.zip`
- **Nokia 800 Tough (`nokia-coconut`)** — `bananarchy-nokia-coconut-a1205-airtrain.zip`
- **Nokia 8000 4G (`nokia-sparkler`)** — `bananarchy-nokia-sparkler-a1205-airtrain.zip`

---

## Upcoming build `a1220` — codename `nelson`

Development build targeting **Nokia 8110 4G (`nokia-argon`)**, **Nokia 2720 Flip (`nokia-beatles`)**, **Nokia 800 Tough (`nokia-coconut`)**, and **Nokia 8000 4G (`nokia-sparkler`)**, introducing the **XYab** offline Yabasic IDE, adaptive menu ordering, the **XRPN** programmable scientific calculator, a QR code scanner, and the **BAuth** encrypted 2FA authenticator, alongside wired headset, VoLTE, flip display, SMS, and audio/hotspot fixes.

- **Offline Yabasic IDE (`xyab`)**: added an on-demand Yabasic 2.91 IDE integrated with `xfiles` for creating, editing, and running `.yab` scripts at `0 MB` idle RAM. Includes `#YAB` keypad prediction across all Yabasic keywords, NeoUI/NeoNet SDK functions, and user `sub`s (with segment-initials shortcuts and interactive `*` `Next:` suggestion picking), theme-aware syntax highlighting, 2-space auto-indentation, automatic function `()`, a 6-tab SDK catalog, starter templates, offline syntax checking, direct launching for NeoUI apps, and responsive X11 graphics window support.
- **Adaptive System & Apps menus**: sorted items in the main **System menu** and **Apps** submenu by how often (and how recently) you open them, and placed frequently used items first in search results while keeping active call/timer/alarm/notification actions pinned at the top and **System Menu** / **Close Menu** at the bottom.
- **XRPN programmable scientific calculator (`xrpn`)**: added an on-demand RPN scientific calculator designed for 12-key keypads with `#`-cycled `[f]`/`[g]` shifts and a 6-tab function palette. Supports a 4-register `X-Y-Z-T` stack (with persistent `T` and `LASTx`), `DEG`/`RAD`/`GRAD` trig and hyperbolic functions, logarithms/powers, polar/rectangular and `HMS` conversions, combinatorics, 20 memory registers (`R00`–`R19`) with storage arithmetic, 2-variable statistics and linear regression, and a 100-step program editor/runner with `.rpn` file save/load.
- **QR code scanner (`xqr`)**: added a live camera and image-file QR scanner (`xfiles` **Scan QR Code**) with torch, zoom, and dark/low-contrast recovery. Offers to open links directly in **Webarchy** or **Kopher**, passes `otpauth://` setup codes straight to **BAuth**, and displays raw text or binary hex dumps with clipboard copy and `~/qr_scans.txt` export.
- **BAuth 2FA authenticator (`xbauth`)**: added an offline TOTP/HOTP 2FA authenticator (`SHA1`/`SHA256`/`SHA512`) supporting manual Base32/clipboard setup or QR scanning via `xqr`. Accounts are stored in an `AES-256-GCM` encrypted vault unlocked with a dedicated Master PIN that is required to differ from the phone's login and duress passcodes.
- **Nokia 2720 Flip wired headset detection (`0017`)**: fixed 3.5 mm headphone jack detection after boot on PM8909 `CONGA` hardware revisions (including **Nokia 2720 Flip `TA-1175` EU**).
- **Carrier VoLTE `auto` support & LTE persistence**: enabled automatic VoLTE activation on carriers that require IMS despite advertising Combined EPS+CSFB attach (such as Free Mobile France, skipping Wi-Fi standby 2G parking unless VoWiFi is registered), serialized modem carrier-profile loading to prevent `QMI_PDC` races, improved cold-boot SIM readiness, and preserved LTE capability across reboots unless a non-LTE radio mode was explicitly chosen.
- **Flicker-free Nokia 2720 Flip lid transitions**: avoided touching the external cover SPI mux on dark flip closes when the cover never lit, sequenced backlight and DPMS transitions cleanly in `bananarchy-lid` and `dwm`, and eliminated panel flashes when opening or closing the flip.
- **VoLTE duplicate SMS filtering & unified message threads**: filtered duplicate incoming SMS retries over VoLTE and merged national (`06...`) and international (`+33...`) numbers for the same subscriber into a single conversation thread and contact match across `xsms` and contacts.
- **`xmusic` output switcher & `xnetworks` Hotspot Setup**: added an `Options` menu on the Left softkey in `xmusic` for one-step Speaker / Headphones / Bluetooth output switching, Repeat, Shuffle, and Queue access, plus an interactive **Hotspot Setup** dialog (SSID, WPA2 password, and IPv6 mode) in `xnetworks`.
- **Verified target images (`--mkinitfs`)**:
  - `nokia-argon`: `images/bananarchy-nokia-argon.img`: `10eed98cdc53cc046362785dd7a21c19aa035cd38750ad896147a299901755a4`.
  - `nokia-beatles`: `images/bananarchy-nokia-beatles.img`: `d1249af971d534601803991dd0ec45ac968ceb5b61ce8287a56c0465011dd9f4`, `images/boot-bananarchy-nokia-beatles.img`: `5a14afe82b4ec5ffe41b410c1042ed8d23670881e64a8349f4f7bb7da0ff8d1b`, `images/boot-lk2nd-nokia-beatles-display.img`: `f13db705a714aaebd2d8fcc2e0f7266d0e40268c0a276208117dfdf9d8f45351`.
  - `nokia-coconut`: `images/bananarchy-nokia-coconut.img`: `23e554781eaed1d7254afe4d707eedb28beb633d5851d085a50c1ec7827d1f27`, `images/boot-bananarchy-nokia-coconut.img`: `6c75bfdd03ee961f764da877c36c28b479a7bf90b6e8a561da3d5419e5fe6342`, `images/boot-lk2nd-nokia-coconut-display.img`: `9a5bd2da6cfd95c745d9c1acb2e3bc61afa339824810e3d160bf079e17b23192`.
  - `nokia-sparkler`: `images/bananarchy-nokia-sparkler.img`: `7886ee2ce04513f7a56fc32ba5f960f340feba5257aca7a023781b697dbf396d`, `images/boot-bananarchy-nokia-sparkler.img`: `54625a0ce3bdfea4e3c482471122633e9f812fdf85651d3b45fa15a7f830c0f0`, `images/boot-lk2nd-nokia-sparkler-display.img`: `120ade81bc5416263a1afd95a29981675358b98516e105e5ed611edf258a29f7`.

---

## Build `a1205` — codename `airtrain` (2026-12-05)

This release ships across all four hardware-verified targets — **Nokia 8110 4G (`nokia-argon`)**, **Nokia 2720 Flip (`nokia-beatles`)**, **Nokia 800 Tough (`nokia-coconut`)**, and **Nokia 8000 4G (`nokia-sparkler`)** — adding scheduled alarms and calendar organization, vCard support, True Airplane Mode, a universal Wi-Fi Hotspot with automatic IPv6/IPv4 handling, native VoLTE/MCFG carrier profile matching, and charger/display reliability fixes.

- **Alarm Clock (`xalarm`) & Calendar (`xcalendar`)**: added a scheduled alarm clock (repeatable weekdays, snooze presets, and customizable audio or monophonic ringtones with Speaker-LRA filtering) alongside a NeoUI monthly/agenda calendar with `.ics`/`.vcs` import and export. Both sleep at 0% idle CPU (`--preload` exits immediately when unarmed), wake above the passcode lockscreen without unlocking, alert on the 2720 Flip outer cover display (`Volume` snoozes, `Power` dismisses), and step immediately on time/NTP changes.
- **Contacts vCard (`.vcf`) import & export**: added pure C++20 vCard 2.1/3.0/4.0 parsing and serialization in `xcontacts` and `xfiles` (including Quoted-Printable and UTF-8 Base64 decoding) for single-contact and full-phonebook backup, honoring Duress Mode sandboxing.
- **True Airplane Mode & separate Cell-Off Mode (`/usr/bin/bananarchy-airplane-ctl`)**: added persistent **Airplane Mode** (cutting Cellular RF, Wi-Fi, and Bluetooth together and blocking wireless re-enablement until disabled) and separate **Cell-Off Mode** (disabling only cellular radios) across `xnetworks`, `Config`, status bars, and the 2720 Flip cover display.
- **Universal Wi-Fi Hotspot & USB tethering reliability**: added `/usr/bin/bananarchy-hotspot` (`hostapd` WPA2-PSK AP on `wlan0` with toggle controls in `xnetworks`), supporting automatic IPv6 ULA/RA/NAT66 (`IPV6_MODE=auto|on|off`) when an upstream global IPv6 route exists and `filter-AAAA` IPv4-only fallback otherwise. Fixed `usb0` hotplug/unplug coexistence (`sync-usb`), isolated `table inet bananarchy_tether` NAT/MSS routing + dedicated `dnsmasq` DNS/DHCP for USB tethering, and enabled `fq_codel` as the default kernel packet scheduler.
- **VoLTE / IMS registration & automatic `.mbn` carrier matching**: aligned `QMI_IMS`, `QMI_IMSA`, `QMI_PDC`, `QMI_IMSDCM`, and raw `QMI_WDS` PCO/P-CSCF discovery with shipped `libqmi` layouts, upgraded `wwan1` to `bam-dmux` mux binding + `/64` IPv6 policy routing + TCP SIP transport fallback, and added native Qualcomm `MCFG_TRL` parsing with `auto_install_mbn=1` carrier profile discovery (`bananarchy-imsctl auto-match`). Resolved `ModemManager` built-in plugin loading (`libmm-wds-bind.so` static-IP hook) and overlapped ring/audio teardown to speed up incoming call pickup.
- **Custom NTP server configuration**: moved runtime NTP sources into `/etc/chrony/sources.d/10-bananarchy-ntp.sources`, tolerated partial pool resolution, triggered immediate clock stepping on sync, and added **Config -> NTP server** (`bananarchy-time-sync.sh set-server`).
- **Charger reconnect battery indicator (`0016`)**: cleared stale PM8916 VM-BMS FIFO interrupt latches, synced live `USBIN_VALID` online state with `CHG_EN` pulses on idle reconnect in `pm8916_lbc`, and serialized/coalesced udev battery and `xsetroot` statusbar updates so unplug/replug state never freezes until reboot.
- **Display server, WM & audio power refinements**: gated XLibre SPI dirty uploads against active `DPMSModeOn` state, added `dwm` `WMChangeState` and UTF-8 sanitization fixes, batched dirty cell repaints in `st`, and raised PipeWire's idle quantum bounds (`10-bananarchy-power.conf`) to reduce wakeups.
- **Verified archives (`--mkinitfs`)**:
  - `bananarchy-nokia-argon-a1205-airtrain.zip`: SHA-256 `86cc7928b2a38cf1425948ea2463504b2a7a6afac82cd8eab6b919f1ccc0fb06` (`images/bananarchy-nokia-argon.img`: `c3b8f2d0f943fee3f582fb12df7d21eadd516456bdc4e5ffeda64f91712f4aaa`, alongside `bootloader/lk2nd-msm8909.img`).
  - `bananarchy-nokia-beatles-a1205-airtrain.zip`: SHA-256 `47c9df3c9c7d722476cd70c1dc5563c9d6c8f5e9153d378676b04b4a9a76433f` (`images/bananarchy-nokia-beatles.img`: `ce3b330fe977e4406c0328f4195632d14e7bda00b4db8c2379445da9d45ff1f2`, `images/boot-bananarchy-nokia-beatles.img`: `81abb2ec5b14ad09ca1890a756bc51e7d9d4aae5fc39b8cadc3850f72236794d`, `images/boot-lk2nd-nokia-beatles-display.img`: `f13db705a714aaebd2d8fcc2e0f7266d0e40268c0a276208117dfdf9d8f45351`).
  - `bananarchy-nokia-coconut-a1205-airtrain.zip`: SHA-256 `a3833db77f42f7717ec55eb1ed519c848437211be51ab183d9c66e2c06d3cf05` (`images/bananarchy-nokia-coconut.img`: `fb3a8ad1ddd3a4e7ddc86e056f99f9b746e8771f2957a5d4e3fc99a7a11a2ccf`, `images/boot-bananarchy-nokia-coconut.img`: `aa2815294a6710c7cb37298e4ea1557e6b817dd56a98f73aa8ab4a5bc4170fbe`, `images/boot-lk2nd-nokia-coconut-display.img`: `9a5bd2da6cfd95c745d9c1acb2e3bc61afa339824810e3d160bf079e17b23192`).
  - `bananarchy-nokia-sparkler-a1205-airtrain.zip`: SHA-256 `d340ce2c6c3bd8a65667308b14f9831e68fc7204aa20ab5da5361c52978db45f` (`images/bananarchy-nokia-sparkler.img`: `56cafcfad684736c3de9692d6d8fe5efda598913be3bbbaa5240613760d2609f`, `images/boot-bananarchy-nokia-sparkler.img`: `2e8a9989f258c4d621731657d9004511bac89df1bc6df3c0653aea0751bad6ff`, `images/boot-lk2nd-nokia-sparkler-display.img`: `120ade81bc5416263a1afd95a29981675358b98516e105e5ed611edf258a29f7`).

---

## Build `a1125` — codename `ampere` (2026-11-25)

Delivered full-bandwidth 48 kHz WCD/PM8909 audio across all four targets, Qualcomm `.mbn` IMS profile management with 4G-only VoLTE and `SWu` VoWiFi, Dual-SIM LTE data fixes, system-core keypad debouncing, and DSDS + Wi-Fi standby improvements.

- **48 kHz WCD audio, lossless PipeWire downmix, unity gain & jack autodetection (`0015`)**: fixed `msm8916-wcd-digital` register-cache sync resets and MSM8905 `q6afe`/`q6core` clock handling, split PM8909 `CONGA` (`nokia-sparkler`) vs `CAJON_2_0` analog codec init to restore stereo headphone channels and non-boost Class-D Speaker PA, enabled lossless `[ MONO ]` `0.5*FL + 0.5*FR` Speaker/Earpiece downmixing with TPDF dithering (`<= 0 dB` digital gain), and restored low-power MBHC 3-pole/4-pole wired headset autodetection.
- **IMS `.mbn` profiles, VoLTE & `SWu` VoWiFi (`bananarchy-imsctl`, `bananarchy-imsd`, `bananarchy-vowifi`)**: added Qualcomm MCFG `.mbn` ELF32 management in `xmodem` (`3:IMS`) and `xfiles`, `QMI_PDC` loading, isolated `QMI_IMSDCM` (`wwan1`) bearers, and a C++20 `SWu` IKEv2 + `EAP-AKA`/`EAP-AKA'` + ESP + 3GPP SIP + `SMS-over-IP` VoWiFi engine with `AMR-WB`/`AMR-NB` codecs and cellular-first `112`/`911` routing. Both VoLTE and VoWiFi ship in `auto` mode at 0% idle CPU unless on a strictly 4G-only network or explicitly enabled.
- **Dual-SIM LTE data reliability (`libmm-wds-bind.so`)**: preloaded `PRIMARY` `QMI_WDS` subscription binding in `ModemManager` and `msm-modem-uim-selection` so sticky secondary EFS `DDS` state cannot hijack data sessions, promoted Primary GW to `cs-ps`, synced `Profile [1]` APNs directly, fixed cold-boot modem recovery and `nmcli` autoconnect races, and isolated `wwan0` from IMS bearers.
- **System-core keypad debouncer (`0014`) & 8000 4G LRA isolation**: added a zero-latency post-release chatter filter in `drivers/input/input.c` (`/sys/module/input_core/parameters/key_debounce_ms`: `55 ms` on Argon/Sparkler/Leo, `45 ms` on Beatles/Coconut), `50 us` matrix column settle delays, and `300 ms / 25 Hz` X11 repeat tuning; filtered `157 Hz` speaker playback on `nokia-sparkler`/`nokia-leo` while keeping full-range bass on Headphones and Bluetooth.
- **DSDS + Wi-Fi standby refinements**: added Combined EPS/IMSI (`cs_attach`) detection so LTE+CSFB cells stay out of IMS, closed idle QRTR sockets, fixed `QMI_NAS` (`0x0045`/`0x0050`) hysteresis framing, added a `100 MHz` dark-screen CPU OPP floor and MSS/BIMC XO clock unpinning, enabled removable microSD `MMC_CAP_AGGRESSIVE_PM` with `l11` `2.95 V` HPM/LPM load switching, and disabled Bluetooth at boot unless user-enabled.
- **Verified archives (`--mkinitfs`)**:
  - `bananarchy-nokia-argon-a1125-ampere.zip`: SHA-256 `b9c9ee5eca0c81e391dcf57aa84345d5ac3171c61bc9266c6f68b8f9940f0935` (`images/bananarchy-nokia-argon.img`: `34490465fe0f6ec89283495d0c1afc754205cfc8b6048895d8452ab4e677048e`).
  - `bananarchy-nokia-beatles-a1125-ampere.zip`: SHA-256 `a83a8ee617811917f8362dd0dc209bc6edef68b8574556200e09e99c3d5f3ad1` (`images/bananarchy-nokia-beatles.img`: `c77b1fbfff31a08ce34d28ee950ea04211074bf07a2d45c97b7d24dabad178c4`, `images/boot-bananarchy-nokia-beatles.img`: `e42f548a025a1b902995333dedd1b5807a7bf750e758c8aa0ab8843cf45a3227`, `images/boot-lk2nd-nokia-beatles-display.img`: `f13db705a714aaebd2d8fcc2e0f7266d0e40268c0a276208117dfdf9d8f45351`).
  - `bananarchy-nokia-coconut-a1125-ampere.zip`: SHA-256 `8cf1a2421094a6e67b88c3e0a52da2c86bb6c736cc9ace463e467ce83ed8bfdc` (`images/bananarchy-nokia-coconut.img`: `b2189eb9f3be83af33770abce61574047d3232a49760aac4894600f9e5d2b8cd`, `images/boot-bananarchy-nokia-coconut.img`: `379fd1ca70671505520609d4a2745b4eb1784152bbc2dca2d80b438b3d65e382`, `images/boot-lk2nd-nokia-coconut-display.img`: `9a5bd2da6cfd95c745d9c1acb2e3bc61afa339824810e3d160bf079e17b23192`).
  - `bananarchy-nokia-sparkler-a1125-ampere.zip`: SHA-256 `1876e6d6efde402b9d367fc7576e1c1d7c5fe752951c3017d57cc384eb5a6501` (`images/bananarchy-nokia-sparkler.img`: `3ebd73a99f63a849282f84f4aeba08cf499346a600b5adedb66633d1588414db`, `images/boot-bananarchy-nokia-sparkler.img`: `d00909d3b970af8cd93a7e53d3ef6a291b5ed55518ba858aae034439fa2acf02`, `images/boot-lk2nd-nokia-sparkler-display.img`: `120ade81bc5416263a1afd95a29981675358b98516e105e5ed611edf258a29f7`).

---

## Build `a1120` — codename `cocojamboo` (2026-11-20)

Expanded public release support to **Nokia 800 Tough (`nokia-coconut`)** and **Nokia 8000 4G (`nokia-sparkler`)** alongside Argon and Beatles, bringing Bluetooth 5.x/6.x audio and OBEX UI prompts, Quagr encrypted paging, permissionless timers, and 72-hour standby optimizations.

- **Nokia 8000 4G (`nokia-sparkler`) & Nokia 800 Tough (`nokia-coconut`) bring-up**: added layered source `lk2nd` ports (with versionless splash/Fastboot screens), 4-core SMP/`cpufreq` up to `1.267 GHz` (`0013`), calibrated `157 Hz` speaker-LRA haptics, dual-GPIO torch LEDs, fast upright camera captures, Coconut canonicalization (`nokia-tough` alias kept) with 4x6 keypad map (`KEY_DOWN` on `pm8941_resin`) and separate flashlight/camera flash LEDs, and EDL Firehose `rawmode` + `30 s` USB timeout fixes.
- **Bluetooth 5.x/6.x audio, SSP pairing prompts & Android OBEX**: upgraded `bananarchy-bt-obex` to a persistent `"KeyboardDisplay"` pairing agent with `xnetworks` confirmation/PIN dialogs, preferred BR/EDR for Classic headsets vs LE HOGP for keyboards/mice/gamepads, added AVRCP button control in `xmusic`, configured Smartphone CoD `0x5a020c` + L2CAP/RFCOMM OBEX file-receive confirmation dialogs, eliminated `bluetoothd` dual-bearer/LE-Audio CPU spin loops, and switched `ObjectManager` state queries to a single cached helper.
- **Quagr pager (`xquagr`) & keypad timers (`sxmo_timer.sh`)**: added the opt-in `<= 30`-byte SHA-256/XOR `ntfy` pager plugin with closed 2720 Flip cover alerts, and replaced `CLOCK_BOOTTIME_ALARM` timers with permissionless keypad-cancellable timers and `Stop Timer` menu actions.
- **Standby battery (`0012`), microSD & DNS/VPN fixes**: gated codec `s2` bias when idle, added `pm8916_bms_vm` S3 OCV mode, suppressed idle `wcn36xx` scans, wired `sdhci-msm` LDO `set_load` (`vmmc`/`vqmmc`) and camera RPM regulator consumer voting, restored `non-removable` microSD (`mmc1`) boot/rescan detection without polling, fixed NetworkManager `rc-manager=file` + VPN DNS leak prevention (`sync-dns`), and added per-initramfs `depmod` hooks (`10-initramfs-depmod.sh`).
- **Verified archives (`--mkinitfs`)**:
  - `bananarchy-nokia-argon-a1120-cocojamboo.zip`: SHA-256 `09306cee5824fda8bdea0ac316554274d68395510b63a8c0dc2fe404e2646b47` (`images/bananarchy-nokia-argon.img`: `dfd5361d4c38f2a88d45693f7456f7464a89f121ad05e7f8ac0497b498788d20`).
  - `bananarchy-nokia-beatles-a1120-cocojamboo.zip`: SHA-256 `c81f19dbe83165b1b4d9b3f72988481ede716f8041bfe74b3442b4ea8c029500` (`images/bananarchy-nokia-beatles.img`: `83d7369e114b4db90ae3dfeefc88f3aa864bf3283469fe00965addd86fa8751f`, `images/boot-bananarchy-nokia-beatles.img`: `7f21313963f2868349924da0eb8e6a54131de76bd03bdd3a900f6eb68250b3e2`, `images/boot-lk2nd-nokia-beatles-display.img`: `f13db705a714aaebd2d8fcc2e0f7266d0e40268c0a276208117dfdf9d8f45351`).
  - `bananarchy-nokia-coconut-a1120-cocojamboo.zip`: SHA-256 `604ddcd61fb1fb45600adbbd370be2ab88183f1126a82ac1ff7385462977900b` (`images/bananarchy-nokia-coconut.img`: `cf0826eaf298b9161012cad38d66f979af004aeb71f29fa1818f4f7fe222db86`, `images/boot-bananarchy-nokia-coconut.img`: `310169cfb5d434c10a0af56e4185aeea8d74013c0b548ea27ec581236d9ac131`, `images/boot-lk2nd-nokia-coconut-display.img`: `9a5bd2da6cfd95c745d9c1acb2e3bc61afa339824810e3d160bf079e17b23192`).
  - `bananarchy-nokia-sparkler-a1120-cocojamboo.zip`: SHA-256 `a17d9d32657de1feddffcfb15e76f9802e6703729221d3099b6371176ae8b990` (`images/bananarchy-nokia-sparkler.img`: `01860ac705afe193cd5252f0d42907ba35fe98be1a0509097d4994d824d0cb4d`, `images/boot-bananarchy-nokia-sparkler.img`: `7f95573f8caa6b07387836feb52bac9167ad0dede9922fb3b0cbf1eb32ad9119`, `images/boot-lk2nd-nokia-sparkler-display.img`: `120ade81bc5416263a1afd95a29981675358b98516e105e5ed611edf258a29f7`).

---

## Build `a1114` — codename `carbonara` (2026-11-14)

Added MSM8909 interconnect and deep-standby power reductions (`0008`–`0011`), compiled C11 zero-CPU autostart daemons, closed-flip cover call controls on Nokia 2720 Flip, and live timezone propagation without rebooting.

- **Kernel deep-standby & boot fixes (`0008`–`0011`)**: enabled MSM8909 RPM interconnect bus scaling (`19.2 MHz` XO floor), moved OPP `clock-latency-ns` (`100 us`) into child OPP nodes, added WCN3620 screen-off ARP/NS/GTK/BET firmware offloads, unplugged ChipIdea USB PHY shutdown, MIPI DCS `DISPOFF`/`SLPIN` panel sleep, `fw_devlink` / unclaimed RPM clock cleanup, disabled `ttyMSM0` serial console, and switched `zramstart` and `ModemManager` DPM port initialization to reliable defaults.
- **Zero-CPU compiled C11 autostart daemons**: replaced all remaining Python/shell background monitors (`dsds-daemon`, `modemmonitor`, `soundmonitor`, `notifmonitor`, `run-aligned`, and session wait loop) with compiled ARM ELF binaries, and moved `bananarchy-lid`, `bananarchy-volume-keys`, and `bananarchy-bt-obex` to pure `inotify` / `select` waiting with GPU `devfreq` power sync.
- **2720 Flip cover call UI, live timezone sync & Power menu hygiene**: added closed-flip incoming call wakeup with side-button `mute-ring` / `hangup`, active call preservation when opening the flip (`xlocker` `UNGRAB` + `callscreen` `RAISE`), live timezone refresh across all clocks/daemons without reboot, and removed the non-functional `Logout` item from the Power menu (keeping **Reboot to loader**).
- **Verified archives (`--mkinitfs`)**:
  - `bananarchy-nokia-argon-a1114-carbonara.zip`: SHA-256 `0e45d5c892bdfdb33a696235a86993ce48bc92d0dac8f8a9a853661410a47297` (`images/bananarchy-nokia-argon.img`: `7b39e0ef4cbfc169a4fa0eeda5641ed59df7644b5e5265f8f3f5b25e7f3a8e41`).
  - `bananarchy-nokia-beatles-a1114-carbonara.zip`: SHA-256 `59810d8af4982c4bf43908d76303aa88f701721c909c7bf8207f585bcae71bd0` (`images/bananarchy-nokia-beatles.img`: `19f605dbb5a80ca073895a7ed41149a1a7692c79f12f399bff1e61d497daf069`, `images/boot-bananarchy-nokia-beatles.img`: `7920fae28fa3389602be16a02ad7311b50e61c9c205be48f160307d594f65eb6`, `images/boot-lk2nd-nokia-beatles-display.img`: `b5549698c20f4de7603fc746d32bb5baa96ec377e41e74407823c98506fc185d`).

---

## Build `a1111` — codename `lennon` (2026-11-11)

Added full **Nokia 2720 Flip (`nokia-beatles`)** hardware support — source-built display `lk2nd`, firmware loading, closed-flip `240x240` cover display, and strict per-target `lid-profile` isolation — alongside BLE HOGP and GPS time sync fixes.

- **Nokia 2720 Flip (`nokia-beatles`) bring-up & `lk2nd` port**: added `msm-firmware-loader` for WCNSS/modem partitions, 180-degree camera sensor rotation, 25 MHz internal SPI timing to eliminate high-brightness corruption, source-built display `lk2nd` (`/cpus` partial-goods fix + low-bit **Reboot to loader** Fastboot cookie), and `devinfo`-unlocking EDL flashing.
- **Closed-flip `240x240` cover display & instant `SW_LID` handling**: implemented `backend = kernel` closed-only outer GC9305 rendering behind `gpio13` mux selection with active-black internal isolation over the shared `MPP2` backlight, 20 ms hall-sensor debouncing, main-panel lid gating (`bananarchy-lid-gate.sh`), lock-on-open behavior, and `/usr/share/bananarchy/lid-profile` isolation (`slider`, `flip`, `none`) keeping `nokia-argon` unchanged.
- **Connectivity, browser & power reliability**: switched BlueZ to `ControllerMode = dual` with PTY live LE scan discovery (`bananarchy-bt-scan.sh`) for BLE HOGP keyboards/mice, added GPS-only system time sync and multi-modem resolution (`bananarchy-gps-modem.sh`), compiled `gschemas.compiled` and added software renderer fallback for Webarchy on `nokia-beatles`, added a 30 s idle-blank screenlock timer (`bananarchy-idle-lock.sh`), and ensured instant charger plug/unplug icon refreshes.
- **Verified images (`--mkinitfs`)**:
  - `images/bananarchy-nokia-argon.img`: SHA-256 `a93f0dc5a87d30b9084fcc8df97c78e7496ca1564e4855efe12e4696387a7d4d`.
  - `images/bananarchy-nokia-beatles.img`: SHA-256 `7e1a24270e25beedcbc92b3fc8b7f2b314e3c7a9bf7a8e2dbffae1754d1b74c7` (`images/boot-bananarchy-nokia-beatles.img`: `4b190404e8e9b53955a87ff211e0f706e51d08e4df11689cfa5586422e65763d`, `images/boot-lk2nd-nokia-beatles-display.img`: `b5549698c20f4de7603fc746d32bb5baa96ec377e41e74407823c98506fc185d`).

---

## Build `a1108` — codename `dejavu` (2026-11-08)

Opened the official `#bananarchy` IRC channel on Abjects, replaced background polling loops with event-driven NetworkManager and aligned-minute dispatch, and shipped module-ABI-safe kernel and runtime power tuning.

- **Official `#bananarchy` IRC default**: preconfigured `xirc` (`irc.so`) to connect to `irc.abjects.net:6697` (TLS) and auto-join `#bananarchy`.
- **Event-driven network status & NTP synchronization**: replaced the `nmcli device monitor` poller (`sxmo_networkmonitor`) with NetworkManager dispatcher hooks (`30-bananarchy-network-status.sh`), fixed `chronyd` `/var/lib/chrony` driftfile permissions and network-up burst syncing, and added **Config -> Sync net time**.
- **Configurable screen blanking, X11 DPMS & fresh unlock clock**: added **Config -> Screen blank** (`5 min` default), wired X11 `DPMS` + CPU/GPU governor sync (`bananarchy-display-power-sync`), and refreshed the status bar and native desktop clock on unlock and minute boundaries (`sxmo_run_aligned.sh 60`).
- **Kernel/runtime power tuning & DSDS fix**: kept the pmaports module ABI intact while shipping `0006` and `0007` (PM8916 VM-BMS VADC sanity clamp, `wcn36xx` configurable listen interval, `lz4` zram, `vm.compaction_proactiveness=0`, opt-in DSDS secondary SIM parking, PIN-locked SIM provisioning fallback, reproducible initramfs module lists, and `bantam` `c168955`).

---

## Build `a1105` — codename `vendetta` (2026-11-05)

Delivered the Webarchy HTML5 browser and 5-tab Privacy Center, full Bluetooth A2DP/HSP/HFP/HID peripheral support, ZRTP-encrypted SIP and J2ME upgrades, lean pure-X11 clean-clone builds, and battery optimizations.

- **Webarchy & Privacy Center (`xprivacy`)**: added the `webarchy` WebKitGTK browser with Adreno 304 hardware acceleration, bookmarks, and dual navigation modes alongside the 5-tab Privacy Center (`Tor`, `GS-Warp`, `OpenVPN`, `GSocket`, `WireGuard`) with automatic tunneled DNS and zero background overhead when off.
- **Bluetooth audio & HID peripherals (`0005`)**: added A2DP music playback, 8 kHz QDSP6 `INTERNAL_BT_SCO` HSP/HFP voice routing, BLE/Classic HID keyboards (`[KBD]` QWERTY bypass), mice, and `/dev/uinput` gamepads, plus live active connection badges in `xnetworks`.
- **Communications & ReMEdy upgrades**: fixed multi-line Unicode SMS wrapping/scrolling and GSM-7/UCS-2 accounting in `xsms`, added RFC 6189 ZRTP + SRTP voice encryption to `xsip`, and upgraded `ReMEdy` (`remedy`) with a 64 MB mark-and-sweep GC, Nokia `DirectGraphics`, and JSR-75/82/120/135 support.
- **Lean pure-X11 rootfs & autonomous clean-clone builds**: removed Wayland viewers, `sudo-rs` (replaced with C `sudo`), on-device compilers, and heavy unused runtimes while keeping `yabasic` FFI (`libneoui.so`/`libcurl.so.4`) and core CLI utilities; added single-command `bootstrap-rootfs.sh` and vendored `vendor/edl/`.
- **Battery, charging & zero-log defaults**: enabled PM8909 `540 mA` fast charging (`pm8916_lbc`), calibrated `pm8916_bms_vm`, fixed `wcn36xx` BMPS sleep, gated camera clocks/power on close (`msm8905-cam`), replaced `conky` with native `dwm` desktop clock rendering, set system logging OFF by default (**Extended Logging** in RAM), and added `LynxLair.xth` and `bulls_cows.yab`.

---

## Build `a1031` — codename `myers` (2026-10-31)

Introduced the NeoUI internet and navigation suite (`xsip`, `xemail`, `xirc`, `xtox`, `xkopher`, `xgps`), passcode lock screen with plausible-deniability Duress Mode, microSD automounting, Bluetooth OBEX, headphone jack autorouting, multipart SMS, and synthesized monophonic ringtones.

- **NeoUI internet & navigation suite**: shipped `xsip` (SIP VoIP), `xemail` (IMAP/POP3/SMTP), `xirc` (IRCv3), `xtox` (Tox P2P chat & ToxAV calls), `xkopher` (Gopher/Gemini/Spartan/Nex), and `xgps` (GNSS + OpenStreetMap viewer/router).
- **Passcode lock screen & Duress Mode**: added the fullscreen `xlocker` lock screen (default `147147`) and `xpasscode` configurator alongside a RAM-backed Duress Mode session hiding personal data, unmounting microSD, disabling encrypted apps/tunnels, and spoofing `*#06#` IMEI queries until reboot.
- **Hardware, storage & audio enhancements**: added `/media/sdcard` automounting across filesystems, initial Bluetooth OBEX file transfer, 3.5mm headphone autorouting + earpiece output, 8/16-bit multipart SMS reassembly, RTTTL/eMelody/iMelody monophonic ringtone synthesis and notification sound config (`xringtones`/`xfiles`), live `dunst` theme sync, and `scoundrel`.

---

## Build `a1028` — codename `ladyjava` (2026-10-28)

Enabled mainline **Adreno 304 (`FD304`)** 3D GPU acceleration and Xlibre Glamor offload alongside the native `ReMEdy` J2ME emulator.

- **Adreno 304 GPU & Glamor**: enabled OpenGL 3.1 / OpenGL ES 3.0 hardware acceleration (`drm/msm` + Mesa Freedreno `FD304`) and Xlibre Glamor/DRI3/GLX composition across supported targets.
- **ReMEdy (`remedy`) J2ME emulator & DSDS fixes**: introduced native `240x320` MIDP 2.0 / CLDC 1.1 emulation with hardware-accelerated JSR-184 M3G 3D graphics and preinstalled games, and fixed Dual-SIM PIN prompting, call-log ownership, and incoming call rejection.

---

## Build `a1027` — codename `bonkers` (2026-10-27)

Added Dual-SIM Dual Standby (DSDS), the anti-spam blocklist, **Gambatte (`gbemu`)**, the **NeoUI / NeoNet SDK** (`libneoui.so`), rear camera sensor expansion, and early idle poller cleanups.

- **Dual-SIM DSDS & spam filtering**: enabled simultaneous Dual-SIM standby (`dsds-daemon`), SIM 1/2 call/SMS/USSD prompts, Primary/Secondary 4G slot swapping in `xmodem`, and a unified call/SMS blocklist (`xcalllog`/`xsms`), plus instant USB charge icon events.
- **Games, UI SDK & editor**: added the `Gambatte` Game Boy / Color emulator, shared `libneoui.so` + Yabasic FFI (`neoui.yab`/`neonet.yab` + `SDK.md`), and a multi-tap GUI text editor in `xfiles`.
- **Camera, display & ergonomics**: added `GC2385`/`GC2365` camera support with upright frame rotation, persistent brightness, direct `dwm` evdev wake, `*` + `#` screenshots, `_BANANARCHY_DWM_CMD` IPC, and removal of `upowerd`/`sxmo-x11-status` background pollers.

---

## Build `a1025` — codename `argonaut` (2026-10-25)

Initial public release of **Bananarchy Linux** for **Nokia 8110 4G (`nokia-argon`)**, establishing the pure-X11 keypad-first system architecture.

- **Base OS & mainline kernel**: Alpine Edge / postmarketOS `armv7` hardfork (`< 95 MB` idle RAM) running Linux `6.12.1-msm8916` with QDSP6/Q6Voice audio, `GC2395` V4L2 camera, `SY7807` flashlight driver, animated boot splash, and automated USB EDL flashing (`flash-edl.sh`).
- **X11 desktop & keypad UX**: cross-compiled Xlibre (`ShadowFB`) with `240x320` `sxmo-de-dwm` vertical tiling, `< 2 ms` slider/key wake latency, `fcitx5-t9` 6-mode input, and HarfBuzz `Fira Code` `st` terminal.
- **Native keypad app suite & tools**: preloaded C/C++ plugins (`dmenu`, `xdrawer`, `xdialer`, `xcalllog`, `xcallscreen`, `xcontacts`, `xsms`, `xmodem`, `xnetworks`, `xfiles`, `xmusic`, `xcamera`, `xthemes`, `xwallpapers`, `xringtones`), `Snake`, `Tetris`, and `bantam`.
