#pragma once

#include "frame.hpp"
#include "occlusion.hpp"
#include "sampling.hpp"

#include <chrono>
#include <functional>
#include <unordered_map>

namespace openbus::render {

// Packets borrow draws from the immutable Frame and index ranges from the
// mesh or the planner's per-view storage until the next prepare or reset.
struct Packet {
    const Draw* draw;
    const Primitive* part;
    float distance;
    // Colour packets index the first original section in the immutable prefix.
    // Merging contiguous sections keeps that section's material and binding.
    std::uint32_t static_part = UINT32_MAX;
    const std::shared_ptr<const Mesh>* lod_mesh = nullptr;
    float size_fade = 1.f; // per-view projected size coverage
    OPENBUS_TRACE_LEAF const std::shared_ptr<const Mesh>& geometry() const { return lod_mesh ? *lod_mesh : draw->mesh; }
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
    std::size_t visible{}, culled{}, triangles{}, occluded{};
    bool updated=false;
    // Work performed this frame, independent of the resulting packet list.
    struct Planning {
        std::size_t candidates{}, groups{}, partitions{};
        bool reused_visibility{}, reused_order{}, copied_packets{};
    } planning;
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
    enum class Match : std::uint8_t { Unknown, Equal, Different };
    struct Submission {
        Packet packet;
        bool blend;
        Match preceding;
        bool combined;
        std::uint32_t indices; // total original indices in this opaque run
    };
    struct Group {
        float order;
        std::uint32_t count;
        std::size_t first;
    };
    using Groups=std::array<std::vector<Group>, static_cast<std::size_t>(RenderStage::Cab)+1>;
    // Materialized static packets survive a camera hold. A cursor records
    // where a sorted distance group ends, including cuts inside a pass.
    struct OrderedPrefix {
        struct Cursor { std::size_t opaque{}, transparent{}, passes{}; };
        ViewPlan view;
        std::vector<Primitive> ranges;
        std::array<std::vector<Cursor>,std::tuple_size_v<Groups>> ends;
        bool valid{};
        void append(ViewPlan&, Cursor& begin, Cursor end) const;
    };
    struct StaticView {
        std::shared_ptr<const Frame::StaticPrefix> prefix;
        Camera camera;
        float minimum{};
        bool shadows{}, sorted{}, occlusion{};
        Mat4 light;
        std::vector<std::filesystem::path> targets;
        Groups groups;
        std::size_t visible{},culled{},triangles{},submissions{},casters{},occluded{};
    };
    struct Worker;
    struct WorkList {
        std::vector<Submission> submissions;
        Groups groups;
        void append(const WorkList&);
    };
    struct Partition {
        std::unique_ptr<Worker> worker;
        ViewPlan counts;
        WorkList tail;
    };
    struct Scratch : WorkList {
        StaticView saved;
        std::shared_ptr<const Frame::StaticPrefix> lod_prefix;
        std::vector<std::uint8_t> lod_history;
        std::vector<Primitive> lod_ranges;
        int lod_quality{};
        struct Selection {
            std::shared_ptr<const Frame::StaticPrefix> prefix;
            Camera camera;
            std::vector<std::size_t> draws;
        } boundary, candidates;
        std::vector<std::size_t> survivors;
        OrderedPrefix ordered;
        Occlusion::Mask mask;
        std::array<std::unique_ptr<Partition>,3> partitions;
        // Cost of each source interval in the last busy view. This is a
        // scheduling hint only. Every current draw is still collected once.
        std::vector<std::size_t> costs;
        std::vector<Group> sorted_groups;
        std::unordered_map<const Primitive*,std::size_t> batches;
        std::vector<std::pair<std::size_t,std::size_t>> batch_heads;
        std::vector<std::size_t> batch_next;
        std::vector<Packet> grouped;
    };
    struct PartBounds {Point3 center,half; float radius;};
    struct MaterialUse {
        Match preceding;
        bool blend,generated;
    };
    struct Entry {
        std::weak_ptr<const Mesh> owner;
        Bounds local{};
        std::vector<PartBounds> parts;
        // Cache one immutable set of material classifications per mesh.
        // Dynamic overrides never contribute to this cache.
        std::weak_ptr<const Draw::Materials> frozen;
        std::vector<MaterialUse> uses;
        bool original=false;
        std::unique_ptr<const Occlusion::Walls> walls{};
        void append_materials(const Draw&,std::vector<MaterialUse>&);
    };
    struct WorldDraw {
        Bounds sphere;
        // The cache owns this entry and unordered_map rehash preserves its
        // address. It is borrowed only for the current prepare() call.
        Entry* mesh;
        std::uint32_t materials;
        // Reject distant and out-of-view objects without fetching the
        // much larger draw and its material vectors from the frame.
        bool size_culling, casts_shadow;
    };
    std::unordered_map<const Mesh*,Entry> cache;
    unsigned sweeps{};
    Plan result;
    std::vector<WorldDraw> world;
    // Contiguous leaves preserve authored order across partitions.
    static constexpr std::size_t leaf_size = 16;
    std::vector<Bounds> leaves, branches;
    // Shared by all views of the static draw prefix. Per-view visibility
    // and mirror targets still determine which parts can appear or join.
    std::vector<MaterialUse> materials;
    std::shared_ptr<const Frame::StaticPrefix> prepared_prefix;
    std::unique_ptr<Occlusion> occlusion;
    bool prefix_mirrors=false, prefix_shadows=false;
    // A skipped view retains its own unmodified static submissions.
    std::vector<std::vector<Primitive>> batches;
    Scratch scratch;
    std::vector<Scratch> mirror_scratch;
    std::array<std::unique_ptr<Worker>,2> workers;
    std::unique_ptr<Worker> shadow_worker;
    struct ShadowRange {
        std::shared_ptr<const Frame::StaticPrefix> prefix;
        Point3 anchor{};
        std::vector<std::size_t> candidates;
    } shadow_range;
public:
    Planner();
    ~Planner();
    const Plan& prepare(const Frame&,std::span<const std::uint8_t> mirror_updates={});
    const Plan& prepare(Frame&&)=delete;
    // Split preparation deliberately ignores images and UI. Validate the
    // final generated image table before using the plan for submission.
    // Each callback publishes a complete, immutable range and may run on
    // a different worker. The mirror range includes skipped views. Bounds
    // are stable by then. Read all other data only after preparation ends.
    using ShadowReady = std::function<void(std::span<const Packet>)>;
    using MirrorsReady = std::function<void(std::span<const ViewPlan>)>;
    const Plan& prepare_world(const Frame&,std::span<const std::uint8_t> mirror_updates,
                              const ShadowReady& = {},const MirrorsReady& = {});
    const Plan& prepare_world(Frame&&,std::span<const std::uint8_t>,const ShadowReady& = {},
                              const MirrorsReady& = {})=delete;
    static void validate_images(const Frame&);
    // Bounds in frame draw order, valid until the next preparation or reset.
    Bounds draw_bounds(std::size_t index) const {return world.at(index).sphere;}
    void reset();
private:
    OPENBUS_TRACE_BOUNDARY void prepare_draws(const Frame&,bool prepare_mirrors);
    OPENBUS_TRACE_BOUNDARY void primary_view(const Frame&, const ShadowReady*);
    OPENBUS_TRACE_BOUNDARY void shadow_view(const Frame&, const ShadowReady&);
    OPENBUS_TRACE_LEAF void append_caster(const Packet&, const PartBounds&, const Mat4&);
    OPENBUS_TRACE_BOUNDARY void mirror_view(const Frame&,std::size_t,ViewPlan&,Scratch&);
    void view(const Frame&,const Camera&,ViewPlan&,bool secondary,int view_height,Scratch&,
              std::vector<Primitive>&, const ShadowReady* = nullptr);
    OPENBUS_TRACE_BOUNDARY void order_packets(ViewPlan&,Scratch&,std::vector<Primitive>&,bool reuse);
    OPENBUS_TRACE_BOUNDARY void select_lods(const Frame&,const Camera&,ViewPlan&,bool secondary,int view_height,Scratch&);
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
    int lod_quality=0;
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
