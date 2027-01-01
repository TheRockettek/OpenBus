#pragma once

#include "navigation/service_day.hpp"
#include "render/frame.hpp"

namespace openbus::app {

// The start dialog edits a draft. Only OK can replace the date and time
// selected by an installed situation or by the caller.
class Daytime {
public:
    using Date=std::chrono::year_month_day;
    enum class Result { Continue, Apply, Cancel };
    Daytime(Date date,float seconds,const std::filesystem::path& holidays={});
    void move(int direction);
    void change(int direction);
    void digit(int value);
    Result click(float x,float y,int w,int h);
    Result enter();
    void draw(render::Frame&) const;
    Date date() const;
    float time() const;
    static int preset(int month,int button);
private:
    std::array<int,6> values{};
    int selected=0;
    std::string digits;
    navigation::Calendar calendar;
    bool calendar_read=true;
    int maximum(int index) const;
    void normalize();
};
} // namespace openbus::app
