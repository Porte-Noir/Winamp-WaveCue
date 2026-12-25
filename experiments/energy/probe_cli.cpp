#include "energy_probe.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <iomanip>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
// Raw float32 little endian interleaved PCM from a LOCAL file decoder.
// CSV on stdout, one header/row per run. No audio is emitted or retained.
int main(int argc,char** argv) {
    try {
        const auto rate=argc>1?std::stoul(argv[1]):22050UL;
        const auto channels=argc>2?std::stoul(argv[2]):2UL;
        if(rate>192000 || channels>2 || channels<1 || argc>3)
            throw std::invalid_argument("usage: wavecue_energy [rate] [channels]");
#ifdef _WIN32
        if(_setmode(_fileno(stdin),_O_BINARY)==-1)
            throw std::runtime_error("cannot read binary stdin");
#endif
        wavecue::energy::Probe probe(static_cast<unsigned>(rate),static_cast<unsigned>(channels));
        const auto start=std::chrono::steady_clock::now();
        std::array<unsigned char,16384> bytes{};
        std::vector<float> samples(bytes.size()/4);
        std::size_t pending=0;
        std::uint64_t total=0;
        while(true) {
            const auto n=std::fread(bytes.data()+pending,1,bytes.size()-pending,stdin);
            if(std::ferror(stdin)) throw std::runtime_error("PCM read failed");
            const auto available=pending+n;
            const auto frames=available/(channels*4);
            for(size_t i=0;i<frames*channels;++i) {
                const auto* p=bytes.data()+i*4;
                std::uint32_t bits=std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|
                   (std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);
                static_assert(sizeof(float)==sizeof(bits),"float32 required");
                std::memcpy(&samples[i],&bits,4);
            }
            probe.add_interleaved(samples.data(),frames);
            total+=frames;
            pending=available-frames*channels*4;
            std::memmove(bytes.data(),bytes.data()+frames*channels*4,pending);
            if(n==0) break;
        }
        if(pending) throw std::runtime_error("truncated PCM frame");
        const auto r=probe.result();
        const auto elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
        std::cout<<"valid,energy";
        for(const auto* name:wavecue::energy::feature_names) std::cout<<','<<name;
        std::cout<<",duration_seconds,active_seconds,elapsed_seconds,working_bytes\n";
        std::cout<<std::fixed<<std::setprecision(6)<<(r.valid?1:0)<<',';
        if(r.valid) std::cout<<r.energy;
        for(auto f:r.features) {std::cout<<',';if(r.valid)std::cout<<f;}
        std::cout<<','<<double(total)/rate<<','<<r.active_seconds<<','<<elapsed
                 <<','<<probe.working_bytes()<<'\n';
        return r.valid?0:2;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
