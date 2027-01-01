#include <cstdlib>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
namespace {
std::string environment(const char *name, const char *fallback = "") {
#if defined(_MSC_VER)
  char *value = nullptr;
  std::size_t size = 0;
  _dupenv_s(&value, &size, name);
  const std::unique_ptr<char, decltype(&std::free)> owned(value, &std::free);
  return value ? value : fallback;
#else
  const auto *value = std::getenv(name);
  return value ? value : fallback;
#endif
}
}
extern "C" bool SteamAPI_InitSafe() {
  std::ofstream out(environment("OPENBUS_STEAM_TEST_LOG"), std::ios::app);
  out << "init " << environment("SteamAppId", "missing") << ' '
      << environment("SteamGameId", "missing") << '\n';
  return environment("OPENBUS_STEAM_TEST_RESULT") == "success";
}
extern "C" void SteamAPI_Shutdown() {
  std::ofstream(environment("OPENBUS_STEAM_TEST_LOG"), std::ios::app) << "shutdown\n";
}

extern "C" int SteamAPI_InitFlat(char *error) {
  if (SteamAPI_InitSafe())
    return 0;
  const std::string_view message = "synthetic Steam failure";
  message.copy(error, message.size());
  error[message.size()] = '\0';
  return 1;
}
