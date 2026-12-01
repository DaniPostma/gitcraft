<div align="center">

# `gitcraft`

**Zero-dependency C++20 native Git workspace — 60fps TUI, zero-fear Time-Travel Undo, native Stacked Branches, Moved-Code & Word Diffs, 3-Way Merge Studio, and Multi-Worktree Conflict Radar.**

*100% standard `.git` on disk. Zero SaaS lock-in. `< 3ms` startup. `12.4 MB` peak RSS.*

[![CI](https://img.shields.io/github/actions/workflow/status/DaniPostma/gitcraft/ci.yml?branch=main&label=CI%20%28GCC%20%2B%20Clang%20ASan%2FUBSan%20%2B%20macOS%29)](.github/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C.svg)](CMakeLists.txt)

</div>

---

## Why `gitcraft`?

Every developer uses Git daily, yet the best ideas are scattered across incompatible tools:

| Capability | `gitcraft` | `lazygit` | `jj` | `delta` / `difftastic` | Graphite CLI |
|---|---|---|---|---|---|
| **100% standard `.git` on disk** | Yes | Yes | Co-located / non-standard | Read-only pager | Yes |
| **Automatic pre-mutation Time-Travel Undo (`u`)** | **Yes** (`HEAD` + refs + index + dirty worktree) | Partial reflog | Yes (own op-log) | No | No |
| **Native offline Stacked Branches & Cascade Restack** | **Yes** (`stack restack` + `absorb`) | No | Manual rebase | No | Cloud-coupled |
| **Interactive Hunk & Line Staging + Word & Moved-Block Diffs** | **Yes** (Unified + Side-by-Side) | Hunk/line only | No | Read-only | No |
| **Built-in 3-Way Merge Conflict Studio** | **Yes** (`Ours \| Base \| Theirs \| Result`) | Basic | Conflict markers | No | No |
| **Multi-Worktree Cockpit + Conflict Radar** | **Yes** (live dirty & branch overlap alerts) | Basic list | Workspaces | No | No |
| **Runtime Dependencies** | **Zero** (single C++20 binary + `git`) | Go binary + `git` | Rust binary | Rust binary | Node/Cloud |

---

## Signature Features

### 1. Zero-Fear Time-Travel Op-Log (`gitcraft undo` / `u`)
Every mutating action inside `gitcraft` — staging hunks, discarding files, amending commits, rebasing a 5-branch stack, or resolving merges — writes a lightweight atomic snapshot **first**:
- Captures `HEAD` (symbolic or detached), every `refs/heads/*` tip, staged index tree (`git write-tree`), dirty tracked & untracked working-tree state (via an isolated temporary index — never touching `.git/index`), and `.gitcraft` stack metadata.
- Pinned under `refs/gitcraft/op/<id>` so `git gc` never drops your undo history while keeping `git log` and `git push` completely clean.
- Leaves `.gitignore`d files (`.env`, `build/`, `node_modules/`) untouched during restore.
- Press `u` anywhere in the TUI (or run `gitcraft undo`) to step backward through time, or inspect exact diffs between any past snapshot and your current repo in the **Op-Log (`5`)** view.

### 2. Native Stacked Branches & Commit Surgery (`gitcraft stack`)
Build clean `main -> feat-db -> feat-api -> feat-ui` stacks completely offline:
- **`gitcraft stack create <name>`**: branches cleanly and records parent lineage in `.git/gitcraft/stack.json`.
- **1-Key Cascade Restack (`R` / `gitcraft stack restack`)**: snapshots the entire stack atomically, autostashes dirty tracked changes, computes pre-mutation bases (even if a parent branch was amended!), and rebases every tier bottom-to-top.
- Hit a conflict mid-stack? Resolve it in the **3-Way Merge Studio** and run `K` / `gitcraft stack restack --continue` — or press `u` to snap **all branches** back instantaneously.
- **Commit Absorb (`a` / `gitcraft stack absorb`)**: blames dirty hunks against commits in `parent..HEAD` and automatically creates targeted `fixup!` commits.

### 3. Multi-Worktree Cockpit & Conflict Radar (`gitcraft wt`)
Running 3–5 branches simultaneously across worktrees (or parallel coding agents)?
- **Auto-setup via `.gitcraft.toml`**: copy `.env.local` or symlink heavy caches (`node_modules`, `build`) automatically on `gitcraft wt add` (with path-traversal validation).
- **Cross-Worktree Conflict Radar**: flags `CRITICAL` overlaps when two worktrees have uncommitted edits to the same file, and `WARNING` overlaps when worktree branches modify overlapping files before merge.

### 4. Word-Level + Moved-Block Diffs & 3-Way Merge Studio
- Pure C++20 Myers diff with intra-line word-level change highlighting, cross-hunk/cross-file **moved-block detection**, and lexical syntax highlighting for C/C++, Rust, Python, JS/TS, Go, Shell, JSON, YAML, TOML, CMake, SQL, Markdown, and HTML/CSS.
- Toggle **Unified** vs **Side-by-Side** (`v`), stage/unstage per file (`Space`), hunk (`h`), or single line.
- Press `m` or `Enter` on any conflicted file to open the **`[Ours | Base | Theirs | Result]` 3-Way Merge Studio** (automatically enriched from Git index stage `:1:` even without `diff3`).

---

## Measured Performance (`bench/bench.sh`)

Measured on a synthetic **5,000-commit** repository (Release build, GCC 16.2.1 `-O3`, Linux x86_64):

| Operation | Median Latency | Min Latency | Peak Child RSS |
|---|---|---|---|
| Cold startup (`gitcraft --version`) | **2.28 ms** | 1.68 ms | 12.44 MB |
| Porcelain v2 status (`gitcraft status --json`) | **8.19 ms** | 7.92 ms | 12.44 MB |
| Working-tree diff (`gitcraft diff`) | **7.71 ms** | 7.65 ms | 12.44 MB |
| Topological Unicode graph (`gitcraft log -n 200`) | **39.06 ms** | 38.70 ms | 12.44 MB |
| Full 3-layer Op-Log snapshot (`gitcraft snapshot`) | **24.52 ms** | 23.81 ms | 12.44 MB |

Reproduce locally anytime:
```bash
./bench/bench.sh ./build/gitcraft
```

---

## Quick Install & Build

### 1. Prebuilt Binary (Linux / macOS)
```bash
curl -fsSL https://raw.githubusercontent.com/DaniPostma/gitcraft/main/install.sh | sh
```

### 2. Nix Flake
```bash
nix run github:DaniPostma/gitcraft
```

### 3. Build from Source (Only CMake, Ninja, and a C++20 compiler required)
```bash
git clone https://github.com/DaniPostma/gitcraft.git
cd gitcraft
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build --prefix ~/.local
```

---

## TUI Keybindings & CLI Reference

### TUI Shortcuts
| Key | Action |
|---|---|
| `1` – `5` | Switch views: `Files` / `Graph` / `Stack` / `Worktrees` / `Op-Log` |
| `Tab` / `←` `→` | Switch focus between left list and right diff/detail pane |
| `j` / `k` / `↑` `↓` | Navigate or scroll |
| `Space` / `s` | Stage or unstage selected file |
| `h` / `[` `]` | Stage/unstage active hunk / jump between hunks |
| `v` | Toggle Unified vs Side-by-Side diff |
| `m` / `Enter` | Open 3-Way Merge Studio (conflict), Checkout (graph/stack), or Restore (Op-Log) |
| `c` / `A` | Commit staged changes / Amend `HEAD` |
| `u` | **Time-Travel Undo** latest action |
| `R` / `n` / `a` | Stack: Cascade Restack / New Child Branch / Absorb into `fixup!` |
| `Ctrl+K` | Open fuzzy Command Palette |
| `?` / `q` | Help overlay / Quit cleanly |

### CLI Subcommands
```bash
gitcraft                         # Launch 60fps interactive TUI
gitcraft status [--json]         # Porcelain v2 workspace status
gitcraft diff [--staged] [--stat]
gitcraft log [-n 50]             # Unicode topological commit graph
gitcraft snapshot "before refactor"
gitcraft undo [--list | --to <op-id> | --diff <op-id> | --gc]
gitcraft stack [list | create <name> | track <parent> | restack [--continue|--abort] | absorb [--and-rebase]]
gitcraft wt [list | add <branch> [path] | remove <path> | prune | radar]
gitcraft merge <file> [--status | --ours | --theirs | --both]
gitcraft doctor                  # Diagnostics
```

---

## Architecture

- **Headless C++20 Core (`src/core/`)**: `process`, `repo`, `git_status`, `git_graph`, `diff`, `syntax`, `oplog`, `merge3`, `stack`, `worktree`, `json` — zero UI dependencies, tested against real temporary Git repositories via `ctest`.
- **Double-Buffered TUI (`src/tui/`)**: raw `termios`, SGR mouse, bracketed paste, `SIGWINCH` resize, TrueColor + ANSI-256 + `NO_COLOR` support, minimal ANSI diff emitter.
- **Safety Guarantee**: No shell strings (`execvp` `argv` only), atomic lockfiles, pre-mutation snapshots, and full CI coverage under both GCC Release and Clang ASan + UBSan.

See [CONTRIBUTING.md](CONTRIBUTING.md) and [PLAN.md](PLAN.md) for the full roadmap (`gitcraft --gui` GTK4 mode, Tree-sitter AST diffs, Forge PR stack sync, and `gitcraft mcp`).
