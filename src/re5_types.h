#pragma once

// Minimal MT Framework 1.4 / Resident Evil 5 (Steam v1.2.0 / Jan 2023, x86)
// memory layouts and RVAs used by RE5 Character Switch.
// All RVAs are relative to the re5dx9.exe image base (typically 0x400000).

#include <Windows.h>

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace RE5
{
    inline constexpr std::uint32_t kExpectedTimeDateStamp = 0x63E9CE00u; // Steam 2023 Gold Edition

    inline std::uintptr_t ImageBase()
    {
        static const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        return base;
    }

    inline std::uint32_t ImageTimeDateStamp()
    {
        const auto base = ImageBase();
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
        return nt->FileHeader.TimeDateStamp;
    }

    template <class T>
    T& FieldAt(void* obj, std::uintptr_t offset)
    {
        return *reinterpret_cast<T*>(reinterpret_cast<std::uintptr_t>(obj) + offset);
    }

    template <class T>
    const T& FieldAt(const void* obj, std::uintptr_t offset)
    {
        return *reinterpret_cast<const T*>(reinterpret_cast<std::uintptr_t>(obj) + offset);
    }

    template <class T>
    T* ReadSingletonPtr(std::uintptr_t rva)
    {
        return *reinterpret_cast<T* const*>(ImageBase() + rva);
    }

    struct Vec3
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
    };

    // Runtime RVAs for Steam 2023 re5dx9.exe.
    namespace RVA
    {
        inline constexpr std::uintptr_t sMainSingleton = 0xE340A4;
        inline constexpr std::uintptr_t sUnitSingleton = 0xE340B0;
        inline constexpr std::uintptr_t sCameraSingleton = 0xE3457C;
        inline constexpr std::uintptr_t sPadSingleton = 0xE49C40;
        inline constexpr std::uintptr_t sSoundNSingleton = 0xE49C60;
        inline constexpr std::uintptr_t sActionButtonSingleton = 0xDB1794;
        inline constexpr std::uintptr_t sEventPlayerSingleton = 0xDB2018;
        inline constexpr std::uintptr_t sInfoManSingleton = 0xDB2158;
        inline constexpr std::uintptr_t sPlayerSingleton = 0xDB27DC;
        inline constexpr std::uintptr_t MtDTIRoot = 0xDAF714;
        inline constexpr std::uintptr_t cPlItemCtrlIsOpen = 0x869BF0; // bool __thiscall cPlItemCtrl::IsOpen()
        inline constexpr std::uintptr_t cPadSetPadNo = 0x86DCF0;      // void __thiscall cPad::SetPadNo(uint32_t padNo)
    }

    // MT Framework dynamic type info node (0x24 bytes).
    struct MtDTI
    {
        void* vtbl;              // 0x00
        const char* name;        // 0x04
        const MtDTI* next;       // 0x08
        const MtDTI* child;      // 0x0C
        const MtDTI* parent;     // 0x10
        const MtDTI* link;       // 0x14
        std::uint32_t unk18;     // 0x18
        std::uint32_t sizeFlags; // 0x1C
        std::uint32_t id;        // 0x20

        std::uint32_t Size() const { return sizeFlags & 0x7FFFFFu; }

        bool IsKindOf(const MtDTI* target) const
        {
            for (const MtDTI* cur = this; cur; cur = cur->parent)
            {
                if (cur == target)
                {
                    return true;
                }
            }
            return false;
        }

        static const MtDTI* Root()
        {
            return reinterpret_cast<const MtDTI*>(ImageBase() + RVA::MtDTIRoot);
        }

        static const MtDTI* Find(std::string_view className)
        {
            std::vector<const MtDTI*> stack;
            if (const auto* root = Root())
            {
                stack.push_back(root);
            }
            while (!stack.empty())
            {
                const MtDTI* dti = stack.back();
                stack.pop_back();
                if (dti->name && className == dti->name)
                {
                    return dti;
                }
                for (const MtDTI* c = dti->child; c; c = c->next)
                {
                    stack.push_back(c);
                }
            }
            return nullptr;
        }
    };
    static_assert(sizeof(MtDTI) == 0x24);

    // Base class of MT Framework reflected objects. Vtable slot 4 returns const MtDTI*.
    struct MtObject
    {
        void** vtbl;

        const MtDTI* GetDTI() const
        {
            using GetDtiFn = const MtDTI*(__thiscall*)(const MtObject*);
            return reinterpret_cast<GetDtiFn>(vtbl[4])(this);
        }

        bool IsKindOf(const MtDTI* target) const
        {
            if (!target)
            {
                return false;
            }
            const auto* dti = GetDTI();
            return dti && dti->IsKindOf(target);
        }
    };

    // Base class for all world/UI/camera/intel entities updated by sUnit.
    struct cUnit : MtObject
    {
        std::uint32_t unk04; // 0x04
        cUnit* next;         // 0x08
        cUnit* prev;         // 0x0C
        float deltaTime;     // 0x10
        std::uint32_t rno;   // 0x14
    };
    static_assert(offsetof(cUnit, next) == 0x08);

    // sMain / sBioMain: main loop system. Vtable slot 6 runs once per frame on the main thread.
    struct sMain : MtObject
    {
        static constexpr std::size_t kVFuncUpdate = 6;

        static sMain* Get() { return ReadSingletonPtr<sMain>(RVA::sMainSingleton); }

        float& GlobalSpeed() { return FieldAt<float>(this, 0x74); }
        bool& MenuActive() { return FieldAt<bool>(this, 0x10428); }
        MtObject* GameSysRaw() { return FieldAt<MtObject*>(this, 0x1042C); }
        std::uint32_t& SystemFlag() { return FieldAt<std::uint32_t>(this, 0x10434); }
        std::uint32_t& StatusFlag() { return FieldAt<std::uint32_t>(this, 0x10438); }
        std::uint32_t& StopMix() { return FieldAt<std::uint32_t>(this, 0x1043C); }
        std::uint32_t& StopSys() { return FieldAt<std::uint32_t>(this, 0x10440); }
        std::uint32_t& StopMes() { return FieldAt<std::uint32_t>(this, 0x10444); }
        std::uint32_t& StopEvent() { return FieldAt<std::uint32_t>(this, 0x10448); }
    };

    // cGameSys: match/session state (sMain + 0x1042C). Note: points into .text on the title screen.
    struct cGameSys : MtObject
    {
        static cGameSys* Get()
        {
            static const MtDTI* dti = MtDTI::Find("cGameSys");
            auto* main = sMain::Get();
            if (!main || !dti)
            {
                return nullptr;
            }
            auto* raw = main->GameSysRaw();
            return (raw && raw->IsKindOf(dti)) ? static_cast<cGameSys*>(raw) : nullptr;
        }

        std::int32_t& GameMode() { return FieldAt<std::int32_t>(this, 0x58); }
        std::uint32_t& PlayerActiveMask() { return FieldAt<std::uint32_t>(this, 0x478); }
        std::uint32_t& LocalPlayerMask() { return FieldAt<std::uint32_t>(this, 0x47C); }
        // Per-player control type: 0 = local human, 1 = AI partner, 2 = online partner.
        std::int32_t* PlayerTypes() { return &FieldAt<std::int32_t>(this, 0x480); }
        // Per-player local pad index (0..3 for local human players, -1 for AI/remote).
        std::int32_t* PlayerPadNos() { return &FieldAt<std::int32_t>(this, 0x490); }
        // Viewport index -> owning player index (-1 = unused). sBioCamera rebuilds its viewports whenever its own
        // ViewportPlayer table differs from this one, so both must always be written together.
        std::int32_t* PlayerScreenSlots() { return &FieldAt<std::int32_t>(this, 0x55C); }
        bool IsOnline() const { return FieldAt<bool>(this, 0x56C); }
        std::uint32_t& ReadyPlayerMask() { return FieldAt<std::uint32_t>(this, 0x57C); }
        std::int32_t& PrimaryPlayer() { return FieldAt<std::int32_t>(this, 0x5DC); }
        std::int32_t* PlayerStates() { return &FieldAt<std::int32_t>(this, 0x620); }
    };

    // uPlayer: live player entity (Chris, Sheva, Jill, Josh, etc.).
    struct uPlayer : cUnit
    {
        Vec3& Pos() { return FieldAt<Vec3>(this, 0x30); }
        std::int16_t& Hp() { return FieldAt<std::int16_t>(this, 0x1364); }
        std::int16_t& HpMax() { return FieldAt<std::int16_t>(this, 0x1366); }
        std::uint32_t& MeleeMove() { return FieldAt<std::uint32_t>(this, 0x10E0); }
        std::uint32_t& MeleeActive() { return FieldAt<std::uint32_t>(this, 0x10EC); }
        std::uint8_t& WeaponMode() { return FieldAt<std::uint8_t>(this, 0x1AF8); }
        std::uint8_t& Handedness() { return FieldAt<std::uint8_t>(this, 0x1AF9); }
        void* ItemCtrlRaw() { return FieldAt<void*>(this, 0x2654); }
        uPlayer*& Partner() { return FieldAt<uPlayer*>(this, 0x2A74); }
        std::uint32_t StatusFlags2D7C() const { return FieldAt<std::uint32_t>(this, 0x2D7C); }
        std::uint8_t& PlayerIndex() { return FieldAt<std::uint8_t>(this, 0x2D9C); }
        // 0 = local human player, 1 = AI partner, 2 = online network partner
        std::uint32_t& AIControlled() { return FieldAt<std::uint32_t>(this, 0x2DA8); }
        // Hardware pad index assigned to this player (0 = primary pad/M&K, 1/0xFF = secondary/AI).
        std::uint8_t& PadNo() { return FieldAt<std::uint8_t>(this, 0x2DB1); }

        // Virtual check used by uIdWpSlot00::CanDraw (vtbl + 0x15C) to detect non-interactive/dying player states.
        bool IsActionLockedVf87() const
        {
            using Fn = bool(__thiscall*)(const uPlayer*);
            return vtbl && vtbl[0x15C / 4] ? reinterpret_cast<Fn>(vtbl[0x15C / 4])(this) : false;
        }

        bool IsInventoryOpen()
        {
            void* ctrl = ItemCtrlRaw();
            if (!ctrl)
            {
                return false;
            }
            using Fn = bool(__thiscall*)(void*);
            return reinterpret_cast<Fn>(ImageBase() + RVA::cPlItemCtrlIsOpen)(ctrl);
        }

        // In RE5, Dying bleedout holds Hp at 1 until actual death (0).
        bool IsDyingOrDead() const { return FieldAt<std::int16_t>(this, 0x1364) <= 1; }
    };

    // sPlayer: global active player roster.
    struct sPlayer : MtObject
    {
        static constexpr std::size_t kMaxPlayers = 4;

        static sPlayer* Get() { return ReadSingletonPtr<sPlayer>(RVA::sPlayerSingleton); }

        uPlayer* GetPlayer(std::size_t index)
        {
            return index < kMaxPlayers ? (&FieldAt<uPlayer*>(this, 0x24))[index] : nullptr;
        }
        std::uint32_t PlayerCount() const { return FieldAt<std::uint32_t>(this, 0x34); }
    };

    // sUnit: owns 32 move-line linked lists of cUnit instances.
    struct sUnit : MtObject
    {
        static constexpr std::uint32_t kLineCount = 32;

        enum Line : std::uint32_t
        {
            kIntel = 5,   // uPlIntel, uEmIntel*
            kPlayer = 6,  // uPlayer
            kCamera = 8,  // uCameraCtrl / uPLCamera
            kID1 = 26,    // HUD / UI layer 1
            kID2 = 27,    // HUD / UI layer 2
        };

        struct MoveLine
        {
            void* vtbl;
            const char* name;
            std::uint32_t flags;
            cUnit* first;
            cUnit* last;
            float speed;
            std::uint32_t index;
            std::uint32_t unk1C;
        };
        static_assert(sizeof(MoveLine) == 0x20);

        static sUnit* Get() { return ReadSingletonPtr<sUnit>(RVA::sUnitSingleton); }

        MoveLine& GetLine(Line line)
        {
            return reinterpret_cast<MoveLine*>(reinterpret_cast<std::uintptr_t>(this) + 0x20)[line];
        }

        template <class Fn>
        void ForEach(Line line, Fn&& visitor)
        {
            for (cUnit* u = GetLine(line).first; u; u = u->next)
            {
                if (!visitor(u))
                {
                    return;
                }
            }
        }
    };

    // uPlIntel: per-player human/AI controller unit on sUnit::kIntel.
    struct uPlIntel : cUnit
    {
        MtObject*& Owner() { return FieldAt<MtObject*>(this, 0x18); }
        std::uint32_t& Mode() { return FieldAt<std::uint32_t>(this, 0x1C); }
        std::uint32_t& ThinkMode() { return FieldAt<std::uint32_t>(this, 0x20); }
        bool& ThinkEnableFlag() { return FieldAt<bool>(this, 0x24); }
        std::int32_t& ThinkReqNo() { return FieldAt<std::int32_t>(this, 0x28); }
        std::uint32_t& PlMode() { return FieldAt<std::uint32_t>(this, 0x210); }
        bool* ActionOn() { return &FieldAt<bool>(this, 0x224); }  // bool[512]
        bool* ActionOld() { return &FieldAt<bool>(this, 0x424); } // bool[512]
        bool& PadStop() { return FieldAt<bool>(this, 0x624); }
        Vec3& StickVecL() { return FieldAt<Vec3>(this, 0x630); }
        Vec3& StickVecR() { return FieldAt<Vec3>(this, 0x640); }
        void* EmbeddedPadRaw() { return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(this) + 0x708); }
        std::uint32_t& EmbeddedPadNo() { return FieldAt<std::uint32_t>(this, 0x718); }
        MtObject*& NpcStage() { return FieldAt<MtObject*>(this, 0x950); }
        MtObject*& NpcThink() { return FieldAt<MtObject*>(this, 0x954); }
        MtObject*& Finder() { return FieldAt<MtObject*>(this, 0x958); }
    };

    // uCameraBase / uCameraCtrl / uPLCamera on sUnit::kCamera.
    struct uCameraBase : cUnit
    {
        float& FarPlane() { return FieldAt<float>(this, 0x18); }
        float& NearPlane() { return FieldAt<float>(this, 0x1C); }
        float& Aspect() { return FieldAt<float>(this, 0x20); }
        float& Fov() { return FieldAt<float>(this, 0x24); }
        Vec3& CameraPos() { return FieldAt<Vec3>(this, 0x30); }
        Vec3& TargetPos() { return FieldAt<Vec3>(this, 0x50); }
        std::int32_t& ControlPad() { return FieldAt<std::int32_t>(this, 0xC0); }
        MtObject*& Parent() { return FieldAt<MtObject*>(this, 0x140); }
        MtObject*& Target() { return FieldAt<MtObject*>(this, 0x144); }
        std::int32_t& ParentNo() { return FieldAt<std::int32_t>(this, 0x148); }
        std::int32_t& TargetNo() { return FieldAt<std::int32_t>(this, 0x14C); }
        std::uint32_t& RefreshFlag() { return FieldAt<std::uint32_t>(this, 0x150); }
    };

    // sBioCamera (subclass of sCamera).
    struct sBioCamera : MtObject
    {
        static sBioCamera* Get() { return ReadSingletonPtr<sBioCamera>(RVA::sCameraSingleton); }

        std::uintptr_t ViewportBase() const { return reinterpret_cast<std::uintptr_t>(this) + 0x30; }
        // Maps viewport index (0..3) -> owning player index (0..3), or -1 if unused.
        // Queried by sBioCamera::0x76A1E0 (GetViewportForPlayer) for camera and all player HUD units.
        std::int32_t& ViewportPlayer(std::size_t viewportIndex) { return FieldAt<std::int32_t>(this, 0x2F68 + 4 * viewportIndex); }
        bool& ChangeViewport() { return FieldAt<bool>(this, 0x2F94); }
        // Developer override: 0 = off, 1..3 = force the screen to fixed players. Must stay 0.
        std::uint32_t& WatchCamera() { return FieldAt<std::uint32_t>(this, 0x2F98); }
        std::int32_t& CamStack() { return FieldAt<std::int32_t>(this, 0x2FAC); }
        bool& FullScreenSplitMode() { return FieldAt<bool>(this, 0x3084); }
    };

    // Raw device pad inside sBioPad (0x2C0 bytes).
    struct RawPad
    {
        void* vtbl;                 // 0x000
        std::uint8_t beFlag;        // 0x004
        std::uint8_t rno;           // 0x005
        std::int8_t padNo;          // 0x006
        std::uint8_t kind;          // 0x007
        std::uint32_t ability;      // 0x008
        std::uint32_t inputAttr;    // 0x00C
        std::uint32_t socketNo;     // 0x010
        std::uint8_t pad014[0x2AC]; // 0x014..0x2BF
    };
    static_assert(sizeof(RawPad) == 0x2C0);

    // sBioPad (subclass of sPad).
    struct sBioPad : MtObject
    {
        static sBioPad* Get() { return ReadSingletonPtr<sBioPad>(RVA::sPadSingleton); }

        bool& Active() { return FieldAt<bool>(this, 0x20); }
        RawPad& GetRawPad(std::size_t index) { return FieldAt<RawPad>(this, 0x34 + 0x2C0 * index); }
        bool& XInput() { return FieldAt<bool>(this, 0x5BC); }
        std::int16_t& KeyboardPlayerNo() { return FieldAt<std::int16_t>(this, 0x614); }
    };

    // Logical player pad embedded inside sActionButton (stride 0x2D0).
    struct cPad : MtObject
    {
        bool enable;                // 0x004
        bool enableOld;             // 0x005
        std::uint8_t pad006[0x2E];  // 0x006
        std::uint32_t on;           // 0x034
        std::uint32_t old;          // 0x038
        std::uint32_t trg;          // 0x03C
        std::uint32_t rel;          // 0x040
        std::uint8_t pad044[0x188]; // 0x044
        float stickDirL;            // 0x1CC
        float stickDirR;            // 0x1D0
        float stickPowL;            // 0x1D4
        float stickPowR;            // 0x1D8
        float triggerL;             // 0x1DC
        float triggerR;             // 0x1E0
        std::uint8_t pad1E4[0x3C];  // 0x1E4
    };
    static_assert(sizeof(cPad) == 0x220);

    struct sActionButton : MtObject
    {
        static sActionButton* Get() { return ReadSingletonPtr<sActionButton>(RVA::sActionButtonSingleton); }

        cPad& GetPad(std::size_t playerIndex) { return FieldAt<cPad>(this, 0x50 + 0x2D0 * playerIndex); }
    };

    inline void SetPadNo(void* padObj, std::uint32_t padNo)
    {
        using Fn = void(__thiscall*)(void*, std::uint32_t);
        reinterpret_cast<Fn>(ImageBase() + RVA::cPadSetPadNo)(padObj, padNo);
    }

    // sEventPlayer: cutscene / scripted event player.
    struct sEventPlayer : MtObject
    {
        static sEventPlayer* Get() { return ReadSingletonPtr<sEventPlayer>(RVA::sEventPlayerSingleton); }

        bool IsPlaying() const { return FieldAt<bool>(this, 0x20); }
        std::int32_t MainRequest() const { return FieldAt<std::int32_t>(this, 0x3C); }
    };

    // sSoundN: audio engine singleton (active 3D listener index).
    struct sSoundN : MtObject
    {
        static sSoundN* Get() { return ReadSingletonPtr<sSoundN>(RVA::sSoundNSingleton); }

        std::uint32_t& ActiveListeningIndex() { return FieldAt<std::uint32_t>(this, 0x3FDE8); }
    };

    // sInfoMan: session/chapter metadata (read-only diagnostics for bug reports).
    struct sInfoMan : MtObject
    {
        static sInfoMan* Get() { return ReadSingletonPtr<sInfoMan>(RVA::sInfoManSingleton); }

        std::uint32_t ActiveGameIndex() const { return FieldAt<std::uint32_t>(this, 0x20); }

        bool ReadChapterAndStage(std::uint32_t& outChapter, std::uint32_t& outStage) const
        {
            const std::uint32_t idx = ActiveGameIndex();
            if (idx >= 2u)
            {
                return false;
            }
            const std::uintptr_t gameInfoOffset = 0x23210u + static_cast<std::uintptr_t>(idx) * 0x5940u;
            outChapter = FieldAt<std::uint32_t>(this, gameInfoOffset + 0x41C0u);
            outStage = FieldAt<std::uint32_t>(this, gameInfoOffset + 0x41C8u);
            return true;
        }
    };
}
