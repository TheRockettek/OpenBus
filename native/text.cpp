#include "omsi.hpp"

#include <algorithm>
#include <bit>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iconv.h>
#include <stdexcept>

namespace openbus {
namespace {
constexpr auto utf16 =
    std::endian::native == std::endian::little ? "UTF-16LE" : "UTF-16BE";

std::string convert(std::string_view data, const char *from, const char *to) {
  if (data.empty())
    return {};
  if (data.size() > 32 * 1024 * 1024)
    throw std::runtime_error("input text exceeds 32 MiB");
  std::string result(data.size() * 4 + 4, '\0');
  auto descriptor = iconv_open(to, from);
  if (descriptor == (iconv_t)-1)
    throw std::runtime_error("iconv cannot open this encoding");
  char *in = const_cast<char *>(data.data());
  char *out = result.data();
  auto left = data.size(), space = result.size();
  const auto status = iconv(descriptor, &in, &left, &out, &space);
  iconv_close(descriptor);
  if (status == std::size_t(-1)) {
    throw std::invalid_argument(std::string("invalid ") + from + " at byte " +
                                std::to_string(data.size() - left));
  }
  result.resize(result.size() - space);
  return result;
}
} // namespace

Text from_utf8(std::string_view text) {
  const auto bytes = convert(text, "UTF-8", utf16);
  Text out(bytes.size() / sizeof(char16_t), 0);
  if (!out.empty())
    std::memcpy(out.data(), bytes.data(), bytes.size());
  return out;
}

std::string to_utf8(std::u16string_view text) {
  if (text.empty())
    return {};
  return convert({reinterpret_cast<const char *>(text.data()),
                  text.size() * sizeof(char16_t)},
                 utf16, "UTF-8");
}

std::string read_text(const std::filesystem::path &file) {
  std::ifstream stream(file, std::ios::binary | std::ios::ate);
  if (!stream)
    throw std::runtime_error("cannot open " + file.string());
  const auto len = stream.tellg();
  if (len < 0 || len > 16 * 1024 * 1024)
    throw std::runtime_error("invalid file size for " + file.string());
  std::string data(static_cast<std::size_t>(len), '\0');
  if (!stream.seekg(0).read(data.data(), len))
    throw std::runtime_error("failed to read " + file.string());
  std::string_view bytes(data);
  if (bytes.starts_with("\xff\xfe"))
    return convert(bytes.substr(2), "UTF-16LE", "UTF-8");
  if (bytes.starts_with("\xfe\xff"))
    return convert(bytes.substr(2), "UTF-16BE", "UTF-8");
  if (bytes.starts_with("\xef\xbb\xbf"))
    return data.substr(3);
  try {
    return convert(bytes, "UTF-8", "UTF-8");
  } catch (const std::invalid_argument &) {
    // Older vehicles were saved with the Windows Western European code page.
    for (char &c : data) {
      switch (static_cast<unsigned char>(c)) {
      case 0x81:
      case 0x8d:
      case 0x8f:
      case 0x90:
      case 0x9d:
        c = '?';
        break;
      }
    }
    return convert(data, "WINDOWS-1252", "UTF-8");
  }
}

float numeric(std::string_view token) {
  const auto original = token;
  if (token.starts_with('+'))
    token.remove_prefix(1);
  float result = 0;
  const auto [end, ec] =
      std::from_chars(token.data(), token.data() + token.size(), result);
  if (ec != std::errc{} || end != token.data() + token.size() ||
      !std::isfinite(result))
    throw std::invalid_argument("expected a number, got '" +
                                std::string(original) + "'");
  return result;
}
} // namespace openbus
