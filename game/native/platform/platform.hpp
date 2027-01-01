#pragma once

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace openbus::platform {
namespace fs = std::filesystem;

std::string utf8(const fs::path& path);
fs::path path(std::string_view text);
bool within(const fs::path& root, const fs::path& candidate);
// Resolve an existing file or directory, following Windows reparse points.
fs::path canonical(const fs::path& path, std::error_code& error);
fs::path canonical(const fs::path& path);
fs::path environment_path(const char* name);
fs::path user_base(bool config);
std::vector<fs::path> steam_roots();
bool local_time(std::time_t now, std::tm& result);
fs::path temporary_directory(const fs::path& parent, std::string_view prefix);
void set_environment(const char* name, const fs::path& value);

// Windows supplies UTF-16 command line arguments. Keep their UTF-8 copies
// alive for the existing command parser and content readers.
class Arguments {
    std::vector<std::string> strings_;
    std::vector<char*> pointers_;
public:
    Arguments(int& argc, char**& argv);
};

class DirectoryLock {
    std::intptr_t handle_;
public:
    explicit DirectoryLock(const fs::path& directory, bool wait = true);
    ~DirectoryLock();
    DirectoryLock(const DirectoryLock&) = delete;
    DirectoryLock& operator=(const DirectoryLock&) = delete;
    void sync() const;
};

// Publish a staged file or directory. Failure must leave an existing target intact.
void publish(const fs::path& source, const fs::path& destination, bool replace);
// The validation callback must be safe to repeat before each publication attempt.
void write_atomic(const fs::path& destination, std::string_view bytes, bool replace,
                  const std::function<void()>& before_publish = {});
}
