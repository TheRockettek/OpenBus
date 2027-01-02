#include "assets/assets.hpp"
#include "assets/ground_light.hpp"
#include "assets/instruments.hpp"
#include "assets/livery.hpp"
#include "assets/masonry.hpp"
#include "assets/standins.hpp"

#include <algorithm>
#include <bit>
#include <fstream>
#include <iostream>
#include <limits>
#include <numbers>
#include <random>
#include <stdexcept>

#ifdef TEST_ASSET_PNG
#include <png.h>
#endif
#ifdef TEST_ASSET_JPEG
#include <turbojpeg.h>
#endif

namespace {
using namespace openbus;
namespace fs = std::filesystem;
using namespace openbus::assets;

void check(bool valid, const std::string& name) {
    if (!valid) throw std::runtime_error(name);
}
bool near(float a, float b) { return std::abs(a - b) < 1e-4f; }
template<class F>
void rejected(F f, std::string_view message) {
    try { f(); }
    catch (const std::exception& e) {
        check(std::string_view(e.what()).find(message) != std::string_view::npos,
              std::string("unexpected exception: ") + e.what());
        return;
    }
    throw std::runtime_error("expected rejection " + std::string(message));
}

struct Data : std::string {
    void integer(unsigned n, unsigned bytes) {
        for (unsigned i = 0; i < bytes; ++i) push_back(static_cast<char>((n >> (i * 8)) & 255u));
    }
    void byte(unsigned n) { integer(n, 1); }
    void word(unsigned n) { integer(n, 2); }
    void dword(unsigned n) { integer(n, 4); }
    void real(float n) { dword(std::bit_cast<std::uint32_t>(n)); }
    void name(std::string_view s) { byte(static_cast<unsigned>(s.size())); append(s); }
    void x_name(std::string_view s) { word(1); dword(static_cast<unsigned>(s.size())); append(s); }
};

struct Fixture {
    fs::path root;
    Fixture() {
        root = fs::temp_directory_path() / ("omsi-assets-test-" + std::to_string(std::random_device{}()));
        check(fs::create_directory(root), "create private test directory");
    }
    ~Fixture() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    void put(const fs::path& relative, std::string_view data) const {
        fs::create_directories((root / relative).parent_path());
        std::ofstream out(root / relative, std::ios::binary);
        check(bool(out.write(data.data(), static_cast<std::streamsize>(data.size()))), "write synthetic fixture");
    }
};

struct Surface {
    std::string_view texture;
    float alpha{1};
};

Data o3d(unsigned version, bool large = false, bool invalid_vertex = false, int outlier = -1,
         Surface first = {"Grass.bmp"}, Surface second = {"K\xFC" "bel.tga"}) {
    Data b;
    const unsigned count = version >= 3 ? 4 : 2;
    b.word(0x1984);
    b.byte(version);
    if (version >= 3) b.byte(large ? 1 : 0);
    if (version >= 4) b.dword(0xffffffff);
    b.byte(0x17);
    b.integer(4, count);
    int index = 0;
    for (float u : {0.f, 1.f}) for (float v : {0.f, 1.f})
        for (float k : {u, v, index++ == outlier ? 2.3e22f : 0.f, 0.f, 0.f, 1.f, u, v}) b.real(k);
    b.byte(0x49);
    b.integer(2, count);
    for (const auto& face : {std::array{0u, 2u, 1u, 1u}, std::array{1u, 2u, invalid_vertex ? 4u : 3u, 0u}}) {
        for (unsigned i = 0; i < 3; ++i) b.integer(face[i], large ? 4 : 2);
        b.word(face[3]);
    }
    b.byte(0x26);
    b.word(2);
    for (const auto& surface : {first, second}) {
        for (float a : {1.f, .5f, 1.f, surface.alpha, 0.f, .1f, .2f, .4f, 0.f, 0.f, 7.f}) b.real(a);
        b.name(surface.texture);
    }
    b.byte(0x79);
    for (float n : Mat4::translation({0, 1, 0}).m) b.real(n);
    return b;
}

Data x_binary(float alpha = 1) {
    Data b;
    b.append("xof 0303bin 0032");
    b.x_name("Mesh"); b.word(10);
    b.word(3); b.dword(3);
    b.word(7); b.dword(9);
    for (int v : {0, 0, 0, 1, 0, 0, 0, 1, 0}) b.real(static_cast<float>(v));
    b.word(6); b.dword(5);
    for (unsigned v : {1u, 3u, 0u, 1u, 2u}) b.dword(v);
    b.x_name("MeshMaterialList"); b.word(10);
    b.word(6); b.dword(3); b.dword(1); b.dword(1); b.dword(0);
    b.x_name("Material"); b.word(10);
    b.word(7); b.dword(11);
    for (float v : {1.f, 1.f, 1.f, alpha, 40.f, 1.f, 1.f, 1.f, 0.f, 0.f, 0.f}) b.real(v);
    b.x_name("TextureFilename"); b.word(10);
    b.word(2); b.dword(9); b.append("Grass.bmp"); b.word(20);
    for (int i = 0; i < 4; ++i) b.word(11);
    return b;
}

Data bmp() {
    Data b;
    b.append("BM"); b.dword(70); b.dword(0); b.dword(54); b.dword(40);
    b.dword(2); b.dword(2); b.word(1); b.word(24);
    for (int i = 0; i < 6; ++i) b.dword(0);
    // Two bottom-up BGR rows with two bytes of padding each.
    for (unsigned c : {255u, 0u, 0u, 255u, 255u, 255u, 0u, 0u, 0u, 0u, 255u, 0u, 255u, 0u, 0u, 0u}) b.byte(c);
    return b;
}

Data tga() {
    Data b;
    b.resize(18);
    b[2] = 10; b[12] = 2; b[14] = 2; b[16] = 32; b[17] = 48;
    for (unsigned c : {1u, 0u, 255u, 0u, 255u, 0u, 0u, 255u, 128u, 129u, 255u, 0u, 0u, 192u}) b.byte(c);
    return b;
}

Data dds(std::string_view code) {
    Data b;
    b.append("DDS "); b.dword(124); b.dword(0x1007);
    b.dword(2); b.dword(3);
    b.resize(76);
    b.dword(32);
    if (code == "A8") {
        b.dword(2); b.dword(0); b.dword(8);
        for (unsigned v : {0u, 0u, 0u, 255u}) b.dword(v);
        b.resize(128);
        for (unsigned a : {0u, 50u, 100u, 150u, 200u, 250u}) b.byte(a);
        return b;
    }
    b.dword(4); b.append(code);
    b.resize(128);
    if (code == "DX10") {
        for (unsigned v : {28u, 3u, 0u, 1u, 0u}) b.dword(v);
        for (int i = 0; i < 6; ++i) b.dword(0xff112233);
        return b;
    }
    if (code == "DXT3") {
        b.dword(0x76543210); b.dword(0xfedcba98);
    } else if (code == "DXT5" || code == "ATI1" || code == "ATI2") {
        b.byte(255); b.byte(0); b.integer(8, 3); b.integer(0, 3);
        if (code == "ATI2") {
            b.byte(64); b.byte(100); b.integer(0, 3); b.integer(0, 3);
        }
        if (code != "DXT5") return b;
    }
    b.word(0xf800); b.word(0x07e0); b.dword(4);
    return b;
}

void uncompressed_rows(const Fixture& f) {
    const Content content(f.root);
    Library library(content);
    // Odd widths exercise padding and the tail of a vectorized row.
    for (bool bitmap : {false, true})
        for (bool top : {false, true})
            for (unsigned bytes : {3u, 4u})
                for (unsigned width : {1u, 2u, 3u, 4u, 33u, 258u}) {
                    const auto path = std::string(top ? "top-" : "bottom-") +
                        std::to_string(bytes) + "-" + std::to_string(width) +
                        (bitmap ? ".bmp" : ".tga");
                    constexpr unsigned height = 3;
                    const unsigned pad = bitmap ? (4 - (width * bytes) % 4) % 4 : 0;
                    const bool sparse_alpha = width > 2;
                    Data file;
                    if (bitmap) {
                        file.append("BM");
                        file.dword(54 + height * (width * bytes + pad));
                        file.dword(0); file.dword(54); file.dword(40);
                        file.dword(width); file.dword(top ? 0u - height : height);
                        file.word(1); file.word(bytes * 8); file.append(24, '\0');
                    } else {
                        file.byte(2); file.byte(0); file.byte(2); file.append(9, '\0');
                        file.word(width); file.word(height); file.byte(bytes * 8);
                        file.byte(top ? 32 : 0); file.append("id");
                    }
                    std::vector<std::uint8_t> expected(4 * width * height);
                    for (unsigned row = 0; row < height; ++row) {
                        const auto y = top ? row : height - 1 - row;
                        for (unsigned x = 0; x < width; ++x) {
                            const auto p = 4 * (y * width + x);
                            expected[p] = static_cast<std::uint8_t>(x);
                            expected[p + 1] = static_cast<std::uint8_t>(y);
                            expected[p + 2] = static_cast<std::uint8_t>(3 * x + y);
                            const auto alpha = sparse_alpha && row == 2 && x == width - 1 ? 91u : 0u;
                            expected[p + 3] = static_cast<std::uint8_t>(
                                bytes == 3 || (bitmap && !sparse_alpha) ? 255u : alpha);
                            file.byte(expected[p + 2]); file.byte(expected[p + 1]); file.byte(expected[p]);
                            if (bytes == 4) file.byte(alpha);
                        }
                        file.append(pad, 'X');
                    }
                    f.put(path, file);
                    check(library.image(path)->rgba == expected, "pixel order and alpha " + path);
                    file.pop_back();
                    f.put("short-" + path, file);
                    rejected([&] { library.image("short-" + path); },
                             bitmap ? "truncated BMP" : "unexpected end");
                }
}

void tga_packets(const Fixture& f) {
    const Content content(f.root);
    Library library(content);
    constexpr unsigned width=13, height=21;
    for(unsigned channels:{3u,4u}) for(unsigned origin:{0u,16u,32u,48u}) {
        const auto path="packet-"+std::to_string(channels)+"-"+std::to_string(origin)+".tga";
        Data file;
        file.resize(12,0);
        file[2]=10;
        file.word(width); file.word(height); file.byte(channels*8); file.byte(origin);
        unsigned count=0;
        std::vector<std::uint8_t> expected(width*height*4);
        auto add=[&](bool repeat,unsigned n) {
            file.byte((repeat?128u:0u)+n-1);
            const auto first=count;
            for(unsigned j=0;j<n;++j,++count) {
                const auto v=repeat?first:count;
                if(!repeat || !j) {
                    file.byte(v); file.byte(v+7); file.byte(3*v);
                    if(channels==4) file.byte(5*v);
                }
                const auto col=count%width, row=count/width;
                const auto x=origin&16?width-1-col:col;
                const auto y=origin&32?row:height-1-row;
                const auto p=4*(y*width+x);
                expected[p]=static_cast<std::uint8_t>(3*v);
                expected[p+1]=static_cast<std::uint8_t>(v+7);
                expected[p+2]=static_cast<std::uint8_t>(v);
                expected[p+3]=static_cast<std::uint8_t>(channels==4?5*v:255);
            }
        };
        add(false,128); add(true,128); add(true,1);
        const auto last=file.size();
        add(false,16);
        check(count==width*height,"TGA fixture fills all rows");
        f.put(path,file);
        check(library.image(path)->rgba==expected,"cross-row TGA packets "+path);
        file.pop_back();
        f.put("short-"+path,file);
        rejected([&]{library.image("short-"+path);},"unexpected end");
        file[last]=16; // A 17-pixel packet cannot fit the final 16 pixels.
        f.put("overrun-"+path,file);
        rejected([&]{library.image("overrun-"+path);},"packet exceeds image");
        file.resize(18+1+128*channels+channels);
        f.put("run-short-"+path,file);
        rejected([&]{library.image("run-short-"+path);},"unexpected end");
    }
}

void images(const Fixture& f) {
    uncompressed_rows(f);
    tga_packets(f);
    f.put("Art/Texture/Grass.dds", dds("DXT1"));
    f.put("Art/Texture/Grass.bmp", bmp());
    f.put(u8"Art/Texture/Kübel.tga", tga());
    // Several cloud sheets carry useful alpha despite a zero descriptor.
    Data sheet;
    sheet.byte(0); sheet.byte(0); sheet.byte(2); sheet.append(9,'\0');
    sheet.word(3); sheet.word(1); sheet.byte(32); sheet.byte(0);
    sheet.dword(0x00ffffff); sheet.dword(0x63ffffff); sheet.dword(0xffffffff);
    f.put("sheet.tga",sheet);
    auto renamed=tga();
    renamed.append(8,'\0');
    renamed.append("TRUEVISION-XFILE.",18);
    f.put("renamed.png",renamed);
    renamed.erase(tga().size()-1,1);
    f.put("short.png",renamed);
    Data core;
    core.append("BM"); core.dword(42); core.dword(0); core.dword(26); core.dword(12);
    core.word(2); core.word(2); core.word(1); core.word(24);
    core.append(bmp().substr(54));
    f.put("core.bmp",core);
    Data mono;
    mono.append("BM"); mono.dword(36); mono.dword(0); mono.dword(32); mono.dword(12);
    mono.word(2); mono.word(1); mono.word(1); mono.word(1);
    mono.integer(0,3); mono.integer(0xffffff,3); mono.dword(0x80);
    f.put("mono.bmp",mono);
    Data short_palette;
    short_palette.append("BM"); short_palette.dword(62); short_palette.dword(0);
    short_palette.dword(58); short_palette.dword(40);
    short_palette.dword(2); short_palette.dword(1); short_palette.word(1);
    short_palette.word(8); short_palette.dword(0); short_palette.dword(4);
    short_palette.dword(0); short_palette.dword(0); short_palette.dword(1);
    short_palette.dword(1); short_palette.dword(0xffffff); short_palette.dword(0xff00);
    f.put("short-palette.bmp", short_palette);
    for (auto code : {"DXT3", "DXT5", "ATI1", "ATI2", "DX10", "A8"})
        f.put(std::string(code) + ".dds", dds(code));
    auto premultiplied = dds("DXT3");
    premultiplied.replace(84,4,"DXT2");
    premultiplied[128]=0x18; // alpha 8/15 in the first pixel
    premultiplied[136]=0;
    premultiplied[137]=0x40; // 5-bit red = 8, expanded to 66
    f.put("premultiplied.dds",premultiplied);
    auto short_dds = dds("DXT1");
    short_dds.pop_back();
    f.put("short.dds", short_dds);
    auto alpha = dds("DXT1");
    alpha[128] = alpha[129] = 0; alpha[132] = 3;
    f.put("cutout.dds", alpha);
    auto bad = tga();
    bad[18] = static_cast<char>(0x85);
    f.put("bad.tga", bad);
    const Content c(f.root);
    Library library(c);
    const auto bitmap = library.image("art/texture/grass.bmp");
    check(library.image("short-palette.bmp")->rgba ==
          std::vector<std::uint8_t>{255,255,255,255,0,0,0,255},
          "missing indexed BMP palette entry is opaque black");
    check(bitmap->width == 2 && bitmap->height == 2 &&
          bitmap->rgba == std::vector<std::uint8_t>{255, 0, 0, 255, 0, 255, 0, 255,
                                                    0, 0, 255, 255, 255, 255, 255, 255}, "BMP row layout");
    check(library.image("core.bmp")->rgba == bitmap->rgba &&
          library.image("mono.bmp")->rgba == std::vector<std::uint8_t>{255,255,255,255,0,0,0,255},
          "core-header BMP and three-byte palette");
    const auto rgba = library.image(u8"ART\\texture\\KÜBEL.TGA");
    check(rgba->rgba[0] == 255 && rgba->rgba[3] == 128 && rgba->rgba[5] == 255 &&
          rgba->rgba[10] == 255 && rgba->rgba[15] == 192, "TGA RLE, right origin and alpha");
    const auto clouds=library.image("sheet.tga");
    check(clouds->rgba[3]==0 && clouds->rgba[7]==99 && clouds->rgba[11]==255,
          "32-bit TGA preserves unadvertised cloud alpha");
    check(library.image(u8"Art/Texture/Kübel.tga") == rgba, "image sharing");
    check(library.image("renamed.png")->rgba == rgba->rgba, "TGA footer under incorrect extension");
    rejected([&] { library.image("short.png"); }, "unexpected end");
    const auto bc1 = library.image("art/texture/grass.dds");
    check(bc1->width == 3 && bc1->height == 2 && bc1->rgba.size() == 24 &&
          bc1->rgba[0] == 255 && bc1->rgba[5] == 255, "partial BC1 edge block");
    check(library.image("cutout.dds")->rgba[3] == 0, "BC1 transparent index");
    check(library.image("DXT3.dds")->rgba[7] == 17, "BC2 explicit alpha");
    const auto restored=library.image("premultiplied.dds");
    check(restored->rgba[0]==124 && restored->rgba[1]==0 && restored->rgba[2]==0 &&
          restored->rgba[3]==136,"DXT2 restores unassociated RGB without changing alpha");
    check(library.image("DXT5.dds")->rgba[7] == 0, "BC3 interpolated alpha");
    check(library.image("ATI1.dds")->rgba[4] == 0, "BC4 channel");
    check(library.image("ATI2.dds")->rgba[1] == 64, "BC5 green channel");
    check(library.image("DX10.dds")->rgba[0] == 0x33, "DX10 RGBA");
    check(library.image("A8.dds")->rgba[23] == 250, "A8 opacity");
    rejected([&] { library.image("short.dds"); }, "unexpected end");
    rejected([&] { library.image("bad.tga"); }, "exceeds image");
    rejected([&] { library.image("../escape.bmp"); }, "cannot resolve");
}

void optional_images(const Fixture& f) {
    const Content c(f.root);
    Library library(c);
#ifdef TEST_ASSET_PNG
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    image.width = image.height = 1;
    image.format = PNG_FORMAT_RGBA;
    unsigned char sample[] = {23, 46, 92, 128};
    png_alloc_size_t size = 0;
    check(png_image_write_to_memory(&image, nullptr, &size, 0, sample, 0, nullptr), "PNG fixture size");
    std::string encoded(size, '\0');
    check(png_image_write_to_memory(&image, encoded.data(), &size, 0, sample, 0, nullptr), "PNG fixture");
    png_image_free(&image);
    f.put("pixel.png", encoded);
    check(library.image("pixel.png")->rgba == std::vector<std::uint8_t>{23, 46, 92, 128}, "PNG RGBA");
#endif
#ifdef TEST_ASSET_JPEG
    auto h = tjInitCompress();
    unsigned char rgb[] = {10, 20, 70};
    unsigned char* jpeg = nullptr;
    unsigned long bytes = 0;
    check(h && !tjCompress2(h, rgb, 1, 0, 1, TJPF_RGB, &jpeg, &bytes, TJSAMP_444, 100, 0), "JPEG fixture");
    f.put("pixel.jpg", {reinterpret_cast<char*>(jpeg), bytes});
    f.put("pixel.tmp", {reinterpret_cast<char*>(jpeg), bytes});
    tjFree(jpeg);
    tjDestroy(h);
    const auto decoded = library.image("pixel.jpg");
    check(library.image("pixel.tmp")->rgba == decoded->rgba,
          "JPEG signature overrides an arbitrary filename extension");
    check(decoded->width == 1 && decoded->height == 1 &&
          std::abs(int(decoded->rgba[0]) - 10) < 3 &&
          std::abs(int(decoded->rgba[1]) - 20) < 3 &&
          std::abs(int(decoded->rgba[2]) - 70) < 3 && decoded->rgba[3] == 255, "JPEG RGBA");
#endif
}

Data optimization_grid(bool skin = false, bool disconnected = false, bool broad_materials = false) {
    constexpr unsigned side=11, points=side*side;
    Data b;
    b.word(0x1984); b.byte(7); b.byte(1); b.dword(0xffffffff);
    b.byte(0x17); b.dword(1+2*points+1);
    for (float value:{-50.f,0.f,0.f,0.f,0.f,1.f,0.f,0.f}) b.real(value);
    for (unsigned copy=0;copy<2;++copy)
        for (unsigned y=0;y<side;++y)
            for (unsigned x=0;x<side;++x)
                for (float value:{float(x),float(y),0.f,0.f,0.f,1.f,float(x)/10,float(y)/10})
                    b.real(value);
    // Same position and normal, different UV. A remapper must retain this seam.
    for (float value:{0.f,0.f,0.f,0.f,0.f,1.f,.25f,.75f}) b.real(value);
    std::vector<std::array<unsigned,4>> faces;
    if (disconnected) {
        for (unsigned i=1;i+2<=points;i+=3) faces.push_back({i,i+1,i+2,0});
    } else {
        for (unsigned y=0;y+1<side;++y)
            for (unsigned x=0;x+1<side;++x) {
                const unsigned i=1+y*side+x;
                const unsigned material = broad_materials ? (y >= side / 2 ? 1u : 0u) : y % 2;
                faces.push_back({i,i+side,i+1,material});
                faces.push_back({i+points+1,i+points+side,i+points+side+1,material});
            }
        faces.front()[0]=1+2*points;
    }
    std::mt19937 rng(123);
    std::shuffle(faces.begin(),faces.end(),rng);
    b.byte(0x49); b.dword(static_cast<unsigned>(faces.size()));
    for (const auto& face:faces) {
        for (unsigned i=0;i<3;++i) b.dword(face[i]);
        b.word(face[3]);
    }
    b.byte(0x26); b.word(2);
    for (const auto name:{"Grass.bmp","Other.bmp"}) {
        for (float value:{1.f,1.f,1.f,1.f,0.f,0.f,0.f,0.f,0.f,0.f,0.f}) b.real(value);
        b.name(name);
    }
    if (skin) {
        b.byte(0x54); b.word(1); b.name("bone"); b.word(1); b.dword(1+points); b.real(1);
    }
    return b;
}

void mesh_optimization(const Fixture& f) {
    f.put("MeshOpt/Model/grid.o3d",optimization_grid());
    f.put("MeshOpt/Model/skin.o3d",optimization_grid(true));
    f.put("MeshOpt/Model/disconnected.o3d",optimization_grid(false,true));
    f.put("MeshOpt/Model/lod.o3d",optimization_grid(false,false,true));
    f.put("MeshOpt/Texture/Grass.bmp",bmp());
    f.put("MeshOpt/Texture/Other.bmp",bmp());
    f.put("MeshOpt/Plain.sco","[mesh]\ngrid.o3d\n");
    f.put("MeshOpt/Transparent.sco","[mesh]\ngrid.o3d\n[matl]\nGrass.bmp\n0\n[matl_alpha]\n2\n");
    f.put("MeshOpt/Disconnected.sco","[mesh]\ndisconnected.o3d\n");
    f.put("MeshOpt/Lod.sco","[mesh]\nlod.o3d\n");
    f.put("MeshOpt/LodCopy.sco","[mesh]\nlod.o3d\n");
    f.put("MeshOpt/LodGlass.sco","[mesh]\nlod.o3d\n[matl]\nGrass.bmp\n0\n[matl_alpha]\n2\n");
    f.put("MeshOpt/Authored.sco","[LOD]\n0.1\n[mesh]\nlod.o3d\n");
    const Content content(f.root);
    Library vanilla(content,MeshOptimization::Vanilla);
    Library optimized(content,MeshOptimization::VertexLocality);
    const auto source=vanilla.mesh("MeshOpt/Model/grid.o3d");
    const auto compact=optimized.mesh("MeshOpt/Model/grid.o3d");
    if (!meshoptimizer_available()) {
        check(compact->indices==source->indices && compact->vertices.size()==source->vertices.size(),"missing meshoptimizer keeps Vanilla");
        check(!vanilla.model("MeshOpt/Lod.sco")->instances().at(0).lods,"missing meshoptimizer keeps authored LODs");
        return;
    }
    const auto lod = vanilla.model("MeshOpt/Lod.sco")->instances().at(0);
    check(lod.lods && lod.lods == vanilla.model("MeshOpt/LodCopy.sco")->instances().at(0).lods,
          "generated LOD holder shared by asset");
    check(!vanilla.model("MeshOpt/LodGlass.sco")->instances().at(0).lods,
          "transparent material excluded from generated LODs");
    check(!vanilla.model("MeshOpt/Authored.sco")->instances({},1.f).at(0).lods,
          "authored LODs take precedence");
    const auto original_indices = lod.mesh->indices;
    const auto& variants = lod.lods->levels();
    std::size_t remaining = lod.mesh->indices.size();
    for(const auto& level:variants) {
        if(!level.mesh) continue;
        check(level.mesh->indices.size()<remaining && level.mesh->parts.size()==2 && level.mesh->parts.size()==lod.mesh->parts.size() &&
              level.mesh->materials==lod.mesh->materials && std::isfinite(level.error),"generated LOD reduces geometry and preserves materials");
        for(std::size_t i=0;i<level.mesh->parts.size();++i)
            check(level.mesh->parts[i].material==lod.mesh->parts[i].material && level.mesh->parts[i].index_count>0,
                  "generated LOD preserves nonempty sections");
        for(const auto index:level.mesh->indices)
            check(index<level.mesh->vertices.size(),"generated LOD compact indices");
        remaining=level.mesh->indices.size();
    }
    check(remaining<lod.mesh->indices.size(),"planar scenery produces a useful LOD");
    check(lod.mesh->indices==original_indices,"render-only LOD retains original triangle list");
    using Bits=std::array<std::uint32_t,8>;
    using Triangle=std::array<Bits,3>;
    const auto triangles=[](const Mesh& m,const Primitive& p) {
        std::vector<Triangle> result;
        for (std::size_t i=p.first_index;i<p.first_index+p.index_count;i+=3) {
            Triangle triangle;
            for (std::size_t j=0;j<3;++j) triangle[j]=std::bit_cast<Bits>(m.vertices.at(m.indices.at(i+j)));
            result.push_back(triangle);
        }
        return result;
    };
    const auto same_ranges=[&](const Mesh& a,const Mesh& b,bool ordered) {
        check(a.parts.size()==b.parts.size() && a.materials==b.materials,"material identity preserved");
        for (std::size_t i=0;i<a.parts.size();++i) {
            const auto& p=a.parts[i]; const auto& q=b.parts[i];
            check(p.first_index==q.first_index && p.index_count==q.index_count && p.material==q.material,"original material ranges");
            auto x=triangles(a,p),y=triangles(b,q);
            if (!ordered) {std::sort(x.begin(),x.end());std::sort(y.begin(),y.end());}
            check(x==y,"exact triangles and winding");
        }
    };
    check(compact->vertices.size()==123 && compact->vertices.size()<source->vertices.size(),"exact duplicate elimination retains UV seam and unused vertex");
    check(std::bit_cast<Bits>(compact->vertices.front())==std::bit_cast<Bits>(source->vertices.front()),"first unused vertex preserved");
    same_ranges(*source,*compact,true);
    check(optimized.mesh("MeshOpt/Model/grid.o3d")==compact,"cached optimized mesh identity");
    const auto skin=optimized.mesh("MeshOpt/Model/skin.o3d");
    check(skin->vertices.size()==source->vertices.size() && skin->indices==source->indices,"skinned vertex identities retained");
    Library cache(content,MeshOptimization::OpaqueCache);
    const auto raw=cache.mesh("MeshOpt/Model/grid.o3d");
    const auto opaque=cache.model("MeshOpt/Plain.sco")->instances().at(0).mesh;
    const auto transparent=cache.model("MeshOpt/Transparent.sco")->instances().at(0).mesh;
    same_ranges(*source,*opaque,false);
    check(opaque!=raw && transparent==raw,"only fixed opaque scenery uses the reordered variant");
    same_ranges(*source,*transparent,true);
    const auto stats=cache.mesh_optimization_stats();
    check(stats.meshes==1 && stats.source_vertices==source->vertices.size() &&
          stats.vertices==compact->vertices.size() && stats.cache_meshes==1,"asset preparation metrics");
    const auto disconnected=cache.mesh("MeshOpt/Model/disconnected.o3d");
    check(cache.model("MeshOpt/Disconnected.sco")->instances().at(0).mesh==disconnected,
          "no reordered variant when the cache model cannot reduce transforms");
}

void meshes(const Fixture& f) {
    f.put("Art/Model/one.o3d", o3d(1));
    f.put("Art/Texture/Fence.bmp", bmp());
    f.put("Art/Texture/Roof.dds", bmp());
    auto padded = o3d(1);
    Data unused;
    for (float x : {std::numeric_limits<float>::quiet_NaN(), 2.3e22f})
        for (float value : {x, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f})
            unused.real(value);
    // Append two unused records before the v1 triangle section.
    padded[4] = 6;
    padded.insert(6 + 4 * 32, unused);
    f.put("Art/Model/padded.o3d", padded);
    auto single = o3d(1);
    const auto materials = 6 + 4 * 32 + 3 + 2 * 8;
    single[materials + 1] = 1;
    single.erase(materials + 3 + 45 + std::string_view("Grass.bmp").size(),
                 45 + std::string_view("K\xFC" "bel.tga").size());
    f.put("Art/Model/single.o3d", single);
    const auto panel = o3d(3, false, false, -1, {"IBISTicket.JPG", .75f}, {"Ticket.jpg"});
    f.put("Art/Model/FareGo/screen.o3d", panel);
    f.put("Art/Model/other.o3d", panel);
    f.put("Art/Texture/IBISTicket.JPG", bmp());
    f.put("Art/Texture/Ticket.jpg", bmp());
    f.put("Art/Texture/rgb.jpg", bmp());
    f.put("Art/Model/FareGo/status.o3d", o3d(3, false, false, -1, {"rgb.jpg"}));
    f.put("Art/Model/three.o3d", o3d(3, true));
    f.put("Art/Model/seven.o3d", o3d(7));
    f.put("Art/Model/partly-usable.o3d", o3d(1, false, false, 0));
    f.put("Art/Model/no-faces.o3d", o3d(7, true, false, 1));
    f.put("Art/Model/bad.o3d", o3d(4, false, true));
    f.put("Art/Model/protected.o3d", std::string("\x84\x19\x07\0\0\0\0\0", 8));
    auto keyed=o3d(7);
    keyed[4]=keyed[5]=keyed[6]=keyed[7]=0;
    f.put("Art/Model/keyed.o3d",keyed);
    auto nonzero=keyed;
    nonzero[4]=1;
    f.put("Art/Model/keyed-nonzero.o3d",nonzero);
    auto alternate=keyed;
    alternate[3]=2;
    f.put("Art/Model/keyed-alternate.o3d",alternate);
    auto sentinel=o3d(7);
    sentinel[6]=sentinel[7]=0;
    f.put("Art/Model/sentinel.o3d",sentinel);
    f.put("Art/Model/binary.x", x_binary());
    f.put("Art/Model/text.x", R"(xof 0302txt 0032
        template Demo { STRING value; }
        // Preserve face-normal seams across a reflected parent frame.
        Frame parent {
            FrameTransformMatrix {1,0,0,0, 0,0,1,0, 0,1,0,0, 10,2,3,1;;}
            Frame child {
                Mesh plane {
                    4; 0;0;0;, 1;0;0;, 1;1;0;, 0;1;0;;
                    1;4;0,1,2,3;;
                    MeshNormals { 1; 0;0;1;; 1; 4;0,0,0,0;; }
                    MeshTextureCoords { 4; 0;1;, 1;1;, 1;0;, 0;0;; }
                    MeshMaterialList { 1;1;0;; { Surface } }
                }
                FrameTransformMatrix {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,2,1;;}
            }
        }
        Material Surface { 1;1;1;1;; 8; 0;0;0;; 0;0;0;; TextureFilename {"Grass.bmp";} }
    )");
    f.put("Art/Model/bad.x", "xof 0303txt 0032 Mesh { 1;0;0;0;;1;3;0,0,1;; }");
    f.put("Art/Model/compressed.x", "xof 0303bzip0032");
    const Content c(f.root);
    Library library(c);
    const auto pages = library.mesh("Art/Model/FareGo/screen.o3d");
    const auto status = library.mesh("Art/Model/FareGo/status.o3d");
    check(near(status->materials[0].emissive.x,.59f), "FareGo status matches the page");
    const auto& lcd = pages->materials[0];
    check(near(lcd.emissive.x,.59f) && near(lcd.emissive.y,.59f) && near(lcd.emissive.z,.59f) &&
          lcd.diffuse == std::array<float,4>{0,0,0,.75f} && lcd.blend && lcd.specular == Point3{},
          "FareGo LCD has steady backlight and keeps authored opacity");
    check(near(pages->materials[1].diffuse[0],1) &&
          near(library.mesh("Art/Model/other.o3d")->materials[0].diffuse[0],1),
          "paper tickets and unrelated models retain ordinary lighting");
    for (auto name : {"one.o3d", "three.o3d", "seven.o3d"}) {
        const auto m = library.mesh(fs::path("Art/Model") / name);
        check(m->vertices.size() == 4 && m->indices == std::vector<unsigned>{1, 2, 3, 0, 2, 1}, "O3D material batching");
        check(m->parts.size() == 2 && m->parts[1].first_index == 3 && m->parts[1].material == 1, "O3D parts");
        check(m->materials.size() == 2 && m->materials[0].texture.filename() == "Grass.dds" &&
              m->materials[1].texture.filename() == u8"Kübel.tga", "local texture and CP1252");
        check(near(m->materials[0].emissive.x, .4f) && near(m->materials[1].power, 7), "O3D material fields");
    }
    check(library.mesh("art/model/ONE.o3d") == library.mesh("Art\\Model\\one.o3d"), "shared path alias");
    check(library.texture("Art/Model/one.o3d", "grass.bmp").filename() == "Grass.dds", "DDS preference");
    check(library.texture("Art/Model/one.o3d", "Fence.tga").filename() == "Fence.bmp" &&
          library.texture("Art/Model/one.o3d", "Roof.dds.001").filename() == "Roof.dds" &&
          library.texture("Art/Model/one.o3d", "Roof.dds.bad").empty(), "texture aliases");
    const auto warnings = library.warnings().size();
    const auto clean = library.mesh("Art/Model/padded.o3d");
    check(clean->vertices.size() == 4 && clean->indices == library.mesh("Art/Model/one.o3d")->indices &&
          library.warnings().size() == warnings, "unused invalid positions preserve all faces quietly");
    const auto repaired = library.mesh("Art/Model/single.o3d");
    check(repaired->parts.size() == 1 && repaired->parts.front().material == 0 &&
          repaired->indices.size() == 6 && library.warnings().size() == warnings + 1 &&
          library.warnings().back().find("missing slot 1") != std::string::npos,
          "single-material fallback retains triangles and reports substitution");
    const auto filtered = library.mesh("Art/Model/partly-usable.o3d");
    check(filtered->vertices.size() == 3 && filtered->indices == std::vector<unsigned>{0, 1, 2} &&
          filtered->parts.size() == 1 && filtered->parts[0].material == 0 &&
          filtered->parts[0].first_index == 0 && filtered->parts[0].index_count == 3,
          "absurd finite positions remove only affected triangles and preserve draw ranges");
    check(!library.warnings().empty() && library.warnings().back().find("out-of-range O3D") != std::string::npos,
          "reported omission of an unusable patch");
    rejected([&] { library.mesh("art/model/no-faces.o3d"); }, "no O3D faces");
    rejected([&] { library.mesh("art/model/bad.o3d"); }, "vertex index");
    rejected([&] { library.mesh("art/model/protected.o3d"); }, "unexpected end");
    const auto keyed_mesh = library.mesh("art/model/keyed.o3d");
    check(keyed_mesh->vertices.size() == 4 && near(keyed_mesh->vertices[1].position.x, 1.f) &&
          near(keyed_mesh->vertices[1].position.y, 0.f), "keyed O3D decodes vertex axes");
    const auto nonzero_mesh = library.mesh("art/model/keyed-nonzero.o3d");
    check(near(nonzero_mesh->vertices[3].position.x, 0.f) &&
          near(nonzero_mesh->vertices[3].position.z, 1.f), "keyed O3D advances vertex state");
    const auto alternate_mesh = library.mesh("art/model/keyed-alternate.o3d");
    check(near(alternate_mesh->vertices[2].position.x, 0.f) &&
          near(alternate_mesh->vertices[2].position.z, 1.f), "keyed O3D alternate seed");
    const auto sentinel_mesh = library.mesh("art/model/sentinel.o3d");
    const auto plain_mesh = library.mesh("art/model/seven.o3d");
    check(near(sentinel_mesh->vertices[1].position.x, plain_mesh->vertices[1].position.x) &&
          near(sentinel_mesh->vertices[1].position.y, plain_mesh->vertices[1].position.y),
          "O3D short unencrypted key sentinel");
    rejected([&] { library.mesh("art/model/bad.x"); }, "bad X count");
    rejected([&] { library.mesh("art/model/compressed.x"); }, "compressed X");
    const auto m = library.mesh("art/model/text.x");
    check(m->vertices.size() == 4 && m->indices.size() == 6, "X triangulation");
    check(near(m->vertices[0].position.y, 4) && near(m->vertices[0].position.x, 10) &&
          near(m->vertices[0].normal.y, 1) && near(m->vertices[0].v, 1), "X nested frames and UV");
    check(m->materials[0].texture.filename() == "Grass.dds", "X named material");
    const auto& a = m->vertices[m->indices[0]];
    const auto& b = m->vertices[m->indices[1]];
    const auto& d = m->vertices[m->indices[2]];
    check(dot(cross(b.position - a.position, d.position - a.position), a.normal) > 0, "X reflected winding");
    const auto binary = library.mesh("art/model/binary.x");
    check(binary->indices.size() == 3 && binary->materials[0].power == 40 &&
          binary->materials[0].texture.filename() == "Grass.dds", "binary X");
}

void render_priorities(const Fixture& f) {
    constexpr std::pair<std::string_view, RenderStage> cases[] = {
        {"presurface", RenderStage::PreSurface}, {"surface", RenderStage::Surface},
        {"on_surface", RenderStage::OnSurface}, {"1", RenderStage::Scenery1},
        {"2", RenderStage::Scenery2}, {"3", RenderStage::Scenery3}, {"4", RenderStage::Scenery4},
        {"unknown", RenderStage::Scenery2}
    };
    for (const auto& [token, stage] : cases)
        f.put("Priority/" + std::string(token) + ".sco", "[rendertype]\n" + std::string(token) + "\n");
    f.put("Priority/Road.sco", "[surface]\n");
    f.put("Priority/Bridge.sco", "[rendertype]\n3\n[surface]\n");
    const Content content(f.root);
    Library lib(content);
    for (const auto& [token, stage] : cases) {
        const auto obj = lib.model("Priority/" + std::string(token) + ".sco");
        check(obj->info().render_stage == stage && !obj->info().surface, "independent priority " + std::string(token));
    }
    const auto road = lib.model("Priority/Road.sco"), bridge = lib.model("Priority/Bridge.sco");
    check(road->info().surface && road->info().render_stage == RenderStage::Scenery2 &&
          bridge->info().surface && bridge->info().render_stage == RenderStage::Scenery3,
          "walkable surface preserves default or explicit draw priority");
}

void scenery_textures(const Fixture& f) {
    f.put("Stops/Model/board.o3d", o3d(1, false, false, -1, {"Base.bmp"}, {"Base.bmp"}));
    f.put("Stops/Texture/Base.bmp", bmp());
    f.put("Stops/Texture/Ads/First.bmp", bmp());
    f.put("Stops/Texture/Ads/Second.bmp", bmp());
    f.put("Stops/Texture/Ads/Posters.cti", "[item]\nOne\nposter\nFirst.bmp\n"
                                           "[item]\nTwo\nposter\nSecond.bmp\n");
    constexpr auto def = "\nTexture\\Ads\n0\n[CTCTexture]\nposter\nBase.bmp\n[mesh]\nboard.o3d\n";
    f.put("Stops/Hut.sco", std::string("[CTC]\nWerbung") + def);
    f.put("Stops/Other.sco", std::string("[CTC]\nRoute") + def);
    f.put("Stops/Empty.sco", "[CTC]\nWerbung\nTexture\\Absent\n0\n[mesh]\nboard.o3d\n");
    const Content content(f.root);
    Library lib(content);
    const auto hut = lib.model("Stops/Hut.sco");
    check(hut->has_scenery_textures(), "placement-specific advertisement requires a material copy");
    auto first = hut->instances();
    hut->apply_scenery_textures(first, 23, 1);
    const auto image = first.at(0).material(0).texture.filename();
    check((image == "First.bmp" || image == "Second.bmp") && first[0].material(1).texture.filename() == image,
          "selected advertisement reaches both material occurrences");
    auto again = hut->instances();
    hut->apply_scenery_textures(again, 23, 1);
    check(again.at(0).material(0).texture.filename() == image, "same advertisement after instancing");
    hut->apply_scenery_textures(again, 23, 2);
    check(again.at(0).material(0).texture.filename() != image &&
          first[0].material(0).texture.filename() == image &&
          first[0].mesh->materials[0].texture.filename() == "Base.bmp",
          "changing the seed leaves the other instance and source mesh intact");
    for (const auto name : {"Stops/Other.sco", "Stops/Empty.sco"}) {
        const auto other = lib.model(name);
        check(other->has_scenery_textures() == (std::string_view(name)=="Stops/Empty.sco"),
              "only the supported advertisement controller varies placement textures");
        auto parts = other->instances();
        other->apply_scenery_textures(parts, 23, 1);
        check(parts.at(0).material(0).texture.filename() == "Base.bmp", "other or absent catalogue uses base material");
    }
}

void texture_opacity(const Fixture& f) {
    f.put("Art/Model/bridge.x", x_binary(0));
    f.put("Art/Model/deck.o3d", o3d(7, false, false, -1, {"Grass.bmp", 0}, {"Grass.bmp", 0}));
    f.put("Art/Model/glass.o3d", o3d(1, false, false, -1, {"Grass.bmp", .3f}, {"null.bmp", 0}));
    f.put("Art/Model/unresolved.o3d", o3d(1, false, false, -1, {"absent.dds", 0}, {"", 0}));
    f.put("Art/Deck.sco", "[mesh]\ndeck.o3d\n[matl]\nGrass.bmp\n0\n[matl_alpha]\n1\n");
    f.put("Art/Screen.sco", "[mesh]\ndeck.o3d\n[matl]\nGrass.bmp\n0\n[matl_alpha]\n2\n"
                            "[alphascale]\nWetness\n[matl]\nGrass.bmp\n1\n[matl_allcolor]\n"
                            "1\n1\n1\n0\n0\n0\n0\n0\n0\n0\n0\n0\n0\n3\n");
    const Content c(f.root);
    Library lib(c);
    const auto bridge = lib.mesh("Art/Model/bridge.x");
    check(near(bridge->materials[0].diffuse[3], 1) && !bridge->materials[0].blend,
          "resolved X material with zero diffuse opacity takes texture alpha");
    const auto deck = lib.model("Art/Deck.sco")->instances().at(0);
    check(deck.authored && !Instance{}.authored, "distinguish authored submesh and generated geometry");
    check(deck.material(0).alpha_test && !deck.material(0).blend && near(deck.material(0).diffuse[3], 1) &&
          !deck.material(1).alpha_test && !deck.material(1).blend && near(deck.material(1).diffuse[3], 1),
          "textured O3D zero channels keep cutout and opaque occurrences visible");
    const auto screen = lib.model("Art/Screen.sco");
    const auto dry = screen->instances().at(0);
    const auto wet = screen->instances({{"wetness", .6f}}).at(0);
    check(near(dry.material(0).diffuse[3], 0) && wet.material(0).blend && near(wet.material(0).diffuse[3], .6f) &&
          near(wet.material(1).diffuse[3], 0) && near(wet.material(1).power, 3) &&
          near(deck.material(0).diffuse[3], 1), "model opacity rules override defaults per instance");
    f.put("Art/Controller.sco", "[mesh]\ndeck.o3d\n[matl]\nGrass.bmp\n0\n"
                              "[matl_transmap]\n\\S:0\n[alphascale]\nsignController_alphaScale\n"
                              "[matl_alpha]\n2\n");
    const auto controller = lib.model("Art/Controller.sco");
    const auto ready = controller->instances().at(0);
    check(ready.bindings[0].script_alpha_index == 0 && near(ready.material(0).diffuse[3], 1),
          "unassigned ICU400 opacity preserves script mask");
    check(near(controller->instances({{"signcontroller_alphascale", 0}}).at(0).material(0).diffuse[3], 0),
          "explicit screen opacity remains authoritative");
    const auto glass = lib.mesh("Art/Model/glass.o3d");
    f.put("Art/Model/paint.o3d", o3d(1, false, false, -1, {"Grass.bmp", .99f}, {"Grass.bmp", .3f}));
    f.put("Art/Paint.sco", "[mesh]\npaint.o3d\n[matl]\nGrass.bmp\n0\n"
                          "[matl_envmap]\nGrass.bmp\n10\n[matl_transmap]\n\n"
                          "[matl]\nGrass.bmp\n1\n[matl_envmap]\nGrass.bmp\n10\n"
                          "[matl_transmap]\n\n[matl_alpha]\n2\n");
    const auto paint = lib.model("Art/Paint.sco")->instances().at(0);
    check(near(paint.material(0).diffuse[3], 1) && !paint.material(0).blend &&
          near(paint.bindings[0].reflection, 10) && paint.material(1).blend &&
          near(paint.material(1).diffuse[3], .3f),
          "empty paint transparency map preserves gloss and explicit blending");
    f.put("Art/PaintLod.sco", "[mesh]\npaint.o3d\n[matl]\nGrass.bmp\n0\n"
                             "[matl_envmap]\nGrass.bmp\n1\n[matl_envmap_mask]\nGrass.bmp\n");
    const auto lod_paint = lib.model("Art/PaintLod.sco")->instances().at(0);
    check(near(lod_paint.material(0).diffuse[3], 1) && !lod_paint.material(0).blend &&
          !lod_paint.bindings[0].environment_mask.empty(), "masked distant paint stays opaque");
    check(near(glass->materials[0].diffuse[3], .3f) && glass->materials[0].blend &&
          near(glass->materials[1].diffuse[3], 0) && glass->materials[1].alpha_test,
          "partial opacity and invisible control planes preserved");
    const auto missing = lib.mesh("Art/Model/unresolved.o3d");
    check(near(missing->materials[0].diffuse[3], 0) && near(missing->materials[1].diffuse[3], 0),
          "unresolved and untextured O3D opacity preserved");
}

void sign_material_base(const Fixture& f) {
    f.put("Art/BacklitSign.sco", "[mesh]\none.o3d\n[matl]\nGrass.bmp\n0\n"
          "[matl_lightmap]\nGrass.dds\n\n[matl_freetex]\nGrass.dds\nScreen_Backlight\n");
    f.put("Art/AiSign.sco", "[mesh]\none.o3d\n[matl_change]\nGrass.bmp\n0\nlights_stand\n"
          "[matl_freetex]\nGrass.bmp\nRollband_Tex_V\n[texcoordtransY]\nOffset\n"
          "[matl_item]\n[matl_lightmap]\nGrass.bmp\n");
    Library library{Content(f.root)};
    const auto backlit=library.model("Art/BacklitSign.sco")->instances().at(0);
    check(backlit.bindings[0].texture_variable.empty() &&
          backlit.bindings[0].light_texture_variable=="screen_backlight",
          "free texture naming the light map keeps the albedo binding");
    const auto model=library.model("Art/AiSign.sco");
    for(float night : {0.f,1.f}) {
        const auto part=model->instances({{"lights_stand",night},{"offset",.25f}}).at(0);
        check(part.bindings[0].texture_variable=="rollband_tex_v" &&
              near(part.bindings[0].v_offset,.25f),"AI sign keeps base free texture in both light states");
        check(part.bindings[0].light_map.empty()==(night==0),"AI sign lighting selection");
    }
}

void configs(const Fixture& f) {
    f.put("Art/sample.bus", "[friendlyname]\nExample\nShuttle\nBlue\n[model]\nModel\\sample.cfg\n"
                             "[boundingbox]\n2\n8\n4\n0\n-1\n2\n");
    f.put("Art/Model/sample.cfg", R"(  [mesh]
documentation.o3d
[texttexture_enh]
Label
Example
128
32
0
100
200
255
3
2
[scripttexture]
256
64
[LOD]
0.2
[mesh]
one.o3d
[mesh_ident]
base
[viewpoint]
1
[newanim]
anim_trans
Shift
1
offset
1
delay
4
maxspeed
2
[mesh]
three.o3d
[animparent]
base
[visible]
Enabled
1
[mouseevent]
Button
[viewpoint]
2
[newanim]
origin_from_mesh
anim_rot
Angle
90
[matl]
Grass.bmp
0
[matl_alpha]
2
[alphascale]
Wet
[matl_noZwrite]
[matl_noZcheck]
[matl_texadress_clamp]
[matl_texadress_border]
-10
17
419
128
[useTextTexture]
0
[matl_transmap]
\S:1
[matl_change]
Grass.bmp
0
State
[matl_item]
[matl_texadress_clamp]
[matl_allcolor]
1
1
1
1
0
0
0
0
0
0
1
0.5
0
2
[matl]
Kübel.tga
0
[useScriptTexture]
0
[matl_lightmap]
Grass.bmp
Lamp
[LOD]
0
[mesh]
seven.o3d
[newanim]
anim_trans
Shift
2
origin_rot_y
90
)");
    f.put("Art/tree.sco", "[fixed]\n[tree]\nGrass.bmp\n4\n8\n1\n1\n[mesh]\none.o3d\n[onlyeditor]\n"
                          "[maplight]\n1\n2\n4\n0.5\n0.8\n1\n2.5\n[nomaplighting]\n");
    f.put("Art/editor.sco", "[onlyeditor]\n[mesh]\nbad.o3d\n");
    f.put("Art/failed.sco", "[mesh]\nprotected.o3d\n[mesh]\nmissing.o3d\n");
    f.put("Art/replaced.sco", "[mesh]\nprotected.o3d\n");
    f.put("Art/invalid.sco", "[mesh]\n");
    const Content c(f.root);
    Library library(c);
    auto model = library.model("art/sample.bus");
    check(library.model("Art/SAMPLE.BUS") == model && library.warnings().empty(), "model sharing");
    const auto& info = model->info();
    check(info.name == "Example Shuttle" && info.mesh_count == 3 && info.lod_thresholds.size() == 2, "bus and CFG");
    const auto threshold=info.lod_thresholds.front();
    check(info.lod_index(threshold)==0 && info.lod_index(std::nextafter(threshold,0.f))==1,
          "cached and sampled LOD use the exact authored threshold");
    check(info.bounds && near(info.bounds->minimum.z, -5) && near(info.bounds->maximum.y, 4), "OMSI bounds basis");
    check(info.text_textures.at(0).orientation == 3 && info.text_textures[0].grid == 2 &&
          info.script_textures.at(0) == std::pair{256, 64}, "texture slots");
    check(model->instances({}, 1, View::Cab).empty(), "script visibility");
    Numbers vars{{"shift", 9}, {"angle", 1}, {"enabled", .8f}, {"wet", .25f}, {"lamp", .3f}, {"state", 1}};
    const auto cabin = model->instances(vars, .2f, View::Cab);
    check(cabin.size() == 1 && cabin[0].mouse_event == "Button", "view mask and LOD boundary");
    const auto moved = cabin[0].transform.point({0, 2, 0});
    check(near(moved.x, 10) && near(moved.y, 1) && near(moved.z, 1), "parent and origin rotation");
    {
        // The shared rotation basis belongs to the model. The sampled
        // amount and parent transform may differ between two users of it.
        auto other=vars;
        other["angle"]=-.5f;
        const auto second=model->instances(other,.2f,View::Cab).at(0).transform;
        check(second.m!=cabin[0].transform.m &&
              model->instances(other,.2f,View::Cab).at(0).transform.m==second.m &&
              model->instances(vars,.2f,View::Cab).at(0).transform.m==cabin[0].transform.m,
              "interleaved model instances preserve independent rotations");
    }
    const auto& painted = cabin[0].material(0);
    check(painted.blend && near(painted.emissive.x, 1) && near(painted.power, 2), "selected material");
    check(cabin[0].bindings.at(0).text_index == 0 && cabin[0].bindings.at(0).script_alpha_index == 1 &&
          !cabin[0].bindings.at(0).depth_write && cabin[0].bindings.at(1).script_index == 0 &&
          near(cabin[0].bindings.at(1).light, .3f), "material bindings");
    check(cabin[0].bindings.at(0).depth_test,"noZcheck keeps the scene depth test");
    vars["state"] = 0;
    const auto base = model->instances(vars, 1, View::Cab);
    const auto& binding=base[0].bindings.at(0);
    check(!binding.clamp && binding.border==std::array<std::uint8_t,4>{255,17,0,128},
          "border bytes, clamp and BGRA order");
    check(cabin[0].bindings.at(0).clamp && !cabin[0].bindings.at(0).border,
          "material item overrides base border");
    check(near(base[0].material(0).diffuse[3], .25f) && near(base[0].mesh->materials[0].diffuse[3], 1),
          "instance opacity and shared geometry");
    Pose pose;
    const auto frame = model->animate(pose, .1f, vars, 1, View::Cab);
    check(near(frame.at(0).transform.m[12], .2f), "delay and maxspeed");
    check(near(model->animate(pose, .1f, vars, 1, View::Cab).at(0).transform.m[12], .4f), "pose history");
    vars["enabled"] = 0;
    check(model->animate(pose, .1f, vars, 1, View::Cab).empty(), "hidden animated mesh");
    vars["enabled"] = .8f;
    check(near(model->animate(pose, .1f, vars, 1, View::Cab).at(0).transform.m[12], .8f),
          "hidden animation advances parent pose history");
    {
        InstanceLayout layout;
        Pose cached,independent;
        std::vector<Instance> parts;
        auto inputs=vars;
        const auto sample=[&](bool refresh,float dt=.1f,View view=View::Cab,float ratio=1) {
            const auto expected=model->animate(independent,dt,inputs,ratio,view);
            auto result=model->animated_instances(layout,cached,dt,inputs,ratio,view);
            check(bool(result)==refresh,"animated layout replacement");
            if(result) parts=std::move(*result);
            check(parts.size()==expected.size() && layout.transforms().size()==parts.size(),
                  "animated layout visibility");
            for(std::size_t i=0;i<parts.size();++i)
                check(layout.transforms()[i].m==expected[i].transform.m &&
                      parts[i].mesh==expected[i].mesh && parts[i].mouse_event==expected[i].mouse_event &&
                      parts[i].bindings==expected[i].bindings && parts[i].materials==expected[i].materials,
                      "animated pose, painted materials and click event match live evaluation");
        };
        sample(true);
        sample(false);
        inputs["angle"]=.4f;
        sample(false,0);
        inputs["enabled"]=0;
        sample(true);
        sample(false);
        inputs["enabled"]=1;
        sample(true);
        inputs["wet"]=.75f;
        sample(true,0);
        inputs["state"]=1;
        sample(true);
        sample(true,.1f,View::Exterior);
        sample(true,.1f,View::Exterior,.1f);
        sample(true);
        cached=independent={};
        sample(false);
        rejected([&] { model->animated_instances(layout,cached,-1,inputs,1,View::Cab); },
                 "invalid animation step");
    }
    check(near(model->instances(vars, .1f).at(0).transform.m[13], 18), "far LOD and origin_rot_y");
    auto tree = library.model("Art/tree.sco");
    check(tree->info().tree && tree->info().fixed && tree->instances().size() == 1 &&
          tree->info().bounds->maximum.y == 6, "tree cards");
    const auto plant = tree->instances().at(0);
    const auto& cards = *plant.mesh;
    check(plant.material(0).alpha_test && !plant.material(0).double_sided && plant.bindings.at(0).clamp &&
          cards.parts.size() == 1 && cards.parts.at(0).index_count == 72, "clamped foliage");
    for (std::size_t i = 0; i < cards.indices.size(); i += 3) {
        const auto& a = cards.vertices.at(cards.indices.at(i));
        const auto& b = cards.vertices.at(cards.indices.at(i + 1));
        const auto& c = cards.vertices.at(cards.indices.at(i + 2));
        const auto face = normalized(cross(b.position - a.position, c.position - a.position));
        for (const auto& v : {a,b,c}) {
            check(near(length(v.normal),1) && dot(v.normal,face) > .3f && v.normal.y > 0,
                  "outward and upward tree normals");
            check(v.position.y < 6 || v.normal.y > .8f, "overhead canopy illumination");
            check(near(v.position.y, (1-v.v)*6) && (near(v.u,0) || near(v.u,1)), "tree UV continuity");
        }
    }
    for (int angle = 0; angle < 180; angle += 5) {
        const float a = static_cast<float>(angle) * std::numbers::pi_v<float> / 180;
        float extent = 0;
        for (const auto& v : cards.vertices)
            extent = std::max(extent, dot(v.position, {std::cos(a),0,std::sin(a)}));
        check(extent >= 3 * .866f && extent < 3.001f, "tree silhouette from every azimuth");
    }
    const auto light = tree->lights().at(0);
    check(light.kind == LightKind::Map && near(light.color.x, .5f) && near(light.position.y, 4) &&
          near(light.radius, 2.5f) && !tree->info().receives_map_light && tree->info().has_lights,
          "map light and surface flags");
    check(tree_transform(info, 1).m == Mat4{}.m, "non-tree transform");
    const auto first = tree_transform(tree->info(), 7);
    check(first.m == tree_transform(tree->info(), 7).m && first.m != tree_transform(tree->info(), 8).m,
          "repeatable tree size");
    for (unsigned i = 0; i < 100; ++i) {
        const auto matrix = tree_transform(tree->info(), i);
        const auto tip = matrix.point({0,6,0});
        check(tip.y >= 4 && tip.y <= 8 && near(length(matrix.point({6,0,0})), tip.y) &&
              near(length(matrix.point({})), 0), "grounded tree dimensions");
    }
    auto editor = library.model("Art/editor.sco");
    check(editor->instances().empty() && !editor->failed_mesh_count(), "editor-only suppression");
    auto failed = library.model("Art/failed.sco");
    check(failed->instances().empty() && failed->failed_mesh_count() == 2, "failed lazy submeshes");
    const auto warnings = library.warnings().size();
    check(failed->instances().empty() && library.warnings().size() == warnings, "failed submesh memoization");
    Library replacements(c);
    replacements.override_mesh("Art/Model/protected.o3d", cabin[0].mesh);
    check(replacements.model("Art/replaced.sco")->instances().at(0).mesh == cabin[0].mesh, "explicit replacement");
    rejected([&] { library.model("Art/invalid.sco"); }, "missing record argument");
    rejected([&] { model->animate(pose, -1, vars); }, "invalid animation step");
}

void seasons_and_config_variants(const Fixture& f) {
    f.put("Map/global.cfg", "[addseason]\n4\n0\n38\n[addseason]\n3\n38\n75\n[addseason]\n1\n76\n134\n"
                            "[addseason]\n2\n260\n323\n[addseason]\n5\n300\n303\n[addseason]\n3\n324\n370\n");
    f.put("Bad/global.cfg", "[addseason]\n2\n100\n");
    f.put("Texture/Oak.dds", dds("DXT1"));
    f.put("Texture/Fall/Oak.bmp", bmp());
    f.put("Texture/winter/Oak.tga", tga());
    f.put("Texture/Spring/OAK.bmp", bmp());
    f.put("Texture/Spring/Oak.dds", dds("DXT5"));
    f.put("Texture/Grass.bmp", bmp());
    f.put("Texture/Fall/Grass.bmp", bmp());
    f.put("Texture/WinterSnow/Grass.bmp", bmp());
    f.put("Texture/WinterSnowfall/Grass.bmp", bmp());
    f.put("Art/Nested.bus", "[model]\nModel\\Configuration\\Nested.cfg\n");
    f.put("Art/Model/Configuration/Nested.cfg",
          "[mesh]\none.o3d\n[matl_change]\nGrass.bmp\n0\n[matl_lightmap]\nGrass.bmp\n"
          "[newanim]\nanim_rot\nEmpty\n\nanim_rot\n\norigin_rot_x\n0\nanim_trans\nSlide\n2\n[visible]\nNoValue\n");
    f.put("Art/Invalid.bus", "[model]\nModel\\Configuration\\Invalid.cfg\n");
    f.put("Art/Model/Configuration/Invalid.cfg", "[mesh]\n");
    f.put("Art/Texture/night/Grass.bmp", bmp());
    f.put("Art/Night.sco", "\t[NightMapMode]\nexample\n[NightMapMode]\n2\n[mesh]\none.o3d\n");
    f.put("Art/Explicit.sco", "[mesh]\none.o3d\n[matl]\nGrass.bmp\n0\n[matl_nightmap]\nKübel.tga\n[nightmapmode]\n4\n");
    f.put("Art/Row.sco", "[groups]\n2\nBuildings\nRow House\n[new_attachment]\nattach_trans\n0\n-26\n0\n[nightmapmode]\n3\n");
    f.put("Art/Unknown.sco", "[nightmapmode]\n6\n[nightmapmode]\n[mesh]\none.o3d\n");
    f.put("Art/Scheduled.sco", "[NightMapMode]\n2\n[mesh]\none.o3d\n[matl_change]\nGrass.bmp\n0\nNightlightA\n"
                              "[matl_item]\n[matl_nightmap]\nKübel.tga\n[matl_alpha]\n2\n");
    Library lib{Content(f.root)};
    check(lib.season_for_day("Map", 0) == Season::WinterSnow &&
          lib.season_for_day("Map", 38) == Season::Winter &&
          lib.season_for_day("Map", 75) == Season::Summer &&
          lib.season_for_day("Map", 76) == Season::Spring &&
          lib.season_for_day("Map", 300) == Season::SummerDry &&
          lib.season_for_day("Map", 303) == Season::Autumn &&
          lib.season_for_day("Map", 366) == Season::Winter, "season range edges and overlap");
    rejected([&] { lib.season_for_day("Map", 367); }, "day of year");
    rejected([&] { lib.season_for_day("Bad", 100); }, "truncated [addseason]");
    const auto oak = "Texture/Oak.dds", grass = "Texture/Grass.bmp";
    check(lib.image(oak,Season::Summer) == lib.image(oak,Season::SummerDry) &&
          lib.image(oak,Season::WinterSnowfall) == lib.image("Texture/winter/Oak.tga") &&
          lib.image(oak,Season::Autumn) == lib.image("Texture/Fall/Oak.bmp") &&
          lib.image(oak,Season::Spring) == lib.image("Texture/Spring/Oak.dds") &&
          lib.image(grass,Season::Winter) == lib.image("Texture/Fall/Grass.bmp") &&
          lib.image(grass,Season::WinterSnow) == lib.image("Texture/WinterSnow/Grass.bmp") &&
          lib.image(grass,Season::WinterSnowfall) == lib.image("Texture/WinterSnowfall/Grass.bmp"),
          "seasonal DDS preference, extension changes, and fallback");
    rejected([&] { lib.seasonal_texture("../outside",Season::Winter); }, "cannot resolve");
    const auto nested = lib.model("Art/Nested.bus")->instances({{"slide",2}});
    check(nested.size() == 1 && near(nested[0].transform.m[12],4) &&
          near(nested[0].bindings.at(0).light,1), "nested CFG and partial optional arguments");
    rejected([&] { lib.model("Art/Invalid.bus"); }, "Invalid.cfg:1:");
    const auto night = lib.model("Art/Night.sco")->instances().at(0);
    check(night.bindings.at(0).night_map.filename() == "Grass.bmp" && !night.bindings[0].night_active &&
          night.bindings.at(0).night_mode==2,
          "automatic night texture");
    const auto school = lib.model("Art/Explicit.sco")->instances().at(0);
    check(school.bindings.at(0).night_map.filename()==u8"Kübel.tga" && school.bindings[0].night_mode==4,
          "explicit night texture takes precedence");
    check(lib.model("Art/Unknown.sco")->instances().at(0).bindings.at(0).night_mode==0,
          "optional invalid lighting schedule preserves next section");
    const auto scheduled=lib.model("Art/Scheduled.sco");
    const auto deferred=scheduled->instances().at(0);
    check(deferred.bindings.at(0).night_mode==2 && !deferred.bindings.at(0).night_active &&
          deferred.bindings.at(0).night_map.filename()==u8"Kübel.tga" && !deferred.material(0).blend,
          "static scenery defers only the night map");
    const auto off=scheduled->instances({{"nightlighta",0}}).at(0);
    const auto on=scheduled->instances({{"nightlighta",1}}).at(0);
    check((off.bindings.empty() || off.bindings[0].night_map.empty()) && !off.material(0).blend &&
          on.material(0).blend && on.bindings.at(0).night_mode==2 && !on.bindings.at(0).night_active,
          "explicit scenery state observes occupancy");
    const auto row = lib.model("Art/Row.sco");
    check(near(row->info().module_spacing.z,26),"attachment length");
    const auto facade = standin(row->info());
    check(facade && std::all_of(facade->vertices.begin(),facade->vertices.end(),[](const Vertex& v){
        return std::abs(v.position.z)<13.f;
    }),"row fits attachment pitch");
    const auto emission=standin_bindings(*facade,row->info().night_mode);
    check(std::any_of(emission.begin(),emission.end(),[](const MaterialBinding& b) {
        return b.night_mode==3 && length(b.night_emission)>0;
    }),"substitute uses declared night mode");
}

void parking(const Fixture& f) {
    f.put("Map/parklist_p.txt","Art\\Parked.sco\nArt\\Parked.sco\nArt\\Second.sco\n");
    f.put("Map/parklist_p_1.txt","Art\\Unavailable.sco\n");
    f.put("Map/parklist_p_2.txt","Art\\Shuttle_van.sco\n");
    f.put("Map/parklist_p_3.txt","Art\\Short_taxi.sco\n");
    f.put("Art/Shuttle_van.sco","[mesh]\nprotected.o3d\n[boundingbox]\n2.05\n5.71\n2.4\n0\n0\n1.2\n");
    f.put("Art/Short_taxi.sco","[mesh]\nprotected.o3d\n[boundingbox]\n1.51\n3.55\n1.38\n0\n0\n0.7\n");
    f.put("Art/Parked.sco","[model]\nModel\\Parked.cfg\n");
    f.put("Art/Model/Parked.cfg","[lod]\n0.2\n[mesh]\nmissing.o3d\n[lod]\n0\n[mesh]\none.o3d\n");
    f.put("Map/parklist_p_4.txt","Art\\Separate.sco\n");
    f.put("Art/Separate.sco","[lod]\n0.01\n[mesh]\none.o3d\n"
          "[mesh]\nthree.o3d\n[mesh]\nthree.o3d\n[mesh]\nthree.o3d\n[mesh]\nthree.o3d\n"
          "[lod]\n0\n[mesh]\none.o3d\n");
    f.put("Art/Second.sco","[mesh]\nthree.o3d\n");
    f.put("Art/Unavailable.sco","[mesh]\nprotected.o3d\n[boundingbox]\n1.67\n4.1\n1.4\n0\n0\n0.7\n");
    Library lib{Content(f.root)};
    ParkingLot original(lib,"Map"), substitutes(lib,"Map",true);
    check(original.instances(22,0,3,"",0).empty(), "empty parking");
    const auto first=lib.mesh("Art/Model/one.o3d"), second=lib.mesh("Art/Model/three.o3d");
    const auto separate=original.instances(22,0,3,"4",1);
    check(separate.size()==5 && separate.front().mesh==first &&
          std::ranges::count(separate,second,&Instance::mesh)==4,
          "parked body retains all four separate wheel meshes");
    unsigned weighted=0, occupied=0;
    for (int i=0; i<500; ++i) {
        const auto park=original.instances(22,i,3,"0",1).at(0).mesh;
        check(park==first || park==second, "ordinary parked car model");
        check(park==original.instances(22,i,3,"",1).at(0).mesh, "stable parked car");
        if (park==first) ++weighted;
        if (!original.instances(22,i,3).empty()) ++occupied;
    }
    check(weighted>270 && weighted<400 && occupied>250 && occupied<400, "weighted parking selection");
    check(!lib.model("Art/Parked.sco")->failed_mesh_count(), "skipped high-detail parking geometry");
    check(!original.instances(22,0,3,"1",1).empty(), "empty numbered list fallback");
    const auto replacement=substitutes.instances(22,0,3,"1",1).at(0);
    check(replacement.material(0).name=="car_paint" && replacement.mesh->indices.size()<1500 &&
          replacement.material(0).diffuse==substitutes.instances(22,0,3,"1",1).at(0).material(0).diffuse,
          "bounded parked standin and deterministic finish");
    float minimum=10;
    for (const auto& v:replacement.mesh->vertices) minimum=std::min(minimum,v.position.y);
    check(near(minimum,0), "parked standin wheel contact");
    std::shared_ptr<const Image> atlas;
    for(const auto* list:{"1","2","3"}) {
        const auto car=substitutes.instances(22,0,3,list,1).at(0);
        const auto& mesh=*car.mesh;
        check(mesh.parts.size()==3 && mesh.indices.size()<1080,"parked appearance budget");
        check((car.material(0).name=="taxi")==(*list=='3'),"taxi paint exemption");
        const auto& detail=car.material(2);
        const auto image=lib.image(detail.texture,Season::WinterSnow);
        if(!atlas) atlas=image;
        check(detail.name=="car_details" && image==atlas && image->width==512 && image->height==512,
              "shared parking atlas");
        Point3 hi{};
        float feet=10;
        for(const auto& v:mesh.vertices) {
            const auto& p=v.position;
            check(near(length(v.normal),1) && std::isfinite(v.u) && std::isfinite(v.v),"parked mesh quality");
            feet=std::min(feet,p.y);
            hi={std::max(std::abs(p.x),hi.x),std::max(p.y,hi.y),std::max(std::abs(p.z),hi.z)};
        }
        check(near(feet,0),"all parked wheels touch grade");
        if(*list=='1') check(near(hi.x,.895f) && near(hi.z,2.11f) && near(hi.y,1.4025f),
                             "parked collision envelope");
        for(const auto& section:mesh.parts) if(section.material==2)
            for(std::size_t j=0;j<section.index_count;++j) {
                const auto& v=mesh.vertices.at(mesh.indices.at(section.first_index+j));
                check(v.u>0 && v.u<1 && v.v>0 && v.v<1,"parked atlas margin");
            }
    }
    rejected([&] { original.instances(1,0,1,"",-1); }, "parking occupancy");
}

void font_and_standins(const Fixture& f) {
    f.put("Fonts/sample.oft", "[newfont]\nDemo\nColor.bmp\nAlpha.bmp\n1\n2\n[char]\n \n0\n1\n0\n"
          "[char]\nQ\n0\n73669\n0\n[char]\nA\n0\n2\n1\n");
    f.put("Fonts/partial.oft","[newfont]\nMask Only\nMissing.bmp\nAlpha.bmp\n2\n1\n"
          "[char]\n~\n2\n0\n0\n[char]\nX\n0\n2\n1\n[char]\nY\n0\n2\n10000\n"
          "[char]\n \n1\n4\n0\n");
    f.put("Fonts/Color.bmp", bmp()); f.put("Fonts/Alpha.bmp", bmp());
    const Content c(f.root);
    Library library(c);
    const auto a = library.glyph("demo", u'A'), space = library.glyph("Demo", u' ');
    check(a && space && a->advance == 4 && space->width == 1 && space->atlas == a->atlas, "OFT metrics");
    check(a->atlas->rgba[3] == 255 && a->atlas->rgba[7] == 0, "OFT opacity");
    check(!library.glyph("demo", u'Q') && !library.glyph("missing", u'Q'), "missing glyph");
    const auto partial=library.glyph("Mask Only",u'X'), adjustment=library.glyph("Mask Only",u'~');
    check(partial && adjustment && adjustment->width==0 && adjustment->advance==-1,
          "negative advance control");
    check(partial->atlas->width==4 && partial->atlas->height==3 && partial->atlas->rgba[0]==255 &&
          partial->atlas->rgba[3]==255 && partial->atlas->rgba.at(4*8+3)==0 &&
          !library.glyph("Mask Only",u'Y'),"white mask fallback and bounded transparent padding");
    ModelInfo info;
    check(!standin(info), "unclassified fallback");
    info.groups = {"Buildings", "Residential", "Small Standard"};
    auto house = standin(info);
    check(house && house->vertices.size() > 100, "residential fallback");
    const auto windows = standin_bindings(*house);
    check(windows.size() == house->materials.size() &&
          std::any_of(windows.begin(), windows.end(), [](const auto& binding) {
              return binding.night_emission.x > 0;
          }), "building window glow");
    for (const auto& v : house->vertices) check(near(length(v.normal), 1), "standin normals");
    using detail::SurfaceArt;
    bool plaster=false,roofed=false,sash=false,entry=false;
    for(const auto& section:house->parts) {
        const auto& m=house->materials.at(section.material);
        if(m.texture.empty()) continue;
        const auto day=library.image(m.texture);
        const auto winter=library.image(m.texture,Season::WinterSnowfall);
        check(day && winter && day==library.image(m.texture,Season::Autumn),
              "cached procedural scenery without external files");
        if(m.texture==detail::surface_key(SurfaceArt::Panes)) {
            sash=true;
            for(std::size_t i=0;i<section.index_count;++i) {
                const auto& v=house->vertices.at(house->indices.at(section.first_index+i));
                check(v.u>0 && v.u<1 && v.v>0 && v.v<1,"padded sash UV");
            }
        }
        entry|=m.texture==detail::surface_key(SurfaceArt::Entrance);
        plaster|=m.texture==detail::surface_key(SurfaceArt::Plaster);
        if(day!=winter) {
            roofed=true;
            check(winter==library.image(detail::surface_key(SurfaceArt::Snow)) &&
                  day==library.image(m.texture,Season::Winter),"snow only on covered roofs");
        }
    }
    check(plaster && roofed && sash && entry,"fitted house cladding, glazing and door");
    std::size_t storage=0;
    for(int face=0;face<=static_cast<int>(SurfaceArt::Entrance);++face) {
        const auto& key=detail::surface_key(static_cast<SurfaceArt>(face));
        const auto picture=library.image(key);
        storage+=picture->rgba.size();
        bool variation=false;
        for(std::size_t i=0;i<picture->rgba.size();i+=4) {
            if(picture->rgba[i+3]!=255) throw std::runtime_error("scenery opacity");
            variation|=picture->rgba[i]!=picture->rgba.front();
        }
        check(variation,"procedural scenery detail");
    }
    check(storage==5373952u && !detail::surface_image(":standin/other") &&
          detail::surface_variant(":standin/../file",true).empty(),"closed set and storage cap");
    info.groups = {"German Street Side", "Traffic Lights"};
    auto light = standin(info);
    check(light && light->materials[0].name == "signal_red", "signal material channel");
    check(standin_bindings(*light).empty(), "signals stay under controller ownership");
    for (const auto* stem:{"vz_vb_tempo30_m_mast","vz_vb_halte_s_mid","vz_vs_vorbei_r_m","vz_att_kinder_m",
                           "garage_1_sixpack","telefonzelle_1","glaskontainer_g","phonedistbox_1","ddr_busstop",
                           "rw_barrier_ft","rw_barrier_1","rw_barrier_pole_1m","rw_barrier_pole_2m",
                           "rw_barrier_light_r","rw_barrier_light_y","rw_heap_1","rw_heap_2","rw_digging",
                           "vz_att_baustelle_m","vz_vb_fahrzeuge_m","vz_vs_dir_sr","vz_vs_dir_sl",
                           "busstop_old_temp","busstop_column","wartehaus_ddr","timetable","timetablepole2x3",
                           "bagger","misc_subwaysign","ddr_zeichen_geschw30","ddr_zeichen_stop",
                           "ddr_zeichen_vorfahrt","ddr_zeichen_vorfahrtgew","ddr_zeichen_vorfahrtgew_abknl45",
                           "ddr_zeichen_vorfahrtstrasse_abknr45","vz_att_vorfahrt_m","vz_att_bue_besch_m",
                           "vz_att_vereng_r_m_mast","vz_vs_dir_s_mast"}) {
        ModelInfo prop;
        prop.groups={"Traffic Signs","Static Vehicles"};
        prop.source=std::string(stem)+".sco";
        const auto geometry=standin(prop);
        check(geometry && geometry->indices.size() > 12, "street furniture");
        for (const auto& v:geometry->vertices) check(near(length(v.normal),1),"street furniture normals");
        for (std::size_t i=0;i<geometry->indices.size();i+=3) {
            const auto& a=geometry->vertices.at(geometry->indices.at(i));
            const auto& b=geometry->vertices.at(geometry->indices.at(i+1));
            const auto& c=geometry->vertices.at(geometry->indices.at(i+2));
            check(dot(cross(b.position-a.position,c.position-a.position),a.normal)>0,"prop winding");
        }
        const auto name=prop.source.stem().string();
        if (name.starts_with("ddr_zeichen_") || name.starts_with("vz_att_")) {
            const auto blue_panel=std::any_of(geometry->materials.begin(),geometry->materials.end(),[](const auto& m) {
                return m.diffuse[2]-m.diffuse[0]>.3f;
            });
            check(!blue_panel,"no unrelated dead-end panel on "+name);
        }
        if (name.starts_with("ddr_zeichen_") || name.ends_with("_mast"))
            check(std::any_of(geometry->vertices.begin(),geometry->vertices.end(),[](const Vertex& v) {
                return v.position.y<-.1f;
            }),"grounded sign "+name);
        if (prop.source=="busstop_column.sco") {
            const auto bindings=standin_bindings(*geometry);
            check(bindings.size()==geometry->materials.size() &&
                  std::count_if(bindings.begin(),bindings.end(),[](const auto& item){
                      return item.text_index==0 && item.clamp && !item.depth_write;
                  })==1,"stop column timetable label");
            for(std::size_t j=0;j<bindings.size();++j) if(bindings[j].text_index==0)
                check(geometry->materials[j].blend && !geometry->materials[j].alpha_test,
                      "filtered stop label");
        }
    }
    for (const auto& part : light->parts) {
        if (part.material != 0) continue;
        const auto& lens = light->vertices.at(light->indices.at(part.first_index));
        check(near(lens.normal.z, 1) && std::abs(lens.position.z+.11f) < .02f, "lens direction and depth");
    }
    for (const Mesh* mesh : {light.get(),house.get()}) {
        for (std::size_t i=0; i<mesh->indices.size(); i+=3) {
            const auto& a=mesh->vertices.at(mesh->indices.at(i));
            const auto& b=mesh->vertices.at(mesh->indices.at(i+1));
            const auto& c=mesh->vertices.at(mesh->indices.at(i+2));
            check(dot(cross(b.position-a.position,c.position-a.position),a.normal)>0, "standin winding");
        }
    }
    info.surface = true;
    check(!standin(info), "no surface fallback");
}

void people(const Fixture& f) {
    Data data = o3d(1);
    data.byte(0x54);
    data.word(2);
    data.name("body"); data.word(3);
    for (unsigned i = 0; i < 3; ++i) { data.word(i); data.real(1); }
    data.name("arm"); data.word(3);
    for (unsigned i : {3u, 3u, 2048u}) { data.word(i); data.real(1); }
    f.put("People/Model/Skin.o3d", data);
    for (unsigned version:{4u,7u}) {
        const bool long_ids=version==7;
        Data weighted=o3d(version,long_ids);
        weighted.byte(0x54);
        weighted.word(1);
        weighted.name("body");
        weighted.word(2);
        for (unsigned i:{1u,2u}) {
            weighted.integer(i,long_ids?4:2);
            weighted.real(1);
        }
        f.put("People/Model/Skin"+std::to_string(version)+".o3d",weighted);
    }
    f.put("People/Model/Person.cfg", "[mesh]\nSkin.o3d\n[setbone]\nbody\n-11\n[setbone]\narm\n-7\n");
    f.put("People/Person.hum", "[model]\nModel\\Person.cfg\n[seatheight]\n0.7\n[humangeom]\n0.1\n1.4\n"
         "[links]\n0.1\n0\n0.8\n0.1\n0\n0.4\n0\n0.9\n0\n0\n1\n0.5\n0\n1\n0\n1.15\n0.8\n0\n1\n1\n0\n1\n"
         "[walk_param]\n1.3\n80\n1\n1\n0\n");
    const Content c(f.root);
    Library library(c);
    for (unsigned version:{4u,7u})
        check(library.mesh("People/Model/Skin"+std::to_string(version)+".o3d")->vertices.size()==4,
              "modern O3D uses short weight counts");
    auto model = library.model("People/Person.hum");
    const auto rig=model->human_rig();
    check(rig && rig->parts.size()==1 && rig->joints.linked && rig->joints.hip.y==.8f,
          "human bind geometry");
    const auto& part=rig->parts.front();
    check(part.rest.mesh==model->instances().at(0).mesh && part.bones.at("arm")==-7 &&
          part.skin && part.skin->bones.size()==2 && part.skin->bones[1].name=="arm" &&
          part.skin->bones[1].weights.at(0).index==3 && part.skin->bones[1].weights.at(0).amount==1,
          "rig maps skin weights to unposed vertices");
    const auto files=model->dependencies();
    check(!files.empty() && files[0].kind==Dependency::Kind::Mesh &&
          files[0].path.filename()=="Skin.o3d" && files[0].state==Dependency::State::Available,
          "rig dependencies");
    const auto rest = model->standing().at(0).mesh;
    check(model->info().stride == 1.3f && rest->vertices[3].position.y < .1f, "arm bind pose mapping");
    check(model->walk(.25f)[0].mesh == model->walk(-.75f)[0].mesh, "walking wrap");
    check(model->walk(.25f)[0].mesh != model->walk(.5f)[0].mesh, "walking cache keys");
    check(model->seated()[0].mesh->vertices[0].position.y < -.6f, "seated offset");
    check(model->instances()[0].mesh->vertices[3].position.y == 1, "bind pose preservation");
}

void terrain_lighting(const Fixture& f) {
    Library library(Content{f.root});
    const auto tree=library.model("Art/tree.sco");
    std::vector<GroundLamp> lights;
    append_ground_lamps(lights,*tree,Mat4::translation({10,50,15}));
    check(lights.size()==1 && near(lights[0].position.x,11) && near(lights[0].position.y,4) &&
          near(lights[0].position.z,17),"lamp height independent of terrain and object lift");
    const Point3 origin{120,0,-40};
    constexpr int col=149,row=104;
    const Point3 position{120+3*col-256,4,-40+512-3*row};
    lights={{position,{1,.5f,.25f},2}};
    auto image=bake_ground_light(lights,origin,256);
    check(image && image->width==256 && image->height==256,"ground irradiance raster");
    auto pixel=[&](int x,int z,int channel) {
        return image->rgba.at(static_cast<std::size_t>(4*(z*256+x)+channel));
    };
    check(pixel(col,row,0)==63 && pixel(col,row,1)==31 && pixel(col,row,2)==15 && pixel(col,row,3)==255,
          "inverse-square attenuation and byte truncation");
    check(pixel(col+1,row,0)==40 && pixel(col,row+1,0)==40 && pixel(col,255-row,0)==0,
          "axial symmetry and map orientation");
    lights.push_back({position,{1,.1f,0},8});
    image=bake_ground_light(lights,origin,256);
    check(pixel(col,row,0)==255 && pixel(col,row,1)==57,"saturated overlap");
    lights={{position+Point3{1e6f,0,0},{1,1,1},2}};
    check(!bake_ground_light(lights,origin,256),"out-of-range lamp");
    lights.assign(513,{position,{1,1,1},300});
    check(!bake_ground_light(lights,origin,256),"bake work bound");
    rejected([&]{(void)bake_ground_light(lights,{},0);},"invalid lightmap");
}

void scenery_time_inputs(const Fixture& f) {
    f.put("Art/Pulse.sco", "[mesh]\none.o3d\n[visible]\nRW_flash\n1\n");
    f.put("Art/Shift.sco", "[mesh]\none.o3d\n[newanim]\nanim_trans\nRW_flash\n1\n");
    f.put("Art/Lens.sco", "[mesh]\none.o3d\n[matl]\nGrass.bmp\n0\n[matl_lightmap]\nGrass.bmp\nrw_flash\n");
    f.put("Art/PulseLamp.sco", "[mesh]\none.o3d\n[interiorlight]\nrw_flash\n2\n255\n230\n200\n1\n0\n2\n");
    f.put("Art/Werbeuhr.sco", "[mesh]\none.o3d\n[newanim]\nanim_rot\nClock_Hand_Minute\n1\n");
    f.put("Art/Uhrenwuerfel.sco", "[mesh]\none.o3d\n[newanim]\nanim_rot\nClock_Hand_Hour\n1\n");
    f.put("Art/Haybale.sco", "[groups]\n1\nAgriculture\n[mesh]\nprotected.o3d\n[visible]\nsommerhalbjahr\n1\n");
    f.put("Art/Cows.sco", "[groups]\n1\nAnimals\n[mesh]\nprotected.o3d\n[visible]\nSommerhalbjahr\n1\n");
    f.put("Art/Hall.sco", "[mesh]\none.o3d\n[matl]\nGrass.bmp\n0\n[texcoordtransY]\nrolltreppe\n");
    f.put("Art/U-Bhf Ruhleben.sco","[mesh]\none.o3d\n[matl]\nGrass.bmp\n0\n[texcoordtransY]\nrolltreppe\n");
    f.put("Art/Shelter.sco", "[mesh]\none.o3d\n[matl_change]\nGrass.bmp\n0\nNightlightA\n"
                            "[matl_item]\n[matl_lightmap]\nGrass.bmp\n\n");
    Library library{Content(f.root)};
    Numbers vars;
    for(const auto* name : {"Art/Pulse.sco","Art/Shift.sco","Art/Lens.sco","Art/PulseLamp.sco"})
        check(library.model(name)->info().roadwork_flash,
              "roadwork affects visibility, animation, material or emitted light");
    check(!library.model("Art/Shelter.sco")->info().roadwork_flash,
          "independent light switches do not follow roadwork flashes");
    for (const auto* name : {"Art/Werbeuhr.sco","Art/Uhrenwuerfel.sco"}) {
        const auto model=library.model(name);
        const auto& info=model->info();
        check(info.scenery_updates && info.clock_hands && !info.summer_only && standin(info),"clock housing");
        check(scenery_time(vars,info,86400+900,1) && near(vars.at("clock_hand_hour"),7.5f) &&
              near(vars.at("clock_hand_minute"),90),"authored clock angles and wrap");
        const auto start=standin_attachments(info,0), after=standin_attachments(info,900);
        check(start.size()==(info.source.stem()=="Werbeuhr"?4:8) && start[0].mesh==after[0].mesh &&
              start[1].mesh==after[1].mesh && start[0].mesh!=start[1].mesh,"immutable clock hands");
        const auto up=start[0].transform.vector({0,1,0}), right=after[0].transform.vector({0,1,0});
        check(up.y>.39f && near(right.y,0) && near(right.x,up.y) &&
              after[1].transform.vector({0,1,0}).y>.39f,"clockwise quarter hour");
        for (const auto& piece : after)
            check(dot(piece.transform.vector({0,0,-1}),piece.transform.point({}))>0,"clock face direction");
    }
    for (const auto* name : {"Art/Haybale.sco","Art/Cows.sco"}) {
        const auto model=library.model(name);
        const auto& info=model->info();
        check(info.scenery_updates && info.summer_only && !info.clock_hands,"seasonal scenery");
        check(!scenery_time(vars,info,0,3) && scenery_time(vars,info,0,4) && scenery_time(vars,info,0,10),
              "April and October visibility");
        check(model->instances(vars).empty() && model->failed_mesh_count()==1,"seasonal substitute eligibility");
        const auto mesh=standin(info);
        check(mesh && !mesh->parts.empty() && standin_attachments(info,0).empty(),"farm scenery");
        float ymin=10;
        for (const auto& v : mesh->vertices) {
            check(near(length(v.normal),1) && std::isfinite(length(v.position)),"farm vertex");
            ymin=std::min(ymin,v.position.y);
        }
        check(std::abs(ymin)<.05f,"farm ground contact");
        check(!scenery_time(vars,info,0,11) && vars.at("sommerhalbjahr")==0,"November hiding");
        rejected([&] { scenery_time(vars,info,0,13); },"invalid scenery time");
    }
    for (const auto* name : {"Art/Hall.sco","Art/U-Bhf Ruhleben.sco"}) {
        const auto model=library.model(name);
        const auto& info=model->info();
        vars["nightlighta"]=0;
        const auto travel=info.source.stem()=="Hall"?.25f:.75f;
        check(scenery_time(vars,info,5,6) && near(model->instances(vars).at(0).bindings.at(0).v_offset,travel),
              "moving stair texture");
        vars["nightlighta"]=1;
        check(scenery_time(vars,info,5,6) && near(vars.at("rolltreppe"),0),"night escalator stop");
    }
    const auto shelter=library.model("Art/Shelter.sco");
    check(shelter->info().scenery_updates && !shelter->instances(vars).at(0).bindings.at(0).light_map.empty(),
          "shelter refreshes light map after sunset");
}

void scenery_visibility(const Fixture& f) {
    f.put("Art/Model/offset.x", R"(xof 0302txt 0032
        Mesh offset {
            3; 60;0;0;, 61;0;0;, 60;1;1;;
            1;3;0,1,2;;
        }
    )");
    f.put("Art/Bounded.sco", "[mesh]\none.o3d\n[mesh]\noffset.x\n[visible]\nmain_Red\n1\n");
    f.put("Art/MapLamp.sco", "[mesh]\none.o3d\n[maplight]\n60\n0\n0\n1\n1\n1\n10\n");
    f.put("Art/Unbounded.sco", "[mesh]\none.o3d\n[newanim]\nanim_trans\nShift\n1\n");
    Library library{Content(f.root)};
    const auto model = library.model("Art/Bounded.sco");
    const auto bound = model->scenery_bounds();
    check(bound && bound->maximum.x >= 60 && bound->minimum.x <= 1,
          "conservative bounds include hidden geometry far from the origin");
    const auto lamp = library.model("Art/MapLamp.sco")->scenery_bounds();
    check(lamp && lamp->maximum.x >= 90, "offscreen map light includes its illumination radius");
    check(!library.model("Art/Unbounded.sco")->scenery_bounds(),
          "unknown animation envelope defers rejection");
    for (int phase = -1; phase <= 12; ++phase) {
        const auto vars = road_signal_variables(phase, 0);
        check(vars.at("main_red") == (phase >= 0 && phase <= 5) &&
              vars.at("main_green") == (phase == 6 || phase == 7) &&
              vars.at("main_yellow") == ((phase >= 3 && phase <= 5) || (phase >= 8 && phase <= 11)) &&
              vars.at("supp_green") == (phase == 1 || phase == 4 || phase == 7),
              "UK LED signal controller phase channels");
        check(model->instances(vars).size() == (vars.at("main_red") != 0.f ? 2u : 1u),
              "authored signal lens visibility");
    }
    check(road_signal_variables(8, .5f).at("main_yellow") == 0 &&
          road_signal_variables(8, .8f).at("main_yellow") == 1,
          "flashing amber has both states");
}

void particles(const Fixture& f) {
    f.put("Art/Emitter.sco",
          "[smoke]\n1\n3\n2\n0\n1\n0\nExhaustVelocity\n0\nRate\n2\n1\n0\n.5\n1\n.8\n10\n.4\n.5\n.6\n"
          "[particle_emitter]\n-1\n0\n2\n0\n0\n2\n--PS_veloc_constvar--\n2\n1\n"
          "--PS_freq--\n10\n0\n--PS_livetime--\n2\n0\n--PS_emitter_livetime--\n.5\n0\n"
          "--PS_brakefactor--\n1\n0\n--PS_g--\n0\n0\n--PS_size_start--\n1\n0\n--PS_size_grow--\n-.2\n0\n"
          "--PS_alpha_initial--\n.8\n0\n--PS_alpha_final--\n.4\n0\n--PS_RGB--\n1\n0\n.5\n0\n.2\n0\n"
          "--PS_calcdist--\n49\n--PS_emissive--\n--PS_bitmap--\nlight.bmp\n0\n"
          "[particle_emitter]\n-1\n0\n2\n0\n0\n1\n[PS_attachTo]\n1\n0\n0\n"
          "[particle_emitter]\n0\n0\n0\n0\n0\n1\n--PS_instExplosion_partcount--\n500\n20\n"
          "[particle_emitter]\n0\n0\n0\n0\n0\n1\n--PS_HSV--\n80\n0\n.8\n0\n1\n0\n"
          "[smoke]\n0\n1\n[mesh]\none.o3d\n");
    Library library{Content(f.root)};
    const auto model=library.model("Art/Emitter.sco");
    const auto& list=model->info().emitters;
    check(list.size()==5 && model->info().mesh_count==1 && !library.warnings().empty(),
          "bad smoke record cannot swallow following mesh");
    check(!list[2].supported() && !list[3].supported() && !list[4].supported(),"unsupported secondary emitters");
    const auto& legacy=list[0];
    check(legacy.supported() && legacy.speed.mean.variable=="exhaustvelocity" &&
          legacy.frequency.mean.variable=="rate" && near(length(legacy.position-Point3{1,2,3}),0) &&
          near(legacy.direction.z,1) && near(legacy.alpha_end.mean.constant,0),"legacy axes and reserved slot");
    const auto& modern=list[1];
    check(modern.supported() && modern.constant_spread && modern.emissive && modern.distance==49 &&
          modern.duration.mean.constant==.5f && modern.alpha_end.mean.constant==.4f &&
          modern.direction.y==1 && modern.growth.mean.constant==-.2f,"modern particle ranges");

    const auto smoke=std::span(list).first(1);
    const auto jet=std::span(list).subspan(1);
    const Numbers vars{{"exhaustvelocity",2.f},{"rate",2.f}};
    ParticleSystem system;
    system.begin(.5f,{},{});
    system.emit(smoke,{},Mat4{},0);
    check(system.particles().empty(),"missing control is zero");
    system.begin(.5f,{},{});
    system.emit(smoke,vars,Mat4{},0);
    system.emit(smoke,vars,Mat4{},0);
    check(system.particles().size()==1,"one update per source");
    const auto p=system.particles().front();
    const auto age=(p.position.z-3)*.5f;
    check(age>=0 && age<=.5f && near(p.position.y,2) && near(p.velocity.z,2) &&
          near(p.radius,(.5f+age)*.5f) && near(p.opacity,.8f*(1-age*.5f)) &&
          near(length(p.color-Point3{.4f,.5f,.6f}),0) && !p.emissive,"smoke growth and fade");
    system.begin(0.f,{},{});
    system.emit(smoke,vars,Mat4{},0);
    check(system.particles().size()==1 && system.particles().front().position.z==p.position.z,"paused particles");
    system.begin(.5f,{},{});
    system.emit(smoke,vars,Mat4::translation({7,0,0}),0);
    check(system.particles().size()==2 && near(system.particles()[0].position.x,1) &&
          near(system.particles()[0].position.z,p.position.z+1) && system.particles()[1].position.x>1,
          "detached smoke and interpolated spawn");
    system.begin(2,{},{});
    check(system.particles().empty(),"expired particles");
    system.clear();
    system.begin(.5f,{},{});
    system.emit(jet,{},Mat4::translation({60,0,0}),1);
    check(system.particles().empty(),"authored distance limit");
    system.emit(jet,{},Mat4{},1);
    check(system.particles().size()==5,"authored constant rate");
    for (const auto& q:system.particles()) {
        check(q.emissive && near(length(q.velocity-Point3{0,2,0}),1) && near(q.color.z,.2f) &&
              q.radius>=.45f && q.radius<=.5f && q.opacity>=.7f && q.opacity<=.8f,"emissive cone");
    }
    system.begin(.5f,{},{});
    system.emit(jet,{},Mat4{},1);
    check(system.particles().size()==5,"exhausted emitter duration");
    system.begin(6,{},{});
    check(system.particles().empty(),"discard seek history");
    rejected([&]{system.begin(-1,{},{});},"invalid particle input");
    rejected([&]{system.begin(0,{},{0,std::numeric_limits<float>::infinity(),0});},"invalid particle input");

    std::array<Emitter,1> source;
    auto& outlet=source.front();
    outlet.frequency.mean.constant=1;
    outlet.lifetime.mean.constant=10;
    outlet.size.mean.constant=1;
    outlet.drag.mean.constant=.95f;
    outlet.gravity.mean.constant=1;
    ParticleSystem a,b;
    const Point3 wind{7,0,-2};
    for(auto* field:{&a,&b}) {
        field->begin(1,{},wind);
        field->emit(source,{},Mat4{},13,{3,0,0});
        check(field->particles().size()==1,"wind initialization");
    }
    a.begin(.75f,{},wind);
    for (int i=0;i<3;++i) b.begin(.25f,{},wind);
    const auto& left=a.particles()[0];
    const auto& right=b.particles()[0];
    check(left.velocity.x>3 && left.velocity.x<7 && left.position.y<0 && left.position.z<0 &&
          near(length(left.position-right.position),0) && near(length(left.velocity-right.velocity),0) &&
          near(left.opacity,right.opacity),"constant wind and gravity are stable under time subdivision");
    system.clear();
    system.begin(0.f,{},{});
    system.emit(source,{},Mat4{},33,{},true);
    check(system.particles().size()==5,"startup scenery history bounded to five seconds");
    system.clear();
    system.begin(1,{},{});
    outlet.frequency.mean.constant=1e30f;
    for (unsigned i=0; i<30; ++i) {
        system.emit(source,{},Mat4{},i);
        if (i==0) check(system.particles().size()==100,"per-source burst bound");
    }
    check(system.particles().size()==ParticleSystem::max_particles,"particle pool bound");
}

void chimney_standins() {
    for (const auto* stem:{"Haus02c","DDR_Falkensee_Schlosserei","DDR_House_m_10","DDR_Memorial",
                           "DDR_Barn_04","DDR_Storage_01","DDR_ConcreteBarracks45-2","DDR_Chimney"}) {
        ModelInfo info;
        info.groups={"Buildings"};
        if (std::string_view(stem)=="DDR_House_m_10") info.groups={"Buildings","Residential DDR","Medium"};
        info.source=std::string(stem)+".sco";
        const std::string_view name=stem;
        Emitter p;
        p.frequency.mean.constant=6;
        p.position={0,10,0};
        if (name=="DDR_Falkensee_Schlosserei") p.position={14.65f,7.4f,-3.96f};
        else if (name=="DDR_House_m_10") p.position={0,12.f,-10.1f};
        else if (name=="DDR_Memorial") {
            p.position={5.25f,2.85f,.8f};
            p.emissive=true;
            info.emitters.push_back(p);
            p.position.y+=.05f;
            p.emissive=false;
        }
        info.emitters.push_back(p);
        const auto mesh=standin(info);
        const bool expected=name=="Haus02c" || name=="DDR_Falkensee_Schlosserei" ||
                            name=="DDR_House_m_10" || name=="DDR_Memorial";
        check(mesh && standin_supports_emitters(*mesh,info)==expected,"supported chimney "+info.source.string());
        info.emitters.front().position.x+=2;
        check(!standin_supports_emitters(*mesh,info),"no disconnected plumes");
        for (std::size_t i=0;i<mesh->indices.size();i+=3) {
            const auto& a=mesh->vertices.at(mesh->indices.at(i));
            const auto& b=mesh->vertices.at(mesh->indices.at(i+1));
            const auto& c=mesh->vertices.at(mesh->indices.at(i+2));
            check(dot(cross(b.position-a.position,c.position-a.position),a.normal)>0,"building winding");
        }
    }
}

void rail_turnout(const Fixture& f) {
    const auto segment=[](float at_x,float at_z,float heading,float radius,float distance) {
        return "[path]\n"+std::to_string(at_x)+'\n'+std::to_string(at_z)+"\n.449\n"+std::to_string(heading)+
            '\n'+std::to_string(radius)+'\n'+std::to_string(distance)+"\n0\n0\n2\n2.5\n2\n0\n";
    };
    for (const float side:{-1.f,1.f}) {
        const auto name=side>0?"Art/EW190_R_test.sco":"Art/EW190_L_test.sco";
        const auto spec="[groups]\n2\nRailroad\nTrack\n[switch]\n2\n"+segment(0,0,0,0,10)+
            segment(0,10,0,0,17.01f)+"[third_rail]\n"+std::to_string(-side*1.57f)+
            "\n.135\n1\n800\n0\n.051\n"+segment(0,0,0,190*side,21)+segment(1.159f*side,20.957f,6.333f*side,0,6);
        f.put(name,spec);
        Library library{Content(f.root)};
        auto info=library.model(name)->info();
        check(info.turnout.size()==4 && near(info.turnout[1].conductor,-side*1.57f) &&
              near(info.turnout[3].heading,side*.11053f),"turnout metadata");
        const auto mesh=standin(info);
        check(mesh && mesh->indices.size()<4500,"turnout budget");
        bool entrance=false,straight=false,branch=false,conductor=false;
        for (const auto& v:mesh->vertices) {
            const auto p=v.position;
            check(near(length(v.normal),1) && std::isfinite(length(p)) && p.y>=-.001f && p.y<.74f,
                  "switch geometry bounds");
            if (near(p.y,.449f) && near(p.x,.788f)) {
                entrance|=near(p.z,0);
                straight|=near(p.z,27.01f);
            }
            branch|=near(p.y,.451f) && std::abs(p.x-2.60f*side)<.04f && std::abs(p.z-26.84f)<.05f;
            conductor|=near(p.y,.729f) && near(p.x,-side*1.641f) && near(p.z,27.01f);
        }
        check(entrance && straight && branch && conductor,"both running lines and conductor reach exits");
        for (std::size_t i=0;i<mesh->indices.size();i+=3) {
            const auto& a=mesh->vertices.at(mesh->indices.at(i));
            const auto& b=mesh->vertices.at(mesh->indices.at(i+1));
            const auto& c=mesh->vertices.at(mesh->indices.at(i+2));
            check(dot(cross(b.position-a.position,c.position-a.position),a.normal)>0,"turnout winding");
        }
        info.turnout[2].start.z=7;
        check(!standin(info),"unsupported discontinuous turnout");
    }
}

void rail_scenery() {
    ModelInfo info;
    info.groups={"Railroad","Track"};
    info.light_positions={{-.21f,5.131f,-.05f},{.21f,5.131f,-.05f},{-.21f,4.611f,-.05f}};
    for (const auto* stem : {"prellbock","ra11","oberleitung_aufhaengung","oberleitung_turmmast",
                             "oberleitung_gittermast","oberleitung_gittermast_lang","sv_esig_3l",
                             "hs64_andreaskreuz_elektro","s-bahn_stromschienentraeger_l",
                             "s-bahn_stromschienenauflauf_r","klp_stromschienentraeger_r",
                             "klp_stromschienenauflauf_l"}) {
        info.source=std::string(stem)+".sco";
        const auto mesh=standin(info);
        check(mesh && !mesh->parts.empty(),std::string("missing rail support ")+stem);
        for (const auto& vertex : mesh->vertices) {
            check(near(length(vertex.normal),1) && std::isfinite(length(vertex.position)),"rail support vertices");
            const auto p=vertex.position;
            const auto name=std::string_view(stem);
            if (name=="s-bahn_stromschienentraeger_l")
                check(p.x < -1.4f && p.x > -1.76f && p.y <= .73f,"third-rail support profile");
            if (name=="klp_stromschienentraeger_r")
                check(p.x > .93f && p.x < 1.3f && p.y <= .71f,"narrow rail support profile");
            if (name=="oberleitung_aufhaengung")
                check(p.y >= 6.34f && p.y <= 8.48f,"contact wire height");
            if (name.find("auflauf")!=name.npos) check(p.z <= 0 && p.z >= -1.53f,"ramp extension");
        }
        for (std::size_t i=0;i<mesh->indices.size();i+=3) {
            const auto& a=mesh->vertices.at(mesh->indices.at(i));
            const auto& b=mesh->vertices.at(mesh->indices.at(i+1));
            const auto& c=mesh->vertices.at(mesh->indices.at(i+2));
            check(dot(cross(b.position-a.position,c.position-a.position),a.normal)>0,"rail support winding");
        }
        if (std::string_view(stem)=="sv_esig_3l") {
            info.light_positions.push_back(info.light_positions.front());
            check(standin(info)->indices.size()==mesh->indices.size(),"shared signal aperture");
        }
    }
    info.source="EW190_L_S49_0_0.sco";
    check(!standin(info),"no invented turnout alignment");
}

void lights_and_liveries(const Fixture& f) {
    f.put("Art/Model/fixture.cfg", R"([CTC]
Body color
Texture\Repaints
0
[CTCTexture]
Shell
Grass.bmp
[CTCTexture]
Windows
Kübel.tga
[mesh]
one.o3d
[newanim]
anim_trans
button
0.2
[matl_change]
Grass.bmp
0
lamp
[matl_item]
[matl_nightmap]
Grass.bmp
[matl_item]
[matl_alpha]
1
[matl]
Grass.bmp
0
[matl_lightmap]
Kübel.tga
glow
[matl_lightmap]
Grass.bmp
deck
[matl_lightmap]
Kübel.tga
cab
[matl_lightmap]
Grass.bmp
lower
[light_enh_2]
1
3
2
0
1
0
0
0
1
0
0
255
100
0
0.1
40
100
lamp
2
0.15
1
1
0.06
Grass.bmp
[interiorlight]
glow
2
255
230
200
1
0
2
[spotlight]
1
2
0.5
0
1
0
255
255
255
100
25
60
)");
    f.put("Art/Texture/Repaints/One.CTI", "[item]\nBlue\nshell\nskin.bmp\n[setvar]\nMirror\n1\n"
                                        "[item]\nBlue\nwindows\nGlass\\layer.tga\n");
    f.put("Art/Texture/Repaints/Skin.bmp", bmp());
    f.put("Art/Texture/Repaints/glass/Layer.tga", tga());
    f.put("Art/Model/exterior.cfg", "[mesh]\none.o3d\n[viewpoint]\n1\n[visible]\nenabled\n1\n"
          "[newanim]\nanim_trans\nslide\n.2\n");
    const Content c(f.root);
    Library lib(c);
    const auto model = lib.model("Art/Model/Fixture.cfg");
    const auto& items = model->liveries();
    check(items.size() == 1 && items[0].textures.size() == 2 && items[0].group == "Body color" &&
          items[0].variables.at("mirror") == 1, "CTI material and variable grouping");
    Numbers vars{{"lamp", 1}, {"button", 1}, {"glow", .5f}};
    {
        LightLayout layout;
        auto controls=vars;
        auto compare=[&](const auto& selected,float ratio,View view) {
            const auto actual=selected->sample_lights(layout,controls,ratio,view);
            const auto expected=selected->lights(controls,ratio,view);
            check(actual.size()==expected.size(),"light layout count");
            for(std::size_t i=0;i<actual.size();++i)
                check(actual[i].position==expected[i].position && actual[i].direction==expected[i].direction &&
                      actual[i].kind==expected[i].kind && actual[i].intensity==expected[i].intensity &&
                      actual[i].texture==expected[i].texture,"light attachment, switch and sampling order");
        };
        compare(model,1,View::AI);
        controls["wheel_rot"]=1;
        compare(model,1,View::AI);
        controls["button"]=.6f;
        compare(model,1,View::AI);
        controls.erase("lamp");
        compare(model,1,View::AI);
        controls["glow"]=1;
        compare(model,1,View::AI);
        f.put("Art/Model/Levels.cfg","[lod]\n.2\n[mesh]\none.o3d\n[viewpoint]\n1\n"
              "[maplight]\n1\n2\n4\n.5\n.8\n1\n2.5\n[lod]\n0\n[mesh]\none.o3d\n");
        const auto levels=lib.model("Art/Model/Levels.cfg");
        compare(levels,1,View::Exterior);
        compare(levels,.1f,View::Exterior);
        compare(levels,1,View::Exterior);
        compare(levels,1,View::AI);
        compare(model,1,View::AI);
    }
    {
        InstanceLayout pose;
        auto initial=model->road_instances(pose,vars,1);
        check(initial && initial->size()==1 && initial->front().bindings[0].night_active,
              "first road sample publishes selected materials");
        auto controls=vars;
        controls["button"]=.25f;
        check(!model->road_instances(pose,controls,1) && pose.transforms().size()==1 &&
              pose.transforms()[0].m==model->instances(controls,1,View::AI).at(0).transform.m &&
              pose.transforms()[0].m!=initial->front().transform.m,
              "road animation updates without replacing paint");
        controls["lamp"]=0;
        auto change=model->road_instances(pose,controls,1);
        check(change && !change->front().bindings[0].night_active,
              "road material selector invalidates cached lamp state");
        controls["deck"]=1;
        change=model->road_instances(pose,controls,1);
        check(change && change->front().bindings[0].extra_light_maps.size()==1,
              "road extra light channel is part of the material key");
        controls.erase("deck");
        change=model->road_instances(pose,controls,1);
        check(change && change->front().bindings[0].extra_light_maps.empty(),
              "road materials distinguish missing channels");
        const auto exterior=lib.model("Art/Model/exterior.cfg");
        controls["enabled"]=1;
        change=exterior->road_instances(pose,controls,1);
        check(change && change->empty(),"changing road model drops old materials");
        change=exterior->road_instances(pose,controls,1,View::Exterior);
        check(change && change->size()==1,"service exterior fallback replaces empty AI view");
        controls["slide"]=.75f;
        check(!exterior->road_instances(pose,controls,1,View::Exterior) &&
              pose.transforms().size()==1 && pose.transforms()[0].m==
              exterior->instances(controls).at(0).transform.m,"animated exterior fallback pose");
        const auto stopped=pose.transforms()[0];
        auto second=controls;
        second["slide"]=-1;
        check(exterior->instances(second).at(0).transform.m!=stopped.m &&
              !exterior->road_instances(pose,controls,1,View::Exterior) &&
              pose.transforms()[0].m==stopped.m,"stationary pose survives another actor's sample");
        controls.erase("slide");
        check(!exterior->road_instances(pose,controls,1,View::Exterior) &&
              pose.transforms()[0].m!=stopped.m &&
              pose.transforms()[0].m==exterior->instances(controls).at(0).transform.m,
              "missing motion channel restores the original pose");
        controls["enabled"]=0;
        change=exterior->road_instances(pose,controls,1,View::Exterior);
        check(change && change->empty() && pose.transforms().empty(),"visibility updates road layout");
    }
    const auto lamps = model->lights(vars);
    check(lamps.size() == 3 && lamps[0].kind == LightKind::Flare && lamps[0].cone &&
          lamps[0].texture.filename() == "Grass.dds" && lamps[0].intensity == 2, "flare");
    check(near(lamps[0].position.x, 1.2f) && near(lamps[0].position.y, 2) &&
          near(lamps[0].position.z, 3) && near(lamps[0].direction.z, 1), "light attachment");
    check(lamps[1].kind == LightKind::Interior && near(lamps[1].intensity, .5f) &&
          lamps[2].kind == LightKind::Spot && lamps[2].radius == 100 && lamps[2].outer_deg == 60, "lighting types");
    const auto on = model->instances(vars).at(0);
    check(on.bindings[0].night_active && on.bindings[0].light_map.empty(), "active material snapshot");
    vars["lamp"] = 2;
    check(model->instances(vars).at(0).material(0).alpha_test, "second material state");
    vars["lamp"] = 0;
    auto item = model->instances(vars).at(0);
    check(!item.bindings[0].night_active && near(item.bindings[0].light, .5f), "base light map");
    check(item.bindings[0].extra_light_maps.empty(),"extra maps begin unlit");
    vars["deck"]=.5f;
    vars["cab"]=.499f;
    vars["lower"]=1;
    item=model->instances(vars).at(0);
    check(item.bindings[0].extra_light_maps.size()==2 &&
          item.bindings[0].extra_light_maps[0].filename()=="Grass.dds","independent lamp switches");
    vars["cab"]=.75f;
    item=model->instances(vars).at(0);
    check(item.bindings[0].extra_light_maps.size()==3 &&
          item.bindings[0].extra_light_maps[1].filename()==u8"Kübel.tga","ordered switched light maps");
    LiveryCache paints;
    auto cached=item;
    paints.apply(cached,items[0]);
    apply_livery(item, items[0]);
    check(cached.materials==item.materials && cached.bindings==item.bindings,
          "precomputed paint channels match original livery rules");
    for (float lamp : {1.f,2.f,0.f}) {
        vars["lamp"]=lamp;
        vars["cab"]=1-lamp;
        auto animated=model->instances(vars).at(0);
        auto reference=animated;
        paints.apply(animated,items[0]);
        apply_livery(reference,items[0]);
        check(animated.materials==reference.materials && animated.bindings==reference.bindings,
              "cached paint preserves changing lamps and material states");
    }
    check(item.bindings[0].extra_light_maps[0].filename()=="Skin.bmp" &&
          item.bindings[0].extra_light_maps[1].filename()=="Layer.tga","livery changes the lit decks");
    check(item.material(0).texture.filename() == "Skin.bmp" && item.material(1).texture.filename() == "Layer.tga" &&
          item.bindings[0].light_map.filename() == "Layer.tga", "livery replaces texture channels");
    check(item.mesh->materials[0].texture.filename() == "Grass.dds", "livery preserves shared mesh");
}

void city_furniture(const Fixture& f) {
    f.put("Art/obj_TL_car3_pole.sco",R"([groups]
1
DBC Objects
[light_enh_2]
0.44
0
0.311
1
0
0
0
0
1
0
0
255
0
0
0.22
40
100
red
1
0.02
0
0
0.1
[mesh]
Missing.o3d
)");
    const Content content(f.root);
    Library lib(content);
    auto model=lib.model("Art/obj_TL_car3_pole.sco");
    auto info=model->info();
    check(info.signal_lenses.size()==1 && near(info.signal_lenses.front().position.x,.44f) &&
          near(info.signal_lenses[0].position.y,.311f) && near(info.signal_lenses[0].direction.x,1),
          "traffic signal position and direction");
    info.signal_lenses.push_back({{.44f,0,0},{1,0,0},"yellow"});
    info.signal_lenses.push_back({{.44f,-.311f,0},{1,0,0},"green"});
    const auto verify=[&]() {
        auto m=standin(info);
        check(m && !m->indices.empty() && m->indices.size()<=9000,"street mesh "+info.source.string());
        for(const auto& p:m->parts) check(p.material<m->materials.size() &&
            p.first_index+p.index_count<=m->indices.size(),"street primitive range");
        for(std::size_t i=0;i<m->indices.size();i+=3) {
            const auto& a=m->vertices.at(m->indices[i]);
            const auto& d=m->vertices.at(m->indices[i+1]);
            const auto& c=m->vertices.at(m->indices[i+2]);
            check(near(length(a.normal),1) && std::isfinite(length(a.position)) &&
                  dot(cross(d.position-a.position,c.position-a.position),a.normal)>0,
                  "street winding "+info.source.string());
        }
        return m;
    };
    auto signal=verify();
    std::size_t lenses=0;
    for(const auto& p:signal->parts) {
        const auto& name=signal->materials.at(p.material).name;
        if(!name.starts_with("signal_")) continue;
        const auto& v=signal->vertices.at(signal->indices.at(p.first_index));
        check(near(v.position.x,.44f) && v.normal.x>.999f,"signal aperture faces emitting axis");
        ++lenses;
    }
    check(lenses==3 && standin_bindings(*signal).empty(),"traffic phases are independent");
    const auto red=standin_signal_color(info,"signal_red");
    check(near(red.x,2) && near(red.y,0) && near(red.z,0) &&
          near(length(standin_signal_color(info,"unlit")),0),"emission follows enhanced light RGB");
    const auto green=standin_signal_color(info,"signal_green");
    check(green.y>1 && green.x<.1f,"ordinary signal color default");
    info.signal_lenses.front().position.y=200;
    check(!standin(info),"implausible signal offset");
    info.signal_lenses={{{.458f,-.014f,-.104f},{1,0,0},"walk"},
                        {{.458f,-.014f,-.104f},{1,0,0},"dontwalk"}};
    verify();
    info.signal_lenses={{{.44f,0,0},{1,0,0},"green_arrow",{.05f,1,.1f}}};
    for(const auto side:{-1.f,1.f}) {
        info.source=side<0?"obj_TL_car5La_bar.sco":"obj_TL_car5Ra_bar.sco";
        const auto arrow=verify();
        float tip=0;
        for(const auto& p:arrow->parts) if(arrow->materials[p.material].name=="signal_green") {
            for(std::size_t i=p.first_index;i<std::size_t(p.first_index)+p.index_count;++i) {
                const auto q=arrow->vertices[arrow->indices[i]].position;
                if(near(q.y,0)) tip=q.z;
            }
        }
        check(near(tip,side*.109f),"turn arrow follows plate direction");
    }
    info.groups={"Objekte","Ampeln"};
    info.source="2_ampel_bus_zweifach_schraegR.sco";
    info.signal_lenses={{{0,.995f,-.04f},{0,0,-1},"red",{.98f,.98f,1}},
                        {{0,.7f,-.04f},{0,0,-1},"green",{.98f,.98f,1}}};
    verify();
    for(const auto& name:{"signal_red","signal_green"}) {
        const auto emission=standin_signal_color(info,name);
        check(emission.x>1.4f && near(emission.y,emission.x) && emission.z>emission.x,
              "transit stop and go apertures emit white");
    }
    info.groups={"DBC Objects"};
    info.signal_lenses.clear();
    info.source="obj_streetlight_bend.sco";
    info.light_positions={{-.002f,9.781f,-3.362f}};
    const auto mast=verify();
    const auto binding=standin_bindings(*mast);
    check(std::any_of(binding.begin(),binding.end(),[](const auto& b){return b.night_emission.x>1;}),
          "lamp night source");
    info.light_positions.front().z=999;
    check(!standin(info),"oversize lamp offset");
    info.light_positions.clear();
    info.text_textures={{"0","Synthetic",236,128,false,{255,255,255}}};
    info.source="Sign_Street_Med.sco";
    const auto plate=verify();
    const auto labels=standin_bindings(*plate);
    check(std::any_of(labels.begin(),labels.end(),[](const auto& b){return b.text_index==0 && b.clamp && !b.depth_write;}),
          "street name label");
    for(std::size_t j=0;j<labels.size();++j) if(labels[j].text_index==0)
        check(plate->materials[j].blend && !plate->materials[j].alpha_test,"filtered street name");
    for(auto name:{"Sign_Street_OneWayL","Sign_Street_MPH55","Sign_Street_NoTurnR","Sign_Street_Stop",
                   "Sign_Street_TowZone","Sign_Hwy_Exit_Annc","obj_mailbox_green","obj_pole_med","obj_att_rod_long",
                   "obj_treesocket","obj_hydrant","obj_trashbin","obj_cone1","busstop_hut","busstop_sign_130_2"}) {
        info.source=std::string(name)+".sco";
        verify();
    }
    info.groups={"Objekte","Verkehrsschilder"};
    for(auto name:{"strsgnpN","strsgnVFA","strsgnDFV","strsgnNSB","strsgnNPR","strsgnOWR",
                   "strsgnKpfeilR","strsgn30Z","strsgnSTP"}) {
        info.source=std::string(name)+".sco";
        verify();
    }
    info.groups={"Objekte","Laternen"};
    info.light_positions={{4.37f,9.29f,0}};
    const auto base=[&](std::string source) {
        info.source=source;
        auto geometry=verify();
        float bottom=0;
        for(const auto& v:geometry->vertices) bottom=std::min(bottom,v.position.y);
        return bottom;
    };
    check(base("LSSS.sco")<-4.3f && base("LSSS2.sco")>-.4f,"different streetlight pivots");
    info.light_positions={{0,7.79f,0}};
    check(base("LHD1.sco")<-.3f && near(base("LHS1.sco"),0),"wired lamp with and without posts");
    info.light_positions.clear();
    info.groups={"Objekte","Haltestellen"};
    info.source="2_hst_mast_linienkarte_standard.sco";
    info.text_textures.push_back(info.text_textures[0]);
    const auto line=standin_bindings(*verify());
    check(std::count_if(line.begin(),line.end(),[](const auto& b){return b.text_index>=0;})==2,
          "Hamburg line number and route slots");
    info.groups={"Objekte","Allgemein"};
    for(auto name:{"APKE","ABSE","ASSZ","ABUE","MSRG","baumfuss1","stromkasten1","litfass_neu1"}) {
        info.source=std::string(name)+".sco";
        verify();
    }
    info.groups={"DBC Buildings"};
    info.source="houses_mid_1.sco";
    const auto tower=verify();
    check(!standin_bindings(*tower).empty(),"background night windows");
    info.source="houses_small_9.sco";
    check(!standin(info),"no unsupported house at a possible lane overlap");
    info.groups={"Gebaeude109"};
    info.source="ans_background2.sco";
    verify();
    info.surface=true;
    check(!standin(info),"no generated road surface");
}

void vehicle_extents() {
    auto mesh = std::make_shared<Mesh>();
    mesh->vertices = {{{-.5f, 0, -1}, {}, 0, 0}, {{.5f, .16f, 1}, {}, 0, 0}};
    std::vector<Instance> parts(1);
    parts.front().mesh = mesh;
    const Point3 box{2.5f, 3, 12};
    check(body_extent({}, box) == BodyExtent::Empty, "no visible vehicle pieces");
    check(body_extent(parts, {}) == BodyExtent::Partial, "unknown vehicle dimensions");
    check(body_extent(parts, box) == BodyExtent::Fragments, "floating instruments");
    parts.push_back(parts.front());
    parts.back().transform = Mat4::translation({0, 0, 10});
    check(body_extent(parts, box) == BodyExtent::Partial, "separated narrow attachments");
    parts.back().transform = Mat4::translation({1.5f, 2.65f, 10});
    check(body_extent(parts, box) == BodyExtent::Full, "combined local vehicle span");
    parts.back().transform = Mat4::translation({1.5f, 2.65f, 64});
    check(body_extent(parts, box) == BodyExtent::Partial, "outlying vehicle attachment");
}

void instruments() {
    const auto& image=instrument_image();
    check(image && image->width==1024 && image->height==1024 &&
          image->rgba.size()==1024u*1024*4 && image==instrument_image(),"shared instrument texture");
    for(std::size_t i=3;i<image->rgba.size();i+=4)
        if(image->rgba[i]!=255) throw std::runtime_error("instrument transparency");

    std::vector<std::array<float,4>> regions;
    for(int i=0;i<=static_cast<int>(InstrumentFace::Grain);++i) {
        Vertex panel[2]{};
        panel[1].u=panel[1].v=1;
        const auto tile=static_cast<InstrumentFace>(i);
        instrument_uv(panel,tile);
        const auto left=panel[0].u,top=panel[0].v,right=panel[1].u,bottom=panel[1].v;
        check(left>0 && top>0 && right<1 && bottom<1 && right>left && bottom>top,
              "instrument padding");
        for(const auto& rect:regions)
            check(left>rect[2] || top>rect[3] || right<rect[0] || bottom<rect[1],"separate markings");
        regions.push_back({left,top,right,bottom});
        std::size_t light=0,dark=0,revs=0;
        for(int y=int(top*1024);y<int(bottom*1024);++y) for(int x=int(left*1024);x<int(right*1024);++x) {
            const auto p=static_cast<std::size_t>(y*1024+x)*4;
            const auto red=image->rgba[p],green=image->rgba[p+1],blue=image->rgba[p+2];
            const int luma=(3*red+6*green+blue)/10;
            light+=luma>126;
            dark+=luma<88;
            revs+=green>179 && green>red+60;
            if(tile==InstrumentFace::Grain && (red!=green || green!=blue || luma<180))
                throw std::runtime_error("trim modulates brightness only");
        }
        if(tile!=InstrumentFace::Grain) check(light>400 && dark>400,"instrument contrast");
        if(tile==InstrumentFace::Revs) check(revs>100,"engine range arc");
    }
}

} // namespace

int main(int argc, char** argv) try {
    Fixture f;
    if (argc == 2 && std::string_view(argv[1]) == "--jpeg-only") {
        optional_images(f);
        return 0;
    }
    images(f);
    instruments();
    optional_images(f);
    meshes(f);
    mesh_optimization(f);
    render_priorities(f);
    scenery_textures(f);
    texture_opacity(f);
    configs(f);
    sign_material_base(f);
    seasons_and_config_variants(f);
    parking(f);
    font_and_standins(f);
    terrain_lighting(f);
    scenery_time_inputs(f);
    scenery_visibility(f);
    particles(f);
    chimney_standins();
    rail_turnout(f);
    rail_scenery();
    people(f);
    lights_and_liveries(f);
    vehicle_extents();
    city_furniture(f);
    std::cout << "Native assets passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
