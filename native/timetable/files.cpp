#include "files.hpp"

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <unistd.h>

namespace openbus::timetable {
namespace detail {
namespace {
constexpr std::size_t max_files = 4096, max_file_bytes = 4 * 1024 * 1024,
                      max_bytes = 32 * 1024 * 1024;
constexpr std::string_view magic = "OMSI_NATIVE_TIMETABLE 1";

void require(bool ok, std::string message) {
  if (!ok)
    throw std::runtime_error(std::move(message));
}

void outside(const Content &content, const fs::path &path) {
  const auto &root = content.root();
  require(
      std::mismatch(root.begin(), root.end(), path.begin(), path.end()).first !=
          root.end(),
      "timetable project files must be outside the content installation");
}

fs::path external(const Content &content, const fs::path &file) {
  require(!file.empty() && !file.filename().empty() && file.filename() != "." &&
              file.filename() != ".." && !fs::is_symlink(file),
          "expected a regular external filename");
  const auto parent = fs::canonical(fs::absolute(file).parent_path());
  outside(content, parent);
  for (const auto &part : parent)
    require(!key(part.string()).ends_with(".omt.data"),
            "cannot write inside a timetable project");
  return parent / file.filename();
}

fs::path sidecar(const Content &content, const fs::path &manifest,
                 const std::string &id) {
  const auto file = external(content, manifest);
  const auto folder = file.parent_path() / (file.filename().string() + ".data");
  const auto path = folder / id / "TTData";
  for (const auto &part : {folder, folder / id, path}) {
    require(!fs::is_symlink(part) &&
                (!fs::exists(part) || fs::is_directory(part)),
            "invalid timetable project directory " + part.string());
  }
  return path;
}

std::string header(const Manifest &data) {
  require(!data.map.empty() && data.map.size() <= 1024 && data.map != "." &&
              data.map != ".." &&
              data.map.find_first_of("/\\:\r\n") == data.map.npos &&
              data.map.find('\0') == data.map.npos,
          "invalid timetable project map");
  (void)from_utf8(data.map);
  std::ostringstream out;
  out << magic << "\nmap " << std::quoted(data.map) << "\nchrono ";
  if (data.date) {
    const auto date = *data.date;
    require(date.ok() && int(date.year()) >= 1000 && int(date.year()) <= 9999,
            "invalid timetable project date");
    out << static_cast<int>(date.year()) * 10000 +
               static_cast<int>(unsigned(date.month()) * 100 +
                                unsigned(date.day()));
  } else
    out << "base";
  out << '\n';
  return out.str();
}

void check_files(const Files &files) {
  require(!files.empty() && files.size() <= max_files,
          "timetable project file count outside 1..4096");
  std::set<std::string> names;
  std::size_t total = 0;
  for (const auto &[filename, bytes] : files) {
    const auto name = key(filename);
    require(name.size() > 4 && name.size() <= 220 && name.front() != '.' &&
                name.find_first_of("/\\:\r\n\t") == name.npos &&
                name.find('\0') == name.npos &&
                (name.ends_with(".ttl") || name.ends_with(".ttp") ||
                 name.ends_with(".ttr") || name == "ailists.cfg") &&
                names.insert(name).second,
            "unsupported or duplicate timetable filename " + filename);
    require(!bytes.empty() && bytes.size() <= max_file_bytes &&
                (total += bytes.size()) <= max_bytes,
            "timetable project exceeds file size limits");
    require(bytes.find('\0') == bytes.npos,
            "unexpected binary data in timetable project");
    (void)from_utf8(filename);
    (void)from_utf8(bytes);
  }
}

std::string binary(const fs::path &file, std::uintmax_t limit) {
  require(!fs::is_symlink(file) && fs::is_regular_file(file),
          "invalid timetable project file " + file.string());
  const auto size = fs::file_size(file);
  require(size <= limit, "oversized timetable project file " + file.string());
  std::ifstream input(file, std::ios::binary);
  std::string bytes(static_cast<std::size_t>(size), '\0');
  require(
      input.read(bytes.data(), static_cast<std::streamsize>(bytes.size())) &&
          input.peek() == std::char_traits<char>::eof(),
      "incomplete timetable project file " + file.string());
  return bytes;
}

} // namespace

fs::path folder(const Content &content, const fs::path &map) {
  auto path = content.require(map);
  if (!fs::is_directory(path))
    path = path.parent_path();
  return path;
}

Manifest read_manifest(const Content &content, const fs::path &path) {
  require(key(path.extension().string()) == ".omt",
          "timetable project requires an .omt filename");
  const auto bytes = binary(external(content, path), 4096);
  std::istringstream in(bytes);
  Manifest result;
  std::string title, map, chrono, date, revision;
  std::getline(in, title);
  in >> map >> std::quoted(result.map) >> chrono >> date >> revision >>
      result.revision;
  require(in && title == magic && map == "map" && chrono == "chrono" &&
              revision == "revision" && !result.map.empty() &&
              result.map.find_first_of("/\\:\r\n") == result.map.npos &&
              result.map != "." && result.map != ".." &&
              result.map.find('\0') == result.map.npos &&
              result.revision.size() == 16 &&
              result.revision.find_first_not_of("0123456789abcdef") ==
                  result.revision.npos,
          "invalid timetable project manifest");
  if (date != "base") {
    require(date.size() == 8 &&
                date.find_first_not_of("0123456789") == date.npos,
            "expected timetable date YYYYMMDD or base");
    const auto value = static_cast<unsigned>(std::stoul(date));
    result.date = Date{std::chrono::year{static_cast<int>(value / 10000)},
                       std::chrono::month{value / 100 % 100},
                       std::chrono::day{value % 100}};
    require(result.date->ok(), "invalid timetable project date");
  }
  require(bytes == header(result) + "revision " + result.revision + "\n",
          "unexpected timetable project fields");
  return result;
}

std::string revision(const Manifest &manifest, const Files &files) {
  // FNV-1a over length-delimited UTF-8 fields. No installation paths or
  // local timestamps. This identifies replay inputs, it is not a signature.
  check_files(files);
  std::uint64_t state = 14695981039346656037ULL;
  const auto append = [&](std::string_view field) {
    for (unsigned n = 0; n < 8; ++n)
      state = (state ^
               ((static_cast<std::uint64_t>(field.size()) >> (8 * n)) & 255)) *
              1099511628211ULL;
    for (char c : field)
      state = (state ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
  };
  append(header(manifest));
  for (const auto &[name, data] : files) {
    append(name);
    append(data);
  }
  std::ostringstream out;
  out << std::setfill('0') << std::hex << std::setw(16) << state;
  return out.str();
}

std::vector<fs::path> verify_files(const Content &content, const fs::path &path,
                                   const Manifest &manifest) {
  const auto dir = sidecar(content, path, manifest.revision);
  Files files;
  std::size_t remaining = max_bytes;
  for (const auto &entry : fs::directory_iterator(dir)) {
    require(files.size() < max_files, "too many timetable project files");
    auto bytes = binary(entry.path(), std::min(remaining, max_file_bytes));
    remaining -= bytes.size();
    files.emplace(entry.path().filename().string(), std::move(bytes));
  }
  require(revision(manifest, files) == manifest.revision,
          "timetable project revision differs from its files");
  std::vector<fs::path> paths;
  for (const auto &item : files)
    paths.push_back(dir / item.first);
  return paths;
}

namespace {

void commit(const fs::path &source, const fs::path &target,
            bool replacing = false) {
  const int status = replacing ? ::rename(source.c_str(), target.c_str())
                               : ::renameat2(AT_FDCWD, source.c_str(), AT_FDCWD,
                                             target.c_str(), RENAME_NOREPLACE);
  if (status < 0)
    throw std::system_error(errno, std::generic_category(),
                            "publishing " + target.string());
}

// Stage beside the destination. New diagrams and exports never overwrite
// an existing file. Only a validated manifest may be atomically replaced.
void put(const fs::path &file, std::string_view bytes, bool replacing = false) {
  auto path = (file.parent_path() / ".omsi-tt.XXXXXX").string();
  int fd = ::mkstemp(path.data());
  if (fd < 0)
    throw std::system_error(errno, std::generic_category(),
                            "creating timetable file");
  try {
    while (!bytes.empty()) {
      const auto count = ::write(fd, bytes.data(), bytes.size());
      if (count < 0 && errno == EINTR)
        continue;
      if (count <= 0)
        throw std::system_error(errno, std::generic_category(),
                                "writing timetable file");
      bytes.remove_prefix(static_cast<std::size_t>(count));
    }
    if (::fsync(fd) < 0)
      throw std::system_error(errno, std::generic_category(),
                              "flushing timetable file");
    const auto status = ::close(fd);
    fd = -1;
    if (status < 0)
      throw std::system_error(errno, std::generic_category(),
                              "closing timetable file");
    commit(path, file, replacing);
  } catch (...) {
    if (fd >= 0)
      ::close(fd);
    ::unlink(path.c_str());
    throw;
  }
}

void publish(const fs::path &dir, const Files &files) {
  auto staging = (dir.parent_path() / ".omsi-tt.XXXXXX").string();
  if (!::mkdtemp(staging.data()))
    throw std::system_error(errno, std::generic_category(),
                            "staging timetable");
  try {
    for (const auto &[name, data] : files)
      put(fs::path(staging) / name, data);
    commit(staging, dir);
  } catch (...) {
    std::error_code ec;
    fs::remove_all(staging, ec);
    throw;
  }
}

} // namespace

void write_project(const Content &content, const fs::path &path, Manifest meta,
                   const Files &files) {
  require(key(path.extension().string()) == ".omt",
          "timetable project requires an .omt filename");
  const auto file = external(content, path);
  meta.revision = revision(meta, files);
  const bool existing = fs::exists(file);
  if (existing) {
    const auto prior = read_manifest(content, file);
    require(prior.map == meta.map && prior.date == meta.date,
            "cannot replace a project for a different map or Chrono date");
    (void)verify_files(content, file, prior);
    if (prior.revision == meta.revision)
      return;
  }
  const auto destination = sidecar(content, file, meta.revision);
  if (!fs::exists(destination)) {
    fs::create_directories(destination.parent_path());
    require(sidecar(content, file, meta.revision) == destination,
            "project path changed while saving");
    publish(destination, files);
  }
  (void)verify_files(content, file, meta);
  put(file, header(meta) + "revision " + meta.revision + "\n", existing);
}

void write_data(const Content &content, const fs::path &destination,
                const Files &files) {
  check_files(files);
  const auto folder = external(content, destination);
  require(!key(folder.filename().string()).ends_with(".omt.data"),
          "reserved timetable project directory");
  publish(folder, files);
}

void write_file(const Content &content, const fs::path &file,
                std::string_view bytes) {
  require(key(file.extension().string()) == ".svg",
          "space-time diagrams use .svg");
  put(external(content, file), bytes);
}

void write_capture(const Content &content, const fs::path &file,
                   std::string_view bytes) {
  require(key(file.extension().string()) == ".png",
          "workbench captures use .png");
  put(external(content, file), bytes);
}

} // namespace detail

Descriptor descriptor(const Content &content, const fs::path &project) {
  return detail::read_manifest(content, project);
}

View Project::view(const Content &content, const fs::path &map,
                   std::optional<Date> date, const fs::path &file) {
  const auto folder = detail::folder(content, map);
  auto base = TimetableData::load(folder, date);
  if (file.empty())
    return std::make_shared<TimetableData>(std::move(base));
  const auto manifest = detail::read_manifest(content, file);
  if (key(manifest.map) != key(folder.filename().string()))
    throw std::invalid_argument(
        "selected map differs from the timetable project");
  if (date != manifest.date)
    throw std::invalid_argument(
        "selected Chrono date differs from the timetable project");
  const auto files = detail::verify_files(content, file, manifest);
  Project project(content, std::make_shared<TimetableData>(base), date);
  project.read_overlay(files);
  for (const auto &issue : project.validate())
    if (issue.error)
      throw std::invalid_argument(issue.source + " – " + issue.message);
  auto result =
      std::make_shared<TimetableData>(base.overlay(files, manifest.revision));
  if (!project.ai.groups.empty())
    result->ai = std::make_shared<AiList>(std::move(project.ai));
  return result;
}

View load(const Content &content, const fs::path &map, std::optional<Date> date,
          const fs::path &project) {
  return Project::view(content, map, date, project);
}
} // namespace openbus::timetable
