#pragma once
#include <cmath>
#include <optional>
namespace wavecue::lamps {
// Fixed V3 tertiles of 200 calibration tracks. Planner ranks remain set-relative.
// All three lenses share one palette index: off, blue, green or magenta.
inline int level(std::optional<double> score){
    if(!score || !std::isfinite(*score))return 0;
    if(*score<10.144690088308888)return 1;
    if(*score<11.074640113862625)return 2;
    return 3;
}
}
