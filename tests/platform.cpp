#include "platform/platform.hpp"
#include "platform/frame_thread.hpp"
#include "platform_fixture.hpp"
#include <array>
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
    {
        using platform::CacheDomain;
        using platform::frame_cache;
        constexpr auto all = 0xffffffu;
        std::array domains{CacheDomain{0xfff000,32,6},CacheDomain{0xfff,96,6}};
        require(frame_cache(domains,all,all)==0xfff,"shared cache is selected by size");
        require(!frame_cache(domains,0xfff,all),"explicit CPU assignment wins");
        require(!frame_cache(domains,0xff,0xff),"incomplete cache group is skipped");
        require(!frame_cache(std::span(domains).first(1),all,all),"one cache keeps normal scheduling");
        std::swap(domains[0],domains[1]);
        require(frame_cache(domains,all,all)==0xfff,"processor order is immaterial");
        domains[0].cores=4;
        require(!frame_cache(domains,all,all),"SMT siblings cannot replace physical cores");
        domains[0].cores=6;
        domains[1].bytes=96;
        require(!frame_cache(domains,all,all),"symmetric caches keep normal scheduling");
        platform::FrameThread headless;
        require(!headless.active(),"worker placement requires an active desktop host");
    }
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
    std::cout << "Platform cache, file, Unicode, containment and lock checks passed\n";
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
