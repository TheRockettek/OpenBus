#include "presentation.hpp"
#include "assets/instruments.hpp"
#include "assets/standins.hpp"
#include "platform/frame_thread.hpp"
#include "timetable/ai.hpp"

#include <exception>
#include <iostream>
#include <limits>
#include <semaphore>
#include <sstream>
#include <thread>
#include <tuple>

namespace openbus::app {
namespace {
std::string trim(std::string value) {
  const auto a = value.find_first_not_of(" \t\r");
  return a == value.npos
             ? ""
             : value.substr(a, value.find_last_not_of(" \r\t") - a + 1);
}
bool lit(int phase, std::string_view channel) {
  if (phase < 0)
    return false;
  if (channel == "signal_green")
    return phase >= 6 && phase <= 8;
  if (channel == "signal_amber")
    return (phase >= 3 && phase < 6) || (phase >= 9 && phase < 12);
  if (channel == "signal_red")
    return phase < 6;
  return false;
}

float variable(const Numbers &vars, const char *key) {
  auto it = vars.find(key);
  return it == vars.end() ? 0.f : it->second;
}

Point3 actor_local(const Mat4 &pose, Point3 point) {
  const auto delta = point - pose.point({});
  return {dot(delta, pose.vector({1, 0, 0})),
          dot(delta, pose.vector({0, 1, 0})),
          dot(delta, pose.vector({0, 0, 1}))};
}

// These footprints approximate ambient occlusion across all parts of a
// vehicle. They complement the directional shadow and follow lane slopes.
void footprint(render::Frame &f, const Mat4 &pose, float width, float length_m,
               Point3 local = {}, float strength = .78f,
               render::Source source = {}) {
  const auto center = pose.point({local.x, 0, local.z});
  const float distance = length(f.camera.position - center);
  if (!(distance < 62))
    return;
  const auto forward = normalized(pose.vector({0, 0, 1}));
  if (!(width > .01f && length_m > .01f && width < 50 && length_m < 80 &&
        std::abs(forward.y) < .95f && dot(forward, forward) > .99f))
    return;
  float fade = std::clamp((62 - distance) / 15.f, 0.f, 1.f);
  f.contacts.push_back({center, forward, width * .48f, length_m * .485f,
                        strength * fade, source});
}
void player_contacts(render::Frame &f, const vehicle::Spec &spec,
                     const Mat4 &pose) {
  footprint(f, pose, spec.size.x, spec.size.z, spec.centre, .86f);
  for (const auto &axle : spec.axles)
    for (float side : {-1.f, 1.f})
      footprint(f, pose, .46f, .66f,
                {side * axle.track * .5f, 0, axle.longitudinal}, .96f);
}

void emit_lights(render::Frame &f, const Mat4 &placement,
                 std::span<const assets::Light> lamps,
                 const Numbers *player = nullptr, render::Source source = {}) {
  constexpr float half_angle = std::numbers::pi_v<float> / 360.f;
  auto &env = f.environment;
  for (const auto &lamp : lamps) {
    if (lamp.intensity < .001f)
      continue;
    const auto color = lamp.color * std::min(lamp.intensity, 4.f);
    if (lamp.kind == assets::LightKind::Spot) {
      const bool high = player && variable(*player, "lights_fern") > .5f;
      if (!player || env.headlights <= 0 || lamp.index != (high ? 0 : 1))
        continue;
      env.lamp_position = placement.point(lamp.position);
      env.lamp_direction = normalized(placement.vector(lamp.direction));
      env.lamp_color = lamp.color;
      env.lamp_range = std::clamp(lamp.radius, 12.f, 250.f);
      env.lamp_inner = std::cos(lamp.inner_deg * half_angle);
      env.lamp_outer = std::min(env.lamp_inner - .01f,
                                std::cos(lamp.outer_deg * half_angle));
    } else if (lamp.kind == assets::LightKind::Interior) {
      if (!player)
        continue;
      f.lights.push_back({placement.point(lamp.position), color * 1.6f,
                          std::clamp(lamp.radius * 3.1f, 1.6f, 5.f), false,
                          source});
    } else if (lamp.kind == assets::LightKind::Map) {
      const float brightness = std::clamp(.38f - env.sun.y * 5, 0.f, 1.f);
      if (brightness > 0 && lamp.radius > 0)
        f.lights.push_back(
            {placement.point(lamp.position), color * (brightness * 2),
             std::clamp(lamp.radius * 3, 3.f, 55.f), true, source});
    } else if (lamp.kind == assets::LightKind::Flare) {
      const auto pos = placement.point(lamp.position);
      if (length(pos - f.camera.position) > 270)
        continue;
      auto &flare = f.flares.emplace_back();
      flare.position = pos;
      flare.direction = normalized(placement.vector(lamp.direction));
      flare.source = source;
      flare.size = lamp.size;
      flare.color = color;
      flare.star = lamp.flags & 1;
      flare.ignore_fog = lamp.flags & 2;
      flare.omni = lamp.omni || lamp.outer_deg == 0;
      flare.depth_offset = lamp.depth_offset;
      flare.inner_cos = std::cos(lamp.inner_deg * half_angle);
      flare.outer_cos = std::cos(lamp.outer_deg * half_angle);
    }
  }
}

void lights(render::Frame &f, const Mat4 &placement, const assets::Model &model,
            const Numbers &variables, assets::View view, float ratio,
            bool player = false) {
  emit_lights(f, placement, model.lights(variables, ratio, view),
              player ? &variables : nullptr);
}

void place_model(render::Frame &f, const Mat4 &world,
                 const std::vector<render::Draw> &parts,
                 const assets::InstanceLayout &pose) {
  const auto transforms = pose.transforms();
  if (parts.size() != transforms.size())
    throw std::logic_error("model and pose differ in size");
  for (std::size_t i = 0; i < parts.size(); ++i) {
    auto &draw = f.draws.emplace_back(parts[i]);
    draw.world = world * transforms[i];
    if (draw.model_origin)
      draw.model_origin = world.point({});
  }
}

Numbers lamp_variables(int phase) {
  if (phase < 0)
    return {};
  const float red = lit(phase, "signal_red") ? 1.f : 0.f;
  const float green = lit(phase, "signal_green") ? 1.f : 0.f;
  const float yellow = lit(phase, "signal_amber") ? 1.f : 0.f;
  return {{"trafficlight_phase", static_cast<float>(phase)},
          {"rot", red},
          {"gelb", yellow},
          {"gruen", green},
          {"walk", green},
          {"dontwalk", red},
          {"green_arrow", green},
          {"red", red},
          {"yellow", yellow},
          {"green", green},
          {"light_rot", red},
          {"light_gelb", yellow},
          {"light_gruen", green}};
}
} // namespace

// While simulation is between steps, build the independent road draws from
// its completed tick. Only the host appends them to the scene, after rail.
// Scenery owns a separate display cache and all scenery particle emission.
struct Presentation::RoadWorker {
  render::Frame road;
  std::binary_semaphore request{0}, complete{0};
  float dt{}, fraction{};
  RoadBatch batch{};
  std::span<const world::Agent> population;
  bool stopping{};
  std::exception_ptr failure;
  std::jthread thread;

  explicit RoadWorker(Presentation &owner)
      : thread([this, &owner] {
          platform::FrameThread placement;
          for (;;) {
            request.acquire();
            if (stopping)
              return;
            try {
              owner.agents(road, dt, fraction, population, true, batch);
            } catch (...) {
              failure = std::current_exception();
            }
            complete.release();
          }
        }) {}
  ~RoadWorker() {
    stopping = true;
    request.release();
  }
  void prepare(const render::Frame &f, float elapsed, float alpha,
               std::span<const world::Agent> input, RoadBatch group) {
    dt = elapsed;
    fraction = alpha;
    population = input;
    batch = group;
    road.camera = f.camera;
    road.environment = f.environment;
    road.draws.clear();
    road.lights.clear();
    road.contacts.clear();
    road.flares.clear();
    road.images.clear();
    failure = {};
  }
  OPENBUS_TRACE_BOUNDARY std::exception_ptr wait_for_agents() {
    complete.acquire();
    return failure;
  }
  void publish(render::Frame &f, RoadWorker *cars) {
    const auto append = [&](auto field) {
      auto &out = f.*field;
      auto &values = road.*field;
      const auto move = [](auto i) { return std::make_move_iterator(i); };
      if (!cars || (cars->road.*field).empty()) {
        out.insert(out.end(), move(values.begin()), move(values.end()));
      } else {
        // Services and their seated drivers precede all civilians. Spawn
        // IDs increase monotonically, even after replenishment interleaves
        // cars and pedestrians. Merge each stream without reordering parts.
        auto &vehicles = cars->road.*field;
        const auto first =
            std::find_if(values.begin(), values.end(), [](const auto &v) {
              return v.source.layer == render::Layer::Pedestrians;
            });
        out.reserve(out.size() + values.size() + vehicles.size());
        out.insert(out.end(), move(values.begin()), move(first));
        std::merge(move(first), move(values.end()), move(vehicles.begin()),
                   move(vehicles.end()), std::back_inserter(out),
                   [](const auto &a, const auto &b) {
                     return a.source.id < b.source.id;
                   });
        vehicles.clear();
      }
      values.clear();
    };
    append(&render::Frame::draws);
    append(&render::Frame::lights);
    append(&render::Frame::contacts);
    append(&render::Frame::flares);
    f.images.merge(road.images);
  }
};

Presentation::~Presentation() = default;

Presentation::Presentation(Session &s)
    : sim(s), displays(s.library), scenery_displays(s.library), fleet(s),
      vehicle(s.vehicle_model), cameras(s) {
  if (!sim.options.standins && vehicle->info().mesh_count == 0)
    throw std::runtime_error("no vehicle meshes in model configuration");
  for (const auto &joint : sim.bus->trailers())
    sections.push_back({sim.library.model(joint.bus), {}, nullptr});
  try {
    calendar.load(sim.content.find(sim.selection.map, "Holidays.txt"));
  } catch (const std::runtime_error &ex) {
    sim.landscape.warn(ex.what());
  }
  load_traffic();
}

void Presentation::report_actors(std::ostream &out) const {
  const auto cache = actor_cache();
  out << "actor_rigs=" << cache.rigs
      << " actor_unavailable=" << cache.unavailable
      << " actor_poses=" << cache.poses
      << " actor_geometry_bytes=" << cache.geometry_bytes
      << " actor_hits=" << cache.hits << " actor_builds=" << cache.builds
      << " actor_evictions=" << cache.evictions << '\n';
}

void Presentation::load_traffic() {
  auto add = [&](std::string file, bool human, int weight,
                 bool driver = false) {
    if (!human && !sim.options.cars)
      return;
    const auto path = sim.content.find(file);
    if (path.empty() || weight <= 0)
      return;
    try {
      auto model = sim.library.model(path);
      auto parts = model->instances({}, 1, assets::View::AI);
      if (parts.empty() || model->failed_mesh_count())
        return;
      // Skip heavy trucks when the simulated footprint is a small car.
      if (!human) {
        float minz = 0, maxz = 0, height = 0;
        for (auto &part : parts)
          for (auto &v : part.mesh->vertices) {
            auto p = part.transform.point(v.position);
            minz = std::min(minz, p.z);
            maxz = std::max(maxz, p.z);
            height = std::max(height, p.y);
          }
        if (maxz - minz > 6 || height < 1 || height > 2.6f)
          return;
      }
      auto &list = driver ? drivers : human ? people : cars;
      if (list.size() < 64)
        list.push_back({model, std::min(10000, weight) +
                                   (list.empty() ? 0 : list.back().weight)});
    } catch (const std::exception &e) {
      sim.landscape.warn(e.what());
    }
  };
  auto list = sim.content.find(sim.selection.map, "ailists.cfg");
  const auto &view = sim.selection.vehicle.selection.timetable;
  const auto *civilian = view && view->ai ? view->ai->cars() : nullptr;
  if (civilian && sim.options.cars) {
    for (const auto &member : civilian->members)
      add(member.file, false, static_cast<int>(member.weight));
  } else if (!list.empty() && sim.options.cars) {
    std::istringstream data(read_text(list));
    std::string line;
    bool normal = false;
    while (std::getline(data, line)) {
      line = trim(line);
      if (key(line) == "[aigroup_2]") {
        if (!std::getline(data, line))
          break;
        auto group = key(trim(line));
        normal =
            group == "normalcars" || group == "normal cars" || group == "pkw";
      } else if (line.starts_with('['))
        normal = false;
      else if (normal && !line.empty()) {
        auto tab = line.find('\t');
        int count = 1;
        if (tab != line.npos) {
          std::istringstream weight(line.substr(tab));
          weight >> count;
        }
        add(trim(line.substr(0, tab)), false, count);
      }
    }
  }
  if (cars.empty()) {
    add("Vehicles/Citr_BX/BX.ovh", false, 4);
    add("Vehicles/VW_T3/VW_T3_Van.ovh", false, 1);
  }
  list = sim.content.find(sim.selection.map, "humans.txt");
  if (!list.empty()) {
    std::istringstream data(read_text(list));
    std::string line;
    while (std::getline(data, line))
      if (key(trim(line)).ends_with(".hum"))
        add(trim(line), true, 1);
  }
  if (people.empty()) {
    add("Humans/Other/man02.hum", true, 1);
    add("Humans/Other/woman03.hum", true, 1);
  }
  list = sim.content.find(sim.selection.map, "drivers.txt");
  if (!list.empty()) {
    std::istringstream data(read_text(list));
    std::string line;
    while (std::getline(data, line))
      if (key(trim(line)).ends_with(".hum"))
        add(trim(line), true, 1, true);
  }
  if (sim.cabin && !sim.cabin->layout().drivers.empty()) {
    const auto &seat = sim.cabin->layout().drivers.front();
    try {
      player_wheel = actors::Wheel::locate(*vehicle, seat.transform());
    } catch (const std::runtime_error &ex) {
      sim.landscape.warn(ex.what());
    }
  }
}

bool Presentation::posed_actor(render::Frame &f, const assets::Model &model,
                               float ratio, const Mat4 &world,
                               const actors::Movement &motion, std::uint64_t id,
                               RenderStage stage) {
  const auto pose = actors_live.sample(model, ratio, motion);
  if (!pose || pose->instances.empty())
    return false;
  const auto &skins = model.liveries();
  const auto *skin =
      skins.empty() ? nullptr : &skins[(id + sim.options.seed) % skins.size()];
  auto [entry, fresh] = actor_materials[pose->rig.get()].try_emplace(skin);
  auto &materials = entry->second;
  if (fresh) {
    materials.reserve(pose->instances.size());
    for (auto part : pose->instances) {
      if (skin)
        assets::apply_livery(part, *skin);
      auto draw = draw_instance(Mat4{}, std::move(part));
      draw.freeze_materials();
      materials.push_back(std::move(draw.shared_materials));
    }
  }
  // Skinning changes vertex positions, while material channels are fixed
  // for this rig and livery. Share them across riders and gait samples.
  for (std::size_t i = 0; i < pose->instances.size(); ++i) {
    const auto &part = pose->instances[i];
    auto &draw = f.draws.emplace_back();
    draw.mesh = part.mesh;
    draw.world = world * part.transform;
    if (part.authored)
      draw.model_origin = world.point({});
    draw.shared_materials = materials[i];
    draw.stage = stage;
  }
  return true;
}

void Presentation::actor(render::Frame &f, std::uint64_t id, const Mat4 &world,
                         const actors::Movement &motion, bool full_detail) {
  const auto &list = motion.role == actors::Role::Driver && !drivers.empty()
                         ? drivers
                         : people;
  if (list.empty())
    return;
  const float distance = length(f.camera.position - world.point({0, .47f, 0}));
  if (distance < .42f || distance > 90)
    return;
  const auto &model =
      list[(id * 2654435761u + sim.options.seed) % list.size()].model;
  // The highest finite ratio selects authored LOD 0 for both the skinned
  // rig and its fallback. Keep the usual distance budget for other people.
  const float ratio = full_detail ? std::numeric_limits<float>::max()
                                  : 1.6f / std::max(distance, .35f);
  if (posed_actor(f, *model, ratio, world, motion, id, RenderStage::People))
    return;
  auto instances = actors_live.instances(*model, ratio, motion);
  const auto &skins = model->liveries();
  for (auto &part : instances) {
    if (!skins.empty())
      assets::apply_livery(part, skins[(id + sim.options.seed) % skins.size()]);
    // Draw seated occupants before the enclosing vehicle glass.
    auto &draw = f.draws.emplace_back(draw_instance(world, std::move(part)));
    draw.stage = RenderStage::People;
  }
}

void Presentation::rail(render::Frame &f, float dt, bool reuse) {
  displayed_cars = substitute_cars = 0;
  const auto &trains = sim.scheduled.trains();
  if (resets != sim.resets || dt < 0)
    rail_travel.clear();
  std::erase_if(rail_travel, [&](const auto &item) {
    return std::none_of(trains.begin(), trains.end(),
                        [&](const auto &t) { return t.id == item.first; });
  });
  for (const auto &train : trains) {
    render::LayerScope service(f, render::Layer::Rail, train.id);
    auto &travel = rail_travel[train.id];
    if (reuse)
      travel.cars.resize(train.cars.size());
    auto &metres = travel.metres;
    metres = std::fmod(metres + std::max(0.f, dt) * train.speed, 32768.f);
    assets::RailState state;
    state.speed = train.speed;
    state.metres = metres;
    state.doors = train.doors;
    state.platform = train.platform;
    state.braking = train.braking;
    state.night = f.environment.sun.y < .1f;
    state.destination = train.destination;
    state.line = train.line;
    for (std::size_t i = 0; i < train.cars.size(); ++i) {
      const auto &car = train.cars[i];
      const float d = length(car.transform.point({}) - f.camera.position);
      const float shadow_range =
          f.environment.shadows ? 118 + car.length : 95.f;
      if (d > sim.options.range + car.length * .5f || car.vehicle.empty() ||
          (d > shadow_range &&
           !visible_in_views(car.transform.point({}), car.length)))
        continue;
      const auto *visual =
          rolling_stock.get(sim, car.vehicle, sim.options.standins);
      if (!visual)
        continue;
      state.reversed = car.reversed;
      state.headlights = car.headlights;
      state.taillights = car.taillights;
      state.number_index =
          train.id * 2654435761u + static_cast<std::uint32_t>(i / 2);
      const float ratio = std::clamp(car.length / std::max(1.f, d), .01f, 1.f);
      const auto &model = visual->model();
      auto *coach = reuse ? &travel.cars[i] : nullptr;
      const auto identity = [&] {
        return "rail" + std::to_string(train.id) + "-" + std::to_string(i);
      };
      const auto source =
          (std::uint64_t{3} << 62) | (std::uint64_t{train.id} << 20) | i;
      if (coach && !visual->has_substitute()) {
        auto &body = coach->body;
        const auto &vars = visual->channels(body.controls, state);
        // A trip can change signs without changing the mesh layout.
        if (body.destination != state.destination ||
            body.number != state.number_index) {
          body.pose = {};
          body.destination = state.destination;
          body.number = state.number_index;
        }
        if (auto selection = model.road_instances(body.pose, vars, ratio)) {
          const auto signs = visual->signs(state);
          const auto id = identity();
          render::Frame labels;
          body.parts.clear();
          for (auto &part : *selection) {
            auto &draw =
                body.parts.emplace_back(draw_instance(Mat4{}, std::move(part)));
            if (!signs.empty())
              displays.apply(labels, draw, model.info(), id, signs);
            draw.freeze_materials();
          }
          body.images = std::move(labels.images);
        }
        if (body.parts.empty())
          continue;
        f.images.insert(body.images.begin(), body.images.end());
        place_model(f, car.transform, body.parts, body.pose);
        // The far A3 mesh has no repeated flare declarations.
        emit_lights(f, car.transform,
                    model.sample_lights(body.lamps, vars, 1, assets::View::AI));
        particles.emit(model.info().emitters, vars, car.transform, source,
                       car.direction * train.speed);
      } else {
        auto sample = visual->sample(state, ratio);
        if (sample.parts.empty())
          continue;
        if (sample.substitute)
          ++substitute_cars;
        lights(f, car.transform, model, sample.variables, assets::View::AI, 1);
        particles.emit(model.info().emitters, sample.variables, car.transform,
                       source, car.direction * train.speed);
        const auto id = identity();
        for (auto &part : sample.parts) {
          auto draw = draw_instance(car.transform, std::move(part));
          if (!sample.signs.empty())
            displays.apply(f, draw, model.info(), id, sample.signs);
          f.draws.push_back(std::move(draw));
        }
      }
      ++displayed_cars;
      footprint(f, car.transform, 2.65f, car.length);
      // Wheelsets turn on their own shorter chord through a
      // curve. They share the coach's travel and door state.
      if (coach)
        coach->pieces.resize(car.parts.size());
      for (std::size_t j = 0; j < car.parts.size(); ++j) {
        const auto &piece = car.parts[j];
        const auto *child = rolling_stock.get(sim, piece.vehicle, false);
        if (!child)
          continue;
        state.reversed = piece.reversed;
        state.headlights = state.taillights = false;
        if (coach && !child->has_substitute()) {
          auto &item = coach->pieces[j];
          const auto &vars = child->channels(item.controls, state);
          if (auto selection =
                  child->model().road_instances(item.pose, vars, ratio)) {
            item.parts.clear();
            for (auto &part : *selection) {
              auto &draw = item.parts.emplace_back(
                  draw_instance(Mat4{}, std::move(part)));
              draw.freeze_materials();
            }
          }
          place_model(f, piece.transform, item.parts, item.pose);
          continue;
        }
        auto detail = child->sample(state, ratio);
        for (auto &part : detail.parts)
          f.draws.push_back(draw_instance(piece.transform, std::move(part)));
      }
    }
  }
}

const assets::Model *Presentation::road_model(std::uint32_t id,
                                              bool person) const {
  const auto &list = person ? people : cars;
  if (list.empty())
    return nullptr;
  const auto choice = (id * 2654435761u + sim.options.seed) %
                      static_cast<unsigned>(list.back().weight);
  return std::find_if(list.begin(), list.end(),
                      [choice](const auto &item) {
                        return static_cast<unsigned>(item.weight) > choice;
                      })
      ->model.get();
}
fs::path Presentation::road_source(std::uint32_t id, bool bus) const {
  if (bus)
    return fleet.source(id);
  const auto *car = road_model(id, false);
  return car ? car->info().source : fs::path{};
}

bool Presentation::visible_in_views(Point3 position, float radius) const {
  return std::any_of(
      view_frusta.begin(), view_frusta.end(),
      [&](const auto &view) { return view.visible(position, radius); });
}

// Sample the most prominent opaque body texture once, using the actual
// replacement texture selected by the fleet livery.
render::Color Presentation::paint_color(const Material &material) const {
  if (material.texture.empty())
    return material.diffuse;
  if (const auto found = paint_colors.find(material.texture);
      found != paint_colors.end())
    return found->second;
  auto color = material.diffuse;
  try {
    const auto image = sim.library.image(material.texture);
    if (image && image->width > 0 && image->height > 0) {
      std::map<unsigned, unsigned> colors;
      for (int y = 0; y < image->height; y += std::max(1, image->height / 48))
        for (int x = 0; x < image->width; x += std::max(1, image->width / 48)) {
          const auto i =
              4 * (std::size_t(y) * std::size_t(image->width) + std::size_t(x));
          const auto *p = image->rgba.data() + i;
          if (p[3] < 192 || std::max({p[0], p[1], p[2]}) < 45)
            continue;
          const unsigned bin = (unsigned(p[0] >> 4) << 8) |
                               (unsigned(p[1] >> 4) << 4) | unsigned(p[2] >> 4);
          ++colors[bin];
        }
      if (!colors.empty()) {
        const auto best = std::max_element(colors.begin(), colors.end(),
                                           [](const auto &a, const auto &b) {
                                             return a.second < b.second;
                                           })
                              ->first;
        color =
            render::rgb(((best >> 8) * 17 << 16) |
                        (((best >> 4) & 15) * 17 << 8) | ((best & 15) * 17));
      }
    }
  } catch (const std::exception &) {
    // A missing paint image falls back to the authored material color.
  }
  color[3] = 1;
  paint_colors.emplace(material.texture, color);
  return color;
}

render::Color Presentation::body_color(std::span<const assets::Instance> parts,
                                       const assets::Livery *livery) const {
  const Material *paint = nullptr;
  std::size_t largest = 0;
  bool replacement = false;
  for (const auto &part : parts)
    for (const auto &section : part.mesh->parts) {
      const auto &material = part.material(section.material);
      if (material.blend || material.diffuse[3] < .95f ||
          material.texture.empty())
        continue;
      const bool painted =
          livery && std::any_of(livery->textures.begin(),
                                livery->textures.end(), [&](const auto &entry) {
                                  return entry.second == material.texture;
                                });
      if ((painted && !replacement) ||
          (painted == replacement && section.index_count > largest)) {
        paint = &material;
        largest = section.index_count;
        replacement = painted;
      }
    }
  return paint ? paint_color(*paint) : render::rgb(0xb7c6d0);
}

// Minimap paint sampling is lazy: normal driving with aids hidden never
// loads an otherwise unneeded exterior or repaint for the marker.
render::Color Presentation::player_color() const {
  if (!player_map_color) {
    auto exterior = vehicle->instances(sim.bus->machine().locals, 1,
                                       assets::View::Exterior);
    if (sim.livery)
      for (auto &part : exterior)
        assets::apply_livery(part, *sim.livery);
    player_map_color = body_color(exterior, sim.livery);
  }
  return *player_map_color;
}

render::Color Presentation::service_color(std::uint32_t id) const {
  const auto *unit = fleet.unit(id);
  if (!unit || !unit->model)
    return render::rgb(0xb7c6d0);
  if (!unit->map_color) {
    auto parts = unit->model->instances(unit->variables, 1, assets::View::AI);
    if (parts.empty())
      parts =
          unit->model->instances(unit->variables, 1, assets::View::Exterior);
    if (unit->paint)
      for (auto &part : parts)
        assets::apply_livery(part, *unit->paint);
    unit->map_color = body_color(parts, unit->paint);
  }
  return *unit->map_color;
}

namespace {
// Sample each visible road model with the same named channels as an
// independent actor. References to map nodes survive insertion and rehash.
struct RoadVariables {
  Numbers values;
  float &velocity = values["velocity"];
  float &brake = values["ai_brakelights"];
  float &light = values["ai_light"];
  float &rotation = values["wheel_rot"];
  std::array<float *, 4> wheels{
      &values["wheel_rotation_0_l"], &values["wheel_rotation_0_r"],
      &values["wheel_rotation_1_l"], &values["wheel_rotation_1_r"]};

  RoadVariables() = default;
  RoadVariables(const RoadVariables &) = delete;
  void sample(const world::Agent &agent, float metres, bool night) {
    velocity = agent.speed * 3.6f;
    brake = agent.stopped || agent.braking ? 1.f : 0.f;
    light = night ? 1.f : 0.f;
    rotation = metres / .31f;
    for (auto *wheel : wheels)
      *wheel = rotation;
  }
};

} // namespace

void Presentation::services(render::Frame &f, float dt, float fraction,
                            bool reuse) {
  displayed_services = substitute_services = 0;
  if (sim.options.remote_buses) {
    std::erase_if(peer_models, [&](const auto &item) {
      return std::ranges::find(sim.peers, item.first, &RemoteBus::id) ==
             sim.peers.end();
    });
    // The server sends nearest first. Limit cold asset work to one choice
    // per frame and never add remote footprints to local traffic.
    bool loaded = false;
    unsigned drawn = 0;
    for (const auto &peer : sim.peers) {
      if (drawn >= 24)
        break;
      const float distance = length(peer.position - f.camera.position);
      if (distance > sim.options.range || !visible_in_views(peer.position, 14))
        continue;
      auto &visual = peer_models[peer.id];
      if (visual.model_id != peer.model) {
        if (loaded)
          continue;
        loaded = true;
        visual = {peer.model, fleet.remote_model(peer)};
      }
      if (!visual.model)
        continue;
      const auto pose = peer.pose();
      const float ratio = std::clamp(12.f / std::max(distance, 1.f), .01f, 1.f);
      Numbers vars{{"ai", 1.f},
                   {"velocity", peer.speed * 3.6f},
                   {"elec_busbar_main", 1.f}};
      auto parts = visual.model->instances(vars, ratio, assets::View::AI);
      if (parts.empty())
        parts = visual.model->instances(vars, 1.f, assets::View::Exterior);
      render::LayerScope layer(f, render::Layer::Services,
                               0x70000000u + drawn++);
      for (auto &part : parts)
        f.draws.push_back(draw_instance(pose, std::move(part)));
    }
  }
  fleet.retain(sim.scheduled.buses());
  for (const auto &bus : sim.scheduled.buses()) {
    const auto pose = sim.scheduled.pose(bus, fraction);
    render::LayerScope service(f, render::Layer::Services, bus.id);
    auto &unit = fleet.update(bus, dt, f.environment.sun.y < .1f);
    if (!unit.model)
      continue;
    const float d = length(pose.point({}) - f.camera.position);
    const float shadow_range = f.environment.shadows ? 130.f : 75.f;
    const bool visible =
        d <= sim.options.range &&
        (d <= shadow_range || visible_in_views(pose.point({}), 12));
    if (!visible)
      continue;
    const auto ratio = std::clamp(11.5f / std::max(1.f, d), .01f, 1.f);
    if (reuse) {
      if (auto parts = unit.model->road_instances(
              unit.pose, unit.variables, ratio, assets::View::Exterior)) {
        // Sign scripts are isolated and fixed for the assigned trip. Keep
        // their generated images alongside that trip's immutable draws.
        const auto id = "service" + std::to_string(bus.id);
        render::Frame signs;
        unit.parts.clear();
        for (auto &part : *parts) {
          if (unit.paint)
            paint_cache.apply(part, *unit.paint);
          auto &draw =
              unit.parts.emplace_back(draw_instance(Mat4{}, std::move(part)));
          displays.apply(signs, draw, unit.model->info(), id, unit.signs,
                         unit.scripts);
          draw.freeze_materials();
        }
        unit.images = std::move(signs.images);
      }
      if (unit.parts.empty())
        continue;
      f.images.insert(unit.images.begin(), unit.images.end());
      place_model(f, pose, unit.parts, unit.pose);
    } else {
      auto parts =
          unit.model->instances(unit.variables, ratio, assets::View::AI);
      if (parts.empty())
        parts =
            unit.model->instances(unit.variables, 1, assets::View::Exterior);
      if (parts.empty())
        continue;
      const auto id = "service" + std::to_string(bus.id);
      for (auto &part : parts) {
        if (unit.paint)
          paint_cache.apply(part, *unit.paint);
        auto draw = draw_instance(pose, std::move(part));
        displays.apply(f, draw, unit.model->info(), id, unit.signs,
                       unit.scripts);
        f.draws.push_back(std::move(draw));
      }
    }
    ++displayed_services;
    footprint(f, pose, 2.48f, 11.4f);
    if (unit.substitute)
      ++substitute_services;
    lights(f, pose, *unit.model, unit.variables, assets::View::AI, ratio);
    if (unit.driver && unit.driver->seated()) {
      actors::Movement motion{actors::Role::Driver};
      motion.seat = unit.driver->height;
      if (unit.model == vehicle && player_wheel)
        motion.wheel = *player_wheel;
      render::LayerScope seated(f, render::Layer::Drivers, bus.id,
                                render::Layer::Services);
      actor(f, bus.id, pose * unit.driver->transform(), motion);
    }
  }
}

void Presentation::agents(render::Frame &f, float dt, float fraction,
                          std::span<const world::Agent> road, bool reuse,
                          RoadBatch batch) {
  if (batch != RoadBatch::Cars)
    services(f, dt, fraction, reuse);
  // Cars and pedestrian fallbacks have distinct channel sets. Overwrite
  // every value between samples without allocating a map per vehicle.
  RoadVariables car_variables;
  auto &left_lamp = car_variables.values["lights_blinker_l"];
  auto &right_lamp = car_variables.values["lights_blinker_r"];
  auto &left = car_variables.values["ai_blinker_l"];
  auto &right = car_variables.values["ai_blinker_r"];
  std::optional<RoadVariables> pedestrian_variables;
  const bool blink = std::fmod(f.environment.seconds, .75f) < .38f;
  if (reuse && batch != RoadBatch::Pedestrians)
    for (auto &[id, visual] : road_visuals)
      visual.visible = false;
  for (const auto &a : road) {
    if ((batch == RoadBatch::Pedestrians && a.kind == 0) ||
        (batch == RoadBatch::Cars && a.kind != 0))
      continue;
    const auto pos = a.transform.point({});
    const auto d = length(f.camera.position - pos);
    if (d > sim.options.range || (d > 75 && !visible_in_views(pos, 6)))
      continue;
    render::LayerScope traffic(
        f, a.kind == 1 ? render::Layer::Pedestrians : render::Layer::Cars,
        a.id);
    const auto *model = road_model(a.id, a.kind == 1);
    if (!model)
      continue;
    const float metres = static_cast<float>(std::fmod(a.travelled, 32768.));
    const float ratio = (a.kind == 1 ? 1.8f : 4.f) / std::max(1.f, d);
    const actors::Movement motion{a.speed > .08f ? actors::Role::Walking
                                                 : actors::Role::Standing,
                                  metres / std::max(.2f, model->info().stride)};
    if (a.kind == 1 && posed_actor(f, *model, ratio, a.transform, motion, a.id,
                                   RenderStage::Vehicles)) {
      footprint(f, a.transform, a.width, a.length, {}, .48f);
      continue;
    }
    if (a.kind != 0 && !pedestrian_variables)
      pedestrian_variables.emplace();
    auto &channels = a.kind == 0 ? car_variables : *pedestrian_variables;
    channels.sample(a, metres, f.environment.sun.y < .1f);
    const auto &vars = channels.values;
    if (a.kind == 0) {
      left_lamp = left = a.blinker == 1 && blink ? 1.f : 0.f;
      right_lamp = right = a.blinker == 2 && blink ? 1.f : 0.f;
      if (reuse) {
        auto &visual = road_visuals[a.id];
        emit_lights(
            f, a.transform,
            model->sample_lights(visual.lamps, vars, ratio, assets::View::AI));
        const auto &skins = model->liveries();
        const auto *paint =
            skins.empty() ? nullptr
                          : &skins[(a.id + sim.options.seed) % skins.size()];
        if (paint != visual.paint) {
          visual.pose = {};
          visual.paint = paint;
        }
        visual.visible = true;
        if (auto parts = model->road_instances(visual.pose, vars, ratio)) {
          visual.draws.clear();
          for (auto &part : *parts) {
            if (paint)
              car_paint.apply(part, *paint);
            auto &draw = visual.draws.emplace_back(
                draw_instance(Mat4{}, std::move(part)));
            draw.freeze_materials();
          }
        }
        if (!visual.draws.empty())
          footprint(f, a.transform, a.width, a.length, {}, .76f);
        place_model(f, a.transform, visual.draws, visual.pose);
        continue;
      }
      lights(f, a.transform, *model, vars, assets::View::AI, ratio);
    }
    auto parts = a.kind == 1 ? actors_live.instances(*model, ratio, motion)
                             : model->instances(vars, ratio, assets::View::AI);
    if (parts.empty())
      parts = model->instances(vars, 1, assets::View::AI);
    if (!parts.empty())
      footprint(f, a.transform, a.width, a.length, {},
                a.kind == 1 ? .48f : .76f);
    const auto &skins = model->liveries();
    for (auto &part : parts) {
      if (!skins.empty())
        paint_cache.apply(part,
                          skins[(a.id + sim.options.seed) % skins.size()]);
      f.draws.push_back(draw_instance(a.transform, std::move(part)));
    }
  }
  if (reuse && batch != RoadBatch::Pedestrians)
    std::erase_if(road_visuals,
                  [](const auto &item) { return !item.second.visible; });
}

void Presentation::scenery(render::Frame &f, Landscape::StaticDraws *reuse) {
  scenery_displays.next_frame();
  f.scenery_revision = sim.landscape.revision;
  sim.landscape.render_static(f, reuse);
  // A borrowed frame can retain the previous animated range. An unchanged
  // sample at the same offset is already in place. Overwrite shifted slots
  // in source order and truncate the old tail before publishing actors.
  const auto previous_end = f.draws.size();
  const auto previous_generation = scenery_generation;
  if (reuse)
    ++scenery_generation;
  std::size_t next = reuse ? reuse->count : previous_end;
  const auto publish = [&](auto &&draw) {
    if (next < previous_end)
      f.draws[next] = std::forward<decltype(draw)>(draw);
    else
      f.draws.push_back(std::forward<decltype(draw)>(draw));
    ++next;
  };
  if (reuse && !sim.options.headless) {
    sim.landscape.upcoming_images(f, sim.season);
    if (sim.options.trains)
      rolling_stock.anticipate(sim, f);
  }
  // Signal channels are constant within a frame. Keep maps with different
  // optional clock/season channels separate: missing variables can affect
  // authored material selection even when their default numeric value is zero.
  std::map<std::tuple<int, bool, bool, bool>, Numbers> scenery_variables;
  const float streetlights = f.environment.night_factor(0, 0);
  const auto month = static_cast<unsigned>(sim.state().date.month());
  const bool flash = assets::road_signal_flash(sim.state().time);
  if (sampled_revision != sim.landscape.revision) {
    scenery_samples.clear();
    sampled_revision = sim.landscape.revision;
  }
  std::size_t index = 0;
  render::Frame signs;
  for (const auto &[tile, region] : sim.landscape.loaded) {
    for (const auto &parked : region.parked_bodies) {
      if (sim.options.max_complexity < 5 &&
          parked.complexity > sim.options.max_complexity)
        continue;
      footprint(f, parked.world, parked.size.x, parked.size.z, parked.centre,
                .78f, {render::Layer::Parked, parked.id});
    }
    for (const auto &source : region.particle_sources) {
      if (sim.options.max_complexity < 5 &&
          source.complexity > sim.options.max_complexity)
        continue;
      const auto &info = source.model->info();
      if (info.summer_only) {
        Numbers vars;
        if (!assets::scenery_time(
                vars, info, f.environment.seconds,
                static_cast<unsigned>(sim.state().date.month())))
          continue;
      }
      particles.emit(info.emitters, {}, source.transform, source.id, {}, true);
    }
    for (const auto &a : region.animated) {
      const auto slot = index++;
      if (!a.ground && sim.options.max_complexity < 5 &&
          a.complexity > sim.options.max_complexity)
        continue;
      if (!a.visible(f.camera.position, f.environment.shadows, view_frusta,
                     sim.options.range))
        continue;
      const auto layer =
          a.ground ? render::Layer::Roads : render::Layer::Scenery;
      const render::Source source{layer, a.id};
      const float d = length(a.transform.point({}) - f.camera.position);
      const auto phase =
          a.signal < 0 ? -1 : sim.landscape.traffic.aspect(a.parent, a.signal);
      const auto &info = a.model->info();
      const float ratio = std::min(1.f, 7.f / std::max(1.f, d));
      // The roadwork lamp varies its pulse period by up to 190 ms.
      const float period = 1.f + float((a.id * 2654435761u) % 20u) * .01f;
      const auto mode = info.night_mode;
      const SceneryInputs inputs{
          &a,
          info.lod_index(ratio),
          sim.options.seed,
          phase,
          month,
          streetlights,
          mode ? f.environment.night_factor(mode, a.id) : streetlights,
          !mode || f.environment.in_use(mode, a.id),
          phase == 8 && flash,
          info.roadwork_flash && std::fmod(sim.state().time, period) < .2f};
      // Time-continuous parts and stand-in attachments always sample live.
      // Reuse only in the borrowed frame path. Independent builds also give
      // us an uncached reference for regression checks.
      ScenerySample *sample = nullptr;
      if (reuse && !info.clock_hands && info.escalator_rate == 0) {
        if (scenery_samples.size() <= slot)
          scenery_samples.resize(slot + 1);
        sample = &scenery_samples[slot];
        if (sample->inputs == inputs) {
          const bool in_place = sample->generation == previous_generation &&
                                sample->offset == next &&
                                next + sample->draws.size() <= previous_end;
          sample->generation = scenery_generation;
          sample->offset = next;
          if (in_place)
            next += sample->draws.size();
          else
            for (const auto &draw : sample->draws)
              publish(draw);
          for (const auto &[path, image] : sample->images)
            f.images.insert_or_assign(path, image);
          emit_lights(f, a.transform, sample->lamps, nullptr, source);
          continue;
        }
        sample->inputs.reset();
      }
      auto [entry, fresh] = scenery_variables.try_emplace(
          std::tuple{phase, info.scenery_updates, info.clock_hands,
                     info.escalator_rate != 0});
      auto &variables = entry->second;
      if (fresh) {
        variables = lamp_variables(phase);
        if (phase >= 0)
          variables.merge(
              assets::road_signal_variables(phase, sim.state().time));
        variables["streetlights"] = streetlights;
      }
      variables["rw_flash"] = inputs.roadwork ? 1.f : 0.f;
      variables["inuse"] = inputs.in_use ? 1.f : 0.f;
      for (auto name :
           {"nightlighta", "nightlightb", "nightlightc", "nightlight"})
        variables[name] = inputs.glow;
      if (!assets::scenery_time(variables, info, f.environment.seconds, month))
        continue;
      auto instances = a.model->instances(variables, ratio);
      a.model->apply_scenery_textures(instances, a.id, sim.options.seed);
      auto lamps = a.model->lights(variables, ratio, assets::View::Exterior);
      emit_lights(f, a.transform, lamps, nullptr, source);
      std::unordered_map<std::string, Text> values;
      for (std::size_t i = 0;
           i < info.text_textures.size() && i < a.labels.size(); ++i)
        values[key(info.text_textures[i].variable)] = from_utf8(a.labels[i]);
      if (instances.empty() && a.model->failed_mesh_count() != 0 &&
          sim.options.standins) {
        auto it = sim.landscape.substitutes.find(info.source);
        if (it != sim.landscape.substitutes.end() && it->second) {
          render::Draw draw;
          draw.mesh = it->second;
          draw.world = a.transform;
          draw.placement = a.id;
          draw.stage = info.render_stage;
          draw.bindings = assets::standin_bindings(*draw.mesh, info.night_mode);
          draw.overrides = draw.mesh->materials;
          for (auto &m : draw.overrides)
            if (lit(phase, m.name))
              m.emissive = assets::standin_signal_color(info, m.name);
          if (!info.text_textures.empty())
            scenery_displays.apply(f, draw, info,
                                   "object" + std::to_string(a.id), values);
          draw.source = source;
          publish(std::move(draw));
          for (auto &part :
               assets::standin_attachments(info, f.environment.seconds)) {
            auto hand = draw_instance(a.transform, std::move(part));
            hand.placement = a.id;
            hand.stage = info.render_stage;
            hand.source = source;
            publish(std::move(hand));
          }
        }
      }
      if (instances.empty())
        continue;
      const auto first = next;
      for (auto &part : instances) {
        auto draw = draw_instance(a.transform, std::move(part));
        draw.source = source;
        draw.placement = a.id;
        draw.ground = a.ground;
        draw.stage = info.render_stage;
        draw.receives_map_light = info.receives_map_light;
        if (draw.ground && draw.receives_map_light)
          draw.ground_light = region.ground_light();
        if (!values.empty())
          scenery_displays.apply(sample ? signs : f, draw, info,
                                 "object" + std::to_string(a.id), values);
        if (sample)
          draw.freeze_materials();
        publish(std::move(draw));
      }
      if (sample) {
        sample->generation = scenery_generation;
        sample->offset = first;
        sample->draws.assign(
            f.draws.begin() + static_cast<std::ptrdiff_t>(first),
            f.draws.begin() + static_cast<std::ptrdiff_t>(next));
        sample->lamps = std::move(lamps);
        sample->images = std::move(signs.images);
        signs.images.clear();
        for (const auto &[path, image] : sample->images)
          f.images.insert_or_assign(path, image);
        sample->inputs = inputs;
      }
    }
  }
  // Help arrows are optional visual guidance, independent of simulated scenery.
  if (sim.options.route_markers) {
    for (const auto &[tile, region] : sim.landscape.loaded) {
      for (const auto &marker : region.route_markers) {
        if (length(marker.transform.point({}) - f.camera.position) >
            sim.options.range)
          continue;
        const auto &info = marker.model->info();
        std::unordered_map<std::string, Text> values;
        for (std::size_t i = 0;
             i < info.text_textures.size() && i < marker.labels.size(); ++i)
          values[key(info.text_textures[i].variable)] =
              from_utf8(marker.labels[i]);
        for (auto &part : marker.model->route_marker_instances()) {
          auto draw = draw_instance(marker.transform, std::move(part));
          draw.source = {render::Layer::Scenery, marker.id};
          draw.placement = marker.id;
          draw.stage = info.render_stage;
          draw.casts_shadow = draw.receives_headlights =
              draw.receives_map_light = false;
          if (!values.empty())
            scenery_displays.apply(f, draw, info,
                                   "route-marker" + std::to_string(tile) + "/" +
                                       std::to_string(marker.id),
                                   values);
          publish(std::move(draw));
        }
      }
    }
  }
  f.draws.resize(next);
  if (reuse)
    reuse->animated_count = next - reuse->count;
}

void Presentation::fare_pieces(render::Frame &f, const Mat4 &transform) {
  render::LayerScope fare(f, render::Layer::Fare, 0, render::Layer::Player);
  if (!sim.desk || !sim.desk->sale() || !sim.cabin || !cameras.inside())
    return;
  const auto &layout = sim.cabin->layout();
  const auto &sale = *sim.desk->sale();
  auto place = [&](const auto &pieces, const auto &point) {
    if (!point)
      return;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
      const auto &file = pieces[i].mesh;
      if (file.empty())
        continue;
      auto [it, fresh] = cash.try_emplace(file);
      if (fresh)
        try {
          it->second = sim.library.mesh(file);
        } catch (const std::exception &error) {
          sim.landscape.warn("Fare: " + std::string(error.what()));
        }
      if (!it->second)
        continue;
      const auto x = std::min(.032f, point->spread_x) * (float(i % 3) - 1);
      const auto z =
          std::min(.032f, point->spread_z) * (float((i / 3) % 3) - 1);
      const Point3 offset{x, .002f + .001f * float(i), z};
      auto &draw = f.draws.emplace_back();
      draw.mesh = it->second;
      draw.world = transform * Mat4::translation(point->position + offset);
      draw.receives_headlights = draw.casts_shadow = false;
    }
  };
  place(sale.tender, layout.money);
  place(sale.change, layout.change);
}

void Presentation::player(render::Frame &f, float dt, float fraction,
                          bool reuse) {
  render::LayerScope body_tag(f, render::Layer::Player);
  const auto &machine = sim.bus->machine();
  const auto transform = sim.presentation_pose(fraction);
  if (resets != sim.resets) {
    pose = {};
    for (auto &section : sections)
      section.pose = {};
    resets = sim.resets;
  }
  const auto view =
      cameras.inside() ? assets::View::Cab : assets::View::Exterior;
  if (reuse && (player_parts.empty() || player_paint != sim.livery ||
                player_failures != vehicle->failed_mesh_count()))
    player_layout = {};
  auto sample =
      reuse
          ? vehicle->animated_instances(player_layout, pose, dt, machine.locals,
                                        1, view)
          : std::optional{vehicle->animate(pose, dt, machine.locals, 1, view)};
  using_body = using_tail = hybrid = false;
  partial = !sample && player_failures > 0;
  const auto *layout = sim.cabin ? &sim.cabin->layout() : nullptr;
  std::optional<std::unordered_map<std::string, Text>> substitute_text;
  const auto body_text = [&]() -> const auto & {
    if (!substitute_text)
      substitute_text = VehicleBody::text(sim.state(), sim.options.number);
    return *substitute_text;
  };
  // Return the split between authored and generated pieces. The two groups
  // have distinct material, livery, text and script texture namespaces.
  const auto augment = [&](auto &pieces, auto &substitute,
                           const assets::Model &model,
                           const vehicle::Spec &spec, std::size_t section) {
    const auto failed = model.failed_mesh_count();
    partial |= failed > 0;
    if (!sim.options.standins) {
      if (pieces.empty())
        throw std::runtime_error(
            section ? "no readable articulated trailer geometry"
                    : "no readable vehicle geometry in selected view");
      return pieces.size();
    }
    const auto fit =
        VehicleBody::select(model.info(), spec.size, pieces, failed);
    if (fit == VehicleBody::Fit::Original)
      return pieces.size();
    if (!substitute || substitute->selection() != fit) {
      substitute = std::make_unique<VehicleBody>(spec, layout, section,
                                                 sections.size() + 1, fit);
      std::cerr << (substitute->hybrid()
                        ? "Adding a native cabin and running gear to "
                        : "Using a native substitute body for ")
                << model.info().source.filename() << " in the selected view.\n";
    }
    hybrid |= substitute->hybrid();
    if (section)
      using_tail = true;
    else
      using_body = true;
    auto extra = substitute->instances(sim.state(), machine.locals);
    if (!substitute->hybrid()) {
      pieces = std::move(extra);
      return std::size_t{};
    }
    const auto original = pieces.size();
    pieces.insert(pieces.end(), std::make_move_iterator(extra.begin()),
                  std::make_move_iterator(extra.end()));
    return original;
  };
  std::size_t original = player_parts.size();
  if (sample) {
    original = augment(*sample, body, *vehicle, sim.bus->spec(), 0);
    if (reuse) {
      player_parts.clear();
      player_failures = vehicle->failed_mesh_count();
      player_paint = sim.livery;
      // Sparse bodies can change fit as their geometry moves. Keep the
      // ordinary selection path for both generated and hybrid vehicles.
      if (!using_body && original > player_failures / 6) {
        player_parts.reserve(original);
        for (auto &part : *sample) {
          if (sim.livery)
            paint_cache.apply(part, *sim.livery);
          auto &base = player_parts.emplace_back();
          base.event = std::move(part.mouse_event);
          auto &draw = base.draw;
          draw = draw_instance(Mat4{}, std::move(part));
          base.display = std::ranges::any_of(draw.bindings, [](const auto &b) {
            return !b.texture_variable.empty() ||
                   !b.light_texture_variable.empty() ||
                   b.script_alpha_index >= 0 || b.text_index >= 0 ||
                   b.script_index >= 0;
          });
          base.glass =
              base.display ||
              std::ranges::any_of(draw.mesh->parts, [&](const auto &section) {
                const auto &material = draw.material(section.material);
                return mirror_index(material).has_value() ||
                       (!material.texture.empty() &&
                        material.texture.native().front() == ':');
              });
          draw.freeze_materials();
        }
        sample.reset();
      }
    }
  }
  if (using_body)
    f.images.emplace(assets::instruments_texture, assets::instrument_image());
  if (reuse) {
    const Numbers &inputs = machine.locals;
    emit_lights(
        f, transform,
        vehicle->sample_lights(player_lamps, inputs, 1, assets::View::All),
        &inputs);
  } else
    lights(f, transform, *vehicle, machine.locals, assets::View::All, 1, true);
  constexpr std::uint64_t player_source = std::uint64_t{1} << 63;
  particles.emit(vehicle->info().emitters, machine.locals, transform,
                 player_source, transform.vector({0, 0, sim.state().speed}));
  scripts.resize(vehicle->info().script_textures.size());
  revisions.resize(scripts.size());
  for (std::size_t i = 0; i < scripts.size(); ++i) {
    const auto revision = sim.bus->texture_revision(i);
    if (scripts[i] && revisions[i] == revision)
      continue;
    auto *pixels = sim.bus->script_texture(i);
    if (pixels)
      scripts[i] = std::make_shared<Image>(*pixels);
    revisions[i] = revision;
  }
  clickable.clear();
  const auto count = sample ? sample->size() : player_parts.size();
  const auto transforms = player_layout.transforms();
  if (!sample && count != transforms.size())
    throw std::logic_error("player model and pose differ in size");
  for (std::size_t i = 0; i < count; ++i) {
    render::Draw draw;
    bool display = true, glass = true;
    if (sample) {
      auto &part = (*sample)[i];
      if (sim.livery && i < original)
        paint_cache.apply(part, *sim.livery);
      if (!part.mouse_event.empty())
        clickable.push_back(
            {part.mesh, transform * part.transform, part.mouse_event});
      draw = draw_instance(transform, std::move(part));
    } else {
      const auto &base = player_parts[i];
      draw = base.draw;
      draw.world = transform * transforms[i];
      if (draw.model_origin)
        draw.model_origin = transform.point({});
      if (!base.event.empty())
        clickable.push_back({draw.mesh, draw.world, base.event});
      display = base.display;
      glass = base.glass;
      if (display || (glass && sim.options.mirrors && cameras.inside()))
        draw.edit_materials();
    }
    if (cameras.inside())
      draw.stage = RenderStage::Cab;
    draw.receives_headlights = false;
    const bool fitted = i >= original;
    if (fitted)
      displays.apply(f, draw, body->info(), "substitute", body_text(), {});
    else if (display)
      displays.apply(f, draw, vehicle->info(), "player", machine.string_vars,
                     scripts);
    if (glass && sim.options.mirrors && cameras.inside()) {
      const auto &spec = sim.bus->spec();
      const auto &cameras_spec = spec.mirrors;
      const auto project = [&](const Primitive &section) {
        MirrorPanel panel;
        const int size = mirror_resolution(f, draw, section,
                                           sim.options.mirror_size, &panel);
        if (panel.left < panel.right && panel.top < panel.bottom)
          mirror_panels.push_back(panel);
        return size;
      };
      for (auto &section : draw.mesh->parts) {
        const auto &material = draw.material(section.material);
        // Another section may share a material that was already redirected
        // to a mirror earlier in this mesh. Include all sampled glass in
        // the resolution estimate without changing its established UV basis.
        if (!material.texture.empty() &&
            material.texture.native().front() == ':' &&
            material.texture.generic_string().starts_with(":mirror/")) {
          const int projected = project(section);
          if (sim.options.dynamic_mirrors) {
            const auto existing = std::find_if(
                f.mirrors.begin(), f.mirrors.end(), [&](const auto &mirror) {
                  return mirror.texture == material.texture;
                });
            if (existing != f.mirrors.end())
              existing->width = existing->height =
                  std::max(existing->width, projected);
          }
          continue;
        }
        if (const auto index = mirror_index(material);
            index && *index < cameras_spec.size()) {
          const auto i = *index;
          const auto projected = project(section);
          if (!projected)
            continue;
          auto texture = ":mirror/" + std::to_string(i);
          if (draw.overrides.empty())
            draw.overrides = draw.mesh->materials;
          draw.overrides[section.material].texture = texture;
          auto mc = cameras_spec[i];
          if (fitted && i < 2 &&
              spec.default_camera < spec.driver_cameras.size()) {
            const auto [width, height] = body->side_mirror_half_size();
            mc = fit_side_mirror(mc, spec.driver_cameras[spec.default_camera],
                                 width / height);
          }
          const auto to_glass =
              transform.point(mc.position) - f.camera.position;
          const auto right =
              normalized(cross(transform.vector({0, 1, 0}), to_glass),
                         transform.vector({1, 0, 0}));
          if (mirror_reversed(*draw.mesh, section, draw.world, right)) {
            if (section.material >= draw.bindings.size())
              draw.bindings.resize(draw.mesh->materials.size());
            draw.bindings[section.material].reverse_u = true;
          }
          const auto size =
              sim.options.dynamic_mirrors ? projected : sim.options.mirror_size;
          const auto existing = std::find_if(
              f.mirrors.begin(), f.mirrors.end(),
              [&](const auto &mirror) { return mirror.texture == texture; });
          if (existing != f.mirrors.end()) {
            existing->width = existing->height =
                std::max(existing->width, size);
            continue;
          }
          auto &mirror = f.mirrors.emplace_back();
          mirror.texture = texture;
          mirror.width = mirror.height = size;
          mirror.camera = mirror_camera(mc, transform, f.camera.position);
          mirror.camera.far_plane = f.camera.far_plane;
          if (sim.options.mirror_range)
            mirror.camera.far_plane =
                std::min(mirror.camera.far_plane,
                         static_cast<float>(sim.options.mirror_range));
        }
      }
    }
    f.draws.push_back(std::move(draw));
  }
  for (std::size_t i = 0; i < sections.size(); ++i) {
    auto &[trailer, trailer_pose, tail_body] = sections[i];
    const auto &joint = sim.bus->trailers()[i];
    const auto matrix = sim.presentation_pose(fraction, i + 1);
    const auto label = "trailer-" + std::to_string(i);
    auto tail = trailer->animate(trailer_pose, dt, machine.locals, 1,
                                 cameras.inside() ? assets::View::Cab
                                                  : assets::View::Exterior);
    if (tail.empty())
      tail = trailer->instances(machine.locals, 1, assets::View::All);
    const auto authored = augment(tail, tail_body, *trailer, joint.spec, i + 1);
    lights(f, matrix, *trailer, machine.locals, assets::View::All, 1, true);
    particles.emit(trailer->info().emitters, machine.locals, matrix,
                   player_source + i + 1, matrix.vector({0, 0, joint.speed}));
    for (std::size_t j = 0; j < tail.size(); ++j) {
      auto &part = tail[j];
      if (sim.livery && j < authored) {
        const auto &choices = trailer->liveries();
        auto same =
            std::find_if(choices.begin(), choices.end(), [this](const auto &t) {
              return t.name == sim.livery->name;
            });
        paint_cache.apply(part, same == choices.end() ? *sim.livery : *same);
      }
      auto draw = draw_instance(matrix, std::move(part));
      if (cameras.inside())
        draw.stage = RenderStage::Cab;
      draw.receives_headlights = false;
      if (j >= authored)
        displays.apply(f, draw, tail_body->info(), "substitute-" + label,
                       body_text(), {});
      else
        displays.apply(f, draw, trailer->info(), label, machine.string_vars,
                       scripts);
      f.draws.push_back(std::move(draw));
    }
  }
  if (sim.cabin && (!people.empty() || !drivers.empty())) {
    const auto &layout = sim.cabin->layout();
    const bool show_driver = photo.previous ? photo.player_driver != 0
                                            : sim.options.player_driver;
    if (show_driver && cameras.view != View::Cab && !layout.drivers.empty()) {
      render::LayerScope seated(f, render::Layer::Drivers, 0,
                                render::Layer::Player);
      const auto &seat = layout.drivers.front();
      actors::Movement motion{seat.seated() ? actors::Role::Driver
                                            : actors::Role::Standing};
      motion.seat = seat.height;
      motion.steer = sim.state().steer;
      if (using_body && body) {
        const auto &mount = body->steering_pose();
        const auto anchor = seat.transform();
        auto &wheel = motion.wheel;
        wheel.centre = actor_local(anchor, mount.point({}));
        wheel.right =
            actor_local(anchor, mount.point({1, 0, 0})) - wheel.centre;
        wheel.up = actor_local(anchor, mount.point({0, 1, 0})) - wheel.centre;
        wheel.radius = VehicleBody::steering_radius;
      } else if (player_wheel)
        motion.wheel = *player_wheel;
      actor(f, 0, transform * seat.transform(), motion, true);
    }
    const auto trailers = sim.bus->trailers();
    for (const auto &rider : sim.cabin->outside()) {
      render::LayerScope rider_tag(f, render::Layer::Pedestrians, rider.id);
      const auto world = rider.transform();
      actors::Movement motion{rider.walking ? actors::Role::Walking
                                            : actors::Role::Standing,
                              rider.cycle};
      if (rider.seated) {
        motion.role = actors::Role::Seated;
        motion.seat = rider.waiting_height;
      }
      actor(f, rider.id, world, motion);
      footprint(f, world * Mat4::translation({0, -rider.waiting_height, 0}),
                .54f, rider.walking ? .78f : .52f, {}, .58f);
    }
    for (const auto &rider : sim.cabin->riders()) {
      render::LayerScope rider_tag(f, render::Layer::Passengers, rider.id,
                                   render::Layer::Player);
      if (rider.section > trailers.size())
        continue;
      auto m = rider.section ? sim.presentation_pose(fraction, rider.section)
                             : transform;
      actors::Movement motion{rider.walking ? actors::Role::Walking
                                            : actors::Role::Standing,
                              rider.cycle};
      if (rider.seated && rider.seat < layout.seats.size()) {
        motion.role = actors::Role::Seated;
        motion.seat = layout.seats[rider.seat].height;
      } else if (rider.buying && !rider.walking && layout.ticket_sale) {
        motion.role = actors::Role::Buyer;
        const auto *sale = sim.desk ? sim.desk->sale() : nullptr;
        const auto &target = !sale          ? layout.validator
                             : sale->issued ? layout.change
                                            : layout.money;
        motion.counter = actor_local(rider.transform(),
                                     target ? target->position
                                            : layout.ticket_sale->position);
      }
      if (rider.link < layout.links.size())
        motion.room = layout.links[rider.link].room_height;
      actor(f, rider.id, m * rider.transform(), motion);
    }
  }
}

// Assemble the scene once per rendered frame. The simulation clock determines
// animation and particle advancement, while camera visibility is per view.
Image Presentation::capture_photo(render::Device &device, float fraction) {
  const int h = photo.output_height();
  if (!h)
    return device.capture();
  // Build at the target aspect before visibility, lens fitting and scene LOD.
  // No display scaling, generated frames or overlay enter the PNG.
  const int w = h / 9 * 16;
  auto &shot = build_reused(w, h, fraction);
  shot.render_scale = 100;
  shot.supersampling = shot.fsr1 = shot.motion_vectors = false;
  shot.temporal_upscaler = shot.frame_generation = 0;
  shot.ui = {};
  auto image = device.capture_offscreen(shot);
  if (image.width != w || image.height != h)
    throw std::runtime_error("Renderer returned the wrong photo dimensions");
  return image;
}

render::Frame Presentation::build(int w, int h, float fraction) {
  return build_frame(w, h, fraction, false);
}

render::Frame &Presentation::build_reused(int w, int h, float fraction) {
  try {
    reusable_frame = build_frame(w, h, fraction, true);
  } catch (...) {
    static_draws = {};
    throw;
  }
  if (static_draws.count) {
    auto &prefix = static_draws.prefix;
    if (!prefix || prefix->data != reusable_frame.draws.data())
      prefix = std::make_shared<const render::Frame::StaticPrefix>(
          &reusable_frame, reusable_frame.draws.data(), static_draws.count);
    reusable_frame.static_prefix = prefix;
  }
  return reusable_frame;
}

render::Frame Presentation::build_frame(int w, int h, float fraction,
                                        bool reuse) {
  const float dt = static_cast<float>(sim.frame - last_frame) * tick;
  last_frame = sim.frame;
  const auto &state = sim.state();
  render::Frame f;
  Landscape::StaticDraws *retained = nullptr;
  if (reuse) {
    if (static_draws.prefix &&
        reusable_frame.static_prefix != static_draws.prefix)
      static_draws = {};
    f.draws = std::move(reusable_frame.draws);
    // Keep the allocation for dense maps while dropping every old command.
    f.ui.items = std::move(reusable_frame.ui.items);
    f.ui.items.clear();
    if (sim.options.hidden_layers.any()) {
      // Layer filtering edits the snapshot, so a filtered prefix cannot be
      // reused when the next frame restores its original layers.
      static_draws = {};
      f.draws.clear();
    } else
      retained = &static_draws;
  }
  f.width = w;
  f.height = h;
  const float aspect = static_cast<float>(w) / static_cast<float>(h);
  cameras.prepare_exterior(sim, aspect);
  f.camera = cameras.camera(sim, aspect, fraction);
  f.effects = sim.options.graphics_effects();
  if (photo.previous)
    photo.apply(f);
  last_camera = f.camera;
  auto &e = f.environment;
  e = sim.sky.sample(state.date, state.time, sim.options.cloud,
                     sim.options.rain);
  const auto date = std::chrono::sys_days(state.date);
  e.workday =
      std::chrono::weekday(date).iso_encoding() <= 5 && !calendar.holiday(date);
  e.school_day = e.workday && !calendar.vacation(date);
  e.shadows = e.shadows && sim.options.shadows && cameras.view != View::Map;
  e.headlights = state.headlights ? 1.f : 0.f;
  const auto transform = sim.presentation_pose(fraction);
  f.mirror_settings = {sim.options.mirror_interval, sim.options.mirror_fps,
                       sim.options.stagger_mirrors};
  f.mipmaps = sim.options.mipmaps;
  f.anisotropy = sim.options.anisotropy;
  f.render_scale = sim.options.render_scale;
  f.supersampling = sim.options.supersampling;
  f.edge_aa = sim.options.edge_aa;
  last_projection = render::PaniniProjection(
      f.camera, sim.options.motion_vectors ? 0.f : f.effects.panini,
      f.effects.panini_squeeze);
  f.fsr1 = sim.options.fsr1;
  f.motion_vectors = sim.options.motion_vectors;
  f.temporal_upscaler = sim.options.temporal_upscaler;
  f.frame_generation = sim.options.frame_generation;
  f.batch_opaque_scenery = sim.options.batch_opaque_scenery;
  f.persistent_commands = sim.options.persistent_commands;
  f.spatial_culling = sim.options.spatial_culling;
  f.ordered_instances = sim.options.ordered_instances;
  f.mirror_hierarchy = sim.options.mirror_hierarchy;
  f.gpu_commands = sim.options.gpu_commands;
  f.static_occlusion = sim.options.static_occlusion;
  f.min_object_size = sim.options.min_object_size;
  f.min_mirror_object_size = sim.options.min_mirror_object_size;
  f.mirror_min_pixels = static_cast<float>(sim.options.mirror_min_pixels);
  view_frusta.clear();
  view_frusta.emplace_back(f.camera);
  e.snow = sim.snow();
  if (e.rain > .001f)
    e.precipitation_texture = sim.content.find(e.snow ? "Texture/snowflake.tga"
                                                      : "Texture/raindrop.tga");
  const auto &profile = sim.options.climate;
  e.ground_wetness = profile.wetness;
  e.wind = {profile.wind_x, 0, profile.wind_z};
  if (const auto *layer = cloud_type(sim.clouds, profile.cloud_type)) {
    e.cloud_texture = layer->texture;
    e.cloud_height = profile.cloud_height;
    e.cloud_period = layer->size;
    e.overcast_texture = layer->overcast;
  }
  e.vehicle_half_size = sim.bus->spec().size * .5f;
  e.vehicle_center = transform.point(sim.bus->spec().centre);
  if (cloud_file != e.cloud_texture) {
    cloud_file = e.cloud_texture;
    cloud_sheet.reset();
    if (!cloud_file.empty() && !e.overcast_texture) {
      try {
        cloud_sheet = sim.library.image(cloud_file);
      } catch (const std::exception &error) {
        sim.landscape.warn(error.what());
      }
    }
  }
  if (photo.previous) {
    e.cloud_opacity = photo.opacity;
    e.cloud_scale = photo.cloud_scale;
    e.cloud_period *= photo.cloud_scale;
  }
  e.haze(Atmosphere::current(sim.options).visible_range(), profile.lightness,
         cloud_sheet.get(), f.camera.position);
  e.vehicle_forward = transform.vector({0, 0, 1});
  e.lamp_position = transform.point({0, .86f, sim.bus->spec().size.z * .5f});
  e.lamp_direction = transform.vector({0, -.035f, 1});
  displays.next_frame();
  if (resets != sim.resets || dt < 0)
    particles.clear();
  particles.begin(std::max(0.f, dt), f.camera.position, e.wind);
  if (sim.options.shadows && cameras.view != View::Map) {
    render::LayerScope contacts(f, render::Layer::Player);
    player_contacts(f, sim.bus->spec(), transform);
    const auto trailers = sim.bus->trailers();
    for (std::size_t i = 0; i < trailers.size(); ++i)
      player_contacts(f, trailers[i].spec,
                      sim.presentation_pose(fraction, i + 1));
  }
  const auto player_count =
      std::min(f.contacts.size(), render::max_contact_shadows);
  // Discover mirrors first, retaining the player geometry in a small scratch
  // vector so static and traffic draws can be produced in submission order.
  player_draws.clear();
  mirror_panels.clear();
  f.draws.swap(player_draws);
  player(f, dt, fraction, reuse);
  f.draws.swap(player_draws);
  f.draws.reserve(previous_draw_count);
  for (const auto &mirror : f.mirrors)
    view_frusta.emplace_back(mirror.camera);
  std::span<const world::Agent> population = sim.landscape.traffic.agents();
  if (fraction < 1) {
    sim.landscape.traffic.interpolate(fraction, interpolated_traffic);
    population = interpolated_traffic;
  }
  const bool parallel = reuse && population.size() >= 64 &&
                        std::thread::hardware_concurrency() >= 4;
  if (parallel && !road_worker) {
    try {
      road_worker = std::make_unique<RoadWorker>(*this);
    } catch (const std::system_error &) {
      // The serial path also serves small scenes and independent captures.
    }
  }
  if (parallel && road_worker) {
    RoadWorker *cars = nullptr;
    if (population.size() >= 160 && std::thread::hardware_concurrency() >= 6) {
      const auto n = static_cast<std::size_t>(
          std::ranges::count(population, 0, &world::Agent::kind));
      if (n >= 40 && population.size() - n >= 40) {
        if (!car_worker)
          try {
            car_worker = std::make_unique<RoadWorker>(*this);
          } catch (const std::system_error &) {
            // A single road worker handles both populations.
          }
        cars = car_worker.get();
      }
    }
    // Copy potentially throwing inputs before releasing either worker.
    road_worker->prepare(f, dt, fraction, population,
                         cars ? RoadBatch::Pedestrians : RoadBatch::All);
    if (cars) {
      cars->prepare(f, dt, fraction, population, RoadBatch::Cars);
      cars->request.release();
    }
    road_worker->request.release();
    try {
      scenery(f, retained);
    } catch (...) {
      if (cars)
        cars->wait_for_agents();
      road_worker->wait_for_agents();
      throw;
    }
    auto failure = road_worker->wait_for_agents();
    if (cars) {
      const auto error = cars->wait_for_agents();
      if (!failure)
        failure = error;
    }
    if (failure)
      std::rethrow_exception(failure);
    rail(f, dt, reuse);
    road_worker->publish(f, cars);
  } else {
    scenery(f, retained);
    rail(f, dt, reuse);
    agents(f, dt, fraction, population, reuse);
  }
  // Preserve existing submission order for equal-depth authored geometry.
  f.draws.insert(f.draws.end(), std::make_move_iterator(player_draws.begin()),
                 std::make_move_iterator(player_draws.end()));
  player_draws.clear();
  if (retained && !sim.options.headless && !population.empty()) {
    // The livery is fixed by spawn id. A file hint can precede entry into
    // any frustum and never requires building poses or loading meshes.
    const auto &agent = population[next_road_image++ % population.size()];
    if (!agent.kind)
      if (const auto *model = road_model(agent.id, false)) {
        const auto &skins = model->liveries();
        if (!skins.empty()) {
          const auto &skin =
              skins[(agent.id + sim.options.seed) % skins.size()];
          for (const auto &[name, path] : skin.textures) {
            if (f.upcoming.size() >= 4)
              break;
            f.upcoming.push_back({path, {}, false});
          }
        }
      }
  }
  if (sim.options.dynamic_mirrors) {
    std::erase_if(mirror_scales, [&](const auto &entry) {
      return std::none_of(
          f.mirrors.begin(), f.mirrors.end(),
          [&](const auto &mirror) { return mirror.texture == entry.first; });
    });
    for (auto &mirror : f.mirrors)
      mirror.width = mirror.height = mirror_scales[mirror.texture].update(
          mirror.width, sim.options.mirror_size);
  } else
    mirror_scales.clear();
  if (!sim.options.shadows || cameras.view == View::Map)
    f.contacts.clear();
  if (f.contacts.size() > render::max_contact_shadows) {
    auto by_distance = [&](const auto &a, const auto &b) {
      return length(a.position - f.camera.position) <
             length(b.position - f.camera.position);
    };
    std::partial_sort(f.contacts.begin() +
                          static_cast<std::ptrdiff_t>(player_count),
                      f.contacts.begin() + render::max_contact_shadows,
                      f.contacts.end(), by_distance);
    f.contacts.resize(render::max_contact_shadows);
  }
  fare_pieces(f, transform);
  const auto scatter = e.ambient + e.overhead * .5f + e.light * .32f;
  f.particles.reserve(particles.particles().size());
  for (const auto &p : particles.particles()) {
    if (f.particles.size() >=
        static_cast<std::size_t>(sim.options.particle_limit))
      break;
    if (p.opacity < .001f || p.radius <= 0)
      continue;
    const auto c = p.color;
    const auto color =
        p.emissive ? c
                   : Point3{c.x * scatter.x, c.y * scatter.y, c.z * scatter.z};
    f.particles.push_back(
        {p.position, color, p.radius, p.opacity, p.rotation, p.aspect});
  }
  auto distance = [&](const auto &lamp) {
    return length(lamp.position - f.camera.position);
  };
  if (f.lights.size() > 20) {
    std::partial_sort(
        f.lights.begin(), f.lights.begin() + 20, f.lights.end(),
        [&](auto &a, auto &b) { return distance(a) < distance(b); });
    f.lights.resize(20);
  }
  if (sim.options.hidden_layers.any()) {
    original_layers = render::count_layers(f);
    render::filter(f, sim.options.hidden_layers);
    if (sim.options.hidden_layers[render::index(render::Layer::Player)])
      clickable.clear();
  } else
    original_layers.reset();
  previous_draw_count = f.draws.size();
  return f;
}

std::string Presentation::pick(float x, float y) const {
  const auto source = last_projection.inverse(x, y);
  return cameras.inside()
             ? intersect(last_camera, clickable, source[0], source[1])
             : std::string{};
}
} // namespace openbus::app
