#pragma once
#include <cmath>
#include <optional>
namespace wavecue::lamps {
inline bool candidate(double score){return score>=11.070 && score<11.500;}
inline int level(std::optional<double> score,bool promoted=false){
    if(!score || !std::isfinite(*score))return 0;
    if(*score<9.727)return 1;
    if(*score<10.044)return 2;
    if(*score<11.070)return 3;
    if(*score<11.500 && !promoted)return 4;
    return 5;
}
// Bottom to top. Preserve RC3 Low, Medium and High. Spatial cues at extremes.
inline int lens(int value,int i){
    constexpr int colors[6][3]={{0,0,0},{1,0,0},{1,1,1},{2,2,2},{3,3,3},{3,4,3}};
    return colors[value][i];
}
}
