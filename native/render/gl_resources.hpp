#pragma once

#include "opengl.hpp"
#include "plan.hpp"
#include "platform/trace_detail.hpp"

#include <epoxy/gl.h>
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <stdexcept>
#include <unordered_map>

namespace openbus::render::gl {

struct Context {
    SDL_Window* window;
    SDL_GLContext context;
    Context(SDL_Window* w, bool vsync);
    ~Context();
    Context(const Context&)=delete;
};

class Program {
    GLuint id;
    std::unordered_map<std::string_view,GLint> locations;
    OPENBUS_TRACE_LEAF GLint location(const char* name) {
        // Names are string literals with static storage duration.
        auto [it, fresh]=locations.try_emplace(name);
        if(fresh) it->second=glGetUniformLocation(id,name);
        return it->second;
    }
public:
    Program(const char* vertex, const char* pixel);
    Program(const Program&)=delete;
    ~Program() { glDeleteProgram(id); }
    OPENBUS_TRACE_LEAF void use() const { glUseProgram(id); }
    OPENBUS_TRACE_LEAF void set(const char* name, int i) { glUniform1i(location(name),i); }
    OPENBUS_TRACE_LEAF void set(const char* name, float v) { glUniform1f(location(name),v); }
    OPENBUS_TRACE_LEAF void set(const char* name, float x, float y) { glUniform2f(location(name),x,y); }
    OPENBUS_TRACE_LEAF void set(const char* name, Point3 p) { glUniform3f(location(name),p.x,p.y,p.z); }
    OPENBUS_TRACE_LEAF void set(const char* name, const Color& c) { glUniform4fv(location(name),1,c.data()); }
    OPENBUS_TRACE_LEAF void colors(const char* name, std::span<const Color> values) {
        if(!values.empty()) glUniform4fv(location(name),static_cast<GLsizei>(values.size()),values.front().data());
    }
    OPENBUS_TRACE_LEAF void set(const char* name, const Mat4& m) { glUniformMatrix4fv(location(name),1,GL_FALSE,m.m.data()); }
};

struct Geometry {
    std::weak_ptr<const Mesh> owner;
    GLuint vao{},buffers[2]{};
    explicit Geometry(const std::shared_ptr<const Mesh>& mesh);
    Geometry(const Geometry&)=delete;
    ~Geometry();
};

struct Texture {
    GLuint id{};
    int width{},height{};
    std::weak_ptr<const Image> owner;
    std::uint64_t last{};
    bool missing=false,render_target=false,has_mipmaps=false;
    Texture()=default;
    Texture(const Texture&)=delete;
    ~Texture() { if(id) glDeleteTextures(1,&id); }
    void upload(const Image& pixels, bool text=false, bool linear=false, bool mipmaps=true);
    void set_mipmaps(bool enabled);
};

struct Images {
    std::unordered_map<std::filesystem::path,Texture> cache;
    Texture white;
    ImageLoader load;
    std::uint64_t frame=0;
    std::size_t errors=0;
    bool mipmaps=true;
    explicit Images(ImageLoader loader);
    OPENBUS_TRACE_LEAF Texture& get(const Frame&, const std::filesystem::path&, bool linear=false);
    void load_file(Texture&, const std::filesystem::path&, bool linear);
    void clear();
    void sweep();
    void set_mipmaps(bool enabled);
};

struct Fonts {
    std::string file;
    using Font = std::unique_ptr<TTF_Font,decltype(&TTF_CloseFont)>;
    std::map<int,Font> faces;
    std::map<std::pair<int,std::string>,Texture> glyphs;
    std::uint64_t frame=0;
    Fonts();
    Fonts(const Fonts&)=delete;
    ~Fonts();
    Texture& get(std::string_view text, float size);
    void sweep();
};

struct ViewBuffer {
    GLuint fbo{};
    std::map<std::pair<int,int>,GLuint> depths;
    int width{},height{};
    ViewBuffer();
    ViewBuffer(const ViewBuffer&)=delete;
    ~ViewBuffer();
    void attach(Images& images,const Mirror& target);
};

struct DepthBuffer {
    static constexpr int size=shadow_extent;
    GLuint fbo{},depth{};
    DepthBuffer();
    DepthBuffer(const DepthBuffer&)=delete;
    ~DepthBuffer();
};

} // namespace openbus::render::gl
