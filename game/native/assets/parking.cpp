#include "model.hpp"

#include <algorithm>
#include <charconv>
#include <random>
#include <set>
#include <sstream>

namespace openbus::assets {
namespace {
namespace fs = std::filesystem;

unsigned list_number(std::string_view input) {
  if (input.empty())
    return 0;
  unsigned result = 0;
  const auto [end, ec] =
      std::from_chars(input.data(), input.data() + input.size(), result);
  return ec == std::errc{} && end == input.data() + input.size() &&
                 result <= 255
             ? result
             : 0;
}
} // namespace

std::vector<Instance> Model::parking_instances() const {
  // Parked cars keep one layout for the entire tile lifetime. A dedicated
  // reduced mesh usually includes its wheels, but some models reuse the
  // exact body and glass and simply omit the wheels at a distance.
  const auto distant = static_cast<int>(info().lod_index(0));
  if (distant > 0) {
    std::multiset<fs::path> near_parts, far_parts;
    for (const auto &part : data_->parts) {
      if (part.excluded || (part.lod != 0 && part.lod != distant))
        continue;
      (part.lod == 0 ? near_parts : far_parts)
          .insert(part.folder / part.filename);
    }
    if (near_parts.size() > far_parts.size() &&
        std::ranges::includes(near_parts, far_parts)) {
      auto complete =
          instances({}, info().lod_thresholds.front(), View::Exterior);
      if (!complete.empty())
        return complete;
    }
  }
  return instances({}, 0, View::Exterior);
}

struct ParkingLot::Data {
  struct Vehicle {
    std::shared_ptr<const Model> model;
    std::vector<Instance> parts;
    bool substitute = false;
  };
  Library library;
  fs::path map;
  bool standins;
  std::mutex mutex;
  std::unordered_map<unsigned, std::vector<fs::path>> lists;
  std::unordered_map<fs::path, Vehicle> vehicles;

  Data(const Library &lib, const fs::path &directory, bool substitutes)
      : library(lib), map(directory), standins(substitutes) {}

  const std::vector<fs::path> &catalogue(unsigned index) {
    auto [slot, inserted] = lists.try_emplace(index);
    auto &files = slot->second;
    if (!inserted)
      return files;
    auto &cache = *library.data_->cache;
    const auto name = index ? "parklist_p_" + std::to_string(index) + ".txt"
                            : "parklist_p.txt";
    const auto file = cache.content.find(map, name);
    if (!file.empty()) {
      try {
        std::istringstream input(read_text(file));
        std::string raw;
        while (std::getline(input, raw)) {
          const auto entry = detail::trim(raw);
          if (!key(entry).ends_with(".sco"))
            continue;
          const auto path = cache.content.find(entry);
          if (path.empty()) {
            cache.warn(file.string() + ": missing parking model " + entry);
            continue;
          }
          files.push_back(path); // Duplicate rows weight the choice.
          if (files.size() >= 65535)
            break;
        }
      } catch (const std::exception &e) {
        cache.warn(file.string() + ": " + e.what());
      }
    }
    if (files.empty() && index == 0) {
      // Default in TMap.loadGlobalFile when no parking list exists.
      const auto fallback =
          cache.content.find("Vehicles/VW_Golf_2/parked_vw_golf_2.sco");
      if (!fallback.empty())
        files.push_back(fallback);
    }
    // Filtering the weighted rows once makes selection independent of the
    // order in which tiles happen to miss a model.
    std::erase_if(
        files, [&](const auto &path) { return vehicle(path).parts.empty(); });
    return files;
  }

  const Vehicle &vehicle(const fs::path &path) {
    auto [slot, inserted] = vehicles.try_emplace(path);
    auto &value = slot->second;
    if (!inserted)
      return value;
    try {
      value.model = library.model(path);
      value.parts = value.model->parking_instances();
      if (standins && value.parts.empty() && value.model->failed_mesh_count()) {
        if (auto mesh = detail::parking_standin(value.model->info())) {
          value.parts.emplace_back().mesh = std::move(mesh);
          value.substitute = true;
        }
      }
    } catch (const std::exception &e) {
      library.data_->cache->warn(path.string() + ": " + e.what());
    }
    return value;
  }
};

ParkingLot::ParkingLot(Library &library, const fs::path &directory,
                       bool standins)
    : data_(std::make_shared<Data>(library, directory, standins)) {}

std::vector<Instance> ParkingLot::instances(std::uint32_t id, int repetition,
                                            std::uint32_t seed,
                                            std::string_view list,
                                            float occupancy) const {
  if (!std::isfinite(occupancy) || occupancy < 0 || occupancy > 1)
    throw std::invalid_argument("parking occupancy outside 0..1");
  if (occupancy == 0)
    return {};
  // No shared random stream. Tile load order and the camera cannot move cars.
  std::mt19937 random(id * 0x9e3779b9u +
                      static_cast<unsigned>(repetition) * 0x85ebca6bu + seed);
  if (static_cast<float>(random() >> 8) / 16777216.f >= occupancy)
    return {};
  std::lock_guard lock(data_->mutex);
  const auto select = [&](unsigned index) -> const Data::Vehicle * {
    const auto &choices = data_->catalogue(index);
    if (choices.empty())
      return nullptr;
    return &data_->vehicle(choices.at(random() % choices.size()));
  };
  const auto index = list_number(list);
  const auto *vehicle = select(index);
  if (!vehicle && index)
    vehicle = select(0);
  if (!vehicle)
    return {};
  auto parts = vehicle->parts;
  if (vehicle->substitute) {
    constexpr std::uint32_t palette[] = {0x893528, 0x2e4a69, 0x2c4a3d, 0x6e352f,
                                         0xa38b62, 0x989a9b, 0x395b74, 0xe5e1d5,
                                         0x7f8a9a, 0x494143};
    const auto color = palette[random() % std::size(palette)];
    auto &part = parts.front();
    part.materials = part.mesh->materials;
    for (auto &m : part.materials) {
      if (m.name != "car_paint")
        continue;
      for (unsigned i = 0; i < 3; ++i)
        m.diffuse[i] = std::pow(
            static_cast<float>((color >> (16 - 8 * i)) & 255) / 255.f, 2.2f);
    }
    return parts;
  }
  const auto &paints = vehicle->model->liveries();
  if (!paints.empty()) {
    const auto &choice = paints.at(random() % paints.size());
    for (auto &instance : parts)
      apply_livery(instance, choice);
  }
  return parts;
}

} // namespace openbus::assets
