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
    assert(parse_receipt("R17F1 500 500 1000 10000\n",2000,11000)==w);
    assert(parse_receipt("R17F1 25 500 1000 10000",2000,11000)==pack(25,500,1000));
    assert(!parse_receipt("R17F1 unknown",2000,11000));
    assert(!parse_receipt("R17F1 500 500 1000 10000",2000,99000));
    assert(!parse_receipt("R17F1 500 500 1000 10000",2000,11000,1000));
    assert(!parse_receipt("R17F1 500 500 1000 10000 extra",2000,11000));
    assert(!parse_receipt("R17F1 501 500 1000 10000",2000,11000));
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


def test_client_cannot_publish_mode_before_first_state(tmp_path):
    root = Path(__file__).resolve().parents[1]
    text=(root/"fancontrol/fancontrol.cpp").read_text()
    start=text.index("void FANCONTROL::SendCommand(int smart) {")
    end=text.index("\n}",start)+2
    cpp=tmp_path/"client.cpp"
    cpp.write_text(r'''
#include <cassert>
#include <cstring>
struct FCSHARED {char cmdLevelText[16]{};int cmdSmart=0,cmdMode=0,cmdSeq=10;};
FCSHARED s;
FCSHARED* SharedState(){return &s;}
int GetDlgItemText(int,int,char* out,unsigned){std::strcpy(out,"1");return 1;}
int InterlockedIncrement(int* n){return ++*n;}
struct FANCONTROL {
 bool ClientReady=false;int hwndDialog=0,LastCmdSeq=0,LastStateSeq=0,LastTraceSeq=0;
 int CurrentModeFromDialog(){return 3;}
 void PullSharedState(){}
 void SendCommand(int smart);
};
'''+text[start:end]+r'''
int main(){
 FANCONTROL f;f.SendCommand(-1);
 assert(s.cmdSeq==10&&s.cmdMode==0&&s.cmdLevelText[0]==0);
 f.ClientReady=true;f.SendCommand(-1);
 assert(s.cmdSeq==11&&s.cmdMode==3&&std::strcmp(s.cmdLevelText,"1")==0);
}
''')
    exe=tmp_path/"client"
    subprocess.run(["g++","-std=c++17",str(cpp),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)


def test_ready_client_resyncs_after_engine_restart(tmp_path):
    root = Path(__file__).resolve().parents[1]
    text = (root / "fancontrol/fancontrol.cpp").read_text()
    ps = text.index("void FANCONTROL::PullSharedState() {")
    pe = text.index("\n}", ps) + 2
    ss = text.index("void FANCONTROL::SendCommand(int smart) {")
    se = text.index("\n}", ss) + 2
    cpp = tmp_path / "client-generation.cpp"
    cpp.write_text(r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
using LONG=int32_t;
#define ARRAYMAX(a) (sizeof(a)/sizeof((a)[0]))
constexpr int WM__NEWDATA=1;
struct FCSHARED {
 volatile LONG stateSeq=0,cmdSeq=0,ackSeq=0;
 int mode=0,smartLevel=0,fanCtrl=0,fan1lo=0,fan1hi=0,fan2lo=0,fan2hi=0,sensors[12]{};
 int cmdMode=0,cmdSmart=-1;char cmdLevelText[16]{};
 volatile LONG traceSeq=0;char traceLines[48][160]{};
};
FCSHARED s;
FCSHARED* SharedState(){return &s;}
int GetDlgItemText(int,int,char* out,unsigned){std::strcpy(out,"1");return 1;}
int SetDlgItemText(int,int,const char*){return 1;}
int sprintf_s(char* out,size_t n,const char* fmt,unsigned v){return std::snprintf(out,n,fmt,v);}
LONG InterlockedIncrement(volatile LONG* n){return ++*n;}
void PostMessage(int,int,int,int){}
struct FANCONTROL {
 bool ClientReady=false;int hwndDialog=0,IndSmartLevel=0,uiMode=2;
 LONG LastCmdSeq=0,LastStateSeq=0,LastTraceSeq=0;
 struct FCSTATE {
  char FanCtrl=0,Fan1SpeedLo=0,Fan1SpeedHi=0,Fan2SpeedLo=0,Fan2SpeedHi=0,Sensors[12]{};
  const char* SensorName[12]{};
 } State;
 const char* gSensorNames[12]{};
 void TraceAppend(const char*){}
 int CurrentModeFromDialog(){return uiMode;}
 void ModeToDialog(int m) const {const_cast<FANCONTROL*>(this)->uiMode=m;}
 void PullSharedState();
 void SendCommand(int smart);
};
''' + text[ps:pe] + "\n" + text[ss:se] + r'''
void reset_shared(){s=FCSHARED{};s.cmdSmart=-1;}
int main(){
 reset_shared();
 FANCONTROL pulled;pulled.ClientReady=true;pulled.LastCmdSeq=7;pulled.LastStateSeq=41;pulled.LastTraceSeq=20;pulled.uiMode=3;
 s.stateSeq=1;s.cmdSeq=0;s.ackSeq=0;s.mode=2;s.smartLevel=0;
 pulled.PullSharedState();
 assert(pulled.ClientReady);
 assert(pulled.LastCmdSeq==0);
 assert(pulled.uiMode==2);
 assert(pulled.LastStateSeq==1);

 reset_shared();
 FANCONTROL early;early.ClientReady=true;early.LastCmdSeq=9;early.LastStateSeq=52;early.LastTraceSeq=30;early.uiMode=3;
 early.SendCommand(-1);
 assert(s.cmdSeq==0);
 assert(early.LastCmdSeq==0);
 assert(!early.ClientReady);
 assert(early.uiMode==3);
 s.stateSeq=1;s.mode=2;s.ackSeq=0;
 early.PullSharedState();
 assert(early.ClientReady);
 assert(early.uiMode==2);

 reset_shared();
 FANCONTROL same;same.ClientReady=true;same.LastCmdSeq=0;same.uiMode=3;
 s.stateSeq=1;s.mode=2;s.cmdSeq=0;s.ackSeq=0;
 same.SendCommand(-1);
 assert(s.cmdSeq==1&&same.LastCmdSeq==1&&s.cmdMode==3);
}
''')
    exe = tmp_path / "client-generation"
    subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-Werror", str(cpp), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
