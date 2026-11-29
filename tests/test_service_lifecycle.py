"""Compile actual service entry/control handlers against deterministic SCM doubles."""
from pathlib import Path
import subprocess


def test_service_stop_is_request_not_completion(tmp_path):
    root = Path(__file__).resolve().parents[1]
    src = (root / "fancontrol/approot.cpp").read_text(encoding="utf-8-sig")
    start = src.index("VOID WINAPI ServiceMain(")
    end = src.index("void WorkerThread(void *dummy)", start)
    harness = r'''
#include <atomic>
#include <mutex>
#include <thread>
#include <cassert>
#include <vector>
using DWORD=unsigned long;
using VOID=void;
using LPTSTR=char*;
using LPVOID=void*;
using HANDLE=void*;
#define WINAPI
#define __stdcall
#define NO_ERROR 0
constexpr DWORD SERVICE_WIN32_OWN_PROCESS=16, SERVICE_START_PENDING=2,
 SERVICE_RUNNING=4, SERVICE_STOP_PENDING=3, SERVICE_STOPPED=1,
 SERVICE_ACCEPT_STOP=1, SERVICE_CONTROL_STOP=1, WM_COMMAND=273, WAIT_OBJECT_0=0;
struct Status {DWORD dwServiceType=0,dwCurrentState=0,dwControlsAccepted=0,dwWin32ExitCode=0,
 dwServiceSpecificExitCode=0,dwCheckPoint=0,dwWaitHint=0;} g_SvcStatus;
HANDLE g_SvcHandle=nullptr,g_workerThread=nullptr,g_dialogWnd=nullptr;
const char* g_ServiceName="test";
std::atomic<bool> g_serviceStopRequested{false};
std::mutex g_serviceStatusMutex;
std::vector<Status> reports;
bool registration_ok=true;
int runs=0,driver_attempts=0;
bool stop_during_retry=false;
DWORD Handler(DWORD, DWORD, LPVOID, LPVOID);
void WorkerThread(void*);
bool ServiceStopRequested();
bool PortAccess_Open(){++driver_attempts;return false;}
void Sleep(unsigned){if(stop_during_retry)g_serviceStopRequested.store(true);}
void StartWorkerThread();
bool StopWorkerThread();
HANDLE RegisterServiceCtrlHandlerEx(const char*,decltype(&Handler),void*) {
 return registration_ok?reinterpret_cast<HANDLE>(1):nullptr;
}
int SetServiceStatus(HANDLE h,Status* s){assert(h);reports.push_back(*s);return 1;}
void PostMessage(HANDLE,DWORD,int,int){}
DWORD WaitForSingleObject(HANDLE,DWORD){return 258;}
void CloseHandle(HANDLE){}
uintptr_t _beginthreadex(void*,unsigned,unsigned(*)(void*),void*,unsigned,void*){return 1;}
'''
    main = r'''
void WorkerThread(void*) {
 ++runs;
 assert(g_SvcStatus.dwCurrentState==SERVICE_RUNNING);
 std::thread control([]{Handler(SERVICE_CONTROL_STOP,0,nullptr,nullptr);});control.join();
 assert(g_SvcStatus.dwCurrentState==SERVICE_STOP_PENDING);
 assert(g_SvcStatus.dwControlsAccepted==0);
 Handler(SERVICE_CONTROL_STOP,0,nullptr,nullptr);
 assert(g_SvcStatus.dwCurrentState==SERVICE_STOP_PENDING);
}
int main(){
 // Reproduce the old timeout path without a real service or driver.
 g_SvcHandle=reinterpret_cast<HANDLE>(1);
 g_SvcStatus.dwCurrentState=SERVICE_RUNNING;
 g_workerThread=reinterpret_cast<HANDLE>(1);
 Handler(SERVICE_CONTROL_STOP,0,nullptr,nullptr);
 assert(g_SvcStatus.dwCurrentState==SERVICE_STOP_PENDING);
 assert(g_serviceStopRequested.load());
 reports.clear();g_SvcStatus=Status{};g_workerThread=nullptr;
 ServiceMain(0,nullptr);
 assert(runs==1&&reports.size()==4);
 assert(reports[0].dwCurrentState==SERVICE_START_PENDING&&reports[0].dwControlsAccepted==0);
 assert(reports[1].dwCurrentState==SERVICE_RUNNING&&reports[1].dwControlsAccepted==SERVICE_ACCEPT_STOP);
 assert(reports[2].dwCurrentState==SERVICE_STOP_PENDING&&reports[2].dwControlsAccepted==0);
 assert(reports[3].dwCurrentState==SERVICE_STOPPED&&reports[3].dwControlsAccepted==0);
 assert(reports[3].dwWaitHint==0&&reports[3].dwCheckPoint==0);
 Handler(SERVICE_CONTROL_STOP,0,nullptr,nullptr);
 assert(reports.size()==4);
 reports.clear();registration_ok=false;ServiceMain(0,nullptr);
 assert(runs==1&&reports.empty());
 g_serviceStopRequested.store(true);
 assert(!OpenPortDriver()&&driver_attempts==0);
 g_serviceStopRequested.store(false);stop_during_retry=true;
 assert(!OpenPortDriver()&&driver_attempts==1);
}
'''
    cpp=tmp_path/"service.cpp"
    driver_start=src.index("static bool OpenPortDriver()")
    driver_end=src.index("bool IsElevated()",driver_start)
    cpp.write_text(harness+src[start:end]+src[driver_start:driver_end]+main)
    exe=tmp_path/"service"
    subprocess.run(["g++","-std=c++17","-pthread",str(cpp),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)


def test_startup_delay_observes_stop(tmp_path):
    root=Path(__file__).resolve().parents[1]
    src=(root/"fancontrol/fancontrol.cpp").read_text(encoding="utf-8-sig")
    a=src.index("void FANCONTROL::HandleStartupDelay()")
    b=src.index("//-------------------------------------------------------------------------",a)
    code=r'''
#include <cassert>
#include <cstdio>
using DWORD=unsigned long;
using BOOL=int;
constexpr int TRUE=1,VER_MAJORVERSION=1,MB_ICONEXCLAMATION=1;
bool g_clientMode=false,g_isService=true,stop=false;
DWORD tick=1000;
int sleeps=0,boxes=0;
struct OSVERSIONINFOEX {size_t size;DWORD dwMajorVersion=0;};
void VerifyVersionInfoA(OSVERSIONINFOEX*,int,int){}
void MessageBox(void*,const char*,const char*,int){++boxes;}
int PortAccess_InitMessageCount(){return 0;}
const char* PortAccess_InitMessage(int){return "";}
#define sprintf_s snprintf
DWORD GetTickCount(){return tick;}
bool ServiceStopRequested(){return stop;}
void Sleep(int ms){tick+=ms;++sleeps;stop=true;}
struct FANCONTROL {
 int SecStartDelay=60,SecWinUptime=120,NoWaitMessage=1,Runs_as_service=1;
 void Trace(const char*){}
 void HandleStartupDelay();
};
'''
    main=r'''
int main(){
 FANCONTROL f;f.HandleStartupDelay();assert(sleeps==1);
 sleeps=0;tick=1000;stop=true;f.HandleStartupDelay();assert(sleeps==0);
 f.NoWaitMessage=0;stop=false;f.HandleStartupDelay();assert(boxes==0);
}
'''
    cpp=tmp_path/"delay.cpp"
    cpp.write_text(code+src[a:b]+main)
    exe=tmp_path/"delay"
    subprocess.run(["g++","-std=c++17",str(cpp),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
