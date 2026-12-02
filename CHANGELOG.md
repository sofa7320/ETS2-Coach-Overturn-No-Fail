# Changelog

## v1.0.0 — 2026-12-03

- Initial public release.
- Target: Euro Truck Simulator 2 1.62.3.3
  (`eurotrucks2.exe` SHA-256 `055EC5343D53BD427DE54B06ECA74937F0D348DBB0C5D71862EDDDCF45E2DB66`).
- SCS SDK plugin DLL auto-loaded from `bin\win_x64\plugins`.
- In-memory 1-byte patch: `0x74` (`je`) → `0xEB` (`jmp`) at RVA `0x5AC0BF`.
- Semantic locator: unique overturn string reference + `cmp/je` + failure block
  validation + exact 9-byte signature + uniqueness check.
- Fail-safe: no writes when the target build cannot be verified.
- Logs to `ets2_coach_hook.log` next to the DLL; `.off` kill switch.
- Offline unit tests cover patch, idempotency, pre-patched image, missing string,
  broken failure block, semantic fallback, and garbage image.
- Verified in-game: overturning a coach no longer fails the job.
