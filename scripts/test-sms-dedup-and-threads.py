#!/usr/bin/env python3
"""Regression test for VoLTE duplicate MT-SMS suppression and E.164/national thread unification."""

import os
import pathlib
import stat
import subprocess
import sys
import tempfile

BASE = pathlib.Path(__file__).resolve().parent.parent
BIN_DIR = BASE / "overlay/rootfs/usr/bin"
PHONE_DATA_H = BASE / "src/dwm-plugins/phone_data.h"


def fail(msg):
  sys.stderr.write(f"FAIL: {msg}\n")
  return 1


def write_exec(path, text):
  path.write_text(text, encoding="utf-8")
  path.chmod(path.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)


def main():
  with tempfile.TemporaryDirectory(prefix="bananarchy-sms-test-") as td:
    tmp = pathlib.Path(td)
    bindir = tmp / "bin"
    bindir.mkdir()
    home = tmp / "home"
    cfg = home / ".config/sxmo"
    data = home / ".local/share/sxmo"
    logdir = data / "modem"
    blkdir = data / "block"
    notifdir = data / "notifications"
    rt = tmp / "run"
    for d in (cfg, logdir, blkdir, notifdir, rt):
      d.mkdir(parents=True)

    contacts = cfg / "contacts.tsv"
    contacts.write_text("+33612345678\tJean\n", encoding="utf-8")
    (cfg / "block.tsv").write_text("", encoding="utf-8")
    (logdir / "modemlog.tsv").write_text(
      "2026-12-10T09:00:00+0100\tsent_txt\t0612345678\t[SIM 1] 10 chars\n",
      encoding="utf-8",
    )
    legacy_dir = logdir / "0612345678"
    legacy_dir.mkdir()
    (legacy_dir / "sms.txt").write_text(
      "Sent at 2026-12-10T09:00:00+0100:\nSalut Jean\n\n",
      encoding="utf-8",
    )

    state_file = rt / "sxmo.state"
    state_file.write_text("unlock\n", encoding="utf-8")
    deleted_ids = tmp / "deleted_ids.log"
    notif_log = tmp / "notifs.log"
    sent_log = tmp / "sent_mm.log"

    # Link real helper scripts we test alongside mocks
    for shname in ("sxmo_common.sh", "sxmo_modem.sh", "sxmo_modemsendsms.sh", "sxmo_contacts.sh"):
      os.symlink(BIN_DIR / shname, bindir / shname)

    write_exec(bindir / "sxmo_hook_icons.sh", "# SXMO icon stub\n")
    write_exec(bindir / "sxmo_hook_sms.sh", "#!/bin/sh\nexit 0\n")
    write_exec(bindir / "sxmo_wakelock.sh", "#!/bin/sh\nexit 0\n")
    write_exec(bindir / "sxmo_state.sh", f'#!/bin/sh\ncat "{state_file}"\n')
    write_exec(bindir / "sxmo_hook_block_call.sh", "#!/bin/sh\nexit 1\n")
    write_exec(bindir / "sxmo_hook_sendsms.sh", "#!/bin/sh\nexit 0\n")
    write_exec(bindir / "sxmo_notifs.sh",
               f'#!/bin/sh\nprintf "%s\\n" "$*" >> "{notif_log}"\n')
    write_exec(bindir / "sxmo_hook_smslog.sh", """#!/bin/sh
kind="$1"; num="$2"; time="$4"; text="$5"
if [ "$kind" = "recv" ]; then
  printf "Received from %s at %s:\\n%s\\n\\n" "$num" "$time" "$text"
else
  printf "Sent at %s:\\n%s\\n\\n" "$time" "$text"
fi
""")
    # Provide stub pnc if missing on host (`pnc valid` prints nothing, `pnc find` echoes number args)
    write_exec(bindir / "pnc", '#!/bin/sh\nif [ "$1" = "valid" ]; then exit 0; fi\nif [ "$1" = "find" ]; then shift; fi\nfor a in "$@"; do printf "%s\\n" "$a"; done\n')

    mm_mode = tmp / "mm_mode"
    mm_mode.write_text("dual_volte_dup\n", encoding="utf-8")
    write_exec(bindir / "mmcli", f"""#!/usr/bin/env python3
import json, pathlib, sys
args = sys.argv[1:]
mode = pathlib.Path("{mm_mode}").read_text().strip()
if "--messaging-list-sms" in args:
  if mode == "dual_volte_dup":
    print("/org/freedesktop/ModemManager1/SMS/11 (received)")
    print("/org/freedesktop/ModemManager1/SMS/12 (received)")
  elif mode == "second_later":
    print("/org/freedesktop/ModemManager1/SMS/13 (received)")
  sys.exit(0)
if "-s" in args and "-J" in args:
  sid = args[args.index("-s") + 1]
  msgs = {{
    "11": ("+33612345678", "Bonjour Free", "2026-12-10T10:00:00+01:00"),
    "12": ("+33612345678", "Bonjour Free", "2026-12-10T10:00:02+01:00"),
    "13": ("+33612345678", "Bonjour Free", "2026-12-10T10:00:25+01:00"),
  }}
  num, txt, ts = msgs[sid]
  print(json.dumps({{"sms": {{"content": {{"number": num, "text": txt}}, "properties": {{"timestamp": ts}}}}}}))
  sys.exit(0)
for a in args:
  if a.startswith("--messaging-delete-sms="):
    with open("{deleted_ids}", "a") as f:
      f.write(a.split("=", 1)[1] + "\\n")
    sys.exit(0)
if "--messaging-create-sms=" in " ".join(args):
  with open("{sent_log}", "a") as f:
    f.write(" ".join(args) + "\\n")
  print("Successfully created new SMS: /org/freedesktop/ModemManager1/SMS/99")
  sys.exit(0)
if "--send" in args:
  sys.exit(0)
if "-K" in args:
  print("modem.3gpp.operator-code : 20815")
  print("sms.properties.delivery-report : not requested")
  sys.exit(0)
sys.exit(0)
""")

    env = os.environ.copy()
    env.update({
      "PATH": f"{bindir}:/usr/bin:/bin",
      "HOME": str(home),
      "XDG_CONFIG_HOME": str(cfg),
      "XDG_DATA_HOME": str(data),
      "XDG_CACHE_HOME": str(tmp / "cache"),
      "XDG_STATE_HOME": str(tmp / "state"),
      "XDG_RUNTIME_DIR": str(rt),
      "SXMO_CONTACTFILE": str(contacts),
      "SXMO_BLOCKFILE": str(cfg / "block.tsv"),
      "SXMO_BLOCKDIR": str(blkdir),
      "SXMO_LOGDIR": str(logdir),
      "SXMO_NOTIFDIR": str(notifdir),
      "SXMO_STATE": str(state_file),
      "BANANARCHY_IMS_STATE_PATH": str(tmp / "no-ims-state.env"),
      "BANANARCHY_SMS_DEDUP_FILE": str(rt / "sms-dedup.tsv"),
      "BANANARCHY_SMS_DEDUP_WINDOW_SEC": "120",
    })

    # 1) Contact matching across 06... and +33...
    r_name = subprocess.run([str(bindir / "sxmo_contacts.sh"), "--name", "0612345678"],
                            env=env, capture_output=True, text=True, check=True)
    if r_name.stdout.strip() != "Jean":
      return fail(f"sxmo_contacts.sh --name 0612345678 expected 'Jean', got {r_name.stdout!r}")

    # 2) VoLTE dual MT-SMS dedup + migration of legacy 0612345678 folder into +33612345678
    subprocess.run([str(bindir / "sxmo_modem.sh"), "checkfornewtexts"],
                   env=env, capture_output=True, text=True, check=True)
    canon_dir = logdir / "+33612345678"
    if legacy_dir.exists():
      return fail("legacy national 0612345678 directory was not migrated into +33612345678")
    sms_text = (canon_dir / "sms.txt").read_text(encoding="utf-8")
    if sms_text.count("Bonjour Free") != 1:
      return fail(f"expected exactly 1 'Bonjour Free' entry after dedup, got:\n{sms_text}")
    if "Salut Jean" not in sms_text:
      return fail(f"expected migrated 'Salut Jean' history in +33612345678/sms.txt, got:\n{sms_text}")
    del_lines = deleted_ids.read_text(encoding="utf-8").splitlines()
    if del_lines.count("11") != 1 or del_lines.count("12") != 1:
      return fail(f"expected both duplicate SMS IDs 11 and 12 deleted, got {del_lines}")
    notif_lines = notif_log.read_text(encoding="utf-8").splitlines()
    if len(notif_lines) != 1:
      return fail(f"expected 1 notification after VoLTE dedup, got {notif_lines}")

    # 3) A legitimate follow-up SMS with identical text >5s later must not be suppressed
    mm_mode.write_text("second_later\n", encoding="utf-8")
    subprocess.run([str(bindir / "sxmo_modem.sh"), "checkfornewtexts"],
                   env=env, capture_output=True, text=True, check=True)
    sms_text2 = (canon_dir / "sms.txt").read_text(encoding="utf-8")
    if sms_text2.count("Bonjour Free") != 2:
      return fail(f"follow-up SMS 25s later was wrongly suppressed:\n{sms_text2}")

    # 4) Outgoing send using national 0612345678 resolves to existing +33612345678 thread
    subprocess.run([str(bindir / "sxmo_modemsendsms.sh"), "--sim", "1", "0612345678", "Rebonjour"],
                   env=env, capture_output=True, text=True, check=True)
    if legacy_dir.exists():
      return fail("sending to 0612345678 recreated split national folder")
    if "number=+33612345678" not in sent_log.read_text(encoding="utf-8"):
      return fail(f"expected mmcli create-sms to resolve +33612345678, got:\n{sent_log.read_text()}")
    if "Rebonjour" not in (canon_dir / "sms.txt").read_text(encoding="utf-8"):
      return fail("outgoing message was not logged into +33612345678/sms.txt")

    # 5) C++ phone_data.h thread unification across legacy split folders
    test_cpp = tmp / "test_phone_data.cpp"
    test_exe = tmp / "test_phone_data"
    test_cpp.write_text(f"""
#include <cassert>
#include <iostream>
#include "{PHONE_DATA_H}"

int main() {{
  using namespace bananarchy;
  assert(sameSubscriberPhone("+33612345678", "0612345678"));
  assert(sameSubscriberPhone("0033612345678", "0612345678"));
  assert(!sameSubscriberPhone("+33612345678", "0712345678"));
  assert(!sameSubscriberPhone("2222", "+33600002222"));

  ContactBook book;
  book.load();
  assert(book.resolveName("0612345678") == "Jean");
  assert(resolveCanonicalSmsPeer("0612345678", "", &book) == "+33612345678");

  auto threads = loadSmsThreads(book);
  assert(threads.size() == 1);
  assert(threads[0].number == "+33612345678");
  assert(threads[0].contactName == "Jean");
  assert(threads[0].messageCount == 5);

  auto msgs = loadSmsThreadMessages("0612345678");
  assert(msgs.size() == 5);
  assert(msgs[0].text == "Salut Jean");
  assert(msgs[1].text == "Split legacy msg");
  assert(msgs[2].text == "Bonjour Free");
  assert(msgs[3].text == "Bonjour Free");
  assert(msgs[4].text == "Rebonjour");
  return 0;
}}
""", encoding="utf-8")
    cflags = []
    try:
      pc = subprocess.run(["pkg-config", "--cflags", "x11", "xft", "freetype2", "fontconfig", "pango", "pangoxft"],
                          capture_output=True, text=True, check=True)
      cflags = pc.stdout.split()
    except Exception:
      if pathlib.Path("/usr/include/freetype2").is_dir():
        cflags = ["-I/usr/include/freetype2"]
    libs = []
    try:
      pl = subprocess.run(["pkg-config", "--libs", "x11", "xft"],
                          capture_output=True, text=True, check=True)
      libs = pl.stdout.split()
    except Exception:
      pass
    subprocess.run(
      ["g++", "-std=c++20", "-O2", "-I", str(BASE / "src/dwm-plugins"), *cflags,
       str(test_cpp), "-o", str(test_exe), *libs],
      check=True,
    )
    # Create a split legacy dir next to +33612345678 to verify C++ merges split history
    legacy_dir.mkdir()
    (legacy_dir / "sms.txt").write_text(
      "Received from 0612345678 at 2026-12-10T09:30:00+0100:\nSplit legacy msg\n\n"
      "Sent at 2026-12-10T09:00:00+0100:\nSalut Jean\n\n",
      encoding="utf-8",
    )
    # Ensure previous SMS also has distinct timestamp vs 09:00:00 + Split legacy msg => 4 total after dedup!
    subprocess.run([str(test_exe)], env=env, check=True)

  print("[ok] test-sms-dedup-and-threads: VoLTE SMS dedup, 06/+33 migration, contacts, and C++ thread merge")
  return 0


if __name__ == "__main__":
  sys.exit(main())
