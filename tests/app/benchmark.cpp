#include "app/benchmark.hpp"
#include "app/interface.hpp"
#include "platform/platform.hpp"
#include <fstream>

#include <cmath>
#include <iostream>

using namespace openbus;
using namespace openbus::app;
namespace {
void check(bool ok,const char* message) {
    if(!ok) throw std::runtime_error(message);
}

// Model a slow provider. Each result becomes available only at the final
// drain. Reusing an unready timer or reading it mid-run is a test failure.
struct Counter {
    int renders=0,drains=0,queries=0;
};
struct Query final:render::RenderTimer {
    Counter& counters;
    mutable int result=0;
    bool active=false;
    explicit Query(Counter& c):counters(c) {++counters.queries;}
    void begin() override {
        check(!active && !result,"reused pending timer");
        active=true;
    }
    void end() override {
        check(active,"timer ending without begin");
        active=false;
        result=counters.renders;
    }
    bool ready() const override {return counters.drains==2;}
    std::uint64_t elapsed_ns() const override {
        check(ready() && result,"timing read before drain");
        auto value=static_cast<std::uint64_t>(result)*1000000;
        result=0;
        return value;
    }
};
struct Provider:render::Device {
    Counter c;
    render::Stats render(const render::Frame&) override {
        ++c.renders;
        render::Stats result;
        result.calls=static_cast<std::size_t>(c.renders);
        return result;
    }
    void present() override {}
    std::string adapter() const override {return "Test";}
    Image capture() const override {return {};}
    void reset_cache() override {}
};
struct Delayed final:Provider {
    bool wait_idle() override {++c.drains;return true;}
    std::unique_ptr<render::RenderTimer> timer() override {return std::make_unique<Query>(c);}
};
void measure(Provider* device) {
    BenchmarkOptions opts;
    opts.samples=19;
    opts.warmup=3;
    Benchmark b(opts,"Test&<chart>",device);
    int tick=1;
    b.run([&](Benchmark* bench) {
        tick+=3;
        render::Frame f;
        f.width=800;f.height=480;
        if(bench) {
            bench->simulated(tick);
            bench->built();
            bench->mixed(false);
            bench->prepared(f);
        }
        const auto stats=device?device->render(f):render::Stats{};
        if(bench) bench->rendered(stats);
        if(device) device->present();
    });
    auto frames=b.samples();
    check(frames.size()==19 && frames.front().tick==13 && frames.back().tick==67,"warmup ticks");
    check(b.chart().find("Test&amp;&lt;chart&gt;")!=std::string::npos,"escaped backend");
    auto rows=b.csv();
    check(std::count(rows.begin(),rows.end(),'\n')==20,"CSV row count");
    if(device) check(device->c.renders==22 && frames[2].stats.calls==6,"draw counts");
    const bool delayed=device && device->c.queries;
    if(delayed) check(device->c.drains==2 && device->c.queries==8,"timer ring");
    for(std::size_t i=0;i<frames.size();++i) {
        const auto& t=frames[i].ms;
        check(t[Benchmark::Audio]<0 && (t[Benchmark::Present]>=0)==bool(device),"absent stages");
        check(t[Benchmark::Graphics]==(delayed && i<8?static_cast<double>(i+4):-1.),"graphics row");
        const auto sum=t[0]+t[1]+t[3]+t[4]+std::max(0.,t[5]);
        check(std::abs(sum-t[Benchmark::Frame])<.000001,"nonoverlapping host stages");
    }
    const auto count=Benchmark::summarize(frames,Benchmark::Graphics).count;
    check(count==(delayed?8u:0u),"graphics count");
}
void comparison() {
    namespace fs=std::filesystem;
    const auto root=platform::temporary_directory(fs::temp_directory_path(),"openbus-benchmark-compare-");
    struct Cleanup {fs::path root; ~Cleanup(){std::error_code ec;fs::remove_all(root,ec);}} cleanup{root};
    const std::string header="sample,tick,width,height,simulation_ms,scene_ms,audio_ms,ui_ms,render_ms,"
        "present_ms,frame_ms,graphics_ms,draws,visible,culled,calls,triangles,mirrors,mirror_triangles,"
        "meshes,textures,missing_textures,lights,particles,overlays\n";
    const auto write=[&](const fs::path& path,const std::string& row) {
        std::ofstream out(path); out<<header<<row<<'\n';
        check(bool(out),"write benchmark fixture");
    };
    const auto baseline=root/"baseline.csv", candidate=root/"candidate.csv";
    const std::string row="1,0,800,480,1,2,,3,4,,10,,2,2,0,2,20,0,0,1,1,0,0,0,0";
    write(baseline,row);
    write(candidate,row);
    check(Benchmark::compare(baseline,candidate)==0,"equal benchmark workload");
    write(candidate,"1,0,800,480,1,2,,3,4,,10,,2,2,0,2,21,0,0,1,1,0,0,0,0");
    check(Benchmark::compare(baseline,candidate)==2,"changed triangle workload must fail");
    write(candidate,"1,0,800,480,1,2,,3,4,,11,,2,2,0,2,20,0,0,1,1,0,0,0,0");
    bool rejected=false;
    try {(void)Benchmark::compare(baseline,candidate);} catch(const std::invalid_argument&) {rejected=true;}
    check(rejected,"frame duration must equal its component timings");
}

}

int main() try {
    Provider fallback;
    Delayed delayed;
    measure(nullptr);
    measure(&fallback);
    measure(&delayed);
    comparison();
    using B=Benchmark;
    std::array<B::Sample,101> rows;
    for(unsigned i=0;i<rows.size();++i) rows[i].ms[B::Frame]=100.-i;
    rows.back().ms[B::Frame]=-1;
    const auto p=B::summarize(rows,B::Frame);
    check(p.count==100 && p.mean==50.5 && p.median==50 && p.p95==95 && p.p99==99 && p.maximum==100,
          "nearest rank and missing values");
    FrameHistory h;
    for(std::uint64_t i=1;i<=132;++i) h.observe(i*17000000);
    check(h.count==120 && h.next==11 && h.elapsed[10]==17,"frame intervals wrap");
    h.previous=0;
    h.observe(6000000000);
    check(h.next==11,"discard minimized interval");
    std::cout<<"Frame timing, unsupported and delayed graphics queries, exports and history passed\n";
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
