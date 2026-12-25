// Numerical DSP diagnostics; no music, no audio files and no playback.
#include "energy_probe.hpp"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
using namespace wavecue::energy;
static void check(bool b,const char* what) {
    if(!b) {std::cerr<<"FAIL: "<<what<<'\n';std::exit(1);}
}
static float noise(std::uint32_t& state) {
    state=state*1664525u+1013904223u;
    return float(double(state>>8)/8388608.0-1.0);
}
// Deterministic numeric test stream. Repeated blocks with amplitude steps
// stress transients, normalization and ring-buffer boundaries.
static Result diagnostic(unsigned rate,double gain,bool antiphase,bool padding,
                         unsigned seconds,bool stepped,std::size_t* memory=nullptr) {
    Probe probe(rate,2);
    std::uint32_t state=1;
    if(padding) for(unsigned i=0;i<rate*4;++i) probe.add(0,0);
    for(std::uint64_t i=0;i<std::uint64_t(rate)*seconds;++i) {
        const double factor=stepped && i%(rate/2)<rate/5?.12:1.;
        const auto x=static_cast<float>(gain*factor*noise(state));
        probe.add(x,antiphase?-x:x);
    }
    if(padding) for(unsigned i=0;i<rate*4;++i) probe.add(0,0);
    if(memory) *memory=probe.working_bytes();
    return probe.result();
}
int main(int argc,char**) {
    auto silence=Probe(22050,2);
    for(int i=0;i<22050*6;++i) silence.add(0,0);
    check(!silence.result().valid,"silence is unknown");
    auto shortclip=Probe(22050,1);
    for(int i=0;i<100;++i) shortclip.add(.25f);
    check(!shortclip.result().valid,"too short is unknown");
    const auto a=diagnostic(22050,.5,false,false,12,true);
    const auto gain=diagnostic(22050,.125,false,false,12,true);
    const auto anti=diagnostic(22050,.5,true,false,12,true);
    const auto padded=diagnostic(22050,.5,false,true,12,true);
    const auto stable=diagnostic(22050,.5,false,false,12,false);
    check(a.valid && gain.valid && anti.valid && padded.valid && stable.valid,"valid data");
    check(std::abs(a.energy-gain.energy)<.02,"12 dB lower gain changes score <.02");
    check(std::abs(a.energy-anti.energy)<1e-10,"stereo phase cannot cancel score");
    check(std::abs(a.energy-padded.energy)<.04,"silence padding changes score <.04");
    check(a.features[0]>stable.features[0],"steps create more detected attacks than steady noise");
    for(double f:a.features) check(f>=0 && f<=1,"bounded finite features");
    Probe mono(44100,1);
    std::uint32_t state=1;
    for(int i=0;i<44100*4;++i) mono.add(noise(state)*.25f);
    check(mono.result().valid,"mono 44.1 kHz");
    check(diagnostic(48000,.5,false,false,6,true).valid,"48 kHz");
    {
        Probe first(22050,2), second(22050,2);
        std::vector<float> block(1000*2);
        std::uint32_t rng=9;
        for(int n=0;n<150;++n) {
            for(auto& v:block) v=noise(rng)*.3f;
            first.add_interleaved(block.data(),1000);
            for(int i=0;i<1000;++i) second.add(block[i*2],block[i*2+1]);
        }
        check(first.result().valid && second.result().valid &&
              first.result().features==second.result().features,"PCM chunk boundaries");
    }
    const auto p=percentiles({.96,.85,.99,.85,-1,.91});
    check(p[2]==1 && p[1]==.125 && p[3]==p[1] && p[4]==-1,"relative rank, ties, missing");
    check(percentiles({.9,.9,.9})==std::vector<double>({.5,.5,.5}),"all equal, midranks");
    check(percentiles({.8})[0]==.5,"single score");
    check(slot_cost(Target::Default,.9)==0 &&
          slot_cost(Target::Low,0)<slot_cost(Target::Low,.9) &&
          slot_cost(Target::High,1)<slot_cost(Target::High,.2) &&
          slot_cost(Target::Medium,.5)<slot_cost(Target::Medium,1),
          "slot goals monotonic");
    std::cout<<"PASS: silence, short inputs, gain, phase, padding, steps, mono, "
             <<"48kHz, chunking, finite features, relative ranks, ties, missing, slot costs\n";
    std::cout<<"gain delta="<<std::abs(a.energy-gain.energy)
             <<" padding delta="<<std::abs(a.energy-padded.energy)
             <<" phase delta="<<std::abs(a.energy-anti.energy)
             <<" attack rate step="<<a.features[0]<<" constant="<<stable.features[0]<<'\n';
    if(argc>1) {
        const auto start=std::chrono::steady_clock::now();
        std::size_t bytes=0;
        auto r=diagnostic(22050,.5,false,false,180,true,&bytes);
        const double sec=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
        check(r.valid,"benchmark valid");
        std::cout<<"benchmark: 180 s stereo 22050 Hz, "<<sec<<" s, "
                 <<180/sec<<" x real time, probe working bytes="<<bytes<<'\n';
    }
}
