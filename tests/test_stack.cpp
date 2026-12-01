#include "test_framework.hpp"
#include "core/oplog.hpp"
#include "core/stack.hpp"

namespace {
using namespace gitcraft;
using namespace gitcraft::test;

GC_TEST(stack, cascade_restack_3_tiers_and_after_amend) {
  TempGitRepo tr;
  tr.commit_file("base.txt", "base v1\n", "main init");

  auto r = tr.repo();
  GC_ASSERT(stack::create_stacked_branch(r, "feat-db", "main").ok);
  tr.commit_file("db.txt", "db v1\n", "db layer");

  GC_ASSERT(stack::create_stacked_branch(r, "feat-api", "feat-db").ok);
  tr.commit_file("api.txt", "api v1\n", "api layer");

  GC_ASSERT(stack::create_stacked_branch(r, "feat-ui", "feat-api").ok);
  tr.commit_file("ui.txt", "ui v1\n", "ui layer");

  // Advance main
  GC_ASSERT(tr.run_git({"checkout", "main"}).ok());
  tr.commit_file("main_only.txt", "main v2\n", "main advance");

  auto rr = stack::restack(r, true);
  GC_ASSERT(rr.status == stack::RestackResult::Status::Clean);
  GC_ASSERT_EQ(rr.restacked_branches.size(), size_t(3));

  auto main_oid = r.resolve_ref("refs/heads/main").value();
  auto db_oid = r.resolve_ref("refs/heads/feat-db").value();
  auto api_oid = r.resolve_ref("refs/heads/feat-api").value();
  auto ui_oid = r.resolve_ref("refs/heads/feat-ui").value();

  GC_ASSERT(r.git({"merge-base", "--is-ancestor", main_oid, db_oid}).ok());
  GC_ASSERT(r.git({"merge-base", "--is-ancestor", db_oid, api_oid}).ok());
  GC_ASSERT(r.git({"merge-base", "--is-ancestor", api_oid, ui_oid}).ok());

  // Now amend feat-db and cascade restack again
  GC_ASSERT(tr.run_git({"checkout", "feat-db"}).ok());
  tr.write_file("db.txt", "db v1 amended\n");
  GC_ASSERT(tr.run_git({"add", "db.txt"}).ok());
  GC_ASSERT(tr.run_git({"commit", "--amend", "-m", "db layer amended"}).ok());

  auto rr2 = stack::restack(r, true);
  GC_ASSERT(rr2.status == stack::RestackResult::Status::Clean);

  db_oid = r.resolve_ref("refs/heads/feat-db").value();
  api_oid = r.resolve_ref("refs/heads/feat-api").value();
  ui_oid = r.resolve_ref("refs/heads/feat-ui").value();
  GC_ASSERT(r.git({"merge-base", "--is-ancestor", db_oid, api_oid}).ok());
  GC_ASSERT(r.git({"merge-base", "--is-ancestor", api_oid, ui_oid}).ok());
}

GC_TEST(stack, conflict_rollback_all_and_continue) {
  TempGitRepo tr;
  tr.commit_file("shared.txt", "line1\n", "main init");
  auto r = tr.repo();

  GC_ASSERT(stack::create_stacked_branch(r, "feat-1", "main").ok);
  tr.commit_file("f1.txt", "f1\n", "f1");

  GC_ASSERT(stack::create_stacked_branch(r, "feat-2", "feat-1").ok);
  tr.commit_file("shared.txt", "feat-2 edit\n", "feat-2 edit");

  GC_ASSERT(stack::create_stacked_branch(r, "feat-3", "feat-2").ok);
  tr.commit_file("f3.txt", "f3\n", "f3");

  // Conflicting edit on main
  GC_ASSERT(tr.run_git({"checkout", "main"}).ok());
  tr.commit_file("shared.txt", "main conflicting edit\n", "main conflict");

  auto pre_f1 = r.resolve_ref("refs/heads/feat-1").value();
  auto pre_f2 = r.resolve_ref("refs/heads/feat-2").value();
  auto pre_f3 = r.resolve_ref("refs/heads/feat-3").value();

  auto rr = stack::restack(r, true);
  GC_ASSERT(rr.status == stack::RestackResult::Status::Conflict);
  GC_ASSERT_EQ(rr.conflicted_branch, "feat-2");

  // Abort & verify ALL 3 branches snap back atomically via Op-Log
  auto ab = stack::restack_abort(r);
  GC_ASSERT(ab.status == stack::RestackResult::Status::Clean);
  GC_ASSERT_EQ(r.resolve_ref("refs/heads/feat-1").value(), pre_f1);
  GC_ASSERT_EQ(r.resolve_ref("refs/heads/feat-2").value(), pre_f2);
  GC_ASSERT_EQ(r.resolve_ref("refs/heads/feat-3").value(), pre_f3);

  // Re-run restack, resolve conflict, and continue
  auto rr2 = stack::restack(r, true);
  GC_ASSERT(rr2.status == stack::RestackResult::Status::Conflict);
  tr.write_file("shared.txt", "resolved merged line\n");
  GC_ASSERT(tr.run_git({"add", "shared.txt"}).ok());

  auto cont = stack::restack_continue(r);
  GC_ASSERT(cont.status == stack::RestackResult::Status::Clean);
  auto f1_now = r.resolve_ref("refs/heads/feat-1").value();
  auto f2_now = r.resolve_ref("refs/heads/feat-2").value();
  auto f3_now = r.resolve_ref("refs/heads/feat-3").value();
  GC_ASSERT(r.git({"merge-base", "--is-ancestor", f1_now, f2_now}).ok());
  GC_ASSERT(r.git({"merge-base", "--is-ancestor", f2_now, f3_now}).ok());
}

GC_TEST(stack, absorb_targeted_fixup_commit) {
  TempGitRepo tr;
  tr.commit_file("mod.txt", "a\nb\nc\nd\ne\nf\ng\nh\n", "init");
  auto r = tr.repo();

  GC_ASSERT(stack::create_stacked_branch(r, "feat-absorb", "main").ok);
  tr.commit_file("mod.txt", "a_first\nb\nc\nd\ne\nf\ng\nh\n", "first feature commit");
  std::string first_sha = r.resolve_ref("HEAD").value();
  tr.commit_file("other.txt", "other\n", "second feature commit");

  // Unstaged tweak to line 1 introduced in first_sha
  tr.write_file("mod.txt", "a_first_fixed\nb\nc\nd\ne\nf\ng\nh\n");

  auto ar = stack::absorb(r, false);
  GC_ASSERT(ar.ok);
  GC_ASSERT_EQ(ar.absorbed_hunks, 1);
  GC_ASSERT_EQ(ar.fixup_commits.size(), size_t(1));

  auto msg = r.git({"log", "-1", "--format=%s"});
  GC_ASSERT(msg.ok());
  GC_ASSERT(msg.stdout_str.find("fixup! first feature commit") != std::string::npos);
  (void)first_sha;
}

}  // namespace
