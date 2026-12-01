#include "core/git_graph.hpp"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <sstream>
#include <string_view>
#include <unordered_map>

namespace gitcraft {

namespace {

std::string trim(std::string_view s) {
  size_t start = 0;
  while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
    ++start;
  }
  size_t end = s.size();
  while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
    --end;
  }
  return std::string(s.substr(start, end - start));
}

std::vector<std::string> split_char(std::string_view s, char delim) {
  std::vector<std::string> out;
  size_t pos = 0;
  while (pos <= s.size()) {
    size_t next = s.find(delim, pos);
    if (next == std::string_view::npos) {
      out.emplace_back(s.substr(pos));
      break;
    }
    out.emplace_back(s.substr(pos, next - pos));
    pos = next + 1;
  }
  return out;
}

void parse_decorations(std::string_view dec, CommitNode& node) {
  if (dec.empty()) return;
  size_t pos = 0;
  while (pos < dec.size()) {
    size_t comma = dec.find(',', pos);
    std::string item = trim(comma == std::string_view::npos ? dec.substr(pos) : dec.substr(pos, comma - pos));
    if (!item.empty()) {
      if (item == "HEAD") {
        node.is_head = true;
        node.refs.push_back({RefBadge::Kind::Head, "HEAD"});
      } else if (item.rfind("HEAD -> ", 0) == 0) {
        node.is_head = true;
        node.refs.push_back({RefBadge::Kind::Head, "HEAD"});
        node.refs.push_back({RefBadge::Kind::LocalBranch, item.substr(8)});
      } else if (item.rfind("tag: ", 0) == 0) {
        node.refs.push_back({RefBadge::Kind::Tag, item.substr(5)});
      } else if (item.find('/') != std::string::npos) {
        node.refs.push_back({RefBadge::Kind::RemoteBranch, item});
      } else {
        node.refs.push_back({RefBadge::Kind::LocalBranch, item});
      }
    }
    if (comma == std::string_view::npos) break;
    pos = comma + 1;
  }
}

struct LaneEntry {
  std::string expected_oid;
  int color_idx = 0;
};

}  // namespace

std::vector<CommitNode> build_commit_graph(const Repo& repo, int max_count) {
  std::vector<CommitNode> nodes;
  if (max_count <= 0) return nodes;

  auto hi = repo.head_info();
  if (hi.unborn) return nodes;

  auto res = repo.git({
      "log",
      "--exclude=refs/gitcraft/*",
      "--all",
      "--topo-order",
      "--max-count=" + std::to_string(max_count),
      "--format=%H%x1f%h%x1f%P%x1f%an%x1f%at%x1f%ar%x1f%D%x1f%s%x1e",
  });
  if (!res.ok()) return nodes;

  const std::string& out = res.stdout_str;
  size_t start = 0;
  while (start < out.size()) {
    size_t rec_end = out.find('\x1e', start);
    std::string_view rec = rec_end == std::string::npos
                               ? std::string_view(out).substr(start)
                               : std::string_view(out).substr(start, rec_end - start);
    start = (rec_end == std::string::npos) ? out.size() : rec_end + 1;

    while (!rec.empty() && (rec.front() == '\n' || rec.front() == '\r')) rec.remove_prefix(1);
    if (rec.empty()) continue;

    auto fields = split_char(rec, '\x1f');
    if (fields.size() < 8) continue;

    CommitNode node;
    node.oid = fields[0];
    node.short_oid = fields[1];
    if (!fields[2].empty()) {
      std::istringstream pss(fields[2]);
      std::string p;
      while (pss >> p) node.parents.push_back(std::move(p));
    }
    node.is_merge = node.parents.size() > 1;
    node.author = fields[3];
    node.timestamp = std::strtoll(fields[4].c_str(), nullptr, 10);
    node.rel_time = fields[5];
    parse_decorations(fields[6], node);
    if (!hi.oid.empty() && node.oid == hi.oid) {
      node.is_head = true;
    }
    node.subject = trim(fields[7]);
    nodes.push_back(std::move(node));
  }

  // Assign topological Unicode lanes
  std::vector<std::optional<LaneEntry>> lanes;
  int next_color = 0;

  for (auto& node : nodes) {
    int my_lane = -1;
    int my_color = 0;
    std::vector<int> matching_lanes;
    for (int i = 0; i < static_cast<int>(lanes.size()); ++i) {
      if (lanes[i] && lanes[i]->expected_oid == node.oid) {
        if (my_lane == -1) {
          my_lane = i;
          my_color = lanes[i]->color_idx;
        }
        matching_lanes.push_back(i);
      }
    }

    if (my_lane == -1) {
      // Find an empty slot or append
      for (int i = 0; i < static_cast<int>(lanes.size()); ++i) {
        if (!lanes[i]) {
          my_lane = i;
          break;
        }
      }
      if (my_lane == -1) {
        my_lane = static_cast<int>(lanes.size());
        lanes.emplace_back(std::nullopt);
      }
      my_color = next_color++ % 6;
    }

    node.lane = my_lane;
    const int width_before = static_cast<int>(lanes.size());

    // Render commit row
    std::vector<GraphCell> row(static_cast<size_t>(width_before), GraphCell{" ", 0});
    for (int i = 0; i < width_before; ++i) {
      if (i == my_lane) {
        std::string sym = node.is_head ? "◉" : (node.is_merge ? "◆" : "●");
        row[i] = GraphCell{sym, my_color};
      } else if (lanes[i]) {
        bool merging_into_me =
            std::find(matching_lanes.begin(), matching_lanes.end(), i) != matching_lanes.end();
        if (merging_into_me) {
          row[i] = GraphCell{"╯", lanes[i]->color_idx};
          for (int k = my_lane + 1; k < i; ++k) {
            if (!lanes[k]) {
              row[k] = GraphCell{"─", lanes[i]->color_idx};
            }
          }
        } else {
          row[i] = GraphCell{"│", lanes[i]->color_idx};
        }
      }
    }

    // Update lanes for next (older) commit
    for (int idx : matching_lanes) {
      if (idx != my_lane) {
        lanes[idx].reset();
      }
    }

    if (node.parents.empty()) {
      lanes[my_lane].reset();
    } else {
      lanes[my_lane] = LaneEntry{node.parents[0], my_color};
      for (size_t p = 1; p < node.parents.size(); ++p) {
        const std::string& p_oid = node.parents[p];
        bool already_tracked = false;
        for (const auto& le : lanes) {
          if (le && le->expected_oid == p_oid) {
            already_tracked = true;
            break;
          }
        }
        if (!already_tracked) {
          int slot = -1;
          for (int i = my_lane + 1; i < static_cast<int>(lanes.size()); ++i) {
            if (!lanes[i]) {
              slot = i;
              break;
            }
          }
          if (slot == -1) {
            slot = static_cast<int>(lanes.size());
            lanes.emplace_back(std::nullopt);
            row.push_back(GraphCell{" ", 0});
          }
          int branch_color = next_color++ % 6;
          lanes[slot] = LaneEntry{p_oid, branch_color};
          if (slot < static_cast<int>(row.size())) {
            row[slot] = GraphCell{"╮", branch_color};
            for (int k = my_lane + 1; k < slot; ++k) {
              if (row[k].glyph == " ") {
                row[k] = GraphCell{"─", branch_color};
              }
            }
          }
        }
      }
    }

    // Trim trailing empty lanes
    while (!lanes.empty() && !lanes.back().has_value()) {
      lanes.pop_back();
    }

    // Build compact cell sequence (2 columns per lane: symbol + connector/space)
    for (size_t i = 0; i < row.size(); ++i) {
      node.graph_cells.push_back(row[i]);
      node.graph_text += row[i].glyph;
      if (i + 1 < row.size()) {
        bool connect = (row[i + 1].glyph == "─" || row[i + 1].glyph == "╮" ||
                        row[i + 1].glyph == "╯" || row[i].glyph == "─");
        if (connect && (row[i].glyph == "●" || row[i].glyph == "◆" || row[i].glyph == "◉" ||
                        row[i].glyph == "─" || row[i].glyph == "│")) {
          int c = (row[i + 1].glyph == "─" || row[i + 1].glyph == "╮" || row[i + 1].glyph == "╯")
                      ? row[i + 1].color_idx
                      : row[i].color_idx;
          node.graph_cells.push_back(GraphCell{"─", c});
          node.graph_text += "─";
        } else {
          node.graph_cells.push_back(GraphCell{" ", 0});
          node.graph_text += " ";
        }
      }
    }
    // Trim trailing spaces from graph_cells/graph_text while keeping at least 1 cell
    while (node.graph_cells.size() > 1 && node.graph_cells.back().glyph == " ") {
      node.graph_cells.pop_back();
      if (!node.graph_text.empty() && node.graph_text.back() == ' ') {
        node.graph_text.pop_back();
      }
    }
  }

  return nodes;
}

}  // namespace gitcraft
