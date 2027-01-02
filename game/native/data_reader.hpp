#pragma once

#include "omsi.hpp"
#include "platform/platform.hpp"

#include <charconv>
#include <cmath>
#include <sstream>
#include <stdexcept>

namespace openbus::data {
namespace fs = std::filesystem;
// Tags at column zero distinguish active records from indented documentation.
class Reader {
    fs::path file;
    std::istringstream input;
    std::size_t line = 0;
    bool read(std::string& text) {
        if (!std::getline(input, text)) return false;
        ++line;
        if (text.ends_with('\r')) text.pop_back();
        return true;
    }
public:
    explicit Reader(const fs::path& path, const std::string* source=nullptr) : file(path), input(source?*source:read_text(path)) {}
    std::size_t line_number() const {return line;}

    [[noreturn]] void fail(const std::string& reason) const {
        throw std::runtime_error(file.string() + ":" + std::to_string(line) + ": " + reason);
    }
    bool tag(std::string& name) {
        while (read(name)) {
            if (name.starts_with('[')) {
                name = key(name.substr(0, name.find(']') + 1));
                return true;
            }
        }
        return false;
    }
    std::string text() {
        std::string result;
        if (!read(result)) fail("unexpected end of file");
        return result;
    }
    std::string word() {
        const auto s = text();
        const auto start = s.find_first_not_of(" \t");
        if (start == std::string::npos) fail("missing number");
        return s.substr(start, s.find_first_of(" \t", start) - start);
    }
    template<typename Integer = std::uint32_t>
    Integer integer() {
        const auto s = word();
        Integer value = 0;
        auto [end, ec] = std::from_chars(s.data(), s.data()+s.size(), value);
        if (ec != std::errc{} || end != s.data()+s.size()) fail("invalid integer " + s);
        return value;
    }
    float number() {
        const auto s = word();
        try { return numeric(s); }
        catch (const std::invalid_argument& e) { fail(e.what()); }
    }
    float seconds() {
        const auto n = 60.0f * number();
        if (!std::isfinite(n)) fail("invalid time");
        return n;
    }
};

inline fs::path sibling(const fs::path& path, const std::string& name, bool optional = false) {
    if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\:") != std::string::npos)
        throw std::runtime_error("expected a data filename");
    const auto folder = platform::canonical(path).parent_path();
    const auto resolve = [&](const fs::path& candidate) -> fs::path {
        std::error_code error;
        auto resolved = platform::canonical(candidate, error);
        if (error) return {};
        const auto parent = resolved.parent_path();
        if (!platform::within(folder, parent) || !platform::within(parent, folder))
            throw std::runtime_error("data reference leaves its directory");
        return fs::is_regular_file(resolved) ? resolved : fs::path{};
    };
    const auto candidate = folder / platform::path(name);
    if (auto exact = resolve(candidate); !exact.empty()) return exact;
    const auto wanted = key(name);
    fs::path found;
    for (const auto& item : fs::directory_iterator(folder)) {
        if (key(platform::utf8(item.path().filename())) != wanted) continue;
        auto resolved = resolve(item.path());
        if (resolved.empty()) continue;
        if (!found.empty()) throw std::runtime_error("ambiguous data filename " + name);
        found = std::move(resolved);
    }
    if (found.empty() && !optional) throw std::runtime_error("missing " + candidate.string());
    return found;
}
} // namespace openbus::data
