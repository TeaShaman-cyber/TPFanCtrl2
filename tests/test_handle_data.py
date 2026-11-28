"""Characterize the entire HandleData body with fake UI and no physical I/O."""
import subprocess
from pathlib import Path


def test_handle_data(tmp_path):
    root = Path(__file__).resolve().parents[1]
    src = (root / "fancontrol/fanstuff.cpp").read_text(encoding="utf-8-sig")
    start = src.index("void FANCONTROL::ComputeLegacyTemperature(")
    end = src.index("\n}", src.index("bool FANCONTROL::HandleData(")) + 2
    code = r'''
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <string>
#include <vector>
#include <map>
#include "cpu_msr.h"
#define __min std::min
#define __max std::max
int sprintf_s(char* b,size_t n,const char* f,...){
    va_list a;va_start(a,f);int r=vsnprintf(b,n,f,a);va_end(a);
    assert(r>=0 && size_t(r)<n);return r;
}
void strcpy_s(char* b,size_t n,const char* s){assert(strlen(s)<n);strcpy(b,s);}
void strcat_s(char* b,size_t n,const char* s){assert(strlen(b)+strlen(s)<n);strcat(b,s);}
size_t strlen_s(const char* b,size_t n){return strnlen(b,n);}
std::string manual="1";
std::map<int,std::string> labels;
void SetDlgItemText(int,int id,const char* s){labels[id]=s;if(id==8310)manual=s;}
void GetDlgItemText(int,int,char* s,size_t n){strcpy_s(s,n,manual.c_str());}
int GetDlgItem(int,int id){return id;}
void GetWindowTextA(int id,char* s,size_t n){GetDlgItemText(0,id,s,n);}
bool g_clientMode=false;
unsigned long long GetTickCount64(){return 1000;}
struct FCSHARED{
    long stateSeq=0,cmdSeq=0,ackSeq=0;
    int mode=0,smartLevel=0,fanCtrl=0,fan1lo=0,fan1hi=0,fan2lo=0,fan2hi=0,sensors[12]{};
    int cmdMode=0,cmdSmart=-1;char cmdLevelText[16]{};
};
FCSHARED* attached=nullptr;
FCSHARED* SharedState(){return attached;}
void InterlockedIncrement(long* p){++*p;}
void SharedState_PublishTach(char,char,char,char,bool){}
struct FANCONTROL{
    struct FCSTATE{
        char FanCtrl=1,Fan2Ctrl=1,Fan1SpeedLo=0xd4,Fan1SpeedHi=9,Fan2SpeedLo=0xd4,Fan2SpeedHi=9;
        char Sensors[12]{};int SensorAddr[12]{};const char* SensorName[12]{};
    } State;
    struct {int offs=0,hystMin=-1,hystMax=-1;} SensorOffset[16];
    int SensorPrev[12]{},SensorJumpLo[12]{},SensorJumpHi[12]{},SensorFlaps[12]{};
    char SensorErratic[12]{},IgnoreSensors[256]{},Title2[128]{},CurrentStatus[256]{},CurrentStatuscsv[256]{};
    int MaxTemp=0,iMaxTemp=0,icontemp=0,hwndDialog=0,Fahrenheit=0,fanctrl2=0,SlimDialog=0,StayOnTop=0;
    int fan1speed=0,lastfan1speed=0,fan2speed=0,lastfan2speed=0,ShowAll=0,ShowBiasedTemps=0,ErraticSensorGuard=0;
    int CurrentMode=3,PreviousMode=3,IndSmartLevel=0,ManModeExitInternal=85,ControlEcMax=0;
    long LastCmdSeq=0;
    bool StrictEcReadObf=false,SingleFan=true,FanCommandPending=false,QualifiedThermalActive=false,ThermalFault=false;
    unsigned CpuPollEpoch=1,CpuEpoch=1;
    cpu_msr::Frame CpuMsrFrame;
    struct Shadow {int resets=0;bool active=false;void reset(){++resets;}bool enabled(){return active;}} SmartShadow,SmartLive;
    std::vector<int> writes;
    std::vector<std::string> order;
    bool setOK=true,spun=true;
    int legacy=0,live=0,qualify=0,joint=0,observe=0,smartSwitch=0,displayUpdates=0;
    int loggedMode=0,loggedLevel=0,loggedMax=0;bool loggedAck=false,loggedOK=false;
    FANCONTROL(){for(int i=0;i<12;++i){State.SensorName[i]=i==0?"CPU":i==1?"BAT":"A";State.SensorAddr[i]=0x78+i;}State.Sensors[0]=65;}
    void ComputeLegacyTemperature();
    void UpdateLegacyDisplay();
    bool HandleData(bool);
    void Trace(const char*){}
    int CurrentModeFromDialog(){return CurrentMode;}
    void UpdateTempDisplay(){++displayUpdates;}
    void ShowAllFromDialog(){}
    void SwitchSmartLevel(int s){IndSmartLevel=s;++smartSwitch;}
    void ModeToDialog(int m){CurrentMode=m;}
    void QualifyThermalInput(bool){++qualify;order.push_back("qualify");}
    void LogCpuMsr(){}
    bool SetFan(const char*,int n){writes.push_back(n);order.push_back("write");if(setOK)State.FanCtrl=n;FanCommandPending=!setOK;return setOK;}
    void ObserveSmartShadow(){}
    bool SmartLiveControl(){++live;return true;}
    void SmartControl(){++legacy;}
    bool FanSpunUp(){return spun;}
    void LogJointPoll(bool ok,unsigned long long,int mode,int level,bool ack,int max,bool result){
        assert(ok);++joint;loggedMode=mode;loggedLevel=level;loggedAck=ack;loggedMax=max;loggedOK=result;order.push_back("joint");
    }
    void ObserveR17Floor(){++observe;order.push_back("observe");}
};
''' + src[start:end] + r'''
int main(){
    // Client mode must never execute control or consume a shared command.
    {FANCONTROL f;FCSHARED s;s.cmdSeq=1;s.cmdMode=1;attached=&s;g_clientMode=true;
     assert(f.HandleData(true)&&f.writes.empty()&&f.qualify==0&&f.observe==0&&s.ackSeq==0);
     attached=nullptr;g_clientMode=false;}
    // Raw display keeps the highest eligible sensor and rejects sentinel values.
    {FANCONTROL f;strcpy(f.IgnoreSensors,"BAT");f.State.Sensors[1]=96;f.State.Sensors[2]=128;
     f.State.Sensors[3]=66;f.HandleData(false);assert(f.MaxTemp==66&&f.iMaxTemp==3&&f.observe==0);}

    // The parser permits 255 characters; both delimiters and NUL need space.
    {FANCONTROL f;std::string names=std::string(251,'z')+",BAT";
     strcpy(f.IgnoreSensors,names.c_str());f.State.Sensors[1]=96;
     f.HandleData(false);assert(f.MaxTemp==65);}
    // Known repeated jump endpoints: do not count a quarantined slot as maximum.
    {FANCONTROL f;f.ErraticSensorGuard=1;f.State.Sensors[0]=60;
     for(int i=0;i<4;++i){f.State.Sensors[1]=i%2?96:60;f.HandleData(false);}
     assert(f.SensorErratic[1]&&f.MaxTemp==60);}
    {FANCONTROL f;f.ShowBiasedTemps=1;f.SensorOffset[0].offs=5;f.HandleData(false);assert(f.MaxTemp==60);
     f.SensorOffset[0].hystMin=60;f.SensorOffset[0].hystMax=70;f.HandleData(false);assert(f.MaxTemp==65);}
    {FANCONTROL f;f.fan1speed=2500;f.State.Fan1SpeedHi=0xff;f.State.Fan1SpeedLo=0xff;
     f.HandleData(false);assert(f.fan1speed==2500);}

    // Display-only behavior stays identical through extraction, including invalid slots.
    {FANCONTROL f;manual="1";labels.clear();f.SlimDialog=1;f.StayOnTop=1;f.Fahrenheit=1;f.ShowAll=1;
     f.State.Sensors[1]=128;f.HandleData(false);
     assert(labels[8103]=="149° F"&&labels[8102]=="2516 RPM");
     assert(labels[8101].find("1 CPU 149° F\r\n")!=std::string::npos);
     assert(labels[8101].find("2 BAT n/a\r\n")!=std::string::npos);
     assert(f.displayUpdates==0&&f.icontemp==65);}
    {FANCONTROL f;manual="1";labels.clear();f.SlimDialog=1;f.SingleFan=false;f.ShowAll=1;
     f.State.FanCtrl=128;f.State.Fan2Ctrl=128;f.State.Sensors[1]=0;
     f.HandleData(false);
     assert(labels[8103]=="65° C"&&labels[8102]=="2516/2516 RPM");
     assert(labels[8101].find("1 CPU 65° C (0x78)")!=std::string::npos);
     assert(labels[8101].find("2 BAT n/a (0x79)")!=std::string::npos);}
    {FANCONTROL f;manual="1";labels.clear();f.HandleData(false);
     assert(f.displayUpdates==1&&labels[8101].empty()&&labels[8103]=="65° C");
     assert(std::string(f.CurrentStatus).find("Switch: 65° C")!=std::string::npos);}
    // Preserve existing mode authority: handback only when needed.
    {FANCONTROL f;f.CurrentMode=1;f.HandleData(true);
     assert(f.writes==std::vector<int>{128}&&f.joint==1&&f.loggedLevel==1&&f.loggedMode==1);
     assert(f.order==std::vector<std::string>({"qualify","write","joint","observe"}));}
    {FANCONTROL f;f.CurrentMode=1;f.State.FanCtrl=128;f.HandleData(true);assert(f.writes.empty());}
    {FANCONTROL f;f.CurrentMode=2;f.SmartLive.active=true;f.HandleData(true);assert(f.live==1&&f.legacy==0);}
    {FANCONTROL f;f.CurrentMode=2;f.SmartLive.active=true;f.SingleFan=false;f.HandleData(true);assert(f.live==0&&f.legacy==1);}
    {FANCONTROL f;f.CurrentMode=2;f.HandleData(true);assert(f.legacy==1);}
    // Manual parsing, disengaged spin-up and rejection of out-of-range levels.
    for(const char* text:{"7","0x7","0X7","x'7"}){
        FANCONTROL f;manual=text;assert(f.HandleData(true));assert(f.writes==std::vector<int>{7});
    }
    {FANCONTROL f;manual="64";f.spun=false;f.HandleData(true);assert(f.writes==std::vector<int>{7});}
    {FANCONTROL f;manual="64";f.HandleData(true);assert(f.writes==std::vector<int>{64});}
    for(const char* text:{"-1","256"}){FANCONTROL f;manual=text;assert(!f.HandleData(true)&&f.writes.empty());}
    {FANCONTROL f;manual="7";f.setOK=false;assert(!f.HandleData(true));
     assert(f.FanCommandPending&&f.observe==0&&f.joint==1&&!f.loggedOK);}
    // A command is acknowledged once; raw shared state precedes the actuation.
    {FANCONTROL f;FCSHARED s;s.cmdSeq=1;s.cmdMode=3;strcpy(s.cmdLevelText,"7");attached=&s;manual="1";
     assert(f.HandleData(true)&&s.ackSeq==1&&s.stateSeq==1&&s.fanCtrl==1&&f.writes==std::vector<int>{7});
     f.HandleData(true);assert(s.stateSeq==2&&f.writes.size()==1);attached=nullptr;}
    {FANCONTROL f;FCSHARED s;s.cmdSeq=2;s.cmdSmart=1;attached=&s;manual="1";
     f.HandleData(false);f.HandleData(false);assert(f.smartSwitch==1&&s.smartLevel==1&&s.ackSeq==2);
     attached=nullptr;}
    // Qualified manual exit: stale/invalid CPU or thermal fault cannot hold Manual.
    for(int scenario=0;scenario<5;++scenario){
        FANCONTROL f;manual="1";f.QualifiedThermalActive=true;f.ControlEcMax=65;
        f.CpuMsrFrame.valid=true;f.CpuMsrFrame.package=65;f.CpuMsrFrame.hottest=65;f.CpuMsrFrame.time_ms=1000;
        if(scenario==1)f.CpuEpoch=2;
        if(scenario==2)f.CpuMsrFrame.time_ms=400;
        if(scenario==3)f.ThermalFault=true;
        if(scenario==4)f.CpuMsrFrame.hottest=86;
        f.HandleData(true);assert(f.CurrentMode==(scenario==0?3:2)&&f.joint==1);
    }
    {FANCONTROL f;manual="1";f.State.Sensors[0]=86;f.HandleData(true);assert(f.CurrentMode==2);}
}
'''
    cpp = tmp_path / "handle_data.cpp"
    exe = tmp_path / "handle_data"
    cpp.write_text(code)
    subprocess.run(["g++", "-std=c++17", "-funsigned-char", "-I",
                    str(root / "fancontrol"), str(cpp), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
