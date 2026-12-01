#include "core/diff.hpp"
#include "core/git_graph.hpp"
#include "core/git_status.hpp"
#include "core/json.hpp"
#include "core/merge3.hpp"
#include "core/oplog.hpp"
#include "core/repo.hpp"
#include "core/stack.hpp"
#include "core/worktree.hpp"
#include "tui/app.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#ifndef GITCRAFT_VERSION
#define GITCRAFT_VERSION "0.4.0"
#endif

namespace {

using namespace gitcraft;

bool use_ansi() {
  return std::getenv("NO_COLOR") == nullptr;
}

void print_help() {
  std::cout << "gitcraft " << GITCRAFT_VERSION
            << " — Zero-dep C++20 Git Workspace (Time-Travel Undo + Stacked Branches + Worktree Radar)\n\n"
            << "Usage:\n"
            << "  gitcraft                        Launch interactive 60fps TUI\n"
            << "  gitcraft status [--json]        Show porcelain v2 workspace status\n"
            << "  gitcraft diff [--staged] [--stat] [<path>]\n"
            << "  gitcraft log [-n <N>]           Show Unicode commit graph\n"
            << "  gitcraft snapshot [message]     Create manual Op-Log snapshot\n"
            << "  gitcraft undo [--list|--to <id>|--diff <id>|--gc]\n"
            << "  gitcraft stack [list|create <name>|track <parent>|untrack|restack [--continue|--abort]|absorb [--and-rebase]]\n"
            << "  gitcraft wt [list|add <branch> [path]|remove <path> [--force]|prune|radar]\n"
            << "  gitcraft merge <file> [--status|--ours|--theirs|--both]\n"
            << "  gitcraft doctor                 Check environment, Git version, and repository health\n"
            << "  gitcraft --version | --help\n";
}

std::optional<Repo> require_repo() {
  std::string err;
  auto r = Repo::discover(".", &err);
  if (!r) {
    std::cerr << "error: " << err << "\n";
  }
  return r;
}

int cmd_status(const std::vector<std::string>& args) {
  bool as_json = false;
  for (const auto& a : args) {
    if (a == "--json") as_json = true;
  }
  auto r = require_repo();
  if (!r) return 1;
  auto st = get_status(*r);

  if (as_json) {
    json::JsonObject obj;
    obj["branch"] = st.branch;
    obj["head_oid"] = st.head_oid;
    obj["upstream"] = st.upstream;
    obj["detached"] = st.detached;
    obj["unborn"] = st.unborn;
    obj["ahead"] = st.ahead;
    obj["behind"] = st.behind;
    obj["op_state"] = to_string(st.op_state);
    json::JsonArray files;
    for (const auto& f : st.files) {
      json::JsonObject fo;
      fo["path"] = f.path;
      fo["xy"] = f.xy();
      fo["staged"] = f.has_staged();
      fo["unstaged"] = f.has_unstaged();
      fo["untracked"] = f.is_untracked;
      fo["conflicted"] = f.is_conflicted;
      files.emplace_back(std::move(fo));
    }
    obj["files"] = std::move(files);
    std::cout << json::dump(json::JsonValue(std::move(obj)), true) << "\n";
    return 0;
  }

  std::cout << "On branch " << st.branch;
  if (!st.upstream.empty()) {
    std::cout << " -> " << st.upstream << " (+" << st.ahead << "/-" << st.behind << ")";
  }
  if (st.op_state != RepoOpState::None) {
    std::cout << " [" << to_string(st.op_state) << "]";
  }
  std::cout << "\n";
  if (st.files.empty()) {
    std::cout << "Working tree clean.\n";
    return 0;
  }
  for (const auto& f : st.files) {
    std::cout << "  " << f.xy() << "  " << f.path << "\n";
  }
  return 0;
}

int cmd_diff(const std::vector<std::string>& args) {
  bool staged = false;
  bool stat_only = false;
  std::string path;
  for (const auto& a : args) {
    if (a == "--staged" || a == "--cached") staged = true;
    else if (a == "--stat") stat_only = true;
    else if (a == "--side-by-side") {}
    else path = a;
  }
  auto r = require_repo();
  if (!r) return 1;
  auto diffs = get_working_diff(*r, staged, path, 3);
  bool color = use_ansi();
  for (const auto& fd : diffs) {
    if (stat_only) {
      std::cout << fd.display_path() << " | +" << fd.additions << " -" << fd.deletions << "\n";
      continue;
    }
    std::cout << (color ? "\x1b[1;36m" : "") << "=== " << fd.display_path()
              << (color ? "\x1b[0m" : "") << "\n";
    for (const auto& h : fd.hunks) {
      std::cout << (color ? "\x1b[36m" : "") << h.header << (color ? "\x1b[0m" : "") << "\n";
      for (const auto& l : h.lines) {
        char p = ' ';
        const char* c = "";
        if (l.kind == DiffLine::Kind::Add) { p = '+'; c = "\x1b[32m"; }
        else if (l.kind == DiffLine::Kind::Del) { p = '-'; c = "\x1b[31m"; }
        std::cout << (color ? c : "") << p << l.text << (color ? "\x1b[0m" : "") << "\n";
      }
    }
  }
  return 0;
}

int cmd_log(const std::vector<std::string>& args) {
  int n = 30;
  for (size_t i = 0; i < args.size(); ++i) {
    if (args[i] == "-n" && i + 1 < args.size()) n = std::atoi(args[++i].c_str());
  }
  auto r = require_repo();
  if (!r) return 1;
  auto nodes = build_commit_graph(*r, n);
  for (const auto& node : nodes) {
    std::cout << node.graph_text << " " << node.short_oid << " ";
    for (const auto& rb : node.refs) {
      std::cout << "[" << rb.name << "] ";
    }
    std::cout << node.subject << " (" << node.author << ", " << node.rel_time << ")\n";
  }
  return 0;
}

int cmd_snapshot(const std::vector<std::string>& args) {
  auto r = require_repo();
  if (!r) return 1;
  std::string msg = args.empty() ? "manual snapshot" : args[0];
  std::string err;
  auto op = oplog::snapshot(*r, "manual", msg, false, "", &err);
  if (!op) {
    std::cerr << "error: " << err << "\n";
    return 1;
  }
  std::cout << "Created snapshot " << op->id << " (" << op->summary << ")\n";
  return 0;
}

int cmd_undo(const std::vector<std::string>& args) {
  auto r = require_repo();
  if (!r) return 1;

  if (!args.empty() && args[0] == "--list") {
    auto ops = oplog::list_ops(*r, 50);
    for (const auto& op : ops) {
      std::cout << op.id << "  [" << op.action << "]  " << op.summary
                << (op.is_restore ? " (restore)" : "") << "\n";
    }
    return 0;
  }
  if (!args.empty() && args[0] == "--gc") {
    int removed = oplog::gc(*r);
    std::cout << "Pruned " << removed << " old Op-Log entries.\n";
    return 0;
  }
  if (args.size() >= 2 && args[0] == "--diff") {
    auto d = oplog::diff_op_to_current(*r, args[1]);
    if (!d) { std::cerr << "error: snapshot not found\n"; return 1; }
    for (const auto& rc : d->ref_changes) std::cout << rc << "\n";
    for (const auto& fd : d->file_diffs) {
      std::cout << fd.display_path() << " (+" << fd.additions << "/-" << fd.deletions << ")\n";
    }
    return 0;
  }
  if (args.size() >= 2 && args[0] == "--to") {
    auto res = oplog::restore(*r, args[1], true);
    if (!res.ok) { std::cerr << "error: " << res.error << "\n"; return 1; }
    std::cout << "Restored state to " << res.restored_op_id << "\n";
    return 0;
  }

  auto res = oplog::undo_latest(*r);
  if (!res.ok) { std::cerr << "error: " << res.error << "\n"; return 1; }
  std::cout << "Undid latest operation -> restored " << res.restored_op_id << "\n";
  return 0;
}

int cmd_stack(const std::vector<std::string>& args) {
  auto r = require_repo();
  if (!r) return 1;
  std::string sub = args.empty() ? "list" : args[0];

  if (sub == "list") {
    auto tree = stack::build_stack_tree(*r);
    for (const auto& n : tree) {
      std::cout << n.tree_prefix << (n.is_current ? "* " : "  ") << n.branch;
      if (!n.is_trunk) {
        std::cout << " (+" << n.commits_ahead << "/-" << n.commits_behind << ")";
        if (n.needs_restack) std::cout << " [needs restack]";
      }
      std::cout << "\n";
    }
    return 0;
  }
  if (sub == "create" && args.size() >= 2) {
    auto res = stack::create_stacked_branch(*r, args[1], args.size() >= 3 ? args[2] : "");
    if (!res.ok) { std::cerr << "error: " << res.error << "\n"; return 1; }
    std::cout << "Created stacked branch " << args[1] << "\n";
    return 0;
  }
  if (sub == "track" && args.size() >= 2) {
    auto hi = r->head_info();
    std::string br = args.size() >= 3 ? args[1] : hi.branch;
    std::string par = args.size() >= 3 ? args[2] : args[1];
    auto res = stack::track_branch(*r, br, par);
    if (!res.ok) { std::cerr << "error: " << res.error << "\n"; return 1; }
    std::cout << "Tracked " << br << " -> " << par << "\n";
    return 0;
  }
  if (sub == "untrack") {
    std::string br = args.size() >= 2 ? args[1] : r->head_info().branch;
    auto res = stack::untrack_branch(*r, br);
    if (!res.ok) { std::cerr << "error: " << res.error << "\n"; return 1; }
    std::cout << "Untracked " << br << "\n";
    return 0;
  }
  if (sub == "restack") {
    stack::RestackResult rr;
    if (args.size() >= 2 && args[1] == "--continue") rr = stack::restack_continue(*r);
    else if (args.size() >= 2 && args[1] == "--abort") rr = stack::restack_abort(*r);
    else rr = stack::restack(*r, true);

    std::cout << rr.message << "\n";
    return rr.status == stack::RestackResult::Status::Clean ? 0 : 1;
  }
  if (sub == "absorb") {
    bool rebase = (args.size() >= 2 && args[1] == "--and-rebase");
    auto ar = stack::absorb(*r, rebase);
    if (!ar.ok) { std::cerr << "error: " << ar.error << "\n"; return 1; }
    std::cout << "Absorbed " << ar.absorbed_hunks << " hunk(s) into "
              << ar.fixup_commits.size() << " fixup commit(s).\n";
    return 0;
  }

  std::cerr << "Unknown stack subcommand: " << sub << "\n";
  return 1;
}

int cmd_wt(const std::vector<std::string>& args) {
  auto r = require_repo();
  if (!r) return 1;
  std::string sub = args.empty() ? "list" : args[0];

  if (sub == "list") {
    for (const auto& wt : list_worktrees(*r)) {
      std::cout << (wt.is_main ? "* " : "  ") << wt.path << "  [" << wt.branch << "]";
      if (wt.status.is_dirty()) std::cout << " (" << wt.status.files.size() << " dirty)";
      std::cout << "\n";
    }
    return 0;
  }
  if (sub == "add" && args.size() >= 2) {
    std::string branch = args[1];
    std::string path = args.size() >= 3
                           ? args[2]
                           : ("../" + r->worktree_root.filename().string() + "-" + branch);
    auto wr = add_worktree(*r, branch, path, true);
    if (!wr.ok) { std::cerr << "error: " << wr.error << "\n"; return 1; }
    std::cout << "Added worktree at " << path << "\n";
    for (const auto& note : wr.setup_notes) std::cout << "  " << note << "\n";
    return 0;
  }
  if (sub == "remove" && args.size() >= 2) {
    bool force = (args.size() >= 3 && args[2] == "--force");
    auto wr = remove_worktree(*r, args[1], force);
    if (!wr.ok) { std::cerr << "error: " << wr.error << "\n"; return 1; }
    std::cout << "Removed worktree " << args[1] << "\n";
    return 0;
  }
  if (sub == "prune") {
    auto wr = prune_worktrees(*r);
    if (!wr.ok) { std::cerr << "error: " << wr.error << "\n"; return 1; }
    std::cout << "Pruned stale worktrees.\n";
    return 0;
  }
  if (sub == "radar") {
    auto overlaps = compute_overlap_radar(*r);
    if (overlaps.empty()) {
      std::cout << "No cross-worktree file overlaps detected.\n";
      return 0;
    }
    for (const auto& ov : overlaps) {
      std::cout << (ov.severity == OverlapSeverity::Critical ? "[CRITICAL] " : "[WARNING]  ")
                << ov.file_path << "\n";
      for (const auto& t : ov.touches) {
        std::cout << "  - " << t.worktree_path << " (" << t.branch << ")"
                  << (t.is_dirty ? " [DIRTY]" : "")
                  << (t.is_branch_changed ? " [COMMITS]" : "") << "\n";
      }
    }
    return 0;
  }

  std::cerr << "Unknown wt subcommand: " << sub << "\n";
  return 1;
}

int cmd_merge(const std::vector<std::string>& args) {
  if (args.empty()) {
    std::cerr << "Usage: gitcraft merge <file> [--status|--ours|--theirs|--both]\n";
    return 1;
  }
  auto r = require_repo();
  if (!r) return 1;
  auto doc = parse_conflict_file(*r, args[0]);
  if (!doc) {
    std::cerr << "error: could not read " << args[0] << "\n";
    return 1;
  }
  std::string mode = args.size() >= 2 ? args[1] : "--status";
  if (mode == "--status") {
    std::cout << args[0] << ": " << doc->conflict_count() << " conflict(s), "
              << doc->unresolved_count() << " unresolved\n";
    return 0;
  }
  if (mode == "--ours") doc->resolve_all(ConflictResolution::Ours);
  else if (mode == "--theirs") doc->resolve_all(ConflictResolution::Theirs);
  else if (mode == "--both") doc->resolve_all(ConflictResolution::BothOursFirst);
  else {
    std::cerr << "Unknown merge flag: " << mode << "\n";
    return 1;
  }
  auto res = save_and_stage_merge(*r, *doc);
  if (!res.ok) { std::cerr << "error: " << res.error << "\n"; return 1; }
  std::cout << "Resolved and staged " << args[0] << "\n";
  return 0;
}

int cmd_doctor() {
  auto gv = run_process({"git", "--version"});
  std::cout << "gitcraft version : " << GITCRAFT_VERSION << "\n";
  std::cout << "git binary       : " << (gv.ok() ? gv.stdout_str : "NOT FOUND");
  if (!gv.ok() || gv.stdout_str.empty()) std::cout << "\n";

  std::string err;
  auto r = Repo::discover(".", &err);
  if (!r) {
    std::cout << "repository       : none (" << err << ")\n";
    return 0;
  }
  std::cout << "worktree root    : " << r->worktree_root.string() << "\n";
  std::cout << "git dir          : " << r->git_dir.string() << "\n";
  std::cout << "common dir       : " << r->git_common_dir.string() << "\n";
  std::cout << "op state         : " << to_string(r->op_state()) << "\n";
  std::cout << "oplog snapshots  : " << oplog::list_ops(*r, 500).size() << "\n";
  std::cout << "worktrees        : " << list_worktrees(*r).size() << "\n";
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc <= 1) {
    auto r = require_repo();
    if (!r) return 1;
    gitcraft::tui::App app(std::move(*r));
    return app.run();
  }

  std::string cmd = argv[1];
  std::vector<std::string> args;
  for (int i = 2; i < argc; ++i) args.emplace_back(argv[i]);

  if (cmd == "--version" || cmd == "-v") {
    std::cout << "gitcraft " << GITCRAFT_VERSION << "\n";
    return 0;
  }
  if (cmd == "--help" || cmd == "-h" || cmd == "help") {
    print_help();
    return 0;
  }
  if (cmd == "status") return cmd_status(args);
  if (cmd == "diff") return cmd_diff(args);
  if (cmd == "log") return cmd_log(args);
  if (cmd == "snapshot") return cmd_snapshot(args);
  if (cmd == "undo") return cmd_undo(args);
  if (cmd == "stack") return cmd_stack(args);
  if (cmd == "wt") return cmd_wt(args);
  if (cmd == "merge") return cmd_merge(args);
  if (cmd == "doctor") return cmd_doctor();

  std::cerr << "Unknown command: " << cmd << "\n";
  print_help();
  return 1;
}
