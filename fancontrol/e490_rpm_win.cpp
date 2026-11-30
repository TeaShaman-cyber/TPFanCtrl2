#include "_prec.h"
#include "fancontrol.h"
#include "e490_rpm.h"
#include <ctime>
extern bool g_clientMode;
namespace {
constexpr const char* python="C:\\Theseus\\E490\\venv\\Scripts\\python.exe";
constexpr const char* pilot="C:\\Theseus\\E490\\TPFan\\rpm_pilot.py";
constexpr const char* pending="C:\\Theseus\\E490\\firmware\\rpm-pilot.pending.json";
constexpr const char* stopfile="C:\\Theseus\\E490\\firmware\\rpm-pilot.stop";
constexpr const char* statusfile="C:\\Theseus\\E490\\firmware\\rpm-native.status";
bool exists(const char* path) {return GetFileAttributesA(path)!=INVALID_FILE_ATTRIBUTES;}
bool marker_pending(){
    if(exists(pending))return true;
    return GetLastError()!=ERROR_FILE_NOT_FOUND;
}
bool remove_if_present(const char* path) {return DeleteFileA(path)||GetLastError()==ERROR_FILE_NOT_FOUND;}
bool platform() {
    HKEY key=nullptr;
    if(RegOpenKeyExA(HKEY_LOCAL_MACHINE,"HARDWARE\\DESCRIPTION\\System\\BIOS",0,KEY_QUERY_VALUE,&key)!=ERROR_SUCCESS)return false;
    char model[128]{},bios[128]{};
    DWORD a=sizeof(model)-1,b=sizeof(bios)-1,ta=0,tb=0,major=0,minor=0,ma=sizeof(major),mi=sizeof(minor),tm=0,tn=0;
    bool ok=RegQueryValueExA(key,"SystemProductName",nullptr,&ta,reinterpret_cast<BYTE*>(model),&a)==ERROR_SUCCESS &&
      RegQueryValueExA(key,"BIOSVersion",nullptr,&tb,reinterpret_cast<BYTE*>(bios),&b)==ERROR_SUCCESS &&
      RegQueryValueExA(key,"ECFirmwareMajorRelease",nullptr,&tm,reinterpret_cast<BYTE*>(&major),&ma)==ERROR_SUCCESS &&
      RegQueryValueExA(key,"ECFirmwareMinorRelease",nullptr,&tn,reinterpret_cast<BYTE*>(&minor),&mi)==ERROR_SUCCESS &&
      ta==REG_SZ && tb==REG_SZ && tm==REG_DWORD && tn==REG_DWORD && major==1 && minor==23 &&
      strncmp(model,"20N8",4)==0 && strncmp(bios,"R0YET55W",8)==0;
    RegCloseKey(key);
    return ok;
}
}
void FANCONTROL::InitE490Rpm() {
    E490RpmEnabled=E490RpmEnabled && !g_clientMode && SingleFan && !UseTWR && !SlimDialog && platform();
    if(E490RpmEnabled && marker_pending())E490RpmDelegated.store(true);
    E490RpmEnabled=E490RpmEnabled && exists(python) && exists(pilot);
}
bool FANCONTROL::StartE490Rpm(int rpm) {
    if(!E490RpmEnabled || g_clientMode || !ActiveMode || Runs_as_service || hThread ||
       isPowerSuspendState || restorePending || m_needClose || E490RpmOwnsEc())return false;
    if(marker_pending()){
        E490RpmDelegated.store(true);
        Trace("E490 RPM: existing restoration marker; normal polling blocked");
        return false;
    }
    if(!remove_if_present(stopfile) || !remove_if_present(statusfile))return false;
    if((static_cast<unsigned char>(State.FanCtrl)!=128 || FanCommandPending) &&
       !SetFan("E490 RPM handoff",128))return false;
    char cmd[512]{};
    sprintf_s(cmd,sizeof(cmd),"\"%s\" \"%s\" --native %lu %d",python,pilot,GetCurrentProcessId(),rpm);
    STARTUPINFOA si{};si.cb=sizeof(si);
    PROCESS_INFORMATION pi{};
    E490RpmDelegated.store(true);
    if(!CreateProcessA(python,cmd,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)){
        E490RpmDelegated.store(false);
        Trace("E490 RPM: child launch failed");
        return false;
    }
    CloseHandle(pi.hThread);
    E490RpmProcess=pi.hProcess;
    E490RpmTarget=rpm;
    E490RpmChanging=false;
    InvalidateTachDisplay();
    ::SetDlgItemTextA(hwndDialog,8100,"Starting fixed RPM");
    ::SetDlgItemTextA(hwndDialog,8102,"-- RPM");
    ::SetDlgItemTextA(hwndDialog,8103,"--");
    if(HWND lv=GetDlgItem(hwndDialog,8101))ListView_DeleteAllItems(lv);
    Trace("E490 RPM: exclusive executor started; ordinary EC polls paused");
    return true;
}
void FANCONTROL::RequestE490Stop() {
    if(!E490RpmOwnsEc())return;
    HANDLE h=CreateFileA(stopfile,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);
    else Trace("E490 RPM: stop signal failed; cooling watchdog still armed");
}
bool FANCONTROL::PollE490Rpm() {
    if(!E490RpmOwnsEc())return false;
    char text[64]{};
    GetDlgItemTextA(hwndDialog,8310,text,sizeof(text));
    const int mode=CurrentModeFromDialog();
    const bool change=mode!=3 || e490_rpm::target(text)!=E490RpmTarget;
    const bool stop=change||m_needClose||isPowerSuspendState||isModernS0State;
    const DWORD wait=E490RpmProcess?WaitForSingleObject(E490RpmProcess,0):WAIT_OBJECT_0;
    if(wait==WAIT_FAILED){
        RequestE490Stop();
        SetDlgItemTextA(hwndDialog,8113,"RPM child status unknown; EC polling paused");
        return true;
    }
    const auto action=e490_rpm::decision(wait==WAIT_TIMEOUT,stop,marker_pending(),E490RpmChanging);
    if(action==e490_rpm::Decision::Stop){
        E490RpmChanging=true;
        RequestE490Stop();
        SetDlgItemTextA(hwndDialog,8100,"Releasing fixed RPM");
        return true;
    }
    if(action==e490_rpm::Decision::Blocked){
        SetDlgItemTextA(hwndDialog,8100,"RPM restore unverified");
        SetDlgItemTextA(hwndDialog,8102,"-- RPM");
        SetDlgItemTextA(hwndDialog,8113,"Waiting for independent recovery; EC polling paused");
        return true;
    }
    if(action!=e490_rpm::Decision::Wait){
        if(E490RpmProcess)CloseHandle(E490RpmProcess);
        FILE* f=nullptr;
        if(fopen_s(&f,statusfile,"r")==0){
            char header[160]{},detail[256]{};
            if(fgets(header,sizeof(header),f) && strstr(header," TRIAL_ERROR ") &&
               fgets(detail,sizeof(detail),f)){
                detail[strcspn(detail,"\r\n")]=0;
                Trace(detail);
                SetDlgItemTextA(hwndDialog,8113,detail);
            }
            fclose(f);
        }
        E490RpmProcess=nullptr;
        E490RpmDelegated.store(false);
        E490RpmTarget=0;E490RpmChanging=false;
        // Only an explicit user mode change may resume another mode.
        // Failed/stopped execution is not automatically rearmed.
        if(action==e490_rpm::Decision::Bios || m_needClose || isPowerSuspendState || isModernS0State){
            ModeToDialog(1);CurrentMode=1;
        }
        Trace("E490 RPM: executor exited; restoration marker absent");
        if(!m_needClose && !isPowerSuspendState && !isModernS0State)PostMessage(hwndDialog,WM__GETDATA,0,0);
        return true;
    }
    FILE* f=nullptr;
    long long stamp=0;char phase[32]{};int target=0,rpm=0,temp=0;
    bool fresh=false;
    if(fopen_s(&f,statusfile,"r")==0){
        const int n=fscanf_s(f,"%lld %31s %d %d %d",&stamp,phase,static_cast<unsigned>(sizeof(phase)),&target,&rpm,&temp);
        fclose(f);
        const auto now=static_cast<long long>(std::time(nullptr));
        fresh=n==5 && now>=stamp && now-stamp<=3 && strcmp(phase,"SAMPLE")==0 &&
            target==E490RpmTarget && rpm>=0 && rpm<=8191 && temp>0 && temp<=125;
    }
    if(fresh){
        char speed[64],temperature[32],state[64];
        sprintf_s(speed,"%d RPM",rpm);
        sprintf_s(temperature,"%d C",temp);
        sprintf_s(state,"Fixed %d RPM",target);
        SetDlgItemTextA(hwndDialog,8100,state);
        SetDlgItemTextA(hwndDialog,8102,speed);
        SetDlgItemTextA(hwndDialog,8103,temperature);
        SetDlgItemTextA(hwndDialog,8112,"Fixed RPM executor: CPU/EC thermal monitoring active");
        SetDlgItemTextA(hwndDialog,8113,"Other EC sensors paused during exclusive control");
        MaxTemp=temp;fan1speed=rpm;
    }else{
        SetDlgItemTextA(hwndDialog,8102,"-- RPM");
        SetDlgItemTextA(hwndDialog,8103,"--");
        SetDlgItemTextA(hwndDialog,8113,"Waiting for fresh qualified RPM/temperature");
    }
    return true;
}
