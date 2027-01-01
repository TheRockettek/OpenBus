#include "course.hpp"
#include "omsi.hpp"

#include <algorithm>
#include <charconv>
#include <map>
#include <stdexcept>

namespace openbus::tutorial {
namespace {
namespace fs = std::filesystem;
constexpr std::size_t max_page = 128 * 1024, max_course = 8 * 1024 * 1024,
                      max_count = 2048;
constexpr const char *scenarios[]{"STRG.osn", "FAST.osn", "LIN.osn",
                                  "SPEZ.osn"};

std::string entity(std::string_view name) {
  static const std::map<std::string_view, const char *> names{
      {"quot", "\""},  {"amp", "&"},  {"apos", "'"},  {"lt", "<"},
      {"gt", ">"},     {"nbsp", " "}, {"deg", "°"},   {"szlig", "ß"},
      {"auml", "ä"},   {"Auml", "Ä"}, {"ouml", "ö"},  {"Ouml", "Ö"},
      {"uuml", "ü"},   {"Uuml", "Ü"}, {"ndash", "–"}, {"mdash", "—"},
      {"hellip", "…"}, {"euro", "€"}, {"bull", "•"}};
  if (auto i = names.find(name); i != names.end())
    return i->second;
  if (name.starts_with('#')) {
    auto digits = name.substr(1);
    const bool hex = digits.starts_with('x') || digits.starts_with('X');
    if (hex)
      digits.remove_prefix(1);
    unsigned value = 0;
    const auto *end = digits.data() + digits.size();
    const auto [p, ec] =
        std::from_chars(digits.data(), end, value, hex ? 16 : 10);
    if (ec == std::errc{} && p == end) {
      if (value == 8203)
        return {}; // optional word break
      if (value < 32 || value == 160)
        return " ";
      if (value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
        return "�";
      if (value <= 0xffff)
        return to_utf8(Text(1, static_cast<char16_t>(value)));
      value -= 0x10000;
      return to_utf8(Text{static_cast<char16_t>(0xd800 + (value >> 10)),
                          static_cast<char16_t>(0xdc00 + (value & 1023))});
    }
  }
  return "&" + std::string(name) + ";";
}

bool regular_local(const fs::path &f, const fs::path &parent) {
  return !f.empty() && f.parent_path() == parent && fs::is_regular_file(f);
}
fs::path child(const Content &content, const fs::path &parent,
               const fs::path &name) {
  if (parent.empty() || name != name.filename())
    return {};
  auto file = content.find(parent, name);
  if (regular_local(file, parent))
    return file;
  return {};
}
fs::path section(const Content &content, unsigned number) {
  auto root = content.find("Tutorials");
  if (root.empty())
    return {};
  auto folder = content.find(root, std::to_string(number));
  if (folder.empty() || folder.parent_path() != root ||
      !fs::is_directory(folder))
    return {};
  return folder;
}
fs::path language_folder(const Content &content, const fs::path &root,
                         const std::string &lang) {
  auto folder = content.find(root, lang);
  if (folder.empty() || folder.parent_path() != root ||
      !fs::is_directory(folder))
    return {};
  return folder;
}

Page read_page(const fs::path &file, std::size_t &budget) {
  const auto n = fs::file_size(file);
  if (n > max_page || n > budget)
    throw std::invalid_argument("tutorial text limit exceeded");
  budget -= static_cast<std::size_t>(n);
  auto page = read_body(read_text(file));
  if (page.title.empty() && page.paragraphs.empty())
    throw std::invalid_argument("empty tutorial page " +
                                file.filename().string());
  return page;
}
} // namespace

Page read_body(std::string_view html) {
  if (html.size() > 4 * max_page)
    throw std::invalid_argument("tutorial page too long");
  // Only recognize paragraph structure. There is no HTML evaluator,
  // style engine, file inclusion, hyperlink handling or network access.
  Page page;
  std::string word, skip;
  bool title = false, space = false;
  auto flush = [&] {
    if (!word.empty() && word != "•") {
      if (title && page.title.empty())
        page.title = std::move(word);
      else
        page.paragraphs.push_back(std::move(word));
    }
    word.clear();
    space = false;
  };
  auto emit = [&](std::string_view plain) {
    for (const char raw : plain) {
      const auto ch = static_cast<unsigned char>(raw);
      if (ch <= 32 || ch == 127) {
        space = true;
        continue;
      }
      if (space && !word.empty())
        word += ' ';
      space = false;
      word += static_cast<char>(ch);
    }
  };
  for (std::size_t i = 0; i < html.size();) {
    if (html.substr(i, 4) == "<!--") {
      auto end = html.find("-->", i + 4);
      if (end == html.npos)
        break;
      i = end + 3;
    } else if (html[i] == '<') {
      auto end = html.find('>', i + 1);
      if (end == html.npos)
        break;
      auto tag = html.substr(i + 1, end - i - 1);
      i = end + 1;
      bool closing = tag.starts_with('/');
      if (closing)
        tag.remove_prefix(1);
      auto first = tag.substr(0, tag.find_first_of(" \r\t\n/"));
      const auto name = key(std::string(first));
      if (!skip.empty()) {
        if (closing && name == skip)
          skip.clear();
        continue;
      }
      if (!closing && (name == "head" || name == "style" || name == "script" ||
                       name == "iframe" || name == "object" ||
                       name == "template" || name == "svg")) {
        skip = name;
        continue;
      }
      if (name == "h1" || name == "h2" || name == "h3") {
        flush();
        title = !closing;
      } else if (name == "p" || name == "li" || name == "br" || name == "div" ||
                 name == "ul" || name == "ol") {
        flush();
        if (!closing && name == "li")
          emit("• ");
      }
    } else if (!skip.empty()) {
      ++i;
    } else if (html[i] == '&') {
      auto token = html.substr(i, 20);
      const auto end = token.find(';');
      if (end != token.npos) {
        emit(entity(token.substr(1, end - 1)));
        i += end + 1;
      } else {
        emit("&");
        ++i;
      }
    } else {
      auto end = html.find_first_of("<&", i);
      if (end == html.npos)
        end = html.size();
      emit(html.substr(i, end - i));
      i = end;
    }
  }
  flush();
  return page;
}

std::string language_code(std::string_view lang) {
  if (lang.size() != 3)
    throw std::invalid_argument("expected a three-letter language code");
  std::string result(lang);
  for (auto &c : result) {
    if (c >= 'a' && c <= 'z')
      c = static_cast<char>('A' + (c - 'a'));
    if (c < 'A' || c > 'Z')
      throw std::invalid_argument("invalid language code");
  }
  return result;
}
fs::path scenario(unsigned number) {
  if (number == 0 || number > std::size(scenarios))
    throw std::out_of_range("expected tutorial 1 to 4");
  return fs::path("Tutorials") / scenarios[number - 1];
}
std::vector<unsigned> available(const Content &c) {
  std::vector<unsigned> result;
  for (unsigned i = 1; i <= std::size(scenarios); ++i) {
    const auto folder = section(c, i);
    if (!folder.empty() &&
        regular_local(c.find(scenario(i)), folder.parent_path()))
      result.push_back(i);
  }
  return result;
}

std::vector<std::string> languages(const Content &c, unsigned number) {
  const auto folder = section(c, number);
  if (folder.empty())
    return {};
  std::vector<std::string> result;
  for (const auto &f : fs::directory_iterator(folder)) {
    if (!f.is_directory())
      continue;
    try {
      const auto code = language_code(f.path().filename().string());
      if (!language_folder(c, folder, code).empty())
        result.push_back(code);
    } catch (const std::invalid_argument &) {
    }
  }
  std::sort(result.begin(), result.end());
  result.erase(std::unique(result.begin(), result.end()), result.end());
  return result;
}

std::size_t Course::index(unsigned id) const {
  auto it =
      std::lower_bound(pages.begin(), pages.end(), id,
                       [](const Page &p, unsigned n) { return p.id < n; });
  if (it == pages.end() || it->id != id)
    throw std::out_of_range("unknown tutorial page, use --list-lessons");
  return static_cast<std::size_t>(it - pages.begin());
}

Course Course::load(const Content &c, unsigned number, std::string_view lang) {
  Course course;
  course.language = language_code(lang);
  course.number = number;
  course.situation = c.require(scenario(number));
  const auto directory = section(c, number);
  if (directory.empty() ||
      !regular_local(course.situation, directory.parent_path()))
    throw std::invalid_argument("missing tutorial folder or situation");
  const auto root = directory.parent_path();
  const auto local = language_folder(c, directory, course.language);
  const auto eng = language_folder(c, directory, "ENG");
  const auto menu = "menu_" + std::to_string(number);
  auto text = child(c, root, menu + "_" + course.language + ".html");
  const bool fallback = text.empty() && course.language != "ENG";
  if (fallback)
    text = child(c, root, menu + "_ENG.html");
  std::size_t budget = max_course;
  if (!text.empty())
    course.introduction = read_page(text, budget);
  if (course.introduction.title.empty())
    course.introduction.title = "Tutorial " + std::to_string(number);
  course.introduction.english_fallback = fallback;
  course.introduction.illustration = child(c, root, menu + ".jpg");

  // Merge by numeric ID. Gaps and intermediate steps such as 1110
  // occur in the installed lessons. Never synthesize a missing page.
  std::map<unsigned, fs::path> files;
  for (const auto &folder : {eng, local}) {
    if (folder.empty())
      continue;
    for (const auto &item : fs::directory_iterator(folder)) {
      const auto &file = item.path();
      if (key(file.extension().string()) != ".html")
        continue;
      const auto stem = file.stem().string();
      unsigned id = 0;
      const auto *end = stem.data() + stem.size();
      const auto [p, ec] = std::from_chars(stem.data(), end, id);
      if (ec != std::errc{} || end != p || id > 1000000 ||
          stem != std::to_string(id))
        continue;
      auto resolved = child(c, folder, file.filename());
      if (resolved.empty() || key(resolved.extension().string()) != ".html")
        continue;
      files[id] = std::move(resolved);
      if (files.size() > max_count)
        throw std::invalid_argument("too many tutorial pages");
    }
    if (eng == local)
      break;
  }
  if (files.empty())
    throw std::runtime_error("no pages in the requested language or English");
  for (const auto &[id, file] : files) {
    auto &page = course.pages.emplace_back(read_page(file, budget));
    page.id = id;
    page.english_fallback = file.parent_path() != local;
    page.illustration = child(c, directory, std::to_string(id) + ".jpg");
  }
  return course;
}
} // namespace openbus::tutorial
