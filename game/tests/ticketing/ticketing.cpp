#include "ticketing/ticketing.hpp"
#include "ticketing/data.hpp"

#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::ticketing;

void check(bool ok,const char* what) {
    if (!ok) throw std::runtime_error(what);
}

template<typename F> void rejects(F f) {
    try { f(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error("invalid input accepted");
}

void comfort(const Content& content) {
    Desk desk(content,"currency.cfg","comfort.otp");
    vehicle::Config config;
    config.bus=content.require("cash.bus");
    auto trip=std::make_shared<Schedule>();
    trip->stops.push_back({u"Start",0,0,0});
    config.prepared_schedule=trip;
    vehicle::Bus bus(config);
    auto& vars=bus.machine().locals;
    std::string heard;
    bus.set_event_sink([&](std::string_view kind,std::string_view value) {
        if(kind=="voice") heard=value;
    });
    std::uint64_t n=0;
    auto expect=[&](std::string_view cue) {
        heard.clear();
        check(desk.admit(bus,n),"pass holder held for a purchase");
        check(heard==std::to_string(n+1)+" "+std::string(cue),"boarding cue");
        heard.clear();
        check(desk.admit(bus,n++) && heard.empty(),"duplicate boarding cue");
    };
    vars["ai_interiorlight"]=1;
    vars["cabinair_temp"]=18;
    bus.host().delay_seconds=300;
    expect("hello");
    bus.host().delay_seconds=301;
    expect("toolate");
    vars["cabinair_temp"]=-10;
    expect("toocold");
    vars["cabinair_temp"]=40;
    expect("toohot");
    vars["cabinair_relhum"]=1;
    expect("toowet");
    vars["ai_interiorlight"]=0;
    bus.set_time(0);
    expect("toodark");
    vars["cabinair_temp"]=18;
    vars["ai_interiorlight"]=1;
    expect("goodmorning");
}

void sales_modes(const Content& content) {
    Desk desk(content,"currency.cfg","desk.otp");
    vehicle::Config config;
    config.bus=content.require("cash.bus");
    config.tickets=content.require("desk.otp");
    vehicle::Bus bus(config);
    int prints=0,handovers=0;
    bus.set_event_sink([&](std::string_view kind,std::string_view cue) {
        if (kind=="sound" && cue=="printing") ++prints;
        if (kind=="sound" && cue=="ev_ticketsale_giveticket") ++handovers;
        desk.event(kind,cue);
    });
    check(desk.mode()==Mode::Easy && !desk.automatic(),"default sales level");
    check(!desk.mode(static_cast<Mode>(3)) && desk.mode()==Mode::Easy,"invalid level");
    check(desk.mode(Mode::None) && !desk.automatic(),"disabled level");
    desk.automatic(true);
    for (int n=0;n<16;++n)
        check(desk.admit(bus,static_cast<unsigned>(n)) && !desk.sale(),"disabled admission");
    check(!desk.automatic() && desk.stats().passes==16 && !desk.stats().sold && !handovers,
          "disabled purchases");
    check(desk.mode(Mode::Easy),"easy sales level");
    bool changed=false;
    for (unsigned n=16;n<32;++n) {
        check(!desk.admit(bus,n) && !desk.mode(Mode::None),"mode switch during sale");
        const bool owes=desk.sale()->due()>0;
        if (n%2==0) {
            check(desk.give_change(bus)==owes && desk.sale()->due()==0,"easy change first");
            check(desk.give_ticket(bus),"easy ticket after change");
        } else {
            check(desk.give_ticket(bus),"easy ticket first");
            check(desk.give_change(bus)==owes,"easy change after ticket");
        }
        changed|=owes;
        check(!desk.sale() && desk.admit(bus,n) && !desk.give_ticket(bus) && !desk.give_change(bus),
              "single easy receipt");
    }
    check(changed && handovers==16 && prints==0 && desk.stats().sold==16,"easy direct handover");
    check(desk.mode(Mode::Advanced),"advanced sales level");
    desk.automatic(false);
    check(!desk.automatic() && !desk.admit(bus,32) && !desk.give_ticket(bus) &&
          !desk.give_change(bus) && !desk.complete(bus),"advanced blocks assistance");
    check(desk.issue(bus,0) && prints==1 && !desk.sale()->issued,"advanced printer");
    while (desk.sale()->due()>0) check(desk.coin(bus,0),"advanced explicit change");
    bus.step(.5f,{});
    desk.update(.5f,bus);
    check(desk.admit(bus,32) && !desk.sale() && desk.stats().sold==17,"advanced release");
    desk.reset();
    check(desk.mode()==Mode::Advanced && !desk.automatic(),"reset preserves sales policy");
    desk.automatic(true);
    check(desk.automatic(),"AUTO can sell advanced fares");
    desk.admit(bus,33);
    for(int i=0;i<200 && desk.sale();++i) {
        bus.step(.02f,{});
        desk.update(.02f,bus);
    }
    check(!desk.sale(),"AUTO completes advanced sale");
    desk.automatic(false);
    desk.reset();
    check(desk.mode(Mode::Easy),"select manual Easy");
    bool had_change=false;
    for(unsigned customer=0;customer<32 && !had_change;++customer) {
        check(!desk.admit(bus,customer),"Easy waits for issue");
        had_change=desk.sale()->due()>0;
        check(desk.give_ticket(bus),"issue easy fare");
        desk.update(.02f,bus);
        check(!desk.sale(),"Easy returns exact change after issue");
    }
    check(had_change,"Easy exercised overpayment");
    desk.reset();
    desk.stations(true,false);
    check(desk.admit(bus,0) && desk.stats().passes==1,"absent counter");

    Desk stations(content,"currency.cfg","mode.otp");
    check(stations.mode(Mode::None) && stations.admit(bus,0) && stations.stats().stamped==1,
          "stamping despite level zero");
    stations.reset();
    stations.stations(false,true);
    check(stations.mode(Mode::Easy) && !stations.admit(bus,0) && stations.sale() &&
          !stations.stats().stamped,"missing validator uses unshifted purchase interval");
}

void change_combinations() {
    detail::Combinations change({Piece{3,false,{},0},Piece{4,false,{},1}},20);
    check(change.count(0)==0 && change.count(6)==2 && change.count(7)==2 &&
          change.count(8)==2 && change.count(2)==detail::Combinations::impossible,
          "minimum exact change with noncanonical coins");
    check(change.count(-1)==detail::Combinations::impossible && change.count(21)==detail::Combinations::impossible,
          "negative and out-of-table change is impossible");
    const auto coins=change.payment(6);
    check(coins.size()==2 && coins[0].value==3 && coins[1].value==3,"non-greedy exact change");
}
void transactions(const Content& content) {
    change_combinations();
    Desk desk(content,"currency.cfg","desk.otp");
    vehicle::Config config;
    config.bus = content.require("cash.bus");
    config.tickets = content.require("desk.otp");
    vehicle::Bus bus(config);
    check(bus.machine().locals.at("giventicket")==-1, "no ticket at spawn");
    check(desk.currency().bills.size()==1 && desk.currency().coins.size()==3, "currency");
    check(desk.currency().coins[0].mesh.empty(),"missing mesh");
    check(desk.tickets().size()==2 && desk.tickets()[0].price==5 && desk.tickets()[1].day_ticket,"pack");
    check(desk.format(-5)=="-0.05 Unit" && desk.format(0)=="0.00 Unit", "money display");
    check(desk.format(std::numeric_limits<std::int64_t>::min())=="-92233720368547758.08 Unit","minimum amount");
    std::map<std::string,int> events;
    bus.set_event_sink([&](std::string_view kind, std::string_view name) {
        ++events[std::string(name)];
        desk.event(kind,name);
    });

    desk.automatic(false);
    check(!desk.admit(bus,0) && desk.sale(),"cash sale");
    check(desk.sale()->ticket==0 && desk.sale()->price==5,"weighted selection");
    const int paid = desk.sale()->paid;
    check(!desk.admit(bus,0) && desk.sale()->paid==paid,"retry rerolled tender");
    desk.event("change","bad");
    desk.event("change","99999999");
    check(desk.sale()->returned==0,"invalid coin event");
    check(!desk.issue(bus,1) && desk.stats().mistakes==1, "wrong fare accepted");
    check(bus.trigger("ticketprinter_button_ticket_1") && bus.trigger("ticketprinter_button_enter"), "raw print");
    bus.step(.5f,{});
    desk.update(.5f,bus);
    check(desk.sale() && !desk.sale()->issued && desk.stats().mistakes==2, "wrong raw ticket");
    check(desk.issue(bus,0) && !desk.sale()->issued, "printer delay");
    check(!desk.issue(bus,0),"concurrent print");
    check(desk.complete(bus),"change assistance");
    check(desk.sale()->due()==0 && !desk.admit(bus,0),"printing state");
    check(!desk.coin(bus,0) && !desk.coin(bus,42),"excess change");
    bus.step(.5f,{});
    desk.update(.5f,bus);
    check(desk.admit(bus,0) && desk.admit(bus,0) && !desk.sale(),"release");
    check(desk.stats().sold==1 && desk.stats().revenue==5,"double receipt");
    check(events["printing"]==2 && events["picked_up"]==2,"control events");

    bool pair = false, manual = false, fallback = false;
    for (unsigned n=1; n<=64; ++n) {
        check(!desk.admit(bus,n),"manual sale skipped");
        if (desk.sale()->due()==6) {
            if (!pair) {
                check(bus.trigger("cashdesk_changer_pair") && desk.sale()->due()==0,"callback pair");
                pair = true;
            } else if (!manual) {
                check(desk.coin(bus,1) && desk.sale()->due()==3, "doubled coin");
                check(!desk.coin(bus,2) && desk.sale()->due()==3, "excessive coin");
                check(desk.coin(bus,1) && desk.sale()->due()==0,"second coin");
                manual = true;
            } else if (!fallback) {
                bus.set_event_sink({});
                check(desk.complete(bus) && desk.sale()->change.size()==2, "minimum noncanonical change");
                fallback = true;
            }
        }
        check(desk.complete(bus),"assistance");
        bus.step(.5f,{});
        desk.update(.5f,bus);
        check(desk.admit(bus,n), "manual completion");
    }
    check(pair && manual && fallback,"insufficient payment variety");
    check(desk.stats().sold==65 && desk.stats().revenue==325,"receipt total");
    desk.reset();
    check(!desk.admit(bus,0) && desk.sale()->paid==paid && desk.stats().sold==0,"reset");
    desk.automatic(true);
    desk.update(.01f,bus);
    bus.step(.5f,{});
    desk.update(.5f,bus);
    check(!desk.sale() && desk.stats().sold==1, "automatic");
    rejects([&] {desk.update(-1,bus);});
    rejects([&] {desk.update(std::numeric_limits<float>::infinity(),bus);});
    rejects([&] {Desk invalid(content,"desk.otp","desk.otp");});
    rejects([&] {Desk invalid(content,"currency.cfg","cash.bus");});
}
}

int main(int argc,char** argv) try {
    if (argc!=2) throw std::runtime_error("expected fixture directory");
    transactions(openbus::Content(argv[1]));
    sales_modes(openbus::Content(argv[1]));
    comfort(openbus::Content(argv[1]));
    std::cout<<"Ticketing tests passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr<<"Ticketing test failed: "<<e.what()<<'\n';
    return 1;
}
