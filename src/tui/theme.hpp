#pragma once

#include "core/syntax.hpp"

#include <cstdint>

namespace gitcraft::tui {

struct Color {
  enum class Kind : uint8_t { Default, Rgb, Index256 };
  Kind kind = Kind::Default;
  uint8_t r = 0;
  uint8_t g = 0;
  uint8_t b = 0;
  uint8_t idx = 0;

  static constexpr Color def() { return Color{Kind::Default, 0, 0, 0, 0}; }
  static constexpr Color rgb(uint8_t r_, uint8_t g_, uint8_t b_) {
    return Color{Kind::Rgb, r_, g_, b_, 0};
  }
  static constexpr Color ansi(uint8_t i) { return Color{Kind::Index256, 0, 0, 0, i}; }

  bool operator==(const Color& o) const {
    return kind == o.kind && r == o.r && g == o.g && b == o.b && idx == o.idx;
  }
  bool operator!=(const Color& o) const { return !(*this == o); }
};

namespace Style {
constexpr uint8_t None = 0;
constexpr uint8_t Bold = 1 << 0;
constexpr uint8_t Dim = 1 << 1;
constexpr uint8_t Italic = 1 << 2;
constexpr uint8_t Underline = 1 << 3;
constexpr uint8_t Reverse = 1 << 4;
}  // namespace Style

struct Theme {
  Color bg = Color::rgb(13, 17, 23);
  Color bg_panel = Color::rgb(19, 24, 33);
  Color bg_select = Color::rgb(33, 47, 72);
  Color bg_header = Color::rgb(22, 28, 39);
  Color fg = Color::rgb(230, 237, 243);
  Color fg_muted = Color::rgb(139, 148, 158);
  Color border = Color::rgb(48, 54, 61);
  Color border_focus = Color::rgb(88, 166, 255);
  Color accent = Color::rgb(88, 166, 255);
  Color accent_alt = Color::rgb(188, 140, 255);
  Color green = Color::rgb(63, 185, 80);
  Color red = Color::rgb(248, 81, 73);
  Color yellow = Color::rgb(210, 153, 34);
  Color cyan = Color::rgb(57, 197, 207);
  Color orange = Color::rgb(240, 136, 62);

  Color diff_add_bg = Color::rgb(18, 43, 28);
  Color diff_add_word_bg = Color::rgb(35, 92, 52);
  Color diff_del_bg = Color::rgb(53, 22, 26);
  Color diff_del_word_bg = Color::rgb(112, 38, 43);
  Color diff_move_bg = Color::rgb(22, 42, 66);
  Color hunk_header_bg = Color::rgb(26, 36, 52);

  Color syntax_color(TokenKind tk) const;
  Color graph_lane_color(int lane_color_idx) const;
};

const Theme& default_theme();

}  // namespace gitcraft::tui
