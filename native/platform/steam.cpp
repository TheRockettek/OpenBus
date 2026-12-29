#include "steam.hpp"
#include "platform.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace openbus::platform {
namespace {
namespace fs = std::filesystem;
void *open_library(const fs::path &path) {
#ifdef _WIN32
  return reinterpret_cast<void *>(LoadLibraryW(path.c_str()));
#else
  return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
}
#ifdef _WIN32
void *open_windows_library(DWORD &error) {
  const auto redistributable = fs::path(
      L"third_party/steamworks/redistributable_bin/win64/steam_api64.dll");
  std::wstring executable(32768, L'\0');
  const auto length = GetModuleFileNameW(nullptr, executable.data(),
                                         static_cast<DWORD>(executable.size()));
  const auto try_file = [&](const fs::path &file) -> void * {
    std::error_code status;
    if (!fs::is_regular_file(file, status))
      return nullptr;
    auto *library = open_library(file);
    if (!library)
      error = GetLastError();
    return library;
  };
  if (length && length < executable.size()) {
    executable.resize(length);
    auto folder = fs::path(executable).parent_path();
    // The executable may be in any of the normal or traced build folders.
    // Prefer its packaged library, then the SDK in a local development
    // checkout.
    if (auto *library = try_file(folder / L"steam_api64.dll"))
      return library;
    while (!folder.empty()) {
      if (auto *library = try_file(folder / redistributable))
        return library;
      const auto parent = folder.parent_path();
      if (auto *library = try_file(parent / L"OpenBusTest" / redistributable))
        return library;
      if (parent == folder)
        break;
      folder = parent;
    }
  }
  // Preserve the usual Windows loader search for independently installed SDKs.
  auto *library = open_library(L"steam_api64.dll");
  if (!library && !error)
    error = GetLastError();
  return library;
}
#endif
void *symbol(void *library, const char *name) {
#ifdef _WIN32
  return reinterpret_cast<void *>(
      GetProcAddress(static_cast<HMODULE>(library), name));
#else
  return dlsym(library, name);
#endif
}
void close_library(void *library) {
#ifdef _WIN32
  FreeLibrary(static_cast<HMODULE>(library));
#else
  dlclose(library);
#endif
}
} // namespace

SteamSession::SteamSession() {
  const auto override_path = environment_path("OPENBUS_STEAM_API_PATH");
#ifdef _WIN32
  DWORD loader_error = 0;
  if (!override_path.empty()) {
    library_ = open_library(override_path);
    if (!library_)
      loader_error = GetLastError();
  } else
    library_ = open_windows_library(loader_error);
#else
  if (!override_path.empty())
    library_ = open_library(override_path);
  else {
    library_ = open_library("libsteam_api.so");
    if (!library_) {
      if (const auto home = environment_path("HOME"); !home.empty()) {
#if defined(__aarch64__)
        const auto path =
            home / "OpenBusTest/third_party/steamworks/redistributable_bin/"
                   "linuxarm64/libsteam_api.so";
#else
        const auto path =
            home / "OpenBusTest/third_party/steamworks/redistributable_bin/"
                   "linux64/libsteam_api.so";
#endif
        library_ = open_library(path);
      }
    }
  }
#endif
  if (!library_) {
    std::cerr << "OpenBus: Steam library unavailable";
#ifdef _WIN32
    std::cerr << " (Windows loader error " << loader_error
              << "; provide 64-bit steam_api64.dll or OPENBUS_STEAM_API_PATH)";
#endif
    std::cerr << "; continuing without Steam.\n";
    return;
  }
  using Init = bool (*)();
  // Steamworks exposes a flat initializer with a 1024-byte error buffer.
  using InitFlat = int (*)(char *);
  auto init_flat =
      reinterpret_cast<InitFlat>(symbol(library_, "SteamAPI_InitFlat"));
  auto init = reinterpret_cast<Init>(symbol(library_, "SteamAPI_InitSafe"));
  shutdown_ =
      reinterpret_cast<void (*)()>(symbol(library_, "SteamAPI_Shutdown"));
  if ((!init_flat && !init) || !shutdown_) {
    std::cerr << "OpenBus: Steam library is incompatible; continuing without "
                 "Steam.\n";
    close_library(library_);
    library_ = nullptr;
    shutdown_ = nullptr;
    return;
  }
#ifdef _WIN32
  _putenv_s("SteamAppId", "252530");
  _putenv_s("SteamGameId", "252530");
#else
  setenv("SteamAppId", "252530", 1);
  setenv("SteamGameId", "252530", 1);
#endif
  char error[1024] = {};
  const bool initialized = init_flat ? init_flat(error) == 0 : init();
  if (!initialized) {
    std::cerr << "OpenBus: Steam initialization failed";
    if (*error)
      std::cerr << " (" << error << ")";
    std::cerr << "; continuing without Steam.\n";
    close_library(library_);
    library_ = nullptr;
    shutdown_ = nullptr;
  } else {
    std::cerr << "OpenBus: connected to Steam as OMSI 2 (252530).\n";
  }
}
SteamSession::~SteamSession() {
  if (shutdown_)
    shutdown_();
  if (library_)
    close_library(library_);
}
} // namespace openbus::platform
