#include "tui/canvas.hpp"

#include <algorithm>
#include <cstdio>

namespace gitcraft::tui {

namespace {

uint32_t decode_utf8(std::string_view s, size_t& pos) {
  unsigned char b0 = static_cast<unsigned char>(s[pos]);
  if (b0 < 0x80) {
    ++pos;
    return b0;
  }
  if ((b0 & 0xE0) == 0xC0 && pos + 1 < s.size()) {
    uint32_t cp = ((b0 & 0x1F) << 6) | (static_cast<unsigned char>(s[pos + 1]) & 0x3F);
    pos += 2;
    return cp;
  }
  if ((b0 & 0xF0) == 0xE0 && pos + 2 < s.size()) {
    uint32_t cp = ((b0 & 0x0F) << 12) |
                  ((static_cast<unsigned char>(s[pos + 1]) & 0x3F) << 6) |
                  (static_cast<unsigned char>(s[pos + 2]) & 0x3F);
    pos += 3;
    return cp;
  }
  if ((b0 & 0xF8) == 0xF0 && pos + 3 < s.size()) {
    uint32_t cp = ((b0 & 0x07) << 18) |
                  ((static_cast<unsigned char>(s[pos + 1]) & 0x3F) << 12) |
                  ((static_cast<unsigned char>(s[pos + 2]) & 0x3F) << 6) |
                  (static_cast<unsigned char>(s[pos + 3]) & 0x3F);
    pos += 4;
    return cp;
  }
  ++pos;
  return '?';
}

int codepoint_width(uint32_t cp) {
  if (cp == 0 || cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) return 0;
  // Combining marks
  if ((cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x200B && cp <= 0x200D) ||
      (cp >= 0xFE00 && cp <= 0xFE0F)) {
    return 0;
  }
  // CJK / fullwidth / emoji blocks
  if ((cp >= 0x1100 && cp <= 0x115F) || cp == 0x2329 || cp == 0x232A ||
      (cp >= 0x2E80 && cp <= 0xA4CF && cp != 0x303F) ||
      (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
      (cp >= 0xFE10 && cp <= 0xFE19) || (cp >= 0xFE30 && cp <= 0xFE6F) ||
      (cp >= 0xFF00 && cp <= 0xFF60) || (cp >= 0xFFE0 && cp <= 0xFFE6) ||
      (cp >= 0x1F300 && cp <= 0x1FAFF) || (cp >= 0x20000 && cp <= 0x3FFFD)) {
    return 2;
  }
  return 1;
}

uint8_t rgb_to_256(uint8_t r, uint8_t g, uint8_t b) {
  if (r == g && g == b) {
    if (r < 8) return 16;
    if (r > 248) return 231;
    return static_cast<uint8_t>(232 + ((r - 8) * 24) / 247);
  }
  int ri = (r * 5 + 127) / 255;
  int gi = (g * 5 + 127) / 255;
  int bi = (b * 5 + 127) / 255;
  return static_cast<uint8_t>(16 + 36 * ri + 6 * gi + bi);
}

void append_sgr(std::string& out,
                ColorCapability cap,
                Color fg,
                Color bg,
                uint8_t style) {
  out += "\x1b[0";
  if (cap != ColorCapability::None) {
    if (style & Style::Bold) out += ";1";
    if (style & Style::Dim) out += ";2";
    if (style & Style::Italic) out += ";3";
    if (style & Style::Underline) out += ";4";
    if (style & Style::Reverse) out += ";7";

    auto emit_color = [&](const Color& c, bool is_fg) {
      if (c.kind == Color::Kind::Default) return;
      if (c.kind == Color::Kind::Rgb) {
        if (cap == ColorCapability::TrueColor) {
          char buf[32];
          std::snprintf(buf, sizeof(buf), ";%d;2;%u;%u;%u", is_fg ? 38 : 48, c.r, c.g, c.b);
          out += buf;
        } else {
          char buf[24];
          std::snprintf(buf, sizeof(buf), ";%d;5;%u", is_fg ? 38 : 48, rgb_to_256(c.r, c.g, c.b));
          out += buf;
        }
      } else if (c.kind == Color::Kind::Index256) {
        char buf[24];
        std::snprintf(buf, sizeof(buf), ";%d;5;%u", is_fg ? 38 : 48, c.idx);
        out += buf;
      }
    };
    emit_color(fg, true);
    emit_color(bg, false);
  } else if (style & Style::Reverse) {
    out += ";7";
  } else if (style & Style::Bold) {
    out += ";1";
  }
  out.push_back('m');
}

}  // namespace

int utf8_display_width(std::string_view text) {
  int w = 0;
  size_t pos = 0;
  while (pos < text.size()) {
    uint32_t cp = decode_utf8(text, pos);
    w += codepoint_width(cp);
  }
  return w;
}

Canvas::Canvas(int w, int h) {
  resize(w, h);
}

void Canvas::resize(int w, int h) {
  width_ = std::max(1, w);
  height_ = std::max(1, h);
  size_t n = static_cast<size_t>(width_) * static_cast<size_t>(height_);
  back_.assign(n, Cell{});
  front_.assign(n, Cell{"\x01", Color::def(), Color::def(), 255, false});
}

void Canvas::invalidate_front() {
  for (auto& c : front_) {
    c.glyph = "\x01";
    c.style = 255;
  }
}

void Canvas::clear(Color fg, Color bg) {
  for (auto& c : back_) {
    c.glyph = " ";
    c.fg = fg;
    c.bg = bg;
    c.style = Style::None;
    c.wide_continuation = false;
  }
}

void Canvas::set_cell(int x, int y, std::string_view glyph, Color fg, Color bg, uint8_t style) {
  if (x < 0 || y < 0 || x >= width_ || y >= height_) return;
  auto& c = back_[static_cast<size_t>(y) * static_cast<size_t>(width_) + static_cast<size_t>(x)];
  c.glyph = glyph.empty() ? " " : std::string(glyph);
  c.fg = fg;
  c.bg = bg;
  c.style = style;
  c.wide_continuation = false;
}

void Canvas::fill_rect(Rect r, Color fg, Color bg, std::string_view fill_ch) {
  int x0 = std::max(0, r.x);
  int y0 = std::max(0, r.y);
  int x1 = std::min(width_, r.x + r.w);
  int y1 = std::min(height_, r.y + r.h);
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) {
      set_cell(x, y, fill_ch, fg, bg, Style::None);
    }
  }
}

void Canvas::draw_box(Rect r,
                      std::string_view title,
                      Color border_fg,
                      Color bg,
                      Color title_fg,
                      bool focused) {
  if (r.w < 2 || r.h < 2) return;
  fill_rect(r, title_fg, bg, " ");

  uint8_t bstyle = focused ? Style::Bold : Style::None;
  set_cell(r.x, r.y, "╭", border_fg, bg, bstyle);
  set_cell(r.x + r.w - 1, r.y, "╮", border_fg, bg, bstyle);
  set_cell(r.x, r.y + r.h - 1, "╰", border_fg, bg, bstyle);
  set_cell(r.x + r.w - 1, r.y + r.h - 1, "╯", border_fg, bg, bstyle);

  for (int x = r.x + 1; x < r.x + r.w - 1; ++x) {
    set_cell(x, r.y, "─", border_fg, bg, bstyle);
    set_cell(x, r.y + r.h - 1, "─", border_fg, bg, bstyle);
  }
  for (int y = r.y + 1; y < r.y + r.h - 1; ++y) {
    set_cell(r.x, y, "│", border_fg, bg, bstyle);
    set_cell(r.x + r.w - 1, y, "│", border_fg, bg, bstyle);
  }

  if (!title.empty() && r.w > 4) {
    std::string label = " " + std::string(title) + " ";
    draw_text(r.x + 2, r.y, r.w - 4, label, title_fg, bg, focused ? Style::Bold : Style::None);
  }
}

int Canvas::draw_text(int x,
                      int y,
                      int max_w,
                      std::string_view text,
                      Color fg,
                      Color bg,
                      uint8_t style) {
  if (y < 0 || y >= height_ || max_w <= 0) return 0;
  int col = x;
  int limit = std::min(width_, x + max_w);
  size_t pos = 0;

  while (pos < text.size() && col < limit) {
    size_t prev = pos;
    uint32_t cp = decode_utf8(text, pos);
    if (cp == '\t') {
      int spaces = std::min(4, limit - col);
      for (int s = 0; s < spaces; ++s) {
        if (col >= 0) set_cell(col, y, " ", fg, bg, style);
        ++col;
      }
      continue;
    }
    if (cp < 0x20 || cp == 0x7F) {
      continue;
    }
    int w = codepoint_width(cp);
    if (w == 0) continue;
    if (col + w > limit) break;

    if (col >= 0) {
      set_cell(col, y, text.substr(prev, pos - prev), fg, bg, style);
      if (w == 2 && col + 1 < limit) {
        auto& next = back_[static_cast<size_t>(y) * static_cast<size_t>(width_) +
                           static_cast<size_t>(col + 1)];
        next.glyph.clear();
        next.fg = fg;
        next.bg = bg;
        next.style = style;
        next.wide_continuation = true;
      }
    }
    col += w;
  }
  return col - x;
}

std::string Canvas::render_diff(ColorCapability cap) {
  std::string out;
  out.reserve(4096);

  int cur_x = -1;
  int cur_y = -1;
  Color cur_fg = Color::def();
  Color cur_bg = Color::def();
  uint8_t cur_style = 255;

  for (int y = 0; y < height_; ++y) {
    for (int x = 0; x < width_; ++x) {
      size_t idx = static_cast<size_t>(y) * static_cast<size_t>(width_) + static_cast<size_t>(x);
      const Cell& b = back_[idx];
      Cell& f = front_[idx];
      if (b == f) continue;
      f = b;
      if (b.wide_continuation) continue;

      if (cur_x != x || cur_y != y) {
        char pos_buf[32];
        std::snprintf(pos_buf, sizeof(pos_buf), "\x1b[%d;%dH", y + 1, x + 1);
        out += pos_buf;
      }
      if (b.fg != cur_fg || b.bg != cur_bg || b.style != cur_style) {
        append_sgr(out, cap, b.fg, b.bg, b.style);
        cur_fg = b.fg;
        cur_bg = b.bg;
        cur_style = b.style;
      }
      out += b.glyph;
      int w = utf8_display_width(b.glyph);
      cur_x = x + std::max(1, w);
      cur_y = y;
    }
  }
  if (!out.empty()) {
    out += "\x1b[0m";
  }
  return out;
}

}  // namespace gitcraft::tui
