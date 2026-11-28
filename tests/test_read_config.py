"""Actual INI parser with synthetic Windows UI/process boundary, no device I/O."""
import subprocess
from pathlib import Path


def test_read_config(tmp_path):
    root = Path(__file__).resolve().parents[1]
    src = (root / "fancontrol/misc.cpp").read_text(encoding="utf-8-sig")
    start = src.index("static bool ParseBoundedConfigInt(")
    end = src.index("\n}", src.index("bool FANCONTROL::ParseIndexedSensorConfig(")) + 2
    defaults = (root / "fancontrol/fancontrol.cpp").read_text(encoding="utf-8-sig")
    a = defaults.index("void FANCONTROL::InitSmartLevels(")
    b = defaults.index("\n}", a) + 2
    code = r'''
#include <cassert>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <cstdarg>
#include <fstream>
#include <string>
#include <vector>
#include "smart_shadow.h"
#include "smart_live.h"
using errno_t=int;
using LPARAM=long;
using DLGPROC=void(*)();
#define setzero(a,n) memset(a,0,n)
#define ARRAYMAX(a) (sizeof(a)/sizeof((a)[0]))
#define _strnicmp strncasecmp
#define sscanf_s sscanf
#define MAKEINTRESOURCE(x) x
#define HWND_DESKTOP 0
#define FALSE 0
#define WAIT_OBJECT_0 0
#define REALTIME_PRIORITY_CLASS 5
#define HIGH_PRIORITY_CLASS 4
#define ABOVE_NORMAL_PRIORITY_CLASS 3
#define BELOW_NORMAL_PRIORITY_CLASS 1
#define IDLE_PRIORITY_CLASS 0
#define FANCONTROLVERSIONS "single"
#define FANCONTROLVERSIOND "dual"
bool g_clientMode=false;
int CreateDialogParam(int,int,int,DLGPROC,LPARAM){return 1;}
void* CreateMutex(void*,int,const char*){return reinterpret_cast<void*>(1);}
int WaitForSingleObject(void*,int){return 0;}
int GetCurrentProcess(){return 1;}
bool SetPriorityClass(int,int){return true;}
int fopen_s(FILE** f,const char* path,const char* mode){assert(strcmp(mode,"rb")==0);*f=fopen(path,mode);return *f?0:1;}
void strcpy_s(char* p,size_t n,const char* s){assert(strlen(s)<n);strcpy(p,s);}
void strncpy_s(char* p,size_t n,const char* s,size_t count){assert(count<n);size_t k=strnlen(s,count);memcpy(p,s,k);p[k]=0;}
void strcat_s(char* p,size_t n,const char* s){assert(strlen(p)+strlen(s)<n);strcat(p,s);}
int sprintf_s(char* p,size_t n,const char* f,...){va_list a;va_start(a,f);int r=vsnprintf(p,n,f,a);va_end(a);assert(r>=0&&size_t(r)<n);return r;}
struct FANCONTROL {
 int hinstapp=0,hwndDialog=0;void* hLockS=nullptr;
 static void BaseDlgProc(){}
 struct {char Fan1SpeedHi=0,Fan1SpeedLo=0,Fan2SpeedHi=0,Fan2SpeedLo=0;} State;
 struct {int temp,fan,hystUp,hystDown;} SmartLevels[32]{};
 struct {int temp1,fan1,hystUp1,hystDown1;} SmartLevels1[32]{};
 struct {int temp2,fan2,hystUp2,hystDown2;} SmartLevels2[32]{};
 struct {int offs,hystMin,hystMax;} SensorOffset[16]{};
 int FSensorOffset[16]{},IconLevels[3]{50,55,60},SensorPrev[12]{},SensorJumpLo[12]{},SensorJumpHi[12]{},SensorFlaps[12]{};
 char SensorErratic[12]{},gSensorNames[17][4]{},IgnoreSensors[256]{},MenuLabelSM1[32]{},MenuLabelSM2[32]{};
 smart_policy::Shadow SmartShadow;smart_policy::Live SmartLive;
 bool SmartMsrShadow=false,NvmeMonitorEnabled=false,R17FloorEnabled=false,StrictEcReadObf=false;
 int IndSmartLevel=0,LidSmartLevel=0,ErraticSensorGuard=1,UseTWR=0,ActiveMode=0,ManFanSpeed=1,Cycle=5,IconCycle=1,ReIcCycle=0,iFontIconB=9;
 int FanSpeedLowByte=0,NoExtSensor=0,SlimDialog=0,FanBeepFreq=0,FanBeepDura=0,NoWaitMessage=0,StartMinimized=0,NoBallons=0;
 int HK_BIOS_Method=0,HK_Manual_Method=0,HK_Smart_Method=0,HK_SM1_Method=0,HK_SM2_Method=0,HK_TG_BS_Method=0,HK_TG_BM_Method=0,HK_TG_MS_Method=0,HK_TG_12_Method=0;
 int HK_BIOS=0,HK_Manual=0,HK_Smart=0,HK_SM1=0,HK_SM2=0,HK_TG_BS=0,HK_TG_BM=0,HK_TG_MS=0,HK_TG_12=0;
 int IconColorFan=0,Lev64Norm=0,BluetoothEDR=0,ManModeExit=80,ManModeExitInternal=80,ShowBiasedTemps=0,MaxReadErrors=3,SecWinUptime=0,SecStartDelay=0,EcTelemetryWaitMs=-1;
 int SingleFan=1,PowerSuspendMode=1,ModernS0Mode=1,StayOnTop=0,ShowAll=0,ShowTempIcon=0,Log2File=0,Log2csv=0,Fahrenheit=0,Runs_as_service=0;
 int TaskbarNew=0,MaxTemp=0,iMaxTemp=0,iFarbeIconB=0,lastfan1speed=0,lastfan2speed=0,fan1speed=0,fan2speed=0,rampTick=0,rampSpeed=0;
 std::vector<std::string> traces;
 void Trace(const char* s){traces.emplace_back(s);}
 void Tracecsvod(const char*){assert(false);}
 void ShowAllToDialog(int){}
 void InitSmartLevels();
 int ReadConfig(const char*);
 bool ParseLegacyHotkey(const char (&buf)[1024]);
 bool ParseIndexedSensorConfig(const char*);
 FANCONTROL(){InitSmartLevels();}
};
''' + defaults[a:b] + "\n" + src[start:end] + r'''
void load(FANCONTROL& f,const std::string& s,bool expected=true){
 {std::ofstream out("fixture.ini");out<<s;}
 assert(bool(f.ReadConfig("fixture.ini"))==expected);
}
int main(int argc,char** argv){
 assert(argc==2);std::string scenario=argv[1];
 FANCONTROL f;
 if(scenario=="normal"){
  load(f,"Active=2\nLevel=50 1 2 3\nLevel=70 7\nlevel2=55 3\nMenuLabelSM1=quiet / comment\nIgnoreSensors= bat, gpu\nSensorName16=abc\nSensorOffset16=4 5 6\nR17FloorMonitor=1\nNvmeMonitor=1\nSmartMsrShadow=1\n");
  assert(f.ActiveMode==2&&f.SmartLevels[2].temp==-1&&f.SmartLevels2[1].temp2==-1);
  assert(f.SmartLevels[0].hystUp==2&&f.SmartLevels1[0].hystDown1==3);
  assert(std::string(f.MenuLabelSM1)=="quiet "&&std::string(f.IgnoreSensors)=="bat,gpu");
  assert(std::string(f.gSensorNames[15])=="abc"&&f.SensorOffset[15].hystMax==6);
  assert(f.R17FloorEnabled&&f.NvmeMonitorEnabled&&f.SmartMsrShadow);
 }else if(scenario=="labels"){
  load(f,"MenuLabelSM1="+std::string(200,'a')+"\nMenuLabelSM2="+std::string(200,'b')+"\n");
  assert(strlen(f.MenuLabelSM1)<=31&&strlen(f.MenuLabelSM2)<=31);
 }else if(scenario=="ignore"){
  load(f,"Active=2\nIgnoreSensors=bat\nIgnoreSensors="+std::string(300,'a')+"\n",false);
  assert(std::string(f.IgnoreSensors)=="bat"&&f.ActiveMode==1);
 }else if(scenario=="levels"||scenario=="levels2"){
  std::string data="Active=2\n";
  for(int i=0;i<32;++i)data+=(scenario=="levels"?"Level=":"Level2=")+std::string("50 1\n");
  load(f,data,false);
  assert(f.ActiveMode==1&&f.SmartLevels[5].temp==-1&&f.SmartLevels2[5].temp2==-1);
 }else if(scenario=="long_line"){
  // A continuation chunk resembling a valid opt-in must not be parsed as a new key.
  load(f,"Active=2\n"+std::string(1023,'a')+"R17FloorMonitor=1\n",false);
  assert(!f.R17FloorEnabled&&f.ActiveMode==1);
 }else if(scenario=="nul_line"){
  std::string data="Active=2\nR17FloorMonitor=1";
  data.push_back('\0');data+="invalid\n";
  load(f,data,false);
  assert(!f.R17FloorEnabled&&f.ActiveMode==1);
 }else if(scenario=="disabled_after_error"){
  load(f,"Active=2\nR17FloorMonitor=1\nNvmeMonitor=1\nSmartMsrShadow=1\nLidSmartLevel=2\nIgnoreSensors="+std::string(256,'a')+"\n",false);
  assert(!f.R17FloorEnabled&&!f.NvmeMonitorEnabled&&!f.SmartMsrShadow&&f.LidSmartLevel==0&&f.ActiveMode==1);
 }else if(scenario=="dos_eof"){
  std::string data="Active=2\r\nR17FloorMonitor=1";
  data.push_back(0x1a);data+="invalid\r\n";
  load(f,data,false);
  assert(!f.R17FloorEnabled&&f.ActiveMode==1);
 }else if(scenario=="crlf"){
  load(f,"Active=2\r\nR17FloorMonitor=1\r\nSensorName1=x\r\n"+std::string(1023,'#')+"\r\nEcTelemetryWaitMs=30");
  assert(f.ActiveMode==2&&f.R17FloorEnabled&&f.EcTelemetryWaitMs==30);
  assert(std::string(f.gSensorNames[0])=="x\n");
 }else if(scenario=="audit_fallback"){
  load(f,"Active=2\nEcTelemetryWaitMs=30\nIgnoreSensors="+std::string(256,'a')+"\n",false);
  assert(f.ActiveMode==1&&f.EcTelemetryWaitMs==-1);
 }else if(scenario=="exact_ignore"){
  load(f,"Active=2\nIgnoreSensors="+std::string(255,'a')+"\n");
  assert(strlen(f.IgnoreSensors)==255&&f.ActiveMode==2);
 }else if(scenario=="passive"){
  load(f,"Active=0\nIgnoreSensors="+std::string(256,'a')+"\n",false);
  assert(f.ActiveMode==0&&strlen(f.IgnoreSensors)==0);
 }else if(scenario=="indexed"){
  std::string data="Active=2\n";
  for(int i=1;i<=16;++i){
   data+="sEnSoRnAmE"+std::to_string(i)+"=s"+std::to_string(10+i)+"long\n";
   data+="sEnSoRoFfSeT"+std::to_string(i)+"="+std::to_string(i)+" 20 70\n";
  }
  data+="SensorName0=bad\nSensorName17=bad\nSensorName01=bad\nSensorOffset17=999\nSensorOffset01=999\n";
  data+="SensorOffset16=9\n";
  load(f,data);
  for(int i=0;i<16;++i){
   assert(std::string(f.gSensorNames[i])=="s"+std::to_string(11+i));
   assert(f.SensorOffset[i].offs==(i==15?9:i+1));
   assert(f.SensorOffset[i].hystMin==20&&f.SensorOffset[i].hystMax==70);
  }
  assert(f.gSensorNames[16][0]==0);
 }else if(scenario=="hotkeys"){
  load(f,"HK_BIOS=1 F1\nHK_Manual=2 X\nHK_Smart=3 F12\nHK_SM1=4 F2\nHK_SM2=5 Y\nHK_TG_BS=1 Z\nHK_TG_BM=2 F3\nHK_TG_MS=3 A\nHK_TG_12=4 F4\n");
  assert(f.HK_BIOS_Method==1&&f.HK_BIOS==0x70);
  assert(f.HK_Manual_Method==2&&f.HK_Manual=='X');
  assert(f.HK_Smart_Method==3&&f.HK_Smart==0x7b);
  assert(f.HK_SM1_Method==4&&f.HK_SM1==0x71);
  assert(f.HK_SM2_Method==5&&f.HK_SM2=='Y');
  assert(f.HK_TG_BS_Method==1&&f.HK_TG_BS=='Z');
  assert(f.HK_TG_BM_Method==2&&f.HK_TG_BM==0x72);
  assert(f.HK_TG_MS_Method==3&&f.HK_TG_MS=='A');
  assert(f.HK_TG_12_Method==4&&f.HK_TG_12==0x73);
 }else if(scenario=="numeric_audit"){
  for(const char* value:{"","abc","0oops","1.5","0x1","31","-2","9999999999999999999999","30 trailing","+"}){
   FANCONTROL a;load(a,std::string("Active=2\nEcTelemetryWaitMs=30\nEcTelemetryWaitMs=")+value+"\n");
   assert(a.EcTelemetryWaitMs==-1&&a.ActiveMode==2);
  }
  for(int value=-1;value<=30;++value){
   FANCONTROL a;load(a,"EcTelemetryWaitMs= "+std::to_string(value)+" // explanation\n");
   assert(a.EcTelemetryWaitMs==value);
  }
  for(const char* value:{"","garbage","-1","2","1garbage","9999999999999999999999999"}){
   FANCONTROL a;load(a,std::string("StrictEcReadObf=1\nStrictEcReadObf=")+value+"\n");
   assert(!a.StrictEcReadObf);
  }
  {FANCONTROL a;load(a,"StrictEcReadObf= 1 // explanation\n");assert(a.StrictEcReadObf);}
  {FANCONTROL a;load(a,"StrictEcReadObf=0");assert(!a.StrictEcReadObf);}
 }else if(scenario=="timer_bounds"){
  for(const char* value:{"0","-1","abc","1oops","2147484","999999999999999999999999"}){
   FANCONTROL a;load(a,std::string("Active=2\nCycle=1\nCycle=")+value+"\n",false);
   assert(a.Cycle==5&&a.ActiveMode==1);
  }
  for(const char* value:{"-1","abc","2147484","1.5"}){
   FANCONTROL a;load(a,std::string("Active=2\nReIcCycle=600\nReIcCycle=")+value+"\n",false);
   assert(a.ReIcCycle==0&&a.ActiveMode==1);
  }
  for(const char* value:{"0","60","-1","abc","1.5"}){
   FANCONTROL a;load(a,std::string("Active=2\nIconCycle=3\nIconCycle=")+value+"\n",false);
   assert(a.IconCycle==1&&a.ActiveMode==1);
  }
  {FANCONTROL a;load(a,"Active=2\nCycle=1 // comment\nIconCycle=59\nReIcCycle=600");
   assert(a.Cycle==1&&a.IconCycle==59&&a.ReIcCycle==600&&a.ActiveMode==2);}
  {FANCONTROL a;load(a,"Cycle=2147483\nReIcCycle=2147483");
   assert(a.Cycle==2147483&&a.ReIcCycle==2147483);}
  {FANCONTROL a;load(a,"Active=0\nCycle=-1",false);
   assert(a.ActiveMode==0&&a.Cycle==5);}
 }else if(scenario=="boundary"){
  std::string data="Active=2\n";
  for(int i=0;i<31;++i){data+="Level="+std::to_string(40+i)+" 1\n";data+="Level2="+std::to_string(45+i)+" 2\n";}
  load(f,data);
  assert(f.ActiveMode==2&&f.SmartLevels[30].temp==70&&f.SmartLevels[31].temp==-1&&f.SmartLevels2[30].temp2==75&&f.SmartLevels2[31].temp2==-1);
 }else assert(false);
}
'''
    cpp = tmp_path / "read_config.cpp"
    exe = tmp_path / "read_config"
    cpp.write_text(code)
    subprocess.run(["g++", "-std=c++17", "-I", str(root / "fancontrol"),
                    str(cpp), "-o", str(exe)], check=True)
    for scenario in ("normal", "boundary", "labels", "ignore", "levels", "levels2", "long_line", "nul_line", "disabled_after_error", "exact_ignore", "passive", "indexed", "hotkeys", "dos_eof", "crlf", "audit_fallback", "numeric_audit", "timer_bounds"):
        subprocess.run([str(exe), scenario], cwd=tmp_path, check=True)
