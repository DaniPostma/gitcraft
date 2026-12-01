#pragma once

#include "tui/term.hpp"
#include "tui/theme.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gitcraft::tui {

struct Cell {
  std::string glyph = " ";
  Color fg = Color::def();
  Color bg = Color::def();
  uint8_t style = Style::None;
  bool wide_continuation = false;

  bool operator==(const Cell& o) const {
    return glyph == o.glyph && fg == o.fg && bg == o.bg && style == o.style &&
           wide_continuation == o.wide_continuation;
  }
  bool operator!=(const Cell& o) const { return !(*this == o); }
};

struct Rect {
  int x = 0;
  int y = 0;
  int w = 0;
  int h = 0;
};

int utf8_display_width(std::string_view text);

class Canvas {
 public:
  Canvas(int w = 80, int h = 24);

  int width() const { return width_; }
  int height() const { return height_; }

  void resize(int w, int h);
  void invalidate_front();
  void clear(Color fg = Color::def(), Color bg = Color::def());

  void set_cell(int x, int y, std::string_view glyph, Color fg, Color bg, uint8_t style = Style::None);
  void fill_rect(Rect r, Color fg, Color bg, std::string_view fill_ch = " ");
  void draw_box(Rect r,
                std::string_view title,
                Color border_fg,
                Color bg,
                Color title_fg,
                bool focused = false);
  int draw_text(int x,
                int y,
                int max_w,
                std::string_view text,
                Color fg,
                Color bg,
                uint8_t style = Style::None);

  std::string render_diff(ColorCapability cap);

 private:
  int width_ = 0;
  int height_ = 0;
  std::vector<Cell> front_;
  std::vector<Cell> back_;
};

}  // namespace gitcraft::tui
