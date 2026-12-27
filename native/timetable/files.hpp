#pragma once
#include "project.hpp"

namespace openbus::timetable::detail {
using Manifest = Descriptor;
using Files = std::map<std::string,std::string>;
Manifest read_manifest(const Content&,const fs::path&);
fs::path folder(const Content&,const fs::path&);
std::string revision(const Manifest&,const Files&);
std::vector<fs::path> verify_files(const Content&,const fs::path&,const Manifest&);
void write_project(const Content&,const fs::path&,Manifest,const Files&);
void write_data(const Content&,const fs::path&,const Files&);
void write_file(const Content&,const fs::path&,std::string_view);
void write_capture(const Content&,const fs::path&,std::string_view);
}
