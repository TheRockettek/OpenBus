#include "../platform_fixture.hpp"
#include "platform/platform.hpp"
#include "app/driver_cards.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>

namespace {
using namespace openbus;
using namespace openbus::app;

struct Workspace {
    fs::path root;
    Workspace() {
        root=platform::temporary_directory(fs::temp_directory_path(), "omsi-cards-");
        fs::create_directory(root/"game");
        platform::set_environment("XDG_STATE_HOME",(root/"state"));
    }
    ~Workspace() {std::error_code ec;fs::remove_all(root,ec);}
};
void check(bool ok,const char* message) {
    if(!ok) throw std::runtime_error(message);
}
template<class F> void fails(F f,const char* message) {
    try { f(); } catch(const std::exception&) { return; }
    throw std::runtime_error(message);
}

void run() {
    Workspace workspace;
    const Content game(workspace.root/"game");
    const auto date=parse_date("1992-02-29");
    check(DriverCard::list(game).empty() && !fs::exists(workspace.root/"state"),"listing created a directory");
    for(auto name:{""," "," Left","Right ","Bad\1name","x\xff","x\xe2\x80\xae", "1234567890abcdef1234567890abcdef"})
        fails([&]{DriverCard::create(name,date).save(game);},"invalid name");
    auto card=DriverCard::create("Grüne \"Straße\" \u674e",date);
    auto invalid=card;
    invalid.birthday="1993-02-29";
    fails([&]{invalid.save(game);},"invalid birthday");
    invalid=card;
    invalid.marker="x";
    fails([&]{invalid.save(game);},"invalid marker");
    const auto image=workspace.root/"test.tga";
    {
        // Top-left TGA, four by two. The red channel encodes the column,
        // green the row. The square crop must discard columns 0 and 3.
        const unsigned char header[18]={0,0,2,0,0,0,0,0,0,0,0,0,4,0,2,0,24,32};
        std::ofstream file(image,std::ios::binary);
        file.write(reinterpret_cast<const char*>(header),sizeof(header));
        for(char y=0;y<2;++y) for(char x=0;x<4;++x) file.put(0).put(y).put(x);
    }
    card.image(image);
    auto wrong_dimensions=card;
    auto reshaped=std::make_shared<Image>(*card.portrait);
    reshaped->width=256;
    reshaped->height=64; // same payload size, invalid fixed dimensions
    wrong_dimensions.portrait=reshaped;
    fails([&]{wrong_dimensions.validate();},"portrait dimensions despite equal byte count");
    const auto& pixels=card.portrait->rgba;
    check(pixels.size()==65536 && pixels[0]==1 && pixels[1]==0 && pixels[3]==255 &&
          pixels[65532]==2 && pixels[65533]==1,"centred portrait crop");
    card.birthday="1968-02-29";
    card.marker="F";
    card.save(game);
    const auto book=card.logbook(game);
    const auto path=book.parent_path()/(card.id+".omd");
    check(card.revision==1 && fs::is_regular_file(path) && !fs::exists(book),"file layout");
    auto rows=DriverCard::list(game);
    check(rows.size()==1 && !rows.front().portrait && rows.front().portrait_pending,"metadata-only listing");
    Options choices;
    fails([&]{rows.front().save(game);},"silent portrait loss");
    fails([&]{rows.front().select(game,choices);},"incomplete selection");
    auto stale=DriverCard::find(game,card.name);
    check(stale.id==card.id && stale.portrait->rgba==pixels && stale.hired=="1992-02-29" &&
          stale.birthday==card.birthday && stale.marker==card.marker,"round trip");
    fails([&]{DriverCard::create(card.name,date).save(game);},"duplicate name");
    card.name="Route 1";
    card.save(game);
    fails([&]{stale.save(game);},"stale edit");
    fails([&]{DriverCard::find(game,stale.name);},"old display name after rename");
    auto updated=DriverCard::find(game,card.id);
    updated.select(game,choices);
    remember_driver(game,choices);
    Options reopened;
    reopened.menu=true;
    reopened.root=game.root();
    check(!resolve_cards(reopened) && reopened.driver==choices.driver && reopened.logbook==book,"restore selected card");
    check(choices.driver==card.identity() && choices.card->revision==2 && choices.card->name==card.name &&
          choices.logbook==book && updated.portrait->rgba==pixels,"stable identity");
    // A v1 card has no archive bit. A normal edit promotes it to v2.
    {
        std::fstream file(path,std::ios::in|std::ios::out|std::ios::binary);
        std::string header,line;
        std::getline(file,header);
        std::getline(file,line);
        check(header=="OMSI_NATIVE_DRIVER 2" && line.ends_with(" 0"),"v2 archive field");
        file.close();
        std::ofstream old(path,std::ios::binary);
        old<<"OMSI_NATIVE_DRIVER 1\n"<<line.substr(0,line.size()-2)<<'\n';
        old.write(reinterpret_cast<const char*>(pixels.data()),static_cast<std::streamsize>(pixels.size()));
    }
    updated=DriverCard::find(game,card.id);
    check(!updated.archived && updated.portrait->rgba==pixels,"legacy portrait");
    updated.archived=true;
    updated.save(game);
    auto archived=DriverCard::find(game,card.id);
    check(archived.archived && archived.portrait->rgba==pixels && DriverCard::list(game).front().archived,
          "archive retained image");
    fails([&]{archived.select(game,choices);},"archived activation");
    updated.archived=false;
    updated.image("none");
    updated.save(game);
    check(!DriverCard::find(game,card.id).archived && !DriverCard::find(game,card.id).portrait && fs::file_size(path)<512,"clear portrait");
    fs::create_hard_link(path,workspace.root/"alias");
    fails([&]{updated.save(game);},"hard link replacement");
    fails([&]{DriverCard::find(game,card.id);},"linked driver");
    auto other=DriverCard::create("Route 2",date);
    other.save(game);
    const auto broken=book.parent_path()/(other.id+".omd");
    std::ofstream(broken,std::ios::app).put('x');
    fails([&]{DriverCard::load(broken);},"trailing data");
    fails([&]{other.save(game);},"corrupt record replaced");
    const auto third=DriverCard::create("Route 3",date);
    auto linked=book.parent_path()/(third.id+".omd");
    if (openbus::fixtures::symlink(path,linked))
        fails([&]{DriverCard::find(game,third.id);},"redirected driver");
    check(DriverCard::list(game).empty(),"invalid records listed");
    const auto bad=workspace.root/"redirect";
    fs::create_directories(bad/"omsi-native");
    if (openbus::fixtures::symlink(game.root(),bad/"omsi-native/drivers",true)) {
        platform::set_environment("XDG_STATE_HOME",bad);
        fails([&]{DriverCard::create("Test",date).save(game);},"write through linked directory");
    }
    check(fs::is_empty(game.root()),"installation changed");

    auto parse=[](std::initializer_list<std::string_view> args){return Options::parse({args.begin(),args.size()});};
    fails([&]{parse({"--edit-card","test"});},"empty edit");
    fails([&]{parse({"--create-card","test","--card-name","other"});},"ambiguous create");
    fails([&]{parse({"--list-cards","--create-card","test"});},"ambiguous listing");
    fails([&]{parse({"--driver-card","test","--driver","other"});},"multiple drivers");
    fails([&]{parse({"--driver-card","test","--portrait","none"});},"mixed edit and selection");
    fails([&]{parse({"--create-card","Test","--archived","no"});},"archiving on create");
    fails([&]{parse({"--edit-card","Test","--archived","none"});},"archive state");
    fails([&]{parse({"--driver-card",""});},"empty driver selector");
    const auto read=parse({"--driver-card","test","--load-slot","quick"});
    check(read.cards.use=="test" && read.load_slot=="quick","resume with card");
}
}

int main() try {
    run();
    std::cout<<"Driver card, portrait crop, identity, revision, filename and CLI checks passed\n";
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
