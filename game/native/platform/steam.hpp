#pragma once

namespace openbus::platform {
// Keeps the optional Steam connection alive for the desktop session.
class SteamSession {
public:
  SteamSession();
  ~SteamSession();
  SteamSession(const SteamSession &) = delete;
  SteamSession &operator=(const SteamSession &) = delete;
private:
  void *library_ = nullptr;
  void (*shutdown_)() = nullptr;
};
}
