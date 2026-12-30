// SPDX-License-Identifier: GPL-3.0-or-later
// WaveCue Energy V3 — Original concept, research and perceptual calibration by Porte-Noir (2026).
// Additional term under GNU GPLv3 section 7(b): when conveying copies or
// modified versions containing Porte-Noir's contributions to this file,
// preserve the attribution above in the corresponding source.
//
// WaveCue Energy V3: Poe (OpenAI ChatGPT) assisted with data analysis, simulations and implementation.
// WaveCue experimental V3, GPL-3.0-or-later.
// Input for Spectrum: normalized stereo PCM, 20 kHz, hop 400, window 1024.
// One instance per track, call Init before Frame. Caller supplies a full frame.
#pragma once
#include "energy_probe.hpp"
#include <optional>
namespace wavecue::v3 {
class Spectrum {
    static constexpr int N=1024, Rate=20000,B=410,Top=12;
    std::array<double,N> win{},cs{},sn{},re{},im{};
    std::array<int,N> rev{};
    std::array<int,Top> peaks{};
    std::array<double,B> power{},prev{};
    std::vector<double> db,flux,entropy,rough,bass,upper;
    int used=0;
public:
    void Init(int frames) {
        if(frames<1 || used!=0) throw std::invalid_argument("new instance per track");
        db.resize(frames);flux.resize(frames);entropy.resize(frames);
        rough.resize(frames);bass.resize(frames);upper.resize(frames);
        for(int i=0;i<N;i++){
            win[i]=0.5-0.5*std::cos(2*3.14159265358979323846*i/(N-1));
            cs[i]=std::cos(2*3.14159265358979323846*i/N);sn[i]=-std::sin(2*3.14159265358979323846*i/N);
            int j=i,r=0;
            for(int t=1;t<N;t*=2){r=r*2+(j&1);j=j>>1;}
            rev[i]=r;
        }
    }
    void FFT(const double* x,const double* y,int offset) {
        // Encode left and right as real and imaginary components.
        auto &rr=re,&ii=im,&c=cs,&s=sn;

        for(int i=0;i<N;i++){int q=rev[i];double weight=win[i];rr[q]=weight*x[offset+i];ii[q]=weight*y[offset+i];}
        for(int a=0;a<N;a+=2){
            double u=rr[a],v=ii[a],w=rr[a+1],z=ii[a+1];
            rr[a]=u+w;ii[a]=v+z;rr[a+1]=u-w;ii[a+1]=v-z;
        }
        for(int n=4;n<=N;n*=2){
            int h=n>>1,step=N/n;
            for(int i=0;i<N;i+=n){
                for(int a=i,k=0;a<i+h;a++,k+=step){
                    int b=a+h;
                    double ax=rr[a],ay=ii[a],bx=rr[b],by=ii[b],co=c[k],si=s[k];
                    double u=co*bx-si*by,v=si*bx+co*by;
                    rr[b]=ax-u;ii[b]=ay-v;rr[a]=ax+u;ii[a]=ay+v;
                }
            }
        }
        // Aggregate conjugate bins. Preserves L/R power even in antiphase.
        for(int i=2;i<B;i++){
            int j=N-i;
            power[i]=0.5*(rr[i]*rr[i]+ii[i]*ii[i]+rr[j]*rr[j]+ii[j]*ii[j]);
        }
    }
    void Frame(const double* l,const double* r,int offset) {
        if(used>=int(db.size())){
            if(!used || used>=540000)throw std::length_error("energy frame limit");
            int count=std::min(540000,used*2);
            for(auto v:{&db,&flux,&entropy,&rough,&bass,&upper})v->resize(count);
        }
        int t=used++;
        power[0]=power[1]=0;
        FFT(l,r,offset);
        double sum=0,lo=0,hi=0;
        for(int i=2;i<B;i++){sum+=power[i];if(i<=8)lo+=power[i];if(i>=52)hi+=power[i];}
        db[t]=10*std::log10(1e-15+sum/(N*N));
        bass[t]=lo/(N*N);upper[t]=hi/(1e-20+sum);
        int count=0;
        double ent=0,df=0;
        for(int i=2;i<B;i++){
            double p=power[i]/(sum+1e-20);
            if(p>1e-12)ent-=p*std::log(p);
            double amp=std::sqrt(p);
            double delta=std::max(0.0,amp-prev[i]);
            df+=delta*delta;prev[i]=amp;
            if(i<B-1 && p>0.001 && power[i]>power[i-1] && power[i]>=power[i+1]){
                int pos=count;
                while(pos>0 && power[peaks[pos-1]]<power[i]){
                    if(pos<Top)peaks[pos]=peaks[pos-1];
                    pos--;
                }
                if(pos<Top)peaks[pos]=i;
                if(count<Top)count++;
            }
        }
        entropy[t]=ent/std::log(B-2);
        flux[t]=t==0?0:std::sqrt(df);
        double dis=0;
        for(int i=0;i<count;i++)for(int j=0;j<i;j++){
            double hz=std::min(peaks[i],peaks[j])*Rate*1.0/N;
            double d=std::abs(peaks[i]-peaks[j])*Rate*1.0/N;
            double s=0.24*d/(0.0207*hz+18.96);
            dis+=std::sqrt(power[peaks[i]]*power[peaks[j]])/(sum+1e-20)*(std::exp(-3.5*s)-std::exp(-5.75*s));
        }
        rough[t]=dis;
    }
    std::optional<std::array<double,12>> Finish() {
        int hist[161]={};
        for(int i=0;i<used;i++){int h=(int)std::floor(std::max(0.0,std::min(160.0,db[i]+150)));hist[h]++;}
        int n=0,refDb=-150;
        for(int i=0;i<=160;i++){n+=hist[i];if(n>=used*0.90){refDb=i-150;break;}}
        if(refDb< -90)return std::nullopt;
        int active=0,last=-10,hits=0;
        double sf=0,se=0,sr=0,impact=0,totalPower=0;
        int width=std::min(750,used);
        double sw=0,best=-1,whole=0;
        int start=0;
        for(int i=0;i<used;i++){
            double pw=std::pow(10,db[i]/10.0);
            sw+=pw;whole+=pw;
            if(i>=width)sw-=std::pow(10,db[i-width]/10.0);
            if(i>=width-1 && sw>best){best=sw;start=i+1-width;}
            if(db[i]<refDb-30)continue;
            active++;totalPower+=pw;
            sf+=flux[i];se+=entropy[i];sr+=rough[i];
            if(i>=3)impact+=std::max(0.0,std::sqrt(bass[i])-std::sqrt(bass[i-3]));
            if(i>0 && i+1<used && i-last>=4 && db[i]>=db[i-1]-0.5 && flux[i]>flux[i-1] && flux[i]>=flux[i+1]){
                double avg=0;int cnt=0;
                for(int j=std::max(0,i-10);j<=std::min(used-1,i+10);j++){avg+=flux[j];cnt++;}
                if(flux[i]>avg/cnt+0.085){hits++;last=i;}
            }
        }
        if(active<150)return std::nullopt;
        double pf=0,pe=0,pr=0,ph=0;
        for(int i=start;i<start+width;i++){pf+=flux[i];pe+=entropy[i];pr+=rough[i];ph+=upper[i];}
        std::array<double,12> result{};
        result[0]=sf/active;result[1]=se/active;result[2]=sr/active;
        result[3]=impact/active/std::sqrt(totalPower/active);result[4]=hits*50.0/used;
        result[5]=10*std::log10(best/width/(whole/used));
        result[6]=start/50.0;result[7]=pf/width;result[8]=pe/width;result[9]=pr/width;
        result[10]=ph/width;result[11]=active/50.0;
        return result;
    }

};
using Input=std::array<double,15>;
// attack_rate, attack_strength, bass_share, upper_share, density, spectral_flux, spectral_entropy, roughness_proxy, bass_impact, transients_per_second, peak15_contrast_db, peak15_flux, peak15_entropy, peak15_roughness, peak15_upper_share
inline constexpr Input weights={0.7903239049737077,-2.5344060523349743,2.8415722260399683,5.848548150189123,5.9318398649532345,8.592114151126637,3.7129450362194794,-23.47407109531026,-2.001674014068175,-0.07796611645567765,0.18947420965037196,0.5372398549190631,-0.4730611221954323,-40.50700258267139,-0.5717463756571094};
inline double score(const Input& input){
    double sum=0;
    for(size_t i=0;i<input.size();++i) {
        if(!std::isfinite(input[i]))throw std::invalid_argument("invalid descriptor");
        sum+=input[i]*weights[i];
    }
    return sum;
}
// Raw ordinal score, no clipping. Use percentile ranks over the active playlist.
inline std::optional<double> combine(const energy::Result& basic, Spectrum& spec, Input* measured=nullptr){
    if(!basic.valid)return std::nullopt;
    auto v=spec.Finish();if(!v)return std::nullopt;
    Input input{};
    std::copy(basic.features.begin(),basic.features.end(),input.begin());
    for(int j=0;j<10;j++)input[j+5]=(*v)[j+(j>=6)];
    if(measured)*measured=input;
    return score(input);
}
}

