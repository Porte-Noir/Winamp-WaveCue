#pragma once
#include <cmath>
#include <optional>
namespace wavecue::lamps {
inline constexpr double HighLimit=11.070, FullLimit=11.750;
inline constexpr double ChillLimit=9.727, ChillK1Min=9.400;
inline bool chillCandidate(double score){return score>=ChillK1Min && score<ChillLimit;}
inline bool highCandidate(double score){return score>=HighLimit && score<FullLimit;}
inline bool candidate(double score){return chillCandidate(score) || highCandidate(score);}
// Promotions are separate from the V3 score used by the relative planner.
inline constexpr unsigned char DirectHigh=2;
inline int level(std::optional<double> score,unsigned char promoted=0){
    if(!score || !std::isfinite(*score))return 0;
    if(*score<HighLimit && promoted==DirectHigh)return 4;
    if(*score<ChillLimit)return promoted && chillCandidate(*score)?2:1;
    if(*score<10.044)return 2;
    if(*score<HighLimit)return 3;
    if(*score<FullLimit && !promoted)return 4;
    return 5;
}
// Bottom to top. Preserve RC3 Low, Medium and High. Spatial cues at extremes.
inline int lens(int value,int i){
    constexpr int colors[6][3]={{0,0,0},{1,0,1},{1,1,1},{2,2,2},{3,3,3},{3,4,3}};
    return colors[value][i];
}
}
