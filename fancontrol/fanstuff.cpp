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

#include "_prec.h"
#include "fancontrol.h"
#include "tools.h"
#include "portaccess.h"
#include "sharedstate.h"
#include "tach_display.h"
#include "floor_display.h"

extern bool g_clientMode;

constexpr auto TP_ECOFFSET_FAN		  = (char)0x2F;    // 1 byte (binary xyzz zzz);
constexpr auto TP_ECOFFSET_FANSPEED	  = (char)0x84;    // 16 bit word, lo/hi byte;
constexpr auto TP_ECOFFSET_TEMP0	  = (char)0x78;	 // 8 temp sensor bytes from here;
constexpr auto TP_ECOFFSET_FUNCREV = (char)0xEF;
constexpr auto TP_ECOFFSET_TEMP1	  = (char)0xC0;	 // 4 temp sensor bytes from here;
constexpr auto TP_ECOFFSET_FAN_SWITCH = (char)0x31;
constexpr auto TP_ECVALUE_SELFAN1	  = (char)0x0000;
constexpr auto TP_ECVALUE_SELFAN2	  = (char)0x0001;

namespace {
uint64_t ReadFloorUiReceipt(uint64_t tick,uint64_t cutoff) {
    HANDLE h=CreateFileW(L"D:\\theseus-hardware\\r17-floor-ui.txt",GENERIC_READ,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE)return 0;
    char buf[128]={};DWORD size=0;
    const bool ok=ReadFile(h,buf,sizeof(buf)-1,&size,nullptr)!=0;
    CloseHandle(h);
    if(!ok || !size || size>=sizeof(buf)-1 || memchr(buf,0,size))return 0;
    FILETIME ft;GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER utc;utc.LowPart=ft.dwLowDateTime;utc.HighPart=ft.dwHighDateTime;
    if(utc.QuadPart<116444736000000000ULL)return 0;
    return floor_display::parse_receipt(buf,tick,(utc.QuadPart-116444736000000000ULL)/10000ULL,cutoff);
}
}
void FANCONTROL::RequestFloorReading() {
    // Explicit operator action only. No autonomous helper, timer or elevation bypass.
    if(!g_clientMode || !R17FloorUiEnabled || R17UiProcess)return;
    R17UiCutoff=GetTickCount64();
    SHELLEXECUTEINFOW launch={sizeof(launch)};
    launch.fMask=SEE_MASK_NOCLOSEPROCESS;
    launch.lpVerb=L"runas";
    launch.lpFile=L"D:\\theseus-hardware\\venv\\Scripts\\pythonw.exe";
    launch.lpParameters=L"\"E:\\local-lab-floor-on-demand\\tools\\thinkpad_fan\\r17_row_windows.py\" --sample --wait-ms 3000 --ui-status";
    launch.nShow=SW_HIDE;
    if(ShellExecuteExW(&launch))R17UiProcess=launch.hProcess;
    RefreshFloorDisplay();
}
void FANCONTROL::RefreshFloorDisplay() {
    char text[64];
    const auto now=GetTickCount64();
    if(R17UiProcess && WaitForSingleObject(R17UiProcess,0)!=WAIT_TIMEOUT){
        DWORD exitCode=1;
        if(!GetExitCodeProcess(R17UiProcess,&exitCode) || exitCode)R17UiCutoff=now;
        CloseHandle(R17UiProcess);R17UiProcess=nullptr;
    }
    EnableWindow(GetDlgItem(hwndDialog,8105),g_clientMode && R17FloorUiEnabled && !R17UiProcess);
    if(R17UiProcess){SetDlgItemText(hwndDialog,8104,"Reading...");return;}
    auto word=SharedState_ReadFloor();
    const auto cutoff=R17UiCutoff>TachDisplayCutoff?R17UiCutoff:TachDisplayCutoff;
    if(!word && g_clientMode && R17FloorUiEnabled)word=ReadFloorUiReceipt(now,cutoff);
    floor_display::format(text,sizeof(text),word,now,cutoff);
    ::SetDlgItemText(this->hwndDialog,8104,text);
}

// Display-only helpers, called on the dialog thread.
bool FANCONTROL::QualifiedTachDisplayEnabled() const {
    if (!this->SingleFan || this->UseTWR) return false;
    if (g_clientMode) {
        const int mode = SharedState_QualifiedTachMode();
        if (mode >= 0) return mode == 1;
    }
    return this->EcTelemetryWaitMs >= 0;
}

void FANCONTROL::RefreshTachDisplay() {
    if(E490RpmOwnsEc())return;
    if (!this->QualifiedTachDisplayEnabled()) return;
    char text[64];
    tach_display::format(text,sizeof(text),tach_display::render(
        SharedState_ReadQualifiedTach(),GetTickCount64(),this->TachDisplayCutoff));
    ::SetDlgItemText(this->hwndDialog,8102,text);
}

void FANCONTROL::InvalidateTachDisplay() {
    this->TachDisplayCutoff = GetTickCount64();
    if (!g_clientMode) SharedState_PublishQualifiedTach(0);
    this->RefreshTachDisplay();
}

//-------------------------------------------------------------------------
//  switch fan according to settings
//-------------------------------------------------------------------------
bool FANCONTROL::HandleData(bool joined) {
	this->ComputeDisplayedMaximum();
	this->UpdateFanDisplay();
	this->UpdateSensorDisplay();
	this->UpdateStatusDisplay();

	// everything below writes the fan register, which a client never does
	this->ShowAllFromDialog();
	if (g_clientMode)
		return true;
	this->ExchangeDialogState();
	return this->ApplyDialogControl(joined);
}

void FANCONTROL::ComputeDisplayedMaximum() {
	int i, maxtemp, imaxtemp;
	// build a list of sensors to ignore, separated by "|", e.g. "|XC1|BAT|CPU|"
	char what[16], list[128];
	sprintf_s(list, sizeof(list), "|%s|", this->IgnoreSensors);
	for (i = 0; list[i] != '\0'; i++) {
		if (list[i] == ',')
			list[i] = '|';
	}

	maxtemp = 0;
	imaxtemp = 0;
	int senstemp;
	for (i = 0; i < 12; i++) {
		sprintf_s(what, sizeof(what), "|%s|", this->State.SensorName[i]); // name (e.g. "|CPU|") to match against list above

		if (this->State.Sensors[i] != 0x80 && this->State.Sensors[i] != 0x00 && strstr(list, what) == 0) {
			int isens = this->State.Sensors[i];

			// a register that keeps jumping between the same two values holds no
			// temperature. A real sensor never repeats the exact endpoints of a
			// twenty degree leap, so three identical round trips quarantine it.
			if (this->ErraticSensorGuard) {
				int prev = this->SensorPrev[i];
				if (prev && !this->SensorErratic[i] && abs(isens - prev) >= 20) {
					int lo = __min(prev, isens), hi = __max(prev, isens);
					if (lo == this->SensorJumpLo[i] && hi == this->SensorJumpHi[i]) {
						if (++this->SensorFlaps[i] >= 3) {
							this->SensorErratic[i] = 1;
							if (!g_clientMode) {
								char ebuf[96];
								sprintf_s(ebuf, sizeof(ebuf), "Sensor %s jumps between %d and %d, ignoring it",
									this->State.SensorName[i], lo, hi);
								this->Trace(ebuf);
							}
						}
					}
					else {
						this->SensorJumpLo[i] = lo;
						this->SensorJumpHi[i] = hi;
						this->SensorFlaps[i] = 1;
					}
				}
				this->SensorPrev[i] = isens;

				if (this->SensorErratic[i])
					continue;
			}

			int ioffs = this->SensorOffset[i].offs;

			// do not apply offset if inside of temp range
			int calcTemp = isens - SensorOffset[i].offs;
			if (isens >= SensorOffset[i].hystMin && isens <= SensorOffset[i].hystMax)
				ioffs = 0;

			if (ShowBiasedTemps)
				senstemp = isens - ioffs;
			else
				senstemp = isens;

			if (senstemp < 128) {
				maxtemp = __max(senstemp, maxtemp);
				if (maxtemp <= senstemp)
					imaxtemp = i;
			}
		}
	}

	this->MaxTemp = maxtemp;
	this->iMaxTemp = imaxtemp;

}

void FANCONTROL::UpdateFanDisplay() {
	char obuf2[128] = "", title2[128] = "";
	// title string (for minimized window)
	if (Fahrenheit)
		sprintf_s(title2, sizeof(title2), "%d° F", this->MaxTemp * 9 / 5 + 32);
	else
		sprintf_s(title2, sizeof(title2), "%d° C", this->MaxTemp);

	// display fan state
	int fanctrl = this->State.FanCtrl;
	fanctrl2 = fanctrl;

	if (this->SlimDialog == 1) {
		sprintf_s(obuf2, sizeof(obuf2), "Fan %d ", fanctrl);
		if (fanctrl & 0x80) {
			if (!(SlimDialog && StayOnTop))
				strcat_s(obuf2, sizeof(obuf2), "(= BIOS)");
			strcat_s(title2, sizeof(title2), " Default Fan");
		}
		else {
			if (!(SlimDialog && StayOnTop))
				sprintf_s(obuf2 + strlen(obuf2), sizeof(obuf2) - strlen(obuf2), " Non Bios");
			sprintf_s(title2 + strlen(title2), sizeof(title2) - strlen(title2), " Fan %d (%s)", (fanctrl & 0x40) ? 64 : fanctrl & 0x3F, this->CurrentModeFromDialog() == 2 ? "Smart" : "Fixed");
		}
	}
	else {
		sprintf_s(obuf2, sizeof(obuf2), "0x%02x (", fanctrl);
		if (fanctrl & 0x80) {
			strcat_s(obuf2, sizeof(obuf2), "BIOS Controlled)");
			strcat_s(title2, sizeof(title2), " Default Fan");
		}
		else {
			sprintf_s(obuf2 + strlen(obuf2), sizeof(obuf2) - strlen(obuf2), "Fan Level %d, Non Bios)", (fanctrl & 0x40) ? 64 : fanctrl & 0x3F);
			sprintf_s(title2 + strlen(title2), sizeof(title2) - strlen(title2), " Fan %d (%s)", (fanctrl & 0x40) ? 64 : fanctrl & 0x3F, this->CurrentModeFromDialog() == 2 ? "Smart" : "Fixed");
		}
	}

	::SetDlgItemText(this->hwndDialog, 8100, obuf2);

	strcpy_s(this->Title2, sizeof(this->Title2), title2);

	// display fan speeds
	this->lastfan1speed = this->fan1speed;
	this->fan1speed = (this->State.Fan1SpeedHi << 8) | this->State.Fan1SpeedLo;
	if (this->fan1speed > 0x1fff)
		fan1speed = lastfan1speed;

	this->lastfan2speed = this->fan2speed;
	this->fan2speed = (this->State.Fan2SpeedHi << 8) | this->State.Fan2SpeedLo;
	if (this->fan2speed > 0x1fff)
		fan2speed = lastfan2speed;

	if(SingleFan)
		sprintf_s(obuf2, sizeof(obuf2), "%d RPM", this->fan1speed);
	else
		sprintf_s(obuf2, sizeof(obuf2), "%d/%d RPM", this->fan1speed, this->fan2speed);

	if (this->QualifiedTachDisplayEnabled())
		this->RefreshTachDisplay();
	else
		::SetDlgItemText(this->hwndDialog, 8102, obuf2);
}

void FANCONTROL::UpdateSensorDisplay() {
	char obuf2[128] = "", templist2[512];
	int i;
	// display temperature list
	if (Fahrenheit)
		sprintf_s(obuf2, sizeof(obuf2), "%d° F", this->MaxTemp * 9 / 5 + 32);
	else
		sprintf_s(obuf2, sizeof(obuf2), "%d° C", this->MaxTemp);

	::SetDlgItemText(this->hwndDialog, 8103, obuf2);

	strcpy_s(templist2, sizeof(templist2), "");

	for (i = 0; i < 12; i++) {
		int temp = this->State.Sensors[i];

		if (temp != 0 && temp < 128) {
			if (Fahrenheit)
				sprintf_s(obuf2, sizeof(obuf2), "%d° F", temp * 9 / 5 + 32);
			else
				sprintf_s(obuf2, sizeof(obuf2), "%d° C", temp);

			if (SlimDialog && StayOnTop)
				sprintf_s(templist2 + strlen(templist2), sizeof(templist2) - strlen(templist2), "%d %s %s", i + 1, this->State.SensorName[i], obuf2);
			else
				sprintf_s(templist2 + strlen(templist2), sizeof(templist2) - strlen(templist2), "%d %s %s (0x%02x)", i + 1, this->State.SensorName[i], obuf2, this->State.SensorAddr[i]);

			strcat_s(templist2, sizeof(templist2), "\r\n");
		}
		else {
			if (this->ShowAll == 1) {
				sprintf_s(obuf2, sizeof(obuf2), "n/a");

				size_t strlen_templist = strlen_s(templist2, sizeof(templist2));

				if (SlimDialog && StayOnTop)
					sprintf_s(templist2 + strlen_templist, sizeof(templist2) - strlen_templist, "%d %s %s", i + 1, this->State.SensorName[i], obuf2);
				else
					sprintf_s(templist2 + strlen_templist, sizeof(templist2) - strlen_templist, "%d %s %s (0x%02x)", i + 1, this->State.SensorName[i], obuf2, this->State.SensorAddr[i]);

				strcat_s(templist2, sizeof(templist2), "\r\n");
			}
		}
	}

	if (SlimDialog)
		::SetDlgItemText(this->hwndDialog, 8101, templist2);
	else
		this->UpdateTempDisplay();

	this->icontemp = this->State.Sensors[iMaxTemp];
}

void FANCONTROL::UpdateStatusDisplay() {
	char obuf2[128] = "", templist[256] = "";
	int i;
	// compact single line status (combined)
	strcpy_s(templist, sizeof(templist), "");

	if (Fahrenheit) {
		for (i = 0; i < 12; i++) {
			if (this->State.Sensors[i] < 128) {
				if (this->State.Sensors[i] != 0)
					sprintf_s(templist + strlen(templist), sizeof(templist) - strlen(templist), "%d;", this->State.Sensors[i] * 9 / 5 + 32);
				else
					sprintf_s(templist + strlen(templist), sizeof(templist) - strlen(templist), "%d;", 0);
			}
			else {
				strcat_s(templist, sizeof(templist), "0;");
			}
		}
	}
	else {
		for (i = 0; i < 12; i++) {
			if (this->State.Sensors[i] != 128) {
				sprintf_s(templist + strlen(templist), sizeof(templist) - strlen(templist), "%d; ", this->State.Sensors[i]);
			}
			else {
				strcat_s(templist, sizeof(templist), "0; ");
			}
		}
	}

	templist[strlen(templist) - 1] = '\0';

	if (Fahrenheit)
		sprintf_s(CurrentStatus, sizeof(CurrentStatus), "Fan: 0x%02x / Switch: %d° F (%s)", State.FanCtrl, MaxTemp * 9 / 5 + 32, templist);
	else
		sprintf_s(CurrentStatus, sizeof(CurrentStatus), "Fan: 0x%02x / Switch: %d° C (%s)", State.FanCtrl, MaxTemp, templist);

	// display fan speed

	if (fan1speed > 0x1fff)
		fan1speed = lastfan1speed;
	if (fan2speed > 0x1fff)
		fan2speed = lastfan2speed;
	sprintf_s(obuf2, sizeof(obuf2), "%d/%d", this->fan1speed, this->fan2speed);

	sprintf_s(CurrentStatuscsv, sizeof(CurrentStatuscsv), "%s %s; %d; %d; ", templist, obuf2, State.FanCtrl, MaxTemp);

	::SetDlgItemText(this->hwndDialog, 8112, this->CurrentStatus);

}

void FANCONTROL::ExchangeDialogState() {
	int i;
	// a client leaves the user's choice here for the engine to act on
	FCSHARED* shared = SharedState();
	if (shared && shared->cmdSeq != this->LastCmdSeq) {
		this->LastCmdSeq = shared->cmdSeq;

		if (shared->cmdSmart == 0 || shared->cmdSmart == 1)
			this->SwitchSmartLevel(shared->cmdSmart);
		else if (shared->cmdMode >= 1 && shared->cmdMode <= 3) {
			// an empty box would parse as level 0, the fan off
			if (shared->cmdMode == 3 && shared->cmdLevelText[0])
				::SetDlgItemText(this->hwndDialog, 8310, shared->cmdLevelText);
			this->ModeToDialog(shared->cmdMode);
		}
	}

	this->CurrentModeFromDialog();

	if (shared) {
		shared->ackSeq = this->LastCmdSeq;
		shared->mode = this->CurrentMode;
		shared->smartLevel = this->IndSmartLevel;
		shared->fanCtrl = (unsigned char)this->State.FanCtrl;
		shared->fan1lo = (unsigned char)this->State.Fan1SpeedLo;
		shared->fan1hi = (unsigned char)this->State.Fan1SpeedHi;
		shared->fan2lo = (unsigned char)this->State.Fan2SpeedLo;
		shared->fan2hi = (unsigned char)this->State.Fan2SpeedHi;
		SharedState_PublishTach(this->State.Fan1SpeedLo, this->State.Fan1SpeedHi,
			this->State.Fan2SpeedLo, this->State.Fan2SpeedHi, this->StrictEcReadObf);
		for (i = 0; i < 12; i++)
			shared->sensors[i] = (unsigned char)this->State.Sensors[i];
		::InterlockedIncrement(&shared->stateSeq);
	}
}

bool FANCONTROL::ApplyDialogControl(bool joined) {
	bool ok = 0;
	const bool reconcile = this->FanCommandPending || (!SingleFan && State.FanCtrl != State.Fan2Ctrl);
	if (this->CurrentMode != 2) {
		this->SmartShadow.reset();
		this->SmartLive.reset();
	}
	this->QualifyThermalInput(joined);
	this->LogCpuMsr();
    // Capture the pre-command state; append the diagnostic only afterwards.
    const auto jointNow = GetTickCount64();
    const int jointMode = this->CurrentMode;
    const int jointLevel = static_cast<unsigned char>(this->State.FanCtrl);
    const bool jointAck = !this->FanCommandPending;
    const int jointMax = this->MaxTemp;

	switch (this->CurrentMode) {

	case 1: // BIOS
		this->TraceDialogModeChange();

		if (reconcile || static_cast<unsigned char>(this->State.FanCtrl) != 0x80)
			ok = this->SetFan("BIOS", 0x80);
		break;

	case 2: // Smart
		this->ObserveSmartShadow();
		if (this->SmartLive.enabled() && this->SingleFan)
			ok = this->SmartLiveControl();
		else
			this->SmartControl();
		break;

	case 3: // Manual
		this->TraceDialogModeChange();

		ok = this->RunManualDialogControl(reconcile);

		break;
	}

	if (joined) this->LogJointPoll(true, jointNow, jointMode, jointLevel, jointAck, jointMax, ok != 0);
	this->PreviousMode = this->CurrentMode;

	if (this->CurrentMode == 3 && !E490RpmOwnsEc()) {
        int exitTemp=this->MaxTemp;
        bool exitManual=false;
        if (this->QualifiedThermalActive) {
            const bool valid=this->CpuPollEpoch==this->CpuEpoch &&
                cpu_msr::shadow_temperature(this->CpuMsrFrame,GetTickCount64(),this->ControlEcMax,exitTemp);
            exitManual=!valid || this->ThermalFault;
        }
        if(exitManual || exitTemp>this->ManModeExitInternal) this->CurrentMode=2;
    }

	return ok;
}

void FANCONTROL::TraceDialogModeChange() {
	char obuf[256] = "";
	if (this->PreviousMode != this->CurrentMode) {
		sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Change Mode from ");

		if (this->PreviousMode == 1)
			sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "BIOS->");
		if (this->PreviousMode == 2)
			sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Smart->");
		if (this->PreviousMode == 3)
			sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Manual->");

		if (this->CurrentMode == 1)
			sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "BIOS, setting fan speed");
		if (this->CurrentMode == 2)
			sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Smart, recalculate fan speed");
		if (this->CurrentMode == 3)
			sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Manual, setting fan speed");

		this->Trace(obuf);
	}
}

bool FANCONTROL::RunManualDialogControl(bool reconcile) {
	char manlevel[16] = "";
	bool ok = 0;
	if (SlimDialog)
			::GetDlgItemText(this->hwndDialog, 8310, manlevel, sizeof(manlevel));
		else
			::GetWindowTextA(::GetDlgItem(this->hwndDialog, 8310), manlevel, sizeof(manlevel));

    if(const int rpm=E490RpmEnabled ? e490_rpm::target(manlevel) : 0){
        const bool started=StartE490Rpm(rpm);
        if(!started){ModeToDialog(1);CurrentMode=1;Trace("E490 RPM: activation refused");}
        return started;
    }
	int speedVal;

	if (manlevel[0] == 'x' && manlevel[1] == '\'') {
		speedVal = strtol(manlevel + 2, NULL, 16);
	} else if (manlevel[0] == '0' && (manlevel[1] == 'x' || manlevel[1] == 'X')) {
		speedVal = strtol(manlevel, NULL, 16);
	} else {
		speedVal = strtol(manlevel, NULL, 0);
	}

	if (speedVal >= 0 && speedVal <= 255) {
		// same staircase as smart mode: run 7 regulated until the fan is
		// spun up, then disengage for the last few hundred rpm
		if (speedVal == 64 && this->State.FanCtrl != 64 && !this->FanSpunUp())
			speedVal = 7;

		if (reconcile || static_cast<unsigned char>(this->State.FanCtrl) != speedVal)
			ok = this->SetFan("Manual", speedVal);
		else
			ok = true;
	}
	return ok;
}

//-------------------------------------------------------------------------
//  smart fan control depending on temperature
//-------------------------------------------------------------------------
unsigned FANCONTROL::ThermalSlotMask() const {
    char list[128], what[16];
    sprintf_s(list,sizeof(list),"|%s|",IgnoreSensors);
    for(char* p=list;*p;++p) if(*p==',') *p='|';
    unsigned mask=0;
    for(int i=0;i<(ExtendedSensorsEnabled()?12:8);++i) {
        sprintf_s(what,sizeof(what),"|%s|",State.SensorName[i]);
        if(!strstr(list,what) && !(ErraticSensorGuard && SensorErratic[i])) mask|=1u<<i;
    }
    return mask;
}

void FANCONTROL::QualifyThermalInput(bool joined) {
    ControlEcMax=MaxTemp; ThermalAllowDecrease=true; ThermalFault=false;
    QualifiedThermalActive=SmartLive.enabled() && SingleFan && !UseTWR && EcTelemetryWaitMs>=0;
    for(int i=0;i<12;++i) if(SensorOffset[i].offs!=0) QualifiedThermalActive=false;
    if(!QualifiedThermalActive) {EcHeat.reset();return;}
    const unsigned mask=ThermalSlotMask();
    const auto now=GetTickCount64();
    const bool fresh=joined && CpuPollEpoch==CpuEpoch && !isPowerSuspendState &&
        SmartPoll.ordered(0,now) && SmartPoll.worker<=EcSlots.begin &&
        EcSlots.begin && EcSlots.begin<=EcSlots.end && EcSlots.end<=SmartPoll.ec_done &&
        now-EcSlots.begin<=2000;
    auto s=ec_temp::qualify_slots(EcSlots.slots,mask);
    if(!fresh && MaxTemp>s.disputed && MaxTemp>s.confirmed) s.disputed=MaxTemp;
    const auto d=EcHeat.evaluate(now,s,SmartLive.urgent(),2000,fresh,static_cast<unsigned char>(State.FanCtrl));
    ControlEcMax=s.confirmed; ThermalAllowDecrease=d.allow_decrease; ThermalFault=d.fault;
    if(s.disputed>=SmartLive.urgent() || d.fault) {
        char msg[160];
        sprintf_s(msg,sizeof(msg),"EcTempAdmission tick=%llu raw=%d confirmed=%d disputed=%d fresh=%d fault=%d",
            static_cast<unsigned long long>(now),MaxTemp,s.confirmed,s.disputed,fresh?1:0,d.fault?1:0);
        Trace(msg);
        for(unsigned i=0;i<12;++i) if((mask&(1u<<i)) &&
            (EcSlots.slots[i].a>=static_cast<unsigned>(SmartLive.urgent()) ||
             EcSlots.slots[i].b>=static_cast<unsigned>(SmartLive.urgent()))) {
            const auto& x=EcSlots.slots[i];
            sprintf_s(msg,sizeof(msg),"EcTempSlot tick=%llu index=%u a=%u/%d b=%u/%d",
                static_cast<unsigned long long>(now),i,x.a,x.ready_a,x.b,x.ready_b);
            Trace(msg);
        }
    }
}

void FANCONTROL::ObserveSmartShadow() {
	if (!this->SmartShadow.enabled() || g_clientMode || !this->ActiveMode ||
	    this->isPowerSuspendState || this->restorePending) {
		this->SmartShadow.reset();
		return;
	}
	// Diagnostic only. No action from this observer may reach SetFan.
	const int observed = static_cast<unsigned char>(this->State.FanCtrl);
	const auto now = ::GetTickCount64();
	int temperature = this->QualifiedThermalActive?this->ControlEcMax:this->MaxTemp;
	bool valid = temperature > 0 && temperature <= 110;
	if (this->SmartMsrShadow) {
		valid = this->CpuPollEpoch == this->CpuEpoch &&
			cpu_msr::shadow_temperature(this->CpuMsrFrame, now, this->QualifiedThermalActive?this->ControlEcMax:this->MaxTemp, temperature);
        if (this->ThermalFault) valid=false;
	}
	const auto result = this->SmartShadow.observe(now, temperature, observed, valid);
	if (result.action.kind != smart_policy::Kind::Hold) {
		char message[160];
		sprintf_s(message, sizeof(message),
		    "SmartShadow (simulation): temp=%d, valid=%d, actual=%d, projected=%d",
		    temperature, valid ? 1 : 0, observed, result.projected);
		this->Trace(message);
	}
}

// Live opt-in uses the same pure policy, but real confirmed EC state.
bool FANCONTROL::SmartLiveControl() {
	if (g_clientMode || !this->ActiveMode || !this->SingleFan ||
	    this->isPowerSuspendState || this->restorePending) {
		this->SmartLive.reset();
		return true;
	}
	smart_policy::DecisionInput input{};
	const auto action = this->SmartLive.evaluate(GetTickCount64(),
	    this->CpuMsrFrame, this->QualifiedThermalActive ? this->ControlEcMax : this->MaxTemp, static_cast<unsigned char>(this->State.FanCtrl),
	    this->CpuPollEpoch == this->CpuEpoch, !this->FanCommandPending, true, &input,
        this->ThermalAllowDecrease, this->ThermalFault);
	const bool command = action.kind != smart_policy::Kind::Hold;
	if (!command && action.reason == smart_policy::Reason::None)
		return true;
	// Capture the observed sensor slot before SetFan changes the control state.
	// This is the existing poll value, not a fresh raw EC register read.
	const int sensor0 = static_cast<unsigned char>(this->State.Sensors[0]);
	const bool ok = !command || this->SetFan(action.kind == smart_policy::Kind::Firmware ?
	    "SmartLive failsafe" : "SmartLive", action.level);
	// Log after the command, so diagnostic I/O cannot delay its initial dispatch.
	// Keep each record short enough for the existing 160-byte IPC trace ring.
	char msg[160];
	const auto tick = static_cast<unsigned long long>(input.now);
	sprintf_s(msg, sizeof(msg),
	    "SmartDecision tick=%llu reason=%s level=%d request=%d set_ok=%d",
	    tick, smart_policy::reason_name(action.reason), input.level, action.level, command?(ok?1:0):-1);
	this->Trace(msg);
	sprintf_s(msg, sizeof(msg),
	    "SmartInputs tick=%llu valid=%d cpu_valid=%d epoch=%d package=%d hottest=%d ec_max=%d sensor0=%d selected=%d",
	    tick, input.valid?1:0, input.cpu_valid?1:0, input.epoch?1:0,
	    input.package, input.hottest, input.ec, sensor0, input.selected);
	this->Trace(msg);
	sprintf_s(msg, sizeof(msg),
	    "SmartTiming tick=%llu age_ms=%llu future=%d gap_ms=%llu ack_before=%d pending_after=%d observed_after=%d",
	    tick, static_cast<unsigned long long>(input.now>=input.cpu_time?input.now-input.cpu_time:0),
	    input.now<input.cpu_time?1:0, static_cast<unsigned long long>(input.gap),
	    input.acknowledged?1:0, this->FanCommandPending?1:0,
	    static_cast<unsigned char>(this->State.FanCtrl));
	this->Trace(msg);
	if (action.reason == smart_policy::Reason::PollGapReanchor ||
	    action.reason == smart_policy::Reason::LateRise ||
	    action.reason == smart_policy::Reason::PollDiscontinuity) {
		const auto& p = this->SmartPoll;
		const auto previous = input.now-input.gap;
		if (input.gap && p.ordered(previous,input.now)) {
			sprintf_s(msg,sizeof(msg),
			    "SmartPoll tick=%llu idle=%llu start=%llu ec=%llu msr=%llu queue=%llu handler=%llu",
			    tick, static_cast<unsigned long long>(p.dispatch-previous),
			    static_cast<unsigned long long>(p.worker-p.dispatch),
			    static_cast<unsigned long long>(p.ec_done-p.worker),
			    static_cast<unsigned long long>(p.done-p.ec_done),
			    static_cast<unsigned long long>(p.handler-p.done),
			    static_cast<unsigned long long>(input.now-p.handler));
		} else {
			sprintf_s(msg,sizeof(msg),"SmartPoll tick=%llu unavailable",tick);
		}
		this->Trace(msg);
	}
	return ok;
}

void FANCONTROL::LogCpuMsr() {
	if ((!this->SmartLive.enabled() && !this->SmartMsrShadow) || g_clientMode)
		return;
	const auto now = GetTickCount64();
	if (this->LastCpuMsrLog && now-this->LastCpuMsrLog < 15000)
		return;
	this->LastCpuMsrLog=now;
	int t=0;
	const bool valid=this->CpuPollEpoch==this->CpuEpoch &&
	    cpu_msr::shadow_temperature(this->CpuMsrFrame,now,this->QualifiedThermalActive?this->ControlEcMax:this->MaxTemp,t);
	char msg[160];
	sprintf_s(msg,sizeof(msg),"CPU MSR: valid=%d package=%d hottest=%d EC=%d selected=%d power_valid=%d watts=%.2f",
	    valid?1:0,this->CpuMsrFrame.package,this->CpuMsrFrame.hottest,this->QualifiedThermalActive?this->ControlEcMax:this->MaxTemp,t,
	    this->CpuMsrFrame.power_valid?1:0,this->CpuMsrFrame.watts);
	this->Trace(msg);
}

void FANCONTROL::SmartControl(void) {
	char obuf[256] = "";
	int i, newfanctrl = -1, levelIndex = -1, fanctrl = static_cast<unsigned char>(this->State.FanCtrl);
	const bool reconcile = this->FanCommandPending || (!SingleFan && State.FanCtrl != State.Fan2Ctrl);

	// no sane reading, e.g. an EC that returns zeros right after resume
	if (this->MaxTemp <= 0 || this->MaxTemp > 110) {
		if (reconcile || fanctrl != 0x80)
			this->SetFan("No valid temperature", 0x80);
		return;
	}

	if (this->PreviousMode == 1) {
		sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Change Mode from BIOS->");
		sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Smart, recalculate fan speed");
		this->Trace(obuf);
	}

	if (this->PreviousMode == 3) {
		sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Change Mode from Manual->");
		sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Smart, recalculate fan speed");
		this->Trace(obuf);
	}

	//i         Temp Fan Hup Hdown 
	//0 Level = 50   0   0   0 
	//1 Level = 60   1   0   5 <--- means, when going down switch to this level at 55
	//2 Level = 70   2   0   0 
	//3 Level = 80   4   5   0 <--- means, when going up, switch this level at 85
	//4 Level = 90   7   0   0 
	//5 Level = 95   64  0   0 
	//6 Level = 105 128  0   0 

	if ((fanctrl > 7 && (fanctrl != 64 || !Lev64Norm)) || this->PreviousMode == 3 || this->PreviousMode == 1) {
		fanctrl = 0;
		levelIndex = 0;
		newfanctrl = 0;
	}

	// Check for fan speed ramp upwards
	for (i = 0; this->SmartLevels[i].temp != -1; i++) {
		if (this->MaxTemp >= this->SmartLevels[i].temp + this->SmartLevels[i].hystUp && this->SmartLevels[i].fan >= fanctrl) {
			newfanctrl = this->SmartLevels[i].fan;
			levelIndex = i;
		}
	}

	// Check for fan speed ramp downwards
	if (newfanctrl == -1) {
		for (i = 0; this->SmartLevels[i].temp != -1; i++) {
			if (this->MaxTemp <= this->SmartLevels[i].temp - this->SmartLevels[i].hystDown && this->SmartLevels[i].fan < fanctrl) {
				newfanctrl = this->SmartLevels[i].fan;
				levelIndex = i;
				break;
			}
		}
	}

	// in disengaged mode the EC crawls up from its current duty, useless in an
	// emergency; run 7 regulated until the fan is spun up, then top out on 64
	// so the crawl only covers the last few hundred rpm
	if (newfanctrl == 64 && fanctrl != 64 && !this->FanSpunUp())
		newfanctrl = 7;

	// A failed command can leave fan 1 at the requested level while fan 2
	// is still at the old level. Reconcile the current policy, even in
	// the hysteresis band; do not retry a superseded mode's target.
	if (reconcile && newfanctrl == -1)
		newfanctrl = fanctrl;

	if (newfanctrl != -1 && (reconcile ||
		newfanctrl != static_cast<unsigned char>(this->State.FanCtrl))) {
		this->SetFan("Smart", newfanctrl);
	}

	return;
}

//-------------------------------------------------------------------------
//  whether level 7 has spun the fan up far enough to hand over to 64
//-------------------------------------------------------------------------
bool FANCONTROL::FanSpunUp(void) {
	if (this->fan1speed >= 4000)
		return true;

	// some models top out below 4000 on level 7, an X395 at about 3900, so
	// hand over as well once the rpm stops rising. A reference older than
	// two cycles may predate a level change and is taken again.
	DWORD now = ::GetTickCount(), elapsed = now - this->rampTick;
	if (this->State.FanCtrl != 7 || elapsed > 2000 + 2000 * (DWORD)this->Cycle) {
		this->rampTick = now;
		this->rampSpeed = this->fan1speed;
		return false;
	}

	// the read right after a fan write comes too soon to show a change
	if (elapsed < 2000)
		return false;

	bool flat = (this->fan1speed - this->rampSpeed) * 1000 < 50 * (int)elapsed;
	this->rampTick = now;
	this->rampSpeed = this->fan1speed;

	if (flat) {
		char buf[64];
		sprintf_s(buf, sizeof(buf), "Level 7 tops out at %d rpm, handing over to 64", this->fan1speed);
		this->Trace(buf);
	}
	return flat;
}

//-------------------------------------------------------------------------
//  set fan state via EC
//-------------------------------------------------------------------------
// Only the dual-fan selector bit is changed; preserve other EC flags.
// Callers hold the EC mutex. Single-fan systems need no selector access.
bool FANCONTROL::SelectFan(char fan) {
	if (SingleFan)
		return true;
	char current;
	if (!ReadByteFromEC(TP_ECOFFSET_FAN_SWITCH, &current))
		return false;
	const char selected = static_cast<char>((static_cast<unsigned char>(current) & 0xfe) | fan);
	if (current == selected)
		return true;
	if (!WriteByteToEC(TP_ECOFFSET_FAN_SWITCH, selected))
		return false;
	char observed;
	return ReadByteFromEC(TP_ECOFFSET_FAN_SWITCH, &observed) &&
		(static_cast<unsigned char>(observed) & 1) == fan;
}

bool FANCONTROL::SetFan(const char* source, int fanctrl, bool final) {
    if(E490RpmOwnsEc()){RequestE490Stop();return false;}
	char obuf[256] = "",
		 obuf2[256],
		 datebuf[128];
	bool ok = false;
	char* p = obuf;

	if (g_clientMode)
		return false;

	if (this->FanBeepFreq && this->FanBeepDura)
		::Beep(this->FanBeepFreq, this->FanBeepDura);

	this->CurrentDateTimeLocalized(datebuf, sizeof(datebuf));

	p += sprintf_s(p, sizeof(obuf) - (p - obuf), "%s: Set fan control to 0x%02x, ", source, fanctrl);
	if (this->SmartLevels2[0].temp2 != 0 && strcmp(source, "Smart") == 0) // fix: was pointer compare
		p += sprintf_s(p, sizeof(obuf) - (p - obuf), "Mode %d, ", this->IndSmartLevel == 1 ? 2 : 1);
	p += sprintf_s(p, sizeof(obuf) - (p - obuf), "Result: ");

	if (this->ActiveMode && !this->FinalSeen) {
		this->FanCommandPending = true;
		if (!this->LockECAccess()) return false;

		for (int i = 0; i < 5; i++) {
			char fan1 = 0, fan2 = 0;
			// Single-fan systems do not need a selector write.
			if (!this->SelectFan(TP_ECVALUE_SELFAN1))
				break;
			if (!this->WriteByteToEC(TP_ECOFFSET_FAN, fanctrl))
				break;
			::Sleep(100);
			if (!this->ReadByteFromEC(TP_ECOFFSET_FAN, &fan1))
				break;
			::Sleep(100);

			if (!SingleFan) {
				if (!this->SelectFan(TP_ECVALUE_SELFAN2))
					break;
				if (!this->WriteByteToEC(TP_ECOFFSET_FAN, fanctrl))
					break;
				::Sleep(100);
				if (!this->ReadByteFromEC(TP_ECOFFSET_FAN, &fan2))
					break;
				::Sleep(100);
			}

			if (static_cast<unsigned char>(fan1) == fanctrl &&
				(SingleFan || static_cast<unsigned char>(fan2) == fanctrl)) {
				this->State.FanCtrl = fan1;
				this->State.Fan2Ctrl = fan1;
				this->FanCommandPending = false;
				ok = true;
				p += sprintf_s(p, sizeof(obuf) - (p - obuf), "[i=%d] ", i);
				break;
			}

			// Retry only a completed transaction with nonmatching readback.
			::Sleep(250);
		}

		this->FreeECAccess();

		if (ok) {
			p += sprintf_s(p, sizeof(obuf) - (p - obuf), "OK");
			ok = true;
			if (final)
				this->FinalSeen = true;
		}
		else {
			p += sprintf_s(p, sizeof(obuf) - (p - obuf), "FAILED!!");
			ok = false;
		}
	}
	else {
		p += sprintf_s(p, sizeof(obuf) - (p - obuf), "IGNORED!(passive mode)");
	}

	sprintf_s(obuf2, sizeof(obuf2), "%s   (%s)", obuf, datebuf);
	::SetDlgItemText(this->hwndDialog, 8113, obuf2);

	this->Trace(this->CurrentStatus);
	this->Trace(obuf);

	if (!final)
		::PostMessage(this->hwndDialog, WM__GETDATA, 0, 0);

	return ok;
}

bool FANCONTROL::SetHdw(const char* source, int hdwctrl, int HdwOffset, int AnyWayBit) {
    if(E490RpmOwnsEc())return false;
	char obuf[256] = "",
		 obuf2[256],
		 datebuf[128],
		 newhdwctrl;
	int ok = 0;

	if (g_clientMode)
		return false;

	if (!this->LockECAccess()) return false;

	this->CurrentDateTimeLocalized(datebuf, sizeof(datebuf));

	for (int i = 0; i < 5; i++) {
		ok = this->ReadByteFromEC(HdwOffset, &newhdwctrl);
		if (newhdwctrl & hdwctrl) {
			ok = this->WriteByteToEC(HdwOffset, (newhdwctrl - hdwctrl) | AnyWayBit);
			hdwctrl = newhdwctrl - hdwctrl;
		}
		else {
			ok = this->WriteByteToEC(HdwOffset, (newhdwctrl + hdwctrl) | AnyWayBit);
			hdwctrl = newhdwctrl + hdwctrl;
		}

		ok = this->ReadByteFromEC(HdwOffset, &newhdwctrl);

		if (hdwctrl == newhdwctrl)
			break;

		::Sleep(300);
	}

	sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "%s: Set EC register 0x%02x to %d, ", source, HdwOffset, hdwctrl);
	sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Result: ");

	if (hdwctrl == newhdwctrl) {
		sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "OK");
		ok = true;
	}
	else {
		sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "COULD NOT SET HARDWARE STATE!!!!");
		ok = false;
	}


	// display result
	sprintf_s(obuf2, sizeof(obuf2), "%s   (%s)", obuf, datebuf);

	::SetDlgItemText(this->hwndDialog, 8113, obuf2);

	this->Trace(obuf);

	this->FreeECAccess();

	return ok;
}

//-------------------------------------------------------------------------
//  check two EC status samples for accpetable equivalence
//-------------------------------------------------------------------------
bool FANCONTROL::SampleMatch(FCSTATE* smp1, FCSTATE* smp2) {

	// match for identical fanctrl settings
	if (smp1->FanCtrl != smp2->FanCtrl || smp1->Fan2Ctrl != smp2->Fan2Ctrl) return false;

	// insert any further match criteria here:
	// -----------------------
	//
	// if (......) ......
	//
	// -----------------------

	return true;
}

//-------------------------------------------------------------------------
//  lock access to the EC controller
//-------------------------------------------------------------------------
bool FANCONTROL::LockECAccess() {
	const int numTries = 10;
	const int sleepTicks = 100;

	for (int i = 0; i < numTries; i++) {
		bool abandoned = false;
		if (this->EcAccess.Lock(100, &abandoned)) {
			if (abandoned)
				this->Trace("Acquired abandoned EC mutex; next transaction checks controller readiness");
			return TRUE;
		}

		if (i + 1 < numTries) ::Sleep(sleepTicks);
	}

	this->Trace("Could not acquire mutex to read EC status");

	return false;
}

//-------------------------------------------------------------------------
//  relinquisch any lock access to the EC controller
//-------------------------------------------------------------------------
void FANCONTROL::FreeECAccess() {
	this->EcAccess.Unlock();
}

//-------------------------------------------------------------------------
//  read fan and temperatures from embedded controller
//-------------------------------------------------------------------------
// Diagnostic only: never call SetFan or change the existing control input.
void FANCONTROL::LogJointPoll(bool poll_ok, uint64_t now, int mode, int level, bool ack, int ec_max, bool command_ok) {
    if (g_clientMode || !this->SingleFan || this->UseTWR || this->EcTelemetryWaitMs < 0 || this->Log2File != 1) return;
    const auto t = poll_ok ? this->EcTempFrame : ec_temp::Frame{0,0,0,0,-1,-1};
    const auto r = poll_ok ? this->EcTachFrame : ec_tach::Frame{0,0,{0,-1,-1},{0,-1,-1}};
    const auto c = poll_ok ? this->CpuMsrFrame : cpu_msr::Frame{};
    const bool ordered = poll_ok && this->SmartPoll.ordered(0,now) &&
        this->SmartPoll.worker <= r.begin && r.end <= this->SmartPoll.ec_done &&
        r.begin != 0 && r.begin <= r.end && !this->isPowerSuspendState && !this->restorePending;
    const bool tempAligned = t.begin == r.begin && t.end == r.end && t.begin != 0;
    char line[512];
    sprintf_s(line,sizeof(line),
        "EcPair full %llu,%d,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%d,%d,%d,%d,%d,%u,%d,%u,%d,%u,%d,%d,%u,%d,%d,%d,%llu,%d,%d,%d,%d,%d",
        static_cast<unsigned long long>(this->JointPollSeq),poll_ok?1:0,
        static_cast<unsigned long long>(this->SmartPoll.dispatch),
        static_cast<unsigned long long>(r.begin),static_cast<unsigned long long>(r.end),
        static_cast<unsigned long long>(this->SmartPoll.handler),static_cast<unsigned long long>(now),
        static_cast<unsigned long long>(this->CpuEpoch),static_cast<unsigned long long>(this->CpuPollEpoch),
        ordered?1:0,mode,level,ack?1:0,ec_max,
        t.a,tempAligned?t.ready_a:-1,t.b,tempAligned?t.ready_b:-1,
        r.a.rpm,r.a.low_ready,r.a.high_ready,r.b.rpm,r.b.low_ready,r.b.high_ready,
        c.valid?1:0,static_cast<unsigned long long>(c.time_ms),c.package,c.hottest,
        command_ok?1:0,static_cast<unsigned char>(this->State.FanCtrl),this->FanCommandPending?1:0);
    this->WriteJointPoll(line);
}

void FANCONTROL::ObserveEcTachQuality(bool poll_ok) {
    // Publication follows every joined poll; only diagnostics are throttled.
    const bool report = this->EcTachReport;
    this->EcTachReport = false;
    const auto now = GetTickCount64();
    const auto& f = this->EcTachFrame;
    const bool epoch = this->CpuPollEpoch == this->CpuEpoch &&
        !this->isPowerSuspendState && !this->restorePending;
    const bool ordered = this->SmartPoll.ordered(0, now) &&
        this->SmartPoll.worker <= f.begin && f.end <= this->SmartPoll.ec_done;
    const auto q = ec_tach::assess(f, now, epoch, poll_ok && ordered, 2000);
    SharedState_PublishQualifiedTach(tach_display::update_observed(SharedState_ReadQualifiedTach(),q,f));
    if (!report) return;
    char msg[160];
    // EcPair prefix keeps this in the existing diagnostic archive allowlist.
    sprintf_s(msg, sizeof(msg),
        "EcPair tach tick=%llu pair=%llu rpm=%d delta=%d source=%c quality=%s age=%llu epoch=%d",
        static_cast<unsigned long long>(now), static_cast<unsigned long long>(f.end),
        q.value, q.delta, q.source, ec_tach::name(q.quality),
        static_cast<unsigned long long>(f.begin && now >= f.begin ? now-f.begin : 0), epoch ? 1 : 0);
    this->Trace(msg);
}

void FANCONTROL::ObserveEcTempGate(bool poll_ok) {
    if (!this->EcTempReport) return;
    this->EcTempReport = false;
    const auto now = GetTickCount64();
    const auto& f = this->EcTempFrame;
    const bool epoch = this->CpuPollEpoch == this->CpuEpoch &&
        !this->isPowerSuspendState && !this->restorePending;
    const bool ordered = this->SmartPoll.ordered(0, now) &&
        this->SmartPoll.worker <= f.begin && f.end <= this->SmartPoll.ec_done;
    // Provisional diagnostic budget, measured from the oldest possible
    // acquisition, not from logging time. No control authority.
    const auto q = ec_temp::assess(f, now, epoch, poll_ok && ordered, 2000);
    char msg[160];
    sprintf_s(msg, sizeof(msg),
        "EcTempShadow gate tick=%llu pair=%llu value=%d delta=%d age=%llu fresh=%d decrease=%d epoch=%d",
        static_cast<unsigned long long>(now), static_cast<unsigned long long>(f.end),
        q.value, q.delta, static_cast<unsigned long long>(f.begin && now >= f.begin ? now-f.begin : 0),
        q.fresh ? 1 : 0, q.allow_decrease ? 1 : 0, epoch ? 1 : 0);
    this->Trace(msg);
}

bool FANCONTROL::ReadEcStatus(FCSTATE* pfcstate) {
	this->EcSlots = ec_temp::SlotPair{};
	this->EcTachFrame = ec_tach::Frame{};
	this->EcTachReport = this->SingleFan && !this->UseTWR && this->EcTelemetryWaitMs >= 0;
	this->EcTempFrame = ec_temp::Frame{};
	this->EcTempReport = this->SingleFan && !this->UseTWR && this->EcTelemetryWaitMs >= 0 &&
	    (!this->ShowBiasedTemps || this->SensorOffset[0].offs == 0);
	FCSTATE sample1, sample2;
	const int numTries = 10;
	const int sleepTicks = 200;

	if (pfcstate == NULL) {
		this->Trace("ReadEcStatus: pfcstate is null");
		return false;
	}

	const auto start = GetTickCount64();
	if (!this->LockECAccess()) return false;
	const auto locked = GetTickCount64();
	const bool audit = this->SingleFan && !this->UseTWR && this->EcTelemetryWaitMs >= 0;

	// reading from the EC seems to yield erratic results at times (probably
	// due to collision with other drivers reading from the port).  So try
	// up to ten times to read two samples which look ok and have matching
	// values, using the above match function

	for (int i = 0; i < numTries; i++) {
		// Bound deliberate waits to the first pair; retries observe only.
		this->EcAuditWaitMs = audit ? (i == 0 ? this->EcTelemetryWaitMs : 0) : -1;
		for (auto& v : this->EcReadReady) v = -1;
        for (auto& v : this->EcExtraReady) v = -1;
		const bool okSample1 = this->ReadEcRaw(&sample1);
		const int r1[3] = {this->EcReadReady[0],this->EcReadReady[1],this->EcReadReady[2]};
        int extra1[12]; memcpy(extra1,this->EcExtraReady,sizeof(extra1));
        for (auto& v : this->EcExtraReady) v = -1;
		for (auto& v : this->EcReadReady) v = -1;
		const bool okSample2 = this->ReadEcRaw(&sample2);
		const int r2[3] = {this->EcReadReady[0],this->EcReadReady[1],this->EcReadReady[2]};

		if (okSample1 && okSample2 && this->SampleMatch(&sample1, &sample2)) {
			memcpy(pfcstate, &sample2, sizeof(*pfcstate));
			this->EcAuditWaitMs = -1;
			this->FreeECAccess();
			if (audit) {
				const auto now = GetTickCount64();
                this->EcSlots.begin=start; this->EcSlots.end=now;
                for(unsigned k=0;k<12;++k) this->EcSlots.slots[k]={
                    static_cast<unsigned char>(sample1.Sensors[k]),static_cast<unsigned char>(sample2.Sensors[k]),
                    k?extra1[k]:r1[2],k?this->EcExtraReady[k]:r2[2]};
				// Keep both observed words, without claiming either is the
				// true RPM. Log bounded samples of missing readiness and
				// immediate suspect values, without extra EC transactions.
				const unsigned lo1 = static_cast<unsigned char>(sample1.Fan1SpeedLo);
				const unsigned hi1 = static_cast<unsigned char>(sample1.Fan1SpeedHi);
				const unsigned lo2 = static_cast<unsigned char>(sample2.Fan1SpeedLo);
				const unsigned hi2 = static_cast<unsigned char>(sample2.Fan1SpeedHi);
				const unsigned t1 = static_cast<unsigned char>(sample1.Sensors[0]);
				const unsigned t2 = static_cast<unsigned char>(sample2.Sensors[0]);
				const bool suspect = (hi1<<8|lo1)>0x1fff || (hi2<<8|lo2)>0x1fff ||
				    t1==hi1 || t2==hi2;
				this->EcTachFrame = {start, now, {hi1<<8|lo1,r1[0],r1[1]}, {hi2<<8|lo2,r2[0],r2[1]}};
				// Keep the existing bounded audit cadence and raw pair correlation.
				this->EcTachReport = suspect || !this->LastEcAuditLog || now-this->LastEcAuditLog >= 10000;
				const bool rawTemp = this->EcTempReport;
				if (rawTemp) this->EcTempFrame = {start, now, t1, t2, r1[2], r2[2]};
				this->EcTempReport = rawTemp && (suspect || !this->LastEcAuditLog || now-this->LastEcAuditLog >= 10000);
				if (suspect || !this->LastEcAuditLog || now-this->LastEcAuditLog >= 10000) {
					char msg[160];
					sprintf_s(msg,sizeof(msg),
					    "EcPair tick=%llu a=%02x%02x/%u obf=%d,%d,%d b=%02x%02x/%u obf=%d,%d,%d tries=%d lock=%llu ms=%llu",
					    static_cast<unsigned long long>(now),
					    hi1,lo1,t1,r1[0],r1[1],r1[2],hi2,lo2,t2,r2[0],r2[1],r2[2],i+1,
					    static_cast<unsigned long long>(locked-start),static_cast<unsigned long long>(now-start));
					this->Trace(msg);
					// Shadow only: preserve the existing control sample. Never
					// interpret offset-adjusted bytes as raw EC temperatures.
					if (!this->ShowBiasedTemps || this->SensorOffset[0].offs == 0) {
						const bool a = r1[2] == 1 && t1 > 0 && t1 < 128;
						const bool b = r2[2] == 1 && t2 > 0 && t2 < 128;
						// Keep a hotter valid observation rather than masking it.
						const bool useA = a && (!b || t1 > t2);
						const int value = useA ? static_cast<int>(t1) :
						    b ? static_cast<int>(t2) : -1;
						sprintf_s(msg, sizeof(msg),
						    "EcTempShadow tick=%llu value=%d source=%s quality=%s",
						    static_cast<unsigned long long>(now), value,
						    useA ? "A" : b ? "B" : "none",
						    a && b ? "dual" : a || b ? "single" : "unknown");
						this->Trace(msg);
					}
					this->LastEcAuditLog = now;
				}
			}
			return TRUE;
		}

		if (i + 1 < numTries) ::Sleep(sleepTicks);
	}

	this->EcAuditWaitMs = -1;
	this->FreeECAccess();

	this->Trace("failed to read reliable status values from EC");

	return false;
}

//-------------------------------------------------------------------------
//  read fan and temperatures from embedded controller
//-------------------------------------------------------------------------
bool FANCONTROL::ReadEcRaw(FCSTATE* pfcstate) {

	// At any point in time, a failure in "ReadByteFromEC" or "WriteByteToEC"
	// is a reason to abort the entire process and return "false" to indicate failure.
	// This process will be retried by the caller of this routine.

	pfcstate->FanCtrl = -1;

	//
	// Fan 1 first
	//

	// Select 
	if (!SelectFan(TP_ECVALUE_SELFAN1)) {
		this->Trace("failed to select Fan 1 in EC");
		return false;
	}

	// Status Register
	if (!ReadByteFromEC(TP_ECOFFSET_FAN, &pfcstate->FanCtrl)) {
		this->Trace("failed to read status register from EC");
		return false;
	}

	// Lo
	if (!ReadByteFromEC(TP_ECOFFSET_FANSPEED, &pfcstate->Fan1SpeedLo)) {
		this->Trace("failed to read FanSpeedLowByte 1 from EC");
		return false;
	}

	// Hi
	if (!ReadByteFromEC(TP_ECOFFSET_FANSPEED + 1, &pfcstate->Fan1SpeedHi)) {
		this->Trace("failed to read FanSpeedHighByte 1 from EC");
		return false;
	}

	if (!SingleFan) {
		//
		// Fan 2 last
		//
		if (!SelectFan(TP_ECVALUE_SELFAN2)) {
			this->Trace("failed to select Fan 2 in EC");
			return false;
		}

		if (!ReadByteFromEC(TP_ECOFFSET_FAN, &pfcstate->Fan2Ctrl)) {
			this->Trace("failed to read status register for Fan 2");
			return false;
		}

		// Lo
		if (!ReadByteFromEC(TP_ECOFFSET_FANSPEED, &pfcstate->Fan2SpeedLo)) {
			this->Trace("failed to read FanSpeedLowByte 2 from EC");
			return false;
		}

		// Hi
		if (!ReadByteFromEC(TP_ECOFFSET_FANSPEED + 1, &pfcstate->Fan2SpeedHi)) {
			this->Trace("failed to read FanSpeedHighByte 2 from EC");
			return false;
		}
	}
	else {
		pfcstate->Fan2Ctrl = pfcstate->FanCtrl;
		pfcstate->Fan2SpeedLo = pfcstate->Fan1SpeedLo;
		pfcstate->Fan2SpeedHi = pfcstate->Fan1SpeedHi;
	}

	// Get Sensors finally

	int i, idxtemp, ok = TRUE;

	memset(pfcstate->Sensors, 0, sizeof(pfcstate->Sensors));

	if (!this->UseTWR) {

		idxtemp = 0;

		for (i = 0; i < 8; i++) {    // temp sensors 0x78 - 0x7f
			pfcstate->SensorAddr[idxtemp] = TP_ECOFFSET_TEMP0 + i;

			pfcstate->SensorName[idxtemp] = this->gSensorNames[idxtemp];

			if (ReadByteFromEC(TP_ECOFFSET_TEMP0 + i, &pfcstate->Sensors[idxtemp])) {
				if (this->ShowBiasedTemps)
					pfcstate->Sensors[idxtemp] = pfcstate->Sensors[idxtemp] - this->SensorOffset[idxtemp].offs;
			}
			else {
				this->Trace("failed to read a TEMP0 byte from EC");
				return false;
			}

			idxtemp++;
		}

        // Upstream 2a74ca2: from revision 3 these are not temperatures.
        // A compatibility read without OBF cannot establish the revision.
        if (!NoExtSensor && EcRevision == -1) {
            char rev;
            EcRevision = ReadByteFromEC(TP_ECOFFSET_FUNCREV, &rev, true) ?
                static_cast<unsigned char>(rev) : -2;
            char message[128];
            sprintf_s(message,sizeof(message),"EC functional revision %d (-2 unknown); extended sensors %s",
                EcRevision,ExtendedSensorsEnabled()?"enabled":"disabled");
            Trace(message);
        }
        for (i = 0; i < 4; i++) {    // temp sensors 0xC0 - 0xC3
			pfcstate->SensorAddr[idxtemp] = TP_ECOFFSET_TEMP1 + i;

			pfcstate->SensorName[idxtemp] = "n/a";

			if (ExtendedSensorsEnabled()) {
				pfcstate->SensorName[idxtemp] = this->gSensorNames[idxtemp];

				if (ReadByteFromEC(TP_ECOFFSET_TEMP1 + i, &pfcstate->Sensors[idxtemp])) {
					if (this->ShowBiasedTemps)
						pfcstate->Sensors[idxtemp] = pfcstate->Sensors[idxtemp] - this->SensorOffset[idxtemp].offs;
				}
				else {
					this->Trace("failed to read a TEMP1 byte from EC");
					return false;
				}
			}

			idxtemp++;
		}
	}
	else {
		if (!PortAccess_AllowsPort(0x1610)) {
			this->Trace("UseTWR needs 0x1600-0x161f: keep LpcThinkpadEC.bin next to the program, use TVicPort or disable UseTWR");
			return false;
		}

		char data = -1;
		char dataOut[16] = { };
		int iOK = false;
		int iTimeout = 100;
		int iTimeoutBuf = 1000;
		int iTime = 0;
		int iTick = 10;
		int iNumTry = 0;

	retry:
		iNumTry++;

		if (iNumTry >= 3) {
			this->Trace("failed to read temps , EC is not ready for TWR");
			return false;
		}

		for (iTime = 0; iTime < iTimeoutBuf; iTime += iTick) {    // wait for ec ready
			data = (char)PortAccess_ReadByte(0x1604) & 0xff;                // or timeout iTimeoutBuf = 1000
			if (!data)                                            // ec is ready: ctrlprt = 0
				break;
			if (data & 0x50)                                    // some unrequested outputis waiting
				PortAccess_ReadByte(0x161f);                                // clear data output
			::Sleep(iTick);
		}

		PortAccess_WriteByte(0x1610, 0x20);                            // tell them we want to read
		data = (char)PortAccess_ReadByte(0x1604) & 0xff;
		if (!(data & 0x20))                                    // ec is not ready
			goto retry;

		for (int i = 1; i < 15; i++) {
			PortAccess_WriteByte(0x1610 + i, 0x00);
		}

		PortAccess_WriteByte(0x161f, 0x00);

		for (iTime = 0; iTime < iTimeoutBuf; iTime++) {            // wait for full buffers to clear
			data = (char)PortAccess_ReadByte(0x1604) & 0xff;                // or timeout iTimeoutBuf = 1000
			if (data == 0x50)
				break;
		}

		if (data != 0x50)
			goto retry;

		for (int i = 0; i < 16; i++) {
			dataOut[i] = (char)PortAccess_ReadByte(0x1610 + i) & 0xff;
		}

		pfcstate->SensorAddr[0] = 0x78;
		pfcstate->SensorName[0] = this->gSensorNames[0];
		pfcstate->Sensors[0] = dataOut[0];

		pfcstate->SensorAddr[1] = 0x79;
		pfcstate->SensorName[1] = this->gSensorNames[1];
		pfcstate->Sensors[1] = dataOut[1];

		pfcstate->SensorAddr[2] = 0x7a;
		pfcstate->SensorName[2] = this->gSensorNames[2];
		pfcstate->Sensors[2] = dataOut[2];

		pfcstate->SensorAddr[3] = 0x7b;
		pfcstate->SensorName[3] = this->gSensorNames[3];
		pfcstate->Sensors[3] = dataOut[3];

		pfcstate->SensorAddr[4] = 0x7c;
		pfcstate->SensorName[4] = this->gSensorNames[4];
		pfcstate->Sensors[4] = dataOut[4];

		pfcstate->SensorAddr[5] = 0x7d;
		pfcstate->SensorName[5] = this->gSensorNames[5];
		pfcstate->Sensors[5] = dataOut[6];

		pfcstate->SensorAddr[6] = 0x7e;
		pfcstate->SensorName[6] = this->gSensorNames[6];
		pfcstate->Sensors[6] = dataOut[8];

		pfcstate->SensorAddr[7] = 0x7f;
		pfcstate->SensorName[7] = this->gSensorNames[7];
		pfcstate->Sensors[7] = dataOut[9];

		pfcstate->SensorAddr[8] = 0xc0;
		pfcstate->SensorName[8] = this->gSensorNames[8];
		pfcstate->Sensors[8] = dataOut[10];

		pfcstate->SensorAddr[9] = 0xc1;
		pfcstate->SensorName[9] = this->gSensorNames[9];
		pfcstate->Sensors[9] = dataOut[11];

		pfcstate->SensorAddr[10] = 0xc2;
		pfcstate->SensorName[10] = this->gSensorNames[10];
		pfcstate->Sensors[10] = dataOut[12];

		pfcstate->SensorAddr[11] = 0xc3;
		pfcstate->SensorName[11] = this->gSensorNames[11];
		pfcstate->Sensors[11] = dataOut[13];
	}

	return ok;
}
