// User-mode test DLL for the production TVicPort adapter. No device or kernel
// driver is opened. The service runs against this DLL only in a disposable VM.
#include <windows.h>
#include <cstdio>

static unsigned char command, address, fanSelect;
static unsigned char level[2] = {0x80, 0x80}; // per fan bank (register 0x31)
static bool needAddress, ready;
static int cpu = 40, stalled = 0, rejectFixed = 0, rejectBios = 0, otherSensor = 0, busy = 0, hang = 0, rejectSecond = 0;
static unsigned readyPolls;

static void loadSample() {
    FILE* f = nullptr;
    if (fopen_s(&f, "scenario.txt", "r") == 0) {
        int t, stall, fixed, bios, other = 0, ecBusy = 0, stuck = 0, second = 0;
        if (fscanf_s(f, "%d%d%d%d%d%d%d%d", &t, &stall, &fixed, &bios, &other, &ecBusy, &stuck, &second) >= 4) {
            cpu = t; stalled = stall; rejectFixed = fixed; rejectBios = bios; otherSensor = other; busy = ecBusy; hang = stuck; rejectSecond = second;
        }
        fclose(f);
    }
}

static void record(unsigned requested, unsigned observed) {
    FILE* f = nullptr;
    if (fopen_s(&f, "register-writes.csv", "a") == 0) {
        fprintf(f, "%llu,0x%02x,0x%02x,0x%02x,%d\n",
                GetTickCount64(), address, requested, observed, cpu);
        fclose(f);
    }
}

extern "C" BOOL __stdcall OpenTVicPort() { return TRUE; }
extern "C" void __stdcall CloseTVicPort() {}
extern "C" unsigned char __stdcall ReadPort(unsigned short port) {
    if (port == 0x66) {
        static ULONGLONG checked;
        if (GetTickCount64() - checked >= 100) { checked = GetTickCount64(); loadSample(); }
        if (hang) Sleep(INFINITE); // a worker stuck inside the driver call
        if (busy) return 0x02; // input buffer full: the EC accepts nothing
        if (ready && readyPolls) { --readyPolls; return 0; }
        return ready ? 1 : 0;
    }
    if (port != 0x62 || !ready) return 0xff;
    ready = false;
    static const int speeds[] = {0,1765,2183,2588,2788,2986,3182,3488};
    const unsigned char now = level[fanSelect & 1];
    int rpm = stalled ? 0 : now <= 7 ? speeds[now] : now == 64 ? 4518 : 2400;
    switch (address) {
    case 0x2f: loadSample(); return level[fanSelect & 1];
    case 0x31: return fanSelect;
    case 0x78: return static_cast<unsigned char>(cpu);
    case 0x79: return static_cast<unsigned char>(otherSensor);
    case 0x84: return static_cast<unsigned char>(rpm);
    case 0x85: return static_cast<unsigned char>(rpm >> 8);
    default: return 0;
    }
}

extern "C" void __stdcall WritePort(unsigned short port, unsigned char byte) {
    if (port == 0x66) { command = byte; needAddress = true; return; }
    if (port != 0x62) return;
    if (needAddress) {
        address = byte; needAddress = false;
        ready = command == 0x80;
        readyPolls = 1;
    } else if (command == 0x81) {
        if (address == 0x31) fanSelect = byte;
        if (address == 0x2f) {
            loadSample();
            const bool second = rejectSecond && (fanSelect & 1) && byte != 128;
            if (!second && !(byte == 128 ? rejectBios : rejectFixed)) level[fanSelect & 1] = byte;
        }
        record(byte, address == 0x31 ? fanSelect : level[fanSelect & 1]);
    }
}
