#pragma once

inline bool FanReadyForFull(int current, int rpm, int level7Rpm) {
	if (current == 64) return true;
	if (rpm <= 0 || rpm > 0x1fff) return false;
	if (rpm >= 4000) return true;
	if (current != 7) return false;
	return level7Rpm > 0 ? rpm * 100LL >= level7Rpm * 85LL : true;
}

inline int GorillaFanLevel(int temp, int target, int floor, int current, bool hot, bool guard) {
	if (hot || guard || floor == 64 || temp >= target) return 64;
	if (current == 64 && temp > target - 2) return 64;
	if (temp >= target - 5 || ((current == 7 || current == 64) && temp > target - 7))
		return 7;
	return floor;
}

// Rising: 3 C above the previous reading, however far apart the two are (no
// division, so a zero or tiny spacing is safe), or 3 C above any reading of the
// last 5 s, which catches a climb seen in 1 C steps. 1 C sensor noise never
// counts. Reset() drops the history (mode change, sleep).
struct RiseTracker {
	static const int kept = 8;
	unsigned long long at[kept] = {};
	int temp[kept] = {};
	int count = 0;

	void Reset() { count = 0; }

	bool Sample(int t, unsigned long long now) {
		bool rising = count && t - temp[count - 1] >= 3;
		for (int i = 0; i < count; ++i)
			if (now - at[i] <= 5000 && t - temp[i] >= 3) rising = true;
		// Keep at most one reading per second; faster calls compare against it.
		if (!count || now - at[count - 1] >= 1000) {
			if (count == kept) {
				for (int i = 1; i < kept; ++i) { at[i - 1] = at[i]; temp[i - 1] = temp[i]; }
				--count;
			}
			at[count] = now;
			temp[count++] = t;
		} else if (t < temp[count - 1]) {
			temp[count - 1] = t; // a dip between two records is still a start point
		}
		return rising;
	}
};

// What one policy cycle did to the fan.
enum class FanApply { Unchanged, Applied, Failed };

// All policies actuate through this: -1 or the current level is no write.
template <class Write> FanApply ActuateFan(int want, int current, Write write) {
	if (want == -1 || want == current) return FanApply::Unchanged;
	return write(want) ? FanApply::Applied : FanApply::Failed;
}

inline const char* FanApplyName(FanApply a) {
	return a == FanApply::Applied ? "applied" : a == FanApply::Failed ? "failed" : "unchanged";
}

// EC reads failing: command full speed every cycle and keep the mode; the next
// good read resumes normal regulation. True (hand back to firmware) only once
// the full-speed writes have also failed for 30 s without one landing.
const unsigned long long kEcWriteGiveUpMs = 30000;
template <class Write>
bool EcStallFailSafe(Write write, unsigned long long now, unsigned long long& failingSince) {
	if (write(64)) {
		failingSince = 0;
		return false;
	}
	if (!failingSince) failingSince = now;
	return now - failingSince >= kEcWriteGiveUpMs;
}

// Who drives the fan. "unknown": a safety handback the EC never confirmed.
inline const char* FanOwner(bool fault, bool biosConfirmed) {
	return biosConfirmed ? "firmware" : fault ? "unknown" : "engine";
}

// An unconfirmed handback: six writes at sample pace, then one a minute. It never
// stops for good, because the fan would stay in an unknown state.
const unsigned kHandbackFastTries = 6;
const unsigned long long kHandbackSlowMs = 60000;
inline bool HandbackDue(unsigned tries, unsigned long long lastAt, unsigned long long now) {
	return tries < kHandbackFastTries || now - lastAt >= kHandbackSlowMs;
}

struct CompileDemand {
	int level;
	const char* reason;
};

inline CompileDemand CompileFanDemand(int temp, int target, bool hot, bool rising,
                                      bool guard, bool busy, int busySamples) {
	if (guard) return {64, "guard"};
	if (hot) return {64, "hot"};
	if (temp >= target) return {64, "target"};
	if (rising) return {64, "rise"};
	if (temp >= target - 10) return {7, "near"};
	if (busySamples >= 2) return {7, "busy2"};
	if (busy) return {5, "busy"};
	if (temp >= target - 20) return {5, "warm"};
	return {4, "floor"};
}

// Compile mode's timers: full speed is held at least 30 s, and the fan comes down
// one step at a time (full -> 7 -> 5 -> 4), 30 s apart. Up is always at once.
inline CompileDemand CompileFanHold(CompileDemand demand, int current, int temp, int target,
                                    bool hot, bool rising, bool guard, bool busy, bool readyForFull,
                                    unsigned long long now, unsigned long long& fullHoldUntil,
                                    unsigned long long& lastRaiseTick) {
	int want = demand.level;
	const char* why = demand.reason;

	// Without the hold a spiky load hunted: +5 C -> full, 62 C -> level 7, +8 C -> full ... every 5 s
	// (owner's log, 2026-10-13 01:50).
	if (want == 64)
		fullHoldUntil = now + 30000;
	else if (now < fullHoldUntil && temp > target - 20) {
		want = 64; why = "hold30"; }

	if (!hot && !rising && !guard) {
		if (want != 64 && current == 64 && temp > target - 3) {
			want = 64; why = "hold64"; }                // hold full speed until 3 C below target
		if (want != 64 && want < 7 && (current == 7 || current == 64) && (temp > target - 12 || busy)) {
			want = 7; why = "hold7"; }                  // hold level 7 while hot-ish or still loaded
	}
	if (want != 64 && want < 4)
		want = 4;

	if (want == 64 && !readyForFull) {
		want = 7; why = "stair"; }                      // spin up regulated first (as Smart)

	// Up at once, down only 30 s after the last raise. A build's load comes in pulses (one job ends, the next
	// starts); stepping down at once made the fan follow every pulse: 4, 5, 7, 4 ... 11 changes in a minute in the
	// bursty test (2026-10-13). Rank: levels 0-7, full speed (64) above them.
	// No exception for a cool CPU: with one (t < target - 30) a bursty load at 36-38 C went 4, 7, 4 every pulse,
	// 9 changes in a minute (2026-10-23). Holding a faster level 30 s more costs noise, never heat.
	auto rank = [](int v) { return v == 64 ? 8 : (v & 0x80 ? -1 : v); };
	if (rank(want) > rank(current))
		lastRaiseTick = now;
	else if (rank(want) < rank(current) && now - lastRaiseTick < 30000) {
		want = current; why = "holddn"; }
	else if (rank(want) < rank(current) && rank(current) >= 0) {
		// gorilla.5: down ONE step at a time. Straight from full speed to level 4 meant the next pulse of a build
		// started from 2,775 rpm (owner's log, 2026-10-27 17:20: 0x40 -> 0x04)
		int step = current == 64 ? 7 : (current >= 6 ? 5 : 4);
		if (rank(step) > rank(want)) {
			want = step; why = "stepdn"; }
		lastRaiseTick = now;                            // the next step down waits another 30 s
	}
	return {want, why};
}

// A hung engine: no completed sample for six cycles, and never less than 60 s.
inline bool EngineHung(unsigned long long lastSample, unsigned long long now, int cycleSeconds) {
	unsigned long long limit = cycleSeconds > 10 ? cycleSeconds * 6000ULL : 60000ULL;
	return now > lastSample && now - lastSample > limit;
}

// The guardian process waits this long for a heartbeat before it ends the
// engine: 30 s past the engine's own watchdog, which gets the first try.
inline unsigned long GuardianLimitMs(int cycleSeconds) {
	return (cycleSeconds > 10 ? cycleSeconds * 6000UL : 60000UL) + 30000UL;
}

inline int DecodePackageTemperature(unsigned long long target, unsigned long long status) {
	int tjMax = (target >> 16) & 0xff;
	int delta = (status >> 16) & 0x7f;
	if (!(status & (1ULL << 31)) || tjMax < 60 || tjMax > 125 || delta >= tjMax) return -1;
	return tjMax - delta;
}

inline int CoolingTemperature(int ec, int package, unsigned long long ecAt,
                              unsigned long long packageAt, unsigned long long now) {
	if (ec <= 0 || ec >= 128 || package <= 0 || package > 125 ||
	    !ecAt || !packageAt || now - ecAt > 5000 || now - packageAt > 5000) return -1;
	return ec > package ? ec : package;
}

// The firmware curve may not keep a hot CPU: at kHotTakeoverC the engine takes
// the fan in Gorilla mode. It gives it back only below kHotReturnC, and only to
// an owner who picked BIOS.
constexpr int kHotTakeoverC = 80, kHotReturnC = 70;

// Hottest plausible CPU reading; 0 when there is none.
inline int HottestCpu(int ec, int package, unsigned long long packageAt, unsigned long long now) {
 const int fromEc = ec > 0 && ec < 128 ? ec : 0;
 const int fromPackage = package > 0 && package <= 125 && packageAt && now - packageAt <= 5000 ? package : 0;
 return fromEc > fromPackage ? fromEc : fromPackage;
}

enum class HotAction { Keep, TakeOver, ReturnBios };

inline HotAction HotBios(bool inBios, int ownerMode, int hottest, bool takenOver) {
 if (inBios && hottest >= kHotTakeoverC) return HotAction::TakeOver;
 if (takenOver && ownerMode == 1 && hottest > 0 && hottest < kHotReturnC) return HotAction::ReturnBios;
 return HotAction::Keep;
}

// Board channels published in sensors-gorilla v3.0.3, win_sensors.rs.
inline const char* BoardThermalLabel(int address) {
	switch (address) {
	case 0x78: return "Processor area";
	case 0x79: return "Drive protection sensor";
	case 0x7a: return "Card slot area";
	case 0x7b: return "Graphics processor area";
	case 0x7e: return "Battery area";
	case 0xc0: return "System bus area";
	// The L15 PCI register returns status code 1; expose it in diagnostics.
	case 0xc2: return "Power supply area";
	default: return nullptr;
	}
}

inline bool BoardThermalReading(int address, int value) {
	return BoardThermalLabel(address) && value > 0 && value < 125;
}

// ThinkPad L15 Gen 3 (machine type 21C3) has a dedicated EC window separate
// from the ACPI ports. Without it, raw access would share ports 0x62/0x66 with
// ACPI firmware, so fixed fan control is refused there.
inline bool EcTransportAllowsControl(const char* productName, bool dedicatedWindow) {
	if (dedicatedWindow || !productName) return true;
	const char* type = "21C3";
	for (; *type; ++type, ++productName)
		if (*productName != *type) return true;
	return false;
}
