#include "fixes/sponsor_progress_fix.h"
#include "config/settings.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

namespace glmod {
namespace {

// Verified RVAs in GridLegends.exe (base 0x140000000, size 438845000)
constexpr uintptr_t kRvaNoop                               = 0x0007D8B0;
constexpr uintptr_t kRvaCopyQword                          = 0x001D9970;
constexpr uintptr_t kRvaSponsorTileSelectInvoke            = 0x004B11B0; // PlayerSponsorsScreen tile click -> 0x4B2790
constexpr uintptr_t kRvaSponsorButtonSelectInvoke          = 0x004B1220; // PlayerSponsorsScreen select btn -> 0x4B2790

constexpr uintptr_t kRvaObjectiveReset                     = 0x002D7430; // Objective::Reset (Denuvo VM)
constexpr uintptr_t kRvaSponsorFindById                    = 0x00301230; // PlayerSponsorSystem::FindSponsor(this, id)
constexpr uintptr_t kRvaSponsorSetObjectivesActive         = 0x00301E90; // SetSponsorObjectivesActive(this, id, &playerId, active)

// Global App singleton pointer in .srdata (via 0x140086C90), verified live:
//   appRoot      = *(uintptr_t*)(exeBase + 0x01A57298)
//   gameServices = *(uintptr_t*)(appRoot + 0x98)         (vt 0x014F5C08)
//   serviceReg   = **(uintptr_t**)(gameServices + 0x68)  (verified @ 0x1406390F7, 0x140D7CC90)
//   objSysDirect = *(uintptr_t*)(gameServices + 0x1A8)   (verified @ 0x1406816BE)
constexpr uintptr_t kRvaGlobalAppRootPtr                   = 0x01A57298;
constexpr uintptr_t kOffAppRootGameServices                = 0x098;
constexpr uintptr_t kOffGameServicesRegistryPtr            = 0x068;
constexpr uintptr_t kOffGameServicesObjectiveSys           = 0x1A8;
constexpr uintptr_t kOffServiceRegListHead                 = 0x048; // std::unordered_map sentinel node (+0x00 next, +0x18 value)

// Read-only class vtables in .rdata (live-verified for type checks & heap vtable cloning)
constexpr uintptr_t kRvaHitTotalReqVTable                  = 0x014AF7A8; // 28 slots [0..27], +0x98 CalcBaseline
constexpr uintptr_t kRvaRepeatComponentVTable              = 0x014B1B40; // 28 slots [0..27], +0xD8 GetTotalProgress
constexpr uintptr_t kRvaObjectiveSystemPrimaryVTable       = 0x014B3AE0; // ObjectiveSystem primary vtable
constexpr uintptr_t kRvaObjectiveSystemSaveVTable          = 0x014B3C38; // 15 slots [0..14]
constexpr uintptr_t kRvaSponsorObjectiveVTable             = 0x014B3ED8; // 13 slots [0..12]
constexpr uintptr_t kRvaPlayerSponsorPrimaryVTable         = 0x014B4EF0; // PlayerSponsorSystem primary vtable
constexpr uintptr_t kRvaPlayerSponsorSaveVTable            = 0x014B5048; // 15 slots [0..14]

// Writable .srdata CmuiFunc hook slots on PlayerSponsorsScreen (both jump to 0x4B2790)
constexpr uintptr_t kRvaSrSponsorBtnSelectVTable           = 0x01A78B70; // capture[0] = PlayerSponsorsScreen*
constexpr uintptr_t kRvaSrSponsorBtnSelectGuard            = 0x01A78B90;
constexpr uintptr_t kRvaSrSponsorTileSelectVTable          = 0x01A78C10; // [capture[0] + 0x18] = PlayerSponsorsScreen*
constexpr uintptr_t kRvaSrSponsorTileSelectGuard           = 0x01A78C30;

// PlayerSponsorsScreen field offsets
constexpr uintptr_t kOffSponsorScreenActiveId              = 0x328; // uint32_t current active sponsor ID
constexpr uintptr_t kOffSponsorScreenSelectedKey           = 0x330; // 25-byte SponsorKey (qword, qword, dword, byte@+0x18)
constexpr uintptr_t kOffSponsorScreenActiveKey             = 0x350; // 25-byte SponsorKey
constexpr uintptr_t kOffSponsorScreenFlags                 = 0x390; // bit 0 = commit switch via SetActiveSponsor

// PlayerSponsorSystem / Sponsor offsets
constexpr uintptr_t kOffSponsorSysSaveIface                = 0x018; // ISaveData subobject
constexpr uintptr_t kOffSponsorSysObjectiveSys             = 0x0A8; // ObjectiveSystem*
constexpr uintptr_t kOffSponsorSysLocalPlayer              = 0x0C8; // LocalPlayer* (+0x1C0 uint16_t playerId)
constexpr uintptr_t kOffSponsorSysActiveSponsorId          = 0x500; // uint32_t m_activeSponsorId
constexpr uintptr_t kOffLocalPlayerId                      = 0x1C0; // uint16_t
constexpr uintptr_t kOffSponsorObjIdsData                  = 0x080; // uint32_t*
constexpr uintptr_t kOffSponsorObjIdsCount                 = 0x090; // int32_t

// ObjectiveSystem offsets
constexpr uintptr_t kOffObjSysSaveIface                    = 0x018; // ISaveData subobject
constexpr uintptr_t kOffObjSysPlayersData                  = 0x250; // PlayerObjectivesEntry*
constexpr uintptr_t kOffObjSysPlayersCount                 = 0x260; // int32_t
constexpr size_t    kStridePlayerObjectivesEntry           = 0x70B0;
constexpr uintptr_t kOffPlayerEntryObjsData                = 0x010; // struct { uint32_t id; ObjectiveBase* obj; }
constexpr uintptr_t kOffPlayerEntryObjsCount               = 0x020; // int32_t
constexpr size_t    kStrideObjectiveSlot                   = 0x010;

// ObjectiveBase / ManuallyActivatedObjective / SponsorObjective offsets
constexpr uintptr_t kOffObjId                              = 0x018; // uint32_t
constexpr uintptr_t kOffObjState                           = 0x01C; // uint8_t (0=InProgress, 1=PendingCommit, 2..4=Done)
constexpr uintptr_t kOffObjEntitlementHandled              = 0x020; // uint8_t
constexpr uintptr_t kOffObjResetEventsMask                 = 0x050; // uint64_t bitmask
constexpr uintptr_t kOffObjComponentsData                  = 0x0C0; // ObjectiveComponentBase**
constexpr uintptr_t kOffObjComponentsCount                 = 0x0D0; // int32_t
constexpr uintptr_t kOffObjIsActive                        = 0x1E0; // uint8_t (ManuallyActivatedObjective::m_bIsActive)

// ObjectiveComponentBase / RepeatComponent / HitTotalRequirement offsets
constexpr uintptr_t kOffCompSelfProgress                   = 0x018; // float
constexpr uintptr_t kOffCompTotalProgress                  = 0x024; // float
constexpr uintptr_t kOffCompChildrenData                   = 0x030; // ObjectiveComponentBase**
constexpr uintptr_t kOffCompChildrenCount                  = 0x040; // int32_t
constexpr uintptr_t kOffHitTotalMode                       = 0x170; // uint8_t (0 or 1)
constexpr uintptr_t kOffHitTotalTarget                     = 0x174; // int32_t

constexpr uintptr_t kOffEventCtxType                       = 0x000; // uint8_t
constexpr uint8_t   kEventForceRefreshObjectives           = 0x18;

// Vtable layouts
constexpr size_t kSponsorObjVtableSlots                    = 13;
constexpr size_t kSponsorObjSlotDtor                       = 0;  // +0x00
constexpr size_t kSponsorObjSlotCheckEntitlement           = 5;  // +0x28
constexpr size_t kSponsorObjSlotHandleEntitlement          = 6;  // +0x30
constexpr size_t kSponsorObjSlotOnEvent                    = 9;  // +0x48

constexpr size_t kSaveIfaceVtableSlots                     = 15;
constexpr size_t kSaveIfaceSlotLoad                        = 2;  // +0x10 (ObjSys=0x2E5DB0, SponsorSys=0x300A00)
constexpr size_t kSaveIfaceSlotPostLoad                    = 3;  // +0x18 (ObjSys=0x2E8100, SponsorSys=0x301D70)
constexpr size_t kSaveIfaceSlotCheckEntitlement            = 5;  // +0x28 (ObjSys=0x2E6D20, SponsorSys=0x3018F0)
constexpr size_t kSaveIfaceSlotHandleEntitlement           = 6;  // +0x30 (ObjSys=0x2E7DC0, SponsorSys=0x301D40)

constexpr size_t kCompVtableSlots                          = 28;
constexpr size_t kCompSlotDtor                             = 0;  // +0x00
constexpr size_t kCompSlotCalcBaseline                     = 19; // +0x98
constexpr size_t kCompSlotGetTotalProgress                 = 27; // +0xD8

struct CmuiFuncVtable {
    void* invoke;
    void* copy;
    void* move;
    void* destroy;
};

using FnSponsorSelectCbInvoke  = void(*)(void* capture);
using FnSponsorObjDtor         = void*(*)(void* obj, uint32_t flags);
using FnSponsorObjOnEvent      = uint8_t(*)(void* obj, void* eventCtx);
using FnSponsorObjCheckEnt     = uint8_t(*)(void* obj);
using FnSponsorObjHandleEnt    = int32_t(*)(void* obj);
using FnSaveIfaceLoad          = int32_t(*)(void* saveIface, void* reader, uint32_t version);
using FnSaveIfacePostLoad      = int32_t(*)(void* saveIface);
using FnSaveIfaceCheckEnt      = uint8_t(*)(void* saveIface);
using FnSaveIfaceHandleEnt     = int32_t(*)(void* saveIface);
using FnCompGetTotalProgress   = float(*)(void* comp);
using FnCompDtor               = void*(*)(void* comp, uint32_t flags);
using FnFindSponsor            = void*(*)(void* sponsorSys, uint32_t sponsorId);
using FnSetSponsorObjsActive   = void(*)(void* sponsorSys, uint32_t sponsorId, const uint16_t* playerId, uint8_t active);
using FnObjectiveReset         = void(*)(void* obj);

uintptr_t g_exeBase = 0;

std::atomic<uintptr_t> g_playerSponsorSys{0};
std::atomic<uintptr_t> g_objectiveSys{0};
std::atomic<bool> g_sponsorSaveHookInstalled{false};
std::atomic<bool> g_objSaveHookInstalled{false};
std::atomic<bool> g_initialObjSyncDone{false};

void* g_origSponsorObjVt = nullptr;
void* g_sponsorObjVtClone[kSponsorObjVtableSlots] = {};

void* g_origObjSysSaveVt = nullptr;
void* g_objSysSaveVtClone[kSaveIfaceVtableSlots] = {};

void* g_origSponsorSysSaveVt = nullptr;
void* g_sponsorSysSaveVtClone[kSaveIfaceVtableSlots] = {};

void* g_origHitTotalVt = nullptr;
void* g_hitTotalVtClone[kCompVtableSlots] = {};

// SEH-protected POD leaf helpers (no C++ objects requiring unwinding inside __try)
bool SafeReadPtr(uintptr_t addr, uintptr_t* out) {
    if (addr < 0x10000) return false;
    __try {
        *out = *reinterpret_cast<const uintptr_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWritePtr(uintptr_t addr, void* val) {
    if (addr < 0x10000) return false;
    __try {
        *reinterpret_cast<void**>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadU8(uintptr_t addr, uint8_t* out) {
    if (addr < 0x10000) return false;
    __try {
        *out = *reinterpret_cast<const uint8_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteU8(uintptr_t addr, uint8_t val) {
    if (addr < 0x10000) return false;
    __try {
        *reinterpret_cast<uint8_t*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadU16(uintptr_t addr, uint16_t* out) {
    if (addr < 0x10000) return false;
    __try {
        *out = *reinterpret_cast<const uint16_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadU32(uintptr_t addr, uint32_t* out) {
    if (addr < 0x10000) return false;
    __try {
        *out = *reinterpret_cast<const uint32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteU32(uintptr_t addr, uint32_t val) {
    if (addr < 0x10000) return false;
    __try {
        *reinterpret_cast<uint32_t*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadI32(uintptr_t addr, int32_t* out) {
    if (addr < 0x10000) return false;
    __try {
        *out = *reinterpret_cast<const int32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadU64(uintptr_t addr, uint64_t* out) {
    if (addr < 0x10000) return false;
    __try {
        *out = *reinterpret_cast<const uint64_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadFloat(uintptr_t addr, float* out) {
    if (addr < 0x10000) return false;
    __try {
        *out = *reinterpret_cast<const float*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteFloat(uintptr_t addr, float val) {
    if (addr < 0x10000) return false;
    __try {
        *reinterpret_cast<float*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeCloneVtable(void* src, void** dst, size_t count) {
    if (!src || !dst || count == 0) return false;
    __try {
        std::memcpy(dst, src, count * sizeof(void*));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsFixEnabled() {
    const auto& cfg = GetSettings();
    return cfg.enabled && cfg.fixSponsorProgress;
}

bool IsKeepProgressOnSwitchEnabled() {
    const auto& cfg = GetSettings();
    return cfg.enabled && cfg.keepSponsorProgressOnSwitch;
}

bool SafeSponsorKeysEqual(uintptr_t keyA, uintptr_t keyB) {
    if (keyA < 0x10000 || keyB < 0x10000) return false;
    __try {
        const auto* a = reinterpret_cast<const uint8_t*>(keyA);
        const auto* b = reinterpret_cast<const uint8_t*>(keyB);
        // SponsorKey layout verified at 0x1400F5880: [0x00..0x13] + [0x18]
        return std::memcmp(a, b, 0x14) == 0 && a[0x18] == b[0x18];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsObjectiveInActiveSponsor(uint32_t objectiveId) {
    const uintptr_t sponsorSys = g_playerSponsorSys.load(std::memory_order_acquire);
    if (sponsorSys < 0x10000 || g_exeBase == 0) return false;

    uint32_t activeSponsorId = 0;
    if (!SafeReadU32(sponsorSys + kOffSponsorSysActiveSponsorId, &activeSponsorId) || activeSponsorId == 0) {
        return false;
    }

    auto fnFindSponsor = reinterpret_cast<FnFindSponsor>(g_exeBase + kRvaSponsorFindById);
    void* sponsor = fnFindSponsor(reinterpret_cast<void*>(sponsorSys), activeSponsorId);
    if (!sponsor) return false;

    const uintptr_t sponsorAddr = reinterpret_cast<uintptr_t>(sponsor);
    uintptr_t idsPtr = 0;
    int32_t idsCount = 0;
    if (!SafeReadPtr(sponsorAddr + kOffSponsorObjIdsData, &idsPtr) ||
        !SafeReadI32(sponsorAddr + kOffSponsorObjIdsCount, &idsCount) ||
        idsPtr < 0x10000 || idsCount <= 0 || idsCount > 64) {
        return false;
    }

    for (int32_t i = 0; i < idsCount; ++i) {
        uint32_t id = 0;
        if (SafeReadU32(idsPtr + static_cast<uintptr_t>(i) * sizeof(uint32_t), &id) && id == objectiveId) {
            return true;
        }
    }
    return false;
}

// Deactivates the current sponsor's incomplete objectives without calling
// Objective::Reset() or OnDeactivate() (which shifts m_baseline += m_selfProgress),
// then clears m_activeSponsorId so PlayerSponsorSystem::SetActiveSponsor (0x300720)
// jumps straight to activating the new sponsor without resetting old progress.
void DeactivateActiveSponsorWithoutReset() {
    const uintptr_t sponsorSys = g_playerSponsorSys.load(std::memory_order_acquire);
    const uintptr_t objSys     = g_objectiveSys.load(std::memory_order_acquire);
    if (sponsorSys < 0x10000 || objSys < 0x10000 || g_exeBase == 0) {
        return;
    }

    uint32_t oldSponsorId = 0;
    if (!SafeReadU32(sponsorSys + kOffSponsorSysActiveSponsorId, &oldSponsorId) || oldSponsorId == 0) {
        return;
    }

    auto fnFindSponsor = reinterpret_cast<FnFindSponsor>(g_exeBase + kRvaSponsorFindById);
    void* oldSponsor = fnFindSponsor(reinterpret_cast<void*>(sponsorSys), oldSponsorId);
    if (!oldSponsor) {
        return;
    }

    const uintptr_t sponsorAddr = reinterpret_cast<uintptr_t>(oldSponsor);
    uintptr_t idsPtr = 0;
    int32_t idsCount = 0;
    if (!SafeReadPtr(sponsorAddr + kOffSponsorObjIdsData, &idsPtr) ||
        !SafeReadI32(sponsorAddr + kOffSponsorObjIdsCount, &idsCount) ||
        idsPtr < 0x10000 || idsCount <= 0 || idsCount > 64) {
        return;
    }

    uintptr_t playersData = 0;
    int32_t playersCount = 0;
    if (!SafeReadPtr(objSys + kOffObjSysPlayersData, &playersData) ||
        !SafeReadI32(objSys + kOffObjSysPlayersCount, &playersCount) ||
        playersData < 0x10000 || playersCount <= 0 || playersCount > 16) {
        return;
    }

    int preserved = 0;
    for (int32_t p = 0; p < playersCount; ++p) {
        const uintptr_t entryAddr = playersData + static_cast<uintptr_t>(p) * kStridePlayerObjectivesEntry;
        uintptr_t objsData = 0;
        int32_t objsCount = 0;
        if (!SafeReadPtr(entryAddr + kOffPlayerEntryObjsData, &objsData) ||
            !SafeReadI32(entryAddr + kOffPlayerEntryObjsCount, &objsCount) ||
            objsData < 0x10000 || objsCount <= 0 || objsCount > 8192) {
            continue;
        }

        for (int32_t i = 0; i < objsCount; ++i) {
            uint32_t slotId = 0;
            uintptr_t objAddr = 0;
            const uintptr_t slotAddr = objsData + static_cast<uintptr_t>(i) * kStrideObjectiveSlot;
            if (!SafeReadU32(slotAddr, &slotId) || !SafeReadPtr(slotAddr + 0x08, &objAddr) || objAddr < 0x10000) {
                continue;
            }

            bool belongsToOld = false;
            for (int32_t k = 0; k < idsCount; ++k) {
                uint32_t targetId = 0;
                if (SafeReadU32(idsPtr + static_cast<uintptr_t>(k) * sizeof(uint32_t), &targetId) &&
                    targetId == slotId) {
                    belongsToOld = true;
                    break;
                }
            }
            if (!belongsToOld) continue;

            uint8_t state = 0;
            if (SafeReadU8(objAddr + kOffObjState, &state) && state == 0) {
                // Directly set m_bIsActive = 0 so UpdateBaseline (CalcBaseline = raw - m_selfProgress)
                // preserves progress cleanly while another sponsor is active, without calling
                // OnDeactivate() (0x2D8A30) or Objective::Reset() (0x2D7430).
                SafeWriteU8(objAddr + kOffObjIsActive, 0);
                ++preserved;
            }
        }
    }

    // Clearing m_activeSponsorId causes PlayerSponsorSystem::SetActiveSponsor (0x300745)
    // to skip both SetSponsorObjectivesActive(false) and ResetSponsorObjectives (0x3000B0).
    SafeWriteU32(sponsorSys + kOffSponsorSysActiveSponsorId, 0);
    LogInfo("[SponsorFix] Switching away from sponsor 0x%08X without reset (preserved %d incomplete objective(s)).",
            oldSponsorId, preserved);
}

// [Fix 4] HitTotalRequirement::CalcBaseline (+0x98) without double-scaling
void* Hook_HitTotalDtor(void* comp, uint32_t flags) {
    if (comp && g_origHitTotalVt) {
        SafeWritePtr(reinterpret_cast<uintptr_t>(comp), g_origHitTotalVt);
        auto fnOrig = reinterpret_cast<FnCompDtor>(
            reinterpret_cast<void**>(g_origHitTotalVt)[kCompSlotDtor]
        );
        if (fnOrig) return fnOrig(comp, flags);
    }
    return comp;
}

float Hook_HitTotalCalcBaseline(void* comp, void* eventCtx) {
    if (!comp || !eventCtx) return 0.0f;
    const uintptr_t compAddr = reinterpret_cast<uintptr_t>(comp);
    const uintptr_t ctxAddr  = reinterpret_cast<uintptr_t>(eventCtx);

    uint8_t mode = 0;
    int32_t target = 0;
    float selfProgress = 0.0f;
    if (!SafeReadU8(compAddr + kOffHitTotalMode, &mode) ||
        !SafeReadI32(compAddr + kOffHitTotalTarget, &target) ||
        !SafeReadFloat(compAddr + kOffCompSelfProgress, &selfProgress) ||
        target <= 0) {
        return 0.0f;
    }

    int32_t stat = 0;
    if (mode == 1) {
        SafeReadI32(ctxAddr + 0x68, &stat);
    } else if (mode == 0) {
        SafeReadI32(ctxAddr + 0x6C, &stat);
    }

    return (static_cast<float>(stat) / static_cast<float>(target)) - selfProgress;
}

// [Fix 2] Recursively refresh RepeatComponent::m_totalProgress (+0x24) after
// LoadExtraData (0x2D2DA0) and attach cloned HitTotalRequirement vtable.
void RepairComponentTree(uintptr_t compAddr, int depth, int& repairedCount) {
    if (compAddr < 0x10000 || depth > 8) return;

    uintptr_t vtAddr = 0;
    if (!SafeReadPtr(compAddr, &vtAddr) || vtAddr < 0x10000) return;

    if (vtAddr == g_exeBase + kRvaRepeatComponentVTable) {
        auto fnGetTotal = reinterpret_cast<FnCompGetTotalProgress>(
            reinterpret_cast<void**>(vtAddr)[kCompSlotGetTotalProgress]
        );
        if (fnGetTotal) {
            float oldTotal = 0.0f;
            SafeReadFloat(compAddr + kOffCompTotalProgress, &oldTotal);
            float newTotal = fnGetTotal(reinterpret_cast<void*>(compAddr));
            if (newTotal > oldTotal) {
                SafeWriteFloat(compAddr + kOffCompTotalProgress, newTotal);
                ++repairedCount;
            }
        }
    } else if (vtAddr == g_exeBase + kRvaHitTotalReqVTable) {
        if (!g_origHitTotalVt) {
            void* origVt = reinterpret_cast<void*>(vtAddr);
            if (SafeCloneVtable(origVt, g_hitTotalVtClone, kCompVtableSlots)) {
                g_origHitTotalVt = origVt;
                g_hitTotalVtClone[kCompSlotDtor]         = reinterpret_cast<void*>(&Hook_HitTotalDtor);
                g_hitTotalVtClone[kCompSlotCalcBaseline] = reinterpret_cast<void*>(&Hook_HitTotalCalcBaseline);
            }
        }
        if (g_origHitTotalVt) {
            SafeWritePtr(compAddr, g_hitTotalVtClone);
        }
    }

    uintptr_t childrenData = 0;
    int32_t childrenCount = 0;
    if (SafeReadPtr(compAddr + kOffCompChildrenData, &childrenData) &&
        SafeReadI32(compAddr + kOffCompChildrenCount, &childrenCount) &&
        childrenData >= 0x10000 && childrenCount > 0 && childrenCount <= 64) {
        for (int32_t i = 0; i < childrenCount; ++i) {
            uintptr_t childAddr = 0;
            if (SafeReadPtr(childrenData + static_cast<uintptr_t>(i) * sizeof(uintptr_t), &childAddr)) {
                RepairComponentTree(childAddr, depth + 1, repairedCount);
            }
        }
    }
}

void* Hook_SponsorObjDtor(void* obj, uint32_t flags) {
    if (obj && g_origSponsorObjVt) {
        SafeWritePtr(reinterpret_cast<uintptr_t>(obj), g_origSponsorObjVt);
        auto fnOrig = reinterpret_cast<FnSponsorObjDtor>(
            reinterpret_cast<void**>(g_origSponsorObjVt)[kSponsorObjSlotDtor]
        );
        if (fnOrig) return fnOrig(obj, flags);
    }
    return obj;
}

uint8_t Hook_SponsorObjOnEvent(void* obj, void* eventCtx) {
    auto fnOrig = reinterpret_cast<FnSponsorObjOnEvent>(
        reinterpret_cast<void**>(g_origSponsorObjVt)[kSponsorObjSlotOnEvent]
    );
    if (!obj || !eventCtx || !fnOrig || !IsFixEnabled()) {
        return fnOrig ? fnOrig(obj, eventCtx) : 0;
    }

    const uintptr_t objAddr = reinterpret_cast<uintptr_t>(obj);
    const uintptr_t ctxAddr = reinterpret_cast<uintptr_t>(eventCtx);

    uint8_t state = 0;
    uint8_t eventType = 0;
    uint32_t objId = 0;
    SafeReadU8(objAddr + kOffObjState, &state);
    SafeReadU8(ctxAddr + kOffEventCtxType, &eventType);
    SafeReadU32(objAddr + kOffObjId, &objId);

    // [Fix 1] Protect m_state == 1 (completed mid-race, rewards already granted,
    // awaiting post-race CommitCompleted 1->2) from being wiped by reset events.
    if (state == 1 && eventType != kEventForceRefreshObjectives) {
        uint64_t resetMask = 0;
        SafeReadU64(objAddr + kOffObjResetEventsMask, &resetMask);
        if (eventType < 64 && ((resetMask >> eventType) & 1ull) != 0) {
            LogInfo("[SponsorFix] Blocked reset of completed-uncommitted SponsorObjective 0x%08X on event 0x%02X.",
                    objId, eventType);
        }
        return 1;
    }

    // [Fix 3a] Self-heal m_bIsActive (+0x1E0) desync before OnEvent runs.
    if (state == 0) {
        uint8_t isActive = 0;
        if (SafeReadU8(objAddr + kOffObjIsActive, &isActive) && isActive == 0) {
            if (IsObjectiveInActiveSponsor(objId)) {
                SafeWriteU8(objAddr + kOffObjIsActive, 1);
                LogInfo("[SponsorFix] Restored missing m_bIsActive=1 on active SponsorObjective 0x%08X (event 0x%02X).",
                        objId, eventType);
            }
        }
    }

    return fnOrig(obj, eventCtx);
}

int32_t Hook_SponsorObjHandleEntitlementRevoked(void* obj) {
    auto fnOrig = reinterpret_cast<FnSponsorObjHandleEnt>(
        reinterpret_cast<void**>(g_origSponsorObjVt)[kSponsorObjSlotHandleEntitlement]
    );
    if (!obj || !g_origSponsorObjVt || !IsFixEnabled()) {
        return fnOrig ? fnOrig(obj) : 0;
    }

    const uintptr_t objAddr = reinterpret_cast<uintptr_t>(obj);
    auto fnCheck = reinterpret_cast<FnSponsorObjCheckEnt>(
        reinterpret_cast<void**>(g_origSponsorObjVt)[kSponsorObjSlotCheckEntitlement]
    );
    if (!fnCheck || !fnCheck(obj)) {
        return 0;
    }

    uint8_t handledBefore = 0;
    SafeReadU8(objAddr + kOffObjEntitlementHandled, &handledBefore);

    const int32_t rc = fnOrig ? fnOrig(obj) : 0;

    // [Fix 3c] Vanilla 0x1402D6BED inverted the one-shot guard (skipped reset when [obj+0x20] == 0).
    if (handledBefore == 0 && fnCheck(obj)) {
        uint32_t objId = 0;
        SafeReadU32(objAddr + kOffObjId, &objId);
        LogInfo("[SponsorFix] Objective 0x%08X entitlement revoked; applying fixed one-shot reset.", objId);
        SafeWriteU8(objAddr + kOffObjEntitlementHandled, 1);
        auto fnReset = reinterpret_cast<FnObjectiveReset>(g_exeBase + kRvaObjectiveReset);
        fnReset(obj);
    }
    return rc;
}

int SyncAndPatchAllObjectives(const char* reason, bool allowRepeatEval) {
    const uintptr_t objSys = g_objectiveSys.load(std::memory_order_acquire);
    if (objSys < 0x10000 || g_exeBase == 0) return 0;

    uintptr_t playersData = 0;
    int32_t playersCount = 0;
    if (!SafeReadPtr(objSys + kOffObjSysPlayersData, &playersData) ||
        !SafeReadI32(objSys + kOffObjSysPlayersCount, &playersCount) ||
        playersData < 0x10000 || playersCount <= 0 || playersCount > 16) {
        return 0;
    }

    int totalSponsorObjs = 0;
    int hookedSponsors = 0;
    int repairedRepeat = 0;
    int reactivated = 0;

    for (int32_t p = 0; p < playersCount; ++p) {
        const uintptr_t entryAddr = playersData + static_cast<uintptr_t>(p) * kStridePlayerObjectivesEntry;
        uintptr_t objsData = 0;
        int32_t objsCount = 0;
        if (!SafeReadPtr(entryAddr + kOffPlayerEntryObjsData, &objsData) ||
            !SafeReadI32(entryAddr + kOffPlayerEntryObjsCount, &objsCount) ||
            objsData < 0x10000 || objsCount <= 0 || objsCount > 8192) {
            continue;
        }

        for (int32_t i = 0; i < objsCount; ++i) {
            uintptr_t objAddr = 0;
            if (!SafeReadPtr(objsData + static_cast<uintptr_t>(i) * kStrideObjectiveSlot + 0x08, &objAddr) ||
                objAddr < 0x10000) {
                continue;
            }

            if (allowRepeatEval) {
                uintptr_t compsData = 0;
                int32_t compsCount = 0;
                if (SafeReadPtr(objAddr + kOffObjComponentsData, &compsData) &&
                    SafeReadI32(objAddr + kOffObjComponentsCount, &compsCount) &&
                    compsData >= 0x10000 && compsCount > 0 && compsCount <= 64) {
                    for (int32_t c = 0; c < compsCount; ++c) {
                        uintptr_t compAddr = 0;
                        if (SafeReadPtr(compsData + static_cast<uintptr_t>(c) * sizeof(uintptr_t), &compAddr)) {
                            RepairComponentTree(compAddr, 0, repairedRepeat);
                        }
                    }
                }
            }

            uintptr_t vtAddr = 0;
            if (!SafeReadPtr(objAddr, &vtAddr)) continue;
            if (vtAddr == g_exeBase + kRvaSponsorObjectiveVTable) {
                if (!g_origSponsorObjVt) {
                    void* origVt = reinterpret_cast<void*>(vtAddr);
                    if (SafeCloneVtable(origVt, g_sponsorObjVtClone, kSponsorObjVtableSlots)) {
                        g_origSponsorObjVt = origVt;
                        g_sponsorObjVtClone[kSponsorObjSlotDtor]              = reinterpret_cast<void*>(&Hook_SponsorObjDtor);
                        g_sponsorObjVtClone[kSponsorObjSlotHandleEntitlement] = reinterpret_cast<void*>(&Hook_SponsorObjHandleEntitlementRevoked);
                        g_sponsorObjVtClone[kSponsorObjSlotOnEvent]           = reinterpret_cast<void*>(&Hook_SponsorObjOnEvent);
                    }
                }
                if (g_origSponsorObjVt && SafeWritePtr(objAddr, g_sponsorObjVtClone)) {
                    ++hookedSponsors;
                }
            }

            if (vtAddr == g_exeBase + kRvaSponsorObjectiveVTable ||
                vtAddr == reinterpret_cast<uintptr_t>(g_sponsorObjVtClone)) {
                ++totalSponsorObjs;
                if (allowRepeatEval) {
                    uint32_t objId = 0;
                    uint8_t state = 0;
                    uint8_t isActive = 0;
                    if (SafeReadU32(objAddr + kOffObjId, &objId) &&
                        SafeReadU8(objAddr + kOffObjState, &state) &&
                        SafeReadU8(objAddr + kOffObjIsActive, &isActive) &&
                        state == 0 && isActive == 0 && IsObjectiveInActiveSponsor(objId)) {
                        SafeWriteU8(objAddr + kOffObjIsActive, 1);
                        ++reactivated;
                    }
                }
            }
        }
    }

    if (totalSponsorObjs > 0) {
        g_initialObjSyncDone.store(true, std::memory_order_release);
    }

    if (hookedSponsors > 0 || repairedRepeat > 0 || reactivated > 0) {
        LogInfo("[SponsorFix] Sync (%s): hooked=%d/%d SponsorObjectives, repairedRepeat=%d, reactivated=%d.",
                reason ? reason : "unknown", hookedSponsors, totalSponsorObjs, repairedRepeat, reactivated);
    }
    return totalSponsorObjs;
}

int32_t Hook_ObjSysSaveLoad(void* saveIface, void* reader, uint32_t version) {
    if (IsFixEnabled()) {
        SyncAndPatchAllObjectives("Pre-ObjectiveSystem::Load", true);
    }

    auto fnOrig = reinterpret_cast<FnSaveIfaceLoad>(
        reinterpret_cast<void**>(g_origObjSysSaveVt)[kSaveIfaceSlotLoad]
    );
    const int32_t rc = fnOrig ? fnOrig(saveIface, reader, version) : 0;

    if (IsFixEnabled()) {
        SyncAndPatchAllObjectives("Post-ObjectiveSystem::Load", true);
    }
    return rc;
}

int32_t Hook_SponsorSysSaveLoad(void* saveIface, void* reader, uint32_t version) {
    auto fnOrig = reinterpret_cast<FnSaveIfaceLoad>(
        reinterpret_cast<void**>(g_origSponsorSysSaveVt)[kSaveIfaceSlotLoad]
    );
    const int32_t rc = fnOrig ? fnOrig(saveIface, reader, version) : 0;

    if (IsFixEnabled()) {
        SyncAndPatchAllObjectives("Post-PlayerSponsorSystem::Load", true);
    }
    return rc;
}

int32_t Hook_SponsorSysSavePostLoad(void* saveIface) {
    auto fnOrig = reinterpret_cast<FnSaveIfacePostLoad>(
        reinterpret_cast<void**>(g_origSponsorSysSaveVt)[kSaveIfaceSlotPostLoad]
    );
    const int32_t rc = fnOrig ? fnOrig(saveIface) : 0;

    if (IsFixEnabled()) {
        SyncAndPatchAllObjectives("Post-PlayerSponsorSystem::PostLoad", true);
    }
    return rc;
}

int32_t Hook_SponsorSysHandleEntitlementRevoked(void* saveIface) {
    auto fnOrig = reinterpret_cast<FnSaveIfaceHandleEnt>(
        reinterpret_cast<void**>(g_origSponsorSysSaveVt)[kSaveIfaceSlotHandleEntitlement]
    );
    if (!saveIface || !g_origSponsorSysSaveVt || !IsFixEnabled()) {
        return fnOrig ? fnOrig(saveIface) : 0;
    }

    auto fnCheck = reinterpret_cast<FnSaveIfaceCheckEnt>(
        reinterpret_cast<void**>(g_origSponsorSysSaveVt)[kSaveIfaceSlotCheckEntitlement]
    );
    if (fnCheck && fnCheck(saveIface)) {
        const uintptr_t sponsorSys = reinterpret_cast<uintptr_t>(saveIface) - kOffSponsorSysSaveIface;
        uint32_t activeSponsorId = 0;
        uintptr_t localPlayer = 0;
        uint16_t playerId = 0xFFFF;
        SafeReadU32(sponsorSys + kOffSponsorSysActiveSponsorId, &activeSponsorId);
        if (SafeReadPtr(sponsorSys + kOffSponsorSysLocalPlayer, &localPlayer) && localPlayer >= 0x10000) {
            SafeReadU16(localPlayer + kOffLocalPlayerId, &playerId);
        }

        // [Fix 3b] Vanilla 0x140301D40 zeroed m_activeSponsorId without deactivating objectives.
        if (activeSponsorId != 0 && playerId != 0xFFFF) {
            LogInfo("[SponsorFix] Active sponsor 0x%08X failed entitlement check; deactivating objectives before clear.",
                    activeSponsorId);
            auto fnSetActive = reinterpret_cast<FnSetSponsorObjsActive>(
                g_exeBase + kRvaSponsorSetObjectivesActive
            );
            fnSetActive(reinterpret_cast<void*>(sponsorSys), activeSponsorId, &playerId, 0);
        }
    }

    return fnOrig ? fnOrig(saveIface) : 0;
}

void AttachSystemInstances(uintptr_t sponsorSys, uintptr_t objSys, const char* source) {
    if (sponsorSys >= 0x10000) {
        uintptr_t vt = 0;
        if (SafeReadPtr(sponsorSys, &vt) && vt == g_exeBase + kRvaPlayerSponsorPrimaryVTable) {
            g_playerSponsorSys.store(sponsorSys, std::memory_order_release);
            if (objSys < 0x10000) {
                SafeReadPtr(sponsorSys + kOffSponsorSysObjectiveSys, &objSys);
            }
        }
    }

    if (objSys >= 0x10000) {
        uintptr_t vt = 0;
        if (SafeReadPtr(objSys, &vt) && vt == g_exeBase + kRvaObjectiveSystemPrimaryVTable) {
            g_objectiveSys.store(objSys, std::memory_order_release);
        }
    }

    const uintptr_t resolvedSponsor = g_playerSponsorSys.load(std::memory_order_acquire);
    const uintptr_t resolvedObj     = g_objectiveSys.load(std::memory_order_acquire);

    if (resolvedSponsor >= 0x10000 && !g_sponsorSaveHookInstalled.load(std::memory_order_acquire)) {
        uintptr_t sponsorSaveVt = 0;
        if (SafeReadPtr(resolvedSponsor + kOffSponsorSysSaveIface, &sponsorSaveVt) &&
            sponsorSaveVt == g_exeBase + kRvaPlayerSponsorSaveVTable) {
            bool expected = false;
            if (g_sponsorSaveHookInstalled.compare_exchange_strong(expected, true)) {
                void* origVt = reinterpret_cast<void*>(sponsorSaveVt);
                if (SafeCloneVtable(origVt, g_sponsorSysSaveVtClone, kSaveIfaceVtableSlots)) {
                    g_origSponsorSysSaveVt = origVt;
                    g_sponsorSysSaveVtClone[kSaveIfaceSlotPostLoad]          = reinterpret_cast<void*>(&Hook_SponsorSysSavePostLoad);
                    g_sponsorSysSaveVtClone[kSaveIfaceSlotLoad]              = reinterpret_cast<void*>(&Hook_SponsorSysSaveLoad);
                    g_sponsorSysSaveVtClone[kSaveIfaceSlotHandleEntitlement] = reinterpret_cast<void*>(&Hook_SponsorSysHandleEntitlementRevoked);
                    SafeWritePtr(resolvedSponsor + kOffSponsorSysSaveIface, g_sponsorSysSaveVtClone);
                    LogInfo("[SponsorFix] Hooked PlayerSponsorSystem::ISaveData via %s (0x%llX).",
                            source ? source : "unknown",
                            static_cast<unsigned long long>(resolvedSponsor));
                }
            }
        }
    }

    if (resolvedObj >= 0x10000 && !g_objSaveHookInstalled.load(std::memory_order_acquire)) {
        uintptr_t objSaveVt = 0;
        if (SafeReadPtr(resolvedObj + kOffObjSysSaveIface, &objSaveVt) &&
            objSaveVt == g_exeBase + kRvaObjectiveSystemSaveVTable) {
            bool expected = false;
            if (g_objSaveHookInstalled.compare_exchange_strong(expected, true)) {
                void* origVt = reinterpret_cast<void*>(objSaveVt);
                if (SafeCloneVtable(origVt, g_objSysSaveVtClone, kSaveIfaceVtableSlots)) {
                    g_origObjSysSaveVt = origVt;
                    g_objSysSaveVtClone[kSaveIfaceSlotLoad] = reinterpret_cast<void*>(&Hook_ObjSysSaveLoad);
                    SafeWritePtr(resolvedObj + kOffObjSysSaveIface, g_objSysSaveVtClone);
                    LogInfo("[SponsorFix] Hooked ObjectiveSystem::ISaveData via %s (0x%llX).",
                            source ? source : "unknown",
                            static_cast<unsigned long long>(resolvedObj));
                }
            }
        }
    }
}

// Pure SEH-protected read-only traversal of GlobalApp -> GameServices -> ServiceRegistry
// (std::unordered_map list at +0x48) to locate PlayerSponsorSystem and ObjectiveSystem
// without invoking any engine/Denuvo functions from the worker thread.
void DiscoverSystemsFromGlobalApp(const char* source) {
    if (g_exeBase == 0) return;

    uintptr_t appRoot = 0;
    uintptr_t gameServices = 0;
    if (!SafeReadPtr(g_exeBase + kRvaGlobalAppRootPtr, &appRoot) || appRoot < 0x10000 ||
        !SafeReadPtr(appRoot + kOffAppRootGameServices, &gameServices) || gameServices < 0x10000) {
        return;
    }

    uintptr_t foundSponsor = 0;
    uintptr_t foundObj = 0;

    // Direct ObjectiveSystem* slot on GameServices (+0x1A8)
    uintptr_t directObj = 0;
    uintptr_t directObjVt = 0;
    if (SafeReadPtr(gameServices + kOffGameServicesObjectiveSys, &directObj) && directObj >= 0x10000 &&
        SafeReadPtr(directObj, &directObjVt) && directObjVt == g_exeBase + kRvaObjectiveSystemPrimaryVTable) {
        foundObj = directObj;
    }

    // Walk ServiceRegistry std::unordered_map list (head at [serviceReg + 0x48])
    uintptr_t regPtrHolder = 0;
    uintptr_t serviceReg = 0;
    uintptr_t head = 0;
    if (SafeReadPtr(gameServices + kOffGameServicesRegistryPtr, &regPtrHolder) && regPtrHolder >= 0x10000 &&
        SafeReadPtr(regPtrHolder, &serviceReg) && serviceReg >= 0x10000 &&
        SafeReadPtr(serviceReg + kOffServiceRegListHead, &head) && head >= 0x10000) {
        uintptr_t node = 0;
        if (SafeReadPtr(head, &node)) {
            for (int step = 0; step < 512 && node >= 0x10000 && node != head; ++step) {
                uintptr_t svc = 0;
                uintptr_t vt = 0;
                if (SafeReadPtr(node + 0x18, &svc) && svc >= 0x10000 && SafeReadPtr(svc, &vt)) {
                    if (vt == g_exeBase + kRvaPlayerSponsorPrimaryVTable) {
                        foundSponsor = svc;
                    } else if (vt == g_exeBase + kRvaObjectiveSystemPrimaryVTable) {
                        foundObj = svc;
                    }
                    if (foundSponsor != 0 && foundObj != 0) {
                        break;
                    }
                }
                uintptr_t next = 0;
                if (!SafeReadPtr(node, &next) || next == node) {
                    break;
                }
                node = next;
            }
        }
    }

    if (foundSponsor != 0 || foundObj != 0) {
        AttachSystemInstances(foundSponsor, foundObj, source);
    }
}

void HandleSponsorSelectAttempt(uintptr_t screenAddr, void* capture, uintptr_t origInvokeRva) {
    auto fnOrig = reinterpret_cast<FnSponsorSelectCbInvoke>(g_exeBase + origInvokeRva);
    if (!IsKeepProgressOnSwitchEnabled() || screenAddr < 0x10000) {
        fnOrig(capture);
        return;
    }

    if (g_playerSponsorSys.load(std::memory_order_acquire) < 0x10000 ||
        g_objectiveSys.load(std::memory_order_acquire) < 0x10000) {
        DiscoverSystemsFromGlobalApp("PlayerSponsorsScreen::OnSelect");
    }

    if (g_playerSponsorSys.load(std::memory_order_acquire) < 0x10000 ||
        g_objectiveSys.load(std::memory_order_acquire) < 0x10000) {
        LogWarn("[SponsorFix] Sponsor select intercepted, but systems not resolved yet; using vanilla.");
        fnOrig(capture);
        return;
    }

    uint32_t screenActiveId = 0;
    if (!SafeReadU32(screenAddr + kOffSponsorScreenActiveId, &screenActiveId) || screenActiveId == 0) {
        // No active sponsor yet; vanilla switches directly with no confirmation popup or reset.
        fnOrig(capture);
        return;
    }

    if (SafeSponsorKeysEqual(screenAddr + kOffSponsorScreenSelectedKey,
                             screenAddr + kOffSponsorScreenActiveKey)) {
        // Clicking the already-active sponsor: let vanilla ignore it.
        fnOrig(capture);
        return;
    }

    // Temporarily clear screen->activeSponsorId (+0x328) so OnSelectSponsor (0x4B2790)
    // still validates unlock & incomplete status, then bypasses the "will reset progress"
    // confirmation popup at 0x4B281E and sets [screen + 0x390] |= 1 directly.
    SafeWriteU32(screenAddr + kOffSponsorScreenActiveId, 0);
    fnOrig(capture);
    SafeWriteU32(screenAddr + kOffSponsorScreenActiveId, screenActiveId);

    uint32_t flags = 0;
    if (SafeReadU32(screenAddr + kOffSponsorScreenFlags, &flags) && (flags & 1u) != 0) {
        DeactivateActiveSponsorWithoutReset();
    }
}

void Hook_SponsorTileSelectInvoke(void* capture) {
    uintptr_t tileCtx = 0;
    uintptr_t screenAddr = 0;
    if (capture && SafeReadPtr(reinterpret_cast<uintptr_t>(capture), &tileCtx) && tileCtx >= 0x10000) {
        SafeReadPtr(tileCtx + 0x18, &screenAddr);
    }
    HandleSponsorSelectAttempt(screenAddr, capture, kRvaSponsorTileSelectInvoke);
}

void Hook_SponsorButtonSelectInvoke(void* capture) {
    uintptr_t screenAddr = 0;
    if (capture) {
        SafeReadPtr(reinterpret_cast<uintptr_t>(capture), &screenAddr);
    }
    HandleSponsorSelectAttempt(screenAddr, capture, kRvaSponsorButtonSelectInvoke);
}

void InstallSrdataVtableHook(uintptr_t vtableRva, uintptr_t guardRva,
                             void* invokeFn, void* copyFn, void* moveFn, void* destroyFn) {
    auto* vt = reinterpret_cast<CmuiFuncVtable*>(g_exeBase + vtableRva);
    vt->invoke  = invokeFn;
    vt->copy    = copyFn;
    vt->move    = moveFn;
    vt->destroy = destroyFn;

    auto* guard = reinterpret_cast<volatile int32_t*>(g_exeBase + guardRva);
    *guard = static_cast<int32_t>(0x80000001u);
}

} // namespace

void PollAttachSponsorFixSystems() {
    if (g_exeBase == 0) return;

    const bool hasSaveHooks = g_sponsorSaveHookInstalled.load(std::memory_order_acquire) &&
                              g_objSaveHookInstalled.load(std::memory_order_acquire);
    const bool syncedObjs   = g_initialObjSyncDone.load(std::memory_order_acquire);
    if (hasSaveHooks && syncedObjs) {
        return;
    }

    if (!hasSaveHooks) {
        DiscoverSystemsFromGlobalApp("GlobalApp");
    }

    if (g_objSaveHookInstalled.load(std::memory_order_acquire) &&
        !g_initialObjSyncDone.load(std::memory_order_acquire) &&
        IsFixEnabled()) {
        // From the worker thread, only patch SponsorObjective vtables (pure pointer
        // writes, no Denuvo VM calls); RepeatComponent/active sync runs on game thread
        // inside ISaveData::Load/PostLoad and SponsorObjective::OnEvent.
        SyncAndPatchAllObjectives("GlobalAppPoll", false);
    }
}

bool InstallSponsorProgressFixHooks(uintptr_t exeBase) {
    if (exeBase == 0) return false;
    g_exeBase = exeBase;

    InstallSrdataVtableHook(
        kRvaSrSponsorTileSelectVTable,
        kRvaSrSponsorTileSelectGuard,
        reinterpret_cast<void*>(&Hook_SponsorTileSelectInvoke),
        reinterpret_cast<void*>(exeBase + kRvaCopyQword),
        reinterpret_cast<void*>(exeBase + kRvaCopyQword),
        reinterpret_cast<void*>(exeBase + kRvaNoop)
    );

    InstallSrdataVtableHook(
        kRvaSrSponsorBtnSelectVTable,
        kRvaSrSponsorBtnSelectGuard,
        reinterpret_cast<void*>(&Hook_SponsorButtonSelectInvoke),
        reinterpret_cast<void*>(exeBase + kRvaCopyQword),
        reinterpret_cast<void*>(exeBase + kRvaCopyQword),
        reinterpret_cast<void*>(exeBase + kRvaNoop)
    );

    PollAttachSponsorFixSystems();

    LogInfo("[SponsorFix] Installed Denuvo-safe .srdata hooks (FixSponsorProgress=%s, KeepSponsorProgressOnSwitch=%s).",
            IsFixEnabled() ? "ON" : "OFF",
            IsKeepProgressOnSwitchEnabled() ? "ON" : "OFF");
    return true;
}

} // namespace glmod
