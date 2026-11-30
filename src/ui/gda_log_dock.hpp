#ifndef GODOT_AUTOPILOT_GDA_LOG_DOCK_HPP
#define GODOT_AUTOPILOT_GDA_LOG_DOCK_HPP

#include <chrono>
#include <cstddef>
#include <deque>
#include <string>
#include <unordered_map>

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/editor_dock.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/rich_text_label.hpp>
#include <godot_cpp/variant/variant.hpp>

#include "../core/observability/log_system.hpp"

namespace godot_autopilot {

class GdaLogDock : public godot::EditorDock {
  GDCLASS(GdaLogDock, godot::EditorDock)

  godot::RichTextLabel *log_display;
  godot::LineEdit *search_box;
  godot::Button *filter_buttons[4];
  godot::OptionButton *category_filter;
  godot::Button *clear_button;
  godot::Button *collapse_button;
  godot::Button *detail_button;
  godot::Button *open_logs_button;
  godot::Button *open_traces_button;
  godot::Button *trace_button;

  struct ThemeCache {
    godot::Color error_color;
    godot::Color warning_color;
    godot::Color info_color;
    godot::Color debug_color;
  };
  ThemeCache theme_cache;

  LogSystem *log_system;
  bool collapse = false;
  bool show_time_ = true;
  bool show_detail_ = false;
  bool trace_mode_ = false;
  std::string selected_trace_;
  static constexpr int LINE_LIMIT = 5000;
  static constexpr float DEFAULT_DOCK_HEIGHT = 200.0f;
  size_t last_index_ = 0;
  std::chrono::steady_clock::time_point last_poll_time_{};
  bool has_polled_ = false;

  struct CollapsedSlot {
    LogEntry entry;
    int count = 0;
  };
  std::deque<CollapsedSlot> collapsed_slots_;
  std::unordered_map<std::string, size_t> collapsed_slot_by_message_;
  std::unordered_map<std::string, std::string> collapsed_detail_by_message_;

protected:
  static void _bind_methods();

public:
  GdaLogDock();

  void refresh();
  void poll_new_entries();
  static godot::String format_hms(std::chrono::system_clock::time_point tp);

  void _notification(int p_what);

private:
  void _update_theme();
  bool _add_log_line(const LogEntry &entry, int count = 1);
  void _apply_entry_style(LogLevel level);
  void _update_filter_counts();
  bool _check_display(const LogEntry &entry) const;
  bool _matches_search(const LogEntry &entry) const;
  void _append_collapsed_slot(CollapsedSlot &slot);
  void _consume_new_entries(const std::vector<LogEntry> &entries);
  void _rebuild_log();
  void _on_search_changed(const godot::String &text);
  void _on_filter_toggled(bool active, int level_idx);
  void _on_category_changed(int index);
  void _on_clear();
  void _on_collapse_toggled(bool enabled);
  void _on_detail_toggled(bool enabled);
  void _on_open_logs();
  void _on_open_traces();
  void _on_trace_toggled(bool enabled);
  void _on_meta_clicked(const godot::Variant &meta);
  void _rebuild_trace_view();
};

} // namespace godot_autopilot

#endif
