#pragma once

#include "core/process.hpp"
#include "core/repo.hpp"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <vector>

namespace gitcraft::test {

struct TestCase {
  std::string suite;
  std::string name;
  std::function<void()> fn;
};

inline std::vector<TestCase>& registry() {
  static std::vector<TestCase> r;
  return r;
}

inline int register_test(const std::string& suite,
                         const std::string& name,
                         std::function<void()> fn) {
  registry().push_back({suite, name, std::move(fn)});
  return 0;
}

struct AssertionFailure : std::runtime_error {
  using std::runtime_error::runtime_error;
};

#define GC_TEST(suite, name)                                                    \
  static void test_##suite##_##name();                                          \
  static int reg_##suite##_##name =                                             \
      ::gitcraft::test::register_test(#suite, #name, test_##suite##_##name);    \
  static void test_##suite##_##name()

#define GC_ASSERT(cond)                                                         \
  do {                                                                          \
    if (!(cond)) {                                                              \
      std::ostringstream _oss;                                                  \
      _oss << __FILE__ << ":" << __LINE__ << ": assertion failed: " << #cond;   \
      throw ::gitcraft::test::AssertionFailure(_oss.str());                     \
    }                                                                           \
  } while (0)

#define GC_ASSERT_EQ(a, b)                                                      \
  do {                                                                          \
    auto _va = (a);                                                             \
    auto _vb = (b);                                                             \
    if (!(_va == _vb)) {                                                        \
      std::ostringstream _oss;                                                  \
      _oss << __FILE__ << ":" << __LINE__ << ": expected " << #a << " == "      \
           << #b << " (got '" << _va << "' vs '" << _vb << "')";                \
      throw ::gitcraft::test::AssertionFailure(_oss.str());                     \
    }                                                                           \
  } while (0)

class TempGitRepo {
 public:
  TempGitRepo() {
    static std::atomic<int> seq{0};
    int id = ++seq;
    auto base = std::filesystem::temp_directory_path() /
                ("gitcraft_test_" + std::to_string(::getpid()) + "_" + std::to_string(id));
    root_ = base / "repo";
    scratch_ = base;
    std::filesystem::create_directories(root_);

    run_git({"init", "-b", "main"});
    run_git({"config", "user.name", "GitCraft Test"});
    run_git({"config", "user.email", "test@gitcraft.dev"});
    run_git({"config", "commit.gpgsign", "false"});
    run_git({"config", "init.defaultBranch", "main"});
  }

  ~TempGitRepo() {
    std::error_code ec;
    std::filesystem::remove_all(scratch_, ec);
  }

  const std::filesystem::path& path() const { return root_; }
  const std::filesystem::path& scratch() const { return scratch_; }

  Repo repo() const {
    auto r = Repo::discover(root_);
    GC_ASSERT(r.has_value());
    return *r;
  }

  ProcessResult run_git(const std::vector<std::string>& args) const {
    std::vector<std::string> argv = {"git"};
    argv.insert(argv.end(), args.begin(), args.end());
    ProcessOptions opts;
    opts.cwd = root_.string();
    opts.unset_env = {"GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE"};
    return run_process(argv, opts);
  }

  void write_file(const std::string& rel, const std::string& content) const {
    auto p = root_ / rel;
    std::filesystem::create_directories(p.parent_path());
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    ofs << content;
    ofs.flush();
    GC_ASSERT(static_cast<bool>(ofs));
  }

  std::string read_file(const std::string& rel) const {
    std::ifstream ifs(root_ / rel, std::ios::binary);
    GC_ASSERT(static_cast<bool>(ifs));
    return std::string((std::istreambuf_iterator<char>(ifs)),
                       std::istreambuf_iterator<char>());
  }

  void commit_file(const std::string& rel,
                   const std::string& content,
                   const std::string& msg) const {
    write_file(rel, content);
    GC_ASSERT(run_git({"add", "--", rel}).ok());
    GC_ASSERT(run_git({"commit", "-m", msg}).ok());
  }

 private:
  std::filesystem::path scratch_;
  std::filesystem::path root_;
};

}  // namespace gitcraft::test
