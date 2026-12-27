#include "render/plan.hpp"
#include "render/sky.hpp"

#include <cstdlib>
#include <fstream>
#include <iostream>

namespace {
using namespace openbus;
using namespace openbus::render;
using namespace std::chrono;
namespace fs=std::filesystem;

void check(bool value,const char* why) {
    if(!value) throw std::runtime_error(why);
}
bool near(float a,float b) {return std::abs(a-b)<.0001f;}
bool near(Point3 a,Point3 b) {return length(a-b)<.0001f;}
template<class F>
void rejected(F f) {
    try { f(); }
    catch(const std::invalid_argument&) {return;}
    throw std::runtime_error("invalid sky accepted");
}
struct Workspace {
    fs::path root;
    Workspace() {
        auto s=(fs::temp_directory_path()/"omsi-sky-test-XXXXXX").string();
        if(!mkdtemp(s.data())) throw std::runtime_error("cannot create temporary fixture");
        root=s;
    }
    ~Workspace() {std::error_code ec;fs::remove_all(root,ec);}
};

void weather_light() {
    Environment e;
    e.light_curves=Environment::LightCurves{{1,.5f,0},{.5f,.25f,.75f},{.1f,.2f,.4f}};
    e.sun_altitude=30;
    e.cloud=0;
    e.haze(0,1);
    check(near(e.light,{.8f,.4f,0}) && near(e.overhead,{.1f,.05f,.15f}) &&
          near(e.ambient,{.064f,.128f,.256f}),"clear sky splits primary, secondary and diffuse curves");
    e.haze(1000,1);
    check(near(e.light,{.4f,.2f,0}) && near(e.overhead,{.05f,.025f,.075f}) &&
          near(e.ambient,{.082f,.164f,.328f}),"one kilometre halves directional transmission");
    e.sun_altitude=-20;
    e.haze(0,1);
    check(near(e.light,{}) && near(e.overhead,{.135f,.0675f,.2025f}) &&
          near(e.ambient,{.09f,.18f,.36f}),"below-horizon irradiance keeps authored RGB");
    e.sun_altitude=0;
    e.haze(0,1);
    check(near(e.light.x,.247f) && near(e.overhead.x,.18525f),"solar disc halfway through horizon");
    e.sun_altitude=35;
    e.overcast_texture=true;
    e.haze(0,1);
    check(near(e.light,{}) && near(e.ambient.x,.063f),"overcast caps lightness");
    e.snow=true;
    e.rain=.5f;
    e.haze(0,.3f);
    check(near(e.ambient.x,.072f),"snowfall raises lightness floor");
}

void cloud_light() {
    Environment e;
    e.sun_altitude=90;
    e.sun={0,1,0};
    e.cloud=0;
    e.cloud_period=4;
    e.cloud_height=10;
    e.wind={1,0,0};
    e.cloud_texture="sky";
    e.light_curves=Environment::LightCurves{{1,1,1},{.5f,.5f,.5f},{.1f,.1f,.1f}};
    const Image sheet{2,2,{255,255,255,0, 255,255,255,255, 255,255,255,255, 255,255,255,0}};
    e.haze(0,1,&sheet,{1,0,1});
    check(near(e.light.x,.8f) && near(e.cloud_origin({1,0,1}),{.25f,2.5f,.25f}),
          "sun shines through upper left opening");
    const auto gate=e.light_curves->switch_brightness;
    check(near(e.brightness(),.514f),"sunlit environment uses current LightAll");
    e.haze(0,1,&sheet,{3,0,1});
    check(near(e.light,{}) && near(e.brightness(),.1575f) && near(e.light_curves->switch_brightness,gate),
          "cloud blocks sunlight without changing switching sample");
    e.haze(0,1,&sheet,{0,0,1});
    check(near(e.light.x,.247f),"fractional coverage across repeating seam");
    e.haze(0,1,&sheet,{1,0,-1});
    check(near(e.light,{}),"negative cloud coordinates wrap");
    e.seconds=2;
    e.haze(0,1,&sheet,{3,0,1});
    check(near(e.light.x,.8f),"wind moves coverage under stationary sun");
    e.overcast_texture=true;
    e.haze(0,1,&sheet,{3,0,1});
    check(near(e.light,{}),"overcast ignores texture openings");
    e.overcast_texture=false;
    const Image invalid{2,2,{255}};
    rejected([&]{e.haze(0,1,&invalid);});
}

void clock_test() {
    Sky sky;
    sky.site.shifts.push_back({1992y/March/29,1992y/September/27,2,3,1});
    check(sky.site.daylight(1992y/March/29,7199)==0 && sky.site.daylight(1992y/March/29,7200)==1 &&
          sky.site.daylight(1992y/September/27,10799)==1 && sky.site.daylight(1992y/September/27,10800)==0 &&
          sky.site.daylight(1993y/June/1,43200)==0,"daylight boundaries and no invented recurrence");
    const auto noon=sky.sample(1992y/June/1,43200,.2f,0);
    const auto night=sky.sample(1992y/June/1,0,0,0);
    const auto winter=sky.sample(1992y/December/21,43200,0,0);
    check(near(noon.sun_altitude,56.81127f) && near(noon.sun,{.2556255f,.836872f,-.4840463f}) &&
          near(noon.sun_altitude,sky.altitude(1992y/June/1,43200)),"local daylight direction and script altitude");
    check(near(night.sun_altitude,-14.52428f) && near(night.sun,{-.25562553f,-.2507902f,.9336808f}) &&
          night.starlight>.3f && !night.shadows && near(night.light,{}),"summer midnight");
    check(near(winter.sun_altitude,14.685356f) && winter.shadows &&
          near(winter.sun,{.0429047f,.2535107f,-.9663806f}),"winter noon");
    check(near(sky.altitude(2000y/January/1,61200),-7.00746f),"2000 epoch");
    check(near(noon.moon.y,.798381f) && near(length(noon.moon),1) &&
          near(noon.moon_to_world.vector({0,0,-1}),noon.moon),"lunar transform on leap year");
    const auto pole=noon.equator_to_world.vector({0,1,0});
    check(near(pole.y,std::sin(sky.site.latitude*std::numbers::pi_v<float>/180)) &&
          near(pole,night.equator_to_world.vector({0,1,0})),"equatorial pole");
    auto standard=sky;
    standard.site.shifts.clear();
    check(near(noon.sun,standard.sample(1992y/June/1,39600,0,0).sun),"one-hour daylight offset");
    check(near(sky.altitude(1992y/February/29,3600),sky.altitude(1991y/March/1,3600)),"leap ordinal");
    rejected([&]{sky.altitude(1992y/February/30,0);});
    rejected([&]{sky.sample(1992y/June/1,NAN,0,0);});

    // Exercise both poles, the dateline and a zenith passage.
    for(float latitude:{-90.f,0.f,90.f}) for(float longitude:{-180.f,0.f,180.f}) {
        sky.site.latitude=latitude;
        sky.site.longitude=longitude;
        for(int hour=0;hour<24;++hour) {
            const auto e=sky.sample(1992y/March/20,static_cast<float>(hour)*3600,0,0);
            check(near(length(e.sun),1) && near(length(e.moon),1) && std::isfinite(e.sun_altitude),
                  "polar sample");
        }
    }
}

void files_test() {
    Workspace w;
    const auto map=w.root/"maps"/"site";
    fs::create_directories(map);
    fs::create_directory(w.root/"helper");
    fs::create_directory(w.root/"Texture");
    const auto zone=map/"TIMEZONE.txt";
    const auto env=w.root/"Envir.cfg";
    std::ofstream(zone)<<"[timezone]\r\n5.5\r\n[location]\n-20\n32\n[DST]\n19921101\n19930307\n1.5\n2\n.5\n";
    const auto stars=w.root/"helper"/"stars.dat";
    std::ofstream(stars)<<"90 0 .25 F\n180 30 .015625 K\n0 90 1 M\n99 99 1 A\n-20 12 0 B\n";
    std::ofstream(env)<<"[twilight_start_end]\n-12\n7\n"
                       <<"[sky_textures]\nTexture\\D.BMP\nTexture\\t.bmp\nTexture\\n.bmp\n"
                       <<"[lightcolor_A]\n0\n0\n0\n0\n0\n255\n255\n0\n0\n255\n255\n0\n255\n255\n255\n"
                       <<"[lightcolor_B]\n0\n0\n0\n0\n0\n0\n0\n0\n0\n0\n0\n0\n0\n0\n0\n";
    for(auto name:{"d.bmp","t.bmp","n.bmp"}) std::ofstream(w.root/"Texture"/name)<<"fixture";
    const Content content(w.root);
    const auto sky=Sky::load(content,map);
    check(sky.warnings.size()==1 && sky.site.shifts.size()==1 && sky.site.latitude==-20 &&
          sky.site.longitude==32 && sky.site.utc_hours==5.5f &&
          sky.site.daylight(1993y/January/12,3600)==.5f,"site file and fractional cross-year shift");
    check(sky.stars && sky.stars->size()==3 && near(sky.stars->front().direction,{1,0,0}) &&
          near(sky.stars->at(1).direction,{0,.5f,.8660254f}) &&
          near(sky.stars->at(1).diameter,.5f) && near(sky.stars->at(1).color.x,.5f) &&
          near(sky.stars->at(2).diameter,2),"catalogue coordinates and intensity");
    check(sky.dawn==-12 && sky.daylight==7 && near(sky.interpolate(sky.primary,-6),{.5f,0,.5f}) &&
          near(sky.interpolate(sky.primary,3.5f),{1,.5f,0}) &&
          near(sky.interpolate(sky.primary,90),{1,1,1}),"piecewise RGB curves");
    check(near(sky.secondary[4],{}) && sky.diffuse[4].x>0,"independent and missing curves");
    check(sky.textures[0].filename()=="d.bmp","case-insensitive local resolution");
    bool day=false,night=false,dusk=false;
    for(int minute=0;minute<1440;minute+=5) {
        const auto e=sky.sample(1992y/March/20,static_cast<float>(minute*60),0,0);
        if(e.sun_altitude>=7) day|=e.sky_base==sky.textures[0] && e.sky_blend==0;
        else if(e.sun_altitude<=-12) night|=e.sky_base==sky.textures[2] && e.sky_blend==0;
        else dusk|=e.sky_base==sky.textures[1] && e.sky_blend>0 && e.sky_blend<1;
    }
    check(day && night && dusk,"panorama selection");
    std::ofstream(zone)<<"[timezone]\n0\n[DST]\n19930229\n19930429\n0\n0\n1\n";
    std::ofstream(env)<<"[twilight_start_end]\n-2\n-1\n";
    const auto broken=Sky::load(content,map);
    check(broken.warnings.size()==3 && broken.site.utc_hours==1 && broken.dawn==-18,
          "bad options rolled back independently");
    Frame frame;
    frame.width=640;frame.height=360;
    frame.environment=sky.sample(1992y/March/20,0,0,0);
    Planner plan;
    plan.prepare(frame);
    frame.environment.sky_blend=NAN;
    rejected([&]{plan.prepare(frame);});
    frame.environment.sky_blend=1;
    frame.environment.stars=std::make_shared<StarCatalog>(1,Star{{},{},-1});
    rejected([&]{plan.prepare(frame);});
}
}

int main() {
    try {
        weather_light();
        cloud_light();
        clock_test();
        files_test();
        std::cout<<"Sky, site clocks, ephemerides, light curves and star catalogue passed\n";
    } catch(const std::exception& ex) {
        std::cerr<<ex.what()<<'\n';
        return 1;
    }
}
