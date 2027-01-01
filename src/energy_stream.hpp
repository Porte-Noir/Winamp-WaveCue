#pragma once
// WaveCue Energy V4 — Design, listening tests and perceptual calibration by Porte-Noir.
// Poe (OpenAI ChatGPT) assisted with analysis, simulations and implementation.
#include "hybrid.hpp"
#include <memory>
#include "energy_k1.hpp"
#include "energy_lamps.hpp"

namespace wavecue::v3 {
// FIR bank with 128 fractional phases. One source pass, two analysis rates.
class Converter {
    static constexpr int taps=32;
    double bank[128][taps]{};
    unsigned source, target, phase=0;
public:
    Converter(unsigned s,unsigned t):source(s),target(t){
        double cutoff=.94*std::min(1.,double(t)/s);
        for(int p=0;p<128;++p){
            double sum=0;
            for(int j=0;j<taps;++j){
                double x=j-15-p/128.;
                double a=energy::pi*x;
                double v=(x==0?cutoff:std::sin(a*cutoff)/a)*(.5+.5*std::cos(a/16));
                sum+=bank[p][j]=v;
            }
            for(auto& v:bank[p])v/=sum;
        }
    }
    template<class F> void feed(const double* l,const double* r,F emit){
        while(phase<target){
            auto& k=bank[phase*128/target];
            double a=0,b=0;
            for(int i=0;i<taps;++i){a+=k[i]*l[i];b+=k[i]*r[i];}
            emit(a,b);phase+=source;
        }
        phase-=target;
    }
};
struct Stream {
    k1::Detector kicks;
    Converter base,high;
    energy::Probe probe{22050,2};
    Spectrum fft;
    double l[64]{},r[64]{},a[Spectrum::N]{},b[Spectrum::N]{};
    int pos=0,n=0;
    explicit Stream(unsigned rate):base(rate,22050),high(rate,Spectrum::Rate){}
    void feed(double x,double y){
        l[pos]=l[pos+32]=x;r[pos]=r[pos+32]=y;
        pos=(pos+1)%32;
        base.feed(l+pos,r+pos,[&](double u,double v){probe.add(float(u),float(v));});
        high.feed(l+pos,r+pos,[&](double u,double v){
            kicks.add(u,v);
            a[n]=u;b[n]=v;
            if(++n==Spectrum::N){
                fft.Frame(a,b);
                for(int i=0;i<624;++i){a[i]=a[i+400];b[i]=b[i+400];}
                n=624;
            }
        });
    }
};
class Analysis {
    std::unique_ptr<Stream> stream;
    Input measured{};
public:
    Analysis(bool enabled,unsigned rate) noexcept {
        if(enabled && rate>=8000 && rate<=192000)
            try{stream=std::make_unique<Stream>(rate);}catch(...){}
    }
    void add(double l,double r) noexcept {
        if(stream)try{stream->feed(l,r);}catch(...){stream.reset();}
    }
    unsigned char promote(std::optional<double> score) const noexcept {
        if(!stream || !score)return false;
        if(*score<lamps::HighLimit && k1::highProfile(measured[2],measured[9]) &&
           stream->kicks.qualifiesHigh())return lamps::DirectHigh;
        if(lamps::chillCandidate(*score))return stream->kicks.qualifiesChill();
        return lamps::highCandidate(*score) && stream->kicks.qualifies();
    }
    lamps::Variant variant(std::optional<double> raw,unsigned char k1) const noexcept {
        if(!raw || !stream)return {};
        const double adjusted=lamps::corrected(*raw,measured[4],stream->kicks.impactRate());
        return lamps::bounded(*raw,k1,adjusted,promote(adjusted));
    }
    std::optional<double> finish() noexcept {
        if(stream)try{return combine(stream->probe.result(),stream->fft,measured);}catch(...){}
        return {};
    }
};
}
