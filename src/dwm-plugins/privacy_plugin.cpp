// SPDX-License-Identifier: GPL-2.0-only
// Bananarchy Privacy Center DWM Plugin (240x320)
// Manages Tor, GS-Warp, OpenVPN, GSocket (single TCP port), and WireGuard
// with native and Wi-Fi/USB-tethered traffic routing. Disabled in duress mode.

#include <X11/Xatom.h>
#include <X11/Xft/Xft.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/XF86keysym.h>
#include <pango/pango.h>
#include <pango/pangoxft.h>

#include <algorithm>
#include <cctype>
#include <clocale>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#include "../sxmo-dwm/dwm_plugin.h"
#include "phone_data.h"

#ifdef None
#undef None
#endif

namespace {

using namespace bananarchy;

volatile sig_atomic_t gRunning = 1;

void handleSignal(int) {
  gRunning = 0;
}

enum class PrivTab : int {
  Tor = 0,
  GsWarp = 1,
  OpenVpn = 2,
  GSocket = 3,
  WireGuard = 4
};

enum class PrivModal {
  None,
  EditText,
  FilePicker
};

enum class EditTarget {
  None,
  GsWarpSecret,
  GsWarpOvpnPath,
  OpenVpnConfigPath,
  GSocketPort,
  GSocketSecret,
  WgPrivKey,
  WgPeerPubKey,
  WgPsk,
  WgEndpoint,
  WgAddress,
  WgDns
};

enum class FilePickTarget {
  None,
  GsWarpOvpn,
  OpenVpnConfig,
  WgImportConf
};

enum class TextMode : int {
  Lower = 0,
  Title = 1,
  Upper = 2,
  Num = 3,
  Sym = 4
};

constexpr const char* kMultiTapMap[10] = {
  " 0",
  ".:/-_@1",
  "abc2",
  "def3",
  "ghi4",
  "jkl5",
  "mno6",
  "pqrs7",
  "tuv8",
  "wxyz9"
};

constexpr const char* kSymTapMap[10] = {
  " 0+_=",
  ".:/-@1",
  "abc2ABC",
  "def3DEF",
  "ghi4GHI",
  "jkl5JKL",
  "mno6MNO",
  "pqrs7PQRS",
  "tuv8TUV",
  "wxyz9WXYZ"
};

struct PrivacyStatus {
  bool torActive = false;
  std::string torBootstrapped = "Off";
  bool torNative = false;
  bool torTether = false;

  bool gswarpActive = false;
  std::string gswarpTunIp = "Off";
  bool gswarpNative = false;
  bool gswarpTether = false;
  std::string gswarpSecret;
  std::string gswarpOvpn = "/home/user/.config/gs-warp/client.ovpn";

  bool ovpnActive = false;
  std::string ovpnTunIp = "Off";
  bool ovpnNative = false;
  bool ovpnTether = false;
  std::string ovpnConfig = "/home/user/.config/gs-warp/client.ovpn";

  bool gsocketActive = false;
  bool gsocketNative = false;
  bool gsocketTether = false;
  std::string gsocketSecret;
  std::string gsocketPort = "1080";
  std::string gsocketMode = "client";

  bool wgActive = false;
  std::string wgTunIp = "Off";
  bool wgNative = false;
  bool wgTether = false;
  std::string wgPrivKey;
  std::string wgPubKey;
  std::string wgPeerPubKey;
  std::string wgPsk;
  std::string wgEndpoint;
  std::string wgAddress = "10.66.66.2/32";
  std::string wgDns = "1.1.1.1";

  bool hotspotActive = false;
  bool usbTetherActive = false;
};

struct FileEntry {
  std::string name;
  std::string fullPath;
  bool isDir = false;
};

void popUtf8Char(std::string& s) {
  if (s.empty()) return;
  while (s.size() > 1 && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) {
    s.pop_back();
  }
  s.pop_back();
}

std::string baseNameOf(const std::string& p) {
  if (p.empty()) return "(none)";
  size_t sl = p.rfind('/');
  if (sl == std::string::npos) return p;
  if (sl + 1 < p.size()) return p.substr(sl + 1);
  return p;
}

std::string shortSecret(const std::string& s) {
  if (s.empty()) return "(not set)";
  if (s.size() <= 14) return s;
  return s.substr(0, 6) + "..." + s.substr(s.size() - 5);
}

std::string runPrivacyCtlCapture(const std::vector<std::string>& args) {
  int pipefd[2];
  if (::pipe(pipefd) != 0) {
    return "";
  }
  pid_t pid = ::fork();
  if (pid < 0) {
    ::close(pipefd[0]);
    ::close(pipefd[1]);
    return "";
  }
  if (pid == 0) {
    ::close(pipefd[0]);
    ::dup2(pipefd[1], STDOUT_FILENO);
    if (pipefd[1] != STDOUT_FILENO) {
      ::close(pipefd[1]);
    }
    int nullfd = ::open("/dev/null", O_RDWR);
    if (nullfd >= 0) {
      ::dup2(nullfd, STDIN_FILENO);
      ::dup2(nullfd, STDERR_FILENO);
      if (nullfd > 2) {
        ::close(nullfd);
      }
    }
    std::vector<char*> argv;
    argv.push_back(const_cast<char*>("doas"));
    argv.push_back(const_cast<char*>("-n"));
    argv.push_back(const_cast<char*>("/usr/bin/bananarchy-privacy-ctl"));
    for (const auto& a : args) {
      argv.push_back(const_cast<char*>(a.c_str()));
    }
    argv.push_back(nullptr);
    ::execvp("/usr/bin/doas", argv.data());
    ::_exit(127);
  }
  ::close(pipefd[1]);
  std::string out;
  char buf[512];
  ssize_t n;
  while ((n = ::read(pipefd[0], buf, sizeof(buf))) > 0) {
    out.append(buf, static_cast<size_t>(n));
  }
  ::close(pipefd[0]);
  int st = 0;
  (void)::waitpid(pid, &st, 0);
  return out;
}

PrivacyStatus queryPrivacyStatus() {
  PrivacyStatus st;
  std::string raw = runPrivacyCtlCapture({"status"});
  std::istringstream ss(raw);
  std::string line;
  while (std::getline(ss, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string k = line.substr(0, eq);
    std::string v = line.substr(eq + 1);
    if (k == "TOR_ACTIVE") st.torActive = (v == "1");
    else if (k == "TOR_BOOTSTRAPPED") st.torBootstrapped = v;
    else if (k == "TOR_NATIVE") st.torNative = (v == "1");
    else if (k == "TOR_TETHER") st.torTether = (v == "1");
    else if (k == "GSWARP_ACTIVE") st.gswarpActive = (v == "1");
    else if (k == "GSWARP_TUN_IP") st.gswarpTunIp = v;
    else if (k == "GSWARP_NATIVE") st.gswarpNative = (v == "1");
    else if (k == "GSWARP_TETHER") st.gswarpTether = (v == "1");
    else if (k == "GSWARP_SECRET") st.gswarpSecret = v;
    else if (k == "GSWARP_OVPN") st.gswarpOvpn = v;
    else if (k == "OVPN_ACTIVE") st.ovpnActive = (v == "1");
    else if (k == "OVPN_TUN_IP") st.ovpnTunIp = v;
    else if (k == "OVPN_NATIVE") st.ovpnNative = (v == "1");
    else if (k == "OVPN_TETHER") st.ovpnTether = (v == "1");
    else if (k == "OVPN_CONFIG") st.ovpnConfig = v;
    else if (k == "GSOCKET_ACTIVE") st.gsocketActive = (v == "1");
    else if (k == "GSOCKET_NATIVE") st.gsocketNative = (v == "1");
    else if (k == "GSOCKET_TETHER") st.gsocketTether = (v == "1");
    else if (k == "GSOCKET_SECRET") st.gsocketSecret = v;
    else if (k == "GSOCKET_PORT") st.gsocketPort = v;
    else if (k == "GSOCKET_MODE") st.gsocketMode = v;
    else if (k == "WG_ACTIVE") st.wgActive = (v == "1");
    else if (k == "WG_TUN_IP") st.wgTunIp = v;
    else if (k == "WG_NATIVE") st.wgNative = (v == "1");
    else if (k == "WG_TETHER") st.wgTether = (v == "1");
    else if (k == "WG_PRIVKEY") st.wgPrivKey = v;
    else if (k == "WG_PUBKEY") st.wgPubKey = v;
    else if (k == "WG_PEER_PUBKEY") st.wgPeerPubKey = v;
    else if (k == "WG_PSK") st.wgPsk = v;
    else if (k == "WG_ENDPOINT") st.wgEndpoint = v;
    else if (k == "WG_ADDRESS") st.wgAddress = v;
    else if (k == "WG_DNS") st.wgDns = v;
    else if (k == "HOTSPOT_ACTIVE") st.hotspotActive = (v == "1");
    else if (k == "USBTETHER_ACTIVE") st.usbTetherActive = (v == "1");
  }
  return st;
}

std::vector<FileEntry> listDirectoryEntries(const std::string& dirPath) {
  std::vector<FileEntry> out;
  if (dirPath != "/") {
    size_t sl = dirPath.rfind('/');
    std::string parent = (sl == 0 || sl == std::string::npos) ? "/" : dirPath.substr(0, sl);
    out.push_back({".. (Parent Directory)", parent, true});
  }
  DIR* d = ::opendir(dirPath.c_str());
  if (!d) return out;
  struct dirent* ent;
  std::vector<FileEntry> dirs;
  std::vector<FileEntry> files;
  while ((ent = ::readdir(d)) != nullptr) {
    std::string name = ent->d_name;
    if (name == "." || name == "..") continue;
    std::string full = (dirPath == "/") ? ("/" + name) : (dirPath + "/" + name);
    struct stat st {};
    if (::stat(full.c_str(), &st) != 0) continue;
    if (S_ISDIR(st.st_mode)) {
      dirs.push_back({name + "/", full, true});
    } else if (S_ISREG(st.st_mode)) {
      files.push_back({name, full, false});
    }
  }
  ::closedir(d);
  auto cmp = [](const FileEntry& a, const FileEntry& b) {
    return a.name < b.name;
  };
  std::sort(dirs.begin(), dirs.end(), cmp);
  std::sort(files.begin(), files.end(), cmp);
  for (const auto& e : dirs) out.push_back(e);
  for (const auto& e : files) out.push_back(e);
  return out;
}

int privacy_run_main(int argc, char** argv) {
  gRunning = 1;
  std::setlocale(LC_ALL, "");
  XSetLocaleModifiers("");

  bool isPreload = false;
  std::string openArg;
  for (int i = 1; i < argc; ++i) {
    if (!argv[i]) continue;
    if (std::strcmp(argv[i], "--preload") == 0) {
      isPreload = true;
    } else if (argv[i][0] != '-') {
      openArg = argv[i];
    }
  }

  if (!isPreload && ::access("/tmp/bananarchy_duress_mode", F_OK) == 0) {
    return 1;
  }

  if (sendPluginCommand("privacy",
                        isPreload ? "NOP"
                                  : (openArg.empty() ? "OPEN" : ("OPEN " + openArg)))) {
    return 0;
  }

  int daemonLockFd = acquirePluginDaemonLock("privacy");
  if (daemonLockFd < 0) {
    for (int i = 0; i < 10; ++i) {
      ::usleep(30000);
      if (sendPluginCommand("privacy",
                            isPreload ? "NOP"
                                      : (openArg.empty() ? "OPEN" : ("OPEN " + openArg)))) {
        return 0;
      }
    }
    return 0;
  }

  std::string daemonPidPath = getPluginDaemonPidPath("privacy");
  std::string activePidPath = getRuntimeFile("xprivacy.pid");
  writeIntFile(daemonPidPath, static_cast<int>(::getpid()));
  int fifoFd = setupPluginDaemonFifo("privacy");

  struct sigaction sa {};
  sa.sa_handler = handleSignal;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGTERM, &sa, nullptr);
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGHUP, &sa, nullptr);

  NeoWindow neo;
  if (!neo.create("xprivacy", "XPrivacy", "Privacy Center",
                  kWinX, kWinY, kWinWidth, kWinHeight)) {
    if (fifoFd >= 0) ::close(fifoFd);
    ::unlink(daemonPidPath.c_str());
    return 1;
  }

  Display* dpy = neo.dpy;
  Window win = neo.win;
  Pixmap pix = neo.pix;
  GC gc = neo.gc;
  PluginTheme& pt = neo.theme;
  auto& layoutMain = neo.layoutMain;
  auto& layoutSmall = neo.layoutSmall;
  auto& layoutIcon = neo.layoutIcon;

  PrivTab activeTab = PrivTab::Tor;
  PrivModal modal = PrivModal::None;
  EditTarget editTarget = EditTarget::None;
  FilePickTarget filePickTarget = FilePickTarget::None;

  PrivacyStatus status;
  int rowSel[5] = {0, 0, 0, 0, 0};
  int scrollOff[5] = {0, 0, 0, 0, 0};

  std::string editTitle;
  std::string editBuf;
  TextMode textMode = TextMode::Lower;
  int lastTapDigit = -1;
  int lastTapCycle = 0;
  int64_t lastTapMs = 0;

  std::string pickerDir = "/home/user/.config/gs-warp";
  std::vector<FileEntry> pickerEntries;
  int pickerSel = 0;
  int pickerScroll = 0;

  std::string toastMsg;
  int64_t toastUntilMs = 0;

  bool visible = false;
  int64_t lastStatusPollMs = 0;

  auto showToast = [&](const std::string& msg, int durationMs = 2000) {
    toastMsg = msg;
    toastUntilMs = nowMs() + durationMs;
  };

  auto refreshStatus = [&]() {
    status = queryPrivacyStatus();
    lastStatusPollMs = nowMs();
  };

  auto applyOpenArg = [&](const std::string& arg) {
    std::string a = arg;
    for (char& c : a) {
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (a == "gswarp" || a == "warp") activeTab = PrivTab::GsWarp;
    else if (a == "openvpn" || a == "ovpn") activeTab = PrivTab::OpenVpn;
    else if (a == "gsocket" || a == "gs") activeTab = PrivTab::GSocket;
    else if (a == "wireguard" || a == "wg") activeTab = PrivTab::WireGuard;
    else if (a == "tor") activeTab = PrivTab::Tor;
  };

  auto openWindow = [&](const std::string& arg = "") {
    if (::access("/tmp/bananarchy_duress_mode", F_OK) == 0 ||
        isPhonePasscodeLocked()) {
      return;
    }
    if (!arg.empty()) {
      applyOpenArg(arg);
    }
    modal = PrivModal::None;
    closeOtherPlugins("privacy");
    writeIntFile(activePidPath, static_cast<int>(::getpid()));
    refreshStatus();
    if (!visible) {
      XMapRaised(dpy, win);
      XMoveResizeWindow(dpy, win, kWinX, kWinY, kWinWidth, kWinHeight);
      visible = true;
    }
    grabPluginKeyboard(dpy, win);
  };

  auto closeWindow = [&]() {
    if (visible) {
      XUngrabKeyboard(dpy, CurrentTime);
      XUnmapWindow(dpy, win);
      XFlush(dpy);
      visible = false;
    }
    modal = PrivModal::None;
    ::unlink(activePidPath.c_str());
  };

  auto textModeBadge = [&]() -> const char* {
    if (isExternalKeyboardActive()) return "[KBD]";
    switch (textMode) {
      case TextMode::Lower: return "[abc]";
      case TextMode::Title: return "[Abc]";
      case TextMode::Upper: return "[ABC]";
      case TextMode::Num:   return "[123]";
      case TextMode::Sym:   return "[Sym]";
    }
    return "[abc]";
  };

  auto beginTextEdit = [&](EditTarget target, const std::string& title,
                           const std::string& initial,
                           TextMode initialMode = TextMode::Lower) {
    editTarget = target;
    editTitle = title;
    editBuf = initial;
    textMode = initialMode;
    lastTapDigit = -1;
    lastTapCycle = 0;
    modal = PrivModal::EditText;
  };

  auto beginFilePicker = [&](FilePickTarget target, const std::string& startDir) {
    filePickTarget = target;
    struct stat st {};
    if (::stat(startDir.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
      pickerDir = startDir;
    } else {
      pickerDir = "/home/user";
    }
    pickerEntries = listDirectoryEntries(pickerDir);
    pickerSel = 0;
    pickerScroll = 0;
    modal = PrivModal::FilePicker;
  };

  auto handleMultiTapKey = [&](std::string& targetStr, KeySym sym,
                               unsigned int kc, unsigned int state) -> bool {
    if (!isExternalKeyboardActive()) {
      char dch = mapDialKey(sym, kc, state);
      if (dch == '#') {
        textMode = static_cast<TextMode>((static_cast<int>(textMode) + 1) % 5);
        lastTapDigit = -1;
        return true;
      }
      if (dch == '*') {
        if (!targetStr.empty()) {
          popUtf8Char(targetStr);
          lastTapDigit = -1;
        }
        return true;
      }
      if (dch >= '0' && dch <= '9') {
        int digit = dch - '0';
        int64_t now = nowMs();
        if (textMode == TextMode::Num) {
          targetStr.push_back(dch);
          lastTapDigit = -1;
          return true;
        }
        const char* seq = (textMode == TextMode::Sym)
                              ? kSymTapMap[digit]
                              : kMultiTapMap[digit];
        int seqLen = static_cast<int>(std::strlen(seq));
        if (seqLen <= 0) return false;

        if (digit == lastTapDigit && (now - lastTapMs) <= 850 && !targetStr.empty()) {
          popUtf8Char(targetStr);
          lastTapCycle = (lastTapCycle + 1) % seqLen;
        } else {
          lastTapDigit = digit;
          lastTapCycle = 0;
        }
        lastTapMs = now;

        char outCh = seq[lastTapCycle];
        if (textMode == TextMode::Upper) {
          outCh = static_cast<char>(std::toupper(static_cast<unsigned char>(outCh)));
        } else if (textMode == TextMode::Title && targetStr.empty()) {
          outCh = static_cast<char>(std::toupper(static_cast<unsigned char>(outCh)));
        }
        targetStr.push_back(outCh);
        return true;
      }
    }
    if (sym == XK_BackSpace || sym == XK_Delete) {
      if (!targetStr.empty()) {
        popUtf8Char(targetStr);
        lastTapDigit = -1;
      }
      return true;
    }
    if (sym >= 0x20 && sym <= 0x7e && !(state & (ControlMask | Mod1Mask))) {
      targetStr.push_back(static_cast<char>(sym));
      lastTapDigit = -1;
      return true;
    }
    return false;
  };

  auto commitTextEdit = [&]() {
    switch (editTarget) {
      case EditTarget::GsWarpSecret:
        runPrivacyCtlCapture({"gswarp", "config", editBuf, status.gswarpOvpn});
        showToast("GS-Warp secret saved");
        break;
      case EditTarget::GsWarpOvpnPath:
        runPrivacyCtlCapture({"gswarp", "config", status.gswarpSecret, editBuf});
        showToast("GS-Warp .ovpn updated");
        break;
      case EditTarget::OpenVpnConfigPath:
        runPrivacyCtlCapture({"openvpn", "config", editBuf});
        showToast("OpenVPN config updated");
        break;
      case EditTarget::GSocketPort:
        runPrivacyCtlCapture({"gsocket", "config", status.gsocketSecret, editBuf, status.gsocketMode});
        showToast("GSocket port saved");
        break;
      case EditTarget::GSocketSecret:
        runPrivacyCtlCapture({"gsocket", "config", editBuf, status.gsocketPort, status.gsocketMode});
        showToast("GSocket secret saved");
        break;
      case EditTarget::WgPrivKey:
        runPrivacyCtlCapture({"wireguard", "config", editBuf, status.wgPeerPubKey,
                              status.wgPsk, status.wgEndpoint, status.wgAddress, status.wgDns});
        showToast("WireGuard PrivateKey saved");
        break;
      case EditTarget::WgPeerPubKey:
        runPrivacyCtlCapture({"wireguard", "config", status.wgPrivKey, editBuf,
                              status.wgPsk, status.wgEndpoint, status.wgAddress, status.wgDns});
        showToast("Peer PublicKey saved");
        break;
      case EditTarget::WgPsk:
        runPrivacyCtlCapture({"wireguard", "config", status.wgPrivKey, status.wgPeerPubKey,
                              editBuf, status.wgEndpoint, status.wgAddress, status.wgDns});
        showToast("PresharedKey saved");
        break;
      case EditTarget::WgEndpoint:
        runPrivacyCtlCapture({"wireguard", "config", status.wgPrivKey, status.wgPeerPubKey,
                              status.wgPsk, editBuf, status.wgAddress, status.wgDns});
        showToast("Endpoint saved");
        break;
      case EditTarget::WgAddress:
        runPrivacyCtlCapture({"wireguard", "config", status.wgPrivKey, status.wgPeerPubKey,
                              status.wgPsk, status.wgEndpoint, editBuf, status.wgDns});
        showToast("WG Address saved");
        break;
      case EditTarget::WgDns:
        runPrivacyCtlCapture({"wireguard", "config", status.wgPrivKey, status.wgPeerPubKey,
                              status.wgPsk, status.wgEndpoint, status.wgAddress, editBuf});
        showToast("WG DNS saved");
        break;
      case EditTarget::None:
        break;
    }
    modal = PrivModal::None;
    refreshStatus();
  };

  struct RowItem {
    std::string label;
    std::string rightBadge;
    int toggleState = -1; // -1 = none, 0 = off, 1 = on
  };

  auto buildTabRows = [&](PrivTab tab) -> std::vector<RowItem> {
    std::vector<RowItem> rows;
    if (tab == PrivTab::Tor) {
      rows.push_back({"Tor Service", status.torActive ? "ON" : "OFF", status.torActive ? 1 : 0});
      rows.push_back({"Route Native Traffic", status.torNative ? "ON" : "OFF", status.torNative ? 1 : 0});
      rows.push_back({"Route Wi-Fi/USB Tether", status.torTether ? "ON" : "OFF", status.torTether ? 1 : 0});
      rows.push_back({"SOCKS5: 127.0.0.1:9050", status.torActive ? "Ready" : "Off", -1});
    } else if (tab == PrivTab::GsWarp) {
      rows.push_back({"GS-Warp Tunnel", status.gswarpActive ? "ON" : "OFF", status.gswarpActive ? 1 : 0});
      rows.push_back({"Route Native Traffic", status.gswarpNative ? "ON" : "OFF", status.gswarpNative ? 1 : 0});
      rows.push_back({"Route Wi-Fi/USB Tether", status.gswarpTether ? "ON" : "OFF", status.gswarpTether ? 1 : 0});
      rows.push_back({"Secret: " + shortSecret(status.gswarpSecret), "Edit", -1});
      rows.push_back({"Reset Secret (OVPN MD5)", "Run", -1});
      rows.push_back({"OVPN: " + baseNameOf(status.gswarpOvpn), "Pick", -1});
    } else if (tab == PrivTab::OpenVpn) {
      rows.push_back({"OpenVPN Service", status.ovpnActive ? "ON" : "OFF", status.ovpnActive ? 1 : 0});
      rows.push_back({"Route Native Traffic", status.ovpnNative ? "ON" : "OFF", status.ovpnNative ? 1 : 0});
      rows.push_back({"Route Wi-Fi/USB Tether", status.ovpnTether ? "ON" : "OFF", status.ovpnTether ? 1 : 0});
      rows.push_back({"Select .ovpn: " + baseNameOf(status.ovpnConfig), "Pick", -1});
      rows.push_back({"Edit .ovpn Path", "Edit", -1});
    } else if (tab == PrivTab::GSocket) {
      rows.push_back({"GSocket Port Tunnel", status.gsocketActive ? "ON" : "OFF", status.gsocketActive ? 1 : 0});
      rows.push_back({"Route Native TCP Port", status.gsocketNative ? "ON" : "OFF", status.gsocketNative ? 1 : 0});
      rows.push_back({"Route Tether TCP Port", status.gsocketTether ? "ON" : "OFF", status.gsocketTether ? 1 : 0});
      rows.push_back({"TCP Port: " + status.gsocketPort, "Edit", -1});
      rows.push_back({"Secret: " + shortSecret(status.gsocketSecret), "Edit", -1});
      rows.push_back({"Generate New Secret", "Gen", -1});
      rows.push_back({"Mode: " + (status.gsocketMode == "server" ? std::string("Server (-l)") : std::string("Client")), "Flip", -1});
    } else if (tab == PrivTab::WireGuard) {
      rows.push_back({"WireGuard (wg0)", status.wgActive ? "ON" : "OFF", status.wgActive ? 1 : 0});
      rows.push_back({"Route Native Traffic", status.wgNative ? "ON" : "OFF", status.wgNative ? 1 : 0});
      rows.push_back({"Route Wi-Fi/USB Tether", status.wgTether ? "ON" : "OFF", status.wgTether ? 1 : 0});
      rows.push_back({"Generate New Keypair", "Gen", -1});
      rows.push_back({"Import .conf File", "Pick", -1});
      rows.push_back({"PrivateKey: " + shortSecret(status.wgPrivKey), "Edit", -1});
      rows.push_back({"PublicKey: " + shortSecret(status.wgPubKey), "View", -1});
      rows.push_back({"Peer Key: " + shortSecret(status.wgPeerPubKey), "Edit", -1});
      rows.push_back({"PSK: " + (status.wgPsk.empty() ? std::string("(none)") : shortSecret(status.wgPsk)), "Edit", -1});
      rows.push_back({"Endpoint: " + (status.wgEndpoint.empty() ? std::string("(none)") : status.wgEndpoint), "Edit", -1});
      rows.push_back({"Address: " + status.wgAddress, "Edit", -1});
      rows.push_back({"DNS: " + status.wgDns, "Edit", -1});
    }
    return rows;
  };

  auto activateCurrentRow = [&]() {
    int tIdx = static_cast<int>(activeTab);
    int sel = rowSel[tIdx];
    if (activeTab == PrivTab::Tor) {
      if (sel == 0) {
        showToast(status.torActive ? "Stopping Tor..." : "Starting Tor...");
        runPrivacyCtlCapture({"tor", "toggle"});
        refreshStatus();
      } else if (sel == 1) {
        bool nextNat = !status.torNative;
        runPrivacyCtlCapture({"tor", "route", nextNat ? "1" : "0", status.torTether ? "1" : "0"});
        refreshStatus();
        showToast(std::string("Tor Native: ") + (status.torNative ? "ON" : "OFF"));
      } else if (sel == 2) {
        bool nextTet = !status.torTether;
        runPrivacyCtlCapture({"tor", "route", status.torNative ? "1" : "0", nextTet ? "1" : "0"});
        refreshStatus();
        showToast(std::string("Tor Tether: ") + (status.torTether ? "ON" : "OFF"));
      } else if (sel == 3) {
        refreshStatus();
        showToast("Tor SOCKS5 on 127.0.0.1:9050");
      }
    } else if (activeTab == PrivTab::GsWarp) {
      if (sel == 0) {
        if (!status.gswarpActive &&
            (status.gswarpOvpn.empty() || ::access(status.gswarpOvpn.c_str(), R_OK) != 0)) {
          showToast("Pick GS-Warp .ovpn file first");
          return;
        }
        showToast(status.gswarpActive ? "Stopping GS-Warp..." : "Starting GS-Warp...");
        runPrivacyCtlCapture({"gswarp", "toggle"});
        refreshStatus();
      } else if (sel == 1) {
        bool nextNat = !status.gswarpNative;
        runPrivacyCtlCapture({"gswarp", "route", nextNat ? "1" : "0", status.gswarpTether ? "1" : "0"});
        refreshStatus();
        showToast(std::string("GS-Warp Native: ") + (status.gswarpNative ? "ON" : "OFF"));
      } else if (sel == 2) {
        bool nextTet = !status.gswarpTether;
        runPrivacyCtlCapture({"gswarp", "route", status.gswarpNative ? "1" : "0", nextTet ? "1" : "0"});
        refreshStatus();
        showToast(std::string("GS-Warp Tether: ") + (status.gswarpTether ? "ON" : "OFF"));
      } else if (sel == 3) {
        beginTextEdit(EditTarget::GsWarpSecret, "GS-Warp Secret", status.gswarpSecret);
      } else if (sel == 4) {
        runPrivacyCtlCapture({"gswarp", "reset-secret"});
        refreshStatus();
        showToast("Secret reset to OVPN MD5");
      } else if (sel == 5) {
        beginFilePicker(FilePickTarget::GsWarpOvpn, "/home/user/.config/gs-warp");
      }
    } else if (activeTab == PrivTab::OpenVpn) {
      if (sel == 0) {
        if (!status.ovpnActive &&
            (status.ovpnConfig.empty() || ::access(status.ovpnConfig.c_str(), R_OK) != 0)) {
          showToast("Select .ovpn config file first");
          return;
        }
        showToast(status.ovpnActive ? "Stopping OpenVPN..." : "Starting OpenVPN...");
        runPrivacyCtlCapture({"openvpn", "toggle"});
        refreshStatus();
      } else if (sel == 1) {
        bool nextNat = !status.ovpnNative;
        runPrivacyCtlCapture({"openvpn", "route", nextNat ? "1" : "0", status.ovpnTether ? "1" : "0"});
        refreshStatus();
        showToast(std::string("OpenVPN Native: ") + (status.ovpnNative ? "ON" : "OFF"));
      } else if (sel == 2) {
        bool nextTet = !status.ovpnTether;
        runPrivacyCtlCapture({"openvpn", "route", status.ovpnNative ? "1" : "0", nextTet ? "1" : "0"});
        refreshStatus();
        showToast(std::string("OpenVPN Tether: ") + (status.ovpnTether ? "ON" : "OFF"));
      } else if (sel == 3) {
        beginFilePicker(FilePickTarget::OpenVpnConfig, "/home/user/.config/gs-warp");
      } else if (sel == 4) {
        beginTextEdit(EditTarget::OpenVpnConfigPath, "OpenVPN .ovpn Path", status.ovpnConfig);
      }
    } else if (activeTab == PrivTab::GSocket) {
      if (sel == 0) {
        showToast(status.gsocketActive ? "Stopping GSocket..." : "Starting GSocket...");
        runPrivacyCtlCapture({"gsocket", "toggle"});
        refreshStatus();
      } else if (sel == 1) {
        bool nextNat = !status.gsocketNative;
        runPrivacyCtlCapture({"gsocket", "route", nextNat ? "1" : "0", status.gsocketTether ? "1" : "0"});
        refreshStatus();
        showToast(std::string("GSocket Native: ") + (status.gsocketNative ? "ON" : "OFF"));
      } else if (sel == 2) {
        bool nextTet = !status.gsocketTether;
        runPrivacyCtlCapture({"gsocket", "route", status.gsocketNative ? "1" : "0", nextTet ? "1" : "0"});
        refreshStatus();
        showToast(std::string("GSocket Tether: ") + (status.gsocketTether ? "ON" : "OFF"));
      } else if (sel == 3) {
        beginTextEdit(EditTarget::GSocketPort, "GSocket Single TCP Port",
                      status.gsocketPort, TextMode::Num);
      } else if (sel == 4) {
        beginTextEdit(EditTarget::GSocketSecret, "GSocket Secret", status.gsocketSecret);
      } else if (sel == 5) {
        runPrivacyCtlCapture({"gsocket", "gensecret"});
        refreshStatus();
        showToast("Generated new GSocket secret");
      } else if (sel == 6) {
        std::string nextMode = (status.gsocketMode == "server") ? "client" : "server";
        runPrivacyCtlCapture({"gsocket", "config", status.gsocketSecret, status.gsocketPort, nextMode});
        refreshStatus();
        showToast("Mode: " + nextMode);
      }
    } else if (activeTab == PrivTab::WireGuard) {
      if (sel == 0) {
        if (!status.wgActive && (status.wgPrivKey.empty() || status.wgPeerPubKey.empty())) {
          showToast("Set PrivateKey & Peer Key first");
          return;
        }
        showToast(status.wgActive ? "Stopping WireGuard..." : "Starting WireGuard...");
        runPrivacyCtlCapture({"wireguard", "toggle"});
        refreshStatus();
      } else if (sel == 1) {
        bool nextNat = !status.wgNative;
        runPrivacyCtlCapture({"wireguard", "route", nextNat ? "1" : "0", status.wgTether ? "1" : "0"});
        refreshStatus();
        showToast(std::string("WireGuard Native: ") + (status.wgNative ? "ON" : "OFF"));
      } else if (sel == 2) {
        bool nextTet = !status.wgTether;
        runPrivacyCtlCapture({"wireguard", "route", status.wgNative ? "1" : "0", nextTet ? "1" : "0"});
        refreshStatus();
        showToast(std::string("WireGuard Tether: ") + (status.wgTether ? "ON" : "OFF"));
      } else if (sel == 3) {
        runPrivacyCtlCapture({"wireguard", "genkey"});
        refreshStatus();
        showToast("Generated WireGuard keypair");
      } else if (sel == 4) {
        beginFilePicker(FilePickTarget::WgImportConf, "/home/user");
      } else if (sel == 5) {
        beginTextEdit(EditTarget::WgPrivKey, "WG Interface PrivateKey", status.wgPrivKey);
      } else if (sel == 6) {
        if (status.wgPubKey.empty()) {
          showToast("Generate or enter PrivateKey first");
        } else {
          showToast(status.wgPubKey, 3500);
        }
      } else if (sel == 7) {
        beginTextEdit(EditTarget::WgPeerPubKey, "WG Peer PublicKey", status.wgPeerPubKey);
      } else if (sel == 8) {
        beginTextEdit(EditTarget::WgPsk, "WG PresharedKey (Optional)", status.wgPsk);
      } else if (sel == 9) {
        beginTextEdit(EditTarget::WgEndpoint, "WG Peer Endpoint (host:port)", status.wgEndpoint);
      } else if (sel == 10) {
        beginTextEdit(EditTarget::WgAddress, "WG Interface Address CIDR", status.wgAddress);
      } else if (sel == 11) {
        beginTextEdit(EditTarget::WgDns, "WG DNS Server", status.wgDns);
      }
    }
  };

  auto render = [&]() {
    if (!visible) return;
    pt.checkAndReload();

    neo.clearBg();

    // Header Bar (Y=0..22)
    XSetForeground(dpy, gc, pt.spec.bgHeader);
    XFillRectangle(dpy, pix, gc, 0, 0, kWinWidth, 22);
    neo.drawPango(layoutIcon, &pt.colYellow, 6, 0, 22, kIconShield);
    neo.drawPango(layoutMain, &pt.colWhite, 24, 0, 22, "Privacy Center", 148);

    int activeCount = (status.torActive ? 1 : 0) +
                      (status.gswarpActive ? 1 : 0) +
                      (status.ovpnActive ? 1 : 0) +
                      (status.gsocketActive ? 1 : 0) +
                      (status.wgActive ? 1 : 0);
    std::string topBadge = (activeCount > 0)
                               ? (std::to_string(activeCount) + " ON")
                               : "OFF";
    int tbw = neo.pangoWidth(layoutSmall, topBadge);
    neo.drawPango(layoutSmall, (activeCount > 0) ? &pt.colGreen : &pt.colMuted,
                  kWinWidth - tbw - 6, 0, 22, topBadge);

    // 5-Tab Bar (Y=22..46)
    XSetForeground(dpy, gc, pt.spec.bgHeader);
    XFillRectangle(dpy, pix, gc, 0, 22, kWinWidth, 24);
    XSetForeground(dpy, gc, pt.spec.border);
    XDrawLine(dpy, pix, gc, 0, 21, kWinWidth, 21);
    XDrawLine(dpy, pix, gc, 0, 45, kWinWidth, 45);

    const char* tabLabels[5] = {"1:Tor", "2:Warp", "3:OVPN", "4:GS", "5:WG"};
    bool tabActiveSvc[5] = {
      status.torActive,
      status.gswarpActive,
      status.ovpnActive,
      status.gsocketActive,
      status.wgActive
    };
    int tabW = kWinWidth / 5; // 48px each
    for (int t = 0; t < 5; ++t) {
      bool isSel = (static_cast<int>(activeTab) == t);
      if (isSel) {
        XSetForeground(dpy, gc, pt.spec.selBg);
        XFillRectangle(dpy, pix, gc, t * tabW, 22, tabW, 23);
        XSetForeground(dpy, gc, pt.spec.accent);
        XFillRectangle(dpy, pix, gc, t * tabW, 43, tabW, 2);
      }
      XftColor* tCol = isSel ? &pt.colWhite
                             : (tabActiveSvc[t] ? &pt.colGreen : &pt.colMuted);
      int tw = neo.pangoWidth(layoutSmall, tabLabels[t]);
      neo.drawPango(layoutSmall, tCol,
                    t * tabW + (tabW - tw) / 2, 22, 22, tabLabels[t]);
    }

    // Status Summary Card (Y=48..88, height 40)
    XSetForeground(dpy, gc, pt.spec.bgAltEven);
    XFillRectangle(dpy, pix, gc, 4, 48, kWinWidth - 8, 40);
    XSetForeground(dpy, gc, pt.spec.border);
    XDrawRectangle(dpy, pix, gc, 4, 48, kWinWidth - 9, 39);

    std::string cardLine1;
    std::string cardLine2;
    bool svcOn = false;
    bool natOn = false;
    bool tetOn = false;

    if (activeTab == PrivTab::Tor) {
      svcOn = status.torActive;
      natOn = status.torNative;
      tetOn = status.torTether;
      cardLine1 = std::string("Tor: ") +
                  (svcOn ? ("ACTIVE (" + status.torBootstrapped + ")") : "STOPPED (0% CPU)");
    } else if (activeTab == PrivTab::GsWarp) {
      svcOn = status.gswarpActive;
      natOn = status.gswarpNative;
      tetOn = status.gswarpTether;
      cardLine1 = std::string("GS-Warp: ") +
                  (svcOn ? ("ACTIVE (" + status.gswarpTunIp + ")") : "STOPPED (0% CPU)");
    } else if (activeTab == PrivTab::OpenVpn) {
      svcOn = status.ovpnActive;
      natOn = status.ovpnNative;
      tetOn = status.ovpnTether;
      cardLine1 = std::string("OpenVPN: ") +
                  (svcOn ? ("ACTIVE (" + status.ovpnTunIp + ")") : "STOPPED (0% CPU)");
    } else if (activeTab == PrivTab::GSocket) {
      svcOn = status.gsocketActive;
      natOn = status.gsocketNative;
      tetOn = status.gsocketTether;
      cardLine1 = std::string("GSocket: ") +
                  (svcOn ? ("ON (TCP " + status.gsocketPort + ")") : "STOPPED (0% CPU)");
    } else {
      svcOn = status.wgActive;
      natOn = status.wgNative;
      tetOn = status.wgTether;
      cardLine1 = std::string("WireGuard: ") +
                  (svcOn ? ("ACTIVE (" + status.wgTunIp + ")") : "STOPPED (0% CPU)");
    }

    if (natOn && tetOn) {
      cardLine2 = "Route: Native + Wi-Fi/USB Tether";
    } else if (natOn) {
      cardLine2 = "Route: Native Phone Traffic Only";
    } else if (tetOn) {
      cardLine2 = "Route: Wi-Fi/USB Tethered Only";
    } else {
      cardLine2 = "Route: Direct (Tunnel Routing OFF)";
    }

    neo.drawPango(layoutSmall, svcOn ? &pt.colGreen : &pt.colOrange,
                  10, 50, 18, cardLine1, kWinWidth - 20);
    neo.drawPango(layoutSmall, (natOn || tetOn) ? &pt.colBlue : &pt.colMuted,
                  10, 68, 18, cardLine2, kWinWidth - 20);

    // Interactive Rows (Y=92..266, 6 visible rows of height 29px = 174px)
    std::vector<RowItem> rows = buildTabRows(activeTab);
    int tIdx = static_cast<int>(activeTab);
    int totalRows = static_cast<int>(rows.size());
    if (rowSel[tIdx] >= totalRows) rowSel[tIdx] = std::max(0, totalRows - 1);
    constexpr int kListY = 92;
    constexpr int kRowH = 29;
    constexpr int kVisRows = 6;

    if (rowSel[tIdx] < scrollOff[tIdx]) {
      scrollOff[tIdx] = rowSel[tIdx];
    } else if (rowSel[tIdx] >= scrollOff[tIdx] + kVisRows) {
      scrollOff[tIdx] = rowSel[tIdx] - kVisRows + 1;
    }

    for (int i = 0; i < kVisRows; ++i) {
      int idx = scrollOff[tIdx] + i;
      if (idx >= totalRows) break;
      const auto& r = rows[idx];
      int ry = kListY + i * kRowH;
      bool isSel = (idx == rowSel[tIdx]);

      uint32_t bg = isSel ? pt.spec.selBg
                          : ((idx % 2 == 0) ? pt.spec.bgAltEven : pt.spec.bgAltOdd);
      XSetForeground(dpy, gc, bg);
      XFillRectangle(dpy, pix, gc, 4, ry, kWinWidth - 10, kRowH - 1);

      neo.drawPango(layoutSmall, isSel ? &pt.colWhite : &pt.colLight,
                    10, ry, kRowH - 1, r.label, kWinWidth - 62);

      if (r.toggleState >= 0) {
        bool on = (r.toggleState == 1);
        neo.drawPango(layoutIcon, on ? &pt.colGreen : &pt.colMuted,
                      kWinWidth - 30, ry, kRowH - 1,
                      on ? kIconToggleOn : kIconToggleOff);
      } else if (!r.rightBadge.empty()) {
        int bw = neo.pangoWidth(layoutSmall, r.rightBadge);
        neo.drawPango(layoutSmall, isSel ? &pt.colYellow : &pt.colMuted,
                      kWinWidth - bw - 12, ry, kRowH - 1, r.rightBadge);
      }
    }

    if (totalRows > kVisRows) {
      neo.drawScrollbar(kWinWidth - 5, kListY, kVisRows * kRowH,
                        totalRows, kVisRows, scrollOff[tIdx]);
    }

    // Modal Overlays
    if (modal == PrivModal::EditText) {
      int mx = 8;
      int my = 56;
      int mw = kWinWidth - 16;
      int mh = 168;
      XSetForeground(dpy, gc, pt.spec.bgOverlay);
      XFillRectangle(dpy, pix, gc, mx, my, mw, mh);
      XSetForeground(dpy, gc, pt.spec.accent);
      XDrawRectangle(dpy, pix, gc, mx, my, mw - 1, mh - 1);

      neo.drawPango(layoutSmall, &pt.colYellow, mx + 8, my + 6, 20,
                    editTitle, mw - 64);
      int mbw = neo.pangoWidth(layoutSmall, textModeBadge());
      neo.drawPango(layoutSmall, &pt.colGreen, mx + mw - mbw - 8, my + 6, 20,
                    textModeBadge());

      // Input Box
      int bx = mx + 8;
      int by = my + 32;
      int bw = mw - 16;
      int bh = 36;
      XSetForeground(dpy, gc, pt.spec.bgInputFocus);
      XFillRectangle(dpy, pix, gc, bx, by, bw, bh);
      XSetForeground(dpy, gc, pt.spec.border);
      XDrawRectangle(dpy, pix, gc, bx, by, bw - 1, bh - 1);

      std::string disp = tailFitPangoText(layoutSmall, editBuf + "_", bw - 10);
      neo.drawPango(layoutSmall, &pt.colWhite, bx + 5, by + 8, 20, disp, bw - 10);

      neo.drawPango(layoutSmall, &pt.colMuted, mx + 8, my + 78, 18,
                    "#:Mode (abc/123/Sym)  *:Bksp", mw - 16);
      neo.drawPango(layoutSmall, &pt.colMuted, mx + 8, my + 98, 18,
                    "0-9:Multi-tap or XIM input", mw - 16);
      neo.drawPango(layoutSmall, &pt.colLight, mx + 8, my + 124, 18,
                    "Len: " + std::to_string(editBuf.size()) + " chars", mw - 16);

      neo.drawSoftbar("Save", "OK", "Cancel", &pt.colYellow);
    } else if (modal == PrivModal::FilePicker) {
      int mx = 6;
      int my = 32;
      int mw = kWinWidth - 12;
      int mh = kWinHeight - 32 - 28;
      XSetForeground(dpy, gc, pt.spec.bgOverlay);
      XFillRectangle(dpy, pix, gc, mx, my, mw, mh);
      XSetForeground(dpy, gc, pt.spec.accent);
      XDrawRectangle(dpy, pix, gc, mx, my, mw - 1, mh - 1);

      std::string dirLabel = tailFitPangoText(layoutSmall, pickerDir, mw - 16);
      neo.drawPango(layoutSmall, &pt.colYellow, mx + 8, my + 4, 20, dirLabel, mw - 16);
      XSetForeground(dpy, gc, pt.spec.border);
      XDrawLine(dpy, pix, gc, mx + 2, my + 24, mx + mw - 2, my + 24);

      constexpr int kPickRowH = 26;
      constexpr int kPickVis = 8;
      int totalPick = static_cast<int>(pickerEntries.size());
      if (pickerSel >= totalPick) pickerSel = std::max(0, totalPick - 1);
      if (pickerSel < pickerScroll) pickerScroll = pickerSel;
      else if (pickerSel >= pickerScroll + kPickVis) pickerScroll = pickerSel - kPickVis + 1;

      for (int i = 0; i < kPickVis; ++i) {
        int idx = pickerScroll + i;
        if (idx >= totalPick) break;
        const auto& fe = pickerEntries[idx];
        int ry = my + 26 + i * kPickRowH;
        bool isSel = (idx == pickerSel);
        if (isSel) {
          XSetForeground(dpy, gc, pt.spec.selBg);
          XFillRectangle(dpy, pix, gc, mx + 3, ry, mw - 6, kPickRowH - 1);
        }
        neo.drawPango(layoutIcon, fe.isDir ? &pt.colYellow : &pt.colBlue,
                      mx + 8, ry, kPickRowH - 1, fe.isDir ? kIconFolder : kIconFileText);
        neo.drawPango(layoutSmall, isSel ? &pt.colWhite : &pt.colLight,
                      mx + 26, ry, kPickRowH - 1, fe.name, mw - 34);
      }
      neo.drawSoftbar("Choose", "Open", "Cancel", &pt.colYellow);
    } else {
      neo.drawSoftbar("Stop All", "Change", "Close", &pt.colYellow);
    }

    if (!toastMsg.empty() && nowMs() < toastUntilMs) {
      neo.drawToast(toastMsg);
    } else if (!toastMsg.empty()) {
      toastMsg.clear();
    }

    neo.present();
  };

  if (!isPreload) {
    openWindow(openArg);
    render();
  }

  int xfd = ConnectionNumber(dpy);

  while (gRunning) {
    if (fifoFd >= 0) {
      for (const std::string& cmd : readFifoLines(fifoFd)) {
        if (cmd == "NOP") {
          continue;
        }
        if (cmd == "RELOAD_THEME") {
          neo.reloadTheme();
          if (visible) {
            render();
          }
          continue;
        }
        if (cmd == "CLOSE") {
          closeWindow();
          continue;
        }
        if (cmd == "OPEN") {
          openWindow("");
          render();
          continue;
        }
        if (cmd.rfind("OPEN ", 0) == 0) {
          openWindow(cmd.substr(5));
          render();
          continue;
        }
      }
    }

    if (visible && ::access("/tmp/bananarchy_duress_mode", F_OK) == 0) {
      closeWindow();
      continue;
    }

    if (visible && neo.checkReloadTheme()) {
      render();
    }

    while (XPending(dpy) > 0) {
      XEvent ev;
      XNextEvent(dpy, &ev);
      if (ev.type == Expose) {
        if (visible && ev.xexpose.count == 0) {
          render();
        }
      } else if (ev.type == VisibilityNotify && visible &&
                 ev.xvisibility.state != VisibilityUnobscured) {
        if (isAnotherPluginActive("privacy")) {
          closeWindow();
        } else {
          XRaiseWindow(dpy, win);
          grabPluginKeyboard(dpy, win);
          render();
        }
      } else if (ev.type == KeyPress) {
        if (!visible) continue;
        unsigned int kc = ev.xkey.keycode;
        unsigned int st = ev.xkey.state;
        KeySym sym = XLookupKeysym(&ev.xkey, (st & ShiftMask) ? 1 : 0);

        if (querySoftkeysDown(dpy) == 3) {
          writeSoftkeySuppress(nowMs() + 400);
          closeWindow();
          sendPluginCommand("xdrawer", "OPEN");
          continue;
        }

        if (isPowerKey(sym, kc)) {
          closeWindow();
          openPowerMenuFromPlugin(dpy);
          continue;
        }

        // Modal: Text Editor
        if (modal == PrivModal::EditText) {
          if (isRightSoftkey(sym, kc) || sym == XK_Escape) {
            writeSoftkeySuppress(nowMs() + 250);
            modal = PrivModal::None;
            render();
            continue;
          }
          if (isLeftSoftkey(sym, kc) || sym == XK_Return || sym == XK_KP_Enter) {
            writeSoftkeySuppress(nowMs() + 250);
            commitTextEdit();
            render();
            continue;
          }
          if (handleMultiTapKey(editBuf, sym, kc, st)) {
            render();
          }
          continue;
        }

        // Modal: File Picker
        if (modal == PrivModal::FilePicker) {
          if (isRightSoftkey(sym, kc) || sym == XK_Escape || sym == XK_BackSpace) {
            writeSoftkeySuppress(nowMs() + 250);
            modal = PrivModal::None;
            render();
            continue;
          }
          if (sym == XK_Up || sym == XK_KP_Up) {
            int n = static_cast<int>(pickerEntries.size());
            if (n > 0) pickerSel = (pickerSel > 0) ? (pickerSel - 1) : (n - 1);
            render();
            continue;
          }
          if (sym == XK_Down || sym == XK_KP_Down) {
            int n = static_cast<int>(pickerEntries.size());
            if (n > 0) pickerSel = (pickerSel + 1 < n) ? (pickerSel + 1) : 0;
            render();
            continue;
          }
          if (isLeftSoftkey(sym, kc) || sym == XK_Return || sym == XK_KP_Enter) {
            writeSoftkeySuppress(nowMs() + 250);
            if (pickerSel >= 0 && pickerSel < static_cast<int>(pickerEntries.size())) {
              FileEntry chosen = pickerEntries[pickerSel];
              if (chosen.isDir) {
                pickerDir = chosen.fullPath;
                pickerEntries = listDirectoryEntries(pickerDir);
                pickerSel = 0;
                pickerScroll = 0;
              } else {
                modal = PrivModal::None;
                if (filePickTarget == FilePickTarget::GsWarpOvpn) {
                  runPrivacyCtlCapture({"gswarp", "config", "", chosen.fullPath});
                  showToast("GS-Warp OVPN: " + chosen.name);
                } else if (filePickTarget == FilePickTarget::OpenVpnConfig) {
                  runPrivacyCtlCapture({"openvpn", "config", chosen.fullPath});
                  showToast("OpenVPN: " + chosen.name);
                } else if (filePickTarget == FilePickTarget::WgImportConf) {
                  runPrivacyCtlCapture({"wireguard", "import", chosen.fullPath});
                  showToast("Imported " + chosen.name);
                }
                refreshStatus();
              }
            }
            render();
            continue;
          }
          continue;
        }

        // Main View Key Handling
        if (isRightSoftkey(sym, kc) || sym == XK_Escape ||
            sym == XK_BackSpace || sym == XF86XK_HangupPhone ||
            sym == XK_Cancel) {
          writeSoftkeySuppress(nowMs() + 300);
          closeWindow();
          continue;
        }

        // Left Softkey: Stop All active privacy tunnels immediately
        if (isLeftSoftkey(sym, kc)) {
          writeSoftkeySuppress(nowMs() + 250);
          runPrivacyCtlCapture({"stop-all"});
          refreshStatus();
          showToast("All privacy services stopped");
          render();
          continue;
        }

        // Left / Right arrows or 1..5 to switch tabs
        if (sym == XK_Left || sym == XK_KP_Left) {
          int t = static_cast<int>(activeTab);
          activeTab = static_cast<PrivTab>((t + 4) % 5);
          render();
          continue;
        }
        if (sym == XK_Right || sym == XK_KP_Right) {
          int t = static_cast<int>(activeTab);
          activeTab = static_cast<PrivTab>((t + 1) % 5);
          render();
          continue;
        }

        char dch = mapDialKey(sym, kc, st);
        if (dch >= '1' && dch <= '5') {
          activeTab = static_cast<PrivTab>(dch - '1');
          render();
          continue;
        }

        if (sym == XK_Up || sym == XK_KP_Up) {
          int tIdx = static_cast<int>(activeTab);
          int n = static_cast<int>(buildTabRows(activeTab).size());
          if (n > 0) {
            rowSel[tIdx] = (rowSel[tIdx] > 0) ? (rowSel[tIdx] - 1) : (n - 1);
          }
          render();
          continue;
        }

        if (sym == XK_Down || sym == XK_KP_Down) {
          int tIdx = static_cast<int>(activeTab);
          int n = static_cast<int>(buildTabRows(activeTab).size());
          if (n > 0) {
            rowSel[tIdx] = (rowSel[tIdx] + 1 < n) ? (rowSel[tIdx] + 1) : 0;
          }
          render();
          continue;
        }

        if (sym == XK_Return || sym == XK_KP_Enter ||
            sym == XF86XK_Send || sym == XF86XK_Phone) {
          activateCurrentRow();
          render();
          continue;
        }
      }
    }

    int timeoutMs = -1;
    if (visible) {
      int64_t now = nowMs();
      if (!toastMsg.empty()) {
        int64_t rem = toastUntilMs - now;
        if (rem <= 0) {
          toastMsg.clear();
          render();
        } else {
          timeoutMs = static_cast<int>(std::min<int64_t>(rem, 1000));
        }
      }
      // Poll status only while visible and a service is active/bootstrapping
      if (status.torActive || status.gswarpActive || status.ovpnActive ||
          status.gsocketActive || status.wgActive) {
        int64_t since = now - lastStatusPollMs;
        if (since >= 2500) {
          refreshStatus();
          render();
          timeoutMs = 2500;
        } else {
          int waitMs = static_cast<int>(2500 - since);
          if (timeoutMs < 0 || waitMs < timeoutMs) {
            timeoutMs = waitMs;
          }
        }
      }
    }

    struct pollfd pfds[2] {};
    pfds[0].fd = xfd;
    pfds[0].events = POLLIN;
    pfds[1].fd = fifoFd;
    pfds[1].events = POLLIN;
    ::poll(pfds, (fifoFd >= 0) ? 2 : 1, timeoutMs);
  }

  closeWindow();
  if (fifoFd >= 0) {
    ::close(fifoFd);
  }
  if (daemonLockFd >= 0) {
    ::close(daemonLockFd);
  }
  ::unlink(getPluginFifoPath("privacy").c_str());
  ::unlink(daemonPidPath.c_str());
  return 0;
}

int privacy_plugin_init(const DwmHostApi* host) {
  if (host && host->spawn_plugin) {
    host->spawn_plugin("privacy", "--preload");
  }
  return 0;
}

}  // namespace

extern "C" __attribute__((visibility("default"))) const DwmPlugin dwm_plugin_entry = {
  DWM_PLUGIN_API_VERSION,
  "privacy",
  "Privacy Center (Tor, GS-Warp, OpenVPN, GSocket, WireGuard)",
  privacy_plugin_init,
  nullptr,
  nullptr,
  nullptr,
  nullptr,
  privacy_run_main
};
