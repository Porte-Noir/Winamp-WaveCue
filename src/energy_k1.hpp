// SPDX-License-Identifier: GPL-3.0-or-later
// WaveCue K1. Calibration and design by Porte-Noir with Poe.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
namespace wavecue::k1 {
// Times are 5 ms ticks. All consecutive gaps must match ONE tempo grid point.
// The floor in the tolerance comparison is intentional (integer ticks).
template<int MinTick,int MaxTick,int Gaps> struct TempoRun {
    int last=-1;
    std::array<int,MaxTick-MinTick+1> count{};
    bool push(int tick) {
        const int gap=tick-last;
        const bool valid=last>=0 && gap>=MinTick && gap<=MaxTick;
        last=tick;
        if(!valid){count.fill(0);return false;}
        for(int t=MinTick;t<=MaxTick;++t){
            int& n=count[t-MinTick];
            n=std::abs(gap-t)<=std::max(3,t/25)?n+1:0;
            if(n>=Gaps)return true;
        }
        return false;
    }
};
using Run=TempoRun<40,80,23>;       // 24 impacts, 150-300/min
using SlowRun=TempoRun<80,200,15>;  // 16 impacts, 60-150/min
// A second Chill-only route for complex rhythms. Count accepted strong
// low-band impacts in complete 10-second windows; the final partial
// window is excluded, exactly as in the experimental scanner evaluation.
struct SustainedImpacts {
    const int completeWindows;
    int currentWindow=-1,hits=0,activeWindows=0;
    explicit SustainedImpacts(int ticks):completeWindows(ticks/2000){}
    bool push(int tick,double rise,double relativeLevel) noexcept {
        if(tick<0 || rise<8. || relativeLevel< -8.)return false;
        const int window=tick/2000;
        if(window>=completeWindows)return false;
        if(window!=currentWindow){currentWindow=window;hits=0;}
        if(++hits==18)++activeWindows;
        return completeWindows>0 && 2*activeWindows>=completeWindows;
    }
};
// Experimental direct High route. Count finalized onsets in one pass.
// The floor-indexed 90th percentile reaches 24 dB iff the number of
// weaker hits does not exceed floor(0.9*(N-1)).
struct HighImpacts {
    TempoRun<40,80,14> run;
    int hits=0,weaker=0;
    bool series=false;
    void add(int tick,double rise){
        ++hits;weaker+=rise<24.;
        if(!series)series=run.push(tick);
    }
    bool qualifies() const {return series && weaker<=9*(hits-1)/10;}
};
inline bool highProfile(double bass,double transients){
    return bass>=.40 && transients<=4.;
}
// Reproduce the lab scanner's Window(all) with fixed storage. Only gaps
// near a tempo grid point can vote. The denominator still counts every gap.
struct Drive {
    std::array<double,201> votes{};
    std::array<int,211> gaps{};
    double sum=0;
    int last=-1,count=0;
    void add(int tick,double strength){
        sum+=strength;++count;
        int d=tick-last;
        if(last>=0 && d>0 && d<int(gaps.size())){
            ++gaps[d];
            for(int j=std::max(40,d-9);j<=std::min(200,d+9);++j)
                votes[j]+=std::max(0.,1.-std::abs(j-d)/std::max(4.,j*.05));
        }
        last=tick;
    }
    double rate(int ticks)const{
        int best=40,n=0;
        for(int j=41;j<=200;++j)if(votes[j]>votes[best])best=j;
        for(int d=1;d<int(gaps.size());++d)
            if(std::abs(d-best)<=std::max(3.,best*.04))n+=gaps[d];
        const double support=n>=4?n/double(count-1):0.;
        return ticks>0?sum*200./ticks*(.5+.5*support):0.;
    }
};
class Detector {
    struct Filter {
        double b0,b1,a1,a2,x=0,y=0;
        Filter(int hz,bool high){
            const double w=6.283185307179586*hz/4000.,c=std::cos(w);
            const double a=std::sin(w)/std::sqrt(2.);
            b0=(1+(high?c:-c))/(2*(1+a));b1=(high?-2:2)*b0;
            a1=-2*c/(1+a);a2=(1-a)/(1+a);
        }
        double step(double s){
            double out=b0*s+x;
            x=b1*s-a1*out+y;y=b0*s-a2*out;
            return out;
        }
    };
    struct Channel {
        Filter hp{30,true},lp{160,false},lp2{160,false};
        double sum=0;
        double square(){
            const double out=lp2.step(lp.step(hp.step(sum*.2)));
            sum=0;
            return out*out;
        }
    } left,right;
    int phase=0,samples=0,index=0;
    double power=0,history[6]{},total=0;
    std::vector<float> db;
    bool disabled=false;
public:
    // Reuse V3's stereo 20 kHz path. A five-sample average precedes
    // decimation. Unlike the lab scanner, this needs no FFmpeg process.
    void add(double l,double r) noexcept {
        if(disabled)return;
        left.sum+=l;right.sum+=r;
        if(++phase<5)return;
        phase=0;
        power+=left.square()+right.square();
        if(++samples<20)return;
        samples=0;
        total+=power-history[index];history[index]=power;
        power=0;index=(index+1)%6;
        if(db.size()>=360000 || !std::isfinite(total)){disabled=true;return;}
        try{db.push_back(float(10*std::log10(1e-12+std::max(0.,total)/240)));}
        catch(...){disabled=true;}
    }
    template<class R=Run,bool Sustained=false,bool Direct=false> bool qualifies(Drive* drive=nullptr) const noexcept {
        if(disabled || db.size()<600)return false;
        try{
            auto data=db;
            const auto p=(data.size()-1)*95/100;
            std::nth_element(data.begin(),data.begin()+p,data.end());
            const double ref=data[p],gate=std::max(-70.,ref-18);
            R run;
            HighImpacts direct;
            SustainedImpacts sustained{int(db.size())};
            int prev=-1;
            double strength=0,prevRise=0,prevLevel=0;
            // Feed each accepted impact only when its peak is finalized.
            // This matches the research scanner's 110 ms peak grouping.
            const auto accept=[&]{
                if(drive){drive->add(prev,strength);return false;}
                if constexpr(Direct){direct.add(prev,prevRise);return false;}
                if(run.push(prev))return true;
                if constexpr(Sustained)return sustained.push(prev,prevRise,prevLevel);
                return false;
            };
            for(int i=12;i<int(db.size());++i){
                if(db[i]<gate)continue;
                const double rise=db[i]-std::max(ref-36.,double(db[i-8]));
                if(rise<4)continue;
                const double weight=std::min(24.,rise)*std::pow(10.,std::min(3.,db[i]-ref)/20.);
                if(prev>=0 && i-prev<22){
                    if(weight<=strength)continue;
                }else if(prev>=0 && accept())return true;
                prev=i;strength=weight;
                if constexpr(Sustained || Direct){prevRise=rise;prevLevel=db[i]-ref;}
            }
            if(prev>=0 && accept())return true;
            if constexpr(Direct)return direct.qualifies();
            return false;
        }catch(...){return false;}
    }
    double impactRate() const noexcept {
        Drive drive;
        qualifies<>(&drive);
        return drive.rate(int(db.size()));
    }
    bool qualifiesHigh() const noexcept {return qualifies<Run,false,true>();}
    bool qualifiesChill() const noexcept {return qualifies<SlowRun,true>();}
};
}
