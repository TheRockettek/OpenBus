#pragma once

#include "vehicle/vehicle.hpp"

#include <algorithm>
#include <cmath>

namespace openbus::input {

// Mouse control owns the three analogue driving axes only while engaged.
// The neutral, waiting state lets a driver click into the window without a
// stale pointer position applying full throttle on the first tick.
class MouseDrive {
    bool on=false,active=false;
    int remaining=0;
    float x=0,y=0;
    vehicle::Controls output;
public:
    bool enabled() const {return on;}
    bool engaged() const {return active;}
    float horizontal() const {return x;}
    float vertical() const {return y;}
    void enable(bool value) {on=value;suspend();}
    void suspend() {active=false;remaining=0;x=y=0;output={};}
    void point(float px,float py,int width,int height) {
        if(!active || width<=0 || height<=0 || !std::isfinite(px) || !std::isfinite(py)) return;
        x=std::clamp(2*px/static_cast<float>(width)-1,-1.f,1.f);
        y=std::clamp(2*py/static_cast<float>(height)-1,-1.f,1.f);
    }
    void engage(float px,float py,int w,int h,const vehicle::State& state) {
        if(!enabled() || w<=0 || h<=0 || !std::isfinite(px) || !std::isfinite(py)) return;
        if(!active) {
            active=true;
            remaining=1000;
            output={state.throttle,state.brake,state.steer,0};
        }
        point(px,py,w,h);
    }
    vehicle::Controls sample(float speed,float dt,vehicle::Controls other) {
        if(!active || !std::isfinite(speed) || !std::isfinite(dt) || dt<=0) return other;
        // The original transition counts down milliseconds, then applies a
        // diminishing half-life to the difference from each new target.
        const float ms=std::min(dt*1000,1000.f);
        remaining=std::max(remaining-static_cast<int>(std::lround(ms)),0);
        const float factor=remaining?std::exp(-.6931f*ms/static_cast<float>(remaining)):0.f;
        const auto mix=[&](float old,float target) {return target+(old-target)*factor;};
        output.steer=mix(output.steer,x/std::max(speed/10,1.f));
        output.throttle=mix(output.throttle,std::max(-y,0.f));
        output.brake=mix(output.brake,std::max(y,0.f));
        auto result=output;
        result.clutch=other.clutch;
        if(other.brake>0) {
            result.brake=std::max(other.brake,result.brake);
            result.throttle=0;
        }
        return result;
    }
};
} // namespace openbus::input
