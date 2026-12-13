#include "hud/minimap_behavior.h"
#include "hud/minimap_circle.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace glmod {
namespace {

// Verified RVAs in GridLegends.exe (base 0x140000000)
constexpr uintptr_t kRvaHudMinimapCtrlVTable  = 0x014C6F60; // 25 slots, slot 14 = Update
constexpr size_t    kHudMinimapVTableSlots    = 25;
constexpr size_t    kSlotHudMinimapUpdate     = 14;

constexpr uintptr_t kRvaMinimapUpdateOrig     = 0x003A2CD0;
constexpr uintptr_t kRvaMinimapUpdateDrivers  = 0x003A2D10;
constexpr uintptr_t kRvaMinimapProjectIcon    = 0x003A3120;
constexpr uintptr_t kRvaMinimapUpdateIconTex  = 0x003A33F0;
constexpr uintptr_t kRvaMinimapUpdateTrack    = 0x003A3870;

constexpr uintptr_t kRvaQueryFloat            = 0x0018FA30;
constexpr uintptr_t kRvaQueryBool             = 0x00191440;
constexpr uintptr_t kRvaGetEntrantList        = 0x005642C0;
constexpr uintptr_t kRvaGetEntrantHandle      = 0x00564410;
constexpr uintptr_t kRvaGetEntrantCount       = 0x005645B0;
constexpr uintptr_t kRvaInitDataView          = 0x00993360;
constexpr uintptr_t kRvaInitEmptyView         = 0x00993380;
constexpr uintptr_t kRvaQueryEntrantData      = 0x00352720;

constexpr uintptr_t kRvaUiSetMargin           = 0x008DFB60;
constexpr uintptr_t kRvaUiSetOpacity          = 0x008DFE30;
constexpr uintptr_t kRvaUiSetRotationZ        = 0x008E2800;
constexpr uintptr_t kRvaUiSetVisible          = 0x008E3090;
constexpr uintptr_t kRvaUiMarkRenderDirty     = 0x008E0CF0;
constexpr uintptr_t kRvaShaderSetFloat        = 0x008DEED0;
constexpr uintptr_t kRvaShaderSetFloat2       = 0x008DEEC0;

constexpr uintptr_t kRvaKeyEntrants           = 0x01A18950;
constexpr uintptr_t kRvaKeyEntrantPose        = 0x01A13378;
constexpr uintptr_t kRvaKeyMinX               = 0x01A130F8;
constexpr uintptr_t kRvaKeyMaxX               = 0x01A13178;
constexpr uintptr_t kRvaKeyMinZ               = 0x01A13138;
constexpr uintptr_t kRvaKeyMaxZ               = 0x01A131B8;
constexpr uintptr_t kRvaKeySupersample        = 0x01A13718;

// Verified HudMinimapControl field offsets
constexpr uintptr_t kOffIsVisible             = 0x128;
constexpr uintptr_t kOffMinimapRoot           = 0x130;
constexpr uintptr_t kOffMinimapMask           = 0x138;
constexpr uintptr_t kOffPlayerIcons           = 0x148; // UIElement*[22]
constexpr uintptr_t kOffStartLine             = 0x1F8;
constexpr uintptr_t kOffFinishLine            = 0x200;
constexpr uintptr_t kOffSplitLines            = 0x208; // UIElement*[10]
constexpr uintptr_t kOffBoostZones            = 0x258; // UIElement*[2]
constexpr uintptr_t kOffMinimapMode           = 0x278; // int32_t (0 = race, 1 = spectate)
constexpr uintptr_t kOffMinimapRadius         = 0x2E8;
constexpr uintptr_t kOffIconFadeStart         = 0x2F0;
constexpr uintptr_t kOffEnableIconFade        = 0x2F4;
constexpr uintptr_t kOffTexelSize             = 0x314; // float[2]
constexpr uintptr_t kOffNeedsInit             = 0x320;
constexpr uintptr_t kOffPlayerIdx             = 0x324;
constexpr uintptr_t kOffSplitCount            = 0x328;
constexpr uintptr_t kOffStartPos4             = 0x330;
constexpr uintptr_t kOffStartAngle            = 0x340;
constexpr uintptr_t kOffFinishPos4            = 0x350;
constexpr uintptr_t kOffFinishAngle           = 0x360;
constexpr uintptr_t kOffSplitBase             = 0x370; // stride 0x20: pos4 (+0), angle (+0x10)
constexpr uintptr_t kOffBoostBase             = 0x4B0; // stride 0x20: pos4 (+0), angle (+0x10)
constexpr uintptr_t kOffHasBoostZones         = 0x4F0;
constexpr uintptr_t kOffDataContext           = 0x5B0;
constexpr uintptr_t kOffRaceHandle            = 0x5B8;
constexpr uintptr_t kOffMiniMapTexture        = 0x5D8; // NeCMUITexture* cached in 0x3A0285

constexpr uintptr_t kOffMaskShaderDirty       = 0x3BA;
constexpr uintptr_t kOffMaskShaderParams      = 0x320;

constexpr size_t kMaxPlayerIcons = 22;
constexpr size_t kMaxSplitLines  = 10;
constexpr size_t kMaxBoostZones  = 2;
constexpr float  kHalfQuadPx     = 128.0f;
constexpr float  kRadToDeg       = 57.2957795f;

// Exact stack-handle layout consumed by 0x5642C0 / 0x564410 / 0x5645B0
struct EntrantListHandle {
    uint64_t q0 = 0;
    uint64_t q1 = 0;
    uint32_t d2 = 0;
    uint32_t pad2 = 0;
    uint8_t  b3 = 0;
    uint8_t  pad3[7]{};
};
static_assert(sizeof(EntrantListHandle) == 0x20, "EntrantListHandle size mismatch");
static_assert(offsetof(EntrantListHandle, b3) == 0x18, "EntrantListHandle b3 offset mismatch");

struct alignas(16) EntrantPoseRaw {
    uint8_t  flags = 0;
    uint8_t  pad0[3]{};
    uint32_t pad1 = 0;
    float    pos[4]{};
    float    fwd[4]{};
    uint64_t tail0 = 0;
    uint32_t tail1 = 0;
};
static_assert(offsetof(EntrantPoseRaw, pos) == 0x08, "EntrantPoseRaw::pos offset mismatch");
static_assert(offsetof(EntrantPoseRaw, fwd) == 0x18, "EntrantPoseRaw::fwd offset mismatch");
static_assert(sizeof(EntrantPoseRaw) >= 0x34, "EntrantPoseRaw size too small");

struct alignas(16) MinimapPose {
    float pos[4]{};
    float fwd[4]{};
};

struct DataViewBuf {
    uint64_t q[5]{};
};
static_assert(sizeof(DataViewBuf) == 0x28, "DataViewBuf size mismatch");

using FnMinimapUpdate        = void(*)(void* ctrl);
using FnMinimapUpdateDrivers = void(*)(void* ctrl, const MinimapPose* pose);
using FnMinimapProjectIcon   = bool(*)(void* ctrl, void* icon, const MinimapPose* pose, const float* worldPos4, float markerAngleDeg);
using FnMinimapUpdateIconTex = void(*)(void* ctrl, int entrantIdx);
using FnMinimapUpdateTrack   = void(*)(void* ctrl, const MinimapPose* pose);

using FnQueryFloat           = void(*)(void* ctx, void* raceHandle, void* key, float* outVal, float defVal);
using FnQueryBool            = void(*)(void* ctx, void* raceHandle, void* key, uint8_t* outVal, uint8_t defVal);
using FnGetEntrantList       = void(*)(void* ctx, EntrantListHandle* outList, void* raceHandle, void* key);
using FnGetEntrantHandle     = void(*)(void* ctx, EntrantListHandle* outEntrant, EntrantListHandle* listCopy, uint32_t idx);
using FnGetEntrantCount      = void(*)(void* ctx, EntrantListHandle* listCopy, uint64_t* outCount);
using FnInitDataView         = void*(*)(DataViewBuf* viewOut, void* buf, uint64_t size);
using FnInitEmptyView        = void*(*)(DataViewBuf* viewOut);
using FnQueryEntrantData     = void(*)(void* ctx, EntrantListHandle* entrantHandle, void* key, void* dataView, void* emptyView);

using FnUiSetMargin          = void(*)(void* elem, uint8_t edge, float val);
using FnUiSetOpacity         = void(*)(void* elem, float opacity);
using FnUiSetRotationZ       = void(*)(void* elem, float deg);
using FnUiSetVisible         = void(*)(void* elem, uint8_t vis);
using FnUiMarkRenderDirty    = void(*)(void* elem);
using FnShaderSetFloat       = void(*)(void* shaderParams, const char* name, float val);
using FnShaderSetFloat2      = void(*)(void* shaderParams, const char* name, const float* v2);

std::atomic<uint8_t> g_minimapType{static_cast<uint8_t>(kHudMinimapTypeDefault)};
std::atomic<bool>    g_minimapAutoRotate{kHudMinimapAutoRotateDefault};
std::atomic<float>   g_fullViewHalfSpanMeters{0.0f};
std::atomic<bool>    g_resetTightCacheFlag{false};

struct TightBoundsCache {
    void* ctrl = nullptr;
    float minX = 0.0f;
    float maxX = 0.0f;
    float minZ = 0.0f;
    float maxZ = 0.0f;
    MinimapTrackUvBounds uv{};
    int attempts = 0;
    int frameSkip = 0;
    bool resolved = false;

    void Reset() {
        ctrl = nullptr;
        minX = maxX = minZ = maxZ = 0.0f;
        uv = MinimapTrackUvBounds{};
        attempts = 0;
        frameSkip = 0;
        resolved = false;
    }
};
TightBoundsCache g_tightBoundsCache{};

uintptr_t g_exeBase = 0;
void*     g_clonedVtable[kHudMinimapVTableSlots]{};
bool      g_vtableInitialized = false;

template <typename T>
inline T ReadField(const void* base, uintptr_t off) {
    return *reinterpret_cast<const T*>(reinterpret_cast<uintptr_t>(base) + off);
}

template <typename T>
inline void WriteField(void* base, uintptr_t off, T val) {
    *reinterpret_cast<T*>(reinterpret_cast<uintptr_t>(base) + off) = val;
}

template <typename T>
inline const T* FieldPtr(const void* base, uintptr_t off) {
    return reinterpret_cast<const T*>(reinterpret_cast<uintptr_t>(base) + off);
}

void QueryEntrantList(void* ctx, void* raceHandle, EntrantListHandle* outList) {
    auto fnGetList = reinterpret_cast<FnGetEntrantList>(g_exeBase + kRvaGetEntrantList);
    fnGetList(ctx, outList, raceHandle, reinterpret_cast<void*>(g_exeBase + kRvaKeyEntrants));
}

uint64_t GetEntrantListCount(void* ctx, const EntrantListHandle& list) {
    EntrantListHandle copy = list;
    uint64_t count = 0;
    auto fnCount = reinterpret_cast<FnGetEntrantCount>(g_exeBase + kRvaGetEntrantCount);
    fnCount(ctx, &copy, &count);
    return count;
}

void QueryEntrantPose(void* ctx, const EntrantListHandle& list, uint32_t idx, EntrantPoseRaw* outPose) {
    EntrantListHandle listCopy = list;
    EntrantListHandle entrant{};
    auto fnGetEntrant = reinterpret_cast<FnGetEntrantHandle>(g_exeBase + kRvaGetEntrantHandle);
    fnGetEntrant(ctx, &entrant, &listCopy, idx);

    *outPose = EntrantPoseRaw{};
    DataViewBuf dataView{};
    DataViewBuf emptyView{};
    auto fnInitData  = reinterpret_cast<FnInitDataView>(g_exeBase + kRvaInitDataView);
    auto fnInitEmpty = reinterpret_cast<FnInitEmptyView>(g_exeBase + kRvaInitEmptyView);
    auto fnQuery     = reinterpret_cast<FnQueryEntrantData>(g_exeBase + kRvaQueryEntrantData);
    void* dv = fnInitData(&dataView, outPose, 0x34);
    void* ev = fnInitEmpty(&emptyView);
    fnQuery(ctx, &entrant, reinterpret_cast<void*>(g_exeBase + kRvaKeyEntrantPose), dv, ev);
}

bool QueryTrackBounds(void* ctx, void* raceHandle,
                      float* outMinX, float* outMaxX,
                      float* outMinZ, float* outMaxZ) {
    auto fnQueryF = reinterpret_cast<FnQueryFloat>(g_exeBase + kRvaQueryFloat);
    fnQueryF(ctx, raceHandle, reinterpret_cast<void*>(g_exeBase + kRvaKeyMinX), outMinX, 0.0f);
    fnQueryF(ctx, raceHandle, reinterpret_cast<void*>(g_exeBase + kRvaKeyMaxX), outMaxX, 0.0f);
    fnQueryF(ctx, raceHandle, reinterpret_cast<void*>(g_exeBase + kRvaKeyMinZ), outMinZ, 0.0f);
    fnQueryF(ctx, raceHandle, reinterpret_cast<void*>(g_exeBase + kRvaKeyMaxZ), outMaxZ, 0.0f);
    return (std::fabs(*outMaxX - *outMinX) > 1e-6f) && (std::fabs(*outMaxZ - *outMinZ) > 1e-6f);
}

void SetIconTransform(void* icon, float marginLeft, float marginBottom, float rotDeg, float opacity, bool visible) {
    if (!icon) return;
    auto fnVis = reinterpret_cast<FnUiSetVisible>(g_exeBase + kRvaUiSetVisible);
    if (!visible) {
        fnVis(icon, 0);
        return;
    }
    auto fnMargin  = reinterpret_cast<FnUiSetMargin>(g_exeBase + kRvaUiSetMargin);
    auto fnRotZ    = reinterpret_cast<FnUiSetRotationZ>(g_exeBase + kRvaUiSetRotationZ);
    auto fnOpacity = reinterpret_cast<FnUiSetOpacity>(g_exeBase + kRvaUiSetOpacity);
    fnMargin(icon, 2, marginLeft);
    fnMargin(icon, 1, marginBottom);
    fnRotZ(icon, rotDeg);
    fnOpacity(icon, opacity);
    fnVis(icon, 1);
}

void ResetPlayerIcon(void* ctrl, float rotDeg) {
    const int32_t playerIdx = ReadField<int32_t>(ctrl, kOffPlayerIdx);
    if (playerIdx < 0 || static_cast<size_t>(playerIdx) >= kMaxPlayerIcons) return;
    void* const* icons = FieldPtr<void*>(ctrl, kOffPlayerIcons);
    SetIconTransform(icons[playerIdx], 0.0f, 0.0f, rotDeg, 1.0f, true);
}

float ComputeHeadingAngleDeg(float fx, float fz) {
    return std::atan2(fz, fx) * kRadToDeg + 90.0f;
}

float EvalEdgeFade(float normDist, float fadeStart, float fadeEnd) {
    if (normDist <= fadeStart) return 1.0f;
    if (normDist >= fadeEnd)   return 0.0f;
    return (fadeEnd - normDist) / (fadeEnd - fadeStart);
}

void WriteQuadUvsAndTexelSize(void* ctrl, const float uvs[4][2]) {
    void* mask = ReadField<void*>(ctrl, kOffMinimapMask);
    if (!mask) return;

    WriteField<uint8_t>(mask, kOffMaskShaderDirty, 1);
    reinterpret_cast<FnUiMarkRenderDirty>(g_exeBase + kRvaUiMarkRenderDirty)(mask);

    void* shaderParams = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(mask) + kOffMaskShaderParams);
    auto fnSetF = reinterpret_cast<FnShaderSetFloat>(g_exeBase + kRvaShaderSetFloat);
    static constexpr const char* kUvNames[4][2] = {
        {"miniMapUv[0].x", "miniMapUv[0].y"},
        {"miniMapUv[1].x", "miniMapUv[1].y"},
        {"miniMapUv[2].x", "miniMapUv[2].y"},
        {"miniMapUv[3].x", "miniMapUv[3].y"},
    };
    for (int i = 0; i < 4; ++i) {
        fnSetF(shaderParams, kUvNames[i][0], uvs[i][0]);
        fnSetF(shaderParams, kUvNames[i][1], uvs[i][1]);
    }

    void* ctx        = ReadField<void*>(ctrl, kOffDataContext);
    void* raceHandle = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(ctrl) + kOffRaceHandle);
    uint8_t supersampled = 0;
    reinterpret_cast<FnQueryBool>(g_exeBase + kRvaQueryBool)(
        ctx, raceHandle, reinterpret_cast<void*>(g_exeBase + kRvaKeySupersample), &supersampled, 0);
    if (supersampled) {
        reinterpret_cast<FnShaderSetFloat2>(g_exeBase + kRvaShaderSetFloat2)(
            shaderParams, "texelSize", FieldPtr<float>(ctrl, kOffTexelSize));
    }
}

void HideMinimapIfVisible(void* ctrl) {
    if (ReadField<uint8_t>(ctrl, kOffIsVisible) == 0) return;
    WriteField<uint8_t>(ctrl, kOffIsVisible, 0);
    if (void* root = ReadField<void*>(ctrl, kOffMinimapRoot)) {
        reinterpret_cast<FnUiSetVisible>(g_exeBase + kRvaUiSetVisible)(root, 0);
    }
}

void UpdateNonRotatingDefaultOrExpanded(void* ctrl, const EntrantPoseRaw& playerPose) {
    MinimapPose fixedPose{};
    std::memcpy(fixedPose.pos, playerPose.pos, sizeof(fixedPose.pos));
    fixedPose.fwd[0] = 0.0f;
    fixedPose.fwd[1] = 0.0f;
    fixedPose.fwd[2] = -1.0f;
    fixedPose.fwd[3] = 0.0f;

    // Update track UV / mask rotation before drivers so icon projections read zeroed mask rotation
    reinterpret_cast<FnMinimapUpdateTrack>(g_exeBase + kRvaMinimapUpdateTrack)(ctrl, &fixedPose);
    reinterpret_cast<FnMinimapUpdateDrivers>(g_exeBase + kRvaMinimapUpdateDrivers)(ctrl, &fixedPose);

    auto fnProj = reinterpret_cast<FnMinimapProjectIcon>(g_exeBase + kRvaMinimapProjectIcon);
    if (void* start = ReadField<void*>(ctrl, kOffStartLine)) {
        fnProj(ctrl, start, &fixedPose, FieldPtr<float>(ctrl, kOffStartPos4), ReadField<float>(ctrl, kOffStartAngle));
    }
    if (void* finish = ReadField<void*>(ctrl, kOffFinishLine)) {
        fnProj(ctrl, finish, &fixedPose, FieldPtr<float>(ctrl, kOffFinishPos4), ReadField<float>(ctrl, kOffFinishAngle));
    }
    void* const* splits = FieldPtr<void*>(ctrl, kOffSplitLines);
    const uint32_t splitCount = std::min<uint32_t>(ReadField<uint32_t>(ctrl, kOffSplitCount), static_cast<uint32_t>(kMaxSplitLines));
    for (uint32_t i = 1; i < splitCount; ++i) {
        if (!splits[i]) continue;
        const uintptr_t entryOff = kOffSplitBase + static_cast<uintptr_t>(i) * 0x20;
        fnProj(ctrl, splits[i], &fixedPose, FieldPtr<float>(ctrl, entryOff), ReadField<float>(ctrl, entryOff + 0x10));
    }
    if (ReadField<uint8_t>(ctrl, kOffHasBoostZones) != 0) {
        void* const* boosts = FieldPtr<void*>(ctrl, kOffBoostZones);
        for (size_t i = 0; i < kMaxBoostZones; ++i) {
            if (!boosts[i]) continue;
            const uintptr_t entryOff = kOffBoostBase + i * 0x20;
            fnProj(ctrl, boosts[i], &fixedPose, FieldPtr<float>(ctrl, entryOff), ReadField<float>(ctrl, entryOff + 0x10));
        }
    }

    ResetPlayerIcon(ctrl, ComputeHeadingAngleDeg(playerPose.fwd[0], playerPose.fwd[2]));
}

struct SquareView {
    float originX = 0.0f;
    float originZ = 0.0f;
    float rx = 1.0f, rz = 0.0f;
    float hx = 0.0f, hz = -1.0f;
    float invRadius = 1.0f / 300.0f;
    float headingAtanDeg = -90.0f;
    bool  isFullView = false;
};

void ProjectIconSquareOrFull(void* icon, const SquareView& v, const float* worldPos4, float markerAngleDeg) {
    if (!icon) return;
    const float dx = worldPos4[0] - v.originX;
    const float dz = worldPos4[2] - v.originZ;
    float sx = (dx * v.rx + dz * v.rz) * v.invRadius;
    float sy = (dx * v.hx + dz * v.hz) * v.invRadius;

    if (!v.isFullView && (std::fabs(sx) > 1.0f || std::fabs(sy) > 1.0f)) {
        SetIconTransform(icon, 0.0f, 0.0f, 0.0f, 0.0f, false);
        return;
    }
    if (v.isFullView) {
        sx = std::clamp(sx, -1.0f, 1.0f);
        sy = std::clamp(sy, -1.0f, 1.0f);
    }

    const float opacity = v.isFullView ? 1.0f : EvalEdgeFade(std::max(std::fabs(sx), std::fabs(sy)), 0.96f, 1.0f);
    const float rotDeg  = markerAngleDeg - v.headingAtanDeg;
    SetIconTransform(icon, sx * kHalfQuadPx, sy * kHalfQuadPx, rotDeg, opacity, true);
}

void UpdateSquareOrFullView(void* ctrl, const EntrantListHandle& list, const EntrantPoseRaw& playerPose,
                            bool isFullView, bool autoRotate) {
    void* ctx        = ReadField<void*>(ctrl, kOffDataContext);
    void* raceHandle = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(ctrl) + kOffRaceHandle);
    void* mask       = ReadField<void*>(ctrl, kOffMinimapMask);
    if (!mask) return;

    float minX = 0.0f, maxX = 0.0f, minZ = 0.0f, maxZ = 0.0f;
    if (!QueryTrackBounds(ctx, raceHandle, &minX, &maxX, &minZ, &maxZ)) return;

    const float signedSpanX = maxX - minX;
    const float signedSpanZ = maxZ - minZ;
    const float spanX = std::fabs(signedSpanX);
    const float spanZ = std::fabs(signedSpanZ);
    const float invSignedSpanX = 1.0f / signedSpanX;
    const float invSignedSpanZ = 1.0f / signedSpanZ;

    // Keep minimap_mask upright so the square outline never spins like a diamond
    reinterpret_cast<FnUiSetRotationZ>(g_exeBase + kRvaUiSetRotationZ)(mask, 0.0f);

    SquareView v{};
    v.isFullView = isFullView;

    float uvs[4][2]{};
    static constexpr float kCorners[4][2] = {
        {-1.0f, +1.0f}, // uv[0]: top-left
        {+1.0f, +1.0f}, // uv[1]: top-right
        {-1.0f, -1.0f}, // uv[2]: bottom-left
        {+1.0f, -1.0f}, // uv[3]: bottom-right
    };

    if (isFullView) {
        if (g_resetTightCacheFlag.exchange(false, std::memory_order_acquire)) {
            g_tightBoundsCache.Reset();
        }
        auto& tc = g_tightBoundsCache;
        if (tc.ctrl != ctrl || tc.minX != minX || tc.maxX != maxX || tc.minZ != minZ || tc.maxZ != maxZ) {
            tc.Reset();
            tc.ctrl = ctrl;
            tc.minX = minX;
            tc.maxX = maxX;
            tc.minZ = minZ;
            tc.maxZ = maxZ;
        }
        if (!tc.resolved && tc.attempts < 10) {
            if (tc.frameSkip <= 0) {
                ++tc.attempts;
                void* cachedCmuiTex = ReadField<void*>(ctrl, kOffMiniMapTexture);
                if (QueryMinimapTrackTightUvBounds(g_exeBase, mask, cachedCmuiTex, &tc.uv) && tc.uv.valid) {
                    tc.resolved = true;
                } else {
                    tc.frameSkip = 10;
                }
            } else {
                --tc.frameSkip;
            }
        }

        const float uMin = tc.uv.valid ? tc.uv.uMin : 0.0f;
        const float uMax = tc.uv.valid ? tc.uv.uMax : 1.0f;
        const float vMin = tc.uv.valid ? tc.uv.vMin : 0.0f;
        const float vMax = tc.uv.valid ? tc.uv.vMax : 1.0f;

        const float uCenter = 0.5f * (uMin + uMax);
        const float vCenter = 0.5f * (vMin + vMax);
        const float cx = minX + uCenter * signedSpanX;
        const float cz = minZ + vCenter * signedSpanZ;
        const float tightSpanX = (uMax - uMin) * spanX;
        const float tightSpanZ = (vMax - vMin) * spanZ;
        const float halfSpan = std::max(std::max(tightSpanX, tightSpanZ) * 0.525f, 1.0f);
        g_fullViewHalfSpanMeters.store(halfSpan, std::memory_order_relaxed);

        v.originX = cx;
        v.originZ = cz;
        v.rx = 1.0f;  v.rz = 0.0f;
        v.hx = 0.0f;  v.hz = -1.0f;
        v.invRadius = 1.0f / halfSpan;
        v.headingAtanDeg = -90.0f;

        const float uHalf = halfSpan * invSignedSpanX;
        const float vHalf = halfSpan * invSignedSpanZ;
        for (int i = 0; i < 4; ++i) {
            uvs[i][0] = uCenter + kCorners[i][0] * uHalf;
            uvs[i][1] = vCenter - kCorners[i][1] * vHalf;
        }
    } else {
        const float radius = std::max(ReadField<float>(ctrl, kOffMinimapRadius), 1.0f);
        float hx = 0.0f, hz = -1.0f;
        if (autoRotate) {
            const float len = std::hypot(playerPose.fwd[0], playerPose.fwd[2]);
            if (len > 1e-5f) {
                hx = playerPose.fwd[0] / len;
                hz = playerPose.fwd[2] / len;
            }
        }
        const float rx = -hz;
        const float rz = hx;

        v.originX = playerPose.pos[0];
        v.originZ = playerPose.pos[2];
        v.rx = rx; v.rz = rz;
        v.hx = hx; v.hz = hz;
        v.invRadius = 1.0f / radius;
        v.headingAtanDeg = std::atan2(hz, hx) * kRadToDeg;

        const float uCenter = (playerPose.pos[0] - minX) * invSignedSpanX;
        const float vCenter = (playerPose.pos[2] - minZ) * invSignedSpanZ;
        for (int i = 0; i < 4; ++i) {
            const float sx = kCorners[i][0];
            const float sy = kCorners[i][1];
            const float wxOff = (sx * rx + sy * hx) * radius;
            const float wzOff = (sx * rz + sy * hz) * radius;
            uvs[i][0] = uCenter + wxOff * invSignedSpanX;
            uvs[i][1] = vCenter + wzOff * invSignedSpanZ;
        }
    }

    WriteQuadUvsAndTexelSize(ctrl, uvs);

    // Project all entrants (player + rivals)
    const int32_t playerIdx = ReadField<int32_t>(ctrl, kOffPlayerIdx);
    const uint64_t rawCount = GetEntrantListCount(ctx, list);
    const size_t count = static_cast<size_t>(std::min<uint64_t>(rawCount, kMaxPlayerIcons));
    void* const* icons = FieldPtr<void*>(ctrl, kOffPlayerIcons);
    auto fnUpdateIconTex = reinterpret_cast<FnMinimapUpdateIconTex>(g_exeBase + kRvaMinimapUpdateIconTex);

    for (size_t i = 0; i < count; ++i) {
        void* icon = icons[i];
        if (!icon) continue;

        if (!isFullView && static_cast<int32_t>(i) == playerIdx) {
            const float playerRot = autoRotate ? 0.0f : ComputeHeadingAngleDeg(playerPose.fwd[0], playerPose.fwd[2]);
            SetIconTransform(icon, 0.0f, 0.0f, playerRot, 1.0f, true);
            continue;
        }

        EntrantPoseRaw carPose{};
        QueryEntrantPose(ctx, list, static_cast<uint32_t>(i), &carPose);
        if ((carPose.flags & 2u) == 0) continue;
        if ((carPose.flags & 8u) == 0) {
            SetIconTransform(icon, 0.0f, 0.0f, 0.0f, 0.0f, false);
            continue;
        }

        const float dx = carPose.pos[0] - v.originX;
        const float dz = carPose.pos[2] - v.originZ;
        float sx = (dx * v.rx + dz * v.rz) * v.invRadius;
        float sy = (dx * v.hx + dz * v.hz) * v.invRadius;

        if (!isFullView && (std::fabs(sx) > 1.0f || std::fabs(sy) > 1.0f)) {
            SetIconTransform(icon, 0.0f, 0.0f, 0.0f, 0.0f, false);
            continue;
        }
        if (isFullView) {
            sx = std::clamp(sx, -1.0f, 1.0f);
            sy = std::clamp(sy, -1.0f, 1.0f);
        }

        const bool isPlayer = (static_cast<int32_t>(i) == playerIdx);
        const float rotDeg  = isPlayer ? ComputeHeadingAngleDeg(playerPose.fwd[0], playerPose.fwd[2]) : 0.0f;
        const float opacity = isFullView ? 1.0f : EvalEdgeFade(std::max(std::fabs(sx), std::fabs(sy)), 0.96f, 1.0f);
        SetIconTransform(icon, sx * kHalfQuadPx, sy * kHalfQuadPx, rotDeg, opacity, true);

        if (!isPlayer) {
            fnUpdateIconTex(ctrl, static_cast<int>(i));
        }
    }

    // Project start / finish / split / boost markers
    if (void* start = ReadField<void*>(ctrl, kOffStartLine)) {
        ProjectIconSquareOrFull(start, v, FieldPtr<float>(ctrl, kOffStartPos4), ReadField<float>(ctrl, kOffStartAngle));
    }
    if (void* finish = ReadField<void*>(ctrl, kOffFinishLine)) {
        ProjectIconSquareOrFull(finish, v, FieldPtr<float>(ctrl, kOffFinishPos4), ReadField<float>(ctrl, kOffFinishAngle));
    }
    void* const* splits = FieldPtr<void*>(ctrl, kOffSplitLines);
    const uint32_t splitCount = std::min<uint32_t>(ReadField<uint32_t>(ctrl, kOffSplitCount), static_cast<uint32_t>(kMaxSplitLines));
    for (uint32_t i = 1; i < splitCount; ++i) {
        if (!splits[i]) continue;
        const uintptr_t entryOff = kOffSplitBase + static_cast<uintptr_t>(i) * 0x20;
        ProjectIconSquareOrFull(splits[i], v, FieldPtr<float>(ctrl, entryOff), ReadField<float>(ctrl, entryOff + 0x10));
    }
    if (ReadField<uint8_t>(ctrl, kOffHasBoostZones) != 0) {
        void* const* boosts = FieldPtr<void*>(ctrl, kOffBoostZones);
        for (size_t i = 0; i < kMaxBoostZones; ++i) {
            if (!boosts[i]) continue;
            const uintptr_t entryOff = kOffBoostBase + i * 0x20;
            ProjectIconSquareOrFull(boosts[i], v, FieldPtr<float>(ctrl, entryOff), ReadField<float>(ctrl, entryOff + 0x10));
        }
    }
}

bool HandleMinimapUpdateCustom(void* ctrl) {
    if (!ctrl || g_exeBase == 0) return false;

    const auto origUpdate = reinterpret_cast<FnMinimapUpdate>(g_exeBase + kRvaMinimapUpdateOrig);
    if (ReadField<uint8_t>(ctrl, kOffNeedsInit) != 0 || ReadField<int32_t>(ctrl, kOffMinimapMode) != 0) {
        origUpdate(ctrl);
        return true;
    }

    const auto type = static_cast<HudMinimapType>(
        std::min<uint8_t>(g_minimapType.load(std::memory_order_acquire),
                          static_cast<uint8_t>(HUD_MINIMAP_TYPE_COUNT - 1)));
    const bool autoRotate = g_minimapAutoRotate.load(std::memory_order_acquire);

    if (type == HUD_MINIMAP_TYPE_DEFAULT || type == HUD_MINIMAP_TYPE_CIRCLE_EXPANDED) {
        WriteField<float>(ctrl, kOffIconFadeStart, (type == HUD_MINIMAP_TYPE_DEFAULT) ? 0.69f : 0.97f);
        WriteField<uint8_t>(ctrl, kOffEnableIconFade, 1);

        if (autoRotate) {
            ResetPlayerIcon(ctrl, 0.0f);
            origUpdate(ctrl);
            return true;
        }
    }

    void* ctx        = ReadField<void*>(ctrl, kOffDataContext);
    void* raceHandle = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(ctrl) + kOffRaceHandle);
    const int32_t playerIdx = ReadField<int32_t>(ctrl, kOffPlayerIdx);
    if (!ctx || playerIdx < 0) {
        origUpdate(ctrl);
        return true;
    }

    EntrantListHandle list{};
    QueryEntrantList(ctx, raceHandle, &list);

    EntrantPoseRaw playerPose{};
    QueryEntrantPose(ctx, list, static_cast<uint32_t>(playerIdx), &playerPose);
    if ((playerPose.flags & 4u) == 0) {
        HideMinimapIfVisible(ctrl);
        return true;
    }
    if (ReadField<uint8_t>(ctrl, kOffIsVisible) == 0) {
        return true;
    }

    if (type == HUD_MINIMAP_TYPE_DEFAULT || type == HUD_MINIMAP_TYPE_CIRCLE_EXPANDED) {
        UpdateNonRotatingDefaultOrExpanded(ctrl, playerPose);
    } else {
        UpdateSquareOrFullView(ctrl, list, playerPose, type == HUD_MINIMAP_TYPE_FULL_VIEW, autoRotate);
    }
    return true;
}

void Hook_HudMinimapControl_Update(void* ctrl) {
    __try {
        if (HandleMinimapUpdateCustom(ctrl)) return;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        static bool s_loggedSehOnce = false;
        if (!s_loggedSehOnce) {
            s_loggedSehOnce = true;
            LogError("[MinimapBehavior] Caught SEH exception in Hook_HudMinimapControl_Update (ctrl=%p).", ctrl);
        }
    }
    if (g_exeBase != 0) {
        reinterpret_cast<FnMinimapUpdate>(g_exeBase + kRvaMinimapUpdateOrig)(ctrl);
    }
}

} // namespace

void SetMinimapBehaviorConfig(HudMinimapType type, bool autoRotate) {
    const uint8_t clamped = static_cast<uint8_t>(
        std::min<uint8_t>(static_cast<uint8_t>(type), static_cast<uint8_t>(HUD_MINIMAP_TYPE_COUNT - 1)));
    g_minimapType.store(clamped, std::memory_order_release);
    g_minimapAutoRotate.store(autoRotate, std::memory_order_release);
}

bool InstallMinimapBehaviorHook(uintptr_t exeBase, void* minimapCtrl) {
    if (!exeBase || !minimapCtrl) return false;
    g_exeBase = exeBase;

    if (!g_vtableInitialized) {
        __try {
            const auto* origVt = reinterpret_cast<void* const*>(exeBase + kRvaHudMinimapCtrlVTable);
            for (size_t i = 0; i < kHudMinimapVTableSlots; ++i) {
                g_clonedVtable[i] = origVt[i];
            }
            g_clonedVtable[kSlotHudMinimapUpdate] = reinterpret_cast<void*>(&Hook_HudMinimapControl_Update);
            g_vtableInitialized = true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    __try {
        void** vtSlot = reinterpret_cast<void**>(minimapCtrl);
        if (*vtSlot == g_clonedVtable) return true;
        if (*vtSlot != reinterpret_cast<void*>(exeBase + kRvaHudMinimapCtrlVTable)) return false;
        *vtSlot = g_clonedVtable;
        LogInfo("[MinimapBehavior] Installed Denuvo-safe HudMinimapControl::Update vtable hook on ctrl=%p.",
                minimapCtrl);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsHookedMinimapControlVTable(const void* vtablePtr) {
    if (!vtablePtr) return false;
    if (g_vtableInitialized && vtablePtr == g_clonedVtable) return true;
    return g_exeBase != 0 &&
           reinterpret_cast<uintptr_t>(vtablePtr) == (g_exeBase + kRvaHudMinimapCtrlVTable);
}

float GetMinimapFullViewHalfSpanMeters() {
    return g_fullViewHalfSpanMeters.load(std::memory_order_relaxed);
}

void ResetMinimapBehaviorRuntimeState() {
    g_fullViewHalfSpanMeters.store(0.0f, std::memory_order_relaxed);
    g_resetTightCacheFlag.store(true, std::memory_order_release);
}

} // namespace glmod
