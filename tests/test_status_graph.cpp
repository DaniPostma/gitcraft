#include "test_framework.hpp"
#include "core/git_graph.hpp"
#include "core/git_status.hpp"

namespace {
using namespace gitcraft;
using namespace gitcraft::test;

GC_TEST(status_graph, porcelain_v2_all_states) {
  TempGitRepo tr;
  tr.commit_file("tracked.txt", "one\n", "init");
  tr.commit_file("to rename.txt", "rename me\n", "add rename file");

  // Staged modification
  tr.write_file("tracked.txt", "two\n");
  GC_ASSERT(tr.run_git({"add", "tracked.txt"}).ok());
  // Also unstaged modification on top
  tr.write_file("tracked.txt", "three\n");
  // Staged rename
  GC_ASSERT(tr.run_git({"mv", "to rename.txt", "renamed file.txt"}).ok());
  // Untracked file with spaces
  tr.write_file("new file.txt", "hello\n");

  auto r = tr.repo();
  auto st = get_status(r);
  GC_ASSERT_EQ(st.branch, "main");
  GC_ASSERT_EQ(st.staged_count, 2);
  GC_ASSERT_EQ(st.unstaged_count, 1);
  GC_ASSERT_EQ(st.untracked_count, 1);

  bool saw_renamed = false;
  bool saw_untracked = false;
  for (const auto& f : st.files) {
    if (f.path == "renamed file.txt") {
      saw_renamed = f.is_renamed && f.orig_path == "to rename.txt";
    }
    if (f.path == "new file.txt") {
      saw_untracked = f.is_untracked;
    }
  }
  GC_ASSERT(saw_renamed);
  GC_ASSERT(saw_untracked);
}

GC_TEST(status_graph, commit_graph_lanes_and_badges) {
  TempGitRepo tr;
  tr.commit_file("a.txt", "1\n", "root commit");
  GC_ASSERT(tr.run_git({"checkout", "-b", "feat"}).ok());
  tr.commit_file("b.txt", "2\n", "feat commit");
  GC_ASSERT(tr.run_git({"checkout", "main"}).ok());
  tr.commit_file("c.txt", "3\n", "main commit");
  GC_ASSERT(tr.run_git({"merge", "--no-ff", "feat", "-m", "merge feat"}).ok());

  auto nodes = build_commit_graph(tr.repo(), 20);
  GC_ASSERT(nodes.size() >= 4);
  GC_ASSERT(nodes[0].is_head);
  GC_ASSERT(nodes[0].is_merge);
  GC_ASSERT(!nodes[0].graph_text.empty());
  GC_ASSERT(!nodes[0].refs.empty());
}

}  // namespace
