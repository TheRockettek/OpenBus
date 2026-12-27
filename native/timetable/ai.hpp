#pragma once

#include "content.hpp"
#include "omsi.hpp"

namespace openbus::timetable {

// Each project group completely replaces one group of the same name.
// Stock remains relative to the installation. Concrete late-bound types can
// be unavailable on a machine which lacks the corresponding vehicle pack.
struct AiMember {
    std::string file;
    unsigned weight=1; // weighted group only
    std::string number,plate,paint; // depot only
    int first{},last{}; // inclusive YYYYMMDD, zero means no bound
};

struct AiGroup {
    std::string name,hof;
    bool depot{};
    std::vector<AiMember> members;
};

struct AiList {
    std::vector<AiGroup> groups;
    static AiList read(const std::filesystem::path&,bool strict=true);
    void overlay(AiList);
    const AiGroup* find(std::string_view) const;
    const AiGroup* cars() const; // conventional civilian group aliases
    AiGroup& group(std::string_view);
    std::string encode() const;
    std::vector<std::string> validate(const Content&) const;
};

int ai_stamp(std::string_view);

} // namespace openbus::timetable
