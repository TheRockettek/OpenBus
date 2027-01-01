#include "benchmark.hpp"
#include "user_files.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <sstream>

namespace openbus::app {
namespace {
using B = Benchmark;
constexpr std::array<std::string_view, B::Count> stages{
    "simulation", "scene",   "audio", "ui",
    "render",     "present", "frame", "graphics"};
constexpr std::string_view csv_header =
    "sample,tick,width,height,simulation_ms,scene_ms,audio_ms,ui_ms,render_ms,"
    "present_ms,frame_ms,graphics_ms,"
    "draws,visible,culled,calls,triangles,mirrors,mirror_triangles,meshes,"
    "textures,missing_textures,lights,particles,overlays";
constexpr std::string_view svg_header = "<!-- OMSI native frame timings v1 -->";
auto output(int places = 6) {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::fixed << std::setprecision(places);
  return out;
}
double ms(std::chrono::steady_clock::duration d) {
  return std::chrono::duration<double, std::milli>(d).count();
}
std::string decimal(double value, int places = 2) {
  auto s = output(places);
  s << value;
  return s.str();
}
std::string xml(std::string_view input) {
  std::string s;
  for (char c : input)
    switch (c) {
    case '&':
      s += "&amp;";
      break;
    case '<':
      s += "&lt;";
      break;
    case '>':
      s += "&gt;";
      break;
    default:
      if (static_cast<unsigned char>(c) >= 32)
        s += c;
    }
  return s;
}
} // namespace

Benchmark::Summary Benchmark::summarize(std::span<const Sample> frames,
                                        Stage stage) {
  std::vector<double> times;
  times.reserve(frames.size());
  for (const auto &frame : frames)
    if (frame.ms[stage] >= 0)
      times.push_back(frame.ms[stage]);
  if (times.empty())
    return {};
  std::sort(times.begin(), times.end());
  auto rank = [&](std::size_t p) {
    return times[(p * times.size() - 1) / 100];
  };
  const double mean = std::accumulate(times.begin(), times.end(), 0.) /
                      static_cast<double>(times.size());
  return {times.size(), mean, rank(50), rank(95), rank(99), times.back()};
}

Benchmark::Benchmark(const BenchmarkOptions &spec, std::string_view name,
                     render::Device *d)
    : options(spec), backend(name), device(d) {
  if (options.samples < 1 || options.samples > 100000 || options.warmup < 0 ||
      options.warmup > 10000)
    throw std::invalid_argument("invalid frame measurement count");
  data.reserve(static_cast<std::size_t>(options.samples));
  if (device)
    for (auto &slot : slots) {
      slot.query = device->timer();
      if (!slot.query)
        break;
    }
}

Benchmark::Advance Benchmark::advance() {
  const auto hz = options.display_hz;
  if (!hz)
    return {options.steps, 1.f};
  // Count integer fractions of a 50 Hz tick to avoid drift over long runs.
  phase += 50;
  const auto steps = phase / hz;
  phase %= hz;
  return {steps, static_cast<float>(phase) / static_cast<float>(hz)};
}

void Benchmark::mark(Stage stage) {
  const auto now = Clock::now();
  data.back().ms[stage] = ms(now - last);
  last = now;
}
void Benchmark::simulated(int tick) {
  data.back().tick = tick;
  mark(Simulation);
}
void Benchmark::built() { mark(Scene); }
void Benchmark::mixed(bool enabled) {
  if (enabled)
    mark(Audio);
}
void Benchmark::prepared(const render::Frame &scene) {
  auto &row = data.back();
  row.width = scene.width;
  row.height = scene.height;
  row.draws = scene.draws.size();
  row.lights = scene.lights.size();
  row.particles = scene.particles.size();
  row.overlays = scene.ui.items.size() +
                 (scene.ui.mesh ? scene.ui.mesh->batches.size() : 0);
  mark(Interface);
  if (current)
    current->begin();
}
void Benchmark::rendered(render::Stats stats) {
  if (current)
    current->end();
  data.back().stats = stats;
  mark(Render);
}
void Benchmark::collect(Slot &slot) {
  if (!slot.frame)
    return;
  data.at(*slot.frame).ms[Graphics] =
      static_cast<double>(slot.query->elapsed_ns()) / 1e6;
  slot.frame.reset();
}

void Benchmark::run(const std::function<void(Benchmark *)> &frame) {
  if (!data.empty())
    throw std::logic_error("a benchmark instance measures one sequence");
  for (int i = 0; i < options.warmup; ++i)
    frame(nullptr);
  synchronized = !device || device->wait_idle();
  const auto start = Clock::now();
  for (int i = 0; i < options.samples; ++i) {
    // Don't block the host to fetch pending timings. A late result is
    // associated with its original sample even if we skip a new query.
    current = nullptr;
    auto &slot = slots[data.size() % slots.size()];
    if (slot.query && (!slot.frame || slot.query->ready())) {
      collect(slot);
      slot.frame = data.size();
      current = slot.query.get();
    }
    data.emplace_back().ms.fill(-1);
    begin = last = Clock::now();
    frame(this);
    if (device)
      mark(Present);
    auto &row = data.back();
    row.ms[Frame] = ms(last - begin);
    if (row.ms[Simulation] < 0 || row.ms[Scene] < 0 || row.ms[Interface] < 0 ||
        row.ms[Render] < 0)
      throw std::logic_error("incomplete frame timing");
  }
  const auto stop = Clock::now();
  if (device && !device->wait_idle())
    synchronized = false;
  const auto done = Clock::now();
  drain_ms = device ? ms(done - stop) : 0;
  wall_ms = ms(done - start);
  for (auto &slot : slots)
    collect(slot);
}

std::string Benchmark::summary() const {
  auto out = output();
  out << "benchmark_frames=" << data.size() << " warmup=" << options.warmup
      << (options.display_hz ? " display_hz=" : " steps=")
      << (options.display_hz ? options.display_hz : options.steps)
      << " timing=" << (device ? "desktop" : "planner")
      << " synchronized=" << synchronized << " wall_ms=" << wall_ms
      << " final_drain_ms=" << drain_ms << " throughput_fps="
      << (wall_ms > 0 ? 1000. * static_cast<double>(data.size()) / wall_ms : 0)
      << '\n';
  for (unsigned i = 0; i < Count; ++i) {
    const auto s = summarize(data, static_cast<Stage>(i));
    if (!s.count)
      continue;
    out << "timing_stage=" << stages[i] << " samples=" << s.count
        << " mean_ms=" << s.mean << " p50_ms=" << s.median
        << " p95_ms=" << s.p95 << " p99_ms=" << s.p99 << " max_ms=" << s.maximum
        << '\n';
  }
  return out.str();
}

std::string Benchmark::csv() const {
  auto out = output();
  out << csv_header << '\n';
  std::size_t i = 0;
  for (const auto &f : data) {
    const auto &s = f.stats;
    out << ++i << ',' << f.tick << ',' << f.width << ',' << f.height;
    for (auto value : f.ms) {
      out << ',';
      if (value >= 0)
        out << value;
    }
    out << ',' << f.draws << ',' << s.visible << ',' << s.culled << ','
        << s.calls << ',' << s.triangles << ',' << s.mirrors << ','
        << s.mirror_triangles << ',' << s.resident_meshes << ',' << s.textures
        << ',' << s.missing_textures << ',' << f.lights << ',' << f.particles
        << ',' << f.overlays << '\n';
  }
  return out.str();
}

void Benchmark::report(const Content &content) const {
  if (!options.csv.empty())
    write_user_file(content, options.csv, csv(),
                    [](std::string_view s) { return s == csv_header; });
  if (!options.report.empty())
    write_user_file(content, options.report, chart(),
                    [](std::string_view s) { return s == svg_header; });
  std::cout << summary() << std::flush;
}

std::string Benchmark::chart() const {
  if (data.empty())
    throw std::logic_error("no measured frames");
  auto out = output(2);
  out << svg_header << R"(
<svg xmlns="http://www.w3.org/2000/svg" width="1200" height="900" viewBox="0 0 1200 900" role="img" aria-labelledby="title note">
<title id="title">OpenBus frame timings</title>
<desc id="note">Host frame times in milliseconds with the mean and peak for each bin. Graphics durations overlap host stages. Percentiles use nearest rank.</desc>
<rect width="1200" height="900" fill="#101418"/>
<g font-family="DejaVu Sans, sans-serif" fill="#f3f5f7">
)";
  constexpr auto muted = "#b6c1cb", accent = "#91caff", white = "#f3f5f7",
                 gold = "#ffc472";
  auto text = [&](double x, int y, int size, std::string_view message,
                  const char *color, bool right = false) {
    out << "<text x=\"" << x << "\" y=\"" << y << "\" font-size=\"" << size
        << "\" fill=\"" << color << "\""
        << (right ? " text-anchor=\"end\"" : "") << ">" << xml(message)
        << "</text>\n";
  };
  auto box = [&](double x, double y, double w, double h,
                 std::string_view color) {
    out << "<rect x=\"" << x << "\" y=\"" << y << "\" width=\"" << w
        << "\" height=\"" << h << "\" fill=\"" << color << "\"/>\n";
  };
  const auto &first = data.front();
  text(48, 48, 26, "OpenBus    /    Frame timings", white);
  text(48, 79, 16,
       backend.substr(0, 48) + "     " + std::to_string(first.width) + " × " +
           std::to_string(first.height) + "     " +
           std::to_string(data.size()) + " samples     " +
           std::to_string(options.warmup) + " warmup     " +
           (options.display_hz
                ? std::to_string(options.display_hz) + " Hz interpolated"
                : std::to_string(options.steps) + " ticks per draw"),
       muted);
  const auto frames = summarize(data, Frame);
  const auto rate =
      wall_ms > 0 ? 1000. * static_cast<double>(data.size()) / wall_ms : 0;
  const std::array<std::string, 4> labels{
      synchronized ? "THROUGHPUT" : "HOST THROUGHPUT", "MEDIAN FRAME",
      "P95 FRAME", "WORST FRAME"};
  const std::array<std::string, 4> values{
      decimal(rate, 1) + " fps", decimal(frames.median) + " ms",
      decimal(frames.p95) + " ms", decimal(frames.maximum) + " ms"};
  for (std::size_t i = 0; i < 4; ++i) {
    const int x = 48 + 278 * static_cast<int>(i);
    box(x, 103, 268, 91, "#232a31");
    text(x + 19, 132, 14, labels[i], muted);
    text(x + 19, 173, 28, values[i], i == 0 ? accent : white);
  }
  text(48, 230, 17, "Host frame duration, ms", white);
  text(925, 230, 14, "Mean per bin", accent, true);
  text(1148, 230, 14, "Peak per bin", gold, true);
  // Keep the chart bounded for long recordings. Preserve spikes even if
  // they occur on the boundary between two adjacent plotted bins.
  const std::size_t bins = std::min<std::size_t>(512, data.size());
  const double maximum = std::max(.001, frames.maximum);
  const double step = 1040. / static_cast<double>(bins);
  for (int i = 0; i < 5; ++i) {
    const int y = 428 - i * 43;
    text(95, y + 5, 13, decimal(maximum * i / 4), muted, true);
    box(108, y, 1040, 1, "#46525e");
  }
  for (std::size_t i = 0; i < bins; ++i) {
    const auto at = i * data.size() / bins, end = (i + 1) * data.size() / bins;
    double peak = 0, sum = 0;
    for (auto j = at; j < end; ++j) {
      sum += data[j].ms[Frame];
      peak = std::max(peak, data[j].ms[Frame]);
    }
    const double h = 172 * (sum / static_cast<double>(end - at)) / maximum;
    const double x = 108 + static_cast<double>(i) * step;
    box(x, 428 - h, step * .92, h, accent);
    box(x, 427 - 172 * peak / maximum, step * .92, 2, gold);
  }
  text(108, 451, 13, "Tick " + std::to_string(first.tick), muted);
  text(1148, 451, 13, "Tick " + std::to_string(data.back().tick), muted, true);
  for (const auto &[x, label] :
       std::array<std::pair<int, const char *>, 6>{{{520, "SAMPLES"},
                                                    {644, "MEAN"},
                                                    {770, "P50"},
                                                    {896, "P95"},
                                                    {1022, "P99"},
                                                    {1148, "MAX"}}})
    text(x, 497, 14, label, muted, true);
  text(48, 497, 14, "STAGE     /     MILLISECONDS", muted);
  for (unsigned i = 0; i < Count; ++i) {
    const int y = 532 + static_cast<int>(i) * 37;
    if (i % 2 == 0)
      box(38, y - 24, 1124, 35, "#1b2026");
    const auto s = summarize(data, static_cast<Stage>(i));
    const auto color = i == Graphics ? gold : (i == Frame ? accent : white);
    text(48, y, 16, i == Render && !device ? "planner" : stages[i], color);
    text(520, y, 16, std::to_string(s.count), color, true);
    if (!s.count) {
      text(1148, y, 15, "unavailable", muted, true);
      continue;
    }
    box(186, y - 11,
        221 * std::clamp(s.mean / std::max(.000001, frames.mean), 0., 1.), 9,
        i == Graphics ? gold : accent);
    int x = 644;
    for (const double v : {s.mean, s.median, s.p95, s.p99, s.maximum}) {
      text(x, y, 16, decimal(v, 3), color, true);
      x += 126;
    }
  }
  text(48, 842, 15,
       "Elapsed " + decimal(wall_ms) + " ms     •     Final drain " +
           decimal(drain_ms) +
           " ms     •     Bars show mean time relative to the mean host frame.",
       muted);
  text(48, 870, 15,
       device ? "Graphics timing overlaps host time. A missing sample does not "
                "imply zero work."
              : "CPU planning includes visibility and sorting. No graphics "
                "device or audio stream was opened.",
       muted);
  out << "</g>\n</svg>\n";
  return out.str();
}

namespace {
std::vector<B::Sample> read_csv(const fs::path &source) {
  if (!fs::is_regular_file(source) || fs::file_size(source) > 64 * 1024 * 1024)
    throw std::invalid_argument("expected a benchmark file up to 64 MiB");
  std::ifstream in(source);
  std::vector<B::Sample> rows;
  std::string line;
  if (!std::getline(in, line) || line != csv_header)
    throw std::invalid_argument("expected native benchmark CSV header");
  while (std::getline(in, line)) {
    auto invalid = [&] {
      throw std::invalid_argument("invalid benchmark row " +
                                  std::to_string(rows.size() + 2) + " in " +
                                  source.string());
    };
    if (line.size() > 2048 || rows.size() >= 100000)
      invalid();
    auto remaining = std::string_view(line);
    auto field = [&](auto &target, bool optional = false, bool final = false) {
      const auto comma = remaining.find(',');
      if ((comma == remaining.npos) != final)
        invalid();
      const auto item = remaining.substr(0, comma);
      if (!final)
        remaining.remove_prefix(comma + 1);
      if (optional && item.empty())
        return;
      const auto *end = item.data() + item.size();
      auto [at, error] = std::from_chars(item.data(), end, target);
      if (error != std::errc{} || at != end)
        invalid();
    };
    B::Sample f;
    std::size_t sample{};
    field(sample);
    field(f.tick);
    field(f.width);
    field(f.height);
    if (sample != rows.size() + 1 || f.width <= 0 || f.height <= 0 ||
        f.tick < 0 || (!rows.empty() && f.tick < rows.back().tick))
      invalid();
    f.ms.fill(-1);
    double sum = 0;
    for (unsigned i = 0; i < B::Count; ++i) {
      const bool optional =
          i == B::Audio || i == B::Present || i == B::Graphics;
      const bool omitted = optional && remaining.starts_with(',');
      field(f.ms[i], optional);
      if (!omitted &&
          (!std::isfinite(f.ms[i]) || f.ms[i] < 0 || f.ms[i] > 86400000))
        invalid();
      if (!omitted && i < B::Frame)
        sum += f.ms[i];
    }
    if (std::abs(sum - f.ms[B::Frame]) > .000005)
      invalid();
    auto &s = f.stats;
    field(f.draws);
    field(s.visible);
    field(s.culled);
    field(s.calls);
    field(s.triangles);
    field(s.mirrors);
    field(s.mirror_triangles);
    field(s.resident_meshes);
    field(s.textures);
    field(s.missing_textures);
    field(f.lights);
    field(f.particles);
    field(f.overlays, false, true);
    rows.push_back(f);
  }
  if (rows.empty() || !in.eof())
    throw std::invalid_argument("missing benchmark data");
  return rows;
}
} // namespace

int Benchmark::compare(const fs::path &baseline, const fs::path &candidate) {
  const auto left = read_csv(baseline), right = read_csv(candidate);
  std::size_t differences = 0;
  auto check = [&](std::size_t sample, std::string_view name, auto a, auto b) {
    if (a == b)
      return;
    if (differences++ < 10)
      std::cout << "sample=" << sample << " field=" << name << " baseline=" << a
                << " candidate=" << b << '\n';
  };
  check(0, "samples", left.size(), right.size());
  for (std::size_t i = 0; i < std::min(left.size(), right.size()); ++i) {
    const auto &a = left[i];
    const auto &b = right[i];
    check(i + 1, "tick", a.tick, b.tick);
    check(i + 1, "width", a.width, b.width);
    check(i + 1, "height", a.height, b.height);
    check(i + 1, "draws", a.draws, b.draws);
    check(i + 1, "visible", a.stats.visible, b.stats.visible);
    check(i + 1, "culled", a.stats.culled, b.stats.culled);
    check(i + 1, "calls", a.stats.calls, b.stats.calls);
    check(i + 1, "triangles", a.stats.triangles, b.stats.triangles);
    check(i + 1, "mirrors", a.stats.mirrors, b.stats.mirrors);
    check(i + 1, "mirror_triangles", a.stats.mirror_triangles,
          b.stats.mirror_triangles);
    check(i + 1, "missing_textures", a.stats.missing_textures,
          b.stats.missing_textures);
    check(i + 1, "lights", a.lights, b.lights);
    check(i + 1, "particles", a.particles, b.particles);
    check(i + 1, "overlays", a.overlays, b.overlays);
  }
  std::cout << "frame_counts=" << (differences ? "different" : "matched")
            << " differences=" << differences
            << " baseline_frames=" << left.size()
            << " candidate_frames=" << right.size() << '\n';
  if (differences)
    return 2;
  for (unsigned i = 0; i < Count; ++i) {
    const auto a = summarize(left, static_cast<Stage>(i));
    const auto b = summarize(right, static_cast<Stage>(i));
    if (!a.count || !b.count)
      continue;
    std::cout << "timing_stage=" << stages[i] << " baseline_count=" << a.count
              << " candidate_count=" << b.count
              << " baseline_p50_ms=" << decimal(a.median, 6)
              << " candidate_p50_ms=" << decimal(b.median, 6)
              << " delta_p50_ms=" << decimal(b.median - a.median, 6)
              << " baseline_p95_ms=" << decimal(a.p95, 6)
              << " candidate_p95_ms=" << decimal(b.p95, 6)
              << " delta_p95_ms=" << decimal(b.p95 - a.p95, 6) << '\n';
  }
  return 0;
}

} // namespace openbus::app
