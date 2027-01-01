#pragma once

namespace openbus {

// Most tours continue past 24:00. Some restart their labels at 00:00
// within the same operating day. Unwrap only a large backward jump, so
// that a small, invalid overlap remains visible to continuity checks.
class TourClock {
    float previous{},offset{};
public:
    float next(float seconds) {
        if(seconds>=86400) offset=0;
        if(seconds+offset<previous-43200) offset+=86400;
        return previous=seconds+offset;
    }
};

} // namespace openbus
