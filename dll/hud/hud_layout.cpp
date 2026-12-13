#include "hud/hud_layout.h"
#include "hud/hud_element_align.h"
#include "hud/minimap_behavior.h"
#include "hud/minimap_circle.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace glmod {
namespace {

// Verified RVAs in GridLegends.exe (base 0x140000000)
constexpr uintptr_t kRvaFindChildById        = 0x008CE900;
constexpr uintptr_t kRvaUiSetOpacity         = 0x008DFE30; // UIElement::SetOpacity(elem, float)
constexpr uintptr_t kRvaElemLock             = 0x00906640; // EnterCriticalSection([elem + 0x2A0])
constexpr uintptr_t kRvaElemUnlock           = 0x00906950; // LeaveCriticalSection([elem + 0x2A0])
constexpr uintptr_t kRvaHudMinimapCtrlVTable = 0x014C6F60; // HudMinimapControl primary vtable (0x39FF4C)

// Control & HudMinimapControl offsets (verified in 0x8E5860, 0x3A0186, 0x3A0263, 0x3A312F, 0x3A3A49)
constexpr uintptr_t kOffControlChildrenBegin = 0x140;
constexpr uintptr_t kOffControlChildrenEnd   = 0x148;
constexpr uintptr_t kOffMinimapIconsElem     = 0x140; // UIElement* m_driverIconsElem (minimap_driver_icons)
constexpr uintptr_t kOffMinimapRadius        = 0x2E8; // float m_radius in world meters (vanilla = 300.0f)

// UIElement / TextElement offsets (cmui_kernel, verified in 0x8B9F75, 0x8D95B0, 0x8DFB60, 0x8E193E, 0x900280)
constexpr uintptr_t kOffElemParent           = 0x028;
constexpr uintptr_t kOffElemChildrenBegin    = 0x038;
constexpr uintptr_t kOffElemChildrenEnd      = 0x040;
constexpr uintptr_t kOffElemWidth            = 0x120; // float (-1.0f = auto-size)
constexpr uintptr_t kOffElemHeight           = 0x124; // float (-1.0f = auto-size)
constexpr uintptr_t kOffElemHAlign           = 0x128; // uint8_t: 0=left, 1=centre, 2=right, 3=stretch
constexpr uintptr_t kOffElemVAlign           = 0x129; // uint8_t: 0=top, 1=centre, 2=bottom, 3=stretch
constexpr uintptr_t kOffElemMarginTop        = 0x12C;
constexpr uintptr_t kOffElemMarginBottom     = 0x130;
constexpr uintptr_t kOffElemMarginLeft       = 0x134;
constexpr uintptr_t kOffElemMarginRight      = 0x138;
constexpr uintptr_t kOffElemIgnoreParentTf   = 0x158; // uint8_t: anchor to screen root rect + identity parent matrix
constexpr uintptr_t kOffElemScaleX           = 0x170;
constexpr uintptr_t kOffElemScaleY           = 0x174;
constexpr uintptr_t kOffElemPivotX           = 0x180;
constexpr uintptr_t kOffElemPivotY           = 0x184;
constexpr uintptr_t kOffElemTransformFlag    = 0x240; // bit 2 (0x04) = matrix dirty
constexpr uintptr_t kOffElemVisible          = 0x268; // uint8_t
constexpr uintptr_t kOffElemMutex            = 0x2A0;
constexpr uintptr_t kOffElemLayoutRect       = 0x2D8; // float4 (x, y, w, h) in 1080p UI space
constexpr uintptr_t kOffElemLayoutDirty      = 0x304; // uint8_t
constexpr uintptr_t kOffElemChildLayoutDirty = 0x305; // uint8_t
constexpr uintptr_t kOffElemSelfTfDirty      = 0x306; // uint8_t
constexpr uintptr_t kOffElemChildTfDirty     = 0x307; // uint8_t

constexpr float kUiRefHeightPx               = 1080.0f;
constexpr float kUiRefWidthPx                = 1920.0f;
constexpr float kUiPxPerVirtUnit             = 10.8f; // 1080 / 100
constexpr size_t kMaxTrackedHudScreens       = 4;
constexpr size_t kMaxTargetsPerSlot          = 3;
constexpr size_t kMaxInnerNormsPerSlot       = 2;

using FnFindChildById = void*(*)(void* parentElem, const char* id);
using FnUiSetFloat    = void(*)(void* elem, float val);
using FnElemMutexOp   = void(*)(void* mutexField);

struct ElemBaseline {
    void* elem = nullptr;
    void* parent = nullptr;
    float marginTop = 0.0f;
    float marginBottom = 0.0f;
    float marginLeft = 0.0f;
    float marginRight = 0.0f;
    float origWidth = -1.0f;
    float origHeight = -1.0f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float pivotX = 0.5f;
    float pivotY = 0.5f;
    float baseX = 0.0f;
    float baseY = 0.0f;
    float baseW = 0.0f;
    float baseH = 0.0f;
    float parentBaseX = 0.0f;
    float parentBaseY = 0.0f;
    float parentBaseW = kUiRefWidthPx;
    float parentBaseH = kUiRefHeightPx;
    float relXLeft = 0.0f;
    float relXCenter = 0.0f;
    float relXRight = 0.0f;
    float relYTop = 0.0f;
    float relYCenter = 0.0f;
    float relYBottom = 0.0f;
    float appliedMarginLeft = 0.0f;
    float appliedMarginBottom = 0.0f;
    uint8_t hAlign = 0;
    uint8_t vAlign = 0;
    bool valid = false;
    bool modified = false;
    bool sizeModified = false;
};

struct InnerNormBaseline {
    void* elem = nullptr;
    void* parent = nullptr;
    float marginTop = 0.0f;
    float marginBottom = 0.0f;
    float marginLeft = 0.0f;
    float marginRight = 0.0f;
    uint8_t hAlign = 0;
    uint8_t vAlign = 0;
    float normMarginTop = 0.0f;
    float normMarginBottom = 0.0f;
    float normMarginLeft = 0.0f;
    float normMarginRight = 0.0f;
    uint8_t normHAlign = 0;
    uint8_t normVAlign = 0;
    bool valid = false;
    bool modified = false;
    bool needsReapply = false;
};

struct BoundSlotTargets {
    size_t count = 0;
    ElemBaseline targets[kMaxTargetsPerSlot]{};
    size_t normCount = 0;
    InnerNormBaseline innerNorms[kMaxInnerNormsPerSlot]{};
    HudPerElemAlignState perElemAlign{};
    bool hiddenByMod = false;
};

struct DriftSyncChild {
    void* elem = nullptr;
    void* parent = nullptr;
    uint8_t origIgnoreParentTf = 1u;
    bool valid = false;
    bool modified = false;
};

struct HudLayoutScreenState {
    void* screen = nullptr;
    void* visCtrl = nullptr;
    bool isDriftScreen = false;
    bool targetsCached = false;
    float visBaseX = 0.0f;
    float visBaseY = 0.0f;
    float visBaseW = kUiRefWidthPx;
    float visBaseH = kUiRefHeightPx;
    uint64_t appliedRevision = 0;
    float appliedAspect = 0.0f;
    bool appliedDriftMotionSync = false;
    void* minimapCtrl = nullptr;
    void* minimapIconsElem = nullptr;
    void* minimapBgElem = nullptr;
    void* minimapDlc3BgElem = nullptr;
    bool minimapHasDlc3 = false;
    bool minimapDlc3HiddenByMod = false;
    void* proximityBaseElem = nullptr;
    void* speedoRpmDialElem = nullptr;
    void* speedoDlc3BgElem = nullptr;
    void* speedoBoostPosElem = nullptr;
    bool speedoBoostActive = false;
    bool speedoDlc3Active = false;
    float baseMinimapRadius = 0.0f;
    bool minimapRadiusModified = false;
    size_t appliedMinimapIconCount = 0;
    float appliedMinimapIconScale = 1.0f;
    bool minimapIconsModified = false;
    bool minimapIconsWantOverride = false;
    size_t appliedProximityChildCount = 0;
    float appliedProximityScale = 1.0f;
    bool proximityModified = false;
    bool proximityWantOverride = false;
    bool minimapCircleApplied = false;
    HudMinimapType appliedMinimapType = HUD_MINIMAP_TYPE_COUNT;
    float appliedMinimapBgOpacity = -1.0f;
    float appliedMinimapDlc3BgOpacity = 1.0f;
    bool minimapBehaviorHooked = false;
    int minimapCircleAttempts = 0;
    bool teammateUnderRacePositions = false;
    float lastDockedRpW = 0.0f;
    float lastDockedRpH = 0.0f;
    size_t driftSyncCount = 0;
    DriftSyncChild driftSyncChildren[4]{};
    BoundSlotTargets slots[HUD_ELEM_COUNT]{};

    void Clear() {
        *this = {};
    }
};

uintptr_t g_exeBase = 0;
std::mutex g_layoutMutex;
HudLayoutSettings g_liveSnapshot{};
int g_lastEditedSlot = -1;
HudEditAxis g_lastEditedAxis = HUD_EDIT_AXIS_BOTH;
std::atomic<uint64_t> g_layoutRevision{1};
std::atomic<bool> g_layoutActiveFlag{false};

std::atomic<int> g_activeHudCount{0};
std::atomic<bool> g_activeSpeedoBoost{false};
std::atomic<bool> g_activeHudDlc3{false};

HudLayoutScreenState g_screens[kMaxTrackedHudScreens]{};

// Cached main game HWND for fast aspect ratio queries
HWND g_cachedGameHwnd = nullptr;
ULONGLONG g_lastAspectPollTick = 0;
float g_cachedAspect = 16.0f / 9.0f;

// ---- Math helpers ----

inline float ClampF(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline float RoundToStep(float v, float step) {
    return (step > 0.0f) ? (std::round(v / step) * step) : v;
}

inline bool RectsOverlapPadded(const HudRect& a, const HudRect& b, float gap) {
    return (a.x < b.x + b.w + gap) &&
           (a.x + a.w + gap > b.x) &&
           (a.y < b.y + b.h + gap) &&
           (a.y + a.h + gap > b.y);
}

inline float RectOverlapAreaPadded(const HudRect& a, const HudRect& b, float gap) {
    float ox = std::min(a.x + a.w + gap, b.x + b.w + gap) - std::max(a.x, b.x);
    if (ox <= 0.0f) return 0.0f;
    float oy = std::min(a.y + a.h + gap, b.y + b.h + gap) - std::max(a.y, b.y);
    if (oy <= 0.0f) return 0.0f;
    return ox * oy;
}

// ---- Window aspect ratio detection ----

struct EnumHwndCtx {
    DWORD pid;
    HWND bestHwnd;
    LONG bestArea;
};

BOOL CALLBACK EnumGameWindowProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<EnumHwndCtx*>(lParam);
    if (!IsWindowVisible(hwnd)) return TRUE;
    DWORD wpid = 0;
    GetWindowThreadProcessId(hwnd, &wpid);
    if (wpid != ctx->pid) return TRUE;
    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return TRUE;
    LONG w = rc.right - rc.left;
    LONG h = rc.bottom - rc.top;
    if (w < 320 || h < 200) return TRUE;
    LONG area = w * h;
    if (area > ctx->bestArea) {
        ctx->bestArea = area;
        ctx->bestHwnd = hwnd;
    }
    return TRUE;
}

float QueryViewportAspectFresh() {
    HWND hwnd = g_cachedGameHwnd;
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd)) {
        EnumHwndCtx ctx{GetCurrentProcessId(), nullptr, 0};
        EnumWindows(EnumGameWindowProc, reinterpret_cast<LPARAM>(&ctx));
        hwnd = ctx.bestHwnd;
        g_cachedGameHwnd = hwnd;
    }
    if (hwnd) {
        RECT rc{};
        if (GetClientRect(hwnd, &rc)) {
            int w = rc.right - rc.left;
            int h = rc.bottom - rc.top;
            if (w >= 320 && h >= 200) {
                return ClampF(static_cast<float>(w) / static_cast<float>(h), 1.20f, 4.00f);
            }
        }
    }
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    if (sw >= 320 && sh >= 200) {
        return ClampF(static_cast<float>(sw) / static_cast<float>(sh), 1.20f, 4.00f);
    }
    return 16.0f / 9.0f;
}

// ---- SEH-safe POD UIElement readers & writers ----

bool SafeReadParent(void* elem, void** outParent) {
    if (!elem || !outParent) return false;
    __try {
        *outParent = *reinterpret_cast<void* const*>(reinterpret_cast<uintptr_t>(elem) + kOffElemParent);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *outParent = nullptr;
        return false;
    }
}

bool SafeReadVisibleRaw(void* elem) {
    if (!elem) return false;
    __try {
        return *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(elem) + kOffElemVisible) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool DetectSpeedoBoostActive(void* boostPosElem) {
    if (!boostPosElem || g_exeBase == 0) return false;
    if (!SafeReadVisibleRaw(boostPosElem)) return false;
    auto fnFindChild = reinterpret_cast<FnFindChildById>(g_exeBase + kRvaFindChildById);
    void* bar0 = fnFindChild(boostPosElem, "boost_bar_00");
    return bar0 && SafeReadVisibleRaw(bar0);
}

bool DetectSpeedoDlc3Active(void* dlc3BgElem) {
    return dlc3BgElem && SafeReadVisibleRaw(dlc3BgElem);
}

bool SafeReadRect(void* elem, float outXYWH[4]) {
    if (!elem || !outXYWH) return false;
    __try {
        const float* r = reinterpret_cast<const float*>(reinterpret_cast<uintptr_t>(elem) + kOffElemLayoutRect);
        outXYWH[0] = r[0];
        outXYWH[1] = r[1];
        outXYWH[2] = r[2];
        outXYWH[3] = r[3];
        return std::isfinite(r[0]) && std::isfinite(r[1]) && std::isfinite(r[2]) && std::isfinite(r[3]);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadBaseline(void* elem, ElemBaseline* out) {
    if (!elem || !out) return false;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        void* parent = *reinterpret_cast<void* const*>(b + kOffElemParent);
        out->elem         = elem;
        out->parent       = parent;
        out->hAlign       = *reinterpret_cast<const uint8_t*>(b + kOffElemHAlign);
        out->vAlign       = *reinterpret_cast<const uint8_t*>(b + kOffElemVAlign);
        out->marginTop    = *reinterpret_cast<const float*>(b + kOffElemMarginTop);
        out->marginBottom = *reinterpret_cast<const float*>(b + kOffElemMarginBottom);
        out->marginLeft   = *reinterpret_cast<const float*>(b + kOffElemMarginLeft);
        out->marginRight  = *reinterpret_cast<const float*>(b + kOffElemMarginRight);
        out->origWidth    = *reinterpret_cast<const float*>(b + kOffElemWidth);
        out->origHeight   = *reinterpret_cast<const float*>(b + kOffElemHeight);
        out->scaleX       = *reinterpret_cast<const float*>(b + kOffElemScaleX);
        out->scaleY       = *reinterpret_cast<const float*>(b + kOffElemScaleY);
        out->pivotX       = *reinterpret_cast<const float*>(b + kOffElemPivotX);
        out->pivotY       = *reinterpret_cast<const float*>(b + kOffElemPivotY);
        const float* r    = reinterpret_cast<const float*>(b + kOffElemLayoutRect);
        out->baseX        = r[0];
        out->baseY        = r[1];
        out->baseW        = r[2];
        out->baseH        = r[3];
        if (!std::isfinite(out->scaleX) || out->scaleX <= 0.01f) out->scaleX = 1.0f;
        if (!std::isfinite(out->scaleY) || out->scaleY <= 0.01f) out->scaleY = 1.0f;
        if (!std::isfinite(out->pivotX)) out->pivotX = 0.5f;
        if (!std::isfinite(out->pivotY)) out->pivotY = 0.5f;
        if (parent) {
            const float* pr = reinterpret_cast<const float*>(reinterpret_cast<uintptr_t>(parent) + kOffElemLayoutRect);
            out->parentBaseX = pr[0];
            out->parentBaseY = pr[1];
            out->parentBaseW = (std::isfinite(pr[2]) && pr[2] > 1.0f) ? pr[2] : kUiRefWidthPx;
            out->parentBaseH = (std::isfinite(pr[3]) && pr[3] > 1.0f) ? pr[3] : kUiRefHeightPx;
        } else {
            out->parentBaseX = 0.0f;
            out->parentBaseY = 0.0f;
            out->parentBaseW = kUiRefWidthPx;
            out->parentBaseH = kUiRefHeightPx;
        }
        out->valid = true;
        out->modified = false;
        out->sizeModified = false;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out->valid = false;
        return false;
    }
}

bool SafeReadInnerNorm(void* elem,
                       uint8_t normHAlign, uint8_t normVAlign,
                       float normMT, float normMB, float normML, float normMR,
                       InnerNormBaseline* out) {
    if (!elem || !out) return false;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        out->elem         = elem;
        out->parent       = *reinterpret_cast<void* const*>(b + kOffElemParent);
        out->hAlign       = *reinterpret_cast<const uint8_t*>(b + kOffElemHAlign);
        out->vAlign       = *reinterpret_cast<const uint8_t*>(b + kOffElemVAlign);
        out->marginTop    = *reinterpret_cast<const float*>(b + kOffElemMarginTop);
        out->marginBottom = *reinterpret_cast<const float*>(b + kOffElemMarginBottom);
        out->marginLeft   = *reinterpret_cast<const float*>(b + kOffElemMarginLeft);
        out->marginRight  = *reinterpret_cast<const float*>(b + kOffElemMarginRight);
        out->normHAlign       = (normHAlign == 0xFFu) ? out->hAlign : normHAlign;
        out->normVAlign       = (normVAlign == 0xFFu) ? out->vAlign : normVAlign;
        out->normMarginTop    = normMT;
        out->normMarginBottom = normMB;
        out->normMarginLeft   = normML;
        out->normMarginRight  = normMR;
        out->valid = true;
        out->modified = false;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out->valid = false;
        return false;
    }
}

bool SafeWriteElementAlignmentAndMargins(uintptr_t exeBase,
                                         void* elem,
                                         uint8_t hAlign, uint8_t vAlign,
                                         float mTop, float mBot, float mLeft, float mRight) {
    if (!elem || exeBase == 0) return false;
    auto fnLock   = reinterpret_cast<FnElemMutexOp>(exeBase + kRvaElemLock);
    auto fnUnlock = reinterpret_cast<FnElemMutexOp>(exeBase + kRvaElemUnlock);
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
        *reinterpret_cast<uint8_t*>(b + kOffElemHAlign)       = hAlign;
        *reinterpret_cast<uint8_t*>(b + kOffElemVAlign)       = vAlign;
        *reinterpret_cast<float*>(b + kOffElemMarginTop)      = mTop;
        *reinterpret_cast<float*>(b + kOffElemMarginBottom)   = mBot;
        *reinterpret_cast<float*>(b + kOffElemMarginLeft)     = mLeft;
        *reinterpret_cast<float*>(b + kOffElemMarginRight)    = mRight;
        *reinterpret_cast<uint8_t*>(b + kOffElemTransformFlag) |= 0x04u;
        *reinterpret_cast<uint8_t*>(b + kOffElemLayoutDirty)   = 1u;
        *reinterpret_cast<uint8_t*>(b + kOffElemSelfTfDirty)   = 1u;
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

bool SafeWriteElementScaleOnly(uintptr_t exeBase,
                               void* elem,
                               float scaleX, float scaleY,
                               float pivotX, float pivotY) {
    if (!elem || exeBase == 0) return false;
    auto fnLock   = reinterpret_cast<FnElemMutexOp>(exeBase + kRvaElemLock);
    auto fnUnlock = reinterpret_cast<FnElemMutexOp>(exeBase + kRvaElemUnlock);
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
        *reinterpret_cast<float*>(b + kOffElemScaleX)         = scaleX;
        *reinterpret_cast<float*>(b + kOffElemScaleY)         = scaleY;
        *reinterpret_cast<float*>(b + kOffElemPivotX)         = pivotX;
        *reinterpret_cast<float*>(b + kOffElemPivotY)         = pivotY;
        *reinterpret_cast<uint8_t*>(b + kOffElemTransformFlag) |= 0x04u;
        *reinterpret_cast<uint8_t*>(b + kOffElemSelfTfDirty)   = 1u;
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

size_t SafeReadDirectChildCount(void* elem) {
    if (!elem) return 0;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        auto* begin = *reinterpret_cast<void* const* const*>(b + kOffElemChildrenBegin);
        auto* end   = *reinterpret_cast<void* const* const*>(b + kOffElemChildrenEnd);
        if (!begin || !end || end < begin) return 0;
        size_t n = static_cast<size_t>(end - begin);
        return (n <= 64) ? n : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

size_t SafeReadDirectChildren(void* elem, void** outBuf, size_t maxCount) {
    if (!elem || !outBuf || maxCount == 0) return 0;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        auto* begin = *reinterpret_cast<void* const* const*>(b + kOffElemChildrenBegin);
        auto* end   = *reinterpret_cast<void* const* const*>(b + kOffElemChildrenEnd);
        if (!begin || !end || end < begin) return 0;
        size_t n = static_cast<size_t>(end - begin);
        if (n > 64) return 0;
        if (n > maxCount) n = maxCount;
        for (size_t i = 0; i < n; ++i) {
            outBuf[i] = begin[i];
        }
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool SafeWriteElementLayout(uintptr_t exeBase,
                            void* elem,
                            uint8_t hAlign, uint8_t vAlign,
                            float mTop, float mBot, float mLeft, float mRight,
                            float scaleX, float scaleY,
                            float pivotX, float pivotY) {
    if (!elem || exeBase == 0) return false;
    auto fnLock   = reinterpret_cast<FnElemMutexOp>(exeBase + kRvaElemLock);
    auto fnUnlock = reinterpret_cast<FnElemMutexOp>(exeBase + kRvaElemUnlock);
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
        *reinterpret_cast<uint8_t*>(b + kOffElemHAlign)       = hAlign;
        *reinterpret_cast<uint8_t*>(b + kOffElemVAlign)       = vAlign;
        *reinterpret_cast<float*>(b + kOffElemMarginTop)      = mTop;
        *reinterpret_cast<float*>(b + kOffElemMarginBottom)   = mBot;
        *reinterpret_cast<float*>(b + kOffElemMarginLeft)     = mLeft;
        *reinterpret_cast<float*>(b + kOffElemMarginRight)    = mRight;
        *reinterpret_cast<float*>(b + kOffElemScaleX)         = scaleX;
        *reinterpret_cast<float*>(b + kOffElemScaleY)         = scaleY;
        *reinterpret_cast<float*>(b + kOffElemPivotX)         = pivotX;
        *reinterpret_cast<float*>(b + kOffElemPivotY)         = pivotY;
        *reinterpret_cast<uint8_t*>(b + kOffElemTransformFlag) |= 0x04u;
        *reinterpret_cast<uint8_t*>(b + kOffElemLayoutDirty)   = 1u;
        *reinterpret_cast<uint8_t*>(b + kOffElemSelfTfDirty)   = 1u;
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

// Walks the entire ancestor chain up to screenRoot setting child dirty flags unconditionally.
// Native MarkChildLayoutDirty (0x8D4410), MarkChildVisualDirty (0x8D4450), and MarkTransformDirty (0x8D4530)
// early-return if the starting node already has the flag set OR if any ancestor is currently hidden (+0x268 == 0),
// which silently drops re-measurement on deep/hidden HUD children (flashback_info, commands, banked racecraft, etc.).
void SafePropagateDirtyUpTree(void* startParent, bool layout, bool transform) {
    if (!startParent) return;
    __try {
        void* cur = startParent;
        for (int hop = 0; hop < 32 && cur; ++hop) {
            uintptr_t cb = reinterpret_cast<uintptr_t>(cur);
            if (cb < 0x10000) break;
            if (layout) {
                *reinterpret_cast<uint8_t*>(cb + kOffElemChildLayoutDirty) = 1u;
                const float w = *reinterpret_cast<const float*>(cb + kOffElemWidth);
                const float h = *reinterpret_cast<const float*>(cb + kOffElemHeight);
                if (w < 0.0f || h < 0.0f) {
                    *reinterpret_cast<uint8_t*>(cb + kOffElemLayoutDirty) = 1u;
                }
            }
            if (transform) {
                *reinterpret_cast<uint8_t*>(cb + kOffElemChildTfDirty) = 1u;
            }
            cur = *reinterpret_cast<void* const*>(cb + kOffElemParent);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void PropagateLayoutAndTransformDirty(void* elem, void* parent) {
    void* target = parent ? parent : elem;
    SafePropagateDirtyUpTree(target, true, true);
}

bool SafeWriteElementSize(uintptr_t exeBase, void* elem, float w, float h) {
    if (!elem || exeBase == 0) return false;
    auto fnLock   = reinterpret_cast<FnElemMutexOp>(exeBase + kRvaElemLock);
    auto fnUnlock = reinterpret_cast<FnElemMutexOp>(exeBase + kRvaElemUnlock);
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
        *reinterpret_cast<float*>(b + kOffElemWidth)           = w;
        *reinterpret_cast<float*>(b + kOffElemHeight)          = h;
        *reinterpret_cast<uint8_t*>(b + kOffElemTransformFlag) |= 0x04u;
        *reinterpret_cast<uint8_t*>(b + kOffElemLayoutDirty)   = 1u;
        *reinterpret_cast<uint8_t*>(b + kOffElemSelfTfDirty)   = 1u;
        if (locked) {
            fnUnlock(mutexField);
            locked = false;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (locked && mutexField) fnUnlock(mutexField);
        return false;
    }
}

bool SafeReadIgnoreParentTf(void* elem, uint8_t* outVal) {
    if (!elem || !outVal) return false;
    __try {
        *outVal = *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(elem) + kOffElemIgnoreParentTf);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteIgnoreParentTf(uintptr_t exeBase, void* elem, uint8_t val) {
    if (!elem || exeBase == 0) return false;
    auto fnLock   = reinterpret_cast<FnElemMutexOp>(exeBase + kRvaElemLock);
    auto fnUnlock = reinterpret_cast<FnElemMutexOp>(exeBase + kRvaElemUnlock);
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
        *reinterpret_cast<uint8_t*>(b + kOffElemIgnoreParentTf) = val;
        *reinterpret_cast<uint8_t*>(b + kOffElemTransformFlag) |= 0x04u;
        *reinterpret_cast<uint8_t*>(b + kOffElemLayoutDirty)    = 1u;
        *reinterpret_cast<uint8_t*>(b + kOffElemSelfTfDirty)    = 1u;
        if (locked) {
            fnUnlock(mutexField);
            locked = false;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (locked && mutexField) fnUnlock(mutexField);
        return false;
    }
}

bool IsHudMotionCurrentlyActive() {
    const auto& s = GetSettings();
    if (!s.enabled) return false;
    if (s.hudMotionRoll) return true;
    for (float v : s.hudMotion) {
        if (v > 0.01f) return true;
    }
    return false;
}

void ApplyDriftComboSync(HudLayoutScreenState& st, bool enable) {
    auto& bs = st.slots[HUD_ELEM_DRIFT_SCORE];
    if (bs.count > 0 && bs.targets[0].valid) {
        auto& base = bs.targets[0];
        if (enable) {
            if (!base.sizeModified) {
                if (SafeWriteElementSize(g_exeBase, base.elem, kUiRefWidthPx, kUiRefHeightPx)) {
                    base.sizeModified = true;
                    PropagateLayoutAndTransformDirty(base.elem, base.parent);
                }
            }
        } else if (base.sizeModified) {
            if (SafeWriteElementSize(g_exeBase, base.elem, base.origWidth, base.origHeight)) {
                base.sizeModified = false;
                PropagateLayoutAndTransformDirty(base.elem, base.parent);
            }
        }
    }
    for (size_t d = 0; d < st.driftSyncCount; ++d) {
        auto& ch = st.driftSyncChildren[d];
        if (!ch.valid || !ch.elem) continue;
        if (enable) {
            if (!ch.modified) {
                if (SafeWriteIgnoreParentTf(g_exeBase, ch.elem, 0u)) {
                    ch.modified = true;
                    PropagateLayoutAndTransformDirty(ch.elem, ch.parent);
                }
            }
        } else if (ch.modified) {
            if (SafeWriteIgnoreParentTf(g_exeBase, ch.elem, ch.origIgnoreParentTf)) {
                ch.modified = false;
                PropagateLayoutAndTransformDirty(ch.elem, ch.parent);
            }
        }
    }
}

bool SafeMarginsDrifted(void* elem, float expectedLeft, float expectedBottom) {
    if (!elem) return false;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        float mL = *reinterpret_cast<const float*>(b + kOffElemMarginLeft);
        float mB = *reinterpret_cast<const float*>(b + kOffElemMarginBottom);
        return (std::fabs(mL - expectedLeft) > 0.5f) || (std::fabs(mB - expectedBottom) > 0.5f);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---- Exact Snap-Line Grid Search Overlap Solver ----

HudRect FindNearestValidPos(const HudRect& target,
                            const HudRect* obstacles,
                            size_t obstacleCount,
                            const HudSafeZone& sz,
                            float gap,
                            HudEditAxis axisHint) {
    const float minX = sz.left;
    const float maxX = std::max(sz.left, sz.right - target.w);
    const float minY = sz.top;
    const float maxY = std::max(sz.top, sz.bottom - target.h);

    HudRect clamped = target;
    clamped.x = ClampF(clamped.x, minX, maxX);
    clamped.y = ClampF(clamped.y, minY, maxY);

    auto hasAnyOverlap = [&](const HudRect& cand) -> bool {
        for (size_t i = 0; i < obstacleCount; ++i) {
            if (RectsOverlapPadded(cand, obstacles[i], gap)) {
                return true;
            }
        }
        return false;
    };

    if (obstacleCount == 0 || !hasAnyOverlap(clamped)) {
        return clamped;
    }

    // Collect exact snap-line candidates along X and Y (max 3 + 2 * 12 = 27 each)
    float xLines[32]{};
    float yLines[32]{};
    size_t xCount = 0;
    size_t yCount = 0;

    auto pushUnique = [](float* arr, size_t& cnt, float val, float lo, float hi) {
        float c = ClampF(val, lo, hi);
        for (size_t i = 0; i < cnt; ++i) {
            if (std::fabs(arr[i] - c) < 0.01f) return;
        }
        if (cnt < 32) arr[cnt++] = c;
    };

    pushUnique(xLines, xCount, clamped.x, minX, maxX);
    pushUnique(xLines, xCount, minX,      minX, maxX);
    pushUnique(xLines, xCount, maxX,      minX, maxX);

    pushUnique(yLines, yCount, clamped.y, minY, maxY);
    pushUnique(yLines, yCount, minY,      minY, maxY);
    pushUnique(yLines, yCount, maxY,      minY, maxY);

    for (size_t i = 0; i < obstacleCount; ++i) {
        const HudRect& b = obstacles[i];
        pushUnique(xLines, xCount, b.x - target.w - gap, minX, maxX);
        pushUnique(xLines, xCount, b.x + b.w + gap,      minX, maxX);
        pushUnique(yLines, yCount, b.y - target.h - gap, minY, maxY);
        pushUnique(yLines, yCount, b.y + b.h + gap,      minY, maxY);
    }

    // Mild axis preference while scrubbing a single slider so horizontal drags hop horizontally first
    const float wX = (axisHint == HUD_EDIT_AXIS_Y) ? 1.5f : 1.0f;
    const float wY = (axisHint == HUD_EDIT_AXIS_X) ? 1.5f : 1.0f;

    bool foundZeroOverlap = false;
    float bestValidCost = 1e30f;
    HudRect bestValid = clamped;

    float bestFallbackArea = 1e30f;
    float bestFallbackCost = 1e30f;
    HudRect bestFallback = clamped;

    for (size_t xi = 0; xi < xCount; ++xi) {
        for (size_t yi = 0; yi < yCount; ++yi) {
            HudRect cand{xLines[xi], yLines[yi], target.w, target.h};
            float dx = cand.x - clamped.x;
            float dy = cand.y - clamped.y;
            float cost = wX * dx * dx + wY * dy * dy;

            float overlapArea = 0.0f;
            for (size_t k = 0; k < obstacleCount; ++k) {
                overlapArea += RectOverlapAreaPadded(cand, obstacles[k], gap);
            }

            if (overlapArea <= 1e-4f) {
                if (!foundZeroOverlap || cost < bestValidCost) {
                    foundZeroOverlap = true;
                    bestValidCost = cost;
                    bestValid = cand;
                }
            } else if (!foundZeroOverlap) {
                if (overlapArea + 0.05f < bestFallbackArea ||
                    (std::fabs(overlapArea - bestFallbackArea) <= 0.05f && cost < bestFallbackCost)) {
                    bestFallbackArea = overlapArea;
                    bestFallbackCost = cost;
                    bestFallback = cand;
                }
            }
        }
    }

    return foundZeroOverlap ? bestValid : bestFallback;
}

// ---- Runtime HUD target binding & application ----

bool SafeReadPtrRaw(uintptr_t addr, void** outVal) {
    if (addr < 0x10000 || !outVal) return false;
    __try {
        *outVal = *reinterpret_cast<void* const*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *outVal = nullptr;
        return false;
    }
}

bool SafeReadFloatRaw(uintptr_t addr, float* outVal) {
    if (addr < 0x10000 || !outVal) return false;
    __try {
        *outVal = *reinterpret_cast<const float*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *outVal = 0.0f;
        return false;
    }
}

bool SafeWriteFloatRaw(uintptr_t addr, float val) {
    if (addr < 0x10000) return false;
    __try {
        *reinterpret_cast<float*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void* FindHudMinimapControlRec(void* ctrl, int depth) {
    if (!ctrl || depth > 3 || g_exeBase == 0) return nullptr;
    void* vtPtr = nullptr;
    if (SafeReadPtrRaw(reinterpret_cast<uintptr_t>(ctrl), &vtPtr) &&
        (reinterpret_cast<uintptr_t>(vtPtr) == (g_exeBase + kRvaHudMinimapCtrlVTable) ||
         IsHookedMinimapControlVTable(vtPtr))) {
        return ctrl;
    }
    void* beginPtr = nullptr;
    void* endPtr = nullptr;
    if (!SafeReadPtrRaw(reinterpret_cast<uintptr_t>(ctrl) + kOffControlChildrenBegin, &beginPtr) ||
        !SafeReadPtrRaw(reinterpret_cast<uintptr_t>(ctrl) + kOffControlChildrenEnd, &endPtr) ||
        !beginPtr || !endPtr || endPtr <= beginPtr) {
        return nullptr;
    }
    auto** cur = reinterpret_cast<void**>(beginPtr);
    auto** end = reinterpret_cast<void**>(endPtr);
    if (end - cur > 64) return nullptr;
    for (; cur < end; ++cur) {
        void* child = nullptr;
        if (SafeReadPtrRaw(reinterpret_cast<uintptr_t>(cur), &child) && child) {
            if (void* hit = FindHudMinimapControlRec(child, depth + 1)) {
                return hit;
            }
        }
    }
    return nullptr;
}

void EnsureMinimapControlCached(HudLayoutScreenState& st) {
    if (st.minimapCtrl && st.minimapIconsElem) return;
    if (!st.screen || g_exeBase == 0) return;
    if (!st.minimapCtrl) {
        void* ctrl = FindHudMinimapControlRec(st.screen, 0);
        if (!ctrl) return;
        float baseR = 0.0f;
        if (SafeReadFloatRaw(reinterpret_cast<uintptr_t>(ctrl) + kOffMinimapRadius, &baseR) &&
            baseR >= 10.0f && baseR <= 5000.0f) {
            st.minimapCtrl = ctrl;
            st.baseMinimapRadius = baseR;
            LogInfo("[HUDLayout] Cached HudMinimapControl=%p on screen=%p (baseRadius=%.1fm)",
                    ctrl, st.screen, baseR);
        }
    }
    if (!st.minimapIconsElem) {
        void* icons = nullptr;
        if (st.minimapCtrl) {
            SafeReadPtrRaw(reinterpret_cast<uintptr_t>(st.minimapCtrl) + kOffMinimapIconsElem, &icons);
        }
        if (!icons && st.slots[HUD_ELEM_MINIMAP].count > 0 && st.slots[HUD_ELEM_MINIMAP].targets[0].valid) {
            auto fnFindChild = reinterpret_cast<FnFindChildById>(g_exeBase + kRvaFindChildById);
            icons = fnFindChild(st.slots[HUD_ELEM_MINIMAP].targets[0].elem, "minimap_driver_icons");
        }
        if (icons) {
            st.minimapIconsElem = icons;
        }
    }
}

bool SafeSetElemOpacity(void* elem, float opacity) {
    if (!elem || g_exeBase == 0) return false;
    __try {
        reinterpret_cast<FnUiSetFloat>(g_exeBase + kRvaUiSetOpacity)(elem, opacity);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void ApplyMinimapSettings(HudLayoutScreenState& st, const HudLayoutSettings& cfg) {
    if (!st.visCtrl || g_exeBase == 0) return;

    SetMinimapBehaviorConfig(cfg.minimapType, cfg.minimapAutoRotate);

    if (st.appliedMinimapType != cfg.minimapType) {
        st.appliedMinimapType = cfg.minimapType;
        st.minimapCircleApplied = false;
        st.minimapCircleAttempts = 0;
    }

    auto fnFindChild = reinterpret_cast<FnFindChildById>(g_exeBase + kRvaFindChildById);
    void* minimapElem = (st.slots[HUD_ELEM_MINIMAP].count > 0 && st.slots[HUD_ELEM_MINIMAP].targets[0].valid)
        ? st.slots[HUD_ELEM_MINIMAP].targets[0].elem
        : fnFindChild(st.visCtrl, "minimap");

    if (!st.minimapCircleApplied) {
        const int attempt = st.minimapCircleAttempts++;
        if (attempt < 60 || (attempt % 30) == 0) {
            if (!minimapElem && attempt == 0) {
                LogWarn("[MinimapCircle] 'minimap' element not found under visCtrl=%p", st.visCtrl);
            }
            if (minimapElem && EnsureMinimapTextureStyle(g_exeBase, minimapElem, cfg.minimapType)) {
                st.minimapCircleApplied = true;
            }
        }
    }

    if (minimapElem && !st.minimapBgElem) {
        st.minimapBgElem = fnFindChild(minimapElem, "minimap_bg");
    }
    if (minimapElem && !st.minimapDlc3BgElem) {
        st.minimapDlc3BgElem = fnFindChild(minimapElem, "dlc3_map_bg");
    }
    const float targetOpacity = ClampF(cfg.minimapBgOpacityPct,
                                       kHudMinimapBgOpacityMinPct,
                                       kHudMinimapBgOpacityMaxPct) * 0.01f;
    if (st.minimapBgElem) {
        if (std::fabs(targetOpacity - st.appliedMinimapBgOpacity) >= 0.002f) {
            if (SafeSetElemOpacity(st.minimapBgElem, targetOpacity)) {
                st.appliedMinimapBgOpacity = targetOpacity;
            }
        }
    }
    if (st.minimapDlc3BgElem) {
        const bool dlc3VisNow = SafeReadVisibleRaw(st.minimapDlc3BgElem);
        if (dlc3VisNow) {
            st.minimapHasDlc3 = true;
            g_activeHudDlc3.store(true, std::memory_order_relaxed);
        }
        if (cfg.minimapType != HUD_MINIMAP_TYPE_DEFAULT) {
            if (dlc3VisNow) {
                SetHudElementVisibleSafe(g_exeBase, st.minimapDlc3BgElem, false);
                st.minimapDlc3HiddenByMod = true;
            }
        } else {
            if (st.minimapDlc3HiddenByMod) {
                SetHudElementVisibleSafe(g_exeBase, st.minimapDlc3BgElem, true);
                st.minimapDlc3HiddenByMod = false;
            }
            if (st.minimapHasDlc3 || dlc3VisNow) {
                const float targetDlc3Op = ClampF(
                    targetOpacity / (kHudMinimapBgOpacityDefaultPct * 0.01f), 0.0f, 1.0f);
                if (std::fabs(targetDlc3Op - st.appliedMinimapDlc3BgOpacity) >= 0.002f) {
                    if (SafeSetElemOpacity(st.minimapDlc3BgElem, targetDlc3Op)) {
                        st.appliedMinimapDlc3BgOpacity = targetDlc3Op;
                    }
                }
            }
        }
    }

    EnsureMinimapControlCached(st);
    if (st.minimapCtrl && !st.minimapBehaviorHooked) {
        st.minimapBehaviorHooked = InstallMinimapBehaviorHook(g_exeBase, st.minimapCtrl);
    }
}

void ApplyMinimapRadius(HudLayoutScreenState& st, const HudLayoutSettings& cfg) {
    EnsureMinimapControlCached(st);
    if (!st.minimapCtrl || st.baseMinimapRadius <= 0.0f) return;
    const float pct = ClampF(cfg.minimapRadiusPct, kHudMinimapRadiusMinPct, kHudMinimapRadiusMaxPct);
    const bool wantOverride = (std::fabs(pct - kHudMinimapRadiusDefaultPct) >= 0.5f);
    if (!wantOverride) {
        if (st.minimapRadiusModified) {
            if (SafeWriteFloatRaw(reinterpret_cast<uintptr_t>(st.minimapCtrl) + kOffMinimapRadius, st.baseMinimapRadius)) {
                st.minimapRadiusModified = false;
            }
        }
        return;
    }
    const float targetRadius = st.baseMinimapRadius * (pct * 0.01f);
    if (SafeWriteFloatRaw(reinterpret_cast<uintptr_t>(st.minimapCtrl) + kOffMinimapRadius, targetRadius)) {
        st.minimapRadiusModified = true;
    }
}

void ApplyMinimapIconScale(HudLayoutScreenState& st, const HudLayoutSettings& cfg) {
    EnsureMinimapControlCached(st);
    if (!st.minimapIconsElem) return;

    const float targetScale = ComputeHudMinimapIconScale(cfg);
    const bool wantOverride = (std::fabs(targetScale - 1.0f) >= 0.005f);
    st.minimapIconsWantOverride = wantOverride;
    if (!wantOverride && !st.minimapIconsModified) {
        return;
    }

    void* children[64]{};
    const size_t count = SafeReadDirectChildren(st.minimapIconsElem, children, 64);
    if (count == 0) {
        st.appliedMinimapIconCount = 0;
        return;
    }

    const float applyS = wantOverride ? targetScale : 1.0f;
    bool anyWritten = false;
    for (size_t i = 0; i < count; ++i) {
        if (!children[i]) continue;
        if (SafeWriteElementScaleOnly(g_exeBase, children[i], applyS, applyS, 0.5f, 0.5f)) {
            anyWritten = true;
        }
    }
    if (anyWritten) {
        void* iconsParent = nullptr;
        SafeReadParent(st.minimapIconsElem, &iconsParent);
        PropagateLayoutAndTransformDirty(st.minimapIconsElem, iconsParent);
        st.appliedMinimapIconCount = count;
        st.appliedMinimapIconScale = applyS;
        st.minimapIconsModified = wantOverride;
    }
}

void ApplyProximityScale(HudLayoutScreenState& st, const HudLayoutSettings& cfg) {
    if (!st.proximityBaseElem) return;

    const float targetScale = ComputeHudEffectiveScale(cfg, HUD_ELEM_PROXIMITY);
    const bool wantOverride = (std::fabs(targetScale - 1.0f) >= 0.005f);
    st.proximityWantOverride = wantOverride;
    if (!wantOverride && !st.proximityModified) {
        return;
    }

    void* markers[64]{};
    const size_t count = SafeReadDirectChildren(st.proximityBaseElem, markers, 64);
    if (count == 0) {
        st.appliedProximityChildCount = 0;
        return;
    }

    auto fnFindChild = reinterpret_cast<FnFindChildById>(g_exeBase + kRvaFindChildById);
    const float applyS = wantOverride ? targetScale : 1.0f;
    const float usePivY = wantOverride ? 0.0f : 0.5f;
    bool anyWritten = false;
    for (size_t i = 0; i < count; ++i) {
        if (!markers[i]) continue;
        void* piv = fnFindChild(markers[i], "pivot");
        if (piv && SafeWriteElementScaleOnly(g_exeBase, piv, applyS, applyS, 0.5f, usePivY)) {
            PropagateLayoutAndTransformDirty(piv, markers[i]);
            anyWritten = true;
        }
    }
    if (anyWritten) {
        void* baseParent = nullptr;
        SafeReadParent(st.proximityBaseElem, &baseParent);
        PropagateLayoutAndTransformDirty(st.proximityBaseElem, baseParent);
        st.appliedProximityChildCount = count;
        st.appliedProximityScale = applyS;
        st.proximityModified = wantOverride;
    }
}

void BindTargetToSlot(BoundSlotTargets& dst, void* elem) {
    if (!elem || dst.count >= kMaxTargetsPerSlot) return;
    // Avoid duplicates
    for (size_t i = 0; i < dst.count; ++i) {
        if (dst.targets[i].elem == elem) return;
    }
    ElemBaseline base{};
    if (SafeReadBaseline(elem, &base) && base.valid) {
        dst.targets[dst.count++] = base;
    }
}

bool SafeHasNonZeroMargins(void* elem, float threshold = 1.0f) {
    if (!elem) return false;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        float mT = *reinterpret_cast<const float*>(b + kOffElemMarginTop);
        float mB = *reinterpret_cast<const float*>(b + kOffElemMarginBottom);
        float mL = *reinterpret_cast<const float*>(b + kOffElemMarginLeft);
        float mR = *reinterpret_cast<const float*>(b + kOffElemMarginRight);
        return (std::fabs(mT) + std::fabs(mB) + std::fabs(mL) + std::fabs(mR)) > threshold;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void* FindAncestorWithMargins(void* startElem, void* stopAncestor, int maxHops = 5) {
    void* cur = startElem;
    for (int hop = 0; hop < maxHops && cur; ++hop) {
        void* p = nullptr;
        if (!SafeReadParent(cur, &p) || !p || p == stopAncestor) break;
        if (SafeHasNonZeroMargins(p)) return p;
        cur = p;
    }
    return nullptr;
}

void BindInnerNormToSlot(BoundSlotTargets& dst, void* elem,
                         uint8_t normHAlign, uint8_t normVAlign,
                         float normMT, float normMB, float normML, float normMR) {
    if (!elem || dst.normCount >= kMaxInnerNormsPerSlot) return;
    for (size_t i = 0; i < dst.normCount; ++i) {
        if (dst.innerNorms[i].elem == elem) return;
    }
    InnerNormBaseline norm{};
    if (SafeReadInnerNorm(elem, normHAlign, normVAlign, normMT, normMB, normML, normMR, &norm) && norm.valid) {
        dst.innerNorms[dst.normCount++] = norm;
        if (GetSettings().logVerbose) {
            LogInfo("[HUDLayout] InnerNorm elem=%p align=(%u,%u)->(%u,%u) m=(%.1f,%.1f,%.1f,%.1f)->(%.1f,%.1f,%.1f,%.1f)",
                    elem,
                    static_cast<unsigned>(norm.hAlign), static_cast<unsigned>(norm.vAlign),
                    static_cast<unsigned>(norm.normHAlign), static_cast<unsigned>(norm.normVAlign),
                    norm.marginLeft, norm.marginTop, norm.marginRight, norm.marginBottom,
                    norm.normMarginLeft, norm.normMarginTop, norm.normMarginRight, norm.normMarginBottom);
        }
    }
}

void ApplySlotInnerNorms(BoundSlotTargets& bs, bool normalize) {
    for (size_t n = 0; n < bs.normCount; ++n) {
        auto& in = bs.innerNorms[n];
        if (!in.valid) continue;
        if (normalize) {
            if (!in.modified || in.needsReapply) {
                if (SafeWriteElementAlignmentAndMargins(
                        g_exeBase, in.elem,
                        in.normHAlign, in.normVAlign,
                        in.normMarginTop, in.normMarginBottom, in.normMarginLeft, in.normMarginRight)) {
                    in.modified = true;
                    in.needsReapply = false;
                    PropagateLayoutAndTransformDirty(in.elem, in.parent);
                }
            }
        } else {
            if (in.modified) {
                if (SafeWriteElementAlignmentAndMargins(
                        g_exeBase, in.elem,
                        in.hAlign, in.vAlign,
                        in.marginTop, in.marginBottom, in.marginLeft, in.marginRight)) {
                    in.modified = false;
                    in.needsReapply = false;
                    PropagateLayoutAndTransformDirty(in.elem, in.parent);
                }
            }
        }
    }
}

void UpdateSpeedoInnerNorms(HudLayoutScreenState& st, bool boostActive, bool dlc3Active) {
    float rMT = 0.0f, rMB = 0.0f, rML = 0.0f, rMR = 0.0f;
    float dMT = 0.0f, dMB = 0.0f, dML = 0.0f, dMR = 0.0f;
    GetSpeedoNormMargins(boostActive, dlc3Active, &rMT, &rMB, &rML, &rMR, &dMT, &dMB, &dML, &dMR);
    auto& bs = st.slots[HUD_ELEM_SPEEDOMETER];
    for (size_t n = 0; n < bs.normCount; ++n) {
        auto& in = bs.innerNorms[n];
        if (!in.valid) continue;
        float mt = in.normMarginTop, mb = in.normMarginBottom, ml = in.normMarginLeft, mr = in.normMarginRight;
        if (in.elem == st.speedoRpmDialElem) {
            mt = rMT; mb = rMB; ml = rML; mr = rMR;
        } else if (in.elem == st.speedoDlc3BgElem) {
            mt = dMT; mb = dMB; ml = dML; mr = dMR;
        } else {
            continue;
        }
        if (std::fabs(in.normMarginTop - mt) > 0.01f ||
            std::fabs(in.normMarginBottom - mb) > 0.01f ||
            std::fabs(in.normMarginLeft - ml) > 0.01f ||
            std::fabs(in.normMarginRight - mr) > 0.01f) {
            in.normMarginTop = mt;
            in.normMarginBottom = mb;
            in.normMarginLeft = ml;
            in.normMarginRight = mr;
            in.needsReapply = true;
        }
    }
}

void CacheHudLayoutTargets(HudLayoutScreenState& st) {
    if (st.targetsCached || !st.visCtrl || g_exeBase == 0) return;

    float visRect[4] = {};
    if (!SafeReadRect(st.visCtrl, visRect) || visRect[2] < 100.0f || visRect[3] < 100.0f) {
        return;
    }
    st.visBaseX = visRect[0];
    st.visBaseY = visRect[1];
    st.visBaseW = visRect[2];
    st.visBaseH = visRect[3];

    auto fnFindChild = reinterpret_cast<FnFindChildById>(g_exeBase + kRvaFindChildById);

    auto bindByIds = [&](int slot, const char* id0, const char* id1 = nullptr, const char* id2 = nullptr) {
        if (id0) {
            if (void* e = fnFindChild(st.visCtrl, id0)) BindTargetToSlot(st.slots[slot], e);
        }
        if (id1) {
            if (void* e = fnFindChild(st.visCtrl, id1)) BindTargetToSlot(st.slots[slot], e);
        }
        if (id2) {
            if (void* e = fnFindChild(st.visCtrl, id2)) BindTargetToSlot(st.slots[slot], e);
        }
    };

    // Speedometer: normalize rpm_dial_texture & dlc3_dial_bg, dynamically expanding bounds when boost_bar_00 is visible
    if (void* carInst = fnFindChild(st.visCtrl, "car_instruments")) {
        BindTargetToSlot(st.slots[HUD_ELEM_SPEEDOMETER], carInst);
        st.speedoRpmDialElem  = fnFindChild(carInst, "rpm_dial_texture");
        st.speedoDlc3BgElem   = fnFindChild(carInst, "dlc3_dial_bg");
        st.speedoBoostPosElem = st.speedoRpmDialElem
            ? fnFindChild(st.speedoRpmDialElem, "boost_gauge_position")
            : fnFindChild(carInst, "rpm_dial_texture.boost_gauge_position");
        st.speedoBoostActive  = DetectSpeedoBoostActive(st.speedoBoostPosElem);
        st.speedoDlc3Active   = DetectSpeedoDlc3Active(st.speedoDlc3BgElem);
        g_activeSpeedoBoost.store(st.speedoBoostActive, std::memory_order_relaxed);
        if (st.speedoDlc3Active) {
            g_activeHudDlc3.store(true, std::memory_order_relaxed);
        }
        float rMT = 0.0f, rMB = 0.0f, rML = 0.0f, rMR = 0.0f;
        float dMT = 0.0f, dMB = 0.0f, dML = 0.0f, dMR = 0.0f;
        GetSpeedoNormMargins(st.speedoBoostActive, st.speedoDlc3Active, &rMT, &rMB, &rML, &rMR, &dMT, &dMB, &dML, &dMR);
        if (st.speedoRpmDialElem) {
            BindInnerNormToSlot(st.slots[HUD_ELEM_SPEEDOMETER], st.speedoRpmDialElem, 0xFFu, 0xFFu, rMT, rMB, rML, rMR);
        }
        if (st.speedoDlc3BgElem) {
            BindInnerNormToSlot(st.slots[HUD_ELEM_SPEEDOMETER], st.speedoDlc3BgElem, 0xFFu, 0xFFu, dMT, dMB, dML, dMR);
        }
    }

    bindByIds(HUD_ELEM_MINIMAP, "minimap");

    // 1. Race Positions
    if (void* stand = fnFindChild(st.visCtrl, "session_standings")) {
        auto& bs = st.slots[HUD_ELEM_RACE_POSITIONS];
        BindTargetToSlot(bs, stand);
        BindPerElemAlignState(g_exeBase, HUD_ELEM_RACE_POSITIONS, stand, bs.perElemAlign);
    }

    // 2. Timing
    bindByIds(HUD_ELEM_TIMING, "lap_info", "final_lap_timer", "split_time_player");
    if (void* lapInfo = fnFindChild(st.visCtrl, "lap_info")) {
        BindPerElemAlignState(g_exeBase, HUD_ELEM_TIMING, lapInfo, st.slots[HUD_ELEM_TIMING].perElemAlign);
    }
    if (void* stp = fnFindChild(st.visCtrl, "split_time_player")) {
        if (void* panel = fnFindChild(stp, "panel")) {
            BindInnerNormToSlot(st.slots[HUD_ELEM_TIMING], panel, 0xFFu, 0xFFu, 0.0f, 0.0f, 0.0f, 0.0f);
        }
    }

    // Proximity markers orbit around screen center via pivot rotation; only cache base to scale pivots in place.
    st.proximityBaseElem = fnFindChild(st.visCtrl, "proximity_markers_base");

    // 8. Flashback Counter: target inner NullElement0 (parent of flashbacks_remaining)
    if (void* fbInfo = fnFindChild(st.visCtrl, "flashback_info")) {
        if (void* fbRem = fnFindChild(fbInfo, "flashbacks_remaining")) {
            void* fbCounterBox = nullptr;
            if (SafeReadParent(fbRem, &fbCounterBox) && fbCounterBox && fbCounterBox != fbInfo) {
                auto& bs = st.slots[HUD_ELEM_FLASHBACK_COUNTER];
                BindTargetToSlot(bs, fbCounterBox);
                BindPerElemAlignState(g_exeBase, HUD_ELEM_FLASHBACK_COUNTER, fbCounterBox, bs.perElemAlign);
            }
        }
    }

    // 4a. Teammate Controls (commands D-pad popup)
    if (void* cmds = fnFindChild(st.visCtrl, "commands")) {
        auto& bs = st.slots[HUD_ELEM_TEAMMATE_CONTROLS];
        BindTargetToSlot(bs, cmds);
        if (void* nodeRoot = fnFindChild(cmds, "node_root")) {
            BindInnerNormToSlot(bs, nodeRoot, 0u, 0u, -30.0f, -30.0f, 0.0f, 0.0f);
        }
    }

    // 4b. Teammate Info (session_standings_teammate + teammate_health_bar)
    // Positioned dynamically according to cfg.teammateInfoMode (BelowControls / UnderRacePositions / Floating / Off).
    if (void* tmRow = fnFindChild(st.visCtrl, "session_standings_teammate")) {
        auto& bs = st.slots[HUD_ELEM_TEAMMATE_INFO];
        BindTargetToSlot(bs, tmRow);
        if (void* tmEnt = fnFindChild(tmRow, "teammate_entrant")) {
            if (void* tmInner = FindAncestorWithMargins(tmEnt, tmRow)) {
                BindInnerNormToSlot(bs, tmInner, 0xFFu, 0u, 0.0f, 0.0f, 0.0f, 0.0f);
            }
        }
        BindPerElemAlignState(g_exeBase, HUD_ELEM_TEAMMATE_INFO, tmRow, bs.perElemAlign);
    }
    if (void* tmHp = fnFindChild(st.visCtrl, "teammate_health_bar")) {
        BindTargetToSlot(st.slots[HUD_ELEM_TEAMMATE_INFO], tmHp);
    }

    // Drift Score (drift_combo): vanilla RefElement is 100x100 while first_multiplier/next_multiplier/combo/drift_score
    // have independent_from_parent_transform (+0x158 = 1) anchored to 1920x1080. Cache them so we can promote
    // drift_combo to 1920x1080 and clear +0x158 = 0, keeping all parts + animations + HUD motion aligned.
    if (void* driftCombo = fnFindChild(st.visCtrl, "drift_combo")) {
        BindTargetToSlot(st.slots[HUD_ELEM_DRIFT_SCORE], driftCombo);
        static constexpr const char* kDriftIndepIds[4] = {
            "first_multiplier", "next_multiplier", "combo", "drift_score"
        };
        for (int d = 0; d < 4 && st.driftSyncCount < 4; ++d) {
            if (void* ch = fnFindChild(driftCombo, kDriftIndepIds[d])) {
                uint8_t origFlag = 1u;
                void* chParent = nullptr;
                if (SafeReadIgnoreParentTf(ch, &origFlag)) {
                    SafeReadParent(ch, &chParent);
                    auto& dst = st.driftSyncChildren[st.driftSyncCount++];
                    dst.elem = ch;
                    dst.parent = chParent ? chParent : driftCombo;
                    dst.origIgnoreParentTf = origFlag;
                    dst.valid = true;
                    dst.modified = false;
                }
            }
        }
    }

    // 3. Objectives
    if (void* objSec = fnFindChild(st.visCtrl, "objective_section")) {
        auto& bs = st.slots[HUD_ELEM_OBJECTIVES];
        BindTargetToSlot(bs, objSec);
        if (void* objTitle = fnFindChild(objSec, "objectives_section_title")) {
            if (void* objInner = FindAncestorWithMargins(objTitle, objSec)) {
                BindInnerNormToSlot(bs, objInner, 0xFFu, 0u, 0.0f, 0.0f, 0.0f, 0.0f);
            }
        }
        BindPerElemAlignState(g_exeBase, HUD_ELEM_OBJECTIVES, objSec, bs.perElemAlign);
    } else if (void* objAlt = fnFindChild(st.visCtrl, "objective")) {
        auto& bs = st.slots[HUD_ELEM_OBJECTIVES];
        BindTargetToSlot(bs, objAlt);
        BindPerElemAlignState(g_exeBase, HUD_ELEM_OBJECTIVES, objAlt, bs.perElemAlign);
    }

    // 5. Racecraft Feed
    if (void* rcSec = fnFindChild(st.visCtrl, "racecraft_section")) {
        auto& bs = st.slots[HUD_ELEM_RACECRAFT];
        BindTargetToSlot(bs, rcSec);
        if (void* rcScore = fnFindChild(rcSec, "racecraft_score_section")) {
            if (void* rcInner = FindAncestorWithMargins(rcScore, rcSec)) {
                BindInnerNormToSlot(bs, rcInner, 0xFFu, 0xFFu, 0.0f, 0.0f, 0.0f, 0.0f);
            }
        }
        BindPerElemAlignState(g_exeBase, HUD_ELEM_RACECRAFT, rcSec, bs.perElemAlign);
    }

    // 7. Banked Racecraft
    void* bankVisualRef = nullptr;
    if (void* bankSec = fnFindChild(st.visCtrl, "racecraft_banked_section")) {
        auto& bs = st.slots[HUD_ELEM_BANKED_RACECRAFT];
        BindTargetToSlot(bs, bankSec);
        if (void* bankScore = fnFindChild(bankSec, "racecraft_banked_score_section")) {
            bankVisualRef = bankScore;
            BindInnerNormToSlot(bs, bankScore, 0xFFu, 0xFFu, 0.0f, 0.0f, 0.0f, 0.0f);
        }
        BindPerElemAlignState(g_exeBase, HUD_ELEM_BANKED_RACECRAFT, bankSec, bs.perElemAlign);
    }
    if (void* hpBar = fnFindChild(st.visCtrl, "health_bar")) {
        BindTargetToSlot(st.slots[HUD_ELEM_BANKED_RACECRAFT], hpBar);
        BindBankedHealthBarAlign(g_exeBase, hpBar, st.slots[HUD_ELEM_BANKED_RACECRAFT].perElemAlign);
    }

    // 6. Messages
    if (void* msgGrp = fnFindChild(st.visCtrl, "message_control_group")) {
        auto& bs = st.slots[HUD_ELEM_MESSAGES];
        BindTargetToSlot(bs, msgGrp);
        BindPerElemAlignState(g_exeBase, HUD_ELEM_MESSAGES, msgGrp, bs.perElemAlign);
    }

    // Record secondary target relative offsets
    int boundCount = 0;
    for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
        auto& bs = st.slots[i];
        if (bs.count > 0) {
            ++boundCount;
            float refX = bs.targets[0].baseX;
            float refY = bs.targets[0].baseY;
            float refW = bs.targets[0].baseW;
            float refH = bs.targets[0].baseH;
            if (i == HUD_ELEM_BANKED_RACECRAFT && bankVisualRef) {
                float vr[4] = {};
                if (SafeReadRect(bankVisualRef, vr)) {
                    refX = vr[0];
                    refY = vr[1];
                    refW = vr[2];
                    refH = vr[3];
                }
            }
            for (size_t t = 1; t < bs.count; ++t) {
                const auto& bt = bs.targets[t];
                bs.targets[t].relXLeft   = bt.baseX - refX;
                bs.targets[t].relXCenter = (bt.baseX + bt.baseW * 0.5f) - (refX + refW * 0.5f);
                bs.targets[t].relXRight  = (bt.baseX + bt.baseW) - (refX + refW);
                bs.targets[t].relYTop    = bt.baseY - refY;
                bs.targets[t].relYCenter = (bt.baseY + bt.baseH * 0.5f) - (refY + refH * 0.5f);
                bs.targets[t].relYBottom = (bt.baseY + bt.baseH) - (refY + refH);
            }
        }
    }

    st.targetsCached = true;
    EnsureMinimapControlCached(st);
    LogInfo("[HUDLayout] Cached %d/%d HUD layout slots on screen=%p (visCtrl=%.0fx%.0f, drift=%d)",
            boundCount, HUD_ELEM_COUNT, st.screen, st.visBaseW, st.visBaseH, st.isDriftScreen ? 1 : 0);
}

void RestoreSlotToVanilla(BoundSlotTargets& bs) {
    if (bs.hiddenByMod) {
        for (size_t t = 0; t < bs.count; ++t) {
            if (bs.targets[t].valid && bs.targets[t].elem) {
                SetHudElementVisibleSafe(g_exeBase, bs.targets[t].elem, true);
            }
        }
        bs.hiddenByMod = false;
    }
    RestorePerElemAlignment(g_exeBase, bs.perElemAlign);
    ApplySlotInnerNorms(bs, false);
    for (size_t t = 0; t < bs.count; ++t) {
        auto& base = bs.targets[t];
        if (!base.valid) continue;
        if (base.sizeModified) {
            if (SafeWriteElementSize(g_exeBase, base.elem, base.origWidth, base.origHeight)) {
                base.sizeModified = false;
                PropagateLayoutAndTransformDirty(base.elem, base.parent);
            }
        }
        if (!base.modified) continue;
        if (SafeWriteElementLayout(
                g_exeBase,
                base.elem,
                base.hAlign, base.vAlign,
                base.marginTop, base.marginBottom, base.marginLeft, base.marginRight,
                base.scaleX, base.scaleY,
                base.pivotX, base.pivotY)) {
            base.modified = false;
            PropagateLayoutAndTransformDirty(base.elem, base.parent);
        }
    }
}

void RestoreAllSlotsToVanilla(HudLayoutScreenState& st) {
    ApplyDriftComboSync(st, false);
    for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
        RestoreSlotToVanilla(st.slots[i]);
    }
    if (st.minimapCtrl && st.minimapRadiusModified && st.baseMinimapRadius > 0.0f) {
        if (SafeWriteFloatRaw(reinterpret_cast<uintptr_t>(st.minimapCtrl) + kOffMinimapRadius, st.baseMinimapRadius)) {
            st.minimapRadiusModified = false;
        }
    }
    if (st.minimapIconsElem && st.minimapIconsModified) {
        void* children[64]{};
        const size_t count = SafeReadDirectChildren(st.minimapIconsElem, children, 64);
        bool anyWritten = false;
        for (size_t i = 0; i < count; ++i) {
            if (children[i] && SafeWriteElementScaleOnly(g_exeBase, children[i], 1.0f, 1.0f, 0.5f, 0.5f)) {
                anyWritten = true;
            }
        }
        if (anyWritten) {
            void* iconsParent = nullptr;
            SafeReadParent(st.minimapIconsElem, &iconsParent);
            PropagateLayoutAndTransformDirty(st.minimapIconsElem, iconsParent);
        }
        st.minimapIconsModified = false;
        st.minimapIconsWantOverride = false;
        st.appliedMinimapIconScale = 1.0f;
        st.appliedMinimapIconCount = 0;
    }
    if (st.proximityBaseElem && st.proximityModified) {
        void* markers[64]{};
        const size_t count = SafeReadDirectChildren(st.proximityBaseElem, markers, 64);
        auto fnFindChild = reinterpret_cast<FnFindChildById>(g_exeBase + kRvaFindChildById);
        bool anyWritten = false;
        for (size_t i = 0; i < count; ++i) {
            if (!markers[i]) continue;
            void* piv = fnFindChild(markers[i], "pivot");
            if (piv && SafeWriteElementScaleOnly(g_exeBase, piv, 1.0f, 1.0f, 0.5f, 0.5f)) {
                PropagateLayoutAndTransformDirty(piv, markers[i]);
                anyWritten = true;
            }
        }
        if (anyWritten) {
            void* baseParent = nullptr;
            SafeReadParent(st.proximityBaseElem, &baseParent);
            PropagateLayoutAndTransformDirty(st.proximityBaseElem, baseParent);
        }
        st.proximityModified = false;
        st.proximityWantOverride = false;
        st.appliedProximityScale = 1.0f;
        st.appliedProximityChildCount = 0;
    }
    if (st.minimapDlc3BgElem) {
        if (st.minimapDlc3HiddenByMod) {
            SetHudElementVisibleSafe(g_exeBase, st.minimapDlc3BgElem, true);
            st.minimapDlc3HiddenByMod = false;
        }
        if (std::fabs(st.appliedMinimapDlc3BgOpacity - 1.0f) >= 0.002f) {
            if (SafeSetElemOpacity(st.minimapDlc3BgElem, 1.0f)) {
                st.appliedMinimapDlc3BgOpacity = 1.0f;
            }
        }
    }
}

void ApplySolvedLayoutToScreen(HudLayoutScreenState& st, const HudLayoutSettings& cfg, float aspectRatio,
                               int editedSlot, HudEditAxis editedAxis) {
    ApplyMinimapRadius(st, cfg);
    ApplyMinimapIconScale(st, cfg);
    ApplyProximityScale(st, cfg);

    const bool globalScaled = std::fabs(cfg.globalScalePct - kHudScaleDefaultPct) >= 0.1f;
    const bool safeInset    = (cfg.safeZoneWidthPct < kHudSafeZoneMaxPct - 0.1f) ||
                              (cfg.safeZoneHeightPct < kHudSafeZoneMaxPct - 0.1f);
    if (!cfg.enabled && !globalScaled && !safeInset) {
        const bool keepDriftMotionSync = st.isDriftScreen && IsHudMotionCurrentlyActive();
        for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
            if (i == HUD_ELEM_DRIFT_SCORE && keepDriftMotionSync) {
                auto& bs = st.slots[HUD_ELEM_DRIFT_SCORE];
                if (bs.count > 0 && bs.targets[0].valid) {
                    ApplyDriftComboSync(st, true);
                    auto& base = bs.targets[0];
                    if (SafeWriteElementLayout(g_exeBase, base.elem,
                                               0u, 0u, 0.0f, 0.0f, 0.0f, 0.0f,
                                               base.scaleX, base.scaleY, 0.5f, 0.5f)) {
                        base.modified = true;
                        PropagateLayoutAndTransformDirty(base.elem, base.parent);
                    }
                }
                continue;
            }
            if (i == HUD_ELEM_DRIFT_SCORE) {
                ApplyDriftComboSync(st, false);
            }
            RestoreSlotToVanilla(st.slots[i]);
        }
        return;
    }

    // Solve in vertical-aspect space (skip DriftScore on non-Drift screens; TeammateInfo only active when Floating)
    HudSolvedLayout solved = SolveHudLayout(cfg, aspectRatio, st.isDriftScreen, editedSlot, editedAxis, st.speedoBoostActive, st.speedoDlc3Active);

    const float fullUiW = kUiRefHeightPx * solved.aspectRatio;
    const float uiOriginX = (st.visBaseW - fullUiW) * 0.5f;

    // Resolve per-slot alignment/mirror parameters for active slots and TeammateInfo docking
    auto resolveSlotAlignParams = [&](int slot, HudAnchor anchor, uint8_t* outContentH, bool* outCenterLine, bool* outMirror) {
        const auto& elCfg = cfg.elements[slot];
        const HudSlotAlignKind kind = GetHudSlotAlignKind(slot);
        uint8_t contentH = ResolveHudContentHAlign(HUD_ALIGN_AUTO, anchor);
        bool centerLine = false;
        bool mirror = false;
        if (kind == HUD_ALIGN_KIND_ALIGN || kind == HUD_ALIGN_KIND_TIMING) {
            const HudContentAlign activeAlign = (cfg.enabled && elCfg.customized) ? elCfg.align : HUD_ALIGN_AUTO;
            contentH = ResolveHudContentHAlign(activeAlign, anchor);
            centerLine = (kind == HUD_ALIGN_KIND_TIMING) && (activeAlign == HUD_ALIGN_CENTER_LINE);
        } else if (kind == HUD_ALIGN_KIND_MIRROR) {
            const HudMirrorMode activeMir = (cfg.enabled && elCfg.customized) ? elCfg.mirror : HUD_MIRROR_AUTO;
            mirror = ResolveHudMirror(activeMir, anchor);
        }
        if (outContentH) *outContentH = contentH;
        if (outCenterLine) *outCenterLine = centerLine;
        if (outMirror) *outMirror = mirror;
    };

    const HudDriverIconMode iconMode = cfg.enabled ? cfg.driverIconMode : HUD_DRIVER_ICON_DEFAULT;
    auto computeDriverIconGutter = [&](uint8_t hAlign, float boxL, float boxR, float effScale) -> float {
        if (iconMode == HUD_DRIVER_ICON_DEFAULT) {
            return 40.0f * effScale;
        }
        if (iconMode == HUD_DRIVER_ICON_HANGING) {
            const float need = 38.0f * effScale;
            if (hAlign == 0u) {
                return std::max(0.0f, need - (boxL - uiOriginX));
            }
            if (hAlign == 2u) {
                return std::max(0.0f, need - ((uiOriginX + fullUiW) - boxR));
            }
        }
        return 0.0f;
    };

    for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
        if (i == HUD_ELEM_PROXIMITY) continue;
        auto& bs = st.slots[i];
        if (bs.count == 0) continue;

        const auto& info = kHudElementSlots[i];

        // Special handling for Teammate Info (session_standings_teammate + teammate_health_bar)
        if (i == HUD_ELEM_TEAMMATE_INFO) {
            if (!cfg.enabled) {
                // Global scale only / safe zone only without custom HUD enabled
                if (bs.hiddenByMod) {
                    for (size_t t = 0; t < bs.count; ++t) {
                        if (bs.targets[t].valid) SetHudElementVisibleSafe(g_exeBase, bs.targets[t].elem, true);
                    }
                    bs.hiddenByMod = false;
                }
                if (!safeInset) {
                    const float effS = ComputeHudEffectiveScale(cfg, HUD_ELEM_TEAMMATE_CONTROLS);
                    if (std::fabs(effS - 1.0f) < 0.005f) {
                        RestoreSlotToVanilla(bs);
                    } else {
                        RestorePerElemAlignment(g_exeBase, bs.perElemAlign);
                        ApplySlotInnerNorms(bs, false);
                        float px = 0.0f, py = 1.0f;
                        GetHudAnchorElementPivot(info.defaultAnchor, &px, &py);
                        for (size_t t = 0; t < bs.count; ++t) {
                            auto& base = bs.targets[t];
                            if (!base.valid) continue;
                            if (SafeWriteElementLayout(g_exeBase, base.elem,
                                                       base.hAlign, base.vAlign,
                                                       base.marginTop, base.marginBottom, base.marginLeft, base.marginRight,
                                                       base.scaleX * effS, base.scaleY * effS, px, py)) {
                                base.modified = true;
                                PropagateLayoutAndTransformDirty(base.elem, base.parent);
                            }
                        }
                    }
                    continue;
                }
            }

            const HudTeammateInfoMode tmMode = cfg.enabled ? cfg.teammateInfoMode : HUD_TEAMMATE_BELOW_CONTROLS;
            if (tmMode == HUD_TEAMMATE_OFF) {
                for (size_t t = 0; t < bs.count; ++t) {
                    if (bs.targets[t].valid && bs.targets[t].elem) {
                        SetHudElementVisibleSafe(g_exeBase, bs.targets[t].elem, false);
                    }
                }
                bs.hiddenByMod = true;
                continue;
            }
            if (bs.hiddenByMod) {
                for (size_t t = 0; t < bs.count; ++t) {
                    if (bs.targets[t].valid && bs.targets[t].elem) {
                        SetHudElementVisibleSafe(g_exeBase, bs.targets[t].elem, true);
                    }
                }
                bs.hiddenByMod = false;
            }

            ApplySlotInnerNorms(bs, true);

            float dockL = 0.0f, dockR = 0.0f, dockCx = 0.0f, dockT = 0.0f;
            float dockScale = 1.0f;
            uint8_t dockH = 0u;
            float spineInset = 0.0f;
            float rpMeasuredW = 340.0f;
            bool alignUnderCenterBlock = false;
            st.teammateUnderRacePositions = (tmMode == HUD_TEAMMATE_UNDER_RACE_POSITIONS);

            if (tmMode == HUD_TEAMMATE_BELOW_CONTROLS) {
                const auto& ctrlSl = solved.slots[HUD_ELEM_TEAMMATE_CONTROLS];
                const auto& ctrlCfg = cfg.elements[HUD_ELEM_TEAMMATE_CONTROLS];
                const HudAnchor ctrlAnchor = (cfg.enabled && ctrlCfg.customized)
                    ? ctrlCfg.anchor : kHudElementSlots[HUD_ELEM_TEAMMATE_CONTROLS].defaultAnchor;
                resolveSlotAlignParams(HUD_ELEM_TEAMMATE_CONTROLS, ctrlAnchor, &dockH, nullptr, nullptr);
                dockScale = ctrlSl.effectiveScale;
                dockL = uiOriginX + ctrlSl.resolved.x * kUiPxPerVirtUnit;
                dockR = dockL + ctrlSl.resolved.w * kUiPxPerVirtUnit;
                dockCx = (dockL + dockR) * 0.5f;
                dockT = ctrlSl.resolved.y * kUiPxPerVirtUnit + 148.0f * dockScale;
                spineInset = computeDriverIconGutter(dockH, dockL, dockR, dockScale);
            } else if (tmMode == HUD_TEAMMATE_UNDER_RACE_POSITIONS) {
                const auto& rpSl = solved.slots[HUD_ELEM_RACE_POSITIONS];
                const auto& rpCfg = cfg.elements[HUD_ELEM_RACE_POSITIONS];
                const HudAnchor rpAnchor = (cfg.enabled && rpCfg.customized)
                    ? rpCfg.anchor : kHudElementSlots[HUD_ELEM_RACE_POSITIONS].defaultAnchor;
                resolveSlotAlignParams(HUD_ELEM_RACE_POSITIONS, rpAnchor, &dockH, nullptr, nullptr);
                dockScale = rpSl.effectiveScale;
                dockL = uiOriginX + rpSl.resolved.x * kUiPxPerVirtUnit;
                dockR = dockL + rpSl.resolved.w * kUiPxPerVirtUnit;
                dockCx = (dockL + dockR) * 0.5f;

                float rpH = kHudElementSlots[HUD_ELEM_RACE_POSITIONS].nominalH;
                if (st.slots[HUD_ELEM_RACE_POSITIONS].count > 0 && st.slots[HUD_ELEM_RACE_POSITIONS].targets[0].valid) {
                    float rRect[4] = {};
                    if (SafeReadRect(st.slots[HUD_ELEM_RACE_POSITIONS].targets[0].elem, rRect)) {
                        if (rRect[2] >= 120.0f && rRect[2] <= 520.0f) rpMeasuredW = rRect[2];
                        if (rRect[3] >= 120.0f && rRect[3] <= 360.0f) rpH = rRect[3];
                    }
                }
                st.lastDockedRpW = rpMeasuredW;
                st.lastDockedRpH = rpH;
                dockT = rpSl.resolved.y * kUiPxPerVirtUnit + (rpH + 10.0f) * dockScale;
                spineInset = computeDriverIconGutter(dockH, dockL, dockR, dockScale);
                alignUnderCenterBlock = (dockH == 1u);
            } else {
                // HUD_TEAMMATE_FLOATING
                const auto& tmSl = solved.slots[HUD_ELEM_TEAMMATE_INFO];
                const auto& tmCfg = cfg.elements[HUD_ELEM_TEAMMATE_INFO];
                const HudAnchor tmAnchor = (cfg.enabled && tmCfg.customized)
                    ? tmCfg.anchor : kHudElementSlots[HUD_ELEM_TEAMMATE_INFO].defaultAnchor;
                resolveSlotAlignParams(HUD_ELEM_TEAMMATE_INFO, tmAnchor, &dockH, nullptr, nullptr);
                dockScale = tmSl.effectiveScale;
                dockL = uiOriginX + tmSl.resolved.x * kUiPxPerVirtUnit;
                dockR = dockL + tmSl.resolved.w * kUiPxPerVirtUnit;
                dockCx = (dockL + dockR) * 0.5f;
                dockT = tmSl.resolved.y * kUiPxPerVirtUnit;
                spineInset = computeDriverIconGutter(dockH, dockL, dockR, dockScale);
            }

            const uint8_t elemH = alignUnderCenterBlock ? 0u : dockH;
            ApplyPerElemAlignment(g_exeBase, bs.perElemAlign, elemH, false, false, iconMode, 0u);

            const float usePivX = (elemH == 0u) ? 0.0f : ((elemH == 1u) ? 0.5f : 1.0f);
            for (size_t t = 0; t < bs.count; ++t) {
                auto& base = bs.targets[t];
                if (!base.valid) continue;
                const float px = base.parentBaseX - st.visBaseX;
                const float py = base.parentBaseY - st.visBaseY;
                const float pw = base.parentBaseW;
                const float rawRelX = (elemH == 0u) ? base.relXLeft : ((elemH == 1u) ? base.relXCenter : base.relXRight);
                const float offX = (t > 0) ? (rawRelX * dockScale) : 0.0f;
                const float offY = (t > 0) ? (base.relYTop * dockScale) : 0.0f;
                float mL = 0.0f, mR = 0.0f;
                if (alignUnderCenterBlock) {
                    const float targetL = dockCx - (rpMeasuredW * 0.5f) * dockScale;
                    mL = (targetL + offX) - px;
                    mR = -mL;
                } else if (elemH == 0u) {
                    mL = (dockL + spineInset + offX) - px;
                    mR = -mL;
                } else if (elemH == 1u) {
                    const float dx = (dockCx + offX) - (px + pw * 0.5f);
                    mL = 0.5f * dx;
                    mR = -0.5f * dx;
                } else {
                    mR = (px + pw) - (dockR - spineInset + offX);
                    mL = -mR;
                }
                const float mT = (dockT + offY) - py;
                const float mB = -mT;
                if (SafeWriteElementLayout(g_exeBase, base.elem,
                                           elemH, 0u, mT, mB, mL, mR,
                                           base.scaleX * dockScale, base.scaleY * dockScale,
                                           usePivX, 0.0f)) {
                    base.appliedMarginLeft = mL;
                    base.appliedMarginBottom = mB;
                    base.modified = true;
                    PropagateLayoutAndTransformDirty(base.elem, base.parent);
                }
            }
            continue;
        }

        const auto& sl = solved.slots[i];
        const auto& elCfg = cfg.elements[i];

        // TeammateControls & RacePositions (when TeammateInfo is docked or DriverIcon customized) always get custom placement
        const bool forceCustomForTeammate = cfg.enabled && (
            i == HUD_ELEM_TEAMMATE_CONTROLS ||
            (i == HUD_ELEM_RACE_POSITIONS && (cfg.teammateInfoMode == HUD_TEAMMATE_UNDER_RACE_POSITIONS ||
                                              iconMode != HUD_DRIVER_ICON_DEFAULT)));
        const bool wantCustomPos = safeInset || (cfg.enabled && (elCfg.customized || sl.wasPushed)) || forceCustomForTeammate;
        const bool wantScaleOnly = !wantCustomPos && (std::fabs(sl.effectiveScale - 1.0f) >= 0.005f);

        if (!wantCustomPos && !wantScaleOnly) {
            if (i == HUD_ELEM_DRIFT_SCORE) {
                if (st.isDriftScreen && IsHudMotionCurrentlyActive() && bs.count > 0 && bs.targets[0].valid) {
                    ApplyDriftComboSync(st, true);
                    auto& base = bs.targets[0];
                    if (SafeWriteElementLayout(g_exeBase, base.elem,
                                               0u, 0u, 0.0f, 0.0f, 0.0f, 0.0f,
                                               base.scaleX, base.scaleY, 0.5f, 0.5f)) {
                        base.modified = true;
                        PropagateLayoutAndTransformDirty(base.elem, base.parent);
                    }
                    continue;
                }
                ApplyDriftComboSync(st, false);
            }
            RestoreSlotToVanilla(bs);
            continue;
        }

        if (i == HUD_ELEM_DRIFT_SCORE) {
            ApplyDriftComboSync(st, true);
        }

        if (wantCustomPos) {
            ApplySlotInnerNorms(bs, true);

            const float boxL  = uiOriginX + sl.resolved.x * kUiPxPerVirtUnit;
            const float boxT  = sl.resolved.y * kUiPxPerVirtUnit;
            const float boxW  = sl.resolved.w * kUiPxPerVirtUnit;
            const float boxH  = sl.resolved.h * kUiPxPerVirtUnit;
            const float boxR  = boxL + boxW;
            const float boxB  = boxT + boxH;
            const float boxCx = boxL + boxW * 0.5f;
            const float boxCy = boxT + boxH * 0.5f;

            const HudAnchor activeAnchor = (cfg.enabled && elCfg.customized) ? elCfg.anchor : info.defaultAnchor;
            const HudSlotAlignKind alignKind = GetHudSlotAlignKind(i);
            uint8_t contentH = 0u;
            bool centerLine = false;
            bool mirror = false;
            resolveSlotAlignParams(i, activeAnchor, &contentH, &centerLine, &mirror);

            uint8_t hAlign = 0u;
            uint8_t vAlign = 0u;
            float pivX = 0.0f;
            float pivY = 0.0f;
            switch (activeAnchor) {
                case HUD_ANCHOR_TOP_LEFT:      hAlign = 0u; vAlign = 0u; pivX = 0.0f; pivY = 0.0f; break;
                case HUD_ANCHOR_TOP_CENTER:    hAlign = 1u; vAlign = 0u; pivX = 0.5f; pivY = 0.0f; break;
                case HUD_ANCHOR_TOP_RIGHT:     hAlign = 2u; vAlign = 0u; pivX = 1.0f; pivY = 0.0f; break;
                case HUD_ANCHOR_CENTER_LEFT:   hAlign = 0u; vAlign = 1u; pivX = 0.0f; pivY = 0.5f; break;
                case HUD_ANCHOR_CENTER_RIGHT:  hAlign = 2u; vAlign = 1u; pivX = 1.0f; pivY = 0.5f; break;
                case HUD_ANCHOR_BOTTOM_LEFT:   hAlign = 0u; vAlign = 2u; pivX = 0.0f; pivY = 1.0f; break;
                case HUD_ANCHOR_BOTTOM_CENTER: hAlign = 1u; vAlign = 2u; pivX = 0.5f; pivY = 1.0f; break;
                case HUD_ANCHOR_BOTTOM_RIGHT:  hAlign = 2u; vAlign = 2u; pivX = 1.0f; pivY = 1.0f; break;
                default: break;
            }

            if (alignKind == HUD_ALIGN_KIND_ALIGN || alignKind == HUD_ALIGN_KIND_TIMING) {
                hAlign = contentH;
                pivX = (contentH == 0u) ? 0.0f : ((contentH == 1u) ? 0.5f : 1.0f);
            }

            const bool hasContentOffsetX = (std::fabs(info.contentOffX) > 0.01f);
            const bool hasContentOffsetY = (std::fabs(info.contentOffY) > 0.01f);
            if (hasContentOffsetX && alignKind == HUD_ALIGN_KIND_NONE) {
                hAlign = 0u;
                pivX = 0.0f;
            }
            if (hasContentOffsetY) {
                vAlign = 0u;
                pivY = 0.0f;
            }
            // When TeammateInfo is docked under RacePositions, anchor RacePositions to the TOP of its expanded box
            if (i == HUD_ELEM_RACE_POSITIONS && cfg.teammateInfoMode == HUD_TEAMMATE_UNDER_RACE_POSITIONS) {
                vAlign = 0u;
                pivY = 0.0f;
            }

            if (alignKind != HUD_ALIGN_KIND_NONE) {
                ApplyPerElemAlignment(g_exeBase, bs.perElemAlign, contentH, centerLine, mirror, iconMode, vAlign);
            } else {
                RestorePerElemAlignment(g_exeBase, bs.perElemAlign);
            }

            float cOffX = info.contentOffX;
            float cOffY = info.contentOffY;
            HudSlotEffectiveNominalBox(i, cfg, nullptr, nullptr, &cOffX, &cOffY, st.speedoBoostActive, st.speedoDlc3Active);

            for (size_t t = 0; t < bs.count; ++t) {
                auto& base = bs.targets[t];
                if (!base.valid) continue;

                const float px = base.parentBaseX - st.visBaseX;
                const float py = base.parentBaseY - st.visBaseY;
                const float pw = base.parentBaseW;
                const float ph = base.parentBaseH;

                uint8_t useHAlign = hAlign;
                uint8_t useVAlign = vAlign;
                float usePivX = pivX;
                float usePivY = pivY;
                const float rawRelX = (useHAlign == 0u) ? base.relXLeft : ((useHAlign == 1u) ? base.relXCenter : base.relXRight);
                const float rawRelY = (useVAlign == 0u) ? base.relYTop  : ((useVAlign == 1u) ? base.relYCenter : base.relYBottom);
                const float offX = (t > 0) ? (rawRelX * sl.effectiveScale) : 0.0f;
                const float offY = (t > 0) ? (rawRelY * sl.effectiveScale) : 0.0f;
                float mL = 0.0f, mR = 0.0f;
                float mT = 0.0f, mB = 0.0f;

                if (i == HUD_ELEM_TEAMMATE_CONTROLS) {
                    // commands (220x140 D-pad HUD) at top of slot, aligned horizontally to contentH inside [boxL..boxR]
                    useVAlign = 0u;
                    usePivY = 0.0f;
                    useHAlign = 0u;
                    usePivX = 0.0f;
                    const float cmdW = 220.0f * sl.effectiveScale;
                    float targetL = boxL;
                    if (contentH == 1u) {
                        targetL = boxL + (boxW - cmdW) * 0.5f;
                    } else if (contentH == 2u) {
                        targetL = boxR - cmdW;
                    }
                    mL = targetL - px;
                    mR = -mL;
                    mT = boxT - py;
                    mB = -mT;
                } else {
                    const float rpGutter = (i == HUD_ELEM_RACE_POSITIONS)
                        ? computeDriverIconGutter(useHAlign, boxL, boxR, sl.effectiveScale)
                        : 0.0f;
                    // Zero-sum margins (mL + mR == 0, mT + mB == 0) preserve desiredSize == contentSize
                    if (useHAlign == 0u) {
                        const float leftOffset = (i == HUD_ELEM_RACE_POSITIONS)
                            ? rpGutter
                            : (-cOffX * sl.effectiveScale);
                        const float targetL = (boxL + leftOffset) + offX;
                        mL = targetL - px;
                        mR = -mL;
                    } else if (useHAlign == 1u) {
                        const float dx = (boxCx + offX) - (px + pw * 0.5f);
                        mL = 0.5f * dx;
                        mR = -0.5f * dx;
                    } else {
                        const float rightInset = (i == HUD_ELEM_RACE_POSITIONS)
                            ? rpGutter
                            : ((cOffX < -0.01f) ? (-cOffX * sl.effectiveScale) : 0.0f);
                        const float targetR = (boxR - rightInset) + offX;
                        mR = (px + pw) - targetR;
                        mL = -mR;
                    }

                    if (useVAlign == 0u) {
                        const float targetT = (boxT - cOffY * sl.effectiveScale) + offY;
                        mT = targetT - py;
                        mB = -mT;
                    } else if (useVAlign == 1u) {
                        const float dy = (boxCy + offY) - (py + ph * 0.5f);
                        mT = 0.5f * dy;
                        mB = -0.5f * dy;
                    } else {
                        const float targetB = boxB + offY;
                        mB = (py + ph) - targetB;
                        mT = -mB;
                    }
                }

                if (SafeWriteElementLayout(
                        g_exeBase,
                        base.elem,
                        useHAlign, useVAlign,
                        mT, mB, mL, mR,
                        base.scaleX * sl.effectiveScale,
                        base.scaleY * sl.effectiveScale,
                        usePivX, usePivY)) {
                    base.appliedMarginLeft = mL;
                    base.appliedMarginBottom = mB;
                    base.modified = true;
                    PropagateLayoutAndTransformDirty(base.elem, base.parent);
                }
            }
        } else {
            // Global scale only on a vanilla-positioned slot: keep vanilla margins/inner norms, scale around default anchor pivot
            RestorePerElemAlignment(g_exeBase, bs.perElemAlign);
            ApplySlotInnerNorms(bs, false);
            float px = 0.5f, py = 0.5f;
            GetHudAnchorElementPivot(info.defaultAnchor, &px, &py);
            for (size_t t = 0; t < bs.count; ++t) {
                auto& base = bs.targets[t];
                if (!base.valid) continue;

                if (i == HUD_ELEM_DRIFT_SCORE) {
                    // drift_combo is promoted to 1920x1080 with children synced; scale around ring top-center (960, 140)
                    if (SafeWriteElementLayout(
                            g_exeBase,
                            base.elem,
                            0u, 0u,
                            0.0f, 0.0f, 0.0f, 0.0f,
                            base.scaleX * sl.effectiveScale,
                            base.scaleY * sl.effectiveScale,
                            0.5f, 140.0f / kUiRefHeightPx)) {
                        base.modified = true;
                        PropagateLayoutAndTransformDirty(base.elem, base.parent);
                    }
                    continue;
                }

                float usePx = (info.contentOffX > 0.0f) ? 0.5f : px;
                float usePy = (info.contentOffY > 0.0f) ? 0.15f : py;
                if (SafeWriteElementLayout(
                        g_exeBase,
                        base.elem,
                        base.hAlign, base.vAlign,
                        base.marginTop, base.marginBottom, base.marginLeft, base.marginRight,
                        base.scaleX * sl.effectiveScale,
                        base.scaleY * sl.effectiveScale,
                        usePx, usePy)) {
                    base.modified = true;
                    PropagateLayoutAndTransformDirty(base.elem, base.parent);
                }
            }
        }
    }
}

HudLayoutScreenState* FindOrCreateScreenState(void* screen) {
    for (size_t i = 0; i < kMaxTrackedHudScreens; ++i) {
        if (g_screens[i].screen == screen) return &g_screens[i];
    }
    for (size_t i = 0; i < kMaxTrackedHudScreens; ++i) {
        if (g_screens[i].screen == nullptr) {
            g_screens[i].Clear();
            g_screens[i].screen = screen;
            g_activeHudCount.fetch_add(1, std::memory_order_relaxed);
            return &g_screens[i];
        }
    }
    g_screens[0].Clear();
    g_screens[0].screen = screen;
    return &g_screens[0];
}

float GetHudVirtualWidthUnits(float aspectRatio) {
    return 100.0f * ClampF(aspectRatio, 1.20f, 4.00f);
}

HudSafeZone ComputeHudSafeZone(const HudLayoutSettings& cfg, float aspectRatio) {
    const float virtW = GetHudVirtualWidthUnits(aspectRatio);
    const float virtH = 100.0f;
    const float wPct  = ClampF(cfg.safeZoneWidthPct,  kHudSafeZoneWidthMinPct,  kHudSafeZoneMaxPct);
    const float hPct  = ClampF(cfg.safeZoneHeightPct, kHudSafeZoneHeightMinPct, kHudSafeZoneMaxPct);

    HudSafeZone sz{};
    sz.width   = virtW * (wPct * 0.01f);
    sz.height  = virtH * (hPct * 0.01f);
    sz.left    = (virtW - sz.width) * 0.5f;
    sz.right   = sz.left + sz.width;
    sz.top     = (virtH - sz.height) * 0.5f;
    sz.bottom  = sz.top + sz.height;
    sz.isInset = (wPct < kHudSafeZoneMaxPct - 0.1f) || (hPct < kHudSafeZoneMaxPct - 0.1f);
    return sz;
}

HudRect ComputeHudRequestedRect(HudAnchor anchor, float x, float y, float w, float h, const HudSafeZone& sz) {
    float ux = sz.left;
    float uy = sz.top;

    switch (anchor) {
        case HUD_ANCHOR_TOP_LEFT:
        case HUD_ANCHOR_CENTER_LEFT:
        case HUD_ANCHOR_BOTTOM_LEFT:
            ux = sz.left + x;
            break;
        case HUD_ANCHOR_TOP_CENTER:
        case HUD_ANCHOR_BOTTOM_CENTER:
            ux = sz.left + (sz.width - w) * 0.5f + x;
            break;
        case HUD_ANCHOR_TOP_RIGHT:
        case HUD_ANCHOR_CENTER_RIGHT:
        case HUD_ANCHOR_BOTTOM_RIGHT:
            ux = (sz.right - w) - x;
            break;
        default:
            ux = sz.left + x;
            break;
    }

    switch (anchor) {
        case HUD_ANCHOR_TOP_LEFT:
        case HUD_ANCHOR_TOP_CENTER:
        case HUD_ANCHOR_TOP_RIGHT:
            uy = sz.top + y;
            break;
        case HUD_ANCHOR_CENTER_LEFT:
        case HUD_ANCHOR_CENTER_RIGHT:
            uy = sz.top + (sz.height - h) * 0.5f + y;
            break;
        case HUD_ANCHOR_BOTTOM_LEFT:
        case HUD_ANCHOR_BOTTOM_CENTER:
        case HUD_ANCHOR_BOTTOM_RIGHT:
            uy = (sz.bottom - h) - y;
            break;
        default:
            uy = sz.top + y;
            break;
    }

    HudRect r{};
    r.w = w;
    r.h = h;
    r.x = ClampF(ux, sz.left, std::max(sz.left, sz.right - w));
    r.y = ClampF(uy, sz.top,  std::max(sz.top,  sz.bottom - h));
    return r;
}

} // namespace

void InitHudLayout(uintptr_t exeBase) {
    g_exeBase = exeBase;
    NotifyHudLayoutChanged(-1, HUD_EDIT_AXIS_BOTH);
}

void NotifyHudLayoutChanged(int editedSlot, HudEditAxis editedAxis) {
    const auto& cfg = GetSettings().hudLayout;
    const bool active = cfg.enabled ||
                        (std::fabs(cfg.globalScalePct - kHudScaleDefaultPct) >= 0.1f) ||
                        (cfg.safeZoneWidthPct < kHudSafeZoneMaxPct - 0.1f) ||
                        (cfg.safeZoneHeightPct < kHudSafeZoneMaxPct - 0.1f) ||
                        (std::fabs(cfg.minimapRadiusPct - kHudMinimapRadiusDefaultPct) >= 0.5f) ||
                        (std::fabs(cfg.minimapIconSizePct - kHudMinimapIconSizeDefaultPct) >= 0.5f) ||
                        cfg.minimapIconAutoScale ||
                        (cfg.minimapType != kHudMinimapTypeDefault) ||
                        (cfg.minimapAutoRotate != kHudMinimapAutoRotateDefault) ||
                        (std::fabs(cfg.minimapBgOpacityPct - kHudMinimapBgOpacityDefaultPct) >= 0.5f) ||
                        (cfg.elements[HUD_ELEM_PROXIMITY].customized &&
                         std::fabs(cfg.elements[HUD_ELEM_PROXIMITY].scalePct - kHudScaleDefaultPct) >= 0.5f);
    {
        std::lock_guard<std::mutex> lock(g_layoutMutex);
        g_liveSnapshot = cfg;
        g_lastEditedSlot = editedSlot;
        g_lastEditedAxis = editedAxis;
    }
    SetMinimapBehaviorConfig(cfg.minimapType, cfg.minimapAutoRotate);
    g_layoutActiveFlag.store(active, std::memory_order_relaxed);
    g_layoutRevision.fetch_add(1, std::memory_order_release);
}

float GetHudViewportAspectRatio() {
    ULONGLONG now = GetTickCount64();
    if (g_lastAspectPollTick == 0 || (now - g_lastAspectPollTick) > 500) {
        g_cachedAspect = QueryViewportAspectFresh();
        g_lastAspectPollTick = now;
    }
    return g_cachedAspect;
}

float ComputeHudEffectiveScale(const HudLayoutSettings& cfg, int slot) {
    if (slot < 0 || slot >= HUD_ELEM_COUNT) return 1.0f;
    float globalS = ClampF(cfg.globalScalePct, kHudScaleMinPct, kHudScaleMaxPct) * 0.01f;
    float elemS = 1.0f;
    if ((cfg.enabled || slot == HUD_ELEM_PROXIMITY) && cfg.elements[slot].customized) {
        elemS = ClampF(cfg.elements[slot].scalePct, kHudScaleMinPct, kHudScaleMaxPct) * 0.01f;
    }
    return ClampF(globalS * elemS, kHudEffectiveScaleMin, kHudEffectiveScaleMax);
}

float ComputeHudMinimapIconScale(const HudLayoutSettings& cfg) {
    float scale = ClampF(cfg.minimapIconSizePct, kHudMinimapIconSizeMinPct, kHudMinimapIconSizeMaxPct) * 0.01f;
    if (cfg.minimapIconAutoScale) {
        float rad = 1.0f;
        if (cfg.minimapType == HUD_MINIMAP_TYPE_FULL_VIEW) {
            const float fvHalfSpan = GetMinimapFullViewHalfSpanMeters();
            rad = (fvHalfSpan > 1.0f) ? ClampF(fvHalfSpan / 300.0f, 1.0f, 5.0f) : 2.25f;
        } else {
            rad = ClampF(cfg.minimapRadiusPct, kHudMinimapRadiusMinPct, kHudMinimapRadiusMaxPct) * 0.01f;
        }
        if (rad > 1.0f) {
            scale /= std::sqrt(rad);
        }
    }
    return ClampF(scale, kHudMinimapIconScaleMin, kHudMinimapIconScaleMax);
}

void GetHudAnchorScreenPoint(HudAnchor anchor, const HudSafeZone& sz, float* outAx, float* outAy) {
    const float midX = (sz.left + sz.right) * 0.5f;
    const float midY = (sz.top + sz.bottom) * 0.5f;
    float ax = sz.left;
    float ay = sz.top;
    switch (anchor) {
        case HUD_ANCHOR_TOP_LEFT:      ax = sz.left;  ay = sz.top;    break;
        case HUD_ANCHOR_TOP_CENTER:    ax = midX;     ay = sz.top;    break;
        case HUD_ANCHOR_TOP_RIGHT:     ax = sz.right; ay = sz.top;    break;
        case HUD_ANCHOR_CENTER_LEFT:   ax = sz.left;  ay = midY;      break;
        case HUD_ANCHOR_CENTER_RIGHT:  ax = sz.right; ay = midY;      break;
        case HUD_ANCHOR_BOTTOM_LEFT:   ax = sz.left;  ay = sz.bottom; break;
        case HUD_ANCHOR_BOTTOM_CENTER: ax = midX;     ay = sz.bottom; break;
        case HUD_ANCHOR_BOTTOM_RIGHT:  ax = sz.right; ay = sz.bottom; break;
        default: break;
    }
    if (outAx) *outAx = ax;
    if (outAy) *outAy = ay;
}

void GetHudAnchorElementPivot(HudAnchor anchor, float* outPx, float* outPy) {
    float px = 0.0f;
    float py = 0.0f;
    switch (anchor) {
        case HUD_ANCHOR_TOP_LEFT:      px = 0.0f; py = 0.0f; break;
        case HUD_ANCHOR_TOP_CENTER:    px = 0.5f; py = 0.0f; break;
        case HUD_ANCHOR_TOP_RIGHT:     px = 1.0f; py = 0.0f; break;
        case HUD_ANCHOR_CENTER_LEFT:   px = 0.0f; py = 0.5f; break;
        case HUD_ANCHOR_CENTER_RIGHT:  px = 1.0f; py = 0.5f; break;
        case HUD_ANCHOR_BOTTOM_LEFT:   px = 0.0f; py = 1.0f; break;
        case HUD_ANCHOR_BOTTOM_CENTER: px = 0.5f; py = 1.0f; break;
        case HUD_ANCHOR_BOTTOM_RIGHT:  px = 1.0f; py = 1.0f; break;
        default: break;
    }
    if (outPx) *outPx = px;
    if (outPy) *outPy = py;
}

void GetHudElementSliderBounds(const HudLayoutSettings& cfg, int slot, float aspectRatio,
                               float* outMinX, float* outMaxX, float* outMinY, float* outMaxY) {
    const HudSafeZone sz = ComputeHudSafeZone(cfg, aspectRatio);
    float nw = 200.0f, nh = 100.0f;
    HudSlotEffectiveNominalBox(slot, cfg, &nw, &nh, nullptr, nullptr,
                               IsActiveHudSpeedoBoost(), IsActiveHudDlc3());
    const float uw = nw / kUiPxPerVirtUnit;
    const float uh = nh / kUiPxPerVirtUnit;
    const float effScale = ComputeHudEffectiveScale(cfg, slot);
    const float w = uw * effScale;
    const float h = uh * effScale;

    const HudAnchor anchor = (slot >= 0 && slot < HUD_ELEM_COUNT)
        ? cfg.elements[slot].anchor
        : HUD_ANCHOR_TOP_LEFT;

    const float availX = std::max(0.0f, sz.width - w);
    const float availY = std::max(0.0f, sz.height - h);

    float minX = 0.0f, maxX = RoundToStep(availX, kHudPosStepUnits);
    float minY = 0.0f, maxY = RoundToStep(availY, kHudPosStepUnits);

    if (anchor == HUD_ANCHOR_TOP_CENTER || anchor == HUD_ANCHOR_BOTTOM_CENTER) {
        float halfX = RoundToStep(availX * 0.5f, kHudPosStepUnits);
        minX = -halfX;
        maxX = +halfX;
    }
    if (anchor == HUD_ANCHOR_CENTER_LEFT || anchor == HUD_ANCHOR_CENTER_RIGHT) {
        float halfY = RoundToStep(availY * 0.5f, kHudPosStepUnits);
        minY = -halfY;
        maxY = +halfY;
    }

    if (maxX < minX + kHudPosStepUnits) maxX = minX + kHudPosStepUnits;
    if (maxY < minY + kHudPosStepUnits) maxY = minY + kHudPosStepUnits;

    if (outMinX) *outMinX = minX;
    if (outMaxX) *outMaxX = maxX;
    if (outMinY) *outMinY = minY;
    if (outMaxY) *outMaxY = maxY;
}

HudSolvedLayout SolveHudLayout(const HudLayoutSettings& cfg,
                               float aspectRatio,
                               bool includeDriftOnly,
                               int editedSlot,
                               HudEditAxis editedAxis,
                               bool speedoHasBoost,
                               bool speedoHasDlc3) {
    HudSolvedLayout out{};
    out.aspectRatio = ClampF(aspectRatio, 1.20f, 4.00f);
    out.virtW = GetHudVirtualWidthUnits(out.aspectRatio);
    out.virtH = 100.0f;
    out.safeZone = ComputeHudSafeZone(cfg, out.aspectRatio);

    // 1. Compute active flags, effective scales, and requested rects for all slots inside Safe Zone
    for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
        auto& sl = out.slots[i];
        const auto& info = kHudElementSlots[i];
        sl.active = HudSlotIsActiveInLayout(i, cfg) && (includeDriftOnly || !info.isDriftOnly);
        sl.effectiveScale = ComputeHudEffectiveScale(cfg, i);

        float nw = 200.0f, nh = 100.0f;
        HudSlotEffectiveNominalBox(i, cfg, &nw, &nh, nullptr, nullptr, speedoHasBoost, speedoHasDlc3);
        float w = (nw / kUiPxPerVirtUnit) * sl.effectiveScale;
        float h = (nh / kUiPxPerVirtUnit) * sl.effectiveScale;

        HudAnchor anchor = (cfg.enabled && cfg.elements[i].customized) ? cfg.elements[i].anchor : info.defaultAnchor;
        float rx = (cfg.enabled && cfg.elements[i].customized) ? cfg.elements[i].x : info.defaultX;
        float ry = (cfg.enabled && cfg.elements[i].customized) ? cfg.elements[i].y : info.defaultY;

        sl.requested = ComputeHudRequestedRect(anchor, rx, ry, w, h, out.safeZone);
        sl.resolved = sl.requested;
        sl.wasPushed = false;
        sl.isOverlapping = false;
    }

    // 2. Overlap resolution (when Prevent Overlap is ON and layout/safe zone is active)
    if (cfg.preventOverlap && (cfg.enabled || out.safeZone.isInset)) {
        HudRect placed[HUD_ELEM_COUNT]{};
        size_t placedCount = 0;

        // First resolve all non-edited active slots in deterministic priority order (0..12)
        for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
            if (i == editedSlot) continue;
            auto& sl = out.slots[i];
            if (!sl.active) continue;

            sl.resolved = FindNearestValidPos(
                sl.requested, placed, placedCount, out.safeZone, kHudOverlapGapUnits, HUD_EDIT_AXIS_BOTH);
            sl.wasPushed = (std::fabs(sl.resolved.x - sl.requested.x) > 0.05f ||
                            std::fabs(sl.resolved.y - sl.requested.y) > 0.05f);
            placed[placedCount++] = sl.resolved;
        }

        // Finally resolve the currently edited slot against all locked neighbors
        if (editedSlot >= 0 && editedSlot < HUD_ELEM_COUNT && out.slots[editedSlot].active) {
            auto& sl = out.slots[editedSlot];
            sl.resolved = FindNearestValidPos(
                sl.requested, placed, placedCount, out.safeZone, kHudOverlapGapUnits, editedAxis);
            sl.wasPushed = (std::fabs(sl.resolved.x - sl.requested.x) > 0.05f ||
                            std::fabs(sl.resolved.y - sl.requested.y) > 0.05f);
        }
    }

    // 3. Mark any residual overlaps (e.g. when Prevent Overlap is OFF, or screen overcrowded)
    for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
        if (!out.slots[i].active) continue;
        for (int j = i + 1; j < HUD_ELEM_COUNT; ++j) {
            if (!out.slots[j].active) continue;
            if (RectsOverlapPadded(out.slots[i].resolved, out.slots[j].resolved, 0.0f)) {
                out.slots[i].isOverlapping = true;
                out.slots[j].isOverlapping = true;
            }
        }
    }

    return out;
}

bool IsHudLayoutRuntimeActive() {
    return g_layoutActiveFlag.load(std::memory_order_relaxed);
}

void UpdateHudLayoutForScreen(void* screen, void* visCtrl, const char* factoryName) {
    if (!screen || !visCtrl || g_exeBase == 0) return;

    HudLayoutScreenState* st = FindOrCreateScreenState(screen);
    if (!st) return;

    st->visCtrl = visCtrl;
    if (factoryName && std::strstr(factoryName, "drift") != nullptr) {
        st->isDriftScreen = true;
    }
    if (factoryName && std::strstr(factoryName, "dlc3") != nullptr) {
        g_activeHudDlc3.store(true, std::memory_order_relaxed);
    }

    HudLayoutSettings snap{};
    int editedSlot = -1;
    HudEditAxis editedAxis = HUD_EDIT_AXIS_BOTH;
    {
        std::lock_guard<std::mutex> lock(g_layoutMutex);
        snap = g_liveSnapshot;
        editedSlot = g_lastEditedSlot;
        editedAxis = g_lastEditedAxis;
    }

    // Always apply minimap texture style, background opacity, and behavior hook (even when Custom HUD is Off)
    ApplyMinimapSettings(*st, snap);

    const uint64_t rev = g_layoutRevision.load(std::memory_order_acquire);
    const float aspect = GetHudViewportAspectRatio();
    const bool wantDriftMotionSync = st->isDriftScreen && IsHudMotionCurrentlyActive();

    if (!st->targetsCached) {
        // Only cache targets if layout/global scale is active OR Drift HUD motion sync is needed
        if (!IsHudLayoutRuntimeActive() && !wantDriftMotionSync) {
            return;
        }
        CacheHudLayoutTargets(*st);
        if (!st->targetsCached) return;
    }

    bool stateDrifted = false;
    {
        const bool boostNow = DetectSpeedoBoostActive(st->speedoBoostPosElem);
        const bool dlc3Now  = DetectSpeedoDlc3Active(st->speedoDlc3BgElem);
        if (boostNow != st->speedoBoostActive || dlc3Now != st->speedoDlc3Active) {
            st->speedoBoostActive = boostNow;
            st->speedoDlc3Active  = dlc3Now;
            g_activeSpeedoBoost.store(boostNow, std::memory_order_relaxed);
            if (dlc3Now) {
                g_activeHudDlc3.store(true, std::memory_order_relaxed);
            }
            UpdateSpeedoInnerNorms(*st, boostNow, dlc3Now);
            if (GetSettings().logVerbose) {
                float effW = 0.0f, effH = 0.0f;
                HudSlotEffectiveNominalBox(HUD_ELEM_SPEEDOMETER, snap, &effW, &effH, nullptr, nullptr, boostNow, dlc3Now);
                LogInfo("[HUDLayout] Speedometer state -> boost=%s dlc3=%s (%.0fx%.0f, screen=%p)",
                        boostNow ? "ON" : "OFF", dlc3Now ? "ON" : "OFF", effW, effH, st->screen);
            }
            stateDrifted = true;
        }
    }
    // Guard against late visual_states (normal / dlc_3) overwriting FlashbackCounter NullElement0 margins
    {
        const auto& fbSlot = st->slots[HUD_ELEM_FLASHBACK_COUNTER];
        if (fbSlot.count > 0 && fbSlot.targets[0].valid && fbSlot.targets[0].modified) {
            if (SafeMarginsDrifted(fbSlot.targets[0].elem,
                                   fbSlot.targets[0].appliedMarginLeft,
                                   fbSlot.targets[0].appliedMarginBottom)) {
                stateDrifted = true;
            }
        }
    }

    // Re-sync docked Teammate Info if Race Positions' measured width/height changed (e.g. objective_driver or name width)
    if (!stateDrifted && st->teammateUnderRacePositions) {
        const auto& rpSlot = st->slots[HUD_ELEM_RACE_POSITIONS];
        if (rpSlot.count > 0 && rpSlot.targets[0].valid) {
            float rRect[4] = {};
            if (SafeReadRect(rpSlot.targets[0].elem, rRect)) {
                const bool wChanged = (rRect[2] >= 120.0f && rRect[2] <= 520.0f &&
                                       std::fabs(rRect[2] - st->lastDockedRpW) > 1.5f);
                const bool hChanged = (rRect[3] >= 120.0f && rRect[3] <= 360.0f &&
                                       std::fabs(rRect[3] - st->lastDockedRpH) > 1.5f);
                if (wChanged || hChanged) {
                    stateDrifted = true;
                }
            }
        }
    }

    // Keep minimap icons synced once HudMinimapControl::InitIcons spawns them OR when Full View halfSpan updates Auto-Scale
    if (!stateDrifted && (st->minimapIconsModified || st->minimapIconsWantOverride ||
                          (snap.minimapIconAutoScale && snap.minimapType == HUD_MINIMAP_TYPE_FULL_VIEW))) {
        if (!st->minimapIconsElem) {
            EnsureMinimapControlCached(*st);
        }
        if (st->minimapIconsElem) {
            const size_t curIconCount = SafeReadDirectChildCount(st->minimapIconsElem);
            const float desiredIconScale = ComputeHudMinimapIconScale(snap);
            if ((curIconCount > 0 && curIconCount != st->appliedMinimapIconCount) ||
                std::fabs(desiredIconScale - st->appliedMinimapIconScale) >= 0.005f) {
                stateDrifted = true;
            }
        }
    }

    // Keep proximity marker pivots synced once HudProximityMarkersControl::Init spawns them
    if (!stateDrifted && (st->proximityModified || st->proximityWantOverride) && st->proximityBaseElem) {
        const size_t curCount = SafeReadDirectChildCount(st->proximityBaseElem);
        const float desiredScale = ComputeHudEffectiveScale(snap, HUD_ELEM_PROXIMITY);
        if ((curCount > 0 && curCount != st->appliedProximityChildCount) ||
            std::fabs(desiredScale - st->appliedProximityScale) >= 0.005f) {
            stateDrifted = true;
        }
    }

    // Keep Inside Row entrant spacing synced live when driver badges toggle during a race
    RefreshPerElemDynamicIcons(g_exeBase, st->slots[HUD_ELEM_RACE_POSITIONS].perElemAlign);
    RefreshPerElemDynamicIcons(g_exeBase, st->slots[HUD_ELEM_TEAMMATE_INFO].perElemAlign);

    if (!stateDrifted &&
        st->appliedRevision == rev &&
        st->appliedDriftMotionSync == wantDriftMotionSync &&
        std::fabs(st->appliedAspect - aspect) < 0.005f) {
        return;
    }

    ApplySolvedLayoutToScreen(*st, snap, aspect, editedSlot, editedAxis);
    st->appliedRevision = rev;
    st->appliedAspect = aspect;
    st->appliedDriftMotionSync = wantDriftMotionSync;
}

void OnHudScreenDestroyedForLayout(void* screen) {
    if (!screen) return;
    for (size_t i = 0; i < kMaxTrackedHudScreens; ++i) {
        if (g_screens[i].screen == screen) {
            RestoreAllSlotsToVanilla(g_screens[i]);
            g_screens[i].Clear();
            int prev = g_activeHudCount.fetch_sub(1, std::memory_order_relaxed);
            if (prev <= 1) {
                g_activeHudCount.store(0, std::memory_order_relaxed);
                g_activeSpeedoBoost.store(false, std::memory_order_relaxed);
                g_activeHudDlc3.store(false, std::memory_order_relaxed);
                ResetMinimapBehaviorRuntimeState();
            }
            return;
        }
    }
}

bool IsActiveHudSpeedoBoost() {
    return g_activeSpeedoBoost.load(std::memory_order_relaxed);
}

bool IsActiveHudDlc3() {
    return g_activeHudDlc3.load(std::memory_order_relaxed);
}

void GetSpeedoNormMargins(bool boostActive, bool dlc3Active,
                          float* rpmMT, float* rpmMB, float* rpmML, float* rpmMR,
                          float* dlcMT, float* dlcMB, float* dlcML, float* dlcMR) {
    if (boostActive) {
        if (rpmMT) *rpmMT = 31.0f;
        if (rpmMB) *rpmMB = dlc3Active ? 16.0f : 9.0f;
        if (rpmML) *rpmML = 31.0f;
        if (rpmMR) *rpmMR = 31.0f;
        if (dlcMT) *dlcMT = 11.0f;
        if (dlcMB) *dlcMB = dlc3Active ? -4.0f : -11.0f;
        if (dlcML) *dlcML = 11.0f;
        if (dlcMR) *dlcMR = 11.0f;
    } else if (dlc3Active) {
        if (rpmMT) *rpmMT = 18.0f;
        if (rpmMB) *rpmMB = 16.0f;
        if (rpmML) *rpmML = 16.0f;
        if (rpmMR) *rpmMR = 16.0f;
        if (dlcMT) *dlcMT = -2.0f;
        if (dlcMB) *dlcMB = -4.0f;
        if (dlcML) *dlcML = -4.0f;
        if (dlcMR) *dlcMR = -4.0f;
    } else {
        if (rpmMT) *rpmMT = -2.0f;
        if (rpmMB) *rpmMB = -18.0f;
        if (rpmML) *rpmML = -2.0f;
        if (rpmMR) *rpmMR = 0.0f;
        if (dlcMT) *dlcMT = -22.0f;
        if (dlcMB) *dlcMB = -38.0f;
        if (dlcML) *dlcML = -22.0f;
        if (dlcMR) *dlcMR = -20.0f;
    }
}

} // namespace glmod
