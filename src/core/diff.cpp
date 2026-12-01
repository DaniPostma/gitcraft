#include "core/diff.hpp"
#include "core/oplog.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace gitcraft {

namespace fs = std::filesystem;

namespace {

std::string trim_copy(std::string_view s) {
  size_t a = 0;
  while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  size_t b = s.size();
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return std::string(s.substr(a, b - a));
}

struct Token {
  std::string text;
  size_t offset = 0;
};

std::vector<Token> tokenize_line(const std::string& line) {
  std::vector<Token> tokens;
  size_t i = 0;
  while (i < line.size()) {
    unsigned char c = static_cast<unsigned char>(line[i]);
    if (std::isalnum(c) || c == '_' || c >= 0x80) {
      size_t start = i;
      while (i < line.size()) {
        unsigned char cc = static_cast<unsigned char>(line[i]);
        if (std::isalnum(cc) || cc == '_' || cc >= 0x80) {
          ++i;
        } else {
          break;
        }
      }
      tokens.push_back({line.substr(start, i - start), start});
    } else if (std::isspace(c)) {
      size_t start = i;
      while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) {
        ++i;
      }
      tokens.push_back({line.substr(start, i - start), start});
    } else {
      tokens.push_back({line.substr(i, 1), i});
      ++i;
    }
  }
  return tokens;
}

void add_inline_span(std::vector<InlineSpan>& spans, size_t start, size_t len) {
  if (len == 0) return;
  if (!spans.empty() && spans.back().start + spans.back().len == start) {
    spans.back().len += len;
  } else {
    spans.push_back({start, len});
  }
}

std::string unquote_git_path(std::string s) {
  if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
    std::string out;
    for (size_t i = 1; i + 1 < s.size(); ++i) {
      if (s[i] == '\\' && i + 2 < s.size()) {
        char esc = s[i + 1];
        if (esc == 'n') { out.push_back('\n'); ++i; continue; }
        if (esc == 't') { out.push_back('\t'); ++i; continue; }
        if (esc == '\\') { out.push_back('\\'); ++i; continue; }
        if (esc == '"') { out.push_back('"'); ++i; continue; }
        if (esc >= '0' && esc <= '7' && i + 4 < s.size()) {
          int val = 0;
          bool ok = true;
          for (int k = 1; k <= 3; ++k) {
            char oc = s[i + k];
            if (oc < '0' || oc > '7') { ok = false; break; }
            val = (val << 3) | (oc - '0');
          }
          if (ok) {
            out.push_back(static_cast<char>(val));
            i += 3;
            continue;
          }
        }
      }
      out.push_back(s[i]);
    }
    return out;
  }
  return s;
}

std::string strip_ab_prefix(std::string p) {
  p = unquote_git_path(std::move(p));
  if (p.rfind("a/", 0) == 0 || p.rfind("b/", 0) == 0) {
    return p.substr(2);
  }
  return p;
}

bool parse_hunk_header(const std::string& line, DiffHunk& hunk) {
  // Format: @@ -old_start[,old_count] +new_start[,new_count] @@[ optional context]
  if (line.rfind("@@ -", 0) != 0) return false;
  size_t pos = 4;
  size_t sp1 = line.find(' ', pos);
  if (sp1 == std::string::npos) return false;
  std::string old_part = line.substr(pos, sp1 - pos);

  if (sp1 + 1 >= line.size() || line[sp1 + 1] != '+') return false;
  size_t pos2 = sp1 + 2;
  size_t sp2 = line.find(" @@", pos2);
  if (sp2 == std::string::npos) return false;
  std::string new_part = line.substr(pos2, sp2 - pos2);

  auto parse_range = [](const std::string& part, int& start, int& count) {
    auto comma = part.find(',');
    if (comma == std::string::npos) {
      start = std::atoi(part.c_str());
      count = 1;
    } else {
      start = std::atoi(part.substr(0, comma).c_str());
      count = std::atoi(part.substr(comma + 1).c_str());
    }
  };
  parse_range(old_part, hunk.old_start, hunk.old_count);
  parse_range(new_part, hunk.new_start, hunk.new_count);
  hunk.header = line;
  return true;
}

std::string format_hunk_header(int old_start, int old_count, int new_start, int new_count,
                               const std::string& orig_header) {
  std::string tail;
  auto second_at = orig_header.find(" @@", 3);
  if (second_at != std::string::npos) {
    tail = orig_header.substr(second_at + 3);
  }
  std::ostringstream oss;
  oss << "@@ -" << old_start << "," << old_count
      << " +" << new_start << "," << new_count << " @@" << tail;
  return oss.str();
}

}  // namespace

std::vector<MyersOp> myers_diff(const std::vector<std::string>& a,
                                const std::vector<std::string>& b) {
  const int n = static_cast<int>(a.size());
  const int m = static_cast<int>(b.size());
  std::vector<MyersOp> ops;

  if (n == 0 && m == 0) return ops;
  if (n == 0) {
    for (int j = 0; j < m; ++j) ops.push_back({DiffOpKind::Insert, 0, static_cast<size_t>(j)});
    return ops;
  }
  if (m == 0) {
    for (int i = 0; i < n; ++i) ops.push_back({DiffOpKind::Delete, static_cast<size_t>(i), 0});
    return ops;
  }

  const int max_d = std::min(n + m, 2000);
  const int offset = max_d;
  std::vector<int> v(static_cast<size_t>(2 * max_d + 1), 0);
  std::vector<std::vector<int>> trace;
  trace.reserve(64);

  int found_d = -1;
  for (int d = 0; d <= max_d; ++d) {
    trace.push_back(v);
    for (int k = -d; k <= d; k += 2) {
      int x = 0;
      if (k == -d || (k != d && v[static_cast<size_t>(offset + k - 1)] < v[static_cast<size_t>(offset + k + 1)])) {
        x = v[static_cast<size_t>(offset + k + 1)];
      } else {
        x = v[static_cast<size_t>(offset + k - 1)] + 1;
      }
      int y = x - k;
      while (x < n && y < m && a[static_cast<size_t>(x)] == b[static_cast<size_t>(y)]) {
        ++x;
        ++y;
      }
      v[static_cast<size_t>(offset + k)] = x;
      if (x >= n && y >= m) {
        found_d = d;
        break;
      }
    }
    if (found_d >= 0) break;
  }

  if (found_d < 0) {
    // Fallback if edit script exceeds max_d
    for (int i = 0; i < n; ++i) ops.push_back({DiffOpKind::Delete, static_cast<size_t>(i), 0});
    for (int j = 0; j < m; ++j) ops.push_back({DiffOpKind::Insert, 0, static_cast<size_t>(j)});
    return ops;
  }

  int x = n;
  int y = m;
  for (int d = found_d; d > 0; --d) {
    const auto& prev_v = trace[static_cast<size_t>(d)];
    int k = x - y;
    int prev_k = 0;
    if (k == -d || (k != d && prev_v[static_cast<size_t>(offset + k - 1)] < prev_v[static_cast<size_t>(offset + k + 1)])) {
      prev_k = k + 1;
    } else {
      prev_k = k - 1;
    }
    int prev_x = prev_v[static_cast<size_t>(offset + prev_k)];
    int prev_y = prev_x - prev_k;

    while (x > prev_x && y > prev_y) {
      --x;
      --y;
      ops.push_back({DiffOpKind::Keep, static_cast<size_t>(x), static_cast<size_t>(y)});
    }
    if (x == prev_x) {
      --y;
      ops.push_back({DiffOpKind::Insert, static_cast<size_t>(x), static_cast<size_t>(y)});
    } else {
      --x;
      ops.push_back({DiffOpKind::Delete, static_cast<size_t>(x), static_cast<size_t>(y)});
    }
  }
  while (x > 0 && y > 0) {
    --x;
    --y;
    ops.push_back({DiffOpKind::Keep, static_cast<size_t>(x), static_cast<size_t>(y)});
  }

  std::reverse(ops.begin(), ops.end());
  return ops;
}

std::vector<FileDiff> parse_unified_diff(const std::string& raw_diff) {
  std::vector<FileDiff> files;
  std::istringstream iss(raw_diff);
  std::string line;

  FileDiff* cur_file = nullptr;
  DiffHunk* cur_hunk = nullptr;
  int old_ln = 0;
  int new_ln = 0;

  while (std::getline(iss, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();

    if (line.rfind("diff --git ", 0) == 0) {
      files.emplace_back();
      cur_file = &files.back();
      cur_hunk = nullptr;
      cur_file->raw_header_lines.push_back(line);
      // Best-effort initial path parse from "diff --git a/... b/..."
      auto b_pos = line.find(" b/", 11);
      if (b_pos != std::string::npos) {
        cur_file->old_path = strip_ab_prefix(line.substr(11, b_pos - 11));
        cur_file->new_path = strip_ab_prefix(line.substr(b_pos + 1));
      }
      continue;
    }

    if (!cur_file) {
      // Allow diffs that start directly with --- / +++ without diff --git
      if (line.rfind("--- ", 0) == 0) {
        files.emplace_back();
        cur_file = &files.back();
        cur_hunk = nullptr;
      } else {
        continue;
      }
    }

    if (!cur_hunk && line.rfind("@@ ", 0) != 0) {
      cur_file->raw_header_lines.push_back(line);
      if (line.rfind("new file mode ", 0) == 0) {
        cur_file->is_new = true;
      } else if (line.rfind("deleted file mode ", 0) == 0) {
        cur_file->is_deleted = true;
      } else if (line.rfind("rename from ", 0) == 0) {
        cur_file->is_renamed = true;
        cur_file->old_path = unquote_git_path(line.substr(12));
      } else if (line.rfind("rename to ", 0) == 0) {
        cur_file->is_renamed = true;
        cur_file->new_path = unquote_git_path(line.substr(10));
      } else if (line.rfind("Binary files ", 0) == 0 || line == "GIT binary patch") {
        cur_file->is_binary = true;
      } else if (line.rfind("--- ", 0) == 0) {
        std::string p = line.substr(4);
        if (p == "/dev/null") {
          cur_file->is_new = true;
        } else {
          cur_file->old_path = strip_ab_prefix(p);
        }
      } else if (line.rfind("+++ ", 0) == 0) {
        std::string p = line.substr(4);
        if (p == "/dev/null") {
          cur_file->is_deleted = true;
        } else {
          cur_file->new_path = strip_ab_prefix(p);
        }
      }
      continue;
    }

    if (line.rfind("@@ ", 0) == 0) {
      DiffHunk hunk;
      if (parse_hunk_header(line, hunk)) {
        cur_file->hunks.push_back(std::move(hunk));
        cur_hunk = &cur_file->hunks.back();
        old_ln = cur_hunk->old_start;
        new_ln = cur_hunk->new_start;
      }
      continue;
    }

    if (cur_hunk) {
      if (line == "\\ No newline at end of file") {
        DiffLine dl;
        dl.kind = DiffLine::Kind::NoNewline;
        dl.text = line;
        cur_hunk->lines.push_back(std::move(dl));
      } else if (!line.empty() && line[0] == '+') {
        DiffLine dl;
        dl.kind = DiffLine::Kind::Add;
        dl.new_lineno = new_ln++;
        dl.text = line.substr(1);
        cur_hunk->lines.push_back(std::move(dl));
        ++cur_file->additions;
      } else if (!line.empty() && line[0] == '-') {
        DiffLine dl;
        dl.kind = DiffLine::Kind::Del;
        dl.old_lineno = old_ln++;
        dl.text = line.substr(1);
        cur_hunk->lines.push_back(std::move(dl));
        ++cur_file->deletions;
      } else {
        DiffLine dl;
        dl.kind = DiffLine::Kind::Context;
        dl.old_lineno = old_ln++;
        dl.new_lineno = new_ln++;
        dl.text = (!line.empty() && line[0] == ' ') ? line.substr(1) : line;
        cur_hunk->lines.push_back(std::move(dl));
      }
    }
  }

  compute_word_diffs(files);
  detect_moved_blocks(files);
  return files;
}

void compute_word_diffs(std::vector<FileDiff>& files) {
  for (auto& file : files) {
    for (auto& hunk : file.hunks) {
      size_t i = 0;
      while (i < hunk.lines.size()) {
        if (hunk.lines[i].kind != DiffLine::Kind::Del) {
          ++i;
          continue;
        }
        size_t del_start = i;
        while (i < hunk.lines.size() && hunk.lines[i].kind == DiffLine::Kind::Del) {
          ++i;
        }
        size_t del_end = i;
        size_t add_start = i;
        while (i < hunk.lines.size() && hunk.lines[i].kind == DiffLine::Kind::Add) {
          ++i;
        }
        size_t add_end = i;

        size_t pairs = std::min(del_end - del_start, add_end - add_start);
        for (size_t p = 0; p < pairs; ++p) {
          DiffLine& dl = hunk.lines[del_start + p];
          DiffLine& al = hunk.lines[add_start + p];
          if (dl.text.size() > 512 || al.text.size() > 512) continue;

          auto ta = tokenize_line(dl.text);
          auto tb = tokenize_line(al.text);
          if (ta.empty() || tb.empty()) continue;

          std::vector<std::string> sa, sb;
          sa.reserve(ta.size());
          sb.reserve(tb.size());
          for (const auto& t : ta) sa.push_back(t.text);
          for (const auto& t : tb) sb.push_back(t.text);

          auto ops = myers_diff(sa, sb);
          size_t kept = 0;
          for (const auto& op : ops) {
            if (op.kind == DiffOpKind::Keep) ++kept;
          }
          size_t max_tok = std::max(ta.size(), tb.size());
          if (max_tok == 0 || static_cast<double>(kept) / static_cast<double>(max_tok) < 0.25) {
            continue;
          }
          for (const auto& op : ops) {
            if (op.kind == DiffOpKind::Delete && op.a_idx < ta.size()) {
              add_inline_span(dl.word_spans, ta[op.a_idx].offset, ta[op.a_idx].text.size());
            } else if (op.kind == DiffOpKind::Insert && op.b_idx < tb.size()) {
              add_inline_span(al.word_spans, tb[op.b_idx].offset, tb[op.b_idx].text.size());
            }
          }
        }
      }
    }
  }
}

void detect_moved_blocks(std::vector<FileDiff>& files, size_t min_lines) {
  if (min_lines < 2) min_lines = 2;

  struct BlockRef {
    size_t file_idx = 0;
    size_t hunk_idx = 0;
    size_t start_line = 0;
    size_t end_line = 0;
    std::string signature;
    int first_lineno = 0;
  };

  auto collect_blocks = [&](DiffLine::Kind target_kind) {
    std::vector<BlockRef> blocks;
    for (size_t fi = 0; fi < files.size(); ++fi) {
      for (size_t hi = 0; hi < files[fi].hunks.size(); ++hi) {
        const auto& lines = files[fi].hunks[hi].lines;
        size_t i = 0;
        while (i < lines.size()) {
          if (lines[i].kind != target_kind) {
            ++i;
            continue;
          }
          size_t start = i;
          size_t non_empty = 0;
          std::string sig;
          while (i < lines.size() && lines[i].kind == target_kind) {
            std::string trimmed = trim_copy(lines[i].text);
            if (!trimmed.empty()) {
              ++non_empty;
              sig += trimmed;
              sig.push_back('\n');
            }
            ++i;
          }
          if (non_empty >= min_lines && sig.size() >= 20) {
            int ln = target_kind == DiffLine::Kind::Del ? lines[start].old_lineno : lines[start].new_lineno;
            blocks.push_back({fi, hi, start, i, std::move(sig), ln});
          }
        }
      }
    }
    return blocks;
  };

  auto del_blocks = collect_blocks(DiffLine::Kind::Del);
  auto add_blocks = collect_blocks(DiffLine::Kind::Add);

  std::unordered_map<std::string, std::vector<size_t>> add_by_sig;
  for (size_t ai = 0; ai < add_blocks.size(); ++ai) {
    add_by_sig[add_blocks[ai].signature].push_back(ai);
  }

  std::vector<bool> add_used(add_blocks.size(), false);
  for (const auto& db : del_blocks) {
    auto it = add_by_sig.find(db.signature);
    if (it == add_by_sig.end()) continue;
    for (size_t ai : it->second) {
      if (add_used[ai]) continue;
      const auto& ab = add_blocks[ai];
      // Same exact hunk at same location isn't a move
      if (db.file_idx == ab.file_idx && db.hunk_idx == ab.hunk_idx && db.end_line == ab.start_line) {
        continue;
      }
      add_used[ai] = true;
      std::string del_file = files[db.file_idx].display_path();
      std::string add_file = files[ab.file_idx].display_path();

      for (size_t k = db.start_line; k < db.end_line; ++k) {
        files[db.file_idx].hunks[db.hunk_idx].lines[k].moved = {
            MovedInfo::Kind::MovedFrom, add_file, ab.first_lineno};
      }
      for (size_t k = ab.start_line; k < ab.end_line; ++k) {
        files[ab.file_idx].hunks[ab.hunk_idx].lines[k].moved = {
            MovedInfo::Kind::MovedTo, del_file, db.first_lineno};
      }
      break;
    }
  }
}

std::vector<FileDiff> get_working_diff(const Repo& repo,
                                       bool staged,
                                       const std::string& path,
                                       int context_lines) {
  std::vector<std::string> args = {
      "diff",
      "--no-ext-diff",
      "--no-color",
      "-U" + std::to_string(context_lines),
  };
  if (staged) args.push_back("--cached");
  if (!path.empty()) {
    args.push_back("--");
    args.push_back(path);
  }
  auto res = repo.git(args);
  if (!res.ok()) return {};
  return parse_unified_diff(res.stdout_str);
}

std::optional<FileDiff> diff_untracked_file(const Repo& repo, const std::string& rel_path) {
  fs::path full = repo.worktree_root / rel_path;
  std::error_code ec;
  if (!fs::is_regular_file(full, ec)) return std::nullopt;

  std::ifstream ifs(full, std::ios::binary);
  if (!ifs) return std::nullopt;

  std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
  if (content.find('\0') != std::string::npos) {
    FileDiff fd;
    fd.new_path = rel_path;
    fd.is_new = true;
    fd.is_untracked = true;
    fd.is_binary = true;
    return fd;
  }

  FileDiff fd;
  fd.new_path = rel_path;
  fd.is_new = true;
  fd.is_untracked = true;
  fd.raw_header_lines = {
      "diff --git a/" + rel_path + " b/" + rel_path,
      "new file mode 100644",
      "--- /dev/null",
      "+++ b/" + rel_path,
  };

  DiffHunk hunk;
  hunk.old_start = 0;
  hunk.old_count = 0;
  hunk.new_start = 1;

  std::istringstream iss(content);
  std::string line;
  int ln = 1;
  while (std::getline(iss, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    DiffLine dl;
    dl.kind = DiffLine::Kind::Add;
    dl.new_lineno = ln++;
    dl.text = std::move(line);
    hunk.lines.push_back(std::move(dl));
    ++fd.additions;
  }
  hunk.new_count = static_cast<int>(hunk.lines.size());
  hunk.header = "@@ -0,0 +1," + std::to_string(hunk.new_count) + " @@";
  fd.hunks.push_back(std::move(hunk));
  return fd;
}

std::vector<FileDiff> get_commit_diff(const Repo& repo, const std::string& oid, int context_lines) {
  auto res = repo.git({
      "show",
      "--no-ext-diff",
      "--no-color",
      "--format=",
      "-U" + std::to_string(context_lines),
      oid,
  });
  if (!res.ok()) return {};
  return parse_unified_diff(res.stdout_str);
}

std::vector<FileDiff> get_tree_diff(const Repo& repo,
                                    const std::string& tree_a,
                                    const std::string& tree_b,
                                    int context_lines) {
  auto res = repo.git({
      "diff",
      "--no-ext-diff",
      "--no-color",
      "-U" + std::to_string(context_lines),
      tree_a,
      tree_b,
  });
  if (!res.ok()) return {};
  return parse_unified_diff(res.stdout_str);
}

std::string build_hunk_patch(const FileDiff& file_diff, size_t hunk_idx) {
  if (hunk_idx >= file_diff.hunks.size()) return {};
  const auto& hunk = file_diff.hunks[hunk_idx];

  std::ostringstream oss;
  for (const auto& h : file_diff.raw_header_lines) {
    oss << h << "\n";
  }
  oss << hunk.header << "\n";
  for (const auto& l : hunk.lines) {
    switch (l.kind) {
      case DiffLine::Kind::Context: oss << ' ' << l.text << '\n'; break;
      case DiffLine::Kind::Add: oss << '+' << l.text << '\n'; break;
      case DiffLine::Kind::Del: oss << '-' << l.text << '\n'; break;
      case DiffLine::Kind::NoNewline: oss << l.text << '\n'; break;
    }
  }
  return oss.str();
}

std::string build_line_patch(const FileDiff& file_diff,
                             size_t hunk_idx,
                             size_t line_idx,
                             bool reverse) {
  if (hunk_idx >= file_diff.hunks.size()) return {};
  const auto& hunk = file_diff.hunks[hunk_idx];
  if (line_idx >= hunk.lines.size()) return {};
  const auto& target = hunk.lines[line_idx];
  if (target.kind != DiffLine::Kind::Add && target.kind != DiffLine::Kind::Del) {
    return {};
  }

  std::vector<std::string> body;
  int old_count = 0;
  int new_count = 0;

  for (size_t i = 0; i < hunk.lines.size(); ++i) {
    const auto& l = hunk.lines[i];
    if (l.kind == DiffLine::Kind::NoNewline) {
      if (!body.empty()) body.push_back(l.text);
      continue;
    }
    if (l.kind == DiffLine::Kind::Context) {
      body.push_back(" " + l.text);
      ++old_count;
      ++new_count;
    } else if (i == line_idx) {
      if (l.kind == DiffLine::Kind::Add) {
        body.push_back("+" + l.text);
        ++new_count;
      } else {
        body.push_back("-" + l.text);
        ++old_count;
      }
    } else {
      if (!reverse) {
        // Forward apply against old side: unselected Del stays Context, unselected Add omitted
        if (l.kind == DiffLine::Kind::Del) {
          body.push_back(" " + l.text);
          ++old_count;
          ++new_count;
        }
      } else {
        // Reverse apply against new side: unselected Add stays Context, unselected Del omitted
        if (l.kind == DiffLine::Kind::Add) {
          body.push_back(" " + l.text);
          ++old_count;
          ++new_count;
        }
      }
    }
  }

  std::ostringstream oss;
  for (const auto& h : file_diff.raw_header_lines) {
    oss << h << "\n";
  }
  int old_start = (old_count == 0 && hunk.old_start > 0) ? hunk.old_start - 1 : hunk.old_start;
  int new_start = (new_count == 0 && hunk.new_start > 0) ? hunk.new_start - 1 : hunk.new_start;
  if (hunk.old_start == 0) old_start = 0;
  if (hunk.new_start == 0) new_start = 0;
  oss << format_hunk_header(old_start, old_count, new_start, new_count, hunk.header) << "\n";
  for (const auto& bl : body) {
    oss << bl << "\n";
  }
  return oss.str();
}

namespace {

MutationResult apply_patch_cmd(const Repo& repo,
                               const std::string& patch,
                               std::vector<std::string> apply_args,
                               const std::string& action,
                               const std::string& summary) {
  MutationResult mr;
  if (patch.empty()) {
    mr.error = "Empty patch";
    return mr;
  }
  std::string err;
  auto op = oplog::snapshot(repo, action, summary, false, "", &err);
  if (!op) {
    mr.error = "Snapshot failed: " + err;
    return mr;
  }
  mr.op_id = op->id;

  ProcessOptions opts;
  opts.stdin_data = patch;
  auto res = repo.git(apply_args, opts);
  if (!res.ok()) {
    mr.error = res.stderr_str.empty() ? "git apply failed" : res.stderr_str;
    return mr;
  }
  mr.ok = true;
  return mr;
}

}  // namespace

MutationResult stage_file(const Repo& repo, const std::string& path) {
  MutationResult mr;
  std::string err;
  auto op = oplog::snapshot(repo, "stage", "Stage " + path, false, "", &err);
  if (!op) {
    mr.error = "Snapshot failed: " + err;
    return mr;
  }
  mr.op_id = op->id;
  auto res = repo.git({"add", "-A", "--", path});
  if (!res.ok()) {
    mr.error = res.stderr_str;
    return mr;
  }
  mr.ok = true;
  return mr;
}

MutationResult unstage_file(const Repo& repo, const std::string& path) {
  MutationResult mr;
  std::string err;
  auto op = oplog::snapshot(repo, "unstage", "Unstage " + path, false, "", &err);
  if (!op) {
    mr.error = "Snapshot failed: " + err;
    return mr;
  }
  mr.op_id = op->id;
  auto hi = repo.head_info();
  ProcessResult res;
  if (hi.unborn) {
    res = repo.git({"rm", "--cached", "-f", "--", path});
  } else {
    res = repo.git({"reset", "-q", "HEAD", "--", path});
  }
  if (!res.ok()) {
    mr.error = res.stderr_str;
    return mr;
  }
  mr.ok = true;
  return mr;
}

MutationResult discard_file(const Repo& repo, const std::string& path, bool is_untracked) {
  MutationResult mr;
  std::string err;
  auto op = oplog::snapshot(repo, "discard", "Discard " + path, false, "", &err);
  if (!op) {
    mr.error = "Snapshot failed: " + err;
    return mr;
  }
  mr.op_id = op->id;
  if (is_untracked) {
    std::error_code ec;
    fs::remove_all(repo.worktree_root / path, ec);
    if (ec) {
      mr.error = ec.message();
      return mr;
    }
    mr.ok = true;
    return mr;
  }
  auto res = repo.git({"checkout", "--", path});
  if (!res.ok()) {
    mr.error = res.stderr_str;
    return mr;
  }
  mr.ok = true;
  return mr;
}

MutationResult stage_hunk(const Repo& repo, const FileDiff& file_diff, size_t hunk_idx) {
  return apply_patch_cmd(
      repo,
      build_hunk_patch(file_diff, hunk_idx),
      {"apply", "--cached", "--whitespace=nowarn", "-"},
      "stage-hunk",
      "Stage hunk in " + file_diff.display_path());
}

MutationResult unstage_hunk(const Repo& repo, const FileDiff& file_diff, size_t hunk_idx) {
  return apply_patch_cmd(
      repo,
      build_hunk_patch(file_diff, hunk_idx),
      {"apply", "--cached", "-R", "--whitespace=nowarn", "-"},
      "unstage-hunk",
      "Unstage hunk in " + file_diff.display_path());
}

MutationResult discard_hunk(const Repo& repo, const FileDiff& file_diff, size_t hunk_idx) {
  return apply_patch_cmd(
      repo,
      build_hunk_patch(file_diff, hunk_idx),
      {"apply", "-R", "--whitespace=nowarn", "-"},
      "discard-hunk",
      "Discard hunk in " + file_diff.display_path());
}

MutationResult stage_line(const Repo& repo,
                          const FileDiff& file_diff,
                          size_t hunk_idx,
                          size_t line_idx) {
  return apply_patch_cmd(
      repo,
      build_line_patch(file_diff, hunk_idx, line_idx, false),
      {"apply", "--cached", "--whitespace=nowarn", "-"},
      "stage-line",
      "Stage line in " + file_diff.display_path());
}

MutationResult unstage_line(const Repo& repo,
                            const FileDiff& file_diff,
                            size_t hunk_idx,
                            size_t line_idx) {
  return apply_patch_cmd(
      repo,
      build_line_patch(file_diff, hunk_idx, line_idx, true),
      {"apply", "--cached", "-R", "--whitespace=nowarn", "-"},
      "unstage-line",
      "Unstage line in " + file_diff.display_path());
}

}  // namespace gitcraft
