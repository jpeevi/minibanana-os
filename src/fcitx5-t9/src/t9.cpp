#include "t9.h"

#include <fcitx-utils/event.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputpanel.h>
#include <fcitx/text.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <vector>

namespace {

const fcitx::Rect kFixedPopupRect(1, 289, 2, 290);
constexpr size_t kFixedPreeditChars = 28;

constexpr int kKey1 = 1;
constexpr int kKey2 = 2;
constexpr int kKey3 = 3;
constexpr int kKey4 = 4;
constexpr int kKey5 = 5;
constexpr int kKey6 = 6;
constexpr int kKey7 = 7;
constexpr int kKey8 = 8;
constexpr int kKey9 = 9;
constexpr int kKey0 = 10;
constexpr int kKeyStar = 11;
constexpr int kKeyPound = 12;

T9Item makeChar(char c) {
  std::string s(1, c);
  std::string lbl = (c == ' ') ? "SPC" : s;
  return T9Item{lbl, s, FcitxKey_None, fcitx::KeyState::NoState, 0};
}

std::vector<T9Item> makeCharItems(const std::string& chars) {
  std::vector<T9Item> out;
  out.reserve(chars.size());
  for (char c : chars) {
    out.push_back(makeChar(c));
  }
  return out;
}

T9Item makeKey(const std::string& label, fcitx::KeySym sym, uint32_t xkbCode,
               fcitx::KeyStates states = fcitx::KeyState::NoState) {
  return T9Item{label, "", sym, states, xkbCode};
}

T9Item makeCtrlKey(const std::string& label, fcitx::KeySym sym,
                   uint32_t xkbCode) {
  return T9Item{label, "", sym, fcitx::KeyState::Ctrl, xkbCode};
}

bool charToCtrlKey(char ch, fcitx::KeySym* symOut, uint32_t* xkbCodeOut) {
  char lower = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  switch (lower) {
    case 'a':
      *symOut = FcitxKey_a;
      *xkbCodeOut = 38;
      return true;
    case 'b':
      *symOut = FcitxKey_b;
      *xkbCodeOut = 56;
      return true;
    case 'c':
      *symOut = FcitxKey_c;
      *xkbCodeOut = 54;
      return true;
    case 'd':
      *symOut = FcitxKey_d;
      *xkbCodeOut = 40;
      return true;
    case 'e':
      *symOut = FcitxKey_e;
      *xkbCodeOut = 26;
      return true;
    case 'f':
      *symOut = FcitxKey_f;
      *xkbCodeOut = 41;
      return true;
    case 'g':
      *symOut = FcitxKey_g;
      *xkbCodeOut = 42;
      return true;
    case 'h':
      *symOut = FcitxKey_h;
      *xkbCodeOut = 43;
      return true;
    case 'i':
      *symOut = FcitxKey_i;
      *xkbCodeOut = 31;
      return true;
    case 'j':
      *symOut = FcitxKey_j;
      *xkbCodeOut = 44;
      return true;
    case 'k':
      *symOut = FcitxKey_k;
      *xkbCodeOut = 45;
      return true;
    case 'l':
      *symOut = FcitxKey_l;
      *xkbCodeOut = 46;
      return true;
    case 'm':
      *symOut = FcitxKey_m;
      *xkbCodeOut = 58;
      return true;
    case 'n':
      *symOut = FcitxKey_n;
      *xkbCodeOut = 57;
      return true;
    case 'o':
      *symOut = FcitxKey_o;
      *xkbCodeOut = 32;
      return true;
    case 'p':
      *symOut = FcitxKey_p;
      *xkbCodeOut = 33;
      return true;
    case 'q':
      *symOut = FcitxKey_q;
      *xkbCodeOut = 24;
      return true;
    case 'r':
      *symOut = FcitxKey_r;
      *xkbCodeOut = 27;
      return true;
    case 's':
      *symOut = FcitxKey_s;
      *xkbCodeOut = 39;
      return true;
    case 't':
      *symOut = FcitxKey_t;
      *xkbCodeOut = 28;
      return true;
    case 'u':
      *symOut = FcitxKey_u;
      *xkbCodeOut = 30;
      return true;
    case 'v':
      *symOut = FcitxKey_v;
      *xkbCodeOut = 55;
      return true;
    case 'w':
      *symOut = FcitxKey_w;
      *xkbCodeOut = 25;
      return true;
    case 'x':
      *symOut = FcitxKey_x;
      *xkbCodeOut = 53;
      return true;
    case 'y':
      *symOut = FcitxKey_y;
      *xkbCodeOut = 29;
      return true;
    case 'z':
      *symOut = FcitxKey_z;
      *xkbCodeOut = 52;
      return true;
    case '[':
      *symOut = FcitxKey_bracketleft;
      *xkbCodeOut = 34;
      return true;
    case '\\':
      *symOut = FcitxKey_backslash;
      *xkbCodeOut = 51;
      return true;
    case ']':
      *symOut = FcitxKey_bracketright;
      *xkbCodeOut = 35;
      return true;
    case '^':
    case '6':
      *symOut = FcitxKey_6;
      *xkbCodeOut = 15;
      return true;
    case '_':
    case '-':
      *symOut = FcitxKey_minus;
      *xkbCodeOut = 20;
      return true;
    default:
      return false;
  }
}

bool isExternalKeyboardActive() {
  static time_t lastDirSec = -1;
  static long lastDirNsec = -1;
  static bool cachedActive = false;

  struct stat st {};
  if (::stat("/dev/input", &st) == 0) {
    if (st.st_mtim.tv_sec == lastDirSec && st.st_mtim.tv_nsec == lastDirNsec) {
      return cachedActive;
    }
    lastDirSec = st.st_mtim.tv_sec;
    lastDirNsec = st.st_mtim.tv_nsec;
  }

  FILE* fp = std::fopen("/proc/bus/input/devices", "r");
  if (!fp) {
    cachedActive = false;
    return false;
  }
  bool extBus = false;
  bool found = false;
  char line[512];
  while (std::fgets(line, sizeof(line), fp)) {
    if (line[0] == '\n' || line[0] == '\r' || line[0] == '\0') {
      extBus = false;
      continue;
    }
    if ( std::strncmp(line, "I: Bus=0005", 11) == 0 ||
         std::strncmp(line, "I: Bus=0003", 11) == 0 ) {
      extBus = true;
    } else if (extBus && std::strncmp(line, "B: KEY=", 7) == 0) {
      const char* p = line + 7;
      const char* lastToken = nullptr;
      while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') ++p;
        if (!*p) break;
        lastToken = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') ++p;
      }
      if (lastToken) {
        unsigned long long mask = std::strtoull(lastToken, nullptr, 16);
        // Evdev KEY_Q..KEY_P (16..25): bits 16..25 = 0x03ff0000
        if ((mask & 0x03ff0000ULL) == 0x03ff0000ULL) {
          found = true;
          break;
        }
      }
    }
  }
  std::fclose(fp);
  cachedActive = found;
  return cachedActive;
}

int mapHardwareKey(const fcitx::Key& key) {
  if (key.states().testAny(fcitx::KeyState::Ctrl_Alt) ||
      key.states().test(fcitx::KeyState::Super) ||
      key.states().test(fcitx::KeyState::Shift)) {
    return -1;
  }
  uint32_t code = key.code();
  // XKB keycodes: KEY_1..KEY_9 = 10..18, KEY_0 = 19
  if (code >= 10 && code <= 19) {
    return static_cast<int>(code - 9);
  }
  // KEY_NUMERIC_STAR (evdev 522 -> XKB 530, or remapped KEY_KPASTERISK -> XKB 63)
  if (code == 530 || code == 63 || key.sym() == FcitxKey_asterisk ||
      key.sym() == FcitxKey_KP_Multiply ||
      static_cast<uint32_t>(key.sym()) == 0x1008ffaa) {
    return kKeyStar;
  }
  // KEY_NUMERIC_POUND (evdev 523 -> XKB 531, or remapped KEY_KPSLASH -> XKB 106)
  if (code == 531 || code == 106 || key.sym() == FcitxKey_numbersign ||
      key.sym() == FcitxKey_KP_Divide ||
      static_cast<uint32_t>(key.sym()) == 0x1008ffab) {
    return kKeyPound;
  }
  return -1;
}

void writeStatusIndicator(const std::string& badge) {
  const char* runtimeDir = std::getenv("XDG_RUNTIME_DIR");
  std::string base = (runtimeDir && runtimeDir[0]) ? runtimeDir : "/run/user/10000";
  std::string statusDir = base + "/sxmo_status/default";
  ::mkdir((base + "/sxmo_status").c_str(), 0700);
  ::mkdir(statusDir.c_str(), 0700);

  std::string modeFile = base + "/sxmo_t9_mode";
  if (FILE* fp = std::fopen(modeFile.c_str(), "w")) {
    std::fprintf(fp, "%s\n", badge.c_str());
    std::fclose(fp);
  }

  std::string barFile = statusDir + "/005-input-method";
  if (FILE* fp = std::fopen(barFile.c_str(), "w")) {
    std::fprintf(fp, "%s\n", badge.c_str());
    std::fclose(fp);
  }

  DIR* dir = ::opendir(statusDir.c_str());
  if (!dir) {
    return;
  }
  std::vector<std::string> names;
  while (struct dirent* ent = ::readdir(dir)) {
    if (ent->d_name[0] == '.') {
      continue;
    }
    names.emplace_back(ent->d_name);
  }
  ::closedir(dir);
  std::sort(names.begin(), names.end());

  std::string statusLine;
  char lineBuf[256];
  for (const auto& name : names) {
    std::string fpath = statusDir + "/" + name;
    FILE* fp = std::fopen(fpath.c_str(), "r");
    if (!fp) {
      continue;
    }
    if (std::fgets(lineBuf, sizeof(lineBuf), fp)) {
      size_t len = std::strlen(lineBuf);
      while (len > 0 && (lineBuf[len - 1] == '\n' || lineBuf[len - 1] == '\r')) {
        lineBuf[--len] = '\0';
      }
      if (len > 0) {
        if (!statusLine.empty()) {
          statusLine.push_back(' ');
        }
        statusLine.append(lineBuf, len);
      }
    }
    std::fclose(fp);
  }

  if (statusLine.empty()) {
    return;
  }

  using OpenDisplayFn = void* (*)(const char*);
  using DefaultRootWindowFn = unsigned long (*)(void*);
  using StoreNameFn = int (*)(void*, unsigned long, const char*);
  using CloseDisplayFn = int (*)(void*);

  static void* x11Handle = ::dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
  static auto fnOpenDisplay = x11Handle ? reinterpret_cast<OpenDisplayFn>(::dlsym(x11Handle, "XOpenDisplay")) : nullptr;
  static auto fnDefaultRoot = x11Handle ? reinterpret_cast<DefaultRootWindowFn>(::dlsym(x11Handle, "XDefaultRootWindow")) : nullptr;
  static auto fnStoreName = x11Handle ? reinterpret_cast<StoreNameFn>(::dlsym(x11Handle, "XStoreName")) : nullptr;
  static auto fnCloseDisplay = x11Handle ? reinterpret_cast<CloseDisplayFn>(::dlsym(x11Handle, "XCloseDisplay")) : nullptr;

  if (fnOpenDisplay && fnDefaultRoot && fnStoreName && fnCloseDisplay) {
    const char* disp = std::getenv("DISPLAY");
    void* x11Dpy = fnOpenDisplay((disp && disp[0]) ? disp : ":0");
    if (x11Dpy) {
      fnStoreName(x11Dpy, fnDefaultRoot(x11Dpy), statusLine.c_str());
      fnCloseDisplay(x11Dpy);
    }
  }
}

}  // namespace

T9Engine::T9Engine(fcitx::Instance* instance)
    : instance(instance), factory([this](fcitx::InputContext& ic) {
        return new T9State(this, &ic);
      }) {
  instance->inputContextManager().registerProperty("t9State", &factory);
  cursorWatcher = instance->watchEvent(
      fcitx::EventType::InputContextCursorRectChanged,
      fcitx::EventWatcherPhase::PreInputMethod,
      [](fcitx::Event& event) {
        auto& icEvent = static_cast<fcitx::InputContextEvent&>(event);
        auto* ic = icEvent.inputContext();
        if (ic && ic->cursorRect() != kFixedPopupRect) {
          ic->setCursorRect(kFixedPopupRect);
        }
      });
  focusOutWatcher = instance->watchEvent(
      fcitx::EventType::InputContextFocusOut,
      fcitx::EventWatcherPhase::PreInputMethod,
      [this](fcitx::Event& event) {
        auto& icEvent = static_cast<fcitx::InputContextEvent&>(event);
        if (auto* ic = icEvent.inputContext()) {
          if (auto* state = ic->propertyFor(&factory)) {
            state->onFocusChange();
          }
        }
      });
  destroyWatcher = instance->watchEvent(
      fcitx::EventType::InputContextDestroyed,
      fcitx::EventWatcherPhase::PreInputMethod,
      [this](fcitx::Event& event) {
        FCITX_UNUSED(event);
        if (sharedMode == T9Mode::Ctrl) {
          sharedMode = T9Mode::Lower;
          writeStatusIndicator(isExternalKeyboardActive() ? "[KBD]" : "[abc]");
        }
      });
  writeStatusIndicator(isExternalKeyboardActive() ? "[KBD]" : "[abc]");
}

std::vector<fcitx::InputMethodEntry> T9Engine::listInputMethods() {
  std::vector<fcitx::InputMethodEntry> result;
  result.emplace_back("t9", "T9", "en", "t9")
      .setLabel("T9")
      .setIcon("input-keyboard")
      .setConfigurable(false);
  return result;
}

void T9Engine::activate(const fcitx::InputMethodEntry& entry,
                        fcitx::InputContextEvent& event) {
  FCITX_UNUSED(entry);
  auto* ic = event.inputContext();
  auto* state = ic->propertyFor(&factory);
  state->onFocusChange();
}

void T9Engine::deactivate(const fcitx::InputMethodEntry& entry,
                          fcitx::InputContextEvent& event) {
  FCITX_UNUSED(entry);
  auto* ic = event.inputContext();
  auto* state = ic->propertyFor(&factory);
  state->onFocusChange();
}

void T9Engine::keyEvent(const fcitx::InputMethodEntry& entry,
                        fcitx::KeyEvent& keyEvent) {
  FCITX_UNUSED(entry);
  FCITX_INFO() << "T9 keyEvent code=" << keyEvent.key().code()
               << " sym=" << keyEvent.key().sym()
               << " isRelease=" << keyEvent.isRelease();
  auto* ic = keyEvent.inputContext();
  auto* state = ic->propertyFor(&factory);
  if (state->handleKeyEvent(keyEvent)) {
    keyEvent.filterAndAccept();
  }
}

void T9Engine::reset(const fcitx::InputMethodEntry& entry,
                     fcitx::InputContextEvent& event) {
  FCITX_UNUSED(entry);
  auto* ic = event.inputContext();
  auto* state = ic->propertyFor(&factory);
  state->reset();
}

FCITX_ADDON_FACTORY(T9EngineFactory);

void T9State::updateStatusBar() const {
  if (isExternalKeyboardActive()) {
    writeStatusIndicator("[KBD]");
    return;
  }
  writeStatusIndicator("[" + modePrefix() + "]");
}

std::string T9State::modePrefix() const {
  std::string p;
  switch (mode) {
    case T9Mode::Lower:
      p = "abc";
      break;
    case T9Mode::Shift:
      p = "Abc";
      break;
    case T9Mode::Upper:
      p = "ABC";
      break;
    case T9Mode::Sym:
      p = "Sym";
      break;
    case T9Mode::Ctrl:
      p = "Ctl";
      break;
    case T9Mode::Num:
      p = "123";
      break;
  }
  if (ctrlLatch) {
    p += "+^";
  }
  return p;
}

std::vector<T9Item> T9State::getItemsForKey(int keyId) const {
  if (mode == T9Mode::Sym) {
    switch (keyId) {
      case kKey1:
        return makeCharItems(".,!?:;-_1");
      case kKey2:
        return makeCharItems("@#$%^&2");
      case kKey3:
        return makeCharItems("()[]{}<>3");
      case kKey4:
        return makeCharItems("+-*/=_4");
      case kKey5:
        return makeCharItems("|\\~`'\"5");
      case kKey6:
        return makeCharItems("'\"`~^6");
      case kKey7:
        return makeCharItems("/\\|_-+7");
      case kKey8:
        return makeCharItems("<>!=?&8");
      case kKey9:
        return makeCharItems("$%^&*#@9");
      case kKey0: {
        auto v = makeCharItems(" 0");
        v.push_back(makeKey("Tab", FcitxKey_Tab, 23));
        v.push_back(makeKey("Ent", FcitxKey_Return, 36));
        v.push_back(makeKey("Esc", FcitxKey_Escape, 9));
        return v;
      }
      case kKeyStar:
        return makeCharItems("*#+-=_/\\|~`@$%^&()[]{}<>'\".,!?:;");
      default:
        return {};
    }
  }

  if (mode == T9Mode::Ctrl) {
    switch (keyId) {
      case kKey1:
        return {
            makeKey("Esc", FcitxKey_Escape, 9),
            makeKey("Tab", FcitxKey_Tab, 23),
            makeKey("Del", FcitxKey_Delete, 119),
            makeKey("Ins", FcitxKey_Insert, 118),
            makeKey("Bksp", FcitxKey_BackSpace, 22),
        };
      case kKey2:
        return {
            makeCtrlKey("^C", FcitxKey_c, 54),
            makeCtrlKey("^D", FcitxKey_d, 40),
            makeCtrlKey("^Z", FcitxKey_z, 52),
            makeCtrlKey("^X", FcitxKey_x, 53),
            makeCtrlKey("^\\", FcitxKey_backslash, 51),
        };
      case kKey3:
        return {
            makeCtrlKey("^A", FcitxKey_a, 38),
            makeCtrlKey("^E", FcitxKey_e, 26),
            makeCtrlKey("^U", FcitxKey_u, 30),
            makeCtrlKey("^K", FcitxKey_k, 45),
            makeCtrlKey("^W", FcitxKey_w, 25),
        };
      case kKey4:
        return {
            makeCtrlKey("^R", FcitxKey_r, 27),
            makeCtrlKey("^L", FcitxKey_l, 46),
            makeCtrlKey("^P", FcitxKey_p, 33),
            makeCtrlKey("^N", FcitxKey_n, 57),
            makeCtrlKey("^G", FcitxKey_g, 42),
        };
      case kKey5:
        return {
            makeCtrlKey("^S", FcitxKey_s, 39),
            makeCtrlKey("^Q", FcitxKey_q, 24),
            makeCtrlKey("^O", FcitxKey_o, 32),
            makeCtrlKey("^T", FcitxKey_t, 28),
            makeCtrlKey("^Y", FcitxKey_y, 29),
        };
      case kKey6:
        return {
            makeCtrlKey("^B", FcitxKey_b, 56),
            makeCtrlKey("^F", FcitxKey_f, 41),
            makeCtrlKey("^V", FcitxKey_v, 55),
            makeCtrlKey("^H", FcitxKey_h, 43),
            makeCtrlKey("^[", FcitxKey_bracketleft, 34),
            makeCtrlKey("^]", FcitxKey_bracketright, 35),
            makeCtrlKey("^^", FcitxKey_6, 15),
            makeCtrlKey("^_", FcitxKey_minus, 20),
        };
      case kKey7:
        return {
            makeKey("PgUp", FcitxKey_Page_Up, 112),
            makeKey("PgDn", FcitxKey_Page_Down, 117),
            makeKey("Home", FcitxKey_Home, 110),
            makeKey("End", FcitxKey_End, 115),
            makeKey("ScrlUp", FcitxKey_Page_Up, 112, fcitx::KeyState::Shift),
            makeKey("ScrlDn", FcitxKey_Page_Down, 117, fcitx::KeyState::Shift),
        };
      case kKey8:
        return {
            makeKey("Up", FcitxKey_Up, 111),
            makeKey("Down", FcitxKey_Down, 116),
            makeKey("Left", FcitxKey_Left, 113),
            makeKey("Right", FcitxKey_Right, 114),
        };
      case kKey9:
        return {
            makeKey("F1", FcitxKey_F1, 67),   makeKey("F2", FcitxKey_F2, 68),
            makeKey("F3", FcitxKey_F3, 69),   makeKey("F4", FcitxKey_F4, 70),
            makeKey("F5", FcitxKey_F5, 71),   makeKey("F6", FcitxKey_F6, 72),
            makeKey("F7", FcitxKey_F7, 73),   makeKey("F8", FcitxKey_F8, 74),
            makeKey("F9", FcitxKey_F9, 75),   makeKey("F10", FcitxKey_F10, 76),
            makeKey("F11", FcitxKey_F11, 95), makeKey("F12", FcitxKey_F12, 96),
        };
      case kKey0:
        return {
            makeChar(' '),
            makeKey("Tab", FcitxKey_Tab, 23),
            makeKey("Ent", FcitxKey_Return, 36),
            makeKey("Esc", FcitxKey_Escape, 9),
        };
      case kKeyStar:
        return {
            makeKey("Esc", FcitxKey_Escape, 9),
            makeKey("Tab", FcitxKey_Tab, 23),
            makeCtrlKey("^C", FcitxKey_c, 54),
            makeCtrlKey("^D", FcitxKey_d, 40),
            makeCtrlKey("^Z", FcitxKey_z, 52),
            makeCtrlKey("^X", FcitxKey_x, 53),
            makeCtrlKey("^L", FcitxKey_l, 46),
            makeCtrlKey("^R", FcitxKey_r, 27),
            makeCtrlKey("^W", FcitxKey_w, 25),
        };
      default:
        return {};
    }
  }

  bool upperFirst = (mode == T9Mode::Shift || mode == T9Mode::Upper);
  switch (keyId) {
    case kKey1:
      return makeCharItems(".,-_!?/@:;'\"+=*#$%^&()[]{}<>|\\~`1");
    case kKey2:
      return makeCharItems(upperFirst ? "ABC2abc" : "abc2ABC");
    case kKey3:
      return makeCharItems(upperFirst ? "DEF3def" : "def3DEF");
    case kKey4:
      return makeCharItems(upperFirst ? "GHI4ghi" : "ghi4GHI");
    case kKey5:
      return makeCharItems(upperFirst ? "JKL5jkl" : "jkl5JKL");
    case kKey6:
      return makeCharItems(upperFirst ? "MNO6mno" : "mno6MNO");
    case kKey7:
      return makeCharItems(upperFirst ? "PQRS7pqrs" : "pqrs7PQRS");
    case kKey8:
      return makeCharItems(upperFirst ? "TUV8tuv" : "tuv8TUV");
    case kKey9:
      return makeCharItems(upperFirst ? "WXYZ9wxyz" : "wxyz9WXYZ");
    case kKey0: {
      auto v = makeCharItems(" 0");
      v.push_back(makeKey("Ent", FcitxKey_Return, 36));
      v.push_back(makeKey("Tab", FcitxKey_Tab, 23));
      return v;
    }
    case kKeyStar: {
      auto v = makeCharItems("*#+-=_/\\|~`@$%^&()[]{}<>'\".,!?:;");
      v.push_back(makeKey("Tab", FcitxKey_Tab, 23));
      v.push_back(makeKey("Esc", FcitxKey_Escape, 9));
      v.push_back(makeCtrlKey("^C", FcitxKey_c, 54));
      v.push_back(makeCtrlKey("^D", FcitxKey_d, 40));
      v.push_back(makeCtrlKey("^Z", FcitxKey_z, 52));
      return v;
    }
    default:
      return {};
  }
}

void T9State::cycleMode() {
  switch (mode) {
    case T9Mode::Lower:
      mode = T9Mode::Shift;
      break;
    case T9Mode::Shift:
      mode = T9Mode::Upper;
      break;
    case T9Mode::Upper:
      mode = T9Mode::Sym;
      break;
    case T9Mode::Sym:
      mode = T9Mode::Ctrl;
      break;
    case T9Mode::Ctrl:
      mode = T9Mode::Num;
      break;
    case T9Mode::Num:
      mode = T9Mode::Lower;
      break;
  }
  engine->sharedMode = mode;
  updateStatusBar();
  showStatusBanner("[Mode: " + modePrefix() + "]");
}

void T9State::toggleCurrentCase() {
  if (activeItems.empty() || currentIndex < 0 ||
      static_cast<size_t>(currentIndex) >= activeItems.size()) {
    return;
  }
  const std::string& cur = activeItems[currentIndex].commitText;
  if (cur.size() == 1 && std::isalpha(static_cast<unsigned char>(cur[0]))) {
    char target = std::isupper(static_cast<unsigned char>(cur[0]))
                      ? static_cast<char>(
                            std::tolower(static_cast<unsigned char>(cur[0])))
                      : static_cast<char>(
                            std::toupper(static_cast<unsigned char>(cur[0])));
    for (size_t i = 0; i < activeItems.size(); ++i) {
      if (activeItems[i].commitText.size() == 1 &&
          activeItems[i].commitText[0] == target) {
        currentIndex = static_cast<int>(i);
        break;
      }
    }
    scheduleCommit();
    showPreview(activeItems, currentIndex);
  } else {
    stepCandidate(4);
  }
}

void T9State::stepCandidate(int delta) {
  if (activeItems.empty()) {
    return;
  }
  int n = static_cast<int>(activeItems.size());
  currentIndex = ((currentIndex + delta) % n + n) % n;
  scheduleCommit();
  showPreview(activeItems, currentIndex);
}

bool T9State::handleKeyEvent(fcitx::KeyEvent& keyEvent) {
  if (isExternalKeyboardActive()) {
    if (!activeItems.empty() || commitTimer || releaseTimer || longPressTimer ||
        bannerTimer) {
      reset();
    } else {
      updateStatusBar();
    }
    return false;
  }
  mode = engine->sharedMode;
  fcitx::Key key = keyEvent.key();
  uint32_t code = key.code();
  fcitx::KeySym sym = key.sym();

  // Handle preedit navigation when an uncommitted character is active
  if (!activeItems.empty()) {
    if (sym == FcitxKey_BackSpace || code == 22) {
      if (!keyEvent.isRelease()) {
        cancelCommit();
        lastKeyId = -1;
        currentIndex = 0;
        activeItems.clear();
      }
      return true;
    }
    if (sym == FcitxKey_Left || code == 113) {
      if (!keyEvent.isRelease()) {
        stepCandidate(-1);
      }
      return true;
    }
    if (sym == FcitxKey_Right || code == 114 || sym == FcitxKey_Return ||
        code == 36) {
      if (!keyEvent.isRelease()) {
        commit();
      }
      return true;
    }
    if (sym == FcitxKey_Up || code == 111) {
      if (!keyEvent.isRelease()) {
        toggleCurrentCase();
      }
      return true;
    }
    if (sym == FcitxKey_Down || code == 116) {
      if (!keyEvent.isRelease()) {
        if (activeItems[currentIndex].commitText.size() == 1 &&
            std::isalpha(static_cast<unsigned char>(
                activeItems[currentIndex].commitText[0]))) {
          toggleCurrentCase();
        } else {
          stepCandidate(-4);
        }
      }
      return true;
    }
  }

  if (mode == T9Mode::Ctrl) {
    if (sym == FcitxKey_Up || code == 111) {
      if (!keyEvent.isRelease()) {
        forwardKeyTap(FcitxKey_Page_Up, fcitx::KeyState::NoState, 112);
      }
      return true;
    }
    if (sym == FcitxKey_Down || code == 116) {
      if (!keyEvent.isRelease()) {
        forwardKeyTap(FcitxKey_Page_Down, fcitx::KeyState::NoState, 117);
      }
      return true;
    }
    if (sym == FcitxKey_Left || code == 113) {
      if (!keyEvent.isRelease()) {
        forwardKeyTap(FcitxKey_Home, fcitx::KeyState::NoState, 110);
      }
      return true;
    }
    if (sym == FcitxKey_Right || code == 114) {
      if (!keyEvent.isRelease()) {
        forwardKeyTap(FcitxKey_End, fcitx::KeyState::NoState, 115);
      }
      return true;
    }
  }

  int keyId = mapHardwareKey(key);
  if (keyId < 0) {
    if (!keyEvent.isRelease()) {
      commit();
    }
    return false;
  }

  if (keyEvent.isRelease()) {
    scheduleKeyRelease(keyId);
    return true;
  }

  // Key press event
  if (releaseTimer) {
    if (pressedKeyId == keyId) {
      // Synthetic X11 auto-repeat KeyRelease+KeyPress pair while holding key
      releaseTimer.reset();
      return true;
    }
    finalizeKeyRelease(pressedKeyId);
  }
  if (pressedKeyId == keyId) {
    // Ignore duplicate key presses while holding the same key
    return true;
  }
  pressedKeyId = keyId;
  isLongPressHandled = false;
  startLongPressTimer(keyId);

  if (keyId == kKeyPound) {
    if (!activeItems.empty()) {
      toggleCurrentCase();
    } else {
      cycleMode();
    }
    return true;
  }
  if (mode == T9Mode::Num) {
    if (bannerTimer) {
      bannerTimer.reset();
      resetUI();
    }
    if (keyId >= kKey1 && keyId <= kKey9) {
      sendItem(makeChar(static_cast<char>('0' + keyId)));
    } else if (keyId == kKey0) {
      sendItem(makeChar('0'));
    } else if (keyId == kKeyStar) {
      sendItem(makeChar('*'));
    }
    return true;
  }
  handleMultiTap(keyId);
  return true;
}

void T9State::startLongPressTimer(int keyId) {
  cancelLongPressTimer();
  longPressTimer = engine->instance->eventLoop().addTimeEvent(
      CLOCK_MONOTONIC, fcitx::now(CLOCK_MONOTONIC) + 550000, 0,
      [this, keyId](fcitx::EventSourceTime*, uint64_t) {
        onLongPress(keyId);
        return true;
      });
}

void T9State::cancelLongPressTimer() {
  if (longPressTimer) {
    longPressTimer.reset();
  }
}

void T9State::scheduleKeyRelease(int keyId) {
  if (pressedKeyId != -1 && keyId != pressedKeyId) {
    return;
  }
  if (releaseTimer) {
    releaseTimer.reset();
  }
  // X11 auto-repeat sends synthetic KeyRelease immediately followed by KeyPress.
  // Wait briefly to see if a repeat KeyPress arrives before finalizing release.
  uint64_t debounceUs = isLongPressHandled ? 80000 : 15000;
  releaseTimer = engine->instance->eventLoop().addTimeEvent(
      CLOCK_MONOTONIC, fcitx::now(CLOCK_MONOTONIC) + debounceUs, 0,
      [this, keyId](fcitx::EventSourceTime*, uint64_t) {
        finalizeKeyRelease(keyId);
        return true;
      });
}

void T9State::finalizeKeyRelease(int keyId) {
  if (releaseTimer) {
    releaseTimer.reset();
  }
  cancelLongPressTimer();
  int releasedId = pressedKeyId;
  pressedKeyId = -1;
  if (isLongPressHandled) {
    isLongPressHandled = false;
    return;
  }
  if (releasedId != keyId && releasedId != -1) {
    return;
  }
  if (!activeItems.empty()) {
    uint64_t delayUs = (activeItems.size() > 10) ? 1800000 : 1500000;
    scheduleCommit(delayUs);
  }
}

void T9State::onLongPress(int keyId) {
  isLongPressHandled = true;
  // Discard current key's uncommitted multi-tap candidate and commit long-press action
  cancelCommit();
  activeItems.clear();
  lastKeyId = -1;
  currentIndex = 0;
  if (keyId >= kKey1 && keyId <= kKey9) {
    sendItem(makeChar(static_cast<char>('0' + keyId)));
    resetUI();
  } else if (keyId == kKey0) {
    sendItem(makeChar('0'));
    resetUI();
  } else if (keyId == kKeyStar) {
    if (mode == T9Mode::Num) {
      sendItem(makeChar('.'));
      resetUI();
    } else {
      ctrlLatch = !ctrlLatch;
      updateStatusBar();
      showStatusBanner(ctrlLatch ? "[Ctrl+ LATCH ON]" : "[Ctrl+ LATCH OFF]");
    }
  } else if (keyId == kKeyPound) {
    sendItem(makeChar('#'));
    resetUI();
  }
}

void T9State::handleMultiTap(int keyId) {
  if (bannerTimer) {
    bannerTimer.reset();
  }
  if (lastKeyId != -1 && keyId != lastKeyId) {
    commit();
  }
  if (keyId == lastKeyId && !activeItems.empty()) {
    currentIndex = (currentIndex + 1) % static_cast<int>(activeItems.size());
  } else {
    activeItems = getItemsForKey(keyId);
    currentIndex = 0;
    lastKeyId = keyId;
  }
  if (activeItems.empty()) {
    return;
  }
  uint64_t delayUs = (activeItems.size() > 10) ? 1800000 : 1500000;
  scheduleCommit(delayUs);
  showPreview(activeItems, currentIndex);
}

void T9State::reset() {
  if (releaseTimer) {
    releaseTimer.reset();
  }
  cancelLongPressTimer();
  cancelCommit();
  if (bannerTimer) {
    bannerTimer.reset();
  }
  mode = engine->sharedMode;
  lastKeyId = -1;
  pressedKeyId = -1;
  currentIndex = 0;
  activeItems.clear();
  isLongPressHandled = false;
  ctrlLatch = false;
  updateStatusBar();
}

void T9State::onFocusChange() {
  if (engine->sharedMode == T9Mode::Ctrl || mode == T9Mode::Ctrl) {
    engine->sharedMode = T9Mode::Lower;
    mode = T9Mode::Lower;
  }
  ctrlLatch = false;
  reset();
}

void T9State::forwardKeyTap(fcitx::KeySym sym, fcitx::KeyStates states,
                            uint32_t xkbCode) {
  if (states.test(fcitx::KeyState::Ctrl)) {
    ic->forwardKey(fcitx::Key(sym, fcitx::KeyState::Ctrl, xkbCode), false);
  } else {
    ic->forwardKey(fcitx::Key(sym, states, xkbCode), false);
  }
}

void T9State::sendItem(const T9Item& item) {
  if (ctrlLatch && !item.commitText.empty()) {
    fcitx::KeySym cSym = FcitxKey_None;
    uint32_t cCode = 0;
    ctrlLatch = false;
    updateStatusBar();
    if (charToCtrlKey(item.commitText[0], &cSym, &cCode)) {
      forwardKeyTap(cSym, fcitx::KeyState::Ctrl, cCode);
      return;
    }
  }
  if (ctrlLatch) {
    ctrlLatch = false;
    updateStatusBar();
  }
  if (item.sym != FcitxKey_None) {
    forwardKeyTap(item.sym, item.states, item.xkbCode);
  } else if (!item.commitText.empty()) {
    ic->commitString(item.commitText);
    if (mode == T9Mode::Shift &&
        std::isalpha(static_cast<unsigned char>(item.commitText[0]))) {
      mode = T9Mode::Lower;
      engine->sharedMode = mode;
      updateStatusBar();
    }
  }
}

void T9State::commit() {
  if (commitTimer) {
    commitTimer.reset();
  }
  if (!activeItems.empty() && currentIndex >= 0 &&
      static_cast<size_t>(currentIndex) < activeItems.size()) {
    T9Item chosen = activeItems[currentIndex];
    activeItems.clear();
    lastKeyId = -1;
    currentIndex = 0;
    resetUI();
    sendItem(chosen);
  } else {
    activeItems.clear();
    lastKeyId = -1;
    currentIndex = 0;
    resetUI();
  }
}

void T9State::scheduleCommit(uint64_t delayUs) {
  if (commitTimer) {
    commitTimer.reset();
  }
  commitTimer = engine->instance->eventLoop().addTimeEvent(
      CLOCK_MONOTONIC, fcitx::now(CLOCK_MONOTONIC) + delayUs, 0,
      [this](fcitx::EventSourceTime*, uint64_t) {
        commit();
        return true;
      });
}

void T9State::cancelCommit() {
  if (commitTimer) {
    commitTimer.reset();
  }
  resetUI();
}

void T9State::resetUI() {
  if (!ic) {
    return;
  }
  ic->inputPanel().reset();
  if (ic->hasFocus()) {
    ic->updatePreedit();
    ic->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
  }
}

void T9State::showStatusBanner(const std::string& msg) {
  if (bannerTimer) {
    bannerTimer.reset();
  }
  std::string padded = msg;
  if (padded.size() < kFixedPreeditChars) {
    padded.append(kFixedPreeditChars - padded.size(), ' ');
  }
  ic->setCursorRect(kFixedPopupRect);
  auto& inputPanel = ic->inputPanel();
  inputPanel.reset();
  fcitx::Text text;
  text.append(padded);
  inputPanel.setPreedit(text);
  ic->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
  bannerTimer = engine->instance->eventLoop().addTimeEvent(
      CLOCK_MONOTONIC, fcitx::now(CLOCK_MONOTONIC) + 1500000, 0,
      [this](fcitx::EventSourceTime*, uint64_t) {
        resetUI();
        return true;
      });
}

void T9State::showPreview(const std::vector<T9Item>& items, int index) {
  int total = static_cast<int>(items.size());
  if (total == 0) {
    return;
  }
  index = std::clamp(index, 0, total - 1);
  constexpr int kMaxItemsPerPage = 7;
  std::string prefix = modePrefix() + ":";
  size_t maxItemsWidth =
      (kFixedPreeditChars > prefix.size() + 2)
          ? (kFixedPreeditChars - prefix.size() - 2)
          : 21;

  int halfWin = kMaxItemsPerPage / 2;
  int start = std::max(0, index - halfWin);
  int end = start;
  size_t width = 0;
  int count = 0;

  while (start <= index) {
    width = 0;
    count = 0;
    end = start;
    while (end < total && count < kMaxItemsPerPage) {
      size_t itemWidth = items[end].label.size() + 2;
      if (count > 0 && width + itemWidth > maxItemsWidth) {
        break;
      }
      width += itemWidth;
      ++end;
      ++count;
    }
    if (index < end) {
      break;
    }
    ++start;
  }

  while (start > 0 && count < kMaxItemsPerPage) {
    size_t itemWidth = items[start - 1].label.size() + 2;
    if (width + itemWidth > maxItemsWidth) {
      break;
    }
    --start;
    width += itemWidth;
    ++count;
  }

  std::string preedit = prefix;
  preedit += (start > 0) ? "<" : " ";
  for (int i = start; i < end; ++i) {
    if (i == index) {
      preedit += "[";
      preedit += items[i].label;
      preedit += "]";
    } else {
      preedit += " ";
      preedit += items[i].label;
      preedit += " ";
    }
  }
  if (end < total) {
    preedit += ">";
  }
  if (preedit.size() < kFixedPreeditChars) {
    preedit.append(kFixedPreeditChars - preedit.size(), ' ');
  }

  ic->setCursorRect(kFixedPopupRect);
  auto& inputPanel = ic->inputPanel();
  inputPanel.reset();
  fcitx::Text text;
  text.append(preedit);
  inputPanel.setPreedit(text);
  ic->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
}
