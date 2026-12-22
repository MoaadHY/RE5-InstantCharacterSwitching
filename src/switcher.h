#pragma once

#include "config.h"

namespace CharSwitch::Switcher
{
    void Init(const Config& config);
    // Switches now if it is safe; logs the reason when it is not. Main thread only.
    void RequestSwitch();
    void OnFrame();
    void DumpWorldState(const char* tag);
    std::uint32_t SwitchCount();
}
