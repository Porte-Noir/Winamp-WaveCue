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
    uint32_t first=0, samples[3]={};
    unsigned notches=0;
    bool batched=false;
    uint32_t meanInterval() const {
        return notches>1 ? (last-first+(notches-1)/2)/(notches-1) : 0;
    }
    bool active(uint32_t now, uint32_t timeout) const {
        return position>=0 && now-last<timeout;
    }
    void move(int steps, uint32_t now, int64_t origin, int64_t duration,
              int fixed, int minimum, int maximum, int rampMs, uint32_t timeout, int fineTicks=0, int fastMs=25, int slowMs=70) {
        if(!steps || duration<=0) return;
        const int sign=steps>0?1:-1;
        const bool live=active(now,timeout);
        const auto elapsed=now-last;
        const bool reset=!live || sign!=direction || elapsed>=uint32_t(rampMs);
        if(reset || fixed || !fineTicks) {
            streak=0;
            first=now;
            notches=0;
            batched=false;
        }
        int64_t delta=0;
        if(fixed) delta=int64_t(steps)*fixed;
        else if(fineTicks>0) {
            // Estimate cadence across up to three intervals. A first batch
            // has no measurable cadence, so keep it at the fine step.
            const unsigned count=unsigned(std::abs(steps));
            batched=batched || count>1;
            for(unsigned n=1;n<=count;++n) {
                const uint32_t t=reset?now:last+uint32_t(uint64_t(elapsed)*n/count);
                const unsigned span=std::min(3u,notches);
                const double gap=span?double(t-samples[(notches-span)%3])/span:slowMs;
                samples[notches%3]=t;
                ++notches;
                // Allow one slightly longer interval in a fast stroke.
                // A clear pause or sustained slow cadence restores fine control.
                const bool brake=reset || elapsed>=uint32_t(slowMs+25)*count ||
                                 (span==3 && gap>=slowMs);
                // Default plateau: 35-60 ms. Scale both shoulders with INI calibration.
                const double width=slowMs-fastMs;
                const double midStart=fastMs+width*2/9;
                const double midEnd=slowMs-width*2/9;
                if(brake) streak=0;
                // Front-load the acceleration for a five-to-six-notch stroke.
                // At full speed the default travel is 18.25 s then 30 s.
                const int extra=streak<fineTicks?0:
                    std::min(maximum-minimum,7500+2000*(streak-fineTicks));
                const int middle=std::clamp(3000-minimum,0,extra);
                const double boost=std::clamp((midStart-gap)/(midStart-fastMs),0.0,1.0);
                const double blend=std::clamp((slowMs-gap)/(slowMs-midEnd),0.0,1.0);
                const double gain=brake?0.0:middle*blend+(extra-middle)*boost;
                delta+=sign*(minimum+int(std::lround(gain)));
                if(streak<fineTicks+12) ++streak;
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
