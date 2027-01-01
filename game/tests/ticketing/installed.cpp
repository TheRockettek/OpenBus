#include "ticketing/ticketing.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace openbus::ticketing;

void check(bool ok, const std::string& reason) {
    if (!ok) throw std::runtime_error(reason);
}

void sales_modes(const Content& game) {
    vehicle::Config cfg;
    cfg.bus=game.require("Vehicles/MAN_SD202/MAN_D92.bus");
    cfg.tickets=game.require("TicketPacks/Berlin_1/Berlin_1.otp");
    cfg.depot=game.require("Vehicles/MAN_SD202/Grundorf.hof");
    cfg.schedule=game.require("maps/Grundorf/TTData/76.ttl");
    cfg.fonts=game.require("Fonts");
    Stats easy;
    for (const auto mode:{Mode::None,Mode::Easy,Mode::Advanced}) {
        vehicle::Bus bus(cfg);
        Desk desk(game,"Money/DM/DM.cfg",cfg.tickets);
        check(desk.mode(mode),"select installed sale mode");
        desk.automatic(false);
        unsigned printer=0;
        bus.set_event_sink([&](auto kind,auto name) {
            if (kind=="sound" && name=="ev_printer_printing") ++printer;
            desk.event(kind,name);
        });
        for (unsigned i=0;i<64;++i) {
            if (desk.admit(bus,i)) continue;
            check(mode!=Mode::None,"sale despite disabled mode");
            if (mode==Mode::Easy) {
                check(desk.give_ticket(bus),"easy handover shortcut");
                if (desk.sale()) check(desk.give_change(bus),"easy change shortcut");
            } else {
                check(!desk.complete(bus) && !desk.give_ticket(bus) && !desk.give_change(bus),
                      "advanced requested assistance");
                check(desk.issue(bus,desk.sale()->ticket),"manual printer selection");
                while (desk.sale() && desk.sale()->due()>0) {
                    const auto& coins=desk.currency().coins;
                    std::size_t best=coins.size();
                    for (std::size_t j=0;j<coins.size();++j)
                        if (coins[j].value<=desk.sale()->due() &&
                            (best==coins.size() || coins[j].value>coins[best].value)) best=j;
                    check(best<coins.size() && desk.coin(bus,best),"manual DM coin");
                }
                for (int n=0;n<150 && desk.sale();++n) {
                    bus.step(.02f,{});
                    desk.update(.02f,bus);
                }
            }
            check(!desk.sale() && desk.admit(bus,i),"installed sales mode blocked boarding");
            bus.step(.1f,{});
        }
        const auto& s=desk.stats();
        check(s.sold+s.stamped+s.passes==64 && s.stamped && !s.mistakes,"mode receipt balance");
        if (mode==Mode::None) check(!printer && !s.sold && !s.revenue,"disabled sale revenue");
        if (mode==Mode::Easy) {
            check(!printer && s.sold,"easy shortcut printer");
            easy=s;
        }
        if (mode==Mode::Advanced)
            check(printer==s.sold && s.sold==easy.sold && s.revenue==easy.revenue &&
                  s.stamped==easy.stamped && s.passes==easy.passes,"advanced fare comparison");
        std::cout<<"D92 level="<<static_cast<int>(mode)<<" sales="<<s.sold<<" stamped="<<s.stamped
                 <<" passes="<<s.passes<<" printed="<<printer<<" revenue="<<desk.format(s.revenue)<<'\n';
    }
}

void transact(const Content& game, const char* bus_file, bool printer, unsigned customers,
              bool match_trip=false) {
    vehicle::Config config;
    config.bus = game.require(bus_file);
    config.tickets = game.require("TicketPacks/Berlin_1/Berlin_1.otp");
    config.depot = game.find(config.bus.parent_path(),"Grundorf.hof");
    if (config.depot.empty()) config.depot=game.require("Vehicles/MAN_SD202/Grundorf.hof");
    config.fonts = game.require("Fonts");
    config.schedule = game.require("maps/Grundorf/TTData/76.ttl");
    if (match_trip) config.time=Schedule::load(config.schedule).stops.at(0).departure;
    vehicle::Bus bus(config);
    const auto& program=bus.program();
    const bool wayfarer=program.blocks.contains("macro:wayfarer_frame");
    const bool a90=program.blocks.contains("macro:almex_frame") &&
                   config.bus.parent_path().filename().string().starts_with("[SP]");
    if (wayfarer || a90) {
        const auto* diagnostic=wayfarer ? "Wayfarer 150 ticket handover" : "ALMEX A90 ticket handover";
        check(std::ranges::count_if(program.notes,[&](const std::string& n) {
            return n.find(diagnostic)!=n.npos;
        })==1,"missing or duplicate ticket handover diagnostic");
    }
    Desk desk(game, "Money/DM/DM.cfg", config.tickets);
    const auto& money = desk.currency();
    check(money.name=="DM" && money.decimals==2 && money.coins.size()==6 && money.bills.size()==2,"DM wallet");
    for (const auto* list : {&money.coins,&money.bills})
        for (const auto& piece : *list) check(std::filesystem::is_regular_file(piece.mesh),"cash mesh");
    check(desk.tickets().size()==5 && desk.tickets()[0].price==270,"Berlin 1 fare table");
    const auto& script = *bus.host().tickets;
    for (std::size_t i=0; i<desk.tickets().size(); ++i) {
        const auto& fare = desk.tickets()[i];
        check(fare.display==to_utf8(script.at(i).display_name) &&
              fare.price==std::lround(100*script.at(i).value),"script and native fare mismatch");
    }
    std::map<std::string,int> sounds;
    int coins = 0;
    bus.set_event_sink([&](std::string_view kind, std::string_view name) {
        if (kind=="sound") ++sounds[std::string(name)];
        if (kind=="change") ++coins;
        desk.event(kind,name);
    });
    bool raw_change = false;
    const bool has_coin=bus.program().blocks.contains("trigger:cashdesk_changer_0_05");
    int total = 0;
    std::set<std::size_t> fares;
    for (unsigned i=0; i<customers; ++i) {
        desk.automatic(false);
        if (desk.admit(bus,i)) continue;
        const auto* sale = desk.sale();
        check(sale && sale->paid>=sale->price,"missing tender");
        const auto ticket = sale->ticket;
        fares.insert(ticket);
        total += sale->price;
        if (has_coin && !raw_change && sale->due()>=5) {
            const auto before = sale->due();
            check(bus.trigger("cashdesk_changer_0_05") && bus.trigger("cashdesk_changer_0_05_off"),
                  "raw cashdesk switch");
            check(desk.sale()->due()==before-5,"GiveChangeCoin callback");
            raw_change = true;
        }
        if (i%2 == 0) {
            check(desk.issue(bus,ticket),"printer issue");
            if (printer) check(desk.sale() && !desk.sale()->issued,"instant print");
            if (wayfarer || a90) {
                bus.step(.48f,{});
                check(std::abs(bus.machine().locals.at("ticketprinter_ticket_pos")-.48f)<.001f &&
                      bus.machine().locals.at("giventicket")==-1,"single clock controls the paper feed");
            }
            if (desk.sale()) check(desk.complete(bus),"change assist");
        } else desk.automatic(true);
        for (int tick=0; tick<150 && desk.sale(); ++tick) {
            bus.step(.02f,{});
            desk.update(.02f,bus);
            const auto* live = desk.sale();
            check(!live || live->due()==0,"outstanding change after completion");
        }
        check(!desk.sale() && desk.admit(bus,i),"sale did not settle");
        check(bus.machine().locals.at("giventicket")==-1,"uncollected ticket");
        bus.step(.1f,{});
    }
    const auto& s = desk.stats();
    check(s.sold+s.stamped+s.passes==customers && s.sold && s.stamped && s.passes,"customer accounting");
    check(!s.mistakes && s.revenue==total && (has_coin ? raw_change && coins>0 :
          sounds["ev_ticketsale_givechange"]>0),"till accounting");
    const auto panel=bus.terminal();
    const auto* event=panel.efad?"ev_efad_printer":panel.atron?"ev_atron_printer":"ev_printer_printing";
    if (printer) check(static_cast<std::uint64_t>(sounds[event])==s.sold,"printer events");
    check(static_cast<std::uint64_t>(sounds["ev_stamper"])==s.stamped,"validator events");
    std::cout << bus.spec().model << " customers=" << customers << " sold=" << s.sold
              << " stamped=" << s.stamped << " passes=" << s.passes << " fares=" << fares.size()
              << " coins=" << coins << " revenue=" << desk.format(s.revenue) << '\n';
}
}

int main(int argc,char** argv) try {
    if (argc!=2) throw std::runtime_error("expected an OMSI installation directory");
    const Content game(argv[1]);
    sales_modes(game);
    transact(game,"Vehicles/MAN_SD202/MAN_D92.bus",true,192);
    transact(game,"Vehicles/MAN_SD200/MAN_SD77.bus",false,64);
    transact(game,"Vehicles/MAN_NL_NG/MAN_GN92_main.bus",true,64);
    const auto* hh="Vehicles/HH109_Stadtbus_HHA/HHStadtbus_HHA.bus";
    if (!game.find(hh).empty()) transact(game,hh,true,64);
    const auto* atron="Vehicles/HH109_Stadtbus_VHHPVG/HHStadtbus_PVG.bus";
    if (!game.find(atron).empty()) transact(game,atron,true,64,true);
    for (auto* file:{"Vehicles/BRT_C2-Solo/C2_2T.bus","Vehicles/MS_G3Pack/G2-B5LH-LWB.bus",
                     "Vehicles/MS_G3Pack_LDN/G2-B5LH_DD.bus",
                     "Vehicles/YC_Masterdeck/YCV_Streetdeck.bus",
                     "Vehicles/MAN_DL05/MAN_DL05.bus",
                     "Vehicles/CW_IVECOBUS_LOWENTRY_FAMILY/0_00_0_busId4.bus",
                     "Vehicles/[SP] Studio Polygon 400MMC/E400MMC_ADL_10.3m_Voith.bus",
                     "Vehicles/[SP] Studio Polygon 400MMC/E400MMC_ADL_10.3m_Voith_London.bus",
                     "Vehicles/[SP] Studio Polygon 400MMC/E400MMC_ADL_11.5m_LHD_Voith_DualDoor.bus",
                     "Vehicles/[SP] Studio Polygon Lite/EuropeanLite_11.5m_C.bus",
                     "Vehicles/[SP] Studio Polygon Lite/LondonLite_10.2m_C.bus",
                     "Vehicles/Urbino IV E-Solaris/FL_Urbino_18_Electric_A.bus"})
        if (!game.find(file).empty()) transact(game,file,true,64);
    return 0;
} catch (const std::exception& e) {
    std::cerr<<"Installed ticketing test failed: "<<e.what()<<'\n';
    return 1;
}
