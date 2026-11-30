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

// Rising: 3 C between two samples, or a smaller step at that rate (3 C per 5 s).
// The plain 3 C case matters because a cycle often runs slightly over 5 s.
inline bool CompileTempRising(int temp, int last, unsigned long long elapsed) {
	if (elapsed < 1000 || elapsed > 15000 || temp <= last) return false;
	return temp - last >= 3 || (temp - last) * 5000ULL >= 3 * elapsed;
}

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
