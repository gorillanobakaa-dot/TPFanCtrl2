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
