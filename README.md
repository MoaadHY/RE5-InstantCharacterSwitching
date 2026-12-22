# RE5 Character Switch

The code is open source and can be seen in Github: https://github.com/MoaadHY/RE5-InstantCharacterSwitching

Switch between Chris and Sheva (or DLC partners) anytime mid-game in **Resident Evil 5**, similar to Resident Evil 0.

**Single-player offline only.** The mod automatically turns itself off in online co-op or split-screen.

## What it does
- Press **F5** on keyboard (or click **R3 / Right Stick** on a controller) to instantly swap control to your partner.
- Control, partner AI, camera, HUD, pause menu, and the 9-slot inventory all switch over cleanly.
- If you go into **Dying** state, you can switch to your partner to run over and revive yourself.
- Automatically blocks switching during cutscenes, menus, and vehicle/turret cameras, and resets cleanly when you reload a checkpoint or finish a chapter.

## How to install
1. Download `RE5CharacterSwitch-v1.0.3.zip` and extract it.
2. Open your Resident Evil 5 game folder (the one with `re5dx9.exe`).
3. If there is already a `version.dll` in that folder, back it up first.
4. Copy **`version.dll`** and **`RE5CharSwitch.ini`** into your Resident Evil 5 folder next to `re5dx9.exe`.
5. Start a single-player chapter and press **F5** (or **R3 / Right Stick** on controller) once both characters are spawned.

## How to uninstall
Delete `version.dll`, `RE5CharSwitch.ini`, and `RE5CharSwitch.log` from your Resident Evil 5 folder. It never edits your game files or saves.

## Changing controls & settings
Open `RE5CharSwitch.ini` in Notepad to change keys or options:
- `SwitchKey = 0x74` — Switch key (`0x74` = F5, `0x09` = Tab, `0x51` = Q, `0x56` = V).
- `GamepadSwitchMask = 0x0080` — Controller button or combo (`0x0080` = R3 / Right Stick Click, `0x0020` = Back/Select, `0x0040` = L3, `0x0300` = LB + RB, `0` = off).
- `AllowDyingSwitch = 1` — Set to `0` if you don't want to switch while Dying.
- `DumpKey = 0x75` — Key to write a debug snapshot to the log (`0x75` = F6, `0` = off).
- `EnableLog = 1` — Set to `0` to turn off logging completely.
- `VerboseLog = 0` — Set to `1` only if you're troubleshooting a bug.

## Troubleshooting
- **Console / terminal window showing `res = 1, err = 0x0000007e` on Steam launch:** This is a known Windows 10/11 bug in Capcom's `Launcher.exe` (even on vanilla RE5). To bypass it, either set your Steam Launch Options to `"<your RE5 folder>\re5dx9.exe" %COMMAND%`, or back up `Launcher.exe` and rename `re5dx9.exe` to `Launcher.exe` (this mod supports both).

## Reporting bugs
If something breaks, press **F6** when it happens (or turn on `VerboseLog = 1` and reproduce it) and share **`RE5CharSwitch.log`** from your game folder along with what chapter you were in.

The log is safe to share publicly. It doesn't store your username, Steam ID, file paths, or anything else about your PC.

## Building from source
Open `RE5CharSwitch.vcxproj` in Visual Studio 2022 (with Desktop development with C++ x86) and build **`Release | Win32`**, or run:

```text
msbuild RE5CharSwitch.vcxproj /p:Configuration=Release /p:Platform=Win32
```

Then copy `dist\version.dll` and `config\RE5CharSwitch.ini` into your Resident Evil 5 folder.

## License & disclaimer
Released under the [MIT License](LICENSE). This is a fan-made mod, not affiliated with or endorsed by Capcom. Resident Evil is a trademark of Capcom.
