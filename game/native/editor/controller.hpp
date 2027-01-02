#pragma once

#include "workspace.hpp"

#include <iosfwd>

namespace openbus::editor {
class Controller {
    Site selection() const;
public:
    Workspace& workspace;
    TileId tile;
    Centre focus{};
    std::optional<Site> selected;
    fs::path palette;
    bool night=false,projected=false;
    explicit Controller(Workspace&);
    void spawn(std::size_t entry);
    void centre(TileId, Centre);
    void choose(Site);
    void reconcile();
    void execute(std::string_view command, std::ostream&);
    void batch(std::istream&, std::ostream&);
    void status(std::ostream&) const;
};
struct DesktopOptions {
    fs::path save_path, capture;
    std::string browse,report;
    bool hidden = false, ui = true, lane_editor=false;
    int width = 1366, height = 768, frames = 0;
};
int desktop(Controller&, const DesktopOptions&);
std::string_view commands();
} // namespace openbus::editor
