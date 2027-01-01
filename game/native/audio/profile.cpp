#include "profile.hpp"
#include "platform/platform.hpp"
#include "platform/trace_detail.hpp"

#include <SDL3/SDL_audio.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <sstream>

namespace openbus::audio::detail {
namespace fs = std::filesystem;

bool effect_file(const std::string &name) {
  if (name.empty() || name.size() > 4096)
    return false;
  // Local vehicle effects and speech only. Keep both load paths identical.
  const auto filename = key(name);
  return filename.ends_with(".wav") &&
         filename.find("radio") == std::string::npos &&
         filename.find("music") == std::string::npos &&
         filename.find("musik") == std::string::npos;
}

std::unique_ptr<Clip> decode(const fs::path &file, std::size_t remaining) {
  constexpr std::size_t file_limit = 64 * 1024 * 1024;
  std::error_code ec;
  if (fs::file_size(file, ec) > file_limit || ec)
    return {};
  SDL_AudioSpec source{};
  Uint8 *input = nullptr;
  Uint32 bytes = 0;
  if (!SDL_LoadWAV(platform::utf8(file).c_str(), &source, &input, &bytes))
    return {};
  std::unique_ptr<Uint8, decltype(&SDL_free)> owned_input(input, SDL_free);
  if (!bytes || bytes > file_limit || source.freq < 100 ||
      source.freq > 384000 || source.channels <= 0 || source.channels > 8)
    return {};
  const auto stride = SDL_AUDIO_BYTESIZE(source.format) *
                      static_cast<unsigned>(source.channels);
  if (!stride || bytes % stride)
    return {};
  if (source.format == SDL_AUDIO_S16 && source.channels <= 2) {
    if (bytes > remaining)
      return {};
    auto result = std::make_unique<Clip>();
    result->rate = source.freq;
    result->mono = source.channels == 1;
    result->pcm.resize(bytes / sizeof(std::int16_t));
    std::memcpy(result->pcm.data(), input, bytes);
    return result;
  }
  if (bytes / stride > remaining / (2 * sizeof(float)))
    return {};
  SDL_AudioSpec stereo{SDL_AUDIO_F32, 2, source.freq};
  Uint8 *converted = nullptr;
  int length = 0;
  if (!SDL_ConvertAudioSamples(&source, input, static_cast<int>(bytes), &stereo,
                               &converted, &length))
    return {};
  std::unique_ptr<Uint8, decltype(&SDL_free)> owned_output(converted, SDL_free);
  if (length <= 0 || static_cast<std::size_t>(length) > remaining || length % 8)
    return {};
  auto result = std::make_unique<Clip>();
  result->rate = source.freq;
  result->data.resize(static_cast<std::size_t>(length) / sizeof(float));
  std::memcpy(result->data.data(), converted, static_cast<std::size_t>(length));
  for (auto &v : result->data)
    v = std::clamp(std::isfinite(v) ? v : 0.f, -1.0f, 1.0f);
  return result;
}

Graph mobile_graph(const Content &content, const fs::path &source) {
  auto graph = Graph::read(content, source);
  if (graph.nodes.empty() || graph.nodes.size() > 256)
    throw std::runtime_error("invalid traffic graph size");
  return graph;
}

MobileControl mobile_control(const Content &content, const fs::path &path,
                             ScriptPolicy policy) {
  MobileControl model;
  if (key(path.extension().string()) != ".ovh" ||
      path.parent_path().parent_path() != content.find("Vehicles"))
    return model;
  try {
    const auto definition = key(read_text(path));
    std::istringstream lines(definition);
    for (std::string line; std::getline(lines, line);) {
      line.erase(line.find_last_not_of(" \t\r") + 1);
      if (line != "[ai_brakeperformance]" || !std::getline(lines, line))
        continue;
      std::replace(line.begin(), line.end(), ',', '.');
      float brake = 0;
      if (std::istringstream(line) >> brake && std::isfinite(brake) &&
          brake > 0)
        model.standard_brake = brake;
    }
    if (definition.find("[script]") != std::string::npos) {
      auto program = Program::vehicle(path, {}, policy);
      if (program.blocks.contains("frame_ai") ||
          program.blocks.contains("frame"))
        model.controller = std::make_unique<MobileProgram>(std::move(program));
    }
  } catch (const std::runtime_error &) {
    model.script_error = true;
  }
  return model;
}

struct ProfileReader::Request {
  fs::path file;
  ScriptPolicy policy;
  std::chrono::steady_clock::time_point last;
  bool started{}, complete{};
  std::unique_ptr<PreparedProfile> result;

  bool matches(const fs::path &path, ScriptPolicy mode) const {
    return policy == mode && file == path;
  }
};

ProfileReader::ProfileReader(const Content &c)
    : content(c), worker([this](std::stop_token stop) { run(stop); }) {}

bool ProfileReader::request(const fs::path &file, ScriptPolicy policy) {
  const auto now = std::chrono::steady_clock::now();
  std::lock_guard lock(mutex);
  for (auto &item : requests)
    if (item->matches(file, policy)) {
      item->last = now;
      return item->complete && item->result;
    }
  // Keep the queue bounded even on maps with many distant consists.
  // Avoid cycling continuously through more models than fit in the queue.
  if (requests.size() >= 8) {
    const auto old = std::ranges::find_if(requests, [&](const auto &item) {
      return item->complete && now - item->last > std::chrono::seconds(1);
    });
    if (old == requests.end())
      return false;
    requests.erase(old);
  }
  // Finish the potentially throwing path copy before publishing a request.
  auto item = std::make_shared<Request>();
  item->file = file;
  item->policy = policy;
  item->last = now;
  requests.push_back(std::move(item));
  wake.notify_one();
  return false;
}

std::unique_ptr<PreparedProfile> ProfileReader::take(const fs::path &file,
                                                     ScriptPolicy policy) {
  std::lock_guard lock(mutex);
  for (auto it = requests.begin(); it != requests.end(); ++it) {
    if (!(*it)->matches(file, policy))
      continue;
    // Never wait on a file. A running reader owns its own reference and
    // discards its private result if demand arrived before completion.
    auto result = std::move((*it)->result);
    requests.erase(it);
    return result;
  }
  return {};
}

OPENBUS_TRACE_LEAF void ProfileReader::run(std::stop_token stop) {
  for (;;) {
    std::shared_ptr<Request> item;
    {
      std::unique_lock lock(mutex);
      wake.wait(lock, stop, [&] {
        for (const auto &request : requests)
          if (!request->started) {
            item = request;
            return true;
          }
        return false;
      });
      if (stop.stop_requested())
        return;
      item->started = true;
    }
    std::unique_ptr<PreparedProfile> result;
    try {
      result = read(*item, stop);
    } catch (...) {
      // Only demand reports errors, using the ordinary lookup and retry.
    }
    std::lock_guard lock(mutex);
    item->result = std::move(result);
    item->complete = true;
  }
}

OPENBUS_TRACE_BOUNDARY std::unique_ptr<PreparedProfile>
ProfileReader::read(const Request &request, std::stop_token stop) {
  auto result = std::make_unique<PreparedProfile>();
  result->path = content.require(request.file);
  const auto extension = key(result->path.extension().string());
  if (extension != ".ovh" && extension != ".bus")
    return {};
  result->source = Graph::source(content, result->path, extension == ".bus",
                                 request.policy == ScriptPolicy::Installed);
  result->control = mobile_control(content, result->path, request.policy);
  std::erase_if(staged,
                [](const auto &entry) { return entry.second.bank.expired(); });
  auto &known = staged[result->source];
  if (auto existing = known.bank.lock()) {
    result->bank = std::move(existing);
    return result;
  }
  auto bank = std::make_shared<PreparedBank>();
  bank->graph = mobile_graph(content, result->source);
  std::size_t remaining = 64u << 20;
  for (const auto &[path, entry] : staged)
    remaining -= entry.bytes;
  const auto budget = std::min<std::size_t>(remaining, 32u << 20);
  remaining = budget;
  for (const auto &node : bank->graph.nodes) {
    if (stop.stop_requested())
      return {};
    if (!remaining || !effect_file(node.file) ||
        bank->paths.contains(node.file))
      continue;
    const auto path = content.find(bank->graph.folder, node.file);
    if (path.empty())
      continue;
    if (!bank->clips.contains(path)) {
      auto clip = decode(path, remaining);
      if (!clip)
        continue;
      remaining -= clip->bytes();
      bank->clips.emplace(path, std::move(clip));
    }
    bank->paths.emplace(node.file, path);
  }
  known = {bank, budget - remaining};
  result->bank = std::move(bank);
  return result;
}

} // namespace openbus::audio::detail
