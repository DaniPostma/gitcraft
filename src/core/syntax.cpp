#include "core/syntax.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <unordered_set>

namespace gitcraft {

namespace {

std::string to_lower_copy(std::string_view s) {
  std::string out(s);
  for (char& c : out) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return out;
}

bool is_ident_start(char c) {
  unsigned char uc = static_cast<unsigned char>(c);
  return std::isalpha(uc) || c == '_';
}

bool is_ident_char(char c) {
  unsigned char uc = static_cast<unsigned char>(c);
  return std::isalnum(uc) || c == '_';
}

const std::unordered_set<std::string_view>& keywords_for(Language lang) {
  static const std::unordered_set<std::string_view> empty;
  static const std::unordered_set<std::string_view> cpp = {
      "alignas", "alignof", "and", "auto", "break", "case", "catch", "class", "const",
      "consteval", "constexpr", "constinit", "continue", "co_await", "co_return",
      "co_yield", "decltype", "default", "delete", "do", "else", "enum", "explicit",
      "export", "extern", "false", "for", "friend", "goto", "if", "inline", "mutable",
      "namespace", "new", "noexcept", "nullptr", "operator", "or", "private", "protected",
      "public", "return", "sizeof", "static", "static_assert", "static_cast", "struct",
      "switch", "template", "this", "throw", "true", "try", "typedef", "typename",
      "union", "using", "virtual", "volatile", "while", "override", "final",
  };
  static const std::unordered_set<std::string_view> rust = {
      "as", "async", "await", "break", "const", "continue", "crate", "dyn", "else",
      "enum", "extern", "false", "fn", "for", "if", "impl", "in", "let", "loop",
      "match", "mod", "move", "mut", "pub", "ref", "return", "self", "Self", "static",
      "struct", "super", "trait", "true", "type", "unsafe", "use", "where", "while",
  };
  static const std::unordered_set<std::string_view> py = {
      "and", "as", "assert", "async", "await", "break", "class", "continue", "def",
      "del", "elif", "else", "except", "False", "finally", "for", "from", "global",
      "if", "import", "in", "is", "lambda", "None", "nonlocal", "not", "or", "pass",
      "raise", "return", "True", "try", "while", "with", "yield", "match", "case",
  };
  static const std::unordered_set<std::string_view> js = {
      "async", "await", "break", "case", "catch", "class", "const", "continue",
      "default", "delete", "do", "else", "export", "extends", "false", "finally",
      "for", "from", "function", "if", "implements", "import", "in", "instanceof",
      "interface", "let", "new", "null", "of", "private", "protected", "public",
      "readonly", "return", "static", "super", "switch", "this", "throw", "true",
      "try", "type", "typeof", "undefined", "var", "void", "while", "yield", "as",
  };
  static const std::unordered_set<std::string_view> golang = {
      "break", "case", "chan", "const", "continue", "default", "defer", "else",
      "fallthrough", "false", "for", "func", "go", "goto", "if", "import",
      "interface", "map", "nil", "package", "range", "return", "select", "struct",
      "switch", "true", "type", "var",
  };
  static const std::unordered_set<std::string_view> shell = {
      "if", "then", "else", "elif", "fi", "for", "while", "until", "do", "done",
      "case", "esac", "in", "function", "return", "exit", "export", "local", "set",
      "unset", "true", "false",
  };
  static const std::unordered_set<std::string_view> cmake = {
      "cmake_minimum_required", "project", "set", "option", "add_library",
      "add_executable", "target_link_libraries", "target_include_directories",
      "target_compile_options", "target_compile_definitions", "if", "else", "elseif",
      "endif", "foreach", "endforeach", "function", "endfunction", "find_package",
      "enable_testing", "add_test", "install",
  };
  static const std::unordered_set<std::string_view> sql = {
      "SELECT", "FROM", "WHERE", "INSERT", "INTO", "VALUES", "UPDATE", "SET",
      "DELETE", "CREATE", "TABLE", "ALTER", "DROP", "JOIN", "LEFT", "RIGHT",
      "INNER", "ON", "GROUP", "BY", "ORDER", "LIMIT", "AND", "OR", "NOT", "NULL",
      "select", "from", "where", "insert", "into", "values", "update", "set",
      "delete", "create", "table", "alter", "drop", "join", "left", "right",
      "inner", "on", "group", "by", "order", "limit", "and", "or", "not", "null",
  };

  switch (lang) {
    case Language::Cpp: return cpp;
    case Language::Rust: return rust;
    case Language::Python: return py;
    case Language::JsTs: return js;
    case Language::Go: return golang;
    case Language::Shell: return shell;
    case Language::CMake: return cmake;
    case Language::Sql: return sql;
    case Language::Json:
    case Language::Yaml:
    case Language::Toml: {
      static const std::unordered_set<std::string_view> cfg = {"true", "false", "null"};
      return cfg;
    }
    default: return empty;
  }
}

const std::unordered_set<std::string_view>& types_for(Language lang) {
  static const std::unordered_set<std::string_view> empty;
  static const std::unordered_set<std::string_view> cpp = {
      "bool", "char", "double", "float", "int", "long", "short", "signed", "unsigned",
      "void", "size_t", "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t",
      "uint16_t", "uint32_t", "uint64_t", "string", "string_view", "vector", "map",
      "optional", "variant", "std", "path",
  };
  static const std::unordered_set<std::string_view> rust = {
      "bool", "char", "str", "String", "Vec", "Option", "Result", "Box", "Rc", "Arc",
      "i8", "i16", "i32", "i64", "isize", "u8", "u16", "u32", "u64", "usize", "f32", "f64",
  };
  static const std::unordered_set<std::string_view> js = {
      "string", "number", "boolean", "any", "unknown", "never", "object", "Promise",
      "Array", "Record", "Map", "Set",
  };
  static const std::unordered_set<std::string_view> golang = {
      "bool", "byte", "error", "float32", "float64", "int", "int8", "int16", "int32",
      "int64", "rune", "string", "uint", "uint8", "uint16", "uint32", "uint64", "uintptr",
  };

  switch (lang) {
    case Language::Cpp: return cpp;
    case Language::Rust: return rust;
    case Language::JsTs: return js;
    case Language::Go: return golang;
    default: return empty;
  }
}

bool uses_c_comments(Language lang) {
  return lang == Language::Cpp || lang == Language::Rust || lang == Language::JsTs ||
         lang == Language::Go || lang == Language::HtmlCss;
}

bool uses_hash_comments(Language lang) {
  return lang == Language::Python || lang == Language::Shell || lang == Language::Yaml ||
         lang == Language::Toml || lang == Language::CMake;
}

}  // namespace

Language detect_language(std::string_view path) {
  std::filesystem::path p(path);
  std::string fname = to_lower_copy(p.filename().string());
  if (fname == "cmakelists.txt") return Language::CMake;
  if (fname == "makefile" || fname == "dockerfile") return Language::Shell;

  std::string ext = to_lower_copy(p.extension().string());
  if (ext == ".c" || ext == ".cc" || ext == ".cpp" || ext == ".cxx" ||
      ext == ".h" || ext == ".hh" || ext == ".hpp" || ext == ".hxx") {
    return Language::Cpp;
  }
  if (ext == ".rs") return Language::Rust;
  if (ext == ".py" || ext == ".pyi") return Language::Python;
  if (ext == ".js" || ext == ".mjs" || ext == ".cjs" || ext == ".jsx" ||
      ext == ".ts" || ext == ".tsx") {
    return Language::JsTs;
  }
  if (ext == ".go") return Language::Go;
  if (ext == ".sh" || ext == ".bash" || ext == ".zsh" || ext == ".fish") return Language::Shell;
  if (ext == ".json" || ext == ".jsonl") return Language::Json;
  if (ext == ".yml" || ext == ".yaml") return Language::Yaml;
  if (ext == ".toml") return Language::Toml;
  if (ext == ".cmake") return Language::CMake;
  if (ext == ".md" || ext == ".markdown") return Language::Markdown;
  if (ext == ".sql") return Language::Sql;
  if (ext == ".html" || ext == ".htm" || ext == ".css" || ext == ".scss" || ext == ".xml" || ext == ".svg") {
    return Language::HtmlCss;
  }
  return Language::Plain;
}

std::vector<SyntaxSpan> highlight_line(Language lang,
                                       std::string_view line,
                                       HighlightState& state) {
  std::vector<SyntaxSpan> spans;
  if (line.empty() || lang == Language::Plain) return spans;

  const auto& kws = keywords_for(lang);
  const auto& types = types_for(lang);
  size_t i = 0;

  if (state.in_block_comment) {
    size_t end = line.find("*/");
    if (end == std::string_view::npos) {
      spans.push_back({0, line.size(), TokenKind::Comment});
      return spans;
    }
    spans.push_back({0, end + 2, TokenKind::Comment});
    state.in_block_comment = false;
    i = end + 2;
  }

  // Preprocessor in C/C++
  if (lang == Language::Cpp && i == 0) {
    size_t ws = 0;
    while (ws < line.size() && (line[ws] == ' ' || line[ws] == '\t')) ++ws;
    if (ws < line.size() && line[ws] == '#') {
      spans.push_back({ws, line.size() - ws, TokenKind::Preprocessor});
      return spans;
    }
  }

  // Markdown heading
  if (lang == Language::Markdown) {
    if (!line.empty() && line[0] == '#') {
      spans.push_back({0, line.size(), TokenKind::Keyword});
      return spans;
    }
  }

  while (i < line.size()) {
    char c = line[i];

    // Comments
    if (uses_c_comments(lang) && i + 1 < line.size()) {
      if (c == '/' && line[i + 1] == '/' && lang != Language::HtmlCss) {
        spans.push_back({i, line.size() - i, TokenKind::Comment});
        return spans;
      }
      if (c == '/' && line[i + 1] == '*') {
        size_t end = line.find("*/", i + 2);
        if (end == std::string_view::npos) {
          spans.push_back({i, line.size() - i, TokenKind::Comment});
          state.in_block_comment = true;
          return spans;
        }
        spans.push_back({i, end + 2 - i, TokenKind::Comment});
        i = end + 2;
        continue;
      }
    }
    if (uses_hash_comments(lang) && c == '#') {
      spans.push_back({i, line.size() - i, TokenKind::Comment});
      return spans;
    }
    if (lang == Language::Sql && i + 1 < line.size() && c == '-' && line[i + 1] == '-') {
      spans.push_back({i, line.size() - i, TokenKind::Comment});
      return spans;
    }

    // Strings
    if (c == '"' || c == '\'' || (lang == Language::JsTs && c == '`')) {
      char quote = c;
      size_t start = i++;
      while (i < line.size()) {
        if (line[i] == '\\' && i + 1 < line.size()) {
          i += 2;
          continue;
        }
        if (line[i] == quote) {
          ++i;
          break;
        }
        ++i;
      }
      spans.push_back({start, i - start, TokenKind::String});
      continue;
    }

    // Numbers
    if (std::isdigit(static_cast<unsigned char>(c))) {
      size_t start = i++;
      while (i < line.size() &&
             (std::isalnum(static_cast<unsigned char>(line[i])) || line[i] == '.' || line[i] == '_')) {
        ++i;
      }
      spans.push_back({start, i - start, TokenKind::Number});
      continue;
    }

    // Identifiers / keywords / functions
    if (is_ident_start(c)) {
      size_t start = i++;
      while (i < line.size() && is_ident_char(line[i])) ++i;
      std::string_view word = line.substr(start, i - start);
      if (kws.count(word)) {
        spans.push_back({start, i - start, TokenKind::Keyword});
      } else if (types.count(word)) {
        spans.push_back({start, i - start, TokenKind::Type});
      } else if (i < line.size() && line[i] == '(') {
        spans.push_back({start, i - start, TokenKind::Function});
      } else if (lang == Language::Toml && i < line.size() && line[i] == '=') {
        spans.push_back({start, i - start, TokenKind::Type});
      }
      continue;
    }

    // Operators / brackets
    if (std::string_view("+-*/%=<>!&|^~?:").find(c) != std::string_view::npos) {
      spans.push_back({i, 1, TokenKind::Operator});
    }
    ++i;
  }

  return spans;
}

}  // namespace gitcraft
