#include "test_framework.hpp"
#include "core/git_status.hpp"
#include "core/merge3.hpp"

namespace {
using namespace gitcraft;
using namespace gitcraft::test;

GC_TEST(merge3, parse_enrich_stage1_and_resolve) {
  TempGitRepo tr;
  tr.commit_file("conf.txt", "header\noriginal\nfooter\n", "base");

  GC_ASSERT(tr.run_git({"checkout", "-b", "branch-b"}).ok());
  tr.commit_file("conf.txt", "header\ntheirs_line\nfooter\n", "theirs");

  GC_ASSERT(tr.run_git({"checkout", "main"}).ok());
  tr.commit_file("conf.txt", "header\nours_line\nfooter\n", "ours");

  auto m = tr.run_git({"merge", "branch-b"});
  GC_ASSERT(!m.ok());

  auto r = tr.repo();
  auto doc = parse_conflict_file(r, "conf.txt");
  GC_ASSERT(doc.has_value());
  GC_ASSERT_EQ(doc->conflict_count(), size_t(1));
  GC_ASSERT_EQ(doc->unresolved_count(), size_t(1));

  // Verify stage :1: base enrichment worked even without diff3 markers
  bool has_base = false;
  for (const auto& seg : doc->segments) {
    if (seg.is_conflict) {
      GC_ASSERT(!seg.conflict.ours_lines.empty());
      GC_ASSERT(!seg.conflict.theirs_lines.empty());
      if (!seg.conflict.base_lines.empty() && seg.conflict.base_lines[0] == "original") {
        has_base = true;
      }
    }
  }
  GC_ASSERT(has_base);

  doc->resolve(0, ConflictResolution::BothOursFirst);
  GC_ASSERT_EQ(doc->unresolved_count(), size_t(0));

  auto save = save_and_stage_merge(r, *doc);
  GC_ASSERT(save.ok);
  GC_ASSERT_EQ(tr.read_file("conf.txt"), "header\nours_line\ntheirs_line\nfooter\n");

  auto st = get_status(r);
  GC_ASSERT_EQ(st.conflicted_count, 0);
  GC_ASSERT_EQ(st.staged_count, 1);
}

}  // namespace
