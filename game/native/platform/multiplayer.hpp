#pragma once
#include <string>

namespace openbus::platform {
// Blocking exchange for the dedicated multiplayer worker. Never follows
// redirects.
std::string exchange_presence(const std::string &origin,
                              const std::string &token, const std::string &pose,
                              bool leave);
} // namespace openbus::platform
