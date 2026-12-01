#pragma once

#include <cstdint>
#include <string>

namespace gitcraft::tui {

enum class ColorCapability {
  None,
  Ansi256,
  TrueColor,
};

enum class Key {
  None,
  Char,
  Enter,
  Escape,
  Backspace,
  Tab,
  BackTab,
  Up,
  Down,
  Left,
  Right,
  Home,
  End,
  PageUp,
  PageDown,
  Delete,
  CtrlC,
  CtrlK,
  CtrlL,
  CtrlR,
  CtrlS,
  CtrlU,
  CtrlD,
  MouseDown,
  MouseWheelUp,
  MouseWheelDown,
  Resize,
};

struct InputEvent {
  Key key = Key::None;
  std::string utf8;
  int mouse_x = 0;
  int mouse_y = 0;
  int mouse_button = 0;
};

struct TermSize {
  int cols = 80;
  int rows = 24;
};

class Terminal {
 public:
  Terminal() = default;
  ~Terminal();
  Terminal(const Terminal&) = delete;
  Terminal& operator=(const Terminal&) = delete;

  bool enter();
  void leave();
  bool active() const { return active_; }

  TermSize size() const;
  ColorCapability color_capability() const { return cap_; }
  InputEvent poll_event(int timeout_ms);
  void write_raw(const std::string& data) const;

 private:
  bool active_ = false;
  ColorCapability cap_ = ColorCapability::TrueColor;
  std::string buf_;
  struct SavedTermios;
  SavedTermios* saved_ = nullptr;

  bool read_more(int timeout_ms);
  InputEvent parse_buffer();
};

}  // namespace gitcraft::tui
