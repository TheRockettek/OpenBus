#pragma once

#include "vehicle.hpp"

namespace openbus::vehicle::detail {

// A per-instance CPU target for the program/callbacklist_scripttex ABI.
class ScriptTextures {
    using Color = std::array<std::uint8_t, 4>;
    struct Canvas {
        Image pixels;
        Color color{};
        std::uint64_t revision = 1;
        bool locked = false, changed = false;
    };

    std::vector<Canvas> canvases;
    GlyphQuery glyph;
    ImageQuery source;
    std::unordered_map<int, std::string> fonts;
    std::size_t budget = 0;

    void rectangle(Canvas&, int x0, int y0, int x1, int y1);
    int text(Canvas* target, int x, int y, int font, int mode, int spacing, const Text& string);
    void load(Canvas&, const Text& name);

public:
    explicit ScriptTextures(const Config&);
    void bind(const VehicleHost& host);
    void begin_frame();
    bool handle(std::string_view, Machine&);
    const Image* image(std::size_t index) const;
    std::uint64_t revision(std::size_t index) const;
};

} // namespace openbus::vehicle::detail
