#include "hud/hud_motion.h"
#include "hud/hud_curve.h"
#include "hud/hud_layout.h"
#include "config/settings.h"
#include "core/game_rvas.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace glmod {
namespace {

// NeCamera offsets (verified in NeCamera::UpdateFrame 0xCD7F25 & 0xCB313E/0xCB31D6)
constexpr uintptr_t kOffActiveCamera       = 0x0E0;
constexpr uintptr_t kOffCamNameStr         = 0x098;
constexpr uintptr_t kOffCamWorldPos        = 0x140; // float4 final world position (x, y, z, w)
constexpr uintptr_t kOffCamWorldQuat       = 0x150; // float4 final world quaternion (qx, qy, qz, qw)

// UIElement offsets (cmui_kernel, verified in 0x8D95B0, 0x8DFB60, 0x8E25A0..0x8E2C17, 0x900280)
constexpr uintptr_t kOffElemParent         = 0x028;
constexpr uintptr_t kOffElemHAlign         = 0x128; // uint8_t: 0=left, 1=centre, 2=right, 3=stretch
constexpr uintptr_t kOffElemVAlign         = 0x129; // uint8_t: 0=top, 1=centre, 2=bottom, 3=stretch
constexpr uintptr_t kOffElemMarginTop      = 0x12C;
constexpr uintptr_t kOffElemMarginBottom   = 0x130;
constexpr uintptr_t kOffElemMarginLeft     = 0x134;
constexpr uintptr_t kOffElemMarginRight    = 0x138;
constexpr uintptr_t kOffElemIgnoreParentTf = 0x158; // uint8_t: anchor to screen root rect + identity parent matrix
constexpr uintptr_t kOffElemScaleX         = 0x170;
constexpr uintptr_t kOffElemScaleY         = 0x174;
constexpr uintptr_t kOffElemPivotX         = 0x180;
constexpr uintptr_t kOffElemPivotY         = 0x184;
constexpr uintptr_t kOffElemRotZ           = 0x198; // float degrees (Z-axis 2D plane rotation)
constexpr uintptr_t kOffElemTransformFlag  = 0x240; // bit 2 (0x04) = matrix dirty
constexpr uintptr_t kOffElemVisible        = 0x268; // uint8_t
constexpr uintptr_t kOffElemMutex          = 0x2A0; // CRITICAL_SECTION* wrapper
constexpr uintptr_t kOffElemLayoutRect     = 0x2D8; // float4 (x, y, w, h) in 1920x1080 space
constexpr uintptr_t kOffElemSelfTfDirty    = 0x306; // uint8_t

// HudScreen primary vtable has 48 slots [0..47] (secondary interface vtable starts at [48])
constexpr size_t kHudVtableSlotCount       = 48;
constexpr size_t kHudVtableSlotDtor        = 1;     // +0x08
constexpr size_t kHudVtableSlotUpdate      = 14;    // +0x70

constexpr size_t kMaxActiveHudScreens      = 4;
constexpr size_t kMaxDetachedChildren      = 4;

constexpr float kGravity                   = 9.81f;

struct CmuiFuncVtable {
    void* invoke;
    void* copy;
    void* move;
    void* destroy;
};

struct HudFactorySpec {
    const char* name;
    uintptr_t srVtableRva;
    uintptr_t srGuardRva;
    uintptr_t origInvokeRva;
};

constexpr std::array<HudFactorySpec, 11> kHudFactories = {{
    {"game_hud_screen_dlc3",             kRvaSrHudDlc3VTable,        kRvaSrHudDlc3Guard,        kRvaOrigHudDlc3Invoke},
    {"game_hud_screen_race",             kRvaSrHudRaceVTable,        kRvaSrHudRaceGuard,        kRvaOrigHudRaceInvoke},
    {"game_hud_screen_time_attack",      kRvaSrHudTimeAttackVTable,  kRvaSrHudTimeAttackGuard,  kRvaOrigHudTimeAttackInvoke},
    {"game_hud_screen_time_trial",       kRvaSrHudTimeTrialVTable,   kRvaSrHudTimeTrialGuard,   kRvaOrigHudTimeTrialInvoke},
    {"game_hud_screen_drift",            kRvaSrHudDriftVTable,       kRvaSrHudDriftGuard,       kRvaOrigHudDriftInvoke},
    {"game_hud_screen_race_alt",         kRvaSrHudRaceAltVTable,     kRvaSrHudRaceAltGuard,     kRvaOrigHudRaceAltInvoke},
    {"game_hud_screen_cross_discipline", kRvaSrHudCrossDiscVTable,   kRvaSrHudCrossDiscGuard,   kRvaOrigHudCrossDiscInvoke},
    {"game_hud_screen_elimination",      kRvaSrHudEliminationVTable, kRvaSrHudEliminationGuard, kRvaOrigHudEliminationInvoke},
    {"game_hud_screen_demolition_derby", kRvaSrHudDemolitionVTable,  kRvaSrHudDemolitionGuard,  kRvaOrigHudDemolitionInvoke},
    {"game_hud_screen_endurance_new",    kRvaSrHudEnduranceVTable,   kRvaSrHudEnduranceGuard,   kRvaOrigHudEnduranceInvoke},
    {"game_hud_screen_test_drive",       kRvaSrHudTestDriveVTable,   kRvaSrHudTestDriveGuard,   kRvaOrigHudTestDriveInvoke},
}};

using FnHudFactoryInvoke   = void**(*)(void** outScreenPtr, void* capture);
using FnScreenUpdate       = void(*)(void* screen, float dt);
using FnScreenDtor         = void*(*)(void* screen, uint32_t flags);
using FnGetRootElement     = void**(*)(void* screen, void** outBuf);
using FnFindChildById      = void*(*)(void* parentElem, const char* id);
using FnMarkTransformDirty = void(*)(void* elem);
using FnElemMutexOp        = void(*)(void* mutexField);

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Spring1D {
    float pos = 0.0f;
    float vel = 0.0f;

    void Reset(float p = 0.0f) {
        pos = p;
        vel = 0.0f;
    }

    void Step(float target, float omega, float zeta, float dt) {
        // Sub-step for unconditional stability and identical feel from 30 to 240+ FPS.
        float remaining = dt;
        while (remaining > 1e-6f) {
            float h = (remaining > 0.0083333f) ? 0.0083333f : remaining;
            float acc = (omega * omega) * (target - pos) - (2.0f * zeta * omega) * vel;
            vel += acc * h;
            pos += vel * h;
            remaining -= h;
        }
    }
};

struct CameraPoseSample {
    uintptr_t camPtr = 0;
    bool isDrivingCam = false;
    Vec3 pos{};
    float qx = 0.0f, qy = 0.0f, qz = 0.0f, qw = 1.0f;
};

struct ElementBaseline {
    float marginTop = 0.0f;
    float marginBottom = 0.0f;
    float marginLeft = 0.0f;
    float marginRight = 0.0f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float pivotX = 0.5f;
    float pivotY = 0.5f;
    float rotZ = 0.0f;
    float rectW = 0.0f;
    float rectH = 0.0f;
    uint8_t hAlign = 0;
    uint8_t vAlign = 0;
};

struct DetachedChild {
    void* elem = nullptr;
    uint8_t origIgnoreParentTf = 0;
};

struct MotionKinematics {
    bool hasPrevPose = false;
    uintptr_t prevCamPtr = 0;
    Vec3 prevPos{};
    float prevQx = 0.0f, prevQy = 0.0f, prevQz = 0.0f, prevQw = 1.0f;
    Vec3 velFiltered{};
    Vec3 prevVelFiltered{};
    Vec3 accFiltered{};
    float speedSmoothed = 0.0f;
    int stationaryFrames = 0;

    Spring1D springDx{};
    Spring1D springDy{};
    Spring1D springZoomSpeed{};
    Spring1D springZoom3D{};
    Spring1D springRotZ{};

    void ResetAll() {
        hasPrevPose = false;
        prevCamPtr = 0;
        velFiltered = {};
        prevVelFiltered = {};
        accFiltered = {};
        speedSmoothed = 0.0f;
        stationaryFrames = 0;
        springDx.Reset(0.0f);
        springDy.Reset(0.0f);
        springZoomSpeed.Reset(1.0f);
        springZoom3D.Reset(1.0f);
        springRotZ.Reset(0.0f);
    }

    void ResetVelocityHistory() {
        hasPrevPose = false;
        velFiltered = {};
        prevVelFiltered = {};
        accFiltered = {};
    }
};

struct ActiveHudInstance {
    void* screen = nullptr;
    void* origVtable = nullptr;
    size_t factoryIdx = 0;

    // Unified HUD container: visibility_control (1920x1080, pivot=(0.5,0.5) at screen center).
    // Updating ONLY translation + uniform scale on this container gives 100% rigid sync with zero distortion.
    void* visCtrl = nullptr;
    void* visCtrlParent = nullptr;
    ElementBaseline base{};

    // Excluded children detached via native [elem + 0x158] = 1 (ignoreParentLayoutAndTransform)
    // so 3D car tags (vehicle_icons_section) and system overlays stay locked to screen/3D cars.
    size_t detachedCount = 0;
    DetachedChild detached[kMaxDetachedChildren]{};

    bool targetCached = false;
    bool baselineRestored = true;
    bool loggedFirstSample = false;

    // Sleep-at-rest cached last-applied state
    bool hasApplied = false;
    float lastDx = 0.0f;
    float lastDy = 0.0f;
    float lastZoom = 1.0f;
    float lastRotZ = 0.0f;

    MotionKinematics kin{};

    void Clear() {
        screen = nullptr;
        origVtable = nullptr;
        factoryIdx = 0;
        visCtrl = nullptr;
        visCtrlParent = nullptr;
        base = {};
        detachedCount = 0;
        for (auto& d : detached) d = {};
        targetCached = false;
        baselineRestored = true;
        loggedFirstSample = false;
        hasApplied = false;
        lastDx = 0.0f;
        lastDy = 0.0f;
        lastZoom = 1.0f;
        lastRotZ = 0.0f;
        kin.ResetAll();
    }
};

uintptr_t g_exeBase = 0;
std::array<std::atomic<float>, HUD_MOTION_COUNT> g_liveMotion = {
    kHudMotionDefault, kHudMotionDefault, kHudMotionDefault, kHudMotionDefault
};
std::atomic<bool> g_liveRotation{kHudMotionRollDefault};

// One cloned 48-slot vtable per HUD factory slot (static DLL storage, zero heap allocs)
void* g_hudOrigVtables[kHudFactories.size()] = {};
void* g_hudVtableClones[kHudFactories.size()][kHudVtableSlotCount] = {};

ActiveHudInstance g_activeHuds[kMaxActiveHudScreens]{};

// ---- Small SEH-only POD leaf helpers (no C++ unwinding objects inside __try) ----

bool SafeReadPtr(uintptr_t addr, uintptr_t* outPtr) {
    if (addr < 0x10000) return false;
    __try {
        *outPtr = *reinterpret_cast<const uintptr_t*>(addr);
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

bool SafeCloneVtable(void* origVtable, void** dst, size_t count) {
    if (!origVtable || !dst || count == 0) return false;
    __try {
        std::memcpy(dst, origVtable, count * sizeof(void*));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeIsElementVisible(void* elem) {
    if (!elem) return false;
    __try {
        return *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(elem) + kOffElemVisible) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadElementBaseline(void* elem, ElementBaseline* out, void** outParent) {
    if (!elem || !out) return false;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        if (outParent) {
            *outParent = *reinterpret_cast<void* const*>(b + kOffElemParent);
        }
        out->hAlign       = *reinterpret_cast<const uint8_t*>(b + kOffElemHAlign);
        out->vAlign       = *reinterpret_cast<const uint8_t*>(b + kOffElemVAlign);
        out->marginTop    = *reinterpret_cast<const float*>(b + kOffElemMarginTop);
        out->marginBottom = *reinterpret_cast<const float*>(b + kOffElemMarginBottom);
        out->marginLeft   = *reinterpret_cast<const float*>(b + kOffElemMarginLeft);
        out->marginRight  = *reinterpret_cast<const float*>(b + kOffElemMarginRight);
        out->scaleX       = *reinterpret_cast<const float*>(b + kOffElemScaleX);
        out->scaleY       = *reinterpret_cast<const float*>(b + kOffElemScaleY);
        out->pivotX       = *reinterpret_cast<const float*>(b + kOffElemPivotX);
        out->pivotY       = *reinterpret_cast<const float*>(b + kOffElemPivotY);
        out->rotZ         = *reinterpret_cast<const float*>(b + kOffElemRotZ);
        out->rectW        = *reinterpret_cast<const float*>(b + kOffElemLayoutRect + 8);
        out->rectH        = *reinterpret_cast<const float*>(b + kOffElemLayoutRect + 12);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeSetIgnoreParentTransform(void* elem, uint8_t value, uint8_t* outPrev) {
    if (!elem) return false;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        if (outPrev) {
            *outPrev = *reinterpret_cast<const uint8_t*>(b + kOffElemIgnoreParentTf);
        }
        *reinterpret_cast<uint8_t*>(b + kOffElemIgnoreParentTf) = value;
        *reinterpret_cast<uint8_t*>(b + kOffElemTransformFlag) |= 0x04u;
        *reinterpret_cast<uint8_t*>(b + kOffElemSelfTfDirty)    = 1u;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Thread-safe pure translation, uniform scale, and 2D Z-rotation write on visibility_control:
// Acquires [elem + 0x2A0] CRITICAL_SECTION (same lock used by 0x8C9D60 Render and 0x8D95B0 Arrange),
// updates ONLY margins (translation), uniform scale around pivot (0.5, 0.5), and rotZ (no rotX/rotY/perspective)
// — then marks ONLY transform-dirty (+0x240 |= 4, +0x306 = 1).
bool SafeWriteContainerTransform(uintptr_t exeBase,
                                 void* elem,
                                 float mTop, float mBot, float mLeft, float mRight,
                                 float scaleX, float scaleY,
                                 float pivotX, float pivotY,
                                 float rotZ) {
    if (!elem || exeBase == 0) return false;
    auto fnLock   = reinterpret_cast<FnElemMutexOp>(exeBase + kRvaElemLockCS);
    auto fnUnlock = reinterpret_cast<FnElemMutexOp>(exeBase + kRvaElemUnlockCS);
    bool locked = false;
    void* mutexField = nullptr;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        uintptr_t csPtr = *reinterpret_cast<const uintptr_t*>(b + kOffElemMutex);
        if (csPtr >= 0x10000) {
            mutexField = reinterpret_cast<void*>(b + kOffElemMutex);
            fnLock(mutexField);
            locked = true;
        }
        *reinterpret_cast<float*>(b + kOffElemMarginTop)    = mTop;
        *reinterpret_cast<float*>(b + kOffElemMarginBottom) = mBot;
        *reinterpret_cast<float*>(b + kOffElemMarginLeft)   = mLeft;
        *reinterpret_cast<float*>(b + kOffElemMarginRight)  = mRight;
        *reinterpret_cast<float*>(b + kOffElemScaleX)       = scaleX;
        *reinterpret_cast<float*>(b + kOffElemScaleY)       = scaleY;
        *reinterpret_cast<float*>(b + kOffElemPivotX)       = pivotX;
        *reinterpret_cast<float*>(b + kOffElemPivotY)       = pivotY;
        *reinterpret_cast<float*>(b + kOffElemRotZ)         = rotZ;
        *reinterpret_cast<uint8_t*>(b + kOffElemTransformFlag) |= 0x04u;
        *reinterpret_cast<uint8_t*>(b + kOffElemSelfTfDirty)    = 1u;
        if (locked) {
            fnUnlock(mutexField);
            locked = false;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (locked && mutexField) {
            fnUnlock(mutexField);
        }
        return false;
    }
}

// Single-SEH camera pose reader: reads active NeCamera final world pos (+0x140) and quat (+0x150).
bool SafeSampleActiveDrivingCamera(uintptr_t exeBase, CameraPoseSample* out) {
    if (exeBase == 0 || !out) return false;
    out->camPtr = 0;
    out->isDrivingCam = false;
    __try {
        uintptr_t globalObj = *reinterpret_cast<const uintptr_t*>(exeBase + kRvaGameplayGlobal);
        if (globalObj < 0x10000) return false;

        uintptr_t activeCam = *reinterpret_cast<const uintptr_t*>(globalObj + kOffActiveCamera);
        if (activeCam < 0x10000) return false;

        uintptr_t vt = *reinterpret_cast<const uintptr_t*>(activeCam);
        if (vt != exeBase + kRvaNeCameraVTable) return false;

        uintptr_t namePtr = *reinterpret_cast<const uintptr_t*>(activeCam + kOffCamNameStr);
        if (namePtr < 0x10000) return false;
        const char* camName = reinterpret_cast<const char*>(namePtr);

        // Only react to player driving cameras ("car_0!general$Cam*", excluding CamRep* / FETrans*)
        const char* marker = std::strstr(camName, "car_0!general$");
        if (!marker) return true;
        const char* suffix = marker + 14; // strlen("car_0!general$")
        if (std::strncmp(suffix, "Cam", 3) != 0) return true;
        if (std::strncmp(suffix, "CamRep", 6) == 0) return true;

        const float* p = reinterpret_cast<const float*>(activeCam + kOffCamWorldPos);
        const float* q = reinterpret_cast<const float*>(activeCam + kOffCamWorldQuat);

        float px = p[0], py = p[1], pz = p[2];
        float qx = q[0], qy = q[1], qz = q[2], qw = q[3];

        if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz)) return true;
        float qNormSq = qx * qx + qy * qy + qz * qz + qw * qw;
        if (!std::isfinite(qNormSq) || qNormSq < 0.25f || qNormSq > 2.0f) return true;

        float invNorm = 1.0f / std::sqrt(qNormSq);
        out->camPtr = activeCam;
        out->isDrivingCam = true;
        out->pos = {px, py, pz};
        out->qx = qx * invNorm;
        out->qy = qy * invNorm;
        out->qz = qz * invNorm;
        out->qw = qw * invNorm;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out->isDrivingCam = false;
        return false;
    }
}

void PropagateDirtyFromElement(void* elem, void* parentElem) {
    if (g_exeBase == 0) return;
    auto fnMarkDirty = reinterpret_cast<FnMarkTransformDirty>(g_exeBase + kRvaMarkTransformDirty);
    // Mark parent (rootElem) dirty so UpdateTransform(rootElem) executes ArrangeChild(visCtrl),
    // propagating the container's translation & uniform scale to every HUD child in one pass.
    if (parentElem) {
        fnMarkDirty(parentElem);
    } else if (elem) {
        fnMarkDirty(elem);
    }
}

// ---- Math helpers ----

inline float ClampF(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline float Smoothstep(float edge0, float edge1, float x) {
    float t = ClampF((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline float LengthSq(const Vec3& a) {
    return a.x * a.x + a.y * a.y + a.z * a.z;
}

void ApplyContainerMotion(ActiveHudInstance& inst, float dx, float dy, float zoom, float rotZ, bool forceWrite) {
    if (!inst.visCtrl) return;

    if (!forceWrite && !SafeIsElementVisible(inst.visCtrl)) {
        return;
    }

    // Sleep-at-rest epsilon gating: avoid redundant cmui_kernel matrix rebuilds
    if (!forceWrite && inst.hasApplied) {
        if (std::fabs(dx - inst.lastDx) < 0.05f &&
            std::fabs(dy - inst.lastDy) < 0.05f &&
            std::fabs(zoom - inst.lastZoom) < 0.0002f &&
            std::fabs(rotZ - inst.lastRotZ) < 0.01f) {
            return;
        }
    }

    // Alignment-invariant margin shift (verified in 0x8D9696..0x8D9873):
    // Keep mL + mR and mT + mB constant so visibility_control stays exact 1920x1080.
    float hFactor = (inst.base.hAlign == 1u) ? 0.5f : 1.0f;
    float vFactor = (inst.base.vAlign == 1u) ? 0.5f : 1.0f;
    float mLeft   = inst.base.marginLeft   + dx * hFactor;
    float mRight  = inst.base.marginRight  - dx * hFactor;
    float mTop    = inst.base.marginTop    + dy * vFactor;
    float mBottom = inst.base.marginBottom - dy * vFactor;

    if (SafeWriteContainerTransform(
            g_exeBase,
            inst.visCtrl,
            mTop, mBottom, mLeft, mRight,
            inst.base.scaleX * zoom, inst.base.scaleY * zoom,
            0.5f, 0.5f,
            inst.base.rotZ + rotZ)) {
        inst.hasApplied = true;
        inst.lastDx = dx;
        inst.lastDy = dy;
        inst.lastZoom = zoom;
        inst.lastRotZ = rotZ;
        inst.baselineRestored = false;
        PropagateDirtyFromElement(inst.visCtrl, inst.visCtrlParent);
    }
}

void RestoreToBaseline(ActiveHudInstance& inst, bool restoreDetachedChildren) {
    if (!inst.targetCached) return;
    if (!inst.baselineRestored && inst.visCtrl) {
        if (SafeWriteContainerTransform(
                g_exeBase,
                inst.visCtrl,
                inst.base.marginTop, inst.base.marginBottom, inst.base.marginLeft, inst.base.marginRight,
                inst.base.scaleX, inst.base.scaleY,
                inst.base.pivotX, inst.base.pivotY,
                inst.base.rotZ)) {
            inst.hasApplied = true;
            inst.lastDx = 0.0f;
            inst.lastDy = 0.0f;
            inst.lastZoom = 1.0f;
            inst.lastRotZ = 0.0f;
            PropagateDirtyFromElement(inst.visCtrl, inst.visCtrlParent);
        }
        inst.baselineRestored = true;
    }

    if (restoreDetachedChildren) {
        for (size_t i = 0; i < inst.detachedCount; ++i) {
            if (inst.detached[i].elem) {
                SafeSetIgnoreParentTransform(inst.detached[i].elem,
                                             inst.detached[i].origIgnoreParentTf,
                                             nullptr);
            }
        }
        if (inst.detachedCount > 0 && inst.visCtrl) {
            PropagateDirtyFromElement(inst.visCtrl, inst.visCtrlParent);
        }
    }
}

bool TryCacheHudTarget(ActiveHudInstance& inst) {
    if (inst.targetCached || !inst.screen || g_exeBase == 0) return inst.targetCached;

    auto fnGetRoot   = reinterpret_cast<FnGetRootElement>(g_exeBase + kRvaGetRootElement);
    auto fnFindChild = reinterpret_cast<FnFindChildById>(g_exeBase + kRvaFindChildById);

    uint64_t rootBuf[8] = {};
    void** rootSlot = fnGetRoot(inst.screen, reinterpret_cast<void**>(rootBuf));
    void* rootElem = rootSlot ? *rootSlot : nullptr;
    if (!rootElem) return false;

    void* visCtrl = fnFindChild(rootElem, "visibility_control");
    if (!visCtrl) return false;

    ElementBaseline base{};
    void* visParent = nullptr;
    if (!SafeReadElementBaseline(visCtrl, &base, &visParent)) return false;
    // Wait until the first cmui_kernel layout pass has computed valid screen rects.
    if (base.rectW < 100.0f || base.rectH < 100.0f) return false;

    if (!std::isfinite(base.scaleX) || base.scaleX <= 0.01f) base.scaleX = 1.0f;
    if (!std::isfinite(base.scaleY) || base.scaleY <= 0.01f) base.scaleY = 1.0f;
    if (!std::isfinite(base.pivotX)) base.pivotX = 0.5f;
    if (!std::isfinite(base.pivotY)) base.pivotY = 0.5f;
    if (!std::isfinite(base.rotZ)) base.rotZ = 0.0f;

    inst.visCtrl = visCtrl;
    inst.visCtrlParent = visParent ? visParent : rootElem;
    inst.base = base;
    inst.detachedCount = 0;

    // Detach 3D world-space car tags & system overlays from visibility_control's transform
    // using cmui_kernel's native ignoreParentLayoutAndTransform flag (+0x158 = 1).
    static constexpr const char* kDetachedIds[] = {
        "vehicle_icons_section",
        "blocked_controls",
        "ftue_prompt",
    };
    void* vehicleTagsPtr = nullptr;
    for (const char* id : kDetachedIds) {
        if (inst.detachedCount >= kMaxDetachedChildren) break;
        void* child = fnFindChild(visCtrl, id);
        if (!child) continue;
        uint8_t prevFlag = 0;
        if (SafeSetIgnoreParentTransform(child, 1u, &prevFlag)) {
            inst.detached[inst.detachedCount++] = {child, prevFlag};
            if (std::strcmp(id, "vehicle_icons_section") == 0) {
                vehicleTagsPtr = child;
            }
        }
    }

    inst.targetCached = true;
    inst.baselineRestored = true;
    LogInfo("[HUD] Attached unified HUD container on %s (visCtrl=%p parent=%p %.0fx%.0f, detached=%zu tags=%p)",
            kHudFactories[inst.factoryIdx].name,
            inst.visCtrl,
            inst.visCtrlParent,
            base.rectW,
            base.rectH,
            inst.detachedCount,
            vehicleTagsPtr);
    return true;
}

void UpdateHudMotionForInstance(ActiveHudInstance& inst, float rawDt) {
    const float s2dH  = g_liveMotion[HUD_MOTION_2D_HORIZONTAL].load(std::memory_order_relaxed) * 0.01f;
    const float s2dV  = g_liveMotion[HUD_MOTION_2D_VERTICAL].load(std::memory_order_relaxed) * 0.01f;
    const float s3d   = g_liveMotion[HUD_MOTION_3D].load(std::memory_order_relaxed) * 0.01f;
    const float sZoom = g_liveMotion[HUD_MOTION_SPEED_ZOOM].load(std::memory_order_relaxed) * 0.01f;
    const bool rotEnabled = g_liveRotation.load(std::memory_order_relaxed);

    const bool anyEnabled = (s2dH > 0.001f || s2dV > 0.001f || s3d > 0.001f || sZoom > 0.001f || rotEnabled);
    if (!anyEnabled) {
        if (inst.targetCached && !inst.baselineRestored) {
            RestoreToBaseline(inst, false);
            inst.kin.ResetAll();
        }
        return;
    }

    if (!TryCacheHudTarget(inst) || !inst.visCtrl) {
        return;
    }

    float dt = rawDt;
    if (!std::isfinite(dt) || dt <= 0.0002f) {
        return;
    }
    if (dt > 0.05f) {
        dt = 0.05f;
    }

    CameraPoseSample cam{};
    SafeSampleActiveDrivingCamera(g_exeBase, &cam);

    MotionKinematics& k = inst.kin;

    float targetDx = 0.0f;
    float targetDy = 0.0f;
    float targetZoomSpeed = 1.0f;
    float targetZoom3D = 1.0f;
    float targetRotZ = 0.0f;

    if (cam.isDrivingCam) {
        if (!inst.loggedFirstSample) {
            inst.loggedFirstSample = true;
            LogInfo("[HUD] Driving camera pose active (cam=0x%llX pos=(%.1f, %.1f, %.1f) q=(%.2f, %.2f, %.2f, %.2f) dt=%.4f)",
                    static_cast<unsigned long long>(cam.camPtr),
                    cam.pos.x, cam.pos.y, cam.pos.z,
                    cam.qx, cam.qy, cam.qz, cam.qw, dt);
        }
        if (!k.hasPrevPose || k.prevCamPtr != cam.camPtr) {
            // First frame or camera switch: seed pose history without generating a spike.
            k.hasPrevPose = true;
            k.prevCamPtr = cam.camPtr;
            k.prevPos = cam.pos;
            k.prevQx = cam.qx;
            k.prevQy = cam.qy;
            k.prevQz = cam.qz;
            k.prevQw = cam.qw;
            k.velFiltered = {};
            k.prevVelFiltered = {};
            k.accFiltered = {};
            k.stationaryFrames = 0;
        } else {
            Vec3 dp{cam.pos.x - k.prevPos.x, cam.pos.y - k.prevPos.y, cam.pos.z - k.prevPos.z};
            float distSq = LengthSq(dp);
            float invDt = 1.0f / dt;
            Vec3 rawVel{dp.x * invDt, dp.y * invDt, dp.z * invDt};
            float rawSpeed = std::sqrt(distSq) * invDt;

            // Relative quaternion delta: dq = q_prev^-1 * q_cur
            float dotQ = k.prevQx * cam.qx + k.prevQy * cam.qy + k.prevQz * cam.qz + k.prevQw * cam.qw;
            float signQ = (dotQ < 0.0f) ? -1.0f : 1.0f;
            float cx = cam.qx * signQ, cy = cam.qy * signQ, cz = cam.qz * signQ, cw = cam.qw * signQ;
            float dqx =  k.prevQw * cx - k.prevQx * cw - k.prevQy * cz + k.prevQz * cy;
            float dqy =  k.prevQw * cy + k.prevQx * cz - k.prevQy * cw - k.prevQz * cx;
            float dqz =  k.prevQw * cz - k.prevQx * cy + k.prevQy * cx - k.prevQz * cw;
            float angMagSq = dqx * dqx + dqy * dqy + dqz * dqz;

            // Update previous pose for next frame
            k.prevPos = cam.pos;
            k.prevQx = cam.qx;
            k.prevQy = cam.qy;
            k.prevQz = cam.qz;
            k.prevQw = cam.qw;

            // Guard against teleports, flashbacks, resets, or huge single-frame jumps (> 160 m/s = 576 km/h)
            if (rawSpeed > 160.0f) {
                k.ResetVelocityHistory();
                k.speedSmoothed *= 0.85f;
            } else {
                // Pause / frozen-sim detection: exact zero pose delta for multiple frames
                if (distSq < 1e-10f && angMagSq < 1e-10f) {
                    ++k.stationaryFrames;
                } else {
                    k.stationaryFrames = 0;
                }

                if (k.stationaryFrames >= 3) {
                    // Paused or completely stopped: let springs smoothly settle toward rest.
                    float decay = std::exp(-dt / 0.12f);
                    k.velFiltered.x *= decay;
                    k.velFiltered.y *= decay;
                    k.velFiltered.z *= decay;
                    k.accFiltered.x *= decay;
                    k.accFiltered.y *= decay;
                    k.accFiltered.z *= decay;
                    k.speedSmoothed *= std::exp(-dt / 0.20f);
                } else {
                    // Low-pass filter velocity & acceleration for clean frame-jitter rejection
                    float alphaV = 1.0f - std::exp(-dt / 0.025f);
                    k.prevVelFiltered = k.velFiltered;
                    k.velFiltered.x += (rawVel.x - k.velFiltered.x) * alphaV;
                    k.velFiltered.y += (rawVel.y - k.velFiltered.y) * alphaV;
                    k.velFiltered.z += (rawVel.z - k.velFiltered.z) * alphaV;

                    Vec3 rawAcc{
                        (k.velFiltered.x - k.prevVelFiltered.x) * invDt,
                        (k.velFiltered.y - k.prevVelFiltered.y) * invDt,
                        (k.velFiltered.z - k.prevVelFiltered.z) * invDt
                    };
                    float alphaA = 1.0f - std::exp(-dt / 0.040f);
                    k.accFiltered.x += (rawAcc.x - k.accFiltered.x) * alphaA;
                    k.accFiltered.y += (rawAcc.y - k.accFiltered.y) * alphaA;
                    k.accFiltered.z += (rawAcc.z - k.accFiltered.z) * alphaA;

                    // EGO row-basis vectors from camera quaternion (verified at 0xDD5EAC..0xDD5FB5):
                    // Row 0 = Right, Row 1 = Up, Row 2 = Forward/Back
                    float qx = cam.qx, qy = cam.qy, qz = cam.qz, qw = cam.qw;
                    Vec3 camRight{
                        1.0f - 2.0f * (qy * qy + qz * qz),
                        2.0f * (qx * qy + qz * qw),
                        2.0f * (qx * qz - qy * qw)
                    };
                    Vec3 camUp{
                        2.0f * (qx * qy - qz * qw),
                        1.0f - 2.0f * (qx * qx + qz * qz),
                        2.0f * (qy * qz + qx * qw)
                    };
                    const float rawCamUpY = camUp.y;
                    if (camUp.y < 0.0f) {
                        camUp.x = -camUp.x;
                        camUp.y = -camUp.y;
                        camUp.z = -camUp.z;
                    }

                    // Camera bank / roll angle reaction (smoothly counter-tilts HUD toward horizon)
                    if (rotEnabled && rawCamUpY > 0.25f) {
                        constexpr float kRadToDeg = 57.2957795f;
                        float camBankDeg = std::atan2(camRight.y, rawCamUpY) * kRadToDeg;
                        targetRotZ = 4.5f * std::tanh(camBankDeg / 18.0f);
                    }

                    float speedMag = std::sqrt(LengthSq(k.velFiltered));
                    float alphaSpd = 1.0f - std::exp(-dt / 0.25f);
                    k.speedSmoothed += (speedMag - k.speedSmoothed) * alphaSpd;

                    // Project acceleration into camera-local axes (in G's)
                    float gLat  = Dot(k.accFiltered, camRight) / kGravity;
                    float gVert = Dot(k.accFiltered, camUp) / kGravity;
                    // Sign-invariant longitudinal G along velocity direction (positive = accel, negative = braking)
                    float gLong = 0.0f;
                    if (speedMag > 1.5f) {
                        Vec3 vHat{k.velFiltered.x / speedMag, k.velFiltered.y / speedMag, k.velFiltered.z / speedMag};
                        gLong = Dot(k.accFiltered, vHat) / kGravity;
                    }

                    // Local yaw rate (rad/s) from relative quaternion (small-angle approx 2*dq/dt)
                    float omegaYaw = (2.0f * dqy) * invDt;

                    // Soft saturation via tanh so collisions feel punchy without clipping off-screen
                    float latNorm  = std::tanh(gLat / 1.8f);
                    float vertNorm = std::tanh(gVert / 2.2f);
                    float longNorm = std::tanh(gLong / 1.4f);
                    float yawNorm  = std::tanh(omegaYaw / 1.6f);

                    // 1. 2D Horizontal: pure horizontal translation on lateral G & yaw
                    targetDx = s2dH * ClampF(-latNorm * 28.0f - yawNorm * 5.0f, -32.0f, 32.0f);

                    // 2. 2D Vertical: pure vertical translation on bumps/kerbs + braking dip (+Y is down)
                    targetDy = s2dV * ClampF(vertNorm * 18.0f - longNorm * 4.5f, -22.0f, 22.0f);

                    // 3. 3D Motion: pure uniform outwards/inwards scale kick (accel recedes, braking pulls closer)
                    targetZoom3D = 1.0f - s3d * ClampF(longNorm * 0.040f, -0.045f, 0.045f);

                    // 4. GRID 2 Gradual Speed-Based HUD Zoom-Out (smoothstep 20..280 km/h -> 5.5..78 m/s)
                    float uSpeed = std::pow(Smoothstep(5.5f, 78.0f, k.speedSmoothed), 1.2f);
                    targetZoomSpeed = 1.0f - sZoom * (0.17f * uSpeed);
                }
            }
        }
    } else {
        // Non-driving camera (replay, cutscene, menu): clear velocity history and relax springs to rest.
        k.ResetVelocityHistory();
        k.speedSmoothed *= std::exp(-dt / 0.20f);
    }

    // Step damped harmonic oscillators
    k.springDx.Step(targetDx, 15.0f, 0.76f, dt);
    k.springDy.Step(targetDy, 17.0f, 0.74f, dt);
    k.springZoom3D.Step(targetZoom3D, 14.0f, 0.80f, dt);
    k.springZoomSpeed.Step(targetZoomSpeed, 6.5f, 0.95f, dt);
    k.springRotZ.Step(rotEnabled ? targetRotZ : 0.0f, 14.0f, 0.80f, dt);

    const float dx   = ClampF(k.springDx.pos, -34.0f, 34.0f);
    const float dy   = ClampF(k.springDy.pos, -24.0f, 24.0f);
    const float zoom = ClampF(k.springZoomSpeed.pos * k.springZoom3D.pos, 0.78f, 1.05f);
    const float rotZ = rotEnabled ? ClampF(k.springRotZ.pos, -6.0f, 6.0f)
                                  : ((std::fabs(k.springRotZ.pos) > 0.01f) ? ClampF(k.springRotZ.pos, -6.0f, 6.0f) : 0.0f);

    ApplyContainerMotion(inst, dx, dy, zoom, rotZ, false);
}

// ---- Active HUD instance lookup & vtable hooks ----

ActiveHudInstance* FindActiveHud(void* screen) {
    for (size_t i = 0; i < kMaxActiveHudScreens; ++i) {
        if (g_activeHuds[i].screen == screen) {
            return &g_activeHuds[i];
        }
    }
    return nullptr;
}

void Hook_HudScreenUpdate(void* screen, float dt) {
    ActiveHudInstance* inst = FindActiveHud(screen);
    void* origVt = inst ? inst->origVtable : nullptr;
    if (origVt) {
        auto** vt = reinterpret_cast<void**>(origVt);
        if (vt[kHudVtableSlotUpdate]) {
            reinterpret_cast<FnScreenUpdate>(vt[kHudVtableSlotUpdate])(screen, dt);
        }
    }
    if (inst) {
        if ((IsHudLayoutRuntimeActive() || GetSettings().hudCurveMode != HUD_CURVE_OFF) && !inst->targetCached) {
            TryCacheHudTarget(*inst);
        }
        if (inst->visCtrl) {
            void* detachedPtrs[kMaxDetachedChildren]{};
            for (size_t i = 0; i < inst->detachedCount; ++i) {
                detachedPtrs[i] = inst->detached[i].elem;
            }
            AttachHudCurveForScreen(screen, inst->visCtrl, detachedPtrs, inst->detachedCount);
            UpdateHudLayoutForScreen(screen, inst->visCtrl, kHudFactories[inst->factoryIdx].name);
        }
        UpdateHudMotionForInstance(*inst, dt);
    }
}

void* Hook_HudScreenDtor(void* screen, uint32_t flags) {
    ActiveHudInstance* inst = FindActiveHud(screen);
    void* origVt = nullptr;
    if (inst) {
        DetachHudCurveForScreen(screen);
        OnHudScreenDestroyedForLayout(screen);
        RestoreToBaseline(*inst, true);
        origVt = inst->origVtable;
        if (origVt) {
            SafeWritePtr(reinterpret_cast<uintptr_t>(screen), origVt);
        }
        LogInfo("[HUD] Detached HUD motion hook on %s dtor (screen=%p)",
                kHudFactories[inst->factoryIdx].name, screen);
        inst->Clear();
    }
    if (origVt) {
        auto** vt = reinterpret_cast<void**>(origVt);
        if (vt[kHudVtableSlotDtor]) {
            return reinterpret_cast<FnScreenDtor>(vt[kHudVtableSlotDtor])(screen, flags);
        }
    }
    return screen;
}

void AttachHudScreenHook(void* screen, size_t factoryIdx) {
    if (!screen || factoryIdx >= kHudFactories.size()) return;

    uintptr_t origVtAddr = 0;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(screen), &origVtAddr) || origVtAddr < 0x10000) {
        return;
    }
    void* origVt = reinterpret_cast<void*>(origVtAddr);

    // Clone this factory's 48-slot primary vtable once (or refresh if a different subclass vtable appears)
    if (g_hudOrigVtables[factoryIdx] != origVt) {
        if (!SafeCloneVtable(origVt, g_hudVtableClones[factoryIdx], kHudVtableSlotCount)) {
            return;
        }
        g_hudOrigVtables[factoryIdx] = origVt;
        g_hudVtableClones[factoryIdx][kHudVtableSlotDtor]   = reinterpret_cast<void*>(&Hook_HudScreenDtor);
        g_hudVtableClones[factoryIdx][kHudVtableSlotUpdate] = reinterpret_cast<void*>(&Hook_HudScreenUpdate);
    }

    // Register in active HUD slot table
    ActiveHudInstance* slot = FindActiveHud(screen);
    if (!slot) {
        for (size_t i = 0; i < kMaxActiveHudScreens; ++i) {
            if (g_activeHuds[i].screen == nullptr) {
                slot = &g_activeHuds[i];
                break;
            }
        }
    }
    if (!slot) {
        // Fallback: reuse slot 0 if somehow more than 4 screens leaked without dtor
        slot = &g_activeHuds[0];
    }

    slot->Clear();
    slot->screen = screen;
    slot->origVtable = origVt;
    slot->factoryIdx = factoryIdx;

    SafeWritePtr(reinterpret_cast<uintptr_t>(screen), g_hudVtableClones[factoryIdx]);
    LogInfo("[HUD] Attached HUD motion hook to %s (screen=%p, origVt=0x%llX)",
            kHudFactories[factoryIdx].name,
            screen,
            static_cast<unsigned long long>(origVtAddr));
}

template <size_t Idx>
void** Hook_HudFactoryInvoke(void** outScreenPtr, void* capture) {
    auto fnOrig = reinterpret_cast<FnHudFactoryInvoke>(g_exeBase + kHudFactories[Idx].origInvokeRva);
    void** ret = fnOrig(outScreenPtr, capture);
    if (ret && *ret) {
        AttachHudScreenHook(*ret, Idx);
    }
    return ret;
}

template <size_t... Is>
void InstallAllHudFactoryHooksImpl(uintptr_t exeBase, std::index_sequence<Is...>) {
    void* origMove    = reinterpret_cast<void*>(exeBase + kRvaCmuiFactoryMoveDefault);
    void* origDestroy = reinterpret_cast<void*>(exeBase + kRvaCmuiFactoryDestroyDefault);

    auto installOne = [&](size_t idx, void* invokeHook) {
        const auto& spec = kHudFactories[idx];
        auto* vt = reinterpret_cast<CmuiFuncVtable*>(exeBase + spec.srVtableRva);
        vt->invoke  = invokeHook;
        vt->copy    = nullptr;
        vt->move    = origMove;
        vt->destroy = origDestroy;
        auto* guard = reinterpret_cast<volatile int32_t*>(exeBase + spec.srGuardRva);
        *guard = static_cast<int32_t>(0x80000001u);
    };

    (installOne(Is, reinterpret_cast<void*>(&Hook_HudFactoryInvoke<Is>)), ...);
}

} // namespace

void SyncHudMotionAtomicsFromSettings() {
    const auto& cfg = GetSettings();
    for (int i = 0; i < HUD_MOTION_COUNT; ++i) {
        float v = ClampF(cfg.hudMotion[i], kHudMotionMin, kHudMotionMax);
        g_liveMotion[i].store(v, std::memory_order_relaxed);
    }
    g_liveRotation.store(cfg.hudMotionRoll, std::memory_order_relaxed);
}

void NotifyHudMotionChanged(int slot, float value) {
    if (slot < 0 || slot >= HUD_MOTION_COUNT) return;
    float clamped = ClampF(value, kHudMotionMin, kHudMotionMax);
    GetSettings().hudMotion[slot] = clamped;
    g_liveMotion[slot].store(clamped, std::memory_order_relaxed);
}

void NotifyHudMotionRotationChanged(bool enabled) {
    GetSettings().hudMotionRoll = enabled;
    g_liveRotation.store(enabled, std::memory_order_relaxed);
}

void RestoreAllHudMotionToDefaults() {
    auto& cfg = GetSettings();
    for (int i = 0; i < HUD_MOTION_COUNT; ++i) {
        cfg.hudMotion[i] = kHudMotionSlots[i].defaultVal;
        g_liveMotion[i].store(cfg.hudMotion[i], std::memory_order_relaxed);
    }
    cfg.hudMotionRoll = kHudMotionRollDefault;
    g_liveRotation.store(cfg.hudMotionRoll, std::memory_order_relaxed);
    SaveAllHudMotionToIni();
    LogInfo("[HUD] Restored all HUD motion settings to defaults (sliders=%.0f, rotation=%s).",
            kHudMotionDefault, cfg.hudMotionRoll ? "ON" : "OFF");
}

bool InstallHudMotionHooks(uintptr_t exeBase) {
    if (exeBase == 0) return false;
    g_exeBase = exeBase;

    SyncHudMotionAtomicsFromSettings();
    InitHudCurve(exeBase);
    InitHudLayout(exeBase);
    InstallAllHudFactoryHooksImpl(exeBase, std::make_index_sequence<kHudFactories.size()>{});

    LogInfo("[HUD] Installed Denuvo-safe .srdata HUD motion hooks for all %zu HUD screen factories.",
            kHudFactories.size());
    return true;
}

} // namespace glmod
