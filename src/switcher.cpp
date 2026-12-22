#include "switcher.h"

#include "logger.h"
#include "re5_types.h"

#include <Windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace CharSwitch::Switcher
{
    namespace
    {
        struct XInputGamepadState
        {
            std::uint16_t buttons;
            std::uint8_t leftTrigger;
            std::uint8_t rightTrigger;
            std::int16_t thumbLX;
            std::int16_t thumbLY;
            std::int16_t thumbRX;
            std::int16_t thumbRY;
        };

        struct XInputState
        {
            std::uint32_t packetNumber;
            XInputGamepadState gamepad;
        };

        using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XInputState*);

        Config g_cfg{};
        DWORD g_lastSwitchTick = 0;
        std::uint32_t g_switchCount = 0;

        bool g_inMatch = false;
        bool g_didSwitchThisSession = false;
        std::int16_t g_originalKbPlayerNo = 0;
        std::uint32_t g_originalLocalMask = 0x1u;
        std::int32_t g_originalPlayerTypes[2] = {0, 1};
        std::int32_t g_originalPlayerPadNos[2] = {0, -1};
        std::int32_t g_originalScreenSlots[2] = {0, -1};
        bool g_loggedViewportResync = false;

        // Counts, for a few seconds after each switch, how often the game moved Viewport 0 off the active player.
        constexpr std::uint32_t kTraceFrames = 300;
        struct ViewportTrace
        {
            std::uint32_t framesLeft = 0;
            std::uint32_t moved = 0;
        };
        ViewportTrace g_trace{};

        // Gives the whole screen to one player, in both the session's table and the camera system's copy of it.
        void ClaimScreen(RE5::cGameSys* gameSys, RE5::sBioCamera* bioCam, std::uint32_t playerIndex)
        {
            for (std::size_t vp = 0; vp < 4; ++vp)
            {
                const std::int32_t owner = vp == 0 ? static_cast<std::int32_t>(playerIndex) : -1;
                gameSys->PlayerScreenSlots()[vp] = owner;
                bioCam->ViewportPlayer(vp) = owner;
            }
            bioCam->WatchCamera() = 0;
        }

        // Index of the player driven by the local human, or -1 when the session is not "one human + one AI".
        // LocalPlayerMask 3 is normally split-screen; it is accepted only when one of the two players is an AI
        // and no second viewport is in use (partner mods add an AI this way in The Mercenaries).
        int ActiveHumanIndex(RE5::cGameSys* gameSys, RE5::sBioCamera* bioCam, RE5::uPlayer* p0, RE5::uPlayer* p1)
        {
            const std::uint32_t mask = gameSys->LocalPlayerMask();
            if (mask == 0x1u || mask == 0x2u)
            {
                return mask == 0x1u ? 0 : 1;
            }
            if (mask != 0x3u || !bioCam || !p0 || !p1 || gameSys->IsOnline() || bioCam->ViewportPlayer(1) >= 0)
            {
                return -1;
            }
            const std::uint32_t ai0 = p0->AIControlled();
            const std::uint32_t ai1 = p1->AIControlled();
            if (ai0 == 0u && ai1 == 1u)
            {
                return 0;
            }
            return (ai0 == 1u && ai1 == 0u) ? 1 : -1;
        }

        bool IsGameWindowForeground()
        {
            const HWND fg = GetForegroundWindow();
            if (!fg)
            {
                return false;
            }
            DWORD fgPid = 0;
            GetWindowThreadProcessId(fg, &fgPid);
            return fgPid == GetCurrentProcessId();
        }

        class KeyEdgeWatcher
        {
        public:
            bool JustPressed(std::uint32_t vk)
            {
                if (vk == 0 || !IsGameWindowForeground())
                {
                    m_wasDown = false;
                    return false;
                }
                const bool down = (GetAsyncKeyState(static_cast<int>(vk)) & 0x8000) != 0;
                const bool pressed = down && !m_wasDown;
                m_wasDown = down;
                return pressed;
            }

        private:
            bool m_wasDown = false;
        };

        class GamepadComboWatcher
        {
        public:
            bool JustPressed(std::uint32_t mask)
            {
                if (mask == 0 || !IsGameWindowForeground())
                {
                    m_wasDown = false;
                    return false;
                }
                const auto fn = ResolveXInputGetState();
                if (!fn)
                {
                    return false;
                }

                XInputState state{};
                // Poll only the active connected slot per frame; when disconnected, throttle probes
                // across XInput slots 0..3 to 1 Hz to avoid XInputGetState stalls on M&K-only setups.
                if (m_connectedSlot >= 0)
                {
                    if (fn(static_cast<DWORD>(m_connectedSlot), &state) != ERROR_SUCCESS)
                    {
                        m_connectedSlot = -1;
                        m_nextProbeTick = GetTickCount64() + 1000u;
                        m_wasDown = false;
                        return false;
                    }
                }
                else
                {
                    const ULONGLONG now = GetTickCount64();
                    if (now < m_nextProbeTick)
                    {
                        m_wasDown = false;
                        return false;
                    }
                    m_nextProbeTick = now + 1000u;
                    for (DWORD slot = 0; slot < 4u; ++slot)
                    {
                        if (fn(slot, &state) == ERROR_SUCCESS)
                        {
                            m_connectedSlot = static_cast<int>(slot);
                            break;
                        }
                    }
                    if (m_connectedSlot < 0)
                    {
                        m_wasDown = false;
                        return false;
                    }
                }

                const bool down = (state.gamepad.buttons & mask) == mask;
                const bool pressed = down && !m_wasDown;
                m_wasDown = down;
                return pressed;
            }

        private:
            static XInputGetStateFn ResolveXInputGetState()
            {
                static XInputGetStateFn fn = nullptr;
                static bool resolved = false;
                if (!resolved)
                {
                    resolved = true;
                    if (HMODULE mod = GetModuleHandleW(L"xinput1_3.dll"))
                    {
                        fn = reinterpret_cast<XInputGetStateFn>(GetProcAddress(mod, "XInputGetState"));
                    }
                }
                return fn;
            }

            int m_connectedSlot = -1;
            ULONGLONG m_nextProbeTick = 0;
            bool m_wasDown = false;
        };

        const char* SafeDtiName(const RE5::MtObject* obj)
        {
            if (!obj)
            {
                return "null";
            }
            const auto* dti = obj->GetDTI();
            return (dti && dti->name) ? dti->name : "?";
        }

        std::size_t GetViewportStride()
        {
            static std::size_t cached = 0;
            if (cached == 0)
            {
                if (const auto* dti = RE5::MtDTI::Find("sCamera::Viewport"))
                {
                    if (dti->Size() >= 0x200)
                    {
                        cached = dti->Size();
                    }
                }
            }
            return cached;
        }

        RE5::MtObject*& Viewport0Camera(RE5::sBioCamera* bioCam)
        {
            auto* vp0 = reinterpret_cast<void*>(bioCam->ViewportBase());
            return RE5::FieldAt<RE5::MtObject*>(vp0, 0x04);
        }

        std::vector<RE5::uPlIntel*> CollectPlayerIntels()
        {
            std::vector<RE5::uPlIntel*> result;
            static const RE5::MtDTI* plIntelDti = RE5::MtDTI::Find("uPlIntel");
            auto* units = RE5::sUnit::Get();
            if (!units || !plIntelDti)
            {
                return result;
            }
            units->ForEach(RE5::sUnit::kIntel,
                           [&](RE5::cUnit* unit)
                           {
                               if (unit && unit->IsKindOf(plIntelDti))
                               {
                                   result.push_back(static_cast<RE5::uPlIntel*>(unit));
                               }
                               return true;
                           });
            return result;
        }

        RE5::uPlIntel* FindIntelForPlayer(const std::vector<RE5::uPlIntel*>& intels, RE5::uPlayer* player)
        {
            for (auto* intel : intels)
            {
                if (intel && intel->Owner() == player)
                {
                    return intel;
                }
            }
            return nullptr;
        }

        void FindPlayerCameras(RE5::uPlayer* p0, RE5::uPlayer* p1, RE5::uCameraBase*& cam0, RE5::uCameraBase*& cam1)
        {
            cam0 = nullptr;
            cam1 = nullptr;
            static const RE5::MtDTI* camBaseDti = RE5::MtDTI::Find("uCameraBase");
            auto* units = RE5::sUnit::Get();
            if (!units || !camBaseDti)
            {
                return;
            }
            units->ForEach(RE5::sUnit::kCamera,
                           [&](RE5::cUnit* unit)
                           {
                               if (unit && unit->IsKindOf(camBaseDti))
                               {
                                   auto* cam = static_cast<RE5::uCameraBase*>(unit);
                                   if (p0 && cam->Parent() == p0)
                                   {
                                       cam0 = cam;
                                   }
                                   else if (p1 && cam->Parent() == p1)
                                   {
                                       cam1 = cam;
                                   }
                               }
                               return true;
                           });
        }

        bool IsCutsceneOrEventActive(RE5::sMain* main)
        {
            if (main->StopEvent() != 0 || main->StopSys() != 0 || main->StopMes() != 0)
            {
                return true;
            }
            if (auto* ev = RE5::sEventPlayer::Get(); ev && ev->IsPlaying())
            {
                return true;
            }
            return false;
        }

        struct SwitchContext
        {
            RE5::cGameSys* gameSys = nullptr;
            RE5::sPlayer* players = nullptr;
            RE5::sBioCamera* bioCam = nullptr;
            RE5::uPlayer* curPlayer = nullptr;
            RE5::uPlayer* nextPlayer = nullptr;
            RE5::uPlIntel* curIntel = nullptr;
            RE5::uPlIntel* nextIntel = nullptr;
            RE5::uCameraBase* curCam = nullptr;
            RE5::uCameraBase* nextCam = nullptr;
            std::uint32_t curIndex = 0;
            std::uint32_t nextIndex = 1;
            bool isDyingRescue = false;
        };

        bool CanSwitchNow(SwitchContext& out, std::string& reason)
        {
            if (!g_cfg.enabled)
            {
                reason = "disabled in config";
                return false;
            }

            const DWORD now = GetTickCount();
            if (now - g_lastSwitchTick < g_cfg.cooldownMs)
            {
                reason = "cooldown";
                return false;
            }

            auto* main = RE5::sMain::Get();
            if (!main || main->MenuActive())
            {
                reason = "menu active";
                return false;
            }

            if (IsCutsceneOrEventActive(main))
            {
                reason = "cutscene, event, or dialog active";
                return false;
            }

            auto* gameSys = RE5::cGameSys::Get();
            auto* players = RE5::sPlayer::Get();
            auto* bioCam = RE5::sBioCamera::Get();
            if (!gameSys || !players || !bioCam)
            {
                reason = "game systems not ready";
                return false;
            }

            if (players->PlayerCount() < 2 || (gameSys->PlayerActiveMask() & 0x3u) != 0x3u)
            {
                reason = "partner not active";
                return false;
            }

            // Offline single-player only: exactly one local human.
            auto* p0 = players->GetPlayer(0);
            auto* p1 = players->GetPlayer(1);
            const int human = ActiveHumanIndex(gameSys, bioCam, p0, p1);
            if (human < 0)
            {
                reason = "not single-player (mode=" + std::to_string(gameSys->GameMode()) +
                         " LocalPlayerMask=" + std::to_string(gameSys->LocalPlayerMask()) +
                         " ai=" + (p0 ? std::to_string(p0->AIControlled()) : "-") + "," +
                         (p1 ? std::to_string(p1->AIControlled()) : "-") +
                         " vp1=" + std::to_string(bioCam->ViewportPlayer(1)) + ")";
                return false;
            }

            const std::uint32_t curIdx = static_cast<std::uint32_t>(human);
            const std::uint32_t nextIdx = curIdx ^ 1u;
            auto* curPl = players->GetPlayer(curIdx);
            auto* nextPl = players->GetPlayer(nextIdx);
            if (!curPl || !nextPl)
            {
                reason = "player pointer null";
                return false;
            }

            // Offline guard: AIControlled == 2 indicates an online network partner.
            if (curPl->AIControlled() == 2u || nextPl->AIControlled() == 2u)
            {
                reason = "online co-op detected";
                return false;
            }

            // Block switching while the real-time 9-slot inventory is open.
            if (curPl->IsInventoryOpen() || nextPl->IsInventoryOpen())
            {
                reason = "inventory open";
                return false;
            }

            // Never switch into a Dying or dead partner.
            if (nextPl->IsDyingOrDead())
            {
                reason = "target partner is dying or dead";
                return false;
            }

            // Allow switching away from a Dying character so the player can manually revive themselves.
            bool dyingRescue = false;
            if (curPl->IsDyingOrDead())
            {
                if (!g_cfg.allowDyingSwitch)
                {
                    reason = "active player is dying (AllowDyingSwitch=0)";
                    return false;
                }
                dyingRescue = true;
            }

            // Verify both player controllers exist before writing any state (prevents half-done switches).
            const auto intels = CollectPlayerIntels();
            auto* curIntel = FindIntelForPlayer(intels, curPl);
            auto* nextIntel = FindIntelForPlayer(intels, nextPl);
            if (!curIntel || !nextIntel)
            {
                reason = "player controllers not ready";
                return false;
            }

            // Block switching when a non-player camera (vehicle, turret, cutscene, scripted cam) owns Viewport 0.
            RE5::uCameraBase* curCam = nullptr;
            RE5::uCameraBase* nextCam = nullptr;
            FindPlayerCameras(curPl, nextPl, curCam, nextCam);
            if (!curCam || !nextCam)
            {
                reason = "player cameras not ready";
                return false;
            }

            if (GetViewportStride() > 0)
            {
                auto* vp0Cam = Viewport0Camera(bioCam);
                if (vp0Cam != curCam)
                {
                    reason = std::string("special camera owns viewport 0 (") + SafeDtiName(vp0Cam) + ")";
                    return false;
                }
            }

            out.gameSys = gameSys;
            out.players = players;
            out.bioCam = bioCam;
            out.curPlayer = curPl;
            out.nextPlayer = nextPl;
            out.curIntel = curIntel;
            out.nextIntel = nextIntel;
            out.curCam = curCam;
            out.nextCam = nextCam;
            out.curIndex = curIdx;
            out.nextIndex = nextIdx;
            out.isDyingRescue = dyingRescue;
            return true;
        }

        void FlushOutgoingInput(RE5::uPlIntel* intel, std::uint32_t playerIndex)
        {
            if (intel)
            {
                std::memset(intel->ActionOn(), 0, 512);
                std::memset(intel->ActionOld(), 0, 512);
                intel->StickVecL() = {};
                intel->StickVecR() = {};
            }
            if (auto* act = RE5::sActionButton::Get())
            {
                auto& pad = act->GetPad(playerIndex);
                pad.on = 0;
                pad.old = 0;
                pad.trg = 0;
                pad.rel = 0;
                pad.stickPowL = 0.0f;
                pad.stickPowR = 0.0f;
                pad.triggerL = 0.0f;
                pad.triggerR = 0.0f;
            }
        }

        void UpdateSessionLifecycle()
        {
            if (!g_cfg.enabled)
            {
                return;
            }

            auto* players = RE5::sPlayer::Get();
            const std::uint32_t count = players ? players->PlayerCount() : 0;

            if (!g_inMatch && count >= 2)
            {
                auto* gameSys = RE5::cGameSys::Get();
                auto* p0 = players->GetPlayer(0);
                auto* p1 = players->GetPlayer(1);
                if (!gameSys || !p0 || !p1)
                {
                    return;
                }
                // Snapshot baseline only for offline single-player sessions (never touch split-screen or online).
                const auto mask = gameSys->LocalPlayerMask();
                if (ActiveHumanIndex(gameSys, RE5::sBioCamera::Get(), p0, p1) >= 0 && p0->AIControlled() != 2u && p1->AIControlled() != 2u)
                {
                    g_inMatch = true;
                    g_didSwitchThisSession = false;
                    g_loggedViewportResync = false;
                    if (auto* pad = RE5::sBioPad::Get())
                    {
                        g_originalKbPlayerNo = pad->KeyboardPlayerNo();
                    }
                    g_originalLocalMask = mask;
                    g_originalPlayerTypes[0] = gameSys->PlayerTypes()[0];
                    g_originalPlayerTypes[1] = gameSys->PlayerTypes()[1];
                    g_originalPlayerPadNos[0] = gameSys->PlayerPadNos()[0];
                    g_originalPlayerPadNos[1] = gameSys->PlayerPadNos()[1];
                    g_originalScreenSlots[0] = gameSys->PlayerScreenSlots()[0];
                    g_originalScreenSlots[1] = gameSys->PlayerScreenSlots()[1];
                }
            }
            else if (g_inMatch && count == 0)
            {
                // Only restore session ownership if this mod actually switched characters during the session.
                if (g_didSwitchThisSession)
                {
                    if (auto* pad = RE5::sBioPad::Get())
                    {
                        if (pad->KeyboardPlayerNo() != g_originalKbPlayerNo)
                        {
                            pad->KeyboardPlayerNo() = g_originalKbPlayerNo;
                            Log::Info("Session ended: restored KeyboardPlayerNo -> P[{}]", g_originalKbPlayerNo);
                        }
                    }
                    if (auto* gameSys = RE5::cGameSys::Get())
                    {
                        if (gameSys->LocalPlayerMask() != g_originalLocalMask)
                        {
                            gameSys->LocalPlayerMask() = g_originalLocalMask;
                            Log::Info("Session ended: restored LocalPlayerMask -> 0x{:X}", g_originalLocalMask);
                        }
                        gameSys->PlayerTypes()[0] = g_originalPlayerTypes[0];
                        gameSys->PlayerTypes()[1] = g_originalPlayerTypes[1];
                        gameSys->PlayerPadNos()[0] = g_originalPlayerPadNos[0];
                        gameSys->PlayerPadNos()[1] = g_originalPlayerPadNos[1];
                        gameSys->PlayerScreenSlots()[0] = g_originalScreenSlots[0];
                        gameSys->PlayerScreenSlots()[1] = g_originalScreenSlots[1];
                    }
                }
                g_inMatch = false;
                g_didSwitchThisSession = false;
                g_loggedViewportResync = false;
            }
        }

        // After a cutscene or scripted event ends, RE5 may re-assign Viewport 0 back to P[0] even if
        // the player was controlling P[1]. Gently re-sync Viewport 0 ONLY when a player camera owns vp[0].
        // Returns true when the game had moved Viewport 0 off the active player.
        bool SyncViewport()
        {
            if (!g_cfg.enabled || !g_inMatch || !g_didSwitchThisSession)
            {
                return false;
            }
            auto* main = RE5::sMain::Get();
            auto* gameSys = RE5::cGameSys::Get();
            auto* players = RE5::sPlayer::Get();
            auto* bioCam = RE5::sBioCamera::Get();
            if (!main || main->MenuActive() || IsCutsceneOrEventActive(main) ||
                !gameSys || !players || !bioCam || players->PlayerCount() < 2)
            {
                return false;
            }

            const int human = ActiveHumanIndex(gameSys, bioCam, players->GetPlayer(0), players->GetPlayer(1));
            if (human < 0)
            {
                return false;
            }

            const std::uint32_t activeIdx = static_cast<std::uint32_t>(human);
            auto* activePl = players->GetPlayer(activeIdx);
            auto* otherPl = players->GetPlayer(activeIdx ^ 1u);
            if (!activePl || !otherPl || activePl->AIControlled() == 2u || otherPl->AIControlled() == 2u)
            {
                return false;
            }
            // Don't fight a partner-death or game-over focus camera.
            if (activePl->IsDyingOrDead() || otherPl->IsDyingOrDead())
            {
                return false;
            }

            // Never force Viewport 0 onto an AI-controlled character (e.g., if checkpoint reload reset human to P[0]).
            if (activePl->AIControlled() != 0u)
            {
                if (otherPl->AIControlled() == 0u)
                {
                    const std::uint32_t realHuman = activeIdx ^ 1u;
                    const std::uint32_t realAi = activeIdx;
                    gameSys->LocalPlayerMask() = (1u << realHuman);
                    gameSys->PlayerTypes()[realHuman] = 0;
                    gameSys->PlayerTypes()[realAi] = 1;
                    if (gameSys->PlayerPadNos()[realHuman] < 0 && gameSys->PlayerPadNos()[realAi] >= 0)
                    {
                        std::swap(gameSys->PlayerPadNos()[realHuman], gameSys->PlayerPadNos()[realAi]);
                    }
                    if (auto* pad = RE5::sBioPad::Get())
                    {
                        pad->KeyboardPlayerNo() = static_cast<std::int16_t>(realHuman);
                    }
                    Log::Info("Reconciled stale cGameSys ownership -> P[{}] (localMask=0x{:X})", realHuman, 1u << realHuman);
                }
                return false;
            }

            const std::size_t stride = GetViewportStride();
            if (stride == 0)
            {
                return false;
            }

            RE5::uCameraBase* activeCam = nullptr;
            RE5::uCameraBase* otherCam = nullptr;
            FindPlayerCameras(activePl, otherPl, activeCam, otherCam);
            if (!activeCam || !otherCam)
            {
                return false;
            }

            auto*& vp0Cam = Viewport0Camera(bioCam);
            // Skip loading screens (vp0Cam == nullptr) and non-player cameras (cutscene/vehicle/turret).
            if (vp0Cam != activeCam && vp0Cam != otherCam)
            {
                return false;
            }

            const bool ownerMismatch = (bioCam->ViewportPlayer(0) != static_cast<std::int32_t>(activeIdx)) ||
                                       (gameSys->PlayerScreenSlots()[0] != static_cast<std::int32_t>(activeIdx));
            const bool camMismatch = (vp0Cam != activeCam);
            if (ownerMismatch || camMismatch)
            {
                if (!g_loggedViewportResync)
                {
                    g_loggedViewportResync = true;
                    Log::Info("Resynced Viewport 0 -> P[{}] after event/transition (ownerMismatch={} camMismatch={})",
                              activeIdx, ownerMismatch, camMismatch);
                }
                activeCam->Aspect() = otherCam->Aspect();
                ClaimScreen(gameSys, bioCam, activeIdx);
                vp0Cam = activeCam;
            }
            return ownerMismatch || camMismatch;
        }

        void FinishTraceFrame()
        {
            if (g_trace.framesLeft == 0 || --g_trace.framesLeft != 0)
            {
                return;
            }
            Log::Info("Viewport trace after switch #{}: frames={} moved by game={}",
                      g_switchCount, kTraceFrames, g_trace.moved);
            if (g_trace.moved > 5)
            {
                Log::Warn("The game keeps moving the camera back; please report this log.");
            }
        }

        // Screen filters (depth of field, motion blur, ...) and both player cameras, for camera bug reports.
        void DumpCamerasAndFilters(RE5::uPlayer* p0, RE5::uPlayer* p1)
        {
            RE5::uCameraBase* cams[2]{};
            FindPlayerCameras(p0, p1, cams[0], cams[1]);
            for (int i = 0; i < 2; ++i)
            {
                if (auto* cam = cams[i])
                {
                    const auto& pos = cam->CameraPos();
                    const auto& target = cam->TargetPos();
                    Log::Info("  cam[{}] {:08X} ({}) pad={} fov={:.2f} aspect={:.3f} near={:.1f} far={:.1f} pos=({:.1f},{:.1f},{:.1f}) target=({:.1f},{:.1f},{:.1f})",
                              i, reinterpret_cast<std::uintptr_t>(cam), SafeDtiName(cam), cam->ControlPad(), cam->Fov(),
                              cam->Aspect(), cam->NearPlane(), cam->FarPlane(), pos.x, pos.y, pos.z, target.x, target.y, target.z);
                }
            }

            static const RE5::MtDTI* filterDti = RE5::MtDTI::Find("uFilter");
            auto* units = RE5::sUnit::Get();
            if (!units || !filterDti)
            {
                return;
            }
            int logged = 0;
            for (std::uint32_t line = 0; line < RE5::sUnit::kLineCount; ++line)
            {
                units->ForEach(static_cast<RE5::sUnit::Line>(line),
                               [&](RE5::cUnit* unit)
                               {
                                   if (unit->IsKindOf(filterDti))
                                   {
                                       // Words 0x18..0x64: pass, priority and the first parameters of every filter class.
                                       std::string words;
                                       const std::uint32_t size = unit->GetDTI()->Size();
                                       for (std::uint32_t off = 0x18; off < 0x68 && off + 4 <= size; off += 4)
                                       {
                                           char buf[12];
                                           std::snprintf(buf, sizeof(buf), " %X", RE5::FieldAt<std::uint32_t>(unit, off));
                                           words += buf;
                                       }
                                       Log::Info("  filter line={} {} flags=0x{:X} [18..]{}", line, SafeDtiName(unit), unit->unk04, words);
                                       ++logged;
                                   }
                                   return logged < 40;
                               });
            }
        }

        void PerformSwitch(const SwitchContext& ctx)
        {
            ++g_switchCount;
            g_lastSwitchTick = GetTickCount();
            g_didSwitchThisSession = true;
            g_loggedViewportResync = false;
            g_trace = { kTraceFrames };

            if (g_cfg.verboseLog)
            {
                DumpWorldState("BEFORE SWITCH");
            }

            std::uint32_t chapter = 0;
            std::uint32_t stage = 0;
            const bool hasStage = RE5::sInfoMan::Get() && RE5::sInfoMan::Get()->ReadChapterAndStage(chapter, stage);
            if (hasStage)
            {
                Log::Info("Switch #{}{}: ch={} stage=0x{:X} P[{}] ({}, hp={}/{}) -> P[{}] ({}, hp={}/{})",
                          g_switchCount,
                          ctx.isDyingRescue ? " [DYING RESCUE]" : "",
                          chapter, stage,
                          ctx.curIndex, SafeDtiName(ctx.curPlayer), ctx.curPlayer->Hp(), ctx.curPlayer->HpMax(),
                          ctx.nextIndex, SafeDtiName(ctx.nextPlayer), ctx.nextPlayer->Hp(), ctx.nextPlayer->HpMax());
            }
            else
            {
                Log::Info("Switch #{}{}: P[{}] ({}, hp={}/{}) -> P[{}] ({}, hp={}/{})",
                          g_switchCount,
                          ctx.isDyingRescue ? " [DYING RESCUE]" : "",
                          ctx.curIndex, SafeDtiName(ctx.curPlayer), ctx.curPlayer->Hp(), ctx.curPlayer->HpMax(),
                          ctx.nextIndex, SafeDtiName(ctx.nextPlayer), ctx.nextPlayer->Hp(), ctx.nextPlayer->HpMax());
            }

            // 1. Flush both outgoing human inputs and incoming AI-held inputs so nothing sticks across the handoff.
            FlushOutgoingInput(ctx.curIntel, ctx.curIndex);
            FlushOutgoingInput(ctx.nextIntel, ctx.nextIndex);

            // 2. Flip authoritative player control, pad assignment, and cGameSys ownership.
            ctx.curPlayer->AIControlled() = 1u;
            ctx.nextPlayer->AIControlled() = 0u;
            std::swap(ctx.curPlayer->PadNo(), ctx.nextPlayer->PadNo());
            if (ctx.gameSys->LocalPlayerMask() != 0x3u)
            {
                ctx.gameSys->LocalPlayerMask() = (1u << ctx.nextIndex);
            }
            ctx.gameSys->PlayerTypes()[ctx.curIndex] = 1;
            ctx.gameSys->PlayerTypes()[ctx.nextIndex] = 0;
            std::swap(ctx.gameSys->PlayerPadNos()[ctx.curIndex], ctx.gameSys->PlayerPadNos()[ctx.nextIndex]);

            // 3. Rebind keyboard/mouse to the incoming player index (matches cPad + 0x30).
            if (auto* pad = RE5::sBioPad::Get())
            {
                pad->KeyboardPlayerNo() = static_cast<std::int16_t>(ctx.nextIndex);
            }
            if (auto* act = RE5::sActionButton::Get())
            {
                auto& curPad = act->GetPad(ctx.curIndex);
                auto& nextPad = act->GetPad(ctx.nextIndex);
                if (curPad.enable != nextPad.enable)
                {
                    std::swap(curPad.enable, nextPad.enable);
                    std::swap(curPad.enableOld, nextPad.enableOld);
                }
            }

            // 4. Swap human/AI controller modes and rebind each uPlIntel's embedded cPad (+0x708)
            // to the updated uPlayer::PadNo() so gamepad input moves immediately to the incoming player.
            std::swap(ctx.curIntel->Mode(), ctx.nextIntel->Mode());
            std::swap(ctx.curIntel->ThinkMode(), ctx.nextIntel->ThinkMode());
            std::swap(ctx.curIntel->ThinkEnableFlag(), ctx.nextIntel->ThinkEnableFlag());
            std::swap(ctx.curIntel->PlMode(), ctx.nextIntel->PlMode());
            RE5::SetPadNo(ctx.curIntel->EmbeddedPadRaw(), ctx.curPlayer->PadNo());
            RE5::SetPadNo(ctx.nextIntel->EmbeddedPadRaw(), ctx.nextPlayer->PadNo());

            // 5. Assign Viewport 0 and camera pad control to the incoming player.
            ctx.nextCam->Aspect() = ctx.curCam->Aspect();
            std::swap(ctx.curCam->ControlPad(), ctx.nextCam->ControlPad());
            ClaimScreen(ctx.gameSys, ctx.bioCam, ctx.nextIndex);
            if (GetViewportStride() > 0)
            {
                Viewport0Camera(ctx.bioCam) = ctx.nextCam;
            }

            if (g_cfg.verboseLog)
            {
                DumpWorldState("AFTER SWITCH");
            }
        }
    }

    void Init(const Config& config)
    {
        g_cfg = config;
        Log::Info("Config: enabled={} switchVK=0x{:02X} dumpVK=0x{:02X} padMask=0x{:04X} cooldownMs={} dyingRescue={} verbose={}",
                  g_cfg.enabled, g_cfg.switchKeyVk, g_cfg.dumpKeyVk, g_cfg.gamepadSwitchMask,
                  g_cfg.cooldownMs, g_cfg.allowDyingSwitch, g_cfg.verboseLog);
    }

    std::uint32_t SwitchCount()
    {
        return g_switchCount;
    }

    void DumpWorldState(const char* tag)
    {
        Log::Info("================ STATE DUMP [{}] ================", tag);

        if (auto* info = RE5::sInfoMan::Get())
        {
            std::uint32_t chapter = 0;
            std::uint32_t stage = 0;
            if (info->ReadChapterAndStage(chapter, stage))
            {
                Log::Info("sInfoMan: chapter={} stage=0x{:X} ({})", chapter, stage, stage);
            }
        }

        if (auto* main = RE5::sMain::Get())
        {
            auto* ev = RE5::sEventPlayer::Get();
            Log::Info("sBioMain: menu={} stop(ev=0x{:X} mes=0x{:X} sys=0x{:X} mix=0x{:X}) eventPlaying={} speed={:.2f}",
                      main->MenuActive(), main->StopEvent(), main->StopMes(), main->StopSys(), main->StopMix(),
                      ev ? ev->IsPlaying() : false, main->GlobalSpeed());
        }

        if (auto* gameSys = RE5::cGameSys::Get())
        {
            Log::Info("cGameSys: mode={} activeMask=0x{:X} localMask=0x{:X} types=[{},{}] pads=[{},{}] slots=[{},{}] online={} readyMask=0x{:X} primary={}",
                      gameSys->GameMode(), gameSys->PlayerActiveMask(), gameSys->LocalPlayerMask(),
                      gameSys->PlayerTypes()[0], gameSys->PlayerTypes()[1],
                      gameSys->PlayerPadNos()[0], gameSys->PlayerPadNos()[1],
                      gameSys->PlayerScreenSlots()[0], gameSys->PlayerScreenSlots()[1],
                      gameSys->IsOnline(), gameSys->ReadyPlayerMask(), gameSys->PrimaryPlayer());
        }

        if (auto* snd = RE5::sSoundN::Get())
        {
            Log::Info("sSoundN: activeListeningIndex={}", snd->ActiveListeningIndex());
        }

        RE5::uPlayer* p0 = nullptr;
        RE5::uPlayer* p1 = nullptr;
        if (auto* players = RE5::sPlayer::Get())
        {
            const std::uint32_t count = players->PlayerCount();
            Log::Info("sPlayer: count={}", count);
            for (std::uint32_t i = 0; i < std::min<std::uint32_t>(count, RE5::sPlayer::kMaxPlayers); ++i)
            {
                auto* pl = players->GetPlayer(i);
                if (i == 0) p0 = pl;
                if (i == 1) p1 = pl;
                if (!pl)
                {
                    continue;
                }
                const auto& pos = pl->Pos();
                Log::Info("  P[{}] {:08X} ({}) ai={} padNo={} hp={}/{} vf87={} f2D7C=0x{:X} inv={} pos=({:.1f},{:.1f},{:.1f}) action={} meleeActive={}",
                          i, reinterpret_cast<std::uintptr_t>(pl), SafeDtiName(pl), pl->AIControlled(),
                          static_cast<unsigned>(pl->PadNo()),
                          pl->Hp(), pl->HpMax(), pl->IsActionLockedVf87(), pl->StatusFlags2D7C(), pl->IsInventoryOpen(),
                          pos.x, pos.y, pos.z, pl->MeleeMove(), pl->MeleeActive());
            }
        }

        if (auto* pad = RE5::sBioPad::Get())
        {
            const auto& r0 = pad->GetRawPad(0);
            const auto& r1 = pad->GetRawPad(1);
            Log::Info("sBioPad: xinput={} kbPlayerNo={} raw0(be={} rno={} padNo={} kind={} sock={}) raw1(be={} rno={} padNo={} kind={} sock={})",
                      pad->XInput(), pad->KeyboardPlayerNo(),
                      r0.beFlag, r0.rno, static_cast<int>(r0.padNo), r0.kind, r0.socketNo,
                      r1.beFlag, r1.rno, static_cast<int>(r1.padNo), r1.kind, r1.socketNo);
        }

        if (auto* act = RE5::sActionButton::Get())
        {
            const auto& p0Pad = act->GetPad(0);
            const auto& p1Pad = act->GetPad(1);
            Log::Info("sActionButton: pad0(en={} on=0x{:X} stickL={:.2f}) pad1(en={} on=0x{:X} stickL={:.2f})",
                      p0Pad.enable, p0Pad.on, p0Pad.stickPowL,
                      p1Pad.enable, p1Pad.on, p1Pad.stickPowL);
        }

        for (auto* intel : CollectPlayerIntels())
        {
            Log::Info("  uPlIntel {:08X}: owner={:08X} ({}) plMode={} padNo={} padStop={}",
                      reinterpret_cast<std::uintptr_t>(intel), reinterpret_cast<std::uintptr_t>(intel->Owner()),
                      SafeDtiName(intel->Owner()), intel->PlMode(), intel->EmbeddedPadNo(), intel->PadStop());
        }

        if (auto* bioCam = RE5::sBioCamera::Get())
        {
            auto* vp0Cam = (GetViewportStride() > 0) ? Viewport0Camera(bioCam) : nullptr;
            Log::Info("sBioCamera: vpPlayer=[{},{},{},{}] watchCam={} vp0Cam={:08X} ({})",
                      bioCam->ViewportPlayer(0), bioCam->ViewportPlayer(1),
                      bioCam->ViewportPlayer(2), bioCam->ViewportPlayer(3),
                      bioCam->WatchCamera(), reinterpret_cast<std::uintptr_t>(vp0Cam), SafeDtiName(vp0Cam));
        }

        DumpCamerasAndFilters(p0, p1);

        Log::Info("=================================================");
    }

    void RequestSwitch()
    {
        SwitchContext ctx{};
        std::string reason;
        if (CanSwitchNow(ctx, reason))
        {
            PerformSwitch(ctx);
        }
        else
        {
            Log::Info("Switch blocked: {}", reason);
        }
    }

    void OnFrame()
    {
        static KeyEdgeWatcher dumpWatcher;
        static KeyEdgeWatcher switchWatcher;
        static GamepadComboWatcher padSwitchWatcher;

        UpdateSessionLifecycle();
        if (SyncViewport() && g_trace.framesLeft != 0)
        {
            ++g_trace.moved;
        }
        FinishTraceFrame();

        if (dumpWatcher.JustPressed(g_cfg.dumpKeyVk))
        {
            DumpWorldState("MANUAL DUMP");
        }

        const bool kbSwitch = switchWatcher.JustPressed(g_cfg.switchKeyVk);
        const bool padSwitch = padSwitchWatcher.JustPressed(g_cfg.gamepadSwitchMask);
        if (kbSwitch || padSwitch)
        {
            RequestSwitch();
        }
    }
}
