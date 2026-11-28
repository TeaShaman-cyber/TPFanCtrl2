"""Exercise the actual pair polling code; no EC access."""
import subprocess
from pathlib import Path


def test_ec_pair_audit(tmp_path):
    root = Path(__file__).resolve().parents[1]
    src = (root / "fancontrol/fanstuff.cpp").read_text(encoding="utf-8-sig")
    start = src.index("bool FANCONTROL::ReadEcStatus(")
    end = src.index("bool FANCONTROL::ReadEcRaw(", start)
    match = src[src.index("bool FANCONTROL::SampleMatch("):src.index("bool FANCONTROL::LockECAccess(")]
    code = r"""
#include "ec_temp_quality.h"
#include "ec_tach_quality.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#define sprintf_s std::snprintf
constexpr int TRUE=1;
unsigned long long tick=1000;
unsigned long long GetTickCount64(){return tick;}
void Sleep(int ms){tick+=ms;}
struct FANCONTROL {
    struct FCSTATE {char FanCtrl, Fan2Ctrl, Fan1SpeedLo, Fan1SpeedHi, Sensors[12];};
    bool SingleFan=true, UseTWR=false, locked=false, ShowBiasedTemps=false;
    int EcTelemetryWaitMs=30, EcAuditWaitMs=-1, EcReadReady[3]={-1,-1,-1};
    int EcExtraReady[12]{};
    ec_temp::SlotPair EcSlots{};
    unsigned long long LastEcAuditLog=0;
    struct {int offs=0;} SensorOffset[12];
    ec_temp::Frame EcTempFrame{};
    bool EcTempReport=false;
    ec_tach::Frame EcTachFrame{};
    bool EcTachReport=false;
    int reads=0, scenario=0, failAt=0, lockAttempts=0;
    bool lockAllowed=true;
    std::vector<int> budgets;
    std::string trace;
    bool LockECAccess(){++lockAttempts;if(!lockAllowed)return false;locked=true;tick+=17;return true;}
    void FreeECAccess(){assert(locked);locked=false;}
    void Trace(const char* p){assert(!locked);assert(strlen(p)<160);trace+=p;}
    bool SampleMatch(FCSTATE*,FCSTATE*);
    bool ReadEcRaw(FCSTATE* p) {
        assert(locked); ++reads; tick+=100; budgets.push_back(EcAuditWaitMs);
        *p=FCSTATE{}; p->FanCtrl=(scenario==1 && reads==1)?2:1;
        p->Fan2Ctrl=(scenario==12 && reads%2)?2:p->FanCtrl;
        if(scenario==13 && reads<19)p->FanCtrl=reads%2?2:1;
        p->Sensors[5]=char(40+reads);
        EcExtraReady[5]=reads%2?1:0;
        p->Fan1SpeedLo=char(0xd4);p->Fan1SpeedHi=char(reads%2?0xd4:9);
        p->Sensors[0]=char(reads%2?9:48);
        if(EcAuditWaitMs>=0){EcReadReady[0]=1;EcReadReady[1]=reads%2?0:1;EcReadReady[2]=reads%2?0:1;}
        if(scenario>=3 && scenario<=10){
            const bool a=reads%2!=0;
            const int t[][4]={{72,9,1,0},{9,72,0,1},{9,10,0,0},{128,128,1,1},{105,68,1,1},{0,127,1,1},{72,9,-1,0},{72,9,1,0}};
            const auto& row=t[scenario-3];
            p->Sensors[0]=char(row[a?0:1]);
            EcReadReady[2]=row[a?2:3];
        }
        if(scenario==11){
            p->Fan1SpeedHi=9;
            p->Sensors[0]=65;
            EcReadReady[0]=EcReadReady[1]=EcReadReady[2]=1;
        }
        return scenario!=2 && reads!=failAt;
    }
    bool ReadEcStatus(FCSTATE*);
    void PublishEcPairAudit(const FCSTATE&, const FCSTATE&, const int*, const int*, const int*, int, unsigned long long, unsigned long long);
};
""" + match + src[start:end] + r"""
int main(){
    FANCONTROL::FCSTATE s{};
    FANCONTROL f;
    assert(f.ReadEcStatus(&s) && f.reads==2 && !f.locked && f.EcAuditWaitMs==-1);
    assert((unsigned char)s.Fan1SpeedHi==9 && s.Sensors[0]==48);
    assert(f.trace.find("a=d4d4/9 obf=1,0,0 b=09d4/48 obf=1,1,1")!=std::string::npos);
    assert(f.trace.find("tries=1 lock=17 ms=217")!=std::string::npos);
    assert(f.budgets==std::vector<int>({30,30}));
    assert(f.EcTachReport && f.EcTachFrame.begin==1000 && f.EcTachFrame.end==1217);
    assert(f.EcTachFrame.a.rpm==0xd4d4 && f.EcTachFrame.b.rpm==0x09d4);
    assert(f.EcTachFrame.a.low_ready==1 && f.EcTachFrame.a.high_ready==0);
    assert(f.EcTachFrame.b.low_ready==1 && f.EcTachFrame.b.high_ready==1);
    assert(f.EcSlots.begin==1000 && f.EcSlots.end==1217 && f.EcSlots.slots[0].a==9 && f.EcSlots.slots[0].b==48);
    assert(f.EcTempReport && f.EcTempFrame.begin==1000 && f.EcTempFrame.end==1217);
    assert(f.EcTempFrame.a==9 && f.EcTempFrame.b==48 && f.EcTempFrame.ready_a==0 && f.EcTempFrame.ready_b==1);
    assert(f.trace.find("EcTempShadow tick=1217 value=48 source=B quality=single")!=std::string::npos);
    const char* expected[]={
        "value=72 source=A quality=single",
        "value=72 source=B quality=single",
        "value=-1 source=none quality=unknown",
        "value=-1 source=none quality=unknown",
        "value=105 source=A quality=dual",
        "value=127 source=B quality=single",
        "value=-1 source=none quality=unknown",
        ""
    };
    const unsigned legacy[]={9,72,10,128,68,127,9,9};
    for(int i=0;i<8;++i){
        FANCONTROL q; q.scenario=i+3; q.ShowBiasedTemps=(i==7); q.SensorOffset[0].offs=(i==7?20:0);
        assert(q.ReadEcStatus(&s)&&q.reads==2&&!q.locked);
        assert((unsigned char)s.Sensors[0]==legacy[i]); // never change control input
        if(i==7) {assert(q.trace.find("EcTempShadow")==std::string::npos); assert(q.EcTachReport);}
        else assert(q.trace.find(expected[i])!=std::string::npos);
    }
    FANCONTROL zeroOffset; zeroOffset.ShowBiasedTemps=true;
    assert(zeroOffset.ReadEcStatus(&s));
    assert(zeroOffset.trace.find("value=48 source=B quality=single")!=std::string::npos);
    FANCONTROL sparse;
    sparse.LastEcAuditLog=GetTickCount64();
    // Even when the sparse observer suppresses a line, keep the raw frame.
    sparse.scenario=11;
    assert(sparse.ReadEcStatus(&s));
    assert(!sparse.EcTempReport && !sparse.EcTachReport);
    assert(sparse.EcTachFrame.begin>0 && sparse.EcTempFrame.a==65 && sparse.EcTempFrame.ready_b==1);
    FANCONTROL retry;retry.scenario=1;
    assert(retry.ReadEcStatus(&s) && retry.reads==4 && !retry.locked);
    assert(retry.budgets==std::vector<int>({30,30,0,0}));
    assert(retry.trace.find("tries=2")!=std::string::npos);
    assert(retry.trace.find("EcTempShadow")!=std::string::npos);
    FANCONTROL disabled;disabled.EcTelemetryWaitMs=-1;
    assert(disabled.ReadEcStatus(&s)&&disabled.trace.empty()&&disabled.budgets==std::vector<int>({-1,-1}));
    FANCONTROL dual;dual.SingleFan=false;
    assert(dual.ReadEcStatus(&s)&&dual.trace.empty()&&dual.budgets==std::vector<int>({-1,-1}));
    FANCONTROL fail;fail.scenario=2;
    assert(!fail.ReadEcStatus(&s)&&fail.reads==20&&!fail.locked&&fail.EcAuditWaitMs==-1);
    assert(fail.EcTachReport && fail.EcTachFrame.begin==0);
    assert(fail.EcTempReport && fail.EcTempFrame.begin==0);
    f.scenario=2; assert(!f.ReadEcStatus(&s) && f.EcTempFrame.begin==0);
    assert(!disabled.EcTempReport && !dual.EcTempReport);
    assert(!disabled.EcTachReport && !dual.EcTachReport && f.EcTachFrame.begin==0);
    assert(fail.budgets[0]==30&&fail.budgets[1]==30);
    for(unsigned i=2;i<fail.budgets.size();i++)assert(fail.budgets[i]==0);
    FANCONTROL nullArg;
    assert(!nullArg.ReadEcStatus(nullptr)&&nullArg.lockAttempts==0&&nullArg.reads==0);
    FANCONTROL lockFail;lockFail.lockAllowed=false;
    s.FanCtrl=77;
    assert(!lockFail.ReadEcStatus(&s)&&lockFail.lockAttempts==1&&lockFail.reads==0&&!lockFail.locked&&s.FanCtrl==77);
    for(int i:{1,2}){
        FANCONTROL partial;partial.failAt=i;
        assert(partial.ReadEcStatus(&s)&&partial.reads==4&&!partial.locked);
        assert(partial.budgets==std::vector<int>({30,30,0,0}));
        assert(partial.trace.find("tries=2")!=std::string::npos);
    }
    FANCONTROL twr;twr.UseTWR=true;
    assert(twr.ReadEcStatus(&s)&&twr.trace.empty()&&!twr.EcTachReport&&!twr.EcTempReport);
    assert(twr.budgets==std::vector<int>({-1,-1}));
    FANCONTROL expired;expired.scenario=11;expired.LastEcAuditLog=GetTickCount64()-10000;
    assert(expired.ReadEcStatus(&s)&&expired.EcTachReport&&expired.EcTempReport);
    assert(expired.trace.find("EcTempShadow")!=std::string::npos);

    // Both fan control bytes must agree, and the tenth pair is still eligible.
    FANCONTROL secondFan;secondFan.scenario=12;s.FanCtrl=77;
    auto before=GetTickCount64();
    assert(!secondFan.ReadEcStatus(&s)&&secondFan.reads==20&&!secondFan.locked&&s.FanCtrl==77);
    assert(GetTickCount64()-before==17+2000+1800);
    FANCONTROL last;last.scenario=13;
    before=GetTickCount64();
    assert(last.ReadEcStatus(&s)&&last.reads==20&&!last.locked&&s.FanCtrl==1);
    assert(GetTickCount64()-before==17+2000+1800);
    assert(last.trace.find("tries=10")!=std::string::npos);
    assert(last.EcSlots.slots[5].a==59&&last.EcSlots.slots[5].b==60);
    assert(last.EcSlots.slots[5].ready_a==1&&last.EcSlots.slots[5].ready_b==0);
    assert(s.Sensors[5]==60);
    FANCONTROL noPublish;noPublish.scenario=2;s.FanCtrl=77;
    assert(!noPublish.ReadEcStatus(&s)&&s.FanCtrl==77&&!noPublish.locked);

}
"""
    cpp = tmp_path / "audit.cpp"
    exe = tmp_path / "audit"
    cpp.write_text(code)
    subprocess.run(["g++", "-std=c++11", "-Wall", "-Wextra", "-Werror", "-I", str(root / "fancontrol"), str(cpp), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
