#pragma once

#include <filesystem>
#include <memory>

namespace openbus {

// A read-only, per-installation resolver for Windows paths on Linux. Missing,
// ambiguous and out-of-root references return an empty path from find().
class Content {
    using Path = std::filesystem::path;
    struct Data;
    std::shared_ptr<Data> data;
public:
    explicit Content(const Path& game);
    const Path& root() const;
    Path find(const Path& relative) const;
    Path find(const Path& base_directory, const Path& relative) const;
    Path require(const Path& relative) const;
    Path require(const Path& base_directory, const Path& relative) const;
};

} // namespace openbus
