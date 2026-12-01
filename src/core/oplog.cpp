#include "core/oplog.hpp"
#include "core/json.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <unistd.h>

namespace gitcraft::oplog {

namespace fs = std::filesystem;

namespace {

std::atomic<uint64_t> g_op_seq{0};

std::string trim_nl(std::string s) {
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
  return s;
}

class TempIndexGuard {
 public:
  explicit TempIndexGuard(const fs::path& dir) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    uint64_t seq = ++g_op_seq;
    path_ = dir / ("tmp_index_" + std::to_string(::getpid()) + "_" + std::to_string(seq));
    fs::remove(path_, ec);
  }
  ~TempIndexGuard() {
    std::error_code ec;
    fs::remove(path_, ec);
  }
  const fs::path& path() const { return path_; }

 private:
  fs::path path_;
};

std::string generate_op_id(int64_t ts) {
  uint64_t seq = ++g_op_seq;
  char buf[64];
  std::snprintf(buf, sizeof(buf), "op-%lld-%d-%llu",
                static_cast<long long>(ts),
                static_cast<int>(::getpid()),
                static_cast<unsigned long long>(seq));
  return std::string(buf);
}

fs::path oplog_file_path(const Repo& repo) {
  return repo.gitcraft_local_dir() / "oplog.jsonl";
}

fs::path lock_file_path(const Repo& repo) {
  return repo.gitcraft_local_dir() / "oplog.lock";
}

std::string empty_tree_oid(const Repo& repo) {
  auto res = repo.git({"hash-object", "-t", "tree", "/dev/null"});
  if (res.ok()) return trim_nl(res.stdout_str);
  return "4b825dc642cb6eb9a060e54bf8d69288fbee4904";
}

std::optional<std::string> capture_worktree_tree(const Repo& repo, std::string* err) {
  TempIndexGuard tmp_idx(repo.gitcraft_local_dir());
  ProcessOptions opts;
  opts.env = {{"GIT_INDEX_FILE", tmp_idx.path().string()}};

  auto add_res = repo.git({"add", "-A", "--", "."}, opts);
  if (!add_res.ok()) {
    if (err) *err = "git add (temp index) failed: " + add_res.stderr_str;
    return std::nullopt;
  }

  auto tree_res = repo.git({"write-tree"}, opts);
  if (!tree_res.ok()) {
    if (err) *err = "git write-tree (temp index) failed: " + tree_res.stderr_str;
    return std::nullopt;
  }
  return trim_nl(tree_res.stdout_str);
}

json::JsonValue entry_to_json(const OpEntry& e) {
  json::JsonObject obj;
  obj["id"] = e.id;
  obj["timestamp"] = e.timestamp;
  obj["action"] = e.action;
  obj["summary"] = e.summary;
  obj["head_oid"] = e.head_oid;
  obj["head_symbolic"] = e.head_symbolic;
  obj["head_unborn"] = e.head_unborn;
  obj["index_tree"] = e.index_tree;
  obj["worktree_tree"] = e.worktree_tree;
  obj["pin_commit"] = e.pin_commit;
  obj["has_stack_json"] = e.has_stack_json;
  obj["stack_json"] = e.stack_json;
  obj["is_restore"] = e.is_restore;
  obj["restored_to"] = e.restored_to;

  json::JsonObject refs_obj;
  for (const auto& [k, v] : e.refs) {
    refs_obj[k] = v;
  }
  obj["refs"] = std::move(refs_obj);
  return json::JsonValue(std::move(obj));
}

std::optional<OpEntry> json_to_entry(const json::JsonValue& v) {
  if (!v.is_object()) return std::nullopt;
  OpEntry e;
  e.id = v.get_string("id");
  if (e.id.empty()) return std::nullopt;
  e.timestamp = v.get_int("timestamp");
  e.action = v.get_string("action");
  e.summary = v.get_string("summary");
  e.head_oid = v.get_string("head_oid");
  e.head_symbolic = v.get_string("head_symbolic");
  e.head_unborn = v.get_bool("head_unborn");
  e.index_tree = v.get_string("index_tree");
  e.worktree_tree = v.get_string("worktree_tree");
  e.pin_commit = v.get_string("pin_commit");
  e.has_stack_json = v.get_bool("has_stack_json");
  e.stack_json = v.get_string("stack_json");
  e.is_restore = v.get_bool("is_restore");
  e.restored_to = v.get_string("restored_to");
  if (const auto* refs_v = v.get("refs"); refs_v && refs_v->is_object()) {
    for (const auto& [k, val] : refs_v->as_object()) {
      if (val.is_string()) e.refs[k] = val.as_string();
    }
  }
  return e;
}

std::vector<OpEntry> read_all_entries_chronological(const Repo& repo) {
  std::vector<OpEntry> entries;
  std::ifstream ifs(oplog_file_path(repo));
  if (!ifs) return entries;
  std::string line;
  while (std::getline(ifs, line)) {
    if (line.empty()) continue;
    auto parsed = json::parse(line);
    if (!parsed) continue;
    auto entry = json_to_entry(*parsed);
    if (entry) entries.push_back(std::move(*entry));
  }
  return entries;
}

bool write_all_entries_atomic(const Repo& repo, const std::vector<OpEntry>& entries) {
  fs::path target = oplog_file_path(repo);
  std::error_code ec;
  fs::create_directories(target.parent_path(), ec);
  fs::path tmp = target;
  tmp += ".tmp." + std::to_string(::getpid());
  {
    std::ofstream ofs(tmp, std::ios::trunc);
    if (!ofs) return false;
    for (const auto& e : entries) {
      ofs << json::dump(entry_to_json(e), false) << "\n";
    }
    ofs.flush();
    if (!ofs) return false;
  }
  fs::rename(tmp, target, ec);
  return !ec;
}

void clean_in_progress_git_state(const Repo& repo) {
  std::error_code ec;
  fs::remove_all(repo.git_dir / "rebase-merge", ec);
  fs::remove_all(repo.git_dir / "rebase-apply", ec);
  const char* state_files[] = {
      "MERGE_HEAD", "MERGE_MODE", "MERGE_MSG", "CHERRY_PICK_HEAD",
      "REVERT_HEAD", "AUTO_MERGE", "SQUASH_MSG", "BISECT_LOG",
      "BISECT_START", "BISECT_NAMES", "BISECT_TERMS",
  };
  for (const char* f : state_files) {
    fs::remove(repo.git_dir / f, ec);
  }
  fs::remove(repo.gitcraft_local_dir() / "restack_state.json", ec);
}

void prune_empty_parents(const fs::path& start_dir, const fs::path& stop_root) {
  std::error_code ec;
  fs::path cur = start_dir;
  while (!cur.empty() && cur != stop_root) {
    if (cur.filename() == ".git") break;
    if (fs::exists(cur, ec) && fs::is_directory(cur, ec) && fs::is_empty(cur, ec)) {
      fs::remove(cur, ec);
      cur = cur.parent_path();
    } else {
      break;
    }
  }
}

}  // namespace

std::optional<OpEntry> snapshot(const Repo& repo,
                                const std::string& action,
                                const std::string& summary,
                                bool is_restore,
                                const std::string& restored_to,
                                std::string* err) {
  if (repo.is_bare) {
    if (err) *err = "Snapshots are not supported on bare repositories";
    return std::nullopt;
  }

  auto lock = ScopedLockFile::acquire(lock_file_path(repo), err);
  if (!lock) return std::nullopt;

  auto now = std::chrono::system_clock::now();
  int64_t ts = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();

  OpEntry entry;
  entry.id = generate_op_id(ts);
  entry.timestamp = ts;
  entry.action = action;
  entry.summary = summary;
  entry.is_restore = is_restore;
  entry.restored_to = restored_to;

  auto hi = repo.head_info();
  entry.head_oid = hi.oid;
  entry.head_symbolic = hi.symbolic_ref;
  entry.head_unborn = hi.unborn;
  entry.refs = repo.all_local_branches();

  // Capture index tree (empty if unmerged)
  auto unmerged = repo.git({"ls-files", "-u"});
  if (unmerged.ok() && trim_nl(unmerged.stdout_str).empty()) {
    auto wt = repo.git({"write-tree"});
    if (wt.ok()) {
      entry.index_tree = trim_nl(wt.stdout_str);
    }
  }

  // Capture worktree tree via isolated temporary index
  auto wt_tree = capture_worktree_tree(repo, err);
  if (!wt_tree) return std::nullopt;
  entry.worktree_tree = *wt_tree;

  // Capture stack.json if present
  fs::path stack_path = repo.gitcraft_shared_dir() / "stack.json";
  std::error_code ec;
  if (fs::exists(stack_path, ec)) {
    std::ifstream sifs(stack_path);
    if (sifs) {
      entry.has_stack_json = true;
      entry.stack_json.assign((std::istreambuf_iterator<char>(sifs)),
                              std::istreambuf_iterator<char>());
    }
  }

  // Create pin commit so git gc never collects any snapshotted tree or branch tip
  std::set<std::string> parent_set;
  if (!entry.head_oid.empty()) parent_set.insert(entry.head_oid);
  for (const auto& [_, oid] : entry.refs) {
    if (!oid.empty()) parent_set.insert(oid);
  }
  if (!entry.index_tree.empty() && entry.index_tree != entry.worktree_tree) {
    auto idx_commit = repo.git({"commit-tree", entry.index_tree, "-m", "gitcraft index snapshot"});
    if (idx_commit.ok()) {
      parent_set.insert(trim_nl(idx_commit.stdout_str));
    }
  }

  std::vector<std::string> ct_args = {"commit-tree", entry.worktree_tree};
  for (const auto& p : parent_set) {
    ct_args.push_back("-p");
    ct_args.push_back(p);
  }
  ct_args.push_back("-m");
  ct_args.push_back("gitcraft " + entry.id + ": " + action);

  auto ct_res = repo.git(ct_args);
  if (!ct_res.ok()) {
    if (err) *err = "git commit-tree failed: " + ct_res.stderr_str;
    return std::nullopt;
  }
  entry.pin_commit = trim_nl(ct_res.stdout_str);

  auto ref_res = repo.git({"update-ref", "refs/gitcraft/op/" + entry.id, entry.pin_commit});
  if (!ref_res.ok()) {
    if (err) *err = "git update-ref failed: " + ref_res.stderr_str;
    return std::nullopt;
  }

  fs::create_directories(repo.gitcraft_local_dir(), ec);
  std::ofstream ofs(oplog_file_path(repo), std::ios::app);
  if (!ofs) {
    if (err) *err = "Failed to open oplog.jsonl for append";
    return std::nullopt;
  }
  ofs << json::dump(entry_to_json(entry), false) << "\n";
  ofs.flush();
  if (!ofs) {
    if (err) *err = "Failed to flush oplog.jsonl";
    return std::nullopt;
  }

  return entry;
}

std::vector<OpEntry> list_ops(const Repo& repo, size_t limit) {
  auto entries = read_all_entries_chronological(repo);
  std::reverse(entries.begin(), entries.end());
  if (limit > 0 && entries.size() > limit) {
    entries.resize(limit);
  }
  return entries;
}

std::optional<OpEntry> find_op(const Repo& repo, const std::string& op_id) {
  auto entries = read_all_entries_chronological(repo);
  for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
    if (it->id == op_id) return *it;
  }
  return std::nullopt;
}

RestoreResult restore(const Repo& repo,
                      const std::string& op_id,
                      bool record_pre_restore) {
  RestoreResult rr;
  auto target = find_op(repo, op_id);
  if (!target) {
    rr.error = "Operation ID not found: " + op_id;
    return rr;
  }

  if (record_pre_restore) {
    std::string snap_err;
    auto pre = snapshot(repo, "pre-restore", "Before restoring " + op_id, true, op_id, &snap_err);
    if (!pre) {
      rr.error = "Pre-restore snapshot failed: " + snap_err;
      return rr;
    }
    rr.pre_restore_op_id = pre->id;
  }

  auto lock = ScopedLockFile::acquire(lock_file_path(repo), &rr.error);
  if (!lock) return rr;

  std::string wt_err;
  auto current_wt = capture_worktree_tree(repo, &wt_err);
  if (!current_wt) {
    rr.error = wt_err;
    return rr;
  }

  // Clean any interrupted merge/rebase/cherry-pick/revert state
  clean_in_progress_git_state(repo);

  // Detach HEAD temporarily if we have an OID so branch deletion never blocks on checked-out HEAD
  if (!target->head_oid.empty()) {
    repo.git({"update-ref", "--no-deref", "HEAD", target->head_oid});
  } else if (!target->head_symbolic.empty()) {
    repo.git({"symbolic-ref", "HEAD", target->head_symbolic});
  }

  // Restore all refs/heads/*
  auto current_branches = repo.all_local_branches();
  std::ostringstream ref_cmds;
  for (const auto& [refname, oid] : target->refs) {
    ref_cmds << "update " << refname << " " << oid << "\n";
  }
  for (const auto& [refname, _] : current_branches) {
    if (target->refs.find(refname) == target->refs.end()) {
      ref_cmds << "delete " << refname << "\n";
    }
  }
  if (!ref_cmds.str().empty()) {
    ProcessOptions ropts;
    ropts.stdin_data = ref_cmds.str();
    auto upd = repo.git({"update-ref", "--stdin"}, ropts);
    if (!upd.ok()) {
      rr.error = "Failed to restore branch refs: " + upd.stderr_str;
      return rr;
    }
  }

  // Restore HEAD
  if (!target->head_symbolic.empty()) {
    auto sym = repo.git({"symbolic-ref", "HEAD", target->head_symbolic});
    if (!sym.ok()) {
      rr.error = "Failed to restore symbolic HEAD: " + sym.stderr_str;
      return rr;
    }
  } else if (!target->head_oid.empty()) {
    auto det = repo.git({"update-ref", "--no-deref", "HEAD", target->head_oid});
    if (!det.ok()) {
      rr.error = "Failed to restore detached HEAD: " + det.stderr_str;
      return rr;
    }
  }

  // Remove files that exist in current_wt but not in target->worktree_tree
  // (leaves .gitignore'd files untouched!)
  if (!target->worktree_tree.empty() && *current_wt != target->worktree_tree) {
    auto diff_del = repo.git({
        "diff-tree", "-r", "-z", "--no-renames", "--name-only", "--diff-filter=A",
        target->worktree_tree, *current_wt,
    });
    if (diff_del.ok()) {
      const std::string& out = diff_del.stdout_str;
      size_t pos = 0;
      std::error_code ec;
      while (pos < out.size()) {
        size_t nul = out.find('\0', pos);
        std::string rel = (nul == std::string::npos) ? out.substr(pos) : out.substr(pos, nul - pos);
        pos = (nul == std::string::npos) ? out.size() : nul + 1;
        if (!rel.empty()) {
          fs::path full = repo.worktree_root / rel;
          fs::remove(full, ec);
          prune_empty_parents(full.parent_path(), repo.worktree_root);
        }
      }
    }

    // Checkout all files from target->worktree_tree using isolated temp index
    TempIndexGuard tmp_idx(repo.gitcraft_local_dir());
    ProcessOptions topts;
    topts.env = {{"GIT_INDEX_FILE", tmp_idx.path().string()}};
    auto rt = repo.git({"read-tree", target->worktree_tree}, topts);
    if (!rt.ok()) {
      rr.error = "Failed to read snapshot worktree tree: " + rt.stderr_str;
      return rr;
    }
    if (target->worktree_tree != empty_tree_oid(repo)) {
      auto co = repo.git({"checkout-index", "-a", "-f"}, topts);
      if (!co.ok()) {
        rr.error = "Failed to checkout snapshot files: " + co.stderr_str;
        return rr;
      }
    }
  }

  // Restore real index
  if (!target->index_tree.empty()) {
    auto rti = repo.git({"read-tree", "--reset", target->index_tree});
    if (!rti.ok()) {
      rr.error = "Failed to restore index tree: " + rti.stderr_str;
      return rr;
    }
  } else {
    repo.git({"read-tree", "--empty"});
  }

  // Restore stack.json state
  std::error_code ec;
  fs::path stack_path = repo.gitcraft_shared_dir() / "stack.json";
  if (target->has_stack_json) {
    fs::create_directories(stack_path.parent_path(), ec);
    std::ofstream sofs(stack_path, std::ios::trunc);
    sofs << target->stack_json;
  } else {
    fs::remove(stack_path, ec);
  }

  rr.ok = true;
  rr.restored_op_id = target->id;
  return rr;
}

RestoreResult undo_latest(const Repo& repo) {
  RestoreResult rr;
  auto ops = list_ops(repo, 250);
  if (ops.empty()) {
    rr.error = "Op-Log is empty — nothing to undo";
    return rr;
  }

  if (!ops[0].is_restore) {
    return restore(repo, ops[0].id, true);
  }

  // Repeated undo walks backward past the operation we already restored to
  const std::string& last_target = ops[0].restored_to;
  bool passed_target = last_target.empty();
  for (size_t i = 1; i < ops.size(); ++i) {
    if (!passed_target) {
      if (ops[i].id == last_target) {
        passed_target = true;
      }
      continue;
    }
    if (!ops[i].is_restore) {
      return restore(repo, ops[i].id, true);
    }
  }

  rr.error = "Already at earliest recorded Op-Log snapshot";
  return rr;
}

namespace {

std::vector<std::string> compute_ref_deltas(const std::map<std::string, std::string>& from_refs,
                                            const std::map<std::string, std::string>& to_refs) {
  std::vector<std::string> deltas;
  for (const auto& [name, oid] : from_refs) {
    auto it = to_refs.find(name);
    if (it == to_refs.end()) {
      deltas.push_back("- " + name + " (" + oid.substr(0, 7) + ") deleted");
    } else if (it->second != oid) {
      deltas.push_back("~ " + name + " " + oid.substr(0, 7) + " -> " + it->second.substr(0, 7));
    }
  }
  for (const auto& [name, oid] : to_refs) {
    if (from_refs.find(name) == from_refs.end()) {
      deltas.push_back("+ " + name + " (" + oid.substr(0, 7) + ") created");
    }
  }
  return deltas;
}

}  // namespace

std::optional<OpDiffSummary> diff_op_to_current(const Repo& repo, const std::string& op_id) {
  auto op = find_op(repo, op_id);
  if (!op) return std::nullopt;
  auto cur_wt = capture_worktree_tree(repo, nullptr);
  if (!cur_wt) return std::nullopt;

  OpDiffSummary summary;
  auto cur_refs = repo.all_local_branches();
  summary.ref_changes = compute_ref_deltas(op->refs, cur_refs);
  if (!op->worktree_tree.empty() && op->worktree_tree != *cur_wt) {
    summary.file_diffs = get_tree_diff(repo, op->worktree_tree, *cur_wt, 3);
  }
  return summary;
}

std::optional<OpDiffSummary> diff_ops(const Repo& repo,
                                      const std::string& op_a,
                                      const std::string& op_b) {
  auto a = find_op(repo, op_a);
  auto b = find_op(repo, op_b);
  if (!a || !b) return std::nullopt;

  OpDiffSummary summary;
  summary.ref_changes = compute_ref_deltas(a->refs, b->refs);
  if (!a->worktree_tree.empty() && !b->worktree_tree.empty() &&
      a->worktree_tree != b->worktree_tree) {
    summary.file_diffs = get_tree_diff(repo, a->worktree_tree, b->worktree_tree, 3);
  }
  return summary;
}

int gc(const Repo& repo, size_t max_ops, int max_age_days) {
  auto lock = ScopedLockFile::acquire(lock_file_path(repo));
  if (!lock) return 0;

  auto entries = read_all_entries_chronological(repo);
  if (entries.empty()) return 0;

  auto now = std::chrono::system_clock::now();
  int64_t now_s = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
  int64_t cutoff = max_age_days > 0 ? (now_s - static_cast<int64_t>(max_age_days) * 86400LL) : 0;

  std::vector<OpEntry> kept;
  std::vector<OpEntry> removed;
  size_t total = entries.size();
  for (size_t i = 0; i < total; ++i) {
    bool too_many = (max_ops > 0) && ((total - i) > max_ops);
    bool too_old = (max_age_days > 0) && (entries[i].timestamp < cutoff);
    if (too_many || too_old) {
      removed.push_back(entries[i]);
    } else {
      kept.push_back(entries[i]);
    }
  }

  if (removed.empty()) return 0;
  if (!write_all_entries_atomic(repo, kept)) return 0;

  for (const auto& r : removed) {
    repo.git({"update-ref", "-d", "refs/gitcraft/op/" + r.id});
  }
  return static_cast<int>(removed.size());
}

}  // namespace gitcraft::oplog
