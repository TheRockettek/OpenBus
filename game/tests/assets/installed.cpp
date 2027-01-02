// Optional, read-only integration probe. No installed data is needed by CTest.
#include "assets/assets.hpp"
#include "assets/standins.hpp"
#include "render/sampling.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string_view>

using namespace openbus;
namespace fs = std::filesystem;

namespace {
void check(bool valid, const std::string& what) {
    if (!valid) throw std::runtime_error(what);
}

struct Scan {
    const Content& content;
    assets::Library library;
    std::set<fs::path> textures;
    std::size_t failed_images = 0, decoded = 0, pixels = 0;
    explicit Scan(const Content& c) : content(c), library(c) {}

    void add(const assets::Instance& instance) {
        const auto& mesh = *instance.mesh;
        check(mesh.indices.size() % 3 == 0, "index count");
        for (auto i : mesh.indices) check(i < mesh.vertices.size(), "vertex index");
        std::size_t used = 0;
        for (const auto& part : mesh.parts) {
            check(part.first_index == used && part.index_count % 3 == 0, "part range");
            used += part.index_count;
            const auto& material = instance.material(part.material);
            if (!material.texture.empty()) textures.insert(material.texture);
            if (instance.bindings.empty()) continue;
            const auto& b = instance.bindings.at(part.material);
            for (const auto* path : {&b.light_map, &b.environment, &b.environment_mask, &b.night_map,
                                     &b.bump_map, &b.transparency})
                if (!path->empty()) textures.insert(*path);
        }
        check(used == mesh.indices.size(), "incomplete draw range");
    }

    void decode() {
        for (const auto& path : textures) {
            try {
                const auto image = library.image(path);
                check(image->width > 0 && image->height > 0, "image dimensions");
                check(image->rgba.size() == std::size_t(image->width) * image->height * 4, "image stride");
                pixels += image->rgba.size() / 4;
                ++decoded;
            } catch (const std::exception& e) {
                std::cerr << "image error " << e.what() << "\n";
                ++failed_images;
            }
        }
        std::cout << "textures decoded=" << decoded << " failed=" << failed_images << " pixels=" << pixels << '\n';
        check(failed_images == 0, "some textures did not decode");
    }

    void bus() {
        const auto bus = library.model("Vehicles/MAN_SD202/MAN_D92.bus");
        const auto& info = bus->info();
        std::cout << info.name << " mesh_records=" << info.mesh_count << " levels=" << info.lod_thresholds.size()
                  << " text_textures=" << info.text_textures.size() << '\n';
        check(info.mesh_count > 100 && info.lod_thresholds.size() >= 2 && info.bounds, "incomplete SD202 model");
        for (const auto& text : info.text_textures) {
            const auto glyph = library.glyph(text.font, u'0');
            check(glyph && glyph->width > 0 && glyph->height > 0 && glyph->atlas,
                  "missing SD202 digit in " + text.font);
        }
        const auto annax = library.glyph("Annax Large", u'A');
        check(annax && annax->width == 28 && annax->height == 64 && annax->advance == 38,
              "Annax Large font metrics");
        for (char16_t ch : std::u16string_view(u"076KRANKENHAUSÄÖÜ")) {
            const auto glyph = library.glyph("Annax Small",ch);
            check(glyph && glyph->height==30 && glyph->width==20 && glyph->advance==25,
                  "destination glyph metrics");
            bool illuminated=false;
            for (int y=glyph->y; y<glyph->y+glyph->height; ++y)
                for (int x=glyph->x; x<glyph->x+glyph->width; ++x) {
                    const auto index = static_cast<std::size_t>(y*glyph->atlas->width+x);
                    if (glyph->atlas->rgba.at(index*4+3)>127) illuminated=true;
                }
            check(illuminated,"blank destination glyph");
        }
        unsigned signs=0;
        for (const auto& piece : bus->instances({},1,assets::View::Exterior)) {
            if (piece.bindings.empty()) continue;
            for (const auto& p : piece.mesh->parts) {
                const auto& bind = piece.bindings.at(p.material);
                if (bind.text_index != 5) continue;
                check(!bind.clamp && piece.material(p.material).blend, "destination UV wrap and blending");
                float first=128,last=0;
                for (std::size_t j=p.first_index; j<p.first_index+p.index_count; ++j) {
                    const auto v=piece.mesh->vertices.at(piece.mesh->indices.at(j)).v;
                    const auto row=128*(v-std::floor(v));
                    first=std::min(first,row);
                    last=std::max(last,row);
                }
                check(std::abs(first-19)<2 && std::abs(last-79)<2, "destination atlas sampling interval");
                ++signs;
            }
        }
        check(signs==2,"D92 front and side destination bindings");
        check(info.emitters.size()==6 && info.emitters[0].frequency.mean.variable=="auspuff_freq" &&
              info.emitters[1].frequency.mean.variable=="engine_kuehlwasser_freq" &&
              info.emitters.back().frequency.mean.variable=="tire_wet_freq","D92 emitter inputs");
        const Numbers smoke{{"auspuff_vel",2},{"auspuff_freq",10},{"auspuff_leben",2},{"auspuff_alpha",.3f},
                            {"tire_wet_freq",20},{"tire_wet_live",1}};
        assets::ParticleSystem particles;
        particles.begin(.5f,{},{});
        particles.emit(info.emitters,smoke,Mat4{},71);
        check(particles.particles().size()==45,"D92 exhaust and four tire sprays");
        std::cout<<"D92 emitters="<<info.emitters.size()<<" particles="<<particles.particles().size()<<'\n';
        Numbers light_vars{{"lights_brems", 1}, {"lights_fahrerlicht", .7f}, {"cockpit_light_retarder_direkt", 1}};
        std::array<unsigned, 4> kinds{};
        unsigned brakes = 0;
        for (const auto& lamp : bus->lights(light_vars, 1, assets::View::All)) {
            ++kinds[static_cast<unsigned>(lamp.kind)];
            if (lamp.variable == "lights_brems" && lamp.position.z < 0 && lamp.intensity > 0) ++brakes;
            if (!lamp.texture.empty()) textures.insert(lamp.texture);
        }
        check(brakes == 2 && kinds[0] >= 30 && kinds[1] >= 10 && kinds[2] == 2, "D92 lighting");
        std::cout << "D92 flares=" << kinds[0] << " interior=" << kinds[1] << " spots=" << kinds[2] << '\n';
        bool switched = false;
        for (const auto& piece : bus->instances(light_vars, 1, assets::View::Cab))
            for (const auto& binding : piece.bindings) if (binding.night_active) switched = true;
        check(switched, "D92 switched nightmap");
        if (auto path = content.find("Vehicles/MAN_SD202/MAN_D91.bus"); !path.empty()) {
            const auto d91 = library.model(path);
            std::cout << "D91 liveries=" << d91->liveries().size() << '\n';
            for (const auto& livery : d91->liveries())
                for (const auto& item : livery.textures) textures.insert(item.second);
        }
        for (float ratio : {1.0f, 0.01f}) {
            for (auto view : {assets::View::Exterior, assets::View::Cab, assets::View::All}) {
                const auto instances = bus->instances({}, ratio, view);
                std::size_t vertices = 0, triangles = 0;
                for (const auto& instance : instances) {
                    add(instance);
                    vertices += instance.mesh->vertices.size();
                    triangles += instance.mesh->indices.size() / 3;
                }
                std::cout << "D92 ratio=" << ratio << " view=" << static_cast<unsigned>(view)
                          << " instances=" << instances.size() << " vertices=" << vertices
                          << " triangles=" << triangles << '\n';
                check(triangles > 0 && (ratio < 1 || triangles > 10000), "missing D92 geometry");
            }
        }
        assets::Pose pose;
        Numbers vars{{"cp_lenkrad_visible", 1}, {"schedule_active", 1}, {"haltewunschlampe", 1},
                     {"matrix_steckschild_vis", 1}, {"wiper_wash", 1}, {"wimpel_visibility", 1},
                     {"door_0", 0.6f}, {"axle_steering_0_l", 0.2f}};
        bool door = false;
        for (int i = 1; i <= 2; ++i) {
            vars["matrix_steckschild_vis"] = static_cast<float>(i);
            for (const auto& instance : bus->animate(pose, 0.05f, vars, 1, assets::View::All)) {
                add(instance);
                if (instance.mouse_event == "door0" && instance.transform.m != Mat4{}.m) door = true;
            }
        }
        check(door, "D92 front door transform");
        check(!bus->failed_mesh_count(), "SD202 submesh failed");
    }

    void seasons(std::string_view map) {
        using enum assets::Season;
        const auto folder = fs::path("maps") / map;
        check(library.season_for_day(folder, 1) == WinterSnow &&
              library.season_for_day(folder, 65) == Winter &&
              library.season_for_day(folder, 100) == Spring &&
              library.season_for_day(folder, 170) == Summer &&
              library.season_for_day(folder, 300) == Autumn, "map season calendar");
        const auto grass = content.require("Texture/gras.bmp");
        check(library.seasonal_texture(grass, Spring) != grass &&
              library.seasonal_texture(grass, WinterSnowfall) == library.seasonal_texture(grass, WinterSnow),
              "seasonal grass lookup");
        textures.insert(grass);
        std::set<fs::path> variants;
        std::cout << "seasonal variants";
        for (const auto season : {Spring, Autumn, Winter, WinterSnow, WinterSnowfall, SummerDry}) {
            std::size_t changed = 0;
            for (const auto& path : textures) {
                const auto file = library.seasonal_texture(path, season);
                if (file == path) continue;
                ++changed;
                variants.insert(file);
            }
            std::cout << " " << static_cast<int>(season) << "=" << changed;
        }
        std::cout << " unique=" << variants.size() << '\n';
        check(!variants.empty(), "no seasonal texture variants");
        textures.insert(variants.begin(), variants.end());
    }

    std::set<fs::path> parking_files(const fs::path& folder) {
        std::istringstream list(read_text(content.require(folder,"parklist_p.txt")));
        std::set<fs::path> files;
        for (std::string line; std::getline(list,line);) {
            if (!line.empty() && line.back()=='\r') line.pop_back();
            if (key(line).ends_with(".sco")) files.insert(content.require(line));
        }
        check(!files.empty(),"parked models");
        return files;
    }

    void hertfordshire_parking() {
        const auto files=parking_files(content.require("maps/Hertfordshire LHD"));
        for (const auto& file:files) {
            const auto parts=library.model(file)->parking_instances();
            for (const auto* name:{"jek.o3d","jhk.o3d","bek.o3d","bhk.o3d"}) {
                const auto wheel=library.mesh(content.require(file.parent_path()/"model",name));
                check(std::ranges::count(parts,wheel,&assets::Instance::mesh)==1,
                      file.string()+" missing or duplicate "+name);
            }
        }
        std::cout<<"Hertfordshire parked models="<<files.size()<<" wheels="<<4*files.size()<<'\n';
    }

    void parking(std::string_view map) {
        const auto folder = fs::path("maps") / map;
        assets::ParkingLot lot(library,folder,true), ordinary(library,folder);
        std::set<const Mesh*> original, combined, reduced;
        // Check the actual dedicated LOD. Even reduced meshes in some
        // installations exceed the triangle budget for generated standins.
        for (const auto& file:parking_files(folder)) {
            for (const auto& part:library.model(file)->instances({},0,assets::View::Exterior)) {
                reduced.insert(part.mesh.get());
                std::cout<<file.filename().string()<<" distant triangles="<<part.mesh->indices.size()/3<<'\n';
            }
        }
        std::size_t count=0;
        for (int i=0; i<512; ++i) {
            for (const auto& part : ordinary.instances(1,i,1,"",1)) {
                original.insert(part.mesh.get());
                check(part.material(0).name != "car_paint", "unexpected standin");
            }
            for (const auto& part : lot.instances(1,i,1)) {
                combined.insert(part.mesh.get());
                if (part.material(0).name=="car_paint")
                    check(part.mesh->indices.size()/3 < 1500,"parked standin budget");
                else
                    check(reduced.contains(part.mesh.get()),"parked car dedicated LOD");
                add(part);
                ++count;
            }
        }
        check(!original.empty() && combined.size() >= original.size() && count > 200 && count < 450,
              "parking list");
        if (map=="Berlin-Spandau") check(!lot.instances(1,0,1,"1",1).empty(),"numbered parking list");
        std::cout << "parking total=512 occupied=" << count << " readable=" << original.size()
                  << " combined=" << combined.size() << '\n';
    }

    void scenery(std::string_view map, bool overlays=false) {
        std::map<fs::path, std::size_t> objects;
        const auto collect=[&](const fs::directory_entry& entry) {
            if (key(entry.path().extension().string()) != ".map" ||
                entry.is_symlink() || !entry.is_regular_file()) return;
            std::istringstream lines(read_text(content.require(entry.path())));
            std::string line;
            while (std::getline(lines, line)) {
                if (line.ends_with('\r')) line.pop_back();
                if (key(line).ends_with(".sco")) ++objects[content.require(line)];
            }
        };
        const auto directory=content.require(fs::path("maps")/map);
        if (overlays) {
            for (const auto& entry:fs::recursive_directory_iterator(content.require(directory,"Chrono"))) collect(entry);
        } else for (const auto& entry:fs::directory_iterator(directory)) collect(entry);
        std::size_t placements = 0, rendered = 0, unresolved = 0, empty = 0, trees = 0, errors = 0, standins = 0;
        std::array<std::size_t,5> night_modes{};
        std::size_t sources = 0, plumes = 0, replacement_plumes = 0, switches = 0;
        std::size_t scheduled = 0, by_month = 0, clocks = 0, updates = 0, clock_hands = 0;
        for (const auto& [file, count] : objects) {
            placements += count;
            try {
                auto model = library.model(file);
                const auto& info = model->info();
                Numbers variables;
                check(assets::scenery_time(variables,info,900,7),"July scenery");
                const auto instances = model->instances(variables);
                const auto mode = info.night_mode;
                const auto emitters=std::count_if(info.emitters.begin(),info.emitters.end(),[](const auto& e){
                    return e.supported() && e.frequency.mean.constant>0;
                });
                if (emitters) {
                    sources+=count;
                    bool supported=!instances.empty();
                    if (!supported && model->failed_mesh_count()) {
                        const auto mesh=assets::standin(info);
                        supported=mesh && assets::standin_supports_emitters(*mesh,info);
                        if (supported) replacement_plumes+=count;
                    }
                    if (supported) {
                        assets::ParticleSystem field;
                        field.begin(.02f,{},{3,0,0});
                        field.emit(info.emitters,{},Mat4{},17,{},true);
                        check(!field.particles().empty(),"no scenery particles from "+file.string());
                        plumes+=count;
                    } else std::cout<<"no outlet "<<count<<' '<<file.filename().string()<<'\n';
                }
                if (info.scenery_updates) {
                    updates += count;
                    if (info.clock_hands) {
                        check(variables.at("clock_hand_minute")==90,"scenery clock angle");
                        clocks += count;
                    }
                    variables["nightlighta"]=1;
                    check(assets::scenery_time(variables,info,72000,7),"evening scenery");
                    for (const auto& i : model->instances(variables)) add(i);
                    if (info.summer_only) {
                        check(!assets::scenery_time(variables,info,900,12),"December scenery");
                        by_month += count;
                    }
                }
                night_modes.at(static_cast<std::size_t>(mode)) += count;
                bool has_night = false;
                const auto check_bindings = [&](const assets::Instance& item) {
                    for (const auto& binding : item.bindings) {
                        if (binding.night_map.empty() && length(binding.night_emission)==0) continue;
                        check(binding.night_mode == mode, "night mode " + file.string());
                        has_night = true;
                    }
                };
                const auto stem=key(file.stem().string());
                if (overlays && (stem=="rw_barrier_light_r" || stem=="rw_barrier_light_y")) {
                    const auto lights=model->lights({{"rw_flash",1}});
                    check(lights.size()==2 && lights[0].intensity>.5f && lights[1].intensity>.5f &&
                          std::abs(lights[0].position.y-.216f)<.001f, "roadwork lamp origin");
                    if (stem.ends_with("_y")) check(model->lights().at(0).intensity==0,"yellow lamp pulse");
                }
                if (model->info().tree) {
                    trees += count;
                    const auto scale = assets::tree_transform(model->info(), 17);
                    check(model->info().tree_range && std::isfinite(length(scale.vector({0,1,0}))),
                          "tree dimensions");
                }
                if (!instances.empty()) {
                    rendered += count;
                    for (const auto& i : instances) { add(i); check_bindings(i); }
                } else if (model->failed_mesh_count()) {
                    unresolved += count;
                    auto mesh = assets::standin(model->info());
                    if (stem.starts_with("ew190_")) {
                        check(mesh && mesh->indices.size()<4500 && info.turnout.size()>=3,"turnout geometry");
                        const float x=stem.starts_with("ew190_l")?-2.60f:2.60f;
                        check(std::any_of(mesh->vertices.begin(),mesh->vertices.end(),[&](const Vertex& v) {
                            const auto p=v.position;
                            return std::abs(p.x-x)<.04f && std::abs(p.z-26.84f)<.05f && p.y>.43f && p.y<.46f;
                        }),"rail switch exit");
                        switches+=count;
                    }
                    if (mesh) {
                        assets::Instance replacement;
                        replacement.mesh = mesh;
                        replacement.bindings = assets::standin_bindings(*mesh,mode);
                        check_bindings(replacement);
                        add(replacement);
                        for (const auto& hand : assets::standin_attachments(info,900)) {
                            check(std::isfinite(length(hand.transform.point({}))),"scenery clock pivot");
                            add(hand);
                            clock_hands+=count;
                        }
                        standins += count;
                    }
                    std::cout << (mesh ? "standin " : "unavailable ") << count << ' '
                              << file.lexically_relative(content.root()).string()
                              << " | " << model->info().name;
                    for (const auto& g : model->info().groups) std::cout << " / " << g;
                    std::cout << '\n';
                } else empty += count;
                if (has_night && mode>=2) scheduled += count;
                else if (mode>=2) std::cout<<"no night channel "<<count<<' '<<file.filename().string()<<'\n';
            } catch (const std::exception& e) {
                ++errors;
                std::cerr << "model error " << e.what() << '\n';
            }
        }
        std::cout << map << " configs=" << objects.size() << " placements=" << placements
                  << " visible=" << rendered << " unavailable=" << unresolved << " empty=" << empty
                  << " trees=" << trees << " standins=" << standins << " config_errors=" << errors << '\n';
        std::cout << "night modes continuous=" << night_modes[1] << " residential=" << night_modes[2]
                  << " commercial=" << night_modes[3] << " school=" << night_modes[4]
                  << " scheduled_lit=" << scheduled << '\n';
        std::cout << "updates=" << updates << " summer_only=" << by_month << " clocks=" << clocks
                  << " generated_hands=" << clock_hands << '\n';
        std::cout << "particle_sources=" << sources << " supported=" << plumes
                  << " generated_outlets=" << replacement_plumes << " rail_turnouts=" << switches << '\n';
        if (!overlays) check(plumes>=50 && plumes+5>=sources,"scenery emitter support");
        if (overlays) check(placements>=100 && rendered+standins>=100 && !errors,"Chrono assets");
        else check(objects.size() >= 50 && rendered > 400 && trees > 100 && !errors, "incomplete scenery import");
    }

    void people() {
        std::istringstream list(read_text(content.require("maps/Grundorf/humans.txt")));
        std::string name;
        std::size_t count = 0, frames = 0;
        while (std::getline(list, name)) {
            if (name.ends_with('\r')) name.pop_back();
            if (!key(name).ends_with(".hum")) continue;
            auto model = library.model(name);
            check(model->info().stride > 0 && model->info().seat_height > 0, "missing human metrics");
            for (float ratio : {1.f, .01f}) {
                const auto standing = model->standing(ratio);
                check(!standing.empty(), "missing standing geometry " + name);
                const auto rest = standing[0].mesh;
                const auto seat = model->seated(ratio).at(0).mesh;
                check(rest != seat, "missing human weights");
                float width = 0, low = 10, high = -10;
                for (const auto& v : rest->vertices) width = std::max(width, std::abs(v.position.x));
                for (const auto& v : seat->vertices) {
                    low = std::min(low, v.position.y);
                    high = std::max(high, v.position.y);
                }
                check(width < .7f && low < -.18f && high < 1.4f, "human pose dimensions " + name);
                const auto first = model->walk(0, ratio).at(0).mesh;
                check(first == model->walk(1, ratio).at(0).mesh, "walk cycle cache");
                for (int i = 0; i < 24; ++i) {
                    auto pose = model->walk(static_cast<float>(i) / 24, ratio).at(0).mesh;
                    check(pose->indices == rest->indices, "animation topology");
                    float floor = 10;
                    for (const auto& v : pose->vertices) {
                        check(std::isfinite(length(v.position)) && std::isfinite(length(v.normal)), "finite pose");
                        floor = std::min(floor, v.position.y);
                    }
                    check(std::abs(floor) < 1e-4f, "ungrounded walk cycle " + name);
                    ++frames;
                }
            }
            ++count;
        }
        check(count > 0, "no human samples");
        std::cout << "humans=" << count << " walking_frames=" << frames << '\n';
    }

    void human_inventory() {
        std::size_t total = 0, standing = 0, posed = 0, changes = 0, variants = 0;
        for (const auto& entry : fs::recursive_directory_iterator(content.require("Humans"))) {
            if (key(entry.path().extension().string()) != ".hum" || !entry.is_regular_file()) continue;
            ++total;
            const auto path = entry.path().lexically_relative(content.root()).string();
            const auto model = library.model(entry.path());
            const auto near = model->standing();
            if (near.empty()) {
                std::cout << "unavailable " << path << '\n';
                continue;
            }
            ++standing;
            bool animated = true;
            for (float ratio : {1.f, .01f}) {
                const auto rest = model->standing(ratio), seat = model->seated(ratio), step = model->walk(.25f,ratio);
                check(rest.size() == seat.size() && rest.size() == step.size(), "pose part counts " + path);
                bool deformed = false;
                for (std::size_t i = 0; i < rest.size(); ++i) {
                    const auto& source = rest[i].mesh;
                    for (const auto* instance : {&rest[i], &seat[i], &step[i]}) {
                        add(*instance);
                        check(source->indices == instance->mesh->indices, "pose topology " + path);
                        for (const auto& v : instance->mesh->vertices)
                            check(std::isfinite(length(v.position)) && std::isfinite(length(v.normal)), "pose " + path);
                    }
                    if (source != seat[i].mesh && source != step[i].mesh) deformed = true;
                }
                animated &= deformed;
            }
            if (animated) ++posed;
            else std::cout << "static or missing LOD " << path << '\n';
            for (const auto& livery : model->liveries()) {
                ++variants;
                bool changed = false;
                for (const auto& base : near) {
                    auto painted = base;
                    assets::apply_livery(painted, livery);
                    for (std::size_t i = 0; i < base.mesh->materials.size(); ++i)
                        changed |= painted.material(i).texture != base.material(i).texture;
                    add(painted);
                }
                if (changed) ++changes;
                else std::cout << "unchanged " << path << " / " << livery.name << '\n';
            }
        }
        for (const auto& warning : library.warnings()) std::cout << "warning " << warning << '\n';
        std::cout << "humans=" << total << " visible=" << standing << " animated_both_lods=" << posed
                  << " changed_skins=" << changes << '/' << variants << '\n';
    }
};

// Enumerate the declared characters independently of the loader so skipped
// records and unresolved atlases remain visible in the denominator.
void fonts(const Content& content) {
    std::set<fs::path> files;
    for (const auto& entry : fs::directory_iterator(content.require("Fonts"))) {
        if (key(entry.path().extension().string()) != ".oft" || !entry.is_regular_file()) continue;
        files.insert(content.require(entry.path()));
    }
    std::map<std::string, std::set<char16_t>> glyphs;
    for (const auto& file : files) {
        std::istringstream input(read_text(file));
        std::string tag, arg;
        std::set<char16_t>* face = nullptr;
        while (std::getline(input, tag)) {
            if (!tag.starts_with('[')) continue;
            tag = key(tag.substr(0,tag.find_first_of(" \t\r")));
            if (tag != "[newfont]" && tag != "[char]") continue;
            if (!std::getline(input,arg)) break;
            if (arg.ends_with('\r')) arg.pop_back();
            if (tag == "[newfont]") {
                arg.erase(0,arg.find_first_not_of(" \t"));
                arg.erase(arg.find_last_not_of(" \t")+1);
                const auto [it,fresh] = glyphs.try_emplace(key(arg));
                face = fresh ? &it->second : nullptr;
            } else if (face && !arg.empty()) face->insert(from_utf8(arg).front());
        }
    }
    assets::Library library(content);
    std::size_t total = 0, found = 0, complete = 0, active = 0, count = 0;
    std::set<std::string> warnings;
    for (const auto& [name,chars] : glyphs) {
        std::size_t matched = 0;
        for (const auto ch : chars) {
            const auto g = library.glyph(name,ch);
            if (!g) continue;
            check(g->atlas && g->width >= 0 && g->height > 0 && g->x >= 0 && g->y >= 0 &&
                  g->x + g->width <= g->atlas->width && g->y + g->height <= g->atlas->height,
                  "glyph outside image " + name);
            ++matched;
        }
        if (matched) ++active;
        if (matched && matched == chars.size()) ++complete;
        else std::cout << "incomplete " << name << ' ' << matched << '/' << chars.size() << '\n';
        total += chars.size();
        found += matched;
        for (const auto& warning : library.warnings()) warnings.insert(warning);
        if (++count % 20 == 0) library = assets::Library(content); // Bound resident atlases.
    }
    for (const auto& warning : warnings) std::cout << "warning " << warning << '\n';
    std::cout << "OFT files=" << files.size() << " faces=" << glyphs.size() << " working=" << active
              << " complete=" << complete << " glyphs=" << found << '/' << total << '\n';
}

void audit(const Content& content, const std::string& extension) {
    std::size_t meshes = 0, read = 0, failed = 0, missing = 0;
    for (const auto& entry : fs::recursive_directory_iterator(content.require("Sceneryobjects"))) {
        if (key(entry.path().extension().string()) != extension || !entry.is_regular_file()) continue;
        assets::Library library(content); // Bound resident geometry to one file.
        try {
            auto mesh = library.mesh(entry.path());
            ++meshes;
            for (const auto& mat : mesh->materials) if (!mat.texture.empty()) ++read;
            missing += library.warnings().size();
        } catch (const std::exception& e) {
            ++failed;
            std::cerr << "failed " << e.what() << '\n';
        }
    }
    std::cout << extension << " meshes=" << meshes << " textured_materials=" << read
              << " missing_textures=" << missing << " errors=" << failed << '\n';
}

void opacity(const Content& content) {
    // These are optional independently installed examples. Count triangles
    // after selecting the model's default LOD and evaluating material rules.
    const auto count = [](const auto& instances, std::string_view target, bool cutout, bool blend,
                          float expected = 1) {
        std::size_t triangles = 0;
        for (const auto& part : instances) {
            for (const auto& p : part.mesh->parts) {
                const auto& m = part.material(p.material);
                if (key(m.name) == target && !m.texture.empty() && m.alpha_test == cutout &&
                    m.blend == blend && std::abs(m.diffuse[3] - expected) < .0001f)
                    triangles += p.index_count / 3;
            }
        }
        return triangles;
    };
    std::size_t tested = 0;
    if (const auto p = content.find("Sceneryobjects/Berlin-300 Objekte/Streets/Streets_Obhf_Muehlenstr_1.sco");
        !p.empty()) {
        assets::Library library(content);
        const auto deck = library.model(p)->instances();
        const auto cut = count(deck, "ostbahnhof_parkplatz.dds", true, false);
        const auto solid = count(deck, "ostbahnhof_parkplatz.dds", false, false);
        std::cout << "Ostbahnhof cutout=" << cut << " opaque=" << solid << '\n';
        check(cut && solid, "Berlin 300 lost a textured parking-deck surface");
        ++tested;
    }
    if (const auto p = content.find("Sceneryobjects/taxidriverhk_tst_jordan/chatham_bridge_2.sco"); !p.empty()) {
        assets::Library library(content);
        const auto cut = count(library.model(p)->instances(), "chatham_bridge_2.bmp", true, false);
        std::cout << "Chatham bridge cutout=" << cut << '\n';
        check(cut, "Chatham Road South X bridge is invisible");
        ++tested;
    }
    if (const auto p = content.find("Sceneryobjects/YorkshireCounties/Road-hog123/"
                                    "Addon_British-Style_Roadside_Clutter/BusStopFlag.sco"); !p.empty()) {
        assets::Library library(content);
        std::size_t clipped=0;
        for (const auto& part : library.model(p)->instances()) for (const auto& batch : part.mesh->parts) {
            const auto& b=part.bindings.at(batch.material);
            if (b.text_index!=0 || key(part.material(batch.material).name)!="busstopflag.bmp") continue;
            check(b.border==std::array<std::uint8_t,4>{0,0,0,0} && !b.clamp &&
                  !render::nearest_uv(&b,.5f,.5f).border_alpha,"transparent sign border with visible centre");
            for (auto i=batch.first_index; i<batch.first_index+batch.index_count; ++i) {
                const auto& v=part.mesh->vertices.at(part.mesh->indices.at(i));
                if (render::nearest_uv(&b,v.u,v.v).border_alpha==0.f) ++clipped;
            }
        }
        check(clipped>0,"Yorkshire stop label repeated over the flag");
        std::cout << "Yorkshire stop border indices=" << clipped << '\n';
        ++tested;
    }
    if (const auto p = content.find("Sceneryobjects/Static_Vehicles_RUE/D86_LOD.sco"); !p.empty()) {
        assets::Library library(content);
        std::size_t shadows=0;
        for (const auto& part : library.model(p)->instances()) for (const auto& batch : part.mesh->parts) {
            const auto& m=part.material(batch.material);
            if (key(m.name)!="shadow.tga") continue;
            const auto& b=part.bindings.at(batch.material);
            check(m.blend && !b.depth_write && b.depth_test,"parked shadow visible through the player bus");
            shadows+=batch.index_count/3;
        }
        check(shadows>0,"Spandau parked bus lacks a shadow");
        std::cout << "D86 parked shadow=" << shadows << '\n';
        ++tested;
    }
    if (const auto p = content.find("Vehicles/MAN_DN95/MAN_DN95.bus"); !p.empty()) {
        assets::Library library(content);
        const auto model = library.model(p);
        const auto dry = model->instances();
        const auto wet = model->instances({{"rain_window_norm_wetness", .65f},
                                           {"rain_window_wiped_wetness", .32f},
                                           {"rain_window_front_wetness", .81f}});
        const auto panel = count(dry, "dn95_pult.bmp", false, false);
        const auto glass = count(dry, "fenster_int.tga", false, true);
        const auto dry_rain = count(dry, "regen.tga", false, true, 0);
        const auto normal = count(wet, "regen.tga", false, true, .65f);
        const auto wiped = count(wet, "regen.tga", false, true, .32f);
        const auto front = count(wet, "regen.tga", false, true, .81f);
        std::cout << "DN95 opaque_panel=" << panel << " cabin_glass=" << glass
                  << " dry_rain=" << dry_rain << " normal=" << normal << " wiped=" << wiped
                  << " front=" << front << '\n';
        check(panel && glass && normal && wiped && front && normal + wiped + front == dry_rain,
              "DN95 panel, window or variable rain opacity");
        ++tested;
    }
    std::cout << "opacity models=" << tested << '\n';
}

void metadata(const Content& content) {
    std::map<std::string, std::size_t> total, rejected, emitters, supported;
    for (const auto* root:{"Sceneryobjects","Vehicles","Humans"}) {
        for (const auto& entry:fs::recursive_directory_iterator(content.require(root))) {
            const auto ext=key(entry.path().extension().string());
            if (ext!=".sco" && ext!=".bus" && ext!=".ovh" && ext!=".hum") continue;
            if (!entry.is_regular_file()) continue;
            ++total[ext];
            try {
                assets::Library library(content);
                const auto model=library.model(entry.path());
                for (const auto& emitter:model->info().emitters) {
                    ++emitters[ext];
                    if (emitter.supported()) ++supported[ext];
                }
                for (const auto& message:library.warnings()) std::cerr<<"warning "<<message<<'\n';
            } catch (const std::exception& e) {
                ++rejected[ext];
                std::cerr<<"failed "<<e.what()<<'\n';
            }
        }
    }
    for (const auto& [ext,n]:total)
        std::cout<<ext<<" configs="<<n<<" accepted="<<(n-rejected[ext])<<" rejected="<<rejected[ext]
                 <<" emitters="<<emitters[ext]<<" supported="<<supported[ext]<<'\n';
}
void streets(const Content& content) {
    std::size_t tested=0;
    for(const auto* name:{"DBC_Map","Hamburg109","Hamburg109_2"}) {
        const auto folder=content.find(fs::path("maps")/name);
        if(folder.empty()) continue;
        ++tested;
        std::map<fs::path,std::size_t> files;
        for(const auto& entry:fs::directory_iterator(folder)) {
            if(entry.is_symlink() || !entry.is_regular_file() || key(entry.path().extension().string())!=".map")
                continue;
            std::istringstream input(read_text(content.require(entry.path())));
            std::string line;
            while(std::getline(input,line)) {
                if(line.ends_with('\r')) line.pop_back();
                if(!key(line).ends_with(".sco")) continue;
                auto file=content.find(line);
                if(!file.empty()) ++files[file];
            }
        }
        std::size_t attempted=0,unavailable=0,covered=0,city=0,signals=0,lamps=0,labels=0,skyline=0;
        std::size_t max_triangles=0,white=0;
        assets::Library lib(content);
        for(const auto& [path,count]:files) {
            if(++attempted%180==0) lib=assets::Library(content);
            const auto m=lib.model(path);
            const auto& info=m->info();
            if(info.surface || info.editor_only || !m->instances().empty() || !m->failed_mesh_count()) continue;
            unavailable+=count;
            const auto mesh=assets::standin(info);
            if(!mesh) continue;
            covered+=count;
            const auto category=info.groups.empty()?"":key(info.groups.front());
            if(!category.starts_with("dbc ") && category!="objekte" && category!="hvv" &&
               category!="gebaeude109" && category!="gebaeude688") continue;
            city+=count;
            max_triangles=std::max(max_triangles,mesh->indices.size()/3);
            const auto links=assets::standin_bindings(*mesh,info.night_mode);
            bool lens=false,bulb=false,sign=false,window=false,neutral=false;
            for(const auto& part:mesh->parts) {
                const auto& mat=mesh->materials.at(part.material);
                if(mat.name.starts_with("signal_")) {
                    lens=true;
                    const auto color=assets::standin_signal_color(info,mat.name);
                    check(std::isfinite(length(color)) && length(color)>1.f,
                          path.string()+" invalid signal emission");
                    neutral|=std::min({color.x,color.y,color.z})>.85f;
                }
                bulb|=mat.name=="lamp";
                window|=mat.name=="room";
                if(!links.empty()) {
                    const auto& link=links.at(part.material);
                    if(link.text_index>=0) {
                        sign=true;
                        check(link.clamp && std::size_t(link.text_index)<info.text_textures.size(),
                              path.string()+" label binding out of range");
                    }
                    if(mat.name=="lamp" || mat.name=="room")
                        check(length(link.night_emission)>0,path.string()+" missing lamp emission");
                }
            }
            if(lens) {
                signals+=count;
                check(!info.signal_lenses.empty(),path.string()+" invented signal");
            }
            if(neutral) white+=count;
            if(bulb) lamps+=count;
            if(sign) labels+=count;
            if(window) skyline+=count;
            for(std::size_t i=0;i<mesh->indices.size();i+=3) {
                const auto& a=mesh->vertices.at(mesh->indices.at(i));
                const auto& b=mesh->vertices.at(mesh->indices.at(i+1));
                const auto& c=mesh->vertices.at(mesh->indices.at(i+2));
                check(std::isfinite(length(a.position)) && std::abs(length(a.normal)-1)<.0001f &&
                      dot(cross(b.position-a.position,c.position-a.position),a.normal)>0,
                      path.string()+" invalid street vertex or winding");
            }
        }
        std::cout<<name<<" unavailable="<<unavailable<<" covered="<<covered<<" city="<<city
                 <<" signals="<<signals<<" white="<<white<<" lamps="<<lamps<<" labels="<<labels<<" blocks="<<skyline
                 <<" max_triangles="<<max_triangles<<'\n';
        check(max_triangles<=3000,"city standin triangle budget");
    }
    check(tested!=0,"none of the optional street maps present");
}

} // namespace

int main(int argc, char** argv) try {
    if (argc != 2 && argc != 3)
        throw std::runtime_error("usage: assets-installed GAME [--audit-x|--audit-o3d|--audit-berlin|--audit-hertfordshire|"
                                 "--audit-chrono|--audit-config|--audit-fonts|--audit-humans|--audit-streets|--audit-opacity]");
    const Content content(argv[1]);
    if (argc == 3) {
        const std::string mode = argv[2];
        if (mode == "--audit-x") audit(content, ".x");
        else if (mode == "--audit-o3d") audit(content, ".o3d");
        else if (mode == "--audit-config") metadata(content);
        else if (mode == "--audit-streets") streets(content);
        else if (mode == "--audit-opacity") opacity(content);
        else if (mode == "--audit-fonts") fonts(content);
        else if (mode == "--audit-humans") {
            Scan scan(content);
            scan.human_inventory();
            scan.decode();
        }
        else if (mode == "--audit-chrono") {
            Scan scan(content);
            scan.scenery("Grundorf",true);
            scan.scenery("Berlin-Spandau",true);
            scan.decode();
        }
        else if (mode == "--audit-hertfordshire") Scan(content).hertfordshire_parking();
        else if (mode == "--audit-berlin") {
            Scan scan(content);
            scan.scenery("Berlin-Spandau");
            scan.parking("Berlin-Spandau");
            scan.seasons("Berlin-Spandau");
            scan.decode();
            for (const auto& warning : scan.library.warnings()) std::cout << "warning " << warning << '\n';
        }
        else throw std::runtime_error("unknown audit mode");
        return 0;
    }
    Scan scan(content);
    scan.bus();
    scan.scenery("Grundorf");
    scan.parking("Grundorf");
    scan.people();
    scan.seasons("Grundorf");
    scan.decode();
    for (const auto& warning : scan.library.warnings()) std::cout << "warning " << warning << '\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
