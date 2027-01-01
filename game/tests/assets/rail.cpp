#include "assets/rolling_stock.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <random>
#include <set>
#include <sstream>

namespace {
using namespace openbus;
using namespace openbus::assets;
namespace fs=std::filesystem;

void check(bool value,const std::string& message) {
    if (!value) throw std::runtime_error(message);
}

bool near(float a,float b) {return std::abs(a-b)<1e-4f;}

struct Fixture {
    fs::path root;
    Fixture() {
        root=fs::temp_directory_path()/("omsi-rail-"+std::to_string(std::random_device{}()));
        check(fs::create_directory(root),"rail fixture directory");
    }
    ~Fixture() {
        std::error_code ec;
        fs::remove_all(root,ec);
    }
    void put(const fs::path& name,const std::string& data) const {
        fs::create_directories((root/name).parent_path());
        std::ofstream out(root/name,std::ios::binary);
        check(bool(out<<data),"rail fixture "+name.string());
    }
};

void geometry(const Mesh& mesh,bool generated) {
    check(!mesh.indices.empty() && mesh.indices.size()%3==0,"empty rail geometry");
    std::size_t count=0;
    for (const auto& part:mesh.parts) {
        check(part.first_index==count && part.material<mesh.materials.size(),"rail material range");
        count+=part.index_count;
    }
    check(count==mesh.indices.size(),"rail draw ranges");
    for (const auto& v:mesh.vertices)
        check(std::isfinite(length(v.position)) && std::isfinite(length(v.normal)),"finite rail geometry");
    if (!generated) return;
    check(mesh.indices.size()<9000,"substitute triangle budget");
    for (std::size_t i=0;i<mesh.indices.size();i+=3) {
        const auto& a=mesh.vertices.at(mesh.indices[i]);
        const auto& b=mesh.vertices.at(mesh.indices[i+1]);
        const auto& c=mesh.vertices.at(mesh.indices[i+2]);
        check(dot(cross(b.position-a.position,c.position-a.position),a.normal)>0,"rail body winding");
    }
}

void synthetic() {
    Fixture files;
    const std::string vehicle="[type]\n2\n[coupling_front]\n0\n7.1\n1\n[coupling_back]\n0\n-6.9\n1\n"
        "[boogies]\n9.5\n[newachse]\nachse_long\n5\nachse_raddurchmesser\n0.8\n[newachse]\nachse_long\n3\n"
        "[newachse]\nachse_long\n-3\n[newachse]\nachse_long\n-5\n[model]\nModel\\model.cfg\n";
    files.put("Vehicles/A3/A.ovh",vehicle+"[number]\nfleet.org\n[couple_back]\nb.ovh\nTrue\n");
    files.put("Vehicles/A3/B.ovh",vehicle+"[couple_back]\nA.ovh\n1\n");
    files.put("Vehicles/A3/broken.ovh",vehicle+"[couple_back]\n..\\..\\..\\Gone.ovh\nfalse\n");
    files.put("Vehicles/A3/bad.ovh",vehicle+"[boogies]\nnan\n");
    files.put("Vehicles/A3/bad2.ovh",vehicle+"[coupling_back]\n0\n4\n1\n");
    files.put("Vehicles/A3/bus.ovh",vehicle+"[type]\n1\n");
    files.put("Vehicles/A3/fleet.org","801\n803\n");
    files.put("Vehicles/A3/Berlin.hof","[name]\nBerlin\nstringcount_terminus\n3\n[addterminus]\n12\nNorth\n"
              "N o r t h\nN.bmp\nN.tga\n[addterminus]\n13\nBad\nInvalid\n..\\X.bmp\n/absolute.tga\n");
    files.put("Vehicles/A3/Model/model.cfg","[texttexture]\nnumber\nTest\n64\n32\n1\n0\n0\n0\n"
              "[mesh]\npanel.x\n[newanim]\nanim_trans\ndoor_1R\n.5\n");
    files.put("Vehicles/A3/Model/panel.x",R"(xof 0302txt 0032
        Mesh Panel { 3; 0;0;0;, 1;0;0;, 0;1;0;; 1;3;0,1,2;;
            MeshMaterialList { 1;1;0;; { Side } }
        }
        Material Side { 1;1;1;1;; 8; 0;0;0;; 0;0;0;; TextureFilename {"Panel.tga";} }
    )");
    for (const auto* name:{"Vehicles/A3/Texture/Panel.tga","Vehicles/A3/Texture/Night/Panel.tga",
                           "Vehicles/Anzeigen/A3/N.tga","Vehicles/Anzeigen/A3/N.bmp"}) files.put(name,"");
    for (const auto* path:{"Bm238/coach_ob","BR218/power","BR243/electric","DGBgqe/local_front",
                           "DGBgqe/test_portal","Gueterwagen/Zas","Gueterwagen/Eaos_empty",
                           "Gueterwagen/Eaos_load","HH109_U-Bahn DT4/Unit","Unknown/unidentified"}) {
        const auto folder=fs::path("Vehicles")/path;
        files.put(folder.string()+".ovh",vehicle);
        files.put(folder.parent_path()/"Model/model.cfg","[mesh]\nmissing.x\n");
    }
    const Content content(files.root);
    Library library(content);
    const auto a=rail_spec(content,"vehicles\\a3\\a.ovh");
    check(a && a->front==7.1f && a->back==-6.9f && a->bogie==4 && a->reversed &&
          a->axles.size()==4 && near(a->wheel_diameter,.8f),"rail spec and corrected bogie");
    check(a->couple_back==content.require("Vehicles/A3/B.ovh") &&
          rail_spec(content,a->couple_back)->couple_back==content.require("Vehicles/A3/A.ovh"),"cyclic attachment");
    check(rail_spec(content,"Vehicles/A3/broken.ovh")->couple_back.empty(),"unsafe rail link");
    for (const auto* name:{"bad.ovh","bad2.ovh","bus.ovh","A.bus","missing.ovh"})
        check(!rail_spec(content,fs::path("Vehicles/A3")/name),"invalid rail spec");
    RailVisual visual(content,library,"Vehicles/A3/A.ovh",true);
    RailState state;
    state.headlights=true;
    state.speed=3;
    state.metres=5;
    state.platform=1;
    state.doors=.8f;
    state.destination="U North";
    state.number_index=3;
    const auto one=visual.sample(state,1);
    check(one.parts.size()==1 && !one.substitute && one.signs.at("number")==u"803" &&
          one.signs.at("terminus")==u"N o r t h","rail roster and destination");
    check(one.signs.at("rollband_aktu")==u"../../Anzeigen/A3/N.tga" &&
          one.signs.at("fallblatt_aktu")==u"../../Anzeigen/A3/N.bmp","roller and split-flap texture references");
    check(one.parts[0].bindings[0].night_map==content.require("Vehicles/A3/Texture/Night/Panel.tga"),
          "night companion on rolling stock");
    check(one.variables.at("door_1r")==.8f && one.variables.at("lights_white_front")==1 &&
          one.variables.at("lights_white_rear")==0 && near(one.variables.at("wheel_rotation_0_r"),12.5f),
          "front lights and platform side");
    state.reversed=true;
    state.destination="Bad";
    const auto two=visual.sample(state,.1f);
    check(two.parts.size()==1 && !two.signs.contains("rollband_aktu") && !two.signs.contains("fallblatt_aktu") &&
          two.variables.at("door_1l")==.8f && two.variables.at("lights_white_rear")==1 &&
          two.variables.at("lights_white_front")==0 && near(two.variables.at("wheel_rotation_0_l"),-12.5f),
          "reversal and unsupported display paths");
    check(length(one.parts[0].transform.point({})-two.parts[0].transform.point({}))>.39f,
          "door moves on selected platform side");
    RailChannels channels;
    InstanceLayout retained;
    const auto compare=[&](RailState s,float ratio) {
        const auto reference=visual.sample(s,ratio);
        const auto& vars=visual.channels(channels,s);
        check(vars==reference.variables && visual.signs(s)==reference.signs,
              "retained rail controls and destination");
        visual.model().road_instances(retained,vars,ratio);
        const auto transforms=retained.transforms();
        check(transforms.size()==reference.parts.size(),"retained rail selection");
        for(std::size_t i=0;i<transforms.size();++i)
            check(transforms[i].m==reference.parts[i].transform.m,"retained rail pose");
    };
    auto moving=state;
    for(int i=0;i<60;++i) {
        moving.metres=float(i)*.37f;
        moving.speed=float(i%12)*.7f;
        moving.doors=i<10 ? float(i)*.1f : float(i<23);
        moving.reversed=i%20<10;
        moving.platform=i<30?1:-1;
        moving.braking=i%11<5;
        moving.headlights=i<42;
        moving.taillights=i>=42;
        moving.night=i>46;
        moving.number_index=static_cast<unsigned>(i/9);
        moving.destination=i<39?"U North":"Bad";
        compare(moving,i<16?.01f:.95f);
    }
    for (const auto* path:{"Bm238/coach_ob","BR218/power","BR243/electric","DGBgqe/local_front",
                           "DGBgqe/test_portal","Gueterwagen/Zas","Gueterwagen/Eaos_empty",
                           "Gueterwagen/Eaos_load","HH109_U-Bahn DT4/Unit","Unknown/unidentified"}) {
        const auto source=fs::path("Vehicles")/(std::string(path)+".ovh");
        RailVisual shape(content,library,source,true);
        check(RailVisual(content,library,source,false).sample(state,1).parts.empty(),"opt-out rail geometry");
        state.night=true;
        const auto out=shape.sample(state,1);
        check(shape.channels(channels,state)==out.variables,"replaced rail family");
        auto next=state;
        next.metres+=3;
        next.speed+=2;
        check(shape.channels(channels,next)==shape.sample(next,1).variables,
              "wheel speed and diesel emitter motion");
        if (std::string_view(path).starts_with("Unknown")) {
            check(out.parts.empty(),"unknown rolling stock");
            continue;
        }
        check(out.substitute && out.parts.size()==1,"rail substitute "+source.string());
        const auto& part=out.parts[0];
        geometry(*part.mesh,true);
        if (source.stem()=="coach_ob") {
            check(std::any_of(part.materials.begin(),part.materials.end(),[](const auto& m){
                return m.name=="passenger_glass" && m.emissive.x>.5f;
            }),"passenger compartment lights");
            state.night=false;
            const auto day=shape.sample(state,.01f);
            check(day.parts.at(0).mesh==part.mesh && std::none_of(day.parts.at(0).materials.begin(),
                day.parts.at(0).materials.end(),[](const auto& m){return length(m.emissive)>0;}),"shared daytime rail mesh");
        }
    }
}

void installed(const fs::path& directory) {
    Content content(directory);
    std::size_t total=0,authored=0,substitutes=0,empty=0,night=0,paired=0,cars=0;
    std::set<fs::path> images;
    std::set<std::string> families;
    for (const auto& folder:fs::directory_iterator(content.require("Vehicles"))) {
        if (folder.is_symlink() || !folder.is_directory()) continue;
        Library library(content);
        for (const auto& file:fs::directory_iterator(folder)) {
            if (file.is_symlink() || !file.is_regular_file() || !rail_spec(content,file.path())) continue;
            RailVisual model(content,library,file.path(),true);
            ++total;
            if (!model.spec().couple_back.empty()) ++paired;
            const auto family=key(folder.path().filename().string());
            const auto stem=key(file.path().stem().string());
            families.insert(family);
            RailState state;
            state.headlights=state.night=true;
            state.speed=8;
            state.platform=1;
            state.doors=.75f;
            state.destination="Ruhleben";
            const auto near=model.sample(state,1),far=model.sample(state,.01f);
            if (near.parts.empty()) {
                ++empty;
                std::cout<<"unavailable "<<file.path().lexically_relative(content.root()).string()<<'\n';
                continue;
            }
            check(!far.parts.empty(),"unusable far mesh "+file.path().string());
            if (near.substitute) ++substitutes;
            else ++authored;
            const auto berlin=(family=="a3" || family=="br275" || family=="br218" || family=="br243" ||
                               family=="br132" || family=="ohe" || family=="dgbgqe" || family=="gueterwagen" ||
                               family=="bm238");
            if (berlin) ++cars;
            bool found_night=false;
            for (const auto* frame:{&near,&far}) for (const auto& part:frame->parts) {
                geometry(*part.mesh,frame->substitute);
                for (const auto& m:part.mesh->materials) if (!m.texture.empty()) images.insert(m.texture);
                for (const auto& b:part.bindings) if (!b.night_map.empty()) {
                    images.insert(b.night_map);
                    found_night=true;
                }
            }
            if (found_night) ++night;
            if (family=="a3" || family=="br275") {
                check(!near.substitute && !near.signs.at("number").empty(),"paired train number");
                if (family=="a3") {
                    const auto key=stem.starts_with("a3l_82")?"fallblatt_aktu":"rollband_aktu";
                    const auto path=library.texture(file.path(),to_utf8(near.signs.at(key)));
                    check(!path.empty(),"A3 target texture");
                    images.insert(path);
                } else check(near.signs.at("terminus")==u"R u h l e b e n","BR275 HOF text");
                const auto lamps=model.model().lights(near.variables,1,View::AI);
                if (stem!="br875") check(std::count_if(lamps.begin(),lamps.end(),[](const Light& light){
                    return light.variable=="lights_white" && light.intensity>0;
                })>=2,"front marker lights");
            }
        }
    }
    Library library(content);
    for (const auto& name:images) {
        const auto image=library.image(name);
        check(image->width>0 && image->height>0,"rail image "+name.string());
    }
    check(total>40 && cars>=40 && authored>=14 && substitutes>=25 && night>0,"incomplete local rolling stock");
    std::cout<<"rail_ovh="<<total<<" families="<<families.size()<<" coupled="<<paired
             <<" authored="<<authored<<" standins="<<substitutes<<" empty="<<empty<<" night="<<night
             <<" images="<<images.size()<<" berlin_family="<<cars<<'\n';
}
}

int main(int argc,char** argv) try {
    if (argc==1) synthetic();
    else if (argc==2) installed(argv[1]);
    else throw std::runtime_error("usage: assets-rail-test [GAME]");
    return 0;
} catch (const std::exception& ex) {
    std::cerr<<"rail assets: "<<ex.what()<<'\n';
    return 1;
}
