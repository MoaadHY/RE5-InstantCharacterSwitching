// Offline test: runs the switcher against a fake game image laid out like re5dx9.exe.
// Build (x86): cl /std:c++20 /EHsc /MT tests\test_switch.cpp src\switcher.cpp src\logger.cpp user32.lib
#include "../src/logger.h"
#include "../src/re5_types.h"
#include "../src/switcher.h"

#include <cstdio>
#include <cstring>

using namespace RE5;

#pragma bss_seg(".fake")
static unsigned char g_image[0x1000000]; // keeps every RVA used by the mod inside this module
#pragma bss_seg()

static int g_fail = 0;
#define CHECK(x) do { if (!(x)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

template <class T> T& Rva(std::uintptr_t rva) { return *reinterpret_cast<T*>(ImageBase() + rva); }

struct Obj { alignas(16) unsigned char mem[0x41000]; };
static const MtDTI* __fastcall DtiOf(const MtObject* o, void*) { return *reinterpret_cast<const MtDTI* const*>(o->vtbl + 0x80); }
static bool __fastcall No(void*, void*) { return false; }

static MtDTI g_dtis[16];
static void* g_vtbls[16][0x81];
static int g_dtiCount = 0;
static int AddDti(const char* name, int parent = -1)
{
    const int i = g_dtiCount++;
    g_dtis[i] = {};
    g_dtis[i].name = name;
    g_dtis[i].sizeFlags = 0x5E0;
    g_dtis[i].parent = parent >= 0 ? &g_dtis[parent] : nullptr;
    auto& root = Rva<MtDTI>(RVA::MtDTIRoot);
    g_dtis[i].next = root.child;
    root.child = &g_dtis[i];
    for (auto& f : g_vtbls[i]) f = reinterpret_cast<void*>(&No);
    g_vtbls[i][4] = reinterpret_cast<void*>(&DtiOf);
    g_vtbls[i][0x80] = &g_dtis[i];
    return i;
}
template <class T> T* Make(int dti)
{
    auto* o = static_cast<Obj*>(_aligned_malloc(sizeof(Obj), 16));
    std::memset(o, 0, sizeof(Obj));
    auto* t = reinterpret_cast<T*>(o);
    t->vtbl = g_vtbls[dti];
    return t;
}

int main()
{
    static_assert(sizeof(void*) == 4);
    CHECK(reinterpret_cast<std::uintptr_t>(g_image) - ImageBase() < 0x800000);
    DWORD old;
    const unsigned char setPadNo[] = { 0x8B, 0x44, 0x24, 0x04, 0x89, 0x41, 0x10, 0xC2, 0x04, 0x00 }; // [ecx+10h] = arg
    const unsigned char isOpen[] = { 0x31, 0xC0, 0xC3 };
    std::memcpy(&Rva<char>(RVA::cPadSetPadNo), setPadNo, sizeof(setPadNo));
    std::memcpy(&Rva<char>(RVA::cPlItemCtrlIsOpen), isOpen, sizeof(isOpen));
    VirtualProtect(&Rva<char>(RVA::cPlItemCtrlIsOpen), 0x5000, PAGE_EXECUTE_READWRITE, &old);

    const int dMisc = AddDti("misc"), dSys = AddDti("cGameSys"), dIntel = AddDti("uPlIntel"), dCam = AddDti("uCameraBase");
    const int dCtrl = AddDti("uCameraCtrl", dCam), dFilter = AddDti("uFilter"), dDof = AddDti("uDOFFilter", dFilter);
    AddDti("sCamera::Viewport");

    auto* main = Make<sMain>(dMisc); auto* sys = Make<cGameSys>(dSys); auto* units = Make<sUnit>(dMisc);
    auto* cam = Make<sBioCamera>(dMisc); auto* pad = Make<sBioPad>(dMisc); auto* act = Make<sActionButton>(dMisc);
    auto* pls = Make<sPlayer>(dMisc);
    Rva<void*>(RVA::sMainSingleton) = main; Rva<void*>(RVA::sUnitSingleton) = units; Rva<void*>(RVA::sCameraSingleton) = cam;
    Rva<void*>(RVA::sPadSingleton) = pad; Rva<void*>(RVA::sActionButtonSingleton) = act; Rva<void*>(RVA::sPlayerSingleton) = pls;
    FieldAt<void*>(main, 0x1042C) = sys;

    uPlayer* pl[2]; uPlIntel* in[2]; uCameraBase* cc[2];
    for (int i = 0; i < 2; ++i)
    {
        pl[i] = Make<uPlayer>(dMisc); in[i] = Make<uPlIntel>(dIntel); cc[i] = Make<uCameraBase>(dCtrl);
        in[i]->Owner() = pl[i]; cc[i]->Parent() = pl[i];
        FieldAt<uPlayer*>(pls, 0x24 + 4 * i) = pl[i];
    }
    in[0]->next = in[1]; cc[0]->next = cc[1];
    units->GetLine(sUnit::kIntel).first = in[0]; units->GetLine(sUnit::kCamera).first = cc[0];
    units->GetLine(static_cast<sUnit::Line>(20)).first = Make<cUnit>(dDof);
    MtObject*& vp0 = FieldAt<MtObject*>(cam, 0x34);

    auto reset = [&](std::uint32_t mask, std::uint32_t ai0, std::uint32_t ai1, int vp1) {
        FieldAt<std::uint32_t>(pls, 0x34) = 0;
        CharSwitch::Switcher::OnFrame(); // session end
        sys->LocalPlayerMask() = mask; sys->PlayerActiveMask() = 3; FieldAt<bool>(sys, 0x56C) = false;
        for (int i = 0; i < 2; ++i)
        {
            const std::uint32_t ai = i ? ai1 : ai0;
            pl[i]->Hp() = 1000; pl[i]->AIControlled() = ai; pl[i]->PadNo() = ai ? 255 : 0;
            sys->PlayerTypes()[i] = static_cast<int>(ai); sys->PlayerPadNos()[i] = ai ? -1 : 0;
        }
        const int h = ai0 ? 1 : 0;
        for (int v = 0; v < 4; ++v) sys->PlayerScreenSlots()[v] = cam->ViewportPlayer(v) = v == 0 ? h : v == 1 ? vp1 : -1;
        cam->WatchCamera() = 0; vp0 = cc[h]; pad->KeyboardPlayerNo() = static_cast<short>(h);
        FieldAt<std::uint32_t>(pls, 0x34) = 2;
    };
    CharSwitch::Config cfg; cfg.enabled = true; cfg.switchKeyVk = 0; cfg.dumpKeyVk = 0; cfg.gamepadSwitchMask = 0; cfg.cooldownMs = 0;
    CharSwitch::Log::Init(L"test_switch.log", true);
    CharSwitch::Switcher::Init(cfg);
    // One frame of the game's camera system (sBioCamera, RVA 0x36CC60): it rebuilds the viewports from the session's
    // table when they differ. steal = a script gives the screen to that player.
    int rebuilds = 0;
    auto frame = [&](int steal) {
        if (steal >= 0) sys->PlayerScreenSlots()[0] = steal;
        if (cam->WatchCamera() == 0 && cam->ViewportPlayer(0) != sys->PlayerScreenSlots()[0])
        {
            ++rebuilds;
            cam->ViewportPlayer(0) = sys->PlayerScreenSlots()[0]; vp0 = cc[cam->ViewportPlayer(0)];
        }
        const MtObject* drawn = vp0;
        CharSwitch::Switcher::OnFrame();
        return drawn;
    };
    const auto trySwitch = [&] { const auto n = CharSwitch::Switcher::SwitchCount(); CharSwitch::Switcher::RequestSwitch(); return CharSwitch::Switcher::SwitchCount() == n + 1; };

    reset(1, 0, 1, -1); frame(-1);
    CHECK(frame(1) == cc[1]);                 // before any switch the mod leaves the camera alone
    frame(0);
    CHECK(trySwitch());
    CHECK(sys->LocalPlayerMask() == 2 && pl[1]->AIControlled() == 0 && pl[0]->AIControlled() == 1 && vp0 == cc[1]);
    CHECK(in[1]->EmbeddedPadNo() == 0 && in[0]->EmbeddedPadNo() == 255);
    rebuilds = 0;
    for (int i = 0; i < 310; ++i) CHECK(frame(-1) == cc[1]);
    CHECK(rebuilds == 0 && cam->WatchCamera() == 0);
    frame(0); CHECK(frame(-1) == cc[1]);       // a script took the screen: back after one frame
    auto* cut = Make<uCameraBase>(dCtrl);
    vp0 = cut; CHECK(frame(-1) == cut);        // a scripted camera is left alone
    vp0 = cc[1]; CHECK(trySwitch()); CHECK(vp0 == cc[0] && sys->LocalPlayerMask() == 1);

    reset(2, 1, 0, -1); frame(-1);            // Desperate Escape: the human starts as player 1
    CHECK(trySwitch()); rebuilds = 0;
    for (int i = 0; i < 310; ++i) CHECK(frame(-1) == cc[0]);
    CHECK(rebuilds == 0 && sys->PlayerScreenSlots()[0] == 0);
    CHECK(trySwitch()); for (int i = 0; i < 10; ++i) CHECK(frame(-1) == cc[1]);
    CHECK(rebuilds == 0);

    reset(3, 0, 1, -1); frame(-1);            // AI partner added while two players count as local
    CHECK(trySwitch());
    CHECK(sys->LocalPlayerMask() == 3 && pl[1]->AIControlled() == 0 && vp0 == cc[1] && cam->ViewportPlayer(0) == 1);
    CHECK(frame(-1) == cc[1]); CHECK(trySwitch()); CHECK(vp0 == cc[0]);

    reset(3, 0, 0, 1); frame(-1); CHECK(!trySwitch());  // split-screen
    reset(3, 0, 1, 1); frame(-1); CHECK(!trySwitch());  // second viewport in use
    reset(3, 0, 1, -1); FieldAt<bool>(sys, 0x56C) = true; frame(-1); CHECK(!trySwitch()); // online flag
    reset(1, 0, 2, -1); frame(-1); CHECK(!trySwitch()); // online partner
    CharSwitch::Switcher::DumpWorldState("TEST");
    CharSwitch::Log::Shutdown();
    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail != 0;
}
