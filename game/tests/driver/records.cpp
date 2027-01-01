#include "driver/records.hpp"

#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs=std::filesystem;
using namespace openbus;
using namespace openbus::driver;
namespace {
void require(bool pass,const char* what) { if(!pass) throw std::runtime_error(what); }
void invalid(auto operation) {
    try {operation();}
    catch(const std::exception&) {return;}
    throw std::runtime_error("invalid driver record accepted");
}
struct Fixture {
    fs::path dir=fs::temp_directory_path()/("omsi-driver-"+new_id());
    Fixture() {fs::create_directories(dir/"Drivers");}
    ~Fixture() {std::error_code ec;fs::remove_all(dir,ec);}
};
}
int main() try {
    Fixture fixture;
    const auto file=fixture.dir/"Drivers"/"Test.odr";
    {
        std::ofstream out(file,std::ios::binary);
        for(auto c:u"\ufeff[ident]\r\nZöe Example\r\nF\r\n19720229\r\n19920101\r\n"
                   u"[busstops]\r\n5\r\n1\r\n2\r\n[hektom]\r\n78\r\n[crashs]\r\n4\r\n1\r\n0\r\n2\r\n"
                   u"[tickets]\r\n5\r\n23,40\r\n[rating]\r\n11\r\n3\r\n22\r\n7\r\n-1.25e-2\r\n"
                   u"[perbusinfo]\r\nModel A\r\n2\r\n[perbusinfo]\r\nModel A\r\n76\r\n")
            if(c) {out.put(static_cast<char>(c&255));out.put(static_cast<char>(c>>8));}
    }
    Content content(fixture.dir);
    require(profiles(content)==std::vector<fs::path>{"Test.odr"},"profile listing");
    auto p=Original::load(content,"test.odr");
    require(p.name=="Zöe Example" && p.gender=="F" && p.hired.ok() && p.birthday.ok(),"identity");
    require(p.stops==5 && p.late==1 && p.early==2 && p.crashes==4 && p.hit_and_run==1 &&
            p.severe==0 && p.pedestrians==2 && p.cash==23.40 && p.tickets==5,"totals");
    require(p.vehicles.at("Model A")==78 && p.hectometres==78 && p.ticket_points==7 && p.style==-.0125,"rating");
    invalid([&]{Original::load(content,"../Test.odr");});
    invalid([&]{Original::load(content,".odr");});
    std::ofstream(file)<<"[ident]\nBad\nM\n19720230\n19900101\n";
    invalid([&]{Original::load(content,"Test.odr");});

    Book book;
    book.profile="Local \"driver\"";
    Drive d;
    d.id=new_id();
    d.date="1992-06-01";d.map="Test map";d.bus="Bus \\ A";d.currency="DM";d.revenue=250;
    require(valid_id(d.id) && !valid_id("1234"),"local identifier");
    Motion m;
    for(int i=0;i<20;++i) m.step(d,10,-4,.04f,.2f,true);
    require(d.ticks==20 && d.moving==20 && d.automatic==20 && d.peak_kmh==36 &&
            d.braking==1 && d.turns==1 && d.unsafe_doors==1,"motion latches");
    m.step(d,0,0,0,0,false);
    m.step(d,-10,4,-.05f,.4f,false);
    require(d.automatic==20 && d.braking==2 && d.turns==2 && d.unsafe_doors==2,"re-arm and reverse");
    require(classify(-60,false)==Punctuality::OnTime && classify(180,false)==Punctuality::OnTime &&
            classify(-61,false)==Punctuality::Early && classify(181,false)==Punctuality::Late &&
            classify(500,true)==Punctuality::Pass,"punctuality bands");
    require(book.update(d) && !book.update(d),"duplicate");
    ++d.ticks;
    d.metres=1.0/3;
    require(book.update(d) && book.entries.size()==1,"continue");
    Drive other=d;
    other.metres=2;
    invalid([&]{book.update(other);});
    --other.ticks;
    require(!book.update(other),"rewind protects longer result");
    other.bus="B";
    invalid([&]{book.update(other);});
    other.id=new_id();
    other.currency="USD";
    other.revenue=180;
    other.complete=true;
    book.update(other);
    auto t=book.total();
    require(t.completed==1 && t.maps.size()==1 && t.buses.size()==2 && t.cash.at({"DM",2})==250 &&
            t.cash.at({"USD",2})==180,"currency separation");
    auto log=fixture.dir/"log.txt";
    std::ofstream(log)<<book.encode();
    auto read=Book::read(log);
    require(read.entries==book.entries && read.profile==book.profile &&
            read.encode()==book.encode(),"lossless roundtrip");
    std::ofstream(log,std::ios::app)<<"trailer\n";
    invalid([&]{Book::read(log);});
    std::ofstream(log)<<"OMSI_NATIVE_LOGBOOK 1\n\"Name\" 50001\n";
    invalid([&]{Book::read(log);});
    book.entries.push_back(d);
    invalid([&]{book.encode();});
    book.entries.pop_back();
    d.date="1992-02-30";
    invalid([&]{book.update(d);});
    invalid([]{validate_name("Bad\nline");});
    std::cout<<"Driver profile, motion, punctuality, logbook and totals passed\n";
    return 0;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
