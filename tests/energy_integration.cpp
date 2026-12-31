#include "../src/energy_stream.hpp"
#include "../src/planner_search.hpp"
#include <cassert>
#include <iostream>
using namespace wavecue::planner;
int main(){
    {
        using namespace wavecue::lamps;
        auto nee=bounded(10.98712,0,corrected(10.98712,.93888,26.7168),1);
        auto time=bounded(11.13219,1,corrected(11.13219,.87444,23.0662),0);
        assert(nee.score && std::abs(*nee.score-11.1086)<.001 && level(nee.score,nee.promotion)==4);
        assert(time.score && std::abs(*time.score-11.0689)<.001 && level(time.score,time.promotion)==4);
        for(double raw:{8.,9.6,9.9,10.5,11.25,12.})
            for(double alt:{8.,9.6,9.9,10.5,11.25,12.})
                for(unsigned char k=0;k<3;++k)for(unsigned char j=0;j<3;++j){
                    auto v=bounded(raw,k,alt,j);
                    assert(std::abs(level(v.score,v.promotion)-level(raw,k))<=1);
                }
        wavecue::k1::Drive drive;
        for(int i=0;i<10;++i)drive.add(i*100,12.);
        assert(std::abs(drive.rate(1000)-24.)<1e-8);
    }
    using wavecue::k1::highProfile;
    assert(highProfile(.4,4.) && !highProfile(.3999,4.) && !highProfile(.4,4.001));
    for(int strong:{2,3}){
        wavecue::k1::HighImpacts h;
        for(int i=0;i<20;i++){
            h.add(i*65,i<strong?24.:23.99);
            if(i<14)assert(!h.qualifies());
            if(i==14)assert(h.qualifies()==(strong==3));
        }
        assert(h.qualifies()==(strong==3));
    }
    wavecue::k1::HighImpacts sparse;
    for(int i=0;i<40;i++)sparse.add(i*110,30.);
    assert(!sparse.qualifies());
    assert(wavecue::lamps::level(9.712,wavecue::lamps::DirectHigh)==4);
    assert(wavecue::lamps::level(10.903,wavecue::lamps::DirectHigh)==4);

    for(int gap:{39,40,75,80,81}){
        wavecue::k1::Run run;
        for(int i=0;i<23;i++)assert(!run.push(i*gap));
        assert(run.push(23*gap)==(gap>=40 && gap<=80));
    }
    for(int gap:{79,80,100,200,201}){
        wavecue::k1::SlowRun run;
        for(int i=0;i<15;i++)assert(!run.push(i*gap));
        assert(run.push(15*gap)==(gap>=80 && gap<=200));
    }
    // Exact boundaries of the second Chill-only route.
    auto density=[](int duration,const std::vector<std::pair<int,int>>& windows,
                    double rise=8.,double level=-8.){
        wavecue::k1::SustainedImpacts check(duration);
        for(auto w:windows)for(int j=0;j<w.second;++j)
            if(check.push(w.first*2000+j*70,rise,level))return true;
        return false;
    };
    assert(density(8000,{{0,18},{2,18}})); // half the complete windows
    assert(!density(10000,{{0,18},{2,18}})); // fewer than half
    assert(!density(8000,{{0,17},{2,18}})); // 17 is below the threshold
    assert(!density(8000,{{0,18},{2,18}},7.99,-8.));
    assert(!density(8000,{{0,18},{2,18}},8.,-8.01));
    assert(!density(5999,{{2,18}})); // ignore partial final window
    assert(!density(1999,{{0,18}})); // no complete window
    // Dense, irregular kick sequence with no sustained slow tempo.
    wavecue::k1::Detector irregular;
    constexpr int gaps[]={7000,9800,8700,5900,10300,7500};
    int hit=0,next=0;
    for(int i=0;i<20000*40;++i){
        if(i==next){hit=i;next+=gaps[(i==0?0:(i/100)%6)];}
        const double t=(i-hit)/20000.;
        const double sample=std::sin(452.39*t)*std::exp(-28*t);
        irregular.add(sample,sample);
    }
    assert(!irregular.qualifies<wavecue::k1::SlowRun>());
    assert(irregular.qualifiesChill());
    for(int bpm:{60,90,120,160,200}){
        wavecue::k1::Detector k;
        for(int i=0;i<440000;i++){
            const double t=(i%(1200000/bpm))/20000.;
            const double sample=std::sin(452.39*t)*std::exp(-28*t);
            k.add(sample,sample);
        }
        assert(k.qualifies<wavecue::k1::SlowRun>()==(bpm<=150));
        if(bpm<=150)assert(k.qualifiesChill());
    }
    for(int bpm:{120,160,200,300}){
        wavecue::k1::Detector k;
        for(int i=0;i<240000;i++){
            const double t=(i%(1200000/bpm))/20000.;
            const double sample=std::sin(452.39*t)*std::exp(-28*t);
            k.add(sample,-sample);
        }
        assert(k.qualifies()==(bpm>=150));
    }
    std::vector<Song> s={{{1,L'A'},120,0,0,1,3},{{1,L'A'},120,0,0,2,0},{{1,L'A'},120,0,0,3,1}};
    auto protect=protected_breaks(s);
    auto run=[&](std::vector<unsigned char> slots){return refine_order(s,slots,protect,false,1000).order;};
    assert((run({1,0,1})==std::vector<int>{2,1,0}));
    assert((run({0,1,0})==identity(3)));
    for(auto& row:s)row.target=0;
    assert(run({1,1,1})==identity(3));
    // The target between fixed 100 BPM anchors should accept two tempo warnings.
    s={{{1,L'A'},100},{{1,L'A'},101,0,0,1,3},{{1,L'A'},100},{{1,L'A'},150,0,0,3}};
    protect=protected_breaks(s);
    assert((run({0,1,0,1})==std::vector<int>{0,3,2,1}));
    s[1].target=0;
    assert(run({0,1,0,1})==identity(4));
    s[1].target=3;s[1].level=3;
    assert(run({0,1,0,1})==identity(4));
    wavecue::v3::Analysis off(false,44100),silent(true,44100);
    for(int i=0;i<441000;++i)silent.add(0,0);
    assert(!off.finish()&&!silent.finish());
    for(int rate:{22050,44100,48000,96000}){
        wavecue::v3::Analysis on(true,rate);
        for(int i=0;i<rate*20;++i){
            double t=double(i)/rate;
            double x=sin(440*t*6.2831853)*(.45+.35*sin(12*t));
            on.add(x,-x);
        }
        auto result=on.finish();assert(result && std::isfinite(*result));
        std::cout<<rate<<" Hz OK\n";
    }
}
