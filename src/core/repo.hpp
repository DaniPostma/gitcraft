#pragma once

#include "core/process.hpp"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gitcraft {

enum class RepoOpState {
  None,
  Merge,
  Rebase,
  CherryPick,
  Revert,
  Bisect,
};

std::string to_string(RepoOpState state);

struct HeadInfo {
  bool unborn = false;
  bool detached = false;
  std::string branch;
  std::string symbolic_ref;
  std::string oid;
};

class ScopedLockFile {
 public:
  ScopedLockFile() = default;
  ~ScopedLockFile();
  ScopedLockFile(const ScopedLockFile&) = delete;
  ScopedLockFile& operator=(const ScopedLockFile&) = delete;
  ScopedLockFile(ScopedLockFile&& other) noexcept;
  ScopedLockFile& operator=(ScopedLockFile&& other) noexcept;

  static std::optional<ScopedLockFile> acquire(const std::filesystem::path& lock_path,
                                               std::string* err = nullptr);
  void release();
  bool locked() const { return locked_; }

 private:
  std::filesystem::path path_;
  bool locked_ = false;
};

struct Repo {
  std::filesystem::path worktree_root;
  std::filesystem::path git_dir;
  std::filesystem::path git_common_dir;
  bool is_bare = false;
  bool is_linked_worktree = false;

  static std::optional<Repo> discover(const std::filesystem::path& start_dir = ".",
                                      std::string* err = nullptr);

  ProcessResult git(const std::vector<std::string>& args,
                    ProcessOptions opts = {}) const;

  RepoOpState op_state() const;
  std::filesystem::path gitcraft_shared_dir() const;
  std::filesystem::path gitcraft_local_dir() const;

  HeadInfo head_info() const;
  std::map<std::string, std::string> all_local_branches() const;
  std::optional<std::string> resolve_ref(const std::string& ref) const;
};

}  // namespace gitcraft
