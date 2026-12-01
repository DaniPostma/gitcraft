#pragma once

#include "core/repo.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace gitcraft {

struct RefBadge {
  enum class Kind { Head, LocalBranch, RemoteBranch, Tag };
  Kind kind = Kind::LocalBranch;
  std::string name;
};

struct GraphCell {
  std::string glyph;  // UTF-8 symbol: ●, ◆, │, ─, ╭, ╮, ╰, ╯, ├, ┤, space
  int color_idx = 0;
};

struct CommitNode {
  std::string oid;
  std::string short_oid;
  std::vector<std::string> parents;
  std::string author;
  int64_t timestamp = 0;
  std::string rel_time;
  std::string subject;
  std::vector<RefBadge> refs;
  bool is_head = false;
  bool is_merge = false;

  int lane = 0;
  std::vector<GraphCell> graph_cells;
  std::string graph_text;
};

std::vector<CommitNode> build_commit_graph(const Repo& repo, int max_count = 200);

}  // namespace gitcraft
