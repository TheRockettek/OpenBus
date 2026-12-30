#pragma once

#include "options.hpp"

#include <variant>

namespace openbus::app {

enum class Page { Display, Sound, Simulation };
using PreferenceMember=std::variant<bool Options::*, int Options::*, unsigned Options::*, float Options::*>;
struct Preference {
    std::string_view name,label,hint;
    Page page;
    PreferenceMember member;
    double minimum,maximum,step;
    double get(const Options&) const;
    void set(Options&,double) const;
    bool explicit_value(const Options&) const;
    bool driving_response() const;
    void change(Options&,int direction) const;
    std::string display(const Options&) const;
};

std::span<const Preference> preferences();
std::vector<fs::path> installed_presets(const Content&);

struct Preferences {
    Options values;
    std::vector<std::string> notes;
    std::size_t imported{},omitted{};
    std::string encode() const;
    void save(const Content&,const fs::path&) const;
    static Preferences current(const Options&);
    static Preferences read(const fs::path&);
    static Preferences preset(const Content&,const fs::path&);
    void apply(Options&,bool respect_cli=true) const;
    void copy_page(Options&,Page) const;
};

// Returns true for an inspection command that does not start a journey.
bool resolve_preferences(const Content&,Options&);

} // namespace openbus::app
