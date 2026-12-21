#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace wavecue {
inline bool scrollPlaylist(bool ctrl, bool shift) { return ctrl && !shift; }
enum class WheelRoute { Original, Waveform, Playlist, Consume };
inline WheelRoute wheelRoute(bool onPlot, bool onPlaylist, bool toPlayer, bool protect, bool scroll=false) {
    if(onPlot || onPlaylist) return scroll?WheelRoute::Playlist:WheelRoute::Waveform;
    if(toPlayer && protect) return WheelRoute::Consume;
    return WheelRoute::Original;
}

// Winamp Playlist Editor WM_COMMAND ids from resource.h / Pledit.cpp.
// Keep partial detents separate from the waveform navigation accumulator.
struct PlaylistScroll {
    static constexpr unsigned up=40256, down=40257;
    int remainder=0;
    int consume(int delta) {
        if((delta<0 && remainder>0) || (delta>0 && remainder<0)) remainder=0;
        remainder+=delta;
        const int ticks=remainder/120;
        remainder%=120;
        return ticks;
    }
};

struct Navigation {
    int64_t position=-1;
    uint32_t last=0;
    int direction=0, streak=0, tier=0;
    bool active(uint32_t now, uint32_t timeout) const {
        return position>=0 && now-last<timeout;
    }
    void move(int steps, uint32_t now, int64_t origin, int64_t duration,
              int fixed, int minimum, int maximum, int rampMs, uint32_t timeout, int fineTicks=0) {
        if(!steps || duration<=0) return;
        const int sign=steps>0?1:-1;
        const bool live=active(now,timeout);
        const auto elapsed=now-last;
        const bool reset=!live || sign!=direction || elapsed>=uint32_t(rampMs);
        if(reset || fixed || !fineTicks) streak=tier=0;
        int64_t delta=0;
        if(fixed) delta=int64_t(steps)*fixed;
        else if(fineTicks>0) {
            // Mouse only. Limit upward changes to one tier per detent, but
            // allow immediate braking. Wider release thresholds avoid chatter.
            constexpr int enter[]={180,120,75,40};
            constexpr int leave[]={200,140,90,55};
            const int sizes[]={minimum,1000,3000,8000,maximum};
            const auto interval=uint64_t(elapsed)*220;
            for(int n=0;n<std::abs(steps);++n) {
                if(streak<fineTicks) ++streak;
                else if(!reset) {
                    while(tier>0 && interval>uint64_t(leave[tier-1])*rampMs) --tier;
                    if(tier<4 && interval<=uint64_t(enter[tier])*rampMs) ++tier;
                }
                delta+=sign*std::clamp(sizes[tier],minimum,maximum);
            }
        } else {
            // Preserve the controller API's existing jog response.
            double power=0;
            if(!reset) power=std::clamp((rampMs-double(elapsed))/(rampMs-40.0),0.0,1.0);
            delta=int64_t(steps)*std::lround(minimum*std::pow(double(maximum)/minimum,power));
        }
        position=std::clamp<int64_t>((live?position:origin)+delta,0,duration-1);
        direction=sign;
        last=now;
    }
};
}
