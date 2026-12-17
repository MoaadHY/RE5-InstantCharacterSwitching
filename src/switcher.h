#pragma once

#include "config.h"

namespace CharSwitch::Switcher
{
    void Init(const Config& config);
    void OnFrame();
    void DumpWorldState(const char* tag);
    std::uint32_t SwitchCount();
}
