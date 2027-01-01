#include "passengers/actors/live.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::actors;
void check(bool ok,const char* error) {if (!ok) throw std::runtime_error(error);}
void near(float a,float b,float epsilon=.0001f) {
    if (!(std::abs(a-b)<epsilon))
        throw std::runtime_error("expected "+std::to_string(b)+", got "+std::to_string(a));
}
template<class F> void rejects(F test) {
    try {test();}
    catch (const std::exception&) {return;}
    throw std::runtime_error("invalid joint request accepted");
}

assets::ModelInfo info() {
    assets::ModelInfo out;
    out.seat_height=.75f;
    out.height=1.8f;
    out.stride=1.35f;
    return out;
}

assets::HumanRig source() {
    assets::HumanRig out;
    auto& h=out.joints;
    h.linked=true;
    h.hip={.1f,.86f,0}; h.knee={.12f,.42f,0};
    h.waist={0,1,0}; h.neck={0,1.49f,0};
    h.shoulder={.2f,1.4f,0}; h.elbow={.48f,1.4f,0};
    h.wrist={.73f,1.4f,0}; h.finger={.9f,1.4f,0};
    h.feet_distance=.2f;
    auto rest=std::make_shared<Mesh>();
    rest->vertices={{{0,1.7f,0},{0,0,1}},{{-.4f,1.4f,0},{0,1,0}},{{0,.92f,0},{0,1,0}}};
    auto skin=std::make_shared<assets::Skin>();
    skin->bones={{"Head",{{0,.25f},{0,.75f},{3,.4f}}},
                 {"Left",{{1,.12f},{1,.18f}}},
                 {"Forearm",{{1,.3f},{0,0},{2,-.01f},{2,std::numeric_limits<float>::quiet_NaN()}}},
                 {"Other",{{2,.8f}}}};
    assets::RigPart part;
    part.rest.mesh=rest;
    part.skin=skin;
    part.bones={{"Head",-12},{"Left",-6},{"Forearm",-8},{"Other",-1}};
    out.parts.push_back(std::move(part));
    return out;
}

void channels_test() {
    std::set<int> ids,checks;
    Links links;
    for (const auto& c:channels()) {
        check(ids.insert(c.handle).second && &channels()[slot(c.handle)]==&c,"channel order");
        if (c.link) {
            checks.insert(c.link);
            const auto& pair=channels()[slot(c.partner)];
            check(pair.partner==c.handle && pair.link==c.link && pair.low==c.low &&
                  pair.high==c.high,"synchronization metadata");
            if (c.partner>c.handle) {
                links.set(c.handle,20);
                links.set(c.partner,30);
                near(links.pose.degrees[slot(c.partner)],20);
                links.sync(c.partner,false);
                links.set(c.partner,35);
                near(links.pose.degrees[slot(c.partner)],35);
                links.sync(c.handle,true);
                near(links.pose.degrees[slot(c.partner)],20);
            }
        }
    }
    check(ids.size()==30 && checks.size()==11,"form channel coverage");
    links.set(32,56);
    links.reset();
    near(links.pose.degrees[slot(32)],45);
    for (int i=1;i<=29;++i) near(links.pose.degrees[slot(i)],0);
    rejects([]{slot(30);});rejects([]{slot(31);});
    rejects([&]{links.sync(7,true);});
    rejects([&]{links.set(7,std::numeric_limits<float>::infinity());});
    near(blend({},links.pose,.4f).degrees[29],18);
    near(follow({},links.pose,.02f).degrees[29],9);
    near(follow({},links.pose,.5f).degrees[29],45);
    rejects([&]{follow({},links.pose,-.01f);});
    links.pose.height_offset=-.3023512f;
    links.pose.degrees[slot(12)]=110.844184f;
    const auto record=encode(links.pose);
    const auto reopened=decode(record);
    check(links.pose.degrees==reopened.degrees && links.pose.height_offset==reopened.height_offset,
          "pose file changed floats");
    rejects([&]{decode(record+"trailing");});
    rejects([&]{decode(record.substr(0,record.size()/2));});
    rejects([&]{decode("OMSI_POSE 1 height_m 0 1 2 1 4");});
    rejects([&]{decode("OMSI_POSE 2 height_m 0");});
    rejects([&]{decode(std::string(4097,' '));});
    links.pose.height_offset=4;
    rejects([&]{encode(links.pose);});
}

void skin_test() {
    const Rig rig(source(),info());
    Pose pose;
    rejects([&]{rig.reach(pose,{std::numeric_limits<float>::quiet_NaN(),0,0},true);});
    Wheel wheel;
    rejects([&]{wheel.grips(std::numeric_limits<float>::infinity());});
    for (float steer:{-1.f,0.f,1.f}) {
        const auto grip=wheel.grips(steer);
        for (const auto v:grip) near(length(v-wheel.centre),wheel.radius);
        check(grip[0].x<0 && grip[1].x>0,"hands crossed");
        if (steer!=0) check((grip[0].y-grip[1].y)*steer>0,"turn direction");
    }
    auto& n=rig.counts();
    check(n.vertices==3 && n.weighted==2 && n.unmapped==1 && n.rejected==4 &&
          n.influences==4 && n.max_per_vertex==2 && n.fallback==1,"influence normalization");
    const auto& part=rig.parts().front();
    const auto stream=part.stream4();
    check(stream.size()==3 && stream[0].joints[0]==10 && stream[1].joints[0]==4 &&
          stream[1].joints[1]==6 && stream[2].joints[0]==8,"shader indices");
    near(stream[1].weights[0],.5f);near(stream[1].weights[1],.5f);near(stream[1].weights[3],0);
    near(stream[2].weights[0],1);
    const auto bind=rig.palette({});
    for (std::size_t i=0;i<joint_count;++i) {
        check(!joint_name(i).empty(),"joint name");
        near(length(bind[i].point({1,2,3})-Point3{1,2,3}),0);
    }
    Pose tilt;
    tilt.degrees[slot(19)]=90;
    tilt.degrees[slot(13)]=90;
    tilt.height_offset=.4f;
    const auto rotated=rig.palette(tilt);
    near(rotated[10].vector({0,0,1}).x,1);
    near(rotated[4].vector({-1,0,0}).y,-1);
    near(rotated[5].vector({1,0,0}).y,0);
    const auto posed=rig.skin(rotated);
    near(posed.front().mesh->vertices[2].position.y,1.32f);
    near(part.rest.mesh->vertices[2].position.y,.92f);
    for (const auto& v:posed.front().mesh->vertices) near(length(v.normal),1);
    tilt.height_offset=std::numeric_limits<float>::quiet_NaN();
    rejects([&]{rig.palette(tilt);});
    auto invalid=part;
    invalid.offsets[1]=5;
    rejects([&]{invalid.stream4();});
    auto empty=source();
    empty.parts.front().skin={};
    rejects([&]{Rig bad(empty,info());});
    auto many=source();
    auto five=std::make_shared<assets::Skin>();
    for (int i=0;i<5;++i) {
        const auto name=std::to_string(i);
        many.parts[0].bones[name]=-2-i;
        five->bones.push_back({name,{{0,.2f}}});
    }
    many.parts[0].skin=five;
    Rig wide(many,info());
    check(wide.counts().max_per_vertex==5 && !wide.skin(bind).empty(),"preserve CPU influences");
    rejects([&]{wide.parts()[0].stream4();});
}

void actions_test() {
    const Rig rig(source(),info());
    Actions input;
    const auto stay=rig.activity(input);
    near(stay.degrees[slot(15)],29);
    near(stay.degrees[slot(13)],rig.joints().arm_angle);
    input.activity=Activity::Walk;
    const auto zero=rig.activity(input);
    input.cycle=.5f;
    const auto half=rig.activity(input);
    near(zero.degrees[0],half.degrees[1]);
    near(zero.degrees[5],half.degrees[4]);
    check(zero.degrees[5]>20 && zero.degrees[4]==0,"swing and stance");
    input.cycle=-.5f;
    check(rig.activity(input).degrees==half.degrees,"phase wraps backward");
    input.cycle=.25f;
    check(rig.activity(input).height_offset<0,"vertical sway");
    input.activity=Activity::Sit;
    const auto seated=rig.activity(input);
    near(seated.height_offset,input.seat-rig.seat_height());
    near(seated.degrees[9],-20);
    check(seated.degrees[4]>=90 && seated.degrees[0]>=60,"seat bend");
    input.room=1.4f;
    check(rig.activity(input).degrees[12]>10,"ceiling bend");
    input={};
    input.reach=input.look=input.umbrella=true;
    for (const bool right:{false,true}) {
        input.right_handed=right;
        input.target={right ? .25f : -.25f,1.4f,.45f};
        const auto p=rig.activity(input);
        near(p.degrees[right ? 21 : 22],113);
        check((right ? 1 : -1)*p.degrees[6]>0,"look direction");
        near(length(rig.finger(rig.palette(p),right)-input.target),0,.002f);
    }
    input.target={1,2.5f,1.5f};
    const auto far=rig.palette(rig.activity(input));
    near(length(far[5].point(rig.joints().elbow)-far[5].point(rig.joints().shoulder)),.28f);
    input.cycle=std::numeric_limits<float>::quiet_NaN();
    rejects([&]{rig.activity(input);});
}
} // namespace
int main() try {
    channels_test();
    skin_test();
    actions_test();
    std::cout<<"Actor channel, skin, motion and target tests passed\n";
    return 0;
} catch(const std::exception& e) {
    std::cerr<<"Actor test failed: "<<e.what()<<'\n';
    return 1;
}
