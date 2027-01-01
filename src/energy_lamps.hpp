#pragma once
// WaveCue Energy V4 — Design, listening tests and perceptual calibration by Porte-Noir.
// Poe (OpenAI ChatGPT) assisted with analysis, simulations and implementation.
#include <cmath>
#include <algorithm>
#include <atomic>
#include <optional>
namespace wavecue::lamps {
inline constexpr double MediumLimit=10.044, HighLimit=11.070, FullLimit=11.750;
inline constexpr double ChillLimit=9.727, ChillK1Min=9.250;
inline constexpr double PreviousChillK1Min=9.400;
inline bool newChillBand(double score){return score>=ChillK1Min && score<PreviousChillK1Min;}
inline bool chillCandidate(double score){return score>=ChillK1Min && score<ChillLimit;}
inline bool highCandidate(double score){return score>=HighLimit && score<FullLimit;}
inline bool candidate(double score){return chillCandidate(score) || highCandidate(score);}
// Store promotions separately. The planner blends them into its relative score.
inline constexpr unsigned char DirectHigh=2;
inline int level(std::optional<double> score,unsigned char promoted=0){
    if(!score || !std::isfinite(*score))return 0;
    if(*score<HighLimit && promoted==DirectHigh)return 4;
    if(*score<ChillLimit)return promoted && chillCandidate(*score)?2:1;
    if(*score<MediumLimit)return 2;
    if(*score<HighLimit)return 3;
    if(*score<FullLimit && !promoted)return 4;
    return 5;
}
enum class Profile : int { V3, K1, V4 };
struct Variant {
    std::optional<double> score;
    unsigned char promotion=0;
};
// Keep a proven K1 Chill-to-Low promotion when the V4 density
// adjustment would otherwise put it back in Chill. The adjusted score
// is floored only as far as necessary to make the promotion count.
inline Variant preserveChill(double raw,unsigned char k1,Variant v){
    if(k1==1 && chillCandidate(raw) && v.score && level(v.score,v.promotion)==1)
        return {std::max(*v.score,ChillK1Min),1};
    return v;
}
inline void project(Profile profile,std::optional<double>& value,unsigned char& promotion,const Variant& v4){
    if(profile==Profile::V3)promotion=0;
    else if(profile==Profile::V4 && value && v4.score){
        const auto effective=preserveChill(*value,promotion,v4);
        value=effective.score;promotion=effective.promotion;
    }
}
// The comparison fit used standardized density and all-track bass impact.
// Keep V3's units and apply 75% of the fitted residual.
inline double corrected(double raw,double density,double drive){
    const double x=(density-.8997863686805556)/.0447572236898489;
    const double y=(drive-15.853061805555553)/7.485353716026204;
    return raw+.75*.9237043851317877*(.07860364925339972*x-.0005770311253429843*y+.08480396845252205*x*y);
}
inline Variant bounded(double raw,unsigned char k1,double adjusted,unsigned char next){
    const auto kept=preserveChill(raw,k1,{adjusted,next});
    adjusted=*kept.score;next=kept.promotion;
    const int before=level(raw,k1), after=level(adjusted,next);
    if(!before || !after)return {};
    if(after<=before+1 && after>=before-1)return {adjusted,next};
    // Limit the FINAL category against the original K1 decision, including
    // discontinuities where crossing High also starts/stops Full On promotion.
    constexpr double floor[]={0.,0.,ChillLimit,MediumLimit,HighLimit,FullLimit};
    const int target=before+(after>before?1:-1);
    if(level(adjusted)==target)return {adjusted,0};
    if(target==4 && adjusted<HighLimit)return {adjusted,DirectHigh};
    return {floor[target],0};
}
// Bottom to top. Preserve RC3 Low, Medium and High. Spatial cues at extremes.
inline int lens(int value,int i){
    constexpr int colors[6][3]={{0,0,0},{1,0,1},{1,1,1},{2,2,2},{3,3,3},{3,4,3}};
    return colors[value][i];
}
}
