"""Offline display-only projection and IPC layout contract."""
import subprocess
from pathlib import Path

def test_display_projection(tmp_path):
    root = Path(__file__).resolve().parents[1]
    src = tmp_path / "display.cpp"
    src.write_text(r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include "tach_display.h"
using namespace tach_display;
int main() {
    char out[64];
    auto s = update(0, {2523,0,'B',ec_tach::Quality::Dual}, 1000);
    assert(render(s, 1000, 0).quality == Quality::Dual);
    assert(render(s, 3000, 0).quality == Quality::Dual);
    assert(render(s, 3001, 0).quality == Quality::Stale);
    assert(render(s, 6000, 0).value == 2523);
    assert(render(s, 6001, 0).quality == Quality::Invalid);
    auto failed = update(s, {-1,-1,'-',ec_tach::Quality::Unknown}, 0);
    assert(render(failed, 1100, 0).quality == Quality::Stale);
    assert(render(failed, 1100, 0).age == 100);
    assert(render(failed, 6001, 0).value == -1);
    assert(render(s, 999, 0).quality == Quality::Invalid);
    assert(render(s, 1100, 1001).quality == Quality::Invalid);
    assert(render(0, 1100, 0).quality == Quality::Invalid);
    auto single = update(failed, {2518,-1,'A',ec_tach::Quality::Single}, 1200);
    assert(render(single, 1300, 0).quality == Quality::Single);
    assert(render(single, 1300, 0).value == 2518);
    auto zero = update(single, {0,0,'B',ec_tach::Quality::Dual}, 1400);
    assert(render(zero, 1500, 0).value == 0);
    assert(render(update(zero,{8192,0,'B',ec_tach::Quality::Dual},1500),1500,0).quality == Quality::Stale);
    format(out,sizeof(out),render(single,1300,0));
    assert(std::strcmp(out,"2518 RPM S")==0);
    format(out,sizeof(out),render(failed,4000,0));
    assert(std::strcmp(out,"2523 ~3s")==0);
    format(out,sizeof(out),render(failed,7000,0));
    assert(std::strcmp(out,"-- RPM")==0);
    // Never use a truncated/future timestamp or accept invalid quality encoding.
    assert(update(0,{1,0,'B',ec_tach::Quality::Dual},uint64_t(1)<<48)==0);
    assert(render((uint64_t(1000)<<16)|0xe001,1100,0).quality==Quality::Invalid);
}
''')
    exe=tmp_path / "display"
    subprocess.run(["g++","-std=c++17","-Wall","-Wextra","-Werror","-I",str(root/"fancontrol"),str(src),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)

def test_ipc_publisher(tmp_path):
    root = Path(__file__).resolve().parents[1]
    source = (root / "fancontrol/sharedstate.cpp").read_text(encoding="utf-8-sig")
    start = source.index("int SharedState_QualifiedTachMode()")
    end = source.index("void SharedState_PublishTach(",start)
    cpp = tmp_path / "ipc.cpp"
    cpp.write_text(r'''
#include <cassert>
#include <cstdint>
#include <cstddef>
using LONG = int32_t;
#include "sharedstate.h"
static FCSHARED state{};
static FCSHARED* s_view=&state;
static bool s_hasQualifiedFields=true;
LONG InterlockedCompareExchange(volatile LONG* p,LONG value,LONG expected){
    LONG old=*p;if(old==expected)*p=value;return old;
}
LONG InterlockedExchange(volatile LONG* p,LONG value){LONG old=*p;*p=value;return old;}
int64_t InterlockedCompareExchange64(volatile int64_t* p,int64_t value,int64_t expected){
    int64_t old=*p;if(old==expected)*p=value;return old;
}
int64_t InterlockedExchange64(volatile int64_t* p,int64_t value){int64_t old=*p;*p=value;return old;}
''' + source[start:end] + r'''
static_assert(offsetof(FCSHARED,tachVersion)==7796,"legacy prefix");
static_assert(offsetof(FCSHARED,tachSample2)==7804,"legacy v1");
static_assert(offsetof(FCSHARED,qualifiedVersion)==7808,"v1 size");
static_assert(offsetof(FCSHARED,qualifiedTach)%8==0,"atomic alignment");
int main(){
    assert(SharedState_ReadQualifiedTach()==0);
    SharedState_PublishQualifiedTach(123);assert(state.qualifiedTach==0);
    assert(SharedState_QualifiedTachMode()==-1);
    SharedState_SetQualifiedTachEnabled(false);
    assert(SharedState_QualifiedTachMode()==0);
    SharedState_PublishQualifiedTach(123);assert(state.qualifiedTach==0);
    SharedState_SetQualifiedTachEnabled(true);
    assert(SharedState_QualifiedTachMode()==1);
    SharedState_PublishQualifiedTach(0x123456789abcULL);
    assert(SharedState_ReadQualifiedTach()==0x123456789abcULL);
    assert(state.tachSample1==0 && state.tachSample2==0 && state.stateSeq==0);
    SharedState_SetQualifiedTachEnabled(false);
    assert(SharedState_QualifiedTachMode()==0 && SharedState_ReadQualifiedTach()==0);
    SharedState_SetQualifiedTachEnabled(true);
    SharedState_PublishQualifiedTach(0x123456789abcULL);
    s_hasQualifiedFields=false;
    assert(SharedState_QualifiedTachMode()==-1);
    SharedState_PublishQualifiedTach(0);assert(SharedState_ReadQualifiedTach()==0);
    assert(state.qualifiedTach==0x123456789abcULL);
    s_hasQualifiedFields=true;s_view=nullptr;
    SharedState_PublishQualifiedTach(0);assert(SharedState_ReadQualifiedTach()==0);
}
''')
    exe=tmp_path/"ipc"
    subprocess.run(["g++","-std=c++17","-Wall","-Wextra","-Werror","-I",str(root/"fancontrol"),str(cpp),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)

def test_dialog_projection(tmp_path):
    root = Path(__file__).resolve().parents[1]
    source = (root/"fancontrol/fanstuff.cpp").read_text(encoding="utf-8-sig")
    start=source.index("bool FANCONTROL::QualifiedTachDisplayEnabled()")
    end=source.index("bool FANCONTROL::HandleData(",start)
    cpp=tmp_path/"dialog.cpp"
    cpp.write_text(r'''
#include <cassert>
#include <string>
#include "tach_display.h"
bool g_clientMode=false;
int engine_mode=1;
int SharedState_QualifiedTachMode(){return engine_mode;}
uint64_t tick=1000, published=0;
std::string text;
uint64_t GetTickCount64(){return tick;}
uint64_t SharedState_ReadQualifiedTach(){return published;}
void SharedState_PublishQualifiedTach(uint64_t w){published=w;}
void SetDlgItemText(int,int id,const char* s){assert(id==8102);text=s;}
struct FANCONTROL {
    bool SingleFan=true,UseTWR=false;
    bool E490RpmOwnsEc()const{return false;}
    int EcTelemetryWaitMs=0,hwndDialog=1,fan1speed=1234,fan2speed=5678;
    uint64_t TachDisplayCutoff=0;
    bool QualifiedTachDisplayEnabled() const;
    void RefreshTachDisplay();
    void InvalidateTachDisplay();
};
''' + source[start:end] + r'''
int main(){
    FANCONTROL engine, client;
    engine.RefreshTachDisplay();assert(text=="-- RPM");
    published=tach_display::pack(2523,tach_display::Quality::Dual,1000);
    engine.RefreshTachDisplay();assert(text=="2523 RPM D");
    g_clientMode=true;
    client.RefreshTachDisplay();assert(text=="2523 RPM D");
    // Engine setting wins even when the client INI differs.
    engine_mode=0; text="raw retained";client.RefreshTachDisplay();
    assert(text=="raw retained" && !client.QualifiedTachDisplayEnabled());
    client.EcTelemetryWaitMs=-1;engine_mode=1;
    assert(client.QualifiedTachDisplayEnabled());
    client.RefreshTachDisplay();assert(text=="2523 RPM D");
    engine_mode=-1;assert(!client.QualifiedTachDisplayEnabled());
    client.EcTelemetryWaitMs=0;assert(client.QualifiedTachDisplayEnabled());
    engine_mode=1;
    tick=3001;client.RefreshTachDisplay();assert(text=="2523 ~2s");
    tick=6001;client.RefreshTachDisplay();assert(text=="-- RPM");
    client.InvalidateTachDisplay();
    assert(published!=0 && text=="-- RPM");
    published=tach_display::pack(2518,tach_display::Quality::Single,6100);
    tick=6200;client.RefreshTachDisplay();assert(text=="2518 RPM S");
    g_clientMode=false;engine.InvalidateTachDisplay();assert(published==0&&text=="-- RPM");
    assert(engine.fan1speed==1234&&engine.fan2speed==5678);
    assert(client.fan1speed==1234&&client.fan2speed==5678);
    engine.UseTWR=true;text="unchanged";engine.RefreshTachDisplay();assert(text=="unchanged");
}
''')
    exe=tmp_path/"dialog"
    subprocess.run(["g++","-std=c++17","-Wall","-Wextra","-Werror","-I",str(root/"fancontrol"),str(cpp),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
