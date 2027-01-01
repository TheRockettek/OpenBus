#include "metar.hpp"
#include <memory>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#elif defined(OPENBUS_HAS_CURL)
#include <curl/curl.h>
#endif

namespace openbus::platform {
std::string metar_report(const std::string &code) {
  if (code.size() != 4 ||
      code.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") !=
          code.npos)
    throw std::invalid_argument("Invalid station code");
  const std::string path = "/data/observations/metar/stations/" + code + ".TXT";
  std::string body;
  const std::runtime_error error("NOAA observation unavailable");
#ifdef _WIN32
  auto handle = [&](HINTERNET value) {
    if (!value)
      throw error;
    return std::unique_ptr<void, decltype(&WinHttpCloseHandle)>(
        value, WinHttpCloseHandle);
  };
  auto client = handle(WinHttpOpen(
      L"OpenBus", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0));
  WinHttpSetTimeouts(client.get(), 4000, 4000, 4000, 6000);
  auto server = handle(WinHttpConnect(client.get(), L"tgftp.nws.noaa.gov",
                                      INTERNET_DEFAULT_HTTPS_PORT, 0));
  auto request = handle(WinHttpOpenRequest(
      server.get(), L"GET", std::wstring(path.begin(), path.end()).c_str(),
      nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH));
  DWORD status{}, size = sizeof(status);
  if (!WinHttpSendRequest(request.get(), nullptr, 0, nullptr, 0, 0, 0) ||
      !WinHttpReceiveResponse(request.get(), nullptr) ||
      !WinHttpQueryHeaders(
          request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
          nullptr, &status, &size, nullptr) ||
      status != 200)
    throw error;
  for (;;) {
    char bytes[1024];
    DWORD n{};
    if (!WinHttpReadData(request.get(), bytes, sizeof(bytes), &n) ||
        body.size() + n > 8192)
      throw error;
    if (!n)
      break;
    body.append(bytes, n);
  }
#elif defined(OPENBUS_HAS_CURL)
  static const auto init = curl_global_init(CURL_GLOBAL_DEFAULT);
  if (init != CURLE_OK)
    throw error;
  std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> client(curl_easy_init(),
                                                             curl_easy_cleanup);
  if (!client)
    throw error;
  auto append =
      +[](char *data, size_t size, size_t count, void *dest) -> size_t {
    auto &out = *static_cast<std::string *>(dest);
    if (out.size() + size * count > 8192)
      return 0;
    out.append(data, size * count);
    return size * count;
  };
  body.reserve(8192);
  curl_easy_setopt(client.get(), CURLOPT_URL,
                   ("https://tgftp.nws.noaa.gov" + path).c_str());
  curl_easy_setopt(client.get(), CURLOPT_TIMEOUT, 12L);
  curl_easy_setopt(client.get(), CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(client.get(), CURLOPT_FAILONERROR, 1L);
  curl_easy_setopt(client.get(), CURLOPT_WRITEFUNCTION, append);
  curl_easy_setopt(client.get(), CURLOPT_WRITEDATA, &body);
  if (curl_easy_perform(client.get()) != CURLE_OK)
    throw error;
#else
  throw std::runtime_error("METAR requires libcurl at build time");
#endif
  return body;
}
} // namespace openbus::platform
