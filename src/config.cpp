#include "config.h"

#include <Windows.h>

#include <cstdlib>
#include <fstream>
#include <string>

namespace CharSwitch
{
    namespace
    {
        std::filesystem::path GetEnvPath(const wchar_t* name)
        {
            wchar_t buf[MAX_PATH * 4]{};
            const DWORD len = GetEnvironmentVariableW(name, buf, static_cast<DWORD>(std::size(buf)));
            if (len > 0 && len < std::size(buf))
            {
                return std::filesystem::path(buf);
            }
            return {};
        }

        std::filesystem::path GetModuleDirectory(void* moduleHandle)
        {
            wchar_t pathBuf[MAX_PATH * 4]{};
            const DWORD len = GetModuleFileNameW(static_cast<HMODULE>(moduleHandle), pathBuf, static_cast<DWORD>(std::size(pathBuf)));
            if (len == 0 || len >= std::size(pathBuf))
            {
                return std::filesystem::current_path();
            }
            return std::filesystem::path(pathBuf).parent_path();
        }

        void WriteDefaultIniIfMissing(const std::filesystem::path& iniPath)
        {
            std::error_code ec;
            if (std::filesystem::exists(iniPath, ec))
            {
                return;
            }
            std::ofstream out(iniPath, std::ios::out | std::ios::trunc);
            if (!out)
            {
                return;
            }
            out << "; RE5 Character Switch - Configuration\n"
                   "; Place this file in your Resident Evil 5 folder next to version.dll.\n"
                   ";\n"
                   "; Key codes use standard Windows Virtual-Key (VK) hex values (0 = disabled):\n"
                   ";   0x09 = Tab, 0x51 = Q, 0x56 = V, 0x74 = F5, 0x75 = F6\n"
                   ";\n"
                   "; GamepadSwitchMask uses XInput button bitmasks (0 = disabled; combine with bitwise OR):\n"
                   ";   0x0080 = R3 / RS (Right Stick Click)  [default]\n"
                   ";   0x0020 = Back / Select / View\n"
                   ";   0x0040 = L3 / LS (Left Stick Click)\n"
                   ";   0x0100 = LB / L1,  0x0200 = RB / R1,  0x0300 = LB + RB\n"
                   ";   0x00C0 = L3 + R3 (note: triggers RE5's built-in taunt)\n"
                   ";\n"
                   "; Logs contain no usernames, Steam IDs, IP addresses, or local file paths.\n\n"
                   "[General]\n"
                   "Enabled = 1\n"
                   "SwitchKey = 0x74\n"
                   "DumpKey = 0x75\n"
                   "GamepadSwitchMask = 0x0080\n"
                   "CooldownMs = 350\n"
                   "AllowDyingSwitch = 1\n"
                   "EnableLog = 1\n"
                   "VerboseLog = 0\n";
        }

        std::uint32_t ReadIniU32(const std::wstring& path, const wchar_t* section, const wchar_t* key, std::uint32_t fallback)
        {
            wchar_t buf[64]{};
            const DWORD len = GetPrivateProfileStringW(section, key, L"", buf, static_cast<DWORD>(std::size(buf)), path.c_str());
            if (len == 0)
            {
                return fallback;
            }
            wchar_t* end = nullptr;
            const unsigned long val = std::wcstoul(buf, &end, 0);
            return (end != buf) ? static_cast<std::uint32_t>(val) : fallback;
        }

        bool ReadIniBool(const std::wstring& path, const wchar_t* section, const wchar_t* key, bool fallback)
        {
            return ReadIniU32(path, section, key, fallback ? 1u : 0u) != 0u;
        }
    }

    Config LoadConfig(void* selfModuleHandle)
    {
        Config cfg;
        cfg.baseDir = GetModuleDirectory(selfModuleHandle);

        const auto envConfig = GetEnvPath(L"RE5_CHARSWITCH_CONFIG");
        cfg.configPath = envConfig.empty() ? (cfg.baseDir / L"RE5CharSwitch.ini") : envConfig;

        const auto envLog = GetEnvPath(L"RE5_CHARSWITCH_LOG");
        cfg.logPath = envLog.empty() ? (cfg.baseDir / L"RE5CharSwitch.log") : envLog;

        WriteDefaultIniIfMissing(cfg.configPath);

        const std::wstring ini = cfg.configPath.wstring();
        cfg.enabled = ReadIniBool(ini, L"General", L"Enabled", cfg.enabled);
        cfg.switchKeyVk = ReadIniU32(ini, L"General", L"SwitchKey", cfg.switchKeyVk);
        cfg.dumpKeyVk = ReadIniU32(ini, L"General", L"DumpKey", cfg.dumpKeyVk);
        cfg.gamepadSwitchMask = ReadIniU32(ini, L"General", L"GamepadSwitchMask", cfg.gamepadSwitchMask);
        cfg.cooldownMs = ReadIniU32(ini, L"General", L"CooldownMs", cfg.cooldownMs);
        cfg.allowDyingSwitch = ReadIniBool(ini, L"General", L"AllowDyingSwitch", cfg.allowDyingSwitch);
        cfg.enableLog = ReadIniBool(ini, L"General", L"EnableLog", cfg.enableLog);
        cfg.verboseLog = ReadIniBool(ini, L"General", L"VerboseLog", cfg.verboseLog);
        return cfg;
    }
}
