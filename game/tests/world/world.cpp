#include "world/traffic.hpp"
#include "join_checks.hpp"
#include "platform/platform.hpp"

#include <bit>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace openbus;
namespace fs = std::filesystem;

namespace {

void require(bool value, int line) {
    if (!value) throw std::runtime_error("world assertion failed on line "+std::to_string(line));
}
#define CHECK(condition) require(bool(condition),__LINE__)

bool near(float a, float b, float tolerance=0.001f) { return std::abs(a-b) < tolerance; }
bool near(Point3 a, Point3 b, float tolerance=0.001f) { return length(a-b) < tolerance; }
void write(const fs::path& file, std::string_view contents) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file,std::ios::binary);
    out << contents;
    if (!out) throw std::runtime_error("test fixture write failed");
}
void grid(const fs::path& file, std::uint32_t size, float elevation) {
    std::ofstream output(file,std::ios::binary);
    auto word = [&](std::uint32_t value) {
        for (int k=0; k<32; k+=8) output.put(static_cast<char>((value >> k)&255));
    };
    word(size);
    for (std::uint32_t i=0; i<(size+1)*(size+1); ++i) word(std::bit_cast<std::uint32_t>(elevation));
    if (!output) throw std::runtime_error("test grid write failed");
}

struct Fixture {
    fs::path root = fs::temp_directory_path() /
        ("omsi-world-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path map = root/"Maps/Test";
    Fixture() {
        if (!fs::create_directory(root)) throw std::runtime_error("test directory exists");
        write(map/"global.cfg","[groundtex]\nTexture\\Tarmac.bmp\nTexture\\Detail.bmp\n9\n4\n16\n"
                              "[groundtex]\nTexture\\Detail.bmp\nTexture\\Detail.bmp\n7\n3\n5\n"
                              "[map]\n0\n0\ntile_0_0.map\n");
        write(root/"texture/tarmac.bmp","");
        write(root/"texture/detail.bmp","");
        write(map/"Texture/Map/tile_0_0.map.1.dds","");
        write(map/"tile_0_0.map.LM.bmp","");
        grid(map/"tile_0_0.map.terrain",60,10);
        grid(map/"tile_0_0.map.water",1,9.9f);
        write(root/"Splines/Test.sli",
              "[heightprofile]\n-3\n3\n0.1\n0.1\n[texture]\nTarmac.bmp\n"
              "[profile]\n0\n[profilepnt]\n-3\n0.1\n0\n0.2\n[profilepnt]\n3\n0.1\n1\n0.2\n"
              "[path]\n0\n1\n0.1\n2\n0\n[path_2]\n1\n-2\n0.1\n1.4\n2\n0.02\n");
        write(root/"Scenery/Tree.sco","[onlyeditor]\n[tree]\n");
        write(root/"Scenery/Lamp.sco","[trafficlight]\n[crashmode_pole]\n");
        write(root/"Scenery/Stop.sco","[onlyeditor]\n[busstop]\n");
        write(root/"Scenery/Span.sco","[absheight]\n[onlyeditor]\n[carpark_p]\n[sound]\nsound\\birds.cfg\n"
                                     "[fixed]\n[boundingbox]\n1\n2\n3\n4\n5\n6\n");
        write(root/"Scenery/Junction.sco",
              "[surface]\n[new_attachment]\n\nattach_trans\n2\n0\n3\n"
              "[traffic_lights_group]\n15\n[traffic_light]\nMain\n[phase]\n0\n8\n[phase]\n6\n0\n"
              "[path]\n0\n-5\n0.1\n0\n0\n10\n0\n0\n0\n3\n0\n0\n[use_traffic_light]\n0\n"
              "[path_2]\n3\n-5\n0.25\n0\n0\n10\n0\n0\n1\n1\n2\n0\n0.05\n0.05\n");
        write(map/"tile_0_0.map",
              "[version]\n14\n[terrain]\n[water]\n"
              "[spline]\n0\nsplines\\test.sli\n10\n0\n11\n0\n10\n0\n0\n12\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
              "[rule]\n0\nspeedlimit\n30\n0\n"
              "[spline_h]\n0\nsplines\\test.sli\n11\n10\n0\n0\n10\n12\n0\n12\n0\n0\n0\n2\n0\n0\n0\n0\n12\nmirror\n"
              "[spline_terrain_align_2]\n3\n"
              "[splineAttachement]\n0\nscenery\\tree.sco\n15\n0\n1\n0.2\n2\n0\n0\n0\n5\n21\n1\n0\n"
              "[object]\n0\nscenery\\junction.sco\n20\n100\n100\n11\n90\n0\n0\n0\n"
              "[attachObj]\n0\nscenery\\lamp.sco\n21\n20\n0\n0\n0\n0\n0\n1\n0\n[varparent]\n20\n"
              "[object]\n0\nscenery\\stop.sco\n22\n99\n80\n0.2\n135\n0\n0\n7\nWest\n8\n2\n\n25\n1\nA\n"
              "[object]\n0\nscenery\\span.sco\n23\n5\n10\n15\n0\n0\n0\n0\n");
    }
    ~Fixture() { std::error_code ec; fs::remove_all(root,ec); }
};

void test_accented_references() {
    Fixture files;
    const auto scenery=platform::path("Scenery/Br\xc3\xbc" "cke.sco");
    const auto spline=platform::path("Splines/Rua_Le\xc3\xa7" "a.sli");
    write(files.root/scenery,"[busstop]\n");
    write(files.root/spline,"[path]\n0\n1\n0.1\n2\n0\n"
          "[texture]\n Splines/texture/Le\xe7" "a.bmp \n");
    write(files.root/platform::path("Splines/texture/Le\xc3\xa7" "a.bmp"),"");
    // Legacy CP1252 map data is decoded to UTF-8 before path construction.
    write(files.map/"tile_0_0.map","[version]\n14\n"
          "[spline]\n0\nSplines/Rua_Le\xe7" "a.sli\n10\n0\n0\n0\n10\n0\n0\n12\n0\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
          "[object]\n0\nScenery/Br\xfc" "cke.sco\n20\n3\n4\n0\n0\n0\n0\n0\n");
    Content content(files.root);
    auto map=TerrainMap::load(files.map);
    world::Loader loader(content,files.map,map);
    const auto tile=loader.load(0);
    CHECK(tile.warnings.empty() && tile.objects.size()==1 && tile.paths.size()==1);
    CHECK(tile.objects[0].file==content.require(scenery) && tile.splines[0].file==content.require(spline));
}

void test_waiting_areas() {
    Fixture files;
    std::ofstream(files.map/"global.cfg",std::ios::app)
        << "[LHT]\n[map]\n-1\n0\ntile_-1_0.map\n";
    grid(files.map/"tile_-1_0.map.terrain",60,10);
    write(files.map/"tile_-1_0.map",
          "[version]\n14\n[object]\n0\nscenery\\queue.sco\n50\n299\n49\n0.3\n90\n0\n0\n0\n");
    write(files.root/"Scenery/Queue.sco","[onlyeditor]\n[passengercabin]\nSEATS.cfg\n");
    write(files.root/"Scenery/Seats.cfg",
          "  [passpos] explanatory text\n[drivpos]\n[passpos]\n0.2\n0.7\n0\n0\n30\n"
          "[passpos]\n0\n-0.5\n0.62\n0.62\n-90\n");
    write(files.root/"Scenery/Tree.sco","[onlyeditor]\n[passengercabin]\nseats.cfg\n");
    write(files.root/"Scenery/Lamp.sco","[passengercabin]\nseats.cfg\n");
    write(files.root/"Scenery/Span.sco","[passengercabin]\nbad.cfg\n[absheight]\n[fixed]\n");
    write(files.root/"Scenery/bad.cfg","[passpos]\n1\n1\n0\n0\n90\n[passpos]\n1\nbad\n");
    auto map=TerrainMap::load(files.map);
    CHECK(map.left_hand_traffic);
    Content content(files.root);
    world::Loader loader(content,files.map,map);
    const auto tile=loader.load(0),other=loader.load(1);
    CHECK(tile.waiting_areas.size()==6 && tile.objects.back().fixed);
    CHECK(tile.warnings.size()==1 && tile.warnings.front().find("bad.cfg")!=std::string::npos);
    CHECK(near(tile.waiting_areas[0].places[0].position,{1.2f,10.2f,2.7f}));
    CHECK(near(tile.waiting_areas[4].anchor,tile.objects[4].transform.point({})));
    CHECK(near(tile.waiting_areas[5].places[0].position,{100.7f,14,97.8f}));
    CHECK(other.warnings.empty() && other.objects[0].editor_only);
    CHECK(other.waiting_areas.size()==1 && other.waiting_areas[0].id==50);
    std::vector<world::WaitingArea> extra;
    const world::WaitingRegion loaded[]={{0,{300,0,600},extra},{1,{0,0,600},other.waiting_areas}};
    world::Stop stop;
    stop.position={1,10,50};
    auto layout=world::waiting_layout(map,0,stop,loaded);
    CHECK(layout.side==-1 && layout.places.size()==2);
    CHECK(near(layout.places[0].position,{299.7f,10.3f,648.8f}));
    CHECK(near(layout.places[0].heading,2.094395f) && layout.places[0].height==0);
    CHECK(near(layout.places[1].position,{298.5f,10.92f,649}));
    CHECK(near(layout.places[1].height,.62f) && near(layout.places[1].heading,0));
    stop.side=1;
    layout=world::waiting_layout(map,0,stop,loaded);
    CHECK(layout.side==1 && layout.places.empty());
    map.left_hand_traffic=false;
    CHECK(world::waiting_layout(map,0,stop,loaded).places.size()==2);
    stop.side=0;
    layout=world::waiting_layout(map,0,stop,loaded);
    CHECK(layout.side==1 && layout.places.empty());

    // Strict bounds test the anchor once, even if a passenger extends
    // beyond the rectangle. Clamp a short rear range to ten metres.
    stop.position={80,0,80};
    stop.range=2;
    for(auto p:{Point3{80,0,80},Point3{90,0,80},Point3{81,0,90},Point3{81,0,70},
                Point3{81,0,60},Point3{81,0,71}}) extra.push_back({0,p,{{{91,0,80},0,0}}});
    const world::WaitingRegion edges[]={{0,{},extra}};
    CHECK(world::waiting_layout(map,0,stop,edges).places.size()==1);
    stop.range=30;
    CHECK(world::waiting_layout(map,0,stop,edges).places.size()==3);
    stop.heading=90;
    stop.position={78,0,82};
    CHECK(world::waiting_layout(map,0,stop,edges).places.size()==1);
}

void test_geometry() {
    world::Spline s;
    s.radius = 10;
    s.length = 15.707963f;
    CHECK(near(s.point(0,0,s.length),{10,0,10}));
    CHECK(near(s.point(2,0,s.length),{10,0,8}));
    CHECK(near(s.frame(0,0,s.length,false).vector({0,0,1}),{1,0,0}));
    s.radius = -10;
    CHECK(near(s.point(0,0,s.length),{-10,0,10}));
    s.radius = 0;
    s.heading = 90;
    s.length = 50;
    s.grade_start = 0.1f;
    s.grade_end = 0;
    s.half_cant_width = 3;
    s.cant_end = 0.02f;
    CHECK(near(s.point(0,0,50),{50,2.5f,0}));
    CHECK(near(s.point(6,0,50),{50,2.44f,-6}));
    CHECK(near(s.grade(25),0.05f));
    s.delta_height = 1.2f;
    CHECK(near(s.point(0,0,50),{50,1.2f,0}));
    CHECK(near(s.grade(0),0.1f) && near(s.grade(50),0));
    CHECK(near(s.frame(0,0,0,true).vector({0,0,1}),normalized({1,0.1f,0})));
    world::SurfaceIndex surfaces;
    surfaces.add({-5,1,0},{-5,1,10},{5,3,0});
    surfaces.add({-5,5,0},{-5,5,10},{5,5,0});
    surfaces.add({0,0,0},{0,1,0},{0,1,1}); // wall
    CHECK(surfaces.size() == 2);
    CHECK(near(surfaces.sample(-1,1,2)->elevation,1.8f));
    CHECK(near(surfaces.sample(-1,1,6)->elevation,5));
    CHECK(!surfaces.sample(-1,10,0));
    CHECK(near(surfaces.sample(-1,-.015f,2)->elevation,1.8f));
    CHECK(surfaces.sample(-1,1,2)->source==SurfaceSource::Road);
    CHECK(surfaces.sample(-1,-.015f,2)->source==SurfaceSource::Edge);
    CHECK(!surfaces.sample(-1,-.03f,2));
    CHECK(!surfaces.sample(std::numeric_limits<float>::infinity(),1,2));
    // Equal distance to overlapping decks selects the higher surface, regardless of registration order.
    for(bool reversed:{false,true}) {
        world::SurfaceIndex decks;
        for(float y:reversed?std::array{6.f,2.f}:std::array{2.f,6.f})
            decks.add({-5,y,0},{-5,y,10},{5,y,0});
        CHECK(near(decks.sample(-1,1,3)->elevation,2));
        CHECK(near(decks.sample(-1,1,4)->elevation,6));
        CHECK(near(decks.sample(-1,1,5)->elevation,6));
    }
    Mesh mesh;
    mesh.vertices = {{{0,0,0}},{{0,0,5}},{{5,0,0}}};
    mesh.indices = {0,1,2};
    surfaces.add(mesh,Mat4::translation({50,15,-20}));
    CHECK(near(surfaces.sample(51,-19)->elevation,15));
}

void test_rail_detector() {
    Fixture files;
    write(files.map/"tile_0_0.map","[version]\n14\n[object]\n0\nscenery\\crossing.sco\n20\n100\n100\n11\n0\n0\n0\n0\n");
    auto map=TerrainMap::load(files.map);
    Content content(files.root);
    for(int kind:{0,1,2}) {
        write(files.root/"Scenery/Crossing.sco",
              "[traffic_lights_group]\n30\n[traffic_light]\nDetector\n[phase]\n0\n10\n[phase]\n6\n20\n"
              "[traffic_light]\nRoad\n[phase]\n6\n8\n[phase]\n0\n22\n"
              "[traffic_light_stop]\n0\n1\n1\n[traffic_light_stop]\n0\n12\n0\n"
              "[path]\n-5\n0\n0\n90\n0\n10\n0\n0\n"+std::to_string(kind)+
              "\n2.5\n2\n0\n[use_traffic_light]\n0\n"
              "[path]\n0\n-5\n0\n0\n0\n10\n0\n0\n0\n3\n0\n0\n[use_traffic_light]\n1\n");
        world::Loader loader(content,files.map,map);
        auto tile=loader.load(0);
        CHECK(tile.signals.size()==1 && tile.signals[0].idle.has_value()==(kind==2));
        world::Traffic traffic;
        traffic.add(tile,{});
        traffic.connect();
        traffic.set_time(14);
        CHECK(traffic.aspect(20,0)==(kind==2?0:6));
        CHECK(traffic.aspect(20,1)==(kind==2?6:0));
    }
}

void test_bridge_detector() {
    Fixture files;
    auto map=TerrainMap::load(files.map);
    Content content(files.root);
    const std::string object=
        "[version]\n14\n[object]\n0\nscenery\\bridge.sco\n20\n100\n100\n11\n0\n0\n0\n0\n";
    const std::string closure="[rule]\n0\ntrafficdensity\n0\n0\n";
    for(bool lower:{false,true}) for(bool closed:{false,true}) for(bool night:{false,true}) {
        write(files.map/"tile_0_0.map",object+(closed?closure:""));
        write(files.root/"Scenery/Bridge.sco",
              "[traffic_lights_group]\n60\n[traffic_light]\nWater\n[phase]\n0\n30\n[phase]\n6\n30\n"
              "[traffic_light]\nRoad\n[phase]\n6\n1\n[phase]\n0\n59\n"
              "[traffic_light_jump]\n0\n1\n1\n0\n"+std::string(night?
              "[traffic_light]\nNight\n[phase]\n6\n1\n":"")+
              "[path]\n-5\n0\n"+std::to_string(lower?-8:0)+"\n90\n0\n10\n0\n0\n0\n2.5\n0\n0\n"
              "[use_traffic_light]\n0\n"
              "[path]\n0\n-5\n0\n0\n0\n10\n0\n0\n0\n3\n0\n0\n[use_traffic_light]\n1\n");
        world::Loader loader(content,files.map,map);
        auto tile=loader.load(0);
        const bool idle=lower && closed && !night;
        CHECK(tile.signals.size()==1 && tile.signals.front().idle.has_value()==idle);
        world::Traffic traffic;
        traffic.add(tile,{});
        traffic.connect();
        traffic.set_time(45);
        CHECK(traffic.aspect(20,0)==(idle?0:6));
        CHECK(traffic.aspect(20,1)==(idle?6:0));
    }
}

void test_wall_contact() {
    Fixture files;
    const auto map=TerrainMap::load(files.map);
    Content content(files.root);
    write(files.map/"tile_0_0.map",
          "[version]\n14\n[spline]\n0\nsplines\\wall.sli\n10\n0\n0\n100\n8\n100\n0\n12\n0\n10\n10\n0\n0\n0\n0\n0\n\n");
    auto load=[&](std::string heights) {
        write(files.root/"Splines/Wall.sli",heights+
              "[texture]\nTarmac.bmp\n"
              "[profile]\n0\n[profilepnt]\n-0.2\n0\n0\n1\n[profilepnt]\n-0.2\n2\n1\n1\n"
              "[profile]\n0\n[profilepnt]\n-0.2\n2\n0\n1\n[profilepnt]\n0.2\n2\n1\n1\n"
              "[profile]\n0\n[profilepnt]\n0.2\n2\n0\n1\n[profilepnt]\n0.2\n0\n1\n1\n");
        return world::Loader(content,files.map,map).load(0);
    };
    const std::string pairs="[heightprofile]\n-0.2\n0\n-0.2\n2\n"
        "[heightprofile]\n-0.2\n2\n0.2\n2\n[heightprofile]\n0.2\n2\n0.2\n0\n";
    auto wall=load(pairs);
    CHECK(!wall.road_height(101,105,8.6f));
    CHECK(near(wall.road_height(100,105,10.5f).value_or(-1),10.5f));
    // A front wheel climbing a 10% grade must stay on the higher lane.
    wall.surfaces.add({100,8.6f,100},{100,9.8f,112},{103,8.6f,100});
    CHECK(near(wall.road_height(101,105,8.6f).value_or(-1),9.1f));
    // An unmatched authored span keeps standard interval semantics.
    auto mixed=load(pairs+"[heightprofile]\n3\n4\n1\n1\n");
    CHECK(near(mixed.road_height(103.5f,105,9.5f).value_or(-1),9.5f));
    CHECK(mixed.road_height(101,105,8.6f));
}

void test_extended_decks() {
    Fixture files;
    auto map=TerrainMap::load(files.map);
    Content content(files.root);
    const std::string layout=
        "[version]\n14\n[spline]\n0\nsplines\\deck.sli\n10\n0\n0\n100\n8\n100\n0\n12\n0\n0\n0\n0\n0\n0\n0\n0\n\n";
    const std::string deck=
        "[heightprofile]\n-4\n0\n0.1\n0.1\n[heightprofile]\n1\n3\n1\n1\n"
        "[texture]\nTarmac.bmp\n[profile]\n0\n"
        "[profilepnt]\n0\n0.1\n0\n0.2\n[profilepnt]\n4\n0.1\n1\n0.2\n";
    auto load=[&](const std::string& extension,const std::string& extra) {
        write(files.root/"Splines/Deck.sli",deck+extension);
        write(files.map/"tile_0_0.map",layout+extra);
        world::Loader loader(content,files.map,map);
        return loader.load(0);
    };
    // No wall, sidewalk or decorative underlay can supply an extra deck
    // without an aligned traffic lane at the graphical profile height.
    for(const auto& path:{"","[path]\n1\n2\n0.1\n2.5\n0\n","[path]\n0\n2\n1\n2.5\n0\n"}) {
        auto tile=load(path,"");
        CHECK(!tile.road_height(103.5f,105,8.1f));
        CHECK(near(*tile.road_height(102,105,8.1f),9));
    }
    auto covered=[](const world::Tile& tile) {
        CHECK(near(*tile.road_height(103.5f,105,8.1f),8.1f));
        CHECK(near(*tile.road_height(102,105,8.1f),8.1f));
        CHECK(near(*tile.road_height(102,105,9),9));
        CHECK(!tile.road_height(104.1f,105,8.1f));
    };
    covered(load("[path]\n0\n2\n0.1\n2.5\n0\n",""));
    const auto helper="[object]\n0\nscenery\\helper.sco\n20\n102\n100\n8\n0\n0\n0\n0\n";
    for(int i:{0,1,2,3}) {
        write(files.root/"Scenery/Helper.sco",
              "[onlyeditor]\n[absheight]\n[path]\n0\n0\n"+std::string(i==1?"0.4":"0.1")+"\n"+
              (i==2?"90":"0")+"\n0\n"+(i==3?"6":"12")+"\n0\n0\n0\n2.5\n0\n0\n");
        auto tile=load("",helper);
        if(!i) covered(tile);
        else CHECK(!tile.road_height(103.5f,105,8.1f));
    }
}

void test_junction_mouth() {
    world::Instance owner;
    owner.id=43;
    owner.surface=true;
    // Include both signs of the tile coordinates, oblique diagonals and a
    // long object that forces a coarser sampling grid. A wheel query alone
    // would pass even with a 15 cm vertical strip blocking the whole lane.
    for(float angle:{0.f,.19f,.78f,1.57f,2.38f,3.14f,4.55f,5.91f}) {
        const Point3 direction{std::sin(angle),0,std::cos(angle)};
        const Point3 across{direction.z,0,-direction.x};
        for(bool wide:{false,true}) {
            const Point3 origin=wide?Point3{-148.55f,32.1f,248.625f}:Point3{249.59f,.1f,91.8f};
            const float run=wide?280.f:24.f;
            world::Tile tile;
            world::Path lane;
            lane.object_id=owner.id;
            lane.width=2.5f;
            lane.points={origin,origin-direction*run+Point3{0,run*.01f,0}};
            tile.paths.push_back(lane);
            const world::Approach port{owner.id,origin,direction,-4,wide?6.375f:4.f,-7,wide?11.f:7.f};
            tile.approaches.push_back(port);
            tile.add_junction(owner);
            const auto join=world::test::inspect_join(tile.roads,0,port);
            CHECK(join.walls==0 && join.road_gap<.001f && join.walk_gap<.001f);
            CHECK(join.left_kerb && join.right_kerb);
            for(float x:{port.left-.6f,port.left+.1f,0.f,port.right-.1f,port.right+.6f}) {
                const auto p=origin+across*x;
                const auto inside=p-direction*.1f, outside=p+direction*.1f;
                const auto h=tile.road_height(inside.x,inside.z,p.y);
                const auto rise=x<port.left || x>port.right?.15f:0.f;
                CHECK(h && near(*h,p.y+rise,.002f));
                CHECK(!tile.road_height(outside.x,outside.z,p.y));
            }
        }
    }
    // Two perpendicular mouths meet at the outer edge of the walk.
    // Their exact corner must survive the diagonal of the grid cell.
    world::Tile corner;
    const auto centre=Point3{62.16f,32.6f,221.63f};
    const auto forward=normalized(Point3{.0626f,0,.998f});
    const auto right=Point3{forward.z,0,-forward.x};
    for(auto dir:{forward,forward*-1,right}) {
        const auto end=centre+dir*7;
        world::Path lane;
        lane.object_id=owner.id;
        lane.width=2.5f;
        lane.points={centre,end};
        corner.paths.push_back(lane);
        corner.approaches.push_back({owner.id,end,dir,-4,4,-7,7});
    }
    corner.add_junction(owner);
    for(const auto& port:corner.approaches) {
        const auto join=world::test::inspect_join(corner.roads,0,port);
        CHECK(join.walls==0 && join.road_gap<.001f && join.walk_gap<.001f);
    }
}

void test_parallel_lanes() {
    const auto pair=[](float width,float rise=0,int direction=0,bool reverse=false,bool walk=false) {
        world::Tile tile;
        world::Instance owner;
        owner.id=44;
        owner.surface=true;
        world::Path through;
        through.object_id=owner.id;
        through.width=2.5f;
        through.points={{0,10,0},{0,10,40}};
        auto bay=through;
        bay.direction=direction;
        bay.points={{width,10+rise,4},{width,10+rise,36}};
        if(reverse) std::swap(bay.points[0],bay.points[1]);
        tile.paths={through,bay};
        if(walk) {
            auto island=through;
            island.kind=1;
            island.width=.5f;
            island.points={{width/2,10.15f,4},{width/2,10.15f,36}};
            tile.paths.push_back(island);
        }
        tile.add_junction(owner);
        return tile;
    };
    // Near the Nervenklinik terminus the bus lane and the adjoining lane
    // are about 5.406 m apart. Each has a swept radius of only 2.05 m.
    for(bool reverse:{false,true}) {
        const auto joined=pair(5.406f,.08f,reverse?1:0,reverse);
        for(int i=0;i<=100;++i) {
            const auto road=joined.road_height(2.703f,5+.30f*float(i),10);
            CHECK(road && near(*road,10.04f,.015f));
        }
        CHECK(!joined.road_height(2.703f,1,10)); // Beyond the shorter lane
    }
    CHECK(!pair(6).road_height(3,20,10));                  // Wider gap
    CHECK(!pair(5.406f,.4f).road_height(2.7f,20,10));     // Height difference
    CHECK(!pair(5.406f,0,1).road_height(2.7f,20,10));     // Opposing carriageways
    CHECK(!pair(5.406f,0,2).road_height(2.7f,20,10));     // Two-way path
    const auto island=pair(5.406f,0,0,false,true).road_height(2.7f,20,10);
    CHECK(island && near(*island,10.15f));                 // Pedestrian refuge
}

void test_junction_pavement() {
    const auto pair=[](float x,float y,bool reverse=false,bool crossing=false) {
        world::Tile tile;
        world::Instance owner;
        owner.id=42;
        owner.surface=true;
        world::Path road;
        road.object_id=owner.id;
        road.width=2.5f;
        road.points={{0,10,0},{0,10,40}};
        world::Path foot;
        foot.object_id=owner.id;
        foot.kind=1;
        foot.width=.5f;
        foot.points={{x,y,2},{x,y,38}};
        if(reverse) std::swap(foot.points.front(),foot.points.back());
        if(crossing) foot.points={{x-2,y,20},{x+3,y,20}};
        tile.paths={road,foot};
        tile.add_junction(owner);
        return tile;
    };
    for(bool reverse:{false,true}) {
        const auto tile=pair(6,10.15f,reverse);
        CHECK(near(*tile.road_height(0,20,10),10));
        CHECK(near(*tile.road_height(1.9f,20,10),10));
        for(float x:{2.3f,3.f,4.f,5.7f})
            CHECK(near(*tile.road_height(x,20,10),10.15f));
        CHECK(!tile.road_height(-3,20,10));
        CHECK(!tile.road_height(3,-1.5f,10));
        // A close stop-side walk meets the lane halfway between the
        // centrelines. The ordinary 2.05 m sweep would cover both probes.
        const auto bay=pair(3.68f,10.15f,reverse);
        const auto lane=bay.road_height(1.79f,20,10);
        const auto kerb=bay.road_height(1.89f,20,10);
        CHECK(lane && near(*lane,10));
        CHECK(kerb && near(*kerb,10.15f));
    }
    const auto grade=pair(6,10.23f);
    const auto q=grade.road_height(3.4f,20,10);
    CHECK(q && near(*q,10.19f,.025f));
    CHECK(!pair(8.2f,10.15f).road_height(3,20,10)); // Wide verge
    CHECK(!pair(6,14).road_height(3,20,10));       // Different deck
    CHECK(!pair(6,10.15f,false,true).road_height(3.4f,17,10)); // Transverse footpath
}

void test_junction_corners() {
    const auto corner=[](bool closed,bool island,float rise,float width) {
        world::Tile tile;
        world::Instance owner;
        owner.id=45;
        owner.surface=true;
        world::Path road;
        road.object_id=owner.id;
        road.width=2.5f;
        road.points={{0,10,0},{0,10,40}};
        world::Path turn;
        turn.object_id=owner.id;
        turn.kind=island?0:1;
        turn.width=.5f;
        const auto y=10.f+(island?0.f:.15f)+rise;
        turn.points={{0,y,10},{width,y,10},{width-1.3f,y,13},{width,y,16}};
        if(closed) turn.points.push_back({0,y,16});
        tile.paths={road,turn};
        tile.add_junction(owner);
        return tile;
    };
    const auto enclosed=corner(true,false,0,6);
    CHECK(near(*enclosed.road_height(1.8f,13,10),10));
    const auto walk=enclosed.road_height(2.7f,13,10);
    CHECK(walk && near(*walk,10.15f));
    CHECK(!corner(false,false,0,6).road_height(2.7f,13,10)); // Open verge
    CHECK(!corner(true,true,0,7).road_height(2.7f,13,10));   // Traffic island
    CHECK(!corner(true,false,0,10).road_height(2.7f,13,10)); // Larger courtyard
    CHECK(!corner(true,false,.31f,6).road_height(2.7f,13,10)); // Incompatible height
    CHECK(!enclosed.road_height(-2.8f,13,10));
}

void test_junction_decks() {
    world::Instance owner;
    owner.id=25;
    owner.surface=true;
    const auto level=[&](float y,bool across) {
        world::Path p;
        p.object_id=owner.id;
        p.width=3.f;
        if(across) p.points={{-25,y,0},{25,y,0}};
        else p.points={{0,y,-25},{0,y,25}};
        return p;
    };
    for(bool reverse:{false,true}) {
        world::Tile tile;
        auto ramp=level(10,true);
        ramp.points.front().y=9;
        ramp.points.back().y=11;
        tile.paths={level(0,false),ramp,level(-6,true)};
        if(reverse) std::reverse(tile.paths.begin(),tile.paths.end());
        tile.add_junction(owner);
        CHECK(tile.warnings.empty());
        for(float t:{-6.f,-2.f,-.5f,0.f,1.f,3.f,5.f}) {
            const auto low=tile.road_height(t,0,-6);
            const auto middle=tile.road_height(0,t,0);
            const auto high=tile.road_height(t,0,10);
            CHECK(low && near(*low,-6));
            CHECK(middle && near(*middle,0));
            CHECK(high && near(*high,10+.04f*t,.01f));
        }
        CHECK(tile.roads.materials.front().double_sided);
        for(std::size_t i=0;i<tile.roads.indices.size();i+=3) {
            auto y=[&](std::size_t j){return tile.roads.vertices[tile.roads.indices[i+j]].position.y;};
            CHECK(std::abs(y(0)-y(1))<.2f && std::abs(y(1)-y(2))<.2f);
        }
    }
    // An elevated spline mouth can end directly above a through lane.
    // Its apron and trimming plane must affect only the upper surface.
    world::Tile underpass;
    underpass.paths={level(0,true)};
    underpass.approaches.push_back({owner.id,{0,5.8f,0},{0,0,1},-6,6,-7,7});
    underpass.add_junction(owner);
    for(float x:{-4.f,0.f,4.f}) {
        const auto under=underpass.road_height(x,-1.5f,0);
        const auto top=underpass.road_height(x,-1.5f,5.8f);
        const auto beyond=underpass.road_height(x,.5f,0);
        CHECK(under && near(*under,0) && beyond && near(*beyond,0));
        CHECK(top && near(*top,5.8f));
    }
    world::Tile excess;
    for(float y:{0.f,4.f,8.f,12.f,16.f}) excess.paths.push_back(level(y,false));
    excess.add_junction(owner);
    CHECK(!excess.warnings.empty() && near(*excess.road_height(0,0,12),12));
}

void test_junction_outlier() {
    Fixture files;
    write(files.root/"Scenery/BadArc.sco",
          "[surface]\n[absheight]\n"
          "[path]\n0\n0\n0\n0\n0\n20\n0\n0\n0\n3\n0\n0\n"
          "[path]\n9000\n0\n0\n0\n1\n3.14159\n0\n0\n0\n2.5\n0\n0\n"
          "[path]\n3\n0\n0\n0\n0\n20\n0\n0\n0\n3\n0\n0\n");
    write(files.root/"Scenery/LongRoad.sco",
          "[surface]\n[absheight]\n[path]\n9000\n0\n0\n0\n0\n100\n0\n0\n0\n3\n0\n0\n");
    write(files.map/"tile_0_0.map","[version]\n14\n[terrain]\n"
          "[object]\n0\nScenery\\BadArc.sco\n20\n100\n100\n10\n0\n0\n0\n0\n"
          "[object]\n0\nScenery\\LongRoad.sco\n21\n100\n100\n10\n0\n0\n0\n0\n"
          "[object]\n0\nScenery\\BadArc.sco\n22\n-9000\n100\n10\n0\n0\n0\n0\n");
    auto map=TerrainMap::load(files.map);
    Content content(files.root);
    world::Loader loader(content,files.map,map);
    auto tile=loader.load(0);
    CHECK(tile.warnings.size()==1 && tile.warnings[0].find("20:1")!=std::string::npos);
    CHECK(tile.paths.size()==6 && tile.paths[0].index==0 && tile.paths[1].index==2);
    CHECK(tile.paths[2].object_id==21 && tile.paths[3].object_id==22);
    CHECK(tile.paths[4].index==1 && near(tile.paths[4].points.front().x,0));
    tile.add_junction(tile.objects[0]);
    CHECK(near(*tile.road_height(101,110,10),10));
}

void test_graded_junction() {
    Fixture files;
    write(files.root/"Scenery/Approach.sco",
          "[surface]\n[absheight]\n[crossing_heightdeformation]\nunused.o3d\n"
          "[splinehelper]\nSplines\\Test.sli\n3\n0\n30\n90\n0\n0\n"
          "[splinehelper]\nSplines\\Test.sli\n0\n0\n50\n0\n0\n0\n"
          "[path]\n1\n0\n0.1\n0\n0\n50\n0\n0\n0\n3\n0\n0\n");
    const std::string layout="[version]\n14\n[terrain]\n"
        "[object]\n0\nScenery\\Approach.sco\n20\n100\n100\n10\n0\n0\n0\n0\n"
        "[spline]\n0\nSplines\\Test.sli\n10\n0\n0\n100\n11.6\n150\n0\n24\n0\n8\n8\n0\n0\n0\n0\n0\n\n";
    write(files.map/"tile_0_0.map",layout);
    auto map=TerrainMap::load(files.map);
    Content content(files.root);
    world::Loader loader(content,files.map,map);
    auto tile=loader.load(0);
    CHECK(tile.paths.size()==3 && tile.approaches.size()==2);
    const auto& path=tile.paths.back();
    CHECK(near(path.points.front().y,10.1f));
    CHECK(near(path.points.back(),tile.paths.front().points.front()));
    CHECK(near(tile.approaches[0].position.y,10.5f,.002f));
    CHECK(near(tile.approaches[1].position.y,11.7f));
    tile.add_junction(tile.objects[0]);
    CHECK(near(*tile.road_height(101,130,10),10.5f,.025f));
    CHECK(near(*tile.road_height(101,150,11),11.7f,.025f));
    // Two different elevations at the same XZ position are ambiguous.
    // Never blend a ramp between coincident roads on different decks.
    write(files.map/"tile_0_0.map",layout+
        "[spline]\n0\nSplines\\Test.sli\n11\n0\n0\n100\n15\n150\n0\n24\n0\n8\n8\n0\n0\n0\n0\n0\n\n");
    tile=loader.load(0);
    CHECK(near(tile.approaches[0].position.y,10.1f));
    CHECK(near(tile.approaches[1].position.y,10.1f));
    CHECK(near(tile.paths.back().points.back().y,10.1f));
}

void test_cross_tile_grade() {
    Fixture files;
    write(files.map/"global.cfg","[map]\n0\n0\ntile_0_0.map\n[map]\n0\n1\nnorth.map\n");
    grid(files.map/"north.map.terrain",60,10);
    // The helper faces inward, 20 m away. The actual vehicle lane continues
    // across a 15 mm joint into a 0.9 m higher spline on the next tile.
    const std::string paths =
        "[splinehelper]\nSplines\\Test.sli\n0\n0\n70\n180\n0\n0\n"
        "[path]\n1\n0\n0.1\n0\n0\n50\n0\n0\n0\n3\n0\n0\n";
    write(files.root/"Scenery/Graded.sco",
          "[surface]\n[absheight]\n[crossing_heightdeformation]\nunused.o3d\n"+paths);
    write(files.map/"tile_0_0.map",
          "[version]\n14\n[terrain]\n[object]\n0\nScenery\\Graded.sco\n20\n100\n250\n10\n0\n0\n0\n0\n");
    const std::string north = "[version]\n14\n[terrain]\n"
        "[spline]\n0\nSplines\\Test.sli\n31\n0\n0\n100\n10.9\n0.015\n0\n24\n0\n0\n0\n0\n0\n0\n0\n0\n\n";
    write(files.map/"north.map", north);
    auto map=TerrainMap::load(files.map);
    Content content(files.root);
    auto load=[&](bool enabled, bool reverse=false) {
        world::Loader loader(content,files.map,map,{},enabled);
        if (reverse) (void)loader.load(1);
        return loader.load(0);
    };
    const auto vanilla=load(false);
    CHECK(vanilla.grades.empty() && near(vanilla.paths[0].points.back().y,10.1f));
    auto fitted=load(true);
    CHECK(fitted.warnings.empty() && fitted.grades.size()==1);
    CHECK(near(fitted.paths[0].points.front(),{101,10.1f,250}));
    CHECK(near(fitted.paths[0].points.back(),{101,11,300}));
    CHECK(near(load(true,true).paths[0].points.back(),fitted.paths[0].points.back()));
    CHECK(fitted.paths[0].index==vanilla.paths[0].index);
    CHECK(fitted.objects[0].grade_index==1);
    const auto &grade=fitted.grades.at(fitted.objects[0].grade_index-1);
    CHECK(near(grade.offset({101,0,275}),.45f));
    CHECK(near(grade.offset({120,0,300}),0));
    // Static mesh positions and normals must remain in model space.
    Mesh mesh;
    const auto pose=Mat4::translation({100,10,250})*Mat4::scale({-1,2,1});
    for (float z:{0.f,25.f,50.f})
        for (float x:{-3.f,3.f})
            mesh.vertices.push_back({{x,.05f,z},{0,1,0},x,z});
    mesh.indices={0,1,2,2,1,3,2,3,4,4,3,5};
    grade.apply(mesh,pose);
    const auto &v=mesh.vertices[2];
    CHECK(near(pose.point(v.position),{103,10.55f,275}));
    CHECK(near(length(v.normal),1) && v.normal.z<-.01f && v.normal.y>.99f);
    CHECK(v.u==-3 && v.v==25 && mesh.indices.size()==12);
    CHECK(near(pose.point(mesh.vertices[4].position).z,300.015f));
    world::SurfaceIndex contact;
    contact.add(mesh,pose);
    CHECK(near(contact.sample(101,275,10)->elevation,10.55f));
    CHECK(near(contact.sample(101,300,10)->elevation,11));
    auto guarded=grade;
    CHECK(!guarded.check_deck(contact));
    CHECK(near(guarded.offset({101,0,300}),0));
    fitted.add_junction(fitted.objects[0]);
    CHECK(near(*fitted.road_height(101,275,10),10.55f,.02f));

    // Apply the neighbour's dated edits even before it is streamed.
    write(files.map/"Chrono/001/Chrono.cfg","[startdate]\n19920601\n");
    write(files.map/"Chrono/001/north.map","[version]\n14\n[selspline]\n31\n[delete]\n");
    using namespace std::chrono;
    CHECK(world::Loader(content,files.map,map,1992y/May/31,true).load(0).grades.size()==1);
    CHECK(world::Loader(content,files.map,map,1992y/June/1,true).load(0).grades.empty());

    // Stacked roads, a malformed adjacent tile and unmarked junctions
    // must never trigger an inferred mesh correction.
    write(files.map/"north.map",north+
          "[spline]\n0\nSplines\\Test.sli\n32\n0\n0\n100\n20\n0.015\n0\n24\n0\n0\n0\n0\n0\n0\n0\n0\n\n");
    CHECK(load(true).grades.empty());
    write(files.map/"north.map","[version]\n14\n[spline]\n0\nMissing.sli\n1\n");
    CHECK(load(true).grades.empty());
    write(files.map/"north.map",north);
    write(files.root/"Scenery/Graded.sco","[surface]\n[absheight]\n"+paths);
    CHECK(load(true).grades.empty());
}

void test_adjoining_junctions() {
    Fixture files;
    Content content(files.root);
    const auto map=TerrainMap::load(files.map);
    const std::string first=
        "[object]\n0\nScenery\\Ramp.sco\n51\n100\n100\n10\n0\n0\n0\n0\n";
    const std::string second=
        "[object]\n0\nScenery\\Fixed.sco\n52\n100\n160\n10.3\n0\n0\n0\n0\n";
    write(files.root/"Scenery/Ramp.sco",
          "[surface]\n[absheight]\n[crossing_heightdeformation]\nunused.o3d\n"
          "[splinehelper]\nSplines\\Test.sli\n0\n0\n50\n0\n0\n0\n"
          "[path]\n1\n0\n0.1\n0\n0\n50\n0\n0\n0\n2\n0\n0\n"
          "[path]\n-1\n0\n0.1\n0\n0\n50\n0\n0\n0\n2\n0\n0\n");
    const std::string fixed="[surface]\n[absheight]\n"
        "[splinehelper]\nSplines\\Test.sli\n0\n0\n-10\n180\n0\n0\n"
        "[path]\n1\n-10\n0.1\n0\n0\n20\n0\n0\n0\n2\n0\n0\n";
    const auto lane="[path]\n-1\n-10\n0.1\n0\n0\n20\n0\n0\n0\n2\n0\n0\n";
    write(files.root/"Scenery/Fixed.sco",fixed+lane);
    auto load=[&](bool reverse) {
        write(files.map/"tile_0_0.map","[version]\n14\n[terrain]\n"+
              (reverse ? second+first : first+second));
        return world::Loader(content,files.map,map,{},true).load(0);
    };
    for (bool reverse:{false,true}) {
        auto tile=load(reverse);
        const auto ramp_index=reverse?1u:0u;
        CHECK(tile.grades.size()==1 && tile.objects[ramp_index].grade_index==1);
        CHECK(tile.objects[1-ramp_index].grade_index==0);
        auto &ramp=tile.paths[reverse?2:0], &flat=tile.paths[reverse?0:2];
        CHECK(near(ramp.points.front().y,10.1f));
        CHECK(near(ramp.points.back(),flat.points.front()));
        CHECK(near(flat.points.back().y,10.4f));
        CHECK(near(tile.approaches[ramp_index].position.y,10.4f));
        if (reverse) {
            // A scenery overlay can compact the placement list. The
            // surviving grade reference must follow its placement.
            tile.objects.erase(tile.objects.begin());
            CHECK(near(tile.grades.at(tile.objects.front().grade_index-1)
                       .offset({100,0,150}),.3f));
        }
    }
    // One matching lane alone cannot identify a fixed neighbouring junction.
    write(files.root/"Scenery/Fixed.sco",fixed);
    CHECK(load(false).grades.empty());
    write(files.root/"Scenery/Fixed.sco",
          "[crossing_heightdeformation]\nunused.o3d\n"+fixed+lane);
    CHECK(load(false).grades.empty());
}

void test_layout() {
    Fixture files;
    auto map = TerrainMap::load(files.map);
    Content content(files.root);
    world::Loader loader(content,files.map,map);
    auto tile = loader.load(0);
    CHECK(tile.warnings.empty());
    CHECK(tile.splines.size()==2 && tile.splines[1].mirror && tile.splines[1].align_terrain==3);
    CHECK(tile.layers.size()==2 && tile.layers[0].resolution_log2==9 && tile.layers[0].scale==4);
    CHECK(!tile.layers[0].texture.empty() && !tile.layers[1].mask.empty() && !tile.lightmap.empty());
    CHECK(tile.water_mesh.vertices.size()==4 && tile.water_mesh.indices.size()==6);
    CHECK(tile.paths.size()==6 && tile.paths[0].rules[0].value==30);
    CHECK(tile.paths[2].direction==1 && tile.paths[2].points.front().x==-1);
    CHECK(tile.paths[4].signal==0 && !tile.paths[4].spline);
    CHECK(near(tile.paths[4].points.front(),{95,11.1f,100}));
    CHECK(near(tile.paths[4].points.back(),{105,11.1f,100}));
    CHECK(tile.signals.size()==1 && tile.signals.front().lights[0].phases.size()==2);
    CHECK(tile.objects.size()==9);
    CHECK(near(tile.objects[8].transform.point({}),{5,15,10}));
    CHECK(tile.objects[8].editor_only && tile.objects[8].carpark_p && !tile.objects[0].carpark_p);
    CHECK(tile.objects[8].sound && !tile.objects[0].sound);
    CHECK(tile.objects[8].fixed && near(tile.objects[8].box_size,{1,3,2}));
    CHECK(near(tile.objects[8].box_centre,{4,6,5}));
    CHECK(tile.objects[6].signal_head && tile.objects[6].breakaway);
    CHECK(near(tile.objects[0].transform.point({}),{1,10.2f,2}));
    CHECK(tile.objects[4].repetition==4 && tile.objects[4].tree && !tile.objects[4].editor_only);
    CHECK(near(tile.objects[4].transform.point({}),{1,12.05185f,22}));
    CHECK(tile.objects[6].variable_parent==20 && tile.objects[6].signal==0);
    CHECK(near(tile.objects[6].transform.point({}),{100,14,98}));
    CHECK(tile.stops.size()==1 && tile.stops[0].name=="West" && tile.stops[0].suffix=="A");
    CHECK(near(tile.stops[0].position,{99,10.2f,80}) && near(tile.stops[0].heading,135));
    CHECK(tile.stops[0].alighting==5 && tile.stops[0].range==25 && tile.stops[0].side==1);
    CHECK(near(*tile.road_height(1,2),10.1f));
    CHECK(near(*tile.road_height(1,18),11.1f));
    CHECK(!tile.road_height(6,2));
    CHECK(!tile.road_height(100,100));
    CHECK(near(tile.roads.vertices[0].normal,{0,1,0}));
    CHECK(near(tile.roads.vertices[10].v,-2.4f));
    tile.add_junction(tile.objects[5]);
    CHECK(near(*tile.road_height(100,100),11.1f));
    CHECK(near(*tile.road_height(100,97),11.25f));
    for (const auto& vertex : tile.roads.vertices) CHECK(near(length(vertex.normal),1));
    for (auto i : tile.roads.indices) CHECK(i < tile.roads.vertices.size());
    for (const auto& part : tile.roads.parts) {
        CHECK(part.first_index+part.index_count<=tile.roads.indices.size());
        CHECK(part.material<tile.roads.materials.size());
    }
    write(files.map/"tile_0_0.map","[version]\n14\n"
          "[spline]\n0\nUnused.sli\n9\n0\n10\n0\n10\n0\n0\n0\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
          "[spline]\n0\nsplines\\test.sli\n10\n9\n11\n0\n10\n0\n0\n12\n0\n0\n0\n0\n0\n0\n0\n0\n\n");
    auto empty=loader.load(0);
    CHECK(empty.warnings.empty() && empty.splines.size()==2 && empty.paths.size()==2);
    CHECK(empty.splines[0].length==0 && empty.paths[0].object_id==10);
    write(files.map/"tile_0_0.map","[version]\n14\n"
          "[spline]\n0\nUnused.sli\n9\n0\n10\n0\n10\n0\n0\n-12.265\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
          "[spline]\n0\nsplines\\test.sli\n10\n9\n11\n0\n10\n0\n0\n12\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
          "[splineAttachement]\n0\nscenery\\tree.sco\n15\n1\n1\n0.2\n2\n0\n0\n0\n0\n0\n1\n0\n");
    const auto recovered=loader.load(0);
    CHECK(recovered.warnings.size()==1 && recovered.warnings[0].find("length for 9")!=std::string::npos);
    CHECK(recovered.splines.size()==2 && recovered.splines[0].length==0 && recovered.paths.size()==2);
    CHECK(recovered.objects.size()==1 && near(recovered.objects[0].transform.point({}),{1,10.2f,2}));
    write(files.map/"tile_0_0.map","[version]\n14\n[object]\n0\n../missing.sco\n12\n3\n4\n0\n0\n0\n0\n0\n");
    CHECK(loader.load(0).warnings.size()==1);
    write(files.map/"tile_0_0.map","[version]\n14\n[spline]\n0\nMissing.sli\n1\n");
    bool failed = false;
    try { loader.load(0); } catch (const std::runtime_error&) { failed = true; }
    CHECK(failed);
}

} // namespace

int main() {
    try { test_geometry(); test_layout(); test_accented_references(); test_waiting_areas(); test_rail_detector(); test_graded_junction(); test_junction_pavement();
          test_cross_tile_grade(); test_adjoining_junctions();
          test_junction_mouth(); test_parallel_lanes();
          test_junction_decks(); test_junction_corners(); test_junction_outlier(); test_bridge_detector(); test_wall_contact(); test_extended_decks(); }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
    std::cout << "Native world geometry and placement tests passed\n";
}
