#include "content.hpp"
#include "omsi.hpp"
#include "platform/platform.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>

namespace openbus {
namespace fs = std::filesystem;
using View = std::string_view;

std::string key(View name) {
  std::string result(name);
  for (auto &c : result)
    if (c >= 'A' && c <= 'Z')
      c += 'a' - 'A';
  return result;
}

namespace {
View trim(View line) {
  constexpr auto whitespace = " \t\n\r";
  const auto begin = line.find_first_not_of(whitespace);
  if (begin == View::npos)
    return {};
  return line.substr(begin, line.find_last_not_of(whitespace) - begin + 1);
}

std::vector<View> lines(View text) {
  std::vector<View> result;
  while (!text.empty()) {
    const auto newline = text.find_first_of("\r\n");
    result.push_back(trim(text.substr(0, newline)));
    if (newline == View::npos)
      break;
    const bool crlf =
        text[newline] == '\r' && text.substr(newline + 1).starts_with('\n');
    text.remove_prefix(newline + (crlf ? 2 : 1));
  }
  return result;
}

std::string at_line(const std::string &file, std::size_t line,
                    const std::string &message) {
  return file + ":" + std::to_string(line) + ": " + message;
}

// OMSI's Windows files often spell each directory component in a different
// case.
fs::path vehicle_file(const fs::path &folder, std::string relative,
                      bool shared_scripts = false) {
  std::replace(relative.begin(), relative.end(), '\\', '/');
  const fs::path name(relative);
  if (name.empty() || name.is_absolute() ||
      relative.find(':') != std::string::npos ||
      relative.find('\0') != std::string::npos)
    throw std::runtime_error("expected a relative vehicle file: " + relative);
  const auto allowed = fs::canonical(folder).parent_path();
  // Stock AI vehicles refer to <game>/Scripts. This exception applies only
  // to listed scripts/constants, never to a [couple_back] vehicle path.
  if (shared_scripts && key(allowed.filename().string()) == "vehicles") {
    const auto clean = name.lexically_normal();
    constexpr View prefix = "../../scripts/";
    if (key(clean.generic_string()).starts_with(prefix)) {
      const auto installation = allowed.parent_path();
      const auto scripts = Content(installation).find("Scripts");
      if (scripts.parent_path() != installation ||
          key(scripts.filename().string()) != "scripts")
        throw std::runtime_error("missing shared script library: " + relative);
      const auto path =
          Content(scripts).find(clean.generic_string().substr(prefix.size()));
      if (!fs::is_regular_file(path))
        throw std::runtime_error("missing or unsafe shared script: " +
                                 relative);
      return path;
    }
  }
  auto result = fs::canonical(folder);
  for (const auto &part : name) {
    if (part == ".")
      continue;
    auto candidate = result / part;
#ifdef _WIN32
    if (part != "..") {
#else
    if (!fs::exists(candidate)) {
#endif
      std::optional<fs::path> found;
      for (const auto &entry : fs::directory_iterator(result)) {
        if (key(entry.path().filename().string()) == key(part.string())) {
          if (found)
            throw std::runtime_error("ambiguous vehicle file " + relative);
          found = entry.path();
        }
      }
      if (!found)
        throw std::runtime_error("missing vehicle file " + relative);
      candidate = *found;
    }
    result = fs::canonical(candidate);
    if (!platform::within(allowed, result))
      throw std::runtime_error("path leaves vehicle library: " + relative);
  }
  if (!fs::is_regular_file(result))
    throw std::runtime_error("expected a regular file: " + relative);
  return result;
}

constexpr std::array<View, 48> names{"d",
                                     "+",
                                     "-",
                                     "/",
                                     "%",
                                     "*",
                                     "sin",
                                     "arcsin",
                                     "arctan",
                                     "pi",
                                     "random",
                                     "abs",
                                     "=",
                                     "<",
                                     ">",
                                     "<=",
                                     ">=",
                                     "&&",
                                     "||",
                                     "!",
                                     "/-/",
                                     "min",
                                     "max",
                                     "exp",
                                     "sqr",
                                     "sqrt",
                                     "sgn",
                                     "trunc",
                                     "$msg",
                                     "$IntToStr",
                                     "$StrToFloat",
                                     "$IntToStrEnh",
                                     "$+",
                                     "$*",
                                     "$length",
                                     "$cutBegin",
                                     "$cutEnd",
                                     "$SetLengthR",
                                     "$SetLengthL",
                                     "$SetLengthC",
                                     "$=",
                                     "$d",
                                     "$<",
                                     "$>",
                                     "$<=",
                                     "$>=",
                                     "$RemoveSpaces",
                                     "%stackdump%"};

using Kind = Instruction::Kind;
const std::unordered_map<std::string, Kind> tags{
    {"l.l", Kind::Load},       {"s.l", Kind::Store},
    {"l.$", Kind::LoadString}, {"s.$", Kind::StoreString},
    {"c.l", Kind::Constant},   {"l.s", Kind::System},
    {"m.l", Kind::Macro},      {"f.l", Kind::CurveValue},
    {"t.l", Kind::Sound},      {"t.f", Kind::SoundFile},
    {"m.v", Kind::Callback}};

Instruction parse(View word, std::size_t line) {
  Instruction inst{Kind::Number, line, {}, {}};
  if (word.starts_with('"')) {
    inst.kind = Kind::String;
    inst.text = from_utf8(word.substr(1, word.size() - 2));
  } else if (word.size() >= 7 && word.starts_with('(') && word[4] == '.' &&
             word.ends_with(')')) {
    const auto tag = tags.find(key(word.substr(1, 3)));
    if (tag == tags.end())
      throw std::runtime_error("unknown variable type " + std::string(word));
    inst.kind = tag->second;
    inst.name = key(word.substr(5, word.size() - 6));
  } else if (((word.size() == 2 && (word[0] == 's' || word[0] == 'l')) ||
              (word.size() == 3 && word.starts_with("sp"))) &&
             std::isdigit(static_cast<unsigned char>(word.back()))) {
    inst.kind = word[0] == 'l'     ? Kind::CacheLoad
                : word.size() == 2 ? Kind::CacheStore
                                   : Kind::CachePop;
    inst.index = static_cast<std::size_t>(word.back() - '0');
  } else if (const auto it = std::find(names.begin(), names.end(), word);
             it != names.end()) {
    inst.kind = Kind::Builtin;
    inst.op = static_cast<Op>(it - names.begin());
  } else {
    inst.number = numeric(word);
  }
  return inst;
}

View next_word(View &line) {
  if (line.empty() || line.front() == '\'')
    return {};
  auto end = line.find_first_of(" \t'");
  if (line.front() == '"') {
    const auto close = line.find('"', 1);
    if (close == View::npos)
      throw std::runtime_error("unterminated string literal");
    end = close + 1;
  } else if (line.front() == '{') {
    const auto close = line.find('}');
    if (close == View::npos)
      throw std::runtime_error("unterminated script tag");
    end = close + 1;
  }
  const auto token = line.substr(0, end);
  line = trim(line.substr(token.size()));
  return token;
}
// Unlike a forward brace matcher, the parser at 005d27db creates a
// conditional node at {endif} and links it into the chain only at {if}.
// The stock AI scripts contain extra closing tags. Unlinked nodes are
// reported, but never executed. All linked edges move forward at runtime.
void link(Block &block, std::vector<std::string> &notes, ScriptPolicy policy,
          View entry) {
  struct Branch {
    std::size_t after, alternative, line;
    bool has_else;
  };
  std::vector<Branch> pending;
  auto &code = block.instructions;
  // Some cockpit scripts close their last conditional directly with
  // {end}, occasionally leaving a commented-out {endif}. Limit this
  // repair to a single open conditional in named macros and triggers.
  if (policy == ScriptPolicy::Installed) {
    std::size_t depth = 0, outer = 0;
    for (const auto &op : code) {
      if (op.kind == Kind::IfFalse && ++depth == 1)
        outer = op.line;
      if (op.kind == Kind::EndIf && depth)
        --depth;
    }
    if (depth == 1 &&
        (entry.starts_with("macro:") || entry.starts_with("trigger:"))) {
      notes.push_back(
          at_line(block.source, outer, "closed final {if} at block end"));
      code.push_back({Kind::EndIf, code.back().line, {}, {}});
    }
  }
  std::size_t next = code.size();
  for (std::size_t i = code.size(); i > 0;) {
    auto &op = code[--i];
    if (op.kind == Kind::Load || op.kind == Kind::Store)
      op.index = std::hash<std::string>{}(op.name);
    if (op.kind == Kind::EndIf) {
      pending.push_back({next, next, op.line, false});
    } else if (op.kind == Kind::Else) {
      if (pending.empty() ||
          (pending.back().has_else && policy == ScriptPolicy::Strict))
        throw std::runtime_error("unmatched {else}");
      if (pending.back().has_else)
        notes.push_back(at_line(block.source, op.line,
                                "repeated {else}, using first branch"));
      pending.back().has_else = true;
      pending.back().alternative = next;
      next = pending.back().after;
    } else {
      if (op.kind == Kind::IfFalse) {
        if (pending.empty())
          throw std::runtime_error("missing {endif}");
        op.index = pending.back().alternative;
        pending.pop_back();
      }
      op.next = next;
      next = i;
    }
  }
  block.first = next;
  for (const auto &dangling : pending)
    notes.push_back(
        at_line(block.source, dangling.line,
                "ignored unlinked {endif} in " + std::string(entry)));
}

void read_constants(Program &program, View source, const std::string &name,
                    ScriptPolicy policy) {
  const auto file = lines(source);
  Curve *curve = nullptr;
  for (std::size_t i = 0; i < file.size(); ++i) {
    const auto line = i + 1;
    const auto token = key(file[i]);
    auto argument = [&]() -> View {
      if (++i >= file.size() || file[i].empty())
        throw std::runtime_error("missing argument to " + token);
      return file[i];
    };
    try {
      if (token == "[const]") {
        const auto id = key(argument());
        const auto value = argument();
        try {
          program.constants[id] = numeric(value);
        } catch (const std::invalid_argument &) {
          if (policy == ScriptPolicy::Strict)
            throw;
          double wide = 0;
          const auto [end, ec] =
              std::from_chars(value.data(), value.data() + value.size(), wide);
          constexpr auto limit = std::numeric_limits<float>::max();
          if (ec != std::errc{} || end != value.data() + value.size() ||
              !std::isfinite(wide) || std::abs(wide) <= limit)
            throw;
          program.constants[id] = std::signbit(wide) ? -limit : limit;
          program.notes.push_back(
              at_line(name, line, "saturated out-of-range constant " + id));
        }
      } else if (token == "[newcurve]") {
        curve = &program.curves[key(argument())];
        curve->clear();
      } else if (token == "[pnt]") {
        if (!curve)
          throw std::runtime_error("point without [newcurve]");
        const auto x = numeric(argument());
        const auto y = numeric(argument());
        if (!curve->empty() && x < curve->back().first) {
          if (policy == ScriptPolicy::Strict)
            throw std::runtime_error("curve x values out of order");
          program.notes.push_back(
              at_line(name, line, "retained descending curve segment"));
        }
        curve->emplace_back(x, y);
      }
    } catch (const std::exception &e) {
      throw std::runtime_error(at_line(name, line, e.what()));
    }
  }
  ++program.constant_files;
}

void read_script(Program &program, View source, const std::string &name,
                 ScriptPolicy policy) {
  const auto file = lines(source);
  const bool installed = policy == ScriptPolicy::Installed;
  struct Label {
    std::string name;
    std::size_t start;
  };
  std::vector<Label> labels;
  Block block{name, {}};
  auto &code = block.instructions;
  // 005d28ea..005d2aa7 stores the current reverse chain at each entry.
  // Consecutive labels can share an entire body or a suffix. Bound the
  // generated copies to avoid quadratic expansion of malformed scripts.
  std::size_t copies_left = 500000;
  const auto install = [&](const std::string &id, Block &&body, bool suffix) {
    // The files are concatenated in source order. The reverse walk at
    // 005d28ea..005d2933 assigns these three slots on every visit, so
    // the first entry takes precedence over a later AI initializer.
    if (installed && (id == "init" || id == "frame" || id == "frame_ai") &&
        (program.blocks.contains(id) ||
         (suffix && id == labels.front().name))) {
      program.notes.push_back(name + ": kept earlier {" + id + "} entry");
      return;
    }
    program.blocks.insert_or_assign(id, std::move(body));
  };
  auto finish = [&] {
    for (std::size_t i = 1; i < labels.size(); ++i) {
      const auto &label = labels[i];
      const auto count = code.size() - label.start;
      if (count > copies_left)
        throw std::runtime_error("script alias expansion limit");
      copies_left -= count;
      Block suffix{
          name, {code.end() - static_cast<std::ptrdiff_t>(count), code.end()}};
      link(suffix, program.notes, policy, label.name);
      install(label.name, std::move(suffix), true);
    }
    link(block, program.notes, policy, labels.front().name);
    install(labels.front().name, std::move(block), false);
    block = Block{name, {}};
    labels.clear();
  };
  for (std::size_t i = 0; i < file.size(); ++i) {
    View line = file[i];
    const auto lineno = i + 1;
    try {
      if (labels.empty() && !line.starts_with('{'))
        continue;
      while (!line.empty()) {
        auto token = next_word(line);
        if (token.empty())
          break;
        // A few matrix files join a string operator directly to a
        // variable reference. Require both a known operator and a
        // complete parenthesized suffix. parse() validates its tag.
        if (installed && token.starts_with('$') && token.ends_with(')')) {
          const auto pos = token.find('(');
          const auto prefix = token.substr(0, pos);
          if (pos != View::npos &&
              std::find(names.begin(), names.end(), prefix) != names.end()) {
            program.notes.push_back(at_line(
                name, lineno, "separated string operator and variable"));
            line = file[i].substr(
                static_cast<std::size_t>(token.data() - file[i].data()) + pos);
            token = prefix;
          }
        }
        if (labels.empty() || (installed && token.starts_with('{'))) {
          const auto tag = key(token);
          if (tag == "{init}" || tag == "{frame}" || tag == "{frame_ai}" ||
              tag.starts_with("{macro:") || tag.starts_with("{trigger:")) {
            const auto active = tag.substr(1, tag.size() - 2);
            if (active.ends_with(':'))
              throw std::runtime_error("empty script block name");
            if (labels.size() >= 256)
              throw std::runtime_error("script alias count limit");
            if (!labels.empty())
              program.notes.push_back(at_line(
                  name, lineno, "linked shared script suffix at " + active));
            labels.push_back({active, code.size()});
            continue;
          }
          if (labels.empty())
            break; // descriptive text outside a recognized block
        }
        if (token == "{end}") {
          finish();
        } else if (token == "{if}") {
          code.push_back({Kind::IfFalse, lineno, {}, {}});
        } else if (token == "{else}") {
          code.push_back({Kind::Else, lineno, {}, {}});
        } else if (token == "{endif}") {
          code.push_back({Kind::EndIf, lineno, {}, {}});
        } else if (installed &&
                   (token == "$" || token == "." || token == "$=>")) {
          program.notes.push_back(
              at_line(name, lineno, "ignored isolated " + std::string(token)));
        } else {
          code.push_back(parse(token, lineno));
        }
      }
    } catch (const std::exception &e) {
      throw std::runtime_error(at_line(name, lineno, e.what()));
    }
  }
  if (!labels.empty()) {
    if (!installed)
      throw std::runtime_error(name + ": missing {end} for " +
                               labels.front().name);
    program.notes.push_back(
        at_line(name, file.size(), "implicit {end} at EOF"));
    finish();
  }
  ++program.scripts;
}

// Two London player definitions call a missing accessory controller.
// Their installed model files declare matching cab/exterior fit and
// unfit hotspots. Keep the adaptation local to that exact script family.
void install_running_boards(Program &program) {
  const auto frame = program.blocks.find("frame");
  const auto init = program.blocks.find("macro:enviro_init");
  if (frame == program.blocks.end() || init == program.blocks.end() ||
      program.blocks.contains("macro:runningboards_init") ||
      !program.blocks.contains("macro:mmc_dashscreenframe"))
    return;
  if (!std::ranges::any_of(frame->second.instructions,
                           [](const Instruction &op) {
                             return op.kind == Kind::Macro &&
                                    op.name == "runningboards_init";
                           }) ||
      !std::ranges::any_of(
          init->second.instructions, [](const Instruction &op) {
            return op.kind == Kind::Store && op.name == "visible_runningboards";
          }))
    return;
  // Compile an original small state machine with the ordinary VM. Both
  // views control the same board and the cockpit retains the enable flag.
  Program accessory;
  accessory.add_script(R"(
{macro:runningboards_init}
  (L.L.visible_runningboards) (L.L.runningboards_fitted) ! &&
  (S.L.runningboards_cab_fit_visible) (S.L.runningboards_ext_fit_visible)
  (L.L.visible_runningboards) (L.L.runningboards_fitted) &&
  (S.L.runningboards_cab_unfit_visible) (S.L.runningboards_ext_unfit_visible)
{end}
{macro:runningboards_fit}
  (L.L.visible_runningboards) {if} 1 (S.L.runningboards_fitted) {endif}
  (M.L.runningboards_init)
{end}
{macro:runningboards_unfit}
  0 (S.L.runningboards_fitted) (M.L.runningboards_init)
{end}
{trigger:runningboards_cab_fit} (M.L.runningboards_fit) {end}
{trigger:runningboards_ext_fit} (M.L.runningboards_fit) {end}
{trigger:runningboards_cab_unfit} (M.L.runningboards_unfit) {end}
{trigger:runningboards_ext_unfit} (M.L.runningboards_unfit) {end}
)",
                       "<native London accessory>");
  program.blocks.merge(accessory.blocks);
  program.notes.push_back(
      "installed native running board controls for missing runningboards_init");
}

// Two paper-feed animations overwrite a shared elapsed time with just
// the current frame's duration. One also tests a capped value (<=0.45)
// against 1. Keep animation in the display and handover in the printer.
void repair_printer(Program &program, bool wayfarer) {
  const auto refers = [&](const char *block, Kind kind, View name) {
    const auto it = program.blocks.find(block);
    return it != program.blocks.end() &&
           std::ranges::any_of(it->second.instructions,
                               [&](const Instruction &op) {
                                 return op.kind == kind && op.name == name;
                               });
  };
  const auto display = wayfarer ? "wayfarer_frame" : "almex_frame";
  const auto frame = program.blocks.find("macro:" + std::string(display));
  constexpr auto timer = "macro:ticketprinter_frame";
  if (frame == program.blocks.end() || !program.blocks.contains(timer) ||
      !refers("frame", Kind::Macro, display) ||
      !refers("trigger:ticketprinter_getticket", Kind::Store, "giventicket") ||
      !refers("trigger:ticketprinter_button_enter", Kind::Store,
              "ticketprinter_ticket_selection"))
    return;
  auto &block = frame->second;
  auto &code = block.instructions;
  const auto is = [&](std::size_t i, Kind k, View name) {
    return code[i].kind == k && code[i].name == name;
  };
  const auto value = [&](std::size_t i, float n) {
    return code[i].kind == Kind::Number && code[i].number == n;
  };
  const auto op = [&](std::size_t i, Op id) {
    return code[i].kind == Kind::Builtin && code[i].op == id;
  };
  constexpr auto pos = "ticketprinter_ticket_pos";
  const auto feed = wayfarer ? "way150_ticketprintfeed" : "a90_ticketfeed";
  for (std::size_t i = 14; i + 9 < code.size(); ++i) {
    if (!is(i, Kind::Store, feed) ||
        !is(i - 14, Kind::Load, "ticketprinter_druckt") ||
        code[i - 13].kind != Kind::IfFalse || !is(i - 12, Kind::Load, pos) ||
        !is(i - 11, Kind::System, "timegap") || !value(i - 10, 1) ||
        !op(i - 9, Op::Mul) || !is(i - 8, Kind::Store, pos) ||
        !is(i - 7, Kind::Load, feed) || !value(i - 6, .5f) ||
        !is(i - 5, Kind::System, "timegap") || !op(i - 4, Op::Mul) ||
        !op(i - 3, Op::Add) || !value(i - 2, wayfarer ? .45f : .5f) ||
        !op(i - 1, Op::Min))
      continue;
    if (wayfarer) {
      if (!value(i + 1, 1) || !op(i + 2, Op::Gt) ||
          code[i + 3].kind != Kind::IfFalse || !value(i + 4, 1) ||
          !is(i + 5, Kind::Store, pos) || !value(i + 6, 0) ||
          !is(i + 7, Kind::Store, "ticketprinter_druckt") ||
          !is(i + 8, Kind::Load, "wayfarer_ticket_preselection") ||
          !is(i + 9, Kind::Store, "giventicket"))
        continue;
    } else if (code[i + 1].kind != Kind::EndIf ||
               !is(i + 2, Kind::Load, feed) || !value(i + 3, 0) ||
               !op(i + 4, Op::Eq) || !op(i + 5, Op::Not) ||
               code[i + 6].kind != Kind::IfFalse || !value(i + 7, 1) ||
               !is(i + 8, Kind::Store, "a90_ticketvisible"))
      continue;
    const auto line = code[i].line;
    const auto offset = static_cast<std::ptrdiff_t>(i);
    // The Lite controller has a working generic timer, but only the
    // European profile calls it. The 400MMC has a clock alone.
    const bool active = refers("frame", Kind::Macro, "ticketprinter_frame");
    const bool complete = refers(timer, Kind::Store, "giventicket");
    if (!complete && (!active || refers(timer, Kind::Store, pos) ||
                      !refers(timer, Kind::StoreString, "ticketprinter_clock")))
      continue;
    code.erase(code.begin() + offset - 12, code.begin() + offset - 7);
    if (!complete || !active) {
      Program completion;
      completion.add_script(R"({frame}
                (L.L.ticketprinter_druckt) {if}
                  (L.S.timegap) (L.L.ticketprinter_ticket_pos) + 1 min (S.L.ticketprinter_ticket_pos)
                  1 = {if}
                    (L.L.ticketprinter_ticket_selection) (S.L.giventicket)
                    0 (S.L.ticketprinter_druckt)
                  {endif}
                {endif}
            {end})",
                            "<native ticket handover>");
      const auto &extra = completion.blocks.at("frame").instructions;
      code.insert(code.end(), extra.begin(), extra.end());
    }
    link(block, program.notes, ScriptPolicy::Installed, frame->first);
    program.notes.push_back(
        at_line(block.source, line,
                wayfarer ? "repaired unreachable Wayfarer 150 ticket handover"
                         : "repaired ALMEX A90 ticket handover"));
    return;
  }
}
} // namespace

void Program::add_constants(View source, const std::string &name) {
  read_constants(*this, source, name, ScriptPolicy::Strict);
}

void Program::add_script(View source, const std::string &name) {
  read_script(*this, source, name, ScriptPolicy::Strict);
}

Program Program::expression(View source) {
  Program program;
  program.add_script("{init} " + std::string(source) + "\n{end}",
                     "<expression>");
  return program;
}

// Resolve the script owner for an authored vehicle. Shared trailer scripts
// follow the declared coupling chain and retain the owner's file context.
Program Program::vehicle(const fs::path &input, const fs::path &parent,
                         ScriptPolicy policy) {
  Program program;
  const auto path = fs::canonical(input);
  const auto data = read_text(path);
  const auto file = lines(data);
  if (std::find(file.begin(), file.end(), "[scriptshare]") != file.end()) {
    if (parent.empty())
      throw std::runtime_error("this trailer uses [scriptshare], supply its "
                               "front vehicle with --parent");
    const auto front = fs::canonical(parent);
    const auto library = front.parent_path().parent_path();
    auto section = front;
    std::set<fs::path> visited{front};
    while (section != path) {
      const auto cfg = read_text(section);
      const auto parts = lines(cfg);
      if (section != front &&
          !std::ranges::contains(parts, View{"[scriptshare]"}))
        throw std::runtime_error("intermediate vehicle lacks [scriptshare]");
      const auto link = std::ranges::find(parts, View{"[couple_back]"});
      if (link == parts.end() || link + 1 == parts.end())
        throw std::runtime_error(
            "front vehicle does not list this trailer in [couple_back]");
      section = vehicle_file(section.parent_path(), std::string(*(link + 1)));
      const auto relative = section.lexically_relative(library);
      if (relative.empty() || *relative.begin() == ".." ||
          key(section.extension().string()) != ".bus")
        throw std::runtime_error(
            "linked vehicle leaves vehicle library or is not a bus");
      if (!visited.insert(section).second)
        throw std::runtime_error("cyclic trailer link");
      if (visited.size() > 32)
        throw std::runtime_error("coupled section limit exceeded");
    }
    auto shared = vehicle(front, {}, policy);
    shared.notes.push_back("using shared script state from " + front.string());
    return shared;
  }
  if (!parent.empty())
    throw std::runtime_error("--parent requires a [scriptshare] vehicle");
  for (std::size_t i = 0; i < file.size(); ++i) {
    const auto tag = key(file[i]);
    if (tag != "[script]" && tag != "[constfile]")
      continue;
    if (++i == file.size())
      throw std::runtime_error("missing file count for " + tag);
    std::size_t count{};
    const auto text = file[i];
    const auto [p, ec] =
        std::from_chars(text.data(), text.data() + text.size(), count);
    if (ec != std::errc{} || p != text.data() + text.size() || count > 2048 ||
        count >= file.size() - i)
      throw std::runtime_error(
          at_line(path.string(), i + 1, "invalid file count for " + tag));
    for (std::size_t n = 0; n < count; n++) {
      const auto part = vehicle_file(path.parent_path(), std::string(file[++i]),
                                     policy == ScriptPolicy::Installed);
      const auto content = read_text(part);
      if (tag == "[script]")
        read_script(program, content, part.string(), policy);
      else
        read_constants(program, content, part.string(), policy);
    }
  }
  if (program.scripts == 0)
    throw std::runtime_error("no [script] entries in " + path.string());
  if (policy == ScriptPolicy::Installed) {
    install_running_boards(program);
    repair_printer(program, true);
    repair_printer(program, false);
  }
  return program;
}

float interpolate(const Curve &points, float x) {
  if (points.empty())
    throw std::runtime_error("empty curve");
  if (x < points.front().first)
    return points.front().second;
  if (x >= points.back().first)
    return points.back().second;
  // TFuncClass.Funktion at 007f0908 searches in stored order. Duplicate
  // abscissas create steps, while descending segments can shadow later ones.
  const auto right =
      std::find_if(points.begin() + 1, points.end(),
                   [x](const auto &point) { return x < point.first; });
  if (right == points.end())
    return 0;
  const auto [x0, y0] = *(right - 1);
  const auto [x1, y1] = *right;
  return y0 + (x - x0) * (y1 - y0) / (x1 - x0);
}
} // namespace openbus
