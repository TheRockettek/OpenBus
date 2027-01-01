#pragma once

#include "content.hpp"

#include <vector>
#include <optional>
#include <string>

namespace openbus::tutorial {

struct Page {
    unsigned id{};
    std::string title;
    std::vector<std::string> paragraphs;
    std::filesystem::path illustration;
    bool english_fallback=false;
};

// Parse installed static text only. All pictures and situations are
// discovered by their numeric names independently of the page markup.
Page read_body(std::string_view html);
std::string language_code(std::string_view);
std::filesystem::path scenario(unsigned course);

struct Course {
    unsigned number{};
    std::string language;
    std::filesystem::path situation;
    Page introduction;
    std::vector<Page> pages;
    std::size_t index(unsigned id) const;
    static Course load(const Content&,unsigned number,std::string_view language);
};
std::vector<unsigned> available(const Content&);
std::vector<std::string> languages(const Content&,unsigned course);

} // namespace openbus::tutorial
