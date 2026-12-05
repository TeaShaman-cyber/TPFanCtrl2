"""Offline acceptance of native UI RPM handoff and sidecar parent lifetime."""
from pathlib import Path
import importlib.util
import subprocess
ROOT=Path(__file__).resolve().parents[1]
def test_selection(tmp_path):
    src=tmp_path/"rpm.cpp"
    src.write_text(r'''
#include "e490_rpm.h"
#include <cassert>
int main(){
  assert(e490_rpm::target("2800 RPM")==2800);
  assert(e490_rpm::target("4700 RPM")==4700);
  assert(e490_rpm::target("2800")==0);
  assert(e490_rpm::target("0")==0);
  assert(e490_rpm::target("2800 RPM junk")==0);
  assert(e490_rpm::target("0x80 (BIOS)")==0);
  assert(e490_rpm::target("2700 RPM")==0);
  assert(e490_rpm::decision(true,false,true,false)==e490_rpm::Decision::Wait);
  assert(e490_rpm::decision(true,true,true,false)==e490_rpm::Decision::Stop);
  assert(e490_rpm::decision(false,false,true,false)==e490_rpm::Decision::Blocked);
  assert(e490_rpm::decision(false,false,false,true)==e490_rpm::Decision::Resume);
  assert(e490_rpm::decision(false,false,false,false)==e490_rpm::Decision::Bios);
}
''')
    exe=tmp_path/"rpm"
    subprocess.run(["g++","-std=c++14","-Wall","-Wextra","-Werror","-I",str(ROOT/"fancontrol"),str(src),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
def test_parent_guard():
    spec=importlib.util.spec_from_file_location("pilot",ROOT/"tools/e490/rpm_pilot.py")
    p=importlib.util.module_from_spec(spec);spec.loader.exec_module(p)
    p.check_parent(lambda:True)
    import pytest
    with pytest.raises(p.Unsafe,match="parent"):
        p.check_parent(lambda:False)
def test_owner_blocks_normal_poll():
    source=(ROOT/"fancontrol/fancontrol.cpp").read_text(encoding="utf-8-sig")
    segment=source[source.index("case WM__GETDATA:"):source.index("case WM__NEWDATA:")]
    assert segment.index("PollE490Rpm()") < segment.index("CreateThread(FANCONTROL_Thread")
    close=source[source.index("bool FANCONTROL::TryClose("):]
    assert close.index("E490RpmOwnsEc()") < close.index("this->SetFan")
    stuff=(ROOT/"fancontrol/fanstuff.cpp").read_text(encoding="utf-8-sig")
    fn=stuff[stuff.index("bool FANCONTROL::SetFan("):]
    assert fn.index("E490RpmOwnsEc()")<fn.index("WriteByteToEC")

def test_adapter_uses_core_client_mode_boundary():
    adapter=(ROOT/"fancontrol/e490_rpm_win.cpp").read_text(encoding="utf-8-sig")
    header=(ROOT/"fancontrol/fancontrol.h").read_text(encoding="utf-8-sig")
    core=(ROOT/"fancontrol/fancontrol.cpp").read_text(encoding="utf-8-sig")
    assert "extern bool g_clientMode" not in adapter
    assert "bool ClientModeActive() const;" in header
    assert "bool FANCONTROL::ClientModeActive() const" in core
    assert "return g_clientMode;" in core[core.index("bool FANCONTROL::ClientModeActive() const"):]
