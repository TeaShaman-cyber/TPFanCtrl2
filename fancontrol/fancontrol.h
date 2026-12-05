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

#ifndef FANCONTROL_H
#define FANCONTROL_H

#include "_prec.h"

#pragma once

#include "winstuff.h"
#include "TaskbarTextIcon.h"
#include <deque>
#include <atomic>
#include "e490_rpm.h"
#include <mutex>
#include <string>
#include "smart_shadow.h"
#include "smart_live.h"
#include "ec_temp_quality.h"
#include "ec_tach_quality.h"
#include "cpu_msr_win.h"
#include "nvme_monitor.h"

constexpr const char* FANCONTROLVERSIONS = "2.8.1 Single Fan";
constexpr const char* FANCONTROLVERSIOND = "2.8.1 Dual Fan";

//Pipe name format - \\.\pipe\pipename
#define g_szPipeName "\\\\.\\Pipe\\TPFanControl01"  //Name given to the pipe

#define WM__DISMISSDLG (WM_USER+5)
#define WM__GETDATA    (WM_USER+6)
#define WM__NEWDATA    (WM_USER+7)
#define WM__TASKBAR    (WM_USER+8)
#define WM__S0EXIT     (WM_USER+9)

#define setzero(adr, size) memset((void*)(adr), (char)0x00, (size))
#define ARRAYMAX(tab) (sizeof(tab)/sizeof((tab)[0]))
#define NULLSTRUCT    { 0, }

constexpr auto BUFFER_SIZE = 1024; // 1k
constexpr auto ACK_MESG_RECV = "Message received successfully";

class FANCONTROL {
protected:
	HINSTANCE hinstapp;
	HINSTANCE m_hinstapp;
	HWND hwndDialog;

	UINT_PTR m_fanTimer;
	UINT_PTR m_titleTimer;
	UINT_PTR m_iconTimer;
	UINT_PTR m_renewTimer;

	struct FCSTATE {

		char FanCtrl,
			Fan2Ctrl,
			Fan1SpeedLo,
			Fan1SpeedHi,
			Fan2SpeedLo,
			Fan2SpeedHi;

		char Sensors[12];
		int SensorAddr[12];
		const char* SensorName[12];

	} State;

	struct SMARTENTRY {
		int temp, fan, hystUp, hystDown;
	} SmartLevels[32];

	struct SMARTENTRY1 {
		int temp1, fan1, hystUp1, hystDown1;
	} SmartLevels1[32];

	struct SMARTENTRY2 {
		int temp2, fan2, hystUp2, hystDown2;
	} SmartLevels2[32];

	struct FSMARTENTRY {        //fahrenheit values
		int ftemp, ffan;
	} FSmartLevels[32];

	struct SENSOROFFSET {
		int offs, hystMin, hystMax; // min and max temp values that offs takes effect. -1 to disable
	} SensorOffset[16];

	int IconLevels[3];    // temp levels for coloring the icon
	int FIconLevels[3];    // fahrenheit temp levels for coloring the icon
	int CurrentIcon;
	int IndSmartLevel;
	int FSensorOffset[16];
	int iFarbeIconB;
	int iFontIconB;
	int icontemp;
	int Cycle;
	int IconCycle;
	int ReIcCycle;
	int NoExtSensor;
    int EcRevision=-1; // -1 unprobed, -2 unqualified
    bool ExtendedSensorsEnabled() const {return !NoExtSensor && EcRevision<3;}
	int FanSpeedLowByte;
	int ActiveMode;
	int SingleFan;
	bool StrictEcReadObf = false;
	// -1: disabled, 0: observe, 1..30: bounded wait per telemetry byte.
	int EcTelemetryWaitMs = -1;
	int EcAuditWaitMs = -1;
	int EcReadReady[3] = {-1,-1,-1};
	int EcExtraReady[12]{};
	ec_temp::SlotPair EcSlots{};
	ec_temp::HeatConfirmation EcHeat;
	bool QualifiedThermalActive=false, ThermalAllowDecrease=true, ThermalFault=false;
	int ControlEcMax=0;
	unsigned ThermalSlotMask() const;
	void QualifyThermalInput(bool joined);
	unsigned long long LastEcAuditLog = 0;
	ec_temp::Frame EcTempFrame{}; // worker publishes, joined dialog consumes
	bool EcTempReport = false;
	ec_tach::Frame EcTachFrame{};
	bool EcTachReport = false;
	uint64_t TachDisplayCutoff = 0;
	bool QualifiedTachDisplayEnabled() const;
	void RefreshTachDisplay();
	void RefreshFloorDisplay();
	void RequestFloorReading();
	bool R17FloorUiEnabled=false;
	HANDLE R17UiProcess=nullptr;
	uint64_t R17UiCutoff=0;
	void InvalidateTachDisplay();
	uint64_t JointPollSeq = 0;
	bool FanCommandPending = false;
	int PowerSuspendMode;
	int LidSmartLevel;  // 1 or 2 runs that smart profile while the lid is closed, 0 off
	int ModernS0Mode;
	int UseTWR,
		ManFanSpeed,
		FinalSeen;
	int CurrentMode, fanctrl2,
		PreviousMode;
	int TaskbarNew;
	int MaxTemp;
	int iMaxTemp;
	int fan1speed, lastfan1speed, fan2speed, lastfan2speed;
	// rpm reference while level 7 spins the fan up for 64
	DWORD rampTick;
	int rampSpeed;
	int FanBeepFreq, FanBeepDura;
	int MinimizeToSysTray,
		Lev64Norm,
		IconColorFan,
		Fahrenheit,
		MinimizeOnClose,
		StartMinimized,
		NoWaitMessage,
		Runs_as_service;
	int ReadErrorCount;
	int MaxReadErrors;
	int SecWinUptime;
	int SecStartDelay;
	int SlimDialog;
	int NoBallons,
		HK_BIOS_Method,
		HK_Manual_Method,
		HK_Smart_Method,
		HK_SM1_Method,
		HK_SM2_Method,
		HK_TG_BS_Method,
		HK_TG_BM_Method,
		HK_TG_MS_Method,
		HK_TG_12_Method,
		HK_BIOS,
		HK_Manual,
		HK_Smart,
		HK_SM1,
		HK_SM2,
		HK_TG_BS,
		HK_TG_BM,
		HK_TG_MS,
		HK_TG_12;
	int BluetoothEDR;
	int ManModeExit;
	int ManModeExitInternal;
	int ShowBiasedTemps;
	char gSensorNames[17][4];
	int Log2File;
	int Log2csv;
	int StayOnTop;
	int ShowAll;
	int ShowTempIcon;
	int ErraticSensorGuard;
	int SensorPrev[12];
	int SensorJumpLo[12];
	int SensorJumpHi[12];
	int SensorFlaps[12];
	char SensorErratic[12];
	char IgnoreSensors[256];
	char MenuLabelSM1[32];
	char MenuLabelSM2[32];
	HANDLE hThread;
	const DWORD TraceOwnerThread = ::GetCurrentThreadId();
	std::mutex TraceQueueMutex;
	std::deque<std::string> TraceQueue;
	static constexpr int NUM_PIPES = 8;
	HANDLE hPipes[NUM_PIPES];
	HANDLE hLock;
	HANDLE hLockS;
	LONG LastCmdSeq;    // engine: last client command acted on
	LONG LastStateSeq;  // client: last engine publication drawn
	bool ClientReady=false; // do not send local INI defaults before first acknowledged engine state
	LONG LastTraceSeq;  // client: last engine log line mirrored
	BOOL Closing;
	MUTEXSEM EcAccess;
	bool m_needClose;
	bool m_closeCommitted;

	char Title[128];
	char Title2[128];
	char LastTitle[128];
	char LastTooltip[128];
	char CurrentStatus[256];
	char CurrentStatuscsv[256];

	// dialog.cpp

	int CurrentModeFromDialog();

	int ShowAllFromDialog();

	void ModeToDialog(int mode) const;

	void ShowAllToDialog(int mode) const;

	ULONG DlgProc(HWND hwnd, ULONG msg, WPARAM mp1, LPARAM mp2);

	static ULONG CALLBACK
		BaseDlgProc(HWND
			hwnd,
			ULONG msg, WPARAM
			mp1,
			LPARAM mp2
		);

	//The default app-icon with changing colors
	TASKBARICON* pTaskbarIcon;
	//
	CTaskbarTextIcon** ppTbTextIcon;
	MUTEXSEM* pTextIconMutex;

	static DWORD WINAPI
		FANCONTROL_Thread(LPVOID parm)
	{ return ((FANCONTROL*)parm)->WorkThread(); }

	int WorkThread();

	// fancontrol.cpp

	bool LockECAccess();

	void FreeECAccess();

	bool SampleMatch(FCSTATE* smp1, FCSTATE* smp2);

	bool ReadEcStatus(FCSTATE* pfcstate);

	bool ReadEcRaw(FCSTATE* pfcstate);
	bool SelectFan(char fan);

	bool HandleData(bool joined);
	void ComputeDisplayedMaximum();
	void UpdateFanDisplay();
	void UpdateSensorDisplay();
	void UpdateStatusDisplay();
	void ExchangeDialogState();
	bool ApplyDialogControl(bool joined);
	void TraceDialogModeChange();
	bool RunManualDialogControl(bool reconcile);
    bool E490RpmEnabled=false, E490RpmChanging=false;
    std::atomic<bool> E490RpmDelegated{false};
    HANDLE E490RpmProcess=nullptr;
    int E490RpmTarget=0;
    bool E490RpmOwnsEc() const {return E490RpmDelegated.load();}
    bool ClientModeActive() const;
    void InitE490Rpm();
    bool StartE490Rpm(int rpm);
    void RequestE490Stop();
    bool PollE490Rpm();

	smart_policy::Shadow SmartShadow;
	smart_policy::Live SmartLive;
	bool SmartLiveControl();
	void LogCpuMsr();
	uint64_t LastCpuMsrLog=0;
	// Opt-in observer only. Worker publishes a frame before WM__NEWDATA;
	// dialog consumes it after joining that worker.
	bool SmartMsrShadow = false;
	// Hardware activation deliberately unavailable until recovery is qualified.
	bool R17FloorEnabled=false, R17FloorAdmitted=false, R17FloorInhibited=false;
	uint64_t LastR17Floor=0;
	void ObserveR17Floor();
	cpu_msr::Reader CpuMsr;
	cpu_msr::Frame CpuMsrFrame;
	smart_policy::PollTiming SmartPoll{};
	unsigned long long CpuEpoch = 0, CpuPollEpoch = 0, CpuWorkerEpoch = 0;
	bool CpuMsrAttempted = false;
	bool NvmeMonitorEnabled = false;
	nvme_monitor::Monitor NvmeMonitor;
	smart_policy::NvmeAlert NvmeAlert;
	char NvmeStatus[64]{};
	void UpdateNvmeMonitor();
	void NvmeTitle(const char* base, char* result, size_t size) const;
	void ObserveSmartShadow();
	void ObserveEcTempGate(bool poll_ok);
	void ObserveEcTachQuality(bool poll_ok);
	void LogJointPoll(bool poll_ok, uint64_t now, int mode, int level, bool ack, int ec_max, bool command_ok);
	void WriteJointPoll(const char* record);
	void SmartControl();

	bool FanSpunUp();

	bool SetFan(const char* source, int level, bool final = false);

	bool SetHdw(const char* source, int hdwctrl, int HdwOffset, int AnyWayBit);

	HPOWERNOTIFY hPowerNotify;

	EVT_HANDLE hEventSubscription;
	static DWORD WINAPI EventLogCallback(EVT_SUBSCRIBE_NOTIFY_ACTION action, PVOID pContext, EVT_HANDLE hEvent);
	void HandleModernStandbyEvent(EVT_HANDLE hEvent);

	// saved mode for power state changes
	int savedMode;
	int savedSmartLevel;
	// power suspend and modern standby state tracking
	bool isPowerSuspendState;
	bool isModernS0State;
	bool isLidClosed;
	// savedMode waits for sane readings after resume or lid open
	bool restorePending;
	DWORD restoreNotBefore;
	int restoreGoodReads;
	// modes 1 and 3 keep their lid mode until the lid opens
	bool LidHoldsMode() const { return this->isLidClosed && (this->PowerSuspendMode == 1 || this->PowerSuspendMode == 3); }

	// Constructor helpers
	void InitSensorNames();
	void InitSmartLevels();
	void InitDialogWindow();
	void HandleStartupDelay();
	void SubscribePowerEvents();
	void SetupTaskbarAndTimers();

	// DlgProc handlers
	ULONG OnHotKey(WPARAM mp1);
	ULONG OnTimer(WPARAM timerId);
	ULONG OnCommand(WPARAM mp1);
	ULONG OnPowerBroadcast(WPARAM mp1, LPARAM mp2);
	ULONG OnEndSession(WPARAM ending);
	ULONG OnNewData(WPARAM mp1);
	void PollTimerTick();
	void CompleteSuccessfulPoll();
	void HandleFailedPoll(bool joined);
	ULONG OnTaskbarNotify(LPARAM mp2);

	// Shared helpers
	bool TryClose(bool sessionEnding = false);
	void SwitchSmartLevel(int level);
	void ScheduleRestore();
	void PullSharedState();
	void SendCommand(int smart);
	void CreateAllNamedPipes();
	void WriteAllNamedPipes(const char* data);
	void CloseAllNamedPipes();

	// misc.cpp

	int ReadConfig(const char* filename);

	void Tracecsv(const char* textcsv);

	void Tracecsvod(const char* textcsv);

	bool IsMinimized(void) const;

	void CurrentDateTimeLocalized(char* result, size_t sizeof_result);

	void CurrentTimeLocalized(char* result, size_t sizeof_result);

	HANDLE CreateThread(LPTHREAD_START_ROUTINE fnct, LPVOID p);

	// portio.cpp

	int* EcReadReadySlot(unsigned char offset, bool& secondary);
	bool ReadByteFromEC(int offset, char* pdata, bool forceStrict=false);

	bool WriteByteToEC(int offset, char data);

public:
	int EC_CTRL, EC_DATA;

	FANCONTROL(HINSTANCE hinstapp);

	~FANCONTROL();

	int ProcessDialog() const;

	HWND GetDialogWnd() const { return hwndDialog; }

	HANDLE GetWorkThread() const { return hThread; }

	// The texticons will be shown depending on variables
	void ProcessTextIcons(void);

	void RemoveTextIcons(void);

	void UpdateTempDisplay(void);

	void Trace(const char* text);

	void TraceAppend(const char* line);
	void DrainTrace();

	bool PollECByte(char offset, char* out, int expected, int timeoutMs);
};

#endif // FANCONTROL_H
