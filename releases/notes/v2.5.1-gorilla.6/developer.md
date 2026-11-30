# Developer notes: v2.5.1-gorilla.6

## Subsystem Changes

- `ectransaction.h`: `RetryEcSample`, up to four attempts within the 5 s sample validity window; the EC mutex is released between attempts; suspend and close stop retries.
- `fanpolicy.h`: `EcStallFailSafe` commands level 64 on failed reads and hands back to firmware only after writes fail for 30 s; `ActuateFan` and `FanApply` report the actuator outcome.
- Status output gains `owner`, `apply` and `fault_reason`.
- Raw ACPI-port fan control is refused on machine type 21C3 without the dedicated EC window.
- A crashed engine is restarted; `CompileTempRising` accepts a plain 3 C step.
- Pull requests 14, 15, 16 and 17.

## Test Coverage

- CI: EC transaction tests, sample-retry cases on a simulated clock, service fixtures against a simulated controller.
- Hardware: Compile-mode load test on one L15 at commit 8eebcc5, executable SHA-256 `07f7647eaf5c3d881f3e9c2154aba62c25f3d0c76406a8b6fe191bae010e764e`, PASS.
- NOT verified: the real EC-stall path on hardware; the version-bumped release binary (differs from the tested executable).

## Security Posture

No new network access or dependencies. The PawnIO driver installer is unchanged and checked against its expected SHA-256 when packed.

## Deployment

Requires x64 Windows 10 1809 or later on a Lenovo ThinkPad. Verify with `Get-FileHash`, run the installer, check `Get-Service TPFanControl` reports Running. Roll back by uninstalling and running the previous installer.

## Known Issues

- A controller that stays unreadable keeps the fan at full speed (audible by design).
