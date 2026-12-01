#include "tui/term.hpp"

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

namespace gitcraft::tui {

namespace {

volatile sig_atomic_t g_sigwinch_flag = 0;

void handle_sigwinch(int) {
  g_sigwinch_flag = 1;
}

bool write_all_fd(int fd, const char* data, size_t len) {
  size_t off = 0;
  while (off < len) {
    ssize_t w = ::write(fd, data + off, len - off);
    if (w > 0) {
      off += static_cast<size_t>(w);
    } else if (w < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
      struct pollfd pfd{fd, POLLOUT, 0};
      ::poll(&pfd, 1, 10);
    } else {
      return false;
    }
  }
  return true;
}

ColorCapability detect_color_capability() {
  if (std::getenv("NO_COLOR") != nullptr) {
    return ColorCapability::None;
  }
  const char* ct = std::getenv("COLORTERM");
  if (ct && (std::strstr(ct, "truecolor") || std::strstr(ct, "24bit"))) {
    return ColorCapability::TrueColor;
  }
  const char* term = std::getenv("TERM");
  if (term && std::strstr(term, "256color")) {
    return ColorCapability::Ansi256;
  }
  if (term && std::strcmp(term, "dumb") == 0) {
    return ColorCapability::None;
  }
  return ColorCapability::TrueColor;
}

}  // namespace

struct Terminal::SavedTermios {
  struct termios orig{};
};

Terminal::~Terminal() {
  leave();
  delete saved_;
  saved_ = nullptr;
}

bool Terminal::enter() {
  if (active_) return true;
  if (!::isatty(STDIN_FILENO) || !::isatty(STDOUT_FILENO)) {
    return false;
  }

  cap_ = detect_color_capability();
  if (!saved_) saved_ = new SavedTermios();
  if (::tcgetattr(STDIN_FILENO, &saved_->orig) != 0) {
    return false;
  }

  struct termios raw = saved_->orig;
  raw.c_iflag &= static_cast<tcflag_t>(~(BRKINT | ICRNL | INPCK | ISTRIP | IXON));
  raw.c_oflag &= static_cast<tcflag_t>(~(OPOST));
  raw.c_cflag |= static_cast<tcflag_t>(CS8);
  raw.c_lflag &= static_cast<tcflag_t>(~(ECHO | ICANON | IEXTEN | ISIG));
  raw.c_cc[VMIN] = 0;
  raw.c_cc[VTIME] = 0;

  if (::tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) != 0) {
    return false;
  }

  struct sigaction sa{};
  sa.sa_handler = handle_sigwinch;
  sigemptyset(&sa.sa_mask);
  ::sigaction(SIGWINCH, &sa, nullptr);

  active_ = true;
  // Enter alternate screen, hide cursor, enable SGR mouse & bracketed paste
  write_raw("\x1b[?1049h\x1b[?25l\x1b[?1000h\x1b[?1006h\x1b[?2004h\x1b[2J\x1b[H");
  return true;
}

void Terminal::leave() {
  if (!active_) return;
  active_ = false;
  write_raw("\x1b[?2004l\x1b[?1006l\x1b[?1000l\x1b[?25h\x1b[0m\x1b[?1049l");
  if (saved_) {
    ::tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved_->orig);
  }
}

TermSize Terminal::size() const {
  struct winsize ws{};
  if (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
    return {static_cast<int>(ws.ws_col), static_cast<int>(ws.ws_row)};
  }
  return {120, 36};
}

void Terminal::write_raw(const std::string& data) const {
  if (!data.empty()) {
    write_all_fd(STDOUT_FILENO, data.data(), data.size());
  }
}

bool Terminal::read_more(int timeout_ms) {
  struct pollfd pfd{STDIN_FILENO, POLLIN, 0};
  int pr = ::poll(&pfd, 1, timeout_ms);
  if (pr <= 0) return false;
  char tmp[512];
  ssize_t r = ::read(STDIN_FILENO, tmp, sizeof(tmp));
  if (r > 0) {
    buf_.append(tmp, static_cast<size_t>(r));
    return true;
  }
  return false;
}

InputEvent Terminal::poll_event(int timeout_ms) {
  if (g_sigwinch_flag) {
    g_sigwinch_flag = 0;
    return {Key::Resize, "", 0, 0, 0};
  }

  if (buf_.empty()) {
    read_more(timeout_ms);
  }
  if (g_sigwinch_flag) {
    g_sigwinch_flag = 0;
    return {Key::Resize, "", 0, 0, 0};
  }
  if (buf_.empty()) {
    return {Key::None, "", 0, 0, 0};
  }
  return parse_buffer();
}

InputEvent Terminal::parse_buffer() {
  if (buf_.empty()) return {};

  unsigned char c = static_cast<unsigned char>(buf_[0]);
  if (c == 0x1b) {
    if (buf_.size() == 1) {
      read_more(15);
    }
    if (buf_.size() == 1) {
      buf_.erase(0, 1);
      return {Key::Escape, "", 0, 0, 0};
    }

    if (buf_[1] == '[') {
      // SGR Mouse: \x1b[<b;x;yM or m
      if (buf_.size() >= 3 && buf_[2] == '<') {
        size_t end = buf_.find_first_of("Mm", 3);
        int tries = 0;
        while (end == std::string::npos && tries < 3 && read_more(10)) {
          end = buf_.find_first_of("Mm", 3);
          ++tries;
        }
        if (end != std::string::npos) {
          char kind = buf_[end];
          std::string params = buf_.substr(3, end - 3);
          buf_.erase(0, end + 1);
          int b = 0, mx = 0, my = 0;
          if (std::sscanf(params.c_str(), "%d;%d;%d", &b, &mx, &my) == 3) {
            if (b == 64) return {Key::MouseWheelUp, "", mx - 1, my - 1, b};
            if (b == 65) return {Key::MouseWheelDown, "", mx - 1, my - 1, b};
            if (kind == 'M' && (b & 3) == 0) {
              return {Key::MouseDown, "", mx - 1, my - 1, b};
            }
          }
          return {Key::None, "", 0, 0, 0};
        }
      }

      // Standard CSI sequence: read until final byte 0x40..0x7E
      size_t end = std::string::npos;
      for (size_t i = 2; i < buf_.size(); ++i) {
        unsigned char uc = static_cast<unsigned char>(buf_[i]);
        if (uc >= 0x40 && uc <= 0x7E) {
          end = i;
          break;
        }
      }
      if (end == std::string::npos && read_more(10)) {
        for (size_t i = 2; i < buf_.size(); ++i) {
          unsigned char uc = static_cast<unsigned char>(buf_[i]);
          if (uc >= 0x40 && uc <= 0x7E) {
            end = i;
            break;
          }
        }
      }
      if (end != std::string::npos) {
        std::string seq = buf_.substr(2, end - 1);  // includes final byte
        buf_.erase(0, end + 1);
        if (seq == "A") return {Key::Up, "", 0, 0, 0};
        if (seq == "B") return {Key::Down, "", 0, 0, 0};
        if (seq == "C") return {Key::Right, "", 0, 0, 0};
        if (seq == "D") return {Key::Left, "", 0, 0, 0};
        if (seq == "H") return {Key::Home, "", 0, 0, 0};
        if (seq == "F") return {Key::End, "", 0, 0, 0};
        if (seq == "Z") return {Key::BackTab, "", 0, 0, 0};
        if (seq == "1~" || seq == "7~") return {Key::Home, "", 0, 0, 0};
        if (seq == "4~" || seq == "8~") return {Key::End, "", 0, 0, 0};
        if (seq == "3~") return {Key::Delete, "", 0, 0, 0};
        if (seq == "5~") return {Key::PageUp, "", 0, 0, 0};
        if (seq == "6~") return {Key::PageDown, "", 0, 0, 0};
        if (seq == "200~") {
          // Bracketed paste: discard markers cleanly
          return {Key::None, "", 0, 0, 0};
        }
        if (seq == "201~") {
          return {Key::None, "", 0, 0, 0};
        }
        return {Key::None, "", 0, 0, 0};
      }
    } else if (buf_[1] == 'O' && buf_.size() >= 3) {
      char code = buf_[2];
      buf_.erase(0, 3);
      if (code == 'H') return {Key::Home, "", 0, 0, 0};
      if (code == 'F') return {Key::End, "", 0, 0, 0};
      if (code == 'A') return {Key::Up, "", 0, 0, 0};
      if (code == 'B') return {Key::Down, "", 0, 0, 0};
      if (code == 'C') return {Key::Right, "", 0, 0, 0};
      if (code == 'D') return {Key::Left, "", 0, 0, 0};
      return {Key::None, "", 0, 0, 0};
    }

    // Unknown Alt+<key>: consume ESC + char
    buf_.erase(0, 2);
    return {Key::None, "", 0, 0, 0};
  }

  buf_.erase(0, 1);
  if (c == '\r' || c == '\n') return {Key::Enter, "", 0, 0, 0};
  if (c == '\t') return {Key::Tab, "", 0, 0, 0};
  if (c == 127 || c == 8) return {Key::Backspace, "", 0, 0, 0};
  if (c == 3) return {Key::CtrlC, "", 0, 0, 0};
  if (c == 4) return {Key::CtrlD, "", 0, 0, 0};
  if (c == 11) return {Key::CtrlK, "", 0, 0, 0};
  if (c == 12) return {Key::CtrlL, "", 0, 0, 0};
  if (c == 18) return {Key::CtrlR, "", 0, 0, 0};
  if (c == 19) return {Key::CtrlS, "", 0, 0, 0};
  if (c == 21) return {Key::CtrlU, "", 0, 0, 0};
  if (c < 0x20) return {Key::None, "", 0, 0, 0};

  // Multi-byte UTF-8 sequence
  size_t extra = 0;
  if ((c & 0xE0) == 0xC0) extra = 1;
  else if ((c & 0xF0) == 0xE0) extra = 2;
  else if ((c & 0xF8) == 0xF0) extra = 3;

  std::string ch(1, static_cast<char>(c));
  while (ch.size() <= extra) {
    if (buf_.empty() && !read_more(5)) break;
    if (buf_.empty()) break;
    ch.push_back(buf_[0]);
    buf_.erase(0, 1);
  }
  return {Key::Char, std::move(ch), 0, 0, 0};
}

}  // namespace gitcraft::tui
