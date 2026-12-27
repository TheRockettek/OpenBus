#pragma once

#include "traffic.hpp"

#include <functional>

namespace openbus::world {

enum class ContactKind { scenery, parked, car, bus, train };

struct Contact {
    float fraction{}; // first contact within the caller's step, in [0,1]
    Point3 normal{}, point{}, velocity{}; // outward normal, hit point, obstacle velocity
    std::uint32_t id{};
    ContactKind kind{};
};

struct CollisionStats {
    std::size_t tiles{}, boxes{}, meshes{}, faces{}, unavailable{};
};

class CollisionIndex {
    struct Data;
    std::unique_ptr<Data> data;
public:
    using MeshReader=std::function<std::shared_ptr<const Mesh>(const std::filesystem::path&)>;
    CollisionIndex();
    ~CollisionIndex();
    CollisionIndex(CollisionIndex&&) noexcept;
    CollisionIndex& operator=(CollisionIndex&&) noexcept;

    // A tile replacement invalidates any additional boxes registered under
    // the same tile. Extra volumes are already in world coordinates.
    void add(const Tile&,Point3 origin,const MeshReader& read={});
    void add_box(std::size_t tile,std::uint32_t id,const Mat4& world,Point3 size,
                 Point3 centre={},ContactKind kind=ContactKind::scenery);
    void remove(std::size_t tile);
    CollisionStats stats() const;

    // From and to are vehicle-origin poses. Size and centre describe the
    // body box in vehicle-local metres. Dynamic actors advance by dt seconds.
    std::optional<Contact> sweep(const Mat4& from,const Mat4& to,Point3 size,Point3 centre,
                                 const Traffic* traffic=nullptr,float dt=.02f) const;
};

} // namespace openbus::world
