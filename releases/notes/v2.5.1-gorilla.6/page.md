# Gorilla TPFanControl 2.5.1-gorilla.6 for Windows

## What is this?

Gorilla TPFanControl runs the fan service on supported Lenovo ThinkPads and shows its measurements in the Windows tray.

## Should you download it?

Yes if you run an earlier Gorilla build on an L15. Choose `Gorilla-TPFanControl-2.5.1-gorilla.6-Setup.exe` for the installed Windows service, or `Gorilla-TPFanControl-2.5.1-gorilla.6-portable.zip` for the portable launchers. Both include the signed PawnIO driver installer. This release covers Windows on x64 ThinkPads.

## Why this matters

The laptop's embedded controller (the chip that drives the fan) sometimes stops answering for a few seconds. The service now retries, and if reads keep failing it runs the fan at full speed instead of declaring a firmware fault.

## Not verified

1. A real embedded-controller stall has not been reproduced on hardware with this code. The stall handling is covered by simulated-controller tests only.
2. The published binary is rebuilt after the version number changed, so it is not byte-identical to the build that passed the load test on the L15.

The annotated source patch archive covers changes since `v2.5.1-gorilla.5`.

---
# In plain language: everything in this release

This is the complete explanation, not a summary of one. Nothing below is behind a link.

<!-- plain-language track: in full, on this page -->

### Why This Release Exists

On the ThinkPad L15 the embedded controller can miss reads for a few seconds. The previous version could treat that as a fault.

### What You Will Notice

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

### Deliberately Not Done

- **Forcing a real controller stall on the test laptop** was not attempted.

### Privacy & Security

Nothing new leaves the computer. The service writes timestamped temperature, fan and power readings to a daily file in ProgramData, readable by a standard user. The bundled PawnIO driver requires administrator approval at installation.

### How to Install

**Before you start:** use a Lenovo ThinkPad with x64 Windows 10 version 1809 or later. Save your settings file and the previous installer. Installation requires administrator access.

**Step 1:** Download the installer and compare its SHA-256 with the release checksum.
```
Get-FileHash .\Gorilla-TPFanControl-2.5.1-gorilla.6-Setup.exe
```

**Step 2:** Run it, approve the driver prompt if shown, then open the tray window and check that measurements are fresh.

**To go back:** Uninstall using Windows Settings, run the previous installer, and restore your saved settings.

### If Something Goes Wrong

**The fan runs at full speed and stays there.**
The controller is not being read. This is the safe state.
What to do: wait a few seconds. If it persists, restart the laptop.

### What was measured

Load test on one ThinkPad L15, 2026-11-30, source commit 8eebcc5 (before the version number change): peak processor temperature 57 C at up to 88% load; the engine chose full speed or the level-7 step on 10 of 10 hot or rising samples; the fan followed 96 of 96 decisions; no hunting. The two items under "Not verified" above still apply.

---

# For developers: how it works, and how to check it

Written for someone who will audit, fork or change the code. It covers the same release as the plain-language part above; neither is a summary of the other.

<!-- developer track: in full, on this page -->

### Subsystem Changes

- `ectransaction.h`: `RetryEcSample`, up to four attempts within the 5 s sample validity window; the EC mutex is released between attempts; suspend and close stop retries.
- `fanpolicy.h`: `EcStallFailSafe` commands level 64 on failed reads and hands back to firmware only after writes fail for 30 s; `ActuateFan` and `FanApply` report the actuator outcome.
- Status output gains `owner`, `apply` and `fault_reason`.
- Raw ACPI-port fan control is refused on machine type 21C3 without the dedicated EC window.
- A crashed engine is restarted; `CompileTempRising` accepts a plain 3 C step.
- Pull requests 14, 15, 16 and 17.

### Test Coverage

- CI: EC transaction tests, sample-retry cases on a simulated clock, service fixtures against a simulated controller.
- Hardware: Compile-mode load test on one L15 at commit 8eebcc5, executable SHA-256 `07f7647eaf5c3d881f3e9c2154aba62c25f3d0c76406a8b6fe191bae010e764e`, PASS.
- NOT verified: the real EC-stall path on hardware; the version-bumped release binary (differs from the tested executable).

### Security Posture

No new network access or dependencies. The PawnIO driver installer is unchanged and checked against its expected SHA-256 when packed.

### Deployment

Requires x64 Windows 10 1809 or later on a Lenovo ThinkPad. Verify with `Get-FileHash`, run the installer, check `Get-Service TPFanControl` reports Running. Roll back by uninstalling and running the previous installer.

### Known Issues

- A controller that stays unreadable keeps the fan at full speed (audible by design).
