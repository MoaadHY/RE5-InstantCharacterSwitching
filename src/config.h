#pragma once

#include <cstdint>
#include <filesystem>

namespace CharSwitch
{
    struct Config
    {
        bool enabled = true;
        std::uint32_t switchKeyVk = 0x74;       // VK_F5
        std::uint32_t dumpKeyVk = 0x75;         // VK_F6
        std::uint32_t gamepadSwitchMask = 0xC0; // XINPUT_GAMEPAD_LEFT_THUMB | RIGHT_THUMB
        std::uint32_t cooldownMs = 350;
        bool allowDyingSwitch = true;
        bool enableLog = true;
        bool verboseLog = false;

        std::filesystem::path baseDir;
        std::filesystem::path configPath;
        std::filesystem::path logPath;
    };

    // Loads RE5CharSwitch.ini from beside the DLL (or from RE5_CHARSWITCH_CONFIG env var).
    // Log path defaults to RE5CharSwitch.log beside the DLL (or RE5_CHARSWITCH_LOG env var).
    Config LoadConfig(void* selfModuleHandle);
}
