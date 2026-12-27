#pragma once

#include "input/devices.hpp"
#include "vehicle/vehicle.hpp"

#include <array>
#include <memory>

namespace openbus::vehicle::wheel {

// The adapter owns the effects it creates. A device can be substituted in
// tests without claiming a haptic node or sending commands to hardware.
struct Device {
    virtual ~Device() = default;
    virtual Uint32 features() const = 0;
    virtual int capacity() const = 0;
    virtual SDL_HapticEffectID create(const SDL_HapticEffect&) = 0;
    virtual bool update(SDL_HapticEffectID,const SDL_HapticEffect&) = 0;
    virtual bool run(SDL_HapticEffectID) = 0;
    virtual void release(SDL_HapticEffectID) = 0;
};

class Adapter {
public:
    using Factory=std::function<std::unique_ptr<Device>(SDL_JoystickID)>;
    Adapter(const input::Devices&,unsigned port,Factory factory={});
    ~Adapter();
    Adapter(const Adapter&)=delete;
    Adapter& operator=(const Adapter&)=delete;
    void event(const SDL_Event&);
    void update(const input::Devices&,const Feedback&,bool active,Uint64 now_ms);
    void release();
    SDL_JoystickID selected() const {return id;}
private:
    struct Effect {
        SDL_HapticEffectID handle=-1;
        SDL_HapticEffect data{};
        Uint64 last_start=0;
    };
    SDL_JoystickID id=0;
    Factory open;
    std::unique_ptr<Device> device;
    std::array<Effect,3> effects{};
    bool focused=true;
    void disable(std::string_view reason);
    void stop(Effect&);
};

} // namespace openbus::vehicle::wheel
