#include "core/worktree.hpp"
#include "core/oplog.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace gitcraft {

namespace fs = std::filesystem;

namespace {

std::string trim(std::string_view s) {
  size_t a = 0;
  while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  size_t b = s.size();
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return std::string(s.substr(a, b - a));
}

bool is_safe_relative_path(const std::string& rel) {
  if (rel.empty()) return false;
  fs::path p(rel);
  if (p.is_absolute()) return false;
  for (const auto& part : p) {
    if (part == ".." || part == "/") return false;
  }
  return true;
}

std::vector<std::string> parse_string_array_tokens(const std::string& raw) {
  std::vector<std::string> items;
  size_t i = 0;
  while (i < raw.size()) {
    if (raw[i] == '"' || raw[i] == '\'') {
      char q = raw[i++];
      std::string val;
      while (i < raw.size() && raw[i] != q) {
        if (raw[i] == '\\' && i + 1 < raw.size()) {
          val.push_back(raw[i + 1]);
          i += 2;
        } else {
          val.push_back(raw[i++]);
        }
      }
      if (i < raw.size() && raw[i] == q) ++i;
      items.push_back(std::move(val));
    } else {
      ++i;
    }
  }
  return items;
}

std::string detect_default_trunk(const Repo& repo) {
  if (repo.resolve_ref("refs/heads/main")) return "main";
  if (repo.resolve_ref("refs/heads/master")) return "master";
  auto hi = repo.head_info();
  return hi.branch.empty() ? "main" : hi.branch;
}

}  // namespace

WorktreeRules load_worktree_rules(const Repo& repo) {
  WorktreeRules rules;
  fs::path cfg = repo.worktree_root / ".gitcraft.toml";
  std::error_code ec;
  if (!fs::exists(cfg, ec)) {
    // Fallback to main worktree root if we're inside a linked worktree
    auto wts = list_worktrees(repo);
    if (!wts.empty()) {
      cfg = fs::path(wts[0].path) / ".gitcraft.toml";
    }
  }
  std::ifstream ifs(cfg);
  if (!ifs) return rules;

  std::string section;
  std::string line;
  std::string pending_key;
  std::string pending_val;
  bool in_array = false;

  auto flush_kv = [&](const std::string& key, const std::string& val) {
    if (section != "worktree") return;
    auto items = parse_string_array_tokens(val);
    for (const auto& item : items) {
      if (!is_safe_relative_path(item)) {
        rules.rejected_paths.push_back(item);
        continue;
      }
      if (key == "copy") rules.copy_paths.push_back(item);
      else if (key == "symlink") rules.symlink_paths.push_back(item);
    }
  };

  while (std::getline(ifs, line)) {
    // Strip comments outside quotes
    bool in_q = false;
    char qc = 0;
    for (size_t i = 0; i < line.size(); ++i) {
      if (!in_q && (line[i] == '"' || line[i] == '\'')) {
        in_q = true;
        qc = line[i];
      } else if (in_q && line[i] == qc) {
        in_q = false;
      } else if (!in_q && line[i] == '#') {
        line = line.substr(0, i);
        break;
      }
    }
    std::string t = trim(line);
    if (t.empty()) continue;

    if (in_array) {
      pending_val += " " + t;
      if (t.find(']') != std::string::npos) {
        flush_kv(pending_key, pending_val);
        pending_key.clear();
        pending_val.clear();
        in_array = false;
      }
      continue;
    }

    if (t.front() == '[' && t.back() == ']') {
      section = trim(t.substr(1, t.size() - 2));
      continue;
    }

    auto eq = t.find('=');
    if (eq == std::string::npos) continue;
    std::string key = trim(t.substr(0, eq));
    std::string val = trim(t.substr(eq + 1));
    if (val.find('[') != std::string::npos && val.find(']') == std::string::npos) {
      pending_key = key;
      pending_val = val;
      in_array = true;
    } else {
      flush_kv(key, val);
    }
  }
  return rules;
}

std::vector<WorktreeInfo> list_worktrees(const Repo& repo) {
  std::vector<WorktreeInfo> result;
  auto res = repo.git({"worktree", "list", "--porcelain"});
  if (!res.ok()) return result;

  std::istringstream iss(res.stdout_str);
  std::string line;
  WorktreeInfo cur;
  bool active = false;

  auto finalize_cur = [&]() {
    if (!active) return;
    cur.is_main = result.empty();
    if (!cur.is_bare && !cur.is_prunable) {
      std::error_code ec;
      if (fs::exists(cur.path, ec)) {
        auto wt_repo = Repo::discover(cur.path);
        if (wt_repo) {
          cur.status = get_status(*wt_repo);
          if (cur.branch.empty()) cur.branch = cur.status.branch;
        }
      }
    }
    result.push_back(std::move(cur));
    cur = WorktreeInfo{};
    active = false;
  };

  while (std::getline(iss, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) {
      finalize_cur();
      continue;
    }
    if (line.rfind("worktree ", 0) == 0) {
      finalize_cur();
      active = true;
      cur.path = line.substr(9);
    } else if (line.rfind("HEAD ", 0) == 0) {
      cur.head_oid = line.substr(5);
    } else if (line.rfind("branch ", 0) == 0) {
      std::string b = line.substr(7);
      const std::string pfx = "refs/heads/";
      cur.branch = (b.rfind(pfx, 0) == 0) ? b.substr(pfx.size()) : b;
    } else if (line == "detached") {
      cur.is_detached = true;
      if (cur.branch.empty()) cur.branch = "(detached)";
    } else if (line == "bare") {
      cur.is_bare = true;
    } else if (line == "locked" || line.rfind("locked ", 0) == 0) {
      cur.is_locked = true;
    } else if (line == "prunable" || line.rfind("prunable ", 0) == 0) {
      cur.is_prunable = true;
    }
  }
  finalize_cur();
  return result;
}

WorktreeOpResult add_worktree(const Repo& repo,
                              const std::string& branch,
                              const std::string& path,
                              bool create_branch) {
  WorktreeOpResult out;
  if (branch.empty() || path.empty()) {
    out.error = "Branch and path are required";
    return out;
  }

  std::string snap_err;
  auto op = oplog::snapshot(repo, "wt-add", "Add worktree " + path + " (" + branch + ")",
                            false, "", &snap_err);
  if (!op) {
    out.error = "Snapshot failed: " + snap_err;
    return out;
  }
  out.op_id = op->id;

  // Read rules before creating worktree
  auto rules = load_worktree_rules(repo);

  std::vector<std::string> args = {"worktree", "add"};
  bool branch_exists = repo.resolve_ref("refs/heads/" + branch).has_value();
  if (create_branch && !branch_exists) {
    args.push_back("-b");
    args.push_back(branch);
    args.push_back(path);
  } else {
    args.push_back(path);
    args.push_back(branch);
  }

  auto res = repo.git(args);
  if (!res.ok()) {
    out.error = res.stderr_str.empty() ? "git worktree add failed" : res.stderr_str;
    return out;
  }

  // Apply .gitcraft.toml copy and symlink rules from source worktree
  fs::path src_root = repo.worktree_root;
  fs::path dst_root(path);
  if (dst_root.is_relative()) {
    dst_root = src_root / dst_root;
  }
  std::error_code ec;
  for (const auto& rel : rules.copy_paths) {
    fs::path s = src_root / rel;
    fs::path d = dst_root / rel;
    if (!fs::exists(s, ec)) continue;
    fs::create_directories(d.parent_path(), ec);
    fs::copy(s, d, fs::copy_options::overwrite_existing | fs::copy_options::recursive, ec);
    if (!ec) {
      out.setup_notes.push_back("copied " + rel);
    }
  }
  for (const auto& rel : rules.symlink_paths) {
    fs::path s = fs::weakly_canonical(src_root / rel, ec);
    fs::path d = dst_root / rel;
    if (!fs::exists(s, ec)) continue;
    fs::create_directories(d.parent_path(), ec);
    fs::remove_all(d, ec);
    if (fs::is_directory(s, ec)) {
      fs::create_directory_symlink(s, d, ec);
    } else {
      fs::create_symlink(s, d, ec);
    }
    if (!ec) {
      out.setup_notes.push_back("symlinked " + rel);
    }
  }

  out.ok = true;
  return out;
}

WorktreeOpResult remove_worktree(const Repo& repo, const std::string& path, bool force) {
  WorktreeOpResult out;
  std::string snap_err;
  auto op = oplog::snapshot(repo, "wt-remove", "Remove worktree " + path, false, "", &snap_err);
  if (!op) {
    out.error = "Snapshot failed: " + snap_err;
    return out;
  }
  out.op_id = op->id;

  std::vector<std::string> args = {"worktree", "remove"};
  if (force) args.push_back("--force");
  args.push_back(path);

  auto res = repo.git(args);
  if (!res.ok()) {
    out.error = res.stderr_str.empty() ? "git worktree remove failed" : res.stderr_str;
    return out;
  }
  out.ok = true;
  return out;
}

WorktreeOpResult prune_worktrees(const Repo& repo) {
  WorktreeOpResult out;
  auto res = repo.git({"worktree", "prune"});
  if (!res.ok()) {
    out.error = res.stderr_str;
    return out;
  }
  out.ok = true;
  return out;
}

std::vector<WorktreeOverlap> compute_overlap_radar(const Repo& repo, const std::string& trunk) {
  std::string base_trunk = trunk.empty() ? detect_default_trunk(repo) : trunk;
  auto wts = list_worktrees(repo);

  struct FileTouchMap {
    std::map<std::string, WorktreeTouch> by_wt;
  };
  std::map<std::string, FileTouchMap> touches_by_file;

  for (const auto& wt : wts) {
    if (wt.is_bare || wt.is_prunable) continue;
    std::error_code ec;
    if (!fs::exists(wt.path, ec)) continue;

    // 1. Dirty files in this worktree
    for (const auto& f : wt.status.files) {
      auto& entry = touches_by_file[f.path].by_wt[wt.path];
      entry.worktree_path = wt.path;
      entry.branch = wt.branch;
      entry.is_dirty = true;
    }

    // 2. Files modified on this worktree's branch relative to trunk
    if (!wt.head_oid.empty() && wt.branch != base_trunk) {
      auto mb = repo.git({"merge-base", base_trunk, wt.head_oid});
      if (mb.ok()) {
        std::string mb_oid = trim(mb.stdout_str);
        if (!mb_oid.empty() && mb_oid != wt.head_oid) {
          auto diff_names = repo.git({"diff", "--name-only", mb_oid, wt.head_oid});
          if (diff_names.ok()) {
            std::istringstream iss(diff_names.stdout_str);
            std::string fpath;
            while (std::getline(iss, fpath)) {
              fpath = trim(fpath);
              if (fpath.empty()) continue;
              auto& entry = touches_by_file[fpath].by_wt[wt.path];
              entry.worktree_path = wt.path;
              entry.branch = wt.branch;
              entry.is_branch_changed = true;
            }
          }
        }
      }
    }
  }

  std::vector<WorktreeOverlap> overlaps;
  for (const auto& [file_path, ftm] : touches_by_file) {
    if (ftm.by_wt.size() < 2) continue;

    int dirty_count = 0;
    for (const auto& [_, t] : ftm.by_wt) {
      if (t.is_dirty) ++dirty_count;
    }

    WorktreeOverlap ov;
    ov.file_path = file_path;
    ov.severity = (dirty_count >= 2) ? OverlapSeverity::Critical : OverlapSeverity::Warning;
    for (const auto& [_, t] : ftm.by_wt) {
      ov.touches.push_back(t);
    }
    overlaps.push_back(std::move(ov));
  }

  std::sort(overlaps.begin(), overlaps.end(), [](const WorktreeOverlap& a, const WorktreeOverlap& b) {
    if (a.severity != b.severity) {
      return a.severity == OverlapSeverity::Critical;
    }
    return a.file_path < b.file_path;
  });

  return overlaps;
}

}  // namespace gitcraft
