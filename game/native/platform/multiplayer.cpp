#include "multiplayer.hpp"
#include <memory>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#elif defined(OPENBUS_HAS_CURL)
#include <curl/curl.h>
#endif

namespace openbus::platform {
std::string exchange_presence(const std::string &origin,
                              const std::string &token, const std::string &pose,
                              bool leave) {
  const auto endpoint = "POST " + origin + "/api/v1/drive";
  std::string body;
  const std::string type = "Content-Type: application/x-openbus";
  const std::string timing = "X-OpenBus-Timing: 1";
  const std::string session = "X-OpenBus-Session: " + token;
  const std::string closing = "X-OpenBus-Leave: 1";
#ifdef _WIN32
  const auto failure = [&](const char *stage) {
    const auto code = GetLastError();
    return std::runtime_error(endpoint + " failed during " + stage +
                              " (WinHTTP " + std::to_string(code) + ")");
  };
  const auto handle = [&](HINTERNET h) {
    if (!h)
      throw failure("request setup");
    return std::unique_ptr<void, decltype(&WinHttpCloseHandle)>(
        h, WinHttpCloseHandle);
  };
  const std::wstring url(origin.begin(), origin.end());
  URL_COMPONENTS parts{};
  parts.dwStructSize = sizeof(parts);
  parts.dwHostNameLength = DWORD(-1);
  if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts))
    throw failure("URL parsing");
  const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
  // Reuse the worker's connection pool across position samples.
  thread_local auto client = handle(WinHttpOpen(
      L"OpenBus", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0));
  if (!WinHttpSetTimeouts(client.get(), 1500, 1500, 1500, 1500))
    throw failure("timeout setup");
  auto server =
      handle(WinHttpConnect(client.get(), host.c_str(), parts.nPort, 0));
  auto req = handle(WinHttpOpenRequest(
      server.get(), L"POST", L"/api/v1/drive", nullptr, nullptr, nullptr,
      parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
  DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER, status{},
        size = sizeof(status);
  const auto headers = type + "\r\n" + timing + "\r\n" + session + "\r\n" +
                       (leave ? closing + "\r\n" : "");
  const std::wstring wide(headers.begin(), headers.end());
  const auto bytes = static_cast<DWORD>(pose.size());
  if (!WinHttpSetOption(req.get(), WINHTTP_OPTION_REDIRECT_POLICY, &policy,
                        sizeof(policy)))
    throw failure("redirect setup");
  if (!WinHttpSendRequest(req.get(), wide.c_str(), DWORD(-1),
                          const_cast<char *>(pose.data()), bytes, bytes, 0))
    throw failure("send");
  if (!WinHttpReceiveResponse(req.get(), nullptr))
    throw failure("receive");
  if (!WinHttpQueryHeaders(
          req.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
          nullptr, &status, &size, nullptr))
    throw failure("status lookup");
  if (status == 410)
    return {};
  if (status != (leave ? 204u : 200u))
    throw std::runtime_error(endpoint + " returned HTTP " +
                             std::to_string(status));
  for (;;) {
    char buffer[4096];
    DWORD n{};
    if (!WinHttpReadData(req.get(), buffer, sizeof(buffer), &n))
      throw failure("response read");
    if (body.size() + n > 65536)
      throw std::runtime_error(endpoint + " response exceeds 65536 bytes");
    if (!n)
      break;
    body.append(buffer, n);
  }
#elif defined(OPENBUS_HAS_CURL)
  static const auto init = curl_global_init(CURL_GLOBAL_DEFAULT);
  if (init != CURLE_OK)
    throw std::runtime_error(endpoint + " libcurl initialization failed");
  thread_local std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> client(
      curl_easy_init(), curl_easy_cleanup);
  if (!client)
    throw std::runtime_error(endpoint + " libcurl setup failed");
  curl_slist *headers = nullptr;
  headers = curl_slist_append(headers, type.c_str());
  headers = curl_slist_append(headers, timing.c_str());
  if (!token.empty())
    headers = curl_slist_append(headers, session.c_str());
  if (leave)
    headers = curl_slist_append(headers, closing.c_str());
  std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> guard(
      headers, curl_slist_free_all);
  const auto append =
      +[](char *data, size_t size, size_t count, void *dst) -> size_t {
    auto &out = *static_cast<std::string *>(dst);
    if (size * count > 65536 - out.size())
      return 0;
    out.append(data, size * count);
    return size * count;
  };
  body.reserve(65536);
  auto *curl = client.get();
  curl_easy_reset(curl);
  const auto url = origin + "/api/v1/drive";
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 2500L);
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
  curl_easy_setopt(curl, CURLOPT_POSTFIELDS, pose.c_str());
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, append);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
  long status{};
  auto result = curl_easy_perform(curl);
  if (result == CURLE_OK)
    result = curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
  if (result != CURLE_OK)
    throw std::runtime_error(endpoint +
                             " failed: " + curl_easy_strerror(result));
  if (status == 410)
    return {};
  if (status != (leave ? 204 : 200))
    throw std::runtime_error(endpoint + " returned HTTP " +
                             std::to_string(status));
#else
  (void)origin;
  (void)pose;
  (void)leave;
  (void)closing;
  (void)type;
  (void)session;
  throw std::runtime_error(endpoint + " requires libcurl at build time");
#endif
  return body;
}
} // namespace openbus::platform
