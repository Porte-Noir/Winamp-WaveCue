#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace wavecue {
inline bool navigationForeground(uint32_t foregroundProcess, uint32_t winampProcess,
                                 bool toolOrDialog, bool menuOrMove) {
    return foregroundProcess!=0 && foregroundProcess==winampProcess && !toolOrDialog && !menuOrMove;
}

// Mouse input may be scoped to the active WaveCue window without changing
// the independent API, keyboard controls or release of a captured audition.
inline bool navigationMouse(bool foregroundAllowed, bool outsideWaveCue,
                            bool waveCueFocused, bool pointerOverWaveCue) {
    return foregroundAllowed && (outsideWaveCue || (waveCueFocused && pointerOverWaveCue));
}

enum class StartAction { Ready, AwaitDecoder, Seek };
inline StartAction manualStartAction(int64_t target, bool sameDecoderFile,
                                     int confirmed, bool pending, uint64_t elapsedMs) {
    if(target==0 || (sameDecoderFile && target>0 && confirmed==target))
        return StartAction::Ready;
    // Give the decoder's asynchronous seek time to flush before falling back.
    if(sameDecoderFile && pending && elapsedMs<350) return StartAction::AwaitDecoder;
    return StartAction::Seek;
}

struct CursorState {
    int64_t cue, pending;
};
inline CursorState cursorState(bool listening, int64_t silent, int64_t heard,
                               int64_t queued, int64_t opening) {
    if(!listening) return {silent,-1};
    return {heard,queued>=0 ? queued : (heard<0 ? opening : -1)};
}

struct WheelTiming {
    int fast=25, midStart=35, midEnd=55, slow=65, launch=80, seek=300;
    bool valid(int ramp) const {
        return fast>0 && fast<midStart && midStart<=midEnd && midEnd<slow &&
               slow<ramp && launch>0 && launch<=ramp && seek>=10 && seek<=2000;
    }
    void deriveMiddle() {
        const int transition=std::clamp((slow-fast)/4,1,10);
        midStart=fast+transition;
        midEnd=slow-transition;
    }
};

struct Navigation {
    int64_t position=-1;
    uint32_t last=0;
    int direction=0;
    double cadenceMs=0;
    bool launching=false;
    bool active(uint32_t now, uint32_t timeout) const {
        return position>=0 && now-last<timeout;
    }
    void move(int steps, uint32_t now, int64_t origin, int64_t duration,
              int fixed, int minimum, int maximum, int rampMs, uint32_t timeout, bool mouse=false, WheelTiming timing={}, int rapidStep=5950) {
        if(!steps || duration<=0) return;
        const int sign=steps>0?1:-1;
        const bool live=active(now,timeout);
        const auto elapsed=now-last;
        const bool reset=!live || sign!=direction || elapsed>=uint32_t(rampMs);
        const int64_t start=live?position:origin;
        // Only a forward accelerated wheel stroke beginning at zero can launch.
        const bool continuing=launching && !reset && elapsed<uint32_t(timing.launch);
        launching=mouse && !fixed && sign>0 && (start==0 || continuing);
        if(reset || fixed || !mouse || launching) cadenceMs=0;
        int64_t delta=0;
        if(fixed) delta=int64_t(steps)*fixed;
        else if(launching) delta=int64_t(steps)*std::clamp(10000,minimum,maximum);
        else if(mouse) {
            const int fastMs=timing.fast, slowMs=timing.slow;
            // Batched detents share a timestamp. Smooth their average interval.
            if(!reset && elapsed) {
                const double gap=double(elapsed)/std::abs(steps);
                if(gap>=slowMs) cadenceMs=slowMs;
                else if(!cadenceMs) cadenceMs=gap;
                else cadenceMs=(cadenceMs+gap)/2;
            }
            const double gap=cadenceMs?cadenceMs:slowMs;
            const double midStart=timing.midStart, midEnd=timing.midEnd;
            const int fast=std::clamp(rapidStep,minimum,maximum);
            const int middle=std::clamp(1900,minimum,fast);
            const double boost=std::clamp((midStart-gap)/(midStart-fastMs),0.0,1.0);
            const double blend=std::clamp((slowMs-gap)/(slowMs-midEnd),0.0,1.0);
            const int mouseStep=minimum+int(std::lround((middle-minimum)*blend+(fast-middle)*boost));
            delta=int64_t(steps)*mouseStep;
        } else {
            // Preserve the controller API's existing jog response.
            double power=0;
            if(!reset) power=std::clamp((rampMs-double(elapsed))/(rampMs-40.0),0.0,1.0);
            delta=int64_t(steps)*std::lround(minimum*std::pow(double(maximum)/minimum,power));
        }
        position=std::clamp<int64_t>(start+delta,0,duration-1);
        direction=sign;
        last=now;
    }
};

enum class PreviewToggleAction { Ignore, Start, Stop };
// One press toggles continuous preview. Even before the waveform is ready,
// an active preview can be stopped. Other editing modes keep their input.
inline PreviewToggleAction previewToggleAction(bool preview,bool neutral,
    bool waveformReady,bool cursorActive,bool blocked) {
    if(blocked) return PreviewToggleAction::Ignore;
    if(preview) return PreviewToggleAction::Stop;
    return neutral && waveformReady && cursorActive
        ? PreviewToggleAction::Start : PreviewToggleAction::Ignore;
}

// A green start anchor wins over both playback and a queued seek.
// Sessions without an anchor keep the audible position or startup target.
inline Navigation previewStoppedCursor(CursorState cursor,int64_t duration,uint32_t now,
                                       int64_t origin=-1) {
    Navigation nav;
    const auto position=origin>=0?origin:(cursor.cue>=0?cursor.cue:cursor.pending);
    if(position>=0 && duration>0) {
        nav.position=std::min(position,duration-1);
        nav.last=now;
    }
    return nav;
}
}
