#include "test_framework.hpp"

namespace {
using namespace gitcraft;
using namespace gitcraft::test;

GC_TEST(process_repo, argv_shell_injection_safety) {
  TempGitRepo tr;
  std::string tricky = "file with spaces & $(echo pwn); 'quotes'.txt";
  tr.commit_file(tricky, "safe content\n", "add tricky filename");
  auto r = tr.repo();
  auto res = r.git({"ls-files", "--", tricky});
  GC_ASSERT(res.ok());
  GC_ASSERT(res.stdout_str.find(tricky) != std::string::npos);
}

GC_TEST(process_repo, discover_from_subdir_and_op_state) {
  TempGitRepo tr;
  tr.commit_file("a/b/c.txt", "v1\n", "init");
  auto sub = tr.path() / "a" / "b";
  auto r = Repo::discover(sub);
  GC_ASSERT(r.has_value());
  GC_ASSERT_EQ(std::filesystem::weakly_canonical(r->worktree_root),
               std::filesystem::weakly_canonical(tr.path()));
  GC_ASSERT(r->op_state() == RepoOpState::None);

  // Simulate merge conflict state
  GC_ASSERT(tr.run_git({"checkout", "-b", "side"}).ok());
  tr.commit_file("a/b/c.txt", "side\n", "side edit");
  GC_ASSERT(tr.run_git({"checkout", "main"}).ok());
  tr.commit_file("a/b/c.txt", "main\n", "main edit");
  auto m = tr.run_git({"merge", "side"});
  GC_ASSERT(!m.ok());
  GC_ASSERT(r->op_state() == RepoOpState::Merge);
}

}  // namespace
