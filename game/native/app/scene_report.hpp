#pragma once

#include "render/frame.hpp"
#include "audio/audio.hpp"

#include <concepts>
#include <string>

namespace openbus::app {
class Session;
class Presentation;

enum class TableId {
    Layers, Summary, Textures, Geometry, Objects, Tiles, Paths, Stops,
    Vehicles, Services, People, Scripts, Audio, Issues, Labels, Wheels, Count
};
struct TableInfo {std::string_view key,name;};
inline constexpr std::array<TableInfo,static_cast<std::size_t>(TableId::Count)> tables{{
    {"layers","Scene layers"}, {"summary","Frame totals"}, {"textures","Textures"},
    {"geometry","Draws"}, {"objects","Scenery"}, {"tiles","Loaded tiles"},
    {"paths","Paths"}, {"stops","Stations"}, {"vehicles","Road traffic"},
    {"services","Timetables"}, {"people","People"}, {"scripts","Script state"},
    {"audio","Sound"}, {"issues","Diagnostics"}, {"labels","Map text"},
    {"wheels","Wheel contact"}
}};

class Cell {
    std::string text;
    bool literal=false;
public:
    Cell(const char* s):text(s) {}
    Cell(std::string value):text(std::move(value)) {}
    Cell(std::string_view value):text(value) {}
    Cell(bool value):text(value?"true":"false"),literal(true) {}
    template<std::integral T> Cell(T value):text(std::to_string(value)),literal(true) {}
    Cell(double value);
    std::string_view display() const {return text;}
    void json(std::ostream&) const;
};

struct SceneTable {
    std::vector<std::string_view> columns;
    std::vector<std::vector<Cell>> rows;
    std::size_t omitted=0;
    void add(std::vector<Cell>);
    void write(std::ostream&) const;
};

SceneTable inspect_table(TableId,const Session&,const Presentation&,const render::Frame&,
                         const audio::Stats* sound=nullptr);
void write_scene_report(const Session&,const Presentation&,const render::Frame&,const audio::Stats* sound=nullptr);
} // namespace openbus::app
