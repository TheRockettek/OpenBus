#include "passengers/actors/live.hpp"
#include "passengers/passenger.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::actors;

void check(bool ok,const char* error) {
    if (!ok) throw std::runtime_error(error);
}

void compare(const LivePose& sample) {
    const auto& parts=sample.rig->parts();
    check(parts.size()==sample.instances.size(),"missing posed part");
    const auto correction=Mat4::translation({0,sample.vertical_offset,0});
    for (std::size_t i=0;i<parts.size();++i) {
        const auto& part=parts[i];
        const auto& draw=sample.instances[i];
        const auto stream=part.stream4();
        check(stream.size()==draw.mesh->vertices.size(),"mismatched input streams");
        check(draw.mesh->indices==part.rest.mesh->indices,"changed mesh topology");
        check(draw.bindings.size()==part.rest.bindings.size(),"lost material binding");
        for (std::size_t j=0;j<stream.size();++j) {
            Point3 position{},normal{};
            const auto& rest=part.rest.mesh->vertices[j];
            const auto& actual=draw.mesh->vertices[j];
            for (std::size_t lane=0;lane<4;++lane) {
                const auto& bone=sample.palette.at(stream[j].joints[lane]);
                const auto weight=stream[j].weights[lane];
                position+=bone.point(rest.position)*weight;
                normal+=bone.vector(rest.normal)*weight;
            }
            check(length(correction.point(part.rest.transform.point(position))-
                         draw.transform.point(actual.position))<.00002f,"live position mismatch");
            check(length(normalized(normal,rest.normal)-actual.normal)<.00002f,"live normal mismatch");
        }
    }
}

void walking(const assets::Model& actor) {
    Live cache;
    const auto stand=cache.sample(actor,1,{});
    check(stand && cache.sample(actor,1,{})==stand,"standing cache");
    compare(*stand);
    Movement movement{Role::Walking};
    for (int i=0;i<48;++i) {
        movement.phase=static_cast<float>(i)/48;
        const auto current=cache.sample(actor,1,movement);
        compare(*current);
        float floor=1000;
        for (const auto& part:current->instances) for (const auto& vertex:part.mesh->vertices)
            floor=std::min(floor,part.transform.point(vertex.position).y);
        check(std::abs(floor)<.0001f,"ground contact");
    }
    check(cache.info().builds==49 && cache.info().hits==1,"walk sample count");
    movement.phase=1;
    const auto wrapped=cache.sample(actor,1,movement);
    movement.phase=0;
    check(cache.sample(actor,1,movement)==wrapped,"phase wrap");
    movement.room=1.39f;
    const auto crouch=cache.sample(actor,1,movement);
    check(crouch->pose.degrees[slot(8)]>wrapped->pose.degrees[slot(8)]+10,"cabin clearance");
    movement={Role::Seated};
    movement.seat=.4f;
    const auto low=cache.sample(actor,1,movement);
    compare(*low);
    movement.seat=.55f;
    const auto high=cache.sample(actor,1,movement);
    check(high->pose.degrees[slot(5)]<low->pose.degrees[slot(5)],"seat-specific knee bend");
    for (auto frame:{low,high})
        check(std::abs(frame->vertical_offset+frame->pose.height_offset+actor.info().seat_height)<.0001f,
              "double seat translation");

    Live one(cache.info().geometry_bytes/cache.info().poses);
    const auto first=one.sample(actor,1,{});
    const auto second=one.sample(actor,1,movement);
    check(first && second && one.info().poses==1 && one.info().evictions==1,"bounded cache");
    compare(*first);
    auto rebuilt=one.sample(actor,1,{});
    check(rebuilt!=first && one.info().evictions==2 &&
          one.sample(actor,1,{})==rebuilt,"evicted hash entry must be rebuilt and reused");
    compare(*rebuilt);
    Live bypass(1);
    check(bypass.sample(actor,1,movement) && bypass.info().poses==0,"oversized pose");
    for (const auto& [ratio,count]:{std::pair{.13f,48u},std::pair{.04f,48u},std::pair{.02f,24u}}) {
        Live far;
        for (int i=0;i<48;++i) far.sample(actor,ratio,{Role::Walking,static_cast<float>(i)/48});
        check(far.info().builds==count,"distant motion quantization");
    }
}

void driver(const Content& content,assets::Library& assets,const assets::Model& actor) {
    const auto bus=content.require("Vehicles/MAN_SD202/MAN_D92.bus");
    const auto layout=passengers::Layout::load(content,bus);
    const auto& seat=layout.drivers.at(0);
    const auto model=assets.model(bus);
    const auto wheel=Wheel::locate(*model,seat.transform());
    check(wheel && wheel->radius>.21f && wheel->radius<.26f &&
          length(wheel->centre-Point3{0,.292f,.631f})<.02f,"steering wheel fit");
    check(!Wheel::locate(*model,Mat4{}),"wheel unrelated to seat");
    Live live;
    Movement move{Role::Driver};
    move.seat=seat.height;
    move.wheel=*wheel;
    float high=0;
    for (int i=-32;i<=32;++i) {
        move.steer=static_cast<float>(i)/32;
        const auto driver=live.sample(actor,1,move);
        check(driver && !driver->instances.empty(),"driver pose");
        const auto grip=wheel->grips(move.steer);
        for (std::size_t j=0;j<2;++j) {
            const auto fingertip=driver->rig->finger(driver->palette,j==1)+Point3{0,driver->vertical_offset,0};
            high=std::max(high,length(fingertip-grip[j]));
        }
        if (i%16==0) compare(*driver);
    }
    check(high<.006f,"driver fingertips missed the rim");
    std::cout<<"D92 steering target max error_m="<<high<<'\n';

    check(layout.ticket_sale && layout.money && layout.change,"missing sale locations");
    const auto& sale=*layout.ticket_sale;
    const auto feet=layout.points.at(sale.point);
    const auto facing=sale.position-feet;
    const auto pose=Mat4::rotation({0,1,0},-std::atan2(facing.x,facing.z));
    for (const auto& p:{layout.money->position,layout.change->position}) {
        Movement buying{Role::Buyer};
        buying.counter=pose.vector(p-feet);
        const auto buyer=live.sample(actor,1,buying);
        Actions counter;
        counter.activity=Activity::Stay;
        counter.look=counter.reach=true;
        counter.target=buying.counter;
        counter.right_handed=buying.counter.x>=-.08f;
        const auto expected=buyer->rig->activity(counter);
        // Live poses quantize counter positions to millimetres.
        for (const auto joint:{6,7})
            check(std::abs(buyer->pose.degrees[joint]-expected.degrees[joint])<.2f,
                  "buyer looks at the payment or change position");
        compare(*buyer);
        const auto finger=buyer->rig->finger(buyer->palette,buying.counter.x>=-.08f);
        const auto error=length(finger+Point3{0,buyer->vertical_offset,0}-buying.counter);
        std::cout<<"D92 buyer target error_m="<<error<<'\n';
        check(error<.003f,"buyer hand missed the counter");
    }
}
} // namespace

int main(int argc,char** argv) try {
    if (argc!=2) throw std::invalid_argument("expected installation path");
    Content content(argv[1]);
    assets::Library library(content);
    const auto model=library.model(content.require("Humans/aXYZ/man01.hum"));
    walking(*model);
    driver(content,library,*model);
    std::cout<<"Live rider poses passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr<<"Live actor test failed: "<<e.what()<<'\n';
    return 1;
}
