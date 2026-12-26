#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
namespace wavecue::lamps {
// V3 raw score deciles, fixed across playlists (200 calibration tracks).
inline int level(std::optional<double> score){
    if(!score || !std::isfinite(*score))return 0;
    static constexpr std::array<double,9> cuts{9.36837326,9.80184129,10.08706699,
        10.33042818,10.68346038,10.95672629,11.22282882,11.42077486,11.80443226};
    return 1+int(std::upper_bound(cuts.begin(),cuts.end(),*score)-cuts.begin());
}
// Bottom first. -1 absent, 0 unlit, 1 green, 2 amber, 3 red.
inline int lamp(int value,int i){
    if(value<1 || value>10)return -1;
    if(value==1 || i>(value-2)%3)return 0;
    return 1+(value-2)/3;
}
}
