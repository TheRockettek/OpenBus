#include "platform.hpp"
#include "frame_thread.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <random>
#include <stdexcept>
#include <system_error>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
// MinGW's shell headers require the Win32 declarations first.
#include <windows.h>

#include <shellapi.h>
#include <shlobj.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace openbus::platform {
#ifdef _WIN32
namespace {
std::atomic<unsigned> desktop_hosts{};

std::vector<ULONG> frame_processors() {
  DWORD_PTR allowed{}, system{};
  if (environment_path("OPENBUS_FRAME_CACHE") == "0" ||
      GetActiveProcessorGroupCount() != 1 ||
      !GetProcessAffinityMask(GetCurrentProcess(), &allowed, &system))
    return {};
  DWORD bytes{};
  GetLogicalProcessorInformation(nullptr, &bytes);
  using Info = SYSTEM_LOGICAL_PROCESSOR_INFORMATION;
  std::vector<Info> topology(bytes / sizeof(Info));
  if (topology.empty() || bytes % sizeof(Info) ||
      !GetLogicalProcessorInformation(topology.data(), &bytes))
    return {};
  std::vector<CacheDomain> caches;
  for (const auto &info : topology)
    if (info.Relationship == RelationCache && info.Cache.Level == 3 &&
        info.Cache.Type == CacheUnified) {
      const auto cores = std::ranges::count_if(topology, [&](const Info &core) {
        return core.Relationship == RelationProcessorCore &&
               (core.ProcessorMask & info.ProcessorMask) != 0;
      });
      caches.push_back(
          {info.ProcessorMask, info.Cache.Size, static_cast<unsigned>(cores)});
    }
  const auto mask = frame_cache(caches, allowed, system);
  if (!mask)
    return {};
  ULONG size{};
  GetSystemCpuSetInformation(nullptr, 0, &size, GetCurrentProcess(), 0);
  std::vector<std::byte> buffer(size);
  if (buffer.empty() ||
      !GetSystemCpuSetInformation(
          reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buffer.data()), size,
          &size, GetCurrentProcess(), 0))
    return {};
  std::uint64_t members{};
  std::vector<ULONG> ids;
  // The API returns variable-length records. A reserved or parked core
  // may reflect a deliberate user or power-management decision.
  for (std::size_t offset = 0; offset < size;) {
    SYSTEM_CPU_SET_INFORMATION record{};
    if (size - offset < sizeof(record))
      return {};
    std::memcpy(&record, buffer.data() + offset, sizeof(record));
    if (record.Size < sizeof(record) || record.Size > size - offset)
      return {};
    offset += record.Size;
    if (record.Type != CpuSetInformation)
      continue;
    const auto &cpu = record.CpuSet;
    if (cpu.Group || cpu.LogicalProcessorIndex >= 64)
      return {};
    const auto bit = std::uint64_t{1} << cpu.LogicalProcessorIndex;
    if (bit & mask) {
      if (cpu.Allocated || cpu.Parked)
        return {};
      members |= bit;
      ids.push_back(cpu.Id);
    }
  }
  if (members != mask)
    return {};
  return ids;
}
} // namespace
#endif

FrameThread::FrameThread(Role role) noexcept : host(role == Role::Host) {
#ifdef _WIN32
  // Headless simulation and content tools retain normal scheduling.
  if (!host && desktop_hosts.load(std::memory_order_relaxed) == 0)
    return;
  try {
    static const auto ids = frame_processors();
    ULONG count{};
    GROUP_AFFINITY group{};
    DWORD_PTR allowed{}, system{};
    if (!ids.empty() &&
        GetProcessAffinityMask(GetCurrentProcess(), &allowed, &system) &&
        allowed == system &&
        GetThreadGroupAffinity(GetCurrentThread(), &group) &&
        group.Mask == allowed &&
        GetProcessDefaultCpuSets(GetCurrentProcess(), nullptr, 0, &count) &&
        count == 0 &&
        GetThreadSelectedCpuSets(GetCurrentThread(), nullptr, 0, &count) &&
        count == 0)
      selected =
          SetThreadSelectedCpuSets(GetCurrentThread(), ids.data(),
                                   static_cast<ULONG>(ids.size())) != FALSE;
    if (selected && host)
      ++desktop_hosts;
  } catch (...) {
    // Scheduling is a hint. A failed query must not disable rendering.
  }
#endif
}

FrameThread::~FrameThread() {
#ifdef _WIN32
  if (selected) {
    if (host)
      --desktop_hosts;
    SetThreadSelectedCpuSets(GetCurrentThread(), nullptr, 0);
  }
#endif
}

std::string utf8(const fs::path &p) {
  const auto value = p.generic_u8string();
  return {reinterpret_cast<const char *>(value.data()), value.size()};
}
fs::path path(std::string_view text) {
  return fs::path(std::u8string(reinterpret_cast<const char8_t *>(text.data()),
                                text.size()));
}
namespace {
#ifdef _WIN32
[[noreturn]] void fail(const char *message) {
  throw std::system_error(static_cast<int>(GetLastError()),
                          std::system_category(), message);
}
HANDLE native(std::intptr_t handle) { return reinterpret_cast<HANDLE>(handle); }
fs::path known_folder(REFKNOWNFOLDERID id) {
  PWSTR value = nullptr;
  if (FAILED(SHGetKnownFolderPath(id, 0, nullptr, &value)))
    return {};
  fs::path result(value);
  CoTaskMemFree(value);
  return result;
}
#else
[[noreturn]] void fail(const char *message) {
  throw std::system_error(errno, std::generic_category(), message);
}
#endif
bool equal_part(const fs::path &a, const fs::path &b) {
#ifdef _WIN32
  return a == b ||
         CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
#else
  return a == b;
#endif
}
fs::path unique_name(const fs::path &parent, std::string_view prefix) {
  std::random_device random;
  return parent / (std::string(prefix) + std::to_string(random()) + "-" +
                   std::to_string(random()));
}
} // namespace

bool within(const fs::path &root, const fs::path &candidate) {
  if (root.empty())
    return false;
  return std::mismatch(root.begin(), root.end(), candidate.begin(),
                       candidate.end(), equal_part)
             .first == root.end();
}
fs::path canonical(const fs::path &file, std::error_code &error) {
#ifdef _WIN32
  // MinGW's filesystem canonicalization can retain a symbolic link's
  // original name. Resolve the opened object before checking containment.
  const HANDLE handle =
      CreateFileW(file.c_str(), FILE_READ_ATTRIBUTES,
                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                  nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    error = {static_cast<int>(GetLastError()), std::system_category()};
    return {};
  }
  struct Close {
    HANDLE handle;
    ~Close() { CloseHandle(handle); }
  } close{handle};
  constexpr DWORD flags = FILE_NAME_NORMALIZED | VOLUME_NAME_DOS;
  // Most installation paths fit in a small stack buffer. Resolve them with
  // one handle query; retain the reported-size fallback for long paths.
  std::array<wchar_t, 512> local{};
  const auto capacity = static_cast<DWORD>(local.size());
  const DWORD written =
      GetFinalPathNameByHandleW(handle, local.data(), capacity, flags);
  if (!written) {
    error = {static_cast<int>(GetLastError()), std::system_category()};
    return {};
  }
  std::wstring result;
  if (written < capacity)
    result.assign(local.data(), written);
  else {
    result.resize(written);
    const DWORD count =
        GetFinalPathNameByHandleW(handle, result.data(), written, flags);
    if (!count || count >= written) {
      error = {
          static_cast<int>(count ? ERROR_INSUFFICIENT_BUFFER : GetLastError()),
          std::system_category()};
      return {};
    }
    result.resize(count);
  }
  // Keep the ordinary drive/UNC syntax used by the rest of the engine.
  if (result.starts_with(L"\\\\?\\UNC\\"))
    result = L"\\\\" + result.substr(8);
  else if (result.starts_with(L"\\\\?\\"))
    result.erase(0, 4);
  error.clear();
  return fs::path(result);
#else
  return fs::canonical(file, error);
#endif
}

fs::path canonical(const fs::path &file) {
  std::error_code error;
  auto result = platform::canonical(file, error);
  if (error)
    throw fs::filesystem_error("resolving existing path", file, error);
  return result;
}

fs::path environment_path(const char *name) {
#ifdef _WIN32
  const auto key = path(name).wstring();
  const DWORD length = GetEnvironmentVariableW(key.c_str(), nullptr, 0);
  if (!length)
    return {};
  std::wstring value(length, L'\0');
  const DWORD written =
      GetEnvironmentVariableW(key.c_str(), value.data(), length);
  if (!written || written >= length)
    return {};
  value.resize(written);
  return value;
#else
  const auto *value = std::getenv(name);
  return value ? fs::path(value) : fs::path{};
#endif
}
fs::path user_base(bool config) {
  auto base = environment_path(config ? "XDG_CONFIG_HOME" : "XDG_STATE_HOME");
  if (base.is_absolute())
    return base;
#ifdef _WIN32
  base = known_folder(FOLDERID_LocalAppData);
  return base.empty() ? base : base / "OpenBus" / (config ? "config" : "state");
#else
  base = environment_path("HOME");
  if (!base.is_absolute())
    return {};
  return base / (config ? ".config" : ".local/state");
#endif
}
std::vector<fs::path> steam_roots() {
#ifdef _WIN32
  std::vector<fs::path> roots;
  for (auto folder : {FOLDERID_ProgramFilesX86, FOLDERID_ProgramFiles}) {
    auto base = known_folder(folder);
    if (!base.empty())
      roots.push_back(base / "Steam");
  }
  for (auto key : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
    wchar_t value[32768]{};
    DWORD size = sizeof(value);
    const auto subkey = L"Software\\Valve\\Steam";
    for (auto name : {L"SteamPath", L"InstallPath"}) {
      size = sizeof(value);
      if (RegGetValueW(key, subkey, name, RRF_RT_REG_SZ, nullptr, value,
                       &size) == ERROR_SUCCESS)
        roots.emplace_back(value);
    }
  }
  return roots;
#else
  const auto home = environment_path("HOME");
  if (home.empty())
    return {};
  return {home / ".local/share/Steam", home / ".steam/steam",
          home / ".var/app/com.valvesoftware.Steam/.local/share/Steam"};
#endif
}
bool local_time(std::time_t now, std::tm &result) {
#ifdef _WIN32
  return localtime_s(&result, &now) == 0;
#else
  return localtime_r(&now, &result) != nullptr;
#endif
}
void set_environment(const char *name, const fs::path &value) {
#ifdef _WIN32
  // Keep CRT getenv in sync with the Win32 environment for in-process callers.
  const auto key = path(name).wstring();
  if (_wputenv_s(key.c_str(), value.c_str()) != 0)
    throw std::runtime_error("cannot set environment");
#else
  if ((value.empty() ? unsetenv(name) : setenv(name, value.c_str(), 1)) != 0)
    fail("setting environment");
#endif
}
Arguments::Arguments(int &argc, char **&argv) {
#ifdef _WIN32
  int count = 0;
  auto wide = CommandLineToArgvW(GetCommandLineW(), &count);
  if (!wide)
    fail("decoding command line");
  try {
    strings_.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
      const auto size =
          WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide[i], -1,
                              nullptr, 0, nullptr, nullptr);
      if (!size)
        fail("decoding command line argument");
      std::string text(static_cast<std::size_t>(size), '\0');
      if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide[i], -1,
                               text.data(), size, nullptr, nullptr))
        fail("decoding command line argument");
      text.pop_back();
      strings_.push_back(std::move(text));
    }
  } catch (...) {
    LocalFree(wide);
    throw;
  }
  LocalFree(wide);
  pointers_.reserve(strings_.size() + 1);
  for (auto &value : strings_)
    pointers_.push_back(value.data());
  pointers_.push_back(nullptr);
  argc = count;
  argv = pointers_.data();
  SetConsoleOutputCP(CP_UTF8);
#else
  (void)argc;
  (void)argv;
#endif
}
fs::path temporary_directory(const fs::path &parent, std::string_view prefix) {
  for (int i = 0; i < 128; ++i) {
    auto name = unique_name(parent, prefix);
    if (fs::create_directory(name))
      return name;
  }
  throw std::runtime_error("cannot create unique temporary directory");
}

DirectoryLock::DirectoryLock(const fs::path &directory, bool wait) {
#ifdef _WIN32
  // The lock file remains in the directory so waiters always lock the same
  // object.
  const auto file = directory / ".openbus.lock";
  HANDLE handle = CreateFileW(
      file.c_str(), GENERIC_READ | GENERIC_WRITE,
      FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
      FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (handle == INVALID_HANDLE_VALUE)
    fail("opening output directory lock");
  BY_HANDLE_FILE_INFORMATION info{};
  if (!GetFileInformationByHandle(handle, &info) ||
      (info.dwFileAttributes &
       (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) ||
      info.nNumberOfLinks != 1) {
    CloseHandle(handle);
    throw std::runtime_error("invalid output directory lock");
  }
  OVERLAPPED offset{};
  if (!LockFileEx(handle,
                  LOCKFILE_EXCLUSIVE_LOCK |
                      (wait ? 0 : LOCKFILE_FAIL_IMMEDIATELY),
                  0, 1, 0, &offset)) {
    const auto error = GetLastError();
    CloseHandle(handle);
    SetLastError(error);
    fail("locking output directory");
  }
  handle_ = reinterpret_cast<std::intptr_t>(handle);
#else
  const int fd = ::open(directory.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY);
  if (fd < 0)
    fail("opening output directory");
  while (::flock(fd, LOCK_EX | (wait ? 0 : LOCK_NB)) != 0) {
    if (errno == EINTR && wait)
      continue;
    const int error = errno;
    ::close(fd);
    errno = error;
    fail("locking output directory");
  }
  handle_ = fd;
#endif
}
DirectoryLock::~DirectoryLock() {
#ifdef _WIN32
  CloseHandle(native(handle_));
#else
  ::close(static_cast<int>(handle_));
#endif
}
void DirectoryLock::sync() const {
#ifndef _WIN32
  if (::fsync(static_cast<int>(handle_)) != 0)
    fail("syncing output directory");
#endif
}
namespace {
void publish_checked(const fs::path &source, const fs::path &destination,
                     bool replace, const std::function<void()> &validate) {
  if (validate)
    validate();
#ifdef _WIN32
  const DWORD flags =
      MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0);
  // A short-lived reader can share data access but deny replacement.
  // Only retry guarded replacements. Never remove the destination first.
  for (DWORD delay = 2;
       !MoveFileExW(source.c_str(), destination.c_str(), flags); delay *= 2) {
    const DWORD code = GetLastError();
    if (!replace || !validate || delay > 64 ||
        (code != ERROR_ACCESS_DENIED && code != ERROR_SHARING_VIOLATION))
      throw std::system_error(static_cast<int>(code), std::system_category(),
                              "publishing file");
    Sleep(delay);
    validate();
  }
#else
  const int result = replace
                         ? ::rename(source.c_str(), destination.c_str())
                         : ::renameat2(AT_FDCWD, source.c_str(), AT_FDCWD,
                                       destination.c_str(), RENAME_NOREPLACE);
  if (result != 0)
    fail("publishing file");
#endif
}
} // namespace
void publish(const fs::path &source, const fs::path &destination,
             bool replace) {
  publish_checked(source, destination, replace, {});
}
void write_atomic(const fs::path &destination, std::string_view bytes,
                  bool replace, const std::function<void()> &before_publish) {
  fs::path staged;
#ifdef _WIN32
  HANDLE handle = INVALID_HANDLE_VALUE;
  for (int i = 0; i < 128; ++i) {
    staged = unique_name(destination.parent_path(), ".openbus-tmp-");
    handle = CreateFileW(staged.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle != INVALID_HANDLE_VALUE)
      break;
    if (GetLastError() != ERROR_FILE_EXISTS &&
        GetLastError() != ERROR_ALREADY_EXISTS)
      fail("creating temporary file");
  }
  if (handle == INVALID_HANDLE_VALUE)
    fail("creating unique temporary file");
#else
  auto name = (destination.parent_path() / ".openbus-tmp-XXXXXX").string();
  int handle = ::mkstemp(name.data());
  if (handle < 0)
    fail("creating temporary file");
  staged = name;
#endif
  try {
    while (!bytes.empty()) {
#ifdef _WIN32
      DWORD count = 0;
      const auto size =
          static_cast<DWORD>(std::min<std::size_t>(bytes.size(), 1024 * 1024));
      if (!WriteFile(handle, bytes.data(), size, &count, nullptr) || !count)
        fail("writing temporary file");
#else
      const auto count = ::write(handle, bytes.data(), bytes.size());
      if (count < 0 && errno == EINTR)
        continue;
      if (count <= 0)
        fail("writing temporary file");
#endif
      bytes.remove_prefix(static_cast<std::size_t>(count));
    }
#ifdef _WIN32
    if (!FlushFileBuffers(handle))
      fail("flushing temporary file");
    const bool closed = CloseHandle(handle);
    handle = INVALID_HANDLE_VALUE;
    if (!closed)
      fail("closing temporary file");
#else
    if (::fsync(handle) != 0)
      fail("flushing temporary file");
    const int closed = ::close(handle);
    handle = -1;
    if (closed != 0)
      fail("closing temporary file");
#endif
    publish_checked(staged, destination, replace, before_publish);
  } catch (...) {
#ifdef _WIN32
    if (handle != INVALID_HANDLE_VALUE)
      CloseHandle(handle);
#else
    if (handle >= 0)
      ::close(handle);
#endif
    std::error_code error;
    fs::remove(staged, error);
    throw;
  }
}
} // namespace openbus::platform
