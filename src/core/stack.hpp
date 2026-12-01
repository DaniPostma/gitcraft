#pragma once

#include "core/repo.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gitcraft::stack {

struct StackConfig {
  std::string trunk;
  std::map<std::string, std::string> parents;              // branch -> parent branch
  std::map<std::string, std::string> last_restacked_base;  // branch -> parent oid at last sync
};

struct StackNode {
  std::string branch;
  std::string parent;
  int depth = 0;
  std::string oid;
  int commits_ahead = 0;
  int commits_behind = 0;
  bool is_trunk = false;
  bool is_current = false;
  bool needs_restack = false;
  std::string tree_prefix;
};

struct StackOpResult {
  bool ok = false;
  std::string error;
  std::string op_id;
};

struct RestackResult {
  enum class Status { Clean, Conflict, Error };
  Status status = Status::Error;
  std::string message;
  std::string op_id;
  std::vector<std::string> restacked_branches;
  std::string conflicted_branch;
  std::vector<std::string> conflicted_files;
};

struct AbsorbResult {
  bool ok = false;
  std::string error;
  std::string op_id;
  int absorbed_hunks = 0;
  int skipped_hunks = 0;
  std::vector<std::string> fixup_commits;
};

std::string detect_trunk(const Repo& repo);
StackConfig load_stack(const Repo& repo);
bool save_stack(const Repo& repo, const StackConfig& cfg);

StackOpResult create_stacked_branch(const Repo& repo,
                                    const std::string& name,
                                    const std::string& parent = "");
StackOpResult track_branch(const Repo& repo,
                           const std::string& branch,
                           const std::string& parent);
StackOpResult untrack_branch(const Repo& repo, const std::string& branch);

std::vector<StackNode> build_stack_tree(const Repo& repo);

RestackResult restack(const Repo& repo, bool autostash = true);
RestackResult restack_continue(const Repo& repo);
RestackResult restack_abort(const Repo& repo);
bool has_pending_restack(const Repo& repo);

AbsorbResult absorb(const Repo& repo, bool and_rebase = false);

}  // namespace gitcraft::stack
