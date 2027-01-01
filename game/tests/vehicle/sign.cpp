#include "assets/assets.hpp"
#include "vehicle/vehicle.hpp"

#include <iostream>
#include <stdexcept>

namespace {
using namespace openbus;
std::size_t count(const Image& image, std::size_t channel) {
    std::size_t value = 0;
    for (auto i = channel; i < image.rgba.size(); i += 4)
        if (image.rgba[i]) ++value;
    return value;
}

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
}

int main(int argc, char** argv) try {
    if (argc != 2) throw std::runtime_error("expected an OMSI installation directory");
    Content game(argv[1]);
    assets::Library library(game);
    vehicle::Config config;
    config.bus = game.require("Vehicles/MAN_NL_NG/MAN_EN92_main.bus");
    config.depot = game.require(config.bus.parent_path(), "Grundorf.hof");
    config.schedule = game.require("maps/Grundorf/TTData/76.ttl");
    config.fonts = game.require("Fonts");
    config.tickets = game.require("TicketPacks/Berlin_1/Berlin_1.otp");
    const auto model = library.model(config.bus);
    config.script_textures = model->info().script_textures;
    config.glyph = [&](std::string_view font, char16_t ch) -> std::optional<vehicle::ScriptGlyph> {
        const auto g = library.glyph(font, ch);
        if (!g) return {};
        return vehicle::ScriptGlyph{g->atlas, g->x, g->y, g->width, g->height, g->advance};
    };
    vehicle::Bus bus(config);
    bus.step(8, {});
    const auto* base = bus.script_texture(0);
    const auto* panel = bus.script_texture(1);
    check(base && panel && base->width == 128 && panel->width == 1024, "missing EN92 script textures");
    const auto revision = bus.texture_revision(1);
    const auto lit = count(*panel, 3);
    const auto red = count(*base, 0);
    std::cout << "EN92 line " << bus.state().line << " to " << bus.state().destination
              << ", source=" << red << ", panel=" << lit << ", revision=" << revision << '\n';
    for (const auto& [name, n] : bus.machine().unhandled)
        std::cerr << "unhandled callback " << name << " count=" << n << '\n';
    for (const auto& warning : library.warnings()) std::cerr << warning << '\n';
    check(bus.machine().unhandled.empty(), "unhandled EN92 script callbacks");
    check(red > 40 && red < 4096, "unlit source or missing glyphs");
    check(lit >= red * 10 && lit < panel->rgba.size()/4, "unlit or saturated panel");
    check(bus.set_sign("76", 107), "second terminus");
    bus.step(8, {});
    std::cout << "EN92 line " << bus.state().line << " to " << bus.state().destination
              << ", source=" << count(*base, 0) << ", panel=" << count(*panel, 3)
              << ", revision=" << bus.texture_revision(1) << '\n';
    check(bus.texture_revision(1) > revision && count(*panel, 3) != lit, "stale destination panel");
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Sign test failed: " << e.what() << '\n';
    return 1;
}
