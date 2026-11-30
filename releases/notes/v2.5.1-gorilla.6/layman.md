# TPFanControl 2.5.1-gorilla.6: the fan stays on when the controller stops answering

**Date:** 2026-11-30
**Previous version:** v2.5.1-gorilla.5

---

## Why This Release Exists

On the ThinkPad L15 the embedded controller can miss reads for a few seconds. The previous version could treat that as a fault.

## What You Will Notice

**A short controller stall**
- Before: A missed reading failed the cycle.
- After:  The service tries up to four times within 5 seconds.
- Affects: ThinkPad L15 users

**A longer controller stall**
- Before: The service could latch a firmware fault.
- After:  The fan is commanded to full speed and the mode is kept. Normal control resumes at the next good reading. Control returns to the laptop's firmware only after the full-speed commands have also failed for 30 seconds.
- Affects: ThinkPad L15 users

**Compile mode and restarts**
- Before: A 3 degree step measured over a slightly long cycle could be missed.
- After:  A 3 degree step counts as rising. A crashed control engine is restarted.
- Affects: Compile mode users

**ThinkPad L15 Gen 3 (type 21C3)**
- After:  Fan control through the shared ACPI ports is refused on this model; it uses the dedicated controller window.

## Deliberately Not Done

- **Forcing a real controller stall on the test laptop** was not attempted.

## Privacy & Security

Nothing new leaves the computer. The service writes timestamped temperature, fan and power readings to a daily file in ProgramData, readable by a standard user. The bundled PawnIO driver requires administrator approval at installation.

## How to Install

**Before you start:** use a Lenovo ThinkPad with x64 Windows 10 version 1809 or later. Save your settings file and the previous installer. Installation requires administrator access.

**Step 1:** Download the installer and compare its SHA-256 with the release checksum.
```
Get-FileHash .\Gorilla-TPFanControl-2.5.1-gorilla.6-Setup.exe
```

**Step 2:** Run it, approve the driver prompt if shown, then open the tray window and check that measurements are fresh.

**To go back:** Uninstall using Windows Settings, run the previous installer, and restore your saved settings.

## If Something Goes Wrong

**The fan runs at full speed and stays there.**
The controller is not being read. This is the safe state.
What to do: wait a few seconds. If it persists, restart the laptop.

## What was measured

Load test on one ThinkPad L15, 2026-11-30, source commit 8eebcc5 (before the version number change): peak processor temperature 57 C at up to 88% load; the engine chose full speed or the level-7 step on 10 of 10 hot or rising samples; the fan followed 96 of 96 decisions; no hunting. The two items under "Not verified" above still apply.
