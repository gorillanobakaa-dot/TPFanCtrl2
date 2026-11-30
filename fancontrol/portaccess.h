// --------------------------------------------------------------
//
//  Thinkpad Fan Control
//
// --------------------------------------------------------------
//
//	This program and source code is in the public domain.
//
// --------------------------------------------------------------

#ifndef __portaccess_H
#define __portaccess_H

// Backend-agnostic byte-wide port io towards the embedded controller.
//
// PawnIO (https://pawnio.eu) runs port io inside a signed sandboxed module,
// so it loads with memory integrity (HVCI) enabled.  The signed LpcThinkpadEC
// module reaches the dedicated ThinkPad EC window at 0x1600-0x161f and is tried
// first; LpcACPIEC reaches only the classic ACPI ports 0x62/0x66.  TVicPort
// reaches any port but its driver is refused by HVCI, so it remains as the
// fallback for systems without memory integrity.  All are loaded dynamically;
// none is required for the program itself to start.

enum PORTACCESS_BACKEND {
	PORTACCESS_NONE = 0,
	PORTACCESS_PAWNIO,
	PORTACCESS_TVICPORT,
};

struct IntelCoolingSample { double watts = -1; int thermal = -1, powerLimit = -1, thermalHistory = -1, coreLimitBits = -1;
	int windowsLimitFlags = -1, windowsLimitPercent = -1, reportedMHz = -1; };
IntelCoolingSample PortAccess_ReadCoolingPower();
int PortAccess_ReadIntelPackage();
// portio.cpp: hand the fan(s) back to firmware (0x80), verified; for the guardian.
bool EcFirmwareHandback(bool singleFan);
bool PortAccess_Open(void);
void PortAccess_Close(void);

PORTACCESS_BACKEND PortAccess_Backend(void);
const char* PortAccess_BackendName(void);

// false when the active backend cannot reach the port at all
bool PortAccess_AllowsPort(USHORT port);

bool PortAccess_ReadByte(USHORT port, UCHAR& value);
UCHAR PortAccess_ReadByte(USHORT port);
bool PortAccess_WriteByte(USHORT port, UCHAR value);

// the backend opens before the engine can trace, so messages queue up here
int PortAccess_InitMessageCount(void);
const char* PortAccess_InitMessage(int index);

#endif
