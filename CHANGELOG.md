# Changelog

## v1.0.1 — 2026-12-03

- Two DLL variants per release (each packaged as its own zip):
  - `ets2_coach_hook.dll`: backward-compatible v1.0.0 behavior (job-failure
    bypass only; overturn physics unchanged).
  - `ets2_coach_hook_normal_overturn.dll`: experimental normal-overturn variant;
    additionally disables the coach auto-right assist with three independent,
    fail-safe physics patches.
- Added physics patch locators/validators for:
  - initialization assist (`mov dl,1 → mov dl,0`, bus/heavy branch);
  - per-frame bus righting force (`jne → jmp` skip);
  - one `g_suspension_auto_reset` gate (`je → jmp` skip).
- Added `tests/test_physics_patches.py`; all offline cases pass.
- Updated install/uninstall/status scripts with `-Variant original|normal`.
- Version strings/logs now report `version=1.0.1` and `variant=...`.
- Default DLL remains the stable option; normal-overturn is marked experimental
  until in-game confirmation.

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
