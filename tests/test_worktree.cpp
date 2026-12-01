#include "test_framework.hpp"
#include "core/worktree.hpp"

#include <filesystem>

namespace {
using namespace gitcraft;
using namespace gitcraft::test;

GC_TEST(worktree, rules_add_radar_remove_and_prune) {
  TempGitRepo tr;
  tr.commit_file(".gitignore", ".env.local\ncache_dir/\n", "gitignore");
  tr.commit_file("shared.cpp", "int v = 1;\n", "init shared");
  tr.commit_file(".gitcraft.toml",
                 "[worktree]\n"
                 "copy = [\".env.local\", \"../escape\"]\n"
                 "symlink = [\"cache_dir\"]\n",
                 "add gitcraft config");

  tr.write_file(".env.local", "API_KEY=localdev\n");
  std::filesystem::create_directories(tr.path() / "cache_dir");
  tr.write_file("cache_dir/item.txt", "cached\n");

  auto r = tr.repo();
  auto rules = load_worktree_rules(r);
  GC_ASSERT_EQ(rules.copy_paths.size(), size_t(1));
  GC_ASSERT_EQ(rules.symlink_paths.size(), size_t(1));
  GC_ASSERT_EQ(rules.rejected_paths.size(), size_t(1));

  auto wt_path = tr.scratch() / "wt-agent1";
  auto add_res = add_worktree(r, "agent-1", wt_path.string(), true);
  GC_ASSERT(add_res.ok);
  GC_ASSERT(std::filesystem::exists(wt_path / ".env.local"));
  GC_ASSERT(std::filesystem::is_symlink(wt_path / "cache_dir"));

  // Both main and agent-1 modify shared.cpp dirty -> Critical overlap
  tr.write_file("shared.cpp", "int v = 2;\n");
  {
    std::ofstream ofs(wt_path / "shared.cpp", std::ios::trunc);
    ofs << "int v = 3;\n";
  }

  auto wts = list_worktrees(r);
  GC_ASSERT_EQ(wts.size(), size_t(2));

  auto radar = compute_overlap_radar(r, "main");
  GC_ASSERT_EQ(radar.size(), size_t(1));
  GC_ASSERT_EQ(radar[0].file_path, "shared.cpp");
  GC_ASSERT(radar[0].severity == OverlapSeverity::Critical);
  GC_ASSERT_EQ(radar[0].touches.size(), size_t(2));

  auto rem = remove_worktree(r, wt_path.string(), true);
  GC_ASSERT(rem.ok);
  auto pr = prune_worktrees(r);
  GC_ASSERT(pr.ok);
  GC_ASSERT_EQ(list_worktrees(r).size(), size_t(1));
}

}  // namespace
