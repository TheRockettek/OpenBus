#pragma once

#include "frame.hpp"
#include "sampling.hpp"

#include <chrono>
#include <unordered_map>

namespace openbus::render {

// Packets borrow draws from the immutable Frame and index ranges from the
// mesh or the planner's per-view storage until the next prepare or reset.
struct Packet {
    const Draw* draw;
    const Primitive* part;
    float distance;
    OPENBUS_TRACE_LEAF const Material& material() const {return draw->material(part->material);}
    OPENBUS_TRACE_LEAF const MaterialBinding& layers() const;
    OPENBUS_TRACE_LEAF SamplerKey sampler() const {return sampler_key(layers());}
    bool night_enabled(const Environment&) const;
    // TMaterialMan.LoadMaterial treats noZwrite independently of alpha
    // for authored meshes. Generated overlays use non-writing transparency.
    OPENBUS_TRACE_LEAF bool depth_write(bool blend) const {
        return layers().depth_write && (!blend || draw->model_origin.has_value());
    }
};

struct ViewPlan {
    // Execute in passes order. A range belongs to exactly one packet list.
    // In particular all terrain paint must finish before any road or vehicle.
    struct Pass {
        RenderStage stage;
        bool blend;
        std::size_t first, count;
    };
    std::vector<Packet> opaque, transparent;
    std::vector<Pass> passes;
    std::span<const Packet> packets(const Pass& pass) const {
        return std::span(pass.blend?transparent:opaque).subspan(pass.first,pass.count);
    }
    std::vector<const Particle*> particles; // sorted per view, back to front
    std::size_t visible{}, culled{}, triangles{};
    bool updated=false;
};

struct Plan {
    ViewPlan main;
    // The i'th entry corresponds to Frame::mirrors[i]. No mirror recursion.
    std::vector<ViewPlan> mirrors;
    std::vector<Packet> casters;
    Stats stats() const;
};

// A planner is local to one consumer. A plan borrows the caller's frame and
// is valid until the next call or reset. Cached bounds do not retain meshes.
class Planner {
    struct Submission {
        Packet packet;
        bool blend;
    };
    struct Group {
        RenderStage stage;
        float order;
        std::size_t first, count;
    };
    struct Scratch {
        std::vector<Submission> submissions;
        std::array<std::vector<Group>, static_cast<std::size_t>(RenderStage::Cab)+1> groups;
        std::vector<Group> sorted_groups;
        std::unordered_map<const Primitive*,std::size_t> batches;
        std::vector<std::pair<std::size_t,std::size_t>> batch_heads;
        std::vector<std::size_t> batch_next;
        std::vector<Packet> grouped;
    };
    struct Worker;
    struct PartBounds {Point3 center,half; float radius;};
    struct Entry {
        std::weak_ptr<const Mesh> owner;
        Bounds local{};
        std::vector<PartBounds> parts;
    };
    struct WorldDraw {
        Bounds sphere;
        // The cache owns this entry and unordered_map rehash preserves its
        // address. It is borrowed only for the current prepare() call.
        const Entry* mesh;
    };
    std::unordered_map<const Mesh*,Entry> cache;
    Plan result;
    std::vector<WorldDraw> world;
    std::shared_ptr<const Frame::StaticPrefix> prepared_prefix;
    bool prefix_mirrors=false, prefix_shadows=false;
    // One vector per view, including serial mirrors that reuse scratch.
    std::vector<std::vector<Primitive>> batches;
    Scratch scratch;
    std::array<std::unique_ptr<Worker>,2> workers;
public:
    Planner();
    ~Planner();
    const Plan& prepare(const Frame&,std::span<const std::uint8_t> mirror_updates={});
    const Plan& prepare(Frame&&)=delete;
    void reset();
private:
    OPENBUS_TRACE_BOUNDARY void prepare_draws(const Frame&,bool prepare_mirrors);
    OPENBUS_TRACE_BOUNDARY void primary_view(const Frame&);
    OPENBUS_TRACE_BOUNDARY void mirror_view(const Frame&,std::size_t,ViewPlan&,Scratch&);
    void view(const Frame&,const Camera&,ViewPlan&,bool secondary,int view_height,Scratch&,
              std::vector<Primitive>&);
    OPENBUS_TRACE_BOUNDARY void order_packets(ViewPlan&,Scratch&,std::vector<Primitive>&);
    void batch_scenery(ViewPlan&,Scratch&);
};

// Mirror timing belongs to a consuming renderer, separate from simulation ticks.
class MirrorScheduler {
    struct Entry {
        std::uint64_t frame{},ns{};
    };
    std::map<std::filesystem::path,Entry> last;
    std::vector<std::uint8_t> updates;
    std::uint64_t frame=0,previous=0;
    double frame_ns=0;
public:
    std::span<const std::uint8_t> select(const Frame&,std::uint64_t now_ns);
    std::span<const std::uint8_t> select(const Frame& f) {
        return select(f,static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count()));
    }
    void reset();
};

// Orthographic, texel-stabilized shadow transform for the reference pass.
// Set zero_to_one for APIs using a [0,1] normalized clip depth.
inline constexpr int shadow_extent=2048;
Mat4 sun_matrix(const Frame&,bool zero_to_one=false,int resolution=shadow_extent);

// Additional CPU diagnostics. Counts indexed resources once by pointer within
// a frame, independently of visibility and backend cache residency.
struct Report {
    std::size_t meshes{},vertices{},indices{},mesh_bytes{},primitives{};
    std::size_t images{},image_bytes{},external_textures{};
    std::size_t shadow_triangles{},mirror_calls{},night_surfaces{};
};
Report inspect(const Frame&,const Plan&);
} // namespace openbus::render
