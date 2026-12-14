#include "hud/hud_curve.h"
#include "core/game_rvas.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <intrin.h>
#include <mutex>
#include <vector>

namespace glmod {
namespace {

// ---- Offsets verified in GridLegends.exe (.udata / .rdata / cmui.nefx2 DXBC) ----
constexpr size_t kNullElemVtableSlots    = 7;
constexpr size_t kNullElemSlotDtor       = 1;  // +0x08
constexpr size_t kNullElemSlotRender     = 4;  // +0x20

constexpr size_t kRendererVtableSlots    = 26;
constexpr size_t kRendererSlotDtor       = 0;  // +0x00
constexpr size_t kRendererSlotFlush      = 1;  // +0x08 (0xD61200)
constexpr size_t kRendererSlotClear      = 16; // +0x80 (0xD40D80)
constexpr size_t kRendererSlotSubmit0    = 17; // +0x88 (0xD40D10)
constexpr size_t kRendererSlotSubmit1    = 18; // +0x90 (0xD40D10)
constexpr size_t kRendererSlotSubmit2    = 19; // +0x98 (0xD40D10)

constexpr size_t kGeneratorVtableSlots   = 8;
constexpr size_t kGeneratorSlotDtor      = 1;  // +0x08 (0xD3EB50)
constexpr size_t kGeneratorSlotGenerate  = 2;  // +0x10 (0xD5E780)

constexpr uintptr_t kOffRendererProxy    = 0x20;
constexpr uintptr_t kOffRendererActive   = 0x70;
constexpr uintptr_t kOffProxyGen         = 0x20;
constexpr uintptr_t kOffProxyActive      = 0x2D;

constexpr uintptr_t kOffGenViewport      = 0x30; // float4 (width, height, ...)
constexpr uintptr_t kOffGenReadIdx       = 0x40;
constexpr uintptr_t kOffGenWriteIdx      = 0x44;
constexpr uintptr_t kOffGenSortKeysBase  = 0x48; // 2 ptrs [0..1]
constexpr uintptr_t kOffGenRtVecsBase    = 0x58; // 2 ptrs [0..1]
constexpr uintptr_t kOffVecBegin         = 0x08;
constexpr uintptr_t kOffVecEnd           = 0x10;

constexpr uintptr_t kOffRenderableRt     = 0x18; // *(renderable + 0x18) == *(renderableSec + 0x10)
constexpr uintptr_t kOffRenderableSecRt  = 0x10; // *(renderableSec + 0x10) -> RtRenderable*

constexpr uintptr_t kOffShaderBatchOff   = 0x168;
constexpr uintptr_t kOffShaderBatchSize  = 0x16A;
constexpr uintptr_t kOffShaderVertOff    = 0x16C;
constexpr uintptr_t kOffShaderVertStride = 0x16E;
constexpr size_t    kShaderSlotFindParam = 1;  // +0x08 (0xD4E1A0)
constexpr size_t    kShaderSlotIsCustom  = 12; // +0x60

constexpr uint64_t  kSortKeyMaskFlag     = 0x8000ull;

struct RtRenderable {
    void*    vtable;
    void*    m_shader;
    uint8_t  m_shaderVersion;
    uint8_t  pad[7];
    uint8_t* m_paramData;
    uint16_t m_quadCount;
    uint16_t pad2[3];
    void**   m_textures;
};
static_assert(sizeof(RtRenderable) == 0x30, "RtRenderable must be 0x30 bytes");

using FnNullElemRender   = void(*)(void* elem, void* renderer);
using FnNullElemDtor     = void*(*)(void* elem, uint32_t flags);
using FnRendererDtor     = void(*)(void* renderer);
using FnRendererFlush    = void(*)(void* renderer);
using FnRendererClear    = void(*)(void* renderer);
using FnRendererSubmit   = void(*)(void* renderer, void* renderable);
using FnGeneratorDtor    = void*(*)(void* gen, uint32_t flags);
using FnGeneratorGen     = void(*)(void* gen, void* cmdList, void* a3, void* renderCtx);
using FnShaderFindParam  = int32_t(*)(void* shader, const char* name);
using FnShaderIsCustom   = uint8_t(*)(void* shader);

// ---- Live settings ----
uintptr_t g_exeBase = 0;
std::atomic<int>   g_liveCurveMode{static_cast<int>(HUD_CURVE_OFF)};
std::atomic<float> g_liveCurveStrength{kHudCurveStrengthDefault};
std::atomic<float> g_livePinX{1.0f};
std::atomic<float> g_livePinY{1.0f};

// ---- UI thread HUD subtree tracking ----
thread_local int tls_inHudSubtree = 0;

struct PendingRenderableEntry {
    void* renderableSec = nullptr; // renderable + 8
    void* submitRtPtr   = nullptr; // *(renderable + 0x18) at Submit time
};

// ---- Hooked UIElement instances (visibility_control + detached overlays) ----
struct HookedNullElem {
    void*   elem = nullptr;
    void*   screen = nullptr;
    void*   origVtable = nullptr;
    int     delta = 0; // +1 for visibility_control, -1 for detached world-space overlays
    std::array<void*, kNullElemVtableSlots> cloneVt{};
};
constexpr size_t kMaxHookedElems = 32;
std::array<HookedNullElem, kMaxHookedElems> g_hookedElems{};
std::mutex g_elemHookMutex;

// ---- Hooked NeCMUIRenderer instances ----
struct HookedRenderer {
    void* renderer = nullptr;
    void* origVtable = nullptr;
    std::array<void*, kRendererVtableSlots> cloneVt{};
    std::vector<PendingRenderableEntry> pendingRenderables;
};
constexpr size_t kMaxHookedRenderers = 8;
std::array<HookedRenderer, kMaxHookedRenderers> g_hookedRenderers{};
std::mutex g_rendererMutex;

// ---- Hooked NeCMUIGenerator instances + double-buffered HUD Rt sets ----
struct HookedGenerator {
    void* gen = nullptr;
    void* origVtable = nullptr;
    std::array<void*, kGeneratorVtableSlots> cloneVt{};
    std::vector<void*> hudRts[2];
    std::vector<void*> activeHudRts; // sorted union of hudRts[0] and hudRts[1] (anti-flicker)
};
constexpr size_t kMaxHookedGenerators = 4;
std::array<HookedGenerator, kMaxHookedGenerators> g_hookedGenerators{};
std::mutex g_genMutex;
std::mutex g_hudSetMutex;
std::mutex g_generateMutex;

// ---- Render-thread scratch arenas & shader metadata cache ----
struct ShaderInfoCacheEntry {
    void*    shader = nullptr;
    bool     isCustom = false;
    uint16_t maskPlanesOff = 84;
    uint16_t shadowOffsetOff = 0;
};
constexpr size_t kMaxShaderCache = 64;
std::array<ShaderInfoCacheEntry, kMaxShaderCache> g_shaderCache{};
size_t g_shaderCacheCount = 0;

constexpr size_t kMaxScratchRts   = 8192;
constexpr size_t kMaxScratchBytes = 2u * 1024u * 1024u;

struct RenderScratch {
    std::vector<uint64_t>     keys;
    std::vector<void*>        rts;
    std::vector<RtRenderable> fakeRts;
    std::vector<uint8_t>      paramArena;
    bool initialized = false;

    void EnsureInit() {
        if (initialized) return;
        keys.reserve(1024);
        rts.reserve(1024);
        fakeRts.reserve(kMaxScratchRts);
        paramArena.reserve(kMaxScratchBytes);
        initialized = true;
    }

    void Reset() {
        EnsureInit();
        keys.clear();
        rts.clear();
        fakeRts.clear();
        paramArena.clear();
    }
};
RenderScratch g_scratch;

// ---- Small SEH-only POD leaf helpers ----

bool SafeReadPtr(uintptr_t addr, void** outVal) {
    if (addr < 0x10000) return false;
    __try {
        *outVal = *reinterpret_cast<void* const*>(addr);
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

bool SafeReadU8(uintptr_t addr, uint8_t* outVal) {
    if (addr < 0x10000) return false;
    __try {
        *outVal = *reinterpret_cast<const uint8_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadU32(uintptr_t addr, uint32_t* outVal) {
    if (addr < 0x10000) return false;
    __try {
        *outVal = *reinterpret_cast<const uint32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadViewportAspect(void* gen, float* outAspect) {
    if (!gen || !outAspect) return false;
    __try {
        const auto* vp = reinterpret_cast<const float*>(reinterpret_cast<uintptr_t>(gen) + kOffGenViewport);
        const float w = vp[0];
        const float h = vp[1];
        if (std::isfinite(w) && std::isfinite(h) && w > 100.0f && h > 100.0f) {
            *outAspect = std::clamp(w / h, 1.0f, 4.0f);
            return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeCloneVtable(void* origVt, void** dst, size_t count) {
    if (!origVt || !dst || count == 0) return false;
    __try {
        std::memcpy(dst, origVt, count * sizeof(void*));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadVecPointers(void* vecPtr, uint64_t** outBegin, uint64_t** outEnd) {
    if (!vecPtr) return false;
    __try {
        const uintptr_t base = reinterpret_cast<uintptr_t>(vecPtr);
        *outBegin = *reinterpret_cast<uint64_t* const*>(base + kOffVecBegin);
        *outEnd   = *reinterpret_cast<uint64_t* const*>(base + kOffVecEnd);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteVecPointers(void* vecPtr, void* beginPtr, void* endPtr) {
    if (!vecPtr) return false;
    __try {
        const uintptr_t base = reinterpret_cast<uintptr_t>(vecPtr);
        *reinterpret_cast<void**>(base + kOffVecBegin) = beginPtr;
        *reinterpret_cast<void**>(base + kOffVecEnd)   = endPtr;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadShaderLayout(void* shader, uint16_t* batchOff, uint16_t* batchSize,
                          uint16_t* vertOff, uint16_t* vertStride) {
    if (!shader) return false;
    __try {
        const uintptr_t b = reinterpret_cast<uintptr_t>(shader);
        *batchOff   = *reinterpret_cast<const uint16_t*>(b + kOffShaderBatchOff);
        *batchSize  = *reinterpret_cast<const uint16_t*>(b + kOffShaderBatchSize);
        *vertOff    = *reinterpret_cast<const uint16_t*>(b + kOffShaderVertOff);
        *vertStride = *reinterpret_cast<const uint16_t*>(b + kOffShaderVertStride);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadRtRenderable(const void* rtPtr, RtRenderable* outRt) {
    if (!rtPtr || !outRt) return false;
    __try {
        *outRt = *reinterpret_cast<const RtRenderable*>(rtPtr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeQueryShaderInfo(void* shader, bool* outCustom, uint16_t* outMaskOff, uint16_t* outShadowOff) {
    if (!shader) return false;
    __try {
        void** vt = *reinterpret_cast<void***>(shader);
        if (!vt) return false;
        auto fnIsCustom = reinterpret_cast<FnShaderIsCustom>(vt[kShaderSlotIsCustom]);
        *outCustom = fnIsCustom ? (fnIsCustom(shader) != 0) : false;
        auto fnFindParam = reinterpret_cast<FnShaderFindParam>(vt[kShaderSlotFindParam]);
        int32_t alphaIdx = fnFindParam ? fnFindParam(shader, "alphaTestThreshold") : -1;
        *outMaskOff = (alphaIdx != -1) ? 88u : 84u;
        int32_t shadowIdx = fnFindParam ? fnFindParam(shader, "shadowOffset") : -1;
        *outShadowOff = (shadowIdx != -1) ? static_cast<uint16_t>(*outMaskOff + 84u) : 0u;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeCopyParamBytes(const uint8_t* src, size_t len, uint8_t* dst) {
    if (!src || !dst || len == 0) return false;
    __try {
        std::memcpy(dst, src, len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---- Math & Curve Projection Helpers ----

struct Mat4 {
    float m[16]; // row-major
};

struct Mat3 {
    float m[9];  // row-major (x, y, w)
};

void MulMat4(const Mat4& a, const Mat4& b, Mat4* out) {
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            out->m[r * 4 + c] =
                a.m[r * 4 + 0] * b.m[0 * 4 + c] +
                a.m[r * 4 + 1] * b.m[1 * 4 + c] +
                a.m[r * 4 + 2] * b.m[2 * 4 + c] +
                a.m[r * 4 + 3] * b.m[3 * 4 + c];
        }
    }
}

void MulMat3(const Mat3& a, const Mat3& b, Mat3* out) {
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            out->m[r * 3 + c] =
                a.m[r * 3 + 0] * b.m[0 * 3 + c] +
                a.m[r * 3 + 1] * b.m[1 * 3 + c] +
                a.m[r * 3 + 2] * b.m[2 * 3 + c];
        }
    }
}

bool InvertMat3(const Mat3& a, Mat3* out) {
    const float c00 =  (a.m[4] * a.m[8] - a.m[5] * a.m[7]);
    const float c01 = -(a.m[3] * a.m[8] - a.m[5] * a.m[6]);
    const float c02 =  (a.m[3] * a.m[7] - a.m[4] * a.m[6]);
    const float c10 = -(a.m[1] * a.m[8] - a.m[2] * a.m[7]);
    const float c11 =  (a.m[0] * a.m[8] - a.m[2] * a.m[6]);
    const float c12 = -(a.m[0] * a.m[7] - a.m[1] * a.m[6]);
    const float c20 =  (a.m[1] * a.m[5] - a.m[2] * a.m[4]);
    const float c21 = -(a.m[0] * a.m[5] - a.m[2] * a.m[3]);
    const float c22 =  (a.m[0] * a.m[4] - a.m[1] * a.m[3]);

    const float det = a.m[0] * c00 + a.m[1] * c01 + a.m[2] * c02;
    if (std::fabs(det) < 1e-10f) return false;
    const float invDet = 1.0f / det;

    out->m[0] = c00 * invDet; out->m[1] = c10 * invDet; out->m[2] = c20 * invDet;
    out->m[3] = c01 * invDet; out->m[4] = c11 * invDet; out->m[5] = c21 * invDet;
    out->m[6] = c02 * invDet; out->m[7] = c12 * invDet; out->m[8] = c22 * invDet;
    return true;
}

Mat3 ExtractXyW3(const Mat4& m) {
    return {{
        m.m[0],  m.m[1],  m.m[3],
        m.m[4],  m.m[5],  m.m[7],
        m.m[12], m.m[13], m.m[15]
    }};
}

void WriteMat3ToMat4(const Mat3& d, Mat4* out) {
    out->m[0]  = d.m[0]; out->m[1]  = d.m[1]; out->m[2]  = 0.0f; out->m[3]  = d.m[2];
    out->m[4]  = d.m[3]; out->m[5]  = d.m[4]; out->m[6]  = 0.0f; out->m[7]  = d.m[5];
    out->m[8]  = 0.0f;   out->m[9]  = 0.0f;   out->m[10] = 0.0f; out->m[11] = 0.0f;
    out->m[12] = d.m[6]; out->m[13] = d.m[7]; out->m[14] = 0.0f; out->m[15] = d.m[8];
}

void TransformMaskPlanes(uint8_t* batchPtr, uint16_t maskPlanesOff, uint16_t batchSize, const Mat3& deltaClip) {
    if (static_cast<size_t>(maskPlanesOff) + 64 > batchSize) return;
    Mat3 invD{};
    if (!InvertMat3(deltaClip, &invD)) return;
    // D^{-T}: row r of invD^T is col r of invD.
    float* planes = reinterpret_cast<float*>(batchPtr + maskPlanesOff);
    for (int i = 0; i < 4; ++i) {
        const float px = planes[i * 4 + 0];
        const float py = planes[i * 4 + 1];
        const float pw = planes[i * 4 + 3];
        planes[i * 4 + 0] = invD.m[0] * px + invD.m[3] * py + invD.m[6] * pw;
        planes[i * 4 + 1] = invD.m[1] * px + invD.m[4] * py + invD.m[7] * pw;
        planes[i * 4 + 2] = 0.0f;
        planes[i * 4 + 3] = invD.m[2] * px + invD.m[5] * py + invD.m[8] * pw;
    }
}

bool TransformPointToNdc(const Mat4& m, float px, float py, float* outX, float* outY) {
    const float w = m.m[12] * px + m.m[13] * py + m.m[15];
    if (std::fabs(w) < 1e-6f) return false;
    const float invW = 1.0f / w;
    *outX = (m.m[0] * px + m.m[1] * py + m.m[3]) * invW;
    *outY = (m.m[4] * px + m.m[5] * py + m.m[7]) * invW;
    return std::isfinite(*outX) && std::isfinite(*outY);
}

void WarpNdc(float x, float y, HudCurveMode mode, float s, float aspect, float pinX, float pinY,
             float* outX, float* outY) {
    if (mode == HUD_CURVE_VISOR) {
        // True 3D concave vertical cylinder (Helldivers 2 style) pinned at x = +/-pinX:
        // Outer left/right edges sit on the screen plane Z = dCam so (+/-pinX, y) -> (+/-pinX, y)
        // identically, preserving safe-zone boundaries and circular aspect ratios.
        const float thMax = 0.56f * s;
        if (thMax < 1e-4f) {
            *outX = x;
            *outY = y;
            return;
        }
        const float dCam = 2.6f;
        const float R = (aspect * pinX) / thMax;
        const float th = std::clamp((x / pinX) * thMax, -1.25f, 1.25f);
        const float X3 = R * std::sin(th);
        const float Z3 = std::max(0.5f, dCam + R * (std::cos(th) - std::cos(thMax)));
        const float xNorm = thMax / std::sin(thMax);
        const float persp = dCam / Z3;
        *outX = (X3 / aspect) * persp * xNorm;
        *outY = y * persp;
    } else {
        // HUD_CURVE_SPHERICAL: true 3D concave spherical dome (Forza Motorsport 5 style)
        // pinned isotropically at the 4 safe-zone corners (+/-pinX, +/-pinY) -> (+/-pinX, +/-pinY).
        const float phiMax = 0.68f * s;
        if (phiMax < 1e-4f) {
            *outX = x;
            *outY = y;
            return;
        }
        const float dCam = 2.15f;
        const float rMax = std::hypot(aspect * pinX, pinY);
        const float R = rMax / phiMax;
        const float r = std::hypot(aspect * x, y);
        const float phi = std::min(r / R, 1.35f);
        const float sinc = (phi > 1e-4f) ? (std::sin(phi) / phi) : 1.0f;
        const float sincMax = std::sin(phiMax) / phiMax;
        const float Z3 = std::max(0.5f, dCam + R * (std::cos(phi) - std::cos(phiMax)));
        const float factor = (dCam / Z3) * (sinc / sincMax);
        *outX = x * factor;
        *outY = y * factor;
    }
}

// Solves 3x3 projective homography mapping unit square [(0,0),(1,0),(0,1),(1,1)] -> [q00,q10,q01,q11].
void SolveUnitSquareHomography(const float q00[2], const float q10[2],
                               const float q01[2], const float q11[2],
                               Mat3* outH) {
    const float x0 = q00[0], y0 = q00[1];
    const float x1 = q10[0], y1 = q10[1];
    const float x2 = q01[0], y2 = q01[1];
    const float x3 = q11[0], y3 = q11[1];

    const float dx1 = x1 - x3, dy1 = y1 - y3;
    const float dx2 = x2 - x3, dy2 = y2 - y3;
    const float sx  = x0 - x1 + x3 - x2;
    const float sy  = y0 - y1 + y3 - y2;
    const float det = dx1 * dy2 - dx2 * dy1;

    if (std::fabs(det) >= 1e-8f) {
        const float g = (sx * dy2 - dx2 * sy) / det;
        const float h = (dx1 * sy - sx * dy1) / det;
        if (1.0f + g > 0.05f && 1.0f + h > 0.05f && 1.0f + g + h > 0.05f) {
            outH->m[0] = (x1 - x0) + g * x1;
            outH->m[1] = (x2 - x0) + h * x2;
            outH->m[2] = x0;
            outH->m[3] = (y1 - y0) + g * y1;
            outH->m[4] = (y2 - y0) + h * y2;
            outH->m[5] = y0;
            outH->m[6] = g;
            outH->m[7] = h;
            outH->m[8] = 1.0f;
            return;
        }
    }

    // Affine fallback for degenerate / near-zero quads
    outH->m[0] = x1 - x0; outH->m[1] = x2 - x0; outH->m[2] = x0;
    outH->m[3] = y1 - y0; outH->m[4] = y2 - y0; outH->m[5] = y0;
    outH->m[6] = 0.0f;    outH->m[7] = 0.0f;    outH->m[8] = 1.0f;
}

// Solves 3x3 projective homography mapping [p00,p10,p01,p11] -> [q00,q10,q01,q11].
bool SolveQuadToQuadHomography(const float p00[2], const float p10[2], const float p01[2], const float p11[2],
                               const float q00[2], const float q10[2], const float q01[2], const float q11[2],
                               Mat3* outDelta) {
    Mat3 hp{}, hq{}, hpInv{};
    SolveUnitSquareHomography(p00, p10, p01, p11, &hp);
    if (!InvertMat3(hp, &hpInv)) return false;
    SolveUnitSquareHomography(q00, q10, q01, q11, &hq);
    MulMat3(hq, hpInv, outDelta);
    return true;
}

void BilerpUv4(const float uvIn[8], float u, float v, float uvOut[2]) {
    const float w00 = (1.0f - u) * (1.0f - v);
    const float w10 = u * (1.0f - v);
    const float w01 = (1.0f - u) * v;
    const float w11 = u * v;
    uvOut[0] = w00 * uvIn[0] + w10 * uvIn[2] + w01 * uvIn[4] + w11 * uvIn[6];
    uvOut[1] = w00 * uvIn[1] + w10 * uvIn[3] + w01 * uvIn[5] + w11 * uvIn[7];
}

void SliceUvQuad(const float uvIn[8], float u0, float v0, float u1, float v1, float uvOut[8]) {
    BilerpUv4(uvIn, u0, v0, &uvOut[0]);
    BilerpUv4(uvIn, u1, v0, &uvOut[2]);
    BilerpUv4(uvIn, u0, v1, &uvOut[4]);
    BilerpUv4(uvIn, u1, v1, &uvOut[6]);
}

bool GetShaderInfo(void* shader, bool* outCustom, uint16_t* outMaskPlanesOff, uint16_t* outShadowOffsetOff) {
    for (size_t i = 0; i < g_shaderCacheCount; ++i) {
        if (g_shaderCache[i].shader == shader) {
            *outCustom = g_shaderCache[i].isCustom;
            *outMaskPlanesOff = g_shaderCache[i].maskPlanesOff;
            *outShadowOffsetOff = g_shaderCache[i].shadowOffsetOff;
            return true;
        }
    }
    bool custom = false;
    uint16_t maskOff = 84;
    uint16_t shadowOff = 0;
    if (!SafeQueryShaderInfo(shader, &custom, &maskOff, &shadowOff)) {
        return false;
    }
    if (g_shaderCacheCount < kMaxShaderCache) {
        g_shaderCache[g_shaderCacheCount++] = {shader, custom, maskOff, shadowOff};
    }
    *outCustom = custom;
    *outMaskPlanesOff = maskOff;
    *outShadowOffsetOff = shadowOff;
    return true;
}

bool ComputeRtNdcBounds(const void* rtPtr, float* outMinX, float* outMinY, float* outMaxX, float* outMaxY) {
    RtRenderable rt{};
    if (!SafeReadRtRenderable(rtPtr, &rt) || !rt.m_shader || !rt.m_paramData || rt.m_quadCount == 0) {
        return false;
    }

    bool isCustom = false;
    uint16_t maskPlanesOff = 84;
    uint16_t shadowOffsetOff = 0;
    if (!GetShaderInfo(rt.m_shader, &isCustom, &maskPlanesOff, &shadowOffsetOff) || isCustom) {
        return false;
    }

    uint16_t batchOff = 0, batchSize = 0, vertOff = 0, vertStride = 0;
    if (!SafeReadShaderLayout(rt.m_shader, &batchOff, &batchSize, &vertOff, &vertStride)) {
        return false;
    }
    if (batchSize < 64 || batchSize > 512) {
        return false;
    }
    if (vertStride != 48 && vertStride != 52 && vertStride != 72 && vertStride != 80 && vertStride != 96) {
        return false;
    }

    const size_t totalSrcBytes = std::max(
        static_cast<size_t>(batchOff) + batchSize,
        static_cast<size_t>(vertOff) + static_cast<size_t>(rt.m_quadCount) * vertStride);
    if (totalSrcBytes > 65536) {
        return false;
    }

    thread_local std::vector<uint8_t> tls_boundsCopy;
    tls_boundsCopy.resize(totalSrcBytes);
    if (!SafeCopyParamBytes(rt.m_paramData, totalSrcBytes, tls_boundsCopy.data())) {
        return false;
    }

    const uint8_t* srcBatch = tls_boundsCopy.data() + batchOff;
    const uint8_t* srcVerts = tls_boundsCopy.data() + vertOff;

    Mat4 origM{};
    std::memcpy(&origM, srcBatch, sizeof(Mat4));

    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    bool anyValid = false;
    for (uint16_t q = 0; q < rt.m_quadCount; ++q) {
        const float* vf = reinterpret_cast<const float*>(srcVerts + static_cast<size_t>(q) * vertStride);
        if (vertStride == 72) {
            for (int c = 0; c < 4; ++c) {
                float nx = 0.0f, ny = 0.0f;
                if (TransformPointToNdc(origM, vf[c * 2 + 0], vf[c * 2 + 1], &nx, &ny)) {
                    minX = std::min(minX, nx);
                    minY = std::min(minY, ny);
                    maxX = std::max(maxX, nx);
                    maxY = std::max(maxY, ny);
                    anyValid = true;
                }
            }
        } else {
            const float px = vf[0], py = vf[1], dx = vf[2], dy = vf[3];
            for (int c = 0; c < 4; ++c) {
                const float ux = (c & 1) ? 1.0f : 0.0f;
                const float vy = (c & 2) ? 1.0f : 0.0f;
                float nx = 0.0f, ny = 0.0f;
                if (TransformPointToNdc(origM, px + ux * dx, py + vy * dy, &nx, &ny)) {
                    minX = std::min(minX, nx);
                    minY = std::min(minY, ny);
                    maxX = std::max(maxX, nx);
                    maxY = std::max(maxY, ny);
                    anyValid = true;
                }
            }
        }
    }
    if (!anyValid) return false;
    *outMinX = minX;
    *outMinY = minY;
    *outMaxX = maxX;
    *outMaxY = maxY;
    return true;
}

bool EmitFakeRt(uint64_t sortKey, const RtRenderable& tmpl,
                const uint8_t* batchBytes, uint16_t batchOff, uint16_t batchSize,
                const uint8_t* vertBytes, uint16_t vertOff, uint16_t vertStride) {
    const size_t endBatch = static_cast<size_t>(batchOff) + batchSize;
    const size_t endVert  = static_cast<size_t>(vertOff) + vertStride;
    const size_t totalBytes = (endBatch > endVert) ? endBatch : endVert;

    if (g_scratch.fakeRts.size() >= kMaxScratchRts ||
        g_scratch.paramArena.size() + totalBytes > kMaxScratchBytes) {
        return false;
    }

    const size_t arenaOff = g_scratch.paramArena.size();
    g_scratch.paramArena.resize(arenaOff + totalBytes, 0);
    uint8_t* paramBase = g_scratch.paramArena.data() + arenaOff;
    std::memcpy(paramBase + batchOff, batchBytes, batchSize);
    std::memcpy(paramBase + vertOff, vertBytes, vertStride);

    RtRenderable fake = tmpl;
    fake.m_paramData = paramBase;
    fake.m_quadCount = 1;
    g_scratch.fakeRts.push_back(fake);
    g_scratch.keys.push_back(sortKey);
    g_scratch.rts.push_back(&g_scratch.fakeRts.back());
    return true;
}

bool ProcessTaggedRt(uint64_t sortKey, void* rtPtr, HudCurveMode mode, float s,
                     float aspect, float pinX, float pinY, bool hasGroupCx, float groupCx) {
    RtRenderable rt{};
    if (!SafeReadRtRenderable(rtPtr, &rt) || !rt.m_shader || !rt.m_paramData || rt.m_quadCount == 0) {
        return false;
    }

    bool isCustom = false;
    uint16_t maskPlanesOff = 84;
    uint16_t shadowOffsetOff = 0;
    if (!GetShaderInfo(rt.m_shader, &isCustom, &maskPlanesOff, &shadowOffsetOff) || isCustom) {
        return false;
    }

    uint16_t batchOff = 0, batchSize = 0, vertOff = 0, vertStride = 0;
    if (!SafeReadShaderLayout(rt.m_shader, &batchOff, &batchSize, &vertOff, &vertStride)) {
        return false;
    }
    if (batchSize < 64 || batchSize > 512) {
        return false;
    }
    if (vertStride != 48 && vertStride != 52 && vertStride != 72 && vertStride != 80 && vertStride != 96) {
        return false;
    }

    const size_t totalSrcBytes = std::max(
        static_cast<size_t>(batchOff) + batchSize,
        static_cast<size_t>(vertOff) + static_cast<size_t>(rt.m_quadCount) * vertStride);
    if (totalSrcBytes > 65536) {
        return false;
    }

    // Copy source param buffer once into a small stack/scratch staging buffer so all reads are SEH-safe.
    thread_local std::vector<uint8_t> tls_srcCopy;
    tls_srcCopy.resize(totalSrcBytes);
    if (!SafeCopyParamBytes(rt.m_paramData, totalSrcBytes, tls_srcCopy.data())) {
        return false;
    }

    const uint8_t* srcBatch = tls_srcCopy.data() + batchOff;
    const uint8_t* srcVerts = tls_srcCopy.data() + vertOff;

    Mat4 origM{};
    std::memcpy(&origM, srcBatch, sizeof(Mat4));
    const Mat3 origM3 = ExtractXyW3(origM);
    const bool hasMask = (sortKey & kSortKeyMaskFlag) != 0;

    if (mode == HUD_CURVE_ANGLED) {
        float cx = 0.0f;
        if (hasGroupCx) {
            cx = groupCx;
        } else {
            float minX = 1e9f, maxX = -1e9f;
            bool anyValid = false;
            for (uint16_t q = 0; q < rt.m_quadCount; ++q) {
                const float* vf = reinterpret_cast<const float*>(srcVerts + static_cast<size_t>(q) * vertStride);
                if (vertStride == 72) {
                    for (int c = 0; c < 4; ++c) {
                        float nx = 0.0f, ny = 0.0f;
                        if (TransformPointToNdc(origM, vf[c * 2 + 0], vf[c * 2 + 1], &nx, &ny)) {
                            minX = std::min(minX, nx);
                            maxX = std::max(maxX, nx);
                            anyValid = true;
                        }
                    }
                } else {
                    const float px = vf[0], py = vf[1], dx = vf[2], dy = vf[3];
                    for (int c = 0; c < 4; ++c) {
                        const float ux = (c & 1) ? 1.0f : 0.0f;
                        const float vy = (c & 2) ? 1.0f : 0.0f;
                        float nx = 0.0f, ny = 0.0f;
                        if (TransformPointToNdc(origM, px + ux * dx, py + vy * dy, &nx, &ny)) {
                            minX = std::min(minX, nx);
                            maxX = std::max(maxX, nx);
                            anyValid = true;
                        }
                    }
                }
            }
            if (!anyValid) return false;
            cx = 0.5f * (minX + maxX);
        }
        const float absCx = std::fabs(cx);
        if (absCx <= 0.15f) {
            return false; // Center widgets stay flat
        }

        const float t = std::clamp((absCx - 0.15f) / 0.23f, 0.0f, 1.0f);
        const float yaw = 0.44f * s * t;
        const float sign = (cx < 0.0f) ? -1.0f : 1.0f;
        const float xPivot = sign * pinX;
        const float dCam = 2.6f;
        const float c = std::cos(yaw);
        const float sn = std::sin(yaw);
        const float kw = -sign * aspect * sn;

        const Mat4 pAngled = {{
            dCam * c, 0.0f, 0.0f, dCam * xPivot * (1.0f - c),
            0.0f,     dCam, 0.0f, 0.0f,
            0.0f,     0.0f, 0.0f, 0.0f,
            kw,       0.0f, 0.0f, dCam - kw * xPivot
        }};
        Mat4 newM{};
        MulMat4(pAngled, origM, &newM);
        newM.m[8] = newM.m[9] = newM.m[10] = newM.m[11] = 0.0f;

        if (g_scratch.fakeRts.size() >= kMaxScratchRts ||
            g_scratch.paramArena.size() + totalSrcBytes > kMaxScratchBytes) {
            return false;
        }
        const size_t arenaOff = g_scratch.paramArena.size();
        g_scratch.paramArena.resize(arenaOff + totalSrcBytes);
        uint8_t* dstParam = g_scratch.paramArena.data() + arenaOff;
        std::memcpy(dstParam, tls_srcCopy.data(), totalSrcBytes);
        std::memcpy(dstParam + batchOff, &newM, sizeof(Mat4));
        if (hasMask) {
            TransformMaskPlanes(dstParam + batchOff, maskPlanesOff, batchSize, ExtractXyW3(pAngled));
        }

        RtRenderable fake = rt;
        fake.m_paramData = dstParam;
        g_scratch.fakeRts.push_back(fake);
        g_scratch.keys.push_back(sortKey);
        g_scratch.rts.push_back(&g_scratch.fakeRts.back());
        return true;
    }

    // Spherical (FM5) & Visor (HD2)
    const size_t savedKeysSize = g_scratch.keys.size();
    const size_t savedRtsSize  = g_scratch.rts.size();
    const size_t savedFakeSize = g_scratch.fakeRts.size();
    const size_t savedArenaSize = g_scratch.paramArena.size();

    thread_local std::vector<uint8_t> tls_batchWork;
    tls_batchWork.resize(batchSize);
    thread_local std::vector<uint8_t> tls_vertWork;
    tls_vertWork.resize(vertStride);

    for (uint16_t q = 0; q < rt.m_quadCount; ++q) {
        const uint8_t* srcV = srcVerts + static_cast<size_t>(q) * vertStride;
        const float* vf = reinterpret_cast<const float*>(srcV);

        if (vertStride == 72) {
            // float2 position[4] at +0; emit 1 quad via exact 4-corner homography delta
            float p[4][2]{}, wq[4][2]{};
            bool ok = true;
            for (int c = 0; c < 4; ++c) {
                if (!TransformPointToNdc(origM, vf[c * 2 + 0], vf[c * 2 + 1], &p[c][0], &p[c][1])) {
                    ok = false;
                    break;
                }
                WarpNdc(p[c][0], p[c][1], mode, s, aspect, pinX, pinY, &wq[c][0], &wq[c][1]);
            }
            if (!ok) continue;

            Mat3 delta{};
            if (!SolveQuadToQuadHomography(p[0], p[1], p[2], p[3], wq[0], wq[1], wq[2], wq[3], &delta)) {
                continue;
            }
            Mat3 newM3{};
            MulMat3(delta, origM3, &newM3);
            Mat4 newM{};
            WriteMat3ToMat4(newM3, &newM);

            std::memcpy(tls_batchWork.data(), srcBatch, batchSize);
            std::memcpy(tls_batchWork.data(), &newM, sizeof(Mat4));
            if (hasMask) {
                TransformMaskPlanes(tls_batchWork.data(), maskPlanesOff, batchSize, delta);
            }
            std::memcpy(tls_vertWork.data(), srcV, vertStride);
            if (!EmitFakeRt(sortKey, rt, tls_batchWork.data(), batchOff, batchSize,
                            tls_vertWork.data(), vertOff, vertStride)) {
                goto rollback;
            }
            continue;
        }

        const float posX = vf[0], posY = vf[1], dimX = vf[2], dimY = vf[3];
        if (std::fabs(dimX) < 1e-5f || std::fabs(dimY) < 1e-5f) {
            // Degenerate zero-area quad: pass through untouched
            std::memcpy(tls_batchWork.data(), srcBatch, batchSize);
            std::memcpy(tls_vertWork.data(), srcV, vertStride);
            if (!EmitFakeRt(sortKey, rt, tls_batchWork.data(), batchOff, batchSize,
                            tls_vertWork.data(), vertOff, vertStride)) {
                goto rollback;
            }
            continue;
        }

        float cNdc[4][2]{};
        bool ok = true;
        for (int c = 0; c < 4; ++c) {
            const float ux = (c & 1) ? 1.0f : 0.0f;
            const float vy = (c & 2) ? 1.0f : 0.0f;
            if (!TransformPointToNdc(origM, posX + ux * dimX, posY + vy * dimY, &cNdc[c][0], &cNdc[c][1])) {
                ok = false;
                break;
            }
        }
        if (!ok) continue;

        const float spanX = std::max({
            std::fabs(cNdc[1][0] - cNdc[0][0]),
            std::fabs(cNdc[3][0] - cNdc[2][0]),
            std::fabs(cNdc[2][0] - cNdc[0][0]),
            std::fabs(cNdc[3][0] - cNdc[1][0])
        });
        const float spanY = std::max({
            std::fabs(cNdc[2][1] - cNdc[0][1]),
            std::fabs(cNdc[3][1] - cNdc[1][1]),
            std::fabs(cNdc[1][1] - cNdc[0][1]),
            std::fabs(cNdc[3][1] - cNdc[2][1])
        });

        int nx = std::clamp(static_cast<int>(std::ceil(spanX / 0.08f)), 1, 24);
        int ny = (mode == HUD_CURVE_VISOR)
            ? 1
            : std::clamp(static_cast<int>(std::ceil(spanY / 0.10f)), 1, 10);
        if (vertStride == 80 || vertStride == 96) {
            nx = std::max(nx, 8);
            ny = (mode == HUD_CURVE_VISOR) ? 1 : std::max(ny, 8);
        }

        const float* uvIn = vf + 4; // float2 uv[4] at +16
        const float* mmUvIn = (vertStride == 80 || vertStride == 96) ? (vf + 12) : nullptr; // +48

        for (int iy = 0; iy < ny; ++iy) {
            const float v0 = static_cast<float>(iy) / static_cast<float>(ny);
            const float v1 = static_cast<float>(iy + 1) / static_cast<float>(ny);
            for (int ix = 0; ix < nx; ++ix) {
                const float u0 = static_cast<float>(ix) / static_cast<float>(nx);
                const float u1 = static_cast<float>(ix + 1) / static_cast<float>(nx);

                const float subPosX = posX + u0 * dimX;
                const float subPosY = posY + v0 * dimY;
                const float subDimX = dimX / static_cast<float>(nx);
                const float subDimY = dimY / static_cast<float>(ny);

                float pSub[4][2]{}, qSub[4][2]{};
                bool subOk = true;
                for (int c = 0; c < 4; ++c) {
                    const float lx = subPosX + ((c & 1) ? subDimX : 0.0f);
                    const float ly = subPosY + ((c & 2) ? subDimY : 0.0f);
                    if (!TransformPointToNdc(origM, lx, ly, &pSub[c][0], &pSub[c][1])) {
                        subOk = false;
                        break;
                    }
                    WarpNdc(pSub[c][0], pSub[c][1], mode, s, aspect, pinX, pinY, &qSub[c][0], &qSub[c][1]);
                }
                if (!subOk) continue;

                Mat3 hUnit{};
                SolveUnitSquareHomography(qSub[0], qSub[1], qSub[2], qSub[3], &hUnit);

                const Mat3 invSubRect = {{
                    1.0f / subDimX, 0.0f,           -subPosX / subDimX,
                    0.0f,           1.0f / subDimY, -subPosY / subDimY,
                    0.0f,           0.0f,            1.0f
                }};
                Mat3 hLocal3{};
                MulMat3(hUnit, invSubRect, &hLocal3);

                Mat4 newM{};
                WriteMat3ToMat4(hLocal3, &newM);

                std::memcpy(tls_batchWork.data(), srcBatch, batchSize);
                std::memcpy(tls_batchWork.data(), &newM, sizeof(Mat4));
                if (hasMask) {
                    const Mat3 subRect = {{
                        subDimX, 0.0f,    subPosX,
                        0.0f,    subDimY, subPosY,
                        0.0f,    0.0f,    1.0f
                    }};
                    Mat3 pUnwarpedUnit{}, pUnwarpedInv{}, delta{};
                    MulMat3(origM3, subRect, &pUnwarpedUnit);
                    if (InvertMat3(pUnwarpedUnit, &pUnwarpedInv)) {
                        MulMat3(hUnit, pUnwarpedInv, &delta);
                        TransformMaskPlanes(tls_batchWork.data(), maskPlanesOff, batchSize, delta);
                    }
                }
                if (shadowOffsetOff != 0 && static_cast<size_t>(shadowOffsetOff) + 16 <= batchSize) {
                    // alpha_blending_shadow VS expands positions and shifts UVs by shadowOffset.
                    // Clear subdivided axes so interior strips do not overlap or truncate UVs.
                    auto* shadowOff = reinterpret_cast<float*>(tls_batchWork.data() + shadowOffsetOff);
                    if (nx > 1) {
                        shadowOff[0] = 0.0f;
                        shadowOff[2] = 0.0f;
                    }
                    if (ny > 1) {
                        shadowOff[1] = 0.0f;
                        shadowOff[3] = 0.0f;
                    }
                }

                std::memcpy(tls_vertWork.data(), srcV, vertStride);
                float* dstVf = reinterpret_cast<float*>(tls_vertWork.data());
                dstVf[0] = subPosX;
                dstVf[1] = subPosY;
                dstVf[2] = subDimX;
                dstVf[3] = subDimY;
                SliceUvQuad(uvIn, u0, v0, u1, v1, dstVf + 4);
                if (mmUvIn) {
                    SliceUvQuad(mmUvIn, u0, v0, u1, v1, dstVf + 12);
                }

                if (!EmitFakeRt(sortKey, rt, tls_batchWork.data(), batchOff, batchSize,
                                tls_vertWork.data(), vertOff, vertStride)) {
                    goto rollback;
                }
            }
        }
    }

    return true;

rollback:
    g_scratch.keys.resize(savedKeysSize);
    g_scratch.rts.resize(savedRtsSize);
    g_scratch.fakeRts.resize(savedFakeSize);
    g_scratch.paramArena.resize(savedArenaSize);
    return false;
}

// ---- Hook Callbacks ----

void Hook_NeCmuiGenerator_Generate(void* gen, void* cmdList, void* a3, void* renderCtx);
void* Hook_NeCmuiGenerator_Dtor(void* gen, uint32_t flags);

void EnsureGeneratorHooked(void* gen) {
    if (!gen) return;
    std::lock_guard<std::mutex> lk(g_genMutex);
    for (auto& g : g_hookedGenerators) {
        if (g.gen == gen) return;
    }
    void* origVt = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(gen), &origVt) || !origVt) return;
    for (auto& g : g_hookedGenerators) {
        if (!g.gen) {
            if (!SafeCloneVtable(origVt, g.cloneVt.data(), kGeneratorVtableSlots)) return;
            g.gen = gen;
            g.origVtable = origVt;
            g.cloneVt[kGeneratorSlotDtor]     = reinterpret_cast<void*>(&Hook_NeCmuiGenerator_Dtor);
            g.cloneVt[kGeneratorSlotGenerate] = reinterpret_cast<void*>(&Hook_NeCmuiGenerator_Generate);
            SafeWritePtr(reinterpret_cast<uintptr_t>(gen), g.cloneVt.data());
            LogInfo("[HUDCurve] Hooked NeCMUIGenerator=%p (origVt=%p)", gen, origVt);
            return;
        }
    }
}

// Caller must hold g_hudSetMutex.
void RebuildActiveHudRtsLocked(HookedGenerator& g) {
    g.activeHudRts.clear();
    g.activeHudRts.reserve(g.hudRts[0].size() + g.hudRts[1].size());
    g.activeHudRts.insert(g.activeHudRts.end(), g.hudRts[0].begin(), g.hudRts[0].end());
    g.activeHudRts.insert(g.activeHudRts.end(), g.hudRts[1].begin(), g.hudRts[1].end());
    std::sort(g.activeHudRts.begin(), g.activeHudRts.end());
    g.activeHudRts.erase(std::unique(g.activeHudRts.begin(), g.activeHudRts.end()), g.activeHudRts.end());
}

void* Hook_NeCmuiGenerator_Dtor(void* gen, uint32_t flags) {
    void* origVt = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_genMutex);
        for (auto& g : g_hookedGenerators) {
            if (g.gen == gen) {
                origVt = g.origVtable;
                SafeWritePtr(reinterpret_cast<uintptr_t>(gen), origVt);
                g.gen = nullptr;
                g.origVtable = nullptr;
                {
                    std::lock_guard<std::mutex> hlk(g_hudSetMutex);
                    g.hudRts[0].clear();
                    g.hudRts[1].clear();
                    g.activeHudRts.clear();
                }
                break;
            }
        }
    }
    if (origVt) {
        auto fn = reinterpret_cast<FnGeneratorDtor>(reinterpret_cast<void**>(origVt)[kGeneratorSlotDtor]);
        if (fn) return fn(gen, flags);
    }
    return gen;
}

void Hook_NeCmuiGenerator_Generate(void* gen, void* cmdList, void* a3, void* renderCtx) {
    void* origVt = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_genMutex);
        for (const auto& g : g_hookedGenerators) {
            if (g.gen == gen) {
                origVt = g.origVtable;
                break;
            }
        }
    }
    if (!origVt) return;
    auto fnOrig = reinterpret_cast<FnGeneratorGen>(reinterpret_cast<void**>(origVt)[kGeneratorSlotGenerate]);

    const HudCurveMode mode = static_cast<HudCurveMode>(g_liveCurveMode.load(std::memory_order_relaxed));
    const float s = std::clamp(g_liveCurveStrength.load(std::memory_order_relaxed) * 0.01f, 0.0f, 1.0f);
    if (mode == HUD_CURVE_OFF || s <= 0.001f) {
        fnOrig(gen, cmdList, a3, renderCtx);
        return;
    }

    std::lock_guard<std::mutex> genLock(g_generateMutex);

    thread_local std::vector<void*> tls_hudSet;
    tls_hudSet.clear();
    {
        std::lock_guard<std::mutex> lk(g_hudSetMutex);
        for (const auto& g : g_hookedGenerators) {
            if (g.gen == gen) {
                tls_hudSet = g.activeHudRts;
                break;
            }
        }
    }
    if (tls_hudSet.empty()) {
        fnOrig(gen, cmdList, a3, renderCtx);
        return;
    }

    float aspect = 16.0f / 9.0f;
    SafeReadViewportAspect(gen, &aspect);
    const float pinX = std::clamp(g_livePinX.load(std::memory_order_relaxed), 0.50f, 1.0f);
    const float pinY = std::clamp(g_livePinY.load(std::memory_order_relaxed), 0.50f, 1.0f);

    uint32_t readIdx = 0;
    void* keysVec = nullptr;
    void* rtsVec  = nullptr;
    uint64_t* origKeysBegin = nullptr;
    uint64_t* origKeysEnd   = nullptr;
    uint64_t* origRtsBegin  = nullptr;
    uint64_t* origRtsEnd    = nullptr;
    ptrdiff_t countKeys = 0;
    ptrdiff_t countRts  = 0;

    bool validVecs = false;
    size_t modified = 0;

    struct AngledNode {
        ptrdiff_t rtIdx;
        float minX, minY, maxX, maxY;
        int parent;
        bool mergeable;
    };
    thread_local std::vector<AngledNode> tls_angledNodes;
    thread_local std::vector<float> tls_compMinX;
    thread_local std::vector<float> tls_compMaxX;

    for (int attempt = 0; attempt < 2; ++attempt) {
        validVecs = false;
        modified = 0;

        for (int retry = 0; retry < 128; ++retry) {
            uint32_t readIdxRaw = 0;
            if (!SafeReadU32(reinterpret_cast<uintptr_t>(gen) + kOffGenReadIdx, &readIdxRaw)) {
                break;
            }
            readIdx = readIdxRaw & 1u;
            if (!SafeReadPtr(reinterpret_cast<uintptr_t>(gen) + kOffGenSortKeysBase + readIdx * 8, &keysVec) ||
                !SafeReadPtr(reinterpret_cast<uintptr_t>(gen) + kOffGenRtVecsBase  + readIdx * 8, &rtsVec) ||
                !keysVec || !rtsVec) {
                break;
            }
            if (!SafeReadVecPointers(keysVec, &origKeysBegin, &origKeysEnd) ||
                !SafeReadVecPointers(rtsVec,  &origRtsBegin,  &origRtsEnd)) {
                break;
            }
            countKeys = origKeysEnd - origKeysBegin;
            countRts  = origRtsEnd - origRtsBegin;
            if (countKeys > 0 && countKeys == countRts) {
                validVecs = true;
                break;
            }
            _mm_pause();
        }
        if (!validVecs) {
            fnOrig(gen, cmdList, a3, renderCtx);
            return;
        }

        if (mode == HUD_CURVE_ANGLED) {
            tls_angledNodes.clear();
            for (ptrdiff_t i = 0; i < countRts; ++i) {
                void* rtPtr = reinterpret_cast<void*>(static_cast<uintptr_t>(origRtsBegin[i]));
                if (rtPtr && std::binary_search(tls_hudSet.begin(), tls_hudSet.end(), rtPtr)) {
                    float mnX = 0.0f, mnY = 0.0f, mxX = 0.0f, mxY = 0.0f;
                    if (ComputeRtNdcBounds(rtPtr, &mnX, &mnY, &mxX, &mxY)) {
                        const int idx = static_cast<int>(tls_angledNodes.size());
                        const bool mergeable = ((mxX - mnX) <= 1.65f && (mxY - mnY) <= 1.65f);
                        tls_angledNodes.push_back({i, mnX, mnY, mxX, mxY, idx, mergeable});
                    }
                }
            }
            const int nodeCount = static_cast<int>(tls_angledNodes.size());
            auto dsuFind = [](int x) {
                int root = x;
                while (tls_angledNodes[root].parent != root) {
                    root = tls_angledNodes[root].parent;
                }
                while (tls_angledNodes[x].parent != root) {
                    int next = tls_angledNodes[x].parent;
                    tls_angledNodes[x].parent = root;
                    x = next;
                }
                return root;
            };
            constexpr float kPadX = 0.020f;
            constexpr float kPadY = 0.008f; // Strictly < 10px (0.0185 NDC) message stack spacing
            for (int a = 0; a < nodeCount; ++a) {
                const auto& na = tls_angledNodes[a];
                if (!na.mergeable) continue;
                for (int b = a + 1; b < nodeCount; ++b) {
                    const auto& nb = tls_angledNodes[b];
                    if (!nb.mergeable) continue;
                    if (na.minX - kPadX <= nb.maxX && nb.minX - kPadX <= na.maxX &&
                        na.minY - kPadY <= nb.maxY && nb.minY - kPadY <= na.maxY) {
                        const int ra = dsuFind(a);
                        const int rb = dsuFind(b);
                        if (ra != rb) {
                            tls_angledNodes[rb].parent = ra;
                        }
                    }
                }
            }
            tls_compMinX.assign(nodeCount, 1e9f);
            tls_compMaxX.assign(nodeCount, -1e9f);
            for (int a = 0; a < nodeCount; ++a) {
                const int r = dsuFind(a);
                tls_compMinX[r] = std::min(tls_compMinX[r], tls_angledNodes[a].minX);
                tls_compMaxX[r] = std::max(tls_compMaxX[r], tls_angledNodes[a].maxX);
            }
        }

        g_scratch.Reset();
        size_t angledCursor = 0;
        for (ptrdiff_t i = 0; i < countRts; ++i) {
            const uint64_t key = origKeysBegin[i];
            void* rtPtr = reinterpret_cast<void*>(static_cast<uintptr_t>(origRtsBegin[i]));
            if (rtPtr && std::binary_search(tls_hudSet.begin(), tls_hudSet.end(), rtPtr)) {
                bool hasGroupCx = false;
                float groupCx = 0.0f;
                if (mode == HUD_CURVE_ANGLED) {
                    while (angledCursor < tls_angledNodes.size() && tls_angledNodes[angledCursor].rtIdx < i) {
                        ++angledCursor;
                    }
                    if (angledCursor < tls_angledNodes.size() && tls_angledNodes[angledCursor].rtIdx == i) {
                        int r = static_cast<int>(angledCursor);
                        while (tls_angledNodes[r].parent != r) {
                            r = tls_angledNodes[r].parent;
                        }
                        groupCx = 0.5f * (tls_compMinX[r] + tls_compMaxX[r]);
                        hasGroupCx = true;
                        ++angledCursor;
                    }
                }
                if (ProcessTaggedRt(key, rtPtr, mode, s, aspect, pinX, pinY, hasGroupCx, groupCx)) {
                    ++modified;
                    continue;
                }
            }
            g_scratch.keys.push_back(key);
            g_scratch.rts.push_back(rtPtr);
        }

        uint32_t readIdxRawNow = 0;
        if (SafeReadU32(reinterpret_cast<uintptr_t>(gen) + kOffGenReadIdx, &readIdxRawNow) &&
            (readIdxRawNow & 1u) != readIdx) {
            continue;
        }
        break;
    }

    if (modified == 0 || g_scratch.keys.empty()) {
        fnOrig(gen, cmdList, a3, renderCtx);
        return;
    }

    void* newKeysBegin = g_scratch.keys.data();
    void* newKeysEnd   = g_scratch.keys.data() + g_scratch.keys.size();
    void* newRtsBegin  = g_scratch.rts.data();
    void* newRtsEnd    = g_scratch.rts.data() + g_scratch.rts.size();

    if (SafeWriteVecPointers(keysVec, newKeysBegin, newKeysEnd) &&
        SafeWriteVecPointers(rtsVec,  newRtsBegin,  newRtsEnd)) {
        fnOrig(gen, cmdList, a3, renderCtx);

        SafeWriteVecPointers(keysVec, origKeysBegin, origKeysEnd);
        SafeWriteVecPointers(rtsVec,  origRtsBegin,  origRtsEnd);
    } else {
        SafeWriteVecPointers(keysVec, origKeysBegin, origKeysEnd);
        SafeWriteVecPointers(rtsVec,  origRtsBegin,  origRtsEnd);
        fnOrig(gen, cmdList, a3, renderCtx);
    }
}

void Hook_NeCmuiRenderer_Dtor(void* renderer) {
    void* origVt = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_rendererMutex);
        for (auto& r : g_hookedRenderers) {
            if (r.renderer == renderer) {
                origVt = r.origVtable;
                SafeWritePtr(reinterpret_cast<uintptr_t>(renderer), origVt);
                r.renderer = nullptr;
                r.origVtable = nullptr;
                r.pendingRenderables.clear();
                break;
            }
        }
    }
    if (origVt) {
        auto fn = reinterpret_cast<FnRendererDtor>(reinterpret_cast<void**>(origVt)[kRendererSlotDtor]);
        if (fn) fn(renderer);
    }
}

void Hook_NeCmuiRenderer_Clear(void* renderer) {
    void* origVt = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_rendererMutex);
        for (auto& r : g_hookedRenderers) {
            if (r.renderer == renderer) {
                origVt = r.origVtable;
                r.pendingRenderables.clear();
                break;
            }
        }
    }
    if (origVt) {
        auto fn = reinterpret_cast<FnRendererClear>(reinterpret_cast<void**>(origVt)[kRendererSlotClear]);
        if (fn) fn(renderer);
    }
}

void Hook_NeCmuiRenderer_Flush(void* renderer) {
    void* origVt = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_rendererMutex);
        for (const auto& r : g_hookedRenderers) {
            if (r.renderer == renderer) {
                origVt = r.origVtable;
                break;
            }
        }
    }

    uint8_t active = 0;
    void* proxy = nullptr;
    uint8_t proxyActive = 0;
    void* gen = nullptr;
    uint32_t writeIdxRaw = 0;
    std::vector<PendingRenderableEntry> pending;
    bool hasValidGen = false;
    uint32_t writeIdx = 0;

    if (SafeReadU8(reinterpret_cast<uintptr_t>(renderer) + kOffRendererActive, &active) && active != 0 &&
        SafeReadPtr(reinterpret_cast<uintptr_t>(renderer) + kOffRendererProxy, &proxy) && proxy &&
        SafeReadU8(reinterpret_cast<uintptr_t>(proxy) + kOffProxyActive, &proxyActive) && proxyActive != 0 &&
        SafeReadPtr(reinterpret_cast<uintptr_t>(proxy) + kOffProxyGen, &gen) && gen &&
        SafeReadU32(reinterpret_cast<uintptr_t>(gen) + kOffGenWriteIdx, &writeIdxRaw)) {
        hasValidGen = true;
        writeIdx = writeIdxRaw & 1u;

        {
            std::lock_guard<std::mutex> lk(g_rendererMutex);
            for (auto& r : g_hookedRenderers) {
                if (r.renderer == renderer) {
                    pending.swap(r.pendingRenderables);
                    break;
                }
            }
        }

        if (!pending.empty()) {
            std::vector<void*> freshHudRts;
            freshHudRts.reserve(pending.size() * 2);
            for (const auto& entry : pending) {
                if (entry.submitRtPtr) {
                    freshHudRts.push_back(entry.submitRtPtr);
                }
                if (entry.renderableSec) {
                    void* freshRt = nullptr;
                    if (SafeReadPtr(reinterpret_cast<uintptr_t>(entry.renderableSec) + kOffRenderableSecRt, &freshRt) && freshRt) {
                        freshHudRts.push_back(freshRt);
                    }
                }
            }
            std::sort(freshHudRts.begin(), freshHudRts.end());
            freshHudRts.erase(std::unique(freshHudRts.begin(), freshHudRts.end()), freshHudRts.end());

            EnsureGeneratorHooked(gen);

            if (!freshHudRts.empty()) {
                std::lock_guard<std::mutex> lk(g_hudSetMutex);
                for (auto& g : g_hookedGenerators) {
                    if (g.gen == gen) {
                        g.hudRts[writeIdx] = std::move(freshHudRts);
                        RebuildActiveHudRtsLocked(g);
                        break;
                    }
                }
            }
        }
    }

    if (origVt) {
        auto fn = reinterpret_cast<FnRendererFlush>(reinterpret_cast<void**>(origVt)[kRendererSlotFlush]);
        if (fn) fn(renderer);
    }

    if (hasValidGen && !pending.empty()) {
        std::vector<void*> postHudRts;
        postHudRts.reserve(pending.size());
        for (const auto& entry : pending) {
            if (entry.renderableSec) {
                void* postRt = nullptr;
                if (SafeReadPtr(reinterpret_cast<uintptr_t>(entry.renderableSec) + kOffRenderableSecRt, &postRt) && postRt) {
                    postHudRts.push_back(postRt);
                }
            }
        }
        if (!postHudRts.empty()) {
            std::lock_guard<std::mutex> lk(g_hudSetMutex);
            for (auto& g : g_hookedGenerators) {
                if (g.gen == gen) {
                    auto& dst = g.hudRts[writeIdx];
                    const size_t beforeSize = dst.size();
                    dst.insert(dst.end(), postHudRts.begin(), postHudRts.end());
                    std::sort(dst.begin(), dst.end());
                    dst.erase(std::unique(dst.begin(), dst.end()), dst.end());
                    if (dst.size() != beforeSize) {
                        RebuildActiveHudRtsLocked(g);
                    }
                    break;
                }
            }
        }
    }
}

template <size_t Slot>
void Hook_NeCmuiRenderer_Submit(void* renderer, void* renderable) {
    void* rtPtr = nullptr;
    const bool trackHud = (tls_inHudSubtree > 0 && renderable != nullptr);
    if (trackHud) {
        SafeReadPtr(reinterpret_cast<uintptr_t>(renderable) + kOffRenderableRt, &rtPtr);
    }
    void* origVt = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_rendererMutex);
        for (auto& r : g_hookedRenderers) {
            if (r.renderer == renderer) {
                origVt = r.origVtable;
                if (trackHud) {
                    r.pendingRenderables.push_back({
                        reinterpret_cast<uint8_t*>(renderable) + 8,
                        rtPtr
                    });
                }
                break;
            }
        }
    }
    if (origVt) {
        auto fn = reinterpret_cast<FnRendererSubmit>(reinterpret_cast<void**>(origVt)[Slot]);
        if (fn) fn(renderer, renderable);
    }
}

void EnsureRendererHooked(void* renderer) {
    if (!renderer) return;
    std::lock_guard<std::mutex> lk(g_rendererMutex);
    for (const auto& r : g_hookedRenderers) {
        if (r.renderer == renderer) return;
    }
    void* origVt = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(renderer), &origVt) || !origVt) return;

    const uintptr_t vtRva = reinterpret_cast<uintptr_t>(origVt) - g_exeBase;
    if (vtRva != kRvaNeCmuiRendererVTable &&
        vtRva != kRvaNeCmuiFxaaRendererVTable &&
        vtRva != kRvaNeCmuiOffscreenRendererVTable) {
        static bool s_loggedUnknownRenderer = false;
        if (!s_loggedUnknownRenderer) {
            s_loggedUnknownRenderer = true;
            LogWarn("[HUDCurve] Unrecognized NeCMUIRenderer vtable 0x%llX (rva=0x%llX)",
                    static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(origVt)),
                    static_cast<unsigned long long>(vtRva));
        }
        return;
    }

    for (auto& r : g_hookedRenderers) {
        if (!r.renderer) {
            if (!SafeCloneVtable(origVt, r.cloneVt.data(), kRendererVtableSlots)) return;
            r.renderer = renderer;
            r.origVtable = origVt;
            r.pendingRenderables.clear();
            r.cloneVt[kRendererSlotDtor]    = reinterpret_cast<void*>(&Hook_NeCmuiRenderer_Dtor);
            r.cloneVt[kRendererSlotFlush]   = reinterpret_cast<void*>(&Hook_NeCmuiRenderer_Flush);
            r.cloneVt[kRendererSlotClear]   = reinterpret_cast<void*>(&Hook_NeCmuiRenderer_Clear);
            r.cloneVt[kRendererSlotSubmit0] = reinterpret_cast<void*>(&Hook_NeCmuiRenderer_Submit<kRendererSlotSubmit0>);
            r.cloneVt[kRendererSlotSubmit1] = reinterpret_cast<void*>(&Hook_NeCmuiRenderer_Submit<kRendererSlotSubmit1>);
            r.cloneVt[kRendererSlotSubmit2] = reinterpret_cast<void*>(&Hook_NeCmuiRenderer_Submit<kRendererSlotSubmit2>);
            SafeWritePtr(reinterpret_cast<uintptr_t>(renderer), r.cloneVt.data());
            LogInfo("[HUDCurve] Hooked NeCMUIRenderer=%p (vtRva=0x%llX)", renderer, static_cast<unsigned long long>(vtRva));
            return;
        }
    }
}

void Hook_NullElem_Render(void* elem, void* renderer) {
    int delta = 0;
    void* origVt = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_elemHookMutex);
        for (const auto& h : g_hookedElems) {
            if (h.elem == elem) {
                delta = h.delta;
                origVt = h.origVtable;
                break;
            }
        }
    }
    if (delta > 0 && renderer) {
        EnsureRendererHooked(renderer);
    }
    tls_inHudSubtree += delta;
    if (origVt) {
        auto fn = reinterpret_cast<FnNullElemRender>(reinterpret_cast<void**>(origVt)[kNullElemSlotRender]);
        if (fn) fn(elem, renderer);
    } else if (g_exeBase != 0) {
        reinterpret_cast<FnNullElemRender>(g_exeBase + kRvaNullElementRender)(elem, renderer);
    }
    tls_inHudSubtree -= delta;
}

void* Hook_NullElem_Dtor(void* elem, uint32_t flags) {
    void* origVt = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_elemHookMutex);
        for (auto& h : g_hookedElems) {
            if (h.elem == elem) {
                origVt = h.origVtable;
                SafeWritePtr(reinterpret_cast<uintptr_t>(elem), origVt);
                h = {};
                break;
            }
        }
    }
    if (origVt) {
        auto fn = reinterpret_cast<FnNullElemDtor>(reinterpret_cast<void**>(origVt)[kNullElemSlotDtor]);
        if (fn) return fn(elem, flags);
    }
    return elem;
}

void AttachElemHook(void* screen, void* elem, int delta) {
    if (!elem || g_exeBase == 0) return;
    std::lock_guard<std::mutex> lk(g_elemHookMutex);
    for (const auto& h : g_hookedElems) {
        if (h.elem == elem) return;
    }

    void* origVt = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(elem), &origVt) || !origVt) return;
    const uintptr_t origVtAddr = reinterpret_cast<uintptr_t>(origVt);
    const uintptr_t vtRva = origVtAddr - g_exeBase;
    if (delta > 0) {
        if (vtRva != kRvaNullElementVTable) {
            static bool s_loggedUnexpectedElem = false;
            if (!s_loggedUnexpectedElem) {
                s_loggedUnexpectedElem = true;
                LogWarn("[HUDCurve] Element %p uses vtable rva=0x%llX (expected NullElement 0x%llX)",
                        elem, static_cast<unsigned long long>(vtRva),
                        static_cast<unsigned long long>(kRvaNullElementVTable));
            }
            return;
        }
    } else {
        // Detached world-space overlays can be NullElement subclasses (e.g. 0x15570F8).
        if (origVtAddr < g_exeBase || origVtAddr >= g_exeBase + 0x20000000ull) {
            return;
        }
    }

    for (auto& h : g_hookedElems) {
        if (!h.elem) {
            if (!SafeCloneVtable(origVt, h.cloneVt.data(), kNullElemVtableSlots)) return;
            h.elem = elem;
            h.screen = screen;
            h.origVtable = origVt;
            h.delta = delta;
            h.cloneVt[kNullElemSlotDtor]   = reinterpret_cast<void*>(&Hook_NullElem_Dtor);
            h.cloneVt[kNullElemSlotRender] = reinterpret_cast<void*>(&Hook_NullElem_Render);
            SafeWritePtr(reinterpret_cast<uintptr_t>(elem), h.cloneVt.data());
            return;
        }
    }
}

} // namespace

void InitHudCurve(uintptr_t exeBase) {
    g_exeBase = exeBase;
    SyncHudCurveAtomicsFromSettings();
}

void SyncHudCurveAtomicsFromSettings() {
    const auto& cfg = GetSettings();
    g_liveCurveMode.store(static_cast<int>(cfg.hudCurveMode), std::memory_order_relaxed);
    g_liveCurveStrength.store(
        std::clamp(cfg.hudCurveStrengthPct, kHudCurveStrengthMin, kHudCurveStrengthMax),
        std::memory_order_relaxed);
    g_livePinX.store(
        std::clamp(cfg.hudLayout.safeZoneWidthPct * 0.01f, 0.50f, 1.0f),
        std::memory_order_relaxed);
    g_livePinY.store(
        std::clamp(cfg.hudLayout.safeZoneHeightPct * 0.01f, 0.50f, 1.0f),
        std::memory_order_relaxed);
}

void NotifyHudCurveModeChanged(HudCurveMode mode) {
    if (mode >= HUD_CURVE_COUNT) mode = HUD_CURVE_OFF;
    GetSettings().hudCurveMode = mode;
    g_liveCurveMode.store(static_cast<int>(mode), std::memory_order_relaxed);
}

void NotifyHudCurveStrengthChanged(float strengthPct) {
    const float clamped = std::clamp(strengthPct, kHudCurveStrengthMin, kHudCurveStrengthMax);
    GetSettings().hudCurveStrengthPct = clamped;
    g_liveCurveStrength.store(clamped, std::memory_order_relaxed);
}

void AttachHudCurveForScreen(void* screen, void* visCtrl, void* const* detachedElems, size_t detachedCount) {
    if (!screen || !visCtrl) return;
    const auto& cfg = GetSettings();
    g_livePinX.store(
        std::clamp(cfg.hudLayout.safeZoneWidthPct * 0.01f, 0.50f, 1.0f),
        std::memory_order_relaxed);
    g_livePinY.store(
        std::clamp(cfg.hudLayout.safeZoneHeightPct * 0.01f, 0.50f, 1.0f),
        std::memory_order_relaxed);
    AttachElemHook(screen, visCtrl, +1);
    for (size_t i = 0; i < detachedCount; ++i) {
        if (detachedElems && detachedElems[i]) {
            AttachElemHook(screen, detachedElems[i], -1);
        }
    }
}

void DetachHudCurveForScreen(void* screen) {
    if (!screen) return;
    bool anyElemRemaining = false;
    {
        std::lock_guard<std::mutex> lk(g_elemHookMutex);
        for (auto& h : g_hookedElems) {
            if (!h.elem) continue;
            if (h.screen == screen) {
                SafeWritePtr(reinterpret_cast<uintptr_t>(h.elem), h.origVtable);
                h = {};
            } else {
                anyElemRemaining = true;
            }
        }
    }
    if (!anyElemRemaining) {
        std::lock_guard<std::mutex> hlk(g_hudSetMutex);
        for (auto& g : g_hookedGenerators) {
            g.hudRts[0].clear();
            g.hudRts[1].clear();
            g.activeHudRts.clear();
        }
    }
}

} // namespace glmod
