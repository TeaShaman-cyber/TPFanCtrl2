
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
#include "tools.h"
#include "fancontrol.h"
#include "sharedstate.h"
#include <cerrno>
#include <climits>
#include <cstdlib>


//-------------------------------------------------------------------------
//  read config file
//-------------------------------------------------------------------------
// Parse only a complete decimal token and an optional legacy // comment.
// Keep invalid values separate from zero, which explicitly enables EC audit.
static bool ParseBoundedConfigInt(const char* value, int minimum, int maximum, int& result) {
	errno = 0;
	char* end = nullptr;
	const long parsed = std::strtol(value, &end, 10);
	if (end == value || errno == ERANGE || parsed < minimum || parsed > maximum)
		return false;
	end += strspn(end, " \t\r\n");
	if (*end != 0 && strncmp(end, "//", 2) != 0)
		return false;
	result = static_cast<int>(parsed);
	return true;
}

int
FANCONTROL::ReadConfig(const char* configfile)
{
	char buf[1024];

	int i, ok = false, lcnt1 = 0, lcnt2 = 0;
	bool invalidBounds = false;

	int ProcessPriority = 2;

	strncpy_s(this->MenuLabelSM1, sizeof(this->MenuLabelSM1), "Smart Level 1", 14);
	strncpy_s(this->MenuLabelSM2, sizeof(this->MenuLabelSM2), "Smart Level 2", 14);

	setzero(SensorOffset, sizeof(SensorOffset));
	setzero(FSensorOffset, sizeof(FSensorOffset));

	this->State.Fan1SpeedHi = 0x00;
	this->State.Fan1SpeedLo = 0x00;
	this->State.Fan2SpeedHi = 0x00;
	this->State.Fan2SpeedLo = 0x00;

	this->fan1speed = 0;
	this->fan2speed = 0;

	this->IndSmartLevel = 0;
	this->SmartShadow = smart_policy::Shadow{};
	this->SmartLive = smart_policy::Live{};
	this->SmartMsrShadow = false;
	bool msrShadowSeen = false;
	this->NvmeMonitorEnabled = false;
	bool nvmeSeen = false;
	this->R17FloorEnabled=false;
	bool r17Seen=false;

	this->LidSmartLevel = 0;

	this->ErraticSensorGuard = 1;
	setzero(SensorPrev, sizeof(SensorPrev));
	setzero(SensorJumpLo, sizeof(SensorJumpLo));
	setzero(SensorJumpHi, sizeof(SensorJumpHi));
	setzero(SensorFlaps, sizeof(SensorFlaps));
	setzero(SensorErratic, sizeof(SensorErratic));

	//
	// read from file
	//
	FILE* f;
	errno_t errf = fopen_s(&f, configfile, "rb");
	if (!errf) {
		for (;;) {
			// Read a whole physical line, even on invalid input. Never parse
			// a continuation or a NUL-truncated opt-in as a separate setting.
			setzero(buf, sizeof(buf));
			size_t length = 0;
			bool invalidLine = false;
			int ch;
			while ((ch = fgetc(f)) != EOF && ch != '\n') {
				// Match Windows text-mode CRLF normalization without
				// treating a physical DOS EOF byte as the end of input.
				if (ch == '\r') {
					const int next = fgetc(f);
					if (next == '\n') { ch = next; break; }
					if (next != EOF && ungetc(next, f) == EOF)
						invalidLine = true;
				}
				if (ch == 0 || ch == 0x1a || length == sizeof(buf) - 1) {
					invalidLine = true;
					continue;
				}
				if (!invalidLine) buf[length++] = static_cast<char>(ch);
			}
			if (ch == EOF && length == 0 && !invalidLine) break;
			if (invalidLine) {
				invalidBounds = true;
				continue;
			}
			if (ch == '\n' && length < sizeof(buf) - 1)
				buf[length++] = '\n';
			buf[length] = 0;

			if (buf[0] == '/' || buf[0] == '#' || buf[0] == ';')
				continue;

			if (_strnicmp(buf, "R17FloorMonitor=", 16) == 0) {
				const char* value=buf+16;
				this->R17FloorEnabled=!r17Seen && value[0]=='1' && value[1+strspn(value+1," \t\r\n")]==0;
				r17Seen=true;
				continue;
			}

			if (_strnicmp(buf, "NvmeMonitor=", 12) == 0) {
				const char* value = buf + 12;
				this->NvmeMonitorEnabled = !nvmeSeen && value[0] == '1' &&
					value[1 + strspn(value + 1, " \t\r\n")] == 0;
				nvmeSeen = true;
				continue;
			}

			if (_strnicmp(buf, "SmartMsrShadow=", 15) == 0) {
				const char* value = buf + 15;
				this->SmartMsrShadow = !msrShadowSeen && value[0] == '1' &&
					value[1 + strspn(value + 1, " \t\r\n")] == 0;
				msrShadowSeen = true;
				continue;
			}

			if (_strnicmp(buf, "SmartLive=", 10) == 0) {
				if (!this->SmartLive.configure(buf + 10))
					this->Trace("SmartLive: invalid or duplicate configuration, disabled");
				continue;
			}

			if (_strnicmp(buf, "SmartShadow=", 12) == 0) {
				if (!this->SmartShadow.configure(buf + 12))
					this->Trace("SmartShadow: invalid or duplicate configuration, disabled");
				continue;
			}

			if (_strnicmp(buf, "UseTWR=", 7) == 0) {
				this->UseTWR = atoi(buf + 7);
				continue;
			}

			if (_strnicmp(buf, "Active=", 7) == 0) {
				this->ActiveMode = atoi(buf + 7);
				continue;
			}

			if (_strnicmp(buf, "ManFanSpeed=", 12) == 0) {
				this->ManFanSpeed = atoi(buf + 12);
				continue;
			}

			if (_strnicmp(buf, "ProcessPriority=", 16) == 0) {
				ProcessPriority = atoi(buf + 16);
				continue;
			}

			if (_strnicmp(buf, "cycle=", 6) == 0) {
				if (!ParseBoundedConfigInt(buf + 6, 1, INT_MAX / 1000, this->Cycle)) {
					this->Cycle = 5;
					invalidBounds = true;
				}
				continue;
			}

			if (_strnicmp(buf, "IconCycle=", 10) == 0) {
				if (!ParseBoundedConfigInt(buf + 10, 1, 59, this->IconCycle)) {
					this->IconCycle = 1;
					invalidBounds = true;
				}
				continue;
			}

			if (_strnicmp(buf, "ReIcCycle=", 10) == 0) {
				if (!ParseBoundedConfigInt(buf + 10, 0, INT_MAX / 1000, this->ReIcCycle)) {
					this->ReIcCycle = 0;
					invalidBounds = true;
				}
				continue;
			}

			if (_strnicmp(buf, "IconFontSize=", 13) == 0) {
				this->iFontIconB = atoi(buf + 13);
				continue;
			}

			if (_strnicmp(buf, "MenuLabelSM1=", 13) == 0) {
				char* p = buf + 13, * p2 = this->MenuLabelSM1;
				const char* end = this->MenuLabelSM1 + sizeof(this->MenuLabelSM1) - 1;
				while (*p != '/' && *p != '\0') {	// copy until '/' excluding tab, carr ret, new line
					if (*p != '\t' && *p != '\r' && *p != '\n' && p2 < end)
						*p2++ = *p;
					p++;
				}
				*p2 = '\0';
				continue;
			}

			if (_strnicmp(buf, "MenuLabelSM2=", 13) == 0) {
				char* p = buf + 13, * p2 = this->MenuLabelSM2;
				const char* end = this->MenuLabelSM2 + sizeof(this->MenuLabelSM2) - 1;
				while (*p != '/' && *p != '\0') {	// copy until '/' excluding tab, carr ret, new line
					if (*p != '\t' && *p != '\r' && *p != '\n' && p2 < end)
						*p2++ = *p;
					p++;
				}
				*p2 = '\0';
				continue;
			}

			if (_strnicmp(buf, "FanSpeedLowByte=", 16) == 0) {
				this->FanSpeedLowByte = atoi(buf + 16);
				continue;
			}

			if (_strnicmp(buf, "NoExtSensor=", 12) == 0) {
				this->NoExtSensor = atoi(buf + 12);
				continue;
			}

			if (_strnicmp(buf, "SlimDialog=", 11) == 0) {
				this->SlimDialog = atoi(buf + 11);
				if (this->SlimDialog != 0)
					this->SlimDialog = 1;
				continue;
			}

			if (_strnicmp(buf, "level=", 6) == 0) {
				if (lcnt1 >= static_cast<int>(ARRAYMAX(this->SmartLevels)) - 1) {
					invalidBounds = true;
					continue;
				}
				sscanf_s(buf + 6, "%d %d %d %d", &this->SmartLevels[lcnt1].temp, &this->SmartLevels[lcnt1].fan, &this->SmartLevels[lcnt1].hystUp, &this->SmartLevels[lcnt1].hystDown);
				sscanf_s(buf + 6, "%d %d %d %d", &this->SmartLevels1[lcnt1].temp1, &this->SmartLevels1[lcnt1].fan1, &this->SmartLevels1[lcnt1].hystUp1, &this->SmartLevels1[lcnt1].hystDown1);
				lcnt1++;
				continue;
			}

			if (_strnicmp(buf, "level2=", 7) == 0) {
				if (lcnt2 >= static_cast<int>(ARRAYMAX(this->SmartLevels2)) - 1) {
					invalidBounds = true;
					continue;
				}
				sscanf_s(buf + 7, "%d %d %d %d", &this->SmartLevels2[lcnt2].temp2, &this->SmartLevels2[lcnt2].fan2, &this->SmartLevels2[lcnt2].hystUp2, &this->SmartLevels2[lcnt2].hystDown2);
				lcnt2++;
				continue;
			}

			if (_strnicmp(buf, "fanbeep=", 8) == 0) {
				sscanf_s(buf + 8, "%d %d", &this->FanBeepFreq, &this->FanBeepDura);
				continue;
			}

			if (_strnicmp(buf, "iconlevels=", 11) == 0) {
				sscanf_s(buf + 11, "%d %d %d", &this->IconLevels[0], &this->IconLevels[1], &this->IconLevels[2]);
				continue;
			}

			if (_strnicmp(buf, "NoWaitMessage=", 14) == 0) {
				this->NoWaitMessage = atoi(buf + 14);
				continue;
			}

			if (_strnicmp(buf, "StartMinimized=", 15) == 0) {
				this->StartMinimized = atoi(buf + 15);
				continue;
			}

			if (_strnicmp(buf, "NoBallons=", 10) == 0) {
				this->NoBallons = atoi(buf + 10);
				continue;
			}

			if (ParseLegacyHotkey(buf))
				continue;

			if (_strnicmp(buf, "IconColorFan=", 13) == 0) {
				this->IconColorFan = atoi(buf + 13);
				continue;
			}

			if (_strnicmp(buf, "Lev64Norm=", 10) == 0) {
				this->Lev64Norm = atoi(buf + 10);
				continue;
			}

			if (_strnicmp(buf, "BluetoothEDR=", 13) == 0) {
				this->BluetoothEDR = atoi(buf + 13);
				continue;
			}

			if (_strnicmp(buf, "ManModeExit=", 12) == 0) {
				this->ManModeExit = atoi(buf + 12);
				continue;
			}

			if (_strnicmp(buf, "ShowBiasedTemps=", 16) == 0) {
				this->ShowBiasedTemps = atoi(buf + 16);
				continue;
			}

			if (_strnicmp(buf, "MaxReadErrors=", 14) == 0) {
				this->MaxReadErrors = atoi(buf + 14);
				continue;
			}

			if (_strnicmp(buf, "SecWinUptime=", 13) == 0) {
				this->SecWinUptime = atoi(buf + 13);
				continue;
			}

			if (_strnicmp(buf, "SecStartDelay=", 14) == 0) {
				this->SecStartDelay = atoi(buf + 14);
				continue;
			}

			if (_strnicmp(buf, "StrictEcReadObf=", 16) == 0) {
				int n = 0;
				this->StrictEcReadObf = ParseBoundedConfigInt(buf+16, 0, 1, n) && n == 1;
				continue;
			}

			if (_strnicmp(buf, "EcTelemetryWaitMs=", 18) == 0) {
				int n = -1;
				this->EcTelemetryWaitMs = ParseBoundedConfigInt(buf+18, -1, 30, n) ? n : -1;
				continue;
			}

			if (_strnicmp(buf, "SingleFan=", 10) == 0) {
				this->SingleFan = atoi(buf + 10);
				continue;
			}

			// 0 -> Do not monitor lid state
			// 1 -> Switch to BIOS mode with lid closed (default)
			// 2 -> Continue auto mode with lid closed
			// 3 -> Switch to manual mode and turn fans off
			// 4 -> Switch to manual mode and turn fans off on any power suspend event, regardless of lid is open/close
			if (_strnicmp(buf, "PowerSuspendMode=", 17) == 0) {
				this->PowerSuspendMode = atoi(buf + 17);
				continue;
			}

			// Respect use of old parameter name for backward compatibility
			if (_strnicmp(buf, "LidClosedMode=", 14) == 0) {
				this->PowerSuspendMode = atoi(buf + 14);
				continue;
			}

			// 0 -> Do not monitor Modern S0 state
			// 1 -> Switch to BIOS mode on entering Modern S0 state (default)
			// 2 -> Continue auto mode when entering Modern S0 state
			// 3 -> Switch to manual mode and turn fans off when entering Modern S0 state
			if (_strnicmp(buf, "ModernS0Mode=", 13) == 0) {
				this->ModernS0Mode = atoi(buf + 13);
				continue;
			}

			// 1 or 2 -> run that smart profile while the lid is closed (docked use)
			if (_strnicmp(buf, "LidSmartLevel=", 14) == 0) {
				this->LidSmartLevel = atoi(buf + 14);
				continue;
			}

			// quarantine sensors whose readings swing back and forth between cycles
			if (_strnicmp(buf, "ErraticSensorGuard=", 19) == 0) {
				this->ErraticSensorGuard = atoi(buf + 19);
				continue;
			}

			if (_strnicmp(buf, "StayOnTop=", 10) == 0) {
				this->StayOnTop = atoi(buf + 10);
				continue;
			}

			if (_strnicmp(buf, "ShowAll=", 8) == 0) {
				this->ShowAll = atoi(buf + 8);
				continue;
			}

			if (_strnicmp(buf, "ShowTempIcon=", 13) == 0) {
				this->ShowTempIcon = atoi(buf + 13);
				continue;
			}

			if (_strnicmp(buf, "Log2File=", 9) == 0) {
				this->Log2File = atoi(buf + 9);
				continue;
			}

			if (_strnicmp(buf, "Log2csv=", 8) == 0) {
				this->Log2csv = atoi(buf + 8);
				continue;
			}

			if (ParseIndexedSensorConfig(buf))
				continue;

			if (_strnicmp(buf, "IgnoreSensors=", 14) == 0) {
				char filtered[sizeof(this->IgnoreSensors)]{};
				size_t count = 0;
				bool overflow = false;
				for (const char* p = buf + 14; *p; ++p) {
					if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
						continue;
					if (count == sizeof(filtered) - 1) {
						invalidBounds = overflow = true;
						break;
					}
					filtered[count++] = *p;
				}
				if (!overflow)
					strcpy_s(this->IgnoreSensors, sizeof(this->IgnoreSensors), filtered);
				continue;
			}
		}

		if (ferror(f)) invalidBounds = true;
		fclose(f);

		if (invalidBounds) {
			this->InitSmartLevels();
			lcnt1 = lcnt2 = 0;
			if (this->ActiveMode != 0) this->ActiveMode = 1;
			this->LidSmartLevel = 0;
			this->SmartLive = smart_policy::Live{};
			this->SmartShadow = smart_policy::Shadow{};
			this->R17FloorEnabled = false;
			this->SmartMsrShadow = false;
			this->NvmeMonitorEnabled = false;
			this->EcTelemetryWaitMs = -1;
			this->Trace("Invalid configuration bounds or file read; default levels, BIOS startup when active");
		}

		if (this->StayOnTop)
			this->hwndDialog = ::CreateDialogParam(hinstapp,
				MAKEINTRESOURCE(9000),
				HWND_DESKTOP,
				(DLGPROC)BaseDlgProc,
				(LPARAM)this);

		else
			this->hwndDialog = ::CreateDialogParam(hinstapp,
				MAKEINTRESOURCE(9002),
				HWND_DESKTOP,
				(DLGPROC)BaseDlgProc,
				(LPARAM)this);

		// end marker for smart levels array
		if (lcnt1) {
			this->SmartLevels[lcnt1].temp = -1;
			this->SmartLevels1[lcnt1].temp1 = -1;
			this->SmartLevels[lcnt1].fan = 0x80;
			this->SmartLevels1[lcnt1].fan1 = 0x80;
		}

		if (lcnt2) {
			this->SmartLevels2[lcnt2].temp2 = -1;
			this->SmartLevels2[lcnt2].fan2 = 0x80;
		}

		ok = !invalidBounds;

		extern bool g_clientMode;

		// ActiveMode stays as configured: it is what enables the mode controls,
		// and a client is kept off the hardware by having no backend open
		if (g_clientMode)
			this->Trace("Another instance owns the fan, running as a client of it");

		this->Trace("Current Config:");
		if (SingleFan)
			this->Trace(FANCONTROLVERSIONS);
		else
			this->Trace(FANCONTROLVERSIOND);
	}
	else {
		this->Trace("TPFanControl.ini missing, default values:");
	}

	this->hLockS = CreateMutex(NULL, FALSE, "TPFanControlMutex01");

	if (this->hLockS == NULL) Runs_as_service = true;
	if (WAIT_OBJECT_0 != WaitForSingleObject(this->hLockS, 0))
		Runs_as_service = true;

	//Offset Fahrenheit to Celsius
	if (this->SmartLevels[0].temp >= 80) Fahrenheit = true;

	// Set ProcessPriority
	bool _SPC;
	switch (ProcessPriority) {
	case 5: _SPC = SetPriorityClass(GetCurrentProcess(), REALTIME_PRIORITY_CLASS); break;
	case 4: _SPC = SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS); break;
	case 3: _SPC = SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS); break;
		//  case 2: _SPC = SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS); break;
	case 1: _SPC = SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS); break;
	case 0: _SPC = SetPriorityClass(GetCurrentProcess(), IDLE_PRIORITY_CLASS); break;
	default: break; // _SPC = SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS); 
	}

	//
	// display config
	//
	sprintf_s(buf, sizeof(buf), "  SingleFan= %d, PowerSuspendMode= %d, ModernS0Mode= %d, LidSmartLevel= %d, ErraticSensorGuard= %d", this->SingleFan, this->PowerSuspendMode, this->ModernS0Mode, this->LidSmartLevel, this->ErraticSensorGuard);
	this->Trace(buf);

	if (this->IconCycle <= 0 || this->IconCycle >= 60) this->IconCycle = 1;
	sprintf_s(buf, sizeof(buf), "  Active= %d, Cycle= %d, FanBeep= %d %d, MaxReadErrors= %d",
		this->ActiveMode, this->Cycle,
		this->FanBeepFreq, this->FanBeepDura, this->MaxReadErrors);
	this->Trace(buf);

	sprintf_s(buf, sizeof(buf), "  IconLevels= %d %d %d, NoExtSensor= %d, Lev64Norm= %d",
		this->IconLevels[0], this->IconLevels[1], this->IconLevels[2],
		this->NoExtSensor, this->Lev64Norm);
	this->Trace(buf);

	sprintf_s(buf, sizeof(buf), "  Log2File= %d, Log2csv= %d, ShowAll= %d, IconColorFan= %d",
		this->Log2File, this->Log2csv, this->ShowAll, this->IconColorFan);
	this->Trace(buf);

	this->ShowAllToDialog(ShowAll);

	setzero(buf, sizeof(buf));

	if (Fahrenheit) {
		strcpy_s(buf, sizeof(buf), "  ");
		for (i = 0; this->SmartLevels[i].temp != -1; i++) {
			sprintf_s(buf + strlen(buf), sizeof(buf) - strlen(buf), "%s%d° F->", i > 0 ? ", " : "", this->SmartLevels[i].temp);
			if (this->SmartLevels[i].fan != 0x80)
				sprintf_s(buf + strlen(buf), sizeof(buf) - strlen(buf), "%d", this->SmartLevels[i].fan);
			else
				strcat_s(buf, sizeof(buf), "0x80");
		}
	}
	else {
		strcpy_s(buf, sizeof(buf), "  Levels= ");
		for (i = 0; this->SmartLevels[i].temp != -1; i++) {
			sprintf_s(buf + strlen(buf), sizeof(buf) - strlen(buf), "%s%d° C -> ", i > 0 ? ",  " : "", this->SmartLevels[i].temp);
			if (this->SmartLevels[i].fan != 0x80)
				sprintf_s(buf + strlen(buf), sizeof(buf) - strlen(buf), "%d", this->SmartLevels[i].fan);
			else
				strcat_s(buf, sizeof(buf), "0x80");
		}
	}
	this->Trace(buf);

	//Levels2	

	if (this->SmartLevels2[0].temp2 != 0)
	{
		if (Fahrenheit) {
			strcpy_s(buf, sizeof(buf), "  ");
			for (i = 0; this->SmartLevels2[i].temp2 != -1; i++) {
				sprintf_s(buf + strlen(buf), sizeof(buf) - strlen(buf), "%s%d° F->", i > 0 ? ", " : "", this->SmartLevels2[i].temp2);
				if (this->SmartLevels2[i].fan2 != 0x80)
					sprintf_s(buf + strlen(buf), sizeof(buf) - strlen(buf), "%d", this->SmartLevels2[i].fan2);
				else
					strcat_s(buf, sizeof(buf), "0x80");
			}
		}
		else {
			strcpy_s(buf, sizeof(buf), "  Levels2= ");
			for (i = 0; this->SmartLevels2[i].temp2 != -1; i++) {
				sprintf_s(buf + strlen(buf), sizeof(buf) - strlen(buf), "%s%d° C -> ", i > 0 ? ",  " : "", this->SmartLevels2[i].temp2);
				if (this->SmartLevels2[i].fan2 != 0x80)
					sprintf_s(buf + strlen(buf), sizeof(buf) - strlen(buf), "%d", this->SmartLevels2[i].fan2);
				else
					strcat_s(buf, sizeof(buf), "0x80");
			}
		}
		this->Trace(buf);
	}

	if (Fahrenheit) {
		sprintf_s(buf, sizeof(buf), "  SensorOffset1-12= %d %d %d %d %d %d %d %d %d %d %d %d ° F",
			this->SensorOffset[0].offs, this->SensorOffset[1].offs, this->SensorOffset[2].offs,
			this->SensorOffset[3].offs, this->SensorOffset[4].offs, this->SensorOffset[5].offs,
			this->SensorOffset[6].offs, this->SensorOffset[7].offs, this->SensorOffset[8].offs,
			this->SensorOffset[9].offs, this->SensorOffset[10].offs, this->SensorOffset[11].offs);

		for (i = 0; i < 16; i++) { SensorOffset[i].offs = SensorOffset[i].offs * 5 / 9; }
	}
	else {
		sprintf_s(buf, sizeof(buf), "  SensorOffset1-12= %d %d %d %d %d %d %d %d %d %d %d %d ° C",
			this->SensorOffset[0].offs, this->SensorOffset[1].offs, this->SensorOffset[2].offs,
			this->SensorOffset[3].offs, this->SensorOffset[4].offs, this->SensorOffset[5].offs,
			this->SensorOffset[6].offs, this->SensorOffset[7].offs, this->SensorOffset[8].offs,
			this->SensorOffset[9].offs, this->SensorOffset[10].offs, this->SensorOffset[11].offs);
	}
	this->Trace(buf);

	sprintf_s(buf, sizeof(buf), "  IgnoreSensors= %s, ProcessPriority= %d, IconCycle= %d", IgnoreSensors, ProcessPriority, IconCycle);
	this->Trace(buf);

	sprintf_s(buf, sizeof(buf), "  BluetoothEDR= %d, NoWaitMessage= %d, ShowBiasedTemps= %d", this->BluetoothEDR, NoWaitMessage, ShowBiasedTemps);
	this->Trace(buf);

	//ManModeExit Fahrenheit to Celsius and v.v.

	if (Fahrenheit && (this->ManModeExit == 80))
		this->ManModeExit = (this->ManModeExit * 9 / 5) + 32;

	if (Fahrenheit)
		this->ManModeExitInternal = (this->ManModeExit - 32) * 5 / 9;
	else
		this->ManModeExitInternal = this->ManModeExit;

	sprintf_s(buf, sizeof(buf), "  ManModeExit= %d, SecWinUptime= %d, SecStartDelay= %d", this->ManModeExit, this->SecWinUptime, this->SecStartDelay);
	this->Trace(buf);

	//Offset& Smartlevels Fahrenheit to Celsius
	if (Fahrenheit) {
		for (i = 0; this->SmartLevels[i].temp != -1; i++) { this->SmartLevels[i].temp = (this->SmartLevels[i].temp - 32) * 5 / 9; }
		for (i = 0; this->SmartLevels1[i].temp1 != -1; i++) { this->SmartLevels1[i].temp1 = (this->SmartLevels1[i].temp1 - 32) * 5 / 9; }
		if (this->SmartLevels2[0].temp2 == 0); // Indikator für 2.Profil
		else this->SmartLevels2[0].temp2 = (this->SmartLevels2[0].temp2 - 32) * 5 / 9;
		for (i = 1; this->SmartLevels2[i].temp2 != -1; i++) { this->SmartLevels2[i].temp2 = (this->SmartLevels2[i].temp2 - 32) * 5 / 9; }
		//		for (i= 0; i<15; i++) {SensorOffset[i]= SensorOffset[i] * 5/9;}
		this->IconLevels[0] = (this->IconLevels[0] - 32) * 5 / 9;
		this->IconLevels[1] = (this->IconLevels[1] - 32) * 5 / 9;
		this->IconLevels[2] = (this->IconLevels[2] - 32) * 5 / 9;
	}

	this->Trace("");

	if (this->Log2csv == 1) {
		int	delfile = system("del TPFanControl_last_csv.txt && ren TPFanControl_csv.txt TPFanControl_last_csv.txt");

		sprintf_s(buf, sizeof(buf), "time;%s;%s;%s;%s;%s;%s;%s;%s;%s;%s;%s;%s;rpm;fan;switch;",
			this->gSensorNames[0], this->gSensorNames[1], this->gSensorNames[2],
			this->gSensorNames[3], this->gSensorNames[4], this->gSensorNames[5],
			this->gSensorNames[6], this->gSensorNames[7], this->gSensorNames[8],
			this->gSensorNames[9], this->gSensorNames[10], this->gSensorNames[11]);
		this->Tracecsvod(buf);
	}

	// initial values
	this->TaskbarNew = 0;
	this->MaxTemp = 0;
	this->iMaxTemp = 0;
	this->iFarbeIconB = 10;
	this->iFontIconB = 9;
	this->lastfan1speed = 0;
	this->lastfan2speed = 0;
	this->fan1speed = 0;
	this->rampTick = 0;
	this->rampSpeed = 0;

	return ok;
}

// Legacy keys are disjoint, case-insensitive prefixes ending in '='.
// ReadConfig supplies a zero-initialized complete line buffer.
bool FANCONTROL::ParseLegacyHotkey(const char (&buf)[1024]) {
	struct Binding {
		const char* prefix;
		int FANCONTROL::*method;
		int FANCONTROL::*key;
	};
	static const Binding bindings[] = {
		{"HK_BIOS=", &FANCONTROL::HK_BIOS_Method, &FANCONTROL::HK_BIOS},
		{"HK_Manual=", &FANCONTROL::HK_Manual_Method, &FANCONTROL::HK_Manual},
		{"HK_Smart=", &FANCONTROL::HK_Smart_Method, &FANCONTROL::HK_Smart},
		{"HK_SM1=", &FANCONTROL::HK_SM1_Method, &FANCONTROL::HK_SM1},
		{"HK_SM2=", &FANCONTROL::HK_SM2_Method, &FANCONTROL::HK_SM2},
		{"HK_TG_BS=", &FANCONTROL::HK_TG_BS_Method, &FANCONTROL::HK_TG_BS},
		{"HK_TG_BM=", &FANCONTROL::HK_TG_BM_Method, &FANCONTROL::HK_TG_BM},
		{"HK_TG_MS=", &FANCONTROL::HK_TG_MS_Method, &FANCONTROL::HK_TG_MS},
		{"HK_TG_12=", &FANCONTROL::HK_TG_12_Method, &FANCONTROL::HK_TG_12},

	};
	for (const auto& binding : bindings) {
		const size_t n = strlen(binding.prefix);
		if (_strnicmp(buf, binding.prefix, n) != 0)
			continue;
		this->*(binding.method) = buf[n] - 0x30;
		int key = buf[n+2];
		if (key == 0x46 && buf[n+3] > 0x30 && buf[n+3] < 0x40)
			key = 0x70 + atoi(buf+n+3) - 1;
		this->*(binding.key) = key;
		return true;
	}
	return false;
}

bool FANCONTROL::ParseIndexedSensorConfig(const char* buf) {
	if (_strnicmp(buf, "Sensor", 6) != 0) return false;
	for (unsigned i = 0; i < ARRAYMAX(SensorOffset); ++i) {
		char key[32];
		sprintf_s(key, sizeof(key), "SensorName%u=", i+1);
		size_t n = strlen(key);
		if (_strnicmp(buf, key, n) == 0) {
			strncpy_s(gSensorNames[i], sizeof(gSensorNames[i]), buf+n, 3);
			return true;
		}
		sprintf_s(key, sizeof(key), "SensorOffset%u=", i+1);
		n = strlen(key);
		if (_strnicmp(buf, key, n) == 0) {
			sscanf_s(buf+n, "%d %d %d", &SensorOffset[i].offs,
			    &SensorOffset[i].hystMin, &SensorOffset[i].hystMax);
			return true;
		}
	}
	return false;
}


//-------------------------------------------------------------------------
//  localized date&time
//-------------------------------------------------------------------------
void
FANCONTROL::CurrentDateTimeLocalized(char* result, size_t sizeof_result) {
	SYSTEMTIME s;
	::GetLocalTime(&s);

	char otfmt[64] = "HH:mm:ss", otime[64];
	char odfmt[128], odate[64];

	::GetLocaleInfo(LOCALE_USER_DEFAULT, LOCALE_STIMEFORMAT, otfmt, sizeof(otfmt));

	::GetTimeFormat(LOCALE_USER_DEFAULT, 0, &s, otfmt, otime, sizeof(otime));

	::GetLocaleInfo(LOCALE_USER_DEFAULT, LOCALE_SSHORTDATE, odfmt, sizeof(odfmt));

	::GetDateFormat(LOCALE_USER_DEFAULT, 0, &s, odfmt, odate, sizeof(odate));

	setzero(result, sizeof_result);
	strncpy_s(result, sizeof_result, odate, sizeof_result - 2);
	strcat_s(result, sizeof_result, " ");
	strncat_s(result, sizeof_result, otime, sizeof_result - strlen(result) - 1);
}

//-------------------------------------------------------------------------
//  localized time
//-------------------------------------------------------------------------
void
FANCONTROL::CurrentTimeLocalized(char* result, size_t sizeof_result) {
	SYSTEMTIME s;
	::GetLocalTime(&s);

	char otfmt[64] = "HH:mm:ss", otime[64];
	// char odfmt[128], odate[64];

	::GetLocaleInfo(LOCALE_USER_DEFAULT, LOCALE_STIMEFORMAT, otfmt, sizeof(otfmt));

	::GetTimeFormat(LOCALE_USER_DEFAULT, 0, &s, otfmt, otime, sizeof(otime));

	// ::GetLocaleInfo(LOCALE_USER_DEFAULT, LOCALE_SSHORTDATE, odfmt, sizeof(odfmt));

	// ::GetDateFormat(LOCALE_USER_DEFAULT, 0,	&s, odfmt, odate, sizeof(odate));

	setzero(result, sizeof_result);
	// strncpy_s(result,sizeof_result, odate, sizeof_result-2);
	// strcat_s(result,sizeof_result, " ");
	strncat_s(result, sizeof_result, otime, sizeof_result - 1);
	// strncat_s(result,sizeof_result, otime, sizeof_result-strlen(result)-1);
}

//-------------------------------------------------------------------------
//  
//-------------------------------------------------------------------------
bool
FANCONTROL::IsMinimized(void) const {
	WINDOWPLACEMENT wp = NULLSTRUCT;

	::GetWindowPlacement(this->hwndDialog, &wp);

	return wp.showCmd == SW_SHOWMINIMIZED;
}

//-------------------------------------------------------------------------
//  show trace output in lower window part
//-------------------------------------------------------------------------
void
FANCONTROL::Trace(const char* text) {
	char datebuf[128] = "", line[512] = "";

	this->CurrentDateTimeLocalized(datebuf, sizeof(datebuf));

	if (strlen(text))
		sprintf_s(line, sizeof(line), "[%s] %s\r\n", datebuf, text);	// probably acpi reading conflict
	else
		strcpy_s(line, sizeof(line), "\r\n");

	// publish to the shared ring so client windows can mirror the engine log
	extern bool g_clientMode;
	FCSHARED* shared = SharedState();
	if (!g_clientMode && shared) {
		LONG seq = ::InterlockedIncrement(&shared->traceSeq);
		strncpy_s(shared->traceLines[seq % ARRAYMAX(shared->traceLines)],
			sizeof(shared->traceLines[0]), line, _TRUNCATE);
	}

	// write logfile
	if (this->Log2File == 1) {
		FILE* flog;
		errno_t errflog = fopen_s(&flog, "TPFanControl.log", "ab");
		if (!errflog) {
			//TODO: fwrite_s
			fwrite(line, strlen(line), 1, flog);
			fclose(flog);
		}
	}

	// A worker must never synchronously send a message to the dialog:
	// TryClose and other dialog paths can be joining that worker.
	{
		std::lock_guard<std::mutex> lock(TraceQueueMutex);
		if (TraceQueue.size() >= 100)
			TraceQueue.pop_front();
		TraceQueue.emplace_back(line);
	}
	if (::GetCurrentThreadId() == TraceOwnerThread)
		this->DrainTrace();
}

// Research file-only path: no IPC ring or synchronous GUI updates.
void FANCONTROL::WriteJointPoll(const char* record) {
    char datebuf[128] = "";
    this->CurrentDateTimeLocalized(datebuf,sizeof(datebuf));
    FILE* out = nullptr;
    if (!fopen_s(&out,"TPFanControl.log","ab")) {
        fprintf(out,"[%s] %s\r\n",datebuf,record);
        fclose(out);
    }
}

void FANCONTROL::DrainTrace() {
	if (::GetCurrentThreadId() != TraceOwnerThread || !hwndDialog)
		return;

	std::deque<std::string> pending;
	{
		std::lock_guard<std::mutex> lock(TraceQueueMutex);
		pending.swap(TraceQueue);
	}
	// Do not hold the queue lock while making any window calls.
	for (const auto& line : pending)
		this->TraceAppend(line.c_str());
}

//-------------------------------------------------------------------------
//  append one already formatted line to the log window
//-------------------------------------------------------------------------
void
FANCONTROL::TraceAppend(const char* line) {
	char trace[16384] = "";

	::GetDlgItemText(this->hwndDialog, 9200, trace, sizeof(trace) - strlen(line) - 1);

	strcat_s(trace, sizeof(trace), line);

	// display 100 lines max
	char* p = trace + strlen(trace);
	int linecount = 0;

	while (p > trace) {
		if (*p == '\n') {
			linecount++;
			if (linecount > 100)
				break;
		}

		p--;
	}

	// redisplay log and scroll to bottom
	::SetDlgItemText(this->hwndDialog, 9200, linecount > 100 ? p + 1 : trace);
	::SendDlgItemMessage(this->hwndDialog, 9200, EM_SETSEL, strlen(trace) - 2, strlen(trace) - 2);
	::SendDlgItemMessage(this->hwndDialog, 9200, EM_LINESCROLL, 0, 9999);
}

void
FANCONTROL::Tracecsv(const char* text) {
	char trace[16384] = "", datebuf[128] = "", line[512] = "";

	this->CurrentTimeLocalized(datebuf, sizeof(datebuf));

	if (strlen(text))
		sprintf_s(line, sizeof(line), "%s; %s\r\n", datebuf, text);	// probably acpi reading conflict
	else
		strcpy_s(line, sizeof(line), "\r\n");

	// write logfile
	if (this->Log2csv == 1) {
		FILE* flogcsv;
		errno_t errflogcsv = fopen_s(&flogcsv, "TPFanControl_csv.txt", "ab");
		if (!errflogcsv) {
			fwrite(line, strlen_s(line, sizeof(line)), 1, flogcsv);
			fclose(flogcsv);
		}
	}
}

void
FANCONTROL::Tracecsvod(const char* text) {
	char trace[16384] = "", datebuf[128] = "", line[512] = "";

	this->CurrentDateTimeLocalized(datebuf, sizeof(datebuf));

	if (strlen(text))
		sprintf_s(line, sizeof(line), "%s\r\n", text);	// probably acpi reading conflict
	else
		strcpy_s(line, sizeof(line), "\r\n");

	// write logfile
	if (this->Log2csv == 1) {
		FILE* flogcsv;
		errno_t errflogcsv = fopen_s(&flogcsv, "TPFanControl_csv.txt", "ab");
		if (!errflogcsv) {
			fwrite(line, strlen(line), 1, flogcsv);
			fclose(flogcsv);
		}
	}
}

//-------------------------------------------------------------------------
//  create a thread
//-------------------------------------------------------------------------
HANDLE
FANCONTROL::CreateThread(LPTHREAD_START_ROUTINE fnct, LPVOID p) {
	DWORD tid;
	HANDLE hThread;
	hThread = ::CreateThread(NULL, 8 * 4096, fnct, p, 0, &tid);
	return hThread;
}