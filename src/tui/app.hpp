#pragma once

#include "core/diff.hpp"
#include "core/git_graph.hpp"
#include "core/git_status.hpp"
#include "core/merge3.hpp"
#include "core/oplog.hpp"
#include "core/repo.hpp"
#include "core/stack.hpp"
#include "core/syntax.hpp"
#include "core/worktree.hpp"
#include "tui/canvas.hpp"
#include "tui/term.hpp"

#include <chrono>
#include <string>
#include <vector>

namespace gitcraft::tui {

enum class ViewTab { Files = 0, Graph = 1, Stack = 2, Worktrees = 3, OpLog = 4 };

enum class ModalKind { None, Input, Confirm, Help, Palette, Merge3 };

struct FileListItem {
  enum class Group { Conflict, Staged, Unstaged, Untracked };
  Group group = Group::Unstaged;
  FileStatus status;
};

struct PaletteAction {
  std::string id;
  std::string label;
  std::string shortcut;
};

class App {
 public:
  explicit App(Repo repo);
  int run();

 private:
  Repo repo_;
  Terminal term_;
  Canvas canvas_;
  Theme theme_;

  bool running_ = true;
  bool dirty_render_ = true;

  ViewTab tab_ = ViewTab::Files;
  int focus_pane_ = 0;  // 0 = left list, 1 = right detail/diff
  bool side_by_side_ = false;

  // Cached repo state
  RepoStatus status_;
  std::vector<FileListItem> file_items_;
  int selected_file_ = 0;
  std::vector<FileDiff> active_diffs_;
  int diff_scroll_ = 0;
  int current_hunk_ = 0;

  std::vector<CommitNode> commits_;
  int selected_commit_ = 0;
  std::vector<FileDiff> commit_diffs_;
  int commit_diff_scroll_ = 0;

  std::vector<stack::StackNode> stack_nodes_;
  int selected_stack_ = 0;
  std::vector<std::string> stack_log_lines_;

  std::vector<WorktreeInfo> worktrees_;
  int selected_wt_ = 0;
  std::vector<WorktreeOverlap> overlaps_;

  std::vector<oplog::OpEntry> ops_;
  int selected_op_ = 0;
  std::optional<oplog::OpDiffSummary> op_diff_;
  int op_diff_scroll_ = 0;

  // Overlays & modals
  ModalKind modal_ = ModalKind::None;
  std::string modal_title_;
  std::string modal_prompt_;
  std::string modal_input_;
  std::string modal_action_id_;
  std::string modal_payload_;

  std::vector<PaletteAction> palette_actions_;
  std::string palette_query_;
  int palette_selected_ = 0;

  std::optional<MergeDocument> merge_doc_;
  int merge_conflict_idx_ = 0;

  std::string toast_msg_;
  bool toast_is_error_ = false;
  std::chrono::steady_clock::time_point toast_expires_{};

  void refresh_all();
  void refresh_active_file_diff();
  void refresh_commit_diff();
  void refresh_op_diff();

  void set_toast(const std::string& msg, bool is_error = false);
  void handle_event(const InputEvent& ev);
  void handle_modal_event(const InputEvent& ev);
  void handle_merge3_event(const InputEvent& ev);
  void handle_palette_event(const InputEvent& ev);

  void execute_action(const std::string& id, const std::string& input = "");
  void open_input_modal(const std::string& action_id,
                        const std::string& title,
                        const std::string& prompt,
                        const std::string& initial = "",
                        const std::string& payload = "");
  void open_confirm_modal(const std::string& action_id,
                          const std::string& title,
                          const std::string& prompt,
                          const std::string& payload = "");
  void open_merge_studio(const std::string& rel_path);

  void render();
  void render_header(int w);
  void render_footer(int w, int h);
  void render_files_view(Rect left, Rect right);
  void render_graph_view(Rect left, Rect right);
  void render_stack_view(Rect left, Rect right);
  void render_worktrees_view(Rect left, Rect right);
  void render_oplog_view(Rect left, Rect right);
  void render_diff_lines(Rect area,
                         const std::vector<FileDiff>& diffs,
                         int& scroll,
                         bool show_hunk_cursor);
  void render_modal(int w, int h);
  void render_merge3_overlay(int w, int h);
  void render_palette_overlay(int w, int h);
  void render_help_overlay(int w, int h);

  std::vector<PaletteAction> filtered_palette() const;
  int list_len_for_tab() const;
  int& selected_idx_for_tab();
};

}  // namespace gitcraft::tui
