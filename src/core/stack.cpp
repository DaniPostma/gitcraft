#include "core/stack.hpp"
#include "core/diff.hpp"
#include "core/git_status.hpp"
#include "core/json.hpp"
#include "core/oplog.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <unistd.h>

namespace gitcraft::stack {

namespace fs = std::filesystem;

namespace {

std::string trim_nl(std::string s) {
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
  return s;
}

fs::path stack_json_path(const Repo& repo) {
  return repo.gitcraft_shared_dir() / "stack.json";
}

fs::path restack_state_path(const Repo& repo) {
  return repo.gitcraft_local_dir() / "restack_state.json";
}

bool is_ancestor(const Repo& repo, const std::string& anc, const std::string& desc) {
  if (anc.empty() || desc.empty()) return false;
  return repo.git({"merge-base", "--is-ancestor", anc, desc}).ok();
}

std::optional<std::string> merge_base(const Repo& repo,
                                      const std::string& a,
                                      const std::string& b) {
  auto res = repo.git({"merge-base", a, b});
  if (!res.ok()) return std::nullopt;
  std::string out = trim_nl(res.stdout_str);
  return out.empty() ? std::nullopt : std::optional<std::string>(out);
}

std::pair<int, int> ahead_behind(const Repo& repo,
                                 const std::string& base_ref,
                                 const std::string& branch_ref) {
  auto res = repo.git({"rev-list", "--left-right", "--count", base_ref + "..." + branch_ref});
  if (!res.ok()) return {0, 0};
  std::istringstream iss(res.stdout_str);
  int behind = 0, ahead = 0;
  iss >> behind >> ahead;
  return {ahead, behind};
}

bool would_create_cycle(const StackConfig& cfg,
                        const std::string& branch,
                        const std::string& parent) {
  if (branch == parent) return true;
  std::string cur = parent;
  std::set<std::string> seen;
  while (!cur.empty()) {
    if (cur == branch) return true;
    if (!seen.insert(cur).second) return true;
    auto it = cfg.parents.find(cur);
    if (it == cfg.parents.end()) break;
    cur = it->second;
  }
  return false;
}

struct RestackItem {
  std::string branch;
  std::string parent;
  std::string old_base;
};

struct RestackState {
  std::string original_branch;
  std::string pre_restack_op_id;
  bool had_autostash = false;
  std::vector<RestackItem> queue;
  std::vector<std::string> completed;
};

bool save_restack_state(const Repo& repo, const RestackState& st) {
  json::JsonObject obj;
  obj["original_branch"] = st.original_branch;
  obj["pre_restack_op_id"] = st.pre_restack_op_id;
  obj["had_autostash"] = st.had_autostash;

  json::JsonArray q;
  for (const auto& item : st.queue) {
    json::JsonObject io;
    io["branch"] = item.branch;
    io["parent"] = item.parent;
    io["old_base"] = item.old_base;
    q.emplace_back(std::move(io));
  }
  obj["queue"] = std::move(q);

  json::JsonArray comp;
  for (const auto& c : st.completed) comp.emplace_back(c);
  obj["completed"] = std::move(comp);

  fs::path p = restack_state_path(repo);
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream ofs(p, std::ios::trunc);
  if (!ofs) return false;
  ofs << json::dump(json::JsonValue(std::move(obj)), true) << "\n";
  return static_cast<bool>(ofs);
}

std::optional<RestackState> load_restack_state(const Repo& repo) {
  std::ifstream ifs(restack_state_path(repo));
  if (!ifs) return std::nullopt;
  std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
  auto v = json::parse(content);
  if (!v || !v->is_object()) return std::nullopt;

  RestackState st;
  st.original_branch = v->get_string("original_branch");
  st.pre_restack_op_id = v->get_string("pre_restack_op_id");
  st.had_autostash = v->get_bool("had_autostash");
  if (const auto* q = v->get("queue"); q && q->is_array()) {
    for (const auto& item : q->as_array()) {
      if (item.is_object()) {
        st.queue.push_back({
            item.get_string("branch"),
            item.get_string("parent"),
            item.get_string("old_base"),
        });
      }
    }
  }
  if (const auto* comp = v->get("completed"); comp && comp->is_array()) {
    for (const auto& c : comp->as_array()) {
      if (c.is_string()) st.completed.push_back(c.as_string());
    }
  }
  return st;
}

void clear_restack_state(const Repo& repo) {
  std::error_code ec;
  fs::remove(restack_state_path(repo), ec);
}

RestackResult run_restack_queue(const Repo& repo, RestackState& st) {
  RestackResult rr;
  rr.op_id = st.pre_restack_op_id;
  StackConfig cfg = load_stack(repo);

  while (!st.queue.empty()) {
    RestackItem item = st.queue.front();
    auto parent_oid = repo.resolve_ref("refs/heads/" + item.parent);
    auto branch_oid = repo.resolve_ref("refs/heads/" + item.branch);
    if (!parent_oid || !branch_oid) {
      st.queue.erase(st.queue.begin());
      continue;
    }

    if (*parent_oid == item.old_base && is_ancestor(repo, *parent_oid, *branch_oid)) {
      cfg.last_restacked_base[item.branch] = *parent_oid;
      st.completed.push_back(item.branch);
      st.queue.erase(st.queue.begin());
      continue;
    }

    std::string onto = *parent_oid;
    std::string upstream = item.old_base.empty() ? onto : item.old_base;
    ProcessOptions ropts;
    ropts.env = {{"GIT_EDITOR", "true"}};
    auto reb = repo.git({"rebase", "--onto", onto, upstream, item.branch}, ropts);
    if (!reb.ok()) {
      // Save remaining queue (with current item at front so continue knows what finished)
      save_restack_state(repo, st);
      save_stack(repo, cfg);
      rr.status = RestackResult::Status::Conflict;
      rr.conflicted_branch = item.branch;
      rr.restacked_branches = st.completed;
      auto status = get_status(repo);
      for (const auto& f : status.files) {
        if (f.is_conflicted) rr.conflicted_files.push_back(f.path);
      }
      rr.message = "Conflict while restacking '" + item.branch + "' onto '" + item.parent +
                     "'. Resolve conflicts and run 'stack restack --continue', or press 'u' to undo all.";
      return rr;
    }

    cfg.last_restacked_base[item.branch] = *parent_oid;
    st.completed.push_back(item.branch);
    st.queue.erase(st.queue.begin());
  }

  save_stack(repo, cfg);
  if (!st.original_branch.empty()) {
    repo.git({"checkout", st.original_branch});
  }
  if (st.had_autostash) {
    repo.git({"stash", "pop"});
  }
  clear_restack_state(repo);

  rr.status = RestackResult::Status::Clean;
  rr.restacked_branches = st.completed;
  rr.message = st.completed.empty()
                   ? "Stack is already up to date"
                   : "Restacked " + std::to_string(st.completed.size()) + " branch(es)";
  return rr;
}

}  // namespace

std::string detect_trunk(const Repo& repo) {
  if (repo.resolve_ref("refs/heads/main")) return "main";
  if (repo.resolve_ref("refs/heads/master")) return "master";
  auto hi = repo.head_info();
  return hi.branch.empty() ? "main" : hi.branch;
}

StackConfig load_stack(const Repo& repo) {
  StackConfig cfg;
  std::ifstream ifs(stack_json_path(repo));
  if (!ifs) {
    cfg.trunk = detect_trunk(repo);
    return cfg;
  }
  std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
  auto v = json::parse(content);
  if (!v || !v->is_object()) {
    cfg.trunk = detect_trunk(repo);
    return cfg;
  }
  cfg.trunk = v->get_string("trunk");
  if (cfg.trunk.empty()) cfg.trunk = detect_trunk(repo);
  if (const auto* p = v->get("parents"); p && p->is_object()) {
    for (const auto& [k, val] : p->as_object()) {
      if (val.is_string()) cfg.parents[k] = val.as_string();
    }
  }
  if (const auto* b = v->get("last_restacked_base"); b && b->is_object()) {
    for (const auto& [k, val] : b->as_object()) {
      if (val.is_string()) cfg.last_restacked_base[k] = val.as_string();
    }
  }
  return cfg;
}

bool save_stack(const Repo& repo, const StackConfig& cfg) {
  json::JsonObject obj;
  obj["trunk"] = cfg.trunk;

  json::JsonObject parents_obj;
  for (const auto& [k, v] : cfg.parents) parents_obj[k] = v;
  obj["parents"] = std::move(parents_obj);

  json::JsonObject base_obj;
  for (const auto& [k, v] : cfg.last_restacked_base) base_obj[k] = v;
  obj["last_restacked_base"] = std::move(base_obj);

  fs::path p = stack_json_path(repo);
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  fs::path tmp = p;
  tmp += ".tmp." + std::to_string(::getpid());
  {
    std::ofstream ofs(tmp, std::ios::trunc);
    if (!ofs) return false;
    ofs << json::dump(json::JsonValue(std::move(obj)), true) << "\n";
    ofs.flush();
    if (!ofs) return false;
  }
  fs::rename(tmp, p, ec);
  return !ec;
}

StackOpResult create_stacked_branch(const Repo& repo,
                                    const std::string& name,
                                    const std::string& parent) {
  StackOpResult res;
  if (name.empty()) {
    res.error = "Branch name cannot be empty";
    return res;
  }
  if (repo.resolve_ref("refs/heads/" + name)) {
    res.error = "Branch already exists: " + name;
    return res;
  }

  StackConfig cfg = load_stack(repo);
  auto hi = repo.head_info();
  std::string par = parent.empty() ? (hi.branch.empty() ? cfg.trunk : hi.branch) : parent;
  auto par_oid = repo.resolve_ref("refs/heads/" + par);
  if (!par_oid) {
    res.error = "Parent branch does not exist: " + par;
    return res;
  }

  std::string snap_err;
  auto op = oplog::snapshot(repo, "stack-create", "Create stacked branch " + name + " -> " + par,
                            false, "", &snap_err);
  if (!op) {
    res.error = "Snapshot failed: " + snap_err;
    return res;
  }
  res.op_id = op->id;

  ProcessResult co;
  if (!hi.detached && hi.branch == par) {
    co = repo.git({"checkout", "-b", name});
  } else {
    co = repo.git({"checkout", "-b", name, par});
  }
  if (!co.ok()) {
    res.error = co.stderr_str.empty() ? "git checkout -b failed" : co.stderr_str;
    return res;
  }

  cfg.parents[name] = par;
  cfg.last_restacked_base[name] = *par_oid;
  if (!save_stack(repo, cfg)) {
    res.error = "Failed to save stack.json";
    return res;
  }
  res.ok = true;
  return res;
}

StackOpResult track_branch(const Repo& repo,
                           const std::string& branch,
                           const std::string& parent) {
  StackOpResult res;
  if (!repo.resolve_ref("refs/heads/" + branch)) {
    res.error = "Branch does not exist: " + branch;
    return res;
  }
  if (!repo.resolve_ref("refs/heads/" + parent)) {
    res.error = "Parent branch does not exist: " + parent;
    return res;
  }
  StackConfig cfg = load_stack(repo);
  if (would_create_cycle(cfg, branch, parent)) {
    res.error = "Tracking '" + branch + "' under '" + parent + "' would create a cycle";
    return res;
  }

  std::string snap_err;
  auto op = oplog::snapshot(repo, "stack-track", "Track " + branch + " -> " + parent,
                            false, "", &snap_err);
  if (!op) {
    res.error = "Snapshot failed: " + snap_err;
    return res;
  }
  res.op_id = op->id;

  cfg.parents[branch] = parent;
  if (auto mb = merge_base(repo, parent, branch)) {
    cfg.last_restacked_base[branch] = *mb;
  }
  save_stack(repo, cfg);
  res.ok = true;
  return res;
}

StackOpResult untrack_branch(const Repo& repo, const std::string& branch) {
  StackOpResult res;
  std::string snap_err;
  auto op = oplog::snapshot(repo, "stack-untrack", "Untrack " + branch, false, "", &snap_err);
  if (!op) {
    res.error = "Snapshot failed: " + snap_err;
    return res;
  }
  res.op_id = op->id;

  StackConfig cfg = load_stack(repo);
  cfg.parents.erase(branch);
  cfg.last_restacked_base.erase(branch);
  save_stack(repo, cfg);
  res.ok = true;
  return res;
}

std::vector<StackNode> build_stack_tree(const Repo& repo) {
  StackConfig cfg = load_stack(repo);
  auto hi = repo.head_info();
  auto branches = repo.all_local_branches();

  std::map<std::string, std::vector<std::string>> children;
  std::set<std::string> all_tracked;
  all_tracked.insert(cfg.trunk);
  for (const auto& [b, p] : cfg.parents) {
    if (branches.count("refs/heads/" + b) && branches.count("refs/heads/" + p)) {
      children[p].push_back(b);
      all_tracked.insert(b);
      all_tracked.insert(p);
    }
  }
  for (auto& [_, kids] : children) {
    std::sort(kids.begin(), kids.end());
  }

  std::vector<StackNode> out;
  std::set<std::string> visited;

  auto dfs = [&](auto& self, const std::string& branch, const std::string& parent,
                 int depth, const std::string& prefix, bool is_last, bool is_root) -> void {
    if (!visited.insert(branch).second) return;
    auto oid_opt = repo.resolve_ref("refs/heads/" + branch);
    if (!oid_opt) return;

    StackNode node;
    node.branch = branch;
    node.parent = parent;
    node.depth = depth;
    node.oid = *oid_opt;
    node.is_trunk = (branch == cfg.trunk);
    node.is_current = (!hi.detached && hi.branch == branch);
    if (is_root) {
      node.tree_prefix = "";
    } else {
      node.tree_prefix = prefix + (is_last ? "└─ " : "├─ ");
    }

    if (!parent.empty()) {
      auto [ahead, behind] = ahead_behind(repo, parent, branch);
      node.commits_ahead = ahead;
      node.commits_behind = behind;
      auto p_oid = repo.resolve_ref("refs/heads/" + parent);
      if (p_oid && !is_ancestor(repo, *p_oid, *oid_opt)) {
        node.needs_restack = true;
      }
    }

    out.push_back(std::move(node));

    const auto it = children.find(branch);
    if (it != children.end()) {
      const auto& kids = it->second;
      std::string child_prefix = is_root ? "" : (prefix + (is_last ? "   " : "│  "));
      for (size_t i = 0; i < kids.size(); ++i) {
        self(self, kids[i], branch, depth + 1, child_prefix, i + 1 == kids.size(), false);
      }
    }
  };

  if (branches.count("refs/heads/" + cfg.trunk)) {
    dfs(dfs, cfg.trunk, "", 0, "", true, true);
  }
  for (const auto& [b, p] : cfg.parents) {
    if (!visited.count(p) && branches.count("refs/heads/" + p)) {
      dfs(dfs, p, "", 0, "", true, true);
    }
  }
  return out;
}

bool has_pending_restack(const Repo& repo) {
  std::error_code ec;
  return fs::exists(restack_state_path(repo), ec);
}

RestackResult restack(const Repo& repo, bool autostash) {
  RestackResult rr;
  if (repo.op_state() != RepoOpState::None) {
    rr.status = RestackResult::Status::Error;
    rr.message = "Repository has an operation in progress (" + to_string(repo.op_state()) + ")";
    return rr;
  }

  StackConfig cfg = load_stack(repo);
  auto tree = build_stack_tree(repo);
  std::vector<StackNode> targets;
  for (const auto& n : tree) {
    if (!n.is_trunk && !n.parent.empty()) {
      targets.push_back(n);
    }
  }
  if (targets.empty()) {
    rr.status = RestackResult::Status::Clean;
    rr.message = "No stacked branches configured";
    return rr;
  }

  std::string snap_err;
  auto op = oplog::snapshot(repo, "stack-restack", "Cascade restack (" + std::to_string(targets.size()) + " branches)",
                            false, "", &snap_err);
  if (!op) {
    rr.status = RestackResult::Status::Error;
    rr.message = "Pre-restack snapshot failed: " + snap_err;
    return rr;
  }

  auto hi = repo.head_info();
  RestackState st;
  st.original_branch = hi.detached ? "" : hi.branch;
  st.pre_restack_op_id = op->id;

  // Compute old_base for EVERY branch BEFORE mutating any branch
  for (const auto& n : targets) {
    std::string old_base;
    auto p_oid = repo.resolve_ref("refs/heads/" + n.parent);
    if (p_oid && is_ancestor(repo, *p_oid, n.oid)) {
      old_base = *p_oid;
    } else {
      auto it = cfg.last_restacked_base.find(n.branch);
      if (it != cfg.last_restacked_base.end() && is_ancestor(repo, it->second, n.oid)) {
        old_base = it->second;
      } else if (auto mb = merge_base(repo, n.parent, n.branch)) {
        old_base = *mb;
      }
    }
    st.queue.push_back({n.branch, n.parent, old_base});
  }

  // Autostash tracked dirty changes if needed
  if (autostash) {
    auto status = get_status(repo);
    bool has_tracked_dirty = (status.staged_count > 0 || status.unstaged_count > 0);
    if (has_tracked_dirty) {
      auto stash_res = repo.git({"stash", "push", "-m", "gitcraft-restack-autostash"});
      if (stash_res.ok()) {
        st.had_autostash = true;
      }
    }
  }

  return run_restack_queue(repo, st);
}

RestackResult restack_continue(const Repo& repo) {
  RestackResult rr;
  auto st_opt = load_restack_state(repo);
  if (!st_opt) {
    rr.status = RestackResult::Status::Error;
    rr.message = "No restack in progress";
    return rr;
  }
  RestackState st = std::move(*st_opt);

  if (repo.op_state() == RepoOpState::Rebase) {
    ProcessOptions ropts;
    ropts.env = {{"GIT_EDITOR", "true"}};
    auto cont = repo.git({"rebase", "--continue"}, ropts);
    if (!cont.ok()) {
      rr.status = RestackResult::Status::Conflict;
      rr.op_id = st.pre_restack_op_id;
      if (!st.queue.empty()) rr.conflicted_branch = st.queue.front().branch;
      auto status = get_status(repo);
      for (const auto& f : status.files) {
        if (f.is_conflicted) rr.conflicted_files.push_back(f.path);
      }
      rr.message = "Resolve remaining conflicts before continuing restack";
      return rr;
    }
  }

  if (!st.queue.empty()) {
    RestackItem finished = st.queue.front();
    st.queue.erase(st.queue.begin());
    st.completed.push_back(finished.branch);
    StackConfig cfg = load_stack(repo);
    if (auto p_oid = repo.resolve_ref("refs/heads/" + finished.parent)) {
      cfg.last_restacked_base[finished.branch] = *p_oid;
      save_stack(repo, cfg);
    }
  }

  return run_restack_queue(repo, st);
}

RestackResult restack_abort(const Repo& repo) {
  RestackResult rr;
  auto st_opt = load_restack_state(repo);
  if (repo.op_state() == RepoOpState::Rebase) {
    repo.git({"rebase", "--abort"});
  }
  clear_restack_state(repo);
  if (st_opt && !st_opt->pre_restack_op_id.empty()) {
    auto res = oplog::restore(repo, st_opt->pre_restack_op_id, true);
    if (!res.ok) {
      rr.status = RestackResult::Status::Error;
      rr.message = res.error;
      return rr;
    }
    rr.op_id = st_opt->pre_restack_op_id;
  }
  rr.status = RestackResult::Status::Clean;
  rr.message = "Restack aborted and entire stack rolled back via Op-Log";
  return rr;
}

AbsorbResult absorb(const Repo& repo, bool and_rebase) {
  AbsorbResult res;
  auto hi = repo.head_info();
  if (hi.unborn || hi.detached || hi.branch.empty()) {
    res.error = "Absorb requires being on a branch";
    return res;
  }

  StackConfig cfg = load_stack(repo);
  std::string parent;
  if (auto it = cfg.parents.find(hi.branch); it != cfg.parents.end()) {
    parent = it->second;
  } else {
    parent = cfg.trunk;
  }
  if (parent == hi.branch || !repo.resolve_ref("refs/heads/" + parent)) {
    res.error = "Cannot determine parent branch for absorb";
    return res;
  }

  // Collect commits in parent..HEAD
  auto rev_res = repo.git({"rev-list", parent + ".." + hi.branch});
  if (!rev_res.ok()) {
    res.error = "Failed to inspect commits in range " + parent + ".." + hi.branch;
    return res;
  }
  std::set<std::string> candidate_commits;
  {
    std::istringstream iss(rev_res.stdout_str);
    std::string sha;
    while (iss >> sha) candidate_commits.insert(sha);
  }
  if (candidate_commits.empty()) {
    res.error = "No commits on " + hi.branch + " above " + parent + " to absorb into";
    return res;
  }

  auto staged_diffs = get_working_diff(repo, true);
  bool from_staged = !staged_diffs.empty();
  auto diffs = from_staged ? staged_diffs : get_working_diff(repo, false);
  if (diffs.empty()) {
    res.error = "No tracked changes to absorb";
    return res;
  }

  std::string snap_err;
  auto op = oplog::snapshot(repo, "stack-absorb", "Absorb hunks on " + hi.branch, false, "", &snap_err);
  if (!op) {
    res.error = "Snapshot failed: " + snap_err;
    return res;
  }
  res.op_id = op->id;

  struct TargetedHunk {
    const FileDiff* file = nullptr;
    size_t hunk_idx = 0;
  };
  std::map<std::string, std::vector<TargetedHunk>> by_commit;
  std::vector<TargetedHunk> skipped;

  for (const auto& fd : diffs) {
    if (fd.is_new || fd.is_deleted || fd.is_binary) {
      res.skipped_hunks += static_cast<int>(fd.hunks.size());
      continue;
    }
    for (size_t hi_idx = 0; hi_idx < fd.hunks.size(); ++hi_idx) {
      const auto& hunk = fd.hunks[hi_idx];
      int min_ln = 0;
      int max_ln = 0;
      int anchor_ln = 0;
      for (const auto& l : hunk.lines) {
        if (l.kind == DiffLine::Kind::Del && l.old_lineno > 0) {
          if (min_ln == 0 || l.old_lineno < min_ln) min_ln = l.old_lineno;
          if (l.old_lineno > max_ln) max_ln = l.old_lineno;
        } else if (l.kind == DiffLine::Kind::Context && l.old_lineno > 0 && anchor_ln == 0) {
          anchor_ln = l.old_lineno;
        }
      }
      if (min_ln == 0) {
        if (anchor_ln > 0) {
          min_ln = max_ln = anchor_ln;
        } else {
          skipped.push_back({&fd, hi_idx});
          ++res.skipped_hunks;
          continue;
        }
      }

      auto blame = repo.git({
          "blame", "--porcelain",
          "-L", std::to_string(min_ln) + "," + std::to_string(max_ln),
          "HEAD", "--", fd.display_path(),
      });
      if (!blame.ok()) {
        skipped.push_back({&fd, hi_idx});
        ++res.skipped_hunks;
        continue;
      }

      std::set<std::string> blamed_shas;
      std::istringstream bss(blame.stdout_str);
      std::string bline;
      bool expect_header = true;
      while (std::getline(bss, bline)) {
        if (expect_header && bline.size() >= 40) {
          blamed_shas.insert(bline.substr(0, 40));
          expect_header = false;
        } else if (!bline.empty() && bline[0] == '\t') {
          expect_header = true;
        }
      }

      if (blamed_shas.size() == 1) {
        const std::string& target = *blamed_shas.begin();
        if (candidate_commits.count(target)) {
          by_commit[target].push_back({&fd, hi_idx});
          ++res.absorbed_hunks;
          continue;
        }
      }
      skipped.push_back({&fd, hi_idx});
      ++res.skipped_hunks;
    }
  }

  if (by_commit.empty()) {
    res.error = "No hunks uniquely mapped to commits in " + parent + ".." + hi.branch;
    return res;
  }

  if (from_staged) {
    repo.git({"reset", "-q", "HEAD"});
  }

  for (const auto& [target_sha, thunks] : by_commit) {
    std::string combined_patch;
    for (const auto& th : thunks) {
      combined_patch += build_hunk_patch(*th.file, th.hunk_idx);
    }
    ProcessOptions popts;
    popts.stdin_data = combined_patch;
    auto app = repo.git({"apply", "--cached", "--whitespace=nowarn", "-"}, popts);
    if (!app.ok()) {
      res.error = "Failed to apply absorbed patch: " + app.stderr_str;
      return res;
    }
    auto cmt = repo.git({"commit", "--no-edit", "--fixup=" + target_sha});
    if (!cmt.ok()) {
      res.error = "Failed to create fixup commit: " + cmt.stderr_str;
      return res;
    }
    if (auto head_oid = repo.resolve_ref("HEAD")) {
      res.fixup_commits.push_back(*head_oid);
    }
    // If working from unstaged changes, also remove absorbed hunks? Wait: they are now committed in HEAD,
    // so HEAD and working tree match on those hunks! Wait: if HEAD now contains the fixup commit,
    // git status automatically sees those hunks as clean!
  }

  if (from_staged && !skipped.empty()) {
    std::string rest_patch;
    for (const auto& sh : skipped) {
      rest_patch += build_hunk_patch(*sh.file, sh.hunk_idx);
    }
    ProcessOptions popts;
    popts.stdin_data = rest_patch;
    repo.git({"apply", "--cached", "--whitespace=nowarn", "-"}, popts);
  }

  if (and_rebase) {
    ProcessOptions ropts;
    ropts.env = {{"GIT_SEQUENCE_EDITOR", "true"}, {"GIT_EDITOR", "true"}};
    auto reb = repo.git({"rebase", "-i", "--autosquash", parent}, ropts);
    if (!reb.ok()) {
      res.error = "Fixup commits created, but autosquash rebase hit a conflict: " + reb.stderr_str;
      return res;
    }
  }

  res.ok = true;
  return res;
}

}  // namespace gitcraft::stack
