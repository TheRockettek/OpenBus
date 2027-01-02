#include "../platform_fixture.hpp"
#include "editor/interface.hpp"
#include "editor/survey.hpp"
#include "platform/platform.hpp"
#include "world/traffic.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::editor;
void check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error(what);
}
void near(float a, float b, const std::string& what) {
    check(std::abs(a-b)<.0001f,what + " measured=" + std::to_string(a) + " expected=" + std::to_string(b));
}
template<class F>
void rejected(F f, std::string_view contains) {
    try { f(); }
    catch (const std::exception& e) {
        check(std::string_view(e.what()).find(contains) != std::string_view::npos,
              "unexpected failure " + std::string(e.what()));
        return;
    }
    throw std::runtime_error("expected failure " + std::string(contains));
}
void write(const fs::path& path, std::string_view body) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path,std::ios::binary);
    check(bool(out << body),"writing synthetic file");
}
std::string read(const fs::path& path) {
    std::ifstream in(path,std::ios::binary);
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
void grid(const fs::path& path, float elevation) {
    std::ofstream out(path,std::ios::binary);
    auto word = [&](std::uint32_t n) {
        for (int i=0; i<32; i+=8) out.put(static_cast<char>((n>>i)&255));
    };
    word(60);
    for (int i=0; i<61*61; ++i) word(std::bit_cast<std::uint32_t>(elevation));
    check(bool(out),"writing synthetic terrain");
}
struct Fixture {
    fs::path root = fs::temp_directory_path() /
        ("omsi-editor-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path game = root/"content", folder = game/"maps/Test", journal = root/"test.omproject";
    Fixture() {
        check(fs::create_directory(root),"test project path");
        write(game/"Texture/grass.bmp","texture fixture");
        write(game/"Texture/road.bmp","texture fixture");
        std::string image(18+2*2*3, '\0');
        image[2]=2; image[12]=2; image[14]=2; image[16]=24; image[17]=32;
        for (std::size_t i=18;i<image.size();i+=3) image[i]=42;
        write(game/"Texture/Stone.tga",image);
        write(game/"Texture/Detail/water.tga",image);
        write(folder/"global.cfg","[name]\nTest\n[friendlyname]\nFarm\n[description]\nOne\n\nTwo\n[end]\n"
                                  "[groundtex]\nTexture\\grass.bmp\nTexture\\grass.bmp\n0\n5\n16\n"
                                  "[groundtex]\nTexture\\road.bmp\nTexture\\grass.bmp\n9\n8\n32\n"
                                  "[map]\n0\n0\na.map\n[map]\n-1\n0\nb.map\n"
                                  "[map]\n0\n-1\nc.map\n[map]\n-1\n-1\nd.map\n");
        write(game/"maps/Other/global.cfg","[map]\n0\n0\nother.map\n");
        write(game/"Sceneryobjects/signs/Blue sign.sco",
              "[fixed]\n[boundingbox]\n2\n0.5\n4\n0\n0\n2\n[mesh]\nplate.x\n");
        write(game/"Sceneryobjects/signs/Helper.sco","[onlyeditor]\n[mesh]\nplate.x\n");
        write(game/"Sceneryobjects/signs/Surface.sco","[surface]\n[mesh]\nplate.x\n");
        write(game/"Sceneryobjects/signs/Empty.sco","[fixed]\n");
        write(game/"Sceneryobjects/signs/Lantern.sco",
              "[fixed]\n[maplight]\n0\n0\n3\n1\n0.8\n0.6\n4\n[mesh]\nplate.x\n");
        write(game/"Sceneryobjects/signs/model/plate.x",
              "xof 0303txt 0032\nMesh sign { 3; -1;0;0;, 1;0;0;, 0;2;0;; 1;3;0,1,2;; }");
        for (const auto* file : {"a.map","b.map","c.map","d.map"}) {
            write(folder/file,"[version]\n14\n[terrain]\n");
            grid(folder/(std::string(file)+".terrain"),10);
        }
        write(folder/"a.map","[version]\n14\n[terrain]\n"
            "[object]\n0\nSceneryobjects\\signs\\Blue sign.sco\n44\n45\n35\n1.5\n0\n0\n0\n1\nOld\n"
            "[object]\n0\nSceneryobjects\\signs\\Surface.sco\n45\n40\n30\n0\n0\n0\n0\n0\n");
    }
    ~Fixture() { std::error_code ec; fs::remove_all(root,ec); }
};

void lane_links() {
  Fixture f;
  write(f.game / "Splines/Marcel/invis_street.sli",
        "[onlyeditor]\n[path]\n0\n0\n0.1\n3\n0\n");
  write(f.game / "Splines/deck.sli", "[heightprofile]\n-25\n25\n0.1\n0.1\n");
  Content content(f.game);
  Workspace w(content, f.folder);
  Controller ctl(w);
  std::ostringstream out;
  ctl.execute("road Splines/Marcel/invis_street.sli 140 130 10 0 10 0 0", out);
  ctl.execute("road Splines/Marcel/invis_street.sli 150 150 10 90 10 0 0", out);
  auto t = w.load(0);
  world::LaneId from{0, t.splines.at(0).id, 0, false},
      to{0, t.splines.at(1).id, 0, false};
  rejected([&] { w.connect_lanes(from, to); }, "road surface");
  ctl.execute("road Splines/deck.sli 150 125 10 0 50 0 0", out);
  ctl.centre({0, 0}, {150, 150});
  DesktopOptions options;
  options.lane_editor = true;
  Interface lanes(ctl, options);
  lanes.top();
  lanes.view.distance = 72;
  lanes.frame(1170, 700);
  lanes.press(lanes.view.project({140, 10.1f, 135}).value());
  lanes.frame(1170, 700);
  lanes.press({182, 131});
  lanes.frame(1170, 700);
  auto exit = lanes.view.project({155, 10.1f, 150}).value();
  lanes.move(exit);
  lanes.frame(1170, 700);
  lanes.press(exit);
  auto verify = [&](Workspace &workspace) {
    auto &g = workspace.motor_graph({0, 0});
    auto next = [&](world::LaneId id) { return g.at(id).exits.at(0); };
    check(next(next(next(from))) == to, "turn connects across deck");
  };
  verify(w);
  rejected([&] { w.connect_lanes(from, to); }, "unconnected");
  w.undo();
  check(w.motor_graph({0, 0}).at(from).exits.empty(), "undo both arcs");
  w.redo();
  w.save(f.root / "link.obmap");
  Workspace restored(content, {}, f.root / "link.obmap");
  verify(restored);
  auto dest = f.root / "export/maps/Link";
  fs::create_directories(dest.parent_path());
  restored.bake(dest);
  for (auto name : {"Splines", "Sceneryobjects", "Texture"})
    fs::copy(f.game / name, f.root / "export" / name,
             fs::copy_options::recursive);
  Content baked(f.root / "export");
  Workspace exported(baked, dest);
  verify(exported);
}

void lane_directions() {
  Fixture f;
  write(f.game / "Splines/shared.sli",
        "[heightprofile]\n-3\n3\n0\n0\n[path]\n0\n0\n0\n3\n2\n");
  Content content(f.game);
  Workspace w(content, f.folder);
  Controller ctl(w);
  std::ostringstream out;
  ctl.execute("road Splines/shared.sli 10 30 10 0 20 0 0", out);
  ctl.execute("road Splines/shared.sli 10 50.8 10 0 20 0 0", out);
  auto t = w.load(0);
  auto first = t.splines.at(0).id, second = t.splines.at(1).id;
  const auto forward = world::LaneId{0, first, 0, false};
  const auto next = world::LaneId{0, second, 0, false};
  const auto reverse = world::LaneId{0, first, 0, true};
  check(w.motor_graph({0, 0}).at(forward).exits == std::vector{next},
        "repaired seam offered");
  auto rule = w.settings(forward);
  rule.speed = 30;
  rule.exits = {next};
  w.configure(forward, rule);
  ctl.execute("lane " + std::to_string(first) + " 0 rev close", out);
  world::Traffic graph;
  graph.add(w.load(0), {});
  graph.connect();
  auto live = graph.motor_lanes();
  check(live.size() == 3 &&
            std::ranges::find(live, reverse, &world::MotorLane::id) ==
                live.end(),
        "directional closure");
  auto item = std::ranges::find(live, forward, &world::MotorLane::id);
  check(item != live.end() && item->exits == std::vector{next},
        "forward seam intact");
  near(item->speed, 30, "directional speed");
  w.undo();
  check(w.settings(reverse) == world::LaneSettings{}, "reverse reset by undo");
  auto moved = w.segment({0, 0}, second);
  moved.start.x = 25;
  w.road(moved);
  check(w.motor_graph({0, 0}).at(forward).exits.empty(),
        "geometry edit invalidates candidates");
  w.undo();
  check(w.motor_graph({0, 0}).at(forward).exits.size() == 1,
        "undo refreshes candidates");
}

void network_tools() {
  Fixture f;
  write(f.game / "Splines/Marcel/str_0spur_4m.sli",
        "[heightprofile]\n0\n4\n0.1\n0.1\n");
  write(f.game / "Splines/Marcel/invis_street.sli",
        "[onlyeditor]\n[path]\n0\n0\n0.1\n3\n0\n");
  auto original = read(f.folder / "a.map");
  for (int id : {61, 62, 63})
    original += "[object]\n0\nSceneryobjects\\signs\\Blue sign.sco\n" +
                std::to_string(id) + "\n70\n60\n0\n" + (id == 63 ? "30" : "0") +
                "\n0\n0\n0\n";
  write(f.folder / "a.map", original);
  Content content(f.game);
  Workspace w(content, f.folder);
  Controller ctl(w);
  std::ostringstream log;
  ctl.execute("optimise map", log);
  check(!w.dirty() && log.str().find("duplicates=1") != std::string::npos,
        "duplicate preview " + log.str());
  ctl.execute("optimise map apply", log);
  check(w.load(0).objects.size() == 4 &&
            w.history().active.scenery.contains({{0, 0}, 62, 0}),
        "hide exact duplicate");
  w.save(f.root / "clean.obmap");
  Workspace clean(content, {}, f.root / "clean.obmap");
  check(clean.load(0).objects.size() == 4, "hidden after reload");
  w.undo();
  check(w.load(0).objects.size() == 5, "restore duplicate");
  rejected([&] { ctl.execute("crossing 150 150 10 0 5 15", log); }, "3 or 4");
  ctl.execute("crossing 23 150 13 0 4 15 level", log);
  near(w.map().sample(0, 23, 150).elevation, 13, "level junction centre");
  near(w.map().sample(w.index({-1, 0}), 300, 150).elevation, 13,
       "level shared boundary");
  near(w.map().sample(0, 23, 220).elevation, 10, "preserve distant terrain");
  w.undo();
  near(w.map().sample(0, 23, 150).elevation, 10,
       "undo levelling with crossing");
  for (int arms : {3, 4}) {
    w.crossing({0, 0}, {150, 10, 150}, 23, arms, 15);
    auto t = w.load(0);
    check(t.paths.size() == static_cast<size_t>(arms * (arms + 1)),
          "generated lanes");
    world::Traffic graph;
    graph.add(t, {});
    graph.connect();
    check(graph.stats().connections >=
              static_cast<size_t>(2 * arms * (arms - 1)),
          "traffic traverses junction");
    check(t.road_height(151, 152, 10).has_value(), "junction deck");
    w.undo();
    check(w.load(0).paths.empty(), "one-step junction undo");
  }
  w.redo();
  auto network = w.motor_graph({0, 0});
  auto entry = std::ranges::find_if(
      network, [](const auto &row) { return row.second.exits.size() == 3; });
  check(entry != network.end(), "crossing offers three exits");
  auto key = entry->first;
  auto &incoming = entry->second;
  auto target = incoming.exits.front();
  ctl.centre({0, 0}, {150, 150});
  DesktopOptions options;
  options.lane_editor = true;
  Interface lanes(ctl, options);
  lanes.top();
  lanes.view.distance = 72;
  lanes.frame(1170, 700);
  lanes.press(
      lanes.view.project(incoming.points[incoming.points.size() / 2]).value());
  lanes.frame(1170, 700);
  auto &points = network.at(target).points;
  lanes.press(lanes.view.project(points[points.size() * 2 / 3]).value(), true);
  check(w.settings(key).exits == std::vector{target},
        "Shift-click isolates the chosen turn");
  lanes.frame(1170, 700);
  lanes.press({216, 162});
  check(w.settings(key).speed == 55, "speed button");
  lanes.frame(640, 400);
  lanes.press({61, 181});
  check(w.settings(key).priority == 64, "compact priority button");
  lanes.escape();
  lanes.execute("lanes");
  lanes.text(std::to_string(key.object) + "/0 fwd end");
  lanes.accept();
  check(lanes.dialog == Dialog::None, "lane report centres editor");
  lanes.frame(1170, 700);
  lanes.press({52, 289});
  check(w.settings(key).exits.size() == 2, "report row opens lane controls");
  w.undo();
  const auto prefix = "lane " + std::to_string(key.object) + " 0 fwd ";
  rejected([&] { ctl.execute(prefix + "only 999999 0 fwd", log); },
           "disconnected");
  rejected([&] { ctl.execute(prefix + "speed 250", log); }, "invalid lane");
  rejected([&] { w.bake(f.root / "bad-export"); }, "lane rules");
  w.save(f.root / "lanes.obmap");
  Workspace replay(content, {}, f.root / "lanes.obmap");
  world::Traffic traffic;
  traffic.add(replay.load(0), {});
  traffic.connect();
  auto verify = [&] {
    auto live = traffic.motor_lanes();
    auto lane = std::ranges::find(live, key, &world::MotorLane::id);
    check(lane != live.end() && lane->exits == std::vector{target},
          "only selected turn routed");
    near(lane->speed, 55, "traffic speed");
    near(lane->priority, 64, "traffic priority");
  };
  verify();
  traffic.add(replay.load(1), {-300, 0, 0});
  traffic.connect();
  verify();
  ctl.execute(prefix + "close", log);
  traffic.add(w.load(0), {});
  traffic.connect();
  check(traffic.stats().lanes == 19, "closed direction excluded");
  w.undo();
  check(!w.settings(key).closed, "undo lane closure");
  w.redo();
  ctl.execute("reset-lanes", log);
  check(w.history().active.lanes.empty(), "reset tile");
  w.save(f.root / "crossing.obmap");
  Workspace restored(content, {}, f.root / "crossing.obmap");
  auto dest = f.root / "generated";
  restored.bake(dest);
  check(restored.load(0).paths.size() == 20 &&
            read(dest / "a.map").find("invis_street.sli") != std::string::npos,
        "generated crossing bake");
  check(read(f.folder / "a.map") == original, "source intact");
}

void road_project() {
  Fixture f;
  write(f.game / "Splines/road.sli",
        "[heightprofile]\n-3\n3\n0\n0\n[path]\n0\n0\n0\n3\n0\n");
  write(f.game / "Sceneryobjects/signs/Junction.sco",
        "[surface]\n[fixed]\n[path]\n0\n0\n0\n0\n0\n10\n0\n0\n0\n3\n0\n0\n["
        "mesh]\nplate.x\n");
  Content content(f.game);
  Workspace work(content, f.folder);
  Controller ctl(work);
  std::ostringstream log;
  const auto original = read(f.folder / "a.map");
  auto file = f.root / "city.obmap";
  work.save(file);
  check(read(file).starts_with("OPENBUS-MAP 1\n"), "OBMap snapshot");
  ctl.execute("road Splines/road.sli 10 10 10 0 20 0 1 0 0 5", log);
  ctl.execute("road Splines/road.sli 10.1 30 11 2 30 80 2 1 5 0", log);
  auto tile = work.load(0);
  check(tile.splines.size() == 2, "new splines");
  auto first = tile.splines[0], second = tile.splines[1];
  check(first.next == second.id && second.previous == first.id,
        "reciprocal spline links");
  near(second.start.x, 10, "snap sideways");
  near(second.start.y, 11, "snap elevation");
  near(second.point(0, 0, 30).y, 13, "curve rise");
  near(second.grade(0), .05f, "entry slope");
  auto change = work.segment({0, 0}, second.id);
  change.radius = 40;
  work.road(change);
  work.undo();
  near(work.load(0).splines[1].radius, 80, "undo reshape");
  work.redo();
  auto end = work.load(0).splines[1].point(0, 0, 30);
  editor::detail::Road junction;
  junction.junction = true;
  junction.file = "Sceneryobjects/signs/Junction.sco";
  junction.start = end;
  junction.start.x += .1f;
  rejected([&] { work.road(junction, 1, Workspace::Join{second.id, 9, 0}); },
           "no compatible");
  auto id = work.road(junction, 1, Workspace::Join{second.id, 0, 0});
  std::ostringstream lanes;
  work.lanes({0, 0}, lanes);
  check(lanes.str().find(" -> " + std::to_string(id)) != std::string::npos,
        "connected junction lane: " + lanes.str());
  ctl.centre({0, 0}, {10, 20});
  Interface ui(ctl, {});
  ui.frame(1170, 700);
  ui.press({185, 87});
  ui.frame(1170, 700);
  auto middle = ui.view.project({10.35f, 10, 20.8f});
  check(middle.has_value(), "road in view");
  check(ui.view.terrain(*middle).has_value(), "road terrain hit");
  ui.press(*middle, true);
  check(ui.dialog == Dialog::Road, "shift-click opens spline editor");
  ui.frame(640, 400);
  ui.escape();
  ui.frame(1170, 700);
  ui.press(*middle);
  check(ui.dialog == Dialog::Road, "click opens road placement");
  ui.dialog_open(Dialog::Textures);
  ui.text("road.sli");
  ui.accept();
  check(ui.dialog == Dialog::Road, "profile picker returns to road form");
  ui.escape();
  ui.frame(1170, 700);
  ui.press({60, 367});
  ui.frame(1170, 700);
  auto from = ui.view.project(first.point(0, 0, 10)).value();
  auto to = ui.view.project(first.point(0, 0, 10) + Point3{3, 0, 0}).value();
  auto revision = work.revision();
  ui.press(from);
  ui.move(to);
  ui.frame(1170, 700);
  check(revision == work.revision(), "preview does not publish");
  ui.escape();
  ui.release(to);
  check(revision == work.revision(), "cancel bend");
  ui.frame(1170, 700);
  ui.press(from);
  ui.release(to);
  auto arc = work.load(0).splines.at(0);
  check(arc.radius < 0 &&
            std::abs(arc.point(0, 0, arc.length / 2).x - 13) < .01f,
        "midpoint bend");
  near(arc.point(0, 0, arc.length).z, 30, "fixed endpoint");
  work.undo();
  ui.frame(1170, 700);
  auto start = ui.view.project(first.start).value();
  auto moved = ui.view.project({12, 10, 11}).value();
  ui.press(start);
  ui.move(moved);
  ui.wheel(2, false);
  ui.release(moved);
  arc = work.load(0).splines.at(0);
  check(std::abs(arc.start.x - 12) < .01f &&
            std::abs(arc.start.y - 10.2f) < .01f,
        "drag and lift start");
  near(arc.point(0, 0, arc.length).y, 11, "preserve end elevation");
  work.undo();
  work.create_tile({1, 0}, 10);
  ctl.execute("road Splines/road.sli 280 125 10 90 20 0 0", log);
  ctl.execute("tile 1 0", log);
  ctl.execute("road Splines/road.sli 0.25 125 10 80 20 0 0 1", log);
  auto across = work.load(work.index({1, 0})).splines.at(0);
  near(across.start.x, 0, "cross-tile snap");
  check(across.previous == work.load(0).splines.at(2).id,
        "cross-tile predecessor");
  work.undo();
  work.undo();
  ctl.execute("road Splines/road.sli 10 10 10 0 20 0 0", log);
  work.save(file);
  check(read(f.folder / "a.map") == original, "source intact after save");
  write(f.folder / "a.map", "[version]\n14\n");
  Workspace opened(content, {}, file);
  check(opened.load(0).objects.size() >= 3,
        "snapshot retains original objects");
  near(opened.load(0).splines.at(1).radius, 40, "saved reshape");
  auto dest = f.root / "export/maps/Copy";
  fs::create_directories(dest.parent_path());
  rejected([&] { opened.bake(f.game / "maps/New"); }, "content tree");
  opened.bake(dest);
  rejected([&] { opened.bake(dest); }, "new export");
  for (auto name : {"Splines", "Sceneryobjects", "Texture"})
    fs::copy(f.game / name, f.root / "export" / name,
             fs::copy_options::recursive);
  Content exported(f.root / "export");
  Workspace copy(exported, dest);
  check(copy.load(copy.index({1, 0})).splines.size() == 1, "baked tile spline");
  near(copy.load(0).splines.at(1).radius, 40, "baked curve");
  std::ostringstream baked;
  copy.lanes({0, 0}, baked);
  check(baked.str() == lanes.str(), "baked lane connections");
  world::Traffic traffic;
  traffic.add(copy.load(0), {});
  traffic.connect();
  check(traffic.stats().connections >= 2,
        "traffic connects baked splines and junction");
  check(read(f.folder / "a.map") == "[version]\n14\n",
        "installed layout unchanged");
}

void gallery_controls() {
    Fixture f;
    const fs::path group="Sceneryobjects/Parks";
    const auto model=read(f.game/"Sceneryobjects/signs/Blue sign.sco");
    write(f.game/group/"Shelter.sco",model);
    write(f.game/group/"model/plate.x",read(f.game/"Sceneryobjects/signs/model/plate.x"));
    write(f.game/group/"Trees/model/plate.x",read(f.game/group/"model/plate.x"));
    for (int i=0;i<32;++i)
        write(f.game/group/"Trees"/("Tree "+std::to_string(i)+".sco"),model);
    write(f.game/"Sceneryobjects/signs/Street.sco",
          "[surface]\n[path]\n0\n-5\n0\n0\n0\n10\n0\n0\n0\n3\n0\n0\n[mesh]\nplate.x\n");
    for (int i=0;i<23;++i)
        write(f.game/("Sceneryobjects/Zoo"+std::to_string(i))/"Model.sco",model);
    const Content content(f.game);
    Workspace work(content,f.folder);
    Controller ctl(work);
    ctl.centre({0,0},{50,50});
    Interface ui(ctl,{});
    const auto draw=[&]() -> const auto& {return ui.frame(1200,700).ui.items;};
    const auto has=[&](const std::string& label) {
        const auto& items=draw();
        return std::ranges::any_of(items,[&](const auto& item){return item.text==label;});
    };
    const auto click=[&](const std::string& label) {
        const auto& items=draw();
        const auto row=std::ranges::find(items,label,&render::Overlay::Item::text);
        check(row!=items.end(),"gallery control "+label);
        const Pixel point{row->x+3,row->y+3};
        ui.press(point);
        ui.release(point);
    };
    ui.dialog_open(Dialog::Assets);
    check(has("Parks"),"root folder list");
    ui.move({60,215});
    ui.wheel(-12,false);
    check(has("Zoo9") && has("Shelter.sco"),"folder wheel independent of model selection");
    ui.press({220,645});
    ui.move({220,184});
    ui.release({220,184});
    click("Parks");
    check(has("MODELS   33") && has("Trees") && !has("Blue sign.sco"),"recursive folder contents");
    click("Used on tile");
    check(has("MODELS   0"),"usage filter stays in current folder");
    click("Library");
    click("Trees");
    check(has("MODELS   32") && !has("Shelter.sco"),"child folder");
    ui.press({595,190});
    ui.move({595,670});
    ui.release({595,670});
    check(has("Tree 9.sco") && !has("Tree 0.sco"),"drag model scrollbar to end");
    ui.choose(1);
    check(has("Tree 1.sco"),"arrows reveal selected model");
    click("Up");
    check(has("MODELS   33"),"parent folder");
    click("Root");
    click("Used on tile");
    check(has("MODELS   2") && has("Blue sign.sco") && has("Tile 1"),"active tile usage");
    ui.escape();
    const auto extra=work.add({-1,0},group/"Shelter.sco",{40,0,20},0);
    const auto map_scope=[&] {
        ui.dialog_open(Dialog::Assets);
        click("Used on map");
        const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while (has("Scanning the map...") && std::chrono::steady_clock::now()<until)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
    };
    map_scope();
    check(has("MODELS   3") && has("Shelter.sco") && has("Map 1"),"map scope includes project placements");
    ui.escape();
    work.hidden(extra,true);
    map_scope();
    check(has("MODELS   2") && !has("Shelter.sco"),"map usage excludes hidden scenery");
    click("Library");
    ui.text("Street.sco");
    check(has("Use as prop"),"road geometry offers explicit visual placement");
    click("Use as prop");
    check(ui.tool==Tool::Place,"choose visual placement");
    const auto prop=work.add({0,0},ctl.palette,{50,0,35},90);
    work.pose(prop,{60,1,45},45);
    work.save(f.journal);
    Workspace restored(content,{},f.journal);
    const auto tile=restored.load(0);
    const auto& obj=tile.objects.back();
    check(obj.id==prop.id && !obj.surface && obj.no_collision && tile.paths.empty() &&
          restored.describe(prop).prop && restored.project().serialize().contains("\nprop "),
          "visual road prop survives reload without paths or collision");
    rejected([&]{restored.describe({{0,0},45,0});},"road object");
    auto unsafe=restored.project().serialize();
    unsafe.replace(unsafe.find("\nprop ")+1,4,"add");
    rejected([&]{detail::parse(content,unsafe);},"visual prop");
    restored.hidden(prop,true);
    check(restored.load(0).objects.size()==2,"hide visual copy without removing a road");
    restored.undo();
    check(restored.load(0).objects.size()==3,"undo restores the visual copy");
}

void scenery_browser() {
    Fixture f;
    const fs::path sign = u8"Sceneryobjects/signs/\u8eca\u7ad9.sco";
    const fs::path texture = u8"Texture/\u9053\u8def.tga";
    write(f.game/sign,read(f.game/"Sceneryobjects/signs/Blue sign.sco"));
    write(f.game/texture,read(f.game/"Texture/Stone.tga"));
    const Content content(f.game);
    Workspace work(content,f.folder);
    Controller ctl(work);
    DesktopOptions options;
    Interface ui(ctl,options);
    ui.dialog_open(Dialog::Assets);
    ui.text(platform::utf8(sign.stem()));
    check(ui.frame(1152,675).draws.size()==2,"Unicode scenery preview");
    ui.accept();
    check(ctl.palette==sign && work.textures(platform::utf8(texture.stem()))==std::vector{texture},
          "Unicode scenery choice and texture search");
    const auto site=work.add({-1,0},ctl.palette,{290,0,35},0);
    work.save(f.journal);
    Workspace reopened(content,{},f.journal);
    check(reopened.describe(site).file==sign,"Unicode scenery survives project reload");
    Controller current(reopened);
    current.centre({0,0},{5,35});
    View view(current);
    const auto& scene=view.frame(1152,675);
    bool found=false;
    for (const auto& draw:scene.draws)
        if(draw.placement==site.id) {
            near(draw.world.point({}).x,-10,"adjacent scenery uses its tile origin");
            found=true;
        }
    check(found && view.targets()==1,"adjacent scenery visible but excluded from active picks");
    view.neighbour(-1,0);
    view.frame(1152,675);
    const auto pixel=view.project({290,10.6f,35});
    const auto pick=pixel?view.pick(*pixel):std::nullopt;
    check(pick && pick->site==site,"switching tiles makes the neighbouring sign editable");
}

void terrain(const Fixture& f) {
    const Content c(f.game);
    Workspace work(c,f.folder);
    const Centre points[]{{0,0},{0,0},{0,0}};
    work.sculpt({0,0},points,10,Brush::Raise,3);
    check(work.history().cursor == 1 && work.dirty(),"group one brush stroke");
    auto verify = [&](float h) {
        for (int i : {0,-1}) for (int j : {0,-1}) {
            const auto& grid = work.map().grid(work.index({i,j}));
            near(grid.vertex(i?60:0,j?60:0),h,"four-way seam");
        }
    };
    verify(13);
    near(work.map().grid(1).vertex(59,0),11.5f,"negative tile radial falloff");
    near(work.map().grid(0).vertex(2,0),10,"outside brush radius");
    work.sculpt({0,0},points,0,Brush::Level,25);
    verify(25);
    work.sculpt({0,0},points,0,Brush::Smooth,1);
    const auto h = work.map().grid(0).vertex(0,0);
    check(h > 11 && h < 14,"smooth using adjacent tiles");
    verify(h);
    work.undo(); verify(25);
    work.undo(); verify(13);
    const auto old = work.project();
    work.undo(); verify(10);
    work.redo(); verify(13);
    work.sculpt({0,0},points,0,Brush::Level,11);
    rejected([&]{work.redo();},"no edit");
    auto separate = TerrainMap::load(f.folder);
    old.apply(separate,f.folder);
    near(separate.grid(0).vertex(0,0),13,"immutable snapshot");
    rejected([&]{old.apply(separate,f.folder);},"changed");
    rejected([&]{old.apply(separate,f.game/"maps/Other");},"map does not match");
    const auto before = work.project().serialize();
    rejected([&]{work.sculpt({0,0},points,0,Brush::Level,11000);},"invalid elevation");
    rejected([&]{work.sculpt({0,0},points,0,Brush::Smooth,1.1f);},"invalid stroke");
    check(work.project().serialize() == before,"failed edits do not publish");
    work.undo();
    work.save(f.journal);
    check(!work.dirty(),"successful save clears dirty state");
    Workspace again(c,{},f.journal);
    check(again.project().serialize() == work.project().serialize(),"canonical round trip");
    again.redo();
    near(again.map().grid(0).vertex(0,0),11,"redo survives a saved journal");
    near(TerrainMap::load(f.folder).grid(0).vertex(0,0),10,"source terrain unchanged");
}

void painting(const Fixture& f) {
    const Content c(f.game);
    Workspace work(c,f.folder);
    const Centre centres[]{{30,60},{30,60}};
    const auto raster = [&](std::size_t index) {
        auto tile = work.load(index);
        check(tile.layers.size()==2 && tile.layers[1].mask.empty(),"preserve base ground layers");
        auto masks = work.project().paint(tile,work.map());
        check(tile.layers.size() == masks.size()+2,"painted layer count");
        for (std::size_t n=2; n<tile.layers.size(); ++n)
            check(masks.contains(tile.layers[n].mask) && !tile.layers[n].detail.empty(),"published mask path");
        return masks;
    };
    const auto byte = [](const Project::Masks& masks,std::size_t index,int layer,int x,int y) {
        const auto path = ":terrainpaint/" + std::to_string(index) + "/" + std::to_string(layer);
        const auto& image = *masks.at(path);
        render::validate(image);
        check(image.width==512 && image.height==512,"mask dimensions");
        return image.rgba.at(static_cast<std::size_t>((y*512+x)*4+3));
    };
    work.paint({0,0},centres,8,1,.5f);
    auto first = raster(0);
    check(first.size()==1 && byte(first,0,1,51,409)==128 && byte(first,0,1,51,102)==0,
          "pixel orientation and per-stroke union");
    work.undo();
    check(raster(0).empty(),"paint undo");
    work.paint({0,0},centres,8,1,1);
    work.paint({0,0},centres,8,0,.5f);
    auto mixed = raster(0);
    check(mixed.size()==2 && byte(mixed,0,0,51,409)==128 && byte(mixed,0,1,51,409)==255,
          "source-over mixed masks");
    work.paint({0,0},centres,8,-1,.5f);
    auto faded = raster(0);
    check(byte(faded,0,0,51,409)==64 && byte(faded,0,1,51,409)==85,"proportional erasure");
    work.paint({0,0},centres,8,-1,1);
    auto erased = raster(0);
    check(byte(erased,0,0,51,409)==0 && byte(erased,0,1,51,409)==0,"restore original at centre");
    const Centre corner{0,0};
    work.paint({0,0},std::span{&corner,1},4,1,1);
    for (int x : {0,-1}) for (int z : {0,-1}) {
        const auto index = work.index({x,z});
        const auto masks = raster(index);
        check(byte(masks,index,1,x?511:0,z?0:511)==255,"paint across negative tile seams");
    }
    Controller controller(work);
    View view(controller);
    const auto& frame = view.frame(800,500);
    check(frame.images.size()==5,"current and neighbouring paint overlays reach the frame");
    const auto file = f.root/"paint.omproject";
    work.save(file);
    Workspace again(c,{},file);
    auto tile = again.load(0);
    auto replay = again.project().paint(tile,again.map());
    check(replay.at(":terrainpaint/0/1")->rgba==raster(0).at(":terrainpaint/0/1")->rgba,
          "deterministic mask replay");
    rejected([&]{work.paint({0,0},centres,8,2,1);},"layer index");
    rejected([&]{work.paint({0,0},centres,8,0,0);},"invalid terrain paint");
    rejected([&]{work.paint({0,0},centres,.5f,0,1);},"invalid terrain paint");
    auto bytes = read(file);
    const auto location = bytes.find("Texture/road.bmp");
    check(location!=std::string::npos,"source texture identity");
    bytes.replace(location,16,"Texture/worn.bmp");
    write(file,bytes);
    rejected([&]{Project::load(c,file);},"layer has changed");
}

void additions(const Fixture& f) {
    const Content c(f.game);
    Workspace w(c,f.folder);
    Controller ctl(w);
    std::ostringstream out;
    const auto run=[&](std::string_view cmd) { ctl.execute(cmd,out); };
    const auto at=[&](TileId id,int x,int z){return w.map().grid(w.index(id)).vertex(x,z);};
    check(w.map().friendly_name=="Farm" && w.map().description==std::vector<std::string>{"One","","Two"},
          "read map title and blank lines");
    run("title \"Brücke am Fluss\"");
    run("description \"Line one\" \"\" \"Line three\"");
    run("properties");
    check(w.map().name=="Test" && w.map().friendly_name=="Brücke am Fluss" &&
          w.map().description.back()=="Line three","preserve internal map name");
    run("description");
    check(w.map().description.empty(),"clear description");
    run("undo");
    check(w.map().description.size()==3,"restore description");
    rejected([&]{run("title \"  \"");},"empty");
    rejected([&]{w.properties({},std::vector<std::string>(129,"x"));},"128");
    rejected([&]{w.properties({},std::vector<std::string>(8,std::string(2048,'x')));},"8192");
    run("vertex 60 7 13");
    const auto source=w.project().serialize();
    rejected([&]{run("newtile 0 0 5");},"occupied");
    rejected([&]{run("newtile 1 0 10001");},"initial terrain");
    check(source==w.project().serialize(),"new tile validation is atomic");
    run("newtile 1 0 12");
    check(w.index({1,0})==4 && w.index({-1,-1})==3 && w.map().tiles.back().generated &&
          w.map().tiles.back().terrain.empty(),"appended terrain preserves original indices");
    near(at({1,0},0,7),13,"inherited earlier west edge brush");
    near(at({1,0},0,10),10,"inherited unmodified west edge");
    near(at({1,0},1,7),12,"flat interior");
    run("undo");
    check(ctl.tile==TileId{0,0} && w.map().tiles.size()==4,"undo removes generated tile and resets cursor");
    run("redo");
    run("tile 1 0");
    run("vertex 0 7 14");
    near(at({1,0},0,7),14,"sculpt generated edge");
    near(at({0,0},60,7),14,"mirror to existing tile");
    run("newtile 1 1 23");
    near(at({1,1},12,0),12,"generated neighbour edge");
    near(at({1,1},0,0),10,"shared generated corner");
    run("add \"Sceneryobjects/signs/Blue sign.sco\" 150 150 1");
    const auto generated=w.load(5);
    check(generated.splines.empty() && generated.objects.size()==1 && generated.layers.size()==2,
          "generated terrain accepts scenery without discovering files");
    near(generated.objects.front().transform.point({}).y,24,"new object rests on new ground");
    check(!w.project().changes_ground_lights(1,1),"ordinary scenery preserves authored light");
    run("add \"Sceneryobjects/signs/Lantern.sco\" 100 90");
    check(w.project().changes_ground_lights(1,1) && !w.project().changes_ground_lights(0,0),
          "new lamp changes owner lighting");
    run("undo");
    check(!w.project().changes_ground_lights(1,1),"undo lamp invalidation");
    run("textures stone");
    run("layer add \"texture/stone.tga\" \"\" 27 3 64");
    run("layer add \"Texture/Detail/water.tga\" \"Texture/Stone.tga\" 19 4 1024");
    run("layers");
    check(out.str().find("Texture/Stone.tga")!=std::string::npos &&
          out.str().find("log2=10 pixels=1024")!=std::string::npos,"display canonical files and sizes");
    check(w.ground(2).detail.empty() && w.ground(2).resolution==64 && w.ground(3).scale==19,
          "optional detail and requested repeat");
    run("paint 2 150 150 26");
    run("paint 3 150 150 15 0.5");
    auto inspect=[&](Workspace& work,int pixels) {
        auto tile=work.load(5);
        check(tile.layers.size()==4 && tile.layers[3].resolution_log2==10,"published custom ground layers");
        const auto masks=work.project().paint(tile,work.map());
        const auto& low=*masks.at(":terrainpaint/5/2");
        const auto& high=*masks.at(":terrainpaint/5/3");
        render::validate(low);
        render::validate(high);
        check(low.width==pixels && low.height==pixels && high.width==1024 && high.height==1024,
              "mixed mask dimensions");
        const auto centre=[](const Image& m) {
            return m.rgba.at(static_cast<std::size_t>((m.height/2*m.width+m.width/2)*4+3));
        };
        check(centre(low)==255 && centre(high)==128,"mixed mask coverage");
    };
    inspect(w,64);
    run("layer set 2 \"Texture/Detail/water.tga\" \"\" 12 5 128");
    inspect(w,128);
    run("undo"); inspect(w,64);
    run("redo");
    run("layer set 1 \"Texture/Stone.tga\" \"\" 5 0 256");
    world::Loader loader(c,f.folder,w.map());
    auto existing=loader.load(0);
    existing.layers[1].mask="installed.dds";
    w.project().apply(existing,w.map());
    check(existing.layers[1].mask=="installed.dds" && existing.layers[1].resolution_log2==8 &&
          existing.layers[1].texture.filename()=="Stone.tga","retain installed mask when changing a source pair");
    rejected([&]{run("layer set 1 \"Texture/Stone.tga\" \"\" 5 1 192");},"power-of-two");
    rejected([&]{run("layer add \"Texture/Stone.tga\" \"\" 3.5 1 128");},"repeats");
    rejected([&]{run("layer add \"Texture/Stone.tga\" \"\" 256 1 128");},"repeats");
    rejected([&]{run("layer add \"../Texture/Stone.tga\" \"\" 2 1");},"relative");
    rejected([&]{run("layer add \"maps/Test/global.cfg\" \"\" 1 1");},"relative");
    rejected([&]{run("layer add Texture/road.bmp \"\" 2 2");},"road.bmp");
    const auto file=f.root/"extended.omproject";
    w.save(file);
    Workspace again(c,{},file);
    check(again.project().serialize()==w.project().serialize() && again.map().tiles.size()==6,
          "extended history survives reopen");
    inspect(again,128);
    auto original=TerrainMap::load(f.folder);
    check(original.tiles.size()==4 && original.friendly_name=="Farm","source map stays intact");
    again.project().apply(original,f.folder);
    near(original.grid(4).vertex(0,7),14,"guarded grid replay");
    rejected([&]{again.project().apply(original,f.folder);},"occupied");
    auto journal=read(file);
    auto pos=journal.find("replace 1 \"Texture/road.bmp\"");
    check(pos!=std::string::npos,"replacement source guard");
    journal.replace(pos+11,16,"Texture/worn.bmp");
    write(file,journal);
    rejected([&]{Project::load(c,file);},"ground layer changed");
}

void scenery(const Fixture& f) {
    const Content c(f.game);
    Workspace work(c,f.folder);
    const Site old{{0,0},44,0};
    const auto original = work.describe(old);
    check(original.file == "Sceneryobjects/signs/Blue sign.sco","resolve case and spaces");
    rejected([&]{work.describe({{0,0},45,0});},"road object");
    rejected([&]{work.add({0,0},"Sceneryobjects/signs/Helper.sco",{0,0,0},0);},"independent");
    rejected([&]{work.add({0,0},"Sceneryobjects/signs/Empty.sco",{0,0,0},0);},"visible geometry");
    rejected([&]{work.add({0,0},"Sceneryobjects/../Helper.sco",{0,0,0},0);},"relative");
    rejected([&]{work.pose(old,{301,0,0},0);},"outside tile");
    rejected([&]{work.label(old,64,"");},"label number");
    rejected([&]{work.label(old,1,"bad\ntext");},"project text");
    work.pose(old,{50,2,35},90);
    work.label(old,1,"Königsplatz \"West\"");
    auto added = work.add({0,0},original.file,{50,.5f,35},-30);
    const Centre p{50,35};
    work.sculpt({0,0},std::span{&p,1},0,Brush::Raise,1);
    auto region = work.load(0);
    check(region.objects.size() == 3,"add scenery");
    const auto& sign = region.objects.at(0);
    near(sign.transform.point({}).x,50,"moved x");
    near(sign.transform.point({}).y,14.5f,"preserve original relative terrain and lift");
    near(sign.transform.vector({0,0,1}).x,1,"move heading");
    check(sign.labels.at(0) == "Old" && sign.labels.at(1) == "Königsplatz \"West\"","retain label slots");
    const auto& extra = region.objects.back();
    check(extra.id == added.id && extra.fixed && extra.box_size.x == 2,"addition metadata");
    near(extra.transform.point({}).y,11.5f,"added lift");
    work.hidden(old,true);
    check(work.load(0).objects.size() == 2,"hide original");
    work.hidden(added,true);
    check(work.load(0).objects.size() == 1,"hide addition");
    work.hidden(old,false);
    work.hidden(added,false);
    const auto out = f.root/"scenery.omproject";
    work.save(out);
    auto snapshot = Project::load(c,out);
    check(snapshot.serialize() == work.project().serialize(),"label encoding");
    auto map = TerrainMap::load(f.folder);
    world::Loader loader(c,f.folder,map);
    snapshot.apply(map,f.folder);
    auto changed = loader.load(0);
    changed.objects.front().transform = Mat4::translation({49,11.5f,35});
    snapshot.apply(changed,map);
    near(changed.objects.front().transform.point({}).x,49,"skip stale target");
    check(!changed.warnings.empty(),"warn stale target");
    auto linked = loader.load(0);
    linked.objects[1].parent_id = old.id;
    snapshot.apply(linked,map);
    near(linked.objects.front().transform.point({}).x,45,"preserve links");
    auto collision = loader.load(0);
    collision.objects[1].id = added.id;
    snapshot.apply(collision,map);
    check(collision.objects.size() == 2 && !collision.warnings.empty(),"id conflict");
}

void commands(const Fixture& f) {
    const Content content(f.game);
    Workspace work(content,f.folder);
    Controller ctl(work);
    std::ostringstream out;
    std::istringstream input("# synthetic batch\n"
        "tile -1 0\nvertex 60 0 22\nsample 300 0\n"
        "tile 0 0\nadd \"Sceneryobjects/signs/Blue sign.sco\" 2 3 1 90\n"
        "label 0 \"Brücke\"\nmove 4 5\nlift 2\nturn 90\nhide\nshow\n"
        "objects blue\nundo\nredo\nstatus\nhistory\n");
    ctl.batch(input,out);
    const auto tile = work.load(0);
    const auto& item = tile.objects.back();
    check(item.labels.at(0) == "Brücke" && item.transform.point({}).x == 4,"controller selection");
    near(item.transform.point({}).y,13,"controller lift");
    near(item.transform.vector({0,0,1}).z,-1,"controller yaw");
    near(work.map().grid(0).vertex(0,0),22,"absolute vertex and neighbour");
    check(out.str().find("height=22") != std::string::npos && out.str().find("added=") != std::string::npos,
          "readable status");
    rejected([&]{ctl.execute("raise 1 2 3 4 trailing",out);},"trailing");
    rejected([&]{ctl.execute("select -1",out);},"invalid scenery id");
    rejected([&]{ctl.execute("vertex 1.5 0 2",out);},"integer vertex");
    std::istringstream broken("\n# ignored\nhide\n");
    rejected([&]{ctl.batch(broken,out);},"batch line 3");
}

void coordinates() {
    Fixture f;
    const Content content(f.game);
    Workspace w(content,f.folder);
    Controller ctl(w);
    std::ostringstream out;
    const auto command=[&](std::string text){ctl.execute(text,out);};
    rejected([&]{command("geo");},"set an origin");
    rejected([&]{command("origin 90 0");},"latitude");
    rejected([&]{command("origin 1 -200");},"longitude");
    rejected([&]{command("origin 0 0 1e15");},"elevation");
    check(!w.dirty(),"invalid origin leaves no history");
    command("origin 52.525 13.405 17.123456789");
    const auto projection=w.projection().value();
    const auto centre=projection.project({});
    check(centre.tile_x==2440 && centre.tile_z==11276 && std::abs(centre.x-113.76809)<.001 &&
          std::abs(centre.z-233.11522)<.001 && std::abs(centre.height-17.123456789)<1e-10,
          "signed zoom 16 projection");
    for (const auto origin:{Geographic{52.525,13.405,7},Geographic{-33.845,-151.23,-39},
                            Geographic{0,0,0}}) {
        const Projection p(origin);
        for (const GridPoint sample: {GridPoint{},GridPoint{-1,-1,0,0,5},GridPoint{-2,5,12.4,296.8,13}}) {
            const auto geographic=p.location(p.project(sample));
            const auto local=p.unproject(p.address(geographic));
            check(local.tile_x==sample.tile_x && local.tile_z==sample.tile_z &&
                  std::abs(local.x-sample.x)<1e-6 && std::abs(local.z-sample.z)<1e-6 &&
                  std::abs(local.height-sample.height)<1e-6,"inverse geographic address");
        }
    }
    command("geo 0 0");
    command("tile -1 -1");
    command("locate 52.525 13.405");
    check(ctl.tile==TileId{0,0} && std::abs(ctl.focus.x)<.001 && std::abs(ctl.focus.z)<.001 &&
          out.str().find("elevation=27.123")!=std::string::npos,"find terrain height at origin");
    command("locate 50 0");
    check(ctl.tile==TileId{0,0} && out.str().find("available=0")!=std::string::npos,
          "out-of-map query preserves focus");
    command("coverage map");
    command("origin clear");
    check(!w.projection(),"clear conversion");
    command("undo");
    const auto before=w.project().serialize();
    w.save(f.journal);
    Workspace resumed(content,{},f.journal);
    check(resumed.project().serialize()==before && resumed.project().origin()==w.project().origin(),
          "full precision origin roundtrip");
    resumed.redo();
    check(!resumed.project().origin(),"origin redo");
    command("origin 0 0 3.25");
    command("profile 0 0");
    check(out.str().find("coverage tiles=4")!=std::string::npos &&
          out.str().find("samples=900 gaps=2821 low=13.250 high=13.250 mean=13.250")!=std::string::npos,
          "projected terrain coverage and height profile");
    rejected([&]{command("profile 99999 -1");},"world grid");
    const auto global=f.folder/"global.cfg";
    write(global,"[worldcoordinates]\n"+read(global));
    Workspace world(content,f.folder);
    check(world.projection().has_value() && !world.project().origin(),"native world grid");
    const auto native=world.projection().value();
    const GridPoint spot{2399,11279,152.3,215.4,30.2};
    const auto back=native.unproject(native.address(native.location(native.project(spot))));
    check(back.tile_x==spot.tile_x && back.tile_z==spot.tile_z && std::abs(back.z-spot.z)<1e-6 &&
          std::abs(back.x-spot.x)<1e-6,"latitude-dependent world tile roundtrip");
    rejected([&]{world.origin(Geographic{});},"fixed coordinate grid");
    rejected([&]{Workspace stale(content,{},f.journal);},"fixed coordinate grid");
}

void atlas_tests() {
    Fixture f;
    const Content content(f.game);
    Workspace w(content,f.folder);
    Controller ctl(w);
    std::ostringstream out;
    auto command=[&](std::string_view text){ctl.execute(text,out);};
    rejected([&]{command("atlas");},"set an origin");
    rejected([&]{command("world-grid on");},"set an origin");
    rejected([&]{command("convert 0 180 0");},"outside the signed world grid");
    check(!w.dirty() && !w.projection(),"failed conversion leaves the project unchanged");
    command("convert 52.525 13.405 12");
    const auto atlas=w.atlas();
    check(w.dirty() && ctl.projected && w.history().cursor==1 && atlas->sources()==4 &&
          atlas->entries().size()==2 && atlas->unavailable()==0 && atlas->warnings()==0 &&
          w.atlas()==atlas,"conversion publishes one immutable snapshot");
    constexpr SourceRef ref{0,MapRecord::Object,0};
    const auto* item=atlas->resolve(ref);
    check(item && item->id==44 && item->original.x==45 && item->address.tile_x==2440 &&
          item->address.tile_z==11276 && !atlas->resolve({0,MapRecord::Object,2}),"source record lookup");
    const auto object=w.load(0).objects.front().transform;
    const auto projected=item->local(object);
    near(projected.point({}).y,23.5f,"apply vertical datum to object");
    near(length(projected.vector({1,2,3})-object.vector({1,2,3})),0,"preserve placement orientation and scale");
    const auto& projection=atlas->projection();
    const auto tile=world_patch(w.map(),projection,{2440,11276});
    check(tile.covered.all() && tile.sources.size()==4,"full patch at source intersection");
    const auto surface=tile.surface();
    check(surface && surface->vertices.size()==3721 && surface->indices.size()==21600,"complete projected triangulation");
    for (const auto& v:surface->vertices) {
        near(v.position.y,22,"terrain datum");
        near(v.normal.y,1,"up-facing mesh");
    }
    render::validate(*surface);
    const auto edge=world_patch(w.map(),projection,{2439,11275});
    const auto fragment=edge.surface();
    check(edge.covered.any() && !edge.covered.all() && fragment && fragment->indices.size()<21600,
          "partial target excludes gaps");
    render::validate(*fragment);
    for (const auto& v:fragment->vertices) near(v.position.y,22,"no invented edge heights");
    const auto blank=world_patch(w.map(),projection,{2438,11274});
    check(blank.covered.none() && !blank.surface(),"no mesh outside projected map");
    rejected([&]{command("atlas 2438 11274");},"outside the projected map");
    command("atlas 2440 11276");
    check(out.str().find("mapped tile=0,0 id=44 x=45 z=35 kind=object")!=std::string::npos &&
          out.str().find("survey=target world=2440,11276 tiles=4 entries=2 samples=3721 gaps=0 triangles=7200")!=std::string::npos,
          "projected tile report");
    Interface ui(ctl,{});
    ui.execute("atlas");
    ui.text("2440,11276");
    ui.accept();
    check(ui.dialog==Dialog::Report,"drill down from target to source records");
    ui.text("id=44");
    ui.accept();
    check(ui.dialog==Dialog::None && ctl.selected && ctl.selected->id==44 &&
          ctl.projected && ctl.focus.x==45,"jump to editable placement");
    bool badge=false;
    for (const auto& overlay:ui.frame(990,558).ui.items) badge|=overlay.text.starts_with("World  2440, 11276");
    check(badge,"projected overlay follows selected placement");
    ui.toggle_projected();
    check(!ctl.projected,"toggle projected grid");
    w.pose({{0,0},44,0},{285,2,35},20);
    const auto moved=w.atlas();
    check(moved!=atlas && moved->resolve(ref)->address.tile_x==2441 && item->address.tile_x==2440,
          "moving a source across the projected boundary invalidates only the active cache");
    w.save(f.journal);
    const auto serialized=w.project().serialize();
    Workspace replay(content,{},f.journal);
    check(replay.project().serialize()==serialized && serialized.size()<1024 &&
          replay.atlas()->resolve(ref)->address.tile_x==2441,"rebuild projected index from a small project");
    replay.undo();
    check(replay.atlas()->resolve(ref)->address.tile_x==2440,"undo retains original conversion");
    replay.undo();
    rejected([&]{(void)replay.atlas();},"set an origin");
    replay.redo();
    check(replay.atlas()->entries().size()==2,"restore conversion after undo");

    auto map=TerrainMap::load(f.folder);
    map.spawns.push_back({0,41,3,{200,12,90},{0,0,0,1},0,"Entry"});
    const WorldAtlas linked(map,projection,[](std::size_t index){
        world::Tile source;
        source.index=index;
        if (index) return source;
        auto& child=source.objects.emplace_back();
        child.id=44; child.parent_id=50; child.variable_parent=51; child.repetition=1;
        child.transform=Mat4::translation({122,20,80});
        auto& spline=source.splines.emplace_back();
        spline.id=50; spline.previous=101; spline.next=201; spline.start={180,2,66};
        source.paths.emplace_back();
        auto& path=source.paths.emplace_back();
        path.object_id=50; path.index=9; path.points={{180,2,66},{300,1,130}};
        auto& stop=source.stops.emplace_back();
        stop.id=41; stop.position={199,12,77};
        return source;
    });
    const auto* child=linked.resolve(ref);
    const auto* spline=linked.resolve({0,MapRecord::Spline,0});
    const auto* path=linked.resolve({0,MapRecord::Path,1});
    const auto* stop=linked.resolve({0,MapRecord::Stop,0});
    const auto* spawn=linked.resolve({0,MapRecord::Spawn,0});
    check(child && child->parent==50 && child->variable_parent==51 && child->slot==1 &&
          spline && spline->previous==101 && spline->next==201 && path && path->slot==9 && path->id==50 &&
          stop && stop->id==41 && spawn && spawn->id==41 && spawn->slot==3,"preserve cross-tile references");
    check(linked.entries().size()==5 && !linked.resolve({0,MapRecord::Path,0}) && linked.warnings()==1,
          "preserve ordinal gaps after an empty path");
    near(length(path->local(Point3{300,1,130})-path->local(path->original)),length({120,-1,64}),
         "retain full path length across target cells");
    rejected([&]{WorldAtlas stale(map,projection,[](std::size_t){return world::Tile{};});},
             "unexpected source tile");
    rejected([&]{(void)world_patch(map,Projection{},{0,0});},"does not match");
}

void seams() {
    Fixture f;
    grid(f.folder/"b.map.terrain",11);
    const Content content(f.game);
    Workspace w(content,f.folder);
    Controller ctl(w);
    std::ostringstream out;
    check(w.stitch({},false,out)==121 && !w.dirty() && out.str().find("fallback=1")!=std::string::npos,
          "east, north and endpoint seam preview");
    ctl.centre({-1,0},{110,120});
    check(w.stitch(ctl.tile,true,out)==61 && w.history().cursor==1,"selected tile stitch");
    near(w.map().grid(1).vertex(60,44),10,"authoritative east height");
    near(w.map().grid(3).vertex(0,60),10,"neighbour remains unchanged");
    near(w.map().grid(1).vertex(59,44),11,"preserve interior");
    w.undo();
    near(w.map().grid(1).vertex(60,44),11,"seam undo");
    ctl.execute("seams map",out);
    rejected([&]{ctl.execute("stitch all",out);},"tile or map");
    DesktopOptions options;
    options.report="stitch map";
    rejected([&]{ Interface bad(ctl,options); },"choose validate");
    options.report="seams map";
    Interface ui(ctl,options);
    auto& frame=ui.frame(640,400);
    check(ui.dialog==Dialog::Report && !frame.ui.items.empty(),"compact seams preview");
    ui.press({415,350});
    check(w.history().cursor==1 && w.stitch({},false,out)==0,"one-step whole-map stitch");
    ctl.execute("stitch map",out);
    check(w.history().cursor==1,"already closed keeps history");
    const auto audit=survey(w,{},Survey::Validate,{},out);
    check(audit.seams==0,"all mismatched samples repaired");
    near(w.map().grid(1).vertex(60,60),10,"no NE owner uses available SE endpoint");
    near(w.map().grid(3).vertex(42,60),11,"authoritative north height");
    near(TerrainMap::load(f.folder).grid(3).vertex(42,60),10,"installed grid unchanged");
    w.save(f.journal);
    Workspace reopen(content,{},f.journal);
    check(reopen.stitch({},false,out)==0,"seams survived reload");
    reopen.undo();
    check(reopen.stitch({},false,out)==121,"undo seam edits and donor guards");
    reopen.redo();
    check(reopen.stitch({},false,out)==0,"redo seam edits and donor guards");
    grid(f.folder/"a.map.terrain",12);
    rejected([&]{Workspace stale(content,{},f.journal);},"changed terrain");
    grid(f.folder/"a.map.terrain",10.0008f);
    grid(f.folder/"b.map.terrain",10.f);
    Workspace tiny(content,f.folder);
    check(tiny.stitch({},true,out)==0 && !tiny.dirty(),"ignore submillimetre differences");
    grid(f.folder/"a.map.terrain",10.0012f);
    Workspace small(content,f.folder);
    check(small.stitch({},true,out)>0 && small.stitch({},false,out)==0,
          "a millimetre discrepancy reaches all four copies");
    near(small.map().grid(3).vertex(60,60),10.0012f,"authoritative NE corner");
}

void spline_links() {
    Fixture f;
    write(f.game/"Splines/Road.sli","[path]\n0\n0\n0.1\n3\n0\n");
    const auto layout=[](int id,int previous,int next) {
        return "[version]\n14\n[terrain]\n[spline]\n0\nSplines\\Road.sli\n"+std::to_string(id)+"\n"+
            std::to_string(previous)+"\n"+std::to_string(next)+"\n11\n0\n10\n0\n50\n0\n0\n0\n0\n0\n0\n0\n0\n\n";
    };
    const auto original=layout(10,33,11);
    write(f.folder/"a.map",original);
    write(f.folder/"b.map",layout(11,10,34));
    write(f.folder/"c.map",layout(12,35,36));
    write(f.folder/"d.map",layout(12,0,0)); // ambiguous owner
    write(f.folder/"Chrono/May/c.map",layout(34,0,0));
    const Content content(f.game);
    Workspace w(content,f.folder);
    Controller ctl(w);
    std::ostringstream out;
    check(w.links({},false,out)==1 && out.str().find("protected=3 invalid=1")!=std::string::npos &&
          out.str().find("field=previous target=33")!=std::string::npos,"protected spline IDs");
    check(w.links(TileId{-1,0},true,out)==0 && !w.dirty(),"never detach valid cross-tile or calendar ID");
    Interface ui(ctl,{});
    ui.execute("links map");
    (void)ui.frame(640,400);
    ui.press({415,350});
    check(w.history().cursor==1 && w.links({},false,out)==0,"clear links button");
    const auto first=w.load(0),second=w.load(1);
    check(first.splines.at(0).previous==0 && first.splines.at(0).next==11 && first.paths.size()==1 &&
          second.splines.at(0).previous==10 && second.splines.at(0).next==34,
          "only absent spline metadata cleared");
    ctl.execute("undo",out);
    check(w.load(0).splines.at(0).previous==33,"undo orphan removal");
    ctl.execute("trim-links tile",out);
    check(w.history().cursor==1 && w.load(0).splines.at(0).previous==0,"tile-only clear");
    w.save(f.journal);
    const auto bytes=read(f.journal);
    const auto where=bytes.find("detach 0 0 10 previous 33");
    check(where!=std::string::npos && read(f.folder/"a.map")==original,"journal leaves source links untouched");
    Workspace reopen(content,{},f.journal);
    check(reopen.load(0).splines.at(0).previous==0,"replayed spline correction");
    auto bad=bytes;
    bad.replace(where,25,"detach 0 0 10 next 11");
    write(f.root/"invalid.omproject",bad);
    rejected([&]{Project::load(content,f.root/"invalid.omproject");},"invalid detach");
    write(f.folder/"d.map",layout(33,0,0));
    rejected([&]{Project::load(content,f.journal);},"changed spline link");
    rejected([&]{w.save(f.journal);},"changed spline link");
    rejected([&]{w.links({},true,out);},"changed since");
}

void track_checks() {
    Fixture f;
    write(f.game/"Splines/Road.sli","[path]\n0\n0\n0.1\n3\n0\n[path]\n0\n-3\n0.1\n3\n0\n");
    write(f.folder/"a.map","[version]\n14\n[terrain]\n"
          "[spline]\n0\nSplines\\Road.sli\n10\n0\n11\n10\n0\n10\n0\n50\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
          "[spline]\n0\nSplines\\Road.sli\n11\n10\n0\n10\n0\n60\n0\n50\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
          "[spline]\n0\nSplines\\Road.sli\n12\n0\n0\n88\n0\n10\n0\n50\n0\n0\n0\n0\n0\n0\n0\n0\n\n");
    write(f.folder/"c.map","[version]\n14\n[terrain]\n"
          "[spline]\n0\nSplines\\Road.sli\n13\n0\n0\n10\n0\n260\n0\n50\n0\n0\n0\n0\n0\n0\n0\n0\n\n");
    write(f.folder/"TTData/First.ttr","[track_entry]\n13\n0\n2\n0\n50\n0\n"
          "[track_entry]\n10\n0\n0\n17\n50\n0\n[track_entry]\n10\n1\n0\n18\n50\n0\n"
          "[track_entry]\n11\n1\n0\n19\n50\n0\n[track_entry]\n12\n0\n0\n20\n50\n0\n");
    write(f.folder/"TTData/Second.ttr","[track_entry]\n14\n0\n88\n0\n50\n0\n");
    write(f.folder/"TTData/Empty.ttr","[track]\n");
    write(f.folder/"TTData/Bad.ttr","[track_entry]\n0\n");
    write(f.folder/"TTData/StnLinks.cfg","[StnLink]\n40\n1\n2\n"
          "[StnLink_entry]\n10\n0\n0\n50\n-1\n0\n0\n[StnLink_entry]\n11\n0\n0\n50\n-1\n0\n0\n"
          "[StnLink]\n40\n2\n3\n[StnLink_entry]\n10\n8\n0\n50\n-1\n0\n0\n");
    Workspace w(Content(f.game),f.folder);
    Controller ctl(w);
    std::ostringstream out;
    const auto report=tracks(w,{},out);
    check(report.tracks==3 && report.links==2 && report.tiles==2 && report.paths==9 &&
          report.failed==1 && report.invalid==2 && report.unavailable==1 &&
          report.disconnected==1 && report.empty==1,"invalid and disconnected tracks");
    check(out.str().find("track tile=0,0 id=12")!=std::string::npos &&
          out.str().find("entry=4 issue=disconnected previous=11")!=std::string::npos &&
          out.str().find("slot=8 entry=0 issue=invalid_path")!=std::string::npos,"track result fields");
    ctl.centre({0,-1},{51,41});
    out.str("");
    ctl.execute("tracks tile",out);
    check(out.str().find("tracks=1 links=0 entries=1 invalid=0 disconnected=0")!=std::string::npos,
          "tile survey follows next lane over map boundary");
    rejected([&]{ctl.execute("tracks 1",out);},"tile or map");
    Interface ui(ctl,{});
    ui.execute("tracks map");
    ui.text("id=12");
    ui.accept();
    check(ctl.tile==TileId{0,0} && std::abs(ctl.focus.x-88.f)<.01f && !w.dirty(),"inspect disconnected track");
}

void surveys() {
    Fixture f;
    write(f.game/"Sceneryobjects/signs/Broken.sco","[mesh]\nmissing.o3d\n");
    write(f.folder/"b.map","[version]\n14\n[terrain]\n"
          "[object]\n0\nSceneryobjects\\signs\\Broken.sco\n44\n11\n22\n0\n0\n0\n0\n1\nSample\n"
          "[varparent]\n123\n");
    grid(f.folder/"b.map.terrain",11);
    Workspace w(Content(f.game),f.folder);
    Controller ctl(w);
    std::ostringstream out;
    const auto audit=survey(w,{},Survey::Validate,{},out);
    check(audit.tiles==4 && !audit.failed && audit.objects==3 && audit.duplicates==1 &&
          audit.seams==2 && audit.dangling==1,"whole map diagnostics");
    check(out.str().find("duplicate id=44")!=std::string::npos &&
          out.str().find("parent=123")!=std::string::npos,"diagnostic details");
    const auto files=survey(w,{},Survey::Dependencies,"missing",out);
    check(files.missing==1 && files.matches==1 &&
          out.str().find("state=missing file=\"missing.o3d\"")!=std::string::npos,
          "missing ordinary dependencies");
    out.str("");
    ctl.execute("dependencies tile \"plate.x\"",out);
    ctl.execute("find \"#44\"",out);
    ctl.execute("find sample",out);
    check(out.str().find("kind=mesh references=2")!=std::string::npos &&
          out.str().find("matches=2")!=std::string::npos &&
          out.str().find("label=\"Sample\"")!=std::string::npos,"search ID, text and mesh names");
    rejected([&]{ctl.execute("find #fish",out);},"invalid #id");
    rejected([&]{ctl.execute("validate bad",out);},"tile or map");
    check(!w.dirty() && !preview_lightmap(w,0),"surveys are read-only");
    ctl.execute("add \"Sceneryobjects/signs/Lantern.sco\" 85 137",out);
    const auto before=w.project().serialize();
    const auto field=preview_lightmap(w,0);
    View view(ctl);
    ctl.execute("preview night",out);
    const auto& frame=view.frame(900,560);
    check(frame.draws.front().ground_light && frame.environment.seconds==82800.f &&
          frame.images.contains(frame.draws.front().ground_light->image) && frame.lights.size()==1,
          "editor night preview uses the new lamp");
    ctl.execute("preview day",out);
    check(!view.frame(900,560).draws.front().ground_light && frame.lights.empty() &&
          frame.environment.seconds==43200.f,"day preview reset");
    rejected([&]{ctl.execute("preview bad",out);},"day or night");
    check(field && field->width==256 && field->height==256 && preview_lightmap(w,1),
          "new lamp visible in owning and adjacent ground images");
    out.str("");
    ctl.execute("lightmaps map",out);
    check(out.str().find("lamps=1 lit=4 compared=0")!=std::string::npos &&
          before==w.project().serialize(),"lamp comparison does not edit");
    ctl.execute("undo",out);
    check(!preview_lightmap(w,0),"undo restores dark ground");
}

void tile_clicks(const Fixture& f) {
    const Content content(f.game);
    Workspace work(content,f.folder);
    Controller ctl(work);
    ctl.centre({0,0},{10,10});
    Interface ui(ctl,{});
    ui.pick_tool(Tool::Raise);
    ui.view.heading=0;
    ui.view.pitch=85;
    const auto click=[&](Point3 p,std::string label) {
        ui.frame(1170,700);
        const auto pixel=ui.view.project(p);
        check(pixel.has_value(),"tile target projects");
        ui.move(*pixel);
        const auto& frame=ui.frame(1170,700,true);
        if (!label.empty())
            check(std::ranges::any_of(frame.ui.items,[&](const auto& item){return item.text==label;}),
                  "tile hover label "+label);
        ui.press(*pixel,false,true);
        ui.release(*pixel);
    };
    ui.frame(1170,700);
    const auto adjacent=ui.view.project({-12,10,-12});
    check(adjacent.has_value(),"neighbour in view");
    ui.dialog_open(Dialog::Help);
    ui.press(*adjacent,false,true);
    ui.release(*adjacent);
    check(ctl.tile==TileId{0,0} && !work.dirty(),"Ctrl-click stays inside modal");
    ui.escape();
    click({12,10,12},"");
    check(!work.dirty() && ctl.tile==TileId{0,0},"Ctrl on active tile ignores brush");
    click({-12,10,-12},"Switch to tile -1, -1");
    check(!work.dirty() && ctl.tile==TileId{-1,-1} && std::abs(ctl.focus.x-288)<.01f,
          "diagonal negative tile switch focuses clicked terrain");
    click({312,10,312},"Switch to tile 0, 0");
    ctl.centre({0,0},{290,290});
    click({312,10,312},"Create tile 1, 1");
    check(ctl.tile==TileId{1,1} && work.history().cursor==1 && work.map().tiles.size()==5,
          "Ctrl creates a single tile without painting");
    near(work.map().grid(work.index({1,1})).vertex(30,30),10,"new tile inherits focus height");
    click({-12,10,-12},"Switch to tile 0, 0");
    click({312,10,312},"Switch to tile 1, 1");
    check(work.history().cursor==1,"generated tile can be selected without another edit");
    ui.execute("undo");
    check(work.map().tiles.size()==4 && ctl.tile!=TileId{1,1},"undo leaves a valid active tile");
    ui.execute("redo");
    check(work.map().tiles.size()==5,"redo restores the clicked tile");
}

void interface(const Fixture& f) {
    const Content content(f.game);
    Workspace work(content,f.folder);
    Controller ctl(work);
    ctl.centre({0,0},{45,35});
    DesktopOptions opt;
    opt.save_path = f.root/"ui.omproject";
    Interface ui(ctl,opt);
    const auto render = [&]() -> render::Frame& { return ui.frame(1170,700); };
    const auto pixel = [&](Point3 point) {
        const auto projected = ui.view.project(point);
        check(projected.has_value(),"point in editor frustum");
        return *projected;
    };
    ui.dialog_open(Dialog::Origin);
    ui.text("52.5"); ui.choose(1); ui.text("13.4"); ui.choose(1); ui.backspace(true); ui.text("18.75");
    check(!ui.frame(640,400).ui.items.empty(),"origin editor at minimum width");
    ui.accept();
    check(work.project().origin()==Geographic{52.5,13.4,18.75},"origin panel applies a single origin");
    ui.execute("coverage map");
    check(ui.dialog==Dialog::Report && !ui.frame(640,400).ui.items.empty(),"compact conversion report");
    ui.escape();
    ui.execute("undo");
    ui.dialog_open(Dialog::Search);
    ui.text("#44");
    ui.accept();
    check(ui.dialog==Dialog::Report && !render().ui.items.empty(),"search opens filtered report");
    ui.text("blue");
    ui.accept();
    check(ui.dialog==Dialog::None && ctl.selected && ctl.selected->id==44 &&
          ctl.focus.x==45 && ctl.focus.z==35,"report goes to selected scenery");
    ui.execute("dependencies map \"Blue sign\"");
    ui.accept();
    check(ui.dialog==Dialog::Assets && render().draws.size()==2,"file inventory opens model stage");
    ui.escape();
    ui.dialog_open(Dialog::Report);
    check(ui.dialog==Dialog::Report && !render().ui.items.empty(),"empty validation report");
    ui.escape();
    rejected([&]{DesktopOptions opts; opts.report="hide"; Interface invalid(ctl,opts);},"choose validate");
    auto& frame = render();
    check(frame.draws.size() >= 5 && !frame.ui.items.empty(),"render-neutral editor scene");
    for (const auto& d : frame.draws) render::validate(*d.mesh);
    const auto hit = ui.view.terrain(pixel({45,10,35}));
    check(hit.has_value(),"terrain ray");
    near(hit->x,45,"inverse projection x");
    near(hit->z,35,"inverse projection z");
    const auto desired = pixel({45,12.1f,35});
    const auto picked = ui.view.pick(desired);
    check(picked && picked->site.id == 44,"visible mesh triangle picking");
    ui.press(desired);
    ui.release(desired);
    render();
    check(ctl.selected && ctl.selected->id == 44,"select tool");
    ui.dialog_open(Dialog::Text);
    ui.backspace(true);
    ui.text("Süd");
    ui.backspace(false);
    ui.text("den");
    ui.accept();
    check(work.load(0).objects.front().labels.at(0) == "Süden","label modal");
    ui.turn(30);
    ui.elevate(.5f);
    check(work.describe(*ctl.selected).yaw == 30,"selection rotation");
    ui.pick_tool(Tool::Raise);
    render();
    const auto start = pixel({55,10,35});
    const auto end = pixel({65,10,35});
    const auto before = work.revision();
    ui.press(start); ui.move(end); ui.release(end);
    check(work.revision()==before+1,"pointer stroke groups edits");
    near(work.map().grid(0).vertex(11,7),10.5f,"pointer edits terrain");
    ui.execute("undo");
    near(work.map().grid(0).vertex(11,7),10,"pointer edit undo");
    ui.dialog_open(Dialog::Assets);
    ui.text("blue sign");
    const auto& stage=ui.frame(640,400);
    check(stage.draws.size()==2 && stage.draws.back().ground && !stage.ui.items.empty(),
          "isolated model preview at smallest window");
    const auto forward=stage.camera.forward;
    const auto full_fov=stage.camera.position;
    ui.wheel(1,true);
    check(length(full_fov-ui.frame(640,400).camera.position)>.01f,"preview-only zoom");
    ui.orbit(15,10);
    check(length(forward-render().camera.forward)>.01f && ui.view.heading==-28.f,
          "preview orbit independent of map camera");
    ui.accept();
    check(ui.tool == Tool::Place,"search result to placement brush");
    render();
    const auto place = pixel({60,10,35});
    ui.press(place); ui.release(place);
    check(work.load(0).objects.size() == 3,"placement brush");
    ui.dialog_open(Dialog::Map);
    ui.backspace(true);
    ui.text("Laternenhof");
    ui.choose(1);
    ui.backspace(true);
    ui.text("Süd");
    check(!ui.frame(640,400).ui.items.empty(),"compact property form");
    ui.accept();
    check(work.map().friendly_name=="Laternenhof" && work.map().description.front()=="Süd","map dialog");
    ui.execute("undo");
    check(work.map().friendly_name=="Farm" && work.map().description.front()=="One","one form undo");
    ui.dialog_open(Dialog::Tile);
    ui.choose(2);
    ui.backspace(true);
    ui.text("17");
    ui.accept();
    check(ctl.tile==TileId{1,0},"first vacant neighbour");
    near(work.map().grid(4).vertex(30,30),17,"new terrain dialog");
    ui.dialog_open(Dialog::NewLayer);
    ui.dialog_open(Dialog::Textures);
    ui.text("Stone");
    check(!ui.frame(640,400).ui.items.empty(),"texture chooser");
    ui.accept();
    check(ui.dialog==Dialog::NewLayer,"return to layer form after selecting image");
    ui.choose(1);
    ui.dialog_open(Dialog::Textures);
    ui.escape();
    check(ui.dialog==Dialog::NewLayer,"cancel texture search without losing draft");
    ui.choose(3);
    ui.backspace(true);
    ui.text("80");
    rejected([&]{ui.accept();},"power-of-two");
    check(ui.dialog==Dialog::NewLayer && work.history().layers.size()==2,"keep invalid form open");
    ui.backspace(true);
    ui.text("256");
    ui.accept();
    check(ui.tool==Tool::Paint && work.ground(2).texture=="Texture/Stone.tga" &&
          work.ground(2).resolution==256,"apply layer and select brush");
    ui.dialog_open(Dialog::Layer);
    ui.choose(2);
    ui.backspace(true);
    ui.text("12");
    ui.accept();
    near(work.ground(2).scale,12,"edit active paint layer");
    ui.execute("undo");
    ui.execute("undo");
    ui.execute("undo");
    render();
    check(ctl.tile==TileId{0,0} && work.history().layers.size()==2,"return from undone layer and tile");
    ui.request_exit();
    check(ui.dialog == Dialog::Exit && ui.running,"unsaved close confirmation");
    ui.escape();
    ui.store();
    check(!work.dirty() && fs::exists(opt.save_path),"save from desktop");
    ui.request_exit();
    check(!ui.running,"close clean workspace");
}

void safety(const Fixture& f) {
    const Content c(f.game);
    Workspace w(c,{},f.journal);
    rejected([&]{w.save(f.game/"bad.omproject");},"content tree");
    const auto outside = f.root/"outside";
    write(outside,"unrelated");
    rejected([&]{w.save(outside);},"already exists");
    check(read(outside) == "unrelated","preserve unrelated file");
    if (openbus::fixtures::symlink(f.folder,f.root/"redirect",true))
        rejected([&]{w.save(f.root/"redirect/out");},"content tree");
    if (openbus::fixtures::symlink(f.journal,f.root/"link"))
        rejected([&]{Project::load(c,f.root/"link");},"unlinked");
    const auto hard = f.root/"hard";
    fs::create_hard_link(outside,hard);
    rejected([&]{w.save(hard);},"unlinked");
    const auto bytes = read(f.journal);
    write(f.journal,bytes+"modified externally\n");
    rejected([&]{w.save(f.journal);},"changed on disk");
    check(read(f.journal) == bytes+"modified externally\n","retain concurrent changes");
    write(f.journal,bytes);
    const auto malformed = f.root/"bad";
    auto wrong = [&](std::string_view body,std::string_view error) {
        write(malformed,body);
        rejected([&]{Project::load(c,malformed);},error);
    };
    wrong(bytes.substr(0,bytes.size()-1),"incomplete");
    wrong(bytes+"extra\n","unexpected data");
    wrong("OMSI-NATIVE-MAP 1\nmap \"../Test\" 0\nfinish 0 0\n","directory name");
    wrong("OMSI-NATIVE-MAP 1\nmap \"Test\" 1\nbegin \"a\"\nend\nfinish 1 0\n","empty");
    wrong("OMSI-NATIVE-MAP 1\nmap \"Test\" 0\nfinish 1 1\n","count mismatch");
    wrong("OMSI-NATIVE-MAP 1\nmap \"Test\" 1\nbegin \"a\"\nvertex 0 0 60 60 10 2\n"
          "vertex 0 0 60 60 10 3\nend\nfinish 1 2\n","duplicate vertex");
    grid(f.folder/"a.map.terrain",20);
    rejected([&]{Project::load(c,f.journal);},"changed terrain");
    rejected([&]{w.save(f.journal);},"changed terrain");
    check(read(f.journal) == bytes,"stale save kept previous journal");
}
} // namespace

int main() try {
    Fixture files;
    lane_links();
    lane_directions();
    network_tools();
    road_project();
    scenery_browser();
    gallery_controls();
    terrain(files);
    painting(files);
    additions(files);
    scenery(files);
    commands(files);
    coordinates();
    atlas_tests();
    seams();
    spline_links();
    track_checks();
    surveys();
    tile_clicks(files);
    interface(files);
    safety(files);
    std::cout << "editor workspace tests passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
