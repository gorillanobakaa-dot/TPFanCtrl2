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
#include "ectransaction.h"
#include "fancontrol.h"
#include "fanpolicy.h"
#include "tools.h"
#include "portaccess.h"
#include "sharedstate.h"

static bool EcTransportAllowedHere() {
	char product[64] = "";
	DWORD size = sizeof(product);
	if (RegGetValueA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\BIOS",
			"SystemProductName", RRF_RT_REG_SZ, NULL, product, &size) != ERROR_SUCCESS)
		product[0] = '\0';
	return EcTransportAllowsControl(product,
		PortAccess_Backend() == PORTACCESS_PAWNIO && PortAccess_AllowsPort(0x1604));
}


extern bool g_clientMode;

constexpr auto TP_ECOFFSET_FAN		  = (char)0x2F;    // 1 byte (binary xyzz zzz);
constexpr auto TP_ECOFFSET_FANSPEED	  = (char)0x84;    // 16 bit word, lo/hi byte;
constexpr auto TP_ECOFFSET_TEMP0	  = (char)0x78;	 // 8 temp sensor bytes from here;
constexpr auto TP_ECOFFSET_TEMP1	  = (char)0xC0;	 // 4 temp sensor bytes from here;
constexpr auto TP_ECOFFSET_FAN_SWITCH = (char)0x31;
constexpr auto TP_ECVALUE_SELFAN1	  = (char)0x0000;
constexpr auto TP_ECVALUE_SELFAN2	  = (char)0x0001;

//-------------------------------------------------------------------------
//  switch fan according to settings
//-------------------------------------------------------------------------
bool FANCONTROL::HandleData(void) {
	char obuf[256] = "",
		 obuf2[128] = "",
		 templist[256] = "",
		 templist2[512],
		 manlevel[16] = "",
		 title2[128] = "";
	int i, maxtemp, imaxtemp;
	bool ok = true;

	//
	// determine highest temp.
	//

	// build a list of sensors to ignore, separated by "|", e.g. "|XC1|BAT|CPU|"
	char what[16], list[128];
	sprintf_s(list, sizeof(list), "|%s|", this->IgnoreSensors);
	for (i = 0; list[i] != '\0'; i++) {
		if (list[i] == ',')
			list[i] = '|';
	}

	if (packageRequired && !g_clientMode) {
		packageAt = GetTickCount64();
		packageC = PortAccess_ReadIntelPackage();
	}
	steeringC = packageRequired ? CoolingTemperature(State.Sensors[0], packageC, State.ecAt,
	                                                  packageAt, GetTickCount64()) : State.Sensors[0];
	rawSafetyTemp = 0;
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

			if (isens < 128) rawSafetyTemp = __max(rawSafetyTemp, isens);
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

	if (packageRequired && steeringC > maxtemp) {
		maxtemp = steeringC;
		imaxtemp = packageC > State.Sensors[0] ? 12 : 0;
	}
	this->MaxTemp = maxtemp;
	this->iMaxTemp = imaxtemp;

	//
	// update dialog elements
	//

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

	if (packageRequired && g_clientMode && coolingSummary[0])
		strcpy_s(CurrentStatus, coolingSummary);
	// display fan speeds
	this->lastfan1speed = this->fan1speed;
	this->fan1speed = (this->State.Fan1SpeedHi << 8) | this->State.Fan1SpeedLo;
	if (this->fan1speed > 0x1fff)
		fan1speed = lastfan1speed;

	this->lastfan2speed = this->fan2speed;
	this->fan2speed = (this->State.Fan2SpeedHi << 8) | this->State.Fan2SpeedLo;
	if (this->fan2speed > 0x1fff)
		fan2speed = lastfan2speed;

	this->ShowFanSpeed();

	// Switch: the temperature the mode decides on. Gorilla and Compile steer by the CPU sensor; the hottest
	// sensor here can be one that never moves (the L15 Gen 3's "pwr" sits at 66 C), which looked like the fan's
	// reason while it was not (owner's screenshot, 2026-10-27)
	int shown = this->MaxTemp;
	if ((this->CurrentMode == 4 || this->CurrentMode == 5) && this->State.Sensors[0] > 0 && this->State.Sensors[0] < 128)
		shown = steeringC;
	if (Fahrenheit)
		sprintf_s(obuf2, sizeof(obuf2), "%d° F", shown * 9 / 5 + 32);
	else
		sprintf_s(obuf2, sizeof(obuf2), "%d° C", shown);

	::SetDlgItemText(this->hwndDialog, 8103, obuf2);

	strcpy_s(templist2, sizeof(templist2), "");

	for (i = 0; i < 12; i++) {
		int temp = this->State.Sensors[i];

		if (packageRequired) {
			int address = State.SensorAddr[i];
			const char* label = BoardThermalLabel(address);
			if (BoardThermalReading(address, temp))
				sprintf_s(obuf2, "%s: %d %s (0x%02X)\r\n", label,
				    Fahrenheit ? temp * 9 / 5 + 32 : temp, Fahrenheit ? "F" : "C", address);
			else if (ShowAll)
				sprintf_s(obuf2, "Register 0x%02X: code %u\r\n", address, static_cast<unsigned char>(temp));
			else continue;
			strcat_s(templist2, obuf2);
			continue;
		}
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

	if (packageRequired) {
		if (steeringC > 0) sprintf_s(obuf2, "Intel Package %d C\r\n", packageC);
		else strcpy_s(obuf2, "Intel Package n/a\r\n");
		strcat_s(templist2, obuf2);
	}
	if (SlimDialog)
		::SetDlgItemText(this->hwndDialog, 8101, templist2);
	else
		this->UpdateTempDisplay();

	this->icontemp = iMaxTemp == 12 ? packageC : this->State.Sensors[iMaxTemp];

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

	if (packageRequired) {
		char packageText[24] = "unavailable";
		if (steeringC > 0) sprintf_s(packageText, "%d C", packageC);
		sprintf_s(CurrentStatus, "Fan 0x%02x / EC[0x78] %u C / Intel Package %s", State.FanCtrl, State.Sensors[0], packageText);
	}
	// display fan speed

	if (fan1speed > 0x1fff)
		fan1speed = lastfan1speed;
	if (fan2speed > 0x1fff)
		fan2speed = lastfan2speed;
	sprintf_s(obuf2, sizeof(obuf2), "%d/%d", this->fan1speed, this->fan2speed);

	sprintf_s(CurrentStatuscsv, sizeof(CurrentStatuscsv), "%s %s; %d; %d; ", templist, obuf2, State.FanCtrl, MaxTemp);

	// Compile mode and the status file need the load and the EC reading every sample (engine only)
	if (!g_clientMode) {
		this->SampleLoad();

	}

	// a rewrite clears the selection, so the line could never be copied: hold it
	// still while the user has clicked into it, and update again once they leave
	if (::GetFocus() != ::GetDlgItem(this->hwndDialog, 8112))
		::SetDlgItemText(this->hwndDialog, 8112, this->CurrentStatus);

	//
	// handle fan control according to mode
	//

	// everything below writes the fan register, which a client never does
	this->ShowAllFromDialog();
	if (g_clientMode)
		return true;

	// a client leaves the user's choice here for the engine to act on
	FCSHARED* shared = SharedState();
	int requestedMode = -1;
	if (coolingFault && shared && shared->cmdSeq != LastCmdSeq) {
		const bool fresh = packageRequired && CoolingTemperature(State.Sensors[0], packageC,
		    State.ecAt, packageAt, GetTickCount64()) > 0;
		if ((shared->cmdMode == 4 || shared->cmdMode == 5) && shared->cmdSmart == -1 &&
		    fresh && biosConfirmed && static_cast<unsigned char>(State.FanCtrl) == 0x80) {
			coolingFault = false;
			faultReason = "none";
			noRotationSince = 0;
			monitoredLevel = -1;
			Trace("New cooling request: BIOS confirmed, feedback fresh; checking fan startup");
		} else {
			LastCmdSeq = shared->cmdSeq;
			Trace("Cooling request rejected: safety handback or fresh readings required");
		}
	}
	if (!coolingFault && shared && shared->cmdSeq != this->LastCmdSeq) {
		this->LastCmdSeq = shared->cmdSeq;

		if (shared->cmdSmart == 0 || shared->cmdSmart == 1)
			this->SwitchSmartLevel(shared->cmdSmart);
		else if (shared->cmdMode >= 1 && shared->cmdMode <= 5) {      // 5 = Compile (was refused from the window)
			// an empty box would parse as level 0, the fan off
			if (shared->cmdMode == 3) {
				int level = ParseManualLevel(shared->cmdLevelText);
				if (level < 0) return false;
				this->SelectLevelInCombo(8310, level);
			}
			// Gorilla settings travel with every command (-1 = unchanged)
			if (shared->cmdGorillaTarget >= 30 && shared->cmdGorillaTarget <= 70)
				this->GorillaTarget = shared->cmdGorillaTarget;
			if ((shared->cmdGorillaFloor >= 1 && shared->cmdGorillaFloor <= 7) || shared->cmdGorillaFloor == 64)
				this->GorillaFloor = shared->cmdGorillaFloor;
			this->GorillaToDialog();
			this->ModeToDialog(shared->cmdMode);
    this->OwnerMode = shared->cmdMode;
			requestedMode = shared->cmdMode;
		}
	}

	this->CurrentModeFromDialog();
 // A session that ended without a handback: once firmware control is verified
 // and the readings are good, the owner's mode comes back.
 if (coolingFault && restorePending && !isPowerSuspendState && EcTransportAllowedHere() && biosConfirmed && static_cast<unsigned char>(State.FanCtrl) == 0x80 && OwnerMode >= 2 &&
     (packageRequired ? CoolingTemperature(State.Sensors[0], packageC, State.ecAt, packageAt, GetTickCount64())
                      : static_cast<unsigned char>(State.Sensors[0])) > 0) {
  restorePending = false;
  TakeCooling(OwnerMode);
 }
 if (ActiveMode && EcTransportAllowedHere()) {
  const HotAction hot = HotBios(coolingFault || CurrentMode == 1, OwnerMode,
      HottestCpu(static_cast<unsigned char>(State.Sensors[0]), packageC, packageAt, GetTickCount64()), hotTakeover);
  if (hot == HotAction::TakeOver) {
   Trace("CPU hot with the fan under BIOS control: taking over in Gorilla mode");
   TakeCooling(4);
   hotTakeover = true;
  } else if (hot == HotAction::ReturnBios) {
   Trace("CPU cool again: returning to the BIOS mode the owner chose");
   hotTakeover = false;
   ModeToDialog(1);
   CurrentMode = 1;
  }
 }
	if (coolingFault) {
		this->ModeToDialog(1);
		this->CurrentMode = 1;
		if (!biosConfirmed || State.FanCtrl != 0x80)
			return false;
	}
	if (!coolingFault && ActiveMode && !EcTransportAllowedHere()) {
		faultReason = "ec_window_unavailable_on_21C3";
		return false; // firmware keeps the fan; the reason is in status and log
	}
	if (!coolingFault && !startupChecked && ActiveMode) {
		startupChecked = true;
		if (State.FanCtrl != 0x80) {
		 restorePending = true;
		 return false; // unknown previous owner: latch the fault and verify BIOS
		}
		ChangeControlMarker(false); // firmware has the fan: a leftover marker is stale
	}
	if (CurrentMode >= 2 && CurrentMode <= 5) {
		int cpu = static_cast<unsigned char>(State.Sensors[0]);
		if ((packageRequired && CoolingTemperature(cpu, packageC, State.ecAt, packageAt, GetTickCount64()) < 0) || cpu == 0 || cpu >= 128 || SensorErratic[0] || MaxTemp <= 0)
			return false;
	}
	const unsigned level = static_cast<unsigned char>(State.FanCtrl);
	const int rpm1 = (State.Fan1SpeedHi << 8) | State.Fan1SpeedLo;
	const int rpm2 = (State.Fan2SpeedHi << 8) | State.Fan2SpeedLo;
	const ULONGLONG sampledAt = GetTickCount64();
	if (floorMode != CurrentMode) {
		floorMode = CurrentMode;
		floorBoost = 0;
		levelSince = sampledAt;
	}
	if (monitoredLevel != static_cast<int>(level)) {
		monitoredLevel = level;
		levelSince = sampledAt;
	}
	// After settling, compare fan 1 with its own calibration if available.
	// Full/disengaged can take longer to spin up than a regulated level.
	const int index = level == 64 ? 8 : (level <= 7 ? static_cast<int>(level) : -1);
	if (packageRequired && (CurrentMode == 4 || CurrentMode == 5) && index > 0 &&
	    FanLevelRpm[8] > 0 && rpm1 > 0 && rpm1 <= 0x1fff &&
	    sampledAt - levelSince >= 30000 && rpm1 * 100LL < FanLevelRpm[8] * 48LL) {
		if (level >= 7) {
			faultReason = "rpm_below_floor_at_high_level";
			return false;
		}
		floorBoost = static_cast<int>(level) + 1;
	}
	if (CurrentMode >= 2 && index > 0 && FanLevelRpm[index] > 0
		&& sampledAt - levelSince >= (level == 64 ? 120000ULL : 30000ULL)
		&& rpm1 * 100LL < FanLevelRpm[index] * 75LL)
		return false;
	if (CurrentMode >= 2 && level != 0 && !(level & 0x80)
		&& (rpm1 == 0 || rpm1 > 0x1fff || (!SingleFan && (rpm2 == 0 || rpm2 > 0x1fff)))) {
		const ULONGLONG now = GetTickCount64();
		if (!noRotationSince) noRotationSince = now;
		if (now - noRotationSince >= 15000) {
			faultReason = "fan_stopped_or_invalid_tach";
			return false;
		}
	} else {
		noRotationSince = 0;
	}
	if (CurrentMode == 3 && __max(State.Sensors[0], __max(MaxTemp, rawSafetyTemp)) >= ManModeExitInternal) {
		ModeToDialog(2);
		CurrentMode = 2;
	}

	switch (this->CurrentMode) {

	case 1: // BIOS
		if (this->PreviousMode != this->CurrentMode) {
			sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Change Mode from ");

			if (this->PreviousMode == 1)
				sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "BIOS->");
			if (this->PreviousMode == 2)
				sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Smart->");
			if (this->PreviousMode == 3)
				sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Manual->");
			if (this->PreviousMode == 4)
				sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Gorilla->");

			if (this->CurrentMode == 1)
				sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "BIOS, setting fan speed");
			if (this->CurrentMode == 2)
				sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Smart, recalculate fan speed");
			if (this->CurrentMode == 3)
				sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Manual, setting fan speed");

			this->Trace(obuf);
		}

		if (this->State.FanCtrl != 0x080)
			ok = this->SetFan("BIOS", 0x80);
		break;

	case 2: // Smart
		ok = this->SmartControl();
		break;

	case 3: { // Manual
		if (this->PreviousMode != this->CurrentMode) {
			sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Change Mode from ");

			if (this->PreviousMode == 1)
				sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "BIOS->");
			if (this->PreviousMode == 2)
				sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Smart->");
			if (this->PreviousMode == 3)
				sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Manual->");
			if (this->PreviousMode == 4)
				sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Gorilla->");

			if (this->CurrentMode == 1)
				sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "BIOS, setting fan speed");
			if (this->CurrentMode == 2)
				sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Smart, recalculate fan speed");
			if (this->CurrentMode == 3)
				sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Manual, setting fan speed");

			this->Trace(obuf);
		}

		int speedVal = this->LevelFromCombo(8310);
		if ((speedVal >= 0 && speedVal <= 7) || speedVal == 64 || speedVal == 128) {
			// same staircase as smart mode: run 7 regulated until the fan is
			// spun up, then disengage for the last few hundred rpm
			if (speedVal == 64 && !FanReadyForFull(State.FanCtrl, fan1speed, FanLevelRpm[7]))
				speedVal = 7;

			if (this->State.FanCtrl != speedVal)
				ok = this->SetFan("Manual", speedVal);
			else
				ok = true;
		} else {
			ok = false;
		}

		break;

	}
	case 4: // Gorilla (Gorilla fork)
		if (this->PreviousMode != this->CurrentMode) {
			static const char* names[] = { "", "BIOS", "Smart", "Manual", "Gorilla", "Compile" };
			int pm = (this->PreviousMode >= 1 && this->PreviousMode <= 5) ? this->PreviousMode : 0;
			sprintf_s(obuf, sizeof(obuf), "Change Mode from %s->Gorilla: keep the CPU at %d C, never below level %s",
				names[pm], this->GorillaTarget, this->GorillaFloor == 64 ? "full" : std::to_string(this->GorillaFloor).c_str());
			this->Trace(obuf);
		}
		ok = this->GorillaControl();
		break;

	case 5: // Compile (Gorilla fork): Firefox and kernel builds
		if (this->PreviousMode != this->CurrentMode) {
			static const char* names[] = { "", "BIOS", "Smart", "Manual", "Gorilla", "Compile" };
			int pm = (this->PreviousMode >= 1 && this->PreviousMode <= 5) ? this->PreviousMode : 0;
			sprintf_s(obuf, sizeof(obuf), "Change Mode from %s->Compile: CPU target %d C, fan follows load and rate of rise, never below level 4",
				names[pm], this->CompileTarget);
			this->Trace(obuf);
		}
		ok = this->CompileControl();
		break;
	}

	this->PreviousMode = this->CurrentMode;

	if (ok && requestedMode == CurrentMode) {
		PersistUserMode(CurrentMode, NULL);
		if (CurrentMode == 4) PersistGorilla(GorillaTarget, GorillaFloor);
	}
	if (ok && shared) {
		shared->ackSeq = coolingFault ? shared->cmdSeq : this->LastCmdSeq;
		shared->mode = this->CurrentMode;
		for (int i = 0; i < 2; i++) {
			const LONG requested = shared->requestedTarget[i];
			InterlockedExchange(&shared->observedTarget[i], requested >= 40 && requested <= 70 ?
			    requested : (i ? CompileTarget : GorillaTarget));
		}
		shared->smartLevel = this->IndSmartLevel;
		shared->gorillaTarget = this->GorillaTarget;
		shared->gorillaFloor = this->GorillaFloor;
		shared->loadPct = this->LoadPct;
		shared->fanCtrl = (unsigned char)this->State.FanCtrl;
		shared->fan1lo = (unsigned char)this->State.Fan1SpeedLo;
		shared->fan1hi = (unsigned char)this->State.Fan1SpeedHi;
		shared->fan2lo = (unsigned char)this->State.Fan2SpeedLo;
		shared->fan2hi = (unsigned char)this->State.Fan2SpeedHi;
		shared->packageC = packageC;
		shared->ecAt = State.ecAt;
		shared->packageAt = packageAt;
		for (i = 0; i < 12; i++) {
			shared->sensorAddr[i] = State.SensorAddr[i];
			shared->sensors[i] = State.Sensors[i];
		}
		::InterlockedIncrement(&shared->stateSeq);
	}


	return ok;
}

//-------------------------------------------------------------------------
//  Gorilla mode (Gorilla fork): cooling first, noise ignored
//
//  Steers by the CPU sensor (sensor 1, "cpu"), not the hottest sensor: on
//  some ThinkPads a sensor reads a fixed value regardless of the fan (the L15
//  Gen 3's "pwr" reads 66 C even at full speed while the CPU is at 45-50), and
//  steering by it would pin the fan without cooling anything. If the CPU
//  sensor does not read, the hottest sensor is used instead.
//
//    CPU >= target            full speed (0x40)
//    CPU >= target - 5        level 7
//    otherwise                GorillaFloor (never lower)
//    any sensor > ManModeExit full speed, whatever the settings
//
//  Steps down only 2 C below the threshold that raised the fan, so it does
//  not hunt. Full speed uses the same staircase as Smart and Manual.
//-------------------------------------------------------------------------
int FANCONTROL::liveTarget(int configured) const {
	const auto* shared = SharedState();
	if (shared) {
		const LONG target = shared->requestedTarget[CurrentMode == 5 ? 1 : 0];
		if (target >= 40 && target <= 70) return static_cast<int>(target);
	}
	return configured;
}

bool FANCONTROL::GorillaControl(void) {
	int cpu = this->State.Sensors[0];
	int t = steeringC;
	int target = liveTarget(this->GorillaTarget);
	int floor = this->GorillaFloor;
	int cur = this->State.FanCtrl;
	bool hot = (__max(cpu, __max(this->MaxTemp, rawSafetyTemp)) >= this->ManModeExitInternal);

	int want = GorillaFanLevel(t, target, floor, cur, hot, GuardHold());
	want = __max(floorBoost, want);
	if (want == 64 && !FanReadyForFull(cur, fan1speed, FanLevelRpm[7]))
		want = 7;                                       // spin up regulated first (as Smart)

	LastWant = want;
	return (lastApply = ActuateFan(want, cur, [this](int v) { return this->SetFan("Gorilla", v); })) != FanApply::Failed;
}

//-------------------------------------------------------------------------
//  Compile mode (Gorilla fork, mode 5): for Firefox and kernel builds
//
//  2026-10-02: a 77-minute 12-thread compile ran with the fan pinned at level
//  4 and a build governor reading a chassis zone; the laptop hit its hardware
//  trip. Linux's thermald would have reacted. This mode reacts to the LOAD and
//  to the RATE of rise, not only to the temperature already reached:
//
//    CPU >= target, or MaxTemp > ManModeExit,
//    or the CPU climbed >= 3 C since the last sample   full speed (0x40)
//    CPU >= target - 10, or load >= 60% for 2 samples    level 7
//    load >= 60% now, or CPU >= target - 20              level 5
//    otherwise                                           level 4 (never lower)
//
//  Holds full speed until 3 C below the target and level 7 until 12 C below
//  it while the load stays high, so it does not hunt. Steers by the CPU
//  sensor (sensor 1) like Gorilla mode; the hottest sensor if it does not read.
//-------------------------------------------------------------------------
bool FANCONTROL::CompileControl(void) {
	int cpu = this->State.Sensors[0];
	int t = steeringC;
	int target = liveTarget(this->CompileTarget);
	int cur = this->State.FanCtrl;
	bool hot = (__max(cpu, __max(this->MaxTemp, rawSafetyTemp)) >= this->ManModeExitInternal);
	const ULONGLONG tick = GetTickCount64();
	if (PreviousMode != 5) {
		LastCpuTemp = 0;
		BusySamples = LoadPct >= 60 ? 1 : 0;
		FullHoldUntil = LastRaiseTick = lastCompileSample = 0;
	}
	const ULONGLONG elapsed = tick - lastCompileSample;
	if (!lastCompileSample) riseTracker.Reset();
	bool rising = riseTracker.Sample(t, tick);
	if (!lastCompileSample || elapsed >= 1000) {
		lastCompileSample = tick;
		LastPrev = LastCpuTemp;
		LastCpuTemp = t;
	}
	bool busy = this->LoadPct >= 60;
	this->LastT = t;
	this->CtlCalls++;
	bool guard = GuardHold();
	const auto demand = CompileFanDemand(t, target, hot, rising, guard, busy, BusySamples);
	int want = __max(floorBoost, demand.level);
	const char* why = demand.reason;

	const auto held = CompileFanHold({want, why}, cur, t, target, hot, rising, guard, busy,
		FanReadyForFull(cur, fan1speed, FanLevelRpm[7]), ::GetTickCount64(), this->FullHoldUntil, this->LastRaiseTick);
	want = held.level;
	why = held.reason;
	this->LastWant = want;
	strcpy_s(this->LastWhy, sizeof(this->LastWhy), why);

	return (lastApply = ActuateFan(want, cur, [this](int v) { return this->SetFan("Compile", v); })) != FanApply::Failed;
}

//-------------------------------------------------------------------------
//  CPU load of the last sample interval, from GetSystemTimes deltas (engine)
//-------------------------------------------------------------------------
void FANCONTROL::SampleLoad(void) {
	FILETIME fi, fk, fu;
	if (!::GetSystemTimes(&fi, &fk, &fu)) return;
	unsigned long long idle = ((unsigned long long)fi.dwHighDateTime << 32) | fi.dwLowDateTime;
	unsigned long long kern = ((unsigned long long)fk.dwHighDateTime << 32) | fk.dwLowDateTime;
	unsigned long long user = ((unsigned long long)fu.dwHighDateTime << 32) | fu.dwLowDateTime;
	if (this->LastKernelT) {
		// UI commands can request extra samples. Count load over complete intervals.
		if (GetTickCount64() - lastLoadSample < 1000) return;
		unsigned long long total = (kern - this->LastKernelT) + (user - this->LastUserT);
		unsigned long long didle = idle - this->LastIdleT;
		if (total > 0)
			this->LoadPct = (int)(100 - (100 * didle) / total);   // kernel time includes idle time
		this->BusySamples = this->LoadPct >= 60 ? this->BusySamples + 1 : 0;
	}
	lastLoadSample = GetTickCount64();
	this->LastIdleT = idle; this->LastKernelT = kern; this->LastUserT = user;
}

//-------------------------------------------------------------------------
//  gorilla.5: %ProgramData%\TPFanControl\guard-hold.txt exists while fieldkit guard runs a heavy job
//  (fieldkit/thermal/brake.py writes it; the last job out, or the machine governor, removes it). A stale file
//  only keeps the fan fast.
//-------------------------------------------------------------------------
bool FANCONTROL::GuardHold(void) {
	char path[MAX_PATH] = "";
	DWORD n = ::GetEnvironmentVariableA("ProgramData", path, sizeof(path));
	if (n == 0 || n >= sizeof(path)) return false;
	strcat_s(path, sizeof(path), "\\TPFanControl\\guard-hold.txt");
	return ::GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}

//-------------------------------------------------------------------------
//  gorilla.5, the "Gorilla Fan speed" line (owner, 2026-10-27: "it shows the speed fan in real time so the user
//  can make an informed decision"): rpm, the share of full speed measured for this laptop (FanLevelRpm), and the
//  level the fan control set. The engine samples the rpm with each control cycle; a client takes it from the
//  shared state (PullFanSpeed).
//-------------------------------------------------------------------------
// Per-machine observation only. This file never participates in fan control.
static int ObservedFanPeak(int verifiedFullRpm = 0) {
	char dir[MAX_PATH], path[MAX_PATH];
	DWORD n = GetEnvironmentVariableA("ProgramData", dir, MAX_PATH);
	if (!n || n >= MAX_PATH || sprintf_s(path, "%s\\TPFanControl\\fan-observations.ini", dir) < 0) return 0;
	int peak = GetPrivateProfileIntA("fan1", "full_peak_rpm", 0, path);
	if (peak < 0 || peak > 8191) peak = 0;
	if (verifiedFullRpm > peak && verifiedFullRpm <= 8191) {
		char value[16];
		sprintf_s(value, "%d", verifiedFullRpm);
		WritePrivateProfileStringA("fan1", "full_peak_rpm", value, path);
		peak = verifiedFullRpm;
	}
	return peak;
}

void FANCONTROL::ShowFanSpeed(void) {
	char buf[128], lvl[24];
	int fc = this->State.FanCtrl & 0xff;
	if (fc == 0x40) strcpy_s(lvl, sizeof(lvl), "full speed");
	else if (fc & 0x80) strcpy_s(lvl, sizeof(lvl), "BIOS decides");
	else sprintf_s(lvl, sizeof(lvl), "level %d", fc & 0x07);
	int peak = ObservedFanPeak();
	if (!SingleFan)
		sprintf_s(buf, "%d / %d RPM (%s)", fan1speed, fan2speed, lvl);
	else if (peak > 0)
		sprintf_s(buf, "%d RPM out of %d RPM observed", fan1speed, peak);
	else
		sprintf_s(buf, "%d RPM (maximum unknown)", fan1speed);
	::SetDlgItemText(this->hwndDialog, 8102, buf);
}

void FANCONTROL::PullFanSpeed(void) {
	FCSHARED* shared = SharedState();
	if (!shared)
		return;
	this->State.Fan1SpeedLo = (char)shared->fan1lo;
	this->State.Fan1SpeedHi = (char)shared->fan1hi;
	this->State.FanCtrl = (char)shared->fanCtrl;
	int rpm = ((shared->fan1hi & 0xff) << 8) | (shared->fan1lo & 0xff);
	if (rpm <= 0x1fff)
		this->fan1speed = rpm;
}

//-------------------------------------------------------------------------
//  %ProgramData%\TPFanControl\status.txt: one line, rewritten atomically
//  every sample by the engine, so a build harness has the EC cpu reading
//  without the window: ts=..;mode=..;cpu=..;max=..;load=..;fan=0x..;rpm=..
//-------------------------------------------------------------------------
void FANCONTROL::WriteStatusFile(void) {
	char dir[MAX_PATH] = "";
	DWORD n = ::GetEnvironmentVariableA("ProgramData", dir, sizeof(dir));
	if (n == 0 || n >= sizeof(dir)) return;
	strcat_s(dir, sizeof(dir), "\\TPFanControl");
	::CreateDirectoryA(dir, NULL);
	char tmp[MAX_PATH], fin[MAX_PATH], line[4096];
	sprintf_s(tmp, sizeof(tmp), "%s\\status.txt.tmp", dir);
	sprintf_s(fin, sizeof(fin), "%s\\status.txt", dir);
	int cpu = this->State.Sensors[0];
	// Keep the original fields for harnesses and include both measured inputs.
	sprintf_s(line, sizeof(line), "ts=%lu;mode=%d;cpu=%d;max=%d;load=%d;fan=0x%02x;rpm=%d;want=0x%02x;why=%s;t=%d;prev=%d;n=%u;fault=%d;bios_verified=%d;sample_ok=%d;ec_c=%d;ec_ms=%llu;package_c=%d;package_ms=%llu;steer_c=%d;target_c=%d;owner=%s;apply=%s;fault_reason=%s\r\n",
		(unsigned long)::GetTickCount64(), this->CurrentMode, (cpu > 0 && cpu < 128) ? cpu : -1, this->MaxTemp,
		this->LoadPct, this->State.FanCtrl, this->fan1speed, this->LastWant & 0xff, this->CtlCalls ? this->LastWhy : "none",
		this->LastT, this->LastPrev, this->CtlCalls, coolingFault, biosConfirmed, ReadErrorCount == 0 && (!packageRequired || steeringC > 0), cpu, State.ecAt, packageC, packageAt, steeringC, CurrentMode == 4 || CurrentMode == 5 ? liveTarget(CurrentMode == 4 ? GorillaTarget : CompileTarget) : -1,
		FanOwner(coolingFault, biosConfirmed), FanApplyName(lastApply), faultReason);
	HANDLE h = ::CreateFileA(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) return;
	DWORD w = 0;
	::WriteFile(h, line, (DWORD)strlen(line), &w, NULL);
	::CloseHandle(h);
	::MoveFileExA(tmp, fin, MOVEFILE_REPLACE_EXISTING);
	if (!packageRequired) return;
	const auto power = PortAccess_ReadCoolingPower();
	char watts[32] = "null";
	if (power.watts >= 0) sprintf_s(watts, "%.2f", power.watts);
	const char* owner = CurrentMode == 1 ? "BIOS" : CurrentMode == 5 ? "Compile" :
	    CurrentMode == 4 ? "Gorilla" : CurrentMode == 3 ? "Manual" : "Smart";
	const bool fresh = ReadErrorCount == 0 && CoolingTemperature(cpu, packageC, State.ecAt,
	    packageAt, GetTickCount64()) > 0;
	const int tach = (State.Fan1SpeedHi << 8) | State.Fan1SpeedLo;
	char rpm[16] = "null", pkg[16] = "null", ec[16] = "null";
	if (!ReadErrorCount && tach >= 0 && tach <= 0x1fff) sprintf_s(rpm, "%d", tach);
	if (fresh) { sprintf_s(pkg, "%d", packageC); sprintf_s(ec, "%d", cpu); }
	const bool verifiedFull = fresh && !coolingFault && static_cast<unsigned char>(State.FanCtrl) == 64;
	const int peak = ObservedFanPeak(verifiedFull ? tach : 0);
	char peakText[16] = "null", channels[2048] = "[";
	if (peak > 0) sprintf_s(peakText, "%d", peak);
	for (int i = 0; i < 12; ++i) {
		char entry[160], reading[12] = "null";
		int address = static_cast<unsigned char>(State.SensorAddr[i]);
		const int byte = static_cast<unsigned char>(State.Sensors[i]);
		const char* label = BoardThermalLabel(address);
		if (fresh && (!label || BoardThermalReading(address, byte))) sprintf_s(reading, "%d", byte);
		sprintf_s(entry, "%s{\"register\":\"0x%02X\",\"label\":\"%s\",\"value\":%s,\"unit\":%s}",
		    i ? "," : "", address, label ? label : (address == 0xc1 ? "Expansion bus register" : "Firmware diagnostic register"), reading, label ? "\"C\"" : "null");
		strcat_s(channels, entry);
	}
	strcat_s(channels, "]");
	const int target = CurrentMode == 4 || CurrentMode == 5 ?
	    liveTarget(CurrentMode == 4 ? GorillaTarget : CompileTarget) : -1;
	sprintf_s(coolingSummary, "%s | Intel %s C | Board %s C | %s RPM | %s W | %s",
	    owner, pkg, ec, rpm, watts, coolingFault ? faultReason :
	    power.thermal == 1 ? "Thermal limit active" : power.powerLimit == 1 ? "Power limit active" :
	    power.windowsLimitFlags > 0 ? "Windows performance limit active" :
	    power.thermal < 0 ? "Limit data unavailable" : "No package thermal/power flag");
	if (auto* shared = SharedState()) strcpy_s(shared->coolingSummary, coolingSummary);
	SYSTEMTIME utc;
	GetSystemTime(&utc);
	sprintf_s(fin, "%s\\cooling-%04u-%02u-%02u.jsonl", dir, utc.wYear, utc.wMonth, utc.wDay);
	sprintf_s(line, "{\"utc\":\"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ\",\"uptime_ms\":%llu,"
	    "\"mode\":\"%s\",\"fan_register\":%d,\"requested_level\":%d,\"target_c\":%d,\"package_c\":%s,\"ec_c\":%s,\"rpm\":%s,\"package_w\":%s,"
	    "\"max_observed_full_rpm\":%s,\"manufacturer_max_rpm\":null,\"full_command\":64,\"fixed_levels\":[0,1,2,3,4,5,6,7],\"board_channels\":%s,\"windows_limit_flags\":%d,\"windows_limit_pct\":%d,\"reported_mhz\":%d,\"core_limit_bits\":%d,\"thermal_history\":%d,\"thermal_active\":%s,\"power_limit_active\":%s,\"fault\":%s,\"fault_reason\":\"%s\",\"ownership\":\"%s\","
	    "\"bios_verified\":%s,\"sample_ok\":%s}\r\n", utc.wYear, utc.wMonth, utc.wDay,
	    utc.wHour, utc.wMinute, utc.wSecond, utc.wMilliseconds, GetTickCount64(), owner, static_cast<unsigned char>(State.FanCtrl),
	    CurrentMode == 4 || CurrentMode == 5 ? LastWant : -1, target, pkg, ec, rpm, watts, peakText, channels, power.windowsLimitFlags, power.windowsLimitPercent,
	    power.reportedMHz, power.coreLimitBits, power.thermalHistory, power.thermal < 0 ? "null" : power.thermal ? "true" : "false",
	    power.powerLimit < 0 ? "null" : power.powerLimit ? "true" : "false",
	    coolingFault ? "true" : "false", faultReason, FanOwner(coolingFault, biosConfirmed), biosConfirmed ? "true" : "false", fresh ? "true" : "false");
	h = CreateFileA(fin, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
	    NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h != INVALID_HANDLE_VALUE) {
		WriteFile(h, line, static_cast<DWORD>(strlen(line)), &w, NULL);
		CloseHandle(h);
	}
}

//-------------------------------------------------------------------------
//  smart fan control depending on temperature
//-------------------------------------------------------------------------
bool FANCONTROL::SmartControl(void) {
	char obuf[256] = "";
	int i, newfanctrl = -1, levelIndex = -1, fanctrl = this->State.FanCtrl;

	if (this->PreviousMode == 1) {
		sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Change Mode from BIOS->");
		sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Smart, recalculate fan speed");
		this->Trace(obuf);
	}

	if (this->PreviousMode == 4) {
		sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Change Mode from Gorilla->");
		sprintf_s(obuf + strlen(obuf), sizeof(obuf) - strlen(obuf), "Smart, recalculate fan speed");
		this->Trace(obuf);
		obuf[0] = 0;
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

	if ((fanctrl > 7 && (fanctrl != 64 || !Lev64Norm)) || this->PreviousMode == 3 || this->PreviousMode == 1 || this->PreviousMode == 4 || this->PreviousMode == 5) {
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
			const auto& row = SmartLevels[i];
			// Zero hysteresis follows the configured temperature bands in both directions.
			// Nonzero down thresholds retain the legacy destination-row interpretation.
			bool below = row.hystDown ? MaxTemp <= row.temp - row.hystDown
				: SmartLevels[i + 1].temp != -1 && MaxTemp < SmartLevels[i + 1].temp;
			if (below && row.fan < fanctrl) {
				newfanctrl = this->SmartLevels[i].fan;
				levelIndex = i;
				break;
			}
		}
	}

	// in disengaged mode the EC crawls up from its current duty, useless in an
	// emergency; run 7 regulated until the fan is spun up, then top out on 64
	// so the crawl only covers the last few hundred rpm
	// Gorilla fork, gorilla.4: "spun up" is 4000 rpm OR one sample at level 7. An L15 Gen 3 tops out
	// at ~3490 rpm, so with 4000 alone full speed never engaged (measured 2026-10-13: 90 C at level 7).
	if (newfanctrl == 64 && !FanReadyForFull(State.FanCtrl, fan1speed, FanLevelRpm[7]))
		newfanctrl = 7;

	return (lastApply = ActuateFan(newfanctrl, this->State.FanCtrl,
		[this](int v) { return this->SetFan("Smart", v); })) != FanApply::Failed;
}

//-------------------------------------------------------------------------
//  set fan state via EC
//-------------------------------------------------------------------------
void FANCONTROL::TakeCooling(int mode) {
 coolingFault = false;
 faultReason = "none";
 noRotationSince = 0;
 monitoredLevel = -1;
 startupChecked = true;
 ModeToDialog(mode);
 CurrentMode = mode;
}

// A failed cycle must not leave a hot CPU on the firmware curve: full speed in
// Gorilla mode. False when the CPU is not hot or the write does not land.
bool FANCONTROL::HotFullSpeed() {
 if (!ActiveMode || !EcTransportAllowedHere() ||
     HottestCpu(static_cast<unsigned char>(State.Sensors[0]), packageC, packageAt, GetTickCount64()) < kHotTakeoverC ||
     !SetFan("CPU hot after a failed cycle", 64))
  return false;
 TakeCooling(4);
 hotTakeover = true;
 return true;
}

// A bad sample or a refused fan command never latches into BIOS: full speed,
// mode kept, so the next good cycle resumes. Firmware gets the fan only after
// full-speed writes have failed for kEcWriteGiveUpMs.
void FANCONTROL::FailToMax(const char* reason) {
 if (!coolingFault && !restorePending && CurrentMode >= 2 && EcTransportAllowedHere()) {
  if (!EcStallFailSafe([this, reason](int level) { return !!SetFan(reason, level); },
      GetTickCount64(), maxWriteFailingSince))
   return;
 } else if (HotFullSpeed()) {
  return;
 }
 RecoverCooling(reason);
}

void FANCONTROL::HandleStalledSample() {
	// A latched fault, or a machine where fixed levels are refused, keeps the
	// firmware handback.
	if (coolingFault || !EcTransportAllowedHere()) {
  if (!HotFullSpeed()) RecoverCooling("EC sample failed");
		return;
	}
	if (CurrentMode < 2) return; // BIOS mode: firmware already has the fan
	if (EcStallFailSafe([this](int level) {
		    const bool landed = SetFan("EC stall", level);
		    if (landed) startupChecked = true; // this engine now owns the level
		    return landed;
	    }, GetTickCount64(), stallWriteFailingSince))
		RecoverCooling("EC reads and writes failing");
}

void FANCONTROL::RecoverCooling(const char* reason, bool urgent) {
	if (!coolingFault) {
		if (strcmp(faultReason, "none") == 0) faultReason = reason;
		Trace(faultReason);
		if (!urgent) restorePending = true;
	}
	coolingFault = true;
	ModeToDialog(1);
	CurrentMode = 1;
	// Suspend and lid handbacks are urgent: they always write.
	const ULONGLONG now = GetTickCount64();
	const bool attempt = urgent || biosConfirmed || HandbackDue(handbackTries, handbackAt, now);
	if (attempt) {
		biosConfirmed = SetFan("Safety handback", 0x80);
		handbackTries = biosConfirmed ? 0 : handbackTries + 1;
		handbackAt = now;
	}
	FCSHARED* shared = SharedState();
	if (shared) {
		shared->mode = 1;
		LastCmdSeq = shared->cmdSeq;
		shared->packageC = -1;
		shared->packageAt = 0;
		shared->fanCtrl = static_cast<unsigned char>(State.FanCtrl);
		shared->ackSeq = shared->cmdSeq;
		::InterlockedIncrement(&shared->stateSeq);
	}
	if (attempt)
		Trace(biosConfirmed ? "Safety fault: BIOS handback verified; resumes on good samples"
			: handbackTries < kHandbackFastTries ? "Safety fault: BIOS handback unconfirmed; retry on next sample"
			: "Safety fault: BIOS handback unconfirmed; retry once a minute");
}

// Record active control before a fixed-level write. CREATE_NEW distinguishes a
// prior engine's interrupted session. Only verified firmware handback clears it.
bool FANCONTROL::ChangeControlMarker(bool claim) {
	char dir[MAX_PATH], path[MAX_PATH];
	DWORD n = GetEnvironmentVariableA("ProgramData", dir, sizeof(dir));
	if (!n || n >= sizeof(dir) || strlen(dir) + sizeof("\\TPFanControl\\active-control.lock") > MAX_PATH)
		return false;
	strcat_s(dir, "\\TPFanControl");
	if (!CreateDirectoryA(dir, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
	sprintf_s(path, "%s\\active-control.lock", dir);
	if (claim) {
		if (controlMarked) return true;
		HANDLE marker = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW,
			FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, NULL);
		if (marker == INVALID_HANDLE_VALUE) return false;
		DWORD written = 0;
		const char msg[] = "fixed fan control pending firmware handback\r\n";
		bool saved = WriteFile(marker, msg, sizeof(msg)-1, &written, NULL)
			&& written == sizeof(msg)-1 && FlushFileBuffers(marker);
		CloseHandle(marker);
		controlMarked = saved;
		return saved;
	}
	if (!DeleteFileA(path) && GetLastError() != ERROR_FILE_NOT_FOUND) return false;
	controlMarked = false;
	return true;
}

bool FANCONTROL::SelectFanBank(char bank) {
	if (SingleFan) return true;
	char current, observed;
	if (!ReadByteFromEC(TP_ECOFFSET_FAN_SWITCH, &current)) return false;
	char selected = (current & ~1) | (bank & 1);
	if (current == selected) return true;
	return WriteByteToEC(TP_ECOFFSET_FAN_SWITCH, selected)
		&& ReadByteFromEC(TP_ECOFFSET_FAN_SWITCH, &observed) && observed == selected;
}

bool FANCONTROL::SetFan(const char* source, int fanctrl, bool final) {
	char obuf[256] = "",
		 obuf2[256],
		 datebuf[128];
	int ok = 0;
	char* p = obuf;

	if (g_clientMode || ((coolingFault || isPowerSuspendState || m_needClose) && fanctrl != 0x80))
		return false;
	if (fanctrl != 0x80 && fanctrl != 64 && (fanctrl < 0 || fanctrl > 7))
		return false;

	if (this->FanBeepFreq && this->FanBeepDura)
		::Beep(this->FanBeepFreq, this->FanBeepDura);

	this->CurrentDateTimeLocalized(datebuf, sizeof(datebuf));

	p += sprintf_s(p, sizeof(obuf) - (p - obuf), "%s: Set fan control to 0x%02x, ", source, fanctrl);
	if (this->SmartLevels2[0].temp2 != 0 && strcmp(source, "Smart") == 0) // fix: was pointer compare
		p += sprintf_s(p, sizeof(obuf) - (p - obuf), "Mode %d, ", this->IndSmartLevel == 1 ? 2 : 1);
	p += sprintf_s(p, sizeof(obuf) - (p - obuf), "Result: ");

	if (this->ActiveMode && !this->FinalSeen) {
		if (fanctrl != 0x80 && !ChangeControlMarker(true))
			return false;
		if (!this->LockECAccess()) return false;

		// A failed select must stop the transaction before a level is written.
		auto applyLevel = [&](char bank) -> bool {
			if (!SelectFanBank(bank))
				return false;
			if (!this->WriteByteToEC(TP_ECOFFSET_FAN, fanctrl))
				return false;
			::Sleep(100);
			char observed = 0;
			return this->ReadByteFromEC(TP_ECOFFSET_FAN, &observed)
				&& static_cast<unsigned char>(observed) == fanctrl;
		};
		ok = applyLevel(TP_ECVALUE_SELFAN1);
		if (!SingleFan && (ok || fanctrl == 0x80)) {
			// Even when fan 1 failed, attempt handback on both banks.
			bool secondOk = applyLevel(TP_ECVALUE_SELFAN2);
			ok = secondOk && ok;
		}
		if (ok)
			this->State.FanCtrl = static_cast<char>(fanctrl);
		biosConfirmed = ok && fanctrl == 0x80;
		if (ok) handbackTries = 0;

		this->FreeECAccess();
		if (biosConfirmed && !ChangeControlMarker(false)) {
			Trace("Could not clear active-control marker after firmware handback");
			ok = false;
		}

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

	// Timer 1 supplies the next sample. A failed command must not queue itself.

	return ok;
}

bool FANCONTROL::SetHdw(const char* source, int hdwctrl, int HdwOffset, int AnyWayBit) {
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
	if (smp1->FanCtrl != smp2->FanCtrl) return false;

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
		if (this->EcAccess.Lock(100)) return TRUE;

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
bool FANCONTROL::ReadEcStatus(FCSTATE* pfcstate) {
	FCSTATE sample1{}, sample2{};
	if (pfcstate == NULL) {
		this->Trace("ReadEcStatus: pfcstate is null");
		return false;
	}

	// Reading the EC can be erratic, so two raw samples must agree. The mutex is
	// released between attempts so a suspend or close handback can take it.
	const bool ok = RetryEcSample(
		[&] {
			if (!this->LockECAccess()) return false;
			const bool good = this->ReadEcRaw(&sample1) && this->ReadEcRaw(&sample2) &&
				this->SampleMatch(&sample1, &sample2);
			this->FreeECAccess();
			return good;
		},
		[] { return GetTickCount64(); },
		[](unsigned long long ms) { ::Sleep(static_cast<DWORD>(ms)); },
		[this] { return this->isPowerSuspendState || this->m_needClose; });
	if (ok) {
		memcpy(pfcstate, &sample2, sizeof(*pfcstate));
		return TRUE;
	}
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
	if (!SelectFanBank(TP_ECVALUE_SELFAN1)) {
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
		if (!SelectFanBank(TP_ECVALUE_SELFAN2)) {
			this->Trace("failed to select Fan 2 in EC");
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
		pfcstate->Fan2SpeedLo = pfcstate->Fan1SpeedLo;
		pfcstate->Fan2SpeedHi = pfcstate->Fan1SpeedHi;
	}

	pfcstate->ecAt = GetTickCount64();
	// Get Sensors finally

	int i, idxtemp, ok = TRUE;

	memset(pfcstate->Sensors, 0, sizeof(pfcstate->Sensors));

	if (!this->UseTWR) {

		idxtemp = 0;

		for (i = 0; i < 8; i++) {    // temp sensors 0x78 - 0x7f
			pfcstate->SensorAddr[idxtemp] = TP_ECOFFSET_TEMP0 + i;

			pfcstate->SensorName[idxtemp] = this->gSensorNames[idxtemp];

			if (ReadByteFromEC(TP_ECOFFSET_TEMP0 + i, &pfcstate->Sensors[idxtemp])) {
				// Keep raw sensor bytes for validity and emergency checks.
			}
			else {
				this->Trace("failed to read a TEMP0 byte from EC");
				return false;
			}

			idxtemp++;
		}

		for (i = 0; i < 4; i++) {    // temp sensors 0xC0 - 0xC4
			pfcstate->SensorAddr[idxtemp] = TP_ECOFFSET_TEMP1 + i;

			pfcstate->SensorName[idxtemp] = "n/a";

			if (!this->NoExtSensor) {
				pfcstate->SensorName[idxtemp] = this->gSensorNames[idxtemp];

				if (ReadByteFromEC(TP_ECOFFSET_TEMP1 + i, &pfcstate->Sensors[idxtemp])) {
					// Keep raw sensor bytes for validity and emergency checks.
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
		// the TWR mailbox lives outside the ports the PawnIO module exposes
		if (!PortAccess_AllowsPort(0x1610)) {
			this->Trace("UseTWR needs a port backend that reaches 0x1600-0x161f, use TVicPort or disable UseTWR");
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
