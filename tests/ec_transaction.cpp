#include <initializer_list>
#include "../fancontrol/ectransaction.h"
#include "../fancontrol/fanpolicy.h"
#include <cassert>
#include <cstdio>
#include <vector>

struct FakePorts {
    std::vector<uint8_t> status;
    std::vector<uint8_t> writes;
    unsigned next = 0, dataReads = 0, calls = 0, failAt = 0;
    uint64_t clock = 0;
    uint64_t now() const { return clock; }
    void pause() { ++clock; }
    bool read(uint16_t port, uint8_t& out) {
        if (++calls == failAt) return false;
        if (port == 0x66) {
            assert(!status.empty());
            out = next < status.size() ? status[next++] : status.back();
        } else {
            assert(port == 0x62);
            ++dataReads;
            out = 0x42;
        }
        return true;
    }
    bool write(uint16_t port, uint8_t byte) {
        if (++calls == failAt) return false;
        assert(port == (writes.empty() ? 0x66 : 0x62));
        writes.push_back(byte);
        return true;
    }
};

int main() {
    assert(EcTransportAllowsControl("21C3CTO1WW", true));
    assert(!EcTransportAllowsControl("21C3CTO1WW", false));
    assert(!EcTransportAllowsControl("21C3", false));
    assert(EcTransportAllowsControl("21C4CTO1WW", false));
    assert(EcTransportAllowsControl("21", false));
    assert(EcTransportAllowsControl("", false));
    assert(!FanReadyForFull(7, 0, 3488));
    assert(!FanReadyForFull(7, 1500, 3488));
    assert(FanReadyForFull(7, 3450, 3488));
    for (int target : {40, 45, 50}) {
        for (int floor : {1, 2, 3, 4, 5, 6, 7, 64}) {
            assert(GorillaFanLevel(target-7, target, floor, 7, false, false) == floor);
            assert(GorillaFanLevel(target-5, target, floor, 2, false, false) == (floor == 64 ? 64 : 7));
            assert(GorillaFanLevel(target-1, target, floor, 64, false, false) == 64);
            assert(GorillaFanLevel(target, target, floor, 2, false, false) == 64);
            assert(GorillaFanLevel(20, target, floor, 2, true, false) == 64);
            assert(GorillaFanLevel(20, target, floor, 2, false, true) == 64);
        }
    }
    // Any spacing between two readings, including the two L15 misses (40->43 and
    // 44->47 on cycles just over 5 s) that the former rate rule did not count.
    for (unsigned long long gap : {0ULL, 1ULL, 999ULL, 1000ULL, 4890ULL, 5015ULL, 5125ULL, 10000ULL,
                                   15001ULL, 20000ULL, 100000ULL, 1000000000ULL, 3000000000ULL}) {
        for (int from : {40, 44}) {
            RiseTracker up, noise, down;
            assert(!up.Sample(from, 7000));
            assert(up.Sample(from + 3, 7000 + gap));
            assert(!noise.Sample(from, 7000));
            assert(!noise.Sample(from + 1, 7000 + gap));
            assert(!down.Sample(from, 7000));
            assert(!down.Sample(from - 3, 7000 + gap));
        }
    }
    {
        // A dip between two records, then the climb back.
        RiseTracker dip;
        assert(!dip.Sample(40, 1000));
        assert(!dip.Sample(37, 1000));
        assert(dip.Sample(40, 1000));
        // Clock going backwards or wrapping: no division, no missed step.
        for (unsigned long long start : {10000ULL, ~0ULL - 10}) {
            RiseTracker odd;
            assert(!odd.Sample(40, start));
            assert(odd.Sample(43, start - 5000));
            assert(!odd.Sample(43, start + 20000));
        }
        // Flapping by 2 C and a slow climb are not a rise; the target steps cover them.
        RiseTracker flap, slow;
        for (int i = 0; i < 100; ++i) assert(!flap.Sample(40 + 2 * (i % 2), 1000 + i * 5000ULL));
        for (int i = 0; i < 20; ++i) assert(!slow.Sample(35 + i, 1000 + i * 10000ULL));
        assert(CompileFanDemand(40, 50, false, false, false, false, 0).level == 7);
        assert(CompileFanDemand(50, 50, false, false, false, false, 0).level == 64);
        // Jittered cycle, a single spike, and a gap left by rejected sensor reads.
        RiseTracker jitter;
        assert(!jitter.Sample(40, 1000));
        assert(jitter.Sample(43, 1000 + 4890));
        assert(jitter.Sample(47, 1000 + 4890 + 5125));
        assert(!jitter.Sample(46, 1000 + 4890 + 5125 + 5015));
        assert(jitter.Sample(60, 1000 + 4890 + 5125 + 5015 + 90000));
        RiseTracker climb, flicker, reset;
        assert(!climb.Sample(40, 1000));
        assert(!climb.Sample(41, 2000));
        assert(!climb.Sample(42, 3000));
        assert(climb.Sample(43, 4000));
        for (int i = 0; i < 100; ++i) assert(!flicker.Sample(40 + i % 2, 1000 + i * 500ULL));
        assert(!reset.Sample(40, 1000));
        reset.Reset();
        assert(!reset.Sample(60, 2000));
    }
    assert(CompileFanDemand(49,70,false,false,false,false,0).level == 4);
    assert(CompileFanDemand(50,70,false,false,false,false,0).level == 5);
    assert(CompileFanDemand(40,70,false,false,false,true,1).level == 5);
    assert(CompileFanDemand(40,70,false,false,false,true,2).level == 7);
    assert(CompileFanDemand(60,70,false,false,false,false,0).level == 7);
    assert(CompileFanDemand(70,70,false,false,false,false,0).level == 64);
    assert(CompileFanDemand(40,70,false,true,false,false,0).level == 64);
    assert(CompileFanDemand(40,70,false,false,true,false,0).level == 64);

    assert(DecodePackageTemperature(100ULL << 16, (1ULL << 31) | (10ULL << 16)) == 90);
    assert(DecodePackageTemperature(100ULL << 16, 10ULL << 16) == -1);
    assert(DecodePackageTemperature(0, 1ULL << 31) == -1);
    assert(CoolingTemperature(66, -1, 100, 103, 104) == -1);
    assert(CoolingTemperature(66, 70, 100, 103, 5101) == -1);
    assert(CoolingTemperature(66, 70, 6000, 103, 6001) == -1);
    // A fresh, steady sample, idle load, no hysteresis, fan already at regulated 7.
    struct Case { int ec, package, expected; };
    for (auto sample : {Case{66,66,7}, Case{66,70,64}, Case{70,66,64},
                        Case{66,71,64}, Case{86,90,64}, Case{90,86,64}}) {
        int t = CoolingTemperature(sample.ec, sample.package, 100, 103, 104);
        auto demand = CompileFanDemand(t, 70, t >= 78, false, false, false, 0);
        int command = demand.level == 64 && !FanReadyForFull(7, 3488, 3488) ? 7 : demand.level;
        std::printf("sim ec=%d ec_ms=100 package=%d package_ms=103 steer=%d cmd=%d reason=%s\n",
                    sample.ec, sample.package, t, command, demand.reason);
        assert(command == sample.expected);
    }
    uint8_t value = 0;
    FakePorts delayed{{0, 2, 0, 0, 0, 1}};
    assert(TransferEcByte(delayed, 0x66, 0x62, 0x2f, value, false, 10));
    assert(value == 0x42 && delayed.dataReads == 1 && delayed.clock == 2);
    assert((delayed.writes == std::vector<uint8_t>{0x80, 0x2f}));

    FakePorts foreignReply{{1}};
    assert(!TransferEcByte(foreignReply, 0x66, 0x62, 0x2f, value, true, 10));
    assert(foreignReply.dataReads == 0 && foreignReply.writes.empty());

    FakePorts late{{0}};
    assert(!TransferEcByte(late, 0x66, 0x62, 0x2f, value, false, 10));
    assert(late.dataReads == 0 && late.clock == 10);

    for (bool write : {false, true}) {
        FakePorts good{write ? std::vector<uint8_t>{0} : std::vector<uint8_t>{0,0,0,1}};
        value = 7;
        assert(TransferEcByte(good, 0x66, 0x62, 0x2f, value, write, 10));
        if (write) assert((good.writes == std::vector<uint8_t>{0x81, 0x2f, 7}));
        for (unsigned op = 1; op <= good.calls; ++op) {
            FakePorts failed{good.status};
            failed.failAt = op;
            value = 7;
            assert(!TransferEcByte(failed, 0x66, 0x62, 0x2f, value, write, 10));
            assert(failed.calls == op && value == 7);
        }
    }

    // Actuator outcomes and fan ownership.
    {
        int writes = 0;
        auto good = [&](int) { ++writes; return true; };
        auto bad = [&](int) { ++writes; return false; };
        assert(ActuateFan(-1, 4, bad) == FanApply::Unchanged);
        assert(ActuateFan(4, 4, bad) == FanApply::Unchanged && writes == 0);
        assert(ActuateFan(7, 4, good) == FanApply::Applied && writes == 1);
        assert(ActuateFan(64, 4, bad) == FanApply::Failed && writes == 2);
        assert(FanOwner(true, false)[0] == 'u');
        assert(FanOwner(true, true)[0] == 'f');
        assert(FanOwner(false, false)[0] == 'e');
    }

    // Sample retry: simulated clock, an EC stalled until stallEnd.
    {
        unsigned long long clock = 0, stallEnd = 0, cost = 1000;
        int attempts = 0, abortAfter = 99;
        auto attempt = [&] {
            ++attempts;
            const bool stalled = clock < stallEnd;
            clock += stalled ? cost : 10;
            return !stalled;
        };
        auto now = [&] { return clock; };
        auto pause = [&](unsigned long long ms) { clock += ms; };
        auto stop = [&] { return attempts >= abortAfter; };
        auto run = [&](unsigned long long stall, unsigned long long each, int limit) {
            clock = 0; attempts = 0; stallEnd = stall; cost = each; abortAfter = limit;
            return RetryEcSample(attempt, now, pause, stop);
        };
        assert(run(0, 1000, 99) && attempts == 1);
        assert(run(3000, 1000, 99) && attempts == 4);          // the old two tries failed here
        assert(!run(60000, 1000, 99) && clock <= 5000);        // persistent stall still fails in time
        assert(!run(60000, 10, 99) && attempts == 4);          // fast mismatches are bounded
        assert(!run(60000, 2400, 99) && attempts == 2);        // slow failures: no extra attempts
        assert(!run(60000, 1000, 1) && attempts == 1);         // suspend or close stops retries
        assert(!run(0, 1000, 0) && attempts == 0);
    }
    // Stall -> max -> recovery: reads fail, full speed is written until it
    // lands, firmware handback only after 30 s of failed writes.
    {
        unsigned long long since = 0;
        int fan = 7, writes = 0, refuse = 2;
        auto write = [&](int level) {
            if (++writes <= refuse) return false;
            fan = level;
            return true;
        };
        assert(!EcStallFailSafe(write, 1000, since) && fan == 7);
        assert(!EcStallFailSafe(write, 6000, since) && fan == 7);
        assert(!EcStallFailSafe(write, 11000, since) && fan == 64 && since == 0);
        assert(!EcStallFailSafe(write, 90000, since) && fan == 64); // long read stall, writes land
        assert(GorillaFanLevel(40, 50, 2, fan, false, false) == 2);  // good read: normal regulation

        writes = 0; refuse = 99;
        assert(!EcStallFailSafe(write, 100000, since));
        assert(!EcStallFailSafe(write, 129999, since));
        assert(EcStallFailSafe(write, 130000, since));
    }

    // Gorilla, target 50: 44 floor, 45 level 7, 50 full, and the way back down.
    assert(GorillaFanLevel(44, 50, 2, 2, false, false) == 2);
    assert(GorillaFanLevel(45, 50, 2, 2, false, false) == 7);
    assert(GorillaFanLevel(50, 50, 2, 7, false, false) == 64);
    assert(GorillaFanLevel(49, 50, 2, 64, false, false) == 64);
    assert(GorillaFanLevel(48, 50, 2, 64, false, false) == 7);
    assert(GorillaFanLevel(44, 50, 2, 7, false, false) == 7);
    assert(GorillaFanLevel(43, 50, 2, 7, false, false) == 2);

    // Unconfirmed handback: bounded pace, never abandoned.
    {
        unsigned tries = 0, early = 0;
        unsigned long long last = 0;
        for (unsigned long long now = 1000; now <= 601000; now += 5000)
            if (HandbackDue(tries, last, now)) {
                ++tries; last = now;
                if (now <= 31000) ++early;
            }
        assert(early == 6);
        assert(tries == 15); // 6 fast, then one a minute for the rest of ten minutes
        assert(!HandbackDue(6, 1000, 60999) && HandbackDue(6, 1000, 61000));
    }
	// Compile step-down on a simulated clock: full 30 s, then one step per 30 s.
	{
		unsigned long long hold = 0, raised = 0;
		auto step = [&](int want, int current, bool ready, unsigned long long now) {
			CompileDemand in = {want, "t"};
			return CompileFanHold(in, current, 55, 70, false, false, false, false, ready, now, hold, raised);
		};
		assert(step(64, 7, true, 100000).level == 64);
		assert(step(4, 64, true, 129999).level == 64);
		assert(step(4, 64, true, 130000).level == 7);
		assert(step(4, 7, true, 159999).level == 7);
		assert(step(4, 7, true, 160000).level == 5);
		assert(step(4, 5, true, 189999).level == 5);
		assert(step(4, 5, true, 190000).level == 4);
		assert(step(64, 4, false, 200000).level == 7);   // spin up before full
	}

	// Engine hang limit: six cycles, never under 60 s.
	assert(!EngineHung(1000, 61000, 5));
	assert(EngineHung(1000, 61001, 5));
	assert(!EngineHung(1000, 91000, 15));
	assert(EngineHung(1000, 91001, 15));
	assert(!EngineHung(2000, 1000, 5));
	// The guardian always allows the engine's own watchdog to act first.
	assert(GuardianLimitMs(5) == 90000);
	assert(GuardianLimitMs(15) == 120000);
	assert(EngineHung(0, GuardianLimitMs(5), 5));

	// A stale cache that still matches the other source is refused; a frozen low
	// EC value never lowers a fresh hot package value.
	assert(CoolingTemperature(60, 60, 1000, 10000, 10000) == -1);
	assert(CoolingTemperature(60, 60, 10000, 1000, 10000) == -1);
	assert(CoolingTemperature(40, 90, 10000, 10000, 10000) == 90);

	// Hot in BIOS takes over; cool stays; only an owner who chose BIOS gets it back.
	assert(HotBios(true, 1, 80, false) == HotAction::TakeOver);
	assert(HotBios(true, 4, 86, false) == HotAction::TakeOver);
	assert(HotBios(true, 1, 79, false) == HotAction::Keep);
	assert(HotBios(true, 1, 0, false) == HotAction::Keep);
	assert(HotBios(false, 1, 75, true) == HotAction::Keep);
	assert(HotBios(false, 1, 69, true) == HotAction::ReturnBios);
	assert(HotBios(false, 4, 40, true) == HotAction::Keep);
	assert(HotBios(false, 1, 0, true) == HotAction::Keep);
	assert(HottestCpu(40, 90, 10000, 10000) == 90);
	assert(HottestCpu(85, 90, 1000, 10000) == 85);
	assert(HottestCpu(0, -1, 0, 10000) == 0);
}
