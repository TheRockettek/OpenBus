#pragma once

#include "omsi.hpp"
#include "platform/platform.hpp"

#include <algorithm>
#include <ostream>

namespace openbus::app {
// Keep local installation paths out of portable inspection reports.
inline std::string report_path(const std::filesystem::path &root,
                               const std::filesystem::path &file) {
  if (!file.is_absolute())
    return platform::utf8(file);
  const auto local = file.lexically_relative(root);
  return platform::utf8(
      local.empty() || *local.begin() == ".." ? file.filename() : local);
}

inline std::string report_message(const std::filesystem::path &root,
                                  std::string message) {
  auto prefix = platform::utf8(root);
  if (!prefix.empty()) {
    const auto redact = [&] {
      for (auto at = message.find(prefix); at != message.npos;
           at = message.find(prefix, at + 6))
        message.replace(at, prefix.size(), "<game>");
    };
    redact();
    if constexpr (std::filesystem::path::preferred_separator == '\\') {
      std::replace(prefix.begin(), prefix.end(), '/', '\\');
      redact();
    }
  }
  return message;
}

inline void json_string(std::ostream &out, std::string_view text) {
  // Keep authored UTF-8. Malformed filenames are still safe to inspect.
  bool utf8 = true;
  try {
    (void)from_utf8(text);
  } catch (const std::exception &) {
    utf8 = false;
  }
  constexpr char hex[] = "0123456789abcdef";
  out << '"';
  for (char raw : text) {
    const auto c = static_cast<unsigned char>(raw);
    if (c == '\\' || c == '"')
      out << '\\' << raw;
    else if (c < 32 || (!utf8 && c >= 128))
      out << "\\u00" << hex[c >> 4] << hex[c & 15];
    else
      out << raw;
  }
  out << '"';
}

} // namespace openbus::app
