#pragma once

#include "core/repo.hpp"

#include <string>
#include <vector>

namespace gitcraft {

enum class DiffOpKind { Keep, Delete, Insert };

struct MyersOp {
  DiffOpKind kind = DiffOpKind::Keep;
  size_t a_idx = 0;
  size_t b_idx = 0;
};

std::vector<MyersOp> myers_diff(const std::vector<std::string>& a,
                                const std::vector<std::string>& b);

struct InlineSpan {
  size_t start = 0;
  size_t len = 0;
};

struct MovedInfo {
  enum class Kind { None, MovedFrom, MovedTo };
  Kind kind = Kind::None;
  std::string partner_file;
  int partner_line = 0;
};

struct DiffLine {
  enum class Kind { Context, Add, Del, NoNewline };
  Kind kind = Kind::Context;
  int old_lineno = 0;
  int new_lineno = 0;
  std::string text;
  std::vector<InlineSpan> word_spans;
  MovedInfo moved;
};

struct DiffHunk {
  int old_start = 0;
  int old_count = 0;
  int new_start = 0;
  int new_count = 0;
  std::string header;
  std::vector<DiffLine> lines;
};

struct FileDiff {
  std::string old_path;
  std::string new_path;
  bool is_new = false;
  bool is_deleted = false;
  bool is_renamed = false;
  bool is_binary = false;
  bool is_untracked = false;
  std::vector<std::string> raw_header_lines;
  std::vector<DiffHunk> hunks;
  int additions = 0;
  int deletions = 0;

  std::string display_path() const {
    return !new_path.empty() ? new_path : old_path;
  }
};

std::vector<FileDiff> parse_unified_diff(const std::string& raw_diff);
void compute_word_diffs(std::vector<FileDiff>& files);
void detect_moved_blocks(std::vector<FileDiff>& files, size_t min_lines = 3);

std::vector<FileDiff> get_working_diff(const Repo& repo,
                                       bool staged,
                                       const std::string& path = "",
                                       int context_lines = 3);
std::optional<FileDiff> diff_untracked_file(const Repo& repo,
                                            const std::string& rel_path);
std::vector<FileDiff> get_commit_diff(const Repo& repo,
                                      const std::string& oid,
                                      int context_lines = 3);
std::vector<FileDiff> get_tree_diff(const Repo& repo,
                                    const std::string& tree_a,
                                    const std::string& tree_b,
                                    int context_lines = 3);

std::string build_hunk_patch(const FileDiff& file_diff, size_t hunk_idx);
std::string build_line_patch(const FileDiff& file_diff,
                             size_t hunk_idx,
                             size_t line_idx,
                             bool reverse);

struct MutationResult {
  bool ok = false;
  std::string error;
  std::string op_id;
};

MutationResult stage_file(const Repo& repo, const std::string& path);
MutationResult unstage_file(const Repo& repo, const std::string& path);
MutationResult discard_file(const Repo& repo, const std::string& path, bool is_untracked);

MutationResult stage_hunk(const Repo& repo, const FileDiff& file_diff, size_t hunk_idx);
MutationResult unstage_hunk(const Repo& repo, const FileDiff& file_diff, size_t hunk_idx);
MutationResult discard_hunk(const Repo& repo, const FileDiff& file_diff, size_t hunk_idx);

MutationResult stage_line(const Repo& repo,
                          const FileDiff& file_diff,
                          size_t hunk_idx,
                          size_t line_idx);
MutationResult unstage_line(const Repo& repo,
                            const FileDiff& file_diff,
                            size_t hunk_idx,
                            size_t line_idx);

}  // namespace gitcraft
