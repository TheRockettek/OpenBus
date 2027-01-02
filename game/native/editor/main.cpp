#include "controller.hpp"
#include "platform/platform.hpp"
#include <iomanip>

#include "app/options.hpp"

#include <charconv>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace openbus::editor {
namespace {
std::string_view help() {
  return R"(Native map editor
Usage: omsi-editor [--game-dir DIR] [--map NAME] [--new FILE | --project FILE]
                   [--headless] [--batch FILE] [--command TEXT] [--save]

  --game-dir DIR     Installed content directory, otherwise OPENBUS_DIR or Steam
  --map NAME         Installed map name, defaults to Grundorf for a new session
  --new FILE         New external project. Existing destinations are refused
  --project FILE     Open an .obmap or legacy .omproject with installed dependencies
  --bake DIR         Export a new OMSI map directory outside installed content
  --headless         Run commands without opening the desktop
  --batch FILE       Read one command per line, or - for standard input
  --command TEXT     Apply a single command. Options run in argument order
  --spawn INDEX      Equivalent to --command 'spawn INDEX'
  --save             Save after successful commands. Implicit with --new --headless
  --browse FILTER    Open the desktop scenery browser with a search applied
  --lane-editor      Start in the interactive motor lane editor
  --report COMMAND   Open a desktop map survey, such as 'validate map'
  --size WxH         Desktop window size in pixels
  --frames N         Stop after presenting N frames
  --capture FILE     Save a PNG of the final frame in an external location
  --hidden           Create a hidden SDL window
  --no-ui            Omit the desktop overlay
  --help             Print options and commands

)";
}
int integer(std::string_view text, int lo, int hi) {
  int result{};
  const auto [end, ec] =
      std::from_chars(text.data(), text.data() + text.size(), result);
  if (ec != std::errc{} || end != text.data() + text.size() || result < lo ||
      result > hi)
    throw std::runtime_error("invalid numeric option " + std::string(text));
  return result;
}
} // namespace

int run(int argc, char **argv) {
  fs::path root, file, create, bake;
  std::string map;
  bool headless = false, save = false;
  std::vector<std::pair<bool, std::string>> actions;
  DesktopOptions options;
  for (int i = 1; i < argc; ++i) {
    const std::string arg(argv[i]);
    auto value = [&]() -> std::string {
      if (++i == argc || !argv[i][0])
        throw std::runtime_error("missing value for " + arg);
      return argv[i];
    };
    if (arg == "--help" || arg == "-h") {
      std::cout << help() << commands();
      return 0;
    }
    if (arg == "--game-dir")
      root = platform::path(value());
    else if (arg == "--map")
      map = value();
    else if (arg == "--project")
      file = platform::path(value());
    else if (arg == "--bake")
      bake = platform::path(value());
    else if (arg == "--new")
      create = platform::path(value());
    else if (arg == "--headless")
      headless = true;
    else if (arg == "--save")
      save = true;
    else if (arg == "--batch")
      actions.emplace_back(true, value());
    else if (arg == "--command")
      actions.emplace_back(false, value());
    else if (arg == "--spawn")
      actions.emplace_back(false, "spawn " + value());
    else if (arg == "--capture")
      options.capture = platform::path(value());
    else if (arg == "--hidden")
      options.hidden = true;
    else if (arg == "--lane-editor")
      options.lane_editor = true;
    else if (arg == "--browse")
      options.browse = value();
    else if (arg == "--report")
      options.report = value();
    else if (arg == "--no-ui")
      options.ui = false;
    else if (arg == "--frames")
      options.frames = integer(value(), 1, 1000000);
    else if (arg == "--size") {
      const auto size = value();
      const auto split = size.find_first_of("xX");
      if (split == size.npos)
        throw std::runtime_error("use --size WIDTHxHEIGHT");
      options.width = integer(size.substr(0, split), 640, 8192);
      options.height = integer(size.substr(split + 1), 400, 8192);
    } else
      throw std::runtime_error("unknown option " + arg);
  }
  if (!file.empty() && !create.empty())
    throw std::runtime_error("choose --project or --new");
  if (options.lane_editor &&
      (headless || !options.ui || !options.browse.empty() ||
       !options.report.empty()))
    throw std::runtime_error("--lane-editor requires a desktop viewport");
  if (headless && (!options.browse.empty() || !options.report.empty()))
    throw std::runtime_error("--browse and --report need the desktop");
  if (!options.report.empty() && (!options.browse.empty() || !options.ui))
    throw std::runtime_error("--report requires the normal desktop overlay");
  if (headless &&
      (!options.capture.empty() || options.hidden || options.frames))
    throw std::runtime_error(
        "capture, hidden and frame limits need the desktop");
  if ((!options.capture.empty() || options.hidden) && !options.frames)
    options.frames = 1;
#ifndef OPENBUS_EDITOR_DESKTOP
  if (!headless)
    throw std::runtime_error("this build needs --headless, enable "
                             "OPENBUS_BUILD_DESKTOP for the SDL editor");
#endif
  const Content content(root.empty() ? app::discover_game() : root);
  options.save_path = file.empty() ? create : file;
  if (save && options.save_path.empty())
    throw std::runtime_error("--save needs --project or --new");
  if (!create.empty()) {
    app::verify_output(content, create);
    if (fs::exists(create))
      throw std::runtime_error("new project destination already exists");
  }
  if (!options.capture.empty()) {
    app::verify_output(content, options.capture);
    if (key(platform::utf8(options.capture.extension())) != ".png")
      throw std::runtime_error("capture needs a .png extension");
    if (!options.save_path.empty() &&
        fs::weakly_canonical(fs::absolute(options.capture)) ==
            fs::weakly_canonical(fs::absolute(options.save_path)))
      throw std::runtime_error("use separate files for project and capture");
    if (fs::exists(options.capture)) {
      std::ifstream existing(options.capture, std::ios::binary);
      char magic[8]{};
      if (!existing.read(magic, 8) ||
          std::string_view(magic, 8) != "\x89PNG\r\n\x1a\n")
        throw std::runtime_error("refusing to replace a non-PNG file");
    }
  }
  fs::path folder;
  if (file.empty() || !map.empty())
    folder = app::map_folder(content, map.empty() ? "Grundorf" : map);
  Workspace work(content, folder, file);
  Controller controller(work);
  for (const auto &[batch, action] : actions) {
    if (!batch)
      controller.execute(action, std::cout);
    else if (action == "-")
      controller.batch(std::cin, std::cout);
    else {
      std::ifstream input(platform::path(action), std::ios::binary);
      if (!input)
        throw std::runtime_error("cannot open batch " + action);
      controller.batch(input, std::cout);
    }
  }
  if (save || (headless && !create.empty())) {
    work.save(options.save_path);
    std::cout << "saved=" << std::quoted(platform::utf8(options.save_path))
              << '\n';
  }
  if (!bake.empty()) {
    work.bake(bake);
    std::cout << "baked=" << platform::utf8(bake) << "\n";
  }
  controller.status(std::cout);
  if (headless) {
    if (work.dirty())
      std::cout << "preview only, no journal written\n";
    return 0;
  }
#ifdef OPENBUS_EDITOR_DESKTOP
  return desktop(controller, options);
#else
  return 1;
#endif
}
} // namespace openbus::editor

int main(int argc, char **argv) try {
  openbus::platform::Arguments arguments(argc, argv);
  return openbus::editor::run(argc, argv);
} catch (const std::exception &e) {
  std::cerr << "omsi-editor: " << e.what() << '\n';
  return 1;
}
