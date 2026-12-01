#pragma once

#include "core/diff.hpp"
#include "core/repo.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gitcraft::oplog {

struct OpEntry {
  std::string id;
  int64_t timestamp = 0;
  std::string action;
  std::string summary;
  std::string head_oid;
  std::string head_symbolic;
  bool head_unborn = false;
  std::string index_tree;
  std::string worktree_tree;
  std::string pin_commit;
  std::map<std::string, std::string> refs;  // refs/heads/... -> oid
  bool has_stack_json = false;
  std::string stack_json;
  bool is_restore = false;
  std::string restored_to;
};

struct RestoreResult {
  bool ok = false;
  std::string error;
  std::string restored_op_id;
  std::string pre_restore_op_id;
};

struct OpDiffSummary {
  std::vector<std::string> ref_changes;
  std::vector<FileDiff> file_diffs;
};

std::optional<OpEntry> snapshot(const Repo& repo,
                                const std::string& action,
                                const std::string& summary,
                                bool is_restore = false,
                                const std::string& restored_to = "",
                                std::string* err = nullptr);

std::vector<OpEntry> list_ops(const Repo& repo, size_t limit = 100);
std::optional<OpEntry> find_op(const Repo& repo, const std::string& op_id);

RestoreResult restore(const Repo& repo,
                      const std::string& op_id,
                      bool record_pre_restore = true);
RestoreResult undo_latest(const Repo& repo);

std::optional<OpDiffSummary> diff_op_to_current(const Repo& repo, const std::string& op_id);
std::optional<OpDiffSummary> diff_ops(const Repo& repo,
                                      const std::string& op_a,
                                      const std::string& op_b);

int gc(const Repo& repo, size_t max_ops = 200, int max_age_days = 30);

}  // namespace gitcraft::oplog
