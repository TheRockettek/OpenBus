#pragma once

#include "workspace.hpp"
#include "render/frame.hpp"

namespace openbus::editor {

// A single-item inspection stage. All model data are immutable and authored
// transforms are retained relative to the centre of this temporary camera.
class Preview {
    render::Frame frame_;
    fs::path source_;
    Point3 size_{};
    float span_=1;
    bool night_{};
    void reset();
    void load(Workspace&,const fs::path&);
public:
    std::string title,description,dimensions,kind;
    bool allowed=false, prop=false;
    float yaw=153,pitch=18,zoom=1;
    render::Frame& frame(Workspace&,const fs::path&,bool night,int width,int height,float left);
};
} // namespace openbus::editor
