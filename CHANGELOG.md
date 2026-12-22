# Changelog

## v1.0.3
- **Desperate Escape camera:** fixed the blurry double view after switching. The game's screen-owner table is now updated together with the camera; before, the game and the mod kept swapping between both characters' cameras whenever you started a chapter as the second character.
- The camera no longer jumps to the first character after some events while you control the second one.
- **Diagnostics:** `F6` also lists both player cameras and the active screen filters, and a short camera summary is logged after each switch.

## v1.0.2
- **Co-op & disabled-mode safety:** `UpdateSessionLifecycle()` now respects `Enabled = 0` and only restores `cGameSys`/`sBioPad` state if a single-player switch actually occurred during the session — never writing session data in split-screen or online co-op.
- **Dying-state rescue fix:** Updated Dying/dead detection to `Hp <= 1` (RE5 holds HP at `1` during Dying bleedout) so `[DYING RESCUE]` triggers reliably and switching *into* a Dying partner is properly blocked.
- **Gamepad polling & multi-slot support:** Throttled disconnected `XInputGetState` probes to 1 Hz (eliminating M&K frame-time stalls) and added automatic scanning across XInput slots `0..3`.
- **Switch & startup hardening:** Validated both `uPlIntel` controllers, `PlayerActiveMask`, and closed 9-slot inventory (`cPlItemCtrl::IsOpen`) before switching; flushed incoming AI-held inputs; avoided fighting partner-death cameras; waited for `sUnit` before hooking `sMain::Update` using `PAGE_EXECUTE_READWRITE`; tightened path redaction for paths containing spaces.

## v1.0.1
- Fixed controller switching so the newly controlled character responds immediately to sticks, aiming, shooting, menus, and inventory (swaps `uPlayer::PadNo()` and rebinds `uPlIntel`'s embedded `cPad` via `cPad::SetPadNo`).
- Changed the default controller switch button from `L3 + R3` (`0x00C0`, which triggers RE5's built-in taunt) to **`R3` / Right Stick Click** (`0x0080`), with a full XInput button reference in `RE5CharSwitch.ini`.
- Added support for renamed `re5dx9.exe` → `Launcher.exe` installs (common Steam launcher bypass) and preserved `GetLastError()` in the `version.dll` proxy.
- Hardened `sMain::Update` vtable hook installation with atomic CAS chaining for concurrent `dinput8.dll` / co-loaded mods.

## v1.0.0
- Initial public release for Resident Evil 5 (Steam Gold Edition v1.2.0 / Jan 2023, `re5dx9.exe`).
- Standalone 32-bit `version.dll` proxy with zero external mod dependencies and full compatibility with `dinput8.dll`, `xinput1_3.dll`, and `d3d9.dll` mods.
- Instant mid-game character switching between Chris and Sheva (and DLC partners) with native partner AI, camera, HUD, Pause Menu, and 9-slot Inventory support.
- Dying-state rescue switching (`AllowDyingSwitch = 1`) so players can switch to their healthy partner and revive themselves.
- Cutscene, event, menu, and special-camera safety guards plus automatic checkpoint/respawn and chapter-end state restoration.
- Keyboard/mouse (`F5`) and XInput gamepad (`LS + RS`) support, fully configurable via `RE5CharSwitch.ini`.
- Privacy-safe diagnostic logging (`RE5CharSwitch.log`) with elapsed timestamps, automatic path redaction, 256 KB session cap, co-loaded mod detection, and SEH crash recovery.
