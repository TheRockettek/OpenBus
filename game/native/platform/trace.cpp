#include "trace_frame.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

extern "C" void __cyg_profile_func_enter(void *, void *) noexcept;
extern "C" void __cyg_profile_func_exit(void *, void *) noexcept;

namespace openbus::trace {
namespace {
using Clock = std::chrono::steady_clock;
using Nanoseconds = std::chrono::nanoseconds;
using Address = std::uintptr_t;
constexpr std::int64_t minimum_duration_ns = 1000;
constexpr std::size_t stack_capacity = 2048;
constexpr std::size_t batch_capacity = 1024;
constexpr std::size_t repeat_slots = 2048;
constexpr std::int64_t preserve_slow_ns = 100000;
#ifdef __clang__
constexpr bool recover_unwinding = true;
#else
constexpr bool recover_unwinding = false;
#endif

struct Frame {
  Address function;
  std::int64_t start;
  Address call_frame;
};
struct Event {
  Address function;
  std::int64_t start;
  std::int64_t duration;
};

std::int64_t now_ns() noexcept {
  return std::chrono::duration_cast<Nanoseconds>(
             Clock::now().time_since_epoch())
      .count();
}

std::filesystem::path executable_path() {
#ifdef _WIN32
  std::wstring path(32768, L'\0');
  const auto length =
      GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
  if (length == 0 || length >= path.size())
    return {};
  path.resize(length);
  return path;
#else
  std::error_code error;
  return std::filesystem::read_symlink("/proc/self/exe", error);
#endif
}

unsigned long process_id() noexcept {
#ifdef _WIN32
  return GetCurrentProcessId();
#else
  return static_cast<unsigned long>(getpid());
#endif
}

// Keep the runtime independent of instrumented filesystem and environment
// helpers, including during static initialization and shutdown.
std::FILE *open_trace_file(const std::filesystem::path &path, bool write) {
#if defined(_MSC_VER)
  std::FILE *file = nullptr;
  _wfopen_s(&file, path.c_str(), write ? L"wb" : L"r");
  return file;
#elif defined(_WIN32)
  return _wfopen(path.c_str(), write ? L"wb" : L"r");
#else
  return std::fopen(path.c_str(), write ? "wb" : "r");
#endif
}

std::string json_string(const std::string &value) {
  std::string result = "\"";
  for (const char byte : value) {
    const auto character = static_cast<unsigned char>(byte);
    if (character == '"' || character == '\\') {
      result += '\\';
      result += static_cast<char>(character);
    } else if (character < 32) {
      char escaped[7];
      std::snprintf(escaped, sizeof(escaped), "\\u%04x",
                    static_cast<unsigned>(character));
      result += escaped;
    } else {
      result += static_cast<char>(character);
    }
  }
  result += '"';
  return result;
}

// The timeline uses a compact qualified name. Preserve the exact demangled
// signature separately so overloads and template instantiations remain
// inspectable.
std::string short_name(std::string_view signature) {
  if (signature.starts_with("_GLOBAL__sub_I__"))
    return "translation unit initialization";
  if (signature.starts_with("__static_initialization_and_destruction_"))
    return "static initialization";

  const auto balanced_end = [&](std::size_t begin, char open, char close) {
    unsigned depth = 1;
    auto end = begin + 1;
    while (end < signature.size() && depth) {
      if (signature[end] == open)
        ++depth;
      if (signature[end] == close)
        --depth;
      ++end;
    }
    return depth ? std::string_view::npos : end;
  };

  std::string result;
  for (std::size_t i = 0; i < signature.size(); ++i) {
    const auto remaining = signature.substr(i);
    if (remaining.starts_with("`anonymous namespace'::")) {
      result += "local::";
      i += std::string_view("`anonymous namespace'::").size() - 1;
      continue;
    }
    // MS ABI local scopes quote the enclosing function and number its block.
    if (remaining.starts_with("'::`")) {
      const auto end = remaining.find("'::", 4);
      if (end != std::string_view::npos) {
        i += end + 2;
        result += "::";
        continue;
      }
    }
    if (remaining.starts_with("<lambda_")) {
      const auto end = remaining.find('>');
      if (end != std::string_view::npos) {
        result += "lambda#";
        result += remaining.substr(8, end - 8);
        i += end;
        continue;
      }
    }
    if (remaining.starts_with("(anonymous namespace)::")) {
      result += "local::";
      i += std::string_view("(anonymous namespace)::").size() - 1;
      continue;
    }
    if (remaining.starts_with("openbus::")) {
      i += std::string_view("openbus::").size() - 1;
      continue;
    }
    if (remaining.starts_with("[abi:")) {
      const auto end = signature.find(']', i);
      if (end != std::string_view::npos) {
        i = end;
        continue;
      }
    }
    if (remaining.starts_with("`scalar deleting dtor'") ||
        remaining.starts_with("`vector deleting dtor'")) {
      result += "deleting_destructor";
      i += std::string_view("`scalar deleting dtor'").size() - 1;
      continue;
    }
    // GCC names lambdas within their enclosing function signature. Keep
    // their identity instead of attributing every invocation to the parent.
    if (remaining.starts_with("{lambda")) {
      const auto end = balanced_end(i, '{', '}');
      if (end != std::string_view::npos) {
        const auto lambda = signature.substr(i, end - i);
        result += "lambda";
        if (const auto id = lambda.rfind('#'); id != std::string_view::npos)
          result += lambda.substr(id, lambda.size() - id - 1);
        i = end - 1;
        continue;
      }
    }
    // Clang uses numbered local closure types.
    if (remaining.starts_with("$_")) {
      auto end = i + 2;
      while (end < signature.size() && signature[end] >= '0' &&
             signature[end] <= '9')
        ++end;
      if (end > i + 2) {
        result += "lambda#";
        result += signature.substr(i + 2, end - i - 2);
        i = end - 1;
        continue;
      }
    }
    const char c = signature[i];
    if (c == '<') {
      if (result.ends_with("operator")) {
        // Consume the operator token before its optional template arguments.
        for (auto op : {std::string_view("<=>"), std::string_view("<<="),
                        std::string_view("<<"), std::string_view("<="),
                        std::string_view("<")}) {
          if (remaining.starts_with(op)) {
            result += op;
            i += op.size() - 1;
            break;
          }
        }
        continue;
      } else {
        const auto end = balanced_end(i, '<', '>');
        if (end != std::string_view::npos) {
          if (result.ends_with(' ') &&
              result.find("operator") != std::string::npos)
            result.pop_back();
          result += "<...>";
          i = end - 1;
          continue;
        }
      }
    }
    if (c == '(') {
      if (result.ends_with("operator") && remaining.starts_with("()")) {
        result += "()";
        ++i;
        continue;
      }
      const auto end = balanced_end(i, '(', ')');
      if (end != std::string_view::npos && result.ends_with("decltype")) {
        i = end - 1;
        continue;
      }
      if (end != std::string_view::npos &&
          signature.substr(end).starts_with("'::`")) {
        i = end - 1;
        continue;
      }
      if (end != std::string_view::npos &&
          signature.substr(end).starts_with("::")) {
        i = end - 1;
        continue; // Enclosing function scope, not the final argument list.
      }
      break;
    }
    result += c;
  }
  // Demangled template and lambda symbols may include a return type.
  // Preserve spaces in operator new/delete and conversion operators.
  const auto op = result.rfind("operator");
  const auto space = result.rfind(' ', op);
  if (space != std::string::npos)
    result.erase(0, space + 1);
  if (result.starts_with('`'))
    result.erase(0, 1);

  // These nested overloads otherwise combine into one misleading asset
  // loading total in Perfetto's name-based aggregation.
  if (result == "assets::Library::image" &&
      signature.find("openbus::assets::Season") != std::string_view::npos)
    return "assets::Library::seasonal_image";
  return result.empty() ? std::string(signature) : result;
}

struct Symbol {
  std::string name, signature;
  bool utility;
  explicit Symbol(const std::string &value) : signature(json_string(value)) {
    const auto label = short_name(value);
    name = json_string(label);
    // Clang can instrument outlined library templates even after inlining.
    // Give their cost to the invoking project boundary in focused captures.
    utility = label.starts_with("std::") ||
              label.starts_with("Concurrency::") ||
              label.starts_with("Diligent::") ||
              label.ends_with("::deleting_destructor") ||
              value.find("::dtor$") != std::string::npos ||
              value.find("::catch$") != std::string::npos ||
              label == "render::Draw::Draw" || label == "render::Draw::~Draw" ||
              label == "Material::operator==" ||
              label == "MaterialBinding::operator==";
  }
};

// The symbol file contains link-time addresses. Translate with the address of
// our entry hook to account for executable relocation (PIE and Windows ASLR).
class Symbols {
  Address anchor_ = 0;
  std::unordered_map<Address, Symbol> names_;
  Address ignored_base_ = 0;
  std::vector<unsigned char> ignored_;

public:
  Symbols() {
    auto path = executable_path();
    if (path.empty())
      return;
    path += ".symbols";
    // This can run after C++ locale facets have been destroyed. Use buffered
    // C stdio so symbol resolution does not depend on iostream shutdown order.
    std::unique_ptr<std::FILE, decltype(&std::fclose)> input(
        open_trace_file(path, false), &std::fclose);
    if (!input)
      return;
    std::string line;
    char chunk[4096];
    while (std::fgets(chunk, sizeof(chunk), input.get())) {
      line += chunk;
      if (!line.ends_with('\n') && !std::feof(input.get()))
        continue;
      if (line.ends_with('\n'))
        line.pop_back();
      const auto record = std::move(line);
      line.clear();
      char *end = nullptr;
      const auto address =
          static_cast<Address>(std::strtoull(record.c_str(), &end, 16));
      if (end == record.c_str() || *end != ' ' || end[1] == '\0' ||
          end[2] != ' ')
        continue;
      const char type = end[1];
      if (type != 'T' && type != 't' && type != 'W' && type != 'w')
        continue;
      const std::string name(end + 3);
      if (name == "__cyg_profile_func_enter")
        anchor_ = address;
      auto [it, inserted] = names_.try_emplace(address, name);
      // Identical code folding can give a project function and a library
      // helper the same address. Keep the project function in that case.
      if (!inserted && it->second.utility) {
        Symbol alternative(name);
        if (!alternative.utility)
          it->second = std::move(alternative);
      }
    }
#ifndef OPENBUS_TRACE_DETAILED
    // A byte-addressed bitset gives constant-time filtering without symbol
    // lookups, allocation or clock reads in the hooks. Bound malformed maps.
    Address first = ~Address{0}, last = 0;
    for (const auto &[address, symbol] : names_)
      if (symbol.utility) {
        first = std::min(first, address);
        last = std::max(last, address);
      }
    if (anchor_ && first <= last && last - first < 512 * 1024 * 1024) {
      ignored_base_ = first;
      ignored_.resize((last - first) / 8 + 1);
      for (const auto &[address, symbol] : names_)
        if (symbol.utility) {
          const auto bit = address - first;
          ignored_[bit / 8] |= static_cast<unsigned char>(1u << (bit % 8));
        }
    }
#endif
  }

  bool ignored(Address function) const noexcept {
    const auto bit = function -
                     reinterpret_cast<Address>(&__cyg_profile_func_enter) +
                     anchor_ - ignored_base_;
    return bit / 8 < ignored_.size() && (ignored_[bit / 8] & (1u << (bit % 8)));
  }

  const Symbol &name(Address function) {
    const auto address =
        anchor_
            ? function - reinterpret_cast<Address>(&__cyg_profile_func_enter) +
                  anchor_
            : function;
    auto found = names_.find(address);
    if (found != names_.end())
      return found->second;
    char label[2 + sizeof(Address) * 2 + 1];
    std::snprintf(label, sizeof(label), "0x%llx",
                  static_cast<unsigned long long>(address));
    return names_.try_emplace(address, label).first->second;
  }
};

class Writer {
  std::mutex mutex_;
  std::FILE *file_ = nullptr;
  std::FILE *spool_ = nullptr;
  bool first_ = true;
  Symbols *symbols_ = nullptr;
  const Symbols *utility_filter_ = nullptr;
  const unsigned long pid_ = process_id();

public:
  const std::int64_t epoch = now_ns();
  std::atomic<unsigned> next_thread{1};
  std::atomic<std::uint64_t> suppressed_repeats{0};
  std::atomic<bool> enabled{false};

  Writer() {
#if defined(_MSC_VER)
    wchar_t *value = nullptr;
    std::size_t size = 0;
    _wdupenv_s(&value, &size, L"OPENBUS_TRACE_FILE");
    const std::unique_ptr<wchar_t, decltype(&std::free)> owned(value,
                                                               &std::free);
    const auto *configured = owned.get();
    if (configured && std::wstring_view(configured) == L"off")
      return;
#elif defined(_WIN32)
    const wchar_t *configured = _wgetenv(L"OPENBUS_TRACE_FILE");
    if (configured && std::wstring_view(configured) == L"off")
      return;
#else
    const char *configured = std::getenv("OPENBUS_TRACE_FILE");
    if (configured && std::string_view(configured) == "off")
      return;
#endif
    const auto path =
        configured && *configured
            ? std::filesystem::path(configured)
            : std::filesystem::path("openbus-trace-" + std::to_string(pid_) +
                                    ".json");
    file_ = open_trace_file(path, true);
    if (!file_) {
      std::fprintf(stderr, "OpenBus: cannot open function trace output\n");
      return;
    }
    // Store compact timing records during execution and defer JSON
    // formatting and name resolution until shutdown.
#if defined(_MSC_VER)
    tmpfile_s(&spool_);
#else
    spool_ = std::tmpfile();
#endif
    if (spool_)
      std::setvbuf(spool_, nullptr, _IOFBF, 256 * 1024);
    std::setvbuf(file_, nullptr, _IOFBF, 256 * 1024);
    std::fputs("{\"traceEvents\":[\n", file_);
#ifndef OPENBUS_TRACE_DETAILED
    // The immutable filter must be available before timing any utility call.
    try {
      symbols_ = new Symbols;
      utility_filter_ = symbols_;
    } catch (...) {
      std::fprintf(stderr, "OpenBus: cannot initialize trace symbol filter\n");
    }
#endif
    enabled.store(true, std::memory_order_relaxed);
  }

  bool ignored(Address function) const noexcept {
#ifdef OPENBUS_TRACE_DETAILED
    return false;
#else
    return utility_filter_ && utility_filter_->ignored(function);
#endif
  }

  void write_json(unsigned thread, const Event *events, std::size_t count) {
    if (!symbols_)
      symbols_ = new Symbols;
    for (std::size_t i = 0; i < count; ++i) {
      const auto &event = events[i];
      const auto &symbol = symbols_->name(event.function);
      std::fprintf(
          file_,
          "%s{\"name\":%s,\"cat\":\"function\",\"ph\":\"X\",\"pid\":%"
          "lu,\"tid\":%u,"
          "\"ts\":%lld.%03lld,\"dur\":%lld.%03lld,\"args\":{\"signature\":%s}}",
          first_ ? "" : ",\n", symbol.name.c_str(), pid_, thread,
          static_cast<long long>(event.start / 1000),
          static_cast<long long>(event.start % 1000),
          static_cast<long long>(event.duration / 1000),
          static_cast<long long>(event.duration % 1000),
          symbol.signature.c_str());
      first_ = false;
    }
  }

  void write(unsigned thread, const Event *events, std::size_t count) {
    if (count == 0)
      return;
    std::lock_guard lock(mutex_);
    if (!file_)
      return;
    if (spool_) {
      if (std::fwrite(&thread, sizeof(thread), 1, spool_) != 1 ||
          std::fwrite(&count, sizeof(count), 1, spool_) != 1 ||
          std::fwrite(events, sizeof(Event), count, spool_) != count) {
        std::fprintf(stderr, "OpenBus: function trace buffer write failed\n");
        enabled.store(false, std::memory_order_relaxed);
      }
    } else {
      write_json(thread, events, count);
    }
  }

  void close() noexcept {
    enabled.store(false, std::memory_order_relaxed);
    std::lock_guard lock(mutex_);
    if (!file_)
      return;
    if (spool_) {
      std::rewind(spool_);
      Event events[batch_capacity];
      unsigned thread;
      std::size_t count;
      try {
        while (std::fread(&thread, sizeof(thread), 1, spool_) == 1 &&
               std::fread(&count, sizeof(count), 1, spool_) == 1 &&
               count <= batch_capacity &&
               std::fread(events, sizeof(Event), count, spool_) == count) {
          write_json(thread, events, count);
        }
      } catch (...) {
        std::fprintf(stderr, "OpenBus: function trace conversion failed\n");
      }
      std::fclose(spool_);
      spool_ = nullptr;
    }
    std::fprintf(file_,
                 "\n],\"displayTimeUnit\":\"ns\","
                 "\"openbusSuppressedRepeatedSpans\":%llu}\n",
                 static_cast<unsigned long long>(
                     suppressed_repeats.load(std::memory_order_relaxed)));
    const bool failed = std::ferror(file_) != 0;
    if (std::fclose(file_) != 0 || failed)
      std::fprintf(stderr, "OpenBus: function trace write failed\n");
    file_ = nullptr;
    // Like the writer, the focused symbol filter survives late thread exits.
    if (!utility_filter_) {
      delete symbols_;
      symbols_ = nullptr;
    }
  }
};

// All hot-path state is thread-local. No allocation, symbol lookup or lock is
// needed to discard a short function; only complete events fill the batch.
struct RepeatSlot {
  Address function = 0;
  std::uint64_t frame = 0;
  std::uint64_t count = 0;
};
struct ThreadState {
  Writer *writer = nullptr;
  unsigned id = 0;
  std::size_t depth = 0;
  std::size_t overflow = 0;
  std::size_t count = 0;
  std::uint64_t suppressed = 0;
  Frame stack[stack_capacity];
  Event events[batch_capacity];
  RepeatSlot repeats[repeat_slots];
  bool busy = false;
  bool finalized = false;
  bool initialized = false;
  std::uint64_t generation = 0;
};
constinit thread_local ThreadState thread{};
constinit std::atomic<Writer *> output{nullptr};
// Even generations are capture windows; odd generations suppress tracing.
// Generation zero is the existing continuous mode.
constinit std::atomic<std::uint64_t> capture_generation{0};
constinit std::atomic<std::uint64_t> current_frame{0};
#ifdef OPENBUS_TRACE_DETAILED
std::uint64_t repeat_limit = 0;
#else
std::uint64_t repeat_limit = 8;
#endif
std::uint64_t frame_interval = 1;
std::uint64_t frame_index = 0;
unsigned frame_nesting = 0;

void flush(ThreadState &state) noexcept {
  if (!state.writer)
    return;
  state.writer->suppressed_repeats.fetch_add(state.suppressed,
                                             std::memory_order_relaxed);
  state.suppressed = 0;
  if (!state.count)
    return;
  // Instrumented weak inline definitions may be shared with the runtime.
  // Suppress any such re-entry while the profiler does its own work.
  const bool was_busy = state.busy;
  state.busy = true;
  try {
    state.writer->write(state.id, state.events, state.count);
  } catch (...) {
    std::fprintf(stderr, "OpenBus: cannot write function trace events\n");
    state.writer->enabled.store(false, std::memory_order_relaxed);
  }
  state.count = 0;
  state.busy = was_busy;
}

struct ThreadFinalizer {
  ~ThreadFinalizer() {
    flush(thread);
    thread.finalized = true;
  }
};
thread_local ThreadFinalizer finalizer;

void finish() noexcept {
  thread.busy = true;
  flush(thread);
  if (auto *writer = output.load(std::memory_order_acquire))
    writer->close();
}

// Register before ordinary static constructors so their destructors can also
// emit events during an orderly process shutdown.
__attribute__((constructor(101))) void register_finalizer() {
#if defined(_MSC_VER)
  char *frame_text = nullptr, *repeat_text = nullptr;
  std::size_t size = 0;
  _dupenv_s(&frame_text, &size, "OPENBUS_TRACE_EVERY_N_FRAMES");
  _dupenv_s(&repeat_text, &size, "OPENBUS_TRACE_SPANS_PER_FRAME");
#else
  const auto *frame_text = std::getenv("OPENBUS_TRACE_EVERY_N_FRAMES");
  const auto *repeat_text = std::getenv("OPENBUS_TRACE_SPANS_PER_FRAME");
#endif
  if (const auto *text = frame_text) {
    errno = 0;
    char *end = nullptr;
    const auto value = std::strtoull(text, &end, 10);
    if (text[0] >= '0' && text[0] <= '9' && end && *end == '\0' &&
        errno != ERANGE && value >= 1) {
      frame_interval = value;
      if (value > 1)
        capture_generation.store(1, std::memory_order_relaxed);
    } else {
      std::fprintf(stderr, "OpenBus: invalid OPENBUS_TRACE_EVERY_N_FRAMES; "
                           "tracing every frame.\n");
    }
  }
  if (const auto *text = repeat_text) {
    errno = 0;
    char *end = nullptr;
    const auto value = std::strtoull(text, &end, 10);
    if (text[0] >= '0' && text[0] <= '9' && end && *end == '\0' &&
        errno != ERANGE)
      repeat_limit = value;
    else
      std::fprintf(stderr, "OpenBus: invalid OPENBUS_TRACE_SPANS_PER_FRAME; "
                           "using the build default.\n");
  }
#if defined(_MSC_VER)
  std::free(frame_text);
  std::free(repeat_text);
#endif
  std::atexit(finish);
}

Writer *initialize() {
  // Intentionally process-lifetime storage, since instrumented static
  // destructors may still run after normal C++ object destruction.
  static Writer *const writer = [] {
    auto *value = new Writer;
    output.store(value, std::memory_order_release);
    return value;
  }();
  return writer;
}

bool ready(ThreadState &state) noexcept {
  if (state.initialized)
    return state.writer &&
           state.writer->enabled.load(std::memory_order_relaxed);
  state.initialized = true;
  try {
    state.writer = initialize();
    state.id =
        state.writer->next_thread.fetch_add(1, std::memory_order_relaxed);
    (void)finalizer;
  } catch (...) {
    std::fprintf(stderr, "OpenBus: cannot initialize function tracing\n");
  }
  return state.writer && state.writer->enabled.load(std::memory_order_relaxed);
}
// Bound repeated short events per function and thread. A fixed table avoids
// allocating or resolving symbols in instrumented hot paths. On collisions
// or saturation, retain the event rather than suppress an unrelated function.
bool keep_event(ThreadState &state, Address function,
                std::int64_t elapsed) noexcept {
  if (!repeat_limit || elapsed >= preserve_slow_ns)
    return true;
  const auto frame = current_frame.load(std::memory_order_relaxed);
  if (!frame)
    return true;
  const auto hash = (function >> 4) * std::uint64_t{11400714819323198485ull};
  for (std::size_t probe = 0; probe < 8; ++probe) {
    auto &slot = state.repeats[(hash + probe) % repeat_slots];
    if (slot.frame != frame) {
      slot = {function, frame, 1};
      return true;
    }
    if (slot.function == function) {
      if (slot.count >= repeat_limit) {
        ++state.suppressed;
        return false;
      }
      ++slot.count;
      return true;
    }
  }
  return true;
}
} // namespace

bool begin_frame() noexcept {
  if (frame_nesting++ != 0)
    return false;
  const auto index = frame_index++;
  current_frame.store(index + 1, std::memory_order_release);
  if (frame_interval > 1 && index % frame_interval == 0)
    capture_generation.fetch_add(1, std::memory_order_acq_rel);
  return true;
}
void end_frame(bool outer) noexcept {
  --frame_nesting;
  if (outer) {
    if (frame_interval > 1 &&
        !(capture_generation.load(std::memory_order_relaxed) & 1))
      capture_generation.fetch_add(1, std::memory_order_acq_rel);
    current_frame.store(0, std::memory_order_release);
  }
}

void enter(Address function, Address call_frame) noexcept {
  auto &state = thread;
  const auto generation = capture_generation.load(std::memory_order_acquire);
  if (state.generation != generation) {
    state.depth = state.overflow = 0;
    state.generation = generation;
  }
  if (generation & 1)
    return;
  if (state.busy)
    return;
  state.busy = true;
  if (ready(state) && !state.writer->ignored(function)) {
    if constexpr (recover_unwinding) {
      // Linux and Windows stacks grow downward. A sibling or ancestor's
      // frame indicates that any deeper entries have already unwound.
      while (state.depth &&
             state.stack[state.depth - 1].call_frame <= call_frame)
        --state.depth;
      if (state.depth < stack_capacity)
        state.overflow = 0;
    }
    if (state.depth == stack_capacity)
      ++state.overflow;
    else
      state.stack[state.depth++] = {function, now_ns(), call_frame};
  }
  state.busy = false;
}

void leave(Address function, Address call_frame) noexcept {
  auto &state = thread;
  const auto generation = capture_generation.load(std::memory_order_acquire);
  if (state.generation != generation) {
    state.depth = state.overflow = 0;
    state.generation = generation;
    return;
  }
  if (generation & 1)
    return;
  if (state.busy || !state.writer || !state.depth)
    return;
  if (state.overflow) {
    if (!recover_unwinding ||
        call_frame < state.stack[state.depth - 1].call_frame) {
      --state.overflow;
      return;
    }
    state.overflow = 0;
  }
  state.busy = true;
  if (state.writer->ignored(function)) {
    state.busy = false;
    return;
  }
  const auto end = now_ns();
  // Recover if a compiler omits an exit hook during exception unwinding.
  auto depth = state.depth;
  while (depth && (state.stack[depth - 1].function != function ||
                   (recover_unwinding &&
                    state.stack[depth - 1].call_frame != call_frame)))
    --depth;
  if (depth) {
    const auto frame = state.stack[depth - 1];
    state.depth = depth - 1;
    const auto elapsed = end - frame.start;
    if (elapsed >= minimum_duration_ns &&
        state.writer->enabled.load(std::memory_order_relaxed) &&
        keep_event(state, function, elapsed)) {
      state.events[state.count++] = {
          function, frame.start - state.writer->epoch, elapsed};
      if (state.count == batch_capacity || state.finalized)
        flush(state);
    }
  }
  state.busy = false;
}
} // namespace openbus::trace

extern "C" void __cyg_profile_func_enter(void *function, void *) noexcept {
#ifdef __clang__
  const auto frame =
      reinterpret_cast<std::uintptr_t>(__builtin_frame_address(1));
#else
  constexpr std::uintptr_t frame = 0;
#endif
  openbus::trace::enter(reinterpret_cast<std::uintptr_t>(function), frame);
}
extern "C" void __cyg_profile_func_exit(void *function, void *) noexcept {
#ifdef __clang__
  const auto frame =
      reinterpret_cast<std::uintptr_t>(__builtin_frame_address(1));
#else
  constexpr std::uintptr_t frame = 0;
#endif
  openbus::trace::leave(reinterpret_cast<std::uintptr_t>(function), frame);
}
