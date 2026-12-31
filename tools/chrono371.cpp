// SPDX-License-Identifier: GPL-3.0-or-later
// WaveCue benchmark harness for build #371. Uses the original energy headers unchanged.
#include "energy_stream.hpp"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <locale>
#include <memory>
#include <stdexcept>
#include <vector>
#include <string>
using Clock = std::chrono::steady_clock;
using Tick = Clock::time_point;
static double elapsed(Tick a, Tick b) { return std::chrono::duration<double>(b-a).count(); }
static uint16_t u16(const unsigned char* b) { return uint16_t(b[0]) | (uint16_t(b[1])<<8); }
static uint32_t u32(const unsigned char* b) { return uint32_t(b[0]) | (uint32_t(b[1])<<8) | (uint32_t(b[2])<<16) | (uint32_t(b[3])<<24); }
static void readExact(FILE* f, void* p, size_t n) {
    if (std::fread(p,1,n,f)!=n) throw std::runtime_error("truncated_wav");
}
static void skip(FILE* f, uint32_t n) {
    if (n>0x7fffffff || std::fseek(f,static_cast<long>(n),SEEK_CUR))
        throw std::runtime_error("invalid_chunk");
}
static int run(FILE* f) {
    const auto begin=Clock::now();
    unsigned char head[12];readExact(f,head,12);
    if(std::memcmp(head,"RIFF",4)||std::memcmp(head+8,"WAVE",4))
        throw std::runtime_error("not_riff_wav");
    unsigned rate=0,channels=0,align=0,data=0; bool haveFmt=false;
    for(unsigned i=0;i<1024;i++){
        unsigned char ch[8];readExact(f,ch,8);const uint32_t n=u32(ch+4);
        if(!std::memcmp(ch,"fmt ",4)) {
            if(n<16||n>65536)throw std::runtime_error("invalid_format");
            std::vector<unsigned char> fmt(n);readExact(f,fmt.data(),n);
            const auto tag=u16(fmt.data());
            const unsigned char pcmGuid[]={1,0,0,0,0,0,16,0,128,0,0,170,0,56,155,113};
            if(tag!=1 && (tag!=0xfffe||n<40||u16(fmt.data()+16)<22||
               std::memcmp(fmt.data()+24,pcmGuid,16)))throw std::runtime_error("not_pcm");
            channels=u16(fmt.data()+2);rate=u32(fmt.data()+4);align=u16(fmt.data()+12);
            if(channels<1||channels>32||rate<8000||rate>192000||
               u16(fmt.data()+14)!=16||align!=2*channels)throw std::runtime_error("unsupported_pcm");
            haveFmt=true;
            if(n%2)skip(f,1);
        } else if(!std::memcmp(ch,"data",4)){
            if(!haveFmt||!n||n%align||n>0x7fffffff)throw std::runtime_error("invalid_data");
            data=n;break;
        } else {
            if(n>0x7ffffffe)throw std::runtime_error("invalid_chunk");
            skip(f,n+(n%2));
        }
    }
    if(!data)throw std::runtime_error("no_pcm");
    const uint64_t frames=data/align;
    wavecue::v3::Analysis energy(true,rate);
    constexpr size_t Chunk=4096;
    std::vector<unsigned char> buffer(Chunk*align);
    std::vector<double> left(Chunk),right(Chunk);
    double read=0,convert=0,stream=0;
    for(uint64_t done=0;done<frames;){
        const auto count=static_cast<size_t>(std::min<uint64_t>(Chunk,frames-done));
        auto t0=Clock::now();readExact(f,buffer.data(),count*align);auto t1=Clock::now();
        for(size_t i=0;i<count;i++){
            const auto p=buffer.data()+i*align;
            const unsigned l=u16(p),r=channels==1?l:u16(p+2);
            left[i]=(int(l)-(l>=32768?65536:0))/32768.;
            right[i]=(int(r)-(r>=32768?65536:0))/32768.;
        }
        auto t2=Clock::now();
        for(size_t i=0;i<count;i++)energy.add(left[i],right[i]);
        auto t3=Clock::now();
        read+=elapsed(t0,t1);convert+=elapsed(t1,t2);stream+=elapsed(t2,t3);
        done+=count;
    }
    const auto f0=Clock::now();const auto raw=energy.finish();
    const auto f1=Clock::now();const auto promotion=energy.promote(raw);
    const auto f2=Clock::now();const auto v4=energy.variant(raw,promotion);
    const auto f3=Clock::now();
    if(!raw||!v4.score)throw std::runtime_error("insufficient_audio");
    const auto v3level=wavecue::lamps::level(raw);
    const auto k1level=wavecue::lamps::level(raw,promotion);
    auto effective=raw;auto p=promotion;
    wavecue::lamps::project(wavecue::lamps::Profile::V4,effective,p,v4);
    const auto v4level=wavecue::lamps::level(effective,p);
    std::cout.imbue(std::locale::classic());
    std::cout<<std::fixed<<std::setprecision(9)
        <<double(frames)/rate<<','<<rate<<','<<channels<<','
        <<read<<','<<convert<<','<<stream<<','<<elapsed(f0,f1)<<','<<elapsed(f1,f2)<<','
        <<elapsed(f2,f3)<<','<<elapsed(begin,f3)<<','
        <<*raw<<','<<unsigned(promotion)<<','<<v3level<<','<<k1level<<','
        <<*effective<<','<<unsigned(p)<<','<<v4level<<'\n';
    return 0;
}
#ifdef _WIN32
int wmain(int argc,wchar_t** argv){
    if(argc!=2)return 2;
    FILE* f=nullptr;if(_wfopen_s(&f,argv[1],L"rb")!=0||!f)return 3;
#else
int main(int argc,char** argv){
    if(argc!=2)return 2;
    FILE* f=std::fopen(argv[1],"rb");if(!f)return 3;
#endif
    std::unique_ptr<FILE,decltype(&std::fclose)> input(f,&std::fclose);
    try{return run(f);}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 4;}
}
