#include "tui/app.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <sstream>

namespace gitcraft::tui {

namespace {

std::string to_lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool fuzzy_contains(const std::string& hay, const std::string& needle) {
  if (needle.empty()) return true;
  std::string hl = to_lower(hay);
  std::string nl = to_lower(needle);
  return hl.find(nl) != std::string::npos;
}

std::string format_timestamp(int64_t ts) {
  if (ts <= 0) return "";
  std::time_t t = static_cast<std::time_t>(ts);
  std::tm tm_buf{};
  localtime_r(&t, &tm_buf);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%H:%M:%S", &tm_buf);
  return std::string(buf);
}

std::string short_wt_name(const std::string& p) {
  auto pos = p.find_last_of('/');
  return pos == std::string::npos ? p : p.substr(pos + 1);
}

struct RenderedDiffRow {
  bool is_file_header = false;
  bool is_hunk_header = false;
  int hunk_index = -1;
  std::string file_path;
  const DiffLine* left_line = nullptr;
  const DiffLine* right_line = nullptr;
};

std::vector<RenderedDiffRow> build_unified_rows(const std::vector<FileDiff>& diffs) {
  std::vector<RenderedDiffRow> rows;
  for (const auto& fd : diffs) {
    RenderedDiffRow fh;
    fh.is_file_header = true;
    fh.file_path = fd.display_path();
    if (fd.is_binary) fh.file_path += " (binary)";
    else if (fd.is_new) fh.file_path += " (new)";
    else if (fd.is_deleted) fh.file_path += " (deleted)";
    else if (fd.is_renamed) fh.file_path = fd.old_path + " -> " + fd.new_path;
    rows.push_back(std::move(fh));

    for (size_t hi = 0; hi < fd.hunks.size(); ++hi) {
      const auto& hunk = fd.hunks[hi];
      RenderedDiffRow hh;
      hh.is_hunk_header = true;
      hh.hunk_index = static_cast<int>(hi);
      hh.file_path = hunk.header;
      rows.push_back(std::move(hh));

      for (const auto& l : hunk.lines) {
        RenderedDiffRow r;
        r.hunk_index = static_cast<int>(hi);
        r.file_path = fd.display_path();
        r.left_line = &l;
        rows.push_back(std::move(r));
      }
    }
  }
  return rows;
}

std::vector<RenderedDiffRow> build_sbs_rows(const std::vector<FileDiff>& diffs) {
  std::vector<RenderedDiffRow> rows;
  for (const auto& fd : diffs) {
    RenderedDiffRow fh;
    fh.is_file_header = true;
    fh.file_path = fd.display_path();
    rows.push_back(std::move(fh));

    for (size_t hi = 0; hi < fd.hunks.size(); ++hi) {
      const auto& hunk = fd.hunks[hi];
      RenderedDiffRow hh;
      hh.is_hunk_header = true;
      hh.hunk_index = static_cast<int>(hi);
      hh.file_path = hunk.header;
      rows.push_back(std::move(hh));

      const auto& lines = hunk.lines;
      size_t i = 0;
      while (i < lines.size()) {
        if (lines[i].kind == DiffLine::Kind::Context) {
          rows.push_back({false, false, static_cast<int>(hi), fd.display_path(), &lines[i], &lines[i]});
          ++i;
        } else if (lines[i].kind == DiffLine::Kind::Del) {
          size_t ds = i;
          while (i < lines.size() && lines[i].kind == DiffLine::Kind::Del) ++i;
          size_t de = i;
          size_t as = i;
          while (i < lines.size() && lines[i].kind == DiffLine::Kind::Add) ++i;
          size_t ae = i;
          size_t count = std::max(de - ds, ae - as);
          for (size_t k = 0; k < count; ++k) {
            const DiffLine* l = (ds + k < de) ? &lines[ds + k] : nullptr;
            const DiffLine* r = (as + k < ae) ? &lines[as + k] : nullptr;
            rows.push_back({false, false, static_cast<int>(hi), fd.display_path(), l, r});
          }
        } else if (lines[i].kind == DiffLine::Kind::Add) {
          rows.push_back({false, false, static_cast<int>(hi), fd.display_path(), nullptr, &lines[i]});
          ++i;
        } else {
          ++i;
        }
      }
    }
  }
  return rows;
}

}  // namespace

App::App(Repo repo) : repo_(std::move(repo)), theme_(default_theme()) {
  palette_actions_ = {
      {"view.files", "View: Files & Diff", "1"},
      {"view.graph", "View: Commit Graph", "2"},
      {"view.stack", "View: Stacked Branches", "3"},
      {"view.worktrees", "View: Worktrees & Conflict Radar", "4"},
      {"view.oplog", "View: Time-Travel Op-Log", "5"},
      {"diff.toggle_sbs", "Diff: Toggle Side-by-Side / Unified", "v"},
      {"file.stage_toggle", "Files: Stage / Unstage Selected File", "Space"},
      {"file.stage_hunk", "Files: Stage / Unstage Active Hunk", "h"},
      {"file.discard", "Files: Discard Selected File Changes", "d"},
      {"git.commit", "Git: Commit Staged Changes", "c"},
      {"git.amend", "Git: Amend Last Commit", "A"},
      {"oplog.undo", "Op-Log: Time-Travel Undo Latest Action", "u"},
      {"oplog.snapshot", "Op-Log: Create Manual Checkpoint Snapshot", "S"},
      {"stack.create", "Stack: Create Stacked Child Branch", "n"},
      {"stack.restack", "Stack: Cascade Restack All Branches", "R"},
      {"stack.continue", "Stack: Continue Restack After Conflict", "K"},
      {"stack.absorb", "Stack: Absorb Changes into Fixup Commits", "a"},
      {"wt.add", "Worktree: Add Parallel Worktree", "n"},
      {"wt.prune", "Worktree: Prune Stale Worktrees", "p"},
      {"app.refresh", "Refresh Repository State", "r"},
      {"app.help", "Show Keyboard Shortcuts", "?"},
      {"app.quit", "Quit gitcraft", "q"},
  };
}

void App::set_toast(const std::string& msg, bool is_error) {
  toast_msg_ = msg;
  toast_is_error_ = is_error;
  toast_expires_ = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  dirty_render_ = true;
}

void App::refresh_all() {
  status_ = get_status(repo_);
  file_items_.clear();
  for (const auto& f : status_.files) {
    if (f.is_conflicted) file_items_.push_back({FileListItem::Group::Conflict, f});
  }
  for (const auto& f : status_.files) {
    if (f.has_staged()) file_items_.push_back({FileListItem::Group::Staged, f});
  }
  for (const auto& f : status_.files) {
    if (f.has_unstaged()) file_items_.push_back({FileListItem::Group::Unstaged, f});
  }
  for (const auto& f : status_.files) {
    if (f.is_untracked) file_items_.push_back({FileListItem::Group::Untracked, f});
  }
  if (selected_file_ >= static_cast<int>(file_items_.size())) {
    selected_file_ = std::max(0, static_cast<int>(file_items_.size()) - 1);
  }
  refresh_active_file_diff();

  commits_ = build_commit_graph(repo_, 120);
  if (selected_commit_ >= static_cast<int>(commits_.size())) {
    selected_commit_ = std::max(0, static_cast<int>(commits_.size()) - 1);
  }
  refresh_commit_diff();

  stack_nodes_ = stack::build_stack_tree(repo_);
  if (selected_stack_ >= static_cast<int>(stack_nodes_.size())) {
    selected_stack_ = std::max(0, static_cast<int>(stack_nodes_.size()) - 1);
  }

  worktrees_ = list_worktrees(repo_);
  if (selected_wt_ >= static_cast<int>(worktrees_.size())) {
    selected_wt_ = std::max(0, static_cast<int>(worktrees_.size()) - 1);
  }
  overlaps_ = compute_overlap_radar(repo_);

  ops_ = oplog::list_ops(repo_, 100);
  if (selected_op_ >= static_cast<int>(ops_.size())) {
    selected_op_ = std::max(0, static_cast<int>(ops_.size()) - 1);
  }
  refresh_op_diff();

  dirty_render_ = true;
}

void App::refresh_active_file_diff() {
  active_diffs_.clear();
  diff_scroll_ = 0;
  current_hunk_ = 0;
  if (file_items_.empty() || selected_file_ < 0 ||
      selected_file_ >= static_cast<int>(file_items_.size())) {
    return;
  }
  const auto& item = file_items_[static_cast<size_t>(selected_file_)];
  if (item.group == FileListItem::Group::Untracked) {
    if (auto d = diff_untracked_file(repo_, item.status.path)) {
      active_diffs_.push_back(std::move(*d));
    }
  } else if (item.group == FileListItem::Group::Staged) {
    active_diffs_ = get_working_diff(repo_, true, item.status.path, 3);
  } else {
    active_diffs_ = get_working_diff(repo_, false, item.status.path, 3);
  }
}

void App::refresh_commit_diff() {
  commit_diffs_.clear();
  commit_diff_scroll_ = 0;
  if (commits_.empty() || selected_commit_ < 0 ||
      selected_commit_ >= static_cast<int>(commits_.size())) {
    return;
  }
  commit_diffs_ = get_commit_diff(repo_, commits_[static_cast<size_t>(selected_commit_)].oid, 3);
}

void App::refresh_op_diff() {
  op_diff_.reset();
  op_diff_scroll_ = 0;
  if (ops_.empty() || selected_op_ < 0 || selected_op_ >= static_cast<int>(ops_.size())) {
    return;
  }
  op_diff_ = oplog::diff_op_to_current(repo_, ops_[static_cast<size_t>(selected_op_)].id);
}

int App::list_len_for_tab() const {
  switch (tab_) {
    case ViewTab::Files: return static_cast<int>(file_items_.size());
    case ViewTab::Graph: return static_cast<int>(commits_.size());
    case ViewTab::Stack: return static_cast<int>(stack_nodes_.size());
    case ViewTab::Worktrees: return static_cast<int>(worktrees_.size());
    case ViewTab::OpLog: return static_cast<int>(ops_.size());
  }
  return 0;
}

int& App::selected_idx_for_tab() {
  switch (tab_) {
    case ViewTab::Files: return selected_file_;
    case ViewTab::Graph: return selected_commit_;
    case ViewTab::Stack: return selected_stack_;
    case ViewTab::Worktrees: return selected_wt_;
    case ViewTab::OpLog: return selected_op_;
  }
  return selected_file_;
}

void App::open_input_modal(const std::string& action_id,
                           const std::string& title,
                           const std::string& prompt,
                           const std::string& initial,
                           const std::string& payload) {
  modal_ = ModalKind::Input;
  modal_action_id_ = action_id;
  modal_title_ = title;
  modal_prompt_ = prompt;
  modal_input_ = initial;
  modal_payload_ = payload;
  dirty_render_ = true;
}

void App::open_confirm_modal(const std::string& action_id,
                             const std::string& title,
                             const std::string& prompt,
                             const std::string& payload) {
  modal_ = ModalKind::Confirm;
  modal_action_id_ = action_id;
  modal_title_ = title;
  modal_prompt_ = prompt;
  modal_payload_ = payload;
  dirty_render_ = true;
}

void App::open_merge_studio(const std::string& rel_path) {
  auto doc = parse_conflict_file(repo_, rel_path);
  if (!doc || doc->conflict_count() == 0) {
    set_toast("No conflict markers found in " + rel_path, true);
    return;
  }
  merge_doc_ = std::move(*doc);
  merge_conflict_idx_ = 0;
  modal_ = ModalKind::Merge3;
  dirty_render_ = true;
}

std::vector<PaletteAction> App::filtered_palette() const {
  std::vector<PaletteAction> out;
  for (const auto& a : palette_actions_) {
    if (fuzzy_contains(a.label, palette_query_) || fuzzy_contains(a.id, palette_query_)) {
      out.push_back(a);
    }
  }
  return out;
}

void App::execute_action(const std::string& id, const std::string& input) {
  if (id == "view.files") { tab_ = ViewTab::Files; focus_pane_ = 0; }
  else if (id == "view.graph") { tab_ = ViewTab::Graph; focus_pane_ = 0; }
  else if (id == "view.stack") { tab_ = ViewTab::Stack; focus_pane_ = 0; }
  else if (id == "view.worktrees") { tab_ = ViewTab::Worktrees; focus_pane_ = 0; }
  else if (id == "view.oplog") { tab_ = ViewTab::OpLog; focus_pane_ = 0; }
  else if (id == "diff.toggle_sbs") { side_by_side_ = !side_by_side_; }
  else if (id == "app.refresh") { refresh_all(); set_toast("Refreshed"); }
  else if (id == "app.help") { modal_ = ModalKind::Help; }
  else if (id == "app.quit") { running_ = false; }
  else if (id == "oplog.undo") {
    auto res = oplog::undo_latest(repo_);
    refresh_all();
    set_toast(res.ok ? ("Restored snapshot " + res.restored_op_id) : res.error, !res.ok);
  } else if (id == "oplog.snapshot") {
    if (input.empty()) {
      open_input_modal("oplog.snapshot", "Create Op-Log Snapshot", "Checkpoint label:", "manual checkpoint");
      return;
    }
    std::string err;
    auto op = oplog::snapshot(repo_, "manual", input, false, "", &err);
    refresh_all();
    set_toast(op ? ("Snapshot saved: " + op->id) : err, !op);
  } else if (id == "file.stage_toggle") {
    if (file_items_.empty()) return;
    const auto& item = file_items_[static_cast<size_t>(selected_file_)];
    MutationResult mr = (item.group == FileListItem::Group::Staged)
                            ? unstage_file(repo_, item.status.path)
                            : stage_file(repo_, item.status.path);
    refresh_all();
    set_toast(mr.ok ? ((item.group == FileListItem::Group::Staged ? "Unstaged " : "Staged ") + item.status.path)
                    : mr.error,
              !mr.ok);
  } else if (id == "file.stage_hunk") {
    if (file_items_.empty() || active_diffs_.empty() || active_diffs_[0].hunks.empty()) return;
    const auto& item = file_items_[static_cast<size_t>(selected_file_)];
    size_t hidx = static_cast<size_t>(std::clamp(current_hunk_, 0,
                                                 static_cast<int>(active_diffs_[0].hunks.size()) - 1));
    MutationResult mr = (item.group == FileListItem::Group::Staged)
                            ? unstage_hunk(repo_, active_diffs_[0], hidx)
                            : stage_hunk(repo_, active_diffs_[0], hidx);
    refresh_all();
    set_toast(mr.ok ? ("Updated hunk #" + std::to_string(hidx + 1)) : mr.error, !mr.ok);
  } else if (id == "file.discard") {
    if (file_items_.empty()) return;
    const auto& item = file_items_[static_cast<size_t>(selected_file_)];
    if (modal_payload_.empty()) {
      open_confirm_modal("file.discard", "Discard Changes",
                         "Discard changes to " + item.status.path + "? (Recoverable via 'u')",
                         item.status.path);
      return;
    }
    auto mr = discard_file(repo_, item.status.path, item.group == FileListItem::Group::Untracked);
    modal_payload_.clear();
    refresh_all();
    set_toast(mr.ok ? ("Discarded " + item.status.path + " (press u to undo)") : mr.error, !mr.ok);
  } else if (id == "git.commit") {
    if (input.empty()) {
      open_input_modal("git.commit", "Commit Staged Changes", "Commit message:");
      return;
    }
    std::string err;
    auto op = oplog::snapshot(repo_, "commit", "Commit: " + input, false, "", &err);
    if (!op) { set_toast(err, true); return; }
    auto res = repo_.git({"commit", "-m", input});
    refresh_all();
    set_toast(res.ok() ? ("Committed: " + input) : res.stderr_str, !res.ok());
  } else if (id == "git.amend") {
    if (input.empty()) {
      open_input_modal("git.amend", "Amend Last Commit", "New commit message (leave as-is to keep):",
                       commits_.empty() ? "" : commits_[0].subject);
      return;
    }
    std::string err;
    auto op = oplog::snapshot(repo_, "amend", "Amend commit", false, "", &err);
    if (!op) { set_toast(err, true); return; }
    auto res = repo_.git({"commit", "--amend", "-m", input});
    refresh_all();
    set_toast(res.ok() ? "Amended HEAD commit" : res.stderr_str, !res.ok());
  } else if (id == "graph.branch") {
    if (input.empty()) {
      open_input_modal("graph.branch", "Create Branch", "New branch name:");
      return;
    }
    std::string target = commits_.empty() ? "HEAD" : commits_[static_cast<size_t>(selected_commit_)].oid;
    std::string err;
    auto op = oplog::snapshot(repo_, "branch", "Create branch " + input, false, "", &err);
    if (!op) { set_toast(err, true); return; }
    auto res = repo_.git({"checkout", "-b", input, target});
    refresh_all();
    set_toast(res.ok() ? ("Checked out new branch " + input) : res.stderr_str, !res.ok());
  } else if (id == "stack.create") {
    if (input.empty()) {
      open_input_modal("stack.create", "New Stacked Branch", "Branch name (child of current):");
      return;
    }
    auto sr = stack::create_stacked_branch(repo_, input);
    refresh_all();
    set_toast(sr.ok ? ("Created stacked branch " + input) : sr.error, !sr.ok);
  } else if (id == "stack.restack") {
    auto rr = stack::restack(repo_, true);
    refresh_all();
    if (rr.status == stack::RestackResult::Status::Conflict) {
      tab_ = ViewTab::Files;
      set_toast(rr.message, true);
    } else {
      set_toast(rr.message, rr.status == stack::RestackResult::Status::Error);
    }
  } else if (id == "stack.continue") {
    auto rr = stack::restack_continue(repo_);
    refresh_all();
    set_toast(rr.message, rr.status != stack::RestackResult::Status::Clean);
  } else if (id == "stack.absorb") {
    auto ar = stack::absorb(repo_, false);
    refresh_all();
    set_toast(ar.ok ? ("Absorbed " + std::to_string(ar.absorbed_hunks) + " hunk(s)") : ar.error, !ar.ok);
  } else if (id == "wt.add") {
    if (input.empty()) {
      open_input_modal("wt.add", "Add Worktree", "Branch name (or '<branch> <path>'):");
      return;
    }
    std::istringstream iss(input);
    std::string branch, path;
    iss >> branch >> path;
    if (path.empty()) {
      path = "../" + repo_.worktree_root.filename().string() + "-" + branch;
    }
    auto wr = add_worktree(repo_, branch, path, true);
    refresh_all();
    set_toast(wr.ok ? ("Added worktree " + path) : wr.error, !wr.ok);
  } else if (id == "wt.prune") {
    auto wr = prune_worktrees(repo_);
    refresh_all();
    set_toast(wr.ok ? "Pruned stale worktrees" : wr.error, !wr.ok);
  }
  dirty_render_ = true;
}

void App::handle_modal_event(const InputEvent& ev) {
  if (ev.key == Key::Escape || ev.key == Key::CtrlC) {
    modal_ = ModalKind::None;
    modal_payload_.clear();
    dirty_render_ = true;
    return;
  }
  if (modal_ == ModalKind::Help) {
    if (ev.key == Key::Enter || ev.utf8 == "?" || ev.utf8 == "q") {
      modal_ = ModalKind::None;
      dirty_render_ = true;
    }
    return;
  }
  if (modal_ == ModalKind::Confirm) {
    if (ev.key == Key::Enter || ev.utf8 == "y" || ev.utf8 == "Y") {
      std::string act = modal_action_id_;
      modal_ = ModalKind::None;
      execute_action(act, "yes");
    } else if (ev.utf8 == "n" || ev.utf8 == "N") {
      modal_ = ModalKind::None;
      modal_payload_.clear();
      dirty_render_ = true;
    }
    return;
  }
  if (modal_ == ModalKind::Input) {
    if (ev.key == Key::Enter) {
      std::string act = modal_action_id_;
      std::string val = modal_input_;
      modal_ = ModalKind::None;
      if (!val.empty()) {
        execute_action(act, val);
      }
      dirty_render_ = true;
    } else if (ev.key == Key::Backspace) {
      if (!modal_input_.empty()) modal_input_.pop_back();
      dirty_render_ = true;
    } else if (ev.key == Key::Char) {
      modal_input_ += ev.utf8;
      dirty_render_ = true;
    }
  }
}

void App::handle_palette_event(const InputEvent& ev) {
  auto list = filtered_palette();
  if (ev.key == Key::Escape || ev.key == Key::CtrlK) {
    modal_ = ModalKind::None;
    dirty_render_ = true;
    return;
  }
  if (ev.key == Key::Up) {
    if (palette_selected_ > 0) --palette_selected_;
    dirty_render_ = true;
  } else if (ev.key == Key::Down) {
    if (palette_selected_ + 1 < static_cast<int>(list.size())) ++palette_selected_;
    dirty_render_ = true;
  } else if (ev.key == Key::Enter) {
    if (!list.empty() && palette_selected_ >= 0 &&
        palette_selected_ < static_cast<int>(list.size())) {
      std::string act = list[static_cast<size_t>(palette_selected_)].id;
      modal_ = ModalKind::None;
      execute_action(act);
    }
  } else if (ev.key == Key::Backspace) {
    if (!palette_query_.empty()) palette_query_.pop_back();
    palette_selected_ = 0;
    dirty_render_ = true;
  } else if (ev.key == Key::Char) {
    palette_query_ += ev.utf8;
    palette_selected_ = 0;
    dirty_render_ = true;
  }
}

void App::handle_merge3_event(const InputEvent& ev) {
  if (!merge_doc_) {
    modal_ = ModalKind::None;
    return;
  }
  int total = static_cast<int>(merge_doc_->conflict_count());
  if (ev.key == Key::Escape || ev.utf8 == "q") {
    modal_ = ModalKind::None;
    merge_doc_.reset();
    dirty_render_ = true;
  } else if (ev.utf8 == "n" || ev.key == Key::Down) {
    if (merge_conflict_idx_ + 1 < total) ++merge_conflict_idx_;
    dirty_render_ = true;
  } else if (ev.utf8 == "p" || ev.key == Key::Up) {
    if (merge_conflict_idx_ > 0) --merge_conflict_idx_;
    dirty_render_ = true;
  } else if (ev.utf8 == "1") {
    merge_doc_->resolve(static_cast<size_t>(merge_conflict_idx_), ConflictResolution::Ours);
    dirty_render_ = true;
  } else if (ev.utf8 == "2") {
    merge_doc_->resolve(static_cast<size_t>(merge_conflict_idx_), ConflictResolution::Theirs);
    dirty_render_ = true;
  } else if (ev.utf8 == "3") {
    merge_doc_->resolve(static_cast<size_t>(merge_conflict_idx_), ConflictResolution::Base);
    dirty_render_ = true;
  } else if (ev.utf8 == "b") {
    merge_doc_->resolve(static_cast<size_t>(merge_conflict_idx_), ConflictResolution::BothOursFirst);
    dirty_render_ = true;
  } else if (ev.utf8 == "w") {
    auto res = save_and_stage_merge(repo_, *merge_doc_);
    if (res.ok) {
      std::string p = merge_doc_->path;
      modal_ = ModalKind::None;
      merge_doc_.reset();
      refresh_all();
      set_toast("Resolved & staged " + p);
    } else {
      set_toast(res.error, true);
    }
  }
}

void App::handle_event(const InputEvent& ev) {
  if (ev.key == Key::Resize) {
    auto sz = term_.size();
    canvas_.resize(sz.cols, sz.rows);
    dirty_render_ = true;
    return;
  }
  if (ev.key == Key::CtrlL) {
    canvas_.invalidate_front();
    dirty_render_ = true;
    return;
  }

  if (modal_ == ModalKind::Merge3) { handle_merge3_event(ev); return; }
  if (modal_ == ModalKind::Palette) { handle_palette_event(ev); return; }
  if (modal_ != ModalKind::None) { handle_modal_event(ev); return; }

  if (ev.key == Key::CtrlK) {
    modal_ = ModalKind::Palette;
    palette_query_.clear();
    palette_selected_ = 0;
    dirty_render_ = true;
    return;
  }
  if (ev.key == Key::CtrlC || ev.utf8 == "q") {
    running_ = false;
    return;
  }
  if (ev.utf8 == "?") {
    modal_ = ModalKind::Help;
    dirty_render_ = true;
    return;
  }
  if (ev.key == Key::CtrlR || ev.utf8 == "r") {
    execute_action("app.refresh");
    return;
  }
  if (ev.utf8 == "u") {
    execute_action("oplog.undo");
    return;
  }

  // Tab switching
  if (ev.utf8 == "1") { execute_action("view.files"); return; }
  if (ev.utf8 == "2") { execute_action("view.graph"); return; }
  if (ev.utf8 == "3") { execute_action("view.stack"); return; }
  if (ev.utf8 == "4") { execute_action("view.worktrees"); return; }
  if (ev.utf8 == "5") { execute_action("view.oplog"); return; }

  if (ev.key == Key::Tab || ev.key == Key::Left || ev.key == Key::Right) {
    focus_pane_ = 1 - focus_pane_;
    dirty_render_ = true;
    return;
  }

  // Mouse click tab switching on header row 0 or pane focus
  if (ev.key == Key::MouseDown) {
    if (ev.mouse_y == 1) {
      int x = ev.mouse_x;
      if (x < 12) execute_action("view.files");
      else if (x < 24) execute_action("view.graph");
      else if (x < 36) execute_action("view.stack");
      else if (x < 52) execute_action("view.worktrees");
      else execute_action("view.oplog");
    } else {
      int split = canvas_.width() * 38 / 100;
      focus_pane_ = (ev.mouse_x < split) ? 0 : 1;
      dirty_render_ = true;
    }
    return;
  }

  // Navigation
  int delta = 0;
  if (ev.key == Key::Down || ev.utf8 == "j" || ev.key == Key::MouseWheelDown) delta = 1;
  else if (ev.key == Key::Up || ev.utf8 == "k" || ev.key == Key::MouseWheelUp) delta = -1;
  else if (ev.key == Key::PageDown || ev.key == Key::CtrlD) delta = 10;
  else if (ev.key == Key::PageUp || ev.key == Key::CtrlU) delta = -10;

  if (delta != 0) {
    if (focus_pane_ == 0) {
      int len = list_len_for_tab();
      int& idx = selected_idx_for_tab();
      int next = std::clamp(idx + delta, 0, std::max(0, len - 1));
      if (next != idx) {
        idx = next;
        if (tab_ == ViewTab::Files) refresh_active_file_diff();
        else if (tab_ == ViewTab::Graph) refresh_commit_diff();
        else if (tab_ == ViewTab::OpLog) refresh_op_diff();
        dirty_render_ = true;
      }
    } else {
      if (tab_ == ViewTab::Files) diff_scroll_ = std::max(0, diff_scroll_ + delta);
      else if (tab_ == ViewTab::Graph) commit_diff_scroll_ = std::max(0, commit_diff_scroll_ + delta);
      else if (tab_ == ViewTab::OpLog) op_diff_scroll_ = std::max(0, op_diff_scroll_ + delta);
      dirty_render_ = true;
    }
    return;
  }

  // View-specific bindings
  if (ev.utf8 == "v") { execute_action("diff.toggle_sbs"); return; }
  if (ev.utf8 == "c") { execute_action("git.commit"); return; }
  if (ev.utf8 == "A") { execute_action("git.amend"); return; }

  if (tab_ == ViewTab::Files) {
    if (ev.utf8 == " " || ev.utf8 == "s") { execute_action("file.stage_toggle"); return; }
    if (ev.utf8 == "h") { execute_action("file.stage_hunk"); return; }
    if (ev.utf8 == "d") { execute_action("file.discard"); return; }
    if (ev.utf8 == "]") {
      if (!active_diffs_.empty() && current_hunk_ + 1 < static_cast<int>(active_diffs_[0].hunks.size())) {
        ++current_hunk_;
        dirty_render_ = true;
      }
      return;
    }
    if (ev.utf8 == "[") {
      if (current_hunk_ > 0) {
        --current_hunk_;
        dirty_render_ = true;
      }
      return;
    }
    if (ev.utf8 == "m" || ev.key == Key::Enter) {
      if (!file_items_.empty() && file_items_[static_cast<size_t>(selected_file_)].group == FileListItem::Group::Conflict) {
        open_merge_studio(file_items_[static_cast<size_t>(selected_file_)].status.path);
      }
      return;
    }
  } else if (tab_ == ViewTab::Graph) {
    if (ev.utf8 == "b") { execute_action("graph.branch"); return; }
    if (ev.key == Key::Enter && !commits_.empty()) {
      const auto& c = commits_[static_cast<size_t>(selected_commit_)];
      std::string target = c.oid;
      for (const auto& rb : c.refs) {
        if (rb.kind == RefBadge::Kind::LocalBranch) { target = rb.name; break; }
      }
      std::string err;
      auto op = oplog::snapshot(repo_, "checkout", "Checkout " + target, false, "", &err);
      if (op) {
        auto r = repo_.git({"checkout", target});
        refresh_all();
        set_toast(r.ok() ? ("Checked out " + target) : r.stderr_str, !r.ok());
      } else {
        set_toast(err, true);
      }
      return;
    }
    if ((ev.utf8 == "C" || ev.utf8 == "X") && !commits_.empty()) {
      const auto& c = commits_[static_cast<size_t>(selected_commit_)];
      bool is_cp = (ev.utf8 == "C");
      std::string err;
      auto op = oplog::snapshot(repo_, is_cp ? "cherry-pick" : "revert",
                                (is_cp ? "Cherry-pick " : "Revert ") + c.short_oid, false, "", &err);
      if (op) {
        auto r = is_cp ? repo_.git({"cherry-pick", c.oid}) : repo_.git({"revert", "--no-edit", c.oid});
        refresh_all();
        set_toast(r.ok() ? ((is_cp ? "Cherry-picked " : "Reverted ") + c.short_oid) : r.stderr_str, !r.ok());
      }
      return;
    }
  } else if (tab_ == ViewTab::Stack) {
    if (ev.utf8 == "n") { execute_action("stack.create"); return; }
    if (ev.utf8 == "R") { execute_action("stack.restack"); return; }
    if (ev.utf8 == "K") { execute_action("stack.continue"); return; }
    if (ev.utf8 == "a") { execute_action("stack.absorb"); return; }
    if (ev.key == Key::Enter && !stack_nodes_.empty()) {
      const auto& n = stack_nodes_[static_cast<size_t>(selected_stack_)];
      std::string err;
      if (oplog::snapshot(repo_, "checkout", "Checkout " + n.branch, false, "", &err)) {
        auto r = repo_.git({"checkout", n.branch});
        refresh_all();
        set_toast(r.ok() ? ("Checked out " + n.branch) : r.stderr_str, !r.ok());
      }
      return;
    }
  } else if (tab_ == ViewTab::Worktrees) {
    if (ev.utf8 == "n") { execute_action("wt.add"); return; }
    if (ev.utf8 == "p") { execute_action("wt.prune"); return; }
    if (ev.utf8 == "x" && !worktrees_.empty()) {
      const auto& wt = worktrees_[static_cast<size_t>(selected_wt_)];
      if (wt.is_main) { set_toast("Cannot remove main worktree", true); return; }
      auto wr = remove_worktree(repo_, wt.path, false);
      refresh_all();
      set_toast(wr.ok ? ("Removed worktree " + wt.path) : wr.error, !wr.ok);
      return;
    }
  } else if (tab_ == ViewTab::OpLog) {
    if (ev.utf8 == "S") { execute_action("oplog.snapshot"); return; }
    if (ev.key == Key::Enter && !ops_.empty()) {
      const auto& op = ops_[static_cast<size_t>(selected_op_)];
      auto rr = oplog::restore(repo_, op.id, true);
      refresh_all();
      set_toast(rr.ok ? ("Time-traveled to " + op.id) : rr.error, !rr.ok);
      return;
    }
  }
}

void App::render_header(int w) {
  canvas_.fill_rect({0, 0, w, 2}, theme_.fg, theme_.bg_header, " ");

  // Row 0: Brand + Repo + Branch + Status Badges + Overlap Radar Pill
  int x = 1;
  x += canvas_.draw_text(x, 0, w - x, " gitcraft ", theme_.bg, theme_.accent, Style::Bold);
  x += canvas_.draw_text(x, 0, w - x, " " + repo_.worktree_root.filename().string(),
                         theme_.fg, theme_.bg_header, Style::Bold);

  std::string br = status_.detached ? ("@" + status_.head_oid.substr(0, 7)) : status_.branch;
  x += canvas_.draw_text(x, 0, w - x, "   " + br, theme_.cyan, theme_.bg_header, Style::Bold);
  if (status_.ahead > 0 || status_.behind > 0) {
    std::string ab = " ↑" + std::to_string(status_.ahead) + " ↓" + std::to_string(status_.behind);
    x += canvas_.draw_text(x, 0, w - x, ab, theme_.yellow, theme_.bg_header);
  }
  if (status_.op_state != RepoOpState::None) {
    x += canvas_.draw_text(x, 0, w - x, " [" + to_string(status_.op_state) + "]",
                           theme_.bg, theme_.red, Style::Bold);
  }
  if (!overlaps_.empty()) {
    int crit = 0;
    for (const auto& ov : overlaps_) {
      if (ov.severity == OverlapSeverity::Critical) ++crit;
    }
    std::string pill = " ⚠ " + std::to_string(overlaps_.size()) + " WT overlap(s)";
    canvas_.draw_text(std::max(x + 1, w - utf8_display_width(pill) - 1), 0, w,
                      pill, theme_.bg, crit > 0 ? theme_.red : theme_.yellow, Style::Bold);
  }

  // Row 1: Tabs
  struct TabDef { ViewTab t; const char* label; };
  const TabDef tabs[] = {
      {ViewTab::Files, " [1] Files "},
      {ViewTab::Graph, " [2] Graph "},
      {ViewTab::Stack, " [3] Stack "},
      {ViewTab::Worktrees, " [4] Worktrees "},
      {ViewTab::OpLog, " [5] Op-Log "},
  };
  int tx = 1;
  for (const auto& td : tabs) {
    bool active = (tab_ == td.t);
    tx += canvas_.draw_text(tx, 1, w - tx, td.label,
                            active ? theme_.bg : theme_.fg_muted,
                            active ? theme_.accent : theme_.bg_header,
                            active ? Style::Bold : Style::None);
    tx += 1;
  }
  std::string right_hint = "Ctrl+K Palette  [u] Undo  [?] Help ";
  if (w > tx + utf8_display_width(right_hint) + 2) {
    canvas_.draw_text(w - utf8_display_width(right_hint), 1, utf8_display_width(right_hint),
                      right_hint, theme_.fg_muted, theme_.bg_header);
  }
}

void App::render_footer(int w, int h) {
  int y = h - 1;
  canvas_.fill_rect({0, y, w, 1}, theme_.fg_muted, theme_.bg_header, " ");

  bool show_toast = !toast_msg_.empty() && std::chrono::steady_clock::now() < toast_expires_;
  if (show_toast) {
    Color bg = toast_is_error_ ? theme_.red : theme_.green;
    canvas_.draw_text(1, y, w - 2, " " + toast_msg_ + " ", theme_.bg, bg, Style::Bold);
    return;
  }

  std::string hints;
  switch (tab_) {
    case ViewTab::Files:
      hints = "Space:Stage  h:Hunk  v:Side-by-Side  [/]:HunkNav  d:Discard  c:Commit  m:Merge3  u:Undo  q:Quit";
      break;
    case ViewTab::Graph:
      hints = "Enter:Checkout  b:NewBranch  C:Cherry-Pick  X:Revert  c:Commit  A:Amend  u:Undo  q:Quit";
      break;
    case ViewTab::Stack:
      hints = "n:NewChild  R:CascadeRestack  K:Continue  a:Absorb  Enter:Checkout  u:Undo  q:Quit";
      break;
    case ViewTab::Worktrees:
      hints = "n:AddWorktree  x:Remove  p:Prune  u:Undo  q:Quit";
      break;
    case ViewTab::OpLog:
      hints = "Enter:RestoreState  S:Checkpoint  u:UndoLatest  q:Quit";
      break;
  }
  canvas_.draw_text(1, y, w - 2, hints, theme_.fg_muted, theme_.bg_header);
}

void App::render_diff_lines(Rect area,
                            const std::vector<FileDiff>& diffs,
                            int& scroll,
                            bool show_hunk_cursor) {
  if (diffs.empty()) {
    canvas_.draw_text(area.x + 1, area.y + 1, area.w - 2,
                      "No diff to display.", theme_.fg_muted, theme_.bg_panel);
    return;
  }

  auto rows = side_by_side_ ? build_sbs_rows(diffs) : build_unified_rows(diffs);
  if (scroll >= static_cast<int>(rows.size())) {
    scroll = std::max(0, static_cast<int>(rows.size()) - 1);
  }

  HighlightState hl_state;
  Language cur_lang = Language::Plain;

  for (int row_y = 0; row_y < area.h; ++row_y) {
    size_t idx = static_cast<size_t>(scroll + row_y);
    if (idx >= rows.size()) break;
    const auto& r = rows[idx];
    int y = area.y + row_y;

    if (r.is_file_header) {
      cur_lang = detect_language(r.file_path);
      hl_state = HighlightState{};
      canvas_.fill_rect({area.x, y, area.w, 1}, theme_.accent, theme_.bg_header, " ");
      canvas_.draw_text(area.x + 1, y, area.w - 2, r.file_path, theme_.accent, theme_.bg_header, Style::Bold);
      continue;
    }
    if (r.is_hunk_header) {
      bool active_hunk = show_hunk_cursor && (r.hunk_index == current_hunk_);
      Color bg = active_hunk ? theme_.bg_select : theme_.hunk_header_bg;
      canvas_.fill_rect({area.x, y, area.w, 1}, theme_.cyan, bg, " ");
      std::string prefix = active_hunk ? "▶ " : "  ";
      canvas_.draw_text(area.x, y, area.w, prefix + r.file_path, theme_.cyan, bg,
                        active_hunk ? Style::Bold : Style::None);
      continue;
    }

    auto draw_code_line = [&](int lx, int lw, const DiffLine* dl) {
      if (!dl) {
        canvas_.fill_rect({lx, y, lw, 1}, theme_.fg_muted, theme_.bg_panel, " ");
        return;
      }
      Color bg = theme_.bg_panel;
      Color word_bg = theme_.bg_panel;
      char sign = ' ';
      Color sign_fg = theme_.fg_muted;

      if (dl->moved.kind != MovedInfo::Kind::None) {
        bg = theme_.diff_move_bg;
        word_bg = theme_.bg_select;
        sign = (dl->moved.kind == MovedInfo::Kind::MovedFrom) ? '<' : '>';
        sign_fg = theme_.cyan;
      } else if (dl->kind == DiffLine::Kind::Add) {
        bg = theme_.diff_add_bg;
        word_bg = theme_.diff_add_word_bg;
        sign = '+';
        sign_fg = theme_.green;
      } else if (dl->kind == DiffLine::Kind::Del) {
        bg = theme_.diff_del_bg;
        word_bg = theme_.diff_del_word_bg;
        sign = '-';
        sign_fg = theme_.red;
      }

      canvas_.fill_rect({lx, y, lw, 1}, theme_.fg, bg, " ");
      char lnbuf[16];
      int ln = (dl->kind == DiffLine::Kind::Del) ? dl->old_lineno
               : (dl->kind == DiffLine::Kind::Add) ? dl->new_lineno
                                                   : (dl->new_lineno > 0 ? dl->new_lineno : dl->old_lineno);
      if (ln > 0) std::snprintf(lnbuf, sizeof(lnbuf), "%4d ", ln);
      else std::snprintf(lnbuf, sizeof(lnbuf), "     ");

      int cx = lx;
      cx += canvas_.draw_text(cx, y, lw, lnbuf, theme_.fg_muted, bg);
      std::string sstr(1, sign);
      cx += canvas_.draw_text(cx, y, lx + lw - cx, sstr + " ", sign_fg, bg, Style::Bold);

      HighlightState line_hl = hl_state;
      auto syn = highlight_line(cur_lang, dl->text, line_hl);
      if (dl->kind != DiffLine::Kind::Del) hl_state = line_hl;

      // Render character/slice segments combining syntax fg + word-diff bg
      size_t pos = 0;
      int avail = lx + lw - cx;
      while (pos < dl->text.size() && avail > 0) {
        TokenKind tk = TokenKind::Normal;
        for (const auto& sp : syn) {
          if (pos >= sp.start && pos < sp.start + sp.len) {
            tk = sp.kind;
            break;
          }
        }
        bool in_word = false;
        for (const auto& ws : dl->word_spans) {
          if (pos >= ws.start && pos < ws.start + ws.len) {
            in_word = true;
            break;
          }
        }
        size_t next = pos + 1;
        while (next < dl->text.size()) {
          // Advance while UTF-8 continuation or same attributes
          unsigned char nb = static_cast<unsigned char>(dl->text[next]);
          if ((nb & 0xC0) == 0x80) { ++next; continue; }
          TokenKind ntk = TokenKind::Normal;
          for (const auto& sp : syn) {
            if (next >= sp.start && next < sp.start + sp.len) { ntk = sp.kind; break; }
          }
          bool nin_word = false;
          for (const auto& ws : dl->word_spans) {
            if (next >= ws.start && next < ws.start + ws.len) { nin_word = true; break; }
          }
          if (ntk != tk || nin_word != in_word) break;
          ++next;
        }
        int drawn = canvas_.draw_text(cx, y, avail,
                                      std::string_view(dl->text).substr(pos, next - pos),
                                      theme_.syntax_color(tk),
                                      in_word ? word_bg : bg,
                                      in_word ? Style::Bold : Style::None);
        cx += drawn;
        avail -= drawn;
        pos = next;
      }
    };

    if (!side_by_side_) {
      draw_code_line(area.x, area.w, r.left_line);
    } else {
      int half = area.w / 2;
      draw_code_line(area.x, half - 1, r.left_line);
      canvas_.set_cell(area.x + half - 1, y, "│", theme_.border, theme_.bg_panel);
      draw_code_line(area.x + half, area.w - half, r.right_line);
    }
  }
}

void App::render_files_view(Rect left, Rect right) {
  std::string ltitle = "Changes (" + std::to_string(file_items_.size()) + ")";
  canvas_.draw_box(left, ltitle, focus_pane_ == 0 ? theme_.border_focus : theme_.border,
                   theme_.bg_panel, theme_.fg, focus_pane_ == 0);

  int inner_h = std::max(1, left.h - 2);
  int start = 0;
  if (selected_file_ >= inner_h) start = selected_file_ - inner_h + 1;

  for (int i = 0; i < inner_h && start + i < static_cast<int>(file_items_.size()); ++i) {
    int idx = start + i;
    const auto& item = file_items_[static_cast<size_t>(idx)];
    bool sel = (idx == selected_file_);
    Color row_bg = sel ? theme_.bg_select : theme_.bg_panel;
    int y = left.y + 1 + i;
    canvas_.fill_rect({left.x + 1, y, left.w - 2, 1}, theme_.fg, row_bg, " ");

    std::string tag = "[U] ";
    Color tag_fg = theme_.yellow;
    if (item.group == FileListItem::Group::Conflict) { tag = "[!] "; tag_fg = theme_.red; }
    else if (item.group == FileListItem::Group::Staged) { tag = "[S] "; tag_fg = theme_.green; }
    else if (item.group == FileListItem::Group::Untracked) { tag = "[?] "; tag_fg = theme_.fg_muted; }

    int cx = left.x + 2;
    cx += canvas_.draw_text(cx, y, left.w - 4, tag, tag_fg, row_bg, Style::Bold);
    canvas_.draw_text(cx, y, left.x + left.w - 1 - cx, item.status.path,
                      theme_.fg, row_bg, sel ? Style::Bold : Style::None);
  }
  if (file_items_.empty()) {
    canvas_.draw_text(left.x + 2, left.y + 2, left.w - 4,
                      "Working tree clean.", theme_.green, theme_.bg_panel);
  }

  std::string rtitle = side_by_side_ ? "Diff (Side-by-Side)" : "Diff (Unified + Word + Moved)";
  canvas_.draw_box(right, rtitle, focus_pane_ == 1 ? theme_.border_focus : theme_.border,
                   theme_.bg_panel, theme_.fg, focus_pane_ == 1);
  render_diff_lines({right.x + 1, right.y + 1, std::max(1, right.w - 2), std::max(1, right.h - 2)},
                    active_diffs_, diff_scroll_, true);
}

void App::render_graph_view(Rect left, Rect right) {
  canvas_.draw_box(left, "Commit Graph (" + std::to_string(commits_.size()) + ")",
                   focus_pane_ == 0 ? theme_.border_focus : theme_.border,
                   theme_.bg_panel, theme_.fg, focus_pane_ == 0);

  int inner_h = std::max(1, left.h - 2);
  int start = 0;
  if (selected_commit_ >= inner_h) start = selected_commit_ - inner_h + 1;

  for (int i = 0; i < inner_h && start + i < static_cast<int>(commits_.size()); ++i) {
    int idx = start + i;
    const auto& c = commits_[static_cast<size_t>(idx)];
    bool sel = (idx == selected_commit_);
    Color bg = sel ? theme_.bg_select : theme_.bg_panel;
    int y = left.y + 1 + i;
    canvas_.fill_rect({left.x + 1, y, left.w - 2, 1}, theme_.fg, bg, " ");

    int cx = left.x + 2;
    for (const auto& gc : c.graph_cells) {
      if (cx >= left.x + left.w - 2) break;
      cx += canvas_.draw_text(cx, y, 2, gc.glyph, theme_.graph_lane_color(gc.color_idx), bg, Style::Bold);
    }
    cx += canvas_.draw_text(cx, y, left.x + left.w - 1 - cx, " " + c.short_oid + " ",
                            theme_.yellow, bg);
    for (const auto& rb : c.refs) {
      Color rfg = theme_.green;
      if (rb.kind == RefBadge::Kind::Head) rfg = theme_.cyan;
      else if (rb.kind == RefBadge::Kind::Tag) rfg = theme_.orange;
      else if (rb.kind == RefBadge::Kind::RemoteBranch) rfg = theme_.accent_alt;
      cx += canvas_.draw_text(cx, y, left.x + left.w - 1 - cx, "[" + rb.name + "] ",
                              rfg, bg, Style::Bold);
    }
    canvas_.draw_text(cx, y, left.x + left.w - 1 - cx, c.subject, theme_.fg, bg);
  }

  std::string rtitle = "Commit Diff";
  if (!commits_.empty() && selected_commit_ < static_cast<int>(commits_.size())) {
    rtitle = "Commit " + commits_[static_cast<size_t>(selected_commit_)].short_oid;
  }
  canvas_.draw_box(right, rtitle, focus_pane_ == 1 ? theme_.border_focus : theme_.border,
                   theme_.bg_panel, theme_.fg, focus_pane_ == 1);
  render_diff_lines({right.x + 1, right.y + 1, std::max(1, right.w - 2), std::max(1, right.h - 2)},
                    commit_diffs_, commit_diff_scroll_, false);
}

void App::render_stack_view(Rect left, Rect right) {
  canvas_.draw_box(left, "Stacked Branches",
                   focus_pane_ == 0 ? theme_.border_focus : theme_.border,
                   theme_.bg_panel, theme_.fg, focus_pane_ == 0);

  int inner_h = std::max(1, left.h - 2);
  for (int i = 0; i < inner_h && i < static_cast<int>(stack_nodes_.size()); ++i) {
    const auto& n = stack_nodes_[static_cast<size_t>(i)];
    bool sel = (i == selected_stack_);
    Color bg = sel ? theme_.bg_select : theme_.bg_panel;
    int y = left.y + 1 + i;
    canvas_.fill_rect({left.x + 1, y, left.w - 2, 1}, theme_.fg, bg, " ");

    int cx = left.x + 2;
    cx += canvas_.draw_text(cx, y, left.w - 4, n.tree_prefix, theme_.fg_muted, bg);
    cx += canvas_.draw_text(cx, y, left.w - 4, n.is_current ? "* " : "  ", theme_.cyan, bg, Style::Bold);
    cx += canvas_.draw_text(cx, y, left.w - 4, n.branch,
                            n.is_trunk ? theme_.green : theme_.fg, bg, Style::Bold);
    if (!n.is_trunk) {
      std::string ab = " (+" + std::to_string(n.commits_ahead) + "/-" + std::to_string(n.commits_behind) + ")";
      cx += canvas_.draw_text(cx, y, left.w - 4, ab, theme_.fg_muted, bg);
      if (n.needs_restack) {
        canvas_.draw_text(cx, y, left.x + left.w - 1 - cx, " [restack]", theme_.orange, bg, Style::Bold);
      }
    }
  }

  canvas_.draw_box(right, "Stack Details & Actions",
                   focus_pane_ == 1 ? theme_.border_focus : theme_.border,
                   theme_.bg_panel, theme_.fg, focus_pane_ == 1);
  int ry = right.y + 2;
  if (!stack_nodes_.empty() && selected_stack_ < static_cast<int>(stack_nodes_.size())) {
    const auto& n = stack_nodes_[static_cast<size_t>(selected_stack_)];
    canvas_.draw_text(right.x + 2, ry++, right.w - 4,
                      "Branch: " + n.branch + (n.is_trunk ? " (trunk)" : " -> parent: " + n.parent),
                      theme_.accent, theme_.bg_panel, Style::Bold);
    canvas_.draw_text(right.x + 2, ry++, right.w - 4,
                      "HEAD SHA: " + n.oid.substr(0, 12), theme_.fg_muted, theme_.bg_panel);
    ry++;
    if (stack::has_pending_restack(repo_)) {
      canvas_.draw_text(right.x + 2, ry++, right.w - 4,
                        "RESTACK PAUSED ON CONFLICT — press [K] to continue or [u] to rollback all branches",
                        theme_.red, theme_.bg_panel, Style::Bold);
      ry++;
    }
    canvas_.draw_text(right.x + 2, ry++, right.w - 4,
                      "[n] Create child stacked branch from current", theme_.fg, theme_.bg_panel);
    canvas_.draw_text(right.x + 2, ry++, right.w - 4,
                      "[R] Cascade Restack entire stack atomically", theme_.fg, theme_.bg_panel);
    canvas_.draw_text(right.x + 2, ry++, right.w - 4,
                      "[a] Absorb dirty hunks into targeted fixup! commits", theme_.fg, theme_.bg_panel);
    canvas_.draw_text(right.x + 2, ry++, right.w - 4,
                      "[u] Time-Travel Undo whole stack rollback", theme_.cyan, theme_.bg_panel);
  }
}

void App::render_worktrees_view(Rect left, Rect right) {
  canvas_.draw_box(left, "Active Worktrees (" + std::to_string(worktrees_.size()) + ")",
                   focus_pane_ == 0 ? theme_.border_focus : theme_.border,
                   theme_.bg_panel, theme_.fg, focus_pane_ == 0);

  int inner_h = std::max(1, left.h - 2);
  for (int i = 0; i < inner_h && i < static_cast<int>(worktrees_.size()); ++i) {
    const auto& wt = worktrees_[static_cast<size_t>(i)];
    bool sel = (i == selected_wt_);
    Color bg = sel ? theme_.bg_select : theme_.bg_panel;
    int y = left.y + 1 + i;
    canvas_.fill_rect({left.x + 1, y, left.w - 2, 1}, theme_.fg, bg, " ");

    std::string label = (wt.is_main ? "[main] " : "[wt]   ") + short_wt_name(wt.path) +
                        " (" + wt.branch + ")";
    if (wt.status.is_dirty()) {
      label += " *" + std::to_string(wt.status.files.size());
    }
    canvas_.draw_text(left.x + 2, y, left.w - 4, label,
                      wt.status.is_dirty() ? theme_.yellow : theme_.fg, bg,
                      sel ? Style::Bold : Style::None);
  }

  std::string rtitle = "Cross-Worktree Conflict Radar (" + std::to_string(overlaps_.size()) + ")";
  canvas_.draw_box(right, rtitle, focus_pane_ == 1 ? theme_.border_focus : theme_.border,
                   theme_.bg_panel, theme_.fg, focus_pane_ == 1);
  int ry = right.y + 2;
  if (overlaps_.empty()) {
    canvas_.draw_text(right.x + 2, ry, right.w - 4,
                      "No cross-worktree file overlaps detected.", theme_.green, theme_.bg_panel);
  } else {
    for (const auto& ov : overlaps_) {
      if (ry >= right.y + right.h - 2) break;
      bool crit = (ov.severity == OverlapSeverity::Critical);
      std::string line = std::string(crit ? "[CRITICAL] " : "[WARNING]  ") + ov.file_path;
      canvas_.draw_text(right.x + 2, ry++, right.w - 4, line,
                        crit ? theme_.red : theme_.yellow, theme_.bg_panel, Style::Bold);
      for (const auto& t : ov.touches) {
        if (ry >= right.y + right.h - 1) break;
        std::string det = "   -> " + short_wt_name(t.worktree_path) + " (" + t.branch + ") " +
                          (t.is_dirty ? "[DIRTY] " : "") + (t.is_branch_changed ? "[COMMITS]" : "");
        canvas_.draw_text(right.x + 2, ry++, right.w - 4, det, theme_.fg_muted, theme_.bg_panel);
      }
    }
  }
}

void App::render_oplog_view(Rect left, Rect right) {
  canvas_.draw_box(left, "Time-Travel Op-Log (" + std::to_string(ops_.size()) + ")",
                   focus_pane_ == 0 ? theme_.border_focus : theme_.border,
                   theme_.bg_panel, theme_.fg, focus_pane_ == 0);

  int inner_h = std::max(1, left.h - 2);
  int start = 0;
  if (selected_op_ >= inner_h) start = selected_op_ - inner_h + 1;

  for (int i = 0; i < inner_h && start + i < static_cast<int>(ops_.size()); ++i) {
    int idx = start + i;
    const auto& op = ops_[static_cast<size_t>(idx)];
    bool sel = (idx == selected_op_);
    Color bg = sel ? theme_.bg_select : theme_.bg_panel;
    int y = left.y + 1 + i;
    canvas_.fill_rect({left.x + 1, y, left.w - 2, 1}, theme_.fg, bg, " ");

    std::string line = format_timestamp(op.timestamp) + " [" + op.action + "] " + op.summary;
    canvas_.draw_text(left.x + 2, y, left.w - 4, line,
                      op.is_restore ? theme_.cyan : theme_.fg, bg,
                      sel ? Style::Bold : Style::None);
  }

  canvas_.draw_box(right, "Diff: Selected Snapshot vs Current State",
                   focus_pane_ == 1 ? theme_.border_focus : theme_.border,
                   theme_.bg_panel, theme_.fg, focus_pane_ == 1);
  if (!op_diff_) {
    canvas_.draw_text(right.x + 2, right.y + 2, right.w - 4,
                      "No snapshot selected.", theme_.fg_muted, theme_.bg_panel);
    return;
  }

  int y_off = right.y + 1;
  for (const auto& rc : op_diff_->ref_changes) {
    if (y_off >= right.y + right.h - 2) break;
    canvas_.draw_text(right.x + 2, y_off++, right.w - 4, rc, theme_.yellow, theme_.bg_panel, Style::Bold);
  }
  int rem_h = (right.y + right.h - 1) - y_off;
  if (rem_h > 0) {
    render_diff_lines({right.x + 1, y_off, std::max(1, right.w - 2), rem_h},
                      op_diff_->file_diffs, op_diff_scroll_, false);
  }
}

void App::render_modal(int w, int h) {
  int mw = std::min(70, w - 4);
  int mh = 7;
  int mx = (w - mw) / 2;
  int my = (h - mh) / 2;
  canvas_.draw_box({mx, my, mw, mh}, modal_title_, theme_.border_focus, theme_.bg_header, theme_.accent, true);
  canvas_.draw_text(mx + 2, my + 2, mw - 4, modal_prompt_, theme_.fg, theme_.bg_header);
  if (modal_ == ModalKind::Input) {
    canvas_.fill_rect({mx + 2, my + 4, mw - 4, 1}, theme_.fg, theme_.bg, " ");
    canvas_.draw_text(mx + 2, my + 4, mw - 4, modal_input_ + "_", theme_.cyan, theme_.bg, Style::Bold);
  } else if (modal_ == ModalKind::Confirm) {
    canvas_.draw_text(mx + 2, my + 4, mw - 4, "[Enter/y] Confirm   [Esc/n] Cancel",
                      theme_.yellow, theme_.bg_header, Style::Bold);
  }
}

void App::render_palette_overlay(int w, int h) {
  int pw = std::min(74, w - 4);
  int ph = std::min(18, h - 4);
  int px = (w - pw) / 2;
  int py = std::max(2, (h - ph) / 3);
  canvas_.draw_box({px, py, pw, ph}, "Command Palette (Ctrl+K)", theme_.border_focus,
                   theme_.bg_header, theme_.accent, true);
  canvas_.fill_rect({px + 2, py + 1, pw - 4, 1}, theme_.fg, theme_.bg, " ");
  canvas_.draw_text(px + 2, py + 1, pw - 4, "> " + palette_query_ + "_", theme_.cyan, theme_.bg, Style::Bold);

  auto list = filtered_palette();
  for (int i = 0; i < ph - 4 && i < static_cast<int>(list.size()); ++i) {
    bool sel = (i == palette_selected_);
    Color bg = sel ? theme_.bg_select : theme_.bg_header;
    int y = py + 3 + i;
    canvas_.fill_rect({px + 2, y, pw - 4, 1}, theme_.fg, bg, " ");
    canvas_.draw_text(px + 3, y, pw - 14, list[static_cast<size_t>(i)].label, theme_.fg, bg);
    const std::string& sc = list[static_cast<size_t>(i)].shortcut;
    canvas_.draw_text(px + pw - 3 - static_cast<int>(sc.size()), y, static_cast<int>(sc.size()),
                      sc, theme_.yellow, bg, Style::Bold);
  }
}

void App::render_help_overlay(int w, int h) {
  int hw = std::min(76, w - 4);
  int hh = std::min(20, h - 4);
  int hx = (w - hw) / 2;
  int hy = (h - hh) / 2;
  canvas_.draw_box({hx, hy, hw, hh}, "gitcraft Keyboard Shortcuts", theme_.border_focus,
                   theme_.bg_header, theme_.accent, true);
  const char* lines[] = {
      "1..5         Switch Views (Files / Graph / Stack / Worktrees / Op-Log)",
      "Tab / ← →    Switch Pane Focus (List <-> Diff/Details)",
      "j/k / ↑↓     Navigate / Scroll",
      "Space / s    Stage or Unstage selected file",
      "h            Stage or Unstage active hunk",
      "v            Toggle Unified vs Side-by-Side Diff",
      "m / Enter    Open 3-Way Merge Studio (on conflict) / Checkout / Restore",
      "c / A        Commit staged changes / Amend HEAD",
      "u            Time-Travel Undo (restores HEAD, branches, index, worktree)",
      "R / n / a    Stack: Cascade Restack / New Child Branch / Absorb Fixups",
      "Ctrl+K       Open Command Palette",
      "q / Ctrl+C   Quit gitcraft",
  };
  int y = hy + 2;
  for (const char* l : lines) {
    if (y >= hy + hh - 2) break;
    canvas_.draw_text(hx + 2, y++, hw - 4, l, theme_.fg, theme_.bg_header);
  }
  canvas_.draw_text(hx + 2, hy + hh - 2, hw - 4, "Press Esc or Enter to close", theme_.fg_muted, theme_.bg_header);
}

void App::render_merge3_overlay(int w, int h) {
  if (!merge_doc_) return;
  Rect box{1, 2, w - 2, h - 3};
  canvas_.draw_box(box, "3-Way Merge Studio: " + merge_doc_->path +
                            " (unresolved: " + std::to_string(merge_doc_->unresolved_count()) + ")",
                   theme_.border_focus, theme_.bg_panel, theme_.accent, true);

  std::vector<const MergeConflict*> conflicts;
  for (const auto& seg : merge_doc_->segments) {
    if (seg.is_conflict) conflicts.push_back(&seg.conflict);
  }
  if (conflicts.empty()) return;
  int idx = std::clamp(merge_conflict_idx_, 0, static_cast<int>(conflicts.size()) - 1);
  const MergeConflict* mc = conflicts[static_cast<size_t>(idx)];

  int col_w = (box.w - 4) / 3;
  int top_h = (box.h - 5) / 2;
  int y0 = box.y + 2;

  auto draw_col = [&](int cx, const std::string& title, Color c, const std::vector<std::string>& lines) {
    canvas_.draw_box({cx, y0, col_w, top_h}, title, c, theme_.bg, c, false);
    for (int i = 0; i < top_h - 2 && i < static_cast<int>(lines.size()); ++i) {
      canvas_.draw_text(cx + 1, y0 + 1 + i, col_w - 2, lines[static_cast<size_t>(i)], theme_.fg, theme_.bg);
    }
  };

  draw_col(box.x + 1, "[1] Ours (" + mc->ours_label + ")", theme_.green, mc->ours_lines);
  draw_col(box.x + 2 + col_w, "[3] Base", theme_.yellow, mc->base_lines);
  draw_col(box.x + 3 + 2 * col_w, "[2] Theirs (" + mc->theirs_label + ")", theme_.cyan, mc->theirs_lines);

  int res_y = y0 + top_h;
  int res_h = box.y + box.h - 2 - res_y;
  canvas_.draw_box({box.x + 1, res_y, box.w - 2, res_h},
                   "Result — [1]Ours [2]Theirs [3]Base [b]Both [n/p]Next/Prev [w]Save & Stage",
                   theme_.accent, theme_.bg, theme_.accent, true);
  auto resolved = mc->resolved_lines();
  for (int i = 0; i < res_h - 2 && i < static_cast<int>(resolved.size()); ++i) {
    canvas_.draw_text(box.x + 2, res_y + 1 + i, box.w - 4, resolved[static_cast<size_t>(i)], theme_.fg, theme_.bg);
  }
}

void App::render() {
  int w = canvas_.width();
  int h = canvas_.height();
  canvas_.clear(theme_.fg, theme_.bg);

  render_header(w);

  int body_y = 2;
  int body_h = std::max(4, h - 3);
  int left_w = std::max(24, w * 38 / 100);
  int right_w = std::max(24, w - left_w);
  Rect left{0, body_y, left_w, body_h};
  Rect right{left_w, body_y, right_w, body_h};

  switch (tab_) {
    case ViewTab::Files: render_files_view(left, right); break;
    case ViewTab::Graph: render_graph_view(left, right); break;
    case ViewTab::Stack: render_stack_view(left, right); break;
    case ViewTab::Worktrees: render_worktrees_view(left, right); break;
    case ViewTab::OpLog: render_oplog_view(left, right); break;
  }

  render_footer(w, h);

  if (modal_ == ModalKind::Input || modal_ == ModalKind::Confirm) render_modal(w, h);
  else if (modal_ == ModalKind::Palette) render_palette_overlay(w, h);
  else if (modal_ == ModalKind::Help) render_help_overlay(w, h);
  else if (modal_ == ModalKind::Merge3) render_merge3_overlay(w, h);

  term_.write_raw(canvas_.render_diff(term_.color_capability()));
  dirty_render_ = false;
}

int App::run() {
  if (!term_.enter()) {
    std::fprintf(stderr, "gitcraft TUI requires an interactive terminal (use subcommands like 'gitcraft status' in pipes).\n");
    return 1;
  }
  auto sz = term_.size();
  canvas_.resize(sz.cols, sz.rows);
  refresh_all();

  while (running_) {
    if (!toast_msg_.empty() && std::chrono::steady_clock::now() >= toast_expires_) {
      toast_msg_.clear();
      dirty_render_ = true;
    }
    if (dirty_render_) {
      render();
    }
    InputEvent ev = term_.poll_event(33);
    if (ev.key != Key::None) {
      handle_event(ev);
    }
  }

  term_.leave();
  return 0;
}

}  // namespace gitcraft::tui
