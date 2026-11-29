"""Floor qualification, age and user-visible text without hardware."""
import subprocess
from pathlib import Path

def test_floor_display(tmp_path):
    root = Path(__file__).resolve().parents[1]
    src = tmp_path / "floor.cpp"
    src.write_text(r'''
#include "floor_display.h"
#include <cassert>
#include <cstring>
int main() {
    using namespace floor_display;
    char text[80];
    auto w=pack(500,500,1000);
    format(text,sizeof(text),w,2000);
    assert(strcmp(text,"500/500 MAX")==0);
    format(text,sizeof(text),pack(25,500,1000),2000);
    assert(strcmp(text,"25/500")==0);
    format(text,sizeof(text),w,62001);
    assert(strstr(text,"old"));
    format(text,sizeof(text),w,122001);
    assert(strcmp(text,"--")==0);
    format(text,sizeof(text),w,999);
    assert(strcmp(text,"--")==0);
    assert(pack(501,500,1000)==0);
    assert(pack(25,0,1000)==0);
    format(text,sizeof(text),Fault,2000);
    assert(strcmp(text,"EC FAULT")==0);
    format(text,sizeof(text),0,2000);
    assert(strcmp(text,"--")==0);
}
''')
    exe=tmp_path/"floor"
    subprocess.run(["g++","-std=c++17","-Wall","-Wextra","-Werror","-I",str(root/"fancontrol"),str(src),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)


def test_qualified_observation(tmp_path):
    root = Path(__file__).resolve().parents[1]
    exe=tmp_path/"row"
    subprocess.run(["g++","-std=c++17","-Wall","-Wextra","-Werror","-I",str(root/"fancontrol"),str(root/"tests/r17_floor_test.cpp"),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)


def test_port_quarantine_prevents_both_operations(tmp_path):
    root = Path(__file__).resolve().parents[1]
    text = (root/"fancontrol/portaccess.cpp").read_text()
    start = text.index("static volatile LONG ecInhibited")
    end = text.index("// Compatibility for the legacy extended-sensor path", start)
    src = tmp_path/"quarantine.cpp"
    src.write_text(r"""
#include <cassert>
#include <cstdint>
using LONG=long; using USHORT=unsigned short; using UCHAR=unsigned char;
using ULONG64=uint64_t; using HANDLE=int;
constexpr int INVALID_HANDLE_VALUE=-1;
enum {PORTACCESS_PAWNIO,PORTACCESS_TVICPORT};
int g_backend=PORTACCESS_PAWNIO, calls=0;
LONG InterlockedExchange(volatile LONG* p,LONG x){LONG v=*p;*p=x;return v;}
LONG InterlockedCompareExchange(volatile LONG* p,LONG x,LONG e){LONG v=*p;if(v==e)*p=x;return v;}
HANDLE PawnIoHandleFor(USHORT){return 1;}
bool PawnIoExecute(HANDLE,const char*,const ULONG64*,unsigned,ULONG64* out,unsigned){
 ++calls;if(out)*out=25;return true;
}
UCHAR g_tvicReadPort(USHORT){++calls;return 25;}
void g_tvicWritePort(USHORT,UCHAR){++calls;}
#define NULL 0
"""+text[start:end]+r"""
int main(){
 UCHAR v=0;
 assert(PortAccess_TryReadByte(0x1604,v)&&v==25);
 assert(PortAccess_TryWriteByte(0x1600,96));
 PortAccess_InhibitEc();
 const int before=calls;
 for(int backend:{PORTACCESS_PAWNIO,PORTACCESS_TVICPORT}){
  g_backend=backend;
  assert(!PortAccess_TryReadByte(0x1604,v));
  assert(!PortAccess_TryWriteByte(0x1600,96));
 }
 assert(calls==before);
}
""")
    exe=tmp_path/"quarantine"
    subprocess.run(["g++","-std=c++17","-include","initializer_list",str(src),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
