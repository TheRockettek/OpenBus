// Small embedding example, also compiled and run by the demo-script test.
#include "omsi.hpp"

#include <iostream>
#include <stdexcept>

int main(int argc,char** argv) try {
    if(argc!=2) throw std::invalid_argument("usage: native-example path/to/counter.osc");
    openbus::Program program;
    program.add_script(openbus::read_text(argv[1]),argv[1]);
    openbus::Machine machine;
    machine.system["timegap"]=.02f;
    machine.event=[](std::string_view kind,std::string_view value) {
        std::cout<<kind<<' '<<value<<'\n';
    };
    machine.run(program,"init");
    for(int i=0;i<4;++i) {
        machine.system["time"]=43200.f+static_cast<float>(i)*.02f;
        if(i==2) machine.run(program,"trigger:double");
        machine.run(program,"frame");
    }
    const auto count=machine.locals.at("count");
    const auto& status=machine.string_vars.at("status");
    std::cout<<"count="<<count<<" status="<<openbus::to_utf8(status)<<'\n';
    return count==6 && status==u"Threshold reached" && machine.event_count==1 ? 0 : 1;
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
