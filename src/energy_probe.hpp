// SPDX-License-Identifier: GPL-3.0-or-later
// WaveCue Energy V3 — Original concept, research and perceptual calibration by Porte-Noir (2026).
// Additional term under GNU GPLv3 section 7(b): when conveying copies or
// modified versions containing Porte-Noir's contributions to this file,
// preserve the attribution above in the corresponding source.
//
// WaveCue Energy V3: Poe (OpenAI ChatGPT) assisted with data analysis, simulations and implementation.
// Five normalized time-domain and spectral features for the V3 model.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace wavecue::energy {
constexpr double pi = 3.14159265358979323846;
using Features = std::array<double,5>;
inline double unit(double x) { return std::clamp(x, 0.0, 1.0); }
struct Result {
    bool valid = false;
    Features features{};
};

class Probe {
    // Use a power-of-two transform around 93 ms, 50% overlap. Native
    // rate and stereo input: no downmix cancellation. Power bins use
    // constant memory; no whole-song buffer or stored spectra.
    using C = std::complex<double>;
    struct Bin {
        std::uint64_t frames = 0, eligible = 0, attacks = 0;
        double attack_strength = 0, bass = 0, upper = 0, db = 0;
    };
    static constexpr int min_db = -96, max_db = 6;
    static constexpr int bins = max_db - min_db + 1;
    std::array<Bin, bins> histogram_{};
    unsigned rate_, channels_;
    std::size_t n_ = 0, hop_ = 0, position_ = 0, filled_ = 0, since_ = 0;
    std::vector<float> l_, r_;
    std::vector<double> window_;
    std::vector<C> fft_, roots_;
    std::vector<std::size_t> reverse_;
    std::vector<double> powers_;
    std::array<double, 6> previous_{};
    bool previous_valid_ = false;
    double prev_db_ = 0, cooldown_ = 0;
    static double clean(float v) {
        return std::isfinite(v) ? std::clamp(static_cast<double>(v), -1.0, 1.0) : 0.0;
    }
    void transform(const std::vector<float>& input) {
        for (std::size_t j=0; j<n_; ++j)
            fft_[reverse_[j]] = C(input[(position_ + j) % n_] * window_[j], 0);
        for (std::size_t len=2; len<=n_; len*=2) {
            const auto half=len/2, stride=n_/len;
            for (std::size_t i=0;i<n_;i+=len)
                for (std::size_t j=0;j<half;++j) {
                    const C u=fft_[i+j], v=fft_[i+j+half]*roots_[j*stride];
                    fft_[i+j]=u+v; fft_[i+j+half]=u-v;
                }
        }
        for(std::size_t k=1;k<powers_.size();++k) powers_[k] += std::norm(fft_[k]);
    }
    void frame() {
        double sum_sq=0;
        for(std::size_t i=0;i<n_;++i) {
            sum_sq += double(l_[i])*l_[i];
            if(channels_==2) sum_sq += double(r_[i])*r_[i];
        }
        const double db=10*std::log10(std::max(1e-16,sum_sq/(n_*channels_)));
        const double dt=double(hop_)/rate_;
        cooldown_=std::max(0.0,cooldown_-dt);
        // Below the numerical floor, no reliable musical descriptor exists.
        if (db < min_db) { previous_valid_=false; return; }

        std::fill(powers_.begin(),powers_.end(),0.0);
        transform(l_);
        if(channels_==2) transform(r_);
        constexpr std::array<double,5> limits{160,400,1000,2500,5000};
        std::array<double,6> band{};
        double total=0;
        for(std::size_t k=1;k<powers_.size();++k) {
            const double hz=double(k)*rate_/n_;
            if (hz<30 || hz>8000) continue;
            const auto b=std::upper_bound(limits.begin(),limits.end(),hz)-limits.begin();
            band[b]+=powers_[k]; total+=powers_[k];
        }
        if (!(total>1e-15)) { previous_valid_=false; return; }
        for(auto& b:band) b/=total;
        const int bucket=std::clamp(int(std::floor(db)),min_db,max_db)-min_db;
        auto& h=histogram_[bucket];
        ++h.frames;
        h.db+=db;
        h.bass+=band[0];
        h.upper+=band[3]+band[4]+band[5];
        if(previous_valid_) {
            double variation=0;
            for(std::size_t i=0;i<band.size();++i)
                variation+=std::max(0.0,std::sqrt(band[i])-std::sqrt(previous_[i]));
            const double rise=std::max(0.0,db-prev_db_);
            const double strength=unit(.55*rise/12.0+.45*variation/.65);
            // The first frame following silence does not manufacture an onset.
            ++h.eligible;
            h.attack_strength+=strength;
            if(strength>=.22 && cooldown_<=0) {
                ++h.attacks; cooldown_=.095;
            }
        }
        previous_=band; prev_db_=db; previous_valid_=true;
    }
public:
    explicit Probe(unsigned rate, unsigned channels=2):rate_(rate),channels_(channels) {
        if(rate<16000 || rate>192000 || (channels!=1 && channels!=2))
            throw std::invalid_argument("supported PCM: 16-192 kHz, mono/stereo");
        // Select nearest power of two to 0.093 s. FFT frequency bins reflect
        // the actual sample rate. Cost grows O(frames * N log N).
        n_=1024;
        while(n_<16384 && n_*std::sqrt(2.0)<rate_*.093) n_*=2;
        hop_=n_/2;
        l_.resize(n_); if(channels_==2) r_.resize(n_);
        window_.resize(n_); fft_.resize(n_); roots_.resize(n_/2);
        reverse_.resize(n_); powers_.resize(n_/2+1);
        for(std::size_t i=0;i<n_;++i) {
            window_[i]=.5-.5*std::cos(2*pi*i/(n_-1));
            std::size_t rev=0, v=i;
            for(std::size_t k=1;k<n_;k*=2) { rev=(rev<<1)|(v&1);v>>=1; }
            reverse_[i]=rev;
        }
        for(std::size_t i=0;i<n_/2;++i) roots_[i]=std::polar(1.0,-2*pi*i/n_);
    }
    void add(float left, float right=0) {
        l_[position_]=static_cast<float>(clean(left));
        if(channels_==2) r_[position_]=static_cast<float>(clean(right));
        position_=(position_+1)%n_;
        if(filled_<n_) {
            ++filled_;
            if(filled_==n_) {frame();since_=0;}
        } else if(++since_==hop_) {frame();since_=0;}
    }
    Result result() const {
        Result out;
        std::uint64_t total=0;
        for(const auto& b:histogram_) total+=b.frames;
        if(!total) return out;
        const auto target=static_cast<std::uint64_t>(std::ceil(.9*total));
        std::uint64_t cumulative=0;
        int p90=min_db;
        for(int i=0;i<bins;++i) {
            cumulative+=histogram_[i].frames;
            if(cumulative>=target) {p90=min_db+i;break;}
        }
        // Ignore very quiet sections relative to the track itself, so
        // digital gain, silence and mastering do not dominate the rating.
        const int gate=std::max(min_db,p90-30);
        std::uint64_t active=0, eligible=0, attacks=0;
        double strength=0,bass=0,upper=0,density=0;
        for(int i=gate-min_db;i<bins;++i) {
            const auto& b=histogram_[i];
            active+=b.frames; eligible+=b.eligible; attacks+=b.attacks;
            strength+=b.attack_strength; bass+=b.bass; upper+=b.upper;
            if(b.frames) density+=b.frames*unit(1+(b.db/b.frames-p90)/30.0);
        }
        const double active_seconds=double(active)*hop_/rate_;
        if(active_seconds<3 || !eligible) return out;
        const double eligible_seconds=double(eligible)*hop_/rate_;
        out.features={unit(attacks/eligible_seconds/6.0),
                      unit(strength/eligible),unit(bass/active),unit(upper/active),
                      unit(density/active)};
        out.valid=true;
        return out;
    }
};
} // namespace wavecue::energy
