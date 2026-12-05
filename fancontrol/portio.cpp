// --------------------------------------------------------------
//
//  Thinkpad Fan Control
//
// --------------------------------------------------------------
//
//	This program and source code is in the public domain.
//
//	The author claims no copyright, copyleft, license or
//	whatsoever for the program itself (with exception of
//	WinIO driver).  You may use, reuse or distribute it's 
//	binaries or source code in any desired way or form,  
//	Useage of binaries or source shall be entirely and 
//	without exception at your own risk. 
// 
// --------------------------------------------------------------

// Docs:
// https://uefi.org/htmlspecs/ACPI_Spec_6_4_html/12_ACPI_Embedded_Controller_Interface_Specification/embedded-controller-command-set.html

#include "_prec.h"
#include "fancontrol.h"
#include "portaccess.h"
#include "sharedstate.h"

// Registers of the embedded controller
//
// Note: Testing on a Lenovo P53 with EC at 0x1600/0x1604 and a Lenovo T430 with EC at 0x62/0x66 suggests that the EC command set is
//       consistent across these two models, but the port addresses differ.  This code attempts to auto-detect which port layout is 
//       present by trying one, then the other if the first fails.
//
// Note: Testing has established that the embedded controller on the laptop models of interest do not support burst mode, 
//		 so the burst mode command and status bit are not implemented in this code.  If a future model is found that does support burst
//       mode, then the burst enable/disable commands can be issued as needed and the burst status bit can be checked to confirm that 
//       the controller is in burst mode before attempting to read/write multiple bytes in a row. See the ACPI Embedded Controller Interface
//       Specification (link above) for details on burst mode.
// 
// From TPFanControl V0.6.3+ V.2.2.0+
constexpr auto ACPI_EC_TYPE1_CTRLPORT = 0x1604;
constexpr auto ACPI_EC_TYPE1_DATAPORT = 0x1600;
// From TPFanControl V0.6.2 final
constexpr auto ACPI_EC_TYPE2_CTRLPORT = 0x66;
constexpr auto ACPI_EC_TYPE2_DATAPORT = 0x62;

struct EcPortLayout {
	int ctrl;
	int data;
	const char* name;
};

constexpr EcPortLayout EC_PORT_LAYOUTS[] = {
	{ ACPI_EC_TYPE1_CTRLPORT, ACPI_EC_TYPE1_DATAPORT, "ACPI_EC_TYPE1" },
	{ ACPI_EC_TYPE2_CTRLPORT, ACPI_EC_TYPE2_DATAPORT, "ACPI_EC_TYPE2" },
};
constexpr size_t EC_PORT_LAYOUT_COUNT = sizeof(EC_PORT_LAYOUTS) / sizeof(EC_PORT_LAYOUTS[0]);

// Embedded controller status register bits
constexpr auto ACPI_EC_FLAG_OBF     = static_cast<UCHAR>(0x01);	/* Output buffer full */
constexpr auto ACPI_EC_FLAG_IBF     = static_cast<UCHAR>(0x02);	/* Input buffer full */
constexpr auto ACPI_EC_FLAG_CMD     = static_cast<UCHAR>(0x08);	/* Input buffer contains a command */
constexpr auto ACPI_EC_FLAG_BURST   = static_cast<UCHAR>(0x10);	/* Controller is in burst mode */
constexpr auto ACPI_EC_FLAG_SCI_EVT = static_cast<UCHAR>(0x20);	/* Indicates SCI event is pending */
constexpr auto ACPI_EC_FLAG_SMI_EVT = static_cast<UCHAR>(0x40);	/* Indicates SMI event is pending */

// Embedded controller commands
constexpr auto ACPI_EC_COMMAND_READ = static_cast<UCHAR>(0x80);
constexpr auto ACPI_EC_COMMAND_WRITE = static_cast<UCHAR>(0x81);
constexpr auto ACPI_EC_BURST_ENABLE = static_cast<UCHAR>(0x82);
constexpr auto ACPI_EC_BURST_DISABLE = static_cast<UCHAR>(0x83);
constexpr auto ACPI_EC_COMMAND_QUERY = static_cast<UCHAR>(0x84);

constexpr int DEFAULT_SLEEP_TICKS = 10;
// E490 can expose OBF for less than one legacy sleep interval. Poll the
// initial handshake window tightly, then retain the existing backoff/timeout.
constexpr unsigned EC_FAST_STATUS_POLLS = 32;
constexpr int DEFAULT_TIMEOUT_MS = 1000;

constexpr int TRACE_BUFFER_SIZE = 160;


//-------------------------------------------------------------------------
// Context for a single EC operation
//-------------------------------------------------------------------------
struct EcOpContext {
	USHORT ctrlPort;
	USHORT dataPort;
	UCHAR ecOffset;
	int ecData;          // -1 for reads; 0-255 for writes (included in trace output)
	const char* opName;  // "readec" or "writeec"
	char* traceText;
	size_t traceSize;
	FANCONTROL* pThis;
};

//--------------------------------------------------------------------------
// initialize embedded controller ports if not yet selected
//--------------------------------------------------------------------------
static void
InitializeEcPorts(int& ctrlPort, int& dataPort) {
	if (ctrlPort != 0 && dataPort != 0) return;

	// first layout the backend can reach; PawnIO covers 0x1600 only with LpcThinkpadEC
	for (const auto& layout : EC_PORT_LAYOUTS) {
		if (!PortAccess_AllowsPort(static_cast<USHORT>(layout.ctrl))) continue;

		ctrlPort = layout.ctrl;
		dataPort = layout.data;
		return;
	}

	ctrlPort = EC_PORT_LAYOUTS[0].ctrl;
	dataPort = EC_PORT_LAYOUTS[0].data;
}

//--------------------------------------------------------------------------
// resolve a human-readable EC layout name for tracing
//--------------------------------------------------------------------------
static const char*
GetEcLayoutName(int ctrlPort, int dataPort) {
	for (const auto& layout : EC_PORT_LAYOUTS) {
		if (layout.ctrl == ctrlPort && layout.data == dataPort) {
			return layout.name;
		}
	}
	return "ACPI_EC_UNKNOWN";
}

//--------------------------------------------------------------------------
// build ordered EC layout attempts: current first, then remaining known ones
//--------------------------------------------------------------------------
static size_t
BuildEcPortAttempts(
	FANCONTROL* pThis,
	EcPortLayout* attempts,
	size_t maxAttempts,
	char* traceText,
	size_t traceSize) {
	size_t attemptCount = 0;

	if (pThis->EC_CTRL == 0 || pThis->EC_DATA == 0) {
		InitializeEcPorts(pThis->EC_CTRL, pThis->EC_DATA);
		sprintf_s(traceText, traceSize,
			"Trying %s (ctrl=0x%04X data=0x%04X) first",
			GetEcLayoutName(pThis->EC_CTRL, pThis->EC_DATA), pThis->EC_CTRL, pThis->EC_DATA);
		pThis->Trace(traceText);
	}

	// First try currently selected ports
	if (attemptCount < maxAttempts && PortAccess_AllowsPort(static_cast<USHORT>(pThis->EC_CTRL))) {
		attempts[attemptCount++] = {
			pThis->EC_CTRL,
			pThis->EC_DATA,
			GetEcLayoutName(pThis->EC_CTRL, pThis->EC_DATA)
		};
	}

	// Then try the other known layouts the backend can reach
	for (const auto& layout : EC_PORT_LAYOUTS) {
		if (layout.ctrl == pThis->EC_CTRL && layout.data == pThis->EC_DATA) continue;
		if (!PortAccess_AllowsPort(static_cast<USHORT>(layout.ctrl))) continue;
		if (attemptCount >= maxAttempts) break;
		attempts[attemptCount++] = layout;
	}

	return attemptCount;
}

//--------------------------------------------------------------------------
// wait until all requested bits are clear
//--------------------------------------------------------------------------
static bool
WaitForAllClear(USHORT port, UCHAR flags, int timeout = DEFAULT_TIMEOUT_MS) {
	if (timeout < 0) timeout = DEFAULT_TIMEOUT_MS;

	const DWORD start = ::GetTickCount();
	unsigned polls = 0;

	for (;;) {
		UCHAR data;
		if (!PortAccess_TryReadByte(port, data)) return false;
		if ((data & flags) == 0) return true;
		if ((::GetTickCount() - start) >= static_cast<DWORD>(timeout)) return false;
		if (++polls >= EC_FAST_STATUS_POLLS) ::Sleep(DEFAULT_SLEEP_TICKS);
	}
}

//--------------------------------------------------------------------------
// wait until any requested bit is set
//--------------------------------------------------------------------------
static bool
WaitForAnySet(USHORT port, UCHAR flags, int timeout = DEFAULT_TIMEOUT_MS) {
	const DWORD start = ::GetTickCount();
	unsigned polls = 0;

	for (;;) {
		UCHAR data;
		if (!PortAccess_TryReadByte(port, data)) return false;
		if ((data & flags) != 0) return true;
		if ((::GetTickCount() - start) >= static_cast<DWORD>(timeout)) return false;
		if (++polls >= EC_FAST_STATUS_POLLS) ::Sleep(DEFAULT_SLEEP_TICKS);
	}
}

//--------------------------------------------------------------------------
// wait for controller ready state; drain only when a status read confirms OBF
//--------------------------------------------------------------------------
static bool
WaitForControllerReady(USHORT ctrlPort, USHORT dataPort, int timeout = DEFAULT_TIMEOUT_MS) {
	const DWORD start = ::GetTickCount();

	for (;;) {
		UCHAR status;
		if (!PortAccess_TryReadByte(ctrlPort, status)) return false;

		if ((status & ACPI_EC_FLAG_OBF) != 0) {
			UCHAR discarded;
			if (!PortAccess_TryReadByte(dataPort, discarded)) return false;
		}
		else if ((status & ACPI_EC_FLAG_IBF) == 0) {
			return true;
		}

		if ((::GetTickCount() - start) >= static_cast<DWORD>(timeout)) return false;
		::Sleep(DEFAULT_SLEEP_TICKS);
	}
}

//-------------------------------------------------------------------------
// Trace an EC operation failure without further port I/O
//-------------------------------------------------------------------------
static void
TraceEcFailure(const EcOpContext& ctx, int step) {
	// Do not touch an uncertain mailbox just to produce a diagnostic.
	sprintf_s(ctx.traceText, ctx.traceSize,
		"%s: failed #%d (ctrl=0x%04X data=0x%04X offset=0x%02X)",
		ctx.opName, step, ctx.ctrlPort, ctx.dataPort, ctx.ecOffset);
	ctx.pThis->Trace(ctx.traceText);
}

//-------------------------------------------------------------------------
// Send an EC command byte and address byte, with timeout handling
// Handles the common preamble shared by read and write operations:
//   1. Wait for controller ready
//   2. Write command byte, wait for IBF clear
//   3. Write address byte, wait for IBF clear
//-------------------------------------------------------------------------
static bool
SendEcCommandAndAddress(const EcOpContext& ctx, UCHAR command) {
	// wait for IBF and OBF to clear; drain stale OBF if present
	if (!WaitForControllerReady(ctx.ctrlPort, ctx.dataPort)) {
		TraceEcFailure(ctx, 1);
		return false;
	}

	// send command byte
	if (!PortAccess_TryWriteByte(ctx.ctrlPort, command)) {
		TraceEcFailure(ctx, 2);
		return false;
	}

	// wait for IBF to clear (command byte removed from EC's input queue)
	if (!WaitForAllClear(ctx.ctrlPort, ACPI_EC_FLAG_IBF)) {
		TraceEcFailure(ctx, 2);
		return false;
	}

	// send address byte
	if (!PortAccess_TryWriteByte(ctx.dataPort, ctx.ecOffset)) {
		TraceEcFailure(ctx, 3);
		return false;
	}

	// wait for IBF to clear (address byte removed from EC's input queue)
	if (!WaitForAllClear(ctx.ctrlPort, ACPI_EC_FLAG_IBF)) {
		TraceEcFailure(ctx, 3);
		return false;
	}

	return true;
}

//-------------------------------------------------------------------------
// Helper: Execute EC read operation on given ports
// Returns: true if successful, false if timeout or error
//-------------------------------------------------------------------------
static bool
ExecuteEcRead(const EcOpContext& ctx, char& outData, bool strictObf,
    int telemetryWaitMs = -1, int* ready = nullptr) {
	if (ready) *ready = -1;
	if (!SendEcCommandAndAddress(ctx, ACPI_EC_COMMAND_READ))
		return false;

	if (strictObf) {
		// wait for OBF to be SET (data ready to read)
		if (!WaitForAnySet(ctx.ctrlPort, ACPI_EC_FLAG_OBF)) {
			if (ready) *ready = 0;
			TraceEcFailure(ctx, 4);
			return false;
		}
		if (ready) *ready = 1;
	} else if (telemetryWaitMs >= 0 && ready) {
		// Opt-in observation of the existing response, not another EC
		// transaction. Compatibility reads without OBF remain unverified.
		const DWORD start = ::GetTickCount();
		const DWORD budget = static_cast<DWORD>(telemetryWaitMs > 30 ? 30 : telemetryWaitMs);
		unsigned polls = 0;
		for (;;) {
			UCHAR status;
			if (!PortAccess_TryReadByte(ctx.ctrlPort, status)) { *ready = -1; break; }
			*ready = (status & ACPI_EC_FLAG_OBF) ? 1 : 0;
			if (*ready) break;
			const DWORD elapsed = ::GetTickCount()-start;
			if (elapsed >= budget) break;
			if (++polls >= EC_FAST_STATUS_POLLS) {
				const DWORD remaining = budget-elapsed;
				::Sleep(remaining < DEFAULT_SLEEP_TICKS ? remaining : DEFAULT_SLEEP_TICKS);
			}
		}
	}

	UCHAR value;
	if (!PortAccess_TryReadByte(ctx.dataPort, value)) {
		TraceEcFailure(ctx, 5);
		return false;
	}
	outData = static_cast<char>(value);
	return true;
}

//-------------------------------------------------------------------------
// Helper: Execute EC write operation on given ports
// Returns: true if successful, false if timeout or error
//-------------------------------------------------------------------------
static bool
ExecuteEcWrite(const EcOpContext& ctx) {
	if (!SendEcCommandAndAddress(ctx, ACPI_EC_COMMAND_WRITE))
		return false;

	// perform the write operation
	if (!PortAccess_TryWriteByte(ctx.dataPort, static_cast<UCHAR>(ctx.ecData))) {
		TraceEcFailure(ctx, 4);
		return false;
	}

	// wait for IBF to clear (data byte removed from EC's input queue)
	if (!WaitForAllClear(ctx.ctrlPort, ACPI_EC_FLAG_IBF)) {
		TraceEcFailure(ctx, 4);
		return false;
	}

	return true;
}

//-------------------------------------------------------------------------
// read a byte from the embedded controller (EC) via port io 
//-------------------------------------------------------------------------
int* FANCONTROL::EcReadReadySlot(unsigned char offset, bool& secondary) {
    secondary=false;
    if (EcAuditWaitMs<0) return nullptr;
    if (offset==0x84) return &EcReadReady[0];
    if (offset==0x85) return &EcReadReady[1];
    if (offset==0x78) return &EcReadReady[2];
    if (offset>=0x79 && offset<=0x7f) {
        secondary=true;
        return &EcExtraReady[offset-0x78];
    }
    if (offset>=0xc0 && offset<=0xc3) {
        secondary=true;
        return &EcExtraReady[8+offset-0xc0];
    }
    return nullptr;
}

bool
FANCONTROL::ReadByteFromEC(int offset, char* pdata, bool forceStrict) {
	char traceText[TRACE_BUFFER_SIZE] = "";

	const UCHAR ecOffset = static_cast<UCHAR>(offset);

	EcPortLayout attempts[EC_PORT_LAYOUT_COUNT + 1];
	const size_t attemptCount = BuildEcPortAttempts(this, attempts, ARRAYMAX(attempts), traceText, sizeof(traceText));

    // Telemetry only; command readback and strict mode retain their semantics.
    bool secondary=false;
    int* ready=EcReadReadySlot(ecOffset,secondary);

	for (size_t i = 0; i < attemptCount; i++) {
		const auto& layout = attempts[i];

		const EcOpContext ctx = {
			static_cast<USHORT>(layout.ctrl), static_cast<USHORT>(layout.data),
			ecOffset, -1, "readec", traceText, sizeof(traceText), this
		};

		if (ExecuteEcRead(ctx, *pdata, this->StrictEcReadObf || forceStrict,
		    ready ? (secondary ? 0 : this->EcAuditWaitMs) : -1, ready)) {
			if (i > 0) {
				sprintf_s(traceText, sizeof(traceText),
					"readec: SUCCESS after layout switch to %s (ctrl=0x%04X data=0x%04X)",
					layout.name, layout.ctrl, layout.data);
				this->Trace(traceText);
				this->EC_CTRL = layout.ctrl;
				this->EC_DATA = layout.data;
			}
			return true;
		}

		if (i + 1 < attemptCount) {
			const auto& nextLayout = attempts[i + 1];
			sprintf_s(traceText, sizeof(traceText),
				"readec: switching to %s (ctrl=0x%04X data=0x%04X)",
				nextLayout.name, nextLayout.ctrl, nextLayout.data);
			this->Trace(traceText);
		}
	}

	this->Trace("readec: FAILED - all ACPI_EC port layouts exhausted");
	return false;
}

//-------------------------------------------------------------------------
// write a byte to the embedded controller (EC) via port io
//-------------------------------------------------------------------------
bool
FANCONTROL::WriteByteToEC(int offset, char NewData) {
	char traceText[TRACE_BUFFER_SIZE] = "";

	const UCHAR ecOffset = static_cast<UCHAR>(offset);
	const UCHAR ecData = static_cast<UCHAR>(NewData);

	EcPortLayout attempts[EC_PORT_LAYOUT_COUNT + 1];
	const size_t attemptCount = BuildEcPortAttempts(this, attempts, ARRAYMAX(attempts), traceText, sizeof(traceText));

	for (size_t i = 0; i < attemptCount; i++) {
		const auto& layout = attempts[i];

		const EcOpContext ctx = {
			static_cast<USHORT>(layout.ctrl), static_cast<USHORT>(layout.data),
			ecOffset, static_cast<int>(ecData), "writeec", traceText, sizeof(traceText), this
		};

		if (ExecuteEcWrite(ctx)) {
			if (i > 0) {
				sprintf_s(traceText, sizeof(traceText),
					"writeec: SUCCESS after layout switch to %s (ctrl=0x%04X data=0x%04X)",
					layout.name, layout.ctrl, layout.data);
				this->Trace(traceText);
				this->EC_CTRL = layout.ctrl;
				this->EC_DATA = layout.data;
			}
			return true;
		}

		if (i + 1 < attemptCount) {
			const auto& nextLayout = attempts[i + 1];
			sprintf_s(traceText, sizeof(traceText),
				"writeec: switching to %s (ctrl=0x%04X data=0x%04X)",
				nextLayout.name, nextLayout.ctrl, nextLayout.data);
			this->Trace(traceText);
		}
	}

	this->Trace("writeec: FAILED - all ACPI_EC port layouts exhausted");
	return false;
}

// R17 diagnostic only. Never use the compatibility drain/layout fallback.
#include "r17_floor.h"
namespace {
struct R17Transport {
    bool synced=true;
    ULONGLONG deadline=GetTickCount64()+900, transaction_deadline=0;
    bool ready(unsigned mask,unsigned expected) {
        for (;;) {
            UCHAR s=0;
            if(!PortAccess_TryReadByte(0x1604,s))return false;
            if((s&mask)==expected)return true;
            if(GetTickCount64()>=transaction_deadline)return false;
            Sleep(1);
        }
    }
    bool idle(){
        if(!synced)return false;
        UCHAR s=0;
        if(!PortAccess_TryReadByte(0x1604,s) || (s&3)!=0)synced=false;
        return synced;
    }
    bool put(unsigned port,UCHAR v){return PortAccess_TryWriteByte(static_cast<USHORT>(port),v);}
    bool start(UCHAR cmd,UCHAR addr){
        if(!synced || GetTickCount64()>=deadline || !idle())return false;
        // Budget only admits new transactions. An admitted transaction has
        // its own bounded handshake and must retire before another starts.
        transaction_deadline=GetTickCount64()+100;
        synced=false;
        return put(0x1604,cmd)&&ready(2,0)&&put(0x1600,addr)&&ready(2,0);
    }
    bool read(unsigned addr,UCHAR& value){
        if(!start(0x80,static_cast<UCHAR>(addr)) || !ready(1,1) ||
           !PortAccess_TryReadByte(0x1600,value) || !ready(3,0))return false;
        synced=true;return true;
    }
    bool select(UCHAR page){
        if(page!=0x56 && page!=96)return false;
        if(!start(0x81,0x81)||!put(0x1600,page)||!ready(3,0))return false;
        synced=true;return true;
    }
    void restore_budget(){deadline=GetTickCount64()+600;}
};
unsigned long long R17UtcNs(){
    FILETIME t; GetSystemTimeAsFileTime(&t);
    ULARGE_INTEGER u;u.LowPart=t.dwLowDateTime;u.HighPart=t.dwHighDateTime;
    return (u.QuadPart-116444736000000000ULL)*100ULL;
}
bool R17Platform(){
    HKEY key=nullptr;
    if(RegOpenKeyExA(HKEY_LOCAL_MACHINE,"HARDWARE\\DESCRIPTION\\System\\BIOS",0,KEY_QUERY_VALUE,&key)!=ERROR_SUCCESS)return false;
    char model[128]{},bios[128]{};
    DWORD a=sizeof(model)-1,b=sizeof(bios)-1,ta=0,tb=0;
    const bool ok=RegQueryValueExA(key,"SystemProductName",nullptr,&ta,reinterpret_cast<BYTE*>(model),&a)==ERROR_SUCCESS &&
        RegQueryValueExA(key,"BIOSVersion",nullptr,&tb,reinterpret_cast<BYTE*>(bios),&b)==ERROR_SUCCESS &&
        ta==REG_SZ && tb==REG_SZ && strncmp(model,"20U2",4)==0 && strncmp(bios,"R17ET45W",8)==0;
    RegCloseKey(key);return ok;
}
template<size_t N> void R17Hex(const std::array<unsigned char,N>& a,bool valid,char* out){
    if(!valid){strcpy_s(out,2,"-");return;}
    const char* hex="0123456789abcdef";
    for(size_t i=0;i<N;++i){out[2*i]=hex[a[i]>>4];out[2*i+1]=hex[a[i]&15];}
    out[2*N]=0;
}
}
void FANCONTROL::ObserveR17Floor(){
    if(!R17FloorEnabled || R17FloorInhibited || !R17FloorAdmitted || !SingleFan || UseTWR ||
       Log2File!=1 || PortAccess_Backend()!=PORTACCESS_PAWNIO || EC_CTRL!=0x1604 || EC_DATA!=0x1600)return;
    const auto now=GetTickCount64();
    if(LastR17Floor && now-LastR17Floor<60000)return;
    // Worker owns this snapshot; the actual EC level and page are rechecked under the mutex.
    if(static_cast<unsigned char>(State.FanCtrl)!=1 ||
       !CpuMsrFrame.valid || now<CpuMsrFrame.time_ms || now-CpuMsrFrame.time_ms>500 ||
       CpuMsrFrame.package<=0 || CpuMsrFrame.hottest<=0 ||
       CpuMsrFrame.package>=78 || CpuMsrFrame.hottest>=78)return;
    LastR17Floor=now;
    if(!R17Platform()){R17FloorInhibited=true;return;}
    bool abandoned=false;
    if(!EcAccess.Lock(0,&abandoned)){SharedState_PublishFloor(0);return;}
    if(abandoned){EcAccess.Unlock();R17FloorInhibited=true;SharedState_PublishFloor(0);return;}
    const wchar_t* marker=L"D:\\theseus-hardware\\r17-row-attempt.lock";
    HANDLE h=CreateFileW(marker,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE){EcAccess.Unlock();R17FloorInhibited=true;SharedState_PublishFloor(0);return;}
    CloseHandle(h);
    const auto begin=GetTickCount64();
    const auto begin_ns=R17UtcNs();
    R17Transport transport;
    const auto r=r17_floor::sample(transport);
    const auto end=GetTickCount64();
    const auto end_ns=R17UtcNs();
    // Quarantine every subsequent TPFan port transaction before releasing the mutex.
    // This is NOT proof of safe BIOS handback; automatic activation stays disabled.
    if(r.inhibit) PortAccess_InhibitEc();
    if(r.inhibit || !DeleteFileW(marker))R17FloorInhibited=true;
    EcAccess.Unlock();
    SharedState_PublishFloor(r.inhibit ? floor_display::Fault :
        R17FloorInhibited ? 0 : r17_floor::display_word(r,begin,end));
    char a[9],b[9],before[9],after[9],line[256];
    R17Hex(r.a,r.a_valid,a);R17Hex(r.b,r.b_valid,b);
    R17Hex(r.before,r.before_valid,before);R17Hex(r.after,r.after_valid,after);
    sprintf_s(line,sizeof(line),"EcPair r17-floor v1 %llu,%llu,%llu,%llu,%d,%s,%s,%s,%s,%d",
        static_cast<unsigned long long>(begin),static_cast<unsigned long long>(end),begin_ns,end_ns,
        static_cast<int>(r.status),before,after,a,b,R17FloorInhibited?1:0);
    Trace(line);
}
