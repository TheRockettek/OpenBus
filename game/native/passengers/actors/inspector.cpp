#include "inspector.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace openbus::actors {
Inspector::Inspector(const Content &content_)
    : content(content_), library(content) {
  for (const auto &entry : fs::recursive_directory_iterator(
           content.require("Humans"),
           fs::directory_options::skip_permission_denied)) {
    if (entry.is_symlink() || !entry.is_regular_file() ||
        key(entry.path().extension().string()) != ".hum")
      continue;
    files.push_back(entry.path());
  }
  std::ranges::sort(files);
  if (files.empty())
    throw std::runtime_error("no local human definitions");
}

std::string Inspector::path() const {
  return files.at(index).lexically_relative(content.root()).string();
}

void Inspector::load(const fs::path &file, float detail, std::size_t variant) {
  auto resolved = content.find(file);
  if (resolved.empty())
    resolved = content.require(content.require("Humans"), file);
  const auto it = std::ranges::find(files, resolved);
  if (it == files.end())
    throw std::invalid_argument("choose a .hum file listed by --list");
  auto candidate = library.model(resolved);
  if (variant > candidate->liveries().size())
    throw std::invalid_argument("livery index outside model range");
  auto sources = candidate->human_rig(detail);
  if (!sources)
    throw std::runtime_error("human has no [links] joint geometry");
  auto native = std::make_unique<Rig>(std::move(*sources), candidate->info());
  model = std::move(candidate);
  rig = std::move(native);
  index = static_cast<std::size_t>(it - files.begin());
  ratio = detail;
  livery = variant;
  notice.clear();
  update();
}

void Inspector::next(int direction) {
  std::string skipped;
  for (std::size_t i = 1; i <= files.size(); ++i) {
    const auto pos =
        (index + (direction > 0 ? i : files.size() - i)) % files.size();
    try {
      load(files[pos], ratio, 0);
      if (!skipped.empty())
        notice = "Skipped " + skipped;
      return;
    } catch (const std::exception &) {
      skipped = files[pos].filename().string();
    }
  }
  notice = "No readable actor at this detail level";
}

void Inspector::next_livery() {
  livery = (livery + 1) % (model->liveries().size() + 1);
  update();
}

void Inspector::tick(float seconds) {
  if (!(seconds >= 0 && std::isfinite(seconds)))
    throw std::invalid_argument("invalid actor interval");
  if (running) {
    const auto phase = actions.cycle + speed * seconds;
    actions.cycle = phase - std::floor(phase);
  }
  update(false, seconds);
}

void Inspector::update(bool snap, float seconds) {
  const auto desired = blend(rig->activity(actions), links.pose, manual);
  pose = snap ? desired : follow(pose, desired, seconds);
  palette = rig->palette(pose);
  instances = rig->skin(palette);
  if (livery)
    for (auto &part : instances)
      assets::apply_livery(part, model->liveries().at(livery - 1));
}

void Inspector::report(bool matrices) const {
  const auto &n = rig->counts();
  std::cout << "human=" << path() << " parts=" << instances.size()
            << " vertices=" << n.vertices << " weighted=" << n.weighted
            << " fallback=" << n.fallback << " influences=" << n.influences
            << " max_per_vertex=" << n.max_per_vertex
            << " unmapped=" << n.unmapped << " rejected=" << n.rejected
            << " liveries=" << model->liveries().size() << " livery=" << livery
            << " height_m=" << rig->height() << " stride_m=" << rig->stride()
            << " phase=" << actions.cycle << " manual=" << manual;
  if (actions.reach)
    std::cout << " fingertip_error_m="
              << length(rig->finger(palette, actions.right_handed) -
                        actions.target);
  std::cout << '\n';
  if (!matrices)
    return;
  std::cout << std::setprecision(std::numeric_limits<float>::max_digits10)
            << "links";
  for (std::size_t i = 0; i < angle_count; ++i)
    std::cout << " t" << channels()[i].handle << '=' << pose.degrees[i];
  std::cout << " offset_m=" << pose.height_offset << '\n';
  for (std::size_t i = 0; i < joint_count; ++i) {
    std::cout << "matrix[" << i << "]\t" << joint_name(i);
    for (const float x : palette[i].m)
      std::cout << '\t' << x;
    std::cout << '\n';
  }
}

int Inspector::audit() {
  unsigned near = 0, far = 0, failures = 0, skipped = 0;
  std::size_t total = 0, weighted = 0, max_weights = 0;
  for (const auto &file : files)
    for (const float detail : {1.f, .002f}) {
      auto name = file.lexically_relative(content.root()).string();
      try {
        load(file, detail, 0);
      } catch (const std::exception &e) {
        ++skipped;
        std::cout << "unavailable\t" << name << '\t' << detail << '\t'
                  << e.what() << '\n';
        continue;
      }
      try {
        const auto &n = rig->counts();
        bool walking = false;
        const auto bind = rig->skin(rig->palette({}));
        for (const auto mode :
             {Activity::Stay, Activity::Walk, Activity::Sit}) {
          actions = {};
          actions.activity = mode;
          actions.cycle = .15f;
          update();
          for (std::size_t i = 0; i < instances.size(); ++i) {
            const auto &part = instances[i];
            render::validate(*part.mesh);
            const auto &rest = rig->parts()[i].rest.mesh->vertices;
            const auto packed = n.max_per_vertex <= 4
                                    ? rig->parts()[i].stream4()
                                    : std::vector<Skin4>{};
            for (std::size_t k = 0; k < rest.size(); ++k) {
              const auto p = rest[k].position;
              if (length(p - bind[i].mesh->vertices[k].position) > 2e-5f)
                throw std::runtime_error("bind pose mismatch");
              if (!packed.empty()) {
                Point3 position{}, normal{};
                const auto &input = packed[k];
                for (std::size_t lane = 0; lane < 4; ++lane) {
                  const auto &m = palette.at(input.joints[lane]);
                  position += input.weights[lane] * m.point(p);
                  normal += input.weights[lane] * m.vector(rest[k].normal);
                }
                const auto &v = part.mesh->vertices[k];
                if (length(v.position - position) > 2e-5f ||
                    length(v.normal - normalized(normal, rest[k].normal)) >
                        2e-5f)
                  throw std::runtime_error("packed skin differs from CPU skin");
              }
              if (mode == Activity::Walk &&
                  length(p - part.mesh->vertices[k].position) > .02f)
                walking = true;
            }
          }
        }
        if (!walking)
          throw std::runtime_error("no animated vertices");
        actions = {};
        actions.look = actions.reach = actions.right_handed = true;
        actions.target = {.28f, rig->joints().shoulder.y, .45f};
        update();
        for (const auto &part : instances)
          render::validate(*part.mesh);
        const auto error = length(rig->finger(palette, true) - actions.target);
        if (!std::isfinite(error))
          throw std::runtime_error("invalid IK target");
        if (detail == 1)
          ++near;
        else
          ++far;
        total += n.vertices;
        weighted += n.weighted;
        max_weights = std::max(max_weights, n.max_per_vertex);
        std::cout << "ok\t" << name << '\t' << detail << '\t' << n.vertices
                  << '\t' << n.weighted << '\t' << n.max_per_vertex << '\t'
                  << n.unmapped << '\t' << n.rejected << '\t' << error << '\n';
      } catch (const std::exception &e) {
        ++failures;
        std::cout << "failed\t" << name << '\t' << detail << '\t' << e.what()
                  << '\n';
      }
    }
  std::cerr << "definitions=" << files.size() << " near=" << near
            << " far=" << far << " unavailable=" << skipped
            << " failed=" << failures << " vertices=" << total
            << " weighted=" << weighted << " max_per_vertex=" << max_weights
            << '\n';
  return failures || !near ? 1 : 0;
}
} // namespace openbus::actors
