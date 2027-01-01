#pragma once
#include <filesystem>
#include <iostream>

namespace openbus::fixtures {
namespace fs = std::filesystem;
// Native Windows requires a privilege or Developer Mode for symbolic links.
// Wine may lack the operation entirely. Only skip the link-specific assertion.
inline bool symlink(const fs::path& target, const fs::path& link, bool directory = false) {
    std::error_code error;
    if (directory) fs::create_directory_symlink(target, link, error);
    else fs::create_symlink(target, link, error);
    if (!error) return true;
#ifdef _WIN32
    if (error == std::errc::permission_denied || error == std::errc::operation_not_permitted ||
        error == std::errc::function_not_supported || error == std::errc::operation_not_supported ||
        error.value() == 1314 || error.value() == 50 || error.value() == 1 || error.value() == 120) {
        std::cerr << "Skipped unavailable symbolic link fixture: " << error.message() << '\n';
        return false;
    }
#endif
    throw fs::filesystem_error("create test symlink", target, link, error);
}
}
