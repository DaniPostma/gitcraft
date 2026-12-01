#pragma once

#include <string>
#include <utility>
#include <vector>

namespace gitcraft {

struct ProcessOptions {
  std::string cwd;
  std::string stdin_data;
  std::vector<std::pair<std::string, std::string>> env;
  std::vector<std::string> unset_env;
  bool inherit_locale = false;
};

struct ProcessResult {
  int exit_code = -1;
  std::string stdout_str;
  std::string stderr_str;

  bool ok() const { return exit_code == 0; }
};

ProcessResult run_process(const std::vector<std::string>& argv,
                          const ProcessOptions& opts = {});

}  // namespace gitcraft
