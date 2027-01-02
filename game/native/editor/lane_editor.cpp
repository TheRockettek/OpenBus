#include "interface.hpp"
#include "render/theme.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace openbus::editor {
namespace {
using world::LaneId;
using world::MotorLane;
constexpr auto blue = render::rgb(0x68bdff), green = render::rgb(0x54ecc2),
               red = render::rgb(0xff806e), gold = render::rgb(0xffc759),
               dim = render::rgb(0xb8c4d2, .63f), ink = render::rgb(0x101c2b);
std::string name(LaneId id) {
  return "#" + std::to_string(id.object) + " / " + std::to_string(id.path) +
         (id.reverse ? " rev" : " fwd");
}
bool allows(const world::LaneSettings &v, LaneId target) {
  return v.exits.empty() || std::ranges::find(v.exits, target) != v.exits.end();
}
// Inset each marker along its path. Several turns can have exactly the
// same entrance point. Their separate arcs are much easier to select.
Point3 marker(const MotorLane &lane, bool exit, float fraction = 0) {
  const auto &p = lane.points;
  float total = 0;
  for (size_t i = 1; i < p.size(); ++i)
    total += length(p[i] - p[i - 1]);
  float at =
      exit ? std::min(12.f, .72f * total) : total - std::min(5.f, .30f * total);
  if (fraction > 0)
    at = total * fraction;
  for (size_t i = 1; i < p.size(); ++i) {
    auto d = p[i] - p[i - 1];
    float n = length(d);
    if (at <= n && n > 0)
      return p[i - 1] + d * (at / n);
    at -= n;
  }
  return p.back();
}
std::string turn_label(const MotorLane &in, const MotorLane &out) {
  const auto &a = in.points, &b = out.points;
  auto u = a.back() - a[a.size() - 2], v = b.back() - b[b.size() - 2];
  float angle = std::atan2(u.z * v.x - u.x * v.z, u.x * v.x + u.z * v.z) * 180 /
                std::numbers::pi_v<float>;
  return std::abs(angle) > 145  ? "U-turn"
         : std::abs(angle) < 28 ? "Straight"
         : angle < 0            ? "Left"
                                : "Right";
}
} // namespace
void Interface::open_lanes() {
  pick_tool(Tool::Select);
  ctl.selected.reset();
  roads = lane_mode = true;
  exit_page = 0;
}
void Interface::apply_lane(world::LaneSettings rule) {
  if (!incoming)
    return;
  work.configure(*incoming, std::move(rule));
  notify({});
}
void Interface::toggle_exit(LaneId target, bool only) {
  if (!incoming)
    return;
  const auto &choices = graph.at(*incoming).exits;
  auto rule = work.settings(*incoming);
  if (rule.closed || work.settings(target).closed) {
    notify("Reopen the closed lane before connecting it", true);
    return;
  }
  if (only)
    rule.exits = {target};
  else {
    if (rule.exits.empty())
      rule.exits = choices;
    auto it = std::ranges::find(rule.exits, target);
    if (it == rule.exits.end())
      rule.exits.push_back(target);
    else {
      if (rule.exits.size() == 1) {
        notify("Keep one exit or close the incoming lane", true);
        return;
      }
      rule.exits.erase(it);
    }
  }
  if (rule.exits.size() == choices.size() &&
      std::ranges::is_permutation(rule.exits, choices))
    rule.exits.clear();
  apply_lane(rule);
}

std::optional<LaneId> Interface::pick_lane(Pixel p) const {
  float best = 10.f;
  std::optional<LaneId> result;
  auto test = [&](const MotorLane &lane) {
    if (auto it = markers.find(lane.id); it != markers.end()) {
      auto distance = std::hypot(it->second.x - p.x, it->second.y - p.y);
      if (distance < 14 && distance - 16 < best) {
        result = lane.id;
        best = distance - 16;
      }
    }
    if (best < 0)
      return;
    std::optional<Pixel> prev;
    for (auto point : lane.points) {
      auto next = view.project(point);
      if (prev && next) {
        float x = next->x - prev->x, y = next->y - prev->y;
        float t = std::clamp(((p.x - prev->x) * x + (p.y - prev->y) * y) /
                                 std::max(.001f, x * x + y * y),
                             0.f, 1.f);
        float d = std::hypot(prev->x + t * x - p.x, prev->y + t * y - p.y);
        if (d < best) {
          best = d;
          result = lane.id;
        }
      }
      prev = next;
    }
  };
  if (incoming && drawing_link) {
    for (const auto &[id, curve] : link_targets)
      test(graph.at(id));
  } else if (incoming) {
    for (auto id : graph.at(*incoming).exits)
      test(graph.at(id));
  } else {
    auto tile = work.index(ctl.tile);
    for (const auto &[id, lane] : graph)
      if (id.tile == tile)
        test(lane);
  }
  return result;
}
void Interface::click_lane(Pixel p, bool only) {
  if (graph_tile != ctl.tile || graph_revision != work.geometry_revision())
    return;
  auto id = pick_lane(p);
  if (incoming && drawing_link) {
    if (id)
      work.connect_lanes(*incoming, *id);
    drawing_link = false;
    notify(id ? "Lane link added" : "");
    return;
  }
  if (incoming && id)
    toggle_exit(*id, only);
  else {
    incoming = id;
    exit_page = 0;
  }
}
void Interface::lane_overlay(render::Frame &frame) {
  if (graph_tile != ctl.tile || graph_revision != work.geometry_revision()) {
    if (graph_tile != ctl.tile)
      incoming.reset();
    drawing_link = false;
    graph = work.motor_graph(ctl.tile);
    graph_tile = ctl.tile;
    graph_revision = work.geometry_revision();
    if (incoming && !graph.contains(*incoming))
      incoming.reset();
  }
  auto &ui = frame.ui;
  // Try alternate positions along coincident turn arcs before omitting
  // a crowded marker. Keep hit testing on the exact displayed positions.
  markers.clear();
  std::map<std::pair<int, int>, Pixel> occupied;
  auto reserve = [&](const MotorLane &lane, bool outbound) {
    const float gap = incoming ? 27.f : 19.f;
    for (float fraction : {0.f, .49f, .31f, .84f, .16f, .94f}) {
      auto q = view.project(marker(lane, outbound, fraction));
      if (!q || q->x < 0 || q->y < 0 ||
          q->x > static_cast<float>(frame.width) ||
          q->y > static_cast<float>(frame.height))
        continue;
      int x = static_cast<int>(q->x / gap), y = static_cast<int>(q->y / gap);
      bool free = true;
      for (int i = x - 1; i <= x + 1 && free; ++i)
        for (int j = y - 1; j <= y + 1; ++j) {
          auto entry = occupied.find({i, j});
          if (entry != occupied.end() &&
              std::hypot(q->x - entry->second.x, q->y - entry->second.y) <
                  gap) {
            free = false;
            break;
          }
        }
      if (!free)
        continue;
      markers.emplace(lane.id, *q);
      occupied.emplace(std::pair{x, y}, *q);
      return;
    }
  };
  if (incoming && drawing_link) {
    for (const auto &[id, curve] : link_targets)
      reserve(graph.at(id), true);
    reserve(graph.at(*incoming), false);
  } else if (incoming) {
    for (auto id : graph.at(*incoming).exits)
      reserve(graph.at(id), true);
    reserve(graph.at(*incoming), false);
  } else {
    auto active = work.index(ctl.tile);
    for (auto &[id, lane] : graph)
      if (id.tile == active)
        reserve(lane, false);
  }
  auto hovered = over_ui ? std::optional<LaneId>{} : pick_lane(pointer);
  const auto tile = work.index(ctl.tile);
  auto paint = [&](const MotorLane &lane, render::Color color, float width,
                   bool dashed = false) {
    std::optional<Pixel> prev;
    for (auto point : lane.points) {
      auto next = view.project(point);
      if (prev && next) {
        float x = next->x - prev->x, y = next->y - prev->y;
        auto n = std::hypot(x, y);
        if (n > .01f && n < 20000) {
          ui.line(prev->x, prev->y, next->x, next->y, ink, width + 2);
          if (!dashed)
            ui.line(prev->x, prev->y, next->x, next->y, color, width);
          else
            for (float d = 0; d < n; d += 12) {
              float t = std::min(n, d + 7) / n;
              ui.line(prev->x + x * d / n, prev->y + y * d / n, prev->x + t * x,
                      prev->y + t * y, color, width);
            }
        }
      }
      prev = next;
    }
  };
  auto badge = [&](const MotorLane &lane, render::Color color, int number) {
    const bool hot = hovered == lane.id;
    auto it = markers.find(lane.id);
    if (it == markers.end())
      return;
    auto [x, y] = it->second;
    float r = number ? 11.f : 7.f;
    if (hot)
      r += 2;
    ui.box(x - r - 2, y - r - 2, 2 * r + 4, 2 * r + 4, hot ? theme::text : ink,
           r + 2);
    ui.box(x - r, y - r, 2 * r, 2 * r, color, r);
    if (number)
      ui.text(x - (number > 9 ? 7.f : 4.f), y - 8, 13, std::to_string(number),
              ink);
    else {
      auto end = view.project(lane.points.back());
      if (!end)
        return;
      float dx = end->x - x, dy = end->y - y;
      auto n = std::max(.01f, std::hypot(dx, dy));
      dx /= n;
      dy /= n;
      for (float sign : {-1.f, 1.f})
        ui.line(x + 3 * dx, y + 3 * dy, x - 2 * dx + sign * 3 * dy,
                y - 2 * dy - sign * 3 * dx, ink, 2);
    }
  };
  auto color = [&](LaneId k) {
    auto rule = work.settings(k);
    return rule.closed ? red : rule == world::LaneSettings{} ? blue : gold;
  };
  for (const auto &[id, lane] : graph)
    if (id.tile == tile)
      paint(lane, incoming ? dim : color(id), incoming ? 1.f : 2.5f);
  if (incoming) {
    const auto &source = graph.at(*incoming);
    auto v = work.settings(*incoming);
    paint(source, v.closed ? red : gold, 5);
    if (drawing_link) {
      for (const auto &[id, curve] : link_targets) {
        paint(graph.at(id), blue, hovered == id ? 5.f : 3.f);
        badge(graph.at(id), blue, 0);
      }
      if (hovered) {
        MotorLane guide;
        for (auto &s : link_targets.at(*hovered))
          for (int j = 0; j <= 24; ++j)
            guide.points.push_back(
                s.point(0, 0, s.length * static_cast<float>(j) / 24));
        paint(guide, gold, 4);
      }
      badge(source, gold, 0);
    } else {
      int n = 0;
      for (auto id : source.exits) {
        bool active = !v.closed && allows(v, id) && !work.settings(id).closed;
        paint(graph.at(id), active ? green : red, hovered == id ? 6.f : 4.f,
              !active);
      }
      badge(source, v.closed ? red : gold, 0);
      for (auto id : source.exits)
        badge(graph.at(id),
              !v.closed && allows(v, id) && !work.settings(id).closed ? green
                                                                      : red,
              ++n);
    }
  } else {
    if (hovered)
      paint(graph.at(*hovered), theme::text, 4);
    for (const auto &[id, lane] : graph)
      if (id.tile == tile)
        badge(lane, color(id), 0);
  }
  if (hovered) {
    auto text = name(*hovered);
    if (incoming)
      text = turn_label(graph.at(*incoming), graph.at(*hovered)) + "  " + text;
    auto x = std::min(pointer.x + 16, static_cast<float>(frame.width) - 222);
    ui.box(x, pointer.y - 31, 205, 27, ink, 4);
    ui.text(x + 8, pointer.y - 26, 14, text, theme::text, 190);
  }
}

void Interface::lane_panel(render::Frame &frame) {
  auto &ui = frame.ui;
  const float top = frame.height < 580 ? 62.f : 73.f;
  const float available = static_cast<float>(frame.height) - top -
                          (frame.height < 580 ? 42.f : 94.f);
  const float height = std::min(available, incoming ? 507.f : 286.f);
  const float x = 26;
  buttons.push_back({14, top, 232, height, {}});
  ui.box(14, top, 232, height, theme::surface, 6);
  auto text = [&](float y, std::string title, render::Color c = theme::text) {
    ui.text(x, top + y, 14, std::move(title), c, 208);
  };
  auto button = [&](float offset, float y, float width, std::string label,
                    std::function<void()> action,
                    render::Color c = theme::text) {
    auto &b = buttons.emplace_back(
        Button{x + offset, top + y, width, 26, std::move(action)});
    ui.box(b.x, b.y, width, b.h,
           b.contains(pointer) ? theme::hover : theme::control, 4);
    ui.text(b.x + 8, b.y + 5, 14, std::move(label), c, width - 12);
  };
  text(14, "LANE EDITOR", theme::accent);
  button(130, 9, 78, incoming ? "Back" : "Roads", [this] { escape(); });
  ui.box(x, top + 43, 208, 1, theme::line);
  if (!incoming) {
    size_t count = 0, changed = 0;
    auto i = work.index(ctl.tile);
    for (auto &[id, lane] : graph)
      if (id.tile == i)
        ++count;
    for (auto &[id, rule] : work.history().active.lanes)
      if (id.tile == i)
        ++changed;
    text(55, "Choose an incoming lane");
    text(78, "Follow the arrow to its exits.", theme::muted);
    auto key = [&](float y, render::Color c, std::string label) {
      ui.box(x, top + y + 4, 10, 10, c, 5);
      ui.text(x + 21, top + y, 14, std::move(label), theme::text, 183);
    };
    key(112, blue, "Automatic");
    key(136, gold, "Edited");
    key(160, red, "Closed to cars");
    text(189,
         std::to_string(count) + " lanes    " + std::to_string(changed) +
             " edited",
         theme::muted);
    button(0, 215, 98, "Top view", [this] { this->top(); });
    button(105, 215, 103, "Report", [this] { show_report("lanes"); });
    button(0, 249, 208, "Reset tile rules",
           [this] { work.reset_lanes(ctl.tile); });
    return;
  }
  const auto id = *incoming;
  const auto &lane = graph.at(id);
  auto rule = work.settings(id);
  ui.text(x, top + 51, 14, name(id), gold, 117);
  if (drawing_link) {
    text(85, "Choose a blue exit", blue);
    text(111, "Hover to preview the curve.");
    text(134, "Click to draw over a road.");
    text(157, "Esc cancels the link.", theme::muted);
    button(0, 190, 208, "Cancel link", [this] { drawing_link = false; });
    return;
  }
  if (!rule.closed)
    button(
        121, 46, 87, "Draw link",
        [this, id] {
          link_targets.clear();
          for (auto &[target, path] : graph) {
            auto curve = Workspace::lane_curve(graph, id, target);
            if (!curve.empty() && !work.settings(target).closed)
              link_targets.emplace(target, std::move(curve));
          }
          drawing_link = !link_targets.empty();
          if (!drawing_link)
            notify("No suitable lane starts within 60 m on this tile", true);
        },
        blue);
  const int speed =
      rule.speed
          ? rule.speed
          : static_cast<int>(std::round(std::clamp(lane.speed, 0.f, 200.f)));
  text(82, std::to_string(speed) + " km/h" + (rule.speed ? "" : " auto"));
  for (int d : {-1, 1})
    button(d < 0 ? 134.f : 173.f, 77, 35, d < 0 ? "-5" : "+5",
           [this, rule, speed, d]() mutable {
             rule.speed = std::clamp(speed + d * 5, 5, 200);
             apply_lane(rule);
           });
  auto priority = rule.priority < 0     ? "Auto"
                  : rule.priority < 128 ? "Yield"
                  : rule.priority > 128 ? "High"
                                        : "Normal";
  button(0, 109, 128, std::string("Priority  ") + priority,
         [this, rule]() mutable {
           rule.priority = rule.priority < 0      ? 64
                           : rule.priority == 64  ? 128
                           : rule.priority == 128 ? 192
                                                  : -1;
           apply_lane(rule);
         });
  button(
      134, 109, 74, rule.closed ? "Open" : "Close",
      [this, rule]() mutable {
        rule.closed = !rule.closed;
        apply_lane(rule);
      },
      rule.closed ? green : red);
  const auto rows = static_cast<size_t>(std::max(1.f, (height - 214) / 31));
  const auto n = lane.exits.size();
  if (exit_page >= n)
    exit_page = 0;
  text(149,
       rule.closed          ? "LANE CLOSED"
       : rule.exits.empty() ? "EXITS   AUTO"
                            : "EXITS   CUSTOM",
       theme::accent);
  if (n > rows) {
    button(134, 144, 34, "<", [this, rows, n] {
      exit_page =
          exit_page >= rows ? exit_page - rows : ((n - 1) / rows) * rows;
    });
    button(174, 144, 34, ">", [this, rows, n] {
      exit_page = (exit_page + rows < n) ? exit_page + rows : 0;
    });
  }
  if (n == 0)
    text(178, "No connected exit", theme::muted);
  for (size_t j = 0; j < rows && exit_page + j < n; ++j) {
    auto k = exit_page + j;
    auto target = lane.exits[k];
    bool blocked = rule.closed || work.settings(target).closed;
    bool active = !blocked && allows(rule, target);
    button(
        0, 174 + 31 * static_cast<float>(j), 208,
        std::to_string(k + 1) + "  " + turn_label(lane, graph.at(target)) +
            "   " +
            (blocked  ? "Closed"
             : active ? "Allowed"
                      : "Blocked"),
        [this, target] { toggle_exit(target, false); }, active ? green : red);
  }
  if (height > 382 && n <= rows - 2) {
    text(height - 93, "Click an exit to toggle it.");
    text(height - 71, "Shift-click to allow only it.", theme::muted);
  }
  button(0, height - 36, 99, "Auto exits", [this, rule]() mutable {
    rule.exits.clear();
    apply_lane(rule);
  });
  button(105, height - 36, 103, "Reset lane", [this] { apply_lane({}); });
}
} // namespace openbus::editor
