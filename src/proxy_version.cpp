// Standalone version.dll proxy for Resident Evil 5 (Steam v1.2.0 / Jan 2023, x86).
// Uses version.dll to avoid colliding with dinput8.dll (MTFE), xinput1_3.dll (RE5Fix / RE3Controls),
// and d3d9.dll (ReShade / DXVK). Forwards all 17 standard version.dll exports cleanly to
// %SystemRoot%\System32\version.dll (mapped to SysWOW64 for 32-bit processes) and installs a
// chain-preserving vtable hook on sMain::Update (slot 6) once the game finishes unpacking.

#include "config.h"
#include "logger.h"
#include "re5_types.h"
#include "switcher.h"

#include <Windows.h>

#include <atomic>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <string>

namespace
{
    using MainUpdateFn = void(__thiscall*)(RE5::sMain*);

    HMODULE g_selfModule = nullptr;
    HMODULE g_realVersion = nullptr;
    volatile LONG g_realInitState = 0; // 0 = uninitialized, 1 = initializing, 2 = ready

    std::atomic<bool> g_shuttingDown{ false };
    std::atomic<bool> g_faulted{ false };
    void** g_hookedVtable = nullptr;
    std::atomic<MainUpdateFn> g_origMainUpdate{ nullptr };

    std::wstring ToLowerCopy(std::wstring s)
    {
        for (auto& ch : s)
        {
            ch = static_cast<wchar_t>(std::towlower(ch));
        }
        return s;
    }

    // Classifies whether a commonly proxied DLL is loaded from Windows System32/SysWOW64 or locally
    // beside the game (indicating another mod), without ever logging any filesystem paths.
    const char* ClassifyLoadedModule(const wchar_t* dllName, const std::wstring& gameDirLower, const std::wstring& sysDirLower)
    {
        const HMODULE mod = GetModuleHandleW(dllName);
        if (!mod)
        {
            return "none";
        }
        wchar_t pathBuf[MAX_PATH * 4]{};
        const DWORD len = GetModuleFileNameW(mod, pathBuf, static_cast<DWORD>(std::size(pathBuf)));
        if (len == 0 || len >= std::size(pathBuf))
        {
            return "unknown";
        }
        std::wstring dir = ToLowerCopy(std::filesystem::path(std::wstring(pathBuf, len)).parent_path().wstring());
        if (!gameDirLower.empty() && dir == gameDirLower)
        {
            return "local-mod";
        }
        if (!sysDirLower.empty() && dir == sysDirLower)
        {
            return "system";
        }
        return "other";
    }

    void LogEnvironmentSummary(const std::filesystem::path& gameDir)
    {
        BOOL isWow64 = FALSE;
        IsWow64Process(GetCurrentProcess(), &isWow64);

        wchar_t sysDirBuf[MAX_PATH]{};
        const UINT sysLen = GetSystemDirectoryW(sysDirBuf, static_cast<UINT>(std::size(sysDirBuf)));
        const std::wstring sysDirLower = (sysLen > 0 && sysLen < std::size(sysDirBuf))
                                             ? ToLowerCopy(std::wstring(sysDirBuf, sysLen))
                                             : std::wstring{};
        const std::wstring gameDirLower = ToLowerCopy(gameDir.wstring());

        CharSwitch::Log::Info("Environment: os=Windows-{} coLoaded=[dinput8:{}, xinput1_3:{}, d3d9:{}]",
                              isWow64 ? "x64" : "x86",
                              ClassifyLoadedModule(L"dinput8.dll", gameDirLower, sysDirLower),
                              ClassifyLoadedModule(L"xinput1_3.dll", gameDirLower, sysDirLower),
                              ClassifyLoadedModule(L"d3d9.dll", gameDirLower, sysDirLower));
    }

    bool IsAddressInModule(HMODULE mod, std::uintptr_t addr, std::uintptr_t& outRva) noexcept
    {
        if (!mod)
        {
            return false;
        }
        const auto base = reinterpret_cast<std::uintptr_t>(mod);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
        const std::uintptr_t size = nt->OptionalHeader.SizeOfImage;
        if (addr >= base && addr < base + size)
        {
            outRva = addr - base;
            return true;
        }
        return false;
    }

    int CaptureExceptionFilter(EXCEPTION_POINTERS* info, DWORD& outCode, std::uintptr_t& outAddr) noexcept
    {
        if (info && info->ExceptionRecord)
        {
            outCode = info->ExceptionRecord->ExceptionCode;
            outAddr = reinterpret_cast<std::uintptr_t>(info->ExceptionRecord->ExceptionAddress);
        }
        return EXCEPTION_EXECUTE_HANDLER;
    }

    bool RunFrameSeh(DWORD& outCode, std::uintptr_t& outAddr) noexcept
    {
        __try
        {
            CharSwitch::Switcher::OnFrame();
            return true;
        }
        __except (CaptureExceptionFilter(GetExceptionInformation(), outCode, outAddr))
        {
            return false;
        }
    }

    void LogFrameFault(DWORD code, std::uintptr_t addr)
    {
        std::uintptr_t rva = 0;
        if (IsAddressInModule(g_selfModule, addr, rva))
        {
            CharSwitch::Log::Error("Unhandled exception 0x{:08X} in OnFrame (version.dll+0x{:X}). Switcher paused to protect game stability.",
                                   code, rva);
        }
        else if (IsAddressInModule(GetModuleHandleW(nullptr), addr, rva))
        {
            CharSwitch::Log::Error("Unhandled exception 0x{:08X} in OnFrame (re5dx9.exe+0x{:X}). Switcher paused to protect game stability.",
                                   code, rva);
        }
        else
        {
            CharSwitch::Log::Error("Unhandled exception 0x{:08X} in OnFrame (external module). Switcher paused to protect game stability.",
                                   code);
        }
    }

    constexpr const char* kExportNames[17] = {
        "GetFileVersionInfoA",
        "GetFileVersionInfoByHandle",
        "GetFileVersionInfoExA",
        "GetFileVersionInfoExW",
        "GetFileVersionInfoSizeA",
        "GetFileVersionInfoSizeExA",
        "GetFileVersionInfoSizeExW",
        "GetFileVersionInfoSizeW",
        "GetFileVersionInfoW",
        "VerFindFileA",
        "VerFindFileW",
        "VerInstallFileA",
        "VerInstallFileW",
        "VerLanguageNameA",
        "VerLanguageNameW",
        "VerQueryValueA",
        "VerQueryValueW",
    };

    extern "C" void* g_origExports[17] = {};

    extern "C" void __stdcall EnsureRealVersionLoaded()
    {
        const DWORD savedLastError = GetLastError();
        if (InterlockedCompareExchange(&g_realInitState, 1, 0) == 0)
        {
            wchar_t sysDir[MAX_PATH]{};
            const UINT len = GetSystemDirectoryW(sysDir, static_cast<UINT>(std::size(sysDir)));
            if (len > 0 && len < std::size(sysDir))
            {
                std::wstring fullPath(sysDir, len);
                fullPath += L"\\version.dll";
                g_realVersion = LoadLibraryW(fullPath.c_str());
                if (g_realVersion)
                {
                    for (std::size_t i = 0; i < 17; ++i)
                    {
                        g_origExports[i] = reinterpret_cast<void*>(GetProcAddress(g_realVersion, kExportNames[i]));
                    }
                }
            }
            InterlockedExchange(&g_realInitState, 2);
        }
        else
        {
            while (InterlockedCompareExchange(&g_realInitState, 2, 2) != 2)
            {
                Sleep(0);
            }
        }
        SetLastError(savedLastError);
    }

    std::uint32_t TryReadHostTimeDateStamp() noexcept
    {
        __try
        {
            return RE5::ImageTimeDateStamp();
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return 0;
        }
    }

    bool IsTargetProcessRE5()
    {
        // Support both standard re5dx9.exe and renamed copies (e.g. players who rename
        // re5dx9.exe -> Launcher.exe to bypass Capcom's broken Steam launcher).
        if (TryReadHostTimeDateStamp() == RE5::kExpectedTimeDateStamp)
        {
            return true;
        }
        wchar_t exePath[MAX_PATH * 4]{};
        const DWORD len = GetModuleFileNameW(nullptr, exePath, static_cast<DWORD>(std::size(exePath)));
        if (len == 0 || len >= std::size(exePath))
        {
            return false;
        }
        std::wstring path(exePath, len);
        const auto pos = path.find_last_of(L"\\/");
        std::wstring name = (pos == std::wstring::npos) ? path : path.substr(pos + 1);
        for (auto& ch : name)
        {
            ch = static_cast<wchar_t>(std::towlower(ch));
        }
        return name == L"re5dx9.exe";
    }

    // SEH-safe probe for fully constructed sBioMain singleton + readable vtable after runtime unpacking.
    // Waiting for sUnit ensures sBioMain's derived constructor has already installed its final vtable.
    RE5::sMain* TryReadMainSingleton() noexcept
    {
        __try
        {
            auto* main = RE5::sMain::Get();
            auto* unit = RE5::sUnit::Get();
            if (!main || !main->vtbl || !unit)
            {
                return nullptr;
            }
            volatile void* fn = main->vtbl[RE5::sMain::kVFuncUpdate];
            return fn ? main : nullptr;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return nullptr;
        }
    }

    void __fastcall HookedMainUpdate(RE5::sMain* self, void*)
    {
        if (const auto orig = g_origMainUpdate.load(std::memory_order_acquire))
        {
            orig(self);
        }
        if (!g_shuttingDown.load(std::memory_order_relaxed) && !g_faulted.load(std::memory_order_relaxed))
        {
            DWORD exCode = 0;
            std::uintptr_t exAddr = 0;
            if (!RunFrameSeh(exCode, exAddr))
            {
                g_faulted.store(true, std::memory_order_relaxed);
                LogFrameFault(exCode, exAddr);
            }
        }
    }

    bool InstallMainLoopHook(RE5::sMain* main)
    {
        void** slot = &main->vtbl[RE5::sMain::kVFuncUpdate];
        DWORD oldProtect = 0;
        // Preserve execute rights during the brief protection change in case packed code shares the page.
        if (!VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect))
        {
            return false;
        }
        // Atomically chain onto whatever is currently in the vtable slot (vanilla or another mod's hook).
        void* expected = *slot;
        while (expected != reinterpret_cast<void*>(&HookedMainUpdate))
        {
            g_origMainUpdate.store(reinterpret_cast<MainUpdateFn>(expected), std::memory_order_release);
            void* prev = InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(&HookedMainUpdate), expected);
            if (prev == expected)
            {
                break;
            }
            expected = prev;
        }
        g_hookedVtable = main->vtbl;
        VirtualProtect(slot, sizeof(void*), oldProtect, &oldProtect);
        FlushInstructionCache(GetCurrentProcess(), slot, sizeof(void*));
        return true;
    }

    void RemoveMainLoopHook()
    {
        const auto orig = g_origMainUpdate.load(std::memory_order_acquire);
        if (!g_hookedVtable || !orig)
        {
            return;
        }
        void** slot = &g_hookedVtable[RE5::sMain::kVFuncUpdate];
        DWORD oldProtect = 0;
        if (VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect))
        {
            InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(orig), reinterpret_cast<void*>(&HookedMainUpdate));
            VirtualProtect(slot, sizeof(void*), oldProtect, &oldProtect);
            FlushInstructionCache(GetCurrentProcess(), slot, sizeof(void*));
        }
        g_hookedVtable = nullptr;
        g_origMainUpdate.store(nullptr, std::memory_order_release);
    }

    DWORD WINAPI BootstrapThread(LPVOID)
    {
        const auto cfg = CharSwitch::LoadConfig(g_selfModule);
        CharSwitch::Log::Init(cfg.logPath, cfg.enableLog);

        const std::uint32_t stamp = RE5::ImageTimeDateStamp();
        const bool buildMatches = (stamp == RE5::kExpectedTimeDateStamp);
        CharSwitch::Log::Info("RE5 Character Switch v1.0.3 loaded. Game build TimeDateStamp=0x{:08X} ({})",
                              stamp, buildMatches ? "supported Steam Gold v1.2.0" : "UNSUPPORTED");
        LogEnvironmentSummary(cfg.baseDir);
        if (!buildMatches)
        {
            CharSwitch::Log::Error("Unsupported re5dx9.exe build (expected 0x{:08X}, got 0x{:08X}). Hooks disabled for safety.",
                                   RE5::kExpectedTimeDateStamp, stamp);
            return 0;
        }

        CharSwitch::Switcher::Init(cfg);

        // Wait until runtime unpacking completes and sBioMain is constructed.
        RE5::sMain* main = nullptr;
        while (!g_shuttingDown.load(std::memory_order_relaxed))
        {
            main = TryReadMainSingleton();
            if (main)
            {
                break;
            }
            Sleep(50);
        }

        if (!main || g_shuttingDown.load(std::memory_order_relaxed))
        {
            return 0;
        }

        if (InstallMainLoopHook(main))
        {
            const auto origAddr = reinterpret_cast<std::uintptr_t>(g_origMainUpdate.load(std::memory_order_acquire));
            std::uintptr_t origRva = 0;
            if (IsAddressInModule(GetModuleHandleW(nullptr), origAddr, origRva))
            {
                CharSwitch::Log::Info("Hooked sMain::Update (slot={}, origRva=0x{:X}). Ready.",
                                      RE5::sMain::kVFuncUpdate, origRva);
            }
            else
            {
                CharSwitch::Log::Info("Hooked sMain::Update (slot={}, chained onto existing mod hook). Ready.",
                                      RE5::sMain::kVFuncUpdate);
            }
        }
        else
        {
            CharSwitch::Log::Error("Failed to hook sMain::Update vtable slot.");
        }
        return 0;
    }
}

// Naked jump thunks preserve the exact stack frame and calling convention of every version.dll export.
#define DEFINE_VERSION_THUNK(Index, Name)                                         \
    extern "C" __declspec(naked) void Proxy_##Name()                              \
    {                                                                             \
        __asm { cmp dword ptr [g_origExports + (Index) * 4], 0 }                  \
        __asm { jne ready }                                                       \
        __asm { pushad }                                                          \
        __asm { pushfd }                                                          \
        __asm { call EnsureRealVersionLoaded }                                    \
        __asm { popfd }                                                           \
        __asm { popad }                                                           \
        __asm { ready: }                                                          \
        __asm { jmp dword ptr [g_origExports + (Index) * 4] }                     \
    }

DEFINE_VERSION_THUNK(0, GetFileVersionInfoA)
DEFINE_VERSION_THUNK(1, GetFileVersionInfoByHandle)
DEFINE_VERSION_THUNK(2, GetFileVersionInfoExA)
DEFINE_VERSION_THUNK(3, GetFileVersionInfoExW)
DEFINE_VERSION_THUNK(4, GetFileVersionInfoSizeA)
DEFINE_VERSION_THUNK(5, GetFileVersionInfoSizeExA)
DEFINE_VERSION_THUNK(6, GetFileVersionInfoSizeExW)
DEFINE_VERSION_THUNK(7, GetFileVersionInfoSizeW)
DEFINE_VERSION_THUNK(8, GetFileVersionInfoW)
DEFINE_VERSION_THUNK(9, VerFindFileA)
DEFINE_VERSION_THUNK(10, VerFindFileW)
DEFINE_VERSION_THUNK(11, VerInstallFileA)
DEFINE_VERSION_THUNK(12, VerInstallFileW)
DEFINE_VERSION_THUNK(13, VerLanguageNameA)
DEFINE_VERSION_THUNK(14, VerLanguageNameW)
DEFINE_VERSION_THUNK(15, VerQueryValueA)
DEFINE_VERSION_THUNK(16, VerQueryValueW)

#undef DEFINE_VERSION_THUNK

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        const DWORD savedLastError = GetLastError();
        g_selfModule = hModule;
        DisableThreadLibraryCalls(hModule);
        if (IsTargetProcessRE5())
        {
            HANDLE thread = CreateThread(nullptr, 0, &BootstrapThread, nullptr, 0, nullptr);
            if (thread)
            {
                CloseHandle(thread);
            }
        }
        SetLastError(savedLastError);
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        g_shuttingDown.store(true, std::memory_order_relaxed);
        RemoveMainLoopHook();
        CharSwitch::Log::Info("Shutting down cleanly (total switches={}).", CharSwitch::Switcher::SwitchCount());
        CharSwitch::Log::Shutdown();
        if (g_realVersion)
        {
            FreeLibrary(g_realVersion);
            g_realVersion = nullptr;
        }
    }
    return TRUE;
}
