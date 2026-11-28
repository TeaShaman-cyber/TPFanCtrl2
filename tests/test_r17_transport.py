"""Fault-inject the exact production R17 port adapter, without hardware."""
from pathlib import Path
import subprocess


def test_transport_phase_failures(tmp_path):
    root = Path(__file__).resolve().parents[1]
    source = (root / "fancontrol/portio.cpp").read_text(encoding="utf-8-sig")
    adapter = source[source.index("struct R17Transport {"):source.index("unsigned long long R17UtcNs()")]
    code = r'''
#include <cassert>
#include <cstdint>
using UCHAR=unsigned char;
using USHORT=unsigned short;
using ULONGLONG=unsigned long long;
enum Phase { Idle, Address, Value, Reply };
Phase phase=Idle;
unsigned calls=0, fail_at=0, writes=0;
bool post_effect=false, busy=false, trailing_obf=false, post_read_obf=false;
UCHAR cmd=0, addr=0, page=96;
ULONGLONG tick=0;
ULONGLONG GetTickCount64(){return tick;}
void Sleep(unsigned ms){tick+=ms;}
bool failed(){return ++calls==fail_at;}
bool PortAccess_TryReadByte(USHORT p,UCHAR& v){
    const bool fail=failed();
    if(fail && !post_effect)return false;
    if(p==0x1604)v=busy?2:((phase==Reply||trailing_obf)?1:0);
    else {assert(p==0x1600 && phase==Reply);v=addr==0x81?page:25;phase=Idle;trailing_obf=post_read_obf;}
    return !fail;
}
bool PortAccess_TryWriteByte(USHORT p,UCHAR v){
    const bool fail=failed();
    if(fail && !post_effect)return false;
    ++writes;
    if(p==0x1604){assert(phase==Idle);cmd=v;phase=Address;}
    else if(phase==Address){addr=v;phase=cmd==0x80?Reply:Value;}
    else {assert(phase==Value && addr==0x81);page=v;phase=Idle;}
    return !fail;
}
void reset(){phase=Idle;calls=fail_at=writes=0;post_effect=busy=trailing_obf=post_read_obf=false;cmd=addr=0;page=96;tick=0;}
''' + adapter + r'''
int main(){
    reset(); R17Transport t; UCHAR v=0;
    assert(t.select(0x56) && t.read(0x81,v) && v==0x56 && t.idle());
    const unsigned nominal=calls;
    // A busy initial mailbox is uncertainty, even if the flags clear later.
    reset(); R17Transport b; busy=true; assert(!b.idle());busy=false;
    assert(!b.idle() && !b.select(96) && writes==0);
    // A failed IO may have reached hardware. Neither branch is retryable.
    for(bool post:{false,true})for(unsigned i=1;i<=nominal;++i){
        reset(); R17Transport a;fail_at=i;post_effect=post;
        const bool ok=a.select(0x56)&&a.read(0x81,v)&&a.idle();
        assert(!ok);
        const unsigned n=writes;fail_at=0;
        a.restore_budget();
        assert(!a.select(96) && writes==n);
    }
    // The reply must actually retire before the transaction is considered complete.
    reset(); R17Transport z; post_read_obf=true;
    assert(!z.read(0x81,v)); trailing_obf=false;const unsigned n=writes;
    assert(!z.select(96) && writes==n);
    // Status flags can look idle while a command is waiting for its address.
    // Budget exhaustion before any write must not manufacture uncertainty.
    reset(); R17Transport d;tick=901;
    assert(!d.select(0x56) && writes==0 && d.idle());
    d.restore_budget();assert(d.select(96));
}
'''
    cpp = tmp_path / "adapter.cpp"
    cpp.write_text("#include <initializer_list>\n" + code)
    exe = tmp_path / "adapter"
    subprocess.run(["g++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                    str(cpp), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
