#pragma once

#include "core/git_status.hpp"
#include "core/repo.hpp"

#include <string>
#include <vector>

namespace gitcraft {

struct WorktreeInfo {
  std::string path;
  std::string head_oid;
  std::string branch;
  bool is_main = false;
  bool is_bare = false;
  bool is_detached = false;
  bool is_locked = false;
  bool is_prunable = false;
  RepoStatus status;
};

struct WorktreeRules {
  std::vector<std::string> copy_paths;
  std::vector<std::string> symlink_paths;
  std::vector<std::string> rejected_paths;
};

enum class OverlapSeverity { Warning, Critical };

struct WorktreeTouch {
  std::string worktree_path;
  std::string branch;
  bool is_dirty = false;
  bool is_branch_changed = false;
};

struct WorktreeOverlap {
  std::string file_path;
  OverlapSeverity severity = OverlapSeverity::Warning;
  std::vector<WorktreeTouch> touches;
};

struct WorktreeOpResult {
  bool ok = false;
  std::string error;
  std::string op_id;
  std::vector<std::string> setup_notes;
};

WorktreeRules load_worktree_rules(const Repo& repo);
std::vector<WorktreeInfo> list_worktrees(const Repo& repo);

WorktreeOpResult add_worktree(const Repo& repo,
                              const std::string& branch,
                              const std::string& path,
                              bool create_branch = true);
WorktreeOpResult remove_worktree(const Repo& repo,
                                 const std::string& path,
                                 bool force = false);
WorktreeOpResult prune_worktrees(const Repo& repo);

std::vector<WorktreeOverlap> compute_overlap_radar(const Repo& repo,
                                                   const std::string& trunk = "");

}  // namespace gitcraft
