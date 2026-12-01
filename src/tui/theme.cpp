#include "tui/theme.hpp"

namespace gitcraft::tui {

Color Theme::syntax_color(TokenKind tk) const {
  switch (tk) {
    case TokenKind::Keyword: return Color::rgb(255, 123, 114);
    case TokenKind::Type: return Color::rgb(121, 192, 255);
    case TokenKind::String: return Color::rgb(165, 214, 255);
    case TokenKind::Comment: return Color::rgb(125, 133, 144);
    case TokenKind::Number: return Color::rgb(121, 192, 255);
    case TokenKind::Function: return Color::rgb(210, 168, 255);
    case TokenKind::Preprocessor: return Color::rgb(255, 166, 87);
    case TokenKind::Operator: return Color::rgb(210, 220, 230);
    case TokenKind::Normal:
    default: return fg;
  }
}

Color Theme::graph_lane_color(int idx) const {
  static const Color lanes[6] = {
      Color::rgb(88, 166, 255),
      Color::rgb(63, 185, 80),
      Color::rgb(210, 153, 34),
      Color::rgb(188, 140, 255),
      Color::rgb(57, 197, 207),
      Color::rgb(240, 136, 62),
  };
  int m = idx % 6;
  if (m < 0) m += 6;
  return lanes[m];
}

const Theme& default_theme() {
  static const Theme t{};
  return t;
}

}  // namespace gitcraft::tui
