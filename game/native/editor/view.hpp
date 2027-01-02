#pragma once

#include "controller.hpp"
#include "app/displays.hpp"

namespace openbus::editor {
struct Pixel { float x{}, y{}; };
struct TilePick {
    TileId id;
    Centre focus;
    float height;
    bool vacant;
};
struct Pick {
    Site site;
    fs::path file;
    Point3 position;
};

// Renderer-neutral view state. Input is in drawable pixels. An arbitrary
// backend can consume the returned Frame until the next call to frame().
class View {
    struct Target {
        Pick pick;
        std::size_t draw{};
        Mat4 transform;
        render::Bounds sphere;
    };
    Controller& ctl;
    app::Displays displays;
    render::Frame frame_;
    std::shared_ptr<const Mesh> ground_;
    struct TileSurface {
        TileId id;
        Point3 origin;
        float width;
        std::optional<std::size_t> index;
        std::shared_ptr<const Mesh> mesh;
    };
    std::vector<TileSurface> neighbours_;
    std::vector<Target> targets_;
    std::vector<world::Path> lanes_;
    std::vector<world::Spline> segments_;
    std::optional<TileId> tile_;
    std::size_t revision_{}, scene_draws_{};
    bool night_{};
    std::vector<render::LocalLight> lamps_;
    std::vector<std::string> warnings_;
    std::map<fs::path,std::shared_ptr<const Mesh>> substitutes_;
    std::optional<WorldPatch> patch_;
    void projected_grid(const Projection&);
    void rebuild();
    void site(world::Tile&, const world::Instance&, Point3 origin, bool editable);
    Point3 ray(Pixel) const;
    void line(Point3 a, Point3 b, render::Color, float width);
public:
    float distance = 125, pitch = 51, heading = -28;
    bool grid = false;
    std::optional<Point3> preview_offset;
    explicit View(Controller& state) : ctl(state), displays(state.workspace.assets) {}
    render::Frame& frame(int width, int height, bool helpers=true);
    std::optional<Pixel> project(Point3 point) const;
    std::optional<Point3> terrain(Pixel pixel) const;
    std::optional<TilePick> tile_at(Pixel pixel) const;
    std::optional<Pick> pick(Pixel pixel);
    void lane_overlay();
    const auto& segments() const {return segments_;}
    std::optional<Point3> plane(Pixel,float height) const;
    void handles(const world::Spline* preview);
    void circle(Centre point, float radius, render::Color color);
    void ghost(const fs::path& relative, Point3 position, float yaw);
    void pan(float right, float forward);
    void neighbour(int x, int z);
    const auto& warnings() const { return warnings_; }
    std::size_t targets() const { return targets_.size(); }
};
} // namespace openbus::editor
