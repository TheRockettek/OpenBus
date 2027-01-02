#include "interface.hpp"
#include "platform/platform.hpp"
#include "render/theme.hpp"

#include "app/user_files.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace openbus::editor {
namespace {
constexpr auto accent = render::rgb(0x51e4c2);
constexpr auto amber = render::rgb(0xffb978);
std::string decimal(float value) {
  std::ostringstream out;
  out << std::fixed << std::setprecision(2) << value;
  return out.str();
}
} // namespace

Interface::Interface(Controller &c, DesktopOptions o)
    : ctl(c), work(c.workspace), options(std::move(o)), view(c) {
  const auto i = work.index(ctl.tile);
  level = work.map().sample(i, ctl.focus.x, ctl.focus.z).elevation;
  if (!ctl.palette.empty() && !ctl.selected)
    tool = Tool::Place;
  const auto &layers = work.history().layers;
  for (std::size_t i = 1; i < layers.size(); ++i)
    if (!layers[i].texture.empty()) {
      layer = static_cast<int>(i);
      break;
    }
  if (options.lane_editor)
    open_lanes();
  if (!options.browse.empty()) {
    dialog_open(Dialog::Assets);
    text(options.browse);
  } else if (!options.report.empty())
    show_report(options.report);
}
void Interface::notify(std::string text, bool error) {
  message = std::move(text);
  failure = error;
}
void Interface::inspect() {
  if (revision == work.revision() && inspected == ctl.selected)
    return;
  revision = work.revision();
  if (static_cast<std::size_t>(layer) >= work.history().layers.size())
    layer = 0;
  inspected = ctl.selected;
  selection.reset();
  if (inspected) {
    try {
      selection = work.describe(*inspected);
    } catch (const std::exception &e) {
      ctl.selected.reset();
      notify(e.what(), true);
    }
  }
}
void Interface::save() {
  if (options.save_path.empty()) {
    const auto folder = app::user_folder(work.content(), false, true);
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto stamp =
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    options.save_path =
        folder /
        platform::path(platform::utf8(work.history().folder.filename()) + "-" +
                       std::to_string(stamp) + ".obmap");
  }
  work.save(options.save_path);
  notify("Saved   " + platform::utf8(options.save_path));
  std::cout << "saved=" << std::quoted(platform::utf8(options.save_path))
            << '\n';
}
void Interface::cancel_drag() {
  scrolling = nullptr;
  stroke.clear();
  drag.reset();
  bend.reset();
  view.preview_offset.reset();
}
void Interface::pick_tool(Tool next) {
  cancel_drag();
  notify({});
  roads = handles = generate = lane_mode = drawing_link = false;
  link_targets.clear();
  incoming.reset();
  graph_tile.reset();
  graph.clear();
  tool = next;
  if (tool != Tool::Select)
    ctl.selected.reset();
  if (tool == Tool::Place && ctl.palette.empty())
    dialog_open(Dialog::Assets);
}
void Interface::choose_layer(int delta) {
  const auto &layers = work.history().layers;
  const auto total = static_cast<int>(layers.size());
  for (int i = 0; i < total; ++i) {
    layer = (layer + delta + total) % total;
    if (!layers[static_cast<std::size_t>(layer)].texture.empty())
      return;
  }
  throw std::runtime_error("This map has no resolved ground textures");
}
void Interface::adjust_radius(int n) {
  radius = std::clamp(radius + static_cast<float>(n), 1.f, 80.f);
}
void Interface::adjust_strength(int n) {
  const auto delta = static_cast<float>(n);
  if (tool >= Tool::Paint)
    opacity = std::clamp(opacity + .1f * delta, .1f, 1.f);
  else if (tool == Tool::Level)
    level = std::clamp(level + .25f * delta, -10000.f, 10000.f);
  else if (tool == Tool::Smooth)
    smoothing = std::clamp(smoothing + .1f * delta, .1f, 1.f);
  else
    strength = std::clamp(strength + .1f * delta, .1f, 25.f);
}
void Interface::move(Pixel p) {
  pointer = p;
  if (scrolling) {
    scrolling->jump(p.y, grab);
    return;
  }
  over_ui = p.x < 0 || p.y < 0 || dialog != Dialog::None ||
            std::any_of(
                buttons.begin(), buttons.end(),
                [&](const auto &b) { return b.contains(p); });
  if (bend) {
    move_handle(p);
    return;
  }
  hit = over_ui ? std::nullopt : view.terrain(p);
  if (!hit)
    return;
  if (!stroke.empty()) {
    const auto last = stroke.back();
    const auto d = std::hypot(hit->x - last.x, hit->z - last.z);
    const auto step = std::max(1.f, .3f * radius);
    if (d >= step) {
      const auto count = std::min(static_cast<int>(std::ceil(d / step)),
                                  512 - static_cast<int>(stroke.size()));
      for (int i = 1; i <= count; ++i) {
        const auto t = static_cast<float>(i) / static_cast<float>(count);
        stroke.push_back(
            {std::lerp(last.x, hit->x, t), std::lerp(last.z, hit->z, t)});
      }
    }
  }
  if (drag) {
    const auto i = work.index(drag->site.tile);
    const auto width = work.map().tiles.at(i).width;
    const auto &original = drag->item;
    const auto x = std::clamp(original.x + hit->x - drag->anchor.x, 0.f, width);
    const auto z = std::clamp(original.z + hit->z - drag->anchor.z, 0.f, width);
    const float before = work.map()
                             .sample(i, std::clamp(original.x, 0.f, width),
                                     std::clamp(original.z, 0.f, width))
                             .elevation;
    view.preview_offset =
        Point3{x - original.x, work.map().sample(i, x, z).elevation - before,
               z - original.z};
  }
}
void Interface::press(Pixel p, bool sample, bool ctrl) {
  cancel_drag();
  move(p);
  for (auto it = buttons.rbegin(); it != buttons.rend(); ++it) {
    if (it->contains(p)) {
      if (it->run)
        it->run();
      return;
    }
  }
  if (dialog != Dialog::None)
    return;
  notify({});
  if (ctrl) {
    if (const auto target = view.tile_at(p)) {
      if (target->vacant)
        work.create_tile(target->id, target->height);
      ctl.centre(target->id, target->focus);
      hit.reset();
      if (target->vacant)
        notify("Created tile   Ctrl + Z to undo");
    }
    return;
  }
  if (lane_mode) {
    click_lane(p, sample);
    return;
  }
  if (roads && handles && !sample) {
    float best = 10;
    for (const auto &s : view.segments())
      if (!s.file.empty() && s.length > 0)
        for (int grip : {0, 2, 1}) {
          auto q = view.project(
              s.point(0, 0, s.length * .5f * static_cast<float>(grip)));
          if (!q)
            continue;
          auto d = std::hypot(q->x - p.x, q->y - p.y);
          if (d < best) {
            best = d;
            bend = Bend{s, grip, p, 0, {}, work.revision(), ctl.tile};
          }
        }
    if (!bend)
      notify("Drag a white endpoint or amber midpoint");
    else
      notify("Editing spline " + std::to_string(bend->original.id) +
             "    Esc to cancel");
    return;
  }
  if (roads && generate && !sample && hit) {
    draft = {};
    draft.tile = ctl.tile;
    draft.start = *hit;
    draft.heading = yaw;
    dialog_open(Dialog::Crossing);
    return;
  }
  if (roads && !hit)
    return;
  if (roads && hit) {
    auto tile = work.load(work.index(ctl.tile));
    float nearest = 1e9f;
    const world::Spline *target = nullptr;
    for (const auto &s : tile.splines) {
      if (s.file.empty() || s.length <= 0)
        continue;
      int count = std::clamp(static_cast<int>(s.length / 2), 1, 512);
      for (int n = 0; n <= count; ++n) {
        auto q = s.point(
            0, 0, s.length * static_cast<float>(n) / static_cast<float>(count));
        float d = std::hypot(hit->x - q.x, hit->z - q.z);
        if (d < nearest) {
          nearest = d;
          target = &s;
        }
      }
    }
    draft = {};
    if (sample) {
      if (!target || nearest > 15)
        throw std::runtime_error("Shift-click within 15 m of a spline");
      draft = work.segment(ctl.tile, target->id);
    } else {
      draft.tile = ctl.tile;
      draft.junction = junction;
      draft.start = *hit;
      draft.heading = yaw;
      draft.length = 25;
      draft.file = junction ? last_junction : last_profile;
      if (junction && draft.file.empty())
        draft.file = ctl.palette;
      if (!junction && target && draft.file.empty())
        draft.file = target->file.lexically_relative(work.content().root());
    }
    dialog_open(Dialog::Road);
    return;
  }
  if (tool == Tool::Select) {
    const auto found = view.pick(p);
    if (!found) {
      ctl.selected.reset();
      return;
    }
    ctl.choose(found->site);
    inspect();
    if (sample) {
      copy();
      return;
    }
    if (hit && selection)
      drag = Move{found->site, *selection, {hit->x, hit->z}};
    return;
  }
  if (!hit)
    throw std::runtime_error("Choose a point on the active terrain tile");
  if (tool == Tool::Place) {
    if (ctl.palette.empty()) {
      dialog_open(Dialog::Assets);
      return;
    }
    ctl.selected = work.add(ctl.tile, ctl.palette, {hit->x, lift, hit->z}, yaw);
    notify("Placed   " + platform::utf8(ctl.palette.stem()));
  } else if (sample && tool < Tool::Paint) {
    level = hit->y;
    pick_tool(Tool::Level);
    notify("Sampled elevation   " + decimal(level) + " m");
  } else
    stroke.push_back({hit->x, hit->z});
}
void Interface::release(Pixel p) {
  if (scrolling) {
    move(p);
    scrolling = nullptr;
    return;
  }
  if (bend) {
    move(p);
    auto preview = std::move(bend->preview);
    cancel_drag();
    if (!preview) {
      notify("Drag cancelled");
      return;
    }
    auto r = work.segment(ctl.tile, preview->id);
    r.start = preview->start;
    r.heading = preview->heading;
    r.length = preview->length;
    r.radius = preview->radius;
    r.rise = *preview->delta_height;
    work.road(r);
    notify("Reshaped spline " + std::to_string(r.id) +
           "   Check lane connections");
    return;
  }
  if (!drag && stroke.empty())
    return;
  move(p);
  const auto shift = view.preview_offset;
  auto moving = std::move(drag);
  auto centres = std::move(stroke);
  cancel_drag();
  if (moving) {
    if (!hit || !shift || length(*shift) < .03f)
      return;
    const auto &v = moving->item;
    work.pose(moving->site, {v.x + shift->x, v.lift, v.z + shift->z}, v.yaw);
    notify("Moved   " + platform::utf8(v.file.stem()));
  } else if (!centres.empty() && tool >= Tool::Paint) {
    work.paint(ctl.tile, centres, radius, tool == Tool::Paint ? layer : -1,
               opacity);
    notify(work.history().steps.back().title);
  } else if (!centres.empty()) {
    const auto mode = tool == Tool::Level    ? Brush::Level
                      : tool == Tool::Smooth ? Brush::Smooth
                                             : Brush::Raise;
    const auto value = mode == Brush::Level    ? level
                       : mode == Brush::Smooth ? smoothing
                       : tool == Tool::Lower   ? -strength
                                               : strength;
    work.sculpt(ctl.tile, centres, radius, mode, value);
    notify(work.history().steps.back().title);
  }
}

void Interface::orbit(float dx, float dy) {
  if (dialog == Dialog::Assets) {
    preview.yaw = std::remainder(preview.yaw + dx, 360.f);
    preview.pitch = std::clamp(preview.pitch + dy, 0.f, 89.9f);
  } else if (dialog == Dialog::None) {
    view.heading = std::remainder(view.heading + dx, 360.f);
    view.pitch = std::clamp(view.pitch + dy, 9.f, 89.9f);
  }
}
void Interface::wheel(float delta, bool brush) {
  if (bend) {
    if (bend->grip != 1)
      bend->lift += delta * .1f;
    move_handle(pointer);
    return;
  }
  if (dialog == Dialog::Assets && brush) {
    preview.zoom = std::clamp(preview.zoom * std::pow(1.15f, delta), .5f, 2.f);
    return;
  }
  if (dialog == Dialog::Assets) {
    if (delta == 0 || scrolling)
      return;
    reveal_choice = false;
    if (!folder_scroll.contains(pointer) && !model_scroll.contains(pointer)) {
      choose(delta > 0 ? -1 : 1);
      return;
    }
    auto &list = folder_scroll.contains(pointer) ? folder_scroll : model_scroll;
    const int step =
        std::max(1, static_cast<int>(std::round(std::abs(delta) * 3)));
    list.first = static_cast<std::size_t>(
        std::clamp(static_cast<int>(list.first) + (delta > 0 ? -step : step), 0,
                   static_cast<int>(list.limit)));
    return;
  }
  if (browsing() || form(dialog) || dialog == Dialog::Report) {
    choose(delta > 0 ? -1 : 1);
    return;
  }
  if (dialog != Dialog::None)
    return;
  if (brush && tool >= Tool::Raise)
    adjust_radius(delta > 0 ? 1 : -1);
  else
    view.distance =
        std::clamp(view.distance * std::pow(.87f, delta), 4.f, 290.f);
}
bool Interface::Scroll::contains(Pixel p) const {
  return p.x >= x && p.x < x + width && p.y >= y && p.y < y + height;
}
void Interface::Scroll::jump(float at, float offset) {
  if (height > thumb)
    first = static_cast<std::size_t>(
        std::lround(std::clamp((at - y - offset) / (height - thumb), 0.f, 1.f) *
                    static_cast<float>(limit)));
}

void Interface::scan_map() {
  if (usage && usage->revision == work.revision())
    return;
  usage = std::make_unique<MapUsage>();
  auto *result = usage.get();
  result->revision = work.revision();
  result->total = work.map().tiles.size();
  // Own a separate map and loader. The terrain cache is lazy, and the user
  // can return to editing while this project snapshot is being counted.
  result->worker =
      std::jthread([result, project = work.project(),
                    root = work.content().root()](std::stop_token stop) {
        try {
          Content content(root);
          const auto &base = project.map_folder();
          auto map = TerrainMap::load(base);
          project.apply(map, base);
          world::Loader loader(content, base, map);
          for (std::size_t i = 0; i < map.tiles.size(); ++i) {
            if (stop.stop_requested())
              return;
            try {
              const auto &entry = map.tiles[i];
              if (!entry.available())
                ++result->skipped;
              else if (map.find(entry.x, entry.z) == i) {
                auto tile = loader.load(i);
                project.apply(tile, map);
                for (const auto &object : tile.objects)
                  if (!object.file.empty())
                    ++result->counts[key(
                        platform::utf8(object.file.lexically_relative(root)))];
              }
            } catch (const std::exception &) {
              ++result->skipped;
            }
            ++result->done;
          }
        } catch (const std::exception &e) {
          result->error = e.what();
        }
        result->ready = true;
      });
}

void Interface::select_scope(Scope next) {
  if (next == Scope::Map)
    scan_map();
  scope = next;
  filter();
}

void Interface::filter_assets() {
  folders.clear();
  folder_scroll = model_scroll = {};
  scrolling = nullptr;
  reveal_choice = true;
  notify({});
  pending = scope == Scope::Map && !usage->ready;
  if (pending)
    return;
  if (scope == Scope::Map && !usage->error.empty()) {
    notify(usage->error, true);
    return;
  }
  auto query = key(input);
  std::replace(query.begin(), query.end(), '\\', '/');
  const auto prefix = key(folder);
  std::map<std::string, std::size_t> children;
  for (std::size_t i = 0; i < names.size(); ++i) {
    const auto &name = names[i];
    if (!name.starts_with(prefix) || !name.contains(query) ||
        (scope == Scope::Tile && !tile_counts.contains(name)) ||
        (scope == Scope::Map && !usage->counts.contains(name)))
      continue;
    matches.push_back(i);
    const auto start = folder.empty() ? name.find('/') + 1 : folder.size();
    const auto slash = name.find('/', start);
    if (slash != std::string::npos)
      ++children[platform::utf8(files[i]).substr(0, slash + 1)];
  }
  folders.assign(children.begin(), children.end());
}

void Interface::filter() {
  matches.clear();
  choice = 0;
  if (dialog == Dialog::Assets) {
    filter_assets();
    return;
  }
  const auto query = key(input);
  if (dialog == Dialog::Report) {
    for (std::size_t i = 0; i < records.size(); ++i)
      if (query.empty() || key(records[i]).find(query) != std::string::npos)
        matches.push_back(i);
  } else {
    for (std::size_t i = 0; i < names.size(); ++i)
      if (names[i].find(query) != std::string::npos)
        matches.push_back(i);
  }
}
void Interface::dialog_open(Dialog next) {
  cancel_drag();
  inspect();
  if (next == Dialog::Textures) {
    if (dialog != Dialog::Road &&
        (!(dialog == Dialog::Layer || dialog == Dialog::NewLayer) || field > 1))
      throw std::runtime_error("Choose the main or detail texture field");
    browser_owner = dialog;
    fields.at(field).value = input;
  }
  if (next == Dialog::Report) {
    show_report("validate map");
    return;
  }
  input.clear();
  if (form(next))
    start_form(next);
  else if (next == Dialog::Assets || next == Dialog::Textures) {
    const bool textures = next == Dialog::Textures;
    if (textures && browser_owner == Dialog::Road) {
      road_picker = true;
      files.clear();
      names.clear();
      const auto root =
          work.content().require(draft.junction ? "Sceneryobjects" : "Splines");
      for (const auto &e : fs::recursive_directory_iterator(
               root, fs::directory_options::skip_permission_denied))
        if (!e.is_symlink() && e.is_regular_file() &&
            key(platform::utf8(e.path().extension())) ==
                (draft.junction ? ".sco" : ".sli"))
          files.push_back(e.path().lexically_relative(work.content().root()));
      std::sort(files.begin(), files.end());
      for (const auto &path : files)
        names.push_back(key(platform::utf8(path)));
    } else if (road_picker || files.empty() || browsing_textures != textures) {
      road_picker = false;
      files = textures
                  ? work.textures("", 200000)
                  : work.catalogue("", std::numeric_limits<std::size_t>::max());
      names.clear();
      browsing_textures = textures;
      for (const auto &file : files)
        names.push_back(key(platform::utf8(file)));
    }
    dialog = next;
    if (!textures) {
      folder.clear();
      tile_counts.clear();
      for (const auto &obj : work.load(work.index(ctl.tile)).objects)
        if (!obj.file.empty())
          ++tile_counts[key(platform::utf8(
              obj.file.lexically_relative(work.content().root())))];
      select_scope(Scope::Library);
    } else
      filter();
  } else if (next == Dialog::Text) {
    if (!selection)
      throw std::runtime_error("Select a sign first");
    label_slot = 0;
    const auto tile = work.load(work.index(ctl.tile));
    for (const auto &obj : tile.objects)
      if (obj.id == ctl.selected->id &&
          obj.repetition == ctl.selected->repetition && !obj.labels.empty())
        input = obj.labels.front();
  }
  notify({});
  dialog = next;
}
void Interface::text(std::string_view value) {
  if (!typing())
    return;
  const auto next = input + std::string(value);
  detail::check_text(next,
                     (dialog == Dialog::Command || form(dialog)) ? 2048 : 512);
  input = next;
  if (browsing() || dialog == Dialog::Report)
    filter();
}
void Interface::backspace(bool clear) {
  if (clear)
    input.clear();
  else if (!input.empty()) {
    std::size_t i = input.size() - 1;
    while (i && (static_cast<unsigned char>(input[i]) & 0xc0) == 0x80)
      --i;
    input.resize(i);
  }
  if (browsing() || dialog == Dialog::Report)
    filter();
}
void Interface::choose(int delta) {
  if (form(dialog)) {
    focus_field(static_cast<std::size_t>(
        std::clamp(static_cast<int>(field) + delta, 0,
                   static_cast<int>(fields.size()) - 1)));
  } else if ((browsing() || dialog == Dialog::Report) && !matches.empty()) {
    reveal_choice = true;
    choice = static_cast<std::size_t>(
        std::clamp(static_cast<int>(choice) + delta, 0,
                   static_cast<int>(matches.size()) - 1));
  } else if (dialog == Dialog::Text && ctl.selected) {
    label_slot = std::clamp(label_slot + delta, 0, 63);
    const auto tile = work.load(work.index(ctl.tile));
    input.clear();
    for (const auto &obj : tile.objects) {
      if (obj.id != ctl.selected->id ||
          obj.repetition != ctl.selected->repetition)
        continue;
      if (static_cast<std::size_t>(label_slot) < obj.labels.size())
        input = obj.labels[static_cast<std::size_t>(label_slot)];
    }
  }
}
void Interface::accept() {
  if (dialog == Dialog::Exit) {
    save();
    running = false;
    return;
  }
  if (dialog == Dialog::Report) {
    choose_record();
    return;
  }
  if (dialog == Dialog::Search) {
    std::ostringstream cmd;
    cmd << "find " << std::quoted(input);
    show_report(cmd.str());
    return;
  }
  if (form(dialog))
    apply_form();
  else if (dialog == Dialog::Textures) {
    if (matches.empty())
      throw std::runtime_error(road_picker ? "No matching road asset"
                                           : "No matching ground texture");
    input = platform::utf8(files.at(matches.at(choice)));
    fields.at(field).value = input;
    dialog = browser_owner;
    notify({});
    return;
  } else if (dialog == Dialog::Assets) {
    if (matches.empty())
      throw std::runtime_error("No matching scenery");
    const auto path = files.at(matches.at(choice));
    ctl.palette =
        work.model_path(path).lexically_relative(work.content().root());
    pick_tool(Tool::Place);
  } else if (dialog == Dialog::Text && ctl.selected) {
    work.label(*ctl.selected, label_slot, input);
    notify("Updated label " + std::to_string(label_slot));
  } else if (dialog == Dialog::Command && !input.empty()) {
    execute(input);
    if (dialog == Dialog::Report)
      return;
  }
  dialog = Dialog::None;
}
void Interface::escape() {
  scrolling = nullptr;
  if (dialog == Dialog::Textures) {
    dialog = browser_owner;
    input = fields.at(field).value;
    notify({});
  } else if (dialog != Dialog::None) {
    dialog = Dialog::None;
    notify({});
  } else if (bend || drag || !stroke.empty())
    cancel_drag();
  else if (drawing_link)
    drawing_link = false;
  else if (lane_mode && incoming) {
    incoming.reset();
    notify({});
  } else if (lane_mode) {
    pick_tool(Tool::Select);
    roads = true;
  } else if (roads || ctl.selected || tool != Tool::Select) {
    ctl.selected.reset();
    pick_tool(Tool::Select);
  } else
    request_exit();
}
void Interface::request_exit() {
  if (work.dirty())
    dialog_open(Dialog::Exit);
  else
    running = false;
}
void Interface::execute(std::string_view command) {
  cancel_drag();
  if (reporting(command)) {
    show_report(command);
    return;
  }
  std::ostringstream out;
  ctl.execute(command, out);
  const auto result = out.str();
  if (!result.empty())
    std::cout << result;
  notify(result.empty() ? std::string(command)
                        : result.substr(0, result.find('\n')));
  inspect();
}
void Interface::turn(float angle) {
  if (tool == Tool::Paint)
    choose_layer(angle < 0 ? -1 : 1);
  else if (tool == Tool::Place)
    yaw = std::remainder(yaw + angle, 360.f);
  else
    execute("turn " + std::to_string(angle));
}
void Interface::elevate(float metres) {
  if (tool == Tool::Place)
    lift = std::clamp(lift + metres, -1000.f, 1000.f);
  else
    execute("lift " + std::to_string(metres));
}
void Interface::focus() {
  inspect();
  if (!selection)
    throw std::runtime_error("Select scenery to centre the view");
  const auto width = work.map().tiles.at(work.index(ctl.tile)).width;
  ctl.focus = {std::clamp(selection->x, 0.f, width),
               std::clamp(selection->z, 0.f, width)};
}
void Interface::copy() {
  inspect();
  if (!selection)
    throw std::runtime_error("Select scenery to copy its model");
  ctl.palette = selection->file;
  yaw = selection->yaw;
  lift = selection->lift;
  pick_tool(Tool::Place);
}
void Interface::top() {
  if (view.pitch > 89)
    view.pitch = 43;
  else {
    view.pitch = 89.9f;
    view.heading = 0;
  }
}

render::Frame &Interface::frame(int width, int height, bool ctrl) {
  inspect();
  if (dialog == Dialog::Assets)
    return gallery(width, height);
  auto &f = view.frame(width, height, options.ui);
  if (!options.ui)
    return f;
  move(pointer);
  const bool choosing = ctrl && !over_ui && !bend && !drag && stroke.empty();
  if (!choosing && !over_ui && hit) {
    if (tool == Tool::Place && !ctl.palette.empty())
      view.ghost(ctl.palette, *hit + Point3{0, lift, 0}, yaw);
    if (tool >= Tool::Raise) {
      const auto color =
          tool == Tool::Lower || tool == Tool::Erase ? amber : accent;
      view.circle({hit->x, hit->z}, radius, color);
      view.circle({hit->x, hit->z}, std::max(.18f, radius * .065f), color);
      for (const auto &p : stroke) {
        const auto h =
            work.map().sample(work.index(ctl.tile), p.x, p.z).elevation;
        if (auto q = view.project({p.x, h, p.z}))
          f.ui.box(q->x - 2, q->y - 2, 4, 4, color, 2);
      }
    }
  }
  buttons.clear();
  if (lane_mode)
    lane_overlay(f);
  else if (roads)
    view.lane_overlay();
  if (roads && handles)
    view.handles(bend && bend->preview ? &*bend->preview : nullptr);
  chrome(f);
  if (choosing) {
    if (const auto target = view.tile_at(pointer)) {
      const auto label = (target->vacant ? "Create tile " : "Switch to tile ") +
                         std::to_string(target->id.x) + ", " +
                         std::to_string(target->id.z);
      const auto x =
          std::min(pointer.x + 16, std::max(0.f, float(width) - 244));
      const auto y = std::max(0.f, pointer.y - 38);
      f.ui.box(x, y, 236, 30, theme::surface, 5);
      f.ui.text(x + 10, y + 7, 15, label,
                target->vacant ? theme::warning : theme::accent, 216);
    }
  }
  if (dialog != Dialog::None) {
    buttons.clear();
    modal(f);
  }
  return f;
}
} // namespace openbus::editor
