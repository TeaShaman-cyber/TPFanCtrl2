"""Compile exact production dispatcher bodies against deterministic fake OS/I/O."""
from pathlib import Path
import subprocess

def test_dialog_dispatch(tmp_path):
    root=Path(__file__).resolve().parents[1]
    def body(path, start, end):
        src=(root/path).read_text(encoding="utf-8-sig")
        a=src.index(start)
        return src[a:src.index(end,a)].rstrip()
    f="fancontrol/fanstuff.cpp"
    c="fancontrol/fancontrol.cpp"
    cpp=tmp_path/"dispatch.cpp"
    cpp.write_text('#include "dialog_dispatch_fake.h"\n'+
        body(f,"bool FANCONTROL::QualifiedTachDisplayEnabled()","//-------------------------------------------------------------------------")+"\n"+
        body(f,"bool FANCONTROL::HandleData(","\n//-------------------------------------------------------------------------")+"\n"+
        body(f,"void FANCONTROL::ObserveEcTachQuality(","void FANCONTROL::ObserveEcTempGate(")+"\n"+
        "void FANCONTROL::GetDataMessage(){switch(WM__GETDATA){\n"+
        body(c,"case WM__GETDATA:","case WM__NEWDATA:")+"\n}}\n"+
        "ULONG FANCONTROL::EndSessionMessage(WPARAM mp1){switch(WM_ENDSESSION){\n"+
        body(c,"case WM_ENDSESSION:","case WM__GETDATA:").split("\n\n",1)[0]+"\n}return 0;}\n"+
        body(c,"ULONG FANCONTROL::OnEndSession(","\n//-------------------------------------------------------------------------")+"\n"+
        body(c,"ULONG FANCONTROL::OnTimer(","\n\t// an outside shutdown request")+"\nreturn 1;}\n"+
        body(c,"void FANCONTROL::PollTimerTick(","\n//-------------------------------------------------------------------------")+"\n"+
        body(c,"bool FANCONTROL::TryClose(","\n//-------------------------------------------------------------------------")+"\n"+
        (root/"tests/dialog_dispatch_cases.inc").read_text())
    exe=tmp_path/"dispatch"
    subprocess.run(["g++","-std=c++17","-funsigned-char","-I",str(root/"fancontrol"),"-I",str(root/"tests"),str(cpp),"-o",str(exe)],check=True)
    # Frozen characterization from the pre-extraction source 7588447.
    # Windows API is faked; this is a behavior comparison, not timing proof.
    import hashlib
    result = subprocess.run([str(exe)], check=True, capture_output=True)
    assert result.stdout.count(b"STATE ") == 288
    assert hashlib.sha256(result.stdout).hexdigest() == "f43fa3d1eae8a26eab78903c269ecabeb420f6681021fa20c5150cbfffb7ba1c"
