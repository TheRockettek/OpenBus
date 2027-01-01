#include "driver_cards.hpp"
#include "assets/detail.hpp"
#include "user_files.hpp"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace openbus::app {
namespace {
constexpr std::string_view header = "OMSI_NATIVE_DRIVER 2",
                           legacy = "OMSI_NATIVE_DRIVER 1";
bool card_header(std::string_view line) {
  return line == header || line == legacy;
}
constexpr int side = 128;
constexpr std::size_t payload = side * side * 4;
fs::path directory(const Content &content, bool create) {
  const auto folder = user_folder(content, false, create) / "drivers";
  if (fs::is_symlink(folder))
    throw std::runtime_error("driver directory cannot be a symbolic link");
  if (create)
    fs::create_directory(folder);
  return folder;
}
void require(bool ok, const char *message = "invalid native driver card") {
  if (!ok)
    throw std::invalid_argument(message);
}
void check_file(const fs::path &file) {
  require(!fs::is_symlink(file) && fs::is_regular_file(file) &&
              fs::hard_link_count(file) == 1,
          "choose a regular unlinked driver file");
}
void print_fields(const DriverCard &card) {
  std::cout << "card_id=" << card.id << " name=" << std::quoted(card.name)
            << " revision=" << card.revision
            << " marker=" << (card.marker.empty() ? "none" : card.marker)
            << " birthday=" << (card.birthday.empty() ? "none" : card.birthday)
            << " archived=" << card.archived << " hired=" << card.hired
            << " portrait=" << bool(card.portrait) << '\n';
}
} // namespace

DriverCard DriverCard::create(std::string display,
                              std::chrono::year_month_day date) {
  DriverCard result;
  result.name = std::move(display);
  result.id = driver::new_id();
  result.hired = date_string(date);
  result.birthday = date_string(std::chrono::year_month_day{
      std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now())});
  return result;
}

void DriverCard::validate() const {
  require(driver::valid_id(id), "invalid driver identifier");
  driver::validate_name(name);
  require(name.front() != ' ' && name.back() != ' ' && !driver::valid_id(name),
          "use a display name without outer spaces or an ID");
  for (const auto c : from_utf8(name))
    require(!(c >= 127 && c < 160) && !(c >= 0x2028 && c <= 0x202e) &&
                !(c >= 0x2066 && c <= 0x2069),
            "control character in driver name");
  require(marker.empty() || marker == "M" || marker == "F",
          "driver marker must be M, F or none");
  (void)parse_date(hired);
  if (!birthday.empty())
    (void)parse_date(birthday);
  if (portrait)
    require(portrait->width == side && portrait->height == side &&
                portrait->rgba.size() == payload,
            "invalid driver portrait dimensions");
}

DriverCard DriverCard::load(const fs::path &path, bool with_portrait) {
  check_file(path);
  const auto bytes = fs::file_size(path);
  require(bytes <= payload + 2048);
  std::ifstream in(path, std::ios::binary);
  std::string line;
  require(bool(std::getline(in, line)) && card_header(line),
          "unrecognized driver card format");
  const bool old = line == legacy;
  require(bool(std::getline(in, line)) && line.size() <= 2048);
  std::istringstream data(line);
  DriverCard c;
  int picture = 0;
  require(bool(data >> c.id >> c.revision >> std::quoted(c.name) >>
               std::quoted(c.marker) >> std::quoted(c.birthday) >> c.hired >>
               picture));
  if (!old)
    require(bool(data >> c.archived));
  data >> std::ws;
  require(data.eof() && path.filename() == c.id + ".omd" && c.revision &&
          c.revision < 1000000000);
  require(picture == 0 || picture == 1);
  const auto expected =
      header.size() + line.size() + 2 + (picture ? payload : 0);
  require(bytes == expected, "driver card byte count differs from header");
  c.portrait_pending = picture && !with_portrait;
  if (picture && with_portrait) {
    auto image = std::make_shared<Image>();
    image->width = image->height = side;
    image->rgba.resize(payload);
    require(bool(in.read(reinterpret_cast<char *>(image->rgba.data()),
                         static_cast<std::streamsize>(payload))));
    c.portrait = std::move(image);
  }
  c.validate();
  return c;
}

std::vector<DriverCard> DriverCard::list(const Content &content) {
  std::vector<DriverCard> cards;
  const auto folder = directory(content, false);
  if (!fs::exists(folder))
    return cards;
  for (const auto &entry : fs::directory_iterator(folder)) {
    const auto &file = entry.path();
    if (file.extension() != ".omd" || !driver::valid_id(file.stem().string()))
      continue;
    try {
      cards.push_back(load(file, false));
    } catch (const std::exception &e) {
      std::cerr << "Skipping invalid driver card " << file.filename() << ". "
                << e.what() << '\n';
    }
  }
  std::sort(cards.begin(), cards.end(), [](const auto &a, const auto &b) {
    return std::tie(a.name, a.id) < std::tie(b.name, b.id);
  });
  return cards;
}

DriverCard DriverCard::find(const Content &content, std::string_view selector) {
  std::string id;
  if (driver::valid_id(selector))
    id = selector;
  else
    for (const auto &c : list(content))
      if (c.name == selector) {
        require(id.empty(),
                "ambiguous driver name, choose the ID from --list-cards");
        id = c.id;
      }
  require(!id.empty(), "driver not found, see --list-cards");
  return load(directory(content, false) / (id + ".omd"));
}

void DriverCard::image(const fs::path &path) {
  if (path == "none") {
    portrait.reset();
    portrait_pending = false;
    return;
  }
  require(fs::is_regular_file(path) && fs::file_size(path) <= 16 * 1024 * 1024,
          "expected an image up to 16 MiB");
  const auto source = assets::detail::read_image(path);
  const auto size = std::min(source.width, source.height);
  require(size > 0 && source.rgba.size() ==
                          static_cast<std::size_t>(source.width) *
                              static_cast<std::size_t>(source.height) * 4,
          "invalid portrait");
  auto image = std::make_shared<Image>();
  image->width = image->height = side;
  image->rgba.resize(payload);
  for (int y = 0; y < side; ++y)
    for (int x = 0; x < side; ++x) {
      const int u = (source.width - size) / 2 + (2 * x + 1) * size / (2 * side);
      const int v =
          (source.height - size) / 2 + (2 * y + 1) * size / (2 * side);
      const auto pixel =
          static_cast<std::size_t>(v) * static_cast<std::size_t>(source.width) +
          static_cast<std::size_t>(u);
      std::copy_n(source.rgba.data() + 4 * pixel, 4,
                  image->rgba.data() + 4 * (y * side + x));
    }
  portrait = std::move(image);
  portrait_pending = false;
}

void DriverCard::save(const Content &content) {
  validate();
  require(!portrait_pending,
          "reopen the card to load its portrait before saving");
  const auto path = directory(content, true) / (id + ".omd");
  FolderLock lock(path);
  verify_output(content, path);
  if (revision) {
    require(load(path, false).revision == revision,
            "card changed, reopen before editing");
    require(revision < 999999999, "card revision limit reached");
  } else
    require(!fs::exists(path), "card ID already exists");
  for (const auto &other : list(content))
    require(other.id == id || other.name != name,
            "driver name is already in use");
  std::ostringstream out;
  out << header << '\n'
      << id << ' ' << revision + 1 << ' ' << std::quoted(name) << ' '
      << std::quoted(marker) << ' ' << std::quoted(birthday) << ' ' << hired
      << ' ' << bool(portrait) << ' ' << archived << '\n';
  if (portrait)
    out.write(reinterpret_cast<const char *>(portrait->rgba.data()),
              static_cast<std::streamsize>(payload));
  write_user_file(content, path, out.view(), card_header);
  ++revision;
}

fs::path DriverCard::logbook(const Content &content) const {
  require(driver::valid_id(id));
  return directory(content, false) / (id + ".logbook");
}

void DriverCard::select(const Content &content, Options &o) const {
  validate();
  require(!archived, "restore this archived card before selecting it");
  require(!portrait_pending,
          "reopen the card to load its portrait before selecting");
  auto file = logbook(content);
  verify_output(content, file);
  o.card = std::make_shared<DriverCard>(*this);
  o.driver = identity();
  o.logbook = std::move(file);
}

static bool selection_header(std::string_view line) {
  return line == "OPENBUS_DRIVER 1";
}

void remember_driver(const Content &content, const Options &o) {
  const auto path = directory(content, true) / "selected.txt";
  FolderLock lock(path);
  write_user_file(content, path,
                  "OPENBUS_DRIVER 1\n" +
                      (o.card ? o.card->identity() : o.driver) + "\n",
                  selection_header);
}

static void restore_driver(Options &o) {
  try {
    const Content content(o.root.empty() ? discover_game() : o.root);
    const auto file = directory(content, false) / "selected.txt";
    if (!fs::is_regular_file(file) || fs::is_symlink(file) ||
        fs::file_size(file) > 1024)
      return;
    std::ifstream input(file);
    std::string header_line, id;
    if (!std::getline(input, header_line) || !selection_header(header_line) ||
        !std::getline(input, id) || id.empty())
      return;
    if (id.starts_with("card-") && driver::valid_id(id.substr(5)))
      DriverCard::find(content, id.substr(5)).select(content, o);
    else if (platform::path(id).filename() == platform::path(id)) {
      driver::Original::load(content, platform::path(id));
      o.driver = id;
    }
  } catch (const std::exception &e) {
    std::cerr << "Previous driver unavailable: " << e.what() << '\n';
  }
}

bool resolve_cards(Options &o) {
  auto &request = o.cards;
  if (request.use.empty() && request.create.empty() && request.edit.empty() &&
      !request.list) {
    if (o.menu && !o.frames && o.resume.empty() && o.driver.empty() &&
        !o.card && o.logbook.empty())
      restore_driver(o);
    return false;
  }
  const Content content(o.root.empty() ? discover_game() : o.root);
  if (request.list) {
    std::cout << "id\tname\trevision\tarchived\n";
    for (const auto &card : DriverCard::list(content))
      std::cout << card.id << '\t' << card.name << '\t' << card.revision << '\t'
                << card.archived << '\n';
    return true;
  }
  if (!request.use.empty()) {
    auto card = DriverCard::find(content, request.use);
    const auto explicit_book = o.logbook;
    card.select(content, o);
    if (!explicit_book.empty())
      o.logbook = explicit_book;
    if (o.inspect_driver)
      print_fields(card);
    request = {};
    return false;
  }
  auto card = request.create.empty()
                  ? DriverCard::find(content, request.edit)
                  : DriverCard::create(request.create, o.date);
  if (!request.name.empty())
    card.name = request.name;
  if (request.archived)
    card.archived = *request.archived;
  if (!request.birthday.empty())
    card.birthday = request.birthday == "none" ? "" : request.birthday;
  if (!request.gender.empty())
    card.marker = request.gender == "none" ? "" : request.gender;
  if (!request.portrait.empty())
    card.image(request.portrait);
  card.save(content);
  print_fields(card);
  return true;
}
} // namespace openbus::app
