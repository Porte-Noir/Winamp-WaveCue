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
    int direction=0, mouseStep=0;
    double cadenceMs=0;
    bool active(uint32_t now, uint32_t timeout) const {
        return position>=0 && now-last<timeout;
    }
    void move(int steps, uint32_t now, int64_t origin, int64_t duration,
              int fixed, int minimum, int maximum, int rampMs, uint32_t timeout, bool mouse=false, int fastMs=25, int slowMs=70, int rapidStep=5950) {
        if(!steps || duration<=0) return;
        const int sign=steps>0?1:-1;
        const bool live=active(now,timeout);
        const auto elapsed=now-last;
        const bool reset=!live || sign!=direction || elapsed>=uint32_t(rampMs);
        if(reset || fixed || !mouse) cadenceMs=0;
        int64_t delta=0;
        if(fixed) delta=int64_t(steps)*fixed;
        else if(mouse) {
            // Estimate cadence only. No gesture counter, ramp or speed tiers
            // based on distance. A batch shares its timestamp across detents.
            if(!reset && elapsed) {
                const double gap=double(elapsed)/std::abs(steps);
                if(gap>=slowMs) cadenceMs=slowMs;
                else if(!cadenceMs) cadenceMs=gap;
                else cadenceMs=(cadenceMs+gap)/2;
            }
            const double gap=cadenceMs?cadenceMs:slowMs;
            const double width=slowMs-fastMs;
            const double midStart=fastMs+width*2/9;
            const double midEnd=slowMs-width*2/9;
            const int fast=std::clamp(rapidStep,minimum,maximum);
            const int middle=std::clamp(1900,minimum,fast);
            const double boost=std::clamp((midStart-gap)/(midStart-fastMs),0.0,1.0);
            const double blend=std::clamp((slowMs-gap)/(slowMs-midEnd),0.0,1.0);
            mouseStep=minimum+int(std::lround((middle-minimum)*blend+(fast-middle)*boost));
            delta=int64_t(steps)*mouseStep;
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
