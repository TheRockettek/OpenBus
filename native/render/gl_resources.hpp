#pragma once

#include "opengl.hpp"
#include "plan.hpp"
#include "platform/trace_detail.hpp"

#include <epoxy/gl.h>
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <stdexcept>
#include <cstring>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <unordered_map>

namespace openbus::render::gl {

struct Context {
    SDL_Window* window;
    SDL_GLContext context;
    Context(SDL_Window* w, bool vsync);
    ~Context();
    Context(const Context&)=delete;
};

// Shader uniforms persist across glUseProgram calls. Track the last scalar,
// vector or matrix value per linked program to avoid redundant driver calls.
class Program {
    GLuint id;
    enum class Type { Unknown, Integer, Float, Vec2, Vec3, Vec4, Matrix };
    struct Uniform {
        GLint location{};
        Type type=Type::Unknown;
        std::array<std::byte, sizeof(Mat4)> value{};
    };
    std::unordered_map<std::string_view, Uniform> uniforms;
    // The call sites use static literals. Keep a small pointer-indexed cache
    // of their canonical uniform state; collisions fall back to name lookup.
    struct UniformSlot {
        const char* name{};
        Uniform* state{};
    };
    std::array<UniformSlot,256> uniform_slots{};

    OPENBUS_TRACE_LEAF Uniform& uniform(const char* name) {
        // All renderer uniform names are string literals with static lifetime.
        const auto hash = reinterpret_cast<std::uintptr_t>(name);
        auto& slot = uniform_slots[(hash ^ (hash >> 8)) % uniform_slots.size()];
        if (slot.name == name)
            return *slot.state;
        auto [it, fresh]=uniforms.try_emplace(name);
        if(fresh) it->second.location=glGetUniformLocation(id,name);
        slot = {name, &it->second};
        return it->second;
    }

    // Compare bit patterns so NaNs and signed zero retain their GL semantics.
    template<class T>
    OPENBUS_TRACE_LEAF GLint changed(const char* name, Type type, const T& value) {
        static_assert(std::is_trivially_copyable_v<T> && sizeof(T)<=sizeof(Mat4));
        auto& state=uniform(name);
        if(state.location<0)
            return -1;
        if(state.type==type && std::memcmp(state.value.data(),&value,sizeof(T))==0)
            return -1;
        std::memcpy(state.value.data(),&value,sizeof(T));
        state.type=type;
        return state.location;
    }

public:
    Program(const char* vertex, const char* pixel);
    Program(const Program&)=delete;
    ~Program() { glDeleteProgram(id); }
    OPENBUS_TRACE_LEAF void use() const { glUseProgram(id); }
    OPENBUS_TRACE_LEAF void set(const char* name, int value) {
        if(const auto loc=changed(name,Type::Integer,value);loc>=0)
            glUniform1i(loc,value);
    }
    OPENBUS_TRACE_LEAF void set(const char* name, float value) {
        if(const auto loc=changed(name,Type::Float,value);loc>=0)
            glUniform1f(loc,value);
    }
    OPENBUS_TRACE_LEAF void set(const char* name, float x, float y) {
        if(const auto loc=changed(name,Type::Vec2,std::array{x,y});loc>=0)
            glUniform2f(loc,x,y);
    }
    OPENBUS_TRACE_LEAF void set(const char* name, Point3 p) {
        if(const auto loc=changed(name,Type::Vec3,std::array{p.x,p.y,p.z});loc>=0)
            glUniform3f(loc,p.x,p.y,p.z);
    }
    OPENBUS_TRACE_LEAF void set(const char* name, const Color& c) {
        if(const auto loc=changed(name,Type::Vec4,c);loc>=0)
            glUniform4fv(loc,1,c.data());
    }
    OPENBUS_TRACE_LEAF void colors(const char* name, std::span<const Color> values) {
        // Arrays are updated per view. They use a separate upload path from
        // the single-vector uniforms and may contain a variable element count.
        if(values.empty())
            return;
        auto& state=uniform(name);
        state.type=Type::Unknown;
        if(state.location>=0)
            glUniform4fv(state.location,static_cast<GLsizei>(values.size()),values.front().data());
    }
    OPENBUS_TRACE_LEAF void set(const char* name, const Mat4& m) {
        if(const auto loc=changed(name,Type::Matrix,m.m);loc>=0)
            glUniformMatrix4fv(loc,1,GL_FALSE,m.m.data());
    }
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
    // Color and data textures occupy separate maps. A path can be sampled
    // in both color spaces without constructing a decorated key per bind.
    std::unordered_map<std::filesystem::path,Texture> cache, linear_cache;
    Texture white;
    ImageLoader load;
    std::uint64_t frame=0;
    std::size_t errors=0;
    bool mipmaps=true;
    bool parallel_loading=false, prefetch_next=true;
    std::size_t cold_loads=0;
    std::uint64_t scenery_revision=0;
    explicit Images(ImageLoader loader);
    OPENBUS_TRACE_LEAF Texture& get(const Frame&, const std::filesystem::path&, bool linear=false);
    void load_file(Texture&, const std::filesystem::path&, bool linear);
    void prefetch(const Frame&, const Plan&);
    void clear();
    void sweep();
    void set_mipmaps(bool enabled);
    std::size_t size() const {return cache.size()+linear_cache.size();}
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
