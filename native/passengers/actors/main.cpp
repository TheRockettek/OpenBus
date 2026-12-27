#include "inspector.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::actors;
constexpr std::string_view usage = R"(Native human pose inspector

omsi-human [--game-dir DIR] [--human FILE] [options]
  --list                        List local Humans/**/*.hum definitions
  --controls                    Print handle numbers, limits and pair IDs
  --audit                       Check both detail levels of installed actors
  --headless                    Evaluate on the CPU and print diagnostics
  --palette                     Include control angles and column-major matrices
  --ratio N                     Screen ratio for LOD selection, 0.0001..10
  --livery N                    Local skin choice, 0 for the base materials
  --activity stay|walk|sit      Generate posture and gait
  --phase N --speed N           Gait phase 0..1 and cycles/s 0..3
  --play                        Advance at the chosen speed
  --right --umbrella            Use right hand for tasks, umbrella in other hand
  --target X Y Z                Actor-local metres, X right, Y up, Z forward
  --reach --look                Reach for target and/or aim gaze
  --room M --seat M             Room and cushion heights, 0..2.5 m
  --set ID DEG                  Set joint, implies full manual blend by default
  --unlink ID --sync ID         Allow or mirror individual L/R adjustments
  --reset                       Original reset for handles 1..29
  --blend N                     Activity at 0, manual angle array at 1
  --load-pose FILE.opose        Read 30 joint angles and local height in metres
  --save-pose FILE.opose        Write final pose to a new file outside the game
  --tab N                       Initial control tab, 0 motion through 4 hands
  --frames N                    Render N frames, fixed 50 Hz, first at given phase
  --size W H --hidden           Desktop resolution and visibility
  --capture FILE.png            Capture last frame, default one frame
  --yaw DEG --pitch DEG         Orbit horizontal and vertical angles
  --clean --no-joints           Hide controls or skeleton overlay
)";
template <class T> T number(std::string_view arg, T lo, T hi) {
  T n{};
  const auto [ptr, status] =
      std::from_chars(arg.data(), arg.data() + arg.size(), n);
  if (status != std::errc{} || ptr != arg.data() + arg.size() ||
      !(n >= lo && n <= hi))
    throw std::invalid_argument("invalid numeric argument " + std::string(arg));
  return n;
}

fs::path default_root() {
  if (const auto *env = std::getenv("OMSI_DIR"); env && *env)
    return env;
  if (const auto *home = std::getenv("HOME"))
    return fs::path(home) / ".local/share/Steam/steamapps/common/OMSI 2";
  throw std::runtime_error("supply --game-dir DIR or OMSI_DIR");
}

Pose load_pose(const fs::path &file) {
  if (key(file.extension().string()) != ".opose" ||
      !fs::is_regular_file(file) || fs::file_size(file) > 4096)
    throw std::invalid_argument("expected a small .opose file");
  std::ifstream in(file, std::ios::binary);
  std::array<char, 4097> text{};
  in.read(text.data(), static_cast<std::streamsize>(text.size()));
  if (in.bad())
    throw std::runtime_error("could not read " + file.string());
  return decode({text.data(), static_cast<std::size_t>(in.gcount())});
}

void check_output(const Content &game, const fs::path &file) {
  const auto canonical = fs::weakly_canonical(fs::absolute(file));
  const auto &root = game.root();
  if (key(file.extension().string()) != ".opose" || fs::exists(file) ||
      fs::is_symlink(file) || !fs::is_directory(canonical.parent_path()) ||
      std::mismatch(root.begin(), root.end(), canonical.begin(),
                    canonical.end())
              .first == root.end())
    throw std::invalid_argument(
        "choose a new .opose file outside the installation");
}

void save_pose(const Content &game, const fs::path &file, const Pose &pose) {
  check_output(game, file);
  const auto text = encode(pose);
  auto *out = std::fopen(file.c_str(), "wbx");
  if (!out)
    throw std::runtime_error("could not create " + file.string());
  const bool written =
      std::fwrite(text.data(), 1, text.size(), out) == text.size();
  if (std::fclose(out) != 0 || !written)
    throw std::runtime_error("incomplete pose write");
}
} // namespace

int main(int argc, char **argv) try {
  Options options;
  Actions actions;
  Links links;
  bool manual = false, play = false, panel = true, joints = true;
  float amount = -1, speed = .5f, yaw = 18, pitch = 6;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    const auto next = [&]() -> std::string_view {
      if (++i >= argc)
        throw std::invalid_argument("missing argument after " +
                                    std::string(arg));
      return argv[i];
    };
    if (arg == "--help" || arg == "-h") {
      std::cout << usage;
      return 0;
    }
    if (arg == "--controls")
      options.controls = true;
    else if (arg == "--game-dir")
      options.root = next();
    else if (arg == "--human")
      options.file = next();
    else if (arg == "--list")
      options.list = true;
    else if (arg == "--audit")
      options.audit = true;
    else if (arg == "--headless")
      options.headless = true;
    else if (arg == "--hidden")
      options.hidden = true;
    else if (arg == "--capture")
      options.capture = next();
    else if (arg == "--save-pose")
      options.save_pose = next();
    else if (arg == "--load-pose") {
      links.capture(load_pose(fs::path(next())));
      manual = true;
    } else if (arg == "--tab")
      options.page = number(next(), 0, 4);
    else if (arg == "--clean")
      panel = false;
    else if (arg == "--no-joints")
      joints = false;
    else if (arg == "--size") {
      options.width = number(next(), 800, 4096);
      options.height = number(next(), 540, 4096);
    } else if (arg == "--yaw")
      yaw = number(next(), -360.f, 360.f);
    else if (arg == "--pitch")
      pitch = number(next(), -65.f, 70.f);
    else if (arg == "--palette")
      options.palette = true;
    else if (arg == "--frames")
      options.frames = number(next(), 1, 18000);
    else if (arg == "--ratio")
      options.ratio = number(next(), .0001f, 10.f);
    else if (arg == "--livery")
      options.livery = number<std::size_t>(next(), 0, 65535);
    else if (arg == "--activity") {
      const auto mode = next();
      if (mode == "stay")
        actions.activity = Activity::Stay;
      else if (mode == "walk")
        actions.activity = Activity::Walk;
      else if (mode == "sit")
        actions.activity = Activity::Sit;
      else
        throw std::invalid_argument("expected stay, walk or sit");
    } else if (arg == "--phase")
      actions.cycle = number(next(), 0.f, 1.f);
    else if (arg == "--speed")
      speed = number(next(), 0.f, 3.f);
    else if (arg == "--play")
      play = true;
    else if (arg == "--right")
      actions.right_handed = true;
    else if (arg == "--umbrella")
      actions.umbrella = true;
    else if (arg == "--reach")
      actions.reach = true;
    else if (arg == "--look")
      actions.look = true;
    else if (arg == "--target")
      actions.target = {number(next(), -1.f, 1.f), number(next(), 0.f, 2.5f),
                        number(next(), 0.f, 1.5f)};
    else if (arg == "--room")
      actions.room = number(next(), 0.f, 2.5f);
    else if (arg == "--seat")
      actions.seat = number(next(), 0.f, 2.5f);
    else if (arg == "--blend")
      amount = number(next(), 0.f, 1.f);
    else if (arg == "--unlink" || arg == "--sync")
      links.sync(number(next(), 1, 32), arg == "--sync");
    else if (arg == "--reset") {
      manual = true;
      links.reset();
    } else if (arg == "--set") {
      const auto id = number(next(), 1, 32);
      if (links.locked(id))
        throw std::invalid_argument(
            "use --unlink ID before setting a synchronized right joint");
      const auto &c = channels()[slot(id)];
      links.set(id, number(next(), c.low, c.high));
      manual = true;
    } else
      throw std::invalid_argument("unknown option " + std::string(arg));
  }
  if (options.controls) {
    std::cout << "TrackBar\tchannel\tminimum\tmaximum\tpartner\tCheckBox\n";
    for (const auto &c : channels())
      std::cout << c.handle << '\t' << c.name << '\t' << c.low << '\t' << c.high
                << '\t' << c.partner << '\t' << c.link << '\n';
    return 0;
  }
  const Content content(options.root.empty() ? default_root() : options.root);
  Inspector view(content);
  if (options.list) {
    for (const auto &file : view.files)
      std::cout << file.lexically_relative(content.root()).string() << '\n';
    return 0;
  }
  if (options.audit)
    return view.audit();
  if (!options.save_pose.empty())
    check_output(content, options.save_pose);
  if (!options.capture.empty() && !options.frames)
    options.frames = 1;
  if (options.hidden && !options.frames)
    throw std::invalid_argument("--hidden needs --frames or --capture");
  view.actions = actions;
  view.links = links;
  view.manual = amount >= 0 ? amount : manual ? 1.f : 0.f;
  view.speed = speed;
  view.running = play;
  view.yaw = yaw;
  view.pitch = pitch;
  view.show_panel = panel;
  view.show_joints = joints;
  if (options.file.empty()) {
    const auto candidate = content.find("Humans/aXYZ/man01.hum");
    options.file = candidate.empty() ? view.files.front() : candidate;
  }
  view.load(options.file, options.ratio, options.livery);
#ifdef OMSI_ACTOR_DESKTOP
  if (!options.headless)
    desktop(view, options);
  else
#endif
  {
    if (!options.capture.empty() || options.hidden)
      throw std::invalid_argument(
          "image capture requires a desktop build without --headless");
    for (int i = 1; i < options.frames; ++i)
      view.tick(.02f);
  }
  if (!options.save_pose.empty())
    save_pose(content, options.save_pose, view.pose);
  view.report(options.palette);
  return 0;
} catch (const std::exception &e) {
  std::cerr << "Human inspector failed: " << e.what() << '\n';
  return 1;
}
