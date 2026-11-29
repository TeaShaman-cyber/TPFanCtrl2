#pragma once
#include <cstdint>
#include <cstdio>
#include "ec_tach_quality.h"

// UI only. One coherent snapshot fits in an aligned 64-bit IPC word:
// [48-bit oldest acquisition tick][3-bit quality][13-bit RPM].
namespace tach_display {
enum class Quality : uint64_t { Invalid, Dual, Single, Stale };
struct View { int value; Quality quality; uint64_t age; };
constexpr uint64_t FreshMs = 2000, ExpireMs = 5000;
inline uint64_t pack(int rpm, Quality q, uint64_t tick) {
    if (rpm < 0 || rpm > 8191 || !tick || tick >= (uint64_t(1)<<48)) return 0;
    return (tick<<16) | (uint64_t(q)<<13) | uint64_t(rpm);
}
inline Quality quality(uint64_t word) { return Quality((word>>13)&7); }
inline bool known(Quality q) {
    return q==Quality::Dual || q==Quality::Single || q==Quality::Stale;
}
inline uint64_t update(uint64_t old, ec_tach::Assessment a, uint64_t begin) {
    if (a.value>=0 && a.value<=8191 &&
        (a.quality==ec_tach::Quality::Dual || a.quality==ec_tach::Quality::Single))
        return pack(a.value, a.quality==ec_tach::Quality::Dual?Quality::Dual:Quality::Single, begin);
    return known(quality(old)) ? pack(int(old&8191),Quality::Stale,old>>16) : 0;
}
inline View render(uint64_t word, uint64_t now, uint64_t cutoff) {
    const uint64_t begin=word>>16;
    const Quality q=quality(word);
    if (!known(q) || !begin || begin<=cutoff || begin>now || now-begin>ExpireMs)
        return {-1,Quality::Invalid,0};
    const uint64_t age=now-begin;
    return {int(word&8191),age>FreshMs?Quality::Stale:q,age};
}
inline void format(char* out, size_t size, View v) {
    switch(v.quality) {
    case Quality::Dual: std::snprintf(out,size,"%d RPM D",v.value); break;
    case Quality::Single: std::snprintf(out,size,"%d RPM S",v.value); break;
    case Quality::Stale: std::snprintf(out,size,"%d ~%llus",v.value,
        static_cast<unsigned long long>(v.age/1000)); break;
    default: std::snprintf(out,size,"-- RPM"); break;
    }
}
}
