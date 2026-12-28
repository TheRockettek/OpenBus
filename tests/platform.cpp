#include "platform/platform.hpp"
#include "platform_fixture.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace openbus;

int main() try {
    namespace fs = std::filesystem;
    const auto root = platform::temporary_directory(fs::temp_directory_path(), "openbus-platform-");
    struct Cleanup { fs::path root; ~Cleanup() { std::error_code error; fs::remove_all(root, error); } } cleanup{root};
    const auto file = root / platform::path("Grün 李.txt");
    auto require = [](bool ok, const char* message) { if (!ok) throw std::runtime_error(message); };
    auto read = [&] { std::ifstream input(file, std::ios::binary); return std::string(std::istreambuf_iterator<char>(input), {}); };
    auto reject = [&](auto action) {
        try { action(); } catch (const std::exception&) { return; }
        throw std::runtime_error("operation should have failed");
    };
    require(platform::utf8(file.filename()) == "Grün 李.txt", "UTF-8 filename");
    require(platform::within(root, file) && !platform::within(root, root.parent_path() / "unrelated"), "path containment");
    require(!platform::within(root, root.parent_path() / (root.filename().string()+"-sibling") / "file"),
            "a shared string prefix is not a path component");
    platform::write_atomic(file, "first", false);
    reject([&] { platform::write_atomic(file, "wrong", false); });
    require(read() == "first", "no-replace publication");
    reject([&] { platform::write_atomic(file, "wrong", true, [] { throw std::runtime_error("validation"); }); });
    require(read() == "first", "failed validation preserves prior file");
    platform::write_atomic(file, "second", true);
    require(read() == "second", "atomic replacement");
    const auto nested = root / "nested";
    fs::create_directory(nested);
    const auto link = nested / "alias.txt";
    if (fixtures::symlink(file, link)) {
        require(platform::canonical(link) == platform::canonical(file),
                "canonical path follows an existing file symlink");
        require(!platform::within(platform::canonical(nested), platform::canonical(link)),
                "resolved symlink leaves its original directory");
    }
    std::error_code missing;
    require(platform::canonical(root / "missing", missing).empty() && bool(missing),
            "canonical missing path reports error");
    {
        platform::DirectoryLock lock(root);
        reject([&] { platform::DirectoryLock competing(root, false); });
        lock.sync();
    }
    platform::DirectoryLock released(root, false);
    std::cout << "Platform file, Unicode, containment and lock checks passed\n";
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
