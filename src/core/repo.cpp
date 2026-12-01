#include "core/repo.hpp"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <unistd.h>

namespace gitcraft {

namespace fs = std::filesystem;

namespace {

std::string trim_trailing_newlines(std::string s) {
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) {
    s.pop_back();
  }
  return s;
}

fs::path resolve_git_path(const fs::path& base, const std::string& raw) {
  fs::path p(raw);
  if (p.is_relative()) {
    p = base / p;
  }
  std::error_code ec;
  fs::path canon = fs::weakly_canonical(p, ec);
  return ec ? p.lexically_normal() : canon;
}

bool has_env_key(const std::vector<std::pair<std::string, std::string>>& env,
                 const std::string& key) {
  for (const auto& [k, _] : env) {
    if (k == key) return true;
  }
  return false;
}

}  // namespace

std::string to_string(RepoOpState state) {
  switch (state) {
    case RepoOpState::None: return "clean";
    case RepoOpState::Merge: return "MERGE";
    case RepoOpState::Rebase: return "REBASE";
    case RepoOpState::CherryPick: return "CHERRY-PICK";
    case RepoOpState::Revert: return "REVERT";
    case RepoOpState::Bisect: return "BISECT";
  }
  return "clean";
}

ScopedLockFile::~ScopedLockFile() {
  release();
}

ScopedLockFile::ScopedLockFile(ScopedLockFile&& other) noexcept
    : path_(std::move(other.path_)), locked_(other.locked_) {
  other.locked_ = false;
}

ScopedLockFile& ScopedLockFile::operator=(ScopedLockFile&& other) noexcept {
  if (this != &other) {
    release();
    path_ = std::move(other.path_);
    locked_ = other.locked_;
    other.locked_ = false;
  }
  return *this;
}

void ScopedLockFile::release() {
  if (locked_) {
    std::error_code ec;
    fs::remove(path_, ec);
    locked_ = false;
  }
}

std::optional<ScopedLockFile> ScopedLockFile::acquire(const fs::path& lock_path,
                                                      std::string* err) {
  std::error_code ec;
  fs::create_directories(lock_path.parent_path(), ec);

  for (int attempt = 0; attempt < 2; ++attempt) {
    int fd = ::open(lock_path.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (fd >= 0) {
      std::string pid_str = std::to_string(::getpid()) + "\n";
      (void)::write(fd, pid_str.data(), pid_str.size());
      ::close(fd);
      ScopedLockFile lf;
      lf.path_ = lock_path;
      lf.locked_ = true;
      return lf;
    }
    if (errno == EEXIST && attempt == 0) {
      std::ifstream ifs(lock_path);
      long long pid_val = 0;
      if (ifs >> pid_val && pid_val > 0) {
        if (::kill(static_cast<pid_t>(pid_val), 0) == -1 && errno == ESRCH) {
          fs::remove(lock_path, ec);
          continue;
        }
      }
    }
    break;
  }
  if (err) {
    *err = "Could not acquire lockfile " + lock_path.string() + ": " + std::strerror(errno);
  }
  return std::nullopt;
}

std::optional<Repo> Repo::discover(const fs::path& start_dir, std::string* err) {
  std::error_code ec;
  fs::path base = start_dir.empty() ? fs::current_path(ec) : fs::weakly_canonical(start_dir, ec);
  if (ec || !fs::exists(base, ec)) {
    if (err) *err = "Start directory does not exist: " + start_dir.string();
    return std::nullopt;
  }
  if (fs::is_regular_file(base, ec)) {
    base = base.parent_path();
  }

  ProcessOptions opts;
  opts.cwd = base.string();
  opts.unset_env = {"GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE"};

  auto check = run_process(
      {"git", "rev-parse", "--is-bare-repository", "--git-dir", "--git-common-dir"}, opts);
  if (!check.ok()) {
    if (err) {
      *err = check.stderr_str.empty() ? "Not a git repository" : trim_trailing_newlines(check.stderr_str);
    }
    return std::nullopt;
  }

  std::vector<std::string> lines;
  std::istringstream iss(check.stdout_str);
  std::string line;
  while (std::getline(iss, line)) {
    lines.push_back(trim_trailing_newlines(line));
  }
  if (lines.size() < 3) {
    if (err) *err = "Unexpected git rev-parse output";
    return std::nullopt;
  }

  Repo repo;
  repo.is_bare = (lines[0] == "true");
  repo.git_dir = resolve_git_path(base, lines[1]);
  repo.git_common_dir = resolve_git_path(base, lines[2]);
  repo.is_linked_worktree = (repo.git_dir != repo.git_common_dir);

  if (!repo.is_bare) {
    auto top = run_process({"git", "rev-parse", "--show-toplevel"}, opts);
    if (!top.ok()) {
      if (err) *err = "Failed to determine repository top-level directory";
      return std::nullopt;
    }
    repo.worktree_root = resolve_git_path(base, trim_trailing_newlines(top.stdout_str));
  } else {
    repo.worktree_root = repo.git_dir;
  }

  return repo;
}

ProcessResult Repo::git(const std::vector<std::string>& args, ProcessOptions opts) const {
  std::vector<std::string> argv;
  argv.reserve(args.size() + 1);
  argv.push_back("git");
  argv.insert(argv.end(), args.begin(), args.end());

  if (opts.cwd.empty()) {
    opts.cwd = worktree_root.string();
  }
  if (!has_env_key(opts.env, "GIT_DIR")) {
    opts.unset_env.push_back("GIT_DIR");
  }
  if (!has_env_key(opts.env, "GIT_WORK_TREE")) {
    opts.unset_env.push_back("GIT_WORK_TREE");
  }
  if (!has_env_key(opts.env, "GIT_INDEX_FILE")) {
    opts.unset_env.push_back("GIT_INDEX_FILE");
  }
  return run_process(argv, opts);
}

RepoOpState Repo::op_state() const {
  std::error_code ec;
  if (fs::exists(git_dir / "rebase-merge", ec) || fs::exists(git_dir / "rebase-apply", ec)) {
    return RepoOpState::Rebase;
  }
  if (fs::exists(git_dir / "MERGE_HEAD", ec)) {
    return RepoOpState::Merge;
  }
  if (fs::exists(git_dir / "CHERRY_PICK_HEAD", ec)) {
    return RepoOpState::CherryPick;
  }
  if (fs::exists(git_dir / "REVERT_HEAD", ec)) {
    return RepoOpState::Revert;
  }
  if (fs::exists(git_dir / "BISECT_LOG", ec)) {
    return RepoOpState::Bisect;
  }
  return RepoOpState::None;
}

fs::path Repo::gitcraft_shared_dir() const {
  return git_common_dir / "gitcraft";
}

fs::path Repo::gitcraft_local_dir() const {
  return git_dir / "gitcraft";
}

HeadInfo Repo::head_info() const {
  HeadInfo info;
  auto sym = git({"symbolic-ref", "-q", "HEAD"});
  if (sym.ok()) {
    info.symbolic_ref = trim_trailing_newlines(sym.stdout_str);
    const std::string prefix = "refs/heads/";
    if (info.symbolic_ref.rfind(prefix, 0) == 0) {
      info.branch = info.symbolic_ref.substr(prefix.size());
    } else {
      info.branch = info.symbolic_ref;
    }
    info.detached = false;
  } else {
    info.detached = true;
  }

  auto sha = git({"rev-parse", "--verify", "-q", "HEAD"});
  if (sha.ok()) {
    info.oid = trim_trailing_newlines(sha.stdout_str);
    info.unborn = false;
  } else {
    info.unborn = true;
  }
  return info;
}

std::map<std::string, std::string> Repo::all_local_branches() const {
  std::map<std::string, std::string> branches;
  auto res = git({"for-each-ref", "--format=%(refname) %(objectname)", "refs/heads"});
  if (!res.ok()) return branches;
  std::istringstream iss(res.stdout_str);
  std::string line;
  while (std::getline(iss, line)) {
    line = trim_trailing_newlines(line);
    auto sp = line.find(' ');
    if (sp != std::string::npos) {
      branches[line.substr(0, sp)] = line.substr(sp + 1);
    }
  }
  return branches;
}

std::optional<std::string> Repo::resolve_ref(const std::string& ref) const {
  auto res = git({"rev-parse", "--verify", "-q", ref});
  if (!res.ok()) return std::nullopt;
  return trim_trailing_newlines(res.stdout_str);
}

}  // namespace gitcraft
