#include "app/hud/editor.hpp"
#include "app/hud/editor_layout.hpp"
#include "app/settings_panel.hpp"
#include "platform/platform.hpp"

#include <fstream>
#include <iostream>

namespace {
using namespace openbus;
using namespace openbus::app;
namespace controls = hud_controls;
using Key = HudEditor::Command;
using Rect = dialog::Rect;

void check(bool ok, const char *message) {
  if (!ok)
    throw std::runtime_error(message);
}

struct Screen {
  int w, h;
  dialog::Layout form;
  controls::Preview canvas;
  Options o;
  HudEditor editor;

  Screen(int width = 1152, int height = 675)
      : w(width), h(height), form(w, h, controls::width, controls::height),
        canvas(w, h) {
    editor.open();
  }
  void key(Key k) { editor.command(o, k); }
  void click(Rect r, float relative = .5f) {
    const float x = form.left(r.x + r.w * relative),
                y = form.top(r.y + r.h / 2);
    editor.pointer(o, x, y, w, h, true);
    editor.pointer(o, x, y, w, h, false);
  }
  void drag(Rect r, float dx, float dy, bool return_to_start = false) {
    const float x = form.left(r.x + r.w / 2), y = form.top(r.y + r.h / 2);
    const float scale = form.scale * canvas.scale;
    editor.pointer(o, x, y, w, h, true);
    for (float fraction : {.1f, .4f, .8f, 1.f})
      editor.motion(o, x + fraction * dx * scale, y + fraction * dy * scale, w,
                    h);
    if (return_to_start)
      editor.motion(o, x, y, w, h);
    editor.pointer(o, x, y, w, h, false);
  }
  Rect bounds() const {
    return canvas.project(hud_bounds(o, o.hud.front(), w, h));
  }
  void type(std::string_view text) { editor.text(o, text); }
};

void layouts() {
  Screen s(3440, 1440);
  const auto original = s.o.hud;
  s.click(controls::top(1));
  check(s.o.hud_padding_x == 472, "ultrawide preset uses physical pixels");
  s.click(controls::top(3));
  check(s.o.hud.empty(), "empty preset remains available");
  s.click(controls::undo);
  check(s.o.hud == original && s.o.hud_padding_x == 472,
        "undo restores entire preset");
  s.click(controls::redo);
  check(s.o.hud.empty(), "redo restores empty preset");
  s.key(Key::Undo);
  s.click(controls::mirrors);
  s.key(Key::Redo);
  check(!s.o.hud_avoid_mirrors && s.o.hud == original, "branch discards redo");
  s.o.tyre_response = 70;
  s.key(Key::Undo);
  s.key(Key::Undo);
  check(s.o.hud_padding_x == 32 && s.o.hud_avoid_mirrors &&
            s.o.tyre_response == 70,
        "history isolated to layout preferences");
  s.click(controls::enabled);
  check(!s.o.driving_aids, "startup overlay toggle");
  s.key(Key::Undo);
  check(s.o.driving_aids, "restore startup overlay toggle");
  s.key(Key::Duplicate);
  check(s.o.hud == original, "built-in panels stay unique");
  s.click(controls::visibility);
  s.click(controls::add);
  s.click(controls::tile(23));
  check(s.o.hud == original, "adding a hidden panel restores it");
  s.click(controls::top(2));
  check(s.o.hud.size() == 4 && s.o.hud[0].kind == "label", "compact preset");
  s.click(controls::preview);
  s.key(Key::Remove);
  s.editor.move(s.o, 1, 1);
  check(s.editor.previewing() && s.o.hud.size() == 4 && s.o.hud[0].x == 0,
        "preview consumes editing shortcuts");
  s.key(Key::Back);
  check(!s.editor.previewing() && s.editor.active(),
        "escape returns to editing");
  s.key(Key::Preview);
  s.click(controls::top(3));
  check(!s.editor.previewing() && s.o.hud.size() == 4,
        "preview click cannot change draft");
  s.click(controls::done);
  check(!s.editor.active(), "done returns to settings");
  s.editor.open();
  s.key(Key::Undo);
  check(s.o.hud.size() == 4, "history ends when the editor closes");
}

void positions() {
  Screen s;
  s.o.hud = {{"label", 0}};
  const auto initial = s.o.hud;
  s.click(s.bounds());
  check(s.o.hud == initial, "selection must not move anchored elements");
  s.drag(s.bounds(), 70, 45);
  check(s.o.hud[0].free && s.o.hud[0].x == 102 && s.o.hud[0].y == 77,
        "drag produces physical coordinates");
  s.key(Key::Undo);
  check(s.o.hud == initial, "multi-event drag is a single undo");
  s.drag(s.bounds(), 30, 18, true);
  check(s.o.hud == initial, "return restores original anchor");
  s.key(Key::Redo);
  check(s.o.hud[0].free, "empty gesture preserves redo");
  s.click(controls::snapping);
  s.drag(s.bounds(), -65, -39);
  check(s.o.hud[0].x == 32 && s.o.hud[0].y == 32, "snap to edge padding");
  s.o.hud.push_back({"label", 0, 300, 180});
  s.drag(s.bounds(), 101, 176);
  check(s.o.hud[0].x == 132 && s.o.hud[0].y == 212,
        "snap to neighbour edge and row");
  s.drag(s.bounds(), 5000, -5000);
  check(s.o.hud[0].x == s.w - 200 && s.o.hud[0].y == 0, "clamp outside canvas");
  for (int anchor : {0, 4, 8}) {
    s.click(controls::cell(anchor));
    const auto grip = controls::grip(s.bounds(), s.o.hud[0]);
    const float sign = anchor == 8 ? -1.f : 1.f;
    s.drag(grip, sign * 24, sign * 10);
    check(s.o.hud[0].width == (anchor == 4 ? 248 : 224) &&
              s.o.hud[0].height == (anchor == 4 ? 56 : 46) &&
              !s.o.hud[0].free && s.o.hud[0].anchor == anchor,
          "resize grows away from the selected anchor");
    s.click(controls::reset);
    check(s.o.hud[0].width == 200 && s.o.hud[0].height == 36,
          "reset dimensions");
  }
  s.click(controls::free_position);
  s.drag(controls::grip(s.bounds(), s.o.hud[0]), -500, -120);
  check(s.o.hud[0].width == 60 && s.o.hud[0].height == 24,
        "minimum dimensions");
  s.drag(controls::grip(s.bounds(), s.o.hud[0]), 800, 800);
  check(s.o.hud[0].width == 720 && s.o.hud[0].height == 720,
        "maximum dimensions");
}

void layers() {
  Screen s;
  s.o.hud = {{"label", 0}};
  for (int n = 1; n < hud_limit + 2; ++n)
    s.key(Key::Duplicate);
  check(s.o.hud.size() == hud_limit, "duplicate respects limit");
  s.click(controls::visibility);
  check(!s.o.hud.back().visible, "newest item selected across pages");
  s.click(controls::prev);
  s.editor.move(s.o, 10, 0);
  check(s.o.hud[39].x == 10, "previous page selects its last element");
  s.click(controls::next);
  s.click(controls::row(5));
  s.editor.move(s.o, 1, 0);
  check(s.o.hud[45].x == 1, "visible row on last page");
  s.key(Key::Next);
  s.click(controls::remove);
  check(s.o.hud.size() == 47 && !s.o.hud.back().visible, "remove across pages");
  s.key(Key::Undo);
  s.editor.move(s.o, -1, 0);
  check(s.o.hud[46].x == -1, "undo restores the selection");
  for (int n = 0; n < 80; ++n)
    s.editor.move(s.o, 1, 0);
  for (int n = 0; n < 80; ++n)
    s.key(Key::Undo);
  check(s.o.hud[46].x == 15, "history is bounded to 64 changes");
}

struct Scratch {
  fs::path root =
      platform::temporary_directory(fs::temp_directory_path(), "openbus-hud-");
  ~Scratch() {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
};

void fields(const Content &content, const fs::path &path) {
  Screen s;
  s.o.hud = {{"label", 1}};
  const auto text = [&]() -> const auto & { return s.o.hud[0].pattern; };
  s.click(controls::field);
  s.type("A");
  s.type("\xc3\xa9");
  s.type("\xe4\xb8\xad");
  s.type("B");
  const std::string original = "A\xc3\xa9\xe4\xb8\xad"
                               "B";
  check(text() == original, "UTF-8 typing");
  s.key(Key::Undo);
  check(text().empty(), "typing coalesces into one undo");
  s.key(Key::Redo);
  s.click(controls::field);
  s.key(Key::Left);
  s.type("\b");
  s.key(Key::Left);
  s.key(Key::Delete);
  check(text() == "AB", "delete and backspace remove whole characters");
  s.click(controls::token(2));
  check(text() == "A{distance}B", "insert field at the caret");
  s.key(Key::Home);
  s.type("1");
  s.key(Key::End);
  s.type("2");
  check(text() == "1A{distance}B2", "Home and End");
  s.key(Key::SelectAll);
  s.click(controls::token(23));
  check(text() == "{speed}", "field replaces selected text");
  s.key(Key::SelectAll);
  s.type("multiple\nlines");
  s.type("\xc3");
  s.type(std::string(257, 'a'));
  check(text() == "{speed}", "invalid text leaves selection intact");
  s.type(std::string(254, 'a'));
  s.type("\xc3\xa9");
  s.type("!");
  check(text().size() == 256 && text().ends_with("\xc3\xa9"),
        "byte limit is atomic");
  s.key(Key::SelectAll);
  s.key(Key::Delete);
  check(text().empty(), "delete selection");
  s.type("{not-a-field}");
  DrivingReport report;
  const MenuContext context(content, s.o, report);
  const auto draw = [&] {
    render::Frame f;
    f.width = s.w;
    f.height = s.h;
    s.editor.draw(f, s.o, context);
    return f.ui.items;
  };
  check(std::ranges::any_of(
            draw(),
            [](const auto &i) { return i.text.contains("Unknown field"); }),
        "display unknown field warning");
  s.click(controls::clear);
  s.type("{line}   \"{destination}\"");
  s.click(controls::styling);
  check(!s.editor.entering_text(), "focus leaves text on style switch");
  s.click(controls::font_size, .92f);
  s.click(controls::align_button(2));
  s.click(controls::swatch(4));
  const auto &item = s.o.hud.front();
  check(item.text_size == 18 && item.alignment == 2 && item.color == 4,
        "style controls edit displayed element");
  s.key(Key::Preview);
  const auto preview = draw();
  check(std::ranges::any_of(preview,
                            [&](const auto &i) {
                              return i.text == text() &&
                                     i.align == render::Overlay::Align::Right &&
                                     i.color == hud_color(item);
                            }),
        "startup preview uses draft text style");
  check(std::ranges::any_of(preview,
                            [](const auto &i) {
                              return i.text.starts_with("Layout only") &&
                                     i.y > 70;
                            }),
        "preview help avoids a top centre label");
  std::ofstream(path) << Preferences::current(s.o).encode();
  check(Preferences::read(path).values.hud == s.o.hud,
        "saved text style round trip");
  const std::string prefix =
      "OMSI_NATIVE_SETTINGS 1\ndriving-aids 1\nhud-layout 1\nhud-item ";
  for (const auto *extra :
       {" 9 0", " 33 1", " 12 3", " 12", " 18 1 more", " 17.5 1", " 17 0.5"}) {
    std::ofstream(path) << prefix << "label 0 0 0 100 200 0 85 1 0 \"\" 36"
                        << extra << '\n';
    try {
      (void)Preferences::read(path);
    } catch (const std::invalid_argument &) {
      continue;
    }
    throw std::runtime_error("malformed text style accepted");
  }
  for (const auto *height : {"", " 36"}) {
    std::ofstream(path) << prefix << "label 4 0 0 100 200 0 85 1 0 \"\""
                        << height << '\n';
    check(Preferences::read(path).values.hud.front() == HudItem{"label"},
          "legacy text defaults");
  }
}

void numeric_input(const Content &content) {
  Screen s;
  s.click(controls::row(3));
  s.click(controls::prop(3));
  s.type("119");
  s.key(Key::Confirm);
  check(s.editor.entering_text() && s.o.hud[3].width == 224,
        "invalid map width keeps the edit open");
  s.key(Key::SelectAll);
  s.type("320");
  s.key(Key::Confirm);
  check(!s.editor.entering_text() && s.o.hud[3].width == 320,
        "type an exact width");
  s.key(Key::Undo);
  check(s.o.hud[3].width == 224, "one undo for a numeric edit");
  s.key(Key::Redo);
  s.click(controls::prop(4));
  s.type("215");
  s.click(controls::prop(0));
  s.type("-43");
  s.key(Key::End);
  s.key(Key::Left);
  s.key(Key::Delete);
  s.type("7");
  s.key(Key::Confirm);
  check(s.o.hud[3].height == 215 && s.o.hud[3].x == -47 &&
            s.o.hud[3].width == 320,
        "accept on focus change and edit signed offset");
  s.click(controls::prop(0));
  s.type("1");
  s.key(Key::Back);
  check(s.o.hud[3].x == -47, "escape discards just the active value");
  s.click(controls::prop(0), .95f);
  check(s.o.hud[3].x == -39, "stepper still adjusts by eight pixels");
  s.click(controls::top(3));
  s.click(controls::padding(0));
  s.type("4096");
  s.key(Key::Confirm);
  check(s.o.hud_padding_x == 4096 && s.o.hud.empty(),
        "layout padding can be edited with no selection");
  s.click(controls::add);
  s.click(controls::tile(0));
  s.click(controls::clear);
  s.click(controls::prop(6));
  s.type("foo");
  s.type("73");
  render::Frame f;
  f.width = s.w;
  f.height = s.h;
  DrivingReport report;
  s.editor.draw(f, s.o, MenuContext(content, s.o, report));
  check(std::ranges::any_of(
            f.ui.items,
            [](const auto &i) { return i.text.contains("Range  0 to 100"); }),
        "opacity hint is independent of the empty template");
  s.key(Key::Confirm);
  s.click(controls::styling);
  s.click(controls::font_size);
  s.type("32");
  s.key(Key::Confirm);
  check(s.o.hud[0].background == 73 && s.o.hud[0].text_size == 32 &&
            s.o.hud[0].pattern.empty(),
        "enter style values independently of the label");
}

void settings(const Content &content) {
  auto o = Options::parse(std::array<std::string_view, 1>{"--hud-preview"});
  check(o.hud_preview && o.hud_editor && o.sheet == Sheet::Settings &&
            o.settings_tab == SettingsTab::Interface,
        "direct preview command");
  DrivingReport report;
  MenuContext context(content, o, report);
  SettingsPanel panel;
  panel.show(context, o.settings_tab);
  panel.open_editor(o.hud_preview);
  check(panel.overlay_preview() && panel.overlay_preview() != &o,
        "preview uses the draft");
  panel.action(context, SettingsPanel::Key::Cancel);
  panel.editor_move(10, 20);
  panel.editor_command(Key::Preview);
  check(panel.overlay_preview()->hud.front().x == 10 && o.hud == standard_hud(),
        "preview never commits");
  panel.action(context, SettingsPanel::Key::Cancel);
  panel.action(context, SettingsPanel::Key::Cancel);
  panel.action(context, SettingsPanel::Key::Cancel);
  check(!panel.open() && o.hud == standard_hud(),
        "cancel preserves applied profile");
  panel.show(context);
  check(panel.open() && !panel.editor(),
        "the CLI preview does not override later Settings visits");
}

void fit(const Content &content) {
  for (const auto [w, h] :
       {std::pair{480, 270}, {960, 540}, {1280, 720}, {3440, 1440}}) {
    for (const int scale : {0, 50, 67, 75, 100, 150}) {
      set_interface_scale(scale);
      Screen s(w, h);
      DrivingReport report;
      MenuContext context(content, s.o, report);
      const auto fit_view = [&] {
        render::Frame f;
        f.width = w;
        f.height = h;
        s.editor.draw(f, s.o, context);
        for (const auto &item : f.ui.items)
          if (item.kind == render::Overlay::Kind::Box ||
              item.kind == render::Overlay::Kind::Text)
            check(item.x >= -1 && item.y >= -1 &&
                      item.x + item.w <= float(w) + 1 &&
                      item.y + item.h <= float(h) + 1 && item.w >= 0 &&
                      item.h >= 0,
                  "editor controls must fit the viewport");
      };
      fit_view();
      s.click(controls::add);
      fit_view();
      s.click(controls::tile(hud_templates().size() - 1));
      check(s.o.hud.back().pattern == "{doors}", "last template is selectable");
      fit_view();
      s.click(controls::styling);
      fit_view();
      s.click(controls::align_button(2));
      check(s.o.hud.back().alignment == 2, "scaled hit testing");
    }
  }
  set_interface_scale(100);
}
} // namespace

int main() try {
  Scratch temp;
  Content content(temp.root);
  layouts();
  positions();
  layers();
  fields(content, temp.root / "draft.omsp");
  numeric_input(content);
  settings(content);
  fit(content);
  std::cout << "HUD editor checks passed\n";
  return 0;
} catch (const std::exception &error) {
  std::cerr << error.what() << '\n';
  return 1;
}
