#include "omsi.hpp"
#include "platform/trace_detail.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace openbus {
namespace {
// Delphi shifts 7 values and preserves the eighth when popping a full stack.
template <class T> OPENBUS_TRACE_LEAF void pop(std::array<T, 8> &values) {
  for (std::size_t i = 1; i < values.size(); ++i)
    values[i - 1] = values[i];
}

template <class T>
OPENBUS_TRACE_LEAF void insert(std::array<T, 8> &values, T value) {
  for (std::size_t i = values.size() - 1; i != 0; --i)
    values[i] = std::move(values[i - 1]);
  values[0] = std::move(value);
}

// Arithmetic and comparisons consume one operand without side effects.
OPENBUS_TRACE_LEAF bool combine(Op op, float b, float t, float &result) {
  switch (op) {
  case Op::Add:
    result = b + t;
    return true;
  case Op::Sub:
    result = b - t;
    return true;
  case Op::Div:
    result = t == 0 ? 0 : b / t;
    return true;
  case Op::Mod:
    result = t == 0 ? 0 : std::fmod(b, t);
    return true;
  case Op::Mul:
    result = b * t;
    return true;
  case Op::Eq:
    result = b == t;
    return true;
  case Op::Lt:
    result = b < t;
    return true;
  case Op::Gt:
    result = b > t;
    return true;
  case Op::Le:
    result = b <= t;
    return true;
  case Op::Ge:
    result = b >= t;
    return true;
  case Op::And:
    result = b != 0 && t != 0;
    return true;
  case Op::Or:
    result = b != 0 || t != 0;
    return true;
  case Op::Min:
    result = std::min(t, b);
    return true;
  case Op::Max:
    result = std::max(t, b);
    return true;
  default:
    return false;
  }
}

constexpr std::size_t max_text = 65536;
std::size_t width(float n) {
  if (!std::isfinite(n) || n > max_text)
    throw std::runtime_error("invalid string width");
  return n <= 0 ? 0 : static_cast<std::size_t>(std::nearbyint(n));
}

Text padded(const Text &s, std::size_t n, Op op) {
  const auto gap = s.size() < n ? n - s.size() : s.size() - n;
  const auto left = op == Op::Right ? gap : op == Op::Left ? 0 : gap / 2;
  if (n <= s.size())
    return s.substr(left, n);
  return Text(left, u' ') + s + Text(gap - left, u' ');
}

Text number_string(float n) {
  if (!std::isfinite(n) || n >= 0x1p63f || n < -0x1p63f)
    return u"ERROR";
  return from_utf8(std::to_string(static_cast<std::int64_t>(n)));
}

Text format(float n, const Text &fmt) {
  if (fmt.size() < 2)
    return u"ERROR";
  std::size_t count = 0;
  for (std::size_t i = 1; i < fmt.size(); ++i) {
    if (fmt[i] < u'0' || fmt[i] > u'9')
      return {};
    count = count * 10 + static_cast<std::size_t>(fmt[i] - u'0');
    if (count > max_text)
      throw std::runtime_error("format width exceeded");
  }
  auto result = number_string(n);
  if (count == 0)
    return u"#";
  if (result.size() > count)
    return result.substr(0, count - 1) + u"#";
  return Text(count - result.size(), fmt[0]) + result;
}

float read_number(const Text &s) {
  auto utf = to_utf8(s);
  const auto start = utf.find_first_not_of(" \t\r\n");
  if (start == std::string::npos)
    return 0;
  auto trimmed = utf.substr(start, utf.find_last_not_of(" \t\r\n") + 1 - start);
  try {
    return numeric(trimmed);
  } catch (const std::invalid_argument &) {
    return 0;
  }
}
} // namespace

OPENBUS_TRACE_LEAF void Machine::push(float value) { insert(stack, value); }
OPENBUS_TRACE_LEAF void Machine::push(Text value) {
  if (value.size() > max_text)
    throw std::runtime_error("string stack item too large");
  insert(strings, std::move(value));
}

OPENBUS_TRACE_LEAF float Machine::take_number() {
  const float top = stack[0];
  pop(stack);
  return top;
}

OPENBUS_TRACE_LEAF Text Machine::take_string() {
  Text top = strings[0];
  pop(strings);
  return top;
}

void Machine::notify(std::string_view type, std::string_view value) {
  ++event_count;
  if (event)
    event(type, value);
}

OPENBUS_TRACE_LEAF void Machine::operate(Op op) {
  const float t = stack[0];
  const float b = stack[1];
  const auto ordinal = static_cast<unsigned>(op);
  if (ordinal >= 48)
    throw std::invalid_argument("invalid operation");
  // TXPC_calcblock_func.run_getnext, 005d4b00. Operands are snapshotted
  // before any moves. The two numeric stack masks live at 005d5c5c/64.
  const std::uint64_t bit = std::uint64_t{1} << ordinal;
  if ((0x1aa067f03eULL & bit) != 0)
    pop(stack);
  if ((0x3d0440000201ULL & bit) != 0)
    push(t);
  float &result = stack[0];
  Text &s = strings[0];

  switch (op) {
  case Op::Dup:
    break;
  case Op::Sin:
    result = std::sin(t);
    break;
  case Op::Asin:
    result = std::asin(t);
    break;
  case Op::Atan:
    result = std::atan(t);
    break;
  case Op::Pi:
    result = std::numbers::pi_v<float>;
    break;
  case Op::Random: {
    // The Delphi game RNG returns the high word of a scaled 32-bit state.
    const float magnitude = std::abs(std::nearbyint(t));
    if (!(magnitude < 0x1p31f))
      throw std::runtime_error("random range exceeded");
    seed = seed * 0x08088405U + 1U;
    const auto product =
        std::uint64_t{seed} * static_cast<std::uint32_t>(magnitude);
    result = static_cast<float>(product >> 32);
    break;
  }
  case Op::Abs:
    result = std::abs(t);
    break;
  case Op::Not:
    result = t == 0;
    break;
  case Op::Neg:
    result = -t;
    break;
  case Op::Exp:
    result = std::exp(t);
    break;
  case Op::Sqr:
    result = t * t;
    break;
  case Op::Sqrt:
    result = std::sqrt(t);
    break;
  case Op::Sign:
    result = t > 0 ? 1 : t < 0 ? -1 : 0;
    break;
  case Op::Trunc:
    result = std::trunc(t);
    break;
  case Op::Message:
    notify("message", to_utf8(s));
    break;
  case Op::IntToStr:
    push(number_string(t));
    break;
  case Op::StrToFloat:
    result = read_number(s);
    pop(strings);
    break;
  case Op::IntToStrEnh:
    s = format(t, s);
    break;
  case Op::Concat:
    if (strings[1].size() + s.size() > max_text)
      throw std::runtime_error("concatenation too long");
    strings[1] += s;
    pop(strings);
    break;
  case Op::Repeat:
    if (t >= 1000)
      s = u"ERROR";
    else if (!s.empty()) {
      const auto wanted = width(t);
      const auto pattern = s;
      while (s.size() < wanted)
        s += pattern;
      s.resize(wanted);
    }
    break;
  case Op::Length:
    result = static_cast<float>(s.size());
    break;
  case Op::CutBegin:
    if (t > 0)
      s.erase(0, width(t));
    break;
  case Op::CutEnd:
    if (t > 0)
      s.resize(s.size() - std::min(s.size(), width(t)));
    break;
  case Op::Left:
  case Op::Center:
  case Op::Right:
    s = padded(s, width(t), op);
    break;
  case Op::StrDup:
    push(s);
    break;
  case Op::StrEq:
  case Op::StrGt:
  case Op::StrLt:
  case Op::StrGe:
  case Op::StrLe: {
    const int cmp = strings[1].compare(s);
    result = op == Op::StrEq   ? cmp == 0
             : op == Op::StrGt ? cmp > 0
             : op == Op::StrLt ? cmp < 0
             : op == Op::StrGe ? cmp >= 0
                               : cmp <= 0;
    pop(strings);
    pop(strings);
    break;
  }
  case Op::RemoveSpaces: {
    const auto start = s.find_first_not_of(u" \t\n\r\"");
    if (start == Text::npos)
      s.clear();
    else
      s = s.substr(start, s.find_last_not_of(u" \t\n\r\"") + 1 - start);
    break;
  }
  case Op::Dump: {
    std::string message;
    for (float value : stack) {
      if (!message.empty())
        message.push_back(' ');
      message += std::to_string(value);
    }
    notify("stackdump", message);
    break;
  }
  default:
    if (!combine(op, b, t, result))
      throw std::invalid_argument("invalid operation");
  }
}

OPENBUS_TRACE_LEAF float &LocalVariables::lookup(const Instruction &op) {
  if (!slots)
    return values[op.name];
  auto &slot = (*slots)[op.index % slots->size()];
  // The full key check also permits switching programs, hand-built
  // instructions and deliberately colliding names on the same machine.
  if (!slot || slot->first != op.name)
    slot = &*values.try_emplace(op.name).first;
  return slot->second;
}

void Machine::run(const Program &program, const std::string &entry,
                  std::size_t budget) {
  execute(program, key(entry), budget, 0);
}

// Execute one linked script block. Macro calls share the caller's remaining
// instruction budget, and errors retain the original source line and block.
void Machine::execute(const Program &program, const std::string &entry,
                      std::size_t &budget, unsigned depth) {
  if (depth >= 64)
    throw std::runtime_error("macro recursion limit reached in " + entry);
  const auto found = program.blocks.find(entry);
  if (found == program.blocks.end())
    throw std::runtime_error("missing block " + entry);
  const auto &block = found->second;
  using Kind = Instruction::Kind;
  std::size_t pc = block.first;
  // Pushing a right operand and immediately popping it leaves the middle
  // six entries untouched. Both operations count against the budget and
  // the discarded eighth entry is replaced by a copy of the seventh.
  const auto operand = [&](float value) {
    if (budget && pc < block.instructions.size()) {
      const auto &following = block.instructions[pc];
      if (following.kind == Kind::Builtin &&
          combine(following.op, stack[0], value, stack[0])) {
        stack.back() = stack[6];
        pc = following.next;
        --budget;
        ++executed;
        return;
      }
    }
    push(value);
  };
  while (pc < block.instructions.size()) {
    const auto &op = block.instructions[pc];
    // The linker resolves normal successors and conditional jumps up front.
    // Advance before dispatch so a branch can simply replace the successor.
    pc = op.next;
    const auto &name = op.name;
    try {
      if (budget == 0)
        throw std::runtime_error("instruction budget exhausted");
      --budget;
      ++executed;
      switch (op.kind) {
      case Kind::Number:
        operand(op.number);
        break;
      case Kind::String:
        push(op.text);
        break;
      case Kind::Builtin:
        operate(op.op);
        break;
      case Kind::System:
        operand(system[name]);
        break;
      case Kind::Load:
        operand(locals.lookup(op));
        break;
      case Kind::Store:
        locals.lookup(op) = stack[0];
        break;
      case Kind::LoadString:
        push(string_vars[name]);
        break;
      case Kind::StoreString:
        string_vars[name] = strings[0];
        break;
      case Kind::CacheLoad:
        operand(cache.at(op.index));
        break;
      case Kind::CacheStore:
        cache.at(op.index) = stack[0];
        break;
      case Kind::CachePop:
        cache.at(op.index) = stack[0];
        pop(stack);
        break;
      case Kind::Constant: {
        const auto c = program.constants.find(name);
        if (c == program.constants.end())
          throw std::runtime_error("unknown constant " + name);
        operand(c->second);
        break;
      }
      case Kind::CurveValue: {
        const auto c = program.curves.find(name);
        if (c == program.curves.end())
          throw std::runtime_error("unknown curve " + name);
        stack[0] = interpolate(c->second, stack[0]);
        break;
      }
      case Kind::IfFalse:
        if (stack[0] == 0)
          pc = op.index;
        break;
      case Kind::Else:
      case Kind::EndIf:
        throw std::logic_error("unlinked branch marker");
      case Kind::Macro:
        execute(program, "macro:" + name, budget, depth + 1);
        break;
      case Kind::Callback:
        if (!callback || !callback(name, *this))
          ++unhandled[name];
        break;
      case Kind::Sound:
        notify("sound", name);
        break;
      case Kind::SoundFile:
        notify("soundfile", name + " " + to_utf8(strings[0]));
        break;
      }
    } catch (const std::exception &e) {
      throw std::runtime_error(block.source + ":" + std::to_string(op.line) +
                               " {" + entry + "}: " + e.what());
    }
  }
}
} // namespace openbus

// TRoadVehicleInst.ScriptCallback case 21 uses soundident as a character
// sequence. This is the vehicle-variation generator at 007f21c0.
float openbus::Machine::vehicle_random(std::u16string_view number,
                                       float selector) {
  const float rounded = std::nearbyint(selector);
  if (!(rounded >= 0 && rounded < 0x1p31f))
    throw std::invalid_argument("invalid NrSpecRandom selector");
  const auto n = static_cast<std::uint32_t>(rounded);
  std::uint64_t value = 0;
  for (char16_t unit : number) {
    value = value * 10 + unit;
    if (value > UINT32_MAX)
      throw std::runtime_error("vehicle identifier overflow");
  }
  if (value == 0) {
    seed = seed * 0x08088405U + 1U;
    value = (std::uint64_t{seed} * 1000) >> 32;
  }
  value = value * 1000 + n;
  if (value > UINT32_MAX)
    throw std::runtime_error("vehicle identifier overflow");
  for (unsigned i = 0; i < 2 + n % 15; ++i)
    value = (value * 31415926 + 1) % 100000000;
  return static_cast<float>(static_cast<double>(value) / 100000000.0);
}
