// SPDX-License-Identifier: GPL-2.0-only
// Bananarchy Networks & Bluetooth Manager Plugin (networks.so / xnetworks)

#include "phone_data.h"
#include "../sxmo-dwm/dwm_plugin.h"

#include <X11/Xatom.h>
#include <X11/Xft/Xft.h>
#include <X11/Xutil.h>
#include <pango/pangoxft.h>
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <cerrno>
#include <clocale>

#ifdef None
#undef None
#endif

namespace {

using namespace bananarchy;

volatile sig_atomic_t gRunning = 1;

void handleSignal(int) {
  gRunning = 0;
}

enum class NetTab {
  Wifi = 0,
  Cellular = 1,
  Bluetooth = 2,
};

enum class NetModal {
  None = 0,
  WifiActions = 1,
  WifiPassword = 2,
  ApnEditor = 3,
  BtActions = 4,
  BtNameEditor = 5,
  ObexActions = 6,
  ObexDirPicker = 7,
  ObexIncomingPrompt = 8,
  BtPairingPrompt = 9,
  HotspotEditor = 10,
};

struct HotspotConfig {
  bool active = false;
  std::string ssid = "Bananarchy";
  std::string pass = "bananarchy";
  std::string ipv6Mode = "auto";
};

HotspotConfig queryHotspotConfig() {
  HotspotConfig hc;
  int rc = 0;
  std::string out = runCaptureCmd("/usr/bin/bananarchy-hotspot get-config 2>/dev/null", &rc);
  if (out.empty()) {
    out = runCaptureCmd("doas -n /usr/bin/bananarchy-hotspot get-config 2>/dev/null", &rc);
  }
  std::istringstream iss(out);
  std::string line;
  while (std::getline(iss, line)) {
    line = trimStr(line);
    size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string k = line.substr(0, eq);
    std::string v = line.substr(eq + 1);
    if (k == "SSID" && !v.empty()) hc.ssid = v;
    else if (k == "PASS" && !v.empty()) hc.pass = v;
    else if (k == "PSK" && !v.empty() && hc.pass == "bananarchy") hc.pass = v;
    else if (k == "IPV6_MODE" && (v == "auto" || v == "on" || v == "off")) hc.ipv6Mode = v;
    else if (k == "ACTIVE") hc.active = (v == "1");
  }
  return hc;
}

constexpr const char* kIconHeadphones = "\xef\x80\xa5"; // U+F025 headphones
constexpr const char* kIconKeyboard = "\xef\x84\x9c";   // U+F11C keyboard
constexpr const char* kIconMouse = "\xef\x89\x85";      // U+F245 mouse pointer
constexpr const char* kIconAirplane = "\xf3\xb0\x80\x9d"; // U+F001D airplane
constexpr const char* kIconCellOff = "\xf3\xb0\xa5\x90";  // U+F0950 cell disabled

enum class BtDevKind {
  Generic = 0,
  Audio = 1,
  Gamepad = 2,
  Keyboard = 3,
  Mouse = 4,
  Phone = 5,
};

enum class TextMode {
  Lower = 0,  // abc
  Title = 1,  // Abc
  Upper = 2,  // ABC
  Num = 3,    // 123
  Sym = 4,    // Sym
};

const char* kMultiTapMap[10] = {
  " 0+_-",          // 0
  kMultiTapPunct1,  // 1
  "abc2",           // 2
  "def3",           // 3
  "ghi4",           // 4
  "jkl5",           // 5
  "mno6",           // 6
  "pqrs7",          // 7
  "tuv8",           // 8
  "wxyz9"           // 9
};

const char* kSymTapMap[10] = {
  " 0+=",           // 0
  ".,?!@1",         // 1
  "_-/:;2",         // 2
  "#*&$%3",         // 3
  "()[]{}4",        // 4
  "<>\"'`5",        // 5
  "\\|^~6",         // 6
  "+-=*7",          // 7
  "$,.:8",          // 8
  "!?;:9"           // 9
};

void popUtf8Char(std::string& s) {
  if (s.empty()) return;
  while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) {
    s.pop_back();
  }
  if (!s.empty()) s.pop_back();
}

struct WifiApEntry {
  std::string ssid;
  int signal = 0;
  std::string security;
  bool inUse = false;
  bool isSaved = false;
};

struct CellularNetInfo {
  bool gsmConfigured = false;
  bool gsmActive = false;
  std::string gsmConName;
  std::string apn;
  std::string username;
  std::string ipType = "ipv4v6";
  std::string wwanIp;
  std::string wlanIp;
  bool hotspotActive = false;
  std::string hotspotInfo;
  bool usbShareActive = false;
};

struct BtDeviceEntry {
  std::string mac;
  std::string name;
  bool paired = false;
  bool connected = false;
  BtDevKind kind = BtDevKind::Generic;
  std::string profileLabel;
  int batteryPct = -1;
};

struct BtControllerState {
  std::string name = "Bananarchy";
  bool discoverable = true;
  int activeCount = 0;
  std::string activeSummary;
};

std::string getSystemHostname() {
  char buf[128] = {};
  if (::gethostname(buf, sizeof(buf) - 1) == 0 && buf[0] != '\0') {
    std::string h = trimStr(buf);
    if (!h.empty()) return h;
  }
  std::ifstream in("/etc/hostname");
  std::string line;
  if (in.is_open() && std::getline(in, line)) {
    line = trimStr(line);
    if (!line.empty()) return line;
  }
  return "Bananarchy";
}

std::string readSavedBtName() {
  std::string path = getHomeDirPath() + "/.config/sxmo/bt_name";
  std::ifstream in(path);
  std::string line;
  if (in.is_open() && std::getline(in, line)) {
    line = trimStr(line);
    if (!line.empty()) return line;
  }
  return getSystemHostname();
}

void writeSavedBtName(const std::string& name) {
  std::string dir = getHomeDirPath() + "/.config/sxmo";
  ::mkdir(dir.c_str(), 0755);
  std::ofstream out(dir + "/bt_name", std::ios::trunc);
  if (out.is_open()) {
    out << name << "\n";
  }
}

bool readSavedBtDiscoverable() {
  std::string path = getHomeDirPath() + "/.config/sxmo/bt_discoverable";
  std::ifstream in(path);
  std::string line;
  if (in.is_open() && std::getline(in, line)) {
    std::string v = toLowerStr(trimStr(line));
    if (v == "1" || v == "on" || v == "yes" || v == "true") {
      return true;
    }
    if (!v.empty()) return false;
  }
  return false;
}

void writeSavedBtDiscoverable(bool disc) {
  std::string dir = getHomeDirPath() + "/.config/sxmo";
  ::mkdir(dir.c_str(), 0755);
  std::ofstream out(dir + "/bt_discoverable", std::ios::trunc);
  if (out.is_open()) {
    out << (disc ? "1\n" : "0\n");
  }
}

constexpr const char* kObexIpcDir = "/run/bananarchy/bt-obex";
constexpr const char* kObexPromptPath = "/run/bananarchy/bt-obex/prompt.tsv";
constexpr const char* kObexDecisionPath = "/run/bananarchy/bt-obex/decision.tsv";
constexpr const char* kPairPromptPath = "/run/bananarchy/bt-obex/pair_prompt.tsv";
constexpr const char* kPairDecisionPath = "/run/bananarchy/bt-obex/pair_decision.tsv";
constexpr const char* kBtOpDonePath = "/run/bananarchy/bt-obex/op_done.tsv";
constexpr const char* kBtStateTsvPath = "/run/bananarchy/bt-obex/bt_state.tsv";

std::string shortenHomePath(const std::string& p) {
  if (p.empty()) return "~/Downloads";
  std::string home = getHomeDir();
  if (p == home) return "~";
  if (p.rfind(home + "/", 0) == 0) {
    return "~/" + p.substr(home.size() + 1);
  }
  return p;
}

std::string readSavedObexDir() {
  std::string fallback = getHomeDir() + "/Downloads";
  if (!isDuressMode()) {
    std::string cfgPath = getHomeDirPath() + "/.config/sxmo/bt_obex_dir";
    std::ifstream in(cfgPath);
    std::string line;
    if (in.is_open() && std::getline(in, line)) {
      line = trimStr(line);
      if (!line.empty() && line[0] == '/' &&
          line.find('\t') == std::string::npos &&
          line.find("..") == std::string::npos) {
        return line;
      }
    }
  }
  ::mkdir(fallback.c_str(), 0755);
  return fallback;
}

void writeSavedObexDir(const std::string& rawDir) {
  std::string dir = trimStr(rawDir);
  if (dir.empty() || dir[0] != '/') {
    dir = getHomeDir() + "/Downloads";
  }
  ::mkdir(dir.c_str(), 0755);
  if (isDuressMode()) return;
  std::string cfgDir = getHomeDirPath() + "/.config/sxmo";
  ::mkdir(cfgDir.c_str(), 0755);
  std::ofstream out(cfgDir + "/bt_obex_dir", std::ios::trunc);
  if (out.is_open()) {
    out << dir << "\n";
  }
}

std::string formatBytesShort(int64_t b) {
  if (b <= 0) return "Unknown size";
  char buf[48];
  if (b >= 1024LL * 1024LL) {
    std::snprintf(buf, sizeof(buf), "%.1f MB", static_cast<double>(b) / (1024.0 * 1024.0));
  } else if (b >= 1024) {
    std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(b) / 1024.0);
  } else {
    std::snprintf(buf, sizeof(buf), "%lld B", static_cast<long long>(b));
  }
  return buf;
}

struct ObexPromptInfo {
  bool active = false;
  std::string reqId;
  std::string senderName;
  std::string senderMac;
  std::string fileName;
  int64_t fileBytes = 0;
  std::string targetDir;
};

ObexPromptInfo readObexPromptFile() {
  ObexPromptInfo p;
  std::ifstream in(kObexPromptPath);
  std::string line;
  if (!in.is_open() || !std::getline(in, line)) return p;
  line = trimStr(line);
  if (line.empty()) return p;
  std::vector<std::string> cols;
  std::stringstream ss(line);
  std::string c;
  while (std::getline(ss, c, '\t')) {
    cols.push_back(c);
  }
  if (cols.size() < 4 || cols[0].empty()) return p;
  p.active = true;
  p.reqId = cols[0];
  p.senderName = cols[1];
  p.senderMac = cols[2];
  p.fileName = cols[3];
  p.fileBytes = (cols.size() >= 5) ? std::atoll(cols[4].c_str()) : 0;
  p.targetDir = (cols.size() >= 6 && !cols[5].empty()) ? cols[5] : readSavedObexDir();
  return p;
}

void writeObexDecision(const std::string& reqId, bool accept, const std::string& targetDir) {
  if (reqId.empty()) return;
  ::mkdir("/run/bananarchy", 0755);
  ::mkdir(kObexIpcDir, 0755);
  std::string tmpPath = std::string(kObexDecisionPath) + ".tmp";
  {
    std::ofstream out(tmpPath, std::ios::trunc);
    if (out.is_open()) {
      out << reqId << "\t" << (accept ? "ACCEPT" : "REJECT") << "\t" << targetDir << "\n";
    }
  }
  ::rename(tmpPath.c_str(), kObexDecisionPath);
}

struct BtPairPromptInfo {
  bool active = false;
  std::string reqId;
  std::string mode;  // CONFIRM, PIN, PASSKEY, DISPLAY
  std::string devName;
  std::string devMac;
  std::string code;
  int entered = 0;
};

BtPairPromptInfo readPairPromptFile() {
  BtPairPromptInfo p;
  std::ifstream in(kPairPromptPath);
  std::string line;
  if (!in.is_open() || !std::getline(in, line)) return p;
  line = trimStr(line);
  if (line.empty()) return p;
  std::vector<std::string> cols;
  std::stringstream ss(line);
  std::string c;
  while (std::getline(ss, c, '\t')) {
    cols.push_back(c);
  }
  if (cols.size() < 4 || cols[0].empty() || cols[1].empty()) return p;
  p.active = true;
  p.reqId = cols[0];
  p.mode = cols[1];
  p.devName = cols[2];
  p.devMac = cols[3];
  if (cols.size() >= 5) p.code = cols[4];
  if (cols.size() >= 6) p.entered = std::atoi(cols[5].c_str());
  return p;
}

void writePairDecision(const std::string& reqId, bool accept, const std::string& value) {
  if (reqId.empty()) return;
  ::mkdir("/run/bananarchy", 0755);
  ::mkdir(kObexIpcDir, 0755);
  std::string tmpPath = std::string(kPairDecisionPath) + ".tmp";
  {
    std::ofstream out(tmpPath, std::ios::trunc);
    if (out.is_open()) {
      out << reqId << "\t" << (accept ? "ACCEPT" : "REJECT") << "\t" << value << "\n";
    }
  }
  ::rename(tmpPath.c_str(), kPairDecisionPath);
}

bool isLidClosedState() {
  std::ifstream in("/run/bananarchy/lid-state");
  std::string line;
  if (in.is_open() && std::getline(in, line)) {
    std::string low = toLowerStr(trimStr(line));
    if (low.rfind("closed", 0) == 0) return true;
  }
  return false;
}

void wakeDisplayForObex(Display* dpy) {
  if (isLidClosedState()) {
    runAsyncArgv("/usr/bin/bananarchy-lid-gate.sh", "wake");
    return;
  }
  int saved = readIntFile("/tmp/sxmo_saved_brightness", -1);
  if (saved <= 1) {
    saved = readIntFile("/sys/class/backlight/backlight/max_brightness", 14);
    if (saved <= 1) saved = 14;
  }
  writeIntFile("/sys/class/backlight/backlight/bl_power", 0);
  writeIntFile("/sys/class/backlight/backlight/brightness", saved);
  writeIntFile("/sys/class/leds/white:kbd_backlight/brightness", 255);
  if (dpy) {
    XForceScreenSaver(dpy, ScreenSaverReset);
  }
}

struct BtRxStatus {
  std::string state = "IDLE";
  std::string fileName;
  std::string detail = "Ready (~/Downloads)";
  std::string savedPath;
  int pct = 0;
};

BtRxStatus readBtRxStatus() {
  BtRxStatus st;
  st.detail = "Ready (" + shortenHomePath(readSavedObexDir()) + ")";
  std::ifstream in("/tmp/bananarchy_bt_rx.status");
  std::string line;
  if (!in.is_open() || !std::getline(in, line)) {
    return st;
  }
  line = trimStr(line);
  if (line.empty()) return st;
  std::vector<std::string> cols;
  std::stringstream ss(line);
  std::string c;
  while (std::getline(ss, c, '\t')) {
    cols.push_back(c);
  }
  if (!cols.empty()) st.state = cols[0];
  if (st.state == "PENDING" && cols.size() >= 4) {
    st.fileName = cols[1];
    st.detail = cols[2] + " (" + cols[3] + ")";
  } else if (st.state == "RECEIVING" && cols.size() >= 5) {
    st.fileName = cols[1];
    st.detail = cols[4];
    st.pct = std::clamp(std::atoi(cols[4].c_str()), 0, 100);
  } else if (st.state == "RECEIVED" && cols.size() >= 4) {
    st.fileName = cols[1];
    st.detail = cols[2];
    st.savedPath = cols[3];
    st.pct = 100;
  } else if (cols.size() >= 2) {
    st.detail = cols[1];
  }
  return st;
}

bool isWifiEnabledFast() {
  std::string out = runCaptureCmd("/usr/sbin/rfkill list wifi 2>/dev/null");
  if (out.find("Soft blocked: yes") != std::string::npos ||
      out.find("Hard blocked: yes") != std::string::npos) {
    return false;
  }
  std::string nm = trimStr(runCaptureCmd("nmcli radio wifi 2>/dev/null"));
  if (nm == "disabled") return false;
  return true;
}

bool isBtEnabledFast() {
  if (::access("/run/bluetoothd.pid", F_OK) != 0) {
    // supervise-daemon normally writes /run/bluetoothd.pid, but a manually
    // started bluetoothd (or a different OpenRC supervisor) may not.  Ask
    // BlueZ directly before declaring the controller absent.
    std::string show = runCaptureCmd("timeout 2 bluetoothctl show 2>/dev/null");
    if (show.find("Powered:") == std::string::npos ||
        show.find("Powered: no") != std::string::npos)
      return false;
  }
  std::string out = runCaptureCmd("/usr/sbin/rfkill list bluetooth 2>/dev/null");
  if (out.find("Soft blocked: yes") != std::string::npos ||
      out.find("Hard blocked: yes") != std::string::npos) {
    return false;
  }
  return true;
}

std::vector<WifiApEntry> queryWifiList(bool forceRescan) {
  std::vector<WifiApEntry> list;
  std::unordered_set<std::string> savedSsids;

  std::string conOut = runCaptureCmd(
      "nmcli -t -f NAME,TYPE connection show 2>/dev/null");
  {
    std::istringstream ss(conOut);
    std::string line;
    while (std::getline(ss, line)) {
      size_t col = line.rfind(':');
      if (col == std::string::npos) continue;
      std::string nm = line.substr(0, col);
      std::string tp = line.substr(col + 1);
      if (tp.find("wireless") != std::string::npos && !nm.empty()) {
        savedSsids.insert(nm);
      }
    }
  }

  std::string cmd = std::string("nmcli -t -f IN-USE,SSID,SIGNAL,SECURITY device wifi list --rescan ") +
                    (forceRescan ? "yes" : "no") + " 2>/dev/null";
  std::string out = runCaptureCmd(cmd);
  std::istringstream ss(out);
  std::string line;
  std::unordered_map<std::string, size_t> seenIdx;

  while (std::getline(ss, line)) {
    if (line.empty()) continue;
    // Parse IN-USE:SSID:SIGNAL:SECURITY (note SSID can contain escaped colons \:)
    size_t c1 = line.find(':');
    if (c1 == std::string::npos) continue;
    size_t c3 = line.rfind(':');
    if (c3 == std::string::npos || c3 <= c1) continue;
    size_t c2 = line.rfind(':', c3 - 1);
    if (c2 == std::string::npos || c2 <= c1) continue;

    std::string inUseStr = line.substr(0, c1);
    std::string rawSsid = line.substr(c1 + 1, c2 - c1 - 1);
    std::string sigStr = line.substr(c2 + 1, c3 - c2 - 1);
    std::string secStr = line.substr(c3 + 1);

    std::string ssid;
    for (size_t i = 0; i < rawSsid.size(); ++i) {
      if (rawSsid[i] == '\\' && i + 1 < rawSsid.size()) {
        ssid.push_back(rawSsid[++i]);
      } else {
        ssid.push_back(rawSsid[i]);
      }
    }
    ssid = trimStr(ssid);
    if (ssid.empty()) continue;

    WifiApEntry ap;
    ap.ssid = ssid;
    ap.signal = std::clamp(std::atoi(sigStr.c_str()), 0, 100);
    ap.security = (secStr == "--") ? "" : trimStr(secStr);
    ap.inUse = (inUseStr == "*");
    ap.isSaved = (savedSsids.count(ssid) > 0);

    auto it = seenIdx.find(ssid);
    if (it == seenIdx.end()) {
      seenIdx[ssid] = list.size();
      list.push_back(ap);
    } else {
      auto& existing = list[it->second];
      if (ap.inUse) existing.inUse = true;
      if (ap.signal > existing.signal) existing.signal = ap.signal;
      if (existing.security.empty() && !ap.security.empty()) {
        existing.security = ap.security;
      }
    }
  }

  std::sort(list.begin(), list.end(),
            [](const WifiApEntry& a, const WifiApEntry& b) {
              if (a.inUse != b.inUse) return a.inUse > b.inUse;
              if (a.isSaved != b.isSaved) return a.isSaved > b.isSaved;
              return a.signal > b.signal;
            });
  return list;
}

CellularNetInfo queryCellularInfo() {
  CellularNetInfo info;

  std::string allCons = runCaptureCmd(
      "nmcli -t -f NAME,TYPE,ACTIVE connection show 2>/dev/null");
  std::istringstream ss(allCons);
  std::string line;
  while (std::getline(ss, line)) {
    size_t c2 = line.rfind(':');
    if (c2 == std::string::npos) continue;
    size_t c1 = line.rfind(':', c2 - 1);
    if (c1 == std::string::npos) continue;
    std::string nm = line.substr(0, c1);
    std::string tp = line.substr(c1 + 1, c2 - c1 - 1);
    std::string act = line.substr(c2 + 1);
    if (tp == "gsm" && info.gsmConName.empty()) {
      info.gsmConfigured = true;
      info.gsmConName = nm;
      info.gsmActive = (act == "yes");
    }
    if (nm == "Hotspot" && act == "yes") {
      info.hotspotActive = true;
    }
    if (nm == "USBNetworkShare" && act == "yes") {
      info.usbShareActive = true;
    }
  }
  if (!info.hotspotActive) {
    struct stat st {};
    if (::stat("/run/bananarchy/hotspot.active", &st) == 0) {
      info.hotspotActive = true;
    }
  }
  if (!info.usbShareActive) {
    struct stat st {};
    if (::stat("/tmp/bananarchy_usb_tether.active", &st) == 0) {
      info.usbShareActive = true;
    }
  }

  if (info.gsmConfigured && !info.gsmConName.empty()) {
    std::string det = runCaptureCmd(
        "nmcli -t -f gsm.apn,gsm.username connection show " +
        shellQuote(info.gsmConName) + " 2>/dev/null");
    std::istringstream ds(det);
    std::string dline;
    while (std::getline(ds, dline)) {
      if (dline.rfind("gsm.apn:", 0) == 0) {
        info.apn = trimStr(dline.substr(8));
        if (info.apn == "--") info.apn.clear();
      } else if (dline.rfind("gsm.username:", 0) == 0) {
        info.username = trimStr(dline.substr(13));
        if (info.username == "--") info.username.clear();
      }
    }
    if (info.apn.empty()) info.apn = info.gsmConName;
  }

  std::string ipOut = runCaptureCmd("ip -4 -o addr show 2>/dev/null");
  std::istringstream ips(ipOut);
  while (std::getline(ips, line)) {
    size_t inetPos = line.find("inet ");
    if (inetPos == std::string::npos) continue;
    std::string rest = line.substr(inetPos + 5);
    size_t sp = rest.find(' ');
    std::string cidr = (sp == std::string::npos) ? rest : rest.substr(0, sp);
    if (line.find("wwan") != std::string::npos ||
        line.find("rmnet") != std::string::npos) {
      info.wwanIp = cidr;
    } else if (line.find("wlan") != std::string::npos) {
      info.wlanIp = cidr;
    }
  }

  return info;
}

const char* iconForBtDevice(const BtDeviceEntry& d) {
  switch (d.kind) {
    case BtDevKind::Audio:    return kIconHeadphones;
    case BtDevKind::Gamepad:  return kIconGamepad;
    case BtDevKind::Keyboard: return kIconKeyboard;
    case BtDevKind::Mouse:    return kIconMouse;
    case BtDevKind::Phone:    return kIconPhone;
    default:                  return kIconBluetooth;
  }
}

// BlueZ discovery is tied to the D-Bus client that called StartDiscovery.
// A short-lived `bluetoothctl scan on` can therefore drop every unpaired
// device as soon as it exits, and a following `bluetoothctl devices` query
// (from a different process) legitimately returns an empty list.  Keep the
// scan stream itself: it contains "[NEW] Device AA:BB:... Name" and
// "[CHG] Device AA:BB:... Name: ..." lines for every device seen.
std::string stripBtAnsi(const std::string& in) {
  std::string out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size();) {
    if (in[i] == '\033' && i + 1 < in.size() && in[i + 1] == '[') {
      size_t j = i + 2;
      while (j < in.size() &&
             (std::isdigit(static_cast<unsigned char>(in[j])) || in[j] == ';' ||
              in[j] == '?' || in[j] == '!' || in[j] == '<' || in[j] == '>' ||
              in[j] == '='))
        ++j;
      if (j < in.size())
        ++j;
      i = j;
      continue;
    }
    if (in[i] != '\r')
      out.push_back(in[i]);
    ++i;
  }
  return out;
}

bool isBluetoothMac(const std::string& s) {
  if (s.size() != 17)
    return false;
  for (size_t i = 0; i < s.size(); ++i) {
    if (i % 3 == 2) {
      if (s[i] != ':')
        return false;
    } else if (!std::isxdigit(static_cast<unsigned char>(s[i]))) {
      return false;
    }
  }
  return true;
}

std::vector<BtDeviceEntry> parseBtScanDevices(const std::string& raw) {
  std::vector<BtDeviceEntry> out;
  std::unordered_map<std::string, size_t> byMac;
  std::istringstream ss(stripBtAnsi(raw));
  std::string line;
  while (std::getline(ss, line)) {
    size_t pos = line.find("Device ");
    if (pos == std::string::npos)
      continue;
    std::string mac = trimStr(line.substr(pos + 7, 17));
    if (!isBluetoothMac(mac))
      continue;
    bool removed = (line.find("[DEL]") != std::string::npos);
    std::string rest = trimStr(line.substr(pos + 7 + 17));
    std::string name;
    if (rest.rfind("Name:", 0) == 0 || rest.rfind("Alias:", 0) == 0) {
      name = trimStr(rest.substr(rest.find(':') + 1));
    } else if (!rest.empty() && rest.find(':') == std::string::npos &&
               rest.rfind("RSSI", 0) != 0 && rest.rfind("TxPower", 0) != 0) {
      name = rest;
    }
    auto it = byMac.find(mac);
    if (it == byMac.end()) {
      if (removed)
        continue;
      BtDeviceEntry d;
      d.mac = mac;
      d.name = name.empty() ? mac : name;
      byMac[mac] = out.size();
      out.push_back(d);
    } else if (!name.empty()) {
      out[it->second].name = name;
    }
  }
  return out;
}

struct BtRawDevSnapshot {
  std::string mac;
  std::string name;
  bool paired = false;
  bool connected = false;
  std::string icon;
  unsigned long devClass = 0;
  bool hasClass = false;
  int batteryPct = -1;
  std::string uuidsLow;
};

struct BtStateSnapshot {
  bool valid = false;
  bool powered = false;
  bool discoverable = false;
  std::string alias;
  std::vector<BtRawDevSnapshot> devs;
};

std::vector<std::string> splitTabCols(const std::string& line) {
  std::vector<std::string> cols;
  size_t start = 0;
  while (start <= line.size()) {
    size_t pos = line.find('\t', start);
    if (pos == std::string::npos) {
      cols.push_back(line.substr(start));
      break;
    }
    cols.push_back(line.substr(start, pos - start));
    start = pos + 1;
  }
  return cols;
}

BtStateSnapshot parseBtStateTsv(const std::string& raw) {
  BtStateSnapshot snap;
  std::istringstream ss(raw);
  std::string line;
  while (std::getline(ss, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) continue;
    std::vector<std::string> cols = splitTabCols(line);
    if (cols[0] == "CTRL" && cols.size() >= 3) {
      snap.valid = true;
      snap.powered = (cols[1] == "1");
      snap.discoverable = (cols[2] == "1");
      if (cols.size() >= 4) snap.alias = trimStr(cols[3]);
    } else if (cols[0] == "DEV" && cols.size() >= 8) {
      std::string mac = trimStr(cols[1]);
      if (!isBluetoothMac(mac)) continue;
      BtRawDevSnapshot dev;
      dev.mac = mac;
      dev.name = trimStr(cols[2]);
      if (dev.name.empty()) dev.name = mac;
      dev.paired = (cols[3] == "1");
      dev.connected = (cols[4] == "1");
      dev.icon = toLowerStr(trimStr(cols[5]));
      std::string clsStr = trimStr(cols[6]);
      if (!clsStr.empty()) {
        char* endp = nullptr;
        unsigned long cls = std::strtoul(clsStr.c_str(), &endp, 0);
        if (endp != clsStr.c_str() && cls != 0) {
          dev.devClass = cls;
          dev.hasClass = true;
        }
      }
      std::string batStr = trimStr(cols[7]);
      if (!batStr.empty()) {
        char* endp = nullptr;
        long bp = std::strtol(batStr.c_str(), &endp, 10);
        if (endp != batStr.c_str() && bp >= 0 && bp <= 100) {
          dev.batteryPct = static_cast<int>(bp);
        }
      }
      if (cols.size() >= 9) dev.uuidsLow = toLowerStr(trimStr(cols[8]));
      snap.devs.push_back(std::move(dev));
    }
  }
  return snap;
}

BtStateSnapshot loadBtStateSnapshot(bool forceFresh) {
  int obexPid = readIntFile("/tmp/bananarchy_bt_obex.pid");
  bool obexAlive = (obexPid > 0 && (::kill(obexPid, 0) == 0 || errno == EPERM));
  struct stat st = {};
  if (!forceFresh && obexAlive &&
      ::stat(kBtStateTsvPath, &st) == 0 && st.st_size > 0) {
    std::ifstream in(kBtStateTsvPath);
    if (in.is_open()) {
      std::ostringstream oss;
      oss << in.rdbuf();
      BtStateSnapshot parsed = parseBtStateTsv(oss.str());
      if (parsed.valid) return parsed;
    }
  }
  std::string raw = runCaptureCmd(
      "timeout 2 /usr/bin/bananarchy-bt-obex dump-state 2>/dev/null");
  return parseBtStateTsv(raw);
}

const BtStateSnapshot* gCachedBtSnapshot = nullptr;

void classifyBtDevice(
    BtDeviceEntry& d,
    const std::string& paRaw,
    const std::unordered_map<std::string, std::string>& cardActiveProfile,
    const std::string& iconLow,
    unsigned long devClass,
    bool hasClass,
    const std::string& hintsLow) {
  std::string macU = d.mac;
  for (char& c : macU) {
    if (c == ':') c = '_';
  }
  bool hasPaSink = (paRaw.find("bluez_output." + macU) != std::string::npos);
  bool hasPaSrc = (paRaw.find("bluez_input." + macU) != std::string::npos);
  std::string nameLow = toLowerStr(d.name);

  bool hasA2dp = (hintsLow.find("0000110b-") != std::string::npos ||
                  hintsLow.find("audio sink") != std::string::npos);
  bool hasHfp = (hintsLow.find("00001108-") != std::string::npos ||
                 hintsLow.find("0000111e-") != std::string::npos);
  bool hasHid = (hintsLow.find("00001124-") != std::string::npos ||
                 hintsLow.find("00001812-") != std::string::npos ||
                 hintsLow.find("human interface device") != std::string::npos);

  unsigned long majorClass = hasClass ? (devClass & 0x1F00UL) : 0;
  unsigned long minorClass = hasClass ? (devClass & 0x00FFUL) : 0;
  bool isCoDPhoneOrPc =
      (hasClass && (majorClass == 0x0100UL || majorClass == 0x0200UL));
  bool isCoDAudio = (hasClass && majorClass == 0x0400UL);
  bool isCoDGamepad =
      (hasClass && majorClass == 0x0500UL &&
       ((minorClass & 0x3CUL) == 0x04UL || (minorClass & 0x3CUL) == 0x08UL));
  bool isCoDKeyboard =
      (hasClass && majorClass == 0x0500UL && (minorClass & 0x40UL) != 0);
  bool isCoDMouse =
      (hasClass && majorClass == 0x0500UL && (minorClass & 0xC0UL) == 0x80UL);

  bool isPhoneOrPc =
      (iconLow == "phone" || iconLow == "computer" || isCoDPhoneOrPc);

  if (iconLow == "input-gaming" || iconLow == "input-joystick" ||
      isCoDGamepad ||
      nameLow.find("gamepad") != std::string::npos ||
      nameLow.find("controller") != std::string::npos ||
      nameLow.find("joy-con") != std::string::npos ||
      nameLow.find("dualshock") != std::string::npos ||
      nameLow.find("dualsense") != std::string::npos ||
      nameLow.find("8bitdo") != std::string::npos ||
      nameLow.find("xbox") != std::string::npos) {
    d.kind = BtDevKind::Gamepad;
    d.profileLabel = "HID Gamepad";
  } else if (iconLow == "input-keyboard" || isCoDKeyboard ||
             nameLow.find("keyboard") != std::string::npos ||
             nameLow.find("keychron") != std::string::npos) {
    d.kind = BtDevKind::Keyboard;
    d.profileLabel = "HID Keyboard";
  } else if (iconLow == "input-mouse" || iconLow == "input-tablet" ||
             isCoDMouse ||
             nameLow.find("mouse") != std::string::npos ||
             nameLow.find("trackpad") != std::string::npos) {
    d.kind = BtDevKind::Mouse;
    d.profileLabel = "HID Mouse";
  } else if (isPhoneOrPc) {
    d.kind = BtDevKind::Phone;
    d.profileLabel = "OBEX/PAN";
  } else if (hasPaSink || hasPaSrc || hasA2dp || hasHfp || isCoDAudio ||
             iconLow.rfind("audio-", 0) == 0) {
    d.kind = BtDevKind::Audio;
    if (d.connected) {
      auto it = cardActiveProfile.find("bluez_card." + macU);
      std::string activeProf =
          (it != cardActiveProfile.end()) ? toLowerStr(it->second) : "";
      if (activeProf.rfind("headset-head-unit", 0) == 0 ||
          activeProf.find("hfp") != std::string::npos ||
          activeProf.find("hsp") != std::string::npos) {
        d.profileLabel = "HSP/HFP";
      } else if (activeProf.rfind("a2dp", 0) == 0) {
        d.profileLabel = "A2DP";
      } else if (hasPaSrc) {
        d.profileLabel = "HSP/HFP";
      } else if (hasPaSink) {
        d.profileLabel = "A2DP";
      } else if (hasA2dp) {
        d.profileLabel = "A2DP";
      } else if (hasHfp) {
        d.profileLabel = "HSP/HFP";
      } else {
        d.profileLabel = "A2DP";
      }
    } else {
      if (hasA2dp && hasHfp) d.profileLabel = "Audio A2DP/HFP";
      else if (hasHfp) d.profileLabel = "Audio HSP/HFP";
      else d.profileLabel = "Audio A2DP";
    }
  } else if (hasHid) {
    d.kind = BtDevKind::Keyboard;
    d.profileLabel = "HID Input";
  }
}

std::vector<BtDeviceEntry> queryBtDevices(const std::string& scanRaw = "") {
  std::vector<BtDeviceEntry> out;
  std::unordered_map<std::string, const BtRawDevSnapshot*> snapByMac;
  bool usingSnapshot = (gCachedBtSnapshot && gCachedBtSnapshot->valid);

  if (usingSnapshot) {
    for (const auto& rd : gCachedBtSnapshot->devs) {
      BtDeviceEntry d;
      d.mac = rd.mac;
      d.name = rd.name;
      d.paired = rd.paired;
      d.connected = rd.connected;
      d.batteryPct = rd.batteryPct;
      out.push_back(d);
      snapByMac[rd.mac] = &rd;
    }
  } else {
    std::unordered_set<std::string> pairedMacs;
    std::unordered_set<std::string> connectedMacs;

    auto parseMacSet = [](const std::string& raw,
                          std::unordered_set<std::string>& dst) {
      std::istringstream ss(raw);
      std::string line;
      while (std::getline(ss, line)) {
        if (line.rfind("Device ", 0) == 0 && line.size() >= 24) {
          dst.insert(line.substr(7, 17));
        }
      }
    };

    parseMacSet(runCaptureCmd("timeout 2 bluetoothctl devices Paired 2>/dev/null || "
                              "timeout 2 bluetoothctl paired-devices 2>/dev/null"),
                pairedMacs);
    parseMacSet(runCaptureCmd("timeout 2 bluetoothctl devices Connected 2>/dev/null"),
                connectedMacs);

    std::string allRaw = runCaptureCmd("timeout 2 bluetoothctl devices 2>/dev/null");
    std::istringstream ss(allRaw);
    std::string line;
    while (std::getline(ss, line)) {
      if (line.rfind("Device ", 0) != 0 || line.size() < 24) continue;
      BtDeviceEntry d;
      d.mac = line.substr(7, 17);
      d.name = (line.size() > 25) ? trimStr(line.substr(25)) : d.mac;
      d.paired = (pairedMacs.count(d.mac) > 0);
      d.connected = (connectedMacs.count(d.mac) > 0);
      out.push_back(d);
    }
  }

  auto isRawMacName = [](const BtDeviceEntry& e) {
    if (e.name == e.mac) return true;
    if (e.name.size() == 17 && e.name[2] == '-' && e.name[5] == '-') return true;
    return false;
  };
  // Merge what the scan actually saw with the persistent device list.  BlueZ
  // may have dropped unpaired devices when the discovery client exited, so
  // the scan stream is the authoritative source for a fresh Scan action.
  for (const auto& found : parseBtScanDevices(scanRaw)) {
    bool known = false;
    for (auto& d : out) {
      if (d.mac != found.mac) continue;
      known = true;
      if (isRawMacName(d) && !isRawMacName(found))
        d.name = found.name;
      break;
    }
    if (!known)
      out.push_back(found);
  }
  std::sort(out.begin(), out.end(),
            [&](const BtDeviceEntry& a, const BtDeviceEntry& b) {
              if (a.connected != b.connected) return a.connected > b.connected;
              if (a.paired != b.paired) return a.paired > b.paired;
              bool aRaw = isRawMacName(a);
              bool bRaw = isRawMacName(b);
              if (aRaw != bRaw) return aRaw < bRaw;
              return a.name < b.name;
            });

  bool anyConnected = false;
  for (const auto& d : out) {
    if (d.connected) {
      anyConnected = true;
      break;
    }
  }
  std::string paRaw;
  std::unordered_map<std::string, std::string> cardActiveProfile;
  if (anyConnected) {
    paRaw = runCaptureCmd(
        "pactl list sinks short 2>/dev/null; pactl list sources short 2>/dev/null; "
        "pactl list cards 2>/dev/null");
    std::istringstream pss(paRaw);
    std::string pline;
    std::string curCard;
    while (std::getline(pss, pline)) {
      std::string t = trimStr(pline);
      if (t.rfind("Name: bluez_card.", 0) == 0) {
        curCard = trimStr(t.substr(6));
      } else if (!curCard.empty() && t.rfind("Active Profile:", 0) == 0) {
        cardActiveProfile[curCard] = trimStr(t.substr(15));
        curCard.clear();
      }
    }
  }

  std::unordered_map<std::string, std::string> infoByMac;
  if (!usingSnapshot) {
    std::string infoCmd;
    int infoCount = 0;
    for (const auto& d : out) {
      if (infoCount >= 24) break;
      if (d.connected || d.paired || !isRawMacName(d)) {
        infoCmd += "printf '===BTDEV %s===\\n' " + shellQuote(d.mac) +
                   "; timeout 1 bluetoothctl info " + shellQuote(d.mac) +
                   " 2>/dev/null; ";
        ++infoCount;
      }
    }
    if (!infoCmd.empty()) {
      std::string batchInfo = runCaptureCmd(infoCmd);
      std::istringstream iss(batchInfo);
      std::string iline;
      std::string curMac;
      while (std::getline(iss, iline)) {
        if (iline.rfind("===BTDEV ", 0) == 0 && iline.size() >= 26) {
          curMac = iline.substr(9, 17);
        } else if (!curMac.empty()) {
          infoByMac[curMac] += iline + "\n";
        }
      }
    }
  }

  for (auto& d : out) {
    if (usingSnapshot) {
      auto sit = snapByMac.find(d.mac);
      if (sit != snapByMac.end() && sit->second) {
        const BtRawDevSnapshot* rd = sit->second;
        classifyBtDevice(d, paRaw, cardActiveProfile, rd->icon, rd->devClass,
                         rd->hasClass, rd->uuidsLow);
      } else {
        classifyBtDevice(d, paRaw, cardActiveProfile, "", 0, false, "");
      }
      continue;
    }

    std::string info = infoByMac[d.mac];
    std::string infoLow = toLowerStr(info);
    std::string iconLow;
    unsigned long devClass = 0;
    bool hasClass = false;
    {
      std::istringstream issInfo(infoLow);
      std::string il;
      while (std::getline(issInfo, il)) {
        std::string t = trimStr(il);
        if (t.rfind("icon:", 0) == 0) {
          iconLow = trimStr(t.substr(5));
        } else if (t.rfind("class:", 0) == 0) {
          std::string cs = trimStr(t.substr(6));
          char* endp = nullptr;
          unsigned long cls = std::strtoul(cs.c_str(), &endp, 0);
          if (endp != cs.c_str() && cls != 0) {
            devClass = cls;
            hasClass = true;
          }
        }
      }
    }
    classifyBtDevice(d, paRaw, cardActiveProfile, iconLow, devClass, hasClass,
                     infoLow);

    size_t batPos = info.find("Battery Percentage:");
    if (batPos != std::string::npos) {
      size_t lp = info.find('(', batPos);
      size_t rp = info.find(')', batPos);
      if (lp != std::string::npos && rp != std::string::npos && rp > lp + 1) {
        d.batteryPct = std::clamp(
            std::atoi(info.substr(lp + 1, rp - lp - 1).c_str()), 0, 100);
      }
    }
  }

  std::sort(out.begin(), out.end(),
            [&](const BtDeviceEntry& a, const BtDeviceEntry& b) {
              if (a.connected != b.connected) return a.connected > b.connected;
              if (a.paired != b.paired) return a.paired > b.paired;
              bool aRaw = isRawMacName(a);
              bool bRaw = isRawMacName(b);
              if (aRaw != bRaw) return aRaw < bRaw;
              return a.name < b.name;
            });
  return out;
}

BtControllerState queryBtController(bool btOn,
                                    const std::vector<BtDeviceEntry>& devs) {
  BtControllerState st;
  st.name = readSavedBtName();
  st.discoverable = readSavedBtDiscoverable();

  if (btOn) {
    if (gCachedBtSnapshot && gCachedBtSnapshot->valid) {
      st.discoverable = gCachedBtSnapshot->discoverable;
      const std::string& al = gCachedBtSnapshot->alias;
      if (!al.empty() && al.rfind("BlueZ", 0) != 0 &&
          ::access((getHomeDirPath() + "/.config/sxmo/bt_name").c_str(), F_OK) != 0) {
        st.name = al;
      }
    } else {
      std::string showOut = runCaptureCmd("timeout 2 bluetoothctl show 2>/dev/null");
      std::istringstream ss(showOut);
      std::string line;
      while (std::getline(ss, line)) {
        std::string t = trimStr(line);
        if (t.rfind("Discoverable:", 0) == 0) {
          std::string v = toLowerStr(trimStr(t.substr(13)));
          if (v == "yes") st.discoverable = true;
          else if (v == "no") st.discoverable = false;
        } else if (t.rfind("Alias:", 0) == 0) {
          std::string al = trimStr(t.substr(6));
          if (!al.empty() && al.rfind("BlueZ", 0) != 0 &&
              ::access((getHomeDirPath() + "/.config/sxmo/bt_name").c_str(), F_OK) != 0) {
            st.name = al;
          }
        }
      }
    }
  }

  for (const auto& d : devs) {
    if (!d.connected) continue;
    ++st.activeCount;
    std::string item = d.name;
    if (!d.profileLabel.empty()) {
      item += " (" + d.profileLabel + ")";
    }
    if (st.activeSummary.empty()) {
      st.activeSummary = item;
    } else {
      st.activeSummary += ", " + item;
    }
  }
  return st;
}

int runNetworksApp(int argc, char** argv) {
  gRunning = 1;
  std::setlocale(LC_ALL, "");
  XSetLocaleModifiers("");

  bool isPreload = false;
  std::string openArg;

  const char* base0 = std::strrchr(argv[0], '/');
  base0 = base0 ? (base0 + 1) : argv[0];
  if (base0 && (strcasecmp(base0, "xbluetooth") == 0 ||
                strcasecmp(base0, "bluetooth") == 0)) {
    openArg = "bluetooth";
  }

  for (int i = 1; i < argc; ++i) {
    if (!argv[i]) continue;
    if (std::strcmp(argv[i], "--preload") == 0) {
      isPreload = true;
    } else if (argv[i][0] != '-') {
      openArg = argv[i];
    }
  }

  std::string daemonPidPath = getPluginDaemonPidPath("networks");
  std::string activePidPath = getRuntimeFile("xnetworks.pid");

  if (isPluginDaemonAlive("networks")) {
    if (!isPreload) {
      sendPluginCommand("networks",
                        openArg.empty() ? "OPEN" : ("OPEN " + openArg));
    }
    return 0;
  }

  writeIntFile(daemonPidPath, static_cast<int>(::getpid()));
  int fifoFd = setupPluginDaemonFifo("networks");

  struct sigaction sa {};
  sa.sa_handler = handleSignal;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);

  NeoWindow neo;
  if (!neo.create("xnetworks", "XNetworks", "Networks & Bluetooth",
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
  auto& colWhite = pt.colWhite;
  auto& colLight = pt.colLight;
  auto& colMuted = pt.colMuted;
  auto& colYellow = pt.colYellow;
  auto& colGreen = pt.colGreen;
  auto& colBlue = pt.colBlue;
  auto& colOrange = pt.colOrange;

  NetTab activeTab = NetTab::Wifi;
  NetModal modal = NetModal::None;

  bool wifiOn = true;
  std::vector<WifiApEntry> wifiList;
  int wifiRowSel = 0; // 0 = Wi-Fi Toggle, 1 = Hotspot Toggle, 2 = Hotspot Setup, 3..N = APs

  HotspotConfig hsConfig;
  std::string hsSsidEdit;
  std::string hsPassEdit;
  std::string hsIpv6Edit = "auto";
  int hsFieldSel = 0; // 0 = SSID, 1 = Password, 2 = IPv6, 3 = Save

  CellularNetInfo cellInfo;
  int cellRowSel = 0; // 0 = Mobile Data, 1 = Configure APN, 2 = Wi-Fi Hotspot, 3 = USB Share

  bool btOn = false;
  std::vector<BtDeviceEntry> btList;
  BtControllerState btCtrl;
  BtRxStatus btRx;
  std::string btNameEdit;
  int btRowSel = 0;   // 0=Power, 1=Discoverable, 2=Device Name, 3=Scan, 4=OBEX Rx, 5..N=Devices

  int actionSel = 0;

  // Wi-Fi Password modal state
  WifiApEntry targetAp;
  std::string wifiPassword;
  bool showPassword = false;
  bool airplaneMode = (::access("/run/bananarchy/airplane-mode", F_OK) == 0);
  bool cellOffMode = (::access("/run/bananarchy/cell-off", F_OK) == 0);

  // APN Editor modal state
  std::string apnName;
  std::string apnUser;
  std::string apnPass;
  int apnFieldSel = 0; // 0 = APN, 1 = Username, 2 = Password, 3 = Save

  // Bluetooth target device
  BtDeviceEntry targetBt;
  bool forceFreshBtState = false;

  // Incoming OBEX confirmation & directory picker state
  ObexPromptInfo obexPrompt;
  int obexPromptSel = 0;
  bool openedForObexPrompt = false;
  bool pendingDeferredObexPrompt = false;
  std::string obexPickerDir;
  std::vector<std::pair<std::string, std::string>> obexPickerEntries;
  int obexPickerSel = 0;
  bool obexPickerForPrompt = false;

  // Bluetooth pairing confirmation / PIN / passkey prompt state
  BtPairPromptInfo pairPrompt;
  int pairPromptSel = 0;
  std::string pairInput;
  bool openedForPairPrompt = false;
  bool pendingDeferredPairPrompt = false;

  // Multi-tap state for text inputs
  TextMode textMode = TextMode::Lower;
  int lastTapDigit = -1;
  int lastTapCycle = 0;
  int64_t lastTapMs = 0;

  std::string statusBanner;
  int64_t statusBannerUntilMs = 0;

  bool visible = false;
  int64_t openStartMs = 0;
  int64_t startupIgnoreUntilMs = 0;
  bool initialSoftkeysReleased = true;
  int softkeyPending = 0;
  int64_t softkeyDeadlineMs = 0;

  auto setBanner = [&](const std::string& msg, int durationMs = 2300) {
    statusBanner = msg;
    statusBannerUntilMs = nowMs() + durationMs;
  };

  auto refreshCurrentTab = [&](bool forceScan = false) {
    airplaneMode = (::access("/run/bananarchy/airplane-mode", F_OK) == 0);
    cellOffMode = (::access("/run/bananarchy/cell-off", F_OK) == 0);
    if (activeTab == NetTab::Wifi) {
      wifiOn = isWifiEnabledFast();
      hsConfig = queryHotspotConfig();
      if (wifiOn) {
        wifiList = queryWifiList(forceScan);
      } else {
        wifiList.clear();
      }
      int maxRow = 2 + static_cast<int>(wifiList.size());
      if (wifiRowSel > maxRow) wifiRowSel = maxRow;
    } else if (activeTab == NetTab::Cellular) {
      cellInfo = queryCellularInfo();
    } else if (activeTab == NetTab::Bluetooth) {
      btOn = isBtEnabledFast();
      std::string scanRaw;
      BtStateSnapshot snap;
      if (btOn) {
        int obexPid = readIntFile("/tmp/bananarchy_bt_obex.pid");
        if (obexPid <= 0 || (::kill(obexPid, 0) != 0 && errno != EPERM)) {
          runAsyncCmd("doas -n /usr/bin/bananarchy-bt-obex start >/dev/null 2>&1");
        }
        btRx = readBtRxStatus();
        snap = loadBtStateSnapshot(forceFreshBtState);
        forceFreshBtState = false;
        if (forceScan) {
          // Keep the scan output: BlueZ discovery is client-scoped, so a
          // separate `bluetoothctl devices` call after the scan can be empty.
          // Also power the controller on when bluetoothd left it down, which
          // is common on the WCNSS controller of the 2720 Flip.
          bool needPowerOn = false;
          if (snap.valid) {
            needPowerOn = !snap.powered;
          } else {
            std::string show = runCaptureCmd(
                "timeout 2 bluetoothctl show 2>/dev/null");
            needPowerOn = (show.find("Powered: no") != std::string::npos ||
                           show.find("Powered:") == std::string::npos);
          }
          if (needPowerOn) {
            runCaptureCmd("timeout 2 bluetoothctl power on >/dev/null 2>&1");
          }
          scanRaw = runCaptureCmd(
              "timeout 16 bluetoothctl --timeout 15 scan on 2>/dev/null || "
              "timeout 12 bluetoothctl scan on 2>/dev/null || true");
          snap = loadBtStateSnapshot(true);
        }
        gCachedBtSnapshot = snap.valid ? &snap : nullptr;
        btList = queryBtDevices(scanRaw);
      } else {
        forceFreshBtState = false;
        btList.clear();
        gCachedBtSnapshot = nullptr;
      }
      btCtrl = queryBtController(btOn, btList);
      gCachedBtSnapshot = nullptr;
      int maxRow = btOn ? (4 + static_cast<int>(btList.size())) : 2;
      if (btRowSel > maxRow) btRowSel = maxRow;
    }
  };

  auto loadObexPickerDir = [&](const std::string& rawDir) {
    std::string target = trimStr(rawDir);
    if (target.empty() || target[0] != '/') {
      target = readSavedObexDir();
    }
    ::mkdir(target.c_str(), 0755);
    char resolved[4096];
    if (::realpath(target.c_str(), resolved) != nullptr) {
      target = resolved;
    }
    if (isDuressMode()) {
      std::string root = kDuressHomeDirPath;
      if (target != root && target.rfind(root + "/", 0) != 0) {
        target = root + "/Downloads";
        ::mkdir(target.c_str(), 0755);
      }
    }
    obexPickerDir = target;
    obexPickerEntries.clear();
    obexPickerEntries.push_back({"[Use This Folder]", obexPickerDir});

    std::string minRoot = isDuressMode() ? std::string(kDuressHomeDirPath) : "/";
    if (obexPickerDir != minRoot && obexPickerDir != "/") {
      size_t sl = obexPickerDir.rfind('/');
      std::string parent = (sl == 0 || sl == std::string::npos) ? "/" : obexPickerDir.substr(0, sl);
      obexPickerEntries.push_back({".. (Parent Folder)", parent});
    }

    if (!isDuressMode()) {
      std::string home = getHomeDirPath();
      if (obexPickerDir == home) {
        for (const char* sub : {"Downloads", "Pictures", "Music", "Documents"}) {
          std::string p = home + "/" + sub;
          ::mkdir(p.c_str(), 0755);
        }
      }
      struct stat sdSt {};
      if (::stat("/media/sdcard", &sdSt) == 0 && S_ISDIR(sdSt.st_mode) &&
          obexPickerDir != "/media/sdcard") {
        obexPickerEntries.push_back({"[SD Card] /media/sdcard", "/media/sdcard"});
      }
    }

    std::vector<std::string> subNames;
    DIR* dir = ::opendir(obexPickerDir.c_str());
    if (dir) {
      struct dirent* ent;
      while ((ent = ::readdir(dir)) != nullptr) {
        std::string nm = ent->d_name;
        if (nm.empty() || nm[0] == '.') continue;
        std::string full = (obexPickerDir == "/") ? ("/" + nm) : (obexPickerDir + "/" + nm);
        struct stat st {};
        if (::stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
          subNames.push_back(nm);
        }
      }
      ::closedir(dir);
    }
    std::sort(subNames.begin(), subNames.end(),
              [](const std::string& a, const std::string& b) {
                return toLowerStr(a) < toLowerStr(b);
              });
    for (const auto& nm : subNames) {
      std::string full = (obexPickerDir == "/") ? ("/" + nm) : (obexPickerDir + "/" + nm);
      obexPickerEntries.push_back({"/ " + nm, full});
    }
    obexPickerSel = 0;
  };

  auto openObexDirPicker = [&](const std::string& initialDir, bool forPrompt) {
    obexPickerForPrompt = forPrompt;
    loadObexPickerDir(initialDir.empty() ? readSavedObexDir() : initialDir);
    modal = NetModal::ObexDirPicker;
  };

  auto commitObexPickerSelection = [&]() {
    writeSavedObexDir(obexPickerDir);
    if (obexPickerForPrompt) {
      obexPrompt.targetDir = obexPickerDir;
      modal = NetModal::ObexIncomingPrompt;
      obexPromptSel = 0;
    } else {
      btRx = readBtRxStatus();
      modal = NetModal::None;
      setBanner("OBEX folder: " + shortenHomePath(obexPickerDir));
    }
  };

  auto applyOpenArg = [&](const std::string& arg) {
    std::string a = toLowerStr(trimStr(arg));
    modal = NetModal::None;
    if (a == "bluetooth" || a == "bt" || a == "obex-prompt" || a == "pair-prompt") {
      activeTab = NetTab::Bluetooth;
    } else if (a == "cell" || a == "cellular" || a == "apn" || a == "hotspot") {
      activeTab = NetTab::Cellular;
    } else {
      activeTab = NetTab::Wifi;
    }
    refreshCurrentTab(false);
  };

  auto textModeLabel = [&]() -> const char* {
    if (isExternalKeyboardActive()) return "KBD";
    switch (textMode) {
      case TextMode::Lower: return "abc";
      case TextMode::Title: return "Abc";
      case TextMode::Upper: return "ABC";
      case TextMode::Num:   return "123";
      case TextMode::Sym:   return "Sym";
    }
    return "abc";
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
        return true;
      }
    }
    // Also accept direct ASCII keysyms from XIM / hardware keyboards
    if (sym >= 0x20 && sym <= 0x7e && !(state & (ControlMask | Mod1Mask))) {
      targetStr.push_back(static_cast<char>(sym));
      lastTapDigit = -1;
      return true;
    }
    return false;
  };

  auto drawPango = [&](PangoLayout* layout, XftColor* color, int x, int y, int h,
                       const std::string& text, int maxW = -1) -> int {
    return neo.drawPango(layout, color, x, y, h, text, maxW);
  };

  auto pangoTextWidth = [&](PangoLayout* layout, const std::string& text) -> int {
    return neo.pangoWidth(layout, text);
  };

  auto drawSoftkeyBar = [&](const std::string& leftLabel,
                            const std::string& centerLabel,
                            const std::string& rightLabel) {
    neo.drawSoftbar(leftLabel, centerLabel, rightLabel, &colWhite);
  };

  auto render = [&]() {
    if (!visible) return;
    pt.checkAndReload();

    XSetForeground(dpy, gc, pt.spec.bgMain);
    XFillRectangle(dpy, pix, gc, 0, 0, kWinWidth, kWinHeight);

    // Top Tab Bar (Y=0..30)
    XSetForeground(dpy, gc, pt.spec.bgHeader);
    XFillRectangle(dpy, pix, gc, 0, 0, kWinWidth, 30);
    XSetForeground(dpy, gc, pt.spec.border);
    XDrawLine(dpy, pix, gc, 0, 29, kWinWidth, 29);

    const char* tabLabels[3] = {"1:Wi-Fi", "2:Cell/APN", "3:Bluetooth"};
    int tabW = kWinWidth / 3;
    for (int t = 0; t < 3; ++t) {
      bool isSel = (static_cast<int>(activeTab) == t);
      if (isSel) {
        XSetForeground(dpy, gc, pt.spec.selBg);
        XFillRectangle(dpy, pix, gc, t * tabW, 0, tabW, 29);
        XSetForeground(dpy, gc, pt.spec.accent);
        XFillRectangle(dpy, pix, gc, t * tabW, 27, tabW, 2);
      }
      int tw = pangoTextWidth(layoutSmall, tabLabels[t]);
      drawPango(layoutSmall, isSel ? &colWhite : &colMuted,
                t * tabW + (tabW - tw) / 2, 0, 28, tabLabels[t]);
    }

    const int contentY = 32;
    const int contentH = kWinHeight - 32 - 26;

    if (activeTab == NetTab::Wifi) {
      // Row 0: Wi-Fi Power Toggle (height 28)
      bool sel0 = (wifiRowSel == 0);
      XSetForeground(dpy, gc, sel0 ? pt.spec.selBg : pt.spec.bgAltEven);
      XFillRectangle(dpy, pix, gc, 4, contentY, kWinWidth - 8, 28);
      drawPango(layoutIcon, wifiOn ? &colGreen : (airplaneMode ? &colOrange : &colMuted),
                10, contentY, 28, airplaneMode ? kIconAirplane : kIconWifi);
      drawPango(layoutMain, sel0 ? &colWhite : &colLight,
                32, contentY, 28,
                std::string("Wi-Fi Radio: ") + (wifiOn ? "ON" : (airplaneMode ? "Airplane" : "OFF")),
                kWinWidth - 64);
      drawPango(layoutIcon, wifiOn ? &colGreen : &colMuted,
                kWinWidth - 28, contentY, 28, wifiOn ? kIconToggleOn : kIconToggleOff);

      // Row 1: Wi-Fi Hotspot Toggle (height 26)
      bool sel1 = (wifiRowSel == 1);
      int row1Y = contentY + 29;
      XSetForeground(dpy, gc, sel1 ? pt.spec.selBg : pt.spec.bgAltOdd);
      XFillRectangle(dpy, pix, gc, 4, row1Y, kWinWidth - 8, 26);
      drawPango(layoutIcon, hsConfig.active ? &colGreen : &colMuted,
                10, row1Y, 26, kIconWifi);
      drawPango(layoutSmall, sel1 ? &colWhite : &colLight,
                32, row1Y, 26,
                std::string("Wi-Fi Hotspot: ") +
                    (hsConfig.active ? ("ON (" + hsConfig.ssid + ")") : "OFF"),
                kWinWidth - 64);
      drawPango(layoutIcon, hsConfig.active ? &colGreen : &colMuted,
                kWinWidth - 28, row1Y, 26, hsConfig.active ? kIconToggleOn : kIconToggleOff);

      // Row 2: Hotspot Setup (height 26)
      bool sel2 = (wifiRowSel == 2);
      int row2Y = contentY + 56;
      XSetForeground(dpy, gc, sel2 ? pt.spec.selBg : pt.spec.bgAltEven);
      XFillRectangle(dpy, pix, gc, 4, row2Y, kWinWidth - 8, 26);
      drawPango(layoutIcon, sel2 ? &colWhite : &colBlue,
                10, row2Y, 26, kIconEdit);
      drawPango(layoutSmall, sel2 ? &colWhite : &colLight,
                32, row2Y, 26,
                "Hotspot Setup: " + hsConfig.ssid + " [" + hsConfig.ipv6Mode + "]",
                kWinWidth - 40);

      int listY = contentY + 85;
      int listH = contentH - 85;
      if (!wifiOn) {
        drawPango(layoutMain,
                  airplaneMode ? &colOrange : (hsConfig.active ? &colGreen : &colMuted),
                  18, listY + 34, 24,
                  airplaneMode ? "Blocked by Airplane Mode."
                               : (hsConfig.active ? ("Hotspot AP: " + hsConfig.ssid)
                                                  : "Wi-Fi is turned off."),
                  kWinWidth - 36);
      } else if (wifiList.empty()) {
        drawPango(layoutMain, &colMuted, 18, listY + 34, 24,
                  "No networks found. Press Scan.");
      } else {
        const int rowH = 38;
        const int maxVis = listH / rowH; // 4 rows
        int apSel = std::max(0, wifiRowSel - 3);
        int startIdx = std::clamp(apSel - maxVis / 2, 0,
                                  std::max(0, static_cast<int>(wifiList.size()) - maxVis));
        for (int i = 0; i < maxVis && (startIdx + i) < static_cast<int>(wifiList.size()); ++i) {
          int idx = startIdx + i;
          const auto& ap = wifiList[idx];
          int ry = listY + i * rowH;
          bool isSel = (wifiRowSel == (idx + 3));

          XSetForeground(dpy, gc, isSel ? pt.spec.selBg
                                        : ((i % 2 == 0) ? pt.spec.bgAltEven : pt.spec.bgAltOdd));
          XFillRectangle(dpy, pix, gc, 4, ry, kWinWidth - 8, rowH - 2);

          drawPango(layoutIcon, ap.inUse ? &colGreen : (ap.isSaved ? &colBlue : &colLight),
                    10, ry + 1, 20, ap.security.empty() ? kIconWifi : kIconLock);
          drawPango(layoutMain, isSel ? &colWhite : &colLight,
                    30, ry + 1, 20, ap.ssid, kWinWidth - 42);

          std::string sub = std::to_string(ap.signal) + "% ";
          if (ap.inUse) sub += "[Connected] ";
          else if (ap.isSaved) sub += "[Saved] ";
          sub += ap.security.empty() ? "Open" : ap.security;
          drawPango(layoutSmall, ap.inUse ? &colGreen : (isSel ? &colLight : &colMuted),
                    30, ry + 19, 17, sub, kWinWidth - 42);
        }
      }
      drawSoftkeyBar("Scan", "Select", "Close");
    } else if (activeTab == NetTab::Cellular) {
      // Status Card (height 74)
      XSetForeground(dpy, gc, pt.spec.bgAltEven);
      XFillRectangle(dpy, pix, gc, 4, contentY, kWinWidth - 8, 74);
      XSetForeground(dpy, gc, pt.spec.border);
      XDrawRectangle(dpy, pix, gc, 4, contentY, kWinWidth - 9, 73);

      std::string cellSt = airplaneMode ? "Airplane Mode"
                           : (cellOffMode ? "Cell RF Off"
                           : (cellInfo.gsmActive ? "Connected"
                           : (cellInfo.gsmConfigured ? "Disconnected" : "Unconfigured")));
      XftColor* cellCol = (airplaneMode || cellOffMode) ? &colOrange
                          : (cellInfo.gsmActive ? &colGreen : &colOrange);
      drawPango(layoutMain, cellCol,
                10, contentY + 2, 20, "Radio: " + cellSt, 220);
      drawPango(layoutSmall, &colLight, 10, contentY + 22, 17,
                "APN: " + (cellInfo.apn.empty() ? "(not set)" : cellInfo.apn), 220);
      drawPango(layoutSmall, &colMuted, 10, contentY + 39, 17,
                "WWAN: " + (cellInfo.wwanIp.empty() ? "--" : cellInfo.wwanIp), 220);
      drawPango(layoutSmall, &colMuted, 10, contentY + 55, 17,
                "WLAN: " + (cellInfo.wlanIp.empty() ? "--" : cellInfo.wlanIp), 220);

      // 6 Scrollable Interactive Rows
      std::string rows[6] = {
        std::string(kIconAirplane) + " Airplane Mode: " + (airplaneMode ? "ON" : "OFF"),
        std::string(kIconCellOff) + " Cell-Off Mode: " + (cellOffMode ? "ON" : "OFF"),
        std::string(kIconGlobe) + " Mobile Data: " + (cellInfo.gsmActive ? "ON" : "OFF"),
        std::string(kIconEdit) + " Configure APN (" + (cellInfo.apn.empty() ? "Set" : cellInfo.apn) + ")",
        std::string(kIconWifi) + " Wi-Fi Hotspot: " + (cellInfo.hotspotActive ? "ON" : "OFF"),
        std::string(kIconFlash) + " USB Tethering: " + (cellInfo.usbShareActive ? "ON" : "OFF"),
      };
      constexpr int kCellRows = 6;
      const int baseY = contentY + 78;
      const int rowH = 31;
      const int maxVis = 5;
      int startRow = std::clamp(cellRowSel - maxVis / 2, 0,
                                std::max(0, kCellRows - maxVis));
      for (int i = 0; i < maxVis && (startRow + i) < kCellRows; ++i) {
        int r = startRow + i;
        int ry = baseY + i * rowH;
        bool isSel = (cellRowSel == r);
        XSetForeground(dpy, gc, isSel ? pt.spec.selBg
                                      : ((r % 2 == 0) ? pt.spec.bgAltEven : pt.spec.bgAltOdd));
        XFillRectangle(dpy, pix, gc, 4, ry, kWinWidth - 8, rowH - 2);
        XftColor* rowCol = isSel ? &colWhite : &colLight;
        if (!isSel && ((r == 0 && airplaneMode) || (r == 1 && cellOffMode))) {
          rowCol = &colOrange;
        }
        drawPango(layoutSmall, rowCol,
                  10, ry, rowH - 2, rows[r], kWinWidth - 20);
      }
      drawSoftkeyBar("Refresh", "Select", "Close");
    } else if (activeTab == NetTab::Bluetooth) {
      // Row 0: BT Power Toggle + Active Connection Badge (height 22)
      bool sel0 = (btRowSel == 0);
      XSetForeground(dpy, gc, sel0 ? pt.spec.selBg : pt.spec.bgAltEven);
      XFillRectangle(dpy, pix, gc, 4, contentY, kWinWidth - 8, 22);
      drawPango(layoutIcon, btOn ? &colBlue : &colMuted, 10, contentY, 22, kIconBluetooth);
      std::string btPowerLbl = std::string("Bluetooth: ") + (btOn ? "ON" : "OFF");
      if (btOn) {
        btPowerLbl += (btCtrl.activeCount > 0)
                          ? (" (" + std::to_string(btCtrl.activeCount) + " Active)")
                          : " (Idle)";
      }
      drawPango(layoutSmall, sel0 ? &colWhite : (btCtrl.activeCount > 0 ? &colGreen : &colLight),
                28, contentY, 22, btPowerLbl, kWinWidth - 58);
      drawPango(layoutIcon, btOn ? &colGreen : &colMuted,
                kWinWidth - 26, contentY, 22, btOn ? kIconToggleOn : kIconToggleOff);

      // Row 1: Discoverability Toggle (height 22)
      bool sel1 = (btRowSel == 1);
      int r1Y = contentY + 23;
      XSetForeground(dpy, gc, sel1 ? pt.spec.selBg : pt.spec.bgAltOdd);
      XFillRectangle(dpy, pix, gc, 4, r1Y, kWinWidth - 8, 22);
      drawPango(layoutIcon, btCtrl.discoverable ? &colGreen : &colMuted,
                10, r1Y, 22, kIconEye);
      drawPango(layoutSmall, sel1 ? &colWhite : &colLight,
                28, r1Y, 22,
                std::string("Discoverable: ") +
                    (btCtrl.discoverable ? "ON (Visible)" : "OFF (Hidden)"),
                kWinWidth - 58);
      drawPango(layoutIcon, btCtrl.discoverable ? &colGreen : &colMuted,
                kWinWidth - 26, r1Y, 22,
                btCtrl.discoverable ? kIconToggleOn : kIconToggleOff);

      // Row 2: Bluetooth Device Name (height 22)
      bool sel2 = (btRowSel == 2);
      int r2Y = contentY + 46;
      XSetForeground(dpy, gc, sel2 ? pt.spec.selBg : pt.spec.bgAltEven);
      XFillRectangle(dpy, pix, gc, 4, r2Y, kWinWidth - 8, 22);
      drawPango(layoutIcon, &colYellow, 10, r2Y, 22, kIconEdit);
      drawPango(layoutSmall, sel2 ? &colWhite : &colLight,
                28, r2Y, 22, "Name: " + btCtrl.name, kWinWidth - 66);
      drawPango(layoutSmall, sel2 ? &colYellow : &colMuted,
                kWinWidth - 38, r2Y, 22, "[Edit]");

      if (!btOn) {
        drawPango(layoutMain, &colMuted, 18, contentY + 102, 24,
                  "Bluetooth is turned off.");
        drawPango(layoutSmall, &colMuted, 18, contentY + 128, 20,
                  "Visibility & Name apply on start.");
      } else {
        // Row 3: Scan for Devices + Active Summary (height 22)
        bool sel3 = (btRowSel == 3);
        int r3Y = contentY + 69;
        XSetForeground(dpy, gc, sel3 ? pt.spec.selBg : pt.spec.bgAltOdd);
        XFillRectangle(dpy, pix, gc, 4, r3Y, kWinWidth - 8, 22);
        drawPango(layoutIcon, &colYellow, 10, r3Y, 22, kIconSearch);
        std::string scanLbl = (btCtrl.activeCount > 0)
                                  ? ("Scan  [Active: " + btCtrl.activeSummary + "]")
                                  : "Scan for Bluetooth Devices";
        drawPango(layoutSmall, sel3 ? &colWhite : (btCtrl.activeCount > 0 ? &colGreen : &colLight),
                  28, r3Y, 22, scanLbl, kWinWidth - 34);

        // Row 4: Compact OBEX File Reception Bar (height 22)
        bool sel4 = (btRowSel == 4);
        int rxY = contentY + 92;
        XSetForeground(dpy, gc, sel4 ? pt.spec.selBg : pt.spec.bgHeader);
        XFillRectangle(dpy, pix, gc, 4, rxY, kWinWidth - 8, 22);
        XSetForeground(dpy, gc, btRx.state == "RECEIVING" ? pt.spec.warning
                                : (btRx.state == "RECEIVED" ? pt.spec.success : pt.spec.border));
        XDrawRectangle(dpy, pix, gc, 4, rxY, kWinWidth - 9, 21);

        drawPango(layoutIcon,
                  btRx.state == "RECEIVED" ? &colGreen
                  : ((btRx.state == "RECEIVING" || btRx.state == "PENDING") ? &colYellow : &colBlue),
                  10, rxY, 22,
                  btRx.state == "RECEIVED" ? kIconCheck : kIconFolderOpen);

        if (btRx.state == "PENDING") {
          drawPango(layoutSmall, &colYellow, 28, rxY, 22,
                    "Incoming: " + btRx.fileName + " [Prompt]",
                    kWinWidth - 34);
        } else if (btRx.state == "RECEIVING") {
          drawPango(layoutSmall, &colYellow, 28, rxY, 22,
                    "Rx: " + btRx.fileName + " (" + btRx.detail + ")",
                    kWinWidth - 34);
        } else if (btRx.state == "RECEIVED") {
          drawPango(layoutSmall, sel4 ? &colWhite : &colGreen, 28, rxY, 22,
                    "Rx OK: " + btRx.fileName + " [Menu]",
                    kWinWidth - 34);
        } else {
          drawPango(layoutSmall, sel4 ? &colWhite : &colMuted, 28, rxY, 22,
                    "OBEX Dir: " + shortenHomePath(readSavedObexDir()) + " [Set]",
                    kWinWidth - 34);
        }

        int listY = contentY + 116;
        int listH = contentH - 116;
        if (btList.empty()) {
          drawPango(layoutSmall, &colMuted, 18, listY + 30, 22,
                    "No devices found. Press Scan.");
        } else {
          const int rowH = 38;
          const int maxVis = std::max(1, listH / rowH); // 3 rows
          int devSel = std::max(0, btRowSel - 5);
          int startIdx = std::clamp(devSel - maxVis / 2, 0,
                                    std::max(0, static_cast<int>(btList.size()) - maxVis));
          for (int i = 0; i < maxVis && (startIdx + i) < static_cast<int>(btList.size()); ++i) {
            int idx = startIdx + i;
            const auto& d = btList[idx];
            int ry = listY + i * rowH;
            bool isSel = (btRowSel == (idx + 5));

            XSetForeground(dpy, gc, isSel ? pt.spec.selBg
                                          : ((i % 2 == 0) ? pt.spec.bgAltEven : pt.spec.bgAltOdd));
            XFillRectangle(dpy, pix, gc, 4, ry, kWinWidth - 8, rowH - 2);
            if (d.connected) {
              XSetForeground(dpy, gc, pt.spec.success);
              XDrawRectangle(dpy, pix, gc, 4, ry, kWinWidth - 9, rowH - 3);
            }

            drawPango(layoutIcon, d.connected ? &colGreen : (d.paired ? &colBlue : &colMuted),
                      10, ry + 1, 18, iconForBtDevice(d));
            int nameMaxW = (d.batteryPct >= 0) ? (kWinWidth - 76) : (kWinWidth - 38);
            drawPango(layoutMain, isSel ? &colWhite : &colLight,
                      28, ry + 1, 18, d.name, nameMaxW);
            if (d.batteryPct >= 0) {
              std::string batStr = std::to_string(d.batteryPct) + "%";
              drawPango(layoutSmall, &colGreen, kWinWidth - 40, ry + 2, 16, batStr);
            }

            std::string st;
            if (d.connected) {
              st = "[ACTIVE: " +
                   (d.profileLabel.empty() ? std::string("Connected") : d.profileLabel) +
                   "] ";
            } else if (d.paired) {
              st = "[Paired" +
                   (d.profileLabel.empty() ? std::string("") : (": " + d.profileLabel)) +
                   "] ";
            } else {
              st = "[Available] ";
            }
            st += d.mac;
            drawPango(layoutSmall, d.connected ? &colGreen : (isSel ? &colLight : &colMuted),
                      28, ry + 19, 16, st, kWinWidth - 36);
          }
        }
      }
      drawSoftkeyBar("Scan", "Select", "Close");
    }

    // Modal Overlays
    if (modal == NetModal::WifiActions) {
      XSetForeground(dpy, gc, pt.spec.bgOverlay);
      XFillRectangle(dpy, pix, gc, 12, 48, kWinWidth - 24, 174);
      XSetForeground(dpy, gc, pt.spec.accent);
      XDrawRectangle(dpy, pix, gc, 12, 48, kWinWidth - 25, 173);

      drawPango(layoutMain, &colYellow, 20, 52, 24, targetAp.ssid, kWinWidth - 40);
      const char* acts[4] = {
        targetAp.inUse ? "Reconnect Network" : "Connect to Network",
        "Enter / Update Password",
        "Disconnect Network",
        "Forget Saved Network",
      };
      for (int i = 0; i < 4; ++i) {
        int ry = 82 + i * 32;
        bool isSel = (actionSel == i);
        XSetForeground(dpy, gc, isSel ? pt.spec.selBg : pt.spec.bgButton);
        XFillRectangle(dpy, pix, gc, 18, ry, kWinWidth - 36, 28);
        drawPango(layoutSmall, isSel ? &colWhite : &colLight,
                  24, ry, 28, acts[i], kWinWidth - 48);
      }
      drawSoftkeyBar("Select", "OK", "Back");
    } else if (modal == NetModal::WifiPassword) {
      XSetForeground(dpy, gc, pt.spec.bgOverlay);
      XFillRectangle(dpy, pix, gc, 10, 42, kWinWidth - 20, 200);
      XSetForeground(dpy, gc, pt.spec.accent);
      XDrawRectangle(dpy, pix, gc, 10, 42, kWinWidth - 21, 199);

      drawPango(layoutMain, &colYellow, 18, 48, 22,
                "Wi-Fi: " + targetAp.ssid, kWinWidth - 80);
      drawPango(layoutSmall, &colBlue, kWinWidth - 58, 48, 22,
                std::string("[") + textModeLabel() + "]");

      drawPango(layoutSmall, &colLight, 18, 76, 20, "Enter WPA/WEP Passphrase:");

      XSetForeground(dpy, gc, pt.spec.bgInputFocus);
      XFillRectangle(dpy, pix, gc, 18, 100, kWinWidth - 36, 34);
      XSetForeground(dpy, gc, pt.spec.accent);
      XDrawRectangle(dpy, pix, gc, 18, 100, kWinWidth - 37, 33);

      std::string disp = showPassword ? wifiPassword
                                      : std::string(wifiPassword.size(), '*');
      std::string dispFit =
          tailFitPangoText(layoutMain, disp + "_", kWinWidth - 48);
      drawPango(layoutMain, &colWhite, 24, 100, 34, dispFit, kWinWidth - 48);

      if (lastTapDigit >= 0 && lastTapDigit <= 9 &&
          (nowMs() - lastTapMs) <= 850) {
        const char* seq = (textMode == TextMode::Sym)
                              ? kSymTapMap[lastTapDigit]
                              : kMultiTapMap[lastTapDigit];
        std::string cand = formatMultiTapBar(
            std::to_string(lastTapDigit) + ":", seq, lastTapCycle,
            textMode == TextMode::Upper, 6, 19);
        drawPango(layoutSmall, &colYellow, 18, 144, 18, cand, kWinWidth - 36);
      } else {
        drawPango(layoutSmall, &colMuted, 18, 144, 18,
                  "# Input mode", kWinWidth - 36);
      }
      drawPango(layoutSmall, &colMuted, 18, 164, 18,
                "[*] Toggle Show/Hide password");
      drawPango(layoutSmall, &colMuted, 18, 184, 18,
                "[BackSpace] Delete character");

      drawSoftkeyBar("Connect", "Connect", "Cancel");
    } else if (modal == NetModal::ApnEditor) {
      XSetForeground(dpy, gc, pt.spec.bgOverlay);
      XFillRectangle(dpy, pix, gc, 10, 36, kWinWidth - 20, 220);
      XSetForeground(dpy, gc, pt.spec.accent);
      XDrawRectangle(dpy, pix, gc, 10, 36, kWinWidth - 21, 219);

      if (lastTapDigit >= 0 && lastTapDigit <= 9 &&
          (nowMs() - lastTapMs) <= 850) {
        const char* seq = (textMode == TextMode::Sym)
                              ? kSymTapMap[lastTapDigit]
                              : kMultiTapMap[lastTapDigit];
        std::string cand = formatMultiTapBar(
            std::to_string(lastTapDigit) + ":", seq, lastTapCycle,
            textMode == TextMode::Upper, 5, 16);
        drawPango(layoutSmall, &colYellow, 18, 40, 22, cand, kWinWidth - 78);
      } else {
        drawPango(layoutMain, &colYellow, 18, 40, 22, "Cellular APN Setup");
      }
      drawPango(layoutSmall, &colBlue, kWinWidth - 58, 40, 22,
                std::string("[") + textModeLabel() + "]");

      const char* labels[3] = {"APN Name:", "Username (optional):", "Password (optional):"};
      std::string vals[3] = {apnName, apnUser, apnPass};
      for (int f = 0; f < 3; ++f) {
        int fy = 66 + f * 44;
        bool isF = (apnFieldSel == f);
        drawPango(layoutSmall, isF ? &colYellow : &colMuted, 18, fy, 16, labels[f]);
        XSetForeground(dpy, gc, isF ? pt.spec.bgInputFocus : pt.spec.bgInput);
        XFillRectangle(dpy, pix, gc, 18, fy + 16, kWinWidth - 36, 24);
        XSetForeground(dpy, gc, isF ? pt.spec.accent : pt.spec.border);
        XDrawRectangle(dpy, pix, gc, 18, fy + 16, kWinWidth - 37, 23);
        std::string fText = vals[f] + (isF ? "_" : "");
        if (isF) {
          fText = tailFitPangoText(layoutSmall, fText, kWinWidth - 44);
        }
        drawPango(layoutSmall, &colWhite, 22, fy + 16, 24, fText, kWinWidth - 44);
      }

      bool saveSel = (apnFieldSel == 3);
      const int btnX = 18;
      const int btnW = kWinWidth - 36;
      XSetForeground(dpy, gc, saveSel ? pt.spec.selBg : pt.spec.bgButton);
      XFillRectangle(dpy, pix, gc, btnX, 202, btnW, 26);
      const char* saveLabel = "Save & Activate APN";
      int saveTw = pangoTextWidth(layoutMain, saveLabel);
      int saveTx = btnX + std::max(4, (btnW - saveTw) / 2);
      drawPango(layoutMain, saveSel ? &colWhite : &colGreen,
                saveTx, 202, 26, saveLabel, btnW - 8);

      drawSoftkeyBar("Save", "Select", "Cancel");
    } else if (modal == NetModal::HotspotEditor) {
      XSetForeground(dpy, gc, pt.spec.bgOverlay);
      XFillRectangle(dpy, pix, gc, 10, 34, kWinWidth - 20, 224);
      XSetForeground(dpy, gc, pt.spec.accent);
      XDrawRectangle(dpy, pix, gc, 10, 34, kWinWidth - 21, 223);

      if (lastTapDigit >= 0 && lastTapDigit <= 9 &&
          (nowMs() - lastTapMs) <= 850) {
        const char* seq = (textMode == TextMode::Sym)
                              ? kSymTapMap[lastTapDigit]
                              : kMultiTapMap[lastTapDigit];
        std::string cand = formatMultiTapBar(
            std::to_string(lastTapDigit) + ":", seq, lastTapCycle,
            textMode == TextMode::Upper, 5, 16);
        drawPango(layoutSmall, &colYellow, 18, 38, 22, cand, kWinWidth - 78);
      } else {
        drawPango(layoutMain, &colYellow, 18, 38, 22, "Wi-Fi Hotspot Setup",
                  kWinWidth - 78);
      }
      drawPango(layoutSmall, &colBlue, kWinWidth - 58, 38, 22,
                std::string("[") + textModeLabel() + "]");

      const char* labels[2] = {"SSID (1-32 chars):", "WPA2 Password (8+):"};
      std::string vals[2] = {hsSsidEdit, hsPassEdit};
      for (int f = 0; f < 2; ++f) {
        int fy = 64 + f * 44;
        bool isF = (hsFieldSel == f);
        drawPango(layoutSmall, isF ? &colYellow : &colMuted, 18, fy, 16, labels[f]);
        XSetForeground(dpy, gc, isF ? pt.spec.bgInputFocus : pt.spec.bgInput);
        XFillRectangle(dpy, pix, gc, 18, fy + 16, kWinWidth - 36, 24);
        XSetForeground(dpy, gc, isF ? pt.spec.accent : pt.spec.border);
        XDrawRectangle(dpy, pix, gc, 18, fy + 16, kWinWidth - 37, 23);
        std::string fText = vals[f] + (isF ? "_" : "");
        if (isF) {
          fText = tailFitPangoText(layoutSmall, fText, kWinWidth - 44);
        }
        drawPango(layoutSmall, &colWhite, 22, fy + 16, 24, fText, kWinWidth - 44);
      }

      bool v6Sel = (hsFieldSel == 2);
      XSetForeground(dpy, gc, v6Sel ? pt.spec.selBg : pt.spec.bgButton);
      XFillRectangle(dpy, pix, gc, 18, 156, kWinWidth - 36, 26);
      drawPango(layoutSmall, v6Sel ? &colWhite : &colLight, 24, 156, 26,
                "IPv6 Mode (<L/R>): " + hsIpv6Edit, kWinWidth - 48);

      bool saveSel = (hsFieldSel == 3);
      const int btnX = 18;
      const int btnW = kWinWidth - 36;
      XSetForeground(dpy, gc, saveSel ? pt.spec.selBg : pt.spec.bgButton);
      XFillRectangle(dpy, pix, gc, btnX, 192, btnW, 26);
      const char* saveLabel = "Save & Apply Hotspot";
      int saveTw = pangoTextWidth(layoutMain, saveLabel);
      int saveTx = btnX + std::max(4, (btnW - saveTw) / 2);
      drawPango(layoutMain, saveSel ? &colWhite : &colGreen,
                saveTx, 192, 26, saveLabel, btnW - 8);

      drawPango(layoutSmall, &colMuted, 18, 224, 18,
                "[#] Text mode  [*] Clear char", kWinWidth - 36);
      drawSoftkeyBar("Save", "OK", "Cancel");
    } else if (modal == NetModal::BtActions) {
      XSetForeground(dpy, gc, pt.spec.bgOverlay);
      XFillRectangle(dpy, pix, gc, 10, 40, kWinWidth - 20, 194);
      XSetForeground(dpy, gc, pt.spec.accent);
      XDrawRectangle(dpy, pix, gc, 10, 40, kWinWidth - 21, 193);

      drawPango(layoutMain, &colYellow, 18, 44, 22, targetBt.name, kWinWidth - 36);
      const char* acts[5] = {
        "Connect Device",
        "Disconnect Device",
        "Pair & Trust Device",
        "Switch Audio (A2DP / HSP-HFP)",
        "Forget / Remove Device",
      };
      for (int i = 0; i < 5; ++i) {
        int ry = 70 + i * 31;
        bool isSel = (actionSel == i);
        XSetForeground(dpy, gc, isSel ? pt.spec.selBg : pt.spec.bgButton);
        XFillRectangle(dpy, pix, gc, 16, ry, kWinWidth - 32, 27);
        drawPango(layoutSmall, isSel ? &colWhite : &colLight,
                  22, ry, 27, acts[i], kWinWidth - 44);
      }
      drawSoftkeyBar("Select", "OK", "Back");
    } else if (modal == NetModal::BtNameEditor) {
      XSetForeground(dpy, gc, pt.spec.bgOverlay);
      XFillRectangle(dpy, pix, gc, 10, 42, kWinWidth - 20, 198);
      XSetForeground(dpy, gc, pt.spec.accent);
      XDrawRectangle(dpy, pix, gc, 10, 42, kWinWidth - 21, 197);

      drawPango(layoutMain, &colYellow, 18, 48, 22,
                "Bluetooth Name", kWinWidth - 80);
      drawPango(layoutSmall, &colBlue, kWinWidth - 58, 48, 22,
                std::string("[") + textModeLabel() + "]");

      drawPango(layoutSmall, &colLight, 18, 74, 20,
                "Visible name on other devices:");

      XSetForeground(dpy, gc, pt.spec.bgInputFocus);
      XFillRectangle(dpy, pix, gc, 18, 98, kWinWidth - 36, 34);
      XSetForeground(dpy, gc, pt.spec.accent);
      XDrawRectangle(dpy, pix, gc, 18, 98, kWinWidth - 37, 33);

      std::string dispFit =
          tailFitPangoText(layoutMain, btNameEdit + "_", kWinWidth - 48);
      drawPango(layoutMain, &colWhite, 24, 98, 34, dispFit, kWinWidth - 48);

      if (lastTapDigit >= 0 && lastTapDigit <= 9 &&
          (nowMs() - lastTapMs) <= 850) {
        const char* seq = (textMode == TextMode::Sym)
                              ? kSymTapMap[lastTapDigit]
                              : kMultiTapMap[lastTapDigit];
        std::string cand = formatMultiTapBar(
            std::to_string(lastTapDigit) + ":", seq, lastTapCycle,
            textMode == TextMode::Upper, 6, 19);
        drawPango(layoutSmall, &colYellow, 18, 142, 18, cand, kWinWidth - 36);
      } else {
        drawPango(layoutSmall, &colMuted, 18, 142, 18,
                  "# Input mode", kWinWidth - 36);
      }
      drawPango(layoutSmall, &colMuted, 18, 162, 18,
                "[BackSpace] Delete character");
      drawPango(layoutSmall, &colMuted, 18, 182, 18,
                "Independent from system hostname");

      drawSoftkeyBar("Save", "Save", "Cancel");
    } else if (modal == NetModal::ObexActions) {
      XSetForeground(dpy, gc, pt.spec.bgOverlay);
      XFillRectangle(dpy, pix, gc, 10, 52, kWinWidth - 20, 162);
      XSetForeground(dpy, gc, pt.spec.accent);
      XDrawRectangle(dpy, pix, gc, 10, 52, kWinWidth - 21, 161);

      drawPango(layoutMain, &colYellow, 18, 56, 22, "OBEX Target Folder", kWinWidth - 36);
      drawPango(layoutSmall, &colMuted, 18, 78, 18,
                tailFitPangoText(layoutSmall, shortenHomePath(readSavedObexDir()), kWinWidth - 36),
                kWinWidth - 36);
      const char* acts[3] = {
        "Set Target Directory...",
        "Open Folder in Files",
        "Reset to ~/Downloads",
      };
      for (int i = 0; i < 3; ++i) {
        int ry = 102 + i * 34;
        bool isSel = (actionSel == i);
        XSetForeground(dpy, gc, isSel ? pt.spec.selBg : pt.spec.bgButton);
        XFillRectangle(dpy, pix, gc, 16, ry, kWinWidth - 32, 30);
        drawPango(layoutSmall, isSel ? &colWhite : &colLight,
                  22, ry, 30, acts[i], kWinWidth - 44);
      }
      drawSoftkeyBar("Select", "OK", "Back");
    } else if (modal == NetModal::ObexDirPicker) {
      XSetForeground(dpy, gc, pt.spec.bgOverlay);
      XFillRectangle(dpy, pix, gc, 8, 28, kWinWidth - 16, 234);
      XSetForeground(dpy, gc, pt.spec.accent);
      XDrawRectangle(dpy, pix, gc, 8, 28, kWinWidth - 17, 233);

      drawPango(layoutMain, &colYellow, 16, 32, 22, "Select Target Folder", kWinWidth - 32);
      drawPango(layoutSmall, &colBlue, 16, 54, 18,
                tailFitPangoText(layoutSmall, shortenHomePath(obexPickerDir), kWinWidth - 32),
                kWinWidth - 32);

      const int listY = 76;
      const int rowH = 30;
      const int maxVis = 6;
      int startIdx = std::clamp(obexPickerSel - maxVis / 2, 0,
                                std::max(0, static_cast<int>(obexPickerEntries.size()) - maxVis));
      for (int i = 0; i < maxVis && (startIdx + i) < static_cast<int>(obexPickerEntries.size()); ++i) {
        int idx = startIdx + i;
        int ry = listY + i * rowH;
        bool isSel = (obexPickerSel == idx);
        XSetForeground(dpy, gc, isSel ? pt.spec.selBg : pt.spec.bgButton);
        XFillRectangle(dpy, pix, gc, 14, ry, kWinWidth - 28, rowH - 2);
        XftColor* fg = isSel ? &colWhite : ((idx == 0) ? &colGreen : &colLight);
        drawPango(layoutSmall, fg, 20, ry, rowH - 2,
                  obexPickerEntries[idx].first, kWinWidth - 40);
      }
      drawSoftkeyBar("Use Here", "Open", "Back");
    } else if (modal == NetModal::ObexIncomingPrompt) {
      XSetForeground(dpy, gc, pt.spec.bgOverlay);
      XFillRectangle(dpy, pix, gc, 8, 30, kWinWidth - 16, 230);
      XSetForeground(dpy, gc, pt.spec.accent);
      XDrawRectangle(dpy, pix, gc, 8, 30, kWinWidth - 17, 229);

      drawPango(layoutMain, &colYellow, 16, 34, 22, "Incoming Bluetooth File", kWinWidth - 32);
      std::string fromLbl = "From: " + (obexPrompt.senderName.empty() ? obexPrompt.senderMac : obexPrompt.senderName);
      drawPango(layoutSmall, &colLight, 16, 58, 18,
                tailFitPangoText(layoutSmall, fromLbl, kWinWidth - 32), kWinWidth - 32);
      drawPango(layoutMain, &colWhite, 16, 78, 22,
                tailFitPangoText(layoutMain, obexPrompt.fileName, kWinWidth - 32), kWinWidth - 32);
      drawPango(layoutSmall, &colMuted, 16, 102, 18,
                "Size: " + formatBytesShort(obexPrompt.fileBytes), kWinWidth - 32);

      std::string dirLabel = "Dir: " + shortenHomePath(obexPrompt.targetDir) + " [Set]";
      std::string pRows[3] = {
        "Accept & Save File",
        tailFitPangoText(layoutSmall, dirLabel, kWinWidth - 44),
        "Reject Transfer",
      };
      for (int i = 0; i < 3; ++i) {
        int ry = 126 + i * 38;
        bool isSel = (obexPromptSel == i);
        XSetForeground(dpy, gc, isSel ? pt.spec.selBg : pt.spec.bgButton);
        XFillRectangle(dpy, pix, gc, 14, ry, kWinWidth - 28, 34);
        XftColor* fg = isSel ? &colWhite
                             : ((i == 0) ? &colGreen : ((i == 2) ? &colOrange : &colBlue));
        drawPango(layoutSmall, fg, 20, ry, 34, pRows[i], kWinWidth - 40);
      }
      drawSoftkeyBar("Accept", "Select", "Reject");
    } else if (modal == NetModal::BtPairingPrompt) {
      XSetForeground(dpy, gc, pt.spec.bgOverlay);
      XFillRectangle(dpy, pix, gc, 8, 28, kWinWidth - 16, 232);
      XSetForeground(dpy, gc, pt.spec.accent);
      XDrawRectangle(dpy, pix, gc, 8, 28, kWinWidth - 17, 231);

      std::string devLbl = pairPrompt.devName.empty() ? pairPrompt.devMac : pairPrompt.devName;
      if (pairPrompt.mode == "CONFIRM") {
        drawPango(layoutMain, &colYellow, 16, 34, 22, "Bluetooth Pairing", kWinWidth - 32);
        drawPango(layoutSmall, &colLight, 16, 58, 18,
                  tailFitPangoText(layoutSmall, devLbl, kWinWidth - 32), kWinWidth - 32);
        XSetForeground(dpy, gc, pt.spec.bgInput);
        XFillRectangle(dpy, pix, gc, 16, 80, kWinWidth - 32, 42);
        XSetForeground(dpy, gc, pt.spec.border);
        XDrawRectangle(dpy, pix, gc, 16, 80, kWinWidth - 33, 41);
        drawPango(layoutMain, &colWhite, 24, 80, 42,
                  "Code: " + (pairPrompt.code.empty() ? std::string("------") : pairPrompt.code),
                  kWinWidth - 48);
        drawPango(layoutSmall, &colMuted, 16, 124, 18,
                  "Confirm passkey matches", kWinWidth - 32);

        const char* pOpts[2] = {"Accept & Pair", "Reject Pairing"};
        for (int i = 0; i < 2; ++i) {
          int ry = 148 + i * 44;
          bool isSel = (pairPromptSel == i);
          XSetForeground(dpy, gc, isSel ? pt.spec.selBg : pt.spec.bgButton);
          XFillRectangle(dpy, pix, gc, 16, ry, kWinWidth - 32, 36);
          XftColor* fg = isSel ? &colWhite : ((i == 0) ? &colGreen : &colOrange);
          drawPango(layoutMain, fg, 24, ry, 36, pOpts[i], kWinWidth - 48);
        }
        drawSoftkeyBar("Pair", "Select", "Reject");
      } else if (pairPrompt.mode == "PIN" || pairPrompt.mode == "PASSKEY") {
        bool isPin = (pairPrompt.mode == "PIN");
        drawPango(layoutMain, &colYellow, 16, 34, 22,
                  isPin ? "Enter BT PIN" : "Enter Passkey", kWinWidth - 80);
        if (isPin) {
          drawPango(layoutSmall, &colBlue, kWinWidth - 58, 36, 20,
                    std::string("[") + textModeLabel() + "]");
        }
        drawPango(layoutSmall, &colLight, 16, 58, 18,
                  tailFitPangoText(layoutSmall, devLbl, kWinWidth - 32), kWinWidth - 32);

        XSetForeground(dpy, gc, pt.spec.bgInputFocus);
        XFillRectangle(dpy, pix, gc, 16, 86, kWinWidth - 32, 34);
        XSetForeground(dpy, gc, pt.spec.accent);
        XDrawRectangle(dpy, pix, gc, 16, 86, kWinWidth - 33, 33);
        drawPango(layoutMain, &colWhite, 22, 86, 34,
                  tailFitPangoText(layoutMain, pairInput + "_", kWinWidth - 44), kWinWidth - 44);

        if (isPin) {
          if (lastTapDigit >= 0 && lastTapDigit <= 9 && (nowMs() - lastTapMs) <= 850) {
            const char* seq = (textMode == TextMode::Sym)
                                  ? kSymTapMap[lastTapDigit]
                                  : kMultiTapMap[lastTapDigit];
            std::string cand = formatMultiTapBar(
                std::to_string(lastTapDigit) + ":", seq, lastTapCycle,
                textMode == TextMode::Upper, 6, 19);
            drawPango(layoutSmall, &colYellow, 16, 130, 18, cand, kWinWidth - 32);
          } else {
            drawPango(layoutSmall, &colMuted, 16, 130, 18,
                      "# Input mode (123/abc)", kWinWidth - 32);
          }
          drawPango(layoutSmall, &colMuted, 16, 152, 18,
                    "Enter matching PIN on device", kWinWidth - 32);
        } else {
          drawPango(layoutSmall, &colMuted, 16, 130, 18,
                    "Type 6-digit passkey shown", kWinWidth - 32);
          drawPango(layoutSmall, &colMuted, 16, 152, 18,
                    "on the other device", kWinWidth - 32);
        }
        drawPango(layoutSmall, &colMuted, 16, 174, 18,
                  "[0-9] Digits  [BkSp] Delete", kWinWidth - 32);
        drawSoftkeyBar("Pair", "Pair", "Reject");
      } else {
        drawPango(layoutMain, &colYellow, 16, 34, 22, "Keyboard Pairing", kWinWidth - 32);
        drawPango(layoutSmall, &colLight, 16, 58, 18,
                  tailFitPangoText(layoutSmall, devLbl, kWinWidth - 32), kWinWidth - 32);
        XSetForeground(dpy, gc, pt.spec.bgInput);
        XFillRectangle(dpy, pix, gc, 16, 86, kWinWidth - 32, 44);
        XSetForeground(dpy, gc, pt.spec.accent);
        XDrawRectangle(dpy, pix, gc, 16, 86, kWinWidth - 33, 43);
        drawPango(layoutMain, &colWhite, 22, 86, 44,
                  "Code: " + (pairPrompt.code.empty() ? std::string("------") : pairPrompt.code),
                  kWinWidth - 44);
        drawPango(layoutSmall, &colLight, 16, 140, 18,
                  "Type this code on device", kWinWidth - 32);
        drawPango(layoutSmall, &colMuted, 16, 162, 18,
                  "then press Enter to finish", kWinWidth - 32);
        if (pairPrompt.entered > 0) {
          drawPango(layoutSmall, &colGreen, 16, 186, 18,
                    "Entered: " + std::to_string(pairPrompt.entered) + " digit(s)",
                    kWinWidth - 32);
        }
        drawSoftkeyBar("OK", "OK", "Close");
      }
    }

    if (!statusBanner.empty() && nowMs() < statusBannerUntilMs) {
      XSetForeground(dpy, gc, pt.spec.bgToast);
      XFillRectangle(dpy, pix, gc, 8, kWinHeight - 56, kWinWidth - 16, 26);
      XSetForeground(dpy, gc, pt.spec.accent);
      XDrawRectangle(dpy, pix, gc, 8, kWinHeight - 56, kWinWidth - 17, 25);
      drawPango(layoutSmall, &colWhite, 14, kWinHeight - 56, 26,
                statusBanner, kWinWidth - 28);
    }

    XCopyArea(dpy, pix, win, gc, 0, 0, kWinWidth, kWinHeight, 0, 0);
    XFlush(dpy);
  };

  auto grabKeys = [&]() {
    grabPluginKeyboard(dpy, win);
  };

  auto showWindow = [&](const std::string& arg = "") {
    writeIntFile(activePidPath, static_cast<int>(::getpid()));
    closeOtherPlugins("networks");
    if (!visible) {
      XMapRaised(dpy, win);
      visible = true;
    } else {
      XRaiseWindow(dpy, win);
    }
    grabKeys();
    render();
    applyOpenArg(arg);
    writeIntFile(activePidPath, static_cast<int>(::getpid()));
    closeOtherPlugins("networks");
    XRaiseWindow(dpy, win);
    openStartMs = nowMs();
    startupIgnoreUntilMs = openStartMs + 180;
    initialSoftkeysReleased = (querySoftkeysDown(dpy) == 0);
    softkeyPending = 0;
    grabKeys();
    render();
  };

  auto hideWindow = [&]() {
    if (!visible) return;
    if (modal == NetModal::ObexIncomingPrompt && obexPrompt.active) {
      writeObexDecision(obexPrompt.reqId, false, obexPrompt.targetDir);
      obexPrompt.active = false;
    }
    if (modal == NetModal::BtPairingPrompt && pairPrompt.active) {
      if (pairPrompt.mode == "DISPLAY") {
        ::unlink(kPairPromptPath);
      } else {
        writePairDecision(pairPrompt.reqId, false, "");
      }
      pairPrompt.active = false;
    }
    openedForObexPrompt = false;
    openedForPairPrompt = false;
    int xfdLocal = ConnectionNumber(dpy);
    int64_t drainDeadline = nowMs() + 180;
    while (nowMs() < drainDeadline && querySoftkeysDown(dpy) != 0) {
      while (XPending(dpy) > 0) {
        XEvent ev;
        XNextEvent(dpy, &ev);
      }
      struct pollfd pfd {};
      pfd.fd = xfdLocal;
      pfd.events = POLLIN;
      ::poll(&pfd, 1, 10);
    }
    writeSoftkeySuppress(nowMs() + 450);
    XUngrabKeyboard(dpy, CurrentTime);
    XUnmapWindow(dpy, win);
    XFlush(dpy);
    visible = false;
    modal = NetModal::None;
    ::unlink(activePidPath.c_str());
  };

  auto resolveObexPrompt = [&](bool accept) {
    if (obexPrompt.active) {
      std::string dest = obexPrompt.targetDir.empty() ? readSavedObexDir() : obexPrompt.targetDir;
      writeObexDecision(obexPrompt.reqId, accept, dest);
      obexPrompt.active = false;
    }
    modal = NetModal::None;
    if (openedForObexPrompt) {
      openedForObexPrompt = false;
      hideWindow();
    } else {
      btRx = readBtRxStatus();
      setBanner(accept ? ("Receiving to " + shortenHomePath(obexPrompt.targetDir))
                       : "Transfer rejected");
      render();
    }
  };

  auto tryPresentObexPrompt = [&](bool forceMarkOpened = false) {
    ObexPromptInfo p = readObexPromptFile();
    if (!p.active) {
      pendingDeferredObexPrompt = false;
      return;
    }
    if (isPhonePasscodeLocked() || isPidFileAlive(getRuntimeFile("xlocker.pid")) ||
        isCallActiveOrRingingFast() || isLidClosedState()) {
      pendingDeferredObexPrompt = true;
      return;
    }
    pendingDeferredObexPrompt = false;
    bool wasVisible = visible;
    obexPrompt = p;
    if (obexPrompt.targetDir.empty()) {
      obexPrompt.targetDir = readSavedObexDir();
    }
    obexPromptSel = 0;
    if (!wasVisible) {
      openedForObexPrompt = true;
      showWindow("bluetooth");
    } else {
      if (forceMarkOpened) openedForObexPrompt = true;
      activeTab = NetTab::Bluetooth;
    }
    wakeDisplayForObex(dpy);
    modal = NetModal::ObexIncomingPrompt;
    render();
  };

  auto resolvePairPrompt = [&](bool accept) {
    if (pairPrompt.active) {
      if (pairPrompt.mode == "DISPLAY") {
        ::unlink(kPairPromptPath);
      } else {
        if (accept && (pairPrompt.mode == "PIN" || pairPrompt.mode == "PASSKEY") &&
            trimStr(pairInput).empty()) {
          setBanner(pairPrompt.mode == "PIN" ? "Enter PIN first" : "Enter passkey first");
          render();
          return;
        }
        writePairDecision(pairPrompt.reqId, accept, trimStr(pairInput));
      }
      pairPrompt.active = false;
    }
    modal = NetModal::None;
    if (openedForPairPrompt) {
      openedForPairPrompt = false;
      hideWindow();
    } else {
      refreshCurrentTab(false);
      if (pairPrompt.mode != "DISPLAY") {
        setBanner(accept ? "Pairing confirmed..." : "Pairing rejected");
      }
      render();
    }
  };

  auto tryPresentPairPrompt = [&](bool forceMarkOpened = false) {
    BtPairPromptInfo p = readPairPromptFile();
    if (!p.active) {
      pendingDeferredPairPrompt = false;
      return;
    }
    if (isPhonePasscodeLocked() || isPidFileAlive(getRuntimeFile("xlocker.pid")) ||
        isCallActiveOrRingingFast() || isLidClosedState()) {
      pendingDeferredPairPrompt = true;
      return;
    }
    pendingDeferredPairPrompt = false;
    bool sameReq = (modal == NetModal::BtPairingPrompt && pairPrompt.reqId == p.reqId);
    bool wasVisible = visible;
    pairPrompt = p;
    if (!sameReq) {
      pairPromptSel = 0;
      pairInput.clear();
      textMode = TextMode::Num;
      lastTapDigit = -1;
    }
    if (!wasVisible) {
      openedForPairPrompt = true;
      showWindow("bluetooth");
    } else {
      if (forceMarkOpened) openedForPairPrompt = true;
      activeTab = NetTab::Bluetooth;
    }
    wakeDisplayForObex(dpy);
    modal = NetModal::BtPairingPrompt;
    render();
  };

  auto connectWifiNow = [&](const std::string& ssid, const std::string& pass) {
    modal = NetModal::None;
    setBanner("Connecting to " + ssid + "...");
    render();
    int rc = 0;
    std::string cmd = "nmcli device wifi connect " + shellQuote(ssid);
    if (!pass.empty()) {
      cmd += " password " + shellQuote(pass);
    }
    cmd += " >/dev/null 2>&1";
    runCaptureCmd(cmd, &rc);
    refreshCurrentTab(false);
    runAsyncCmd("sxmo_hook_statusbar.sh wifi >/dev/null 2>&1");
    setBanner(rc == 0 ? ("Connected to " + ssid) : ("Failed to connect to " + ssid));
  };

  auto saveAndConnectApn = [&]() {
    std::string cleanApn = trimStr(apnName);
    if (cleanApn.empty()) {
      setBanner("APN name cannot be empty");
      return;
    }
    modal = NetModal::None;
    setBanner("Saving APN " + cleanApn + "...");
    render();
    XFlush(dpy);
    if (cellInfo.gsmConfigured && !cellInfo.gsmConName.empty()) {
      runCaptureCmd("nmcli connection delete " +
                    shellQuote(cellInfo.gsmConName) + " >/dev/null 2>&1");
    }
    std::string addCmd = "nmcli connection add type gsm con-name " +
                         shellQuote(cleanApn) + " ifname '*' apn " +
                         shellQuote(cleanApn) +
                         " ipv4.method auto ipv6.method ignore"
                         " connection.autoconnect no";
    if (!trimStr(apnUser).empty()) {
      addCmd += " gsm.username " + shellQuote(trimStr(apnUser));
    }
    if (!trimStr(apnPass).empty()) {
      addCmd += " gsm.password " + shellQuote(trimStr(apnPass));
    }
    addCmd += " >/dev/null 2>&1";
    int addRc = 0;
    runCaptureCmd(addCmd, &addRc);

    setBanner("Connecting APN " + cleanApn + "...");
    render();
    XFlush(dpy);
    std::string prepCmd = "doas -n /usr/libexec/msm-modem-uim-selection mobile-data-prep " +
                          shellQuote(cleanApn) + " " + shellQuote(trimStr(apnUser)) + " " +
                          shellQuote(trimStr(apnPass)) + " >/dev/null 2>&1";
    runCaptureCmd(prepCmd);

    int rc = 0;
    if (addRc == 0) {
      runCaptureCmd("nmcli --wait 30 connection up " +
                    shellQuote(cleanApn) + " >/dev/null 2>&1", &rc);
    } else {
      rc = addRc;
    }
    if (rc != 0) {
      runCaptureCmd("doas -n /usr/libexec/msm-modem-uim-selection restore-dsds >/dev/null 2>&1");
    }
    refreshCurrentTab(false);
    runAsyncCmd("sxmo_hook_statusbar.sh modem >/dev/null 2>&1");
    setBanner(rc == 0 ? ("Connected APN: " + cleanApn) : ("Saved APN: " + cleanApn));
  };

  auto openHotspotEditor = [&]() {
    hsConfig = queryHotspotConfig();
    hsSsidEdit = hsConfig.ssid;
    hsPassEdit = hsConfig.pass;
    hsIpv6Edit = hsConfig.ipv6Mode;
    hsFieldSel = 0;
    lastTapDigit = -1;
    modal = NetModal::HotspotEditor;
  };

  auto saveHotspotConfig = [&]() {
    std::string cleanSsid = trimStr(hsSsidEdit);
    if (cleanSsid.empty() || cleanSsid.size() > 32) {
      setBanner("SSID must be 1-32 characters");
      return;
    }
    if (hsPassEdit.size() < 8 || hsPassEdit.size() > 63) {
      setBanner("Password must be 8-63 characters");
      return;
    }
    modal = NetModal::None;
    setBanner("Saving hotspot config...");
    render();
    XFlush(dpy);
    int rc = 0;
    std::string cmd = "doas -n /usr/bin/bananarchy-hotspot set-config " +
                      shellQuote(cleanSsid) + " " + shellQuote(hsPassEdit) +
                      " " + shellQuote(hsIpv6Edit) + " 2>&1";
    std::string out = trimStr(runCaptureCmd(cmd, &rc));
    refreshCurrentTab(false);
    if (hsConfig.active) {
      runAsyncCmd("sxmo_hook_statusbar.sh wifi >/dev/null 2>&1");
    }
    setBanner(rc == 0 ? ("Hotspot saved: " + cleanSsid)
                      : (out.empty() ? "Hotspot config failed" : out), 3500);
  };

  auto toggleHotspotNow = [&]() {
    hsConfig = queryHotspotConfig();
    bool isUp = hsConfig.active || cellInfo.hotspotActive;
    if (isUp) {
      setBanner("Stopping Wi-Fi Hotspot...");
      render();
      runCaptureCmd("doas -n /usr/bin/bananarchy-hotspot stop >/dev/null 2>&1");
      refreshCurrentTab(false);
      setBanner("Hotspot stopped");
    } else {
      if (airplaneMode) {
        setBanner("Disable Airplane Mode first");
        return;
      }
      setBanner("Starting Wi-Fi Hotspot...");
      render();
      int hsRc = 0;
      std::string hsOut = trimStr(runCaptureCmd(
          "doas -n /usr/bin/bananarchy-hotspot start 2>&1", &hsRc));
      refreshCurrentTab(false);
      if (hsRc != 0) {
        setBanner(hsOut.empty() ? "Hotspot start failed" : hsOut, 4000);
      } else {
        setBanner(hsOut.empty() ? "Hotspot active" : hsOut, 4000);
      }
    }
    runAsyncCmd("sxmo_hook_statusbar.sh wifi >/dev/null 2>&1");
  };

  auto executeWifiAction = [&](int act) {
    modal = NetModal::None;
    if (act == 0) {
      if (!targetAp.security.empty() && !targetAp.isSaved && !targetAp.inUse) {
        wifiPassword.clear();
        showPassword = false;
        modal = NetModal::WifiPassword;
      } else {
        setBanner("Connecting to " + targetAp.ssid + "...");
        render();
        int rc = 0;
        if (targetAp.isSaved) {
          runCaptureCmd("nmcli connection up " + shellQuote(targetAp.ssid) +
                        " >/dev/null 2>&1", &rc);
        } else {
          runCaptureCmd("nmcli device wifi connect " + shellQuote(targetAp.ssid) +
                        " >/dev/null 2>&1", &rc);
        }
        refreshCurrentTab(false);
        runAsyncCmd("sxmo_hook_statusbar.sh wifi >/dev/null 2>&1");
        setBanner(rc == 0 ? ("Connected: " + targetAp.ssid) : "Connection failed");
      }
    } else if (act == 1) {
      wifiPassword.clear();
      showPassword = false;
      modal = NetModal::WifiPassword;
    } else if (act == 2) {
      runCaptureCmd("nmcli connection down " + shellQuote(targetAp.ssid) +
                    " >/dev/null 2>&1");
      refreshCurrentTab(false);
      runAsyncCmd("sxmo_hook_statusbar.sh wifi >/dev/null 2>&1");
      setBanner("Disconnected " + targetAp.ssid);
    } else if (act == 3) {
      runCaptureCmd("nmcli connection delete " + shellQuote(targetAp.ssid) +
                    " >/dev/null 2>&1");
      refreshCurrentTab(false);
      runAsyncCmd("sxmo_hook_statusbar.sh wifi >/dev/null 2>&1");
      setBanner("Forgot " + targetAp.ssid);
    }
  };

  auto saveBtDeviceName = [&]() {
    std::string clean = trimStr(btNameEdit);
    if (clean.empty()) {
      clean = getSystemHostname();
    }
    modal = NetModal::None;
    writeSavedBtName(clean);
    btCtrl.name = clean;
    if (btOn) {
      runCaptureCmd("timeout 2 bluetoothctl system-alias " + shellQuote(clean) +
                    " >/dev/null 2>&1");
    }
    forceFreshBtState = true;
    refreshCurrentTab(false);
    setBanner("Bluetooth name: " + clean);
  };

  auto toggleBtDiscoverable = [&]() {
    bool nextDisc = !btCtrl.discoverable;
    writeSavedBtDiscoverable(nextDisc);
    btCtrl.discoverable = nextDisc;
    if (btOn) {
      runCaptureCmd("timeout 2 bluetoothctl discoverable-timeout 60 >/dev/null 2>&1; " +
                    std::string(nextDisc ? "timeout 2 bluetoothctl pairable on >/dev/null 2>&1; " : "") +
                    "timeout 2 bluetoothctl discoverable " +
                    std::string(nextDisc ? "on" : "off") + " >/dev/null 2>&1");
    }
    forceFreshBtState = true;
    refreshCurrentTab(false);
    setBanner(nextDisc ? "Bluetooth: Visible for 60s"
                       : "Bluetooth: Hidden from discovery");
  };

  auto refreshTargetBtFromList = [&]() {
    const BtDeviceEntry* best = nullptr;
    for (const auto& d : btList) {
      bool macMatch = (d.mac == targetBt.mac);
      bool nameMatch = (!targetBt.name.empty() && d.name == targetBt.name);
      if (!macMatch && !nameMatch) continue;
      if (!best || (d.connected && !best->connected) ||
          (d.connected == best->connected && d.kind == BtDevKind::Audio &&
           best->kind != BtDevKind::Audio) ||
          (macMatch && best->mac != targetBt.mac && !d.connected)) {
        best = &d;
      }
    }
    if (best) targetBt = *best;
  };

  auto executeBtAction = [&](int act) {
    modal = NetModal::None;
    int rc = 0;
    if (act == 0) {
      setBanner("Connecting " + targetBt.name + "...", 55000);
      render();
      runAsyncCmd("doas -n /usr/bin/bananarchy-bt-obex --async-ui connect " +
                  shellQuote(targetBt.mac) + " " +
                  shellQuote(targetBt.name) + " >/dev/null 2>&1");
    } else if (act == 1) {
      setBanner("Disconnecting " + targetBt.name + "...");
      render();
      runCaptureCmd("timeout 4 bluetoothctl disconnect " + shellQuote(targetBt.mac) +
                    " >/dev/null 2>&1", &rc);
      if (targetBt.kind == BtDevKind::Audio) {
        runAsyncCmd("sxmo_audio.sh device setinput Mic1 >/dev/null 2>&1; "
                    "sxmo_audio.sh device set Speaker >/dev/null 2>&1");
      }
      forceFreshBtState = true;
      refreshCurrentTab(false);
      setBanner("Disconnected " + targetBt.name);
    } else if (act == 2) {
      setBanner("Pairing " + targetBt.name + "...", 55000);
      render();
      runAsyncCmd("doas -n /usr/bin/bananarchy-bt-obex --async-ui pair " +
                  shellQuote(targetBt.mac) + " " +
                  shellQuote(targetBt.name) + " >/dev/null 2>&1");
    } else if (act == 3) {
      std::string macU = targetBt.mac;
      for (char& c : macU) {
        if (c == ':') c = '_';
      }
      std::string card = "bluez_card." + macU;
      bool wantHfp = (targetBt.profileLabel.find("HSP") == std::string::npos &&
                      targetBt.profileLabel.find("HFP") == std::string::npos);
      setBanner(std::string("Switching to ") + (wantHfp ? "HSP/HFP..." : "A2DP..."));
      render();
      if (wantHfp) {
        runCaptureCmd("pactl set-card-profile " + shellQuote(card) +
                      " headset-head-unit-cvsd >/dev/null 2>&1 || "
                      "pactl set-card-profile " + shellQuote(card) +
                      " headset-head-unit >/dev/null 2>&1 || "
                      "pactl set-card-profile " + shellQuote(card) +
                      " headset-head-unit-msbc >/dev/null 2>&1", &rc);
        runCaptureCmd("sxmo_audio.sh device set Bluetooth >/dev/null 2>&1; "
                      "sxmo_audio.sh device setinput Bluetooth >/dev/null 2>&1");
      } else {
        std::string a2dpCmd =
            "if ! pactl set-card-profile " + shellQuote(card) +
            " a2dp-sink >/dev/null 2>&1; then "
            "  prof=$(pactl list cards 2>/dev/null | awk -v c=" +
            shellQuote(card) +
            " '$1==\"Name:\"{in_c=($2==c);in_p=0} "
            "in_c&&$1==\"Profiles:\"{in_p=1;next} "
            "in_c&&in_p&&/^[[:space:]]*Active Profile:/{in_p=0} "
            "in_c&&in_p&&$1~/^a2dp-sink/&&$0!~/available: no/{sub(/:$/,\"\",$1);print $1;exit}'); "
            "  [ -n \"$prof\" ] && pactl set-card-profile " + shellQuote(card) +
            " \"$prof\" >/dev/null 2>&1; "
            "fi";
        runCaptureCmd(a2dpCmd, &rc);
        runCaptureCmd("sxmo_audio.sh device setinput Mic1 >/dev/null 2>&1; "
                      "sxmo_audio.sh device set Bluetooth >/dev/null 2>&1");
      }
      refreshCurrentTab(false);
      for (const auto& d : btList) {
        if (d.mac == targetBt.mac) {
          targetBt = d;
          break;
        }
      }
      setBanner(rc == 0 ? (std::string("Audio profile: ") + (wantHfp ? "HSP/HFP" : "A2DP"))
                        : "Profile switch unsupported by device");
    } else if (act == 4) {
      runCaptureCmd("timeout 3 bluetoothctl remove " + shellQuote(targetBt.mac) +
                    " >/dev/null 2>&1", &rc);
      forceFreshBtState = true;
      refreshCurrentTab(false);
      setBanner("Removed " + targetBt.name);
    }
  };

  auto handleEnterKey = [&]() {
    if (modal == NetModal::WifiActions) {
      executeWifiAction(actionSel);
      return;
    }
    if (modal == NetModal::WifiPassword) {
      connectWifiNow(targetAp.ssid, wifiPassword);
      return;
    }
    if (modal == NetModal::ApnEditor) {
      if (apnFieldSel == 3) {
        saveAndConnectApn();
      } else {
        apnFieldSel = (apnFieldSel + 1) % 4;
      }
      return;
    }
    if (modal == NetModal::BtActions) {
      executeBtAction(actionSel);
      return;
    }
    if (modal == NetModal::BtNameEditor) {
      saveBtDeviceName();
      return;
    }
    if (modal == NetModal::ObexActions) {
      if (actionSel == 0) {
        openObexDirPicker(readSavedObexDir(), false);
      } else if (actionSel == 1) {
        std::string target = (!btRx.savedPath.empty()) ? btRx.savedPath : readSavedObexDir();
        ::mkdir(readSavedObexDir().c_str(), 0755);
        modal = NetModal::None;
        hideWindow();
        if (!sendPluginCommand("files", "OPEN " + target)) {
          runAsyncArgv("xfiles", target.c_str());
        }
      } else {
        std::string defDir = getHomeDir() + "/Downloads";
        writeSavedObexDir(defDir);
        btRx = readBtRxStatus();
        modal = NetModal::None;
        setBanner("OBEX folder reset to ~/Downloads");
      }
      return;
    }
    if (modal == NetModal::ObexDirPicker) {
      if (obexPickerSel == 0) {
        commitObexPickerSelection();
      } else if (obexPickerSel >= 0 &&
                 obexPickerSel < static_cast<int>(obexPickerEntries.size())) {
        loadObexPickerDir(obexPickerEntries[obexPickerSel].second);
      }
      return;
    }
    if (modal == NetModal::ObexIncomingPrompt) {
      if (obexPromptSel == 0) {
        resolveObexPrompt(true);
      } else if (obexPromptSel == 1) {
        openObexDirPicker(obexPrompt.targetDir, true);
      } else {
        resolveObexPrompt(false);
      }
      return;
    }
    if (modal == NetModal::BtPairingPrompt) {
      if (pairPrompt.mode == "CONFIRM") {
        resolvePairPrompt(pairPromptSel == 0);
      } else {
        resolvePairPrompt(true);
      }
      return;
    }

    if (modal == NetModal::HotspotEditor) {
      if (hsFieldSel == 2) {
        hsIpv6Edit = (hsIpv6Edit == "auto") ? "on"
                     : ((hsIpv6Edit == "on") ? "off" : "auto");
      } else if (hsFieldSel == 3) {
        saveHotspotConfig();
      } else {
        hsFieldSel = (hsFieldSel + 1) % 4;
        lastTapDigit = -1;
      }
      return;
    }

    if (activeTab == NetTab::Wifi) {
      if (wifiRowSel == 0) {
        if (!wifiOn && airplaneMode) {
          setBanner("Disable Airplane Mode first");
          return;
        }
        setBanner(wifiOn ? "Turning Wi-Fi OFF..." : "Turning Wi-Fi ON...");
        render();
        runCaptureCmd("doas -n sxmo_wifitoggle.sh " +
                      std::string(wifiOn ? "off" : "on") + " >/dev/null 2>&1");
        refreshCurrentTab(false);
        runAsyncCmd("sxmo_hook_statusbar.sh wifi >/dev/null 2>&1");
      } else if (wifiRowSel == 1) {
        toggleHotspotNow();
      } else if (wifiRowSel == 2) {
        openHotspotEditor();
      } else if (wifiOn && wifiRowSel >= 3 &&
                 wifiRowSel - 3 < static_cast<int>(wifiList.size())) {
        targetAp = wifiList[wifiRowSel - 3];
        if (!targetAp.inUse && !targetAp.isSaved && !targetAp.security.empty()) {
          wifiPassword.clear();
          showPassword = false;
          modal = NetModal::WifiPassword;
        } else {
          actionSel = 0;
          modal = NetModal::WifiActions;
        }
      }
    } else if (activeTab == NetTab::Cellular) {
      if (cellRowSel == 0) {
        bool turnOn = !airplaneMode;
        setBanner(turnOn ? "Enabling Airplane Mode..." : "Disabling Airplane Mode...");
        render();
        XFlush(dpy);
        runCaptureCmd(std::string("doas -n /usr/bin/bananarchy-airplane-ctl airplane ") +
                      (turnOn ? "on" : "off") + " >/dev/null 2>&1");
        refreshCurrentTab(false);
        setBanner(airplaneMode ? "Airplane Mode ON" : "Airplane Mode OFF");
      } else if (cellRowSel == 1) {
        bool turnOn = !cellOffMode;
        setBanner(turnOn ? "Disabling Cellular RF..." : "Enabling Cellular RF...");
        render();
        XFlush(dpy);
        runCaptureCmd(std::string("doas -n /usr/bin/bananarchy-airplane-ctl cell-off ") +
                      (turnOn ? "on" : "off") + " >/dev/null 2>&1");
        refreshCurrentTab(false);
        setBanner(cellOffMode ? "Cell-Off Mode ON"
                              : (airplaneMode ? "Cell-Off OFF (Airplane active)" : "Cellular RF ON"));
      } else if (cellRowSel == 2) {
        if (!cellInfo.gsmConfigured) {
          apnName = cellInfo.apn;
          apnUser = cellInfo.username;
          apnPass.clear();
          apnFieldSel = 0;
          modal = NetModal::ApnEditor;
        } else {
          bool turnOn = !cellInfo.gsmActive;
          if (turnOn && (airplaneMode || cellOffMode)) {
            setBanner(airplaneMode ? "Disable Airplane Mode first"
                                   : "Disable Cell-Off Mode first");
            return;
          }
          setBanner(turnOn ? "Enabling Mobile Data..." : "Disabling Mobile Data...");
          render();
          XFlush(dpy);
          if (turnOn) {
            runCaptureCmd("nmcli connection modify " +
                          shellQuote(cellInfo.gsmConName) +
                          " connection.autoconnect no ipv4.method auto ipv6.method ignore >/dev/null 2>&1");
            runCaptureCmd("doas -n /usr/libexec/msm-modem-uim-selection mobile-data-prep " +
                          shellQuote(cellInfo.apn) + " " + shellQuote(cellInfo.username) +
                          " >/dev/null 2>&1");
          }
          int rc = 0;
          runCaptureCmd(std::string("nmcli --wait 30 connection ") +
                        (turnOn ? "up " : "down ") +
                        shellQuote(cellInfo.gsmConName) + " >/dev/null 2>&1", &rc);
          if (turnOn && rc != 0) {
            runCaptureCmd("doas -n /usr/libexec/msm-modem-uim-selection restore-dsds >/dev/null 2>&1");
          }
          refreshCurrentTab(false);
          runAsyncCmd("sxmo_hook_statusbar.sh modem >/dev/null 2>&1");
          setBanner(turnOn ? (rc == 0 ? "Mobile Data connected" : "Mobile Data failed")
                           : "Mobile Data disabled");
        }
      } else if (cellRowSel == 3) {
        apnName = cellInfo.apn;
        apnUser = cellInfo.username;
        apnPass.clear();
        apnFieldSel = 0;
        modal = NetModal::ApnEditor;
      } else if (cellRowSel == 4) {
        toggleHotspotNow();
      } else if (cellRowSel == 5) {
        if (cellInfo.usbShareActive) {
          setBanner("Stopping USB Tethering...");
          render();
          runCaptureCmd("doas -n /usr/libexec/msm-modem-uim-selection usb-tether off >/dev/null 2>&1");
          refreshCurrentTab(false);
          setBanner("USB Tethering stopped");
        } else {
          setBanner("Starting USB Tethering...");
          render();
          runCaptureCmd("doas -n /usr/libexec/msm-modem-uim-selection usb-tether on >/dev/null 2>&1");
          refreshCurrentTab(false);
          setBanner("USB Tethering active");
        }
      }
    } else if (activeTab == NetTab::Bluetooth) {
      if (btRowSel == 0) {
        if (!btOn && airplaneMode) {
          setBanner("Disable Airplane Mode first");
          return;
        }
        setBanner(btOn ? "Turning Bluetooth OFF..." : "Turning Bluetooth ON...");
        render();
        runCaptureCmd("SXMO_OS=alpine doas -n sxmo_bluetoothtoggle.sh " +
                      std::string(btOn ? "off" : "on") + " >/dev/null 2>&1");
        forceFreshBtState = true;
        refreshCurrentTab(false);
        setBanner(btOn ? "Bluetooth enabled" : "Bluetooth disabled");
      } else if (btRowSel == 1) {
        toggleBtDiscoverable();
      } else if (btRowSel == 2) {
        btNameEdit = btCtrl.name;
        lastTapDigit = -1;
        modal = NetModal::BtNameEditor;
      } else if (btRowSel == 3 && btOn) {
        setBanner("Scanning Bluetooth devices (15s)...", 16000);
        render();
        refreshCurrentTab(true);
        setBanner("Found " + std::to_string(btList.size()) + " device(s)");
      } else if (btRowSel == 4 && btOn) {
        if (readObexPromptFile().active) {
          tryPresentObexPrompt();
        } else {
          actionSel = 0;
          modal = NetModal::ObexActions;
        }
      } else if (btOn && btRowSel - 5 >= 0 &&
                 btRowSel - 5 < static_cast<int>(btList.size())) {
        targetBt = btList[btRowSel - 5];
        actionSel = 0;
        modal = NetModal::BtActions;
      }
    }
  };

  auto handleLeftSoftkey = [&]() {
    if (modal == NetModal::ApnEditor) {
      saveAndConnectApn();
      return;
    }
    if (modal == NetModal::HotspotEditor) {
      saveHotspotConfig();
      return;
    }
    if (modal == NetModal::BtNameEditor) {
      saveBtDeviceName();
      return;
    }
    if (modal == NetModal::ObexDirPicker) {
      commitObexPickerSelection();
      return;
    }
    if (modal == NetModal::ObexIncomingPrompt) {
      resolveObexPrompt(true);
      return;
    }
    if (modal == NetModal::BtPairingPrompt) {
      resolvePairPrompt(true);
      return;
    }
    if (modal != NetModal::None) {
      handleEnterKey();
      return;
    }
    if (activeTab == NetTab::Wifi) {
      setBanner("Scanning Wi-Fi networks...");
      render();
      refreshCurrentTab(true);
      setBanner("Found " + std::to_string(wifiList.size()) + " network(s)");
    } else if (activeTab == NetTab::Cellular) {
      refreshCurrentTab(false);
      setBanner("Refreshed cellular state");
    } else if (activeTab == NetTab::Bluetooth) {
      if (!btOn) {
        if (airplaneMode) {
          setBanner("Disable Airplane Mode first");
          return;
        }
        setBanner("Turning Bluetooth ON...");
        render();
        runCaptureCmd("SXMO_OS=alpine doas -n sxmo_bluetoothtoggle.sh on >/dev/null 2>&1");
        forceFreshBtState = true;
        refreshCurrentTab(false);
      } else {
        setBanner("Scanning Bluetooth (15s)...", 16000);
        render();
        refreshCurrentTab(true);
        setBanner("Found " + std::to_string(btList.size()) + " device(s)");
      }
    }
  };

  auto handleRightSoftkey = [&]() {
    if (modal == NetModal::ObexIncomingPrompt) {
      resolveObexPrompt(false);
      return;
    }
    if (modal == NetModal::BtPairingPrompt) {
      resolvePairPrompt(false);
      return;
    }
    if (modal == NetModal::ObexDirPicker) {
      modal = obexPickerForPrompt ? NetModal::ObexIncomingPrompt : NetModal::ObexActions;
      return;
    }
    if (modal != NetModal::None) {
      modal = NetModal::None;
      return;
    }
    hideWindow();
  };

  if (!isPreload) {
    showWindow(openArg);
    std::string lowerOpen = toLowerStr(trimStr(openArg));
    if (lowerOpen == "obex-prompt") {
      tryPresentObexPrompt(true);
    } else if (lowerOpen == "pair-prompt") {
      tryPresentPairPrompt(true);
    }
  }

  int xfd = ConnectionNumber(dpy);
  while (gRunning) {
    while (XPending(dpy) > 0) {
      XEvent ev;
      XNextEvent(dpy, &ev);
      if (ev.type == Expose && ev.xexpose.count == 0) {
        render();
      } else if (ev.type == VisibilityNotify && visible &&
                 ev.xvisibility.state != VisibilityUnobscured) {
        if (isAnotherPluginActive("networks")) {
          hideWindow();
        } else {
          XRaiseWindow(dpy, win);
          grabKeys();
          render();
        }
      } else if (ev.type == KeyRelease) {
        if (!initialSoftkeysReleased && querySoftkeysDown(dpy) == 0) {
          initialSoftkeysReleased = true;
        }
      } else if (ev.type == KeyPress && visible) {
        int64_t now = nowMs();
        if (now < startupIgnoreUntilMs) continue;

        KeySym sym = XLookupKeysym(&ev.xkey, (ev.xkey.state & ShiftMask) ? 1 : 0);
        unsigned int kc = ev.xkey.keycode;

        bool isLSK = (kc == 135 || sym == XK_F1 || sym == XK_Menu ||
                      sym == XF86XK_TaskPane);
        bool isRSK = (kc == 166 || sym == XK_F2 || sym == XF86XK_Back ||
                      sym == XK_Escape ||
                      sym == static_cast<KeySym>(XF86XK_KbdLcdMenu2));

        if (isLSK || isRSK) {
          if (!initialSoftkeysReleased) continue;
          int mask = querySoftkeysDown(dpy);
          if (mask == 3 || (softkeyPending != 0 &&
                            ((isLSK && softkeyPending == 2) ||
                             (isRSK && softkeyPending == 1)))) {
            softkeyPending = 0;
            writeSoftkeySuppress(now + 400);
            hideWindow();
            sendPluginCommand("xdrawer", "TOGGLE");
            continue;
          }
          softkeyPending = isLSK ? 1 : 2;
          softkeyDeadlineMs = now + 90;
          continue;
        }

        if (isPowerKey(sym, kc)) {
          hideWindow();
          openPowerMenuFromPlugin(dpy);
          continue;
        }

        if (sym == XF86XK_HangupPhone || sym == XK_Cancel) {
          if (modal == NetModal::ObexIncomingPrompt) {
            resolveObexPrompt(false);
          } else if (modal == NetModal::BtPairingPrompt) {
            resolvePairPrompt(false);
          } else {
            hideWindow();
          }
          continue;
        }

        if (modal == NetModal::WifiPassword) {
          char dch = mapDialKey(sym, kc, ev.xkey.state);
          if (dch == '*') {
            showPassword = !showPassword;
            render();
            continue;
          }
          if (sym == XK_Return || sym == XK_KP_Enter) {
            connectWifiNow(targetAp.ssid, wifiPassword);
            render();
            continue;
          }
          if (handleMultiTapKey(wifiPassword, sym, kc, ev.xkey.state)) {
            render();
          }
          continue;
        }

        if (modal == NetModal::ApnEditor) {
          if (sym == XK_Up || sym == XK_KP_Up) {
            apnFieldSel = (apnFieldSel + 3) % 4;
            lastTapDigit = -1;
            render();
            continue;
          }
          if (sym == XK_Down || sym == XK_KP_Down) {
            apnFieldSel = (apnFieldSel + 1) % 4;
            lastTapDigit = -1;
            render();
            continue;
          }
          if (sym == XK_Return || sym == XK_KP_Enter) {
            handleEnterKey();
            render();
            continue;
          }
          if (apnFieldSel < 3) {
            std::string* dst = (apnFieldSel == 0) ? &apnName
                               : ((apnFieldSel == 1) ? &apnUser : &apnPass);
            if (handleMultiTapKey(*dst, sym, kc, ev.xkey.state)) {
              render();
            }
          }
          continue;
        }

        if (modal == NetModal::HotspotEditor) {
          if (sym == XK_Up || sym == XK_KP_Up) {
            hsFieldSel = (hsFieldSel + 3) % 4;
            lastTapDigit = -1;
            render();
            continue;
          }
          if (sym == XK_Down || sym == XK_KP_Down) {
            hsFieldSel = (hsFieldSel + 1) % 4;
            lastTapDigit = -1;
            render();
            continue;
          }
          if (hsFieldSel == 2 &&
              (sym == XK_Left || sym == XK_KP_Left ||
               sym == XK_Right || sym == XK_KP_Right)) {
            bool fwd = (sym == XK_Right || sym == XK_KP_Right);
            if (fwd) {
              hsIpv6Edit = (hsIpv6Edit == "auto") ? "on"
                           : ((hsIpv6Edit == "on") ? "off" : "auto");
            } else {
              hsIpv6Edit = (hsIpv6Edit == "auto") ? "off"
                           : ((hsIpv6Edit == "off") ? "on" : "auto");
            }
            render();
            continue;
          }
          if (sym == XK_Return || sym == XK_KP_Enter) {
            handleEnterKey();
            render();
            continue;
          }
          if (hsFieldSel < 2) {
            std::string* dst = (hsFieldSel == 0) ? &hsSsidEdit : &hsPassEdit;
            if (handleMultiTapKey(*dst, sym, kc, ev.xkey.state)) {
              render();
            }
          }
          continue;
        }

        if (modal == NetModal::BtNameEditor) {
          if (sym == XK_Return || sym == XK_KP_Enter) {
            saveBtDeviceName();
            render();
            continue;
          }
          if (handleMultiTapKey(btNameEdit, sym, kc, ev.xkey.state)) {
            render();
          }
          continue;
        }

        if (modal == NetModal::WifiActions || modal == NetModal::BtActions ||
            modal == NetModal::ObexActions) {
          int actCount = (modal == NetModal::BtActions) ? 5
                         : ((modal == NetModal::ObexActions) ? 3 : 4);
          if (sym == XK_Up || sym == XK_KP_Up) {
            actionSel = (actionSel + actCount - 1) % actCount;
            render();
          } else if (sym == XK_Down || sym == XK_KP_Down) {
            actionSel = (actionSel + 1) % actCount;
            render();
          } else if (sym == XK_Return || sym == XK_KP_Enter) {
            handleEnterKey();
            render();
          }
          continue;
        }

        if (modal == NetModal::ObexDirPicker) {
          int total = static_cast<int>(obexPickerEntries.size());
          if ((sym == XK_Up || sym == XK_KP_Up) && total > 0) {
            obexPickerSel = (obexPickerSel + total - 1) % total;
            render();
          } else if ((sym == XK_Down || sym == XK_KP_Down) && total > 0) {
            obexPickerSel = (obexPickerSel + 1) % total;
            render();
          } else if (sym == XK_Left || sym == XK_KP_Left || sym == XK_BackSpace) {
            std::string minRoot = isDuressMode() ? std::string(kDuressHomeDirPath) : "/";
            if (obexPickerDir != minRoot && obexPickerDir != "/") {
              size_t sl = obexPickerDir.rfind('/');
              std::string parent = (sl == 0 || sl == std::string::npos) ? "/" : obexPickerDir.substr(0, sl);
              loadObexPickerDir(parent);
              render();
            }
          } else if (sym == XK_Right || sym == XK_KP_Right) {
            if (obexPickerSel > 0 && obexPickerSel < total) {
              loadObexPickerDir(obexPickerEntries[obexPickerSel].second);
              render();
            }
          } else if (sym == XK_Return || sym == XK_KP_Enter) {
            handleEnterKey();
            render();
          }
          continue;
        }

        if (modal == NetModal::ObexIncomingPrompt) {
          char pdch = mapDialKey(sym, kc, ev.xkey.state);
          if (sym == XK_Up || sym == XK_KP_Up) {
            obexPromptSel = (obexPromptSel + 2) % 3;
            render();
          } else if (sym == XK_Down || sym == XK_KP_Down) {
            obexPromptSel = (obexPromptSel + 1) % 3;
            render();
          } else if ((sym == XK_Left || sym == XK_KP_Left ||
                      sym == XK_Right || sym == XK_KP_Right || pdch == '*') &&
                     obexPromptSel == 1) {
            openObexDirPicker(obexPrompt.targetDir, true);
            render();
          } else if (sym == XK_Return || sym == XK_KP_Enter) {
            handleEnterKey();
            render();
          }
          continue;
        }

        if (modal == NetModal::BtPairingPrompt) {
          if (pairPrompt.mode == "CONFIRM") {
            if (sym == XK_Up || sym == XK_KP_Up || sym == XK_Down || sym == XK_KP_Down) {
              pairPromptSel = (pairPromptSel + 1) % 2;
              render();
            } else if (sym == XK_Return || sym == XK_KP_Enter) {
              handleEnterKey();
            }
          } else if (pairPrompt.mode == "PIN" || pairPrompt.mode == "PASSKEY") {
            if (sym == XK_Return || sym == XK_KP_Enter) {
              resolvePairPrompt(true);
              continue;
            }
            if (pairPrompt.mode == "PASSKEY") {
              char kd = mapDialKey(sym, kc, ev.xkey.state);
              if (kd >= '0' && kd <= '9' && pairInput.size() < 6) {
                pairInput.push_back(kd);
                render();
              } else if ((sym == XK_BackSpace || sym == XK_Delete) && !pairInput.empty()) {
                pairInput.pop_back();
                render();
              }
            } else {
              if (pairInput.size() < 16 || sym == XK_BackSpace || sym == XK_Delete ||
                  mapDialKey(sym, kc, ev.xkey.state) == '#') {
                if (handleMultiTapKey(pairInput, sym, kc, ev.xkey.state)) {
                  if (pairInput.size() > 16) pairInput.resize(16);
                  render();
                }
              }
            }
          } else {
            if (sym == XK_Return || sym == XK_KP_Enter) {
              resolvePairPrompt(true);
            }
          }
          continue;
        }

        // Main View Tab & Row Navigation
        char dch = mapDialKey(sym, kc, ev.xkey.state);
        if (dch == '#' && activeTab == NetTab::Bluetooth && btOn) {
          std::string target = (!btRx.savedPath.empty()) ? btRx.savedPath : readSavedObexDir();
          ::mkdir(readSavedObexDir().c_str(), 0755);
          hideWindow();
          if (!sendPluginCommand("files", "OPEN " + target)) {
            runAsyncArgv("xfiles", target.c_str());
          }
          continue;
        }
        if (dch == '1') {
          activeTab = NetTab::Wifi;
          refreshCurrentTab(false);
          render();
          continue;
        } else if (dch == '2') {
          activeTab = NetTab::Cellular;
          refreshCurrentTab(false);
          render();
          continue;
        } else if (dch == '3') {
          activeTab = NetTab::Bluetooth;
          refreshCurrentTab(false);
          render();
          continue;
        }

        if (sym == XK_Left || sym == XK_KP_Left) {
          activeTab = static_cast<NetTab>((static_cast<int>(activeTab) + 2) % 3);
          refreshCurrentTab(false);
          render();
        } else if (sym == XK_Right || sym == XK_KP_Right) {
          activeTab = static_cast<NetTab>((static_cast<int>(activeTab) + 1) % 3);
          refreshCurrentTab(false);
          render();
        } else if (sym == XK_Up || sym == XK_KP_Up) {
          if (activeTab == NetTab::Wifi) {
            int total = 3 + (wifiOn ? static_cast<int>(wifiList.size()) : 0);
            wifiRowSel = (wifiRowSel + total - 1) % total;
          } else if (activeTab == NetTab::Cellular) {
            cellRowSel = (cellRowSel + 5) % 6;
          } else if (activeTab == NetTab::Bluetooth) {
            int total = btOn ? (5 + static_cast<int>(btList.size())) : 3;
            btRowSel = (btRowSel + total - 1) % total;
          }
          render();
        } else if (sym == XK_Down || sym == XK_KP_Down) {
          if (activeTab == NetTab::Wifi) {
            int total = 3 + (wifiOn ? static_cast<int>(wifiList.size()) : 0);
            wifiRowSel = (wifiRowSel + 1) % total;
          } else if (activeTab == NetTab::Cellular) {
            cellRowSel = (cellRowSel + 1) % 6;
          } else if (activeTab == NetTab::Bluetooth) {
            int total = btOn ? (5 + static_cast<int>(btList.size())) : 3;
            btRowSel = (btRowSel + 1) % total;
          }
          render();
        } else if (sym == XK_Return || sym == XK_KP_Enter) {
          handleEnterKey();
          render();
        }
      }
    }

    int timeoutMs = -1;
    int64_t now = nowMs();
    if (visible) {
      if (softkeyPending != 0) {
        int64_t rem = softkeyDeadlineMs - now;
        if (rem <= 0) {
          int pend = softkeyPending;
          softkeyPending = 0;
          if (querySoftkeysDown(dpy) == 3) {
            writeSoftkeySuppress(now + 400);
            hideWindow();
            sendPluginCommand("xdrawer", "TOGGLE");
          } else if (pend == 1) {
            handleLeftSoftkey();
            render();
          } else if (pend == 2) {
            handleRightSoftkey();
            render();
          }
        } else {
          timeoutMs = static_cast<int>(rem);
        }
      }
      if (!statusBanner.empty()) {
        int64_t bRem = statusBannerUntilMs - now;
        if (bRem <= 0) {
          statusBanner.clear();
          render();
        } else if (timeoutMs < 0 || bRem < timeoutMs) {
          timeoutMs = static_cast<int>(bRem);
        }
      }
      if (lastTapDigit != -1 &&
          (modal == NetModal::WifiPassword || modal == NetModal::ApnEditor ||
           modal == NetModal::HotspotEditor || modal == NetModal::BtNameEditor ||
           (modal == NetModal::BtPairingPrompt && pairPrompt.mode == "PIN"))) {
        int64_t tRem = (lastTapMs + 851) - now;
        if (tRem <= 0) {
          lastTapDigit = -1;
          render();
        } else if (timeoutMs < 0 || tRem < timeoutMs) {
          timeoutMs = static_cast<int>(tRem);
        }
      }
    }

    if (pendingDeferredObexPrompt) {
      tryPresentObexPrompt();
      if (pendingDeferredObexPrompt && (timeoutMs < 0 || timeoutMs > 300)) {
        timeoutMs = 300;
      }
    }
    if (modal == NetModal::ObexIncomingPrompt) {
      if (!readObexPromptFile().active) {
        obexPrompt.active = false;
        modal = NetModal::None;
        if (openedForObexPrompt) {
          openedForObexPrompt = false;
          hideWindow();
        } else {
          btRx = readBtRxStatus();
          setBanner("Transfer timed out or cancelled");
          render();
        }
      } else if (timeoutMs < 0 || timeoutMs > 300) {
        timeoutMs = 300;
      }
    }

    if (pendingDeferredPairPrompt) {
      tryPresentPairPrompt();
      if (pendingDeferredPairPrompt && (timeoutMs < 0 || timeoutMs > 250)) {
        timeoutMs = 250;
      }
    }
    if (modal == NetModal::BtPairingPrompt) {
      BtPairPromptInfo curP = readPairPromptFile();
      if (!curP.active || curP.reqId != pairPrompt.reqId) {
        if (curP.active && curP.reqId != pairPrompt.reqId) {
          tryPresentPairPrompt();
        } else {
          pairPrompt.active = false;
          modal = NetModal::None;
          if (openedForPairPrompt) {
            openedForPairPrompt = false;
            hideWindow();
          } else {
            refreshCurrentTab(false);
            if (pairPrompt.mode != "DISPLAY") {
              setBanner("Pairing ended");
            }
            render();
          }
        }
      } else if (timeoutMs < 0 || timeoutMs > 250) {
        timeoutMs = 250;
      }
    }

    struct pollfd pfds[2];
    pfds[0].fd = xfd;
    pfds[0].events = POLLIN;
    pfds[1].fd = fifoFd;
    pfds[1].events = POLLIN;

    int pr = ::poll(pfds, (fifoFd >= 0) ? 2 : 1, timeoutMs);
    if (pr > 0 && fifoFd >= 0 && (pfds[1].revents & POLLIN)) {
      for (const auto& cmd : readFifoLines(fifoFd)) {
        if (cmd == "CLOSE") {
          hideWindow();
        } else if (cmd == "RELOAD_THEME") {
          pt.reload();
          if (visible) render();
        } else if (cmd == "REFRESH_BT") {
          btRx = readBtRxStatus();
          if (visible && activeTab == NetTab::Bluetooth) {
            refreshCurrentTab(false);
          }
          if (visible) render();
        } else if (cmd.rfind("OBEX_PROMPT", 0) == 0) {
          tryPresentObexPrompt();
        } else if (cmd.rfind("PAIR_PROMPT", 0) == 0) {
          tryPresentPairPrompt();
        } else if (cmd == "PAIR_CANCEL") {
          pendingDeferredPairPrompt = false;
          if (modal == NetModal::BtPairingPrompt) {
            pairPrompt.active = false;
            modal = NetModal::None;
            if (openedForPairPrompt) {
              openedForPairPrompt = false;
              hideWindow();
            } else {
              refreshCurrentTab(false);
              setBanner("Pairing cancelled");
              render();
            }
          }
        } else if (cmd == "BT_OP_DONE") {
          int opRc = 1;
          std::string opMode = "pair", opMac, opName;
          {
            std::ifstream in(kBtOpDonePath);
            std::string line;
            if (in.is_open() && std::getline(in, line)) {
              std::vector<std::string> cols;
              std::stringstream ss(line);
              std::string c;
              while (std::getline(ss, c, '\t')) cols.push_back(c);
              if (!cols.empty()) opRc = std::atoi(cols[0].c_str());
              if (cols.size() >= 2) opMode = cols[1];
              if (cols.size() >= 3) opMac = cols[2];
              if (cols.size() >= 4) opName = cols[3];
            }
          }
          ::unlink(kBtOpDonePath);
          if (!opMac.empty()) targetBt.mac = opMac;
          if (!opName.empty()) targetBt.name = opName;
          forceFreshBtState = true;
          refreshCurrentTab(false);
          refreshTargetBtFromList();
          if (opMode == "pair") {
            bool ok = (opRc == 0) || targetBt.connected || targetBt.paired;
            if (ok && targetBt.kind == BtDevKind::Audio) {
              std::ofstream ofs("/tmp/sxmo_audio_out_device", std::ios::trunc);
              if (ofs) ofs << "Bluetooth\n";
              runAsyncCmd("sxmo_audio.sh device set Bluetooth >/dev/null 2>&1");
            }
            if (modal != NetModal::BtPairingPrompt) {
              setBanner(ok ? ("Paired: " + targetBt.name)
                           : ("Pairing failed: " + targetBt.name));
            }
          } else {
            bool ok = (opRc == 0) || targetBt.connected;
            if (ok && targetBt.kind == BtDevKind::Audio) {
              std::ofstream ofs("/tmp/sxmo_audio_out_device", std::ios::trunc);
              if (ofs) ofs << "Bluetooth\n";
              runAsyncCmd("sxmo_audio.sh device set Bluetooth >/dev/null 2>&1");
            }
            if (modal != NetModal::BtPairingPrompt) {
              setBanner(ok ? ("Connected: " + targetBt.name) : "Connect failed");
            }
          }
          if (visible) render();
        } else if (cmd == "TOGGLE") {
          if (visible) hideWindow();
          else showWindow();
        } else if (cmd.rfind("OPEN", 0) == 0) {
          std::string arg = (cmd.size() > 5) ? trimStr(cmd.substr(5)) : "";
          showWindow(arg);
          std::string lowArg = toLowerStr(arg);
          if (lowArg == "obex-prompt") {
            tryPresentObexPrompt(true);
          } else if (lowArg == "pair-prompt") {
            tryPresentPairPrompt(true);
          }
        }
      }
    }
  }

  hideWindow();
  if (fifoFd >= 0) ::close(fifoFd);
  ::unlink(daemonPidPath.c_str());
  return 0;
}

int pluginInit(const DwmHostApi* host) {
  if (host && host->spawn_plugin) {
    host->spawn_plugin("networks", "--preload");
  }
  return 0;
}

void pluginCleanup(void) {}

}  // namespace

extern "C" __attribute__((visibility("default"))) const DwmPlugin dwm_plugin_entry = {
  DWM_PLUGIN_API_VERSION,
  "networks",
  "Bananarchy Wi-Fi, Cellular APN, Hotspot & Bluetooth Manager (240x320)",
  pluginInit,
  pluginCleanup,
  nullptr,
  nullptr,
  nullptr,
  runNetworksApp
};
