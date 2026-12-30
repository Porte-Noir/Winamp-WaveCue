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
    template<class R=Run> bool qualifies() const noexcept {
        if(disabled || db.size()<600)return false;
        try{
            auto data=db;
            const auto p=(data.size()-1)*95/100;
            std::nth_element(data.begin(),data.begin()+p,data.end());
            const double ref=data[p],gate=std::max(-70.,ref-18);
            R run;
            int prev=-1;
            double strength=0;
            for(int i=12;i<int(db.size());++i){
                if(db[i]<gate)continue;
                const double rise=db[i]-std::max(ref-36.,double(db[i-8]));
                if(rise<4)continue;
                const double weight=std::min(24.,rise)*std::pow(10.,std::min(3.,db[i]-ref)/20.);
                if(prev>=0 && i-prev<22){
                    if(weight<=strength)continue;
                }else if(prev>=0 && run.push(prev))return true;
                prev=i;strength=weight;
            }
            return prev>=0 && run.push(prev);
        }catch(...){return false;}
    }
};
}
