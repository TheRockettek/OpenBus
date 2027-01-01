#include "../platform_fixture.hpp"
#include "tutorial/course.hpp"

#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace openbus;
using namespace openbus::tutorial;
namespace fs=std::filesystem;

namespace {
void require(bool ok,const char* error) {if(!ok) throw std::runtime_error(error);}
void invalid(auto call) {
    try {call();} catch(const std::exception&) {return;}
    throw std::runtime_error("invalid course accepted");
}
struct Fixture {
    fs::path root=fs::temp_directory_path()/
        ("omsi-course-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ~Fixture(){std::error_code ec;fs::remove_all(root,ec);}
};
}

int main() try {
    auto page=read_body("<HTML><head><title>skip</title></head><body><h2 class='title'> Trial &amp; error </h2>"
                        "<p>Hello <b>world</b>! &#x1F68C;</p><!-- skip --><script>skip</script><style>hidden</style>"
                        "<ul><li>&uuml; &#8203;&#65;</li></ul><a href='ignored'>link</a></body>");
    require(page.title=="Trial & error","bad title");
    require(page.paragraphs==std::vector<std::string>{"Hello world! 🚌","• ü A","link"},"bad text");
    require(read_body("&#55296;").paragraphs.at(0)=="�","surrogate accepted");
    require(scenario(4)=="Tutorials/SPEZ.osn","wrong situation");
    invalid([]{scenario(0);});
    invalid([]{scenario(5);});
    invalid([]{language_code("../");});
    invalid([]{language_code("ENG/");});
    Fixture f;
    const auto root=f.root/"Tutorials",dir=root/"1";
    fs::create_directories(dir/"eng");
    fs::create_directories(dir/"DEU");
    std::ofstream(root/"strg.osn")<<"Scenario";
    std::ofstream(root/"menu_1_eng.html")<<"<h2>First course</h2>";
    std::ofstream(dir/"10.jpg")<<"sample";
    std::ofstream(dir/"eng/10.HTML")<<"<h2>English</h2>";
    std::ofstream(dir/"eng/10000.html")<<"<p>Fallback</p>";
    std::ofstream(dir/"eng/0010.html")<<"invalid";
    std::ofstream(dir/"eng/x.html")<<"ignored";
    std::ofstream(dir/"DEU/10.html")<<"<h2>Deutsch</h2>";
    std::ofstream(dir/"DEU/11.html")<<"<p>Zwischen</p>";
    std::ofstream(dir/"DEU/0.html")<<"<p>Start</p>";
    openbus::fixtures::symlink(dir/"eng/10000.html",dir/"DEU/9.html");
    Content c(f.root);
    require(available(c)==std::vector<unsigned>{1},"wrong course list");
    require(languages(c,1)==std::vector<std::string>{"DEU","ENG"},"wrong languages");
    auto course=Course::load(c,1,"deu");
    require(course.language=="DEU" && course.introduction.title=="First course" &&
            course.introduction.english_fallback,"menu fallback");
    require(course.pages.size()==4 && course.index(0)==0 && course.index(10)==1 &&
            course.index(11)==2 && course.index(10000)==3,"bad numeric ordering");
    require(course.pages[1].title=="Deutsch" && !course.pages[1].english_fallback &&
            course.pages[1].illustration==dir/"10.jpg","wrong translation");
    require(course.pages.back().english_fallback && course.pages.back().illustration.empty(),"page fallback");
    invalid([&]{course.index(1);});
    invalid([&]{Course::load(c,2,"ENG");});
    std::ofstream(dir/"eng/10000.html")<<std::string(131073,'a');
    invalid([&]{Course::load(c,1,"ENG");});
    std::cout<<"Native lesson discovery and text passed\n";
    return 0;
} catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
