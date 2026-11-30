"""Verify extracted production readiness routing and thermal-slot filtering."""
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def extract(path, signature):
    source = (ROOT / "fancontrol" / path).read_text(encoding="utf-8-sig")
    start = source.index(signature)
    brace = source.index("{", start)
    depth, end = 1, brace + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


def test_revision_mask_and_readiness_routing(tmp_path):
    code = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#define sprintf_s std::snprintf
struct FANCONTROL {
    int NoExtSensor=0, EcRevision=-1;
    int EcAuditWaitMs=-1, EcReadReady[3]{}, EcExtraReady[12]{};
    bool ErraticSensorGuard=true, SensorErratic[12]{};
    char IgnoreSensors[80]="CPU,GPU";
    struct {const char* SensorName[12]={"CPU","GPU","A","B","C","D","E","F","G","H","I","J"};} State;
    bool ExtendedSensorsEnabled() const {return !NoExtSensor && EcRevision<3;}
    unsigned ThermalSlotMask() const;
    int* EcReadReadySlot(unsigned char offset, bool& secondary);
};
''' + extract("fanstuff.cpp", "unsigned FANCONTROL::ThermalSlotMask(") + "\n" + extract("portio.cpp", "int* FANCONTROL::EcReadReadySlot(") + r'''
int main(){
    FANCONTROL f;
    assert(f.ThermalSlotMask()==0xffc);
    f.SensorErratic[3]=true;
    assert(f.ThermalSlotMask()==0xff4);
    f.ErraticSensorGuard=false;
    assert(f.ThermalSlotMask()==0xffc);
    f.EcRevision=3;
    assert(f.ThermalSlotMask()==0xfc);
    f.EcRevision=-2; // Unknown retains compatibility, not a fabricated revision.
    assert(f.ThermalSlotMask()==0xffc);
    f.NoExtSensor=1;
    assert(f.ThermalSlotMask()==0xfc);
    bool secondary=true;
    for(int i=0;i<256;i++){
        assert(f.EcReadReadySlot(i,secondary)==nullptr && !secondary);
    }
    f.EcAuditWaitMs=30;
    for(int i=0;i<256;i++){
        secondary=true;
        int* expected=nullptr;
        bool extra=false;
        if(i==0x84)expected=&f.EcReadReady[0];
        if(i==0x85)expected=&f.EcReadReady[1];
        if(i==0x78)expected=&f.EcReadReady[2];
        if(i>=0x79&&i<=0x7f){expected=&f.EcExtraReady[i-0x78];extra=true;}
        if(i>=0xc0&&i<=0xc3){expected=&f.EcExtraReady[8+i-0xc0];extra=true;}
        assert(f.EcReadReadySlot(i,secondary)==expected && secondary==extra);
    }
}
'''
    src = tmp_path / "sync.cpp"
    exe = tmp_path / "sync"
    src.write_text(code, encoding="utf-8")
    subprocess.run(["g++", "-std=c++14", "-Wall", "-Wextra", "-Werror", str(src), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
