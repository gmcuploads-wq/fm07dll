// ==================== PART 1 OF 4 ====================
#include "league_helper.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <unordered_set>

namespace {
    // Shared engine functions (0x00400000 base)
    constexpr uintptr_t ADDR_COMP_SET_PLAYABLE    = 0x00C1B440; // __thiscall void SetPlayable(void* thisPtr, uint8_t playable)
    constexpr uintptr_t ADDR_COMP_GET_DETAIL_LVL  = 0x00C1FF10; // __thiscall uint8_t GetDetailLevel(void* thisPtr, char checkTmdl, char flag)
    constexpr uintptr_t ADDR_ADD_PLAYABLE_COMP    = 0x00C3A060; // __thiscall void AddPlayableComp(void* settings, uint32_t uid, int tier, int flags)
    constexpr uintptr_t ADDR_COMP_ALLOC           = 0x00B862D0; // __cdecl void* CompAlloc(size_t bytes)
    constexpr uintptr_t ADDR_COMP_FREE            = 0x00B860E0; // __cdecl void CompFree(void* ptr, size_t bytes)

    // Call sites inside FUN_00c3b240 that call FUN_00c1ff10 on top-level competitions:
    constexpr uintptr_t CALLSITE_DETAIL_LVL_1     = 0x00C3B2BC; // E8 4F 4C FE FF -> CALL 0x00C1FF10
    constexpr uintptr_t CALLSITE_DETAIL_LVL_2     = 0x00C3B2CC; // E8 3F 4C FE FF -> CALL 0x00C1FF10

    // Call site inside FUN_00c3e710 (0x00C3E96C..0x00C3E975) that calls [vtable + 0x2C4]:
    constexpr uintptr_t CALLSITE_POST_INIT_2C4    = 0x00C3E96C;

    // Stage promotion/relegation rule helpers inside 0x00D109D0 & 0x00D60400
    constexpr uintptr_t ADDR_STAGE_ADD_PROMO      = 0x00C7C1F0; // __thiscall void AddPromoRule(void* stageDef, uint32_t targetUid, int spots, int flags)
    constexpr uintptr_t ADDR_STAGE_ADD_RELEG      = 0x00C7C250; // __thiscall void AddRelegRule(void* stageDef, uint32_t targetUid, int spots, int flags)
    constexpr uintptr_t ADDR_STAGE_ADD_PLAYOFF    = 0x00C7C2A0; // __thiscall void AddPlayoffRule(void* stageDef, int pos, void* playoffDef)

    // Switzerland hooks & vtable addresses
    constexpr uintptr_t ADDR_SWI_GET_SETTINGS     = 0x00D0FA70; // __cdecl void* swi_get_settings()
    constexpr uintptr_t ADDR_SWI_FIRST_LEAGUE     = 0x00D106E0; // __fastcall void* ctor(void* thisPtr)
    constexpr uintptr_t ADDR_SWI_LOAD_GROUP_TEAMS = 0x00D10490; // __thiscall uint32_t LoadTeamsAndStage(void* thisPtr, uint32_t stageId)
    constexpr uintptr_t ADDR_SWI_BUILD_STAGE_DEF  = 0x00D109D0; // __thiscall void* BuildStageDef(void* thisPtr, char stageId, int16_t* numTeams)

    constexpr uintptr_t VTABLE_PTR_SWI_PARENT     = 0x0139C654; // PTR_FUN_0139c654 (Swiss 1. Liga Parent 0x24734 vtable)
    constexpr uintptr_t VTABLE_SWI_PARENT_1F0     = VTABLE_PTR_SWI_PARENT + 0x1F0; // 0x0139C844 (COMP +0x1F0 region/parent getter)
    constexpr uintptr_t VTABLE_SWI_PARENT_248     = VTABLE_PTR_SWI_PARENT + 0x248; // 0x0139C89C (COMP +0x248 is_season_finished)
    constexpr uintptr_t VTABLE_PTR_SWI_GROUP      = 0x0139C324; // PTR_FUN_0139c324 (Swiss 1. Liga Child Group vtable)
    constexpr uintptr_t VTABLE_SWI_PARENT_INIT    = 0x0139C78C; // +0x138 (vanilla: 0x00C97020 stub)
    constexpr uintptr_t ORIG_SWI_PARENT_INIT      = 0x00C97020;
    constexpr uintptr_t VTABLE_SWI_GROUP_STAGEDEF = 0x0139C464; // +0x140 (vanilla: 0x00EB3990 returns 0)
    constexpr uintptr_t ORIG_SWI_GROUP_STAGEDEF   = 0x00EB3990;

    // Germany hooks & vtable addresses
    constexpr uintptr_t ADDR_GER_GET_SETTINGS     = 0x00D5DDC0; // __cdecl void* ger_get_settings()
    constexpr uintptr_t ADDR_GER_OBERLIGA_CTOR    = 0x00D5F3A0; // __fastcall void* ctor(void* thisPtr)
    constexpr uintptr_t ADDR_GER_LOAD_GROUP_TEAMS = 0x00D5EFE0; // __fastcall uint32_t LoadTeamsAndStage(void* thisPtr)
    constexpr uintptr_t ADDR_GER_BUILD_STAGE_DEF  = 0x00D60400; // __thiscall void* BuildStageDef(void* thisPtr, char stageId, int16_t* numTeams)

    constexpr uintptr_t VTABLE_PTR_GER_PARENT     = 0x013B7F54; // PTR_FUN_013b7f54 (German Oberliga Parent 0x84C2F4 vtable)
    constexpr uintptr_t VTABLE_GER_PARENT_1F0     = VTABLE_PTR_GER_PARENT + 0x1F0; // 0x013B8144 (COMP +0x1F0 region/parent getter)
    constexpr uintptr_t VTABLE_GER_PARENT_248     = VTABLE_PTR_GER_PARENT + 0x248; // 0x013B819C (COMP +0x248 is_season_finished)
    constexpr uintptr_t VTABLE_PTR_GER_GROUP      = 0x013B75BC; // PTR_FUN_013b75bc (German Oberliga Child Group vtable)
    constexpr uintptr_t VTABLE_GER_PARENT_INIT    = 0x013B808C; // +0x138 (vanilla: 0x00C97020 stub)
    constexpr uintptr_t ORIG_GER_PARENT_INIT      = 0x00C97020;
    constexpr uintptr_t VTABLE_GER_GROUP_STAGEDEF = 0x013B76FC; // +0x140 (vanilla: 0x00EB3990 returns 0)
    constexpr uintptr_t ORIG_GER_GROUP_STAGEDEF   = 0x00EB3990;
    constexpr uintptr_t ADDR_SET_CONTAINER_MODE   = 0x00DCC010; // __thiscall void SetContainerMode(void* container, uint32_t mode)

    using SetContainerMode_t = void (__thiscall*)(void* container, uint32_t mode);
    auto Native_SetContainerMode = reinterpret_cast<SetContainerMode_t>(ADDR_SET_CONTAINER_MODE);
    using CompSetPlayable_t   = void (__thiscall*)(void* thisPtr, uint8_t playable);
    using CompGetDetailLvl_t  = uint8_t (__thiscall*)(void* thisPtr, char checkTmdl, char flag);
    using AddPlayableComp_t   = void (__thiscall*)(void* settings, uint32_t uid, int tier, int flags);
    using CompAlloc_t         = void* (__cdecl*)(size_t bytes);
    using CompFree_t          = void (__cdecl*)(void* ptr, size_t bytes);
    using SwiLoadGroupTeams_t = uint32_t (__thiscall*)(void* thisPtr, uint32_t stageId);
    using GerLoadGroupTeams_t = uint32_t (__fastcall*)(void* thisPtr);
    using GetSettings_t       = void* (__cdecl*)();
    using ContainerCtor_t     = void* (__fastcall*)(void* thisPtr);
    using BuildStageDef_t     = void* (__thiscall*)(void* thisPtr, char stageId, int16_t* numTeams);

    using StageAddPromo_t     = void (__thiscall*)(void* stageDef, uint32_t targetUid, int spots, int flags);
    using StageAddReleg_t     = void (__thiscall*)(void* stageDef, uint32_t targetUid, int spots, int flags);
    using StageAddPlayoff_t   = void (__thiscall*)(void* stageDef, int pos, void* playoffDef);

    auto Native_CompSetPlayable   = reinterpret_cast<CompSetPlayable_t>(ADDR_COMP_SET_PLAYABLE);
    auto Native_CompGetDetailLvl  = reinterpret_cast<CompGetDetailLvl_t>(ADDR_COMP_GET_DETAIL_LVL);
    auto Native_AddPlayableComp   = reinterpret_cast<AddPlayableComp_t>(ADDR_ADD_PLAYABLE_COMP);
    auto Native_SwiLoadGroupTeams = reinterpret_cast<SwiLoadGroupTeams_t>(ADDR_SWI_LOAD_GROUP_TEAMS);
    auto Native_GerLoadGroupTeams = reinterpret_cast<GerLoadGroupTeams_t>(ADDR_GER_LOAD_GROUP_TEAMS);

    GetSettings_t     Original_SwiGetSettings   = nullptr;
    ContainerCtor_t   Original_SwiFirstLeague   = nullptr;

    GetSettings_t     Original_GerGetSettings   = nullptr;
    ContainerCtor_t   Original_GerOberligaCtor  = nullptr;

    CompAlloc_t       Original_CompAlloc        = nullptr;
    CompFree_t        Original_CompFree         = nullptr;
    StageAddPromo_t   Original_StageAddPromo    = nullptr;
    StageAddReleg_t   Original_StageAddReleg    = nullptr;
    StageAddPlayoff_t Original_StageAddPlayoff  = nullptr;

    uintptr_t         Original_SwiGroup1F0      = 0;
    uintptr_t         Original_GerGroup1F0      = 0;
    uintptr_t         Original_SwiParent248     = 0;
    uintptr_t         Original_GerParent248     = 0;

    thread_local bool g_BuildingSwiGroupStage   = false;
    thread_local bool g_BuildingGerGroupStage   = false;
    thread_local bool g_InGerOberligaCtor       = false;

    SRWLOCK                   g_ExpandedCompLock = SRWLOCK_INIT;
    std::unordered_set<void*> g_ExpandedCompPtrs;
// ==================== PART 2 OF 4 ====================
    void WriteProtectedBytes(uintptr_t addr, const void* src, size_t len) {
        DWORD oldProt = 0;
        if (VirtualProtect(reinterpret_cast<LPVOID>(addr), len, PAGE_EXECUTE_READWRITE, &oldProt)) {
            std::memcpy(reinterpret_cast<void*>(addr), src, len);
            VirtualProtect(reinterpret_cast<LPVOID>(addr), len, oldProt, &oldProt);
            FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(addr), len);
        }
    }

    void PatchRel32Call(uintptr_t callSiteAddr, uintptr_t targetAddr) {
        int32_t rel32 = static_cast<int32_t>(targetAddr - (callSiteAddr + 5));
        WriteProtectedBytes(callSiteAddr + 1, &rel32, sizeof(rel32));
    }

    void* __cdecl Hooked_CompAlloc(size_t bytes) {
        if (g_InGerOberligaCtor && bytes == 0x1D8) {
            void* ptr = Original_CompAlloc(0x1E0);
            if (ptr != nullptr) {
                AcquireSRWLockExclusive(&g_ExpandedCompLock);
                g_ExpandedCompPtrs.insert(ptr);
                ReleaseSRWLockExclusive(&g_ExpandedCompLock);
            }
            return ptr;
        }
        return Original_CompAlloc(bytes);
    }

    void __cdecl Hooked_CompFree(void* ptr, size_t bytes) {
        if (ptr != nullptr && bytes == 0x1D8) {
            bool wasExpanded = false;
            AcquireSRWLockExclusive(&g_ExpandedCompLock);
            auto it = g_ExpandedCompPtrs.find(ptr);
            if (it != g_ExpandedCompPtrs.end()) {
                g_ExpandedCompPtrs.erase(it);
                wasExpanded = true;
            }
            ReleaseSRWLockExclusive(&g_ExpandedCompLock);

            if (wasExpanded) {
                Original_CompFree(ptr, 0x1E0);
                return;
            }
        }
        Original_CompFree(ptr, bytes);
    }

    void* __fastcall Safe_SubCompGetRegion1F0(void* /*thisPtr*/) {
        return nullptr;
    }

    uint8_t __fastcall Safe_ParentCompIsFinished(void* parentPtr, void* /*edx*/, int a1, int a2, int a3, int a4, int a5) {
        if (parentPtr == nullptr) return 1;
        uintptr_t base   = reinterpret_cast<uintptr_t>(parentPtr);
        void**    groups = *reinterpret_cast<void***>(base + 0x1C8);
        uint8_t   count  = *reinterpret_cast<uint8_t*>(base + 0x1CC);

        if (groups == nullptr || count == 0 || count > 16) {
            return 1;
        }

        using IsFinished_t = uint8_t (__thiscall*)(void*, int, int, int, int, int);
        for (uint8_t i = 0; i < count; ++i) {
            void* grp = groups[i];
            if (grp == nullptr) continue;

            uintptr_t grpBase   = reinterpret_cast<uintptr_t>(grp);
            uint8_t   numStages = *reinterpret_cast<uint8_t*>(grpBase + 0x94);
            if (numStages == 0) continue; // Skip inactive/uninitialized groups (e.g. 0x84C064, 0x84C069, 0x84C06A, 0x84F90A)

            uintptr_t grpVtable = *reinterpret_cast<uintptr_t*>(grp);
            auto fnIsFinished   = *reinterpret_cast<IsFinished_t*>(grpVtable + 0x248);
            if (fnIsFinished != nullptr && fnIsFinished(grp, a1, a2, a3, a4, a5) == 0) {
                return 0; // At least one active group is still playing
            }
        }
        return 1; // All active groups finished!
    }

    void __fastcall Safe_PostInit2C4(void* compPtr) {
        if (compPtr == nullptr) return;
        uintptr_t vtable = *reinterpret_cast<uintptr_t*>(compPtr);
        if (vtable == VTABLE_PTR_SWI_GROUP || vtable == VTABLE_PTR_GER_GROUP) {
            return;
        }
        using Fn2C4_t = void (__thiscall*)(void*);
        auto fn = *reinterpret_cast<Fn2C4_t*>(vtable + 0x2C4);
        if (fn != nullptr) {
            fn(compPtr);
        }
    }

    void PatchPostInit2C4Call(bool enable) {
        static constexpr uint8_t kOrigBytes[10] = { 0x8B, 0x06, 0x8B, 0xCE, 0xFF, 0x90, 0xC4, 0x02, 0x00, 0x00 };
        if (enable) {
            uint8_t patch[10] = {
                0x8B, 0xCE,                         // MOV ECX, ESI
                0xE8, 0x00, 0x00, 0x00, 0x00,       // CALL Safe_PostInit2C4
                0x90, 0x90, 0x90                    // NOP x3
            };
            int32_t rel32 = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&Safe_PostInit2C4) - (CALLSITE_POST_INIT_2C4 + 2 + 5));
            std::memcpy(&patch[3], &rel32, sizeof(rel32));
            WriteProtectedBytes(CALLSITE_POST_INIT_2C4, patch, sizeof(patch));
        } else {
            WriteProtectedBytes(CALLSITE_POST_INIT_2C4, kOrigBytes, sizeof(kOrigBytes));
        }
    }

    uint8_t __fastcall Safe_CompGetDetailLvl(void* thisPtr, void* /*edx*/, char checkTmdl, char flag) {
        if (thisPtr != nullptr) {
            uintptr_t vtable = *reinterpret_cast<uintptr_t*>(thisPtr);
            if (vtable == VTABLE_PTR_SWI_PARENT || vtable == VTABLE_PTR_GER_PARENT) {
                return 1;
            }
        }
        return Native_CompGetDetailLvl(thisPtr, checkTmdl, flag);
    }
// ==================== PART 3 OF 4 ====================
    void __fastcall Hooked_StageAddPromo(void* stageDef, void* /*edx*/, uint32_t targetUid, int spots, int flags) {
        if (g_BuildingSwiGroupStage && targetUid == 0x21AA1) {
            Original_StageAddPromo(stageDef, 0x21AA2, 1, flags);
            return;
        }
        if (g_BuildingGerGroupStage && targetUid == 0x17) {
            Original_StageAddPromo(stageDef, 0x23E0D, 1, flags);
            return;
        }
        Original_StageAddPromo(stageDef, targetUid, spots, flags);
    }

    void __fastcall Hooked_StageAddReleg(void* stageDef, void* /*edx*/, uint32_t targetUid, int spots, int flags) {
        // Suppress circular relegation on unlocked lowest tiers
        if (g_BuildingSwiGroupStage || g_BuildingGerGroupStage) {
            if (stageDef != nullptr) {
                *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(stageDef) + 0x14) = 0;
            }
            return;
        }

        // Balance Swiss Challenge League (0x21AA2 -> 0x24734): 3 relegated to match 3 promoted 1. Liga winners
        if (g_Config.EnableSwissFirstLeague && targetUid == 0x24734 && spots > 0) {
            Original_StageAddReleg(stageDef, targetUid, 3, flags);
            if (stageDef != nullptr) {
                *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(stageDef) + 0x14) = 3;
            }
            return;
        }

        // Balance German Regionalliga (0x23E0D -> 0x84C2F4): 4 from first division (Nord) + 3 from second division (Sud) = 7 total
        if (g_Config.EnableGermanOberliga && targetUid == 0x84C2F4 && spots > 0) {
            static int s_gerRelegDivToggle = 0;
            int balancedSpots = ((s_gerRelegDivToggle++ & 1) == 0) ? 4 : 3;
            Original_StageAddReleg(stageDef, targetUid, balancedSpots, flags);
            return;
        }

        Original_StageAddReleg(stageDef, targetUid, spots, flags);
    }

    void __fastcall Hooked_StageAddPlayoff(void* stageDef, void* /*edx*/, int pos, void* playoffDef) {
        if (g_BuildingSwiGroupStage || g_BuildingGerGroupStage) {
            return;
        }
        Original_StageAddPlayoff(stageDef, pos, playoffDef);
    }

    // Vtable +0x140 wrapper for Swiss 1. Liga child groups (scopes g_BuildingSwiGroupStage strictly to BuildStageDef)
    void* __fastcall Hooked_SwiGroupBuildStageDef(void* thisPtr, void* /*edx*/, char stageId, int16_t* numTeams) {
        g_BuildingSwiGroupStage = true;
        void* stageDef = reinterpret_cast<BuildStageDef_t>(ADDR_SWI_BUILD_STAGE_DEF)(thisPtr, stageId, numTeams);
        g_BuildingSwiGroupStage = false;

        if (stageDef != nullptr) {
            *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(stageDef) + 0x14) = 0;
        }
        return stageDef;
    }

    // Vtable +0x140 wrapper for German Oberliga child groups (calls vanilla 0x00D60400 directly without MinHook detour)
    void* __fastcall Hooked_GerGroupBuildStageDef(void* thisPtr, void* /*edx*/, char stageId, int16_t* numTeams) {
        g_BuildingGerGroupStage = true;
        void* stageDef = reinterpret_cast<BuildStageDef_t>(ADDR_GER_BUILD_STAGE_DEF)(thisPtr, stageId, numTeams);
        g_BuildingGerGroupStage = false;

        if (stageDef != nullptr) {
            // 0x00D60400 writes (numTeams - 14) to stageDef + 0x14 after AddRelegRule; zero it for Tier 4
            *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(stageDef) + 0x14) = 0;
        }
        return stageDef;
    }

    // Virtual slot +0x138 on PTR_FUN_0139c654 (Swiss 1. Liga Parent Container 0x24734):
    void __fastcall SwiFirstLeague_InitTeams(void* parentPtr, void* /*edx*/, uint32_t /*flag*/) {
        if (parentPtr == nullptr) return;
        uintptr_t base   = reinterpret_cast<uintptr_t>(parentPtr);
        void**    groups = *reinterpret_cast<void***>(base + 0x1C8);
        uint8_t   count  = *reinterpret_cast<uint8_t*>(base + 0x1CC);

        if (groups != nullptr && count <= 8) {
            for (uint8_t i = 0; i < count; ++i) {
                if (groups[i] != nullptr) {
                    uintptr_t grpBase = reinterpret_cast<uintptr_t>(groups[i]);
                    *reinterpret_cast<uint8_t*>(grpBase + 0x7D) = 1;
                    *reinterpret_cast<uint8_t*>(grpBase + 0x84) = 1;
                    Native_CompSetPlayable(groups[i], 1);
                    Native_SwiLoadGroupTeams(groups[i], 0);
                }
            }
        }
    }

    // Virtual slot +0x138 on PTR_FUN_013b7f54 (German Oberliga Parent Container 0x84C2F4):
    void __fastcall GerOberliga_InitTeams(void* parentPtr, void* /*edx*/, uint32_t /*flag*/) {
        if (parentPtr == nullptr) return;
        uintptr_t base   = reinterpret_cast<uintptr_t>(parentPtr);
        void**    groups = *reinterpret_cast<void***>(base + 0x1C8);
        uint8_t   count  = *reinterpret_cast<uint8_t*>(base + 0x1CC);

        if (groups != nullptr && count <= 16) {
            for (uint8_t i = 0; i < count; ++i) {
                if (groups[i] == nullptr) continue;

                using GetUid_t = uint32_t (__thiscall*)(void*);
                uintptr_t grpVtable = *reinterpret_cast<uintptr_t*>(groups[i]);
                uint32_t uid = (*reinterpret_cast<GetUid_t*>(grpVtable + 0x10))(groups[i]);

                // Skip inactive/legacy Oberliga UIDs not in DB (0x84c064, 0x84c069, 0x84c06a, 0x84f90a)
                if (uid == 0x84C064 || uid == 0x84C069 || uid == 0x84C06A || uid == 0x84F90A) {
                    continue;
                }

                uintptr_t grpBase = reinterpret_cast<uintptr_t>(groups[i]);
                *reinterpret_cast<uint8_t*>(grpBase + 0x7D) = 3;
                *reinterpret_cast<uint8_t*>(grpBase + 0x84) = 1;
                *reinterpret_cast<int16_t*>(grpBase + 0xB0) = -2;
                Native_CompSetPlayable(groups[i], 1);
                Native_GerLoadGroupTeams(groups[i]);
            }
        }
    }

    void PatchSharedCallSites(bool enable) {
        uintptr_t detailTarget = enable ? reinterpret_cast<uintptr_t>(&Safe_CompGetDetailLvl) : ADDR_COMP_GET_DETAIL_LVL;
        PatchRel32Call(CALLSITE_DETAIL_LVL_1, detailTarget);
        PatchRel32Call(CALLSITE_DETAIL_LVL_2, detailTarget);
        PatchPostInit2C4Call(enable);
    }

    void PatchSwissVtable(bool enable) {
        if (enable) {
            if (Original_SwiGroup1F0 == 0)  Original_SwiGroup1F0  = *reinterpret_cast<uintptr_t*>(VTABLE_SWI_PARENT_1F0);
            if (Original_SwiParent248 == 0) Original_SwiParent248 = *reinterpret_cast<uintptr_t*>(VTABLE_SWI_PARENT_248);
        }
        uintptr_t initFn     = enable ? reinterpret_cast<uintptr_t>(&SwiFirstLeague_InitTeams) : ORIG_SWI_PARENT_INIT;
        uintptr_t stageDefFn = enable ? reinterpret_cast<uintptr_t>(&Hooked_SwiGroupBuildStageDef) : ORIG_SWI_GROUP_STAGEDEF;
        uintptr_t slot1F0Fn  = enable ? reinterpret_cast<uintptr_t>(&Safe_SubCompGetRegion1F0) : Original_SwiGroup1F0;
        uintptr_t slot248Fn  = enable ? reinterpret_cast<uintptr_t>(&Safe_ParentCompIsFinished) : Original_SwiParent248;

        WriteProtectedBytes(VTABLE_SWI_PARENT_INIT,    &initFn,     sizeof(initFn));
        WriteProtectedBytes(VTABLE_SWI_GROUP_STAGEDEF, &stageDefFn, sizeof(stageDefFn));
        if (slot1F0Fn != 0) WriteProtectedBytes(VTABLE_SWI_PARENT_1F0, &slot1F0Fn, sizeof(slot1F0Fn));
        if (slot248Fn != 0) WriteProtectedBytes(VTABLE_SWI_PARENT_248, &slot248Fn, sizeof(slot248Fn));
    }

    void PatchGermanVtable(bool enable) {
        if (enable) {
            if (Original_GerGroup1F0 == 0)  Original_GerGroup1F0  = *reinterpret_cast<uintptr_t*>(VTABLE_GER_PARENT_1F0);
            if (Original_GerParent248 == 0) Original_GerParent248 = *reinterpret_cast<uintptr_t*>(VTABLE_GER_PARENT_248);
        }
        uintptr_t initFn     = enable ? reinterpret_cast<uintptr_t>(&GerOberliga_InitTeams) : ORIG_GER_PARENT_INIT;
        uintptr_t stageDefFn = enable ? reinterpret_cast<uintptr_t>(&Hooked_GerGroupBuildStageDef) : ORIG_GER_GROUP_STAGEDEF;
        uintptr_t slot1F0Fn  = enable ? reinterpret_cast<uintptr_t>(&Safe_SubCompGetRegion1F0) : Original_GerGroup1F0;
        uintptr_t slot248Fn  = enable ? reinterpret_cast<uintptr_t>(&Safe_ParentCompIsFinished) : Original_GerParent248;

        WriteProtectedBytes(VTABLE_GER_PARENT_INIT,    &initFn,     sizeof(initFn));
        WriteProtectedBytes(VTABLE_GER_GROUP_STAGEDEF, &stageDefFn, sizeof(stageDefFn));
        if (slot1F0Fn != 0) WriteProtectedBytes(VTABLE_GER_PARENT_1F0, &slot1F0Fn, sizeof(slot1F0Fn));
        if (slot248Fn != 0) WriteProtectedBytes(VTABLE_GER_PARENT_248, &slot248Fn, sizeof(slot248Fn));
    }

    void PatchSwissMinTeamsBytes(bool enable) {
        constexpr uintptr_t kMaxTeamImmAddrs[3] = { 0x00D0FC16, 0x00D0FC2F, 0x00D0FC48 };
        constexpr uintptr_t kMinTeamImmAddrs[3] = { 0x00D0FC18, 0x00D0FC31, 0x00D0FC4A };
        constexpr uintptr_t kParentImmAddrs[3]  = { 0x00D0FC1A, 0x00D0FC33, 0x00D0FC4C };

        uint8_t  maxByte   = enable ? 0xFE : 0xFF;
        uint8_t  minByte   = enable ? 0x10 : 0x08;
        uint32_t parentVal = enable ? 0x00000000 : 0x0000031E;

        for (int i = 0; i < 3; ++i) {
            WriteProtectedBytes(kMaxTeamImmAddrs[i], &maxByte,   sizeof(maxByte));
            WriteProtectedBytes(kMinTeamImmAddrs[i], &minByte,   sizeof(minByte));
            WriteProtectedBytes(kParentImmAddrs[i],  &parentVal, sizeof(parentVal));
        }
    }

    void PatchGermanMinTeamsBytes(bool enable) {
        // ger_get_minimum_division_teams (0x00D5DEC0):
        // Each Oberliga block is 0x16 bytes apart starting at 0x00D5DF15 (6a ff -> 6a 16 = 22 max teams, keeping 6a 0a = 10 min teams)
        constexpr uintptr_t kFirstMaxImmAddr = 0x00D5DF16;
        constexpr uintptr_t kBlockStride     = 0x16;
        uint8_t maxByte = enable ? 0x16 : 0xFF;

        for (int i = 0; i < 8; ++i) {
        WriteProtectedBytes(kFirstMaxImmAddr + i * kBlockStride, &maxByte, sizeof(maxByte));
    }
}

// ==================== PART 4 OF 4 ====================
    // ========================================================================
    // Switzerland (Tier 3: Swiss First League Groups 1-3)
    // ========================================================================
    void* __cdecl Hooked_SwiGetSettings() {
        void* settings = Original_SwiGetSettings();
        if (settings != nullptr && g_Config.EnableSwissFirstLeague) {
            Native_AddPlayableComp(settings, 0x24734, 2, 2);
        }
        return settings;
    }

    void* __fastcall Hooked_SwiFirstLeague(void* thisPtr) {
        void* obj = Original_SwiFirstLeague(thisPtr);
        if (obj != nullptr && g_Config.EnableSwissFirstLeague) {
            *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(obj) + 0x7D) = 1;
            Native_CompSetPlayable(obj, 1);
        }
        return obj;
    }

    // ========================================================================
    // Germany (Tier 4: German Oberliga Regional Divisions)
    // ========================================================================
    void* __cdecl Hooked_GerGetSettings() {
        void* settings = Original_GerGetSettings();
        if (settings != nullptr && g_Config.EnableGermanOberliga) {
            Native_AddPlayableComp(settings, 0x84C2F4, 3, 2);
        }
        return settings;
    }

    void* __fastcall Hooked_GerOberligaCtor(void* thisPtr) {
        g_InGerOberligaCtor = true;
        void* obj = Original_GerOberligaCtor(thisPtr);
        g_InGerOberligaCtor = false;

        if (obj != nullptr && g_Config.EnableGermanOberliga) {
            uintptr_t base = reinterpret_cast<uintptr_t>(obj);
            *reinterpret_cast<int16_t*>(base + 0xB0) = -1;
            *reinterpret_cast<uint8_t*>(base + 0x7D) = 3;
            Native_CompSetPlayable(obj, 1);
        }
        return obj;
    }
}

namespace LeagueHelper {
    void InstallHooks() {
        bool anyEnabled = g_Config.EnableSwissFirstLeague || g_Config.EnableGermanOberliga;
        if (!anyEnabled) return;

        PatchSharedCallSites(true);
        MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_STAGE_ADD_PROMO),   reinterpret_cast<LPVOID>(&Hooked_StageAddPromo),   reinterpret_cast<LPVOID*>(&Original_StageAddPromo));
        MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_STAGE_ADD_RELEG),   reinterpret_cast<LPVOID>(&Hooked_StageAddReleg),   reinterpret_cast<LPVOID*>(&Original_StageAddReleg));
        MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_STAGE_ADD_PLAYOFF), reinterpret_cast<LPVOID>(&Hooked_StageAddPlayoff), reinterpret_cast<LPVOID*>(&Original_StageAddPlayoff));

        if (g_Config.EnableSwissFirstLeague) {
            PatchSwissMinTeamsBytes(true);
            PatchSwissVtable(true);
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_SWI_GET_SETTINGS), reinterpret_cast<LPVOID>(&Hooked_SwiGetSettings), reinterpret_cast<LPVOID*>(&Original_SwiGetSettings));
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE), reinterpret_cast<LPVOID>(&Hooked_SwiFirstLeague), reinterpret_cast<LPVOID*>(&Original_SwiFirstLeague));
        }

        if (g_Config.EnableGermanOberliga) {
            PatchGermanMinTeamsBytes(true);
            PatchGermanVtable(true);
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_COMP_ALLOC),        reinterpret_cast<LPVOID>(&Hooked_CompAlloc),        reinterpret_cast<LPVOID*>(&Original_CompAlloc));
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_COMP_FREE),         reinterpret_cast<LPVOID>(&Hooked_CompFree),         reinterpret_cast<LPVOID*>(&Original_CompFree));
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_GER_GET_SETTINGS),  reinterpret_cast<LPVOID>(&Hooked_GerGetSettings),  reinterpret_cast<LPVOID*>(&Original_GerGetSettings));
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_GER_OBERLIGA_CTOR), reinterpret_cast<LPVOID>(&Hooked_GerOberligaCtor), reinterpret_cast<LPVOID*>(&Original_GerOberligaCtor));
        }
    }

    void RemoveHooks() {
        bool anyEnabled = g_Config.EnableSwissFirstLeague || g_Config.EnableGermanOberliga;
        if (!anyEnabled) return;

        PatchSharedCallSites(false);
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_STAGE_ADD_PROMO));
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_STAGE_ADD_RELEG));
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_STAGE_ADD_PLAYOFF));

        if (g_Config.EnableSwissFirstLeague) {
            PatchSwissVtable(false);
            PatchSwissMinTeamsBytes(false);
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_GET_SETTINGS));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE));
        }

        if (g_Config.EnableGermanOberliga) {
            PatchGermanVtable(false);
            PatchGermanMinTeamsBytes(false);
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_COMP_ALLOC));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_COMP_FREE));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_GER_GET_SETTINGS));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_GER_OBERLIGA_CTOR));
        }
    }
}
