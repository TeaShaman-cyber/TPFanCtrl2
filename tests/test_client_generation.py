"""Exercise actual client shared-state methods across an engine restart; no Windows or EC access."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
source = (root / "fancontrol/fancontrol.cpp").read_text(encoding="utf-8-sig")

def extract(name):
    start = source.index(name)
    brace = source.index("{", start)
    depth, end = 1, brace + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]

pull = extract("void FANCONTROL::PullSharedState()")
send = extract("void FANCONTROL::SendCommand(int smart)")

preamble = r"""
#include <cstdint>
#include <cstdio>
#include <cstring>
using LONG = int32_t;
using DWORD = uint32_t;
#define ARRAYMAX(a) (sizeof(a)/sizeof((a)[0]))
constexpr int WM__NEWDATA=1;
struct FCSHARED {
 volatile LONG stateSeq,cmdSeq,ackSeq;
 int mode,smartLevel,fanCtrl,fan1lo,fan1hi,fan2lo,fan2hi,sensors[12];
 int cmdMode,cmdSmart; char cmdLevelText[16];
 volatile LONG traceSeq; char traceLines[48][160];
 LONG tachVersion; volatile LONG tachSample1,tachSample2;
};
static FCSHARED shared_state{};
FCSHARED* SharedState(){return &shared_state;}
LONG InterlockedIncrement(volatile LONG* p){return ++*p;}
void PostMessage(int,int,int,int){}
int GetDlgItemText(int,int,char* out,int n){
 const char* s="1"; std::snprintf(out,n,"%s",s); return 1;
}
struct FANCONTROL {
 LONG LastCmdSeq=0,LastStateSeq=0,LastTraceSeq=0;
 int hwndDialog=0,IndSmartLevel=0,uiMode=2,traces=0;
 struct FCSTATE {
   char FanCtrl=0,Fan1SpeedLo=0,Fan1SpeedHi=0,Fan2SpeedLo=0,Fan2SpeedHi=0,Sensors[12]{};
   const char* SensorName[12]{};
 } State;
 const char* gSensorNames[12]{};
 void TraceAppend(const char*){++traces;}
 int CurrentModeFromDialog(){return uiMode;}
 void ModeToDialog(int m) const {const_cast<FANCONTROL*>(this)->uiMode=m;}
 void PullSharedState();
 void SendCommand(int);
};
"""

main = r"""
void reset_shared(){
 std::memset(&shared_state,0,sizeof(shared_state));
 shared_state.cmdSmart=-1;
}
int main(){
 int failures=0;
 auto check=[&](bool ok,const char* n){std::printf("%s %s\n",ok?"PASS":"FAIL",n);failures+=!ok;};

 reset_shared();
 FANCONTROL pulled; pulled.LastCmdSeq=7; pulled.LastStateSeq=41; pulled.uiMode=3;
 shared_state.stateSeq=1; shared_state.cmdSeq=0; shared_state.ackSeq=0;
 shared_state.mode=2; shared_state.smartLevel=0; shared_state.fanCtrl=1;
 pulled.PullSharedState();
 check(pulled.LastCmdSeq==0 && pulled.uiMode==2 && shared_state.cmdSeq==0,
       "client resyncs to new engine generation without replay");

 reset_shared();
 FANCONTROL early; early.LastCmdSeq=9; early.LastStateSeq=52; early.uiMode=3;
 early.SendCommand(-1);
 check(shared_state.cmdSeq==0 && early.LastCmdSeq==0 && early.uiMode==3,
       "stale command suppressed before first new publication");
 shared_state.stateSeq=1; shared_state.mode=2; shared_state.ackSeq=0;
 early.PullSharedState();
 check(early.uiMode==2,"client adopts Smart after first new publication");

 reset_shared();
 FANCONTROL same; same.LastCmdSeq=0; same.uiMode=3;
 shared_state.stateSeq=1; shared_state.mode=2; shared_state.cmdSeq=0; shared_state.ackSeq=0;
 same.SendCommand(-1);
 check(shared_state.cmdSeq==1 && same.LastCmdSeq==1 && shared_state.cmdMode==3,
       "same-generation manual command still published");
 return failures?1:0;
}
"""

code = preamble + pull + "\n" + send + main

def test_client_resyncs_across_engine_generation(tmp_path):
    p = tmp_path / "client-generation.cpp"
    p.write_text(code)
    exe = p.with_suffix("")
    subprocess.run(
        ["g++","-std=c++17","-Wall","-Wextra","-Werror",str(p),"-o",str(exe)],
        check=True,
    )
    subprocess.run([str(exe)], check=True)
