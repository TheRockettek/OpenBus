#include "steam.hpp"
#include <cstdlib>
#include <iostream>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace openbus::platform {
namespace {
void *open_library(const char *path) {
#ifdef _WIN32
  return reinterpret_cast<void *>(LoadLibraryA(path));
#else
  return dlopen(path, RTLD_NOW | RTLD_LOCAL);
#endif
}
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
  const char *override_path = std::getenv("OPENBUS_STEAM_API_PATH");
  if (override_path && *override_path)
    library_ = open_library(override_path);
  else {
#ifdef _WIN32
    library_ = open_library("steam_api64.dll");
#else
    library_ = open_library("libsteam_api.so");
    if (!library_) {
      if (const char *home = std::getenv("HOME")) {
#if defined(__aarch64__)
        const std::string path =
            std::string(home) +
            "/OpenBusTest/third_party/steamworks/redistributable_bin/"
            "linuxarm64/libsteam_api.so";
#else
        const std::string path = std::string(home) +
                                 "/OpenBusTest/third_party/steamworks/"
                                 "redistributable_bin/linux64/libsteam_api.so";
#endif
        library_ = open_library(path.c_str());
      }
    }
#endif
  }
  if (!library_) {
    std::cerr
        << "OpenBus: Steam library unavailable; continuing without Steam.\n";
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
