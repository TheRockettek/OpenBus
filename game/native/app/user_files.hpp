#pragma once

#include "options.hpp"
#include "platform/platform.hpp"

namespace openbus::app {

// Serialize read-modify-replace across processes. The parent inode
// survives the temporary-file rename that swaps the destination inode.
class FolderLock {
    platform::DirectoryLock lock;
public:
    explicit FolderLock(const fs::path& file);
    ~FolderLock() = default;
    FolderLock(const FolderLock&)=delete;
    FolderLock& operator=(const FolderLock&)=delete;
};

fs::path photo_folder(const Content& content);
fs::path default_config_file(std::string_view filename);
fs::path user_folder(const Content& content,bool config,bool create);
void write_user_file(const Content& content,const fs::path& destination,std::string_view bytes,
                     bool (*accept_header)(std::string_view));

} // namespace openbus::app
