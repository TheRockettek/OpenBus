#pragma once

#include "assets/assets.hpp"
#include "render/frame.hpp"

namespace openbus::app {
std::shared_ptr<Image> text_image(assets::Library&,const assets::TextTexture&,const Text&);

class Displays {
    struct Slot {
        Text value;
        std::shared_ptr<const Image> image;
        std::uint64_t generation{};
    };
    std::map<std::filesystem::path,Slot> slots;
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
