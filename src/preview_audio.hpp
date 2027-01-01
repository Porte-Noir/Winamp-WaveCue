#pragma once
#include <algorithm>
#include <cstdint>
#include <string>

namespace wavecue::preview {
inline bool can_open(const std::wstring& path,const std::wstring& endpoint) {
    return !endpoint.empty() && !path.empty() && path.find(L"://")==std::wstring::npos;
}
// Catalogue audition starts three sevenths into the real decoded duration.
inline uint64_t catalogue_offset(uint64_t durationMs) {
    return (durationMs/7)*3+(durationMs%7)*3/7;
}
inline int16_t scale(int16_t sample,int volume) {
    return static_cast<int16_t>(int(sample)*std::clamp(volume,0,100)/100);
}
inline int64_t position(int64_t origin,uint64_t written,unsigned queued,unsigned rate) {
    return origin+static_cast<int64_t>((written>queued?written-queued:0)*1000/rate);
}
inline uint64_t skip_frames(int64_t targetMs,int64_t timestamp,unsigned rate) {
    const int64_t delta=targetMs*10000-timestamp;
    return delta<=0?0:(uint64_t(delta)*rate+9999999)/10000000;
}
}
