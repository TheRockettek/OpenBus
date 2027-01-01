#include "depot.hpp"

#include <bit>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace openbus;

namespace {
int assertions = 0;
void require(bool condition, std::string_view context) {
    ++assertions;
    if (!condition) throw std::runtime_error(std::string(context));
}
Machine eval(std::string_view input) {
    Machine machine;
    machine.run(Program::expression(input), "init");
    return machine;
}
void number(std::string_view source, double expected) {
    const float actual = eval(source).stack[0];
    require(std::abs(actual - expected) < 1e-5, source);
}
void text(std::string_view source, std::string_view expected) {
    require(to_utf8(eval(source).strings[0]) == expected, source);
}
template<class Test>
void rejects(Test test, std::string_view reason) {
    try { test(); }
    catch (const std::exception& e) {
        require(std::string_view(e.what()).find(reason) != std::string_view::npos, e.what());
        return;
    }
    throw std::runtime_error("expected failure containing " + std::string(reason));
}

void operations() {
    number("7 d +", 14); number("10 3 -", 7); number("10 2 /", 5);
    number("10 0 /", 0); number("-7 2 %", -1); number("7 0 %", 0);
    number("3 5 *", 15); number("pi 2 / sin", 1);
    number("0.5 arcsin sin", .5); number("1 arctan 4 * pi -", 0);
    number("100 random", 3); number("-7 abs", 7);
    number("2 2 =", 1); number("2 3 <", 1); number("2 3 >", 0);
    number("2 2 <=", 1); number("3 2 >=", 1);
    number("1 -5 &&", 1); number("0 0 ||", 0); number("0 !", 1);
    number("-3 /-/", 3); number("3 7 min", 3); number("3 7 max", 7);
    number("1 exp", std::exp(1.0)); number("-4 sqr sqrt", 4);
    number("-4 sgn", -1); number("0 sgn", 0); number("-1.9 trunc", -1);

    text("17.9 $IntToStr", "17"); text("3 \"04\" $IntToStrEnh", "0003");
    text("123 \"02\" $IntToStrEnh", "1#"); text("42 \"x\" $IntToStrEnh", "ERROR");
    text("\"don't\" \" stop\" $+", "don't stop"); text("\"ab\" 5 $*", "ababa");
    text("\"X\" 1000 $*", "ERROR"); text("\"\" 5 $*", "");
    number("\"-5.75\" $StrToFloat", -5.75); number("\"bad\" $StrToFloat", 0);
    number("\"Aä🚌\" $length", 4); text("\"abcd\" 2 $cutBegin", "cd");
    text("\"abcd\" 2 $cutEnd", "ab"); text("\"abcd\" 2 $SetLengthR", "cd");
    text("\"abcd\" 2 $SetLengthL", "ab"); text("\"abcd\" 2 $SetLengthC", "bc");
    text("\"A\" 4 $SetLengthC", " A  "); text("\"A\" 3 $SetLengthR", "  A");
    text("\"A\" 3 $SetLengthL", "A  "); text("\"  A B  \" $RemoveSpaces", "A B");
    number("\"z\" $d $=", 1); number("\"a\" \"b\" $<", 1);
    number("\"b\" \"a\" $>", 1); number("\"a\" \"a\" $<=", 1);
    number("\"a\" \"b\" $>=", 0);
    require(eval("\"test\" $msg %stackdump%").event_count == 2, "script events");
    require(eval("11 22 $IntToStr").stack[0] == 11, "number pop");
    require(eval("11 22 \"A\" 3 $SetLengthL").stack[0] == 3, "length adjustment keeps number");
    require(eval("\"A\" \"B\" \"C\" $<").strings[0] == u"A", "comparison pops two strings");
    require(eval("0 1 2 3 4 5 6 7 8 sp0").stack == std::array<float,8>{7,6,5,4,3,2,1,1}, "stack tail");
    number("4 s0 3 * l0 +", 16); number("4 5 sp9 l9 +", 9);
    number("2 {if} 1 + {else} 13 {endif}", 3);
    number("0 {if} 2 {else} 0 {if} 42 {else} 7 {endif} {endif}", 7);
    number("4 (S.L.counter) (L.L.COUNTER) +", 8);
    text("\"München\" (S.$.station) (L.$.STATION) $+", "MünchenMünchen");
}

void execution() {
    Program p;
    p.add_constants("[const]\nrate\n3\n[newcurve]\nf\n[pnt]\n1\n10\n[pnt]\n3\n30\n", "values");
    p.add_script(R"(text outside the executable blocks
{init}
  2 (F.L.f) (S.L.output) ' comment with {end}
{end}
{frame}
  (L.L.output) (M.L.add) (S.L.output) (T.L.pulse)
{end}
{macro:add}
  (C.L.RATE) (L.S.timegap) * +
{end}
{trigger:reset} 0 (S.L.output) {end}
{frame_ai} (M.V.handled) (M.V.unhandled) {end})", "input");
    Machine vm;
    vm.system["timegap"] = .5;
    vm.run(p, "init");
    require(vm.locals.at("output") == 20, "curve interpolation");
    require(interpolate(p.curves.at("f"), 0) == 10 && interpolate(p.curves.at("f"), 5) == 30, "curve ends");
    vm.run(p, "frame");
    require(vm.locals.at("output") == 21.5 && vm.event_count == 1, "frame, macro and sound request");
    vm.run(p, "trigger:RESET");
    require(vm.locals.at("output") == 0, "trigger");
    vm.callback = [](auto name, Machine& m) { if (name != "handled") return false; m.push(8); return true; };
    vm.run(p, "frame_ai");
    require(vm.stack[0] == 8 && vm.unhandled.at("unhandled") == 1, "host callbacks");
    const auto rnd = vm.vehicle_random(u"3899", 301);
    require(rnd >= 0 && rnd < 1 && rnd == vm.vehicle_random(u"3899", 301), "vehicle-specific random");
    require(Program::expression("0 {endif}").notes.size() == 1, "unlinked end tag");
    rejects([&] { vm.run(p, "frame", 1); }, "instruction budget");
    rejects([&] { vm.run(p, "no_such_method"); }, "missing block");
    rejects([] { eval("1 {if} 2"); }, "missing {endif}");
    rejects([] { eval("1 {else}"); }, "unmatched {else}");
    rejects([] { eval("\"bad"); }, "unterminated string");
    rejects([] { eval("1 bad_symbol"); }, "expected a number");
    rejects([] { eval("(C.L.unknown)"); }, "unknown constant");
    rejects([] { eval("\"abc\" 999999 $SetLengthL"); }, "string width");
    rejects([] {
        Program recur;
        recur.add_script("{macro:loop} (M.L.loop) {end}", "loop");
        Machine{}.run(recur, "macro:loop");
    }, "recursion limit");
}

void paired_operands() {
    // Compare the linked interpreter with two independent stack operations.
    // Compare all bits so opposite zero signs and discarded stack entries show up.
    const auto bits = [](const Machine& vm) {
        return std::bit_cast<std::array<std::uint32_t,8>>(vm.stack);
    };
    for (const auto rhs : {2.5f, -0.f})
        for (const std::string source : {std::to_string(rhs), std::string("(L.L.rhs)"),
                                        std::string("(L.S.rhs)"), std::string("l9"),
                                        std::string("(C.L.rhs)")})
            for (const auto token : {"+","-","*","/","%","=","<",">","<=",">=","&&","||","min","max"}) {
                Program program;
                program.add_script("{init}\n" + source + "\n" + token + "\n{end}", "operands");
                program.constants["rhs"] = rhs;
                Machine vm;
                vm.locals["rhs"] = vm.system["rhs"] = vm.cache[9] = rhs;
                vm.stack = {rhs == 0 ? 0.f : -21.f, 6, 5, 4, 3, 2, 1, 99};
                Machine reference = vm, limited = vm;
                reference.push(rhs);
                rejects([&] { limited.run(program,"init",1); }, "operands:3 {init}: instruction budget");
                require(limited.executed == 1 && bits(limited) == bits(reference), "stopped after operand push");
                reference.operate(program.blocks.at("init").instructions.at(1).op);
                vm.run(program,"init",2);
                require(vm.executed == 2 && bits(vm) == bits(reference), "paired operand and operation");
            }
    const auto branch = Program::expression("0 {if} 88 {else} 7 {endif} +");
    Machine vm;
    vm.run(branch,"init",4);
    require(vm.stack[0] == 7 && vm.executed == 4, "paired operand uses linked successor");
}

void indexed_locals() {
    Machine vm;
    vm.locals.enable_index();
    auto code=Program::expression("(L.L.a) 2 + (S.L.a) (L.L.b) + (S.L.c)");
    for(auto& op:code.blocks.at("init").instructions)
        if(op.kind==Instruction::Kind::Store || op.kind==Instruction::Kind::Load)
            op.index=17; // Colliding slot hints must still compare complete names.
    vm.locals["b"]=5;
    vm.run(code,"init");
    require(vm.locals.at("a")==2 && vm.locals.at("c")==7,"colliding indexed stores");
    const auto add=Program::expression("(L.L.c) 1 + (S.L.c)");
    vm.run(add,"init");
    auto copy=vm;
    vm.locals.reserve(10000);
    vm.locals.at("c")=12;
    vm.run(add,"init");
    copy.run(add,"init");
    require(vm.locals.at("c")==13 && copy.locals.at("c")==9,"rehash and copied VM have independent nodes");
    Machine moved=std::move(copy);
    moved.run(add,"init");
    require(moved.locals.at("c")==10,"moved VM still owns its variables");
    vm.callback=[](auto name, Machine& machine) {
        if(name!="reset") return false;
        machine.locals.erase("c");
        machine.locals["replacement"]=99;
        return true;
    };
    vm.run(Program::expression("(L.L.c) (M.V.Reset) (L.L.c)"),"init");
    require(vm.stack[0]==0 && vm.stack[1]==13 && vm.locals.at("replacement")==99,
            "callback erasure and implicit zero insertion");
    vm.locals.clear();
    vm.run(add,"init");
    require(vm.locals.size()==1 && vm.locals.at("c")==1,"cleared VM recreates missing variables");
    vm.locals=Numbers{{"c",17}};
    vm.run(add,"init");
    require(vm.locals.at("c")==18,"replacement local table");
}

void depot() {
    Depot d;
    d.globals = {u"Test"};
    d.termini = {{27, u"Terminus", false, {u"NORTH"}}};
    d.routes = {{5401, u"Main", 27, u"54", {u"First", u"Last"}}};
    d.stops = {{u"First", {u"A"}}, {u"Last", {u"B"}}};
    VehicleHost host;
    host.depot = d;
    host.fonts[u"Font"] = 4;
    host.path_occupants[2] = 5;
    host.delay_seconds = -3;
    Machine vm;
    vm.callback = [&](auto name, Machine& m) { return host.handle(name, m); };
    auto call = [&](auto code) { vm.run(Program::expression(code), "init"); };
    call("5401 (M.V.GetRouteIndex) (M.V.GetRouteTerminusIndex) 0 (M.V.GetTerminusString)");
    require(vm.strings[0] == u"NORTH", "terminus lookup");
    call("0 1 (M.V.GetRouteBusstopIdent) (M.V.GetBusstopIndex) 0 (M.V.GetBusstopString)");
    require(vm.strings[0] == u"B", "stop lookup");
    call("0 (M.V.GetBusstopCount) 27 (M.V.GetTerminusIndex) (M.V.GetTerminusCode) +");
    require(vm.stack[0] == 29, "count and codes");
    call("0 (M.V.GetDepotStringGlobal) (M.V.GetTTDelay)");
    require(vm.strings[0] == u"Test" && vm.stack[0] == -3, "global and delay");
    call("2 (M.V.GetHumanCountOnPathLink) \"Font\" (M.V.GetFontIndex) +");
    require(vm.stack[0] == 9, "occupancy and fonts");
    call("999 (M.V.GetRouteIndex)");
    require(vm.stack[0] == -1 && vm.unhandled.empty(), "absent depot index");
    call("(M.V.GetTTBusstopCount) (M.V.GetTTBusstopIndex) (M.V.GetTTLineString)");
    require(vm.stack[0] == -1 && vm.stack[1] == 0 && vm.strings[0].empty(), "inactive timetable");
    host.schedule = Schedule{u"54", u"Terminus", u"Regular",
                             {{u"First", 0, 40, 60}, {u"Last", 1000, 160, 170}}};
    host.next_stop = 1;
    call("(M.V.GetTTBusstopCount) (M.V.GetTTBusstopIndex) (M.V.GetTTBusstopName)");
    require(vm.stack[0] == 2 && vm.strings[0] == u"Last", "scheduled stop index and name");
    call("(M.V.GetTTTerminusIndex) (M.V.GetTerminusCode) (M.V.GetTTLineString)");
    require(vm.stack[0] == 27 && vm.strings[0] == u"54", "timetable destination and line");
    call("1 (M.V.GetTTBusstopArr) 0 (M.V.GetTTBusstopDep) -");
    require(vm.stack[0] == 100, "scheduled times");
    call("71 (M.V.GetTTBusstopArr) 87 (M.V.GetTTBusstopName)");
    require(vm.stack[0] == 0 && vm.strings[0].empty(), "invalid schedule indexes");
    host.tickets = std::vector<Ticket>{{u"Single ", 1.25f}, {u"Return", 2.0f}};
    call("0 (M.V.GetTicketValue) 1 (M.V.GetTicketName)");
    require(vm.stack[0] == 1.25f && vm.strings[0] == u"Return", "ticket price and display");
    call("12 (M.V.GetTicketValue) 0 (M.V.GetTicketName)");
    require(vm.stack[0] == 0 && vm.strings[0] == u"Single ", "ticket trailing space");
    std::string event;
    vm.event = [&](auto type, auto item) { event = std::string(type) + "=" + std::string(item); };
    call("42 5 (M.V.GiveChangeCoin)");
    require(vm.stack[0] == 42 && event == "change=5", "change request consumes coin index");
    call("9 2 7 4 (M.V.GetHeightAbovePoint)");
    require(vm.stack[0] == 1024 && vm.stack[1] == 9, "height sentinel");
    host.height_above_point = [](float x, float y, float z) { return x * 100 + y * 10 + z; };
    call("9 2 7 1 (M.V.GetHeightAbovePoint)");
    require(vm.stack[0] == 217 && vm.stack[1] == 9 && vm.unhandled.empty(), "vehicle coordinates");
    host.fonts.clear();
    host.tickets.reset();
    host.depot.reset();
    call("12 1 0 (M.V.GetBusstopString) 2 (M.V.GetRouteIndex)");
    require(vm.stack[0]==-1 && vm.stack[1]==12 && vm.strings[0].empty(), "absent depot consumes arguments");
    call("2 (M.V.GetTicketValue) 3 (M.V.GetTicketName) \"Never\" (M.V.GetFontIndex)");
    require(vm.stack[0]==-1 && vm.stack[1]==0 && vm.strings[0].empty() && vm.unhandled.empty(),
            "absent fonts and tickets return missing values");
    host.height_above_point = {};
    call("2 7 0 (M.V.GetHeightAbovePoint)");
    require(vm.unhandled.at("getheightabovepoint") == 1, "absent terrain query");
}
} // namespace

int main() {
    try {
        operations();
        execution();
        paired_operands();
        indexed_locals();
        depot();
        std::cout << assertions << " script checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "Check " << assertions << " failed: " << e.what() << '\n';
        return 1;
    }
}
