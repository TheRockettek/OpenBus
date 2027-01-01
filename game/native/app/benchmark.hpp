#pragma once

#include "options.hpp"
#include "render/frame.hpp"

namespace openbus::app {

// Host spans partition a frame. A graphics interval runs concurrently.
class Benchmark {
public:
    enum Stage : unsigned { Simulation, Scene, Audio, Interface, Render, Present, Frame, Graphics, Count };
    struct Sample {
        std::array<double,Count> ms{};
        render::Stats stats;
        int tick{},width{},height{};
        std::size_t draws{},lights{},particles{},overlays{};
    };
    struct Summary {
        std::size_t count{};
        double mean{},median{},p95{},p99{},maximum{};
    };
    static Summary summarize(std::span<const Sample>,Stage);

    Benchmark(const BenchmarkOptions&,std::string_view backend,render::Device* device=nullptr);
    struct Advance {
        int steps;
        float fraction;
    };
    // Advance once per callback, including warmup. Fixed-step samples use
    // the authoritative pose. A display rate follows the live accumulator.
    Advance advance();
    // The callback receives nullptr during warmup. Report each completed
    // stage in order, ending with rendered(). Return after presentation.
    void run(const std::function<void(Benchmark*)>&);
    void simulated(int tick);
    void built();
    void mixed(bool enabled);
    void prepared(const render::Frame&);
    void rendered(render::Stats);

    std::span<const Sample> samples() const {return data;}
    static int compare(const fs::path& baseline,const fs::path& candidate);
    std::string summary() const;
    std::string csv() const;
    std::string chart() const;
    void report(const Content&) const;
private:
    using Clock=std::chrono::steady_clock;
    BenchmarkOptions options;
    int phase{};
    std::string backend;
    render::Device* device;
    std::vector<Sample> data;
    struct Slot {
        std::unique_ptr<render::RenderTimer> query;
        std::optional<std::size_t> frame;
    };
    std::array<Slot,8> slots;
    render::RenderTimer* current{};
    bool synchronized=false;
    double wall_ms=0,drain_ms=0;
    Clock::time_point begin{},last{};
    void mark(Stage);
    void collect(Slot&);
};

} // namespace openbus::app
