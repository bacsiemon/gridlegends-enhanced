#include "fixes/vehicle_collision_fix.h"
#include "config/settings.h"
#include "core/game_rvas.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace glmod {
namespace {

struct CollisionAssistanceParams {
    uint8_t enableComInterp;                  // +0x00
    uint8_t enableUpDirResolve;               // +0x01
    uint8_t enableAiVsAi;                     // +0x02
    uint8_t vehVsVehFrictionless;             // +0x03
    float   comInterpAIMin;                   // +0x04
    float   comInterpAIMax;                   // +0x08
    float   comInterpHumanMin;                // +0x0C
    float   comInterpHumanMax;                // +0x10
    float   upDirInterp;                      // +0x14
    float   absTriggerSpeed;                  // +0x18
    float   relTriggerSpeed;                  // +0x1C
    float   minMassScale;                     // +0x20
    float   maxMassScale;                     // +0x24
    float   minInertiaScale;                  // +0x28
    float   maxInertiaScale;                  // +0x2C
    float   minAngle;                         // +0x30
    float   maxAngle;                         // +0x34
    float   minDistance;                      // +0x38
    float   maxDistance;                      // +0x3C
    float   minVelocityToContactDelta;        // +0x40
    float   wheelToWheelFriction;             // +0x44
    float   wheelToWheelMultiple;             // +0x48
    float   wheelToWheelMaxImpulse;           // +0x4C
    float   aiBiasingPercentage;              // +0x50
    uint8_t enableDullAngularEffect;          // +0x54
    uint8_t pad55[3];                         // +0x55..+0x57
    float   maxInertiaScaleDullAngularEffect; // +0x58
};

static_assert(sizeof(CollisionAssistanceParams) == 0x5C, "CollisionAssistanceParams must be 0x5C bytes");
static_assert(offsetof(CollisionAssistanceParams, enableComInterp) == 0x00, "offset +0x00 mismatch");
static_assert(offsetof(CollisionAssistanceParams, comInterpAIMin) == 0x04, "offset +0x04 mismatch");
static_assert(offsetof(CollisionAssistanceParams, comInterpHumanMin) == 0x0C, "offset +0x0C mismatch");
static_assert(offsetof(CollisionAssistanceParams, minMassScale) == 0x20, "offset +0x20 mismatch");
static_assert(offsetof(CollisionAssistanceParams, aiBiasingPercentage) == 0x50, "offset +0x50 mismatch");
static_assert(offsetof(CollisionAssistanceParams, enableDullAngularEffect) == 0x54, "offset +0x54 mismatch");
static_assert(offsetof(CollisionAssistanceParams, maxInertiaScaleDullAngularEffect) == 0x58, "offset +0x58 mismatch");

// Local class/struct offsets (kept out of game_rvas.h per repo rules)
inline constexpr uintptr_t kOffContactRbA           = 0x18;
inline constexpr uintptr_t kOffContactRbB           = 0x20;
inline constexpr uintptr_t kOffContactNext          = 0x28;
inline constexpr uintptr_t kOffContactIsStaticB     = 0x44;
inline constexpr uintptr_t kOffContactSolverFlags   = 0x46;
inline constexpr uintptr_t kOffContactGeomA         = 0x48;
inline constexpr uintptr_t kOffContactGeomB         = 0x50;
inline constexpr uintptr_t kOffContactMatA          = 0x58;
inline constexpr uintptr_t kOffContactMatB          = 0x60;
inline constexpr uintptr_t kOffContactPenetration   = 0x68;
inline constexpr uintptr_t kOffContactScales        = 0x70;
inline constexpr uintptr_t kOffContactNormal        = 0xB0;
inline constexpr uintptr_t kOffContactImmovableMode = 0xC0;
inline constexpr uintptr_t kOffContactFlags         = 0xC1;

inline constexpr uintptr_t kOffRbWorldSub           = 0x480;
inline constexpr uintptr_t kOffRbInvInertiaY        = 0x114;
inline constexpr uintptr_t kOffRbRightVec           = 0x180; // float[3] unit right vector
inline constexpr uintptr_t kOffRbForwardVec         = 0x1A0; // float[3] unit forward vector
inline constexpr uintptr_t kOffRbComPos             = 0x1B0;
inline constexpr uintptr_t kOffRbAngVel             = 0x340;
inline constexpr uintptr_t kOffRbLinVel             = 0x360;
inline constexpr uintptr_t kOffRbMass               = 0x52C;
inline constexpr uintptr_t kOffContactPtA           = 0x90;
inline constexpr uintptr_t kOffWorldSubSolverCount  = 0x10;
inline constexpr uintptr_t kOffWorldSubSolverArray  = 0x28;

inline constexpr uintptr_t kOffGeomUser             = 0xF0;
inline constexpr uintptr_t kOffUserEntity           = 0x10;
inline constexpr uintptr_t kOffEntityCompArray      = 0x28;
inline constexpr uintptr_t kOffEntityCompCount      = 0x30;
inline constexpr uintptr_t kOffCompVehicle          = 0xC8;
inline constexpr uintptr_t kOffVehicleId            = 0x98;
inline constexpr uintptr_t kOffVehicleIsAI          = 0xA0;

// AIConfigManager pointer chain & AIConfig parameter layout
inline constexpr uintptr_t kOffVehMgrGameServices   = 0x20;
inline constexpr uintptr_t kOffGameServicesModule   = 0x100;
inline constexpr uintptr_t kOffGameModuleVehCtrlSvc = 0x160;
inline constexpr uintptr_t kOffGameModuleAiService  = 0x280;
inline constexpr uintptr_t kOffAiServiceSub28       = 0x28;
inline constexpr uintptr_t kOffAiSub28VehMgr        = 0x40;
inline constexpr uintptr_t kOffVehMgrFlatMapData    = 0x110;
inline constexpr uintptr_t kOffVehMgrFlatMapCount   = 0x120;
inline constexpr uintptr_t kOffVehiclePhysicsPtr    = 0x08;
inline constexpr uintptr_t kOffPhysSteeringClamp    = 0x26D4; // byte: 1 = speed-clamped + slew-limited p8+0x4194 matching Human
inline constexpr uintptr_t kOffPhysIsAi             = 0x4170;
inline constexpr uintptr_t kOffPhysTyreForceMult    = 0x42E0; // uint32 obfuscated float (* 0x6801486Bu; 1.0f = 0x9E800000u)
inline constexpr uint32_t  kEncOneFloat42E0         = 0x9E800000u;
inline constexpr uint32_t  kDecMul42E0              = 0x6801486Bu;

inline constexpr uintptr_t kOffAiServiceSub48       = 0x48;
inline constexpr uintptr_t kOffAiSub48World         = 0x10;
inline constexpr uintptr_t kOffAiWorldConfigMgr     = 0x40;
inline constexpr uintptr_t kOffAiConfigMgrMapHead   = 0x1C8;

inline constexpr uintptr_t kOffMapNodeLeft          = 0x00;
inline constexpr uintptr_t kOffMapNodeRoot          = 0x08;
inline constexpr uintptr_t kOffMapNodeRight         = 0x10;
inline constexpr uintptr_t kOffMapNodeIsNil         = 0x19;
inline constexpr uintptr_t kOffMapNodeConfig        = 0xB8;

inline constexpr uintptr_t kOffAiConfigParams       = 0x18;
inline constexpr uintptr_t kOffAiConfigParamStride  = 0x28;
inline constexpr size_t    kOffAiConfigParamCount   = 0x2ED;
inline constexpr uintptr_t kOffAiConfigNamePtr      = 0x7570;
inline constexpr uintptr_t kOffAiParamType          = 0x08; // 1=float, 2=int, 3=bool
inline constexpr uintptr_t kOffAiParamValue         = 0x18; // float, or single uint8_t low byte for bool
inline constexpr uint32_t  kAiParamTypeFloat        = 1;
inline constexpr uint32_t  kAiParamTypeBool         = 3;

inline constexpr size_t    kAiIdxOffsetPowerMultiplier        = 24;  // tgOffsetPowerMultiplier (float, van 1.4)
inline constexpr size_t    kAiIdxPushChance                   = 31;  // asPushChance (float, van 0.6)
inline constexpr size_t    kAiIdxBargeEnabled                 = 35;  // asBargeEnabled
inline constexpr size_t    kAiIdxCollisionOffsetMergeFactor   = 127; // ovOffsetMergeFactorForCollision (float, van 4.0)
inline constexpr size_t    kAiIdxTakeOutChance                = 223; // tkChance (float)
inline constexpr size_t    kAiIdxBrakeForAlongsidePlayer      = 293; // coBrakeForAlongsidePlayer
inline constexpr size_t    kAiIdxContactReactAggressively     = 310; // contactReactAggressively (bool)
inline constexpr size_t    kAiIdxContactOffsetMergeFactor     = 313; // contactOffsetMergeFactor
inline constexpr size_t    kAiIdxContactWithPlayerMergeFactor = 314; // contactWithPlayerOffsetMergeFactor
inline constexpr size_t    kAiIdxContactReactToPlayerOnly     = 318; // contactReactToPlayerOnly
inline constexpr size_t    kAiIdxPowerModifier                = 364; // powerModifier
inline constexpr size_t    kAiIdxPowerModifierWet             = 365; // powerModifierWet
inline constexpr size_t    kAiIdxEnableLatGripMult            = 366; // enableLateralGripMultiplier
inline constexpr size_t    kAiIdxEnableLongGripMult           = 367; // enableLongitudinalGripMultiplier
inline constexpr size_t    kAiIdxAggressionSystemEnabled      = 408; // aggressionSystemEnabled (bool)
inline constexpr size_t    kAiIdxBargeAttraction              = 468; // hvBargeAttraction (float, van 0.5)
inline constexpr size_t    kAiIdxBargeMergeFactor             = 469; // hvBargeMergeFactor (float, van 5.0)
inline constexpr size_t    kAiIdxAlongsidePlayerMult          = 476; // hvAlongsideMergeFactorPlayerMult
inline constexpr size_t    kAiIdxDynamicAggressionEnabled     = 483; // daAggressionSystemEnabled (bool, default 1)
inline constexpr size_t    kAiIdxSteerAngVelFactor            = 601; // stAngVelFactor (float, van -0.4)
inline constexpr size_t    kAiIdxSteerAngleFactorMin          = 603; // stAngleFactorMin (float, van 1.0)
inline constexpr size_t    kAiIdxSteerAngleFactorMax          = 604; // stAngleFactorMax (float, van 2.7)
inline constexpr size_t    kAiIdxSteerSlideFactor             = 607; // stSlideFactor (float, van 0.5)
inline constexpr size_t    kAiIdxThrottleSlideLiftMin         = 614; // throttleSlideLiftMin (float, van 0.4)
inline constexpr size_t    kAiIdxTcMinLevel                   = 640; // tcMinLevel (float, van 1.0)
inline constexpr size_t    kAiIdxTcMaxLevel                   = 641; // tcMaxLevel (float, van 1.0)
inline constexpr size_t    kAiIdxAssistsAbs                   = 736; // assistsABS (float)
inline constexpr size_t    kAiIdxAssistsAtc                   = 737; // assistsATC (float)
inline constexpr size_t    kAiIdxAssistsEsp                   = 738; // assistsESP (float)
inline constexpr int       kMaxTrackedAiConfigs               = 32;
inline constexpr int       kMaxAiMapWalkNodes                 = 64;

inline constexpr uint32_t  kFourccCarW              = 0x57524143u; // 'CARW'
inline constexpr uint32_t  kFourccCarB              = 0x42524143u; // 'CARB'

inline constexpr size_t    kSolverVTableSlotCount   = 32;
inline constexpr size_t    kSolverSolveSlot         = 7;
inline constexpr size_t    kVcsVTableSlotCount      = 43;
inline constexpr size_t    kVcsUpdateSlot           = 37;
inline constexpr size_t    kAiSvcVTableSlotCount    = 43;
inline constexpr size_t    kAiSvcUpdateSlot         = 39;
inline constexpr int       kMaxIslandContactWalk    = 512;
inline constexpr int       kMaxSolverSampleBatch    = 4;
inline constexpr int       kMaxPostImpactTracks     = 4;

struct ContactSnapshot {
    uintptr_t rbA;
    uintptr_t rbB;
    float     massA;
    float     massB;
    float     invIyyA;
    float     invIyyB;
    float     rA;
    float     rB;
    float     vA[3];
    float     wA[3];
    float     vB[3];
    float     wB[3];
    float     relSpeed;
    float     scales[4];
    float     normal[4];
    float     penetration;
    uint8_t   immovableMode;
    uint8_t   contactFlags;
    uint8_t   roleA; // 0=Unk, 1=Hum, 2=AI
    uint8_t   roleB;
    int8_t    carIdA;
    int8_t    carIdB;
    bool      valid;
};

struct SolverPairSample {
    ContactSnapshot pre;
    float           vAPost[3];
    float           wAPost[3];
    float           vBPost[3];
    float           wBPost[3];
    bool            hasPost;
    bool            neutralized;
};

struct AiConfigVanillaSnapshot {
    uintptr_t ptr;
    char      name[64];
    float     offsetPowerMult;
    float     pushChance;
    float     collisionOffsetMerge;
    float     contactOffsetMerge;
    float     contactPlayerMerge;
    float     bargeAttraction;
    float     bargeMergeFactor;
    float     alongsidePlayerMult;
    float     powerMod;
    float     powerModWet;
    float     steerAngVelFactor;
    float     steerAngleFactorMin;
    float     steerAngleFactorMax;
    float     steerSlideFactor;
    float     throttleSlideLiftMin;
    float     tcMinLevel;
    float     tcMaxLevel;
    float     takeOutChance;
    float     assistsAbs;
    float     assistsAtc;
    float     assistsEsp;
    uint8_t   contactReactAggressively;
    uint8_t   aggressionEnabled;
    uint8_t   dynAggressionEnabled;
    uint8_t   reactPlayerOnly;
    uint8_t   brakeAlongsidePlayer;
    uint8_t   bargeEnabled;
    uint8_t   enableLatGrip;
    uint8_t   enableLongGrip;
    bool      valid;
};

struct PostImpactTrack {
    uintptr_t rbHum;
    uintptr_t rbAi;
    int8_t    aiCarId;
    ULONGLONG hitTickMs;
    float     hitDp;
    float     humVLat0;
    float     humWY0;
    float     aiVLat0;
    float     aiWY0;
    uint8_t   stageMask; // bit0=+30ms, bit1=+100ms, bit2=+250ms
    bool      active;
};

using ContactDispatchFn = void(__fastcall*)(void* contact);
using SolverSolveFn     = int(__fastcall*)(void* solver, void* island, float dt);
using ServiceUpdateFn   = void(__fastcall*)(void* svc, float dt);

uintptr_t g_exeBase = 0;
CollisionAssistanceParams g_vanillaParams{};
CollisionAssistanceParams g_lastApplied{};
bool g_capturedVanilla = false;
bool g_hasApplied = false;

bool  g_capturedVanillaAiGrip = false;
float g_vanillaAiGripOutward = 0.0f;
float g_vanillaAiGripInward = 0.0f;
bool  g_capturedVanillaAiLod2Hz = false;
float g_vanillaAiLod2Hz = 300.0f;
AiConfigVanillaSnapshot g_aiSnapshots[kMaxTrackedAiConfigs]{};

ULONGLONG g_lastPollTickMs = 0;
ULONGLONG g_lastIniCheckTickMs = 0;
ULONGLONG g_lastStatsLogTickMs = 0;
uint64_t g_lastStatsTotal = 0;
uint64_t g_lastStats42E0Clamps = 0;
uint64_t g_lastStatsSteerClamps = 0;
uint32_t g_lastStatsPeakBits = 0x3F800000u;

// Thread-safe mirrors & telemetry counters for physics callbacks
inline constexpr int kMaxAiClampCarIds = 64;
std::atomic<bool>      g_modEnabled{false};
std::atomic<bool>      g_logContacts{false};
std::atomic<bool>      g_forceSymmetricScales{false};
std::atomic<bool>      g_bypassNormalRewrite{false};
std::atomic<bool>      g_equalizeAiSteeringClamp{false};
std::atomic<bool>      g_equalizeAiPower{false};
std::atomic<int>       g_aiReactionDelayMs{0};
std::atomic<ULONGLONG> g_aiReactionSuspendUntilMs{0};
std::atomic<ULONGLONG> g_aiCarClampUntilMs[kMaxAiClampCarIds]{};
std::atomic<ULONGLONG> g_anyAiCarClampUntilMs{0};
bool                   g_aiReactionSuspendActive = false;

std::atomic<uint64_t>  g_solverTotalCarContacts{0};
std::atomic<uint64_t>  g_solverHumAiContacts{0};
std::atomic<uint64_t>  g_solverAnomScaleContacts{0};
std::atomic<uint64_t>  g_solverAnomModeContacts{0};
std::atomic<uint64_t>  g_ai42E0ClampCount{0};
std::atomic<uint64_t>  g_aiSteerClampApplyCount{0};
std::atomic<uint32_t>  g_ai42E0PeakBits{0x3F800000u};

std::atomic<ULONGLONG> g_lastDispatchHumAiLogTickMs{0};
std::atomic<ULONGLONG> g_lastDispatchOtherLogTickMs{0};
std::atomic<ULONGLONG> g_lastSolverAnomLogTickMs{0};
std::atomic<ULONGLONG> g_lastSolverHumAiLogTickMs{0};
std::atomic<ULONGLONG> g_lastSolverOtherLogTickMs{0};

// Hook A: .srdata contact dispatch table ([0x1A7BDD0][0..1])
ContactDispatchFn g_origContactDispatch = nullptr;
bool              g_contactDispatchHooked = false;

// Hook B: Solver heap vtable clone (0x1828580 slot [7])
alignas(16) uintptr_t g_solverVTableStorage[kSolverVTableSlotCount + 1]{};
SolverSolveFn         g_origSolverSolve = nullptr;
bool                  g_solverVTableBuilt = false;

// Hook C: VehicleControlService heap vtable clone (0x151A6D0 slot [37], no -1 COL)
alignas(16) uintptr_t g_vcsVTableStorage[kVcsVTableSlotCount]{};
ServiceUpdateFn       g_origVcsUpdate = nullptr;
bool                  g_vcsVTableBuilt = false;
uintptr_t             g_hookedVcsObj = 0;

// Hook D: AIService heap vtable clone (0x148A668 slot [39], no -1 COL)
alignas(16) uintptr_t g_aiSvcVTableStorage[kAiSvcVTableSlotCount]{};
ServiceUpdateFn       g_origAiSvcUpdate = nullptr;
bool                  g_aiSvcVTableBuilt = false;
uintptr_t             g_hookedAiSvcObj = 0;

// Post-impact Hum#0 vs AI#k lateral/yaw decay tracker
SRWLOCK               g_trackLock = SRWLOCK_INIT;
PostImpactTrack       g_postTracks[kMaxPostImpactTracks]{};
std::atomic<int>      g_activeTrackCount{0};

bool IsCarMaterialFourcc(uint32_t fourcc) {
    return fourcc == kFourccCarW || fourcc == kFourccCarB;
}

bool IsHumAiPair(uint8_t roleA, uint8_t roleB) {
    return (roleA == 1 && roleB == 2) || (roleA == 2 && roleB == 1);
}

void FormatRoleTag(uint8_t role, int8_t carId, char buf[12]) {
    const char* roleName = (role == 1) ? "Hum" : ((role == 2) ? "AI" : "Unk");
    if (role != 0 && carId >= 0) {
        std::snprintf(buf, 12, "%s#%d", roleName, static_cast<int>(carId));
    } else {
        std::snprintf(buf, 12, "%s", roleName);
    }
}

float Vec3Dist(const float a[3], const float b[3]) {
    const float dx = a[0] - b[0];
    const float dy = a[1] - b[1];
    const float dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool SamePairOrderInsensitive(uintptr_t a1, uintptr_t b1, uintptr_t a2, uintptr_t b2) {
    return (a1 == a2 && b1 == b2) || (a1 == b2 && b1 == a2);
}

bool FloatNear(float a, float b) {
    return std::fabs(a - b) <= 1e-5f;
}

bool TryAcquireRateLimitSlot(std::atomic<ULONGLONG>& lastTickMs, ULONGLONG intervalMs) {
    const ULONGLONG now = GetTickCount64();
    ULONGLONG prev = lastTickMs.load(std::memory_order_relaxed);
    while (prev == 0 || (now - prev) >= intervalMs) {
        if (lastTickMs.compare_exchange_weak(prev, now, std::memory_order_relaxed)) {
            return true;
        }
    }
    return false;
}

void AtomicMaxRelaxed(std::atomic<ULONGLONG>& target, ULONGLONG value) {
    ULONGLONG prev = target.load(std::memory_order_relaxed);
    while (prev < value &&
           !target.compare_exchange_weak(prev, value, std::memory_order_relaxed))
    {
    }
}

uintptr_t SafeReadPtr(uintptr_t addr) {
    if (addr < 0x10000) return 0;
    __try {
        return *reinterpret_cast<const uintptr_t*>(addr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool SafeWritePtr(uintptr_t addr, uintptr_t val) {
    if (addr < 0x10000) return false;
    __try {
        *reinterpret_cast<uintptr_t*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadFloat(uintptr_t addr, float* outVal) {
    if (addr < 0x10000 || outVal == nullptr) return false;
    __try {
        *outVal = *reinterpret_cast<const float*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadRbKinematics(
    uintptr_t rbAddr,
    uintptr_t expectedRbVt,
    float* outVLat,
    float* outVFwd,
    float* outWY)
{
    if (rbAddr < 0x10000 || expectedRbVt < 0x10000 || !outVLat || !outVFwd || !outWY) return false;
    __try {
        if (*reinterpret_cast<const uintptr_t*>(rbAddr) != expectedRbVt) return false;
        float right[3]{};
        float fwd[3]{};
        float angVel[3]{};
        float linVel[3]{};
        std::memcpy(right, reinterpret_cast<const void*>(rbAddr + kOffRbRightVec), sizeof(right));
        std::memcpy(fwd, reinterpret_cast<const void*>(rbAddr + kOffRbForwardVec), sizeof(fwd));
        std::memcpy(angVel, reinterpret_cast<const void*>(rbAddr + kOffRbAngVel), sizeof(angVel));
        std::memcpy(linVel, reinterpret_cast<const void*>(rbAddr + kOffRbLinVel), sizeof(linVel));
        *outVLat = linVel[0] * right[0] + linVel[1] * right[1] + linVel[2] * right[2];
        *outVFwd = linVel[0] * fwd[0] + linVel[1] * fwd[1] + linVel[2] * fwd[2];
        *outWY = angVel[1];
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

uintptr_t ResolveGameModuleUnsafe(uintptr_t exeBase) {
    const uintptr_t vehMgr = *reinterpret_cast<const uintptr_t*>(exeBase + kRvaSrVehicleManagerRoot);
    if (vehMgr < 0x10000) return 0;
    const uintptr_t gs = *reinterpret_cast<const uintptr_t*>(vehMgr + kOffVehMgrGameServices);
    if (gs < 0x10000 || *reinterpret_cast<const uintptr_t*>(gs) != exeBase + kRvaGameServicesVTable) return 0;
    const uintptr_t gm = *reinterpret_cast<const uintptr_t*>(gs + kOffGameServicesModule);
    if (gm < 0x10000 || *reinterpret_cast<const uintptr_t*>(gm) != exeBase + kRvaGameModuleVTable) return 0;
    return gm;
}

uintptr_t ResolveAiServiceUnsafe(uintptr_t exeBase) {
    const uintptr_t gm = ResolveGameModuleUnsafe(exeBase);
    if (gm == 0) return 0;
    const uintptr_t aiSvc = *reinterpret_cast<const uintptr_t*>(gm + kOffGameModuleAiService);
    if (aiSvc < 0x10000) return 0;
    const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(aiSvc);
    if (vt != exeBase + kRvaAiServiceVTable &&
        (!g_aiSvcVTableBuilt || vt != reinterpret_cast<uintptr_t>(g_aiSvcVTableStorage)))
    {
        return 0;
    }
    return aiSvc;
}

uintptr_t ResolveVehCtrlServiceUnsafe(uintptr_t exeBase) {
    const uintptr_t gm = ResolveGameModuleUnsafe(exeBase);
    if (gm == 0) return 0;
    const uintptr_t vcs = *reinterpret_cast<const uintptr_t*>(gm + kOffGameModuleVehCtrlSvc);
    if (vcs < 0x10000) return 0;
    const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(vcs);
    if (vt != exeBase + kRvaVehicleControlSvcVTable &&
        (!g_vcsVTableBuilt || vt != reinterpret_cast<uintptr_t>(g_vcsVTableStorage)))
    {
        return 0;
    }
    return vcs;
}

uintptr_t SafeResolveAiService(uintptr_t exeBase) {
    if (exeBase < 0x10000) return 0;
    __try {
        return ResolveAiServiceUnsafe(exeBase);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

uintptr_t SafeResolveVehCtrlService(uintptr_t exeBase) {
    if (exeBase < 0x10000) return 0;
    __try {
        return ResolveVehCtrlServiceUnsafe(exeBase);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

using AiPhysVisitorFn = void (*)(uintptr_t phys, uint32_t carId, void* ctx);

void VisitLiveAiPhysicsUnsafe(uintptr_t exeBase, AiPhysVisitorFn visitor, void* ctx) {
    const uintptr_t aiSvc = ResolveAiServiceUnsafe(exeBase);
    if (aiSvc == 0) return;
    const uintptr_t sub28 = *reinterpret_cast<const uintptr_t*>(aiSvc + kOffAiServiceSub28);
    if (sub28 < 0x10000) return;
    const uintptr_t vm = *reinterpret_cast<const uintptr_t*>(sub28 + kOffAiSub28VehMgr);
    if (vm < 0x10000) return;
    const uintptr_t arr = *reinterpret_cast<const uintptr_t*>(vm + kOffVehMgrFlatMapData);
    const uint64_t rawCnt = *reinterpret_cast<const uint64_t*>(vm + kOffVehMgrFlatMapCount);
    if (arr < 0x10000 || rawCnt == 0) return;

    const uint64_t cnt = rawCnt > 64 ? 64 : rawCnt;
    const uintptr_t gridVehCompVt = exeBase + kRvaGridVehicleComponentVTable;
    for (uint64_t i = 0; i < cnt; ++i) {
        const uintptr_t comp = *reinterpret_cast<const uintptr_t*>(arr + i * 16 + 8);
        if (comp < 0x10000 || *reinterpret_cast<const uintptr_t*>(comp) != gridVehCompVt) continue;
        const uintptr_t gv = *reinterpret_cast<const uintptr_t*>(comp + kOffCompVehicle);
        if (gv < 0x10000 || *reinterpret_cast<const uint8_t*>(gv + kOffVehicleIsAI) != 1) continue;
        const uintptr_t phys = *reinterpret_cast<const uintptr_t*>(gv + kOffVehiclePhysicsPtr);
        if (phys < 0x10000 || *reinterpret_cast<const uint32_t*>(phys + kOffPhysIsAi) != 1) continue;
        const uint32_t carId = *reinterpret_cast<const uint32_t*>(gv + kOffVehicleId);
        visitor(phys, carId, ctx);
    }
}

struct ScopedSteerClampVisitCtx {
    ULONGLONG nowMs;
    int       applied;
};

void VisitApplyScopedSteerClampUnsafe(uintptr_t phys, uint32_t carId, void* rawCtx) {
    if (carId >= static_cast<uint32_t>(kMaxAiClampCarIds)) return;
    auto* ctx = static_cast<ScopedSteerClampVisitCtx*>(rawCtx);
    const ULONGLONG untilMs = g_aiCarClampUntilMs[carId].load(std::memory_order_relaxed);
    if (untilMs != 0 && ctx->nowMs < untilMs) {
        *reinterpret_cast<uint8_t*>(phys + kOffPhysSteeringClamp) = 1;
        ++ctx->applied;
    }
}

int SafeApplyScopedAiSteeringClamp(uintptr_t exeBase, ULONGLONG nowMs) {
    if (exeBase < 0x10000) return 0;
    ScopedSteerClampVisitCtx ctx{nowMs, 0};
    __try {
        VisitLiveAiPhysicsUnsafe(exeBase, &VisitApplyScopedSteerClampUnsafe, &ctx);
        return ctx.applied;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

struct TyreForceMultVisitCtx {
    bool     doClamp;
    float    peakMult;
    uint32_t clampedCount;
};

void VisitInspectAndClampTyreForceMultUnsafe(uintptr_t phys, uint32_t /*carId*/, void* rawCtx) {
    auto* ctx = static_cast<TyreForceMultVisitCtx*>(rawCtx);
    uint32_t* encPtr = reinterpret_cast<uint32_t*>(phys + kOffPhysTyreForceMult);
    const uint32_t enc = *encPtr;
    const uint32_t bits = enc * kDecMul42E0;
    float mult = 1.0f;
    std::memcpy(&mult, &bits, sizeof(float));
    if (mult > ctx->peakMult && mult < 10.0f) {
        ctx->peakMult = mult;
    }
    if (ctx->doClamp && enc != kEncOneFloat42E0) {
        *encPtr = kEncOneFloat42E0;
        ++ctx->clampedCount;
    }
}

void SafeInspectAndClampAiTyreForceMult(
    uintptr_t exeBase,
    bool doClamp,
    float* outPeakMult,
    uint32_t* outClampedCount)
{
    if (outPeakMult) *outPeakMult = 1.0f;
    if (outClampedCount) *outClampedCount = 0;
    if (exeBase < 0x10000) return;

    TyreForceMultVisitCtx ctx{doClamp, 1.0f, 0};
    __try {
        VisitLiveAiPhysicsUnsafe(exeBase, &VisitInspectAndClampTyreForceMultUnsafe, &ctx);
        if (outPeakMult) *outPeakMult = ctx.peakMult;
        if (outClampedCount) *outClampedCount = ctx.clampedCount;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Ignore transient pointer invalidation across race load/unload
    }
}

bool SafeBuildPlainVTable(
    uintptr_t origVt,
    size_t slotCount,
    size_t hookSlot,
    uintptr_t expectedOrigFn,
    uintptr_t hookedFn,
    uintptr_t* outStorage,
    ServiceUpdateFn* outOrigFn)
{
    if (origVt < 0x10000 || slotCount == 0 || hookSlot >= slotCount ||
        expectedOrigFn < 0x10000 || hookedFn < 0x10000 || !outStorage || !outOrigFn)
    {
        return false;
    }
    __try {
        std::memcpy(outStorage, reinterpret_cast<const void*>(origVt), slotCount * sizeof(uintptr_t));
        if (outStorage[hookSlot] != expectedOrigFn) {
            return false;
        }
        *outOrigFn = reinterpret_cast<ServiceUpdateFn>(outStorage[hookSlot]);
        outStorage[hookSlot] = hookedFn;
        return *outOrigFn != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeSwapServiceVTable(uintptr_t objAddr, uintptr_t expectedVt, uintptr_t newVt) {
    if (objAddr < 0x10000 || expectedVt < 0x10000 || newVt < 0x10000) return false;
    __try {
        const LONG64 prev = InterlockedCompareExchange64(
            reinterpret_cast<volatile LONG64*>(objAddr),
            static_cast<LONG64>(newVt),
            static_cast<LONG64>(expectedVt)
        );
        return static_cast<uintptr_t>(prev) == expectedVt;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int SafeCollectLiveAiConfigs(uintptr_t exeBase, uintptr_t* outConfigs, int maxConfigs) {
    if (exeBase < 0x10000 || outConfigs == nullptr || maxConfigs <= 0) return 0;
    __try {
        const uintptr_t aiSvc = ResolveAiServiceUnsafe(exeBase);
        if (aiSvc == 0) return 0;
        const uintptr_t sub48 = *reinterpret_cast<const uintptr_t*>(aiSvc + kOffAiServiceSub48);
        if (sub48 < 0x10000) return 0;
        const uintptr_t aiWorld = *reinterpret_cast<const uintptr_t*>(sub48 + kOffAiSub48World);
        if (aiWorld < 0x10000) return 0;
        const uintptr_t cfgMgr = *reinterpret_cast<const uintptr_t*>(aiWorld + kOffAiWorldConfigMgr);
        if (cfgMgr < 0x10000) return 0;
        const uintptr_t head = *reinterpret_cast<const uintptr_t*>(cfgMgr + kOffAiConfigMgrMapHead);
        if (head < 0x10000) return 0;
        const uintptr_t root = *reinterpret_cast<const uintptr_t*>(head + kOffMapNodeRoot);
        if (root < 0x10000 || root == head) return 0;

        uintptr_t stack[kMaxAiMapWalkNodes]{};
        uintptr_t visited[kMaxAiMapWalkNodes]{};
        int sp = 0;
        int visitedCount = 0;
        int count = 0;
        stack[sp++] = root;

        while (sp > 0 && count < maxConfigs) {
            const uintptr_t node = stack[--sp];
            if (node < 0x10000 || node == head) continue;

            bool seen = false;
            for (int i = 0; i < visitedCount; ++i) {
                if (visited[i] == node) { seen = true; break; }
            }
            if (seen) continue;
            if (visitedCount >= kMaxAiMapWalkNodes) break;
            visited[visitedCount++] = node;

            if (*reinterpret_cast<const uint8_t*>(node + kOffMapNodeIsNil) != 0) continue;

            const uintptr_t cfg = *reinterpret_cast<const uintptr_t*>(node + kOffMapNodeConfig);
            if (cfg >= 0x10000 && *reinterpret_cast<const uintptr_t*>(cfg) == exeBase + kRvaAiConfigVTable) {
                bool dup = false;
                for (int i = 0; i < count; ++i) {
                    if (outConfigs[i] == cfg) { dup = true; break; }
                }
                if (!dup) {
                    outConfigs[count++] = cfg;
                }
            }

            const uintptr_t right = *reinterpret_cast<const uintptr_t*>(node + kOffMapNodeRight);
            const uintptr_t left = *reinterpret_cast<const uintptr_t*>(node + kOffMapNodeLeft);
            if (right >= 0x10000 && right != head && sp < kMaxAiMapWalkNodes) stack[sp++] = right;
            if (left >= 0x10000 && left != head && sp < kMaxAiMapWalkNodes) stack[sp++] = left;
        }
        return count;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool SafeReadAiConfigName(uintptr_t cfg, char* outName, size_t maxLen) {
    if (cfg < 0x10000 || outName == nullptr || maxLen == 0) return false;
    outName[0] = '\0';
    __try {
        const uintptr_t strPtr = *reinterpret_cast<const uintptr_t*>(cfg + kOffAiConfigNamePtr);
        if (strPtr < 0x10000) return false;
        const char* src = reinterpret_cast<const char*>(strPtr);
        size_t i = 0;
        for (; i + 1 < maxLen; ++i) {
            const char c = src[i];
            if (c == '\0') break;
            outName[i] = c;
        }
        outName[i] = '\0';
        return i > 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outName[0] = '\0';
        return false;
    }
}

bool SafeReadAiFloatParam(uintptr_t exeBase, uintptr_t cfg, size_t idx, float* outVal) {
    if (exeBase < 0x10000 || cfg < 0x10000 || idx >= kOffAiConfigParamCount || outVal == nullptr) return false;
    __try {
        if (*reinterpret_cast<const uintptr_t*>(cfg) != exeBase + kRvaAiConfigVTable) return false;
        const uintptr_t entry = cfg + kOffAiConfigParams + idx * kOffAiConfigParamStride;
        if (*reinterpret_cast<const uintptr_t*>(entry) != exeBase + kRvaAiConfigParamVTable) return false;
        if (*reinterpret_cast<const uint32_t*>(entry + kOffAiParamType) != kAiParamTypeFloat) return false;
        *outVal = *reinterpret_cast<const float*>(entry + kOffAiParamValue);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteAiFloatParam(uintptr_t exeBase, uintptr_t cfg, size_t idx, float val) {
    if (exeBase < 0x10000 || cfg < 0x10000 || idx >= kOffAiConfigParamCount) return false;
    __try {
        if (*reinterpret_cast<const uintptr_t*>(cfg) != exeBase + kRvaAiConfigVTable) return false;
        const uintptr_t entry = cfg + kOffAiConfigParams + idx * kOffAiConfigParamStride;
        if (*reinterpret_cast<const uintptr_t*>(entry) != exeBase + kRvaAiConfigParamVTable) return false;
        if (*reinterpret_cast<const uint32_t*>(entry + kOffAiParamType) != kAiParamTypeFloat) return false;
        *reinterpret_cast<float*>(entry + kOffAiParamValue) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadAiBoolParam(uintptr_t exeBase, uintptr_t cfg, size_t idx, uint8_t* outVal) {
    if (exeBase < 0x10000 || cfg < 0x10000 || idx >= kOffAiConfigParamCount || outVal == nullptr) return false;
    __try {
        if (*reinterpret_cast<const uintptr_t*>(cfg) != exeBase + kRvaAiConfigVTable) return false;
        const uintptr_t entry = cfg + kOffAiConfigParams + idx * kOffAiConfigParamStride;
        if (*reinterpret_cast<const uintptr_t*>(entry) != exeBase + kRvaAiConfigParamVTable) return false;
        if (*reinterpret_cast<const uint32_t*>(entry + kOffAiParamType) != kAiParamTypeBool) return false;
        *outVal = (*reinterpret_cast<const uint8_t*>(entry + kOffAiParamValue) != 0) ? 1 : 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteAiBoolParam(uintptr_t exeBase, uintptr_t cfg, size_t idx, uint8_t val) {
    if (exeBase < 0x10000 || cfg < 0x10000 || idx >= kOffAiConfigParamCount) return false;
    __try {
        if (*reinterpret_cast<const uintptr_t*>(cfg) != exeBase + kRvaAiConfigVTable) return false;
        const uintptr_t entry = cfg + kOffAiConfigParams + idx * kOffAiConfigParamStride;
        if (*reinterpret_cast<const uintptr_t*>(entry) != exeBase + kRvaAiConfigParamVTable) return false;
        if (*reinterpret_cast<const uint32_t*>(entry + kOffAiParamType) != kAiParamTypeBool) return false;
        *reinterpret_cast<uint8_t*>(entry + kOffAiParamValue) = val ? 1 : 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadCollisionParams(uintptr_t addr, CollisionAssistanceParams* outParams) {
    if (addr < 0x10000 || outParams == nullptr) return false;
    __try {
        std::memcpy(outParams, reinterpret_cast<const void*>(addr), sizeof(CollisionAssistanceParams));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteCollisionParams(uintptr_t addr, const CollisionAssistanceParams& inParams) {
    if (addr < 0x10000) return false;
    __try {
        std::memcpy(reinterpret_cast<void*>(addr), &inParams, sizeof(CollisionAssistanceParams));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Unsafe helper intended to run solely inside an SEH __try block
void ResolveCarIdentityUnsafe(uintptr_t geomAddr, uintptr_t gridVehCompVt, uint8_t* outRole, int8_t* outCarId) {
    *outRole = 0;
    *outCarId = -1;
    if (geomAddr < 0x10000 || gridVehCompVt < 0x10000) return;
    const uintptr_t f0 = *reinterpret_cast<const uintptr_t*>(geomAddr + kOffGeomUser);
    if (f0 < 0x10000) return;
    const uintptr_t entity = *reinterpret_cast<const uintptr_t*>(f0 + kOffUserEntity);
    if (entity < 0x10000) return;
    const uintptr_t compArr = *reinterpret_cast<const uintptr_t*>(entity + kOffEntityCompArray);
    const uint64_t compCount = *reinterpret_cast<const uint64_t*>(entity + kOffEntityCompCount);
    if (compArr < 0x10000 || compCount == 0) return;

    const uint64_t maxComp = compCount > 48 ? 48 : compCount;
    for (uint64_t i = 0; i < maxComp; ++i) {
        const uintptr_t comp = *reinterpret_cast<const uintptr_t*>(compArr + i * sizeof(uintptr_t));
        if (comp < 0x10000) continue;
        if (*reinterpret_cast<const uintptr_t*>(comp) == gridVehCompVt) {
            const uintptr_t veh = *reinterpret_cast<const uintptr_t*>(comp + kOffCompVehicle);
            if (veh < 0x10000) return;
            const uint32_t vid = *reinterpret_cast<const uint32_t*>(veh + kOffVehicleId);
            const uint8_t isAI = *reinterpret_cast<const uint8_t*>(veh + kOffVehicleIsAI);
            *outRole = (isAI == 0) ? 1 : ((isAI == 1) ? 2 : 0);
            *outCarId = (vid < 64) ? static_cast<int8_t>(vid) : -1;
            return;
        }
    }
}

// Unsafe helper intended to run solely inside an SEH __try block
void ReadContactSnapshotUnsafe(uintptr_t contactAddr, uintptr_t gridVehCompVt, ContactSnapshot* out) {
    std::memset(out, 0, sizeof(*out));
    out->carIdA = -1;
    out->carIdB = -1;
    if (contactAddr < 0x10000) return;

    const uintptr_t matAPtr = *reinterpret_cast<const uintptr_t*>(contactAddr + kOffContactMatA);
    const uintptr_t matBPtr = *reinterpret_cast<const uintptr_t*>(contactAddr + kOffContactMatB);
    if (matAPtr < 0x10000 || matBPtr < 0x10000) return;

    const uint32_t matA = *reinterpret_cast<const uint32_t*>(matAPtr);
    const uint32_t matB = *reinterpret_cast<const uint32_t*>(matBPtr);
    if (!IsCarMaterialFourcc(matA) || !IsCarMaterialFourcc(matB)) return;

    out->rbA = *reinterpret_cast<const uintptr_t*>(contactAddr + kOffContactRbA);
    out->rbB = *reinterpret_cast<const uintptr_t*>(contactAddr + kOffContactRbB);
    out->penetration = *reinterpret_cast<const float*>(contactAddr + kOffContactPenetration);
    std::memcpy(out->scales, reinterpret_cast<const void*>(contactAddr + kOffContactScales), sizeof(out->scales));
    std::memcpy(out->normal, reinterpret_cast<const void*>(contactAddr + kOffContactNormal), sizeof(out->normal));
    out->immovableMode = *reinterpret_cast<const uint8_t*>(contactAddr + kOffContactImmovableMode);
    out->contactFlags = *reinterpret_cast<const uint8_t*>(contactAddr + kOffContactFlags);

    float ptA[3]{};
    std::memcpy(ptA, reinterpret_cast<const void*>(contactAddr + kOffContactPtA), sizeof(ptA));

    if (out->rbA >= 0x10000) {
        out->massA = *reinterpret_cast<const float*>(out->rbA + kOffRbMass);
        out->invIyyA = *reinterpret_cast<const float*>(out->rbA + kOffRbInvInertiaY);
        float comA[3]{};
        std::memcpy(comA, reinterpret_cast<const void*>(out->rbA + kOffRbComPos), sizeof(comA));
        out->rA = Vec3Dist(ptA, comA);
        std::memcpy(out->vA, reinterpret_cast<const void*>(out->rbA + kOffRbLinVel), sizeof(out->vA));
        std::memcpy(out->wA, reinterpret_cast<const void*>(out->rbA + kOffRbAngVel), sizeof(out->wA));
    }
    if (out->rbB >= 0x10000) {
        out->massB = *reinterpret_cast<const float*>(out->rbB + kOffRbMass);
        out->invIyyB = *reinterpret_cast<const float*>(out->rbB + kOffRbInvInertiaY);
        float comB[3]{};
        std::memcpy(comB, reinterpret_cast<const void*>(out->rbB + kOffRbComPos), sizeof(comB));
        out->rB = Vec3Dist(ptA, comB);
        std::memcpy(out->vB, reinterpret_cast<const void*>(out->rbB + kOffRbLinVel), sizeof(out->vB));
        std::memcpy(out->wB, reinterpret_cast<const void*>(out->rbB + kOffRbAngVel), sizeof(out->wB));
    }
    out->relSpeed = Vec3Dist(out->vA, out->vB);

    const uintptr_t geomA = *reinterpret_cast<const uintptr_t*>(contactAddr + kOffContactGeomA);
    const uintptr_t geomB = *reinterpret_cast<const uintptr_t*>(contactAddr + kOffContactGeomB);
    ResolveCarIdentityUnsafe(geomA, gridVehCompVt, &out->roleA, &out->carIdA);
    ResolveCarIdentityUnsafe(geomB, gridVehCompVt, &out->roleB, &out->carIdB);
    out->valid = true;
}

bool SafeReadContactSnapshot(uintptr_t contactAddr, uintptr_t gridVehCompVt, ContactSnapshot* out) {
    if (contactAddr < 0x10000 || out == nullptr) return false;
    __try {
        ReadContactSnapshotUnsafe(contactAddr, gridVehCompVt, out);
        return out->valid;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        std::memset(out, 0, sizeof(*out));
        return false;
    }
}

bool SafeWriteContactNormal(uintptr_t contactAddr, const float normal[4]) {
    if (contactAddr < 0x10000 || normal == nullptr) return false;
    __try {
        std::memcpy(reinterpret_cast<void*>(contactAddr + kOffContactNormal), normal, 4 * sizeof(float));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void ForceSymmetricContactScalesUnsafe(uintptr_t contactAddr) {
    static constexpr float kUnitScales[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    std::memcpy(reinterpret_cast<void*>(contactAddr + kOffContactScales), kUnitScales, sizeof(kUnitScales));
    *reinterpret_cast<uint8_t*>(contactAddr + kOffContactImmovableMode) = 0;
}

bool SafeBuildSolverVTable(
    uintptr_t origSolverVt,
    uintptr_t expectedSolve,
    uintptr_t* outStorage,
    uintptr_t hookedFn,
    SolverSolveFn* outOrigSolve)
{
    if (origSolverVt < 0x10000 || expectedSolve < 0x10000 ||
        outStorage == nullptr || hookedFn < 0x10000 || outOrigSolve == nullptr)
    {
        return false;
    }
    __try {
        std::memcpy(
            outStorage,
            reinterpret_cast<const void*>(origSolverVt - sizeof(uintptr_t)),
            (kSolverVTableSlotCount + 1) * sizeof(uintptr_t)
        );
        if (outStorage[1 + kSolverSolveSlot] != expectedSolve) {
            return false;
        }
        *outOrigSolve = reinterpret_cast<SolverSolveFn>(outStorage[1 + kSolverSolveSlot]);
        outStorage[1 + kSolverSolveSlot] = hookedFn;
        return *outOrigSolve != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int SafeHookSolversFromContact(uintptr_t contactAddr, uintptr_t origSolverVt, uintptr_t hookedSolverVt) {
    if (contactAddr < 0x10000 || origSolverVt < 0x10000 || hookedSolverVt < 0x10000) return 0;
    __try {
        const uintptr_t rbA = *reinterpret_cast<const uintptr_t*>(contactAddr + kOffContactRbA);
        if (rbA < 0x10000) return 0;
        const uintptr_t worldSub = *reinterpret_cast<const uintptr_t*>(rbA + kOffRbWorldSub);
        if (worldSub < 0x10000) return 0;
        const uint32_t solverCount = *reinterpret_cast<const uint32_t*>(worldSub + kOffWorldSubSolverCount);
        if (solverCount == 0 || solverCount > 16) return 0;
        const uintptr_t solverArr = *reinterpret_cast<const uintptr_t*>(worldSub + kOffWorldSubSolverArray);
        if (solverArr < 0x10000) return 0;

        int hookedCount = 0;
        for (uint32_t i = 0; i < solverCount; ++i) {
            const uintptr_t solver = *reinterpret_cast<const uintptr_t*>(solverArr + i * sizeof(uintptr_t));
            if (solver < 0x10000) continue;
            const LONG64 prev = InterlockedCompareExchange64(
                reinterpret_cast<volatile LONG64*>(solver),
                static_cast<LONG64>(hookedSolverVt),
                static_cast<LONG64>(origSolverVt)
            );
            if (static_cast<uintptr_t>(prev) == origSolverVt) {
                ++hookedCount;
            }
        }
        return hookedCount;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

void SafeScanIslandPreSolve(
    uintptr_t islandAddr,
    uintptr_t gridVehCompVt,
    bool doLog,
    bool doForceSym,
    SolverPairSample* anomBuf,
    int maxAnom,
    int* anomCount,
    SolverPairSample* pairBuf,
    int maxPairs,
    int* pairCount,
    uint32_t* outTotal,
    uint32_t* outHumAi,
    uint32_t* outAnomScale,
    uint32_t* outAnomMode)
{
    *anomCount = 0;
    *pairCount = 0;
    *outTotal = 0;
    *outHumAi = 0;
    *outAnomScale = 0;
    *outAnomMode = 0;
    if (islandAddr < 0x10000) return;

    __try {
        uintptr_t c = *reinterpret_cast<const uintptr_t*>(islandAddr);
        for (int iter = 0; iter < kMaxIslandContactWalk && c >= 0x10000; ++iter) {
            const uint8_t solverFlags = *reinterpret_cast<const uint8_t*>(c + kOffContactSolverFlags);
            const uint8_t isStaticB = *reinterpret_cast<const uint8_t*>(c + kOffContactIsStaticB);
            const uintptr_t rbB = *reinterpret_cast<const uintptr_t*>(c + kOffContactRbB);
            const uintptr_t next = *reinterpret_cast<const uintptr_t*>(c + kOffContactNext);

            if ((solverFlags & 0x01) == 0 && isStaticB == 0 && rbB >= 0x10000 && (solverFlags & 0x02) != 0) {
                ContactSnapshot snap{};
                ReadContactSnapshotUnsafe(c, gridVehCompVt, &snap);
                if (snap.valid) {
                    ++(*outTotal);
                    const bool isHumAi = IsHumAiPair(snap.roleA, snap.roleB);
                    if (isHumAi) {
                        ++(*outHumAi);
                    }

                    const bool anomScale =
                        !FloatNear(snap.scales[0], 1.0f) ||
                        !FloatNear(snap.scales[1], 1.0f) ||
                        !FloatNear(snap.scales[2], 1.0f) ||
                        !FloatNear(snap.scales[3], 1.0f);
                    const bool anomMode = (snap.immovableMode != 0);
                    if (anomScale) ++(*outAnomScale);
                    if (anomMode) ++(*outAnomMode);

                    const bool asymmetricOrScaled = anomScale || anomMode;
                    bool neutralized = false;
                    if (doForceSym && asymmetricOrScaled) {
                        ForceSymmetricContactScalesUnsafe(c);
                        neutralized = true;
                    }

                    if (asymmetricOrScaled && *anomCount < maxAnom) {
                        SolverPairSample& entry = anomBuf[*anomCount];
                        std::memset(&entry, 0, sizeof(entry));
                        entry.pre = snap;
                        entry.neutralized = neutralized;
                        ++(*anomCount);
                    }

                    if (doLog) {
                        bool dup = false;
                        for (int j = 0; j < *pairCount; ++j) {
                            if (SamePairOrderInsensitive(pairBuf[j].pre.rbA, pairBuf[j].pre.rbB, snap.rbA, snap.rbB)) {
                                dup = true;
                                break;
                            }
                        }
                        if (!dup) {
                            int dstIdx = -1;
                            if (*pairCount < maxPairs) {
                                dstIdx = (*pairCount)++;
                            } else if (isHumAi) {
                                for (int j = maxPairs - 1; j >= 0; --j) {
                                    if (!IsHumAiPair(pairBuf[j].pre.roleA, pairBuf[j].pre.roleB)) {
                                        dstIdx = j;
                                        break;
                                    }
                                }
                            }
                            if (dstIdx >= 0) {
                                SolverPairSample& entry = pairBuf[dstIdx];
                                std::memset(&entry, 0, sizeof(entry));
                                entry.pre = snap;
                                entry.neutralized = neutralized;
                            }
                        }
                    }
                }
            }
            c = next;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Ignore transient invalid pointers in live physics memory
    }
}

void SafeReadPostSolveVelocities(SolverPairSample* buf, int count) {
    if (buf == nullptr || count <= 0) return;
    __try {
        for (int i = 0; i < count; ++i) {
            SolverPairSample& s = buf[i];
            if (s.pre.rbA >= 0x10000 && s.pre.rbB >= 0x10000) {
                std::memcpy(s.vAPost, reinterpret_cast<const void*>(s.pre.rbA + kOffRbLinVel), sizeof(s.vAPost));
                std::memcpy(s.wAPost, reinterpret_cast<const void*>(s.pre.rbA + kOffRbAngVel), sizeof(s.wAPost));
                std::memcpy(s.vBPost, reinterpret_cast<const void*>(s.pre.rbB + kOffRbLinVel), sizeof(s.vBPost));
                std::memcpy(s.wBPost, reinterpret_cast<const void*>(s.pre.rbB + kOffRbAngVel), sizeof(s.wBPost));
                s.hasPost = true;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Leave remaining samples with hasPost=false
    }
}

void LogSolverSample(const char* tag, const SolverPairSample& s) {
    char tagA[12]{};
    char tagB[12]{};
    FormatRoleTag(s.pre.roleA, s.pre.carIdA, tagA);
    FormatRoleTag(s.pre.roleB, s.pre.carIdB, tagB);

    float dvA = 0.0f, dvB = 0.0f, dpA = 0.0f, dpB = 0.0f;
    float dwA = 0.0f, dwB = 0.0f, dwYA = 0.0f, dwYB = 0.0f;
    if (s.hasPost) {
        dvA = Vec3Dist(s.vAPost, s.pre.vA);
        dvB = Vec3Dist(s.vBPost, s.pre.vB);
        dpA = s.pre.massA * dvA;
        dpB = s.pre.massB * dvB;
        dwA = Vec3Dist(s.wAPost, s.pre.wA);
        dwB = Vec3Dist(s.wBPost, s.pre.wB);
        dwYA = std::fabs(s.wAPost[1] - s.pre.wA[1]);
        dwYB = std::fabs(s.wBPost[1] - s.pre.wB[1]);
    }

    LogInfo(
        "%s %s-%s m=(%.0f,%.0f) invIyy=(%.5f,%.5f) r=(%.2f,%.2f) vRel=%.1f dv=(%.2f,%.2f) dp=(%.0f,%.0f) dw=(%.2f,%.2f) dwY=(%.2f,%.2f) scales=(%.3f,%.3f,%.3f,%.3f) mode=%u flg=0x%02X pen=%.4f%s",
        tag,
        tagA,
        tagB,
        s.pre.massA,
        s.pre.massB,
        s.pre.invIyyA,
        s.pre.invIyyB,
        s.pre.rA,
        s.pre.rB,
        s.pre.relSpeed,
        dvA, dvB,
        dpA, dpB,
        dwA, dwB,
        dwYA, dwYB,
        s.pre.scales[0], s.pre.scales[1], s.pre.scales[2], s.pre.scales[3],
        static_cast<unsigned>(s.pre.immovableMode),
        static_cast<unsigned>(s.pre.contactFlags),
        s.pre.penetration,
        s.neutralized ? " [NEUTRALIZED]" : ""
    );
}

void RecordPostImpactHit(const SolverPairSample& s, ULONGLONG now) {
    if (!s.hasPost || !IsHumAiPair(s.pre.roleA, s.pre.roleB)) return;
    if (s.pre.rbA < 0x10000 || s.pre.rbB < 0x10000) return;

    const float dvA = Vec3Dist(s.vAPost, s.pre.vA);
    const float dvB = Vec3Dist(s.vBPost, s.pre.vB);
    const float dpA = s.pre.massA * dvA;
    const float dpB = s.pre.massB * dvB;
    const float dpMax = (dpA > dpB) ? dpA : dpB;
    if (dpMax < 150.0f) return;

    const bool humIsA = (s.pre.roleA == 1);
    const uintptr_t rbHum = humIsA ? s.pre.rbA : s.pre.rbB;
    const uintptr_t rbAi = humIsA ? s.pre.rbB : s.pre.rbA;
    const int8_t aiCarId = humIsA ? s.pre.carIdB : s.pre.carIdA;
    const uintptr_t rbVt = g_exeBase + kRvaPhysicsRigidBodyVTable;

    float humVLat = 0.0f, humVFwd = 0.0f, humWY = 0.0f;
    float aiVLat = 0.0f, aiVFwd = 0.0f, aiWY = 0.0f;
    if (!SafeReadRbKinematics(rbHum, rbVt, &humVLat, &humVFwd, &humWY) ||
        !SafeReadRbKinematics(rbAi, rbVt, &aiVLat, &aiVFwd, &aiWY))
    {
        return;
    }

    AcquireSRWLockExclusive(&g_trackLock);
    int dstIdx = -1;
    ULONGLONG oldestTick = ULLONG_MAX;
    int oldestIdx = 0;
    for (int i = 0; i < kMaxPostImpactTracks; ++i) {
        const auto& tr = g_postTracks[i];
        if (tr.active && tr.rbAi == rbAi && (now - tr.hitTickMs) < 300ULL) {
            ReleaseSRWLockExclusive(&g_trackLock);
            return;
        }
        if (!tr.active && dstIdx < 0) {
            dstIdx = i;
        }
        if (tr.active && tr.hitTickMs < oldestTick) {
            oldestTick = tr.hitTickMs;
            oldestIdx = i;
        }
    }
    if (dstIdx < 0) dstIdx = oldestIdx;

    PostImpactTrack& slot = g_postTracks[dstIdx];
    slot.rbHum = rbHum;
    slot.rbAi = rbAi;
    slot.aiCarId = aiCarId;
    slot.hitTickMs = now;
    slot.hitDp = dpMax;
    slot.humVLat0 = humVLat;
    slot.humWY0 = humWY;
    slot.aiVLat0 = aiVLat;
    slot.aiWY0 = aiWY;
    slot.stageMask = 0;
    slot.active = true;

    int activeCount = 0;
    for (int i = 0; i < kMaxPostImpactTracks; ++i) {
        if (g_postTracks[i].active) ++activeCount;
    }
    g_activeTrackCount.store(activeCount, std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&g_trackLock);
}

void PollPostImpactTracks(ULONGLONG now) {
    if (g_activeTrackCount.load(std::memory_order_relaxed) <= 0) return;

    if (!g_modEnabled.load(std::memory_order_relaxed) || !g_logContacts.load(std::memory_order_relaxed)) {
        AcquireSRWLockExclusive(&g_trackLock);
        for (int i = 0; i < kMaxPostImpactTracks; ++i) {
            g_postTracks[i].active = false;
        }
        g_activeTrackCount.store(0, std::memory_order_relaxed);
        ReleaseSRWLockExclusive(&g_trackLock);
        return;
    }

    struct PendingCheck {
        int slotIdx;
        uintptr_t rbHum;
        uintptr_t rbAi;
        int8_t aiCarId;
        ULONGLONG elapsedMs;
        float hitDp;
        float humVLat0, humWY0;
        float aiVLat0, aiWY0;
    };
    PendingCheck checks[kMaxPostImpactTracks]{};
    int checkCount = 0;

    AcquireSRWLockExclusive(&g_trackLock);
    for (int i = 0; i < kMaxPostImpactTracks; ++i) {
        PostImpactTrack& tr = g_postTracks[i];
        if (!tr.active) continue;
        const ULONGLONG elapsed = (now >= tr.hitTickMs) ? (now - tr.hitTickMs) : 0ULL;
        uint8_t wantBit = 0;
        if (elapsed >= 250ULL && (tr.stageMask & 4) == 0) {
            tr.stageMask |= 7;
            wantBit = 4;
            tr.active = false;
        } else if (elapsed >= 100ULL && (tr.stageMask & 2) == 0) {
            tr.stageMask |= 3;
            wantBit = 2;
        } else if (elapsed >= 30ULL && (tr.stageMask & 1) == 0) {
            tr.stageMask |= 1;
            wantBit = 1;
        }
        if (wantBit != 0 && checkCount < kMaxPostImpactTracks) {
            checks[checkCount++] = PendingCheck{
                i, tr.rbHum, tr.rbAi, tr.aiCarId, elapsed, tr.hitDp,
                tr.humVLat0, tr.humWY0, tr.aiVLat0, tr.aiWY0
            };
        }
    }
    int activeCount = 0;
    for (int i = 0; i < kMaxPostImpactTracks; ++i) {
        if (g_postTracks[i].active) ++activeCount;
    }
    g_activeTrackCount.store(activeCount, std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&g_trackLock);

    if (checkCount == 0) return;

    const uintptr_t rbVt = g_exeBase + kRvaPhysicsRigidBodyVTable;
    for (int i = 0; i < checkCount; ++i) {
        const auto& c = checks[i];
        float humVLat = 0.0f, humVFwd = 0.0f, humWY = 0.0f;
        float aiVLat = 0.0f, aiVFwd = 0.0f, aiWY = 0.0f;
        if (!SafeReadRbKinematics(c.rbHum, rbVt, &humVLat, &humVFwd, &humWY) ||
            !SafeReadRbKinematics(c.rbAi, rbVt, &aiVLat, &aiVFwd, &aiWY))
        {
            AcquireSRWLockExclusive(&g_trackLock);
            g_postTracks[c.slotIdx].active = false;
            int rem = 0;
            for (int k = 0; k < kMaxPostImpactTracks; ++k) {
                if (g_postTracks[k].active) ++rem;
            }
            g_activeTrackCount.store(rem, std::memory_order_relaxed);
            ReleaseSRWLockExclusive(&g_trackLock);
            continue;
        }

        LogInfo(
            "[CollisionFix][PostHit +%llums] Hum#0-AI#%d dp=%.0f | Hum: vLat=%.2f->%.2f wY=%.2f->%.2f vFwd=%.1f | AI: vLat=%.2f->%.2f wY=%.2f->%.2f vFwd=%.1f",
            static_cast<unsigned long long>(c.elapsedMs),
            static_cast<int>(c.aiCarId),
            c.hitDp,
            c.humVLat0, humVLat, c.humWY0, humWY, humVFwd,
            c.aiVLat0, aiVLat, c.aiWY0, aiWY, aiVFwd
        );
    }
}

void __fastcall HookedContactDispatch(void* contact) {
    ContactDispatchFn orig = g_origContactDispatch;
    if (!orig) return;

    if (!g_modEnabled.load(std::memory_order_relaxed)) {
        orig(contact);
        return;
    }

    const bool doLog = g_logContacts.load(std::memory_order_relaxed);
    const bool doBypass = g_bypassNormalRewrite.load(std::memory_order_relaxed);
    if (!doLog && !doBypass) {
        orig(contact);
        return;
    }

    const uintptr_t contactAddr = reinterpret_cast<uintptr_t>(contact);
    const uintptr_t gridVehCompVt = g_exeBase + kRvaGridVehicleComponentVTable;
    ContactSnapshot before{};
    SafeReadContactSnapshot(contactAddr, gridVehCompVt, &before);

    orig(contact);

    if (before.valid && (before.contactFlags & 0x08) == 0) {
        if (doBypass) {
            SafeWriteContactNormal(contactAddr, before.normal);
        }
        if (doLog) {
            ContactSnapshot after{};
            if (SafeReadContactSnapshot(contactAddr, gridVehCompVt, &after)) {
                const bool isHumAi = IsHumAiPair(after.roleA, after.roleB);
                std::atomic<ULONGLONG>& limiter = isHumAi
                    ? g_lastDispatchHumAiLogTickMs
                    : g_lastDispatchOtherLogTickMs;
                const ULONGLONG intervalMs = isHumAi ? 150 : 500;
                if (TryAcquireRateLimitSlot(limiter, intervalMs)) {
                    char tagA[12]{};
                    char tagB[12]{};
                    FormatRoleTag(after.roleA, after.carIdA, tagA);
                    FormatRoleTag(after.roleB, after.carIdB, tagB);
                    LogInfo(
                        "[CollisionFix][Dispatch] %s-%s m=(%.0f,%.0f) r=(%.2f,%.2f)->(%.2f,%.2f) vRel=%.1f scales=(%.3f,%.3f,%.3f,%.3f)->(%.3f,%.3f,%.3f,%.3f) mode=%u->%u flg=0x%02X->0x%02X n=(%.2f,%.2f,%.2f)->(%.2f,%.2f,%.2f)%s",
                        tagA,
                        tagB,
                        after.massA,
                        after.massB,
                        before.rA, before.rB,
                        after.rA, after.rB,
                        after.relSpeed,
                        before.scales[0], before.scales[1], before.scales[2], before.scales[3],
                        after.scales[0], after.scales[1], after.scales[2], after.scales[3],
                        static_cast<unsigned>(before.immovableMode),
                        static_cast<unsigned>(after.immovableMode),
                        static_cast<unsigned>(before.contactFlags),
                        static_cast<unsigned>(after.contactFlags),
                        before.normal[0], before.normal[1], before.normal[2],
                        after.normal[0], after.normal[1], after.normal[2],
                        doBypass ? " [NORMAL_BYPASSED]" : ""
                    );
                }
            }
        }
    }
}

int __fastcall HookedSolverSolve(void* solver, void* island, float dt) {
    if (island != nullptr && g_modEnabled.load(std::memory_order_relaxed)) {
        const bool doLog = g_logContacts.load(std::memory_order_relaxed);
        const bool doForceSym = g_forceSymmetricScales.load(std::memory_order_relaxed);
        const bool wantSteerClamp = g_equalizeAiSteeringClamp.load(std::memory_order_relaxed);
        const int reactMs = g_aiReactionDelayMs.load(std::memory_order_relaxed);
        const bool collectPairs = doLog || (reactMs > 0) || wantSteerClamp;
        if (collectPairs || doForceSym) {
            SolverPairSample anomBuf[kMaxSolverSampleBatch]{};
            SolverPairSample pairBuf[kMaxSolverSampleBatch]{};
            int anomCount = 0;
            int pairCount = 0;
            uint32_t total = 0;
            uint32_t humAi = 0;
            uint32_t anomScale = 0;
            uint32_t anomMode = 0;

            SafeScanIslandPreSolve(
                reinterpret_cast<uintptr_t>(island),
                g_exeBase + kRvaGridVehicleComponentVTable,
                collectPairs,
                doForceSym,
                anomBuf,
                kMaxSolverSampleBatch,
                &anomCount,
                pairBuf,
                kMaxSolverSampleBatch,
                &pairCount,
                &total,
                &humAi,
                &anomScale,
                &anomMode
            );

            if (doLog) {
                if (total > 0) g_solverTotalCarContacts.fetch_add(total, std::memory_order_relaxed);
                if (humAi > 0) g_solverHumAiContacts.fetch_add(humAi, std::memory_order_relaxed);
                if (anomScale > 0) g_solverAnomScaleContacts.fetch_add(anomScale, std::memory_order_relaxed);
                if (anomMode > 0) g_solverAnomModeContacts.fetch_add(anomMode, std::memory_order_relaxed);
            }

            const int ret = g_origSolverSolve(solver, island, dt);

            if (doLog && anomCount > 0) {
                SafeReadPostSolveVelocities(anomBuf, anomCount);
                for (int i = 0; i < anomCount; ++i) {
                    if (TryAcquireRateLimitSlot(g_lastSolverAnomLogTickMs, 50)) {
                        LogSolverSample("[CollisionFix][SolverANOM]", anomBuf[i]);
                    }
                }
            }
            if (pairCount > 0) {
                SafeReadPostSolveVelocities(pairBuf, pairCount);
                const ULONGLONG hitNow = GetTickCount64();
                for (int i = 0; i < pairCount; ++i) {
                    const auto& s = pairBuf[i];
                    const bool isHumAi = IsHumAiPair(s.pre.roleA, s.pre.roleB);
                    if (isHumAi && (reactMs > 0 || wantSteerClamp) && s.hasPost) {
                        const float dvA = Vec3Dist(s.vAPost, s.pre.vA);
                        const float dvB = Vec3Dist(s.vBPost, s.pre.vB);
                        const float dpA = s.pre.massA * dvA;
                        const float dpB = s.pre.massB * dvB;
                        const float dpMax = (dpA > dpB) ? dpA : dpB;
                        if (dpMax >= 100.0f) {
                            if (reactMs > 0) {
                                AtomicMaxRelaxed(
                                    g_aiReactionSuspendUntilMs,
                                    hitNow + static_cast<ULONGLONG>(reactMs)
                                );
                            }
                            if (wantSteerClamp) {
                                const int8_t aiCarId = (s.pre.roleA == 1) ? s.pre.carIdB : s.pre.carIdA;
                                if (aiCarId >= 0 && aiCarId < kMaxAiClampCarIds) {
                                    const ULONGLONG clampWindowMs =
                                        (reactMs > 0) ? (static_cast<ULONGLONG>(reactMs) * 2ULL) : 500ULL;
                                    const ULONGLONG clampUntil = hitNow + clampWindowMs;
                                    AtomicMaxRelaxed(g_aiCarClampUntilMs[aiCarId], clampUntil);
                                    AtomicMaxRelaxed(g_anyAiCarClampUntilMs, clampUntil);
                                }
                            }
                        }
                    }
                    if (doLog) {
                        if (isHumAi) {
                            RecordPostImpactHit(s, hitNow);
                        }
                        std::atomic<ULONGLONG>& limiter = isHumAi
                            ? g_lastSolverHumAiLogTickMs
                            : g_lastSolverOtherLogTickMs;
                        const ULONGLONG intervalMs = isHumAi ? 150 : 500;
                        if (TryAcquireRateLimitSlot(limiter, intervalMs)) {
                            LogSolverSample("[CollisionFix][Solver]", s);
                        }
                    }
                }
            }
            return ret;
        }
    }
    return g_origSolverSolve(solver, island, dt);
}

void __fastcall HookedVehicleControlUpdate(void* vcs, float dt) {
    ServiceUpdateFn orig = g_origVcsUpdate;
    if (orig) {
        orig(vcs, dt);
    }
    if (g_modEnabled.load(std::memory_order_relaxed) &&
        g_equalizeAiSteeringClamp.load(std::memory_order_relaxed))
    {
        const ULONGLONG anyUntil = g_anyAiCarClampUntilMs.load(std::memory_order_relaxed);
        if (anyUntil != 0) {
            const ULONGLONG now = GetTickCount64();
            if (now < anyUntil) {
                const int applied = SafeApplyScopedAiSteeringClamp(g_exeBase, now);
                if (applied > 0) {
                    g_aiSteerClampApplyCount.fetch_add(
                        static_cast<uint64_t>(applied), std::memory_order_relaxed);
                }
            }
        }
    }
}

void __fastcall HookedAiServiceUpdate(void* aiSvc, float dt) {
    ServiceUpdateFn orig = g_origAiSvcUpdate;
    if (orig) {
        orig(aiSvc, dt);
    }
    if (g_modEnabled.load(std::memory_order_relaxed)) {
        const bool doClamp = g_equalizeAiPower.load(std::memory_order_relaxed);
        const bool doLog = g_logContacts.load(std::memory_order_relaxed);
        if (doClamp || doLog) {
            float peakMult = 1.0f;
            uint32_t clamped = 0;
            SafeInspectAndClampAiTyreForceMult(g_exeBase, doClamp, &peakMult, &clamped);
            if (clamped > 0) {
                g_ai42E0ClampCount.fetch_add(clamped, std::memory_order_relaxed);
            }
            if (peakMult > 1.0f) {
                uint32_t nextBits = 0;
                std::memcpy(&nextBits, &peakMult, sizeof(float));
                uint32_t prevBits = g_ai42E0PeakBits.load(std::memory_order_relaxed);
                while (true) {
                    float prevMult = 1.0f;
                    std::memcpy(&prevMult, &prevBits, sizeof(float));
                    if (peakMult <= prevMult) break;
                    if (g_ai42E0PeakBits.compare_exchange_weak(
                            prevBits, nextBits, std::memory_order_relaxed))
                    {
                        break;
                    }
                }
            }
        }
    }
}

bool IsInitializedSnapshot(const CollisionAssistanceParams& p) {
    return p.upDirInterp != 0.0f ||
           p.maxInertiaScaleDullAngularEffect != 0.0f ||
           p.comInterpHumanMax != 0.0f ||
           p.maxMassScale != 0.0f;
}

bool ParamsEqual(const CollisionAssistanceParams& a, const CollisionAssistanceParams& b) {
    return a.enableComInterp == b.enableComInterp &&
           a.enableUpDirResolve == b.enableUpDirResolve &&
           a.enableAiVsAi == b.enableAiVsAi &&
           a.vehVsVehFrictionless == b.vehVsVehFrictionless &&
           FloatNear(a.comInterpAIMin, b.comInterpAIMin) &&
           FloatNear(a.comInterpAIMax, b.comInterpAIMax) &&
           FloatNear(a.comInterpHumanMin, b.comInterpHumanMin) &&
           FloatNear(a.comInterpHumanMax, b.comInterpHumanMax) &&
           FloatNear(a.upDirInterp, b.upDirInterp) &&
           FloatNear(a.absTriggerSpeed, b.absTriggerSpeed) &&
           FloatNear(a.relTriggerSpeed, b.relTriggerSpeed) &&
           FloatNear(a.minMassScale, b.minMassScale) &&
           FloatNear(a.maxMassScale, b.maxMassScale) &&
           FloatNear(a.minInertiaScale, b.minInertiaScale) &&
           FloatNear(a.maxInertiaScale, b.maxInertiaScale) &&
           FloatNear(a.minAngle, b.minAngle) &&
           FloatNear(a.maxAngle, b.maxAngle) &&
           FloatNear(a.minDistance, b.minDistance) &&
           FloatNear(a.maxDistance, b.maxDistance) &&
           FloatNear(a.minVelocityToContactDelta, b.minVelocityToContactDelta) &&
           FloatNear(a.wheelToWheelFriction, b.wheelToWheelFriction) &&
           FloatNear(a.wheelToWheelMultiple, b.wheelToWheelMultiple) &&
           FloatNear(a.wheelToWheelMaxImpulse, b.wheelToWheelMaxImpulse) &&
           FloatNear(a.aiBiasingPercentage, b.aiBiasingPercentage) &&
           a.enableDullAngularEffect == b.enableDullAngularEffect &&
           FloatNear(a.maxInertiaScaleDullAngularEffect, b.maxInertiaScaleDullAngularEffect);
}

void FormatAndLogParams(const char* prefix, const CollisionAssistanceParams& p) {
    LogInfo(
        "%s comInterp=%u upDir=%u aiVsAi=%u fricLess=%u dullAng=%u | comAI=%.3f..%.3f comHum=%.3f..%.3f | mass=%.3f..%.3f inert=%.3f..%.3f | aiBias=%.3f dullMax=%.1f | spd=%.1f/%.1f",
        prefix,
        static_cast<unsigned>(p.enableComInterp),
        static_cast<unsigned>(p.enableUpDirResolve),
        static_cast<unsigned>(p.enableAiVsAi),
        static_cast<unsigned>(p.vehVsVehFrictionless),
        static_cast<unsigned>(p.enableDullAngularEffect),
        p.comInterpAIMin,
        p.comInterpAIMax,
        p.comInterpHumanMin,
        p.comInterpHumanMax,
        p.minMassScale,
        p.maxMassScale,
        p.minInertiaScale,
        p.maxInertiaScale,
        p.aiBiasingPercentage,
        p.maxInertiaScaleDullAngularEffect,
        p.absTriggerSpeed,
        p.relTriggerSpeed
    );
}

void ApplyOptionalOverrides(const CollisionFixSettings& cf, CollisionAssistanceParams& out) {
    const auto setBool = [](const std::optional<bool>& opt, uint8_t& dst) {
        if (opt.has_value()) dst = *opt ? 1 : 0;
    };
    const auto setFloat = [](const std::optional<float>& opt, float& dst) {
        if (opt.has_value()) dst = *opt;
    };

    setBool(cf.enableComInterp, out.enableComInterp);
    setBool(cf.enableUpDirResolve, out.enableUpDirResolve);
    setBool(cf.enableAiVsAi, out.enableAiVsAi);
    setBool(cf.vehVsVehFrictionless, out.vehVsVehFrictionless);
    setFloat(cf.comInterpAIMin, out.comInterpAIMin);
    setFloat(cf.comInterpAIMax, out.comInterpAIMax);
    setFloat(cf.comInterpHumanMin, out.comInterpHumanMin);
    setFloat(cf.comInterpHumanMax, out.comInterpHumanMax);
    setFloat(cf.upDirInterp, out.upDirInterp);
    setFloat(cf.absTriggerSpeed, out.absTriggerSpeed);
    setFloat(cf.relTriggerSpeed, out.relTriggerSpeed);
    setFloat(cf.minMassScale, out.minMassScale);
    setFloat(cf.maxMassScale, out.maxMassScale);
    setFloat(cf.minInertiaScale, out.minInertiaScale);
    setFloat(cf.maxInertiaScale, out.maxInertiaScale);
    setFloat(cf.minAngle, out.minAngle);
    setFloat(cf.maxAngle, out.maxAngle);
    setFloat(cf.minDistance, out.minDistance);
    setFloat(cf.maxDistance, out.maxDistance);
    setFloat(cf.minVelocityToContactDelta, out.minVelocityToContactDelta);
    setFloat(cf.wheelToWheelFriction, out.wheelToWheelFriction);
    setFloat(cf.wheelToWheelMultiple, out.wheelToWheelMultiple);
    setFloat(cf.wheelToWheelMaxImpulse, out.wheelToWheelMaxImpulse);
    setFloat(cf.aiBiasingPercentage, out.aiBiasingPercentage);
    setBool(cf.enableDullAngularEffect, out.enableDullAngularEffect);
    setFloat(cf.maxInertiaScaleDullAngularEffect, out.maxInertiaScaleDullAngularEffect);
}

CollisionAssistanceParams BuildDesiredParams(
    const ModSettings& cfg,
    const CollisionAssistanceParams& vanilla,
    const CollisionAssistanceParams& live)
{
    CollisionAssistanceParams desired = vanilla;
    if (cfg.enabled && cfg.collisionFix.preset != COLLISION_FIX_VANILLA) {
        if (cfg.collisionFix.preset == COLLISION_FIX_FAIR) {
            desired.enableComInterp = 1;
            desired.enableUpDirResolve = 1;
            desired.enableAiVsAi = 1;
            desired.vehVsVehFrictionless = 1;
            desired.comInterpAIMin = 0.25f;
            desired.comInterpAIMax = 0.40f;
            desired.comInterpHumanMin = 0.25f;
            desired.comInterpHumanMax = 0.40f;
            desired.minMassScale = 1.0f;
            desired.maxMassScale = 1.0f;
            desired.minInertiaScale = 1.0f;
            desired.maxInertiaScale = 1.0f;
            desired.aiBiasingPercentage = 0.0f;
        } else if (cfg.collisionFix.preset == COLLISION_FIX_RAW_PHYSICS) {
            desired.enableComInterp = 0;
            desired.enableUpDirResolve = 1;
            desired.enableAiVsAi = 0;
            desired.vehVsVehFrictionless = 0;
            desired.comInterpAIMin = 0.0f;
            desired.comInterpAIMax = 0.0f;
            desired.comInterpHumanMin = 0.0f;
            desired.comInterpHumanMax = 0.0f;
            desired.minMassScale = 1.0f;
            desired.maxMassScale = 1.0f;
            desired.minInertiaScale = 1.0f;
            desired.maxInertiaScale = 1.0f;
            desired.aiBiasingPercentage = 0.0f;
            desired.enableDullAngularEffect = 0;
        }
        ApplyOptionalOverrides(cfg.collisionFix, desired);
    }
    std::memcpy(desired.pad55, live.pad55, sizeof(desired.pad55));
    return desired;
}

void SyncRuntimeConfig(const ModSettings& cfg) {
    const auto& cf = cfg.collisionFix;
    g_modEnabled.store(cfg.enabled, std::memory_order_relaxed);
    g_logContacts.store(cf.logContacts, std::memory_order_relaxed);
    g_forceSymmetricScales.store(cf.forceSymmetricScales, std::memory_order_relaxed);
    g_bypassNormalRewrite.store(cf.bypassNormalRewrite, std::memory_order_relaxed);
    g_equalizeAiSteeringClamp.store(
        cfg.enabled &&
        cf.equalizeAiSteeringClamp.value_or(
            cf.preset == COLLISION_FIX_FAIR || cf.preset == COLLISION_FIX_RAW_PHYSICS),
        std::memory_order_relaxed
    );
    g_equalizeAiPower.store(
        cfg.enabled && cf.equalizeAiPower.value_or(cf.preset == COLLISION_FIX_RAW_PHYSICS),
        std::memory_order_relaxed
    );
    const int defaultDelay =
        (cf.preset == COLLISION_FIX_FAIR || cf.preset == COLLISION_FIX_RAW_PHYSICS) ? 250 : 0;
    const int delayMs = cfg.enabled
        ? std::clamp(cf.aiCollisionReactionDelayMs.value_or(defaultDelay), 0, 2000)
        : 0;
    g_aiReactionDelayMs.store(delayMs, std::memory_order_relaxed);
}

void PollApplyAiAntiSlideGrip(const ModSettings& cfg) {
    const uintptr_t outAddr = g_exeBase + kRvaSrAiAntiSlideGripOutward;
    const uintptr_t inAddr = g_exeBase + kRvaSrAiAntiSlideGripInward;
    float liveOut = 0.0f;
    float liveIn = 0.0f;
    if (!SafeReadFloat(outAddr, &liveOut) || !SafeReadFloat(inAddr, &liveIn)) {
        return;
    }

    if (!g_capturedVanillaAiGrip) {
        if (liveOut >= 0.0f && liveOut <= 1.0f &&
            liveIn >= 0.0f && liveIn <= 1.0f &&
            (liveOut > 0.0f || liveIn > 0.0f))
        {
            g_vanillaAiGripOutward = liveOut;
            g_vanillaAiGripInward = liveIn;
            g_capturedVanillaAiGrip = true;
            LogInfo(
                "[CollisionFix][AIGrip] Captured live vanilla anti-slide grip: outward=%.4f inward=%.4f",
                liveOut, liveIn
            );
        } else {
            return;
        }
    }

    const auto& cf = cfg.collisionFix;
    const bool disableAntiSlide = !cfg.enabled
        ? false
        : cf.disableAiAntiSlideGrip.value_or(
              cf.preset == COLLISION_FIX_FAIR || cf.preset == COLLISION_FIX_RAW_PHYSICS);

    float desiredOut = disableAntiSlide ? 0.0f : g_vanillaAiGripOutward;
    float desiredIn = disableAntiSlide ? 0.0f : g_vanillaAiGripInward;
    if (cfg.enabled) {
        if (cf.aiAntiSlideGripOutward.has_value()) {
            desiredOut = std::clamp(*cf.aiAntiSlideGripOutward, 0.0f, 1.0f);
        }
        if (cf.aiAntiSlideGripInward.has_value()) {
            desiredIn = std::clamp(*cf.aiAntiSlideGripInward, 0.0f, 1.0f);
        }
    }

    if (std::fabs(liveOut - desiredOut) > 1e-6f || std::fabs(liveIn - desiredIn) > 1e-6f) {
        const bool okOut = SafeWriteFloat(outAddr, desiredOut);
        const bool okIn = SafeWriteFloat(inAddr, desiredIn);
        if (okOut && okIn && cf.logChanges) {
            LogInfo(
                "[CollisionFix][AIGrip] Applied anti-slide lateral grip: outward=%.4f (vanilla=%.4f) inward=%.4f (vanilla=%.4f)",
                desiredOut, g_vanillaAiGripOutward, desiredIn, g_vanillaAiGripInward
            );
        }
    }
}

bool CaptureAiConfigSnapshot(uintptr_t cfgPtr, AiConfigVanillaSnapshot* outSnap) {
    std::memset(outSnap, 0, sizeof(*outSnap));
    outSnap->ptr = cfgPtr;
    if (!SafeReadAiConfigName(cfgPtr, outSnap->name, sizeof(outSnap->name))) {
        std::snprintf(outSnap->name, sizeof(outSnap->name), "0x%llX", static_cast<unsigned long long>(cfgPtr));
    }
    if (!SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxOffsetPowerMultiplier, &outSnap->offsetPowerMult) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxPushChance, &outSnap->pushChance) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxCollisionOffsetMergeFactor, &outSnap->collisionOffsetMerge) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxTakeOutChance, &outSnap->takeOutChance) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxContactOffsetMergeFactor, &outSnap->contactOffsetMerge) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxContactWithPlayerMergeFactor, &outSnap->contactPlayerMerge) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxBargeAttraction, &outSnap->bargeAttraction) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxBargeMergeFactor, &outSnap->bargeMergeFactor) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxAlongsidePlayerMult, &outSnap->alongsidePlayerMult) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxPowerModifier, &outSnap->powerMod) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxPowerModifierWet, &outSnap->powerModWet) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxSteerAngVelFactor, &outSnap->steerAngVelFactor) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxSteerAngleFactorMin, &outSnap->steerAngleFactorMin) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxSteerAngleFactorMax, &outSnap->steerAngleFactorMax) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxSteerSlideFactor, &outSnap->steerSlideFactor) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxThrottleSlideLiftMin, &outSnap->throttleSlideLiftMin) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxTcMinLevel, &outSnap->tcMinLevel) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxTcMaxLevel, &outSnap->tcMaxLevel) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxAssistsAbs, &outSnap->assistsAbs) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxAssistsAtc, &outSnap->assistsAtc) ||
        !SafeReadAiFloatParam(g_exeBase, cfgPtr, kAiIdxAssistsEsp, &outSnap->assistsEsp) ||
        !SafeReadAiBoolParam(g_exeBase, cfgPtr, kAiIdxBrakeForAlongsidePlayer, &outSnap->brakeAlongsidePlayer) ||
        !SafeReadAiBoolParam(g_exeBase, cfgPtr, kAiIdxContactReactAggressively, &outSnap->contactReactAggressively) ||
        !SafeReadAiBoolParam(g_exeBase, cfgPtr, kAiIdxContactReactToPlayerOnly, &outSnap->reactPlayerOnly) ||
        !SafeReadAiBoolParam(g_exeBase, cfgPtr, kAiIdxBargeEnabled, &outSnap->bargeEnabled) ||
        !SafeReadAiBoolParam(g_exeBase, cfgPtr, kAiIdxEnableLatGripMult, &outSnap->enableLatGrip) ||
        !SafeReadAiBoolParam(g_exeBase, cfgPtr, kAiIdxEnableLongGripMult, &outSnap->enableLongGrip) ||
        !SafeReadAiBoolParam(g_exeBase, cfgPtr, kAiIdxAggressionSystemEnabled, &outSnap->aggressionEnabled) ||
        !SafeReadAiBoolParam(g_exeBase, cfgPtr, kAiIdxDynamicAggressionEnabled, &outSnap->dynAggressionEnabled))
    {
        return false;
    }
    outSnap->valid = true;
    return true;
}

void PollApplyAiConfigEqualizer(const ModSettings& cfg, bool suppressConfigLog = false) {
    uintptr_t liveConfigs[kMaxTrackedAiConfigs]{};
    const int liveCount = SafeCollectLiveAiConfigs(g_exeBase, liveConfigs, kMaxTrackedAiConfigs);

    // Prune stale snapshots so recycled heap addresses between races re-capture fresh vanilla defaults
    for (int i = 0; i < kMaxTrackedAiConfigs; ++i) {
        if (!g_aiSnapshots[i].valid) continue;
        bool stillLive = false;
        for (int j = 0; j < liveCount; ++j) {
            if (liveConfigs[j] == g_aiSnapshots[i].ptr) {
                stillLive = true;
                break;
            }
        }
        if (!stillLive) {
            g_aiSnapshots[i].valid = false;
        }
    }

    if (liveCount == 0) return;

    const auto& cf = cfg.collisionFix;
    const bool eqContact = cfg.enabled &&
        cf.equalizeAiPlayerContact.value_or(
            cf.preset == COLLISION_FIX_FAIR || cf.preset == COLLISION_FIX_RAW_PHYSICS);
    const bool noBarge = cfg.enabled &&
        cf.disableAiBarge.value_or(cf.preset == COLLISION_FIX_RAW_PHYSICS);
    const bool noAggression = cfg.enabled && cf.disableAiAggression.value_or(noBarge);
    const bool noAssists = cfg.enabled &&
        cf.disableAiAssists.value_or(cf.preset == COLLISION_FIX_RAW_PHYSICS);
    const bool noGripMult = cfg.enabled && cf.disableAiGripMultipliers.value_or(false);
    const bool eqPower = cfg.enabled && cf.equalizeAiPower.value_or(cf.preset == COLLISION_FIX_RAW_PHYSICS);

    for (int i = 0; i < liveCount; ++i) {
        const uintptr_t ptr = liveConfigs[i];
        AiConfigVanillaSnapshot* snap = nullptr;
        int freeSlot = -1;
        for (int s = 0; s < kMaxTrackedAiConfigs; ++s) {
            if (g_aiSnapshots[s].valid && g_aiSnapshots[s].ptr == ptr) {
                snap = &g_aiSnapshots[s];
                break;
            }
            if (!g_aiSnapshots[s].valid && freeSlot < 0) {
                freeSlot = s;
            }
        }
        if (snap == nullptr) {
            if (freeSlot < 0) continue;
            if (!CaptureAiConfigSnapshot(ptr, &g_aiSnapshots[freeSlot])) continue;
            snap = &g_aiSnapshots[freeSlot];
        }

        float wantPlayerMerge = eqContact ? snap->contactOffsetMerge : snap->contactPlayerMerge;
        float wantAlongMult = eqContact ? 1.0f : snap->alongsidePlayerMult;
        float wantCollMerge = eqContact ? 1.0f : snap->collisionOffsetMerge;
        float wantOffsetPower = eqContact ? 1.0f : snap->offsetPowerMult;
        float wantSteerAngVel = snap->steerAngVelFactor;
        float wantSteerAngleMin = snap->steerAngleFactorMin;
        float wantSteerAngleMax = snap->steerAngleFactorMax;
        float wantSteerSlide = snap->steerSlideFactor;
        float wantThrottleSlideLiftMin = snap->throttleSlideLiftMin;
        float wantTcMin = noAssists ? 0.0f : snap->tcMinLevel;
        float wantTcMax = noAssists ? 0.0f : snap->tcMaxLevel;
        float wantAbs = noAssists ? 0.0f : snap->assistsAbs;
        float wantAtc = noAssists ? 0.0f : snap->assistsAtc;
        float wantEsp = noAssists ? 0.0f : snap->assistsEsp;
        if (cfg.enabled) {
            if (cf.aiContactPlayerMergeFactor.has_value()) {
                wantPlayerMerge = std::clamp(*cf.aiContactPlayerMergeFactor, 0.0f, 20.0f);
            }
            if (cf.aiAlongsidePlayerMult.has_value()) {
                wantAlongMult = std::clamp(*cf.aiAlongsidePlayerMult, 0.0f, 10.0f);
            }
            if (cf.aiCollisionOffsetMergeFactor.has_value()) {
                wantCollMerge = std::clamp(*cf.aiCollisionOffsetMergeFactor, 0.0f, 20.0f);
            }
            if (cf.aiOffsetPowerMultiplier.has_value()) {
                wantOffsetPower = std::clamp(*cf.aiOffsetPowerMultiplier, 0.5f, 5.0f);
            }
            if (cf.aiSteerAngVelFactor.has_value()) {
                wantSteerAngVel = std::clamp(*cf.aiSteerAngVelFactor, -5.0f, 5.0f);
            }
            if (cf.aiSteerAngleFactorMax.has_value()) {
                wantSteerAngleMax = std::clamp(*cf.aiSteerAngleFactorMax, 0.0f, 10.0f);
            }
            if (cf.aiSteerSlideFactor.has_value()) {
                wantSteerSlide = std::clamp(*cf.aiSteerSlideFactor, 0.0f, 5.0f);
            }
            if (cf.aiTcLevel.has_value()) {
                const float clampedTc = std::clamp(*cf.aiTcLevel, 0.0f, 1.0f);
                wantTcMin = clampedTc;
                wantTcMax = clampedTc;
            }
            if (cf.aiAssistAbs.has_value()) {
                wantAbs = std::clamp(*cf.aiAssistAbs, 0.0f, 1.0f);
            }
            if (cf.aiAssistAtc.has_value()) {
                wantAtc = std::clamp(*cf.aiAssistAtc, 0.0f, 1.0f);
            }
            if (cf.aiAssistEsp.has_value()) {
                wantEsp = std::clamp(*cf.aiAssistEsp, 0.0f, 1.0f);
            }
            if (g_aiReactionSuspendActive) {
                wantSteerAngVel = 0.0f;
                wantSteerAngleMin = 0.0f;
                wantSteerAngleMax = 0.0f;
                wantSteerSlide = 0.0f;
                wantThrottleSlideLiftMin = 1.0f;
                wantTcMin = 0.0f;
                wantTcMax = 0.0f;
            }
        }
        const uint8_t wantReactPlayerOnly = eqContact ? 0 : snap->reactPlayerOnly;
        const uint8_t wantBrakeAlong = eqContact ? 1 : snap->brakeAlongsidePlayer;
        const uint8_t wantBarge = noBarge ? 0 : snap->bargeEnabled;
        const float wantPushChance = noBarge ? 0.0f : snap->pushChance;
        const float wantBargeAttraction = noBarge ? 0.0f : snap->bargeAttraction;
        const float wantBargeMerge = noBarge ? 1.0f : snap->bargeMergeFactor;
        const float wantTakeOutChance = noBarge ? 0.0f : snap->takeOutChance;
        const uint8_t wantReactAggressively = noBarge ? 0 : snap->contactReactAggressively;
        const uint8_t wantAggression = noAggression ? 0 : snap->aggressionEnabled;
        const uint8_t wantDynAggression = noAggression ? 0 : snap->dynAggressionEnabled;
        const uint8_t wantLatGrip = noGripMult ? 0 : snap->enableLatGrip;
        const uint8_t wantLongGrip = noGripMult ? 0 : snap->enableLongGrip;
        const float wantPower = eqPower ? 1.0f : snap->powerMod;
        const float wantPowerWet = eqPower ? 1.0f : snap->powerModWet;

        int changed = 0;
        const auto syncFloat = [&](size_t idx, float want) {
            float cur = 0.0f;
            if (SafeReadAiFloatParam(g_exeBase, ptr, idx, &cur) && !FloatNear(cur, want)) {
                if (SafeWriteAiFloatParam(g_exeBase, ptr, idx, want)) {
                    ++changed;
                }
            }
        };
        const auto syncBool = [&](size_t idx, uint8_t want) {
            uint8_t cur = 0;
            if (SafeReadAiBoolParam(g_exeBase, ptr, idx, &cur) && cur != want) {
                if (SafeWriteAiBoolParam(g_exeBase, ptr, idx, want)) {
                    ++changed;
                }
            }
        };

        syncFloat(kAiIdxContactWithPlayerMergeFactor, wantPlayerMerge);
        syncBool(kAiIdxContactReactToPlayerOnly, wantReactPlayerOnly);
        syncBool(kAiIdxBrakeForAlongsidePlayer, wantBrakeAlong);
        syncFloat(kAiIdxAlongsidePlayerMult, wantAlongMult);
        syncFloat(kAiIdxCollisionOffsetMergeFactor, wantCollMerge);
        syncFloat(kAiIdxOffsetPowerMultiplier, wantOffsetPower);
        syncBool(kAiIdxBargeEnabled, wantBarge);
        syncFloat(kAiIdxPushChance, wantPushChance);
        syncFloat(kAiIdxBargeAttraction, wantBargeAttraction);
        syncFloat(kAiIdxBargeMergeFactor, wantBargeMerge);
        syncFloat(kAiIdxTakeOutChance, wantTakeOutChance);
        syncBool(kAiIdxContactReactAggressively, wantReactAggressively);
        syncBool(kAiIdxAggressionSystemEnabled, wantAggression);
        syncBool(kAiIdxDynamicAggressionEnabled, wantDynAggression);
        syncFloat(kAiIdxSteerAngVelFactor, wantSteerAngVel);
        syncFloat(kAiIdxSteerAngleFactorMin, wantSteerAngleMin);
        syncFloat(kAiIdxSteerAngleFactorMax, wantSteerAngleMax);
        syncFloat(kAiIdxSteerSlideFactor, wantSteerSlide);
        syncFloat(kAiIdxThrottleSlideLiftMin, wantThrottleSlideLiftMin);
        syncFloat(kAiIdxTcMinLevel, wantTcMin);
        syncFloat(kAiIdxTcMaxLevel, wantTcMax);
        syncFloat(kAiIdxAssistsAbs, wantAbs);
        syncFloat(kAiIdxAssistsAtc, wantAtc);
        syncFloat(kAiIdxAssistsEsp, wantEsp);
        syncBool(kAiIdxEnableLatGripMult, wantLatGrip);
        syncBool(kAiIdxEnableLongGripMult, wantLongGrip);
        syncFloat(kAiIdxPowerModifier, wantPower);
        syncFloat(kAiIdxPowerModifierWet, wantPowerWet);

        if (changed > 0 && cf.logChanges && !suppressConfigLog) {
            LogInfo(
                "[CollisionFix][AIConfig] '%s': playerMerge=%.2f(van=%.2f) collMerge=%.2f offPwr=%.2f reactPlayerOnly=%u brakeAlong=%u alongMult=%.2f barge=%u push=%.2f bargeAttr=%.2f bargeMerge=%.2f tk=%.2f(van=%.2f) reactAgg=%u agg=%u/%u(van=%u/%u) esp=%.2f(van=%.2f) atc=%.2f(van=%.2f) abs=%.2f(van=%.2f) tc=%.2f(van=%.2f) stAngVel=%.2f stAngMin=%.2f stAngMax=%.2f stSlide=%.2f latGripEn=%u longGripEn=%u pwr=%.3f",
                snap->name,
                wantPlayerMerge,
                snap->contactPlayerMerge,
                wantCollMerge,
                wantOffsetPower,
                static_cast<unsigned>(wantReactPlayerOnly),
                static_cast<unsigned>(wantBrakeAlong),
                wantAlongMult,
                static_cast<unsigned>(wantBarge),
                wantPushChance,
                wantBargeAttraction,
                wantBargeMerge,
                wantTakeOutChance,
                snap->takeOutChance,
                static_cast<unsigned>(wantReactAggressively),
                static_cast<unsigned>(wantAggression),
                static_cast<unsigned>(wantDynAggression),
                static_cast<unsigned>(snap->aggressionEnabled),
                static_cast<unsigned>(snap->dynAggressionEnabled),
                wantEsp,
                snap->assistsEsp,
                wantAtc,
                snap->assistsAtc,
                wantAbs,
                snap->assistsAbs,
                wantTcMin,
                snap->tcMinLevel,
                wantSteerAngVel,
                wantSteerAngleMin,
                wantSteerAngleMax,
                wantSteerSlide,
                static_cast<unsigned>(wantLatGrip),
                static_cast<unsigned>(wantLongGrip),
                wantPower
            );
        }
    }
}

void PollAiReactionDelay(ULONGLONG now) {
    const int delayMs = g_aiReactionDelayMs.load(std::memory_order_relaxed);
    const ULONGLONG untilMs = g_aiReactionSuspendUntilMs.load(std::memory_order_relaxed);
    const bool wantSuspend = g_modEnabled.load(std::memory_order_relaxed) &&
        delayMs > 0 && untilMs != 0 && now < untilMs;
    if (wantSuspend != g_aiReactionSuspendActive) {
        g_aiReactionSuspendActive = wantSuspend;
        PollApplyAiConfigEqualizer(GetSettings(), /*suppressConfigLog=*/true);
        if (wantSuspend && g_logContacts.load(std::memory_order_relaxed)) {
            LogInfo(
                "[CollisionFix][ReactionDelay] Suspending AI counter-steer/TC for %llu ms",
                static_cast<unsigned long long>(untilMs - now)
            );
        }
    }
}

void PollApplyAiFullPhysicsLod(const ModSettings& cfg) {
    const uintptr_t addr = g_exeBase + kRvaSrAiPhysicsLod2Hz;
    float liveHz = 0.0f;
    if (!SafeReadFloat(addr, &liveHz)) {
        return;
    }

    if (!g_capturedVanillaAiLod2Hz) {
        if (liveHz >= 100.0f && liveHz <= 960.0f) {
            g_vanillaAiLod2Hz = liveHz;
            g_capturedVanillaAiLod2Hz = true;
        } else {
            return;
        }
    }

    const auto& cf = cfg.collisionFix;
    const bool wantFullLod = cfg.enabled &&
        cf.forceAiFullPhysicsLod.value_or(cf.preset == COLLISION_FIX_RAW_PHYSICS);
    const float desiredHz = wantFullLod ? 960.0f : g_vanillaAiLod2Hz;

    if (std::fabs(liveHz - desiredHz) > 0.5f) {
        if (SafeWriteFloat(addr, desiredHz) && cf.logChanges) {
            LogInfo(
                "[CollisionFix][PhysicsLOD] Set AI LOD2 physics rate=%.0f Hz (vanilla=%.0f Hz).",
                desiredHz,
                g_vanillaAiLod2Hz
            );
        }
    }
}

void UpdateCollisionHooks(const ModSettings& cfg) {
    SyncRuntimeConfig(cfg);

    const bool wantContactDispatchHook = cfg.enabled &&
        (cfg.collisionFix.logContacts || cfg.collisionFix.bypassNormalRewrite);
    const bool wantSolverHook = cfg.enabled &&
        (cfg.collisionFix.logContacts ||
         cfg.collisionFix.forceSymmetricScales ||
         g_equalizeAiSteeringClamp.load(std::memory_order_relaxed) ||
         g_aiReactionDelayMs.load(std::memory_order_relaxed) > 0);

    // Hook A: .srdata contact dispatch table ([0x1A7BDD0][0..1]) - only needed for logging or normal-rewrite bypass
    const uintptr_t dispatchTableAddr = g_exeBase + kRvaSrContactDispatchTable;
    const uintptr_t expectedDispatch = g_exeBase + kRvaFnContactDispatch;
    if (wantContactDispatchHook && !g_contactDispatchHooked) {
        const uintptr_t slot0 = SafeReadPtr(dispatchTableAddr);
        const uintptr_t slot1 = SafeReadPtr(dispatchTableAddr + sizeof(uintptr_t));
        if (slot0 == expectedDispatch && slot1 == expectedDispatch) {
            g_origContactDispatch = reinterpret_cast<ContactDispatchFn>(slot0);
            const uintptr_t hookAddr = reinterpret_cast<uintptr_t>(&HookedContactDispatch);
            if (SafeWritePtr(dispatchTableAddr, hookAddr) &&
                SafeWritePtr(dispatchTableAddr + sizeof(uintptr_t), hookAddr)) {
                g_contactDispatchHooked = true;
                LogInfo("[CollisionFix] Hooked .srdata contact dispatch table [0x1A7BDD0][0..1].");
            } else {
                // Restore slot 0 cleanly if slot 1 write failed
                SafeWritePtr(dispatchTableAddr, slot0);
                g_origContactDispatch = nullptr;
            }
        }
    } else if (!wantContactDispatchHook && g_contactDispatchHooked) {
        const uintptr_t origAddr = reinterpret_cast<uintptr_t>(g_origContactDispatch);
        if (origAddr != 0) {
            SafeWritePtr(dispatchTableAddr, origAddr);
            SafeWritePtr(dispatchTableAddr + sizeof(uintptr_t), origAddr);
        }
        g_contactDispatchHooked = false;
        LogInfo("[CollisionFix] Restored .srdata contact dispatch table.");
    }

    // Hook B: Solver::Solve heap vtable clone (0x1828580 slot [7])
    if (wantSolverHook) {
        const uintptr_t origSolverVt = g_exeBase + kRvaPhysicsSolverVTable;
        if (!g_solverVTableBuilt) {
            SolverSolveFn origSolve = nullptr;
            if (SafeBuildSolverVTable(
                    origSolverVt,
                    g_exeBase + kRvaPhysicsSolverSolve,
                    g_solverVTableStorage,
                    reinterpret_cast<uintptr_t>(&HookedSolverSolve),
                    &origSolve)) {
                g_origSolverSolve = origSolve;
                g_solverVTableBuilt = true;
            }
        }
        if (g_solverVTableBuilt) {
            const uintptr_t lastContact = SafeReadPtr(g_exeBase + kRvaSrLastContactPtr);
            if (lastContact >= 0x10000) {
                const int newlyHooked = SafeHookSolversFromContact(
                    lastContact,
                    origSolverVt,
                    reinterpret_cast<uintptr_t>(&g_solverVTableStorage[1])
                );
                if (newlyHooked > 0) {
                    LogInfo("[CollisionFix] Hooked Solver::Solve vtable on %d physics solver worker(s).", newlyHooked);
                }
            }
        }
    }

    // Hook C: VehicleControlService::Update heap vtable clone (0x151A6D0 slot [37], no -1 COL)
    const bool wantVcsHook = g_equalizeAiSteeringClamp.load(std::memory_order_relaxed);
    const uintptr_t origVcsVt = g_exeBase + kRvaVehicleControlSvcVTable;
    const uintptr_t hookedVcsVt = reinterpret_cast<uintptr_t>(g_vcsVTableStorage);
    if (wantVcsHook) {
        if (!g_vcsVTableBuilt) {
            ServiceUpdateFn origUpdate = nullptr;
            if (SafeBuildPlainVTable(
                    origVcsVt,
                    kVcsVTableSlotCount,
                    kVcsUpdateSlot,
                    g_exeBase + kRvaVehicleControlUpdate,
                    reinterpret_cast<uintptr_t>(&HookedVehicleControlUpdate),
                    g_vcsVTableStorage,
                    &origUpdate))
            {
                g_origVcsUpdate = origUpdate;
                g_vcsVTableBuilt = true;
            }
        }
        if (g_vcsVTableBuilt) {
            const uintptr_t vcs = SafeResolveVehCtrlService(g_exeBase);
            if (vcs != 0 && SafeSwapServiceVTable(vcs, origVcsVt, hookedVcsVt)) {
                g_hookedVcsObj = vcs;
                LogInfo("[CollisionFix] Hooked VehicleControlService::Update (slot [37]) for post-impact AI steering-clamp parity.");
            }
        }
    } else if (g_hookedVcsObj != 0) {
        const uintptr_t curVcs = SafeResolveVehCtrlService(g_exeBase);
        if (curVcs == g_hookedVcsObj) {
            SafeSwapServiceVTable(curVcs, hookedVcsVt, origVcsVt);
        }
        g_hookedVcsObj = 0;
        LogInfo("[CollisionFix] Restored VehicleControlService::Update vtable.");
    }

    // Hook D: AIService::Update heap vtable clone (0x148A668 slot [39], no -1 COL)
    const bool wantAiSvcHook = cfg.enabled &&
        (g_equalizeAiPower.load(std::memory_order_relaxed) || cfg.collisionFix.logContacts);
    const uintptr_t origAiVt = g_exeBase + kRvaAiServiceVTable;
    const uintptr_t hookedAiVt = reinterpret_cast<uintptr_t>(g_aiSvcVTableStorage);
    if (wantAiSvcHook) {
        if (!g_aiSvcVTableBuilt) {
            ServiceUpdateFn origUpdate = nullptr;
            if (SafeBuildPlainVTable(
                    origAiVt,
                    kAiSvcVTableSlotCount,
                    kAiSvcUpdateSlot,
                    g_exeBase + kRvaAiServiceUpdate,
                    reinterpret_cast<uintptr_t>(&HookedAiServiceUpdate),
                    g_aiSvcVTableStorage,
                    &origUpdate))
            {
                g_origAiSvcUpdate = origUpdate;
                g_aiSvcVTableBuilt = true;
            }
        }
        if (g_aiSvcVTableBuilt) {
            const uintptr_t aiSvc = SafeResolveAiService(g_exeBase);
            if (aiSvc != 0 && SafeSwapServiceVTable(aiSvc, origAiVt, hookedAiVt)) {
                g_hookedAiSvcObj = aiSvc;
                LogInfo("[CollisionFix] Hooked AIService::Update (slot [39]) for per-frame AI tyre-force/catchup parity.");
            }
        }
    } else if (g_hookedAiSvcObj != 0) {
        const uintptr_t curAi = SafeResolveAiService(g_exeBase);
        if (curAi == g_hookedAiSvcObj) {
            SafeSwapServiceVTable(curAi, hookedAiVt, origAiVt);
        }
        g_hookedAiSvcObj = 0;
        LogInfo("[CollisionFix] Restored AIService::Update vtable.");
    }
}

} // namespace

void InitVehicleCollisionFix(uintptr_t exeBase) {
    g_exeBase = exeBase;
    g_capturedVanilla = false;
    g_hasApplied = false;
    g_capturedVanillaAiGrip = false;
    g_vanillaAiGripOutward = 0.0f;
    g_vanillaAiGripInward = 0.0f;
    g_capturedVanillaAiLod2Hz = false;
    g_vanillaAiLod2Hz = 300.0f;
    std::memset(g_aiSnapshots, 0, sizeof(g_aiSnapshots));
    g_lastPollTickMs = 0;
    g_lastIniCheckTickMs = 0;
    g_lastStatsLogTickMs = 0;
    g_lastStatsTotal = 0;
    g_lastStats42E0Clamps = 0;
    g_lastStatsSteerClamps = 0;
    g_lastStatsPeakBits = 0x3F800000u;
    g_origContactDispatch = nullptr;
    g_contactDispatchHooked = false;
    g_origSolverSolve = nullptr;
    g_solverVTableBuilt = false;
    g_origVcsUpdate = nullptr;
    g_vcsVTableBuilt = false;
    g_hookedVcsObj = 0;
    g_origAiSvcUpdate = nullptr;
    g_aiSvcVTableBuilt = false;
    g_hookedAiSvcObj = 0;
    g_aiReactionDelayMs.store(0, std::memory_order_relaxed);
    g_aiReactionSuspendUntilMs.store(0, std::memory_order_relaxed);
    g_anyAiCarClampUntilMs.store(0, std::memory_order_relaxed);
    for (int i = 0; i < kMaxAiClampCarIds; ++i) {
        g_aiCarClampUntilMs[i].store(0, std::memory_order_relaxed);
    }
    g_aiReactionSuspendActive = false;
    AcquireSRWLockExclusive(&g_trackLock);
    std::memset(g_postTracks, 0, sizeof(g_postTracks));
    g_activeTrackCount.store(0, std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&g_trackLock);
    g_solverTotalCarContacts.store(0, std::memory_order_relaxed);
    g_solverHumAiContacts.store(0, std::memory_order_relaxed);
    g_solverAnomScaleContacts.store(0, std::memory_order_relaxed);
    g_solverAnomModeContacts.store(0, std::memory_order_relaxed);
    g_ai42E0ClampCount.store(0, std::memory_order_relaxed);
    g_aiSteerClampApplyCount.store(0, std::memory_order_relaxed);
    g_ai42E0PeakBits.store(0x3F800000u, std::memory_order_relaxed);
    g_lastDispatchHumAiLogTickMs.store(0, std::memory_order_relaxed);
    g_lastDispatchOtherLogTickMs.store(0, std::memory_order_relaxed);
    g_lastSolverAnomLogTickMs.store(0, std::memory_order_relaxed);
    g_lastSolverHumAiLogTickMs.store(0, std::memory_order_relaxed);
    g_lastSolverOtherLogTickMs.store(0, std::memory_order_relaxed);

    if (g_exeBase == 0) return;

    SyncRuntimeConfig(GetSettings());

    float outGrip = 0.0f;
    float inGrip = 0.0f;
    if (SafeReadFloat(g_exeBase + kRvaSrAiAntiSlideGripOutward, &outGrip) &&
        SafeReadFloat(g_exeBase + kRvaSrAiAntiSlideGripInward, &inGrip))
    {
        LogInfo("[CollisionFix][AIGrip] Startup .srdata anti-slide grip: outward=%.4f inward=%.4f", outGrip, inGrip);
        if (outGrip >= 0.0f && outGrip <= 1.0f &&
            inGrip >= 0.0f && inGrip <= 1.0f &&
            (outGrip > 0.0f || inGrip > 0.0f))
        {
            g_vanillaAiGripOutward = outGrip;
            g_vanillaAiGripInward = inGrip;
            g_capturedVanillaAiGrip = true;
        }
    } else {
        LogWarn("[CollisionFix][AIGrip] Failed to read .srdata anti-slide grip at startup.");
    }

    float aiLod2Hz = 0.0f;
    if (SafeReadFloat(g_exeBase + kRvaSrAiPhysicsLod2Hz, &aiLod2Hz) &&
        aiLod2Hz >= 100.0f && aiLod2Hz <= 960.0f)
    {
        g_vanillaAiLod2Hz = aiLod2Hz;
        g_capturedVanillaAiLod2Hz = true;
    }

    CollisionAssistanceParams live{};
    if (SafeReadCollisionParams(g_exeBase + kRvaSrCollisionAssistance, &live)) {
        const bool inited = IsInitializedSnapshot(live);
        char prefix[96]{};
        std::snprintf(prefix, sizeof(prefix), "[CollisionFix] Startup .srdata snapshot (init=%d):", inited ? 1 : 0);
        FormatAndLogParams(prefix, live);
        if (inited) {
            g_vanillaParams = live;
            g_capturedVanilla = true;
        }
    } else {
        LogWarn("[CollisionFix] Failed to read .srdata collision_assistance at startup.");
    }
}

void PollApplyVehicleCollisionFix() {
    if (g_exeBase == 0) return;

    const ULONGLONG now = GetTickCount64();
    PollAiReactionDelay(now);
    PollPostImpactTracks(now);
    if (g_lastPollTickMs != 0 && (now - g_lastPollTickMs) < 100) {
        return;
    }
    g_lastPollTickMs = now;

    if (g_lastIniCheckTickMs == 0 || (now - g_lastIniCheckTickMs) >= 500) {
        g_lastIniCheckTickMs = now;
        if (ReloadCollisionFixSettingsFromIni()) {
            const auto& cf = GetSettings().collisionFix;
            const char* presetName =
                kCollisionFixPresetIniNames[static_cast<size_t>(cf.preset) % COLLISION_FIX_PRESET_COUNT];
            const bool aiGrip = cf.disableAiAntiSlideGrip.value_or(
                cf.preset == COLLISION_FIX_FAIR || cf.preset == COLLISION_FIX_RAW_PHYSICS);
            const bool aiContact = cf.equalizeAiPlayerContact.value_or(
                cf.preset == COLLISION_FIX_FAIR || cf.preset == COLLISION_FIX_RAW_PHYSICS);
            const bool noBarge = cf.disableAiBarge.value_or(cf.preset == COLLISION_FIX_RAW_PHYSICS);
            const bool eqPwr = cf.equalizeAiPower.value_or(cf.preset == COLLISION_FIX_RAW_PHYSICS);
            const bool steerClamp = cf.equalizeAiSteeringClamp.value_or(
                cf.preset == COLLISION_FIX_FAIR || cf.preset == COLLISION_FIX_RAW_PHYSICS);
            LogInfo(
                "[CollisionFix] Hot-reloaded [CollisionFix] from INI (preset=%s aiGrip=%d aiContact=%d noBarge=%d eqPwr=%d steerClamp=%d logContacts=%d forceSym=%d bypassNorm=%d)",
                presetName,
                aiGrip ? 1 : 0,
                aiContact ? 1 : 0,
                noBarge ? 1 : 0,
                eqPwr ? 1 : 0,
                steerClamp ? 1 : 0,
                cf.logContacts ? 1 : 0,
                cf.forceSymmetricScales ? 1 : 0,
                cf.bypassNormalRewrite ? 1 : 0
            );
        }
    }

    const ModSettings& cfg = GetSettings();
    UpdateCollisionHooks(cfg);
    PollApplyAiAntiSlideGrip(cfg);
    PollApplyAiFullPhysicsLod(cfg);
    PollApplyAiConfigEqualizer(cfg);

    if (cfg.enabled && cfg.collisionFix.logContacts &&
        (g_lastStatsLogTickMs == 0 || (now - g_lastStatsLogTickMs) >= 5000)) {
        g_lastStatsLogTickMs = now;
        const uint64_t total = g_solverTotalCarContacts.load(std::memory_order_relaxed);
        const uint64_t clamps = g_ai42E0ClampCount.load(std::memory_order_relaxed);
        const uint64_t steerClamps = g_aiSteerClampApplyCount.load(std::memory_order_relaxed);
        const uint32_t peakBits = g_ai42E0PeakBits.load(std::memory_order_relaxed);
        if (total > g_lastStatsTotal || clamps > g_lastStats42E0Clamps ||
            steerClamps > g_lastStatsSteerClamps || peakBits != g_lastStatsPeakBits)
        {
            g_lastStatsTotal = total;
            g_lastStats42E0Clamps = clamps;
            g_lastStatsSteerClamps = steerClamps;
            g_lastStatsPeakBits = peakBits;
            float peakMult = 1.0f;
            std::memcpy(&peakMult, &peakBits, sizeof(float));
            LogInfo(
                "[CollisionFix][Stats] solverCarContacts=%llu humAi=%llu anomScales=%llu anomMode=%llu ai42E0Peak=%.4f ai42E0Clamps=%llu steerClamps=%llu",
                static_cast<unsigned long long>(total),
                static_cast<unsigned long long>(g_solverHumAiContacts.load(std::memory_order_relaxed)),
                static_cast<unsigned long long>(g_solverAnomScaleContacts.load(std::memory_order_relaxed)),
                static_cast<unsigned long long>(g_solverAnomModeContacts.load(std::memory_order_relaxed)),
                peakMult,
                static_cast<unsigned long long>(clamps),
                static_cast<unsigned long long>(steerClamps)
            );
        }
    }

    CollisionAssistanceParams live{};
    const uintptr_t addr = g_exeBase + kRvaSrCollisionAssistance;
    if (!SafeReadCollisionParams(addr, &live)) {
        return;
    }

    if (!g_capturedVanilla) {
        if (!IsInitializedSnapshot(live)) {
            return;
        }
        g_vanillaParams = live;
        g_capturedVanilla = true;
        FormatAndLogParams("[CollisionFix] Captured live vanilla collision_assistance:", live);
    }

    if (g_hasApplied && !ParamsEqual(live, g_lastApplied)) {
        FormatAndLogParams("[CollisionFix] Detected external overwrite of collision_assistance (likely 0x532420 reload):", live);
    }

    const CollisionAssistanceParams desired = BuildDesiredParams(cfg, g_vanillaParams, live);
    if (!ParamsEqual(live, desired)) {
        if (SafeWriteCollisionParams(addr, desired)) {
            g_lastApplied = desired;
            g_hasApplied = true;
            if (cfg.collisionFix.logChanges) {
                const char* presetName =
                    (cfg.enabled)
                        ? kCollisionFixPresetIniNames[static_cast<size_t>(cfg.collisionFix.preset) % COLLISION_FIX_PRESET_COUNT]
                        : "Vanilla(ModDisabled)";
                char prefix[96]{};
                std::snprintf(prefix, sizeof(prefix), "[CollisionFix] Applied preset=%s:", presetName);
                FormatAndLogParams(prefix, desired);
            }
        }
    }
}

} // namespace glmod
