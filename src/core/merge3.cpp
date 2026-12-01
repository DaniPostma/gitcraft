#include "core/merge3.hpp"
#include "core/oplog.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <unistd.h>

namespace gitcraft {

namespace fs = std::filesystem;

namespace {

std::vector<std::string> split_lines(const std::string& content) {
  std::vector<std::string> lines;
  std::istringstream iss(content);
  std::string line;
  while (std::getline(iss, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    lines.push_back(std::move(line));
  }
  return lines;
}

bool starts_with(const std::string& s, const char* prefix) {
  return s.rfind(prefix, 0) == 0;
}

std::vector<std::string> extract_base_from_stage1(const std::vector<std::string>& stage1_lines,
                                                  const std::vector<std::string>& before_ctx,
                                                  const std::vector<std::string>& after_ctx) {
  if (stage1_lines.empty()) return {};
  size_t start_idx = 0;
  if (!before_ctx.empty()) {
    const std::string& anchor = before_ctx.back();
    for (size_t i = 0; i < stage1_lines.size(); ++i) {
      if (stage1_lines[i] == anchor) {
        start_idx = i + 1;
        break;
      }
    }
  }
  size_t end_idx = stage1_lines.size();
  if (!after_ctx.empty()) {
    const std::string& anchor = after_ctx.front();
    for (size_t i = start_idx; i < stage1_lines.size(); ++i) {
      if (stage1_lines[i] == anchor) {
        end_idx = i;
        break;
      }
    }
  }
  if (start_idx <= end_idx && end_idx <= stage1_lines.size()) {
    return std::vector<std::string>(stage1_lines.begin() + static_cast<ptrdiff_t>(start_idx),
                                    stage1_lines.begin() + static_cast<ptrdiff_t>(end_idx));
  }
  return {};
}

}  // namespace

std::vector<std::string> MergeConflict::resolved_lines() const {
  switch (resolution) {
    case ConflictResolution::Ours:
      return ours_lines;
    case ConflictResolution::Theirs:
      return theirs_lines;
    case ConflictResolution::Base:
      return base_lines;
    case ConflictResolution::BothOursFirst: {
      std::vector<std::string> out = ours_lines;
      out.insert(out.end(), theirs_lines.begin(), theirs_lines.end());
      return out;
    }
    case ConflictResolution::BothTheirsFirst: {
      std::vector<std::string> out = theirs_lines;
      out.insert(out.end(), ours_lines.begin(), ours_lines.end());
      return out;
    }
    case ConflictResolution::Custom:
      return custom_lines;
    case ConflictResolution::Unresolved:
    default: {
      std::vector<std::string> out;
      out.push_back("<<<<<<< " + ours_label);
      out.insert(out.end(), ours_lines.begin(), ours_lines.end());
      if (!base_lines.empty()) {
        out.push_back("||||||| base");
        out.insert(out.end(), base_lines.begin(), base_lines.end());
      }
      out.push_back("=======");
      out.insert(out.end(), theirs_lines.begin(), theirs_lines.end());
      out.push_back(">>>>>>> " + theirs_label);
      return out;
    }
  }
}

size_t MergeDocument::conflict_count() const {
  size_t n = 0;
  for (const auto& seg : segments) {
    if (seg.is_conflict) ++n;
  }
  return n;
}

size_t MergeDocument::unresolved_count() const {
  size_t n = 0;
  for (const auto& seg : segments) {
    if (seg.is_conflict && seg.conflict.resolution == ConflictResolution::Unresolved) ++n;
  }
  return n;
}

void MergeDocument::resolve(size_t conflict_idx, ConflictResolution res) {
  size_t cur = 0;
  for (auto& seg : segments) {
    if (!seg.is_conflict) continue;
    if (cur == conflict_idx) {
      seg.conflict.resolution = res;
      return;
    }
    ++cur;
  }
}

void MergeDocument::resolve_all(ConflictResolution res) {
  for (auto& seg : segments) {
    if (seg.is_conflict) {
      seg.conflict.resolution = res;
    }
  }
}

std::string MergeDocument::render() const {
  std::ostringstream oss;
  for (const auto& seg : segments) {
    if (!seg.is_conflict) {
      for (const auto& l : seg.context_lines) {
        oss << l << "\n";
      }
    } else {
      for (const auto& l : seg.conflict.resolved_lines()) {
        oss << l << "\n";
      }
    }
  }
  return oss.str();
}

std::optional<MergeDocument> parse_conflict_file(const Repo& repo, const std::string& rel_path) {
  fs::path full = repo.worktree_root / rel_path;
  std::ifstream ifs(full);
  if (!ifs) return std::nullopt;
  std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
  auto lines = split_lines(content);

  // Fetch stage 1 common ancestor for 3-way enrichment when diff3 markers aren't present
  std::vector<std::string> stage1_lines;
  auto s1 = repo.git({"show", ":1:" + rel_path});
  if (s1.ok()) {
    stage1_lines = split_lines(s1.stdout_str);
  }

  MergeDocument doc;
  doc.path = rel_path;

  std::vector<std::string> ctx_buf;
  size_t i = 0;
  while (i < lines.size()) {
    if (starts_with(lines[i], "<<<<<<<")) {
      if (!ctx_buf.empty()) {
        MergeSegment seg;
        seg.is_conflict = false;
        seg.context_lines = std::move(ctx_buf);
        doc.segments.push_back(std::move(seg));
        ctx_buf.clear();
      }

      MergeConflict mc;
      mc.start_line = static_cast<int>(i + 1);
      mc.ours_label = lines[i].size() > 8 ? lines[i].substr(8) : "HEAD";
      ++i;

      enum class Section { Ours, Base, Theirs } sec = Section::Ours;
      bool saw_base = false;
      while (i < lines.size() && !starts_with(lines[i], ">>>>>>>")) {
        if (starts_with(lines[i], "|||||||")) {
          sec = Section::Base;
          saw_base = true;
        } else if (starts_with(lines[i], "=======")) {
          sec = Section::Theirs;
        } else {
          if (sec == Section::Ours) mc.ours_lines.push_back(lines[i]);
          else if (sec == Section::Base) mc.base_lines.push_back(lines[i]);
          else mc.theirs_lines.push_back(lines[i]);
        }
        ++i;
      }
      if (i < lines.size() && starts_with(lines[i], ">>>>>>>")) {
        mc.theirs_label = lines[i].size() > 8 ? lines[i].substr(8) : "incoming";
        ++i;
      }

      // Look ahead for trailing context to help match stage :1: base
      std::vector<std::string> after_ctx;
      for (size_t k = i; k < lines.size() && !starts_with(lines[k], "<<<<<<<") && after_ctx.size() < 2; ++k) {
        after_ctx.push_back(lines[k]);
      }
      if (!saw_base && !stage1_lines.empty()) {
        std::vector<std::string> before_ctx;
        if (!doc.segments.empty() && !doc.segments.back().is_conflict) {
          before_ctx = doc.segments.back().context_lines;
        }
        mc.base_lines = extract_base_from_stage1(stage1_lines, before_ctx, after_ctx);
      }

      MergeSegment seg;
      seg.is_conflict = true;
      seg.conflict = std::move(mc);
      doc.segments.push_back(std::move(seg));
    } else {
      ctx_buf.push_back(lines[i]);
      ++i;
    }
  }

  if (!ctx_buf.empty()) {
    MergeSegment seg;
    seg.is_conflict = false;
    seg.context_lines = std::move(ctx_buf);
    doc.segments.push_back(std::move(seg));
  }

  return doc;
}

MergeSaveResult save_and_stage_merge(const Repo& repo, const MergeDocument& doc) {
  MergeSaveResult res;
  if (doc.unresolved_count() > 0) {
    res.error = "File still has " + std::to_string(doc.unresolved_count()) + " unresolved conflict(s)";
    return res;
  }

  std::string snap_err;
  auto op = oplog::snapshot(repo, "merge-resolve", "Resolve conflicts in " + doc.path, false, "", &snap_err);
  if (!op) {
    res.error = "Snapshot failed: " + snap_err;
    return res;
  }
  res.op_id = op->id;

  fs::path full = repo.worktree_root / doc.path;
  fs::path tmp = full;
  tmp += ".gitcraft_tmp." + std::to_string(::getpid());
  {
    std::ofstream ofs(tmp, std::ios::trunc);
    if (!ofs) {
      res.error = "Failed to open temporary file for writing";
      return res;
    }
    ofs << doc.render();
    ofs.flush();
    if (!ofs) {
      res.error = "Failed to write resolved content";
      return res;
    }
  }
  std::error_code ec;
  fs::rename(tmp, full, ec);
  if (ec) {
    fs::remove(tmp, ec);
    res.error = "Failed to replace resolved file: " + ec.message();
    return res;
  }

  auto add_res = repo.git({"add", "--", doc.path});
  if (!add_res.ok()) {
    res.error = add_res.stderr_str;
    return res;
  }
  res.ok = true;
  return res;
}

}  // namespace gitcraft
