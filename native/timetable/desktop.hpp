#pragma once
#include "view.hpp"

namespace openbus::timetable {
struct DesktopOptions {
    ViewOptions view;
    int width=1280,height=800;
    unsigned frames{};
    bool hidden{};
    fs::path capture;
};
int desktop(const Content&,Project,const DesktopOptions&);
}
