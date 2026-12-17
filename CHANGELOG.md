# Changelog

## v1.0.0
- Initial public release for Resident Evil 5 (Steam Gold Edition v1.2.0 / Jan 2023, `re5dx9.exe`).
- Standalone 32-bit `version.dll` proxy with zero external mod dependencies and full compatibility with `dinput8.dll`, `xinput1_3.dll`, and `d3d9.dll` mods.
- Instant mid-game character switching between Chris and Sheva (and DLC partners) with native partner AI, camera, HUD, Pause Menu, and 9-slot Inventory support.
- Dying-state rescue switching (`AllowDyingSwitch = 1`) so players can switch to their healthy partner and revive themselves.
- Cutscene, event, menu, and special-camera safety guards plus automatic checkpoint/respawn and chapter-end state restoration.
- Keyboard/mouse (`F5`) and XInput gamepad (`LS + RS`) support, fully configurable via `RE5CharSwitch.ini`.
- Privacy-safe diagnostic logging (`RE5CharSwitch.log`) with elapsed timestamps, automatic path redaction, 256 KB session cap, co-loaded mod detection, and SEH crash recovery.
