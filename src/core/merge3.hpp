#pragma once

#include "core/repo.hpp"

#include <optional>
#include <string>
#include <vector>

namespace gitcraft {

enum class ConflictResolution {
  Unresolved,
  Ours,
  Theirs,
  Base,
  BothOursFirst,
  BothTheirsFirst,
  Custom,
};

struct MergeConflict {
  std::string ours_label;
  std::string theirs_label;
  std::vector<std::string> ours_lines;
  std::vector<std::string> base_lines;
  std::vector<std::string> theirs_lines;
  std::vector<std::string> custom_lines;
  ConflictResolution resolution = ConflictResolution::Unresolved;
  int start_line = 0;

  std::vector<std::string> resolved_lines() const;
};

struct MergeSegment {
  bool is_conflict = false;
  std::vector<std::string> context_lines;
  MergeConflict conflict;
};

struct MergeDocument {
  std::string path;
  std::vector<MergeSegment> segments;

  size_t conflict_count() const;
  size_t unresolved_count() const;
  void resolve(size_t conflict_idx, ConflictResolution res);
  void resolve_all(ConflictResolution res);
  std::string render() const;
};

std::optional<MergeDocument> parse_conflict_file(const Repo& repo,
                                                 const std::string& rel_path);

struct MergeSaveResult {
  bool ok = false;
  std::string error;
  std::string op_id;
};

MergeSaveResult save_and_stage_merge(const Repo& repo, const MergeDocument& doc);

}  // namespace gitcraft
