#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace gitcraft {

enum class Language {
  Plain,
  Cpp,
  Rust,
  Python,
  JsTs,
  Go,
  Shell,
  Json,
  Yaml,
  Toml,
  CMake,
  Markdown,
  Sql,
  HtmlCss,
};

enum class TokenKind {
  Normal,
  Keyword,
  Type,
  String,
  Comment,
  Number,
  Function,
  Preprocessor,
  Operator,
};

struct SyntaxSpan {
  size_t start = 0;
  size_t len = 0;
  TokenKind kind = TokenKind::Normal;
};

struct HighlightState {
  bool in_block_comment = false;
};

Language detect_language(std::string_view path);
std::vector<SyntaxSpan> highlight_line(Language lang,
                                       std::string_view line,
                                       HighlightState& state);

}  // namespace gitcraft
