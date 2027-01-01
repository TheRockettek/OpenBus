#pragma once

#include "app/menu_context.hpp"
#include "hud.hpp"

#include <deque>

namespace openbus::app {

// The editor borrows the settings draft for each operation. History contains
// only layout data, never a second copy of a service, camera or simulation.
class HudEditor {
public:
  enum class Command {
    Back,
    Confirm,
    Previous,
    Next,
    Undo,
    Redo,
    Preview,
    Duplicate,
    Remove,
    Home,
    End,
    Left,
    Right,
    Delete,
    SelectAll
  };

  void open(bool preview = false);
  void close();
  bool active() const { return visible; }
  bool entering_text() const { return visible && typing; }
  bool previewing() const { return visible && full_size; }
  void command(Options &, Command);
  void text(Options &, std::string_view);
  void move(Options &, int dx, int dy);
  void motion(Options &, float x, float y, int w, int h);
  void pointer(Options &, float x, float y, int w, int h, bool down);
  void draw(render::Frame &, const Options &, const MenuContext &) const;

private:
  struct Snapshot {
    HudLayout items;
    int padding_x, padding_y;
    bool enabled, avoid;
    std::size_t selection;
  };
  struct Drag {
    bool resize;
    float x, y;
    HudRect initial;
    int width, height;
    Snapshot before;
  };
  // Store member selectors, never addresses inside the resizable draft.
  struct Number {
    HudRect bounds;
    int minimum, maximum;
    int HudItem::*item{};
    int Options::*layout{};
    std::string input{};
    int &value(Options &, std::size_t index) const;
    std::optional<int> parsed() const;
  };
  std::optional<Number> number;
  std::deque<Snapshot> past, future;
  std::optional<Drag> drag;
  std::optional<float> guide_x, guide_y;
  std::size_t current{}, first{}, caret{};
  bool visible{}, typing{}, catalogue{}, full_size{}, style{}, snap{};
  bool select_all{}, typed{};
  std::string_view notice;
  Snapshot snapshot(const Options &) const;
  void remember(const Options &, Snapshot);
  void finish_drag(const Options &);
  void restore(Options &, bool redo);
  void select(const Options &, std::size_t index);
  void click(Options &, const dialog::Layout &, float, float, int, int);
  void edit(std::string &, std::string_view);
  void finish_number(Options &, bool accept);
};
} // namespace openbus::app
