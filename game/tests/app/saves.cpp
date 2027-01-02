#include "../platform_fixture.hpp"
#include "platform/platform.hpp"
#include "app/save_slots.hpp"
#include "app/journey.hpp"
#include "app/save_panel.hpp"

#include <cstdlib>
#include <fstream>
#include <iostream>

namespace {
using namespace openbus;
using namespace openbus::app;
void check(bool ok,const char* message) {
    if(!ok) throw std::runtime_error(message);
}
template<class F> void fails(F f,const char* message) {
    try {f();}
    catch(const std::exception&) {return;}
    throw std::runtime_error(message);
}
struct Temporary {
    fs::path root;
    Temporary() {
        root=platform::temporary_directory(fs::temp_directory_path(), "omsi-named-test-");
        fs::create_directory(root/"game");
        platform::set_environment("XDG_STATE_HOME",(root/"state"));
    }
    ~Temporary() {std::error_code ec;fs::remove_all(root,ec);}
};

// A header and observation are enough for a preview. The skipped middle
// deliberately has no replay data and must fail full load validation.
void write(const fs::path& path,int version,int tick,bool crlf) {
    std::ofstream f(path,std::ios::binary);
    auto nl=crlf?"\r\n":"\n";
    f<<"OMSI_NATIVE_JOURNEY "<<version<<nl<<"12 1"<<nl<<"1992-06-01 auto"<<nl
     <<"\"maps/Demo\" \"Vehicles/Test.bus\" \"\" \"743\""<<nl
     <<"\"none\" \"none\" \"none\" \"\""<<nl<<"0 2 3 1 -1"<<nl
     <<std::string(130000,'x')<<nl;
    f<<tick<<" 2 7 9 0 0 0 0 1670.5 0 0 0 0 12345 1992-06-02 0 1 0 0 0 2 3 5";
    for(int i=23;i<=(version>=3?38:34);++i) f<<" 0";
    if(version>=3) f<<" \"76\" \"East End\"";
    f<<nl;
}

void run() {
    Temporary files;
    const Content content(files.root/"game");
    check(saved_journeys(content).empty() && !fs::exists(files.root/"state"),"listing created a directory");
    for(auto bad:{"","/tmp/a","../example","one\\two","a/b","save.OMSI",".","before "," start",
                  "row\n1","x\tname","foo\x7f","bad\xff","x\xe2\x80\xae"})
        fails([&]{slot_path(content,bad,true);},"invalid name");
    validate_slot(std::string(64,'a'));
    fails([]{validate_slot(std::string(65,'a'));},"name length");
    auto quick=slot_path(content,"quick",true);
    check(quick==quick_file(content,false),"quick slot location");
    for(int i=1;i<=17;++i) {
        auto file=slot_path(content,"Kurs Ü "+std::to_string(i),true);
        write(file,i,12,i%2==0);
        auto row=preview_journey(file);
        check(row.valid && row.version==i && row.automatic && row.map=="Demo" && row.bus=="Test.bus" &&
              row.ticks==12 && row.served==3 && row.onboard==5 && row.tour==2 && row.trip==3 &&
              row.date=="1992-06-02" && row.seconds==12345 && row.distance==1670.5 &&
              row.destination==(i>=3?"East End":""),"legacy save preview fields");
        Options o;
        o.resume=file;
        fails([&]{prepare_resume(o);},"preview bypassed replay validation");
    }
    for(int invalid:{0,-1,18}) {
        write(quick,invalid,12,false);
        fails([&]{preview_journey(quick);},"unsupported journal header");
    }
    write(quick,8,13,false);
    fails([&]{preview_journey(quick);},"inconsistent tick");
    const auto entries=saved_journeys(content);
    check(entries.size()==18 && std::count_if(entries.begin(),entries.end(),[](const auto& row){return row.valid;})==17,
          "unreadable entry");
    auto path=slot_path(content,"redirect",true);
    if (openbus::fixtures::symlink(quick,path)) {
    check(saved_journeys(content).size()==18,"symlink listing");
    fails([&]{slot_path(content,"redirect",true);},"redirected slot write");
    fails([&]{slot_path(content,"redirect",false);},"redirected slot read");
    }
    fs::create_hard_link(quick,path.parent_path()/"another.omsi");
    check(saved_journeys(content).size()==17,"hardlink listing");
    fails([&]{slot_path(content,"quick",true);},"hardlink write");
    const auto bad=files.root/"linked";
    fs::create_directories(bad/"omsi-native");
    if (openbus::fixtures::symlink(files.root/"game",bad/"omsi-native/journeys",true)) {
        platform::set_environment("XDG_STATE_HOME",bad);
        fails([&]{slot_path(content,"escape",true);},"redirected journey directory");
    }
    platform::set_environment("XDG_STATE_HOME",content.root());
    fails([&]{slot_path(content,"quick",true);},"state inside installation");
    check(fs::is_empty(content.root()),"installation changed");
    auto parse=[](std::initializer_list<std::string_view> args){return Options::parse({args.begin(),args.size()});};
    auto resume=parse({"--headless","--load-slot","morning","--save-slot","return"});
    check(!resume.frames && resume.load_slot=="morning" && resume.save_slot=="return","slot resume defaults");
    fails([&]{parse({"--save-slot","abc","--save","here"});},"multiple destinations");
    fails([&]{parse({"--load-slot","abc","--seed","9"});},"resumed simulation override");
    fails([&]{parse({"--load-slot","abc","--resume","here"});},"multiple sources");
}
}
int main() try {
    run();
    std::cout<<"Journey preview, path safety, eleven headers and slot selection passed\n";
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
