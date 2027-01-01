// A fixed renderer calibration scene. Deliberately no project content input,
// source filename, per-game resource loader or third-party model conversion.
#include "calibration.hpp"

#include <nlohmann/json.hpp>
#include <png.h>

#include <bit>
#include <cstdio>
#include <iostream>
#include <limits>

namespace {
using namespace openbus;
using Json = nlohmann::json;
using Bytes = std::vector<std::uint8_t>;

void append(Bytes& bytes, std::uint32_t value) {
    for (int shift : {0,8,16,24})
        bytes.push_back(static_cast<std::uint8_t>(value >> shift));
}

std::uint32_t size32(std::size_t n) {
    if (n>std::numeric_limits<std::uint32_t>::max()) throw std::length_error("GLB size");
    return static_cast<std::uint32_t>(n);
}

Bytes png(const Image& image) {
    png_image encoder{};
    encoder.version=PNG_IMAGE_VERSION;
    encoder.width=static_cast<png_uint_32>(image.width);
    encoder.height=static_cast<png_uint_32>(image.height);
    encoder.format=PNG_FORMAT_RGBA;
    png_alloc_size_t size=0;
    if (!png_image_write_to_memory(&encoder,nullptr,&size,0,image.rgba.data(),0,nullptr))
        throw std::runtime_error(encoder.message);
    Bytes bytes(size);
    if (!png_image_write_to_memory(&encoder,bytes.data(),&size,0,image.rgba.data(),0,nullptr))
        throw std::runtime_error(encoder.message);
    bytes.resize(size);
    return bytes;
}

class CalibrationGlb {
    const render::Frame frame=test::calibration_scene();
    Json doc=Json::object();
    Bytes binary;
    std::map<std::filesystem::path, std::size_t> textures;

    // Geometry is shared even across draws with different material overrides.
    struct Geometry {
        Json attributes;
        std::vector<std::size_t> indices;
    };
    std::map<const Mesh*, Geometry> geometry;
    std::map<const Mesh*, std::size_t> shared_meshes;

    static constexpr Mat4 flip=Mat4::scale({1,1,-1});
    static constexpr unsigned vertices=34962, elements=34963, f32=5126, u32=5125;

    std::size_t push(const char* key, Json obj) {
        doc[key].push_back(std::move(obj));
        return doc[key].size()-1;
    }

    std::size_t view(std::size_t offset, unsigned target=0) {
        Json item={{"buffer",0},{"byteOffset",offset},{"byteLength",binary.size()-offset}};
        if (target) item["target"]=target;
        while (binary.size()%4) binary.push_back(0);
        return push("bufferViews",std::move(item));
    }

    void images() {
        for (const auto& [name,image] : frame.images) {
            const auto start=binary.size();
            const auto bytes=png(*image);
            binary.insert(binary.end(),bytes.begin(),bytes.end());
            const auto id=push("images",{{"name",name.string()},{"mimeType","image/png"},
                                         {"bufferView",view(start)}});
            textures[name]=push("textures",{{"source",id}});
        }
    }

    std::size_t material(const Material& m) {
        Json pbr={{"baseColorFactor",m.diffuse},{"metallicFactor",0},
                  {"roughnessFactor",std::sqrt(2.0f/(m.power+2.0f))}};
        if (!m.texture.empty()) pbr["baseColorTexture"]={{"index",textures.at(m.texture)}};
        Json value={{"name",m.name},{"pbrMetallicRoughness",std::move(pbr)},
                    {"doubleSided",m.double_sided},{"alphaMode",m.blend?"BLEND":m.alpha_test?"MASK":"OPAQUE"},
                    {"emissiveFactor",{m.emissive.x,m.emissive.y,m.emissive.z}}};
        if (m.alpha_test) value["alphaCutoff"]=.5;
        return push("materials",std::move(value));
    }

    Geometry attributes(const Mesh& mesh) {
        Geometry g;
        for (const std::string_view name : {"POSITION","NORMAL","TEXCOORD_0"}) {
            const auto start=binary.size();
            const bool uv=name=="TEXCOORD_0";
            std::array<float,3> lo={}, hi={};
            bool first=true;
            for (const auto& v : mesh.vertices) {
                const auto p=flip.vector(name=="POSITION"?v.position:v.normal);
                const std::array<float,3> a=uv?std::array<float,3>{v.u,v.v,0}:std::array<float,3>{p.x,p.y,p.z};
                for (std::size_t i=0; i<(uv?2u:3u); ++i) {
                    if (first || a[i]<lo[i]) lo[i]=a[i];
                    if (first || a[i]>hi[i]) hi[i]=a[i];
                    append(binary,std::bit_cast<std::uint32_t>(a[i]));
                }
                first=false;
            }
            Json accessor={{"bufferView",view(start,vertices)},{"componentType",f32},
                           {"count",mesh.vertices.size()},{"type",uv?"VEC2":"VEC3"}};
            if (name=="POSITION") {
                accessor["min"]=lo;
                accessor["max"]=hi;
            }
            g.attributes[std::string(name)]=push("accessors",std::move(accessor));
        }
        const auto start=binary.size();
        // Reflecting Z reverses orientation. Swap indices once per triangle.
        for (std::size_t i=0;i<mesh.indices.size();i+=3)
            for (auto j : {0u,2u,1u}) append(binary,mesh.indices.at(i+j));
        const auto indices=view(start,elements);
        for (const auto& p : mesh.parts)
            g.indices.push_back(push("accessors",{{"bufferView",indices},{"byteOffset",4*p.first_index},
                                {"componentType",u32},{"count",p.index_count},{"type","SCALAR"}}));
        return g;
    }

    std::size_t mesh(const render::Draw& draw) {
        const auto key=draw.mesh.get();
        if (draw.overrides.empty() && shared_meshes.contains(key)) return shared_meshes.at(key);
        if (!geometry.contains(key)) geometry.emplace(key,attributes(*key));
        const auto& g=geometry.at(key);
        Json primitives=Json::array();
        for (std::size_t i=0; i<key->parts.size(); ++i) {
            const auto& m=draw.material(key->parts[i].material);
            primitives.push_back({{"attributes",g.attributes},{"indices",g.indices.at(i)},
                                  {"mode",4},{"material",material(m)}});
        }
        const auto result=push("meshes",{{"primitives",std::move(primitives)}});
        if (draw.overrides.empty()) shared_meshes[key]=result;
        return result;
    }

    std::size_t camera() {
        const auto& c=frame.camera;
        const auto f=normalized(c.forward), r=normalized(cross(c.up,f)), u=cross(f,r), p=c.position;
        const Mat4 pose={{r.x,r.y,r.z,0, u.x,u.y,u.z,0, f.x,f.y,f.z,0, p.x,p.y,p.z,1}};
        Json perspective={{"yfov",c.vertical_fov*std::numbers::pi_v<float>/180},
                          {"aspectRatio",c.aspect},{"znear",c.near_plane},{"zfar",c.far_plane}};
        const auto id=push("cameras",{{"type","perspective"},{"perspective",std::move(perspective)}});
        return push("nodes",{{"name","Reference camera"},{"camera",id},{"matrix",(flip*pose*flip).m}});
    }

public:
    Bytes build() {
        doc["asset"]={{"version","2.0"},{"generator","Native renderer calibration"}};
        images();
        Json roots=Json::array();
        for (const auto& d : frame.draws)
            roots.push_back(push("nodes",{{"name",d.material(0).name},{"mesh",mesh(d)},
                                           {"matrix",(flip*d.world*flip).m}}));
        roots.push_back(camera());
        doc["scene"]=push("scenes",{{"name","Calibration"},{"nodes",std::move(roots)}});
        push("buffers",{{"byteLength",binary.size()}});
        auto json=doc.dump();
        while (json.size()%4) json.push_back(' ');
        Bytes glb;
        append(glb,0x46546c67);  // glTF
        append(glb,2);
        append(glb,size32(28+json.size()+binary.size()));
        append(glb,size32(json.size()));
        append(glb,0x4e4f534a);  // JSON
        glb.insert(glb.end(),json.begin(),json.end());
        append(glb,size32(binary.size()));
        append(glb,0x004e4942);  // BIN
        glb.insert(glb.end(),binary.begin(),binary.end());
        return glb;
    }
};
} // namespace

int main(int argc, char** argv) try {
    if (argc!=2 || std::filesystem::path(argv[1]).extension()!=".glb")
        throw std::invalid_argument("Usage: assets-gltf-fixture new-output.glb");
    const auto bytes=CalibrationGlb().build();
    auto* output=std::fopen(argv[1],"wbx");
    if (!output) throw std::runtime_error("Cannot create new output file");
    const auto written=std::fwrite(bytes.data(),1,bytes.size(),output);
    if (std::fclose(output) || written!=bytes.size()) throw std::runtime_error("GLB write failed");
    std::cout<<"Wrote synthetic calibration fixture ("<<written<<" bytes)\n";
    return 0;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
