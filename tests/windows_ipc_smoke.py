"""Real WinAPI mapping smoke on isolated CI; never runs TPFan or accesses EC."""
import os
from pathlib import Path
import subprocess
import tempfile
import uuid

ROOT=Path(__file__).resolve().parents[1]

def main():
    source=(ROOT/"fancontrol/sharedstate.cpp").read_text(encoding="utf-8-sig")
    old='static const char* SHARED_NAME = "Global\\\\TPFanControl_State";'
    new='static const char* SHARED_NAME = getenv("TPFAN_QA_MAPPING");'
    if source.count(old)!=1:
        raise RuntimeError("production mapping name anchor changed")
    vswhere=Path(os.environ["ProgramFiles(x86)"])/"Microsoft Visual Studio/Installer/vswhere.exe"
    vs=subprocess.check_output([str(vswhere),"-latest","-products","*","-requires",
        "Microsoft.VisualStudio.Component.VC.Tools.x86.x64","-property","installationPath"],text=True).strip()
    dev=Path(vs)/"Common7/Tools/VsDevCmd.bat"
    if not dev.is_file():
        raise RuntimeError("MSVC developer environment missing")
    with tempfile.TemporaryDirectory(prefix="tpfan-ipc-") as d:
        p=Path(d)
        (p/"smoke.cpp").write_text(source.replace(old,new)+"\n"+
            (ROOT/"tests/windows_ipc_smoke.cpp").read_text(encoding="utf-8"),encoding="utf-8")
        (p/"build.cmd").write_text(f'@echo off\ncall "{dev}" -arch=x64 -host_arch=x64 >nul\n'
            f'if errorlevel 1 exit /b 1\ncl /nologo /EHsc /std:c++17 /J /utf-8 /I"{ROOT/"fancontrol"}" smoke.cpp /Fe:smoke.exe\n',
            encoding="utf-8")
        subprocess.run(["cmd.exe","/d","/c","build.cmd"],cwd=p,check=True,timeout=120)
        env=os.environ.copy()
        env["TPFAN_QA_MAPPING"]="Local\\TPFanControl_QA_"+uuid.uuid4().hex
        subprocess.run([str(p/"smoke.exe")],cwd=p,env=env,check=True,timeout=45)

if __name__=="__main__":
    main()
