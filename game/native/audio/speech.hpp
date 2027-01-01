#pragma once

#include "audio.hpp"

#include <array>
#include <optional>
#include <unordered_map>

namespace openbus::audio::detail {

struct Utterance {
    std::filesystem::path file;
    Point3 position;
    std::uint64_t actor = 0;
};

// Only the main thread reads the voice catalogue or resolves source paths.
// The audio callback sees immutable decoded samples through the mixer.
class Speech {
    using Lines = std::unordered_map<std::string,std::vector<std::filesystem::path>>;
    struct Selection {
        std::uint64_t actor = 0;
        std::size_t voice = 0;
    };
    SpeechConfig config;
    std::vector<Lines> profiles;
    std::vector<std::size_t> passengers, drivers;
    std::array<Selection,256> selections{};
    std::filesystem::path last;

public:
    Speech(const Content&, const SpeechConfig&);
    std::optional<Utterance> find(std::string_view event);
};
}
