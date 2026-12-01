#include "test_framework.hpp"
#include "core/git_status.hpp"
#include "core/oplog.hpp"

#include <filesystem>

namespace {
using namespace gitcraft;
using namespace gitcraft::test;

GC_TEST(oplog, full_three_layer_restore_and_gitignore_preservation) {
  TempGitRepo tr;
  tr.commit_file(".gitignore", "ignored.secret\n", "add gitignore");
  tr.commit_file("app.txt", "base\n", "base commit");
  tr.write_file("ignored.secret", "keep-me-untouched\n");

  // Create a feature branch + staged change + dirty tracked edit + untracked file
  GC_ASSERT(tr.run_git({"checkout", "-b", "feat"}).ok());
  tr.commit_file("feat.txt", "feat v1\n", "feat commit");
  tr.write_file("app.txt", "staged line\n");
  GC_ASSERT(tr.run_git({"add", "app.txt"}).ok());
  tr.write_file("app.txt", "staged line\nunstaged line\n");
  tr.write_file("scratch.txt", "untracked important notes\n");

  auto r = tr.repo();
  auto snap = oplog::snapshot(r, "test", "rich state");
  GC_ASSERT(snap.has_value());

  // Nuke everything: reset --hard, switch to main, delete feat, create junk file
  GC_ASSERT(tr.run_git({"reset", "--hard", "HEAD"}).ok());
  GC_ASSERT(tr.run_git({"clean", "-fd"}).ok());
  GC_ASSERT(tr.run_git({"checkout", "main"}).ok());
  GC_ASSERT(tr.run_git({"branch", "-D", "feat"}).ok());
  tr.write_file("junk_after.txt", "should disappear on restore\n");

  auto rr = oplog::undo_latest(r);
  GC_ASSERT(rr.ok);
  GC_ASSERT_EQ(rr.restored_op_id, snap->id);

  // Verify branch, HEAD, index, worktree, untracked, junk removal, and gitignore preservation
  auto hi = r.head_info();
  GC_ASSERT_EQ(hi.branch, "feat");
  GC_ASSERT(r.resolve_ref("refs/heads/feat").has_value());
  GC_ASSERT_EQ(tr.read_file("app.txt"), "staged line\nunstaged line\n");
  GC_ASSERT_EQ(tr.read_file("scratch.txt"), "untracked important notes\n");
  GC_ASSERT_EQ(tr.read_file("ignored.secret"), "keep-me-untouched\n");
  GC_ASSERT(!std::filesystem::exists(tr.path() / "junk_after.txt"));

  auto idx_show = r.git({"show", ":app.txt"});
  GC_ASSERT(idx_show.ok());
  GC_ASSERT_EQ(idx_show.stdout_str, "staged line\n");
}

GC_TEST(oplog, multi_step_undo_redo_diff_and_gc) {
  TempGitRepo tr;
  tr.commit_file("f.txt", "v1\n", "v1");
  auto r = tr.repo();

  tr.write_file("f.txt", "v1\n");
  auto op1 = oplog::snapshot(r, "step1", "state v1");
  GC_ASSERT(op1.has_value());

  tr.commit_file("f.txt", "v2\n", "v2");
  auto op2 = oplog::snapshot(r, "step2", "state v2");
  GC_ASSERT(op2.has_value());

  tr.commit_file("f.txt", "v3\n", "v3");

  auto diff = oplog::diff_op_to_current(r, op1->id);
  GC_ASSERT(diff.has_value());
  GC_ASSERT(!diff->file_diffs.empty());

  // 1st undo -> state v2
  auto u1 = oplog::undo_latest(r);
  GC_ASSERT(u1.ok);
  GC_ASSERT_EQ(tr.read_file("f.txt"), "v2\n");

  // 2nd undo -> walks past op2 to op1 (state v1)
  auto u2 = oplog::undo_latest(r);
  GC_ASSERT(u2.ok);
  GC_ASSERT_EQ(tr.read_file("f.txt"), "v1\n");

  // Redo by restoring pre_restore_op_id from u2 -> back to v2
  auto redo = oplog::restore(r, u2.pre_restore_op_id, true);
  GC_ASSERT(redo.ok);
  GC_ASSERT_EQ(tr.read_file("f.txt"), "v2\n");

  // GC keeping only 2 newest entries
  int pruned = oplog::gc(r, 2, 0);
  GC_ASSERT(pruned >= 1);
  GC_ASSERT_EQ(oplog::list_ops(r, 100).size(), size_t(2));
}

}  // namespace
