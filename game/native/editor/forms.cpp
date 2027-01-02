#include "interface.hpp"
#include "platform/platform.hpp"

#include <charconv>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace openbus::editor {
namespace {
template <class T>
T number(const std::string &input, const std::string &label) {
  T value{};
  const auto end = input.data() + input.size();
  const auto [ptr, error] = std::from_chars(input.data(), end, value);
  if (ptr != end || error != std::errc{} ||
      !std::isfinite(static_cast<double>(value)))
    throw std::runtime_error("Check the number in " + label);
  return value;
}
template <class T> std::string text_value(T value) {
  char buffer[48];
  const auto result =
      std::to_chars(std::begin(buffer), std::end(buffer), value);
  if (result.ec != std::errc{})
    throw std::runtime_error("Invalid ground value");
  return {buffer, result.ptr};
}
} // namespace

void Interface::start_form(Dialog next) {
  fields.clear();
  const auto &map = work.map();
  if (next == Dialog::Crossing) {
    level_crossing = false;
    fields = {{"Centre X", text_value(draft.start.x)},
              {"Centre Z", text_value(draft.start.z)},
              {"Elevation (m)", text_value(draft.start.y)},
              {"Heading (deg)", text_value(draft.heading)},
              {"Arms (3 / 4)", "4"},
              {"Approach (m)", "15"}};
  } else if (next == Dialog::Bake) {
    fields = {{"New folder", ""}};
  } else if (next == Dialog::Road) {
    fields = {{draft.junction ? "Junction SCO" : "Profile SLI",
               platform::utf8(draft.file)},
              {"X (m)", text_value(draft.start.x)},
              {"Z (m)", text_value(draft.start.z)},
              {"Elevation (m)", text_value(draft.start.y)},
              {"Heading (deg)", text_value(draft.heading)},
              {"Snap (m)", draft.replace ? "0" : "4"}};
    if (!draft.junction)
      fields.insert(fields.end(),
                    {{"Length (m)", text_value(draft.length)},
                     {"Radius (m)", text_value(draft.radius)},
                     {"Rise (m)", text_value(draft.rise)},
                     {"Start grade %", text_value(draft.grade_in)},
                     {"End grade %", text_value(draft.grade_out)}});
    fields.insert(fields.end(),
                  {{"Join ID", ""}, {"Target lane", "0"}, {"Local lane", "0"}});
  } else if (next == Dialog::Map) {
    fields.push_back({"Display name", map.friendly_name});
    for (const auto &line : map.description)
      fields.push_back({"Line " + std::to_string(fields.size()), line});
  } else if (next == Dialog::Origin) {
    if (map.world_coordinates)
      throw std::runtime_error("This map already has a fixed world grid");
    const auto anchor = work.project().origin();
    fields = {{"Latitude", anchor ? text_value(anchor->latitude) : ""},
              {"Longitude", anchor ? text_value(anchor->longitude) : ""},
              {"Offset (m)", anchor ? text_value(anchor->elevation) : "0"}};
  } else if (next == Dialog::Tile) {
    const auto idx = work.index(ctl.tile);
    const auto height = map.sample(idx, ctl.focus.x, ctl.focus.z).elevation;
    TileId new_tile = ctl.tile;
    bool found = false;
    // Offer a vacant neighbour or, when surrounded, the first vacant
    // tile along the current east/west/north/south axes.
    for (std::int64_t dist = 1;
         dist <= static_cast<std::int64_t>(map.tiles.size()); ++dist) {
      for (const auto d :
           std::array<TileId, 4>{{{1, 0}, {0, 1}, {-1, 0}, {0, -1}}}) {
        const auto x = ctl.tile.x + dist * d.x, z = ctl.tile.z + dist * d.z;
        if (!std::in_range<int>(x) || !std::in_range<int>(z))
          continue;
        new_tile = {static_cast<int>(x), static_cast<int>(z)};
        try {
          (void)map.find(new_tile.x, new_tile.z);
        } catch (const std::out_of_range &) {
          found = true;
          break;
        }
      }
      if (found)
        break;
    }
    fields = {{"Tile X", std::to_string(new_tile.x)},
              {"Tile Z", std::to_string(new_tile.z)},
              {"Height (m)", text_value(height)}};
  } else {
    detail::Ground editing;
    if (next == Dialog::Layer) {
      if (work.history().layers.empty())
        throw std::runtime_error("Add a ground layer first");
      editing = work.ground(static_cast<std::size_t>(layer));
    }
    fields = {{"Main image", platform::utf8(editing.texture)},
              {"Detail image", platform::utf8(editing.detail)},
              {"Main repeats", text_value(editing.scale)},
              {"Detail repeats", text_value(editing.detail_scale)},
              {"Mask pixels", std::to_string(editing.resolution)}};
  }
  field = 0;
  input = fields.front().value;
}

void Interface::focus_field(std::size_t index) {
  fields.at(field).value = input;
  field = index;
  input = fields.at(field).value;
  notify({});
}

void Interface::edit_line(bool insert) {
  if (dialog != Dialog::Map)
    return;
  fields.at(field).value = input;
  auto position = fields.begin() + static_cast<std::ptrdiff_t>(field);
  if (insert) {
    if (fields.size() > 128)
      throw std::runtime_error("At most 128 map description lines");
    fields.insert(position + 1, Field{});
    ++field;
  } else {
    if (!field)
      throw std::runtime_error("Select a description line first");
    fields.erase(position);
    if (field >= fields.size())
      --field;
  }
  for (std::size_t i = 1; i < fields.size(); ++i)
    fields[i].label = "Line " + std::to_string(i);
  input = fields.at(field).value;
  notify({});
}

void Interface::apply_form() {
  fields.at(field).value = input;
  const auto value = [&](std::size_t n) -> const std::string & {
    return fields.at(n).value;
  };
  const auto integer = [&](std::size_t n) {
    return number<int>(value(n), fields.at(n).label);
  };
  const auto real = [&](std::size_t n) {
    return number<float>(value(n), fields.at(n).label);
  };
  if (dialog == Dialog::Crossing) {
    work.crossing(draft.tile, {real(0), real(2), real(1)}, real(3), integer(4),
                  real(5), level_crossing);
    notify(work.history().steps.back().title);
    return;
  }
  if (dialog == Dialog::Bake) {
    work.bake(platform::path(value(0)));
    notify("Baked map to " + value(0));
    return;
  } else if (dialog == Dialog::Road) {
    draft.file = platform::path(value(0));
    draft.start = {real(1), real(3), real(2)};
    draft.heading = real(4);
    if (!draft.junction) {
      draft.length = real(6);
      draft.radius = real(7);
      draft.rise = real(8);
      draft.grade_in = real(9);
      draft.grade_out = real(10);
    }
    std::optional<Workspace::Join> join;
    auto n = fields.size() - 3;
    if (!value(n).empty())
      join = Workspace::Join{number<uint32_t>(value(n), "Join ID"),
                             integer(n + 1), integer(n + 2)};
    auto id = work.road(draft, real(5), join);
    (draft.junction ? last_junction : last_profile) = draft.file;
    notify("Applied road " + std::to_string(id));
    return;
  } else if (dialog == Dialog::Map) {
    std::vector<std::string> lines;
    for (std::size_t i = 1; i < fields.size(); ++i)
      lines.push_back(value(i));
    work.properties(value(0), std::move(lines));
  } else if (dialog == Dialog::Origin) {
    auto decimal = [&](std::size_t i) {
      return number<double>(value(i), fields.at(i).label);
    };
    work.convert(Geographic{decimal(0), decimal(1), decimal(2)});
    ctl.projected = true;
    notify("Converted " + std::to_string(work.atlas()->tiles().size()) +
           " world tiles   ·   Shift + O to inspect");
    return;
  } else if (dialog == Dialog::Tile) {
    TileId id{integer(0), integer(1)};
    work.create_tile(id, real(2));
    const auto half = work.map().tiles.at(work.index(id)).width * .5f;
    ctl.centre(id, {half, half});
  } else {
    std::optional<std::size_t> index;
    if (dialog == Dialog::Layer)
      index = static_cast<std::size_t>(layer);
    layer = static_cast<int>(
        work.ground(index, {platform::path(value(0)), platform::path(value(1)),
                            real(2), real(3), integer(4)}));
    pick_tool(Tool::Paint);
  }
  notify(work.history().steps.back().title);
}
} // namespace openbus::editor
