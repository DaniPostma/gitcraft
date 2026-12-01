# Contributing to `gitcraft`

We welcome contributions of every size — bug fixes, language syntax rules, color themes, TUI ergonomics, and core Git edge-case tests!

## Engineering Principles
1. **Zero external runtime dependencies**: `gitcraft` builds with any standard C++20 compiler, CMake, and Ninja.
2. **Never corrupt a user's `.git` directory**:
   - All mutating commands snapshot state via `oplog::snapshot` before touching refs, index, or working tree files.
   - Never invoke a shell (`sh -c`); always spawn `git` via `run_process` with explicit `argv` vectors.
3. **Real repository tests for every feature**:
   - Tests spin up real temporary Git repositories via `TempGitRepo` in `tests/test_framework.hpp`.
   - Every PR must pass both Release (`g++`) and ASan+UBSan (`clang++`) builds, plus the PTY end-to-end test.

## Local Development

```bash
# Release build + tests
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure

# AddressSanitizer + UndefinedBehaviorSanitizer build
cmake -B build-asan -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Debug -DGITCRAFT_ENABLE_SANITIZERS=ON
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
```

## Great First Contributions
- Adding lexical highlighting keywords/rules in `src/core/syntax.cpp`
- Adding keybinding presets or custom themes in `src/tui/theme.cpp`
- Adding Forge adapters (`gh`, GitLab, Forgejo) in `src/forge/`
- Expanding `tests/` with tricky Git states (submodules, worktrees, binary diffs, GPG-less commits)
