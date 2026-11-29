// Compiled in a temporary translation unit after sharedstate.cpp.
// The mapping name alone is redirected to a unique Local QA namespace.
#include <cassert>
#include <string>
#include <vector>
#include "tach_display.h"
#include "floor_display.h"

bool SharedSecurity(SECURITY_ATTRIBUTES*) { return false; }

static void child(const wchar_t* mode) {
    assert(SharedState_Attach());
    assert(SharedState()->stateSeq == 73);
    assert(SharedState()->fan1lo == 0x5b);
    if (wcscmp(mode,L"v2")==0) {
        assert(SharedState_ReadFloor()==floor_display::pack(500,500,1000));
        SharedState_PublishFloor(floor_display::pack(25,500,1500));
        assert(SharedState_QualifiedTachMode()==1);
        const auto view=tach_display::render(SharedState_ReadQualifiedTach(),2000,0);
        assert(view.quality==tach_display::Quality::Dual && view.value==2396 && view.age==1000);
        // Exercise the real interlocked 64-bit mapping across process boundary.
        SharedState_PublishQualifiedTach(tach_display::pack(2518,tach_display::Quality::Single,1500));
    } else if (wcscmp(mode,L"legacy-v2")==0) {
        assert(SharedState_ReadFloor()==0);
        SharedState_PublishFloor(floor_display::pack(500,500,1000));
        assert(SharedState_ReadFloor()==0);
        assert(SharedState_QualifiedTachMode()==-1);
        assert(SharedState()->tachSample1==PackTachSample(2395,TACH_FRESH_OBF));
        SharedState_PublishTach(0x5c,9,0,0,true);
    } else {
        assert(SharedState_QualifiedTachMode()==(wcscmp(mode,L"disabled")==0?0:-1));
        assert(SharedState_ReadQualifiedTach()==0);
        SharedState_PublishQualifiedTach(tach_display::pack(2518,tach_display::Quality::Single,1500));
        assert(SharedState_ReadQualifiedTach()==0);
        if(wcscmp(mode,L"v1")==0) {
            assert(SharedState()->tachSample1==PackTachSample(2395,TACH_FRESH_OBF));
            SharedState_PublishTach(0x5c,9,0,0,true);
        }
    }
    SharedState_Close();
    assert(SharedState()==nullptr && SharedState_ReadQualifiedTach()==0);
}

static void run_child(const wchar_t* mode) {
    wchar_t path[32768];
    DWORD len=GetModuleFileNameW(nullptr,path,32768);
    assert(len && len<32768);
    std::wstring cmd=L"\""+std::wstring(path)+L"\" "+mode;
    std::vector<wchar_t> args(cmd.begin(),cmd.end());args.push_back(0);
    STARTUPINFOW si{};si.cb=sizeof(si);
    PROCESS_INFORMATION pi{};
    assert(CreateProcessW(path,args.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi));
    DWORD wait=WaitForSingleObject(pi.hProcess,10000);
    if(wait!=WAIT_OBJECT_0) {TerminateProcess(pi.hProcess,1);assert(false);}
    DWORD code=1;
    assert(GetExitCodeProcess(pi.hProcess,&code)&&code==0);
    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
}

static void legacy(DWORD size,const wchar_t* mode) {
    HANDLE h=CreateFileMappingA(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,size,SHARED_NAME);
    assert(h && GetLastError()!=ERROR_ALREADY_EXISTS);
    auto* p=static_cast<FCSHARED*>(MapViewOfFile(h,FILE_MAP_ALL_ACCESS,0,0,size));
    assert(p);
    ZeroMemory(p,size);p->stateSeq=73;p->fan1lo=0x5b;
    if(size>=offsetof(FCSHARED,qualifiedVersion)){
        p->tachVersion=1;p->tachSample1=PackTachSample(2395,TACH_FRESH_OBF);
    }
    run_child(mode);
    assert(p->stateSeq==73 && p->fan1lo==0x5b);
    if(size>=offsetof(FCSHARED,qualifiedVersion))
        assert(p->tachSample1==PackTachSample(2396,TACH_FRESH_OBF));
    UnmapViewOfFile(p);CloseHandle(h);
    assert(!SharedState_EngineRunning());
}

int wmain(int argc,wchar_t** argv) {
    assert(SHARED_NAME && strncmp(SHARED_NAME,"Local\\TPFanControl_QA_",22)==0);
    static_assert(offsetof(FCSHARED,tachVersion)==7796);
    static_assert(offsetof(FCSHARED,qualifiedVersion)==7808);
    static_assert(offsetof(FCSHARED,qualifiedTach)%8==0);
    static_assert(offsetof(FCSHARED,floorVersion)==7824);
    static_assert(offsetof(FCSHARED,floorWord)%8==0);
    if(argc==2){child(argv[1]);return 0;}
    assert(!SharedState_EngineRunning());
    assert(SharedState_Create());
    assert(SharedState_QualifiedTachMode()==-1);
    SharedState()->stateSeq=73;SharedState()->fan1lo=0x5b;
    SharedState_SetQualifiedTachEnabled(true);
    SharedState_PublishQualifiedTach(tach_display::pack(2396,tach_display::Quality::Dual,1000));
    SharedState_PublishFloor(floor_display::pack(500,500,1000));
    run_child(L"v2");
    assert(SharedState_ReadFloor()==floor_display::pack(25,500,1500));
    const auto view=tach_display::render(SharedState_ReadQualifiedTach(),2000,0);
    assert(view.quality==tach_display::Quality::Single&&view.value==2518);
    assert(SharedState()->stateSeq==73&&SharedState()->fan1lo==0x5b);
    SharedState_SetQualifiedTachEnabled(false);
    run_child(L"disabled");
    assert(SharedState_ReadQualifiedTach()==0);
    SharedState_Close();
    assert(!SharedState_EngineRunning());
    legacy(offsetof(FCSHARED,floorVersion),L"legacy-v2");
    legacy(offsetof(FCSHARED,qualifiedVersion),L"v1");
    legacy(offsetof(FCSHARED,tachVersion),L"v0");
    puts("PASS real Windows IPC: v2 cross-process; v1 and v0 compatibility");
}
