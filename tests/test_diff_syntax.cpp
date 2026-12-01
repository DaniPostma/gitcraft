#include "test_framework.hpp"
#include "core/diff.hpp"
#include "core/syntax.hpp"

namespace {
using namespace gitcraft;
using namespace gitcraft::test;

GC_TEST(diff_syntax, word_diff_and_moved_block_detection) {
  TempGitRepo tr;
  tr.commit_file("src.cpp",
                 "int compute_value(int x) {\n"
                 "  int alpha = x + 1;\n"
                 "  int beta = alpha * 2;\n"
                 "  int gamma = beta + 7;\n"
                 "  return gamma;\n"
                 "}\n"
                 "int middle_a() { return 1; }\n"
                 "int middle_b() { return 2; }\n"
                 "int middle_c() { return 3; }\n"
                 "int middle_d() { return 4; }\n"
                 "int middle_e() { return 5; }\n"
                 "int middle_f() { return 6; }\n"
                 "int middle_g() { return 7; }\n"
                 "int middle_h() { return 8; }\n"
                 "int caller() {\n"
                 "  return compute_value(10);\n"
                 "}\n",
                 "init");

  tr.write_file("src.cpp",
                "int middle_a() { return 1; }\n"
                "int middle_b() { return 2; }\n"
                "int middle_c() { return 3; }\n"
                "int middle_d() { return 4; }\n"
                "int middle_e() { return 5; }\n"
                "int middle_f() { return 6; }\n"
                "int middle_g() { return 7; }\n"
                "int middle_h() { return 8; }\n"
                "int compute_value(int x) {\n"
                "  int alpha = x + 1;\n"
                "  int beta = alpha * 2;\n"
                "  int gamma = beta + 7;\n"
                "  return gamma;\n"
                "}\n"
                "int caller() {\n"
                "  return compute_value(42);\n"
                "}\n");

  auto diffs = get_working_diff(tr.repo(), false);
  GC_ASSERT_EQ(diffs.size(), size_t(1));

  bool saw_moved = false;
  bool saw_word_span = false;
  for (const auto& h : diffs[0].hunks) {
    for (const auto& l : h.lines) {
      if (l.moved.kind != MovedInfo::Kind::None) saw_moved = true;
      if (!l.word_spans.empty()) saw_word_span = true;
    }
  }
  GC_ASSERT(saw_moved);
  GC_ASSERT(saw_word_span);
}

GC_TEST(diff_syntax, hunk_and_line_staging_and_unstaging) {
  TempGitRepo tr;
  tr.commit_file("nums.txt", "1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n", "init");

  // Edit top and bottom -> 2 separate hunks
  tr.write_file("nums.txt", "1\n20\n3\n4\n5\n6\n7\n8\n9\n100\n");

  auto r = tr.repo();
  auto diffs = get_working_diff(r, false);
  GC_ASSERT_EQ(diffs.size(), size_t(1));
  GC_ASSERT_EQ(diffs[0].hunks.size(), size_t(2));

  // Stage only hunk 0
  auto mr = stage_hunk(r, diffs[0], 0);
  GC_ASSERT(mr.ok);

  auto staged = get_working_diff(r, true);
  GC_ASSERT_EQ(staged.size(), size_t(1));
  GC_ASSERT_EQ(staged[0].hunks.size(), size_t(1));
  GC_ASSERT_EQ(staged[0].hunks[0].new_start, 1);

  auto unstaged = get_working_diff(r, false);
  GC_ASSERT_EQ(unstaged.size(), size_t(1));
  GC_ASSERT_EQ(unstaged[0].hunks.size(), size_t(1));

  // Single-line unstage on hunk 0: unstage the "+20" line, keeping "-2" staged
  auto line_idx = size_t(-1);
  for (size_t i = 0; i < staged[0].hunks[0].lines.size(); ++i) {
    if (staged[0].hunks[0].lines[i].kind == DiffLine::Kind::Add) {
      line_idx = i;
      break;
    }
  }
  GC_ASSERT(line_idx != size_t(-1));
  auto umr = unstage_line(r, staged[0], 0, line_idx);
  GC_ASSERT(umr.ok);

  auto show_idx = r.git({"show", ":nums.txt"});
  GC_ASSERT(show_idx.ok());
  GC_ASSERT(show_idx.stdout_str.find("20") == std::string::npos);
  GC_ASSERT(show_idx.stdout_str.find("\n2\n") == std::string::npos);
}

GC_TEST(diff_syntax, syntax_highlighter_languages) {
  GC_ASSERT(detect_language("foo.cpp") == Language::Cpp);
  GC_ASSERT(detect_language("lib.rs") == Language::Rust);
  GC_ASSERT(detect_language("app.py") == Language::Python);
  GC_ASSERT(detect_language("CMakeLists.txt") == Language::CMake);

  HighlightState hs;
  auto spans = highlight_line(Language::Cpp, "return \"hello\"; // note", hs);
  GC_ASSERT(spans.size() >= 3);
  GC_ASSERT(spans[0].kind == TokenKind::Keyword);
  GC_ASSERT(spans[1].kind == TokenKind::String);
  GC_ASSERT(spans[2].kind == TokenKind::Comment);
}

}  // namespace
