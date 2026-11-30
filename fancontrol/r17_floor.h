#pragma once
#include <array>
#include "floor_display.h"

namespace r17_floor {
enum Status { complete, guard_rejected, failed, restore_unverified, transport_uncertain, state_changed };
struct Result {
    Status status=failed;
    bool inhibit=false, before_valid=false, after_valid=false, a_valid=false, b_valid=false;
    std::array<unsigned char,4> before{},after{};
    std::array<unsigned char,4> a{},b{};
};
// Display only: two matching bounds, exact supported state, no stale evidence.
inline uint64_t display_word(const Result& r, uint64_t begin, uint64_t end) {
    if (r.inhibit) return floor_display::Fault;
    if (r.status!=complete || !r.before_valid || !r.after_valid ||
        !r.a_valid || !r.b_valid || r.before!=r.after ||
        end<begin || end-begin>2000) return 0;
    auto word=[](const std::array<unsigned char,4>& a,unsigned n) {
        return unsigned(a[n])|(unsigned(a[n+1])<<8);
    };
    if (word(r.a,0)!=word(r.b,0) || word(r.a,2)!=word(r.b,2)) return 0;
    return floor_display::pack(word(r.a,2),word(r.a,0),begin);
}
// Caller owns the existing EC mutex for the entire transaction.
template<class Transport> Result sample(Transport& t) {
    Result r;
    auto state=[&](std::array<unsigned char,4>& s){
        const unsigned offsets[]={0x2f,0xc8,0xcb,0x81};
        for(unsigned i=0;i<4;++i)if(!t.read(offsets[i],s[i]))return false;
        return true;
    };
    // Admission is a status-only observation. If busy before our first
    // command, do not attribute another owner's state to this monitor.
    if(!t.idle()){
        r.status=guard_rejected;return r;
    }
    if(!state(r.before)){
        r.inhibit=true;r.status=transport_uncertain;return r;
    }
    r.before_valid=true;
    if(r.before[3]!=96 || r.before[2]!=6 ||
       !((r.before[0]==1 && r.before[1]<=1)||(r.before[0]==128 && r.before[1]==1))){
        r.status=guard_rejected;return r;
    }
    unsigned char page=0;
    if(t.select(0x56) && t.read(0x81,page) && page==0x56){
        auto row=[&](std::array<unsigned char,4>& a){
            for(unsigned i=0;i<4;++i)if(!t.read(0xa6+i,a[i]))return false;
            return true;
        };
        r.a_valid=row(r.a);
        if(r.a_valid)r.b_valid=row(r.b);
        if(r.a_valid && r.b_valid)r.status=complete;
    }
    // Restore only when the previous transaction is known complete and
    // the page is still the diagnostic page (or already the original).
    t.restore_budget();
    if(!t.idle() || !t.read(0x81,page) ||
       (page!=96 && (page!=0x56 || !t.select(96) || !t.read(0x81,page) || page!=96)) ||
       !state(r.after) || !t.idle()){
        r.status=restore_unverified;r.inhibit=true;return r;
    }
    r.after_valid=true;
    if(r.before!=r.after)r.status=state_changed;
    return r;
}
}
