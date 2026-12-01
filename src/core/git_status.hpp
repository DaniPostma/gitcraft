#pragma once

#include "core/repo.hpp"

#include <string>
#include <vector>

namespace gitcraft {

struct FileStatus {
  std::string path;
  std::string orig_path;
  char index_status = '.';
  char worktree_status = '.';
  bool is_untracked = false;
  bool is_conflicted = false;
  bool is_renamed = false;

  bool has_staged() const {
    return !is_untracked && !is_conflicted && index_status != '.';
  }
  bool has_unstaged() const {
    return !is_untracked && !is_conflicted && worktree_status != '.';
  }
  std::string xy() const {
    if (is_untracked) return "??";
    return std::string{index_status, worktree_status};
  }
};

struct RepoStatus {
  std::string branch;
  std::string head_oid;
  std::string upstream;
  bool detached = false;
  bool unborn = false;
  int ahead = 0;
  int behind = 0;
  RepoOpState op_state = RepoOpState::None;
  std::vector<FileStatus> files;

  int staged_count = 0;
  int unstaged_count = 0;
  int untracked_count = 0;
  int conflicted_count = 0;

  bool is_dirty() const { return !files.empty(); }
};

RepoStatus get_status(const Repo& repo);

}  // namespace gitcraft
