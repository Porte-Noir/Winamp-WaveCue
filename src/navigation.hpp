#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace wavecue {
struct Navigation {
    int64_t position=-1;
    uint32_t last=0;
    int direction=0;
    bool active(uint32_t now, uint32_t timeout) const {
        return position>=0 && now-last<timeout;
    }
    void move(int steps, uint32_t now, int64_t origin, int64_t duration,
              int fixed, int minimum, int maximum, int rampMs, uint32_t timeout) {
        if(!steps || duration<=0) return;
        const int sign=steps>0?1:-1;
        const bool live=active(now,timeout);
        const auto elapsed=now-last;
        int step=fixed;
        if(!fixed) {
            // Slow start and immediate fine correction on reversal.
            double power=0;
            if(live && sign==direction)
                power=std::clamp((rampMs-double(elapsed))/(rampMs-40.0),0.0,1.0);
            step=int(std::lround(minimum*std::pow(double(maximum)/minimum,power)));
        }
        position=std::clamp<int64_t>((live?position:origin)+int64_t(steps)*step,0,duration-1);
        direction=sign;
        last=now;
    }
};
}
