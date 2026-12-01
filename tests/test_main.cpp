#include "test_framework.hpp"

#include <iostream>
#include <string>

int main(int argc, char** argv) {
  std::string filter = (argc >= 2) ? argv[1] : "";
  int passed = 0;
  int failed = 0;

  for (const auto& tc : gitcraft::test::registry()) {
    if (!filter.empty() && tc.suite != filter) continue;
    try {
      tc.fn();
      std::cout << "[PASS] " << tc.suite << "." << tc.name << "\n";
      ++passed;
    } catch (const std::exception& ex) {
      std::cerr << "[FAIL] " << tc.suite << "." << tc.name << ": " << ex.what() << "\n";
      ++failed;
    }
  }

  std::cout << "Summary: " << passed << " passed, " << failed << " failed\n";
  if (passed == 0 && !filter.empty()) {
    std::cerr << "No tests matched suite filter: " << filter << "\n";
    return 1;
  }
  return failed == 0 ? 0 : 1;
}
