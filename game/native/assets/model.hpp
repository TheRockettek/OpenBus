#pragma once

#include "detail.hpp"

namespace openbus::assets::detail {

struct Animation {
    std::string variable;
    Mat4 origin;
    bool mesh_origin = false, translation = false;
    float factor = 0, offset = 0, delay = 0, maxspeed = 0;
    std::size_t slot = 0;
};

struct MaterialRule {
    std::string target;
    int occurrence = 0;
    std::string selector;
    int state = 0;
    bool scenery_night = false;
    int alpha = -1;
    bool empty_transmap = false;
    std::string opacity, light, u_offset, v_offset;
    std::vector<std::pair<std::filesystem::path,std::string>> extra_lights;
    MaterialBinding binding;
    std::optional<std::array<float, 14>> colors;
    std::size_t index = std::numeric_limits<std::size_t>::max();
};

struct Part {
    fs::path folder, filename;
    std::vector<fs::path> missing_textures;
    int lod = -1;
    bool excluded = false;
    int view = 0;
    std::string visible;
    int visible_value = 0;
    std::string event;
    std::optional<std::size_t> parent;
    std::vector<Animation> animations;
    std::vector<MaterialRule> rules;
    std::unordered_map<std::string, int> bones;
    std::unordered_map<int, std::shared_ptr<const Mesh>> poses;
    bool attempted = false;
    Geometry geometry;

    // These channels change the selected geometry or material. Pose-only
    // channels are sampled independently even when the layout is unchanged.
    template<class F> void each_layout_input(F visit) const {
        visit(visible);
        for (const auto& rule : rules) {
            visit(rule.selector);
            visit(rule.opacity);
            visit(rule.light);
            visit(rule.u_offset);
            visit(rule.v_offset);
            for (const auto& extra : rule.extra_lights)
                visit(extra.second);
        }
    }
};

using Human=HumanJoints;

struct ChangeGroup {
    std::string name;
    fs::path owner, folder;
    int mode = 0;
    std::unordered_map<std::string, std::vector<std::string>> slots;
};
struct AttachedLight {
    Light light;
    int lod = -1;
    std::optional<std::size_t> part;
};
constexpr int phase_count = 24, standing_frame = phase_count, seated_frame = phase_count + 1;
std::shared_ptr<const Mesh> pose_mesh(const ModelInfo&, const Human&, const Part&, int frame);

struct ModelData {
    std::shared_ptr<Cache> cache;
    ModelInfo info;
    Human human;
    std::vector<ChangeGroup> changes;
    std::vector<Livery> liveries;
    std::once_flag catalogued, scenery_bounded;
    std::optional<Bounds> scenery_bound;
    std::vector<AttachedLight> attachments;
    std::array<int, 4> light_counts{};
    std::vector<Part> parts;
    std::size_t slots = 0;
    std::size_t failed = 0;
    std::mutex mutex;
    // Scratch storage is reused under mutex and never escapes the sample.
    enum class PartUse : std::uint8_t { Hidden, Ancestor, Visible };
    std::vector<PartUse> part_use;
    std::vector<Mat4> part_transforms;
    std::vector<Instance> sample(const Numbers& vars, float screen_ratio, View view,
                                 std::vector<float>* history = nullptr, float dt = 0, int frame = -1,
                                 std::vector<std::size_t>* sources = nullptr,
                                 std::vector<Mat4>* transforms_only = nullptr,
                                 bool route_marker = false);
    void prepare(Part& part);
    std::vector<Light> lights(const Numbers& vars, float ratio, View view);
};

} // namespace openbus::assets::detail
