# `gitcraft` — Master Blueprint & 10K-Star Playbook

> **One-liner:** A zero-dependency **C++20** native Git workspace combining a 60fps TUI, **zero-fear Time-Travel Undo**, **native Stacked Branches & PR sync**, **structural AST diffs & 3-way merge**, and a **Multi-Worktree Cockpit** — 100% standard Git on disk, zero cloud lock-in.

---

## 1. Why `gitcraft` Exists (The Gap Nobody Has Closed)

Every developer touches Git daily, yet the ecosystem is split across incompatible tools:

| Tool | What It Nails | Where It Falls Short |
|---|---|---|
| `lazygit` | Fast, muscle-memory TUI around Git commands | No automatic pre-mutation snapshot undo, no native stacked-PR cascade restack, no structural/moved-code diff, weak multi-worktree workflow |
| `jj` (Jujutsu) | Brilliant automatic snapshots & operation-log undo | Forces a brand-new VCS mental model & CLI; non-standard workflows frustrate teams standardized on pure Git |
| `delta` / `difftastic` | Gorgeous word-level & AST-aware diffs | Read-only pagers — you still can't interactively stage hunks, fix conflicts, restack branches, or rewind mistakes inside them |
| Graphite / `gh-stack` | Productive stacked-branch PR workflows | Cloud/SaaS coupling, slow wrapper CLIs, no local visual commit/worktree studio |
| IDE Git panels (VS Code / JetBrains) | Graphical 3-way merge & blame | Heavy RAM/Electron overhead, useless over SSH, slow on huge monorepos |

**`gitcraft`'s unfair advantage:**
1. **100% Native Git on Disk** — works on any existing `.git` repo instantly with zero migration, zero lock-in, and full interoperability with CLI `git`, IDEs, and CI.
2. **Zero-Fear Time-Travel Op-Log (`gitcraft undo`)** — every mutating action snapshots `HEAD`, refs, index tree, and dirty working files *before* executing, so rebasing, restacking, splitting commits, and resolving conflicts feel completely risk-free.
3. **Zero-Dependency C++20 Native Speed** — `<15ms` cold start, `<15MB` RSS, 60fps diff-rendered terminal UI over SSH or local terminal, with an optional native GTK4 GUI (`--gui`) later sharing the exact same engine.
4. **Built for the Multi-Worktree Era** — developers (and parallel coding agents) now run 3–6 branches simultaneously in worktrees; `gitcraft` treats parallel worktrees and stacked PRs as first-class citizens.

---

## 2. Architecture & Modular System Design

Keep strict separation between the **headless C++20 Git engine** (unit-tested against real temporary repos via `ctest`) and the **TUI / CLI / future GUI frontends**:

```text
gitcraft/
├── CMakeLists.txt
├── PLAN.md                     # This blueprint & 10K-star strategy
├── README.md                   # Public product pitch, benchmark table, 15s demo GIF
├── src/
│   ├── core/
│   │   ├── process.hpp/.cpp    # Safe argv-only subprocess runner & streaming pipe reader (no shell injection)
│   │   ├── repo.hpp/.cpp       # Repo discovery, bare/worktree/submodule detection, in-progress state (merge/rebase/bisect/cherry-pick)
│   │   ├── git_status.hpp/.cpp # Porcelain v2 parser, untracked/ignored/conflict state, ahead/behind tracking
│   │   ├── git_graph.hpp/.cpp  # Commit DAG topology & Unicode lane/edge layout renderer
│   │   ├── oplog.hpp/.cpp      # Pre-mutation snapshot engine (refs/gitcraft/oplog/* + tree/index/stash capture + atomic rollback)
│   │   ├── diff.hpp/.cpp       # Myers / Histogram diff, hunk splitter, intra-line word diff, moved-block detector
│   │   ├── syntax.hpp/.cpp     # Fast zero-dep multi-language lexical highlighter (upgradable to Tree-sitter AST)
│   │   ├── merge3.hpp/.cpp     # Conflict marker parser & interactive 3-way hunk resolver
│   │   ├── stack.hpp/.cpp      # Parent-child branch stack metadata, cascade restack engine, commit split/absorb
│   │   └── worktree.hpp/.cpp   # Parallel worktree lifecycle, cross-worktree dirty-file & overlap conflict radar
│   ├── tui/
│   │   ├── term.hpp/.cpp       # Raw termios, alternate screen, kitty/bracketed-paste/mouse, resize SIGWINCH
│   │   ├── canvas.hpp/.cpp     # Double-buffered cell grid + minimal ANSI escape diff emitter (zero flicker)
│   │   ├── theme.hpp/.cpp      # Truecolor + ANSI-256 fallback palette + NO_COLOR support
│   │   ├── panes/              # Status/Files, Diff/Merge, Commit Graph, Stack Tree, Worktrees, Op-Log Timeline
│   │   └── app.hpp/.cpp        # 60fps event loop, command palette (Ctrl+K), keybindings, modal dialogs
│   ├── cli/
│   │   └── main.cpp            # Subcommands (`gitcraft`, `status`, `diff`, `undo`, `stack`, `wt`, `log`, `doctor`)
│   └── forge/                  # Phase 4+: GitHub / GitLab / Forgejo REST + `gh` CLI sync adapters
└── tests/
    ├── test_main.cpp
    └── test_*.cpp              # Real git-repo integration tests for every module
```

### Non-Negotiable Engineering Rules
1. **Never corrupt a user's `.git` directory.**
   - Every mutating operation writes an Op-Log snapshot *first* (and refuses to run blindly if snapshot creation fails unless `--force` is passed).
   - Never construct shell strings; always spawn `git` with explicit `execvp` argument arrays (`argv`).
   - Use atomic lockfiles and verify repo state before & after every mutation.
2. **Real repo tests in CI for every mutation.**
   - No mocking away Git behavior — tests spin up real temp git repositories, create conflicts, detached HEADs, submodules, and worktrees, run `gitcraft`, and verify byte-exact state + undo fidelity.
3. **Zero forced telemetry, zero login, zero cloud dependency.**
   - Works 100% offline. Optional AI/MCP bridge (`gitcraft mcp`) or forge sync (`gh`/API) stays modular and opt-in.

---

## 3. The Infinite Roadmap (Why You Never Run Out of Things to Build)

### Phase 1 — Bulletproof Core & 60fps TUI (`v0.1 – v0.2`)
- CMake + Ninja C++20 single binary + `ctest` suite.
- Safe `git` process runner + streaming porcelain v2 status parser + commit DAG builder.
- Flicker-free double-buffered raw-termios TUI:
  - **Files & Hunks pane**: stage/unstage/discard per file or individual hunk/line.
  - **Unified + Side-by-Side Diff pane**: Myers/Histogram diff + intra-line word-level highlighting + multi-language syntax coloring.
  - **Commit & Ref Graph pane**: Unicode branch rails, commit details, quick `commit`, `amend`, `fixup`, `cherry-pick`, `revert`.
  - **Command Palette (`Ctrl+K`) & Help Overlay (`?`)**.

### Phase 2 — Time-Travel Op-Log (`v0.3`) — *Signature Feature #1*
- Automatic lightweight snapshot stored under `.git/gitcraft/oplog.jsonl` + internal tree/commit refs (`refs/gitcraft/op/<id>`) that never pollute `git log` or remote pushes.
- Captures: `HEAD` (symbolic or detached SHA), all branch ref SHAs, staged index tree (`git write-tree`), and dirty tracked/untracked worktree tree.
- Interactive **Op-Log Timeline** pane:
  - Inspect exact diff between *any* two past repo states ("what did that rebase change?").
  - **1-key Undo (`u`) / Time-Travel Restore** — recovers cleanly from `reset --hard`, botched interactive rebases, deleted local branches, and accidental hunk discards.
  - Auto-GC retention policy (`max_ops`, `max_age_days`).

### Phase 3 — Stacked Branches & Auto-Restack (`v0.4 – v0.5`) — *Signature Feature #2*
- Track clean parent→child branch stacks locally (works offline without Graphite/SaaS).
- **Visual Stack Tree**: see every stack tier, commit counts, ahead/behind base, and whether child branches need restacking.
- **1-Key Cascade Restack (`gitcraft stack restack`)**:
  - Rebases an entire 5-branch stack smoothly from bottom to top.
  - If a conflict occurs mid-stack, pauses cleanly in `gitcraft`'s interactive merge view — or press `u` to atomically roll back *all* 5 branches via Op-Log.
- **Commit Surgery**:
  - `absorb` (automatically turn uncommitted changes into `fixup!` commits targeting the historical commit that last touched those lines).
  - Visual commit split (peel hunks out into a new commit before/after) & squash/reorder.

### Phase 4 — Parallel Worktree & Overlap Radar (`v0.6`) — *Signature Feature #3*
- First-class **Worktree Cockpit**:
  - Create/checkout/open/prune worktrees in one keystroke (auto-setup ignored env files via `.gitcraft.toml` rules like copying `.env.local` or symlinking `node_modules`/`build`).
  - **Cross-Worktree Conflict Radar**: live warning badge when two active worktrees modify the same files or symbols before you merge.
  - Side-by-side comparison between worktrees + one-click cherry-pick/apply across worktrees.

### Phase 5 — Structural AST Diffs & 3-Way Semantic Merge Studio (`v0.7 – v0.9`) — *Signature Feature #4*
- **Moved-block & rename detection**: detect functions/blocks moved within or across files instead of flooding diffs with fake red/green deletions.
- **Interactive 3-Way Merge Conflict Resolver**: `[Ours | Base | Theirs | Result]` live buffer editor with hunk-pick keys (`1`, `2`, `b`, manual edit) + syntax check hook before marking resolved.
- **Tree-sitter AST integration** (via optional CMake `FetchContent` / bundled parsers): ignore formatting-only whitespace noise, match renamed identifiers structurally, and show function-level diff outlines (`fn auth::verify_token changed (+12/-4)`).

### Phase 6 — Forge Sync, Benchmarks, & Infinite Expansion (`v1.0+`)
- **Forge Integration**: push/update/sync stacked PRs to **GitHub**, **GitLab**, **Gitea**, and **Forgejo** (automatically updating PR dependency tables in descriptions!).
- **Native GTK4 Desktop Mode (`gitcraft --gui`)**: optional zero-install-overhead `dlopen` GTK4 window powered by the exact same C++20 core.
- **MCP Server (`gitcraft mcp`)**: expose safe worktree isolation, oplog checkpoints, and structural diffs directly to AI coding agents (like `HHR`, Claude Code, Cursor).
- **Never-ending power features**:
  - Interactive visual `git bisect` runner (run test command automatically per midpoint, plot bad/good history).
  - Line-by-line blame heatmap + commit archaeology ("why does this line exist?").
  - Submodule, sparse-checkout, partial-clone, and LFS diagnostics & repair.
  - Monorepo speed mode (custom packfile index cache, fsmonitor/inotify daemon, background `commit-graph` maintenance).
  - Custom keybinding presets (`lazygit`, `vim`, `emacs`), Lua/WASM plugin hooks, customizable themes, commit message templates, and GPG/SSH signing diagnostics.

---

## 4. How to Actually Hit 10,000 GitHub Stars

Getting 10K stars is **50% ruthless product polish + 50% smart launch & distribution**. Most technically impressive repos stall at 150 stars because they skip distribution, ship broken installs, or launch before the "aha" moment is unmistakable.

### Step 1: Build the "Holy Shit" Demo Before Marketing Anything
Do **not** promote `v0.1` when it only looks like a clone of `git status`. Wait until **Phases 1 + 2 + early Phase 3** work reliably so a stranger watching a 15-second screen recording immediately sees what nothing else does:
1. A messy repo with a 3-branch stack + uncommitted changes.
2. Live **word-level + moved-code diff** staging specific hunks.
3. Running a **cascade restack** that hits a conflict → resolving cleanly OR hitting `u` (**Time-Travel Undo**) and watching the whole stack + index + dirty worktree snap back instantaneously.
4. Switching to the **Worktree Conflict Radar** showing parallel branches editing overlapping files.

### Step 2: Nail the 3-Second `README.md`
90% of GitHub stars happen on the README page in under 15 seconds without ever building from source:
- **Zero-clutter hero** at the very top: crisp logo/wordmark, 1-sentence value prop, **one 60fps MP4/GIF** recorded cleanly with `vhs` or `asciinema` (dark high-contrast theme, legible font size >=16px, no rushed cursor).
- **Honest comparison table** (`gitcraft` vs `lazygit` vs `jj` vs `delta`) focusing on concrete capabilities, never bashing other maintainers.
- **10-second install block right under the GIF** — if users have to install `cmake` + build from source manually, you lose 80% of stars:
  - Prebuilt static release tarballs via GitHub Actions (`linux-x86_64`, `linux-aarch64`, `macos-arm64`, `macos-x86_64`)
  - `curl -fsSL ... | sh` installer
  - **Homebrew tap** (`brew install .../tap/gitcraft`)
  - **Arch AUR** (`gitcraft-bin` / `gitcraft-git`)
  - **Nix flake** (`nix run github:...`)
- **Reproducible Benchmark Table (`bench/`)**: measure `gitcraft` vs `lazygit` / `gitui` on a 100k-commit repo (e.g., Linux kernel): startup ms, memory MB, graph render ms. Engineers *love* verifiable C++20 performance receipts.

### Step 3: Clean GitHub Hygiene (Important!)
- **Do NOT spam tiny/automated commits** — ship focused, well-tested commits and real semantic GitHub Releases (`v0.2.0`, `v0.3.0`, ..., `v1.0.0`) with crisp changelogs and release binaries.
- Add GitHub Actions CI from day 1:
  - Linux (`g++`, `clang++`, AddressSanitizer/UBSan!) + macOS build & `ctest` matrix.
  - Automated release workflow attaching checksummed binaries on tag push.
- Add `LICENSE` (MIT or Apache-2.0 — permissive licenses get way more adoption & distro packaging), `CONTRIBUTING.md`, and issue templates early.

### Step 4: Staged Launch Strategy (`0 → 10,000★`)
1. **0 → 300★ (Dogfood + Targeted Dev Feedback):**
   - Use `gitcraft` every single day to build `gitcraft` itself (dogfooding catches 95% of UX friction).
   - Post short, zero-fluff milestone clips (not daily self-promo) on `r/cpp`, `r/commandline`, `r/linux`, and X/Twitter showing *real technical craft* ("How we built zero-fear Git undo in C++20 without touching `.git` history").
2. **300 → 2,500★ (`Show HN` Launch at `v0.4 – v0.5`):**
   - Only post `Show HN: Gitcraft – A C++20 Git TUI with Time-Travel Undo and Stacked Branches` once Linux/macOS prebuilt binaries + Homebrew + ASan-clean tests are live.
   - Launch Tuesday–Thursday ~14:00–16:00 UTC. Stay in the thread for 6 hours giving deep, candid technical answers about C++20 internals, Git edge cases, and trade-offs.
3. **2,500 → 6,000★ (Package Managers & Creator Wave):**
   - Submit to **Homebrew Core**, **Arch AUR**, **Nixpkgs**, **Fedora Copr**, **awesome-tui**, **awesome-cpp**, **awesome-git**.
   - Reach out with a crisp 20-second demo + reproducible binary to terminal/dev creators (ThePrimeagen, Dreams of Code, Terminal Trove, Fireship, Console.dev, TLDR Newsletter).
4. **6,000 → 10,000+★ (Trust Compounding & `v1.0`):**
   - Make `CONTRIBUTING.md` + modular architecture inviting so contributors add language syntax rules, color themes, forge adapters (GitLab/Forgejo), and keymap presets (`vim`/`lazygit`).
   - Ship a polished `v1.0` release with tree-sitter structural diffs + 3-way merge + PR stack sync + MCP mode. Once a Git tool earns the reputation *"it never lost my work and saved my rebase twice this week"*, word-of-mouth compounds permanently.

---

## 5. Immediate Next Build Milestone (`v0.1` Sprint)

Build the runnable C++20 skeleton & core engine first:
1. `CMakeLists.txt` (`C++20`, warnings `-Wall -Wextra -Wpedantic`, `ctest` integration).
2. `src/core/process.*` + `src/core/repo.*` + `src/core/git_status.*` + `src/core/diff.*`.
3. `src/core/oplog.*` (pre-mutation snapshots & undo working from day one!).
4. `src/tui/term.*` + `src/tui/canvas.*` + interactive 3-pane TUI (Files/Status, Word-Highlighted Diff + Hunk Staging, Commit Graph + Op-Log drawer).
5. `tests/` running against real temporary git repos verifying status parsing, hunk staging, word diffs, and full `undo` rollback.
