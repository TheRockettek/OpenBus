#pragma once

#include "assets/assets.hpp"
#include "render/frame.hpp"
#include <set>

namespace openbus::app {
std::shared_ptr<Image> text_image(assets::Library&,const assets::TextTexture&,const Text&);

class Displays {
    struct Slot {
        Text value;
        std::shared_ptr<const Image> image;
        std::uint64_t generation{};
    };
    std::map<std::filesystem::path,Slot> slots;
    std::set<std::pair<std::filesystem::path,int>> invalid_sizes;
    struct Resolved {
        std::filesystem::path path;
        std::uint64_t generation{};
    };
    using Textures = std::unordered_map<Text,Resolved>;
    std::unordered_map<std::filesystem::path,Textures> textures;
    std::map<std::filesystem::path,bool> legacy_hanover_layouts;
    std::filesystem::path hanover_texture(render::Frame&,const std::filesystem::path& base,
                                          const std::filesystem::path& source);
    const std::filesystem::path& texture(const std::filesystem::path&, const Text&);
    std::uint64_t frame{};
    assets::Library& assets;
public:
    explicit Displays(assets::Library& lib):assets(lib){}
    void next_frame();
    void apply(render::Frame&,render::Draw&,const assets::ModelInfo&,const std::string& id,
               const std::unordered_map<std::string,Text>& strings,
               std::span<const std::shared_ptr<const Image>> scripts={});
};

} // namespace openbus::app
