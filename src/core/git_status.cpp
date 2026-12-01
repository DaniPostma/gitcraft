#include "core/git_status.hpp"

#include <cstdlib>
#include <string_view>

namespace gitcraft {

namespace {

std::string_view after_n_spaces(std::string_view s, int n) {
  size_t pos = 0;
  for (int i = 0; i < n; ++i) {
    size_t sp = s.find(' ', pos);
    if (sp == std::string_view::npos) return {};
    pos = sp + 1;
  }
  return s.substr(pos);
}

std::string_view nth_field(std::string_view s, int idx) {
  size_t pos = 0;
  for (int i = 0; i < idx; ++i) {
    size_t sp = s.find(' ', pos);
    if (sp == std::string_view::npos) return {};
    pos = sp + 1;
  }
  size_t end = s.find(' ', pos);
  return end == std::string_view::npos ? s.substr(pos) : s.substr(pos, end - pos);
}

}  // namespace

RepoStatus get_status(const Repo& repo) {
  RepoStatus status;
  status.op_state = repo.op_state();

  auto res = repo.git({"status", "--porcelain=v2", "--branch", "-z", "-uall"});
  if (!res.ok()) {
    auto hi = repo.head_info();
    status.branch = hi.detached ? "(detached)" : hi.branch;
    status.head_oid = hi.oid;
    status.detached = hi.detached;
    status.unborn = hi.unborn;
    return status;
  }

  const std::string& out = res.stdout_str;
  std::vector<std::string_view> records;
  size_t start = 0;
  while (start < out.size()) {
    size_t nul = out.find('\0', start);
    if (nul == std::string::npos) {
      if (start < out.size()) {
        records.emplace_back(out.data() + start, out.size() - start);
      }
      break;
    }
    records.emplace_back(out.data() + start, nul - start);
    start = nul + 1;
  }

  for (size_t i = 0; i < records.size(); ++i) {
    std::string_view rec = records[i];
    if (rec.empty()) continue;

    if (rec.rfind("# ", 0) == 0) {
      if (rec.rfind("# branch.oid ", 0) == 0) {
        std::string_view val = rec.substr(13);
        if (val == "(initial)") {
          status.unborn = true;
          status.head_oid.clear();
        } else {
          status.head_oid = std::string(val);
        }
      } else if (rec.rfind("# branch.head ", 0) == 0) {
        std::string_view val = rec.substr(14);
        if (val == "(detached)") {
          status.detached = true;
          status.branch = "(detached)";
        } else {
          status.branch = std::string(val);
        }
      } else if (rec.rfind("# branch.upstream ", 0) == 0) {
        status.upstream = std::string(rec.substr(18));
      } else if (rec.rfind("# branch.ab ", 0) == 0) {
        std::string_view ab = rec.substr(12);
        auto sp = ab.find(' ');
        if (sp != std::string_view::npos) {
          std::string a_str(ab.substr(0, sp));
          std::string b_str(ab.substr(sp + 1));
          status.ahead = std::abs(std::atoi(a_str.c_str()));
          status.behind = std::abs(std::atoi(b_str.c_str()));
        }
      }
      continue;
    }

    char kind = rec[0];
    if (kind == '1') {
      std::string_view xy = nth_field(rec, 1);
      std::string_view path = after_n_spaces(rec, 8);
      if (xy.size() == 2 && !path.empty()) {
        FileStatus fs;
        fs.path = std::string(path);
        fs.index_status = xy[0];
        fs.worktree_status = xy[1];
        if (fs.has_staged()) ++status.staged_count;
        if (fs.has_unstaged()) ++status.unstaged_count;
        status.files.push_back(std::move(fs));
      }
    } else if (kind == '2') {
      std::string_view xy = nth_field(rec, 1);
      std::string_view path = after_n_spaces(rec, 9);
      std::string orig_path;
      if (i + 1 < records.size()) {
        orig_path = std::string(records[++i]);
      }
      if (xy.size() == 2 && !path.empty()) {
        FileStatus fs;
        fs.path = std::string(path);
        fs.orig_path = std::move(orig_path);
        fs.index_status = xy[0];
        fs.worktree_status = xy[1];
        fs.is_renamed = true;
        if (fs.has_staged()) ++status.staged_count;
        if (fs.has_unstaged()) ++status.unstaged_count;
        status.files.push_back(std::move(fs));
      }
    } else if (kind == 'u') {
      std::string_view xy = nth_field(rec, 1);
      std::string_view path = after_n_spaces(rec, 10);
      if (xy.size() == 2 && !path.empty()) {
        FileStatus fs;
        fs.path = std::string(path);
        fs.index_status = xy[0];
        fs.worktree_status = xy[1];
        fs.is_conflicted = true;
        ++status.conflicted_count;
        status.files.push_back(std::move(fs));
      }
    } else if (kind == '?') {
      std::string_view path = after_n_spaces(rec, 1);
      if (!path.empty()) {
        FileStatus fs;
        fs.path = std::string(path);
        fs.index_status = '?';
        fs.worktree_status = '?';
        fs.is_untracked = true;
        ++status.untracked_count;
        status.files.push_back(std::move(fs));
      }
    }
  }

  return status;
}

}  // namespace gitcraft
