#include <cstdlib>
#include <fstream>
#include <string_view>
extern "C" bool SteamAPI_InitSafe() {
  std::ofstream out(std::getenv("OPENBUS_STEAM_TEST_LOG"), std::ios::app);
  const char *app = std::getenv("SteamAppId");
  const char *game = std::getenv("SteamGameId");
  out << "init " << (app ? app : "missing") << ' ' << (game ? game : "missing") << '\n';
  return std::string_view(std::getenv("OPENBUS_STEAM_TEST_RESULT")) == "success";
}
extern "C" void SteamAPI_Shutdown() {
  std::ofstream(std::getenv("OPENBUS_STEAM_TEST_LOG"), std::ios::app) << "shutdown\n";
}
