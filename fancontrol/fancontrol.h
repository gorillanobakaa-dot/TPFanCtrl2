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
#include "fanpolicy.h"

#pragma once

#include "winstuff.h"
#include "fanpolicy.h"
#include "TaskbarTextIcon.h"

// the Gorilla build is in the title, so the owner can see which build runs (gorilla.4, 2026-10-13)
constexpr const char* FANCONTROLVERSIONS = "2.5.1-gorilla.6 Single Fan";
constexpr const char* FANCONTROLVERSIOND = "2.5.1-gorilla.6 Dual Fan";

//Pipe name format - \\.\pipe\pipename
#define g_szPipeName "\\\\.\\Pipe\\TPFanControl01"  //Name given to the pipe

#define WM__DISMISSDLG (WM_USER+5)
#define WM__GETDATA    (WM_USER+6)
#define WM__NEWDATA    (WM_USER+7)
#define WM__TASKBAR    (WM_USER+8)

#define setzero(adr, size) memset((void*)(adr), (char)0x00, (size))
#define ARRAYMAX(tab) (sizeof(tab)/sizeof((tab)[0]))
#define NULLSTRUCT    { 0, }

constexpr auto BUFFER_SIZE = 1024; // 1k
constexpr auto ACK_MESG_RECV = "Message received successfully";

// %ProgramData%/TPFanControl/watchdog.log, shared with the guardian.
void AppendWatchdogLog(const char* what);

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
			Fan1SpeedLo,
			Fan1SpeedHi,
			Fan2SpeedLo,
			Fan2SpeedHi;

		ULONGLONG ecAt;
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
	int FanSpeedLowByte;
	int ActiveMode;
	int SingleFan;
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
	int FanBeepFreq, FanBeepDura;
	int MinimizeToSysTray,
		Lev64Norm,
		IconColorFan,
		Fahrenheit,
		MinimizeOnClose,
		StartMinimized,
		NoWaitMessage,
		Runs_as_service;
	// hover colour of the custom minimise button, from CaptionHoverColor=RRGGBB
	// (Gorilla fork; Windows gives programs no way to recolour its own buttons)
	COLORREF CaptionHoverColor;
	// Gorilla mode (Gorilla fork): keep the CPU at GorillaTarget C, never run
	// below fan level GorillaFloor. FanLevelRpm = measured rpm of levels 0-7
	// and full speed (0x40), from FanLevelRpm= in the ini; 0 = not measured.
	bool packageRequired = false;
	int packageC = -1;
	ULONGLONG packageAt = 0;
	int steeringC = -1;
	int GorillaTarget;
	int GorillaFloor;
	// Compile mode (Gorilla fork, mode 5): the fan follows the LOAD and the rate of rise, not only the
	// temperature already reached; never below level 4 while the mode is on. CompileTarget= in the ini.
	int CompileTarget;
	int LoadPct;                 // CPU load of the last sample interval, 0-100 (engine side)
	int BusySamples;             // consecutive samples with LoadPct >= 60
	int LastCpuTemp;             // the previous sample's CPU reading, for the rate of rise
	// the last Compile-mode decision, written to status.txt so a test reads the engine's own reasoning
	int LastWant, LastT, LastPrev;
	unsigned CtlCalls;
	char LastWhy[16];
	unsigned long long FullHoldUntil;   // Compile: full speed, once engaged, is held until this tick (30 s)
	unsigned long long LastRaiseTick;   // Compile: when the fan last went UP; it steps down only 30 s later
	unsigned long long LastIdleT, LastKernelT, LastUserT;   // GetSystemTimes of the previous sample
	int FanLevelRpm[9];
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
	static constexpr int NUM_PIPES = 8;
	HANDLE hPipes[NUM_PIPES];
	HANDLE hLock;
	HANDLE hLockS;
	LONG LastCmdSeq;    // engine: last client command acted on
	LONG LastStateSeq;  // client: last engine publication drawn
	LONG LastTraceSeq;  // client: last engine log line mirrored
	unsigned SpeedTicks = 0;   // gorilla.5: the 500 ms timer's count; the speed line moves every 2nd tick
	BOOL Closing;
	MUTEXSEM EcAccess;
	bool m_needClose;

	char Title[128];
	char Title2[128];
	char LastTitle[128];
	char LastTooltip[128];
	char CurrentStatus[256];
	char CurrentStatuscsv[256];

	// dialog.cpp

	int CurrentModeFromDialog();

	// Gorilla fork: level menus, Gorilla mode, % labels from measured RPM
	void FillLevelCombos();                 // Manual list + Gorilla minimum list
	void SelectLevelInCombo(int comboId, int level);
	int  LevelFromCombo(int comboId);       // -1 if nothing usable is selected
	void GorillaToDialog();                 // target + minimum -> combos
	void GorillaFromDialog();               // combos -> members
	bool GorillaControl();                  // fan decision in mode 4
	bool CompileControl();                  // fan decision in mode 5 (Compile)
	void SampleLoad();                      // LoadPct from GetSystemTimes deltas
	bool GuardHold();                       // fieldkit guard runs a heavy job: full speed (gorilla.5)
	void PullFanSpeed();                    // client: the engine's latest rpm, every second
	void ShowFanSpeed();                    // the "Gorilla Fan speed" line
	void WriteStatusFile();                 // %ProgramData%\TPFanControl\status.txt, every sample, engine only

	int ShowAllFromDialog();

	void ModeToDialog(int mode) const;
	void ModeText(int mode, char* buf, size_t n) const;        // what each mode does, in plain words
	bool PlaceDescription(int mode, bool apply, int* need, int* have) const;   // fits? (pixels)
	void CheckDescriptions();                // start-up: every mode's text measured, the result logged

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

	static int _stdcall
		FANCONTROL_Thread(ULONG
			parm) \
	{ return ((FANCONTROL*)parm)->WorkThread(); }

	int WorkThread();

	// fancontrol.cpp

	bool LockECAccess();

	void FreeECAccess();

	bool SampleMatch(FCSTATE* smp1, FCSTATE* smp2);

	bool ReadEcStatus(FCSTATE* pfcstate);

	bool ReadEcRaw(FCSTATE* pfcstate);

	bool HandleData();
	bool coolingFault = false;
	bool controlMarked = false;
	bool ChangeControlMarker(bool claim);
	bool SelectFanBank(char bank);
	ULONGLONG levelSince = 0;
	int monitoredLevel = -1;
	char coolingSummary[180] = "";
	int floorBoost = 0, floorMode = 0;
	int liveTarget(int configured) const;
	const char* faultReason = "none";
	bool biosConfirmed = false;
	unsigned handbackTries = 0;
	ULONGLONG handbackAt = 0;
	FanApply lastApply = FanApply::Unchanged;
	bool startupChecked = false;
  int OwnerMode = 0;           // the mode the owner last chose
  bool hotTakeover = false;    // the engine took the fan from BIOS because the CPU was hot
  bool restorePending = false; // an interrupted session: restore OwnerMode once BIOS is verified
  void TakeCooling(int mode);
  bool HotFullSpeed();
	unsigned long long stallWriteFailingSince = 0;
	unsigned long long maxWriteFailingSince = 0;
	void FailToMax(const char* reason);
	bool discardWorkerSample = false;
	// Hang watchdog. A mitigation only: it needs this process to be schedulable
	// and killable, so it is not a firmware or driver timeout.
	HANDLE hWatchdog = NULL;
	HANDLE hWatchdogStop = NULL;
	volatile LONG64 heartbeatMs = 0;
	static DWORD WINAPI WatchdogThread(LPVOID self);
	void StartWatchdog();
	void StopWatchdog();
	HANDLE hBeat = NULL; // signalled with every heartbeat, for the guardian
	void Beat();
	void StartGuardian();
	int rawSafetyTemp = 0;
	ULONGLONG noRotationSince = 0;
	ULONGLONG lastCompileSample = 0;
	RiseTracker riseTracker;
	ULONGLONG lastLoadSample = 0;
	void RecoverCooling(const char* reason, bool urgent = false);
	void HandleStalledSample();
	static int ParseManualLevel(const char* text);

	bool SmartControl();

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
	ULONG OnEndSession();
	ULONG OnNewData(WPARAM mp1);
	ULONG OnTaskbarNotify(LPARAM mp2);

	// Shared helpers
	bool TryClose();
	void SwitchSmartLevel(int level);
	void PullSharedState();
	void SendCommand(int smart);
	void CreateAllNamedPipes();
	void WriteAllNamedPipes(const char* data);
	void CloseAllNamedPipes();

	// misc.cpp

	int ReadConfig(const char* filename);
	// Save a mode/level the user picked by hand (window, tray menu, hotkey or
	// client) as Active= and ManFanSpeed=, so it is used again after a restart.
	// Never called for the automatic 78 C revert to Smart.
	void PersistUserMode(int mode, const char* levelText);
	// Same mechanism for GorillaTarget= and GorillaFloor= (Gorilla fork).
	void PersistGorilla(int target, int floor);
	// Rewrite given KEY=VALUE lines of TPFanControl.ini in place (atomic).
	bool RewriteIniKeys(const char* const* keys, const std::string* values, int count);

	void Tracecsv(const char* textcsv);

	void Tracecsvod(const char* textcsv);

	bool IsMinimized(void) const;

	void CurrentDateTimeLocalized(char* result, size_t sizeof_result);

	void CurrentTimeLocalized(char* result, size_t sizeof_result);

	HANDLE CreateThread(int(_stdcall
		* fnct)(ULONG),
		ULONG p
	);

	// portio.cpp

	bool ReadByteFromEC(int offset, char* pdata);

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

	bool PollECByte(char offset, char* out, int expected, int timeoutMs);
};

#endif // FANCONTROL_H
