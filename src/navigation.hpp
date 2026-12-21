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
    int direction=0, streak=0;
    bool active(uint32_t now, uint32_t timeout) const {
        return position>=0 && now-last<timeout;
    }
    void move(int steps, uint32_t now, int64_t origin, int64_t duration,
              int fixed, int minimum, int maximum, int rampMs, uint32_t timeout, int fineTicks=1) {
        if(!steps || duration<=0) return;
        const int sign=steps>0?1:-1;
        const bool live=active(now,timeout);
        const auto elapsed=now-last;
        if(!live || sign!=direction || elapsed>=uint32_t(rampMs) || fixed) streak=0;
        const int fine=std::min(std::abs(steps),std::max(0,fineTicks-streak));
        streak=std::min(fineTicks,streak+std::abs(steps));
        int step=fixed;
        if(!fixed) {
            // Slow start and immediate fine correction on reversal.
            double power=0;
            if(live && sign==direction)
                power=std::clamp((rampMs-double(elapsed))/(rampMs-40.0),0.0,1.0);
            step=int(std::lround(minimum*std::pow(double(maximum)/minimum,power)));
        }
        const auto delta=int64_t(steps)*step + (fixed?0:int64_t(sign)*fine*(minimum-step));
        position=std::clamp<int64_t>((live?position:origin)+delta,0,duration-1);
        direction=sign;
        last=now;
    }
};
}
