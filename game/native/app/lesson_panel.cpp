#include "lesson_panel.hpp"
#include "canvas.hpp"
#include "tutorial/course.hpp"

#include <algorithm>
#include <cmath>

namespace openbus::app {
namespace {
using render::rgb;
using Exercise = LessonPanel::Exercise;
constexpr auto paper = rgb(0xf5f5e9);
constexpr auto body = rgb(0x253b43);
constexpr float width = 994, height = 604;
constexpr int rows = 15;

struct Prompt {
  Exercise action;
  const char *help;
};
Prompt prompt(unsigned course, unsigned id) {
  using enum Exercise;
  // IDs are content steps, including irregular intermediate pages. The
  // command names in TTutorialMan are translated to host controls here.
  if (course == 1) {
    if (id == 1700)
      return {Pause, "{pause}   Pause or resume"};
    if (id >= 1800 && id <= 2100)
      return {HUD, "{aids}   Toggle driving information"};
    if (id == 2300)
      return {Map, "{map}   Open the overhead map"};
    if (id == 2400 || id == 3000 || id == 3300)
      return {Pan, "Right drag   Move the view"};
    if (id == 2500 || id == 3150 || id == 3900)
      return {Centre, "{look-center}   Reset the current view"};
    if (id == 2600 || id == 3100)
      return {Zoom, "Wheel   Zoom in or out"};
    if (id == 2700 || id == 2750)
      return {None, "{reset}   Return to the map entry"};
    if (id == 2800 || id == 2900)
      return {Exterior, "{exterior}   Outside your selected bus"};
    if (id == 3200)
      return {Passenger, "{passenger}   Passenger view"};
    if (id == 3800)
      return {Cab, "{cab}   Driver's seat"};
    if ((id >= 3400 && id <= 3700) || (id >= 4000 && id <= 4900))
      return {Next, "{camera-next}   Next interior camera"};
    if (id == 5000)
      return {Previous, "{camera-previous}   Previous interior camera"};
    return {None, "{help}   Controls      F10   Setup"};
  }
  if (course == 2) {
    if (id == 2200)
      return {Centre, "{look-center}   Reset the current view"};
    if (id == 2300)
      return {Previous, "{camera-previous}   Previous interior camera"};
    if (id == 2400)
      return {Next, "{camera-next}   Next interior camera"};
    if (id == 3500)
      return {Schedule, "{timetable}   View timetable"};
    if (id == 3600)
      return {Ticket, "{terminal}   Ticket terminal"};
    if (id == 3900)
      return {Lights, "{headlights}   Headlights"};
    if (id == 4000)
      return {Front, "{front}   Operate front doors"};
    if (id >= 10300 && id <= 10700)
      return {None, "{workshop}   Vehicle maintenance"};
    if (id >= 6700 && id <= 9700)
      return {None, "{throttle} / {brake}   Pedals      {steer-left} / "
                    "{steer-right}   Steer"};
    return {None, "{engine}   Engine    {drive}   Drive    {parking}   Brake"};
  }
  if (course == 3) {
    if (id >= 1000 && id <= 3100)
      return {Destination, "{destination}   Set line and destination"};
    if (id >= 3300 && id <= 5000)
      return {Ticket, "{terminal}   Tickets and change"};
    if (id == 6900)
      return {Schedule, "{timetable}   View timetable"};
    return {None, "{front} / {rear}   Doors      {request}   Stop request"};
  }
  if (id == 900 || id == 2600)
    return {Wiper, "{wiper}   Wipers     {climate}   Climate controls"};
  if (id == 3500)
    return {Destination, "{destination}   Set line and destination"};
  return {None, "{help} then Tab   Vehicle equipment"};
}

// Approximate the installed sans font without asking the graphics backend
// for glyph metrics. The text command has a hard width cap as well.
float unit(char16_t c) {
  if (c == u' ')
    return .33f;
  if (std::u16string_view(u"ilIj,.!:;|'").find(c) != std::u16string_view::npos)
    return .3f;
  if (std::u16string_view(u"WwMm@%").find(c) != std::u16string_view::npos)
    return .92f;
  return c >= u'A' && c <= u'Z' ? .7f : .57f;
}
void wrap(std::vector<std::string> &out, std::string_view paragraph) {
  const auto text = from_utf8(paragraph);
  const auto n = text.size();
  std::size_t p = 0;
  while (p < n) {
    auto end = p, space = p;
    float extent = 0;
    while (end < n && extent + unit(text[end]) < 30.f) {
      if (text[end] == u' ')
        space = end;
      extent += unit(text[end++]);
    }
    if (end < n && space > p)
      end = space;
    if (end < n && end > p && text[end - 1] >= 0xd800 &&
        text[end - 1] <= 0xdbff)
      --end;
    out.push_back(to_utf8(text.substr(p, end - p)));
    p = end;
    while (p < n && text[p] == u' ')
      ++p;
  }
}
std::string counter(std::size_t index, std::size_t total) {
  return std::to_string(index + 1) + " / " + std::to_string(total);
}
} // namespace

LessonPanel::LessonPanel(const Session &s) {
  if (!s.options.course || !s.options.lesson)
    return;
  enabled = true;
  visible = s.options.reading_lesson;
  select(s, s.options.course->index(*s.options.lesson));
}
void LessonPanel::select(const Session &s, std::size_t n) {
  index = n;
  const auto &page = s.options.course->pages.at(index);
  auto hint = prompt(s.options.tutorial, page.id);
  help = hint.help;
  exercise = hint.action;
  observed = enlarge = false;
  offset = 0;
  lines.clear();
  for (const auto &p : page.paragraphs) {
    if (!lines.empty())
      lines.emplace_back();
    wrap(lines, p);
  }
}
int LessonPanel::maximum() const {
  return std::max(0, static_cast<int>(lines.size()) - rows);
}
void LessonPanel::record(Exercise action) {
  if (enabled && !visible && action != Exercise::None && action == exercise)
    observed = true;
}
void LessonPanel::action(Session &s, Key key) {
  if (!enabled)
    return;
  const auto &pages = s.options.course->pages;
  const auto last = pages.size() - 1;
  auto change = [&](std::size_t n) {
    select(s, n);
    s.options.lesson = pages[n].id;
  };
  auto toggle = [&] { s.options.reading_lesson = visible = !visible; };
  if (enlarge && (key == Key::Picture || key == Key::Practise)) {
    enlarge = false;
    return;
  }
  switch (key) {
  case Key::Previous:
    if (index)
      change(index - 1);
    break;
  case Key::Next:
    if (index < last)
      change(index + 1);
    else
      toggle();
    break;
  case Key::First:
    change(0);
    break;
  case Key::Last:
    change(last);
    break;
  case Key::Up:
    offset = std::max(0, offset - 3);
    break;
  case Key::Down:
    offset = std::min(maximum(), offset + 3);
    break;
  case Key::Practise:
    toggle();
    break;
  case Key::Picture:
    enlarge = !pages[index].illustration.empty();
    break;
  }
}
bool LessonPanel::pointer(Session &s, float x, float y, float h, bool down) {
  if (!enabled)
    return false;
  if (!visible) {
    const float dy = y + h / 2 - 22;
    if (std::abs(x) > 165 || dy < 0 || dy > 53)
      return false;
    if (down)
      action(s, Key::Practise);
    return true;
  }
  if (!down)
    return true;
  x += width / 2;
  y += height / 2;
  if (enlarge)
    action(s, Key::Picture);
  else if (x >= 626 && x < 966 && y >= 121 && y < 381)
    action(s, Key::Picture);
  else if (y >= 531 && y <= 579) {
    if (x >= 28 && x < 198)
      action(s, Key::Previous);
    if (x >= 210 && x < 426)
      action(s, Key::Practise);
    if (x >= 772 && x < 966)
      action(s, Key::Next);
  } else if (x >= 564 && x <= 604 && y >= 122 && y <= 503)
    action(s, y < 310 ? Key::Up : Key::Down);
  return true;
}

void LessonPanel::draw(render::Frame &f, const Session &s,
                       const ControlHints &keys) const {
  if (!enabled)
    return;
  Canvas c(f);
  const auto &course = *s.options.course;
  const auto &page = course.pages[index];
  const auto progress = counter(index, course.pages.size());
  if (!visible) {
    const float x = c.w / 2 - 165;
    c.box(x, 22, 330, 53, theme::hud);
    c.text(x + 15, 28, 12,
           observed ? "CONTROL USED     •     Shift + F1"
                    : "LESSON   " + progress + "     •     Shift + F1",
           theme::accent, 300);
    c.text(x + 15, 47, 16, keys.format(help), paper, 300);
    return;
  }
  const float x = (c.w - width) / 2, y = (c.h - height) / 2;
  c.window(x, y, width, height);
  auto picture = [&](float left, float top, float w, float h) {
    f.ui.picture((x + left) * c.scale, (y + top) * c.scale, w * c.scale,
                 h * c.scale, page.illustration);
  };
  if (enlarge) {
    picture(143, 10, 708, 540);
    c.text(x + 288, y + 562, 16,
           "Click the image or press Esc to return to the lesson",
           theme::accent, 460);
    return;
  }
  c.text(x + 29, y + 19, 14,
         "COURSE   " + std::to_string(course.number) + "     /     " +
             (page.english_fallback ? "ENG   •   fallback" : course.language) +
             "     /     PAGE   " + std::to_string(page.id),
         theme::accent, 550);
  c.text(x + 28, y + 47, 28,
         page.title.empty() ? course.introduction.title : page.title, paper,
         770);
  c.text(x + 829, y + 41, 24, progress, theme::accent, 131);
  c.box(x + 28, y + 95, 938, 4, theme::control, 2);
  c.box(x + 28, y + 95,
        938 * static_cast<float>(index + 1) /
            static_cast<float>(course.pages.size()),
        4, theme::accent, 2);
  c.box(x + 28, y + 120, 574, 386, paper);
  for (int i = 0; i < rows && offset + i < static_cast<int>(lines.size());
       ++i) {
    auto &line = lines[static_cast<std::size_t>(offset + i)];
    if (!line.empty())
      c.text(x + 47, y + 137 + static_cast<float>(i) * 23, 17, line, body, 514);
  }
  if (maximum()) {
    c.text(x + 572, y + 134, 16, "↑", theme::surface);
    c.text(x + 572, y + 470, 16, "↓", theme::surface);
    c.box(x + 578, y + 163, 4, 298, rgb(0xcad4cb), 2);
    const auto step = 298.f / static_cast<float>(lines.size());
    c.box(x + 578, y + 163 + step * static_cast<float>(offset), 4, step * rows,
          rgb(0x28755f), 2);
  }
  c.box(x + 626, y + 120, 340, 260, theme::row);
  if (!page.illustration.empty())
    picture(626, 120, 340, 260);
  else
    c.text(x + 682, y + 231, 17, "No illustration for this page", theme::muted);
  c.box(x + 626, y + 397, 340, 109, theme::row);
  c.text(x + 644, y + 411, 13, observed ? "CONTROL USED" : "CONTROLS",
         observed ? theme::accent : theme::warning);
  c.text(x + 644, y + 438, 18, keys.format(help), paper, 302);
  c.text(x + 644, y + 473, 14, "Shift + F1   Return after practice",
         theme::muted, 300);
  auto button = [&](float left, float w, const std::string &text,
                    bool primary = false) {
    c.box(x + left, y + 531, w, 48, primary ? theme::accent : theme::control);
    c.text(x + left + 17, y + 544, 17, text, primary ? theme::surface : paper,
           w - 32);
  };
  if (index)
    button(28, 170, "←   Previous");
  button(210, 216, "Space   Practise");
  c.text(x + 447, y + 547, 14,
         maximum() ? "↑ ↓   Scroll     Tab   Enlarge image"
                   : "Tab   Enlarge image",
         theme::muted, 306);
  button(772, 194,
         index + 1 < course.pages.size() ? "Enter   Next   →" : "Enter   Drive",
         true);
}
} // namespace openbus::app
