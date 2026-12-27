#pragma once

#include "navigation/autodrive.hpp"

namespace openbus::app {

// The journal stores the initial selection, any scheduled drive commands,
// input changes and an end-state check. It owns no decoded content.
struct Checkpoint {
    std::vector<Command> commands,history;
    int ticks=0;
    int format=8;
    std::string drive_id,profile;
    bool automatic=false,force_auto=false;
    std::string expected;
};

void prepare_resume(Options& options);
fs::path quick_file(const Content& content,bool create_directory);

class Journey {
    Options initial;
    vehicle::Controls previous{};
    void restore(const Checkpoint&,const Progress&);
    void playback(const Command&);
    std::string summary(int format=8) const;
public:
    Session sim;
    navigation::Driver driver;
    bool automatic=false;
    explicit Journey(Options,Progress loading={});
    void step(bool use_driver,vehicle::Controls manual={});
    void save(const fs::path&) const;
    void finish() const;
};
} // namespace openbus::app
