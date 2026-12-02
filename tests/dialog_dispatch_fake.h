#pragma once
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <map>
#include <string>
#include <vector>
#include "tach_display.h"
#include "smart_live.h"
using LONG=int32_t;
using ULONG=unsigned long;
using DWORD=unsigned long;
using BOOL=int;
using WPARAM=uintptr_t;
#include "sharedstate.h"

// Test doubles for OS and I/O boundaries only; production dispatch bodies
// and qualification/display projection are compiled verbatim by the harness.
#define sprintf_s std::snprintf
inline void strcpy_s(char* d,size_t n,const char* s){assert(strlen(s)<n);memcpy(d,s,strlen(s)+1);}
inline void strcat_s(char* d,size_t n,const char* s){assert(strlen(d)+strlen(s)<n);strcat(d,s);}
inline size_t strlen_s(const char* s,size_t n){return strnlen(s,n);}
#define __min std::min
#define __max std::max
constexpr unsigned WM__DISMISSDLG=1029, WM__GETDATA=1028, IDCANCEL=2;
constexpr unsigned INFINITE=0xffffffff, WAIT_OBJECT_0=0, WM_ENDSESSION=22, WM_COMMAND=273;
bool g_clientMode=false;
uint64_t tick=2000,published=0;
unsigned wait_result=WAIT_OBJECT_0;
constexpr unsigned WAIT_TIMEOUT=258;
DWORD worker_exit=1;
bool exit_query_ok=true;
unsigned last_wait_ms=0;
bool dismiss_post_ok=true;
int dismiss_posts=0,timer_kills=0;
bool service_stop=false;
bool ServiceStopRequested(){return service_stop;}
int closes=0, stale_calls=0, end_sessions=0, close_posts=0, poll_posts=0;
std::string manual="1";
std::map<int,std::string> fields;
FCSHARED shared{};
bool have_shared=true;
FCSHARED* SharedState(){return have_shared?&shared:nullptr;}
int engine_tach_mode=1;
int SharedState_QualifiedTachMode(){return engine_tach_mode;}
uint64_t SharedState_ReadQualifiedTach(){return published;}
void SharedState_PublishQualifiedTach(uint64_t w){published=w;}
void SharedState_MarkTachStale(){++stale_calls;}
void SharedState_PublishTach(unsigned char,unsigned char,unsigned char,unsigned char,bool){}
void InterlockedIncrement(volatile LONG* p){*p=*p+1;}
uint64_t GetTickCount64(){return tick;}
uint32_t GetTickCount(){return static_cast<uint32_t>(tick);}
unsigned WaitForSingleObject(int,unsigned ms){last_wait_ms=ms;return wait_result;}
BOOL GetExitCodeThread(int,DWORD* result){*result=worker_exit;return exit_query_ok;}
BOOL CloseHandle(int h){assert(h!=0);++closes;return 1;}
void KillTimer(int,int){++timer_kills;}
void Sleep(unsigned ms){tick+=ms;}
BOOL PostMessage(int,unsigned msg,int,int){if(msg==WM_COMMAND)++close_posts;if(msg==WM__GETDATA)++poll_posts;if(msg==WM__DISMISSDLG){++dismiss_posts;return dismiss_post_ok;}return 1;}
void SendMessage(int,unsigned msg,int,int){if(msg==WM_ENDSESSION)++end_sessions;}
void SetDlgItemText(int,int id,const char* s){fields[id]=s;if(id==8310)manual=s;}
int GetDlgItem(int,int id){return id;}
void GetDlgItemText(int,int,char* b,size_t n){strcpy_s(b,n,manual.c_str());}
void GetWindowTextA(int,char* b,size_t n){strcpy_s(b,n,manual.c_str());}

#include "e490_rpm.h"
struct FANCONTROL {
    bool delegated=false, rpm_start_ok=false, E490RpmEnabled=false;
    int rpm_starts=0, rpm_stops=0, rpm_polls=0;
    bool E490RpmOwnsEc() const{return delegated;}
    bool StartE490Rpm(int){++rpm_starts;delegated=rpm_start_ok;return rpm_start_ok;}
    void RequestE490Stop(){++rpm_stops;}
    bool PollE490Rpm(){++rpm_polls;return delegated;}
    struct FCSTATE {
        char FanCtrl=1,Fan2Ctrl=1,Fan1SpeedLo=0x5b,Fan1SpeedHi=9,Fan2SpeedLo=0x5b,Fan2SpeedHi=9;
        char Sensors[12]{};
        int SensorAddr[12]{};
        const char* SensorName[12]{};
    } State;
    struct Offset {int offs=0,hystMin=-1,hystMax=-1;} SensorOffset[16];
    struct Resettable {bool on=false;int resets=0;void reset(){++resets;}bool enabled()const{return on;}} SmartLive,SmartShadow;
    struct LockBase {bool available=true;int calls=0,unlocks=0;
        bool LockImpl(int,bool* abandoned){++calls;*abandoned=false;return available;}
        void Unlock(){++unlocks;}
    };
    struct FakeMutex : LockBase {bool Lock(int n,bool* a){return LockImpl(n,a);}} EcAccess;
    int m_fanTimer=1,m_titleTimer=2,m_iconTimer=3,m_renewTimer=4;
    int hwndDialog=1,hThread=1,ReadErrorCount=0,MaxReadErrors=3;
    bool restorePending=false,isPowerSuspendState=false,m_needClose=false,lid=false;
    bool m_closeCommitted=false,FinalSeen=false,Runs_as_service=false;
    int restoreGoodReads=0,savedMode=3;
    uint32_t restoreNotBefore=0;
    int ActiveMode=1,SingleFan=1,UseTWR=0,EcTelemetryWaitMs=5;
    bool StrictEcReadObf=false,EcTachReport=false,FanCommandPending=false,R17FloorAdmitted=false;
    ec_tach::Frame EcTachFrame{1000,1700,{2395,1,1},{2396,1,1}};
    smart_policy::PollTiming SmartPoll{900,950,1750,1800,1900};
    uint64_t CpuEpoch=1,CpuPollEpoch=1,TachDisplayCutoff=0;
    cpu_msr::Frame CpuMsrFrame{};
    int MaxTemp=0,iMaxTemp=0,icontemp=0,ControlEcMax=0;
    bool QualifiedThermalActive=false,ThermalFault=false;
    int CurrentMode=3,PreviousMode=3,IndSmartLevel=0,ManModeExitInternal=100;
    int SlimDialog=0,StayOnTop=0,Fahrenheit=0,ShowAll=0,ShowBiasedTemps=0,ErraticSensorGuard=0;
    int SensorPrev[12]{},SensorJumpLo[12]{},SensorJumpHi[12]{},SensorFlaps[12]{};
    char SensorErratic[12]{},IgnoreSensors[256]{};
    int fan1speed=2500,lastfan1speed=0,fan2speed=2500,lastfan2speed=0,fanctrl2=0;
    char Title2[128]{},CurrentStatus[256]{},CurrentStatuscsv[256]{};
    LONG LastCmdSeq=0;
    bool spun=true,command_ok=true;
    int temp_observes=0,thermal_qualifies=0,smart_live_calls=0,smart_calls=0,smart_shadow_calls=0,joint_ok=0,joint_fail=0,drains=0;
    std::vector<int> commands;
    std::vector<std::string> traces;
    FANCONTROL(){for(auto& p:State.SensorName)p="CPU";State.Sensors[0]=65;}
    void Trace(const char* s){traces.emplace_back(s);}
    void DrainTrace(){++drains;}
    void ObserveEcTempGate(bool){++temp_observes;}
    void QualifyThermalInput(bool){++thermal_qualifies;}
    void LogCpuMsr(){}
    void UpdateTempDisplay(){}
    int ShowAllFromDialog(){return ShowAll;}
    int CurrentModeFromDialog(){return CurrentMode;}
    void ModeToDialog(int m){CurrentMode=m;}
    void SwitchSmartLevel(int n){IndSmartLevel=n;}
    bool LidHoldsMode()const{return lid;}
    bool SetFan(const char*,int v,bool final=false){commands.push_back(v);if(final&&command_ok)FinalSeen=true;return command_ok;}
    bool FanSpunUp()const{return spun;}
    void SmartControl(){++smart_calls;}
    bool SmartLiveControl(){++smart_live_calls;return true;}
    void ObserveSmartShadow(){++smart_shadow_calls;}
    void LogJointPoll(bool ok,uint64_t,int,int,bool,int,bool){if(ok)++joint_ok;else ++joint_fail;}
    bool HandleData(bool);
    void ComputeDisplayedMaximum();
    void UpdateFanDisplay();
    void UpdateSensorDisplay();
    void UpdateStatusDisplay();
    void ExchangeDialogState();
    bool ApplyDialogControl(bool);
    void TraceDialogModeChange();
    bool RunManualDialogControl(bool);
    void CompleteSuccessfulPoll();
    void HandleFailedPoll(bool);
    int Log2csv=0,csv_calls=0,ipc_pulls=0,client_requests=0,workers_created=0;
    uint64_t JointPollSeq=0;
    static int FANCONTROL_Thread(void*){return 0;}
    int CreateThread(int(*)(void*),void*){++workers_created;return 2;}
    void SendCommand(int){++client_requests;}
    void GetDataMessage();
    ULONG EndSessionMessage(WPARAM);
    ULONG OnEndSession(WPARAM);
    ULONG OnTimer(WPARAM);
    void PullSharedState(){++ipc_pulls;}
    void Tracecsv(const char*){++csv_calls;}
    void PollTimerTick();
    ULONG OnNewData(WPARAM);
    bool TryClose(bool sessionEnding=false);
    void ObserveEcTachQuality(bool);
    bool QualifiedTachDisplayEnabled()const;
    void RefreshTachDisplay();
    void InvalidateTachDisplay();
};
inline void reset_fixture(){
    g_clientMode=false;tick=2000;published=0;engine_tach_mode=1;wait_result=WAIT_OBJECT_0;
    worker_exit=1;exit_query_ok=true;last_wait_ms=0;dismiss_post_ok=true;dismiss_posts=timer_kills=0;service_stop=false;
    closes=stale_calls=end_sessions=close_posts=poll_posts=0;
    manual="1";fields.clear();shared=FCSHARED{};shared.cmdSmart=-1;have_shared=true;
}
