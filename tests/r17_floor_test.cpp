#include "r17_floor.h"
#include <cassert>
#include <vector>
struct Fake {
    unsigned char page=96, level=1, atmx=0;
    unsigned step=0, fail=0;
    bool synced=true;
    std::vector<unsigned> writes, reads;
    bool read(unsigned a,unsigned char& v) {
        reads.push_back(a);
        if (++step==fail) {synced=false;return false;}
        if(a==0x81)v=page;else if(a==0x2f)v=level;else if(a==0xc8)v=atmx;else if(a==0xcb)v=6;
        else {assert(page==0x56 && a>=0xa0 && a<=0xa9);const unsigned char row[]={0xf6,9,0xca,9,147,0,0xf4,1,25,0};v=row[a-0xa0];}
        return true;
    }
    bool select(unsigned char v){writes.push_back(v);page=v;if(++step==fail){synced=false;return false;}return true;}
    bool idle(){return synced;}
    void restore_budget(){}
};
int main(){
    Fake f; auto r=r17_floor::sample(f);
    assert(r.status==r17_floor::complete && f.page==96 && r.a[2]==25 && r.a==r.b);
    assert(r17_floor::display_word(r,1000,1050)==floor_display::pack(25,500,1000));
    auto mismatch=r;mismatch.b[2]=26;assert(r17_floor::display_word(mismatch,1000,1050)==0);
    assert(r17_floor::display_word(r,1000,3001)==0);
    assert(f.writes==std::vector<unsigned>({0x56,96}));
    unsigned row_reads=0;
    for(auto a:f.reads) if(a>=0xa0 && a<=0xa9){assert(a>=0xa6);++row_reads;}
    assert(row_reads==8);
    for(unsigned n=1;n<=f.step;n++){
        Fake q;q.fail=n;auto x=r17_floor::sample(q);
        assert(x.status!=r17_floor::complete);
        if(!q.synced){assert(x.inhibit);assert(r17_floor::display_word(x,1000,1050)==floor_display::Fault);}
    }
    Fake busy;busy.synced=false;auto skip=r17_floor::sample(busy);
    assert(!skip.inhibit && skip.status==r17_floor::guard_rejected && busy.step==0 && busy.writes.empty());
    Fake bad;bad.page=0x60+1;auto b=r17_floor::sample(bad);
    assert(b.status==r17_floor::guard_rejected && bad.writes.empty());
    Fake bios;bios.level=128;bios.atmx=1;assert(r17_floor::sample(bios).status==r17_floor::complete);
}
