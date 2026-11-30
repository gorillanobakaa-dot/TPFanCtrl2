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
