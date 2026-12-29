#include "rail_models.hpp"
#include "session.hpp"

#include <algorithm>
#include <chrono>

namespace openbus::app {

RailModels::Preview RailModels::read(const Content &content,
                                     assets::Library library, const Path &path,
                                     bool standins) {
  Preview preview{assets::RailVisual(content, library, path, standins), {}};
  // Resolve the distant AI selection and its images on the reader. Actual
  // destination signs, poses and lamps always come from the published train.
  const auto sample = preview.visual.sample({}, .025f);
  for (const auto &part : sample.parts) {
    for (std::size_t i = 0; i < part.mesh->materials.size(); ++i) {
      const auto &file = part.material(i).texture;
      if (!file.empty() && file.native().front() != ':' &&
          !std::ranges::contains(preview.images, file))
        preview.images.push_back(file);
      if (preview.images.size() >= 32)
        return preview;
    }
  }
  return preview;
}

void RailModels::finish(Job &job) {
  try {
    auto preview = job.pending.get();
    job.ready.emplace(std::move(preview.visual));
    for (auto &file : preview.images)
      if (images.size() < 128)
        images.push_back(std::move(file));
  } catch (const std::exception &) {
    // Demand retries normally, with the same warnings as a cold lookup.
  }
}

void RailModels::anticipate(const Session &sim, render::Frame &frame) {
  if (scanned < 0 || sim.frame < scanned || sim.frame - scanned >= 25) {
    scanned = sim.frame;
    requested = sim.scheduled.approaching_rail(sim.state().position);
    next = 0;
    // Dropping an unfinished async future would wait on this thread.
    std::erase_if(jobs, [&](const Job &job) {
      return !job.pending.valid() &&
             (!std::ranges::contains(requested, job.source) ||
              job.standins !=
                  (!job.source.attachment && sim.options.standins) ||
              active.contains(job.source.file));
    });
  }

  unsigned running = 0;
  for (auto &job : jobs) {
    if (!job.pending.valid())
      continue;
    if (job.pending.wait_for(std::chrono::seconds(0)) ==
        std::future_status::ready)
      finish(job);
    else
      ++running;
  }
  while (running < 2 && next < requested.size()) {
    const auto &source = requested[next++];
    if (active.contains(source.file) ||
        std::ranges::contains(jobs, source, &Job::source))
      continue;
    const bool substitute = !source.attachment && sim.options.standins;
    try {
      auto pending = std::async(std::launch::async, read, sim.content,
                                sim.library, source.file, substitute);
      jobs.push_back({source, substitute, std::move(pending), {}});
      ++running;
    } catch (const std::system_error &) {
      break;
    }
  }
  if (!images.empty() && frame.upcoming.size() < 4) {
    frame.upcoming.push_back({std::move(images.front()), {}, false});
    images.pop_front();
  }
}

const assets::RailVisual *RailModels::get(Session &sim, const Path &file,
                                          bool standins) {
  auto [it, fresh] = active.try_emplace(file);
  auto &visual = it->second;
  if (fresh) {
    for (auto &job : jobs) {
      if (job.source.file != file || job.standins != standins)
        continue;
      if (job.pending.valid())
        finish(job);
      visual = std::move(job.ready);
      break;
    }
    if (!visual) {
      try {
        visual.emplace(sim.content, sim.library, file, standins);
      } catch (const std::exception &ex) {
        sim.landscape.warn("Rail " + file.filename().string() + ": " +
                           ex.what());
      }
    }
  }
  return visual ? &*visual : nullptr;
}

} // namespace openbus::app
