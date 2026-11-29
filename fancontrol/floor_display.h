#pragma once
#include <cstdint>
#include <cstdio>

namespace floor_display {
constexpr uint64_t Fault=~uint64_t(0);
constexpr uint64_t FreshMs=60000, ExpireMs=120000;
// Low 18 bits: 9-bit floor and ceiling. Rest: oldest acquisition tick.
inline uint64_t pack(unsigned floor,unsigned upper,uint64_t tick) {
    if (!upper || upper>500 || floor>upper || !tick || tick>=(uint64_t(1)<<46)) return 0;
    return (tick<<18)|(uint64_t(upper)<<9)|floor;
}
inline void format(char* out,size_t size,uint64_t word,uint64_t now,uint64_t cutoff=0) {
    if (word==Fault) { std::snprintf(out,size,"EC FAULT"); return; }
    const auto tick=word>>18;
    const unsigned floor=unsigned(word&511),upper=unsigned((word>>9)&511);
    if (!pack(floor,upper,tick) || tick<=cutoff || tick>now || now-tick>ExpireMs) {
        std::snprintf(out,size,"--"); return;
    }
    if (now-tick>FreshMs)
        std::snprintf(out,size,"%u/%u old",floor,upper);
    else std::snprintf(out,size,"%u/%u%s",floor,upper,floor==upper?" MAX":"");
}
}
