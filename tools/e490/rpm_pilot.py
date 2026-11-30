"""Bounded E490 R0YHT40W research trial. Not an installed control mode."""
import ctypes as c, struct, time, json, hashlib, sys, subprocess, os
from pathlib import Path
from contextlib import contextmanager
ROOT=Path(r"C:\Theseus\E490")
MARK=ROOT/"firmware"/"rpm-pilot.pending.json"
HEARTBEAT=MARK.with_suffix(".heartbeat")
STOP=ROOT/"firmware"/"rpm-pilot.stop"
LOG=ROOT/"firmware"/"rpm-pilot.jsonl"
NATIVE_STATUS=ROOT/"firmware"/"rpm-native.status"
NATIVE=False
EXPECTED={"LpcACPIEC.bin":"c38fd116e7aff4d1fdb0a494e296be0a6708e5a22fc72f14587442fb7f8f7906","IntelMSR.bin":"d6ed85d65ab17a22f813ef98207d6d537155ee2ded5976a21cb48413c9b92e5f"}
def note(event,**kw):
    row={"event":event,"time":time.time(),**kw}
    with LOG.open("a",encoding="ascii") as f:
        f.write(json.dumps(row)+"\n"); f.flush();os.fsync(f.fileno())
    if not NATIVE:
        try:print(json.dumps(row),flush=True)
        except OSError:pass
    if NATIVE:
        temp=max(kw.get("temp",[0]))
        tmp=NATIVE_STATUS.with_suffix(".tmp")
        try:
            tmp.write_text(f"{int(row['time'])} {event} {kw.get('target',0)} {kw.get('rpm',0)} {temp}\n"+str(kw.get("error","")).replace("\n"," ")+"\n",encoding="ascii",errors="replace")
            os.replace(tmp,NATIVE_STATUS)
        except OSError:
            # The primary journal remains authoritative; do not block fan control on UI IO.
            pass
class Unsafe(RuntimeError):pass

class Protocol:
    def __init__(self,read,write,clock=time.monotonic):
        self.r=read;self.w=write;self.clock=clock
    def wait(self,mask,v,stage="status"):
        end=self.clock()+0.075
        while True:
            s=self.r(0x66)
            if s&mask==v:return
            if self.clock()>=end:raise Unsafe(stage+" timeout "+hex(s))
    def start(self,cmd,addr):
        if self.r(0x66)&3:raise Unsafe("mailbox not idle; no drain")
        self.w(0x66,cmd);self.wait(2,0,f"{addr:02x} command")
        self.w(0x62,addr)
        if cmd==0x81:self.wait(2,0,f"{addr:02x} address")
    def read(self,addr):
        self.start(0x80,addr);self.wait(3,1,f"{addr:02x} response")
        v=self.r(0x62);self.wait(3,0,f"{addr:02x} retire");return v
    def write(self,addr,value):
        if addr==0x2f:
            if value not in (0,128):raise Unsafe("mode denied")
        elif addr!=0x8f or not 0<=value<=255:raise Unsafe("address denied")
        self.start(0x81,addr);self.w(0x62,value);self.wait(3,0,f"{addr:02x} write")
        if self.read(addr)!=value:raise Unsafe("readback mismatch")
    def tach(self):
        h=self.read(0x85);l=self.read(0x84);h2=self.read(0x85)
        if h!=h2:raise Unsafe("torn tach")
        v=h*256+l
        if not 0<=v<=8191:raise Unsafe("tach range")
        return v

def parse_target(text):
    if text not in ("2800","3000","3300","3700","4200","4700"):raise ValueError("Select an approved RPM")
    return int(text)//100
def check_stop(stopped):
    if stopped:raise Unsafe("STOP requested")

def heartbeat_expired(now,last):
    return now<last or now-last>=4

def admit(temps,rpm):
    if not temps or min(temps)<=0 or max(temps)>=85 or not 2800<=rpm<=6000:
        raise Unsafe(f"Admission: temperatures={temps}; RPM={rpm}; requires <85 C and 2800..6000 RPM")
def guard(temps,rpm,elapsed):
    if not temps or min(temps)<=0 or max(temps)>=85 or rpm>6500 or (elapsed>2 and rpm<2000):
        raise Unsafe("thermal/tach guard")

def restore(p,old):
    # A new qualified read, not a blind retry. Prior transaction failure still
    # requires a clean idle boundary; no drains or unrelated addresses.
    m=p.read(0x2f)
    if m not in (0,128):raise Unsafe("foreign mode; no takeover")
    if m==0:p.write(0x2f,128)
    if p.read(0x2f)!=128:raise Unsafe("BIOS not confirmed")
    if p.read(0x8f)!=old:p.write(0x8f,old)
    if p.read(0x2f)!=128 or p.read(0x8f)!=old:raise Unsafe("restore readback")
def tests():
    class Fake:
        def __init__(self):
            self.m={0x2f:128,0x8f:0,0x84:116,0x85:14}
            self.ops=[];self.status=0;self.cmd=None;self.addr=None
        def r(self,p):
            if p==0x66:return self.status
            self.status=0;return self.m[self.addr]
        def w(self,p,v):
            self.ops.append((p,v))
            if p==0x66:self.cmd=v;self.addr=None
            elif self.addr is None:
                self.addr=v
                if self.cmd==0x80:self.status=1
            else:self.m[self.addr]=v;self.status=0
    f=Fake();p=Protocol(f.r,f.w)
    assert p.read(0x2f)==128 and p.tach()==3700
    p.write(0x8f,33);assert f.m[0x2f]==128 and f.m[0x8f]==33
    p.write(0x2f,0);restore(p,0);assert f.m[0x2f]==128 and f.m[0x8f]==0
    for fn,args in [(admit,([85],3700)),(admit,([50],0)),(guard,([85],3300,1)),(guard,([50],0,3)),(p.write,(0x81,33))]:
        try:fn(*args)
        except Unsafe:pass
        else:raise AssertionError("guard missed")
    f.m[0x2f]=5
    try:restore(p,0)
    except Unsafe:pass
    else:raise AssertionError("foreign mode overwritten")
    assert f.m[0x2f]==5
    f.status=1;n=len(f.ops)
    try:p.read(0x2f)
    except Unsafe:pass
    else:raise AssertionError("busy admitted")
    assert len(f.ops)==n
    print("PILOT_SELFTEST_PASS",flush=True)

class Device:
    def __init__(self):
        from ctypes import wintypes as w
        self.w=w;self.k=c.WinDLL("kernel32",use_last_error=True)
        def s(n,r,a):
            f=getattr(self.k,n);f.restype=r;f.argtypes=a;return f
        self.create=s("CreateFileW",w.HANDLE,[w.LPCWSTR,w.DWORD,w.DWORD,c.c_void_p,w.DWORD,w.DWORD,w.HANDLE])
        self.ioctl=s("DeviceIoControl",w.BOOL,[w.HANDLE,w.DWORD,c.c_void_p,w.DWORD,c.c_void_p,w.DWORD,c.POINTER(w.DWORD),c.c_void_p])
        self.close=s("CloseHandle",w.BOOL,[w.HANDLE])
        self.mutex=s("CreateMutexW",w.HANDLE,[c.c_void_p,w.BOOL,w.LPCWSTR])
        self.wait=s("WaitForSingleObject",w.DWORD,[w.HANDLE,w.DWORD])
        self.release=s("ReleaseMutex",w.BOOL,[w.HANDLE])
        self.proc=s("GetCurrentProcess",w.HANDLE,[])
        self.thread=s("GetCurrentThread",w.HANDLE,[])
        self.affinity=s("GetProcessAffinityMask",w.BOOL,[w.HANDLE,c.POINTER(c.c_size_t),c.POINTER(c.c_size_t)])
        self.set_affinity=s("SetThreadAffinityMask",c.c_size_t,[w.HANDLE,c.c_size_t])
        self.groups=s("GetActiveProcessorGroupCount",w.WORD,[])
        self.handles=[]
    def call(self,h,code,data,n):
        buf=c.create_string_buffer(data);out=c.create_string_buffer(max(1,n));ret=self.w.DWORD()
        if not self.ioctl(h,code,buf,len(data),out if n else None,n,c.byref(ret),None) or ret.value!=n:
            raise Unsafe("IOCTL failure")
        return out.raw[:n]
    def open(self,name):
        b=(ROOT/"TPFan"/name).read_bytes()
        if hashlib.sha256(b).hexdigest()!=EXPECTED[name]:raise Unsafe("module hash")
        h=self.create(r"\\.\GLOBALROOT\Device\PawnIO",0xc0000000,3,None,3,0,None)
        if h==c.c_void_p(-1).value:raise Unsafe("device open")
        self.handles.append(h);self.call(h,(41394<<16)|(0x821<<2),b,0);return h
    def execute(self,h,name,args,n):
        return self.call(h,(41394<<16)|(0x841<<2),name.encode().ljust(32,b"\0")+struct.pack("<"+"Q"*len(args),*args),n)
    @contextmanager
    def ec(self):
        h=self.open("LpcACPIEC.bin")
        m=self.mutex(None,False,r"Global\Access_EC")
        if not m:raise Unsafe("mutex open")
        owned=False
        try:
            status=self.wait(m,100)
            owned=status in (0,128)
            if status!=0:raise Unsafe("mutex not clean "+str(status))
            def read(p):return struct.unpack("<Q",self.execute(h,"ioctl_pio_read",[p],8))[0]&255
            def write(p,v):self.execute(h,"ioctl_pio_write",[p,v],0)
            yield Protocol(read,write)
        finally:
            if owned:self.release(m)
            self.close(m);self.close(h);self.handles.remove(h)
    def temps(self,h):
        a=c.c_size_t();b=c.c_size_t()
        if self.groups()!=1 or not self.affinity(self.proc(),c.byref(a),c.byref(b)) or a.value!=b.value or not a.value:raise Unsafe("CPU topology")
        start=time.monotonic();t=[]
        def read(i):return struct.unpack("<Q",self.execute(h,"ioctl_read_msr",[i],8))[0]
        def temp(target,status):
            tj=(target>>16)&255;delta=(status>>16)&127
            if not 70<=tj<=125 or not status&(1<<31) or tj<=delta:raise Unsafe("DTS invalid")
            return tj-delta
        for bit in range(a.value.bit_length()):
            if not a.value&(1<<bit):continue
            old=self.set_affinity(self.thread(),1<<bit)
            if not old:raise Unsafe("affinity")
            try:
                target=read(0x1a2)
                t.append(temp(target,read(0x19c)))
                if len(t)==1:t.append(temp(target,read(0x1b1)))
            finally:
                if not self.set_affinity(self.thread(),old):raise Unsafe("affinity restore")
        if time.monotonic()-start>0.25:raise Unsafe("DTS acquisition stale")
        return t
    def finish(self):
        for h in self.handles:self.close(h)

def watchdog():
    # Independent process. Main never clears marker before verified restore.
    ready=MARK.with_suffix(".ready")
    ready.write_text("ready",encoding="ascii")
    def expired():
        try:return heartbeat_expired(time.time(),HEARTBEAT.stat().st_mtime)
        except OSError:return True
    while MARK.exists():
        if not expired():
            time.sleep(0.25)
            continue
        d=Device()
        try:
            with d.ec() as p:
                if not MARK.exists():return
                if not expired():continue
                old=json.loads(MARK.read_text())["old"]
                restore(p,old)
                note("WATCHDOG_RESTORED")
                MARK.unlink(missing_ok=True)
                return
        except Exception as e:
            note("WATCHDOG_RESTORE_UNVERIFIED",error=str(e))
            return
        finally:d.finish()

def check_parent(alive):
    if not alive():raise Unsafe("native parent exited")

def native_trial(pid,target):
    global NATIVE
    NATIVE=True
    from ctypes import wintypes as w
    k=c.WinDLL("kernel32",use_last_error=True)
    k.OpenProcess.argtypes=[w.DWORD,w.BOOL,w.DWORD];k.OpenProcess.restype=w.HANDLE
    k.WaitForSingleObject.argtypes=[w.HANDLE,w.DWORD];k.WaitForSingleObject.restype=w.DWORD
    k.CloseHandle.argtypes=[w.HANDLE];k.CloseHandle.restype=w.BOOL
    h=k.OpenProcess(0x100000,False,pid)
    if not h:raise Unsafe("native parent unavailable")
    try:
        try:trial(True,target,lambda:k.WaitForSingleObject(h,0)==258)
        except Unsafe as e:
            if not MARK.exists() and str(e) in ("STOP requested","native parent exited"):
                note("STOPPED")
            else:raise
    finally:k.CloseHandle(h)

def trial(activate=True, requested=None, parent_alive=lambda:True):
    check_parent(parent_alive)
    if MARK.exists():raise Unsafe("previous restore unverified")
    ready=MARK.with_suffix(".ready")
    ready.unlink(missing_ok=True)
    d=Device();child=None
    try:
        h=d.open("IntelMSR.bin")
        with d.ec() as p:
            if p.read(0x2f)!=128:raise Unsafe("not BIOS")
            old=p.read(0x8f)
            rpm=p.tach();temp=d.temps(h)+[p.read(0x78)]
            note("BASELINE",mode=128,old=old,rpm=rpm,temp=temp)
            admit(temp,rpm)
        # Fixed 3300 if already running faster, otherwise 3700: no fan-off test.
        target=requested if requested is not None else (33 if rpm>=3500 else 37)
        if not activate and target==old:target=37 if target==33 else 33
        with MARK.open("x") as f:
            json.dump({"old":old,"target":target},f);f.flush();os.fsync(f.fileno())
        HEARTBEAT.touch()
        child=subprocess.Popen([sys.executable,__file__,"--watchdog"],creationflags=0x08000000)
        deadline=time.monotonic()+2
        while not ready.exists():
            if child.poll() is not None or time.monotonic()>deadline:raise Unsafe("watchdog not ready")
            time.sleep(0.02)
        def armed():
            check_parent(parent_alive)
            check_stop(STOP.exists())
            if not MARK.exists() or child.poll() is not None or heartbeat_expired(time.time(),HEARTBEAT.stat().st_mtime):raise Unsafe("watchdog lease expired")
        try:
            with d.ec() as p:
                armed()
                if p.read(0x2f)!=128 or p.read(0x8f)!=old:raise Unsafe("state changed")
                admit(d.temps(h)+[p.read(0x78)],p.tach())
                armed()
                HEARTBEAT.touch()
                p.write(0x8f,target)
                if p.read(0x2f)!=128:raise Unsafe("mode changed before activation")
                note("TARGET_VERIFIED",target=target*100)
                admit(d.temps(h)+[p.read(0x78)],p.tach())
                if activate:
                    armed()
                    p.write(0x2f,0)
                    note("MANUAL_ACTIVE")
            if not activate:
                if child.wait(timeout=20)!=0 or MARK.exists():raise Unsafe("watchdog proof failed")
                with d.ec() as p:
                    if p.read(0x2f)!=128 or p.read(0x8f)!=old:raise Unsafe("watchdog proof readback")
                note("WATCHDOG_PROOF_PASS",mode=128,old=old)
                return
            start=time.monotonic()
            while True:
                with d.ec() as p:
                    armed()
                    if p.read(0x2f)!=0 or p.read(0x8f)!=target:raise Unsafe("mode/target drift")
                    temp=d.temps(h)+[p.read(0x78)]
                    rpm=p.tach()
                    elapsed=time.monotonic()-start
                    note("SAMPLE",elapsed=elapsed,temp=temp,rpm=rpm,target=target*100)
                    guard(temp,rpm,elapsed)
                    HEARTBEAT.touch()
                time.sleep(0.5)
        finally:
            # Re-enter with a clean mutex and fresh strict read. No repeated blind write.
            if MARK.exists():
                with d.ec() as p:
                    if MARK.exists():
                        restore(p,old)
                        note("RESTORED",mode=128,old=old)
                        MARK.unlink(missing_ok=True)
    finally:
        d.finish()
        if child is not None:
            # Watchdog remains until its own bounded recovery check completes.
            child.wait(timeout=20)
        ready.unlink(missing_ok=True)
        HEARTBEAT.unlink(missing_ok=True)
if __name__=="__main__":
    if sys.argv[1:]==["--watchdog"]:watchdog()
    elif sys.argv[1:]==["--proof"]:tests();trial(False)
    elif len(sys.argv)==4 and sys.argv[1]=="--native":
        try:native_trial(int(sys.argv[2]),parse_target(sys.argv[3]))
        except Exception as e:note("TRIAL_ERROR",error=str(e));raise
    elif len(sys.argv)==3 and sys.argv[1]=="--live":
        try:tests();trial(True,parse_target(sys.argv[2]))
        except Exception as e:note("TRIAL_ERROR",error=str(e));raise
    else:tests()

