#include "hud/hud_element_align.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cmath>

namespace glmod {
namespace {

constexpr uintptr_t kRvaFindChildById           = 0x008CE900;
constexpr uintptr_t kRvaSetVisible              = 0x008E3090;
constexpr uintptr_t kRvaElemLock                = 0x00906640;
constexpr uintptr_t kRvaElemUnlock              = 0x00906950;
constexpr uintptr_t kRvaVtableTextElement1      = 0x01557030;
constexpr uintptr_t kRvaVtableTextElement2      = 0x01554390;
constexpr uintptr_t kRvaVtableHorizStackLayout  = 0x01557628;

constexpr uintptr_t kOffElemParent              = 0x028;
constexpr uintptr_t kOffElemChildrenBegin       = 0x038;
constexpr uintptr_t kOffElemChildrenEnd         = 0x040;
constexpr uintptr_t kOffElemWidth               = 0x120;
constexpr uintptr_t kOffElemHeight              = 0x124;
constexpr uintptr_t kOffElemHAlign              = 0x128;
constexpr uintptr_t kOffElemMarginTop           = 0x12C;
constexpr uintptr_t kOffElemMarginBottom        = 0x130;
constexpr uintptr_t kOffElemMarginLeft          = 0x134;
constexpr uintptr_t kOffElemMarginRight         = 0x138;
constexpr uintptr_t kOffElemChildLayout         = 0x160;
constexpr uintptr_t kOffElemPivotX              = 0x180;
constexpr uintptr_t kOffElemPivotY              = 0x184;
constexpr uintptr_t kOffElemVisible             = 0x268;
constexpr uintptr_t kOffElemLock                = 0x2A0;
constexpr uintptr_t kOffElemLayoutRect          = 0x2D8;
constexpr uintptr_t kOffElemDesiredSize         = 0x2F0;
constexpr uintptr_t kOffElemVisualDirty         = 0x300;
constexpr uintptr_t kOffElemDirtyVisual         = 0x301;
constexpr uintptr_t kOffElemDirtyLayout         = 0x304;
constexpr uintptr_t kOffElemDirtyChildLayout    = 0x305;
constexpr uintptr_t kOffElemSelfTfDirty         = 0x306;
constexpr uintptr_t kOffElemDirtyTransform      = 0x307;

constexpr uintptr_t kOffTextJustification       = 0x39C;
constexpr uintptr_t kOffTextCacheA              = 0x4A0;
constexpr uintptr_t kOffTextCacheB              = 0x500;

constexpr uintptr_t kOffHStackSpacing           = 0x08;
constexpr uintptr_t kOffHStackInverted          = 0x0C;

using FnFindChildById = void*(*)(void* elem, const char* id);
using FnSetVisible    = void(*)(void* elem, bool visible);
using FnElemLock      = void(*)(void* lockObj);

bool IsTextElementRaw(uintptr_t exeBase, void* elem) {
    if (!elem || exeBase == 0) return false;
    uintptr_t vt = *reinterpret_cast<const uintptr_t*>(elem);
    return (vt == exeBase + kRvaVtableTextElement1) || (vt == exeBase + kRvaVtableTextElement2);
}

bool IsHorizStackLayoutRaw(uintptr_t exeBase, void* layoutObj) {
    if (!layoutObj || exeBase == 0) return false;
    uintptr_t vt = *reinterpret_cast<const uintptr_t*>(layoutObj);
    return vt == (exeBase + kRvaVtableHorizStackLayout);
}

uint32_t HAlignToTextJust(uint8_t hAlign) {
    if (hAlign == 2u) return 1u; // right
    if (hAlign == 1u) return 2u; // centre
    return 0u;                   // left
}

void SafePropagateDirtyUp(void* startParent, bool layout, bool transform, bool visual) {
    if (!startParent) return;
    __try {
        uintptr_t cur = reinterpret_cast<uintptr_t>(startParent);
        for (int depth = 0; depth < 32 && cur > 0x10000; ++depth) {
            if (layout) {
                *reinterpret_cast<uint8_t*>(cur + kOffElemDirtyChildLayout) = 1;
                float w = *reinterpret_cast<const float*>(cur + kOffElemWidth);
                float h = *reinterpret_cast<const float*>(cur + kOffElemHeight);
                if (w < 0.0f || h < 0.0f) {
                    *reinterpret_cast<uint8_t*>(cur + kOffElemDirtyLayout) = 1;
                }
            }
            if (transform) {
                *reinterpret_cast<uint8_t*>(cur + kOffElemDirtyTransform) = 1;
            }
            if (visual) {
                *reinterpret_cast<uint8_t*>(cur + kOffElemDirtyVisual) = 1;
            }
            void* next = *reinterpret_cast<void* const*>(cur + kOffElemParent);
            cur = reinterpret_cast<uintptr_t>(next);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void* SafeFindChild(uintptr_t exeBase, void* elem, const char* id) {
    if (!exeBase || !elem || !id) return nullptr;
    __try {
        auto fn = reinterpret_cast<FnFindChildById>(exeBase + kRvaFindChildById);
        return fn(elem, id);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

void* SafeReadParent(void* elem) {
    if (!elem) return nullptr;
    __try {
        return *reinterpret_cast<void* const*>(reinterpret_cast<uintptr_t>(elem) + kOffElemParent);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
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

bool SafeReadDesiredWidth(void* elem, float* outW) {
    if (!elem || !outW) return false;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        float w = *reinterpret_cast<const float*>(b + kOffElemDesiredSize);
        float mL = *reinterpret_cast<const float*>(b + kOffElemMarginLeft);
        float mR = *reinterpret_cast<const float*>(b + kOffElemMarginRight);
        float contentW = w - (mL + mR);
        if (std::isfinite(contentW) && contentW > 1.0f && contentW < 1920.0f) {
            *outW = contentW;
            return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadVisible(void* elem) {
    if (!elem) return false;
    __try {
        return *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(elem) + kOffElemVisible) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadMarginLeft(void* elem, float* outML) {
    if (!elem || !outML) return false;
    __try {
        float v = *reinterpret_cast<const float*>(reinterpret_cast<uintptr_t>(elem) + kOffElemMarginLeft);
        if (!std::isfinite(v)) return false;
        *outML = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadMarginTop(void* elem, float* outMT) {
    if (!elem || !outMT) return false;
    __try {
        float v = *reinterpret_cast<const float*>(reinterpret_cast<uintptr_t>(elem) + kOffElemMarginTop);
        if (!std::isfinite(v)) return false;
        *outMT = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadLayoutWidth(void* elem, float* outW) {
    if (!elem || !outW) return false;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        if (*reinterpret_cast<const uint8_t*>(b + kOffElemVisible) == 0) return false;
        float lw = *reinterpret_cast<const float*>(b + kOffElemLayoutRect + 8);
        if (std::isfinite(lw) && lw > 1.0f && lw < 1920.0f) {
            *outW = lw;
            return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeSnapshotNode(uintptr_t exeBase, void* elem, HudAlignNodeSnap* out) {
    if (!exeBase || !elem || !out) return false;
    __try {
        uintptr_t b = reinterpret_cast<uintptr_t>(elem);
        out->elem        = elem;
        out->parent      = *reinterpret_cast<void* const*>(b + kOffElemParent);
        out->isText      = IsTextElementRaw(exeBase, elem);
        out->origHAlign  = *reinterpret_cast<const uint8_t*>(b + kOffElemHAlign);
        out->origVisible = *reinterpret_cast<const uint8_t*>(b + kOffElemVisible);
        out->origWidth   = *reinterpret_cast<const float*>(b + kOffElemWidth);
        out->origHeight  = *reinterpret_cast<const float*>(b + kOffElemHeight);
        out->origMarginL = *reinterpret_cast<const float*>(b + kOffElemMarginLeft);
        out->origMarginR = *reinterpret_cast<const float*>(b + kOffElemMarginRight);
        out->origMarginT = *reinterpret_cast<const float*>(b + kOffElemMarginTop);
        out->origMarginB = *reinterpret_cast<const float*>(b + kOffElemMarginBottom);
        out->origTextJust = out->isText ? *reinterpret_cast<const uint32_t*>(b + kOffTextJustification) : 0u;

        void* cl = *reinterpret_cast<void* const*>(b + kOffElemChildLayout);
        if (cl && IsHorizStackLayoutRaw(exeBase, cl)) {
            out->hasHStack = true;
            out->origHStackSpacing  = *reinterpret_cast<const float*>(reinterpret_cast<uintptr_t>(cl) + kOffHStackSpacing);
            out->origHStackInverted = *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(cl) + kOffHStackInverted);
        } else {
            out->hasHStack = false;
            out->origHStackSpacing  = 0.0f;
            out->origHStackInverted = 0u;
        }

        float dw = 0.0f;
        out->origDesiredW = SafeReadDesiredWidth(elem, &dw) ? dw : 0.0f;
        const float pvx = *reinterpret_cast<const float*>(b + kOffElemPivotX);
        const float pvy = *reinterpret_cast<const float*>(b + kOffElemPivotY);
        out->origPivotX = std::isfinite(pvx) ? pvx : 0.5f;
        out->origPivotY = std::isfinite(pvy) ? pvy : 0.5f;
        out->pivotModified = false;
        out->pivotYModified = false;
        out->marginTopModified = false;
        out->marginBottomModified = false;
        out->modified = false;
        out->valid = true;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out->valid = false;
        return false;
    }
}

bool SafeSnapshotChildOrder(void* parent, HudChildOrderSnap* out) {
    if (!parent || !out) return false;
    void* kids[HudChildOrderSnap::kMaxChildren]{};
    size_t n = SafeReadDirectChildren(parent, kids, HudChildOrderSnap::kMaxChildren);
    if (n < 2) {
        out->valid = false;
        return false;
    }
    out->parent = parent;
    out->count = n;
    for (size_t i = 0; i < n; ++i) {
        out->origOrder[i] = kids[i];
    }
    out->modified = false;
    out->valid = true;
    return true;
}

// Write selected fields on a snapshotted node under lock and propagate dirty up the tree.
// Pass sentinel values to skip writing optional fields:
//   hAlign == 0xFF => leave unchanged; width <= -999.0f => leave unchanged;
//   setMarginsLR == false => leave margins unchanged; textJust == 0xFFFFFFFFu => leave unchanged;
//   hStackInv == 0xFF => leave unchanged; hStackSpacing <= -999.0f => leave unchanged.
void WriteNodeFields(uintptr_t exeBase, HudAlignNodeSnap& snap,
                     uint8_t hAlign,
                     bool setMarginsLR, float mL, float mR,
                     float width,
                     uint32_t textJust,
                     uint8_t hStackInv,
                     float hStackSpacing) {
    if (!exeBase || !snap.valid || !snap.elem) return;
    bool touchedVisual = false;
    bool ok = false;
    __try {
        auto fnLock   = reinterpret_cast<FnElemLock>(exeBase + kRvaElemLock);
        auto fnUnlock = reinterpret_cast<FnElemLock>(exeBase + kRvaElemUnlock);
        uintptr_t b = reinterpret_cast<uintptr_t>(snap.elem);
        void* lockObj = reinterpret_cast<void*>(b + kOffElemLock);
        fnLock(lockObj);

        if (hAlign != 0xFFu) {
            *reinterpret_cast<uint8_t*>(b + kOffElemHAlign) = hAlign;
        }
        if (setMarginsLR) {
            *reinterpret_cast<float*>(b + kOffElemMarginLeft)  = mL;
            *reinterpret_cast<float*>(b + kOffElemMarginRight) = mR;
        }
        if (width > -999.0f) {
            *reinterpret_cast<float*>(b + kOffElemWidth) = width;
        }
        if (snap.isText && textJust != 0xFFFFFFFFu) {
            *reinterpret_cast<uint32_t*>(b + kOffTextJustification) = textJust;
            *reinterpret_cast<uint8_t*>(b + kOffTextCacheA) = 0;
            *reinterpret_cast<uint8_t*>(b + kOffTextCacheB) = 0;
            *reinterpret_cast<uint8_t*>(b + kOffElemVisualDirty) = 1;
            *reinterpret_cast<uint8_t*>(b + kOffElemDirtyVisual) = 1;
            touchedVisual = true;
        }
        if (snap.hasHStack && (hStackInv != 0xFFu || hStackSpacing > -999.0f)) {
            void* cl = *reinterpret_cast<void* const*>(b + kOffElemChildLayout);
            if (cl && IsHorizStackLayoutRaw(exeBase, cl)) {
                if (hStackInv != 0xFFu) {
                    *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(cl) + kOffHStackInverted) = hStackInv;
                }
                if (hStackSpacing > -999.0f) {
                    *reinterpret_cast<float*>(reinterpret_cast<uintptr_t>(cl) + kOffHStackSpacing) = hStackSpacing;
                }
            }
        }

        *reinterpret_cast<uint8_t*>(b + kOffElemDirtyLayout) = 1;
        *reinterpret_cast<uint8_t*>(b + kOffElemDirtyChildLayout) = 1;
        *reinterpret_cast<uint8_t*>(b + kOffElemSelfTfDirty) = 1;
        *reinterpret_cast<uint8_t*>(b + kOffElemDirtyTransform) = 1;

        fnUnlock(lockObj);
        ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    if (ok) {
        snap.modified = true;
        SafePropagateDirtyUp(snap.parent, true, true, touchedVisual);
    }
}

// Write transform pivot.x so (animated) scale/rotation stays anchored to an alignment edge.
void WriteNodePivotX(uintptr_t exeBase, HudAlignNodeSnap& snap, float pivotX) {
    if (!exeBase || !snap.valid || !snap.elem) return;
    bool ok = false;
    __try {
        auto fnLock   = reinterpret_cast<FnElemLock>(exeBase + kRvaElemLock);
        auto fnUnlock = reinterpret_cast<FnElemLock>(exeBase + kRvaElemUnlock);
        uintptr_t b = reinterpret_cast<uintptr_t>(snap.elem);
        void* lockObj = reinterpret_cast<void*>(b + kOffElemLock);
        fnLock(lockObj);
        *reinterpret_cast<float*>(b + kOffElemPivotX) = pivotX;
        *reinterpret_cast<uint8_t*>(b + kOffElemSelfTfDirty) = 1;
        *reinterpret_cast<uint8_t*>(b + kOffElemDirtyTransform) = 1;
        fnUnlock(lockObj);
        ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    if (ok) {
        snap.pivotModified = (std::fabs(pivotX - snap.origPivotX) > 1e-4f);
        SafePropagateDirtyUp(snap.parent, false, true, false);
    }
}

void WriteNodePivotXY(uintptr_t exeBase, HudAlignNodeSnap& snap, float pivotX, float pivotY) {
    if (!exeBase || !snap.valid || !snap.elem) return;
    bool ok = false;
    __try {
        auto fnLock   = reinterpret_cast<FnElemLock>(exeBase + kRvaElemLock);
        auto fnUnlock = reinterpret_cast<FnElemLock>(exeBase + kRvaElemUnlock);
        uintptr_t b = reinterpret_cast<uintptr_t>(snap.elem);
        void* lockObj = reinterpret_cast<void*>(b + kOffElemLock);
        fnLock(lockObj);
        *reinterpret_cast<float*>(b + kOffElemPivotX) = pivotX;
        *reinterpret_cast<float*>(b + kOffElemPivotY) = pivotY;
        *reinterpret_cast<uint8_t*>(b + kOffElemSelfTfDirty) = 1;
        *reinterpret_cast<uint8_t*>(b + kOffElemDirtyTransform) = 1;
        fnUnlock(lockObj);
        ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    if (ok) {
        snap.pivotModified = (std::fabs(pivotX - snap.origPivotX) > 1e-4f);
        snap.pivotYModified = (std::fabs(pivotY - snap.origPivotY) > 1e-4f);
        SafePropagateDirtyUp(snap.parent, false, true, false);
    }
}

void WriteNodeMarginTop(uintptr_t exeBase, HudAlignNodeSnap& snap, float mTop) {
    if (!exeBase || !snap.valid || !snap.elem) return;
    bool ok = false;
    __try {
        auto fnLock   = reinterpret_cast<FnElemLock>(exeBase + kRvaElemLock);
        auto fnUnlock = reinterpret_cast<FnElemLock>(exeBase + kRvaElemUnlock);
        uintptr_t b = reinterpret_cast<uintptr_t>(snap.elem);
        void* lockObj = reinterpret_cast<void*>(b + kOffElemLock);
        fnLock(lockObj);
        *reinterpret_cast<float*>(b + kOffElemMarginTop) = mTop;
        *reinterpret_cast<uint8_t*>(b + kOffElemDirtyLayout) = 1;
        *reinterpret_cast<uint8_t*>(b + kOffElemDirtyChildLayout) = 1;
        *reinterpret_cast<uint8_t*>(b + kOffElemSelfTfDirty) = 1;
        *reinterpret_cast<uint8_t*>(b + kOffElemDirtyTransform) = 1;
        fnUnlock(lockObj);
        ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    if (ok) {
        snap.marginTopModified = (std::fabs(mTop - snap.origMarginT) > 1e-4f);
        SafePropagateDirtyUp(snap.parent, true, true, false);
    }
}

void WriteNodeMarginBottom(uintptr_t exeBase, HudAlignNodeSnap& snap, float mBot) {
    if (!exeBase || !snap.valid || !snap.elem) return;
    bool ok = false;
    __try {
        auto fnLock   = reinterpret_cast<FnElemLock>(exeBase + kRvaElemLock);
        auto fnUnlock = reinterpret_cast<FnElemLock>(exeBase + kRvaElemUnlock);
        uintptr_t b = reinterpret_cast<uintptr_t>(snap.elem);
        void* lockObj = reinterpret_cast<void*>(b + kOffElemLock);
        fnLock(lockObj);
        *reinterpret_cast<float*>(b + kOffElemMarginBottom) = mBot;
        *reinterpret_cast<uint8_t*>(b + kOffElemDirtyLayout) = 1;
        *reinterpret_cast<uint8_t*>(b + kOffElemDirtyChildLayout) = 1;
        *reinterpret_cast<uint8_t*>(b + kOffElemSelfTfDirty) = 1;
        *reinterpret_cast<uint8_t*>(b + kOffElemDirtyTransform) = 1;
        fnUnlock(lockObj);
        ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    if (ok) {
        snap.marginBottomModified = (std::fabs(mBot - snap.origMarginB) > 1e-4f);
        SafePropagateDirtyUp(snap.parent, true, true, false);
    }
}

void RestoreNodeSnap(uintptr_t exeBase, HudAlignNodeSnap& snap, bool restoreVisibility = false) {
    if (exeBase && snap.valid && snap.elem && (snap.pivotModified || snap.pivotYModified)) {
        WriteNodePivotXY(exeBase, snap, snap.origPivotX, snap.origPivotY);
        snap.pivotModified = false;
        snap.pivotYModified = false;
    }
    if (exeBase && snap.valid && snap.elem && snap.marginTopModified) {
        WriteNodeMarginTop(exeBase, snap, snap.origMarginT);
        snap.marginTopModified = false;
    }
    if (exeBase && snap.valid && snap.elem && snap.marginBottomModified) {
        WriteNodeMarginBottom(exeBase, snap, snap.origMarginB);
        snap.marginBottomModified = false;
    }
    if (!exeBase || !snap.valid || !snap.elem || !snap.modified) return;
    if (restoreVisibility) {
        SetHudElementVisibleSafe(exeBase, snap.elem, snap.origVisible != 0);
    }
    WriteNodeFields(
        exeBase, snap,
        snap.origHAlign,
        true, snap.origMarginL, snap.origMarginR,
        snap.origWidth,
        snap.isText ? snap.origTextJust : 0xFFFFFFFFu,
        snap.hasHStack ? snap.origHStackInverted : 0xFFu,
        snap.hasHStack ? snap.origHStackSpacing : -1000.0f);
    snap.modified = false;
}

// Safely permute m_children in-place using exact original pointers (no allocations, verified pointer set).
bool ApplyChildPermutation(uintptr_t exeBase, HudChildOrderSnap& snap, const void* const* newOrder, size_t n) {
    if (!exeBase || !snap.valid || !snap.parent || !newOrder || n != snap.count) return false;
    bool ok = false;
    void* parentOfParent = nullptr;
    __try {
        auto fnLock   = reinterpret_cast<FnElemLock>(exeBase + kRvaElemLock);
        auto fnUnlock = reinterpret_cast<FnElemLock>(exeBase + kRvaElemUnlock);
        uintptr_t b = reinterpret_cast<uintptr_t>(snap.parent);
        void* lockObj = reinterpret_cast<void*>(b + kOffElemLock);
        fnLock(lockObj);

        auto** begin = *reinterpret_cast<void***>(b + kOffElemChildrenBegin);
        auto** end   = *reinterpret_cast<void***>(b + kOffElemChildrenEnd);
        if (begin && end && static_cast<size_t>(end - begin) == n) {
            // Verify every requested pointer exists in current vector (bijection check)
            bool allFound = true;
            for (size_t i = 0; i < n; ++i) {
                bool found = false;
                for (size_t j = 0; j < n; ++j) {
                    if (begin[j] == newOrder[i]) {
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    allFound = false;
                    break;
                }
            }
            if (allFound) {
                for (size_t i = 0; i < n; ++i) {
                    begin[i] = const_cast<void*>(newOrder[i]);
                }
                *reinterpret_cast<uint8_t*>(b + kOffElemDirtyLayout) = 1;
                *reinterpret_cast<uint8_t*>(b + kOffElemDirtyChildLayout) = 1;
                *reinterpret_cast<uint8_t*>(b + kOffElemDirtyTransform) = 1;
                parentOfParent = *reinterpret_cast<void* const*>(b + kOffElemParent);
                ok = true;
            }
        }

        fnUnlock(lockObj);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    if (ok) {
        snap.modified = true;
        SafePropagateDirtyUp(parentOfParent, true, true, false);
    }
    return ok;
}

void RestoreChildOrder(uintptr_t exeBase, HudChildOrderSnap& snap) {
    if (!snap.valid || !snap.modified) return;
    if (ApplyChildPermutation(exeBase, snap, snap.origOrder, snap.count)) {
        snap.modified = false;
    }
}

// ---- Entrant helper (shared by Race Positions & Teammate Info) ----

void BindEntrant(uintptr_t exeBase, void* entrantRoot, HudEntrantBinding& dst) {
    dst = {};
    if (!exeBase || !entrantRoot) return;
    SafeSnapshotNode(exeBase, entrantRoot, &dst.rootSnap);

    void* posEl  = SafeFindChild(exeBase, entrantRoot, "player_position");
    void* nameEl = SafeFindChild(exeBase, entrantRoot, "player_name");
    void* resEl  = SafeFindChild(exeBase, entrantRoot, "player_result");
    void* sysEl  = SafeFindChild(exeBase, entrantRoot, "system_icon");
    void* clsEl  = SafeFindChild(exeBase, entrantRoot, "class_icon");
    void* posBg  = SafeFindChild(exeBase, entrantRoot, "pos_bg");
    void* dlcBg  = SafeFindChild(exeBase, entrantRoot, "bg");

    if (posEl)  SafeSnapshotNode(exeBase, posEl,  &dst.posText);
    if (nameEl) SafeSnapshotNode(exeBase, nameEl, &dst.nameText);
    if (resEl)  SafeSnapshotNode(exeBase, resEl,  &dst.resultText);
    if (sysEl)  SafeSnapshotNode(exeBase, sysEl,  &dst.sysIcon);
    if (clsEl)  SafeSnapshotNode(exeBase, clsEl,  &dst.classIcon);
    if (posBg)  SafeSnapshotNode(exeBase, posBg,  &dst.dlc3PosBg);
    if (dlcBg)  SafeSnapshotNode(exeBase, dlcBg,  &dst.dlc3Bg);

    // Name+delta horizontal stacker is parent of player_name
    void* nameStack = nameEl ? SafeReadParent(nameEl) : nullptr;
    if (nameStack && nameStack != entrantRoot) {
        SafeSnapshotNode(exeBase, nameStack, &dst.nameStack);
    }

    // Walk container holding posEl (either entrantRoot directly, or DLC3 inner NullElement)
    void* rowContainer = posEl ? SafeReadParent(posEl) : entrantRoot;
    if (!rowContainer) rowContainer = entrantRoot;

    // Find 2px vertical pipe divider inside rowContainer (width ~ 2.0f)
    void* rowKids[12]{};
    size_t nRow = SafeReadDirectChildren(rowContainer, rowKids, 12);
    for (size_t i = 0; i < nRow; ++i) {
        void* ch = rowKids[i];
        if (!ch || ch == posEl || ch == nameStack) continue;
        HudAlignNodeSnap tmp{};
        if (SafeSnapshotNode(exeBase, ch, &tmp)) {
            if (!tmp.isText && tmp.origWidth >= 1.0f && tmp.origWidth <= 4.0f &&
                tmp.origHeight >= 18.0f && tmp.origHeight <= 36.0f) {
                dst.pipeRect = tmp;
                break;
            }
        }
    }

    // Find 0-width icon outer container (first child of entrantRoot with origWidth == 0.0f)
    void* rootKids[8]{};
    size_t nRoot = SafeReadDirectChildren(entrantRoot, rootKids, 8);
    for (size_t i = 0; i < nRoot; ++i) {
        void* ch = rootKids[i];
        if (!ch || ch == posEl || ch == nameStack || ch == dst.pipeRect.elem) continue;
        HudAlignNodeSnap tmp{};
        if (SafeSnapshotNode(exeBase, ch, &tmp) && std::fabs(tmp.origWidth) < 0.1f) {
            dst.iconOuter = tmp;
            void* sub[4]{};
            if (SafeReadDirectChildren(ch, sub, 4) >= 1) {
                SafeSnapshotNode(exeBase, sub[0], &dst.iconStack);
                void* ik[6]{};
                size_t nik = SafeReadDirectChildren(sub[0], ik, 6);
                dst.iconKidCount = 0;
                for (size_t k = 0; k < nik && dst.iconKidCount < 6; ++k) {
                    if (SafeSnapshotNode(exeBase, ik[k], &dst.iconKids[dst.iconKidCount])) {
                        ++dst.iconKidCount;
                    }
                }
            }
            break;
        }
    }

    dst.valid = dst.posText.valid || dst.nameText.valid;
}

int CountVisibleEntrantIcons(const HudEntrantBinding& e) {
    int count = 0;
    for (size_t k = 0; k < e.iconKidCount; ++k) {
        if (e.iconKids[k].valid && SafeReadVisible(e.iconKids[k].elem)) {
            ++count;
        }
    }
    return count;
}

float ComputeInsideRowIconWidth(int visIcons) {
    if (visIcons <= 0) return 0.0f;
    return 32.0f + 12.0f * static_cast<float>(visIcons - 1);
}

void MeasureEntrantPartWidths(const HudEntrantBinding& e,
                              float* outNameW, float* outClassW, float* outSysW, float* outResW) {
    float nameW = 0.0f, classW = 0.0f, sysW = 0.0f, resW = 0.0f;
    if (e.nameText.valid)   SafeReadLayoutWidth(e.nameText.elem, &nameW);
    if (e.classIcon.valid)  SafeReadLayoutWidth(e.classIcon.elem, &classW);
    if (e.sysIcon.valid)    SafeReadLayoutWidth(e.sysIcon.elem, &sysW);
    if (e.resultText.valid) SafeReadLayoutWidth(e.resultText.elem, &resW);
    if (outNameW)  *outNameW  = nameW;
    if (outClassW) *outClassW = classW;
    if (outSysW)   *outSysW   = sysW;
    if (outResW)   *outResW   = resW;
}

void ApplyEntrantLayout(uintptr_t exeBase, HudEntrantBinding& e, bool mirrorRight, uint8_t rootHAlign,
                        HudDriverIconMode iconMode) {
    if (!e.valid) return;
    if (rootHAlign != 0xFFu && e.rootSnap.valid) {
        const bool hasDlc3Indent = std::fabs(e.rootSnap.origMarginL) > 1.0f;
        if (hasDlc3Indent) {
            const float mL = (rootHAlign == 0u) ? e.rootSnap.origMarginL : 0.0f;
            const float mR = mirrorRight ? e.rootSnap.origMarginL : 0.0f;
            WriteNodeFields(exeBase, e.rootSnap, rootHAlign, true, mL, mR, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        } else {
            WriteNodeFields(exeBase, e.rootSnap, rootHAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
    }
    if (e.dlc3PosBg.valid) {
        if (mirrorRight) {
            WriteNodeFields(exeBase, e.dlc3PosBg, 2u, true, 0.0f, e.dlc3PosBg.origMarginL, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        } else {
            RestoreNodeSnap(exeBase, e.dlc3PosBg);
        }
    }
    if (e.dlc3Bg.valid) {
        if (mirrorRight) {
            WriteNodeFields(exeBase, e.dlc3Bg, 0u, true, 0.0f, e.dlc3Bg.origMarginL, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
            WriteNodePivotX(exeBase, e.dlc3Bg, 0.0f);
        } else {
            RestoreNodeSnap(exeBase, e.dlc3Bg);
        }
    }

    const float baseGutter = e.classIcon.valid
        ? std::max(0.0f, e.classIcon.origMarginL)
        : std::max(38.0f, e.nameText.valid ? e.nameText.origMarginL : 40.0f);

    if (iconMode == HUD_DRIVER_ICON_BEFORE_NAME) {
        const int visIcons = CountVisibleEntrantIcons(e);
        const float iconAdvance = (visIcons > 0) ? (ComputeInsideRowIconWidth(visIcons) + 4.0f) : 0.0f;
        e.lastVisibleIconCount = visIcons;
        e.lastNameW = e.lastClassW = e.lastSysW = e.lastResultW = -1.0f;

        if (!mirrorRight) {
            // Left / Center Before Name: [pos] | [icon?] [name] [delta]
            RestoreNodeSnap(exeBase, e.posText);
            RestoreNodeSnap(exeBase, e.pipeRect);
            RestoreNodeSnap(exeBase, e.classIcon);
            RestoreNodeSnap(exeBase, e.nameText);
            RestoreNodeSnap(exeBase, e.sysIcon);
            RestoreNodeSnap(exeBase, e.resultText);

            if (e.iconOuter.valid) {
                WriteNodeFields(exeBase, e.iconOuter, 0u, true, 38.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
            }
            if (e.iconStack.valid) {
                WriteNodeFields(exeBase, e.iconStack, 0u, true, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0u, -1000.0f);
                for (size_t k = 0; k < e.iconKidCount; ++k) {
                    auto& ik = e.iconKids[k];
                    WriteNodeFields(exeBase, ik, 0u, true, 0.0f, ik.origMarginL, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
                }
            }
            if (e.nameStack.valid) {
                WriteNodeFields(exeBase, e.nameStack, 0u, true, iconAdvance, 0.0f, -1000.0f, 0xFFFFFFFFu, 0u, -1000.0f);
            }
            return;
        }

        // Right Before Name: [delta] [name] [icon?] | [pos]
        if (e.iconOuter.valid) {
            WriteNodeFields(exeBase, e.iconOuter, 2u, true, 0.0f, 38.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        if (e.iconStack.valid) {
            WriteNodeFields(exeBase, e.iconStack, 2u, true, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 1u, -1000.0f);
            for (size_t k = 0; k < e.iconKidCount; ++k) {
                RestoreNodeSnap(exeBase, e.iconKids[k]);
            }
        }
        if (e.posText.valid) {
            WriteNodeFields(exeBase, e.posText, 2u, true, e.posText.origMarginR, e.posText.origMarginL, -1000.0f, 1u, 0xFFu, -1000.0f);
        }
        if (e.pipeRect.valid) {
            WriteNodeFields(exeBase, e.pipeRect, 2u, true, e.pipeRect.origMarginR, e.pipeRect.origMarginL, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        if (e.nameStack.valid) {
            WriteNodeFields(exeBase, e.nameStack, 2u, true, 0.0f, baseGutter + iconAdvance, -1000.0f, 0xFFFFFFFFu, 1u, -1000.0f);
        }
        if (e.classIcon.valid) {
            WriteNodeFields(exeBase, e.classIcon, 0u, true, e.classIcon.origMarginR, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        if (e.nameText.valid) {
            const float nMR = e.classIcon.valid ? e.nameText.origMarginL : 0.0f;
            WriteNodeFields(exeBase, e.nameText, 2u, true, 0.0f, nMR, -1000.0f, 1u, 0xFFu, -1000.0f);
        }
        if (e.sysIcon.valid) {
            WriteNodeFields(exeBase, e.sysIcon, 0u, true, e.sysIcon.origMarginR, e.sysIcon.origMarginL, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        if (e.resultText.valid) {
            WriteNodeFields(exeBase, e.resultText, 0u, true, e.resultText.origMarginR, e.resultText.origMarginL, -1000.0f, 1u, 0xFFu, -1000.0f);
        }
        return;
    }

    if (iconMode == HUD_DRIVER_ICON_AFTER_NAME || iconMode == HUD_DRIVER_ICON_AFTER_GAP) {
        const int visIcons = CountVisibleEntrantIcons(e);
        float nameW = 0.0f, classW = 0.0f, sysW = 0.0f, resW = 0.0f;
        MeasureEntrantPartWidths(e, &nameW, &classW, &sysW, &resW);
        e.lastVisibleIconCount = visIcons;
        e.lastNameW   = nameW;
        e.lastClassW  = classW;
        e.lastSysW    = sysW;
        e.lastResultW = resW;

        constexpr float kIconGap = 6.0f;
        const float iconW = ComputeInsideRowIconWidth(visIcons);
        const float iconAdvance = (visIcons > 0) ? (iconW + kIconGap) : 0.0f;
        const float effNameW = (nameW > 1.0f) ? nameW : 140.0f;
        const float nameEnd = (classW > 1.0f)
            ? (32.0f + classW + effNameW)
            : (baseGutter + effNameW);

        float rowEnd = nameEnd;
        if (sysW > 1.0f) rowEnd += 5.0f + sysW; // spacing 20 + m.left -15 = +5
        if (resW > 1.0f) rowEnd += 20.0f + resW;

        const bool isAfterGap = (iconMode == HUD_DRIVER_ICON_AFTER_GAP);
        const float iconOffset = (isAfterGap ? rowEnd : nameEnd) + kIconGap;

        // Reserve iconAdvance on the child immediately preceding the icon so nameStack grows cleanly
        float nameTrailAdd = 0.0f;
        float sysTrailAdd  = 0.0f;
        float resTrailAdd  = 0.0f;
        if (visIcons > 0) {
            if (!isAfterGap) {
                nameTrailAdd = iconAdvance;
            } else if (resW > 1.0f) {
                resTrailAdd = iconAdvance;
            } else if (sysW > 1.0f) {
                sysTrailAdd = iconAdvance;
            } else {
                nameTrailAdd = iconAdvance;
            }
        }

        if (!mirrorRight) {
            // Left / Center:
            //   After Name: [pos] | [name] [icon?]  [delta]
            //   After Gap:  [pos] | [name]  [delta] [icon?]
            RestoreNodeSnap(exeBase, e.posText);
            RestoreNodeSnap(exeBase, e.pipeRect);
            RestoreNodeSnap(exeBase, e.classIcon);

            if (e.iconOuter.valid) {
                WriteNodeFields(exeBase, e.iconOuter, 0u, true, iconOffset, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
            }
            if (e.iconStack.valid) {
                WriteNodeFields(exeBase, e.iconStack, 0u, true, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0u, -1000.0f);
                for (size_t k = 0; k < e.iconKidCount; ++k) {
                    auto& ik = e.iconKids[k];
                    WriteNodeFields(exeBase, ik, 0u, true, 0.0f, ik.origMarginL, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
                }
            }
            if (e.nameStack.valid) {
                RestoreNodeSnap(exeBase, e.nameStack);
            }
            if (e.nameText.valid) {
                if (nameTrailAdd > 0.0f) {
                    WriteNodeFields(exeBase, e.nameText, e.nameText.origHAlign, true,
                                    e.nameText.origMarginL, e.nameText.origMarginR + nameTrailAdd,
                                    -1000.0f, e.nameText.origTextJust, 0xFFu, -1000.0f);
                } else {
                    RestoreNodeSnap(exeBase, e.nameText);
                }
            }
            if (e.sysIcon.valid) {
                if (sysTrailAdd > 0.0f) {
                    WriteNodeFields(exeBase, e.sysIcon, e.sysIcon.origHAlign, true,
                                    e.sysIcon.origMarginL, e.sysIcon.origMarginR + sysTrailAdd,
                                    -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
                } else {
                    RestoreNodeSnap(exeBase, e.sysIcon);
                }
            }
            if (e.resultText.valid) {
                if (resTrailAdd > 0.0f) {
                    WriteNodeFields(exeBase, e.resultText, e.resultText.origHAlign, true,
                                    e.resultText.origMarginL, e.resultText.origMarginR + resTrailAdd,
                                    -1000.0f, e.resultText.origTextJust, 0xFFu, -1000.0f);
                } else {
                    RestoreNodeSnap(exeBase, e.resultText);
                }
            }
            return;
        }

        // Right:
        //   After Name: [delta]  [icon?] [name] | [pos]
        //   After Gap:  [icon?] [delta]  [name] | [pos]
        if (e.iconOuter.valid) {
            WriteNodeFields(exeBase, e.iconOuter, 2u, true, 0.0f, iconOffset, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        if (e.iconStack.valid) {
            WriteNodeFields(exeBase, e.iconStack, 2u, true, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 1u, -1000.0f);
            for (size_t k = 0; k < e.iconKidCount; ++k) {
                RestoreNodeSnap(exeBase, e.iconKids[k]);
            }
        }
        if (e.posText.valid) {
            WriteNodeFields(exeBase, e.posText, 2u, true, e.posText.origMarginR, e.posText.origMarginL, -1000.0f, 1u, 0xFFu, -1000.0f);
        }
        if (e.pipeRect.valid) {
            WriteNodeFields(exeBase, e.pipeRect, 2u, true, e.pipeRect.origMarginR, e.pipeRect.origMarginL, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        if (e.nameStack.valid) {
            WriteNodeFields(exeBase, e.nameStack, 2u, true, 0.0f, baseGutter, -1000.0f, 0xFFFFFFFFu, 1u, -1000.0f);
        }
        if (e.classIcon.valid) {
            WriteNodeFields(exeBase, e.classIcon, 0u, true, e.classIcon.origMarginR, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        if (e.nameText.valid) {
            const float nMR = e.classIcon.valid ? e.nameText.origMarginL : 0.0f;
            WriteNodeFields(exeBase, e.nameText, 2u, true, nameTrailAdd, nMR, -1000.0f, 1u, 0xFFu, -1000.0f);
        }
        if (e.sysIcon.valid) {
            WriteNodeFields(exeBase, e.sysIcon, 0u, true, e.sysIcon.origMarginR + sysTrailAdd, e.sysIcon.origMarginL, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        if (e.resultText.valid) {
            WriteNodeFields(exeBase, e.resultText, 0u, true, e.resultText.origMarginR + resTrailAdd, e.resultText.origMarginL, -1000.0f, 1u, 0xFFu, -1000.0f);
        }
        return;
    }

    e.lastVisibleIconCount = -1;
    e.lastNameW = e.lastClassW = e.lastSysW = e.lastResultW = -1.0f;

    if (!mirrorRight) {
        // Restore internal entrant children to exact vanilla Left-to-Right layout
        RestoreNodeSnap(exeBase, e.iconOuter);
        RestoreNodeSnap(exeBase, e.iconStack);
        for (size_t k = 0; k < e.iconKidCount; ++k) RestoreNodeSnap(exeBase, e.iconKids[k]);
        RestoreNodeSnap(exeBase, e.posText);
        RestoreNodeSnap(exeBase, e.pipeRect);
        RestoreNodeSnap(exeBase, e.nameStack);
        RestoreNodeSnap(exeBase, e.classIcon);
        RestoreNodeSnap(exeBase, e.nameText);
        RestoreNodeSnap(exeBase, e.sysIcon);
        RestoreNodeSnap(exeBase, e.resultText);
        return;
    }

    // Mirror entrant to Right-aligned spine: [delta] [name] | [pos] [icon]
    if (e.iconOuter.valid) {
        WriteNodeFields(exeBase, e.iconOuter, 2u, true, 0.0f, e.iconOuter.origMarginL, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (e.iconStack.valid) {
        // Flip from right-aligned inverted (hanging left of x=0) to left-aligned normal (hanging right of x=rowW)
        WriteNodeFields(exeBase, e.iconStack, 0u, true, e.iconStack.origMarginR, e.iconStack.origMarginL, -1000.0f, 0xFFFFFFFFu, 0u, -1000.0f);
        for (size_t k = 0; k < e.iconKidCount; ++k) {
            auto& ik = e.iconKids[k];
            WriteNodeFields(exeBase, ik, 0u, true, ik.origMarginR, ik.origMarginL, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
    }
    if (e.posText.valid) {
        WriteNodeFields(exeBase, e.posText, 2u, true, e.posText.origMarginR, e.posText.origMarginL, -1000.0f, 1u, 0xFFu, -1000.0f);
    }
    if (e.pipeRect.valid) {
        WriteNodeFields(exeBase, e.pipeRect, 2u, true, e.pipeRect.origMarginR, e.pipeRect.origMarginL, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (e.nameStack.valid) {
        // Move the 40px gutter onto nameStack.mR so inverted stack places player_name (or class_icon) right next to "|"
        WriteNodeFields(exeBase, e.nameStack, 2u, true, 0.0f, baseGutter, -1000.0f, 0xFFFFFFFFu, 1u, -1000.0f);
    }
    if (e.classIcon.valid) {
        WriteNodeFields(exeBase, e.classIcon, 0u, true, e.classIcon.origMarginR, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (e.nameText.valid) {
        const float nMR = e.classIcon.valid ? e.nameText.origMarginL : 0.0f;
        WriteNodeFields(exeBase, e.nameText, 2u, true, 0.0f, nMR, -1000.0f, 1u, 0xFFu, -1000.0f);
    }
    if (e.sysIcon.valid) {
        WriteNodeFields(exeBase, e.sysIcon, 0u, true, e.sysIcon.origMarginR, e.sysIcon.origMarginL, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (e.resultText.valid) {
        WriteNodeFields(exeBase, e.resultText, 0u, true, e.resultText.origMarginR, e.resultText.origMarginL, -1000.0f, 1u, 0xFFu, -1000.0f);
    }
}

void RestoreEntrant(uintptr_t exeBase, HudEntrantBinding& e) {
    if (!e.valid) return;
    ApplyEntrantLayout(exeBase, e, false, 0xFFu, HUD_DRIVER_ICON_DEFAULT);
    RestoreNodeSnap(exeBase, e.dlc3PosBg);
    RestoreNodeSnap(exeBase, e.dlc3Bg);
    RestoreNodeSnap(exeBase, e.rootSnap);
    e.lastVisibleIconCount = -1;
    e.lastNameW = e.lastClassW = e.lastSysW = e.lastResultW = -1.0f;
}

// ---- Per-slot binders ----

void BindRacePositions(uintptr_t exeBase, void* stand, HudPerElemAlignState& st) {
    void* pPos = SafeFindChild(exeBase, stand, "player_position");
    if (!pPos) pPos = SafeFindChild(exeBase, stand, "class_pos1.player_position");
    if (pPos) {
        SafeSnapshotNode(exeBase, pPos, &st.rpPlayerPos);
        void* st1 = SafeReadParent(pPos);
        if (st1 && st1 != stand) {
            SafeSnapshotNode(exeBase, st1, &st.rpStacker1);
            void* st1Parent = SafeReadParent(st1);
            st.rpStackerIsRoot = (st1Parent == stand);
            if (!st.rpStackerIsRoot && st1Parent && SafeReadParent(st1Parent) == stand) {
                SafeSnapshotNode(exeBase, st1Parent, &st.rpEndOuterStack);
                if (void* clsIc = SafeFindChild(exeBase, st1, "class_icon")) {
                    SafeSnapshotNode(exeBase, clsIc, &st.rpEndClassIcon);
                }
                if (void* cpWrap = SafeFindChild(exeBase, st1Parent, "class_pos")) {
                    SafeSnapshotNode(exeBase, cpWrap, &st.rpEndClassPosWrap);
                    void* cpKids[4]{};
                    size_t nCp = SafeReadDirectChildren(cpWrap, cpKids, 4);
                    for (size_t k = 0; k < nCp; ++k) {
                        HudAlignNodeSnap tmp{};
                        if (SafeSnapshotNode(exeBase, cpKids[k], &tmp) && tmp.isText) {
                            st.rpEndClassPosText = tmp;
                            break;
                        }
                    }
                }
            }
        }
    }
    if (void* fp = SafeFindChild(exeBase, stand, "first_player")) {
        void* st0 = SafeReadParent(fp);
        if (st0 && st0 != stand) SafeSnapshotNode(exeBase, st0, &st.rpStacker0);
        if (st.rpEntrantCount < 8) BindEntrant(exeBase, fp, st.rpEntrants[st.rpEntrantCount++]);
    }
    if (void* s1 = SafeFindChild(exeBase, stand, "surrounding_01")) {
        void* st2 = SafeReadParent(s1);
        if (st2 && st2 != stand) {
            SafeSnapshotNode(exeBase, st2, &st.rpStacker2);
            void* kids[12]{};
            size_t n = SafeReadDirectChildren(st2, kids, 12);
            for (size_t i = 0; i < n; ++i) {
                if (!kids[i]) continue;
                if (SafeFindChild(exeBase, kids[i], "player_position")) {
                    if (st.rpEntrantCount < 8) BindEntrant(exeBase, kids[i], st.rpEntrants[st.rpEntrantCount++]);
                } else if (!st.rpDividerRect.valid) {
                    SafeSnapshotNode(exeBase, kids[i], &st.rpDividerRect);
                }
            }
        }
    }
    if (void* objDrv = SafeFindChild(exeBase, stand, "objective_driver")) {
        if (st.rpEntrantCount < 8) BindEntrant(exeBase, objDrv, st.rpEntrants[st.rpEntrantCount++]);
    }
    if (void* cls = SafeFindChild(exeBase, stand, "vehicle_class_display")) {
        SafeSnapshotNode(exeBase, cls, &st.rpClassDisplay);
    }
}

void BindTimingRow(uintptr_t exeBase, void* stackElem, const char* titleId, const char* timeId, const char* emptyId,
                   HudTimingRowBinding& dst) {
    dst = {};
    if (!stackElem) return;
    SafeSnapshotNode(exeBase, stackElem, &dst.stack);
    void* titleEl = titleId ? SafeFindChild(exeBase, stackElem, titleId) : nullptr;
    void* timeEl  = timeId  ? SafeFindChild(exeBase, stackElem, timeId)  : nullptr;
    void* emptyEl = emptyId ? SafeFindChild(exeBase, stackElem, emptyId) : nullptr;
    if (titleEl) SafeSnapshotNode(exeBase, titleEl, &dst.title);
    if (timeEl)  SafeSnapshotNode(exeBase, timeEl,  &dst.timeText);
    if (emptyEl) SafeSnapshotNode(exeBase, emptyEl, &dst.emptyText);

    void* kids[6]{};
    size_t n = SafeReadDirectChildren(stackElem, kids, 6);
    for (size_t i = 0; i < n; ++i) {
        if (!kids[i] || kids[i] == titleEl || kids[i] == timeEl || kids[i] == emptyEl) continue;
        HudAlignNodeSnap tmp{};
        if (SafeSnapshotNode(exeBase, kids[i], &tmp) && !tmp.isText && tmp.origWidth >= 1.0f && tmp.origWidth <= 4.0f) {
            dst.pipe = tmp;
            break;
        }
    }
    dst.valid = dst.stack.valid && dst.title.valid;
}

void BindTiming(uintptr_t exeBase, void* lapInfo, HudPerElemAlignState& st) {
    if (void* lc = SafeFindChild(exeBase, lapInfo, "lap_count")) {
        SafeSnapshotNode(exeBase, lc, &st.tmLapCount);
    }
    if (void* sess = SafeFindChild(exeBase, lapInfo, "session_time_stacker")) {
        void* st0 = SafeReadParent(sess);
        if (st0 && st0 != lapInfo) SafeSnapshotNode(exeBase, st0, &st.tmStacker0);
        if (st.tmRowCount < 4) BindTimingRow(exeBase, sess, "session_time_title", "session_time", "session_time_empty", st.tmRows[st.tmRowCount++]);
    }
    if (void* cur = SafeFindChild(exeBase, lapInfo, "current_lap_time_stacker")) {
        if (st.tmRowCount < 4) BindTimingRow(exeBase, cur, "current_lap_time_title", "current_lap_time", "current_lap_time_empty", st.tmRows[st.tmRowCount++]);
    }
    if (void* best = SafeFindChild(exeBase, lapInfo, "best_lap_stacker")) {
        if (st.tmRowCount < 4) BindTimingRow(exeBase, best, "best_lap_time_title", "best_lap_time", "best_lap_time_empty", st.tmRows[st.tmRowCount++]);
    }
    if (void* rem = SafeFindChild(exeBase, lapInfo, "session_time_remaining_stacker")) {
        if (st.tmRowCount < 4) BindTimingRow(exeBase, rem, "session_time_remaining_title", "session_time_remaining", nullptr, st.tmRows[st.tmRowCount++]);
    }
    if (void* splitCtrl = SafeFindChild(exeBase, lapInfo, "split_control")) {
        SafeSnapshotNode(exeBase, splitCtrl, &st.tmSplitCtrl);
        if (void* splitSt = SafeFindChild(exeBase, splitCtrl, "split_time_stacker")) {
            SafeSnapshotNode(exeBase, splitSt, &st.tmSplitStack);
            SafeSnapshotChildOrder(splitSt, &st.tmSplitOrder);

            void* arrEl   = SafeFindChild(exeBase, splitSt, "arrow_icon");
            void* titleEl = SafeFindChild(exeBase, splitSt, "split_time_title");
            void* timeEl  = SafeFindChild(exeBase, splitSt, "split_time");
            void* brIcon  = SafeFindChild(exeBase, splitSt, "bell_and_ross_icon");
            void* sponWrap = brIcon ? SafeReadParent(brIcon) : nullptr;
            if (sponWrap == splitSt) sponWrap = brIcon;

            if (sponWrap) SafeSnapshotNode(exeBase, sponWrap, &st.tmSponsorWrap);
            if (brIcon)   SafeSnapshotNode(exeBase, brIcon,   &st.tmSponsorIcon);
            if (arrEl)    SafeSnapshotNode(exeBase, arrEl,    &st.tmArrowIcon);
            if (titleEl)  SafeSnapshotNode(exeBase, titleEl,  &st.tmSplitTitle);
            if (timeEl)   SafeSnapshotNode(exeBase, timeEl,   &st.tmSplitTime);

            void* kids[8]{};
            size_t n = SafeReadDirectChildren(splitSt, kids, 8);
            for (size_t i = 0; i < n; ++i) {
                if (!kids[i] || kids[i] == sponWrap || kids[i] == arrEl || kids[i] == titleEl || kids[i] == timeEl) continue;
                HudAlignNodeSnap tmp{};
                if (SafeSnapshotNode(exeBase, kids[i], &tmp) && !tmp.isText && tmp.origWidth >= 1.0f && tmp.origWidth <= 4.0f) {
                    st.tmSplitPipe = tmp;
                    break;
                }
            }
        }
    }
    if (void* distEl = SafeFindChild(exeBase, lapInfo, "distance")) {
        SafeSnapshotNode(exeBase, distEl, &st.tmEndDistance);
    }
    if (void* timeEl = SafeFindChild(exeBase, lapInfo, "time")) {
        SafeSnapshotNode(exeBase, timeEl, &st.tmEndTime);
    }
}

void BindObjectives(uintptr_t exeBase, void* objSec, HudPerElemAlignState& st) {
    if (void* titleBg = SafeFindChild(exeBase, objSec, "objectives_section_title")) {
        SafeSnapshotNode(exeBase, titleBg, &st.objTitleBg);
        void* inner = SafeReadParent(titleBg);
        if (inner && inner != objSec) SafeSnapshotNode(exeBase, inner, &st.objInner);
        if (void* tTxt = SafeFindChild(exeBase, titleBg, "objectives_section_title_text")) {
            SafeSnapshotNode(exeBase, tTxt, &st.objTitleText);
            void* wrap = SafeReadParent(tTxt);
            if (wrap && wrap != titleBg) SafeSnapshotNode(exeBase, wrap, &st.objTitleWrap);
        }
        static const char* kBgIds[3]     = {"bg_obj_01", "bg_obj_02", "bg_obj_03"};
        static const char* kIconIds[3]   = {"objective_icon_01", "objective_icon_02", "objective_icon_03"};
        static const char* kTextIds[3]   = {"objective_text_01", "objective_text_02", "objective_text_03"};
        static const char* kRewardIds[3] = {"objective_reward_text_01", "objective_reward_text_02", "objective_reward_text_03"};
        st.objRowCount = 0;
        for (int r = 0; r < 3; ++r) {
            void* bg = SafeFindChild(exeBase, objSec, kBgIds[r]);
            if (!bg) continue;
            auto& row = st.objRows[st.objRowCount];
            SafeSnapshotNode(exeBase, bg, &row.bg);
            if (void* ic = SafeFindChild(exeBase, bg, kIconIds[r]))   SafeSnapshotNode(exeBase, ic, &row.icon);
            if (void* tx = SafeFindChild(exeBase, bg, kTextIds[r]))   SafeSnapshotNode(exeBase, tx, &row.text);
            if (void* rw = SafeFindChild(exeBase, bg, kRewardIds[r])) SafeSnapshotNode(exeBase, rw, &row.reward);
            row.valid = row.bg.valid;
            if (row.valid) ++st.objRowCount;
        }
    } else if (void* altTxt = SafeFindChild(exeBase, objSec, "objective")) {
        void* st0 = SafeReadParent(altTxt);
        if (st0 && st0 != objSec) {
            SafeSnapshotNode(exeBase, st0, &st.objAltStack);
            void* kids[6]{};
            size_t n = SafeReadDirectChildren(st0, kids, 6);
            st.objAltKidCount = 0;
            for (size_t i = 0; i < n && st.objAltKidCount < 6; ++i) {
                if (SafeSnapshotNode(exeBase, kids[i], &st.objAltKids[st.objAltKidCount])) {
                    ++st.objAltKidCount;
                }
            }
        }
    }
}

void BindTeammateInfo(uintptr_t exeBase, void* tmRow, HudPerElemAlignState& st) {
    if (void* tmEnt = SafeFindChild(exeBase, tmRow, "teammate_entrant")) {
        BindEntrant(exeBase, tmEnt, st.tmiEntrant);
        void* stack0 = SafeReadParent(tmEnt);
        if (stack0 && stack0 != tmRow) {
            SafeSnapshotNode(exeBase, stack0, &st.tmiStack);
            void* inner = SafeReadParent(stack0);
            if (inner && inner != tmRow) {
                SafeSnapshotNode(exeBase, inner, &st.tmiInner);
            }
        }
    }
    if (void* atk = SafeFindChild(exeBase, tmRow, "attack_icon")) {
        SafeSnapshotNode(exeBase, atk, &st.tmiAttackIcon);
    }
    if (void* def = SafeFindChild(exeBase, tmRow, "defend_icon")) {
        SafeSnapshotNode(exeBase, def, &st.tmiDefendIcon);
    }
}

void BindRacecraft(uintptr_t exeBase, void* rcSec, HudPerElemAlignState& st) {
    if (void* rcScore = SafeFindChild(exeBase, rcSec, "racecraft_score_section")) {
        SafeSnapshotNode(exeBase, rcScore, &st.rcScoreSection);
        void* inner = SafeReadParent(rcScore);
        if (inner && inner != rcSec) SafeSnapshotNode(exeBase, inner, &st.rcInner);
        void* kids[4]{};
        if (SafeReadDirectChildren(rcScore, kids, 4) >= 1) {
            SafeSnapshotNode(exeBase, kids[0], &st.rcScoreStack);
            // Score row children carry the icon<->text gap as a one-sided margin; snapshot so it can follow a mirror.
            void* sk[4]{};
            const size_t nk = SafeReadDirectChildren(kids[0], sk, 4);
            for (size_t k = 0; k < nk; ++k) SafeSnapshotNode(exeBase, sk[k], &st.rcScoreKids[k]);
        }
        if (void* dup = SafeFindChild(exeBase, rcScore, "racecraft_multiplier_duplicate")) {
            SafeSnapshotNode(exeBase, dup, &st.rcMultDup);
        }
    }
    if (void* rcEv = SafeFindChild(exeBase, rcSec, "racecraft_event")) {
        SafeSnapshotNode(exeBase, rcEv, &st.rcEventBg);
        void* kids[4]{};
        if (SafeReadDirectChildren(rcEv, kids, 4) >= 1) {
            SafeSnapshotNode(exeBase, kids[0], &st.rcEventStack);
        }
        if (void* ic = SafeFindChild(exeBase, rcEv, "racecraft_event_icon")) {
            SafeSnapshotNode(exeBase, ic, &st.rcEventIcon);
        }
        if (void* nm = SafeFindChild(exeBase, rcEv, "racecraft_event_name")) {
            SafeSnapshotNode(exeBase, nm, &st.rcEventName);
        }
    }
}

void BindSingleMessageEntry(uintptr_t exeBase, void* entryRoot, HudMessageEntryBinding& dst) {
    dst = {};
    if (!entryRoot) return;
    SafeSnapshotNode(exeBase, entryRoot, &dst.wrapper);

    void* bg = SafeFindChild(exeBase, entryRoot, "bg");
    if (bg) {
        void* bgParent = SafeReadParent(bg);
        if (bgParent && bgParent != entryRoot) {
            SafeSnapshotNode(exeBase, bgParent, &dst.midWrap);
        }
        SafeSnapshotNode(exeBase, bg, &dst.bg);
        void* kids[4]{};
        if (SafeReadDirectChildren(bg, kids, 4) >= 1) {
            SafeSnapshotNode(exeBase, kids[0], &dst.innerStack);
            if (dst.innerStack.hasHStack) {
                SafeSnapshotChildOrder(kids[0], &dst.innerOrder);
            }
        }
        if (void* ic = SafeFindChild(exeBase, bg, "message_icon"))    SafeSnapshotNode(exeBase, ic, &dst.icon);
        if (void* tt = SafeFindChild(exeBase, bg, "message_title"))   SafeSnapshotNode(exeBase, tt, &dst.title);
        if (void* sb = SafeFindChild(exeBase, bg, "message_subtext")) SafeSnapshotNode(exeBase, sb, &dst.subtext);
    } else if (void* sm = SafeFindChild(exeBase, entryRoot, "stacker_main")) {
        // message_elimination: stacker_main is HorizontalStackLayout [elimination_icon, rect]
        SafeSnapshotNode(exeBase, sm, &dst.innerStack);
        void* elimIc = SafeFindChild(exeBase, sm, "elimination_icon");
        if (elimIc) SafeSnapshotNode(exeBase, elimIc, &dst.elimIcon);
        void* smKids[4]{};
        size_t nSm = SafeReadDirectChildren(sm, smKids, 4);
        for (size_t k = 0; k < nSm; ++k) {
            if (smKids[k] && smKids[k] != elimIc) {
                SafeSnapshotNode(exeBase, smKids[k], &dst.elimBg);
                break;
            }
        }
    } else if (void* nemTitle = SafeFindChild(exeBase, entryRoot, "nemesis_title_text")) {
        // nemesis_hud: NullElement0 -> stacker2 -> [rect2(nemesis_title_text), stacker0 -> [nemesis_name, rect1]]
        void* rect2 = SafeReadParent(nemTitle);
        if (rect2 && rect2 != entryRoot) {
            SafeSnapshotNode(exeBase, rect2, &dst.nemRect2);
            void* st2 = SafeReadParent(rect2);
            if (st2 && st2 != entryRoot) {
                SafeSnapshotNode(exeBase, st2, &dst.nemStack2);
                void* n0 = SafeReadParent(st2);
                if (n0 && n0 != entryRoot) {
                    SafeSnapshotNode(exeBase, n0, &dst.nemNull0);
                }
            }
        }
        if (void* nemNm = SafeFindChild(exeBase, entryRoot, "nemesis_name")) {
            SafeSnapshotNode(exeBase, nemNm, &dst.nemName);
            void* st0 = SafeReadParent(nemNm);
            if (st0 && st0 != entryRoot) {
                SafeSnapshotNode(exeBase, st0, &dst.nemStack0);
                void* st0Kids[4]{};
                size_t nSt0 = SafeReadDirectChildren(st0, st0Kids, 4);
                for (size_t k = 0; k < nSt0; ++k) {
                    if (st0Kids[k] && st0Kids[k] != nemNm) {
                        SafeSnapshotNode(exeBase, st0Kids[k], &dst.nemIcon);
                        break;
                    }
                }
            }
        }
    }
    dst.valid = dst.wrapper.valid;
}

void BindMessages(uintptr_t exeBase, void* msgRoot, HudPerElemAlignState& st) {
    st.msgEntryCount = 0;
    if (void* msgParent = SafeFindChild(exeBase, msgRoot, "message_parent")) {
        SafeSnapshotNode(exeBase, msgParent, &st.msgParent);
        void* kids[10]{};
        size_t n = SafeReadDirectChildren(msgParent, kids, 10);
        for (size_t i = 0; i < n && st.msgEntryCount < 10; ++i) {
            BindSingleMessageEntry(exeBase, kids[i], st.msgEntries[st.msgEntryCount]);
            if (st.msgEntries[st.msgEntryCount].valid) ++st.msgEntryCount;
        }
    } else {
        // Standalone message_general root (used by Actual HUD preview)
        BindSingleMessageEntry(exeBase, msgRoot, st.msgEntries[0]);
        if (st.msgEntries[0].valid) st.msgEntryCount = 1;
    }
}

void BindBankedRacecraft(uintptr_t exeBase, void* bankSec, HudPerElemAlignState& st) {
    if (void* scoreSec = SafeFindChild(exeBase, bankSec, "racecraft_banked_score_section")) {
        SafeSnapshotNode(exeBase, scoreSec, &st.bankScoreSection);
        void* outer = SafeReadParent(scoreSec);
        if (outer && outer != bankSec) {
            SafeSnapshotNode(exeBase, outer, &st.bankOuter);
        }
    }
}

void BindFlashback(uintptr_t exeBase, void* fbBox, HudPerElemAlignState& st) {
    SafeSnapshotNode(exeBase, fbBox, &st.fbCounterBox);
    if (void* ic = SafeFindChild(exeBase, fbBox, "flashback_icon")) {
        SafeSnapshotNode(exeBase, ic, &st.fbIcon);
    }
    if (void* tx = SafeFindChild(exeBase, fbBox, "flashbacks_remaining")) {
        SafeSnapshotNode(exeBase, tx, &st.fbText);
    }
}

// ---- Per-slot appliers ----

void ApplyRacePositionsAlign(uintptr_t exeBase, HudPerElemAlignState& st, uint8_t hAlign,
                             HudDriverIconMode iconMode) {
    const uint32_t titleJust = HAlignToTextJust(hAlign);
    if (st.rpEndOuterStack.valid) {
        WriteNodeFields(exeBase, st.rpEndOuterStack, hAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        WriteNodeMarginTop(exeBase, st.rpEndOuterStack, st.rpEndOuterStack.origMarginT - 10.0f);
    }
    if (st.rpStacker1.valid) {
        WriteNodeFields(exeBase, st.rpStacker1, hAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        if (st.rpStackerIsRoot) {
            WriteNodeMarginTop(exeBase, st.rpStacker1, st.rpStacker1.origMarginT - 12.0f);
        }
    }
    if (st.rpEndOuterStack.valid) {
        if (st.rpEndClassIcon.valid) {
            const uint8_t icH = (hAlign == 2u) ? 2u : 0u;
            WriteNodeFields(exeBase, st.rpEndClassIcon, icH, true, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        if (st.rpPlayerPos.valid) {
            const uint8_t posH = (hAlign == 2u) ? 2u : 0u;
            const float mL = (hAlign == 2u) ? 0.0f : st.rpPlayerPos.origMarginL;
            const float mR = (hAlign == 2u) ? st.rpPlayerPos.origMarginL : 0.0f;
            WriteNodeFields(exeBase, st.rpPlayerPos, posH, true, mL, mR, -1000.0f, (hAlign == 2u) ? 1u : 0u, 0xFFu, -1000.0f);
        }
        if (st.rpEndClassPosWrap.valid) {
            WriteNodeFields(exeBase, st.rpEndClassPosWrap, hAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        if (st.rpEndClassPosText.valid) {
            WriteNodeFields(exeBase, st.rpEndClassPosText, hAlign, false, 0.0f, 0.0f, -1000.0f, titleJust, 0xFFu, -1000.0f);
        }
    } else if (st.rpPlayerPos.valid) {
        const float mL = (hAlign == 0u) ? st.rpPlayerPos.origMarginL : 0.0f;
        const float mR = (hAlign == 0u) ? st.rpPlayerPos.origMarginR : 0.0f;
        WriteNodeFields(exeBase, st.rpPlayerPos, hAlign, true, mL, mR, -1000.0f, titleJust, 0xFFu, -1000.0f);
    }
    if (st.rpStacker0.valid) {
        if (std::fabs(st.rpStacker0.origMarginL) > 1.0f) {
            const float mL = (hAlign == 0u) ? st.rpStacker0.origMarginL : 0.0f;
            const float mR = (hAlign == 2u) ? st.rpStacker0.origMarginL : 0.0f;
            WriteNodeFields(exeBase, st.rpStacker0, hAlign, true, mL, mR, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        } else {
            WriteNodeFields(exeBase, st.rpStacker0, hAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
    }
    if (st.rpStacker2.valid) {
        WriteNodeFields(exeBase, st.rpStacker2, hAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (st.rpDividerRect.valid) {
        // Center mode keeps fixed-column left-aligned block inside centered stacker0/stacker2
        const uint8_t divH = (hAlign == 2u) ? 2u : 0u;
        WriteNodeFields(exeBase, st.rpDividerRect, divH, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (st.rpClassDisplay.valid) {
        WriteNodeFields(exeBase, st.rpClassDisplay, hAlign, false, 0.0f, 0.0f, -1000.0f, titleJust, 0xFFu, -1000.0f);
    }

    const bool mirrorRight = (hAlign == 2u);
    const uint8_t entrantRootH = mirrorRight ? 2u : 0u; // Left & Center keep entrant rows flush-left inside stacker0/2
    for (size_t i = 0; i < st.rpEntrantCount; ++i) {
        ApplyEntrantLayout(exeBase, st.rpEntrants[i], mirrorRight, entrantRootH, iconMode);
    }
}

void ApplyTimingAlign(uintptr_t exeBase, HudPerElemAlignState& st, uint8_t hAlign, bool centerLine) {
    // Update cached natural widths while un-forced
    float maxLabelW = 66.0f;
    float maxTimeW  = 118.0f;
    auto sampleLabel = [&](HudAlignNodeSnap& s) {
        if (!s.valid) return;
        if (!s.modified) {
            float dw = 0.0f;
            if (SafeReadDesiredWidth(s.elem, &dw) && dw > s.origDesiredW) s.origDesiredW = dw;
        }
        if (s.origDesiredW > maxLabelW && s.origDesiredW < 220.0f) maxLabelW = s.origDesiredW;
    };
    auto sampleTime = [&](HudAlignNodeSnap& s) {
        if (!s.valid) return;
        if (!s.modified) {
            float dw = 0.0f;
            if (SafeReadDesiredWidth(s.elem, &dw) && dw > s.origDesiredW) s.origDesiredW = dw;
        }
        if (s.origDesiredW > maxTimeW && s.origDesiredW < 260.0f) maxTimeW = s.origDesiredW;
    };
    for (size_t i = 0; i < st.tmRowCount; ++i) {
        sampleLabel(st.tmRows[i].title);
        sampleTime(st.tmRows[i].timeText);
    }
    sampleLabel(st.tmSplitTitle);
    sampleTime(st.tmSplitTime);

    const uint32_t lapJust = HAlignToTextJust(hAlign);
    if (st.tmLapCount.valid) {
        WriteNodeFields(exeBase, st.tmLapCount, hAlign, false, 0.0f, 0.0f, -1000.0f, lapJust, 0xFFu, -1000.0f);
        WriteNodeMarginTop(exeBase, st.tmLapCount, st.tmLapCount.origMarginT - 8.0f);
    }
    if (st.tmStacker0.valid) {
        WriteNodeFields(exeBase, st.tmStacker0, hAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        WriteNodeMarginTop(exeBase, st.tmStacker0, st.tmStacker0.origMarginT - 8.0f);
    }
    if (st.tmEndDistance.valid) {
        WriteNodeFields(exeBase, st.tmEndDistance, hAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (st.tmEndTime.valid) {
        WriteNodeFields(exeBase, st.tmEndTime, hAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }

    if (hAlign == 2u) {
        // Right (Vanilla): Race | 01:42.518, [Sponsor] [Arrow] Split | -00.212
        for (size_t i = 0; i < st.tmRowCount; ++i) {
            auto& r = st.tmRows[i];
            if (!r.valid) continue;
            RestoreNodeSnap(exeBase, r.title);
            RestoreNodeSnap(exeBase, r.pipe, true);
            RestoreNodeSnap(exeBase, r.timeText);
            RestoreNodeSnap(exeBase, r.emptyText);
            WriteNodeFields(exeBase, r.stack, 2u, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        if (st.tmSplitCtrl.valid) {
            WriteNodeFields(exeBase, st.tmSplitCtrl, 2u, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        RestoreChildOrder(exeBase, st.tmSplitOrder);
        RestoreNodeSnap(exeBase, st.tmSponsorWrap);
        RestoreNodeSnap(exeBase, st.tmSplitTitle);
        RestoreNodeSnap(exeBase, st.tmSplitPipe, true);
        RestoreNodeSnap(exeBase, st.tmSplitTime);
        RestoreNodeSnap(exeBase, st.tmSplitStack);
        if (st.tmSplitStack.valid) {
            WriteNodeFields(exeBase, st.tmSplitStack, 2u, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        return;
    }

    const bool isLeft = (hAlign == 0u);
    const bool isCenterSpace = (hAlign == 1u && !centerLine);
    const bool isCenterLine  = (hAlign == 1u && centerLine);

    const float labelW = isCenterSpace ? (maxLabelW + 28.0f) : maxLabelW;
    const uint32_t labelJust = isCenterLine ? 1u : 0u; // right against "|" in Center (Line), left in Left & Center (Space)
    const float timeW = isLeft ? -1.0f : maxTimeW;
    const uint32_t timeJust = isCenterSpace ? 1u : 0u; // right-aligned in Center (Space), left after "|" otherwise
    const bool hidePipe = isCenterSpace;

    for (size_t i = 0; i < st.tmRowCount; ++i) {
        auto& r = st.tmRows[i];
        if (!r.valid) continue;
        WriteNodeFields(exeBase, r.stack, hAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        WriteNodeFields(exeBase, r.title, 0u, false, 0.0f, 0.0f, labelW, labelJust, 0xFFu, -1000.0f);
        if (r.pipe.valid) {
            SetHudElementVisibleSafe(exeBase, r.pipe.elem, hidePipe ? false : (r.pipe.origVisible != 0));
            r.pipe.modified = true;
        }
        if (r.timeText.valid) {
            WriteNodeFields(exeBase, r.timeText, 0u, false, 0.0f, 0.0f, timeW, timeJust, 0xFFu, -1000.0f);
        }
        if (r.emptyText.valid) {
            WriteNodeFields(exeBase, r.emptyText, 0u, false, 0.0f, 0.0f, timeW, timeJust, 0xFFu, -1000.0f);
        }
    }

    // Split row: move [Arrow] and [Sponsor] to right end: [Split, |, Time, Arrow, Sponsor]
    if (st.tmSplitOrder.valid && st.tmSplitOrder.count == 5 &&
        st.tmSponsorWrap.valid && st.tmArrowIcon.valid &&
        st.tmSplitTitle.valid && st.tmSplitPipe.valid && st.tmSplitTime.valid) {
        const void* reordered[5] = {
            st.tmSplitTitle.elem,
            st.tmSplitPipe.elem,
            st.tmSplitTime.elem,
            st.tmArrowIcon.elem,
            st.tmSponsorWrap.elem
        };
        ApplyChildPermutation(exeBase, st.tmSplitOrder, reordered, 5);
    }
    if (st.tmSponsorWrap.valid) {
        WriteNodeFields(exeBase, st.tmSponsorWrap, 0u, true, 4.0f, -20.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (st.tmSplitTitle.valid) {
        WriteNodeFields(exeBase, st.tmSplitTitle, 0u, false, 0.0f, 0.0f, labelW, labelJust, 0xFFu, -1000.0f);
    }
    if (st.tmSplitPipe.valid) {
        SetHudElementVisibleSafe(exeBase, st.tmSplitPipe.elem, hidePipe ? false : (st.tmSplitPipe.origVisible != 0));
        st.tmSplitPipe.modified = true;
    }
    if (st.tmSplitTime.valid) {
        WriteNodeFields(exeBase, st.tmSplitTime, 0u, false, 0.0f, 0.0f, timeW, timeJust, 0xFFu, -1000.0f);
    }
    if (st.tmSplitCtrl.valid) {
        WriteNodeFields(exeBase, st.tmSplitCtrl, hAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (st.tmSplitStack.valid) {
        // In Center modes, compensate for trailing [Arrow][Sponsor] width so Split | stays aligned with Race/Lap/Best!
        float compML = 0.0f;
        if (hAlign == 1u) {
            if (st.tmArrowIcon.valid && SafeReadVisible(st.tmArrowIcon.elem)) compML += 38.0f;
            if (st.tmSponsorWrap.valid && SafeReadVisible(st.tmSponsorWrap.elem)) {
                float spML = 0.0f;
                const bool iconActive = !st.tmSponsorIcon.valid ||
                    (SafeReadVisible(st.tmSponsorIcon.elem) && SafeReadMarginLeft(st.tmSponsorIcon.elem, &spML) && spML < 60.0f);
                if (iconActive) compML += 106.0f;
            }
        }
        WriteNodeFields(exeBase, st.tmSplitStack, hAlign, true, compML, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, 8.0f);
    }
}

void ApplyObjectivesAlign(uintptr_t exeBase, HudPerElemAlignState& st, uint8_t hAlign) {
    if (st.objInner.valid) {
        WriteNodeFields(exeBase, st.objInner, hAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }

    if (st.objRowCount > 0) {
        // Measure snug content width for Center justified mode
        float snugW = 240.0f;
        if (st.objTitleText.valid) {
            if (!st.objTitleText.modified) {
                float dw = 0.0f;
                if (SafeReadDesiredWidth(st.objTitleText.elem, &dw) && dw > st.objTitleText.origDesiredW) {
                    st.objTitleText.origDesiredW = dw;
                }
            }
            if (st.objTitleText.origDesiredW + 24.0f > snugW) snugW = st.objTitleText.origDesiredW + 24.0f;
        }
        for (size_t i = 0; i < st.objRowCount; ++i) {
            auto& tx = st.objRows[i].text;
            if (!tx.valid) continue;
            if (!tx.modified) {
                float dw = 0.0f;
                if (SafeReadDesiredWidth(tx.elem, &dw) && dw > tx.origDesiredW) tx.origDesiredW = dw;
            }
            if (tx.origDesiredW + 68.0f > snugW) snugW = tx.origDesiredW + 68.0f;
        }
        snugW = std::clamp(snugW, 230.0f, 360.0f);

        const uint32_t titleJust = HAlignToTextJust(hAlign);
        if (st.objTitleBg.valid) {
            const float titleW = (hAlign == 1u) ? snugW : -1.0f;
            WriteNodeFields(exeBase, st.objTitleBg, hAlign, false, 0.0f, 0.0f, titleW, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        if (st.objTitleWrap.valid) {
            WriteNodeFields(exeBase, st.objTitleWrap, hAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        if (st.objTitleText.valid) {
            WriteNodeFields(exeBase, st.objTitleText, hAlign, false, 0.0f, 0.0f, -1000.0f, titleJust, 0xFFu, -1000.0f);
        }

        for (size_t i = 0; i < st.objRowCount; ++i) {
            auto& r = st.objRows[i];
            if (!r.valid) continue;
            if (hAlign == 0u) {
                // Left (Vanilla): [■] FINISH IN TOP 3
                RestoreNodeSnap(exeBase, r.bg);
                RestoreNodeSnap(exeBase, r.icon);
                RestoreNodeSnap(exeBase, r.text);
                RestoreNodeSnap(exeBase, r.reward);
            } else if (hAlign == 1u) {
                // Center (Justified): snug uniform box, tick left, text right
                WriteNodeFields(exeBase, r.bg, 1u, false, 0.0f, 0.0f, snugW, 0xFFFFFFFFu, 0xFFu, -1000.0f);
                if (r.icon.valid) {
                    WriteNodeFields(exeBase, r.icon, 0u, true, r.icon.origMarginL, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
                }
                if (r.text.valid) {
                    WriteNodeFields(exeBase, r.text, 2u, true, 46.0f, 10.0f, -1000.0f, 1u, 0xFFu, -1000.0f);
                }
                if (r.reward.valid) {
                    WriteNodeFields(exeBase, r.reward, 2u, true, 0.0f, 10.0f, -1000.0f, 1u, 0xFFu, -1000.0f);
                }
            } else {
                // Right (Mirrored): FINISH IN TOP 3 [■]
                WriteNodeFields(exeBase, r.bg, 2u, false, 0.0f, 0.0f, -1.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
                if (r.icon.valid) {
                    WriteNodeFields(exeBase, r.icon, 2u, true, 0.0f, r.icon.origMarginL, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
                }
                if (r.text.valid) {
                    WriteNodeFields(exeBase, r.text, 2u, true, 10.0f, 46.0f, -1000.0f, 1u, 0xFFu, -1000.0f);
                }
                if (r.reward.valid) {
                    WriteNodeFields(exeBase, r.reward, 0u, true, 10.0f, 0.0f, -1000.0f, 0u, 0xFFu, -1000.0f);
                }
            }
        }
    } else if (st.objAltStack.valid) {
        WriteNodeFields(exeBase, st.objAltStack, hAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        for (size_t i = 0; i < st.objAltKidCount; ++i) {
            WriteNodeFields(exeBase, st.objAltKids[i], hAlign, false, 0.0f, 0.0f, -1000.0f, HAlignToTextJust(hAlign), 0xFFu, -1000.0f);
        }
    }
}

void ApplyTeammateInfoAlign(uintptr_t exeBase, HudPerElemAlignState& st, uint8_t hAlign,
                            uint8_t vAlign, HudDriverIconMode iconMode) {
    const bool mirrorRight = (hAlign == 2u);
    const float pivX = (hAlign == 0u) ? 0.0f : ((hAlign == 2u) ? 1.0f : 0.5f);
    const float pivY = (vAlign == 0u) ? 0.0f : ((vAlign == 2u) ? 1.0f : 0.5f);
    if (st.tmiInner.valid) {
        WriteNodeFields(exeBase, st.tmiInner, hAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        WriteNodePivotXY(exeBase, st.tmiInner, pivX, pivY);
    }
    if (st.tmiStack.valid) {
        WriteNodeFields(exeBase, st.tmiStack, hAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, mirrorRight ? 1u : 0u, -1000.0f);
    }
    if (st.tmiEntrant.valid) {
        ApplyEntrantLayout(exeBase, st.tmiEntrant, mirrorRight, 0xFFu, iconMode);
    }
}

// Racecraft Feed alignment: Left = vanilla `[R] 1,500` / `[*] OVERTAKE`, Center = vanilla order centered,
// Right = mirrored `1,500 [R]` / `OVERTAKE [*]` so both rows end flush on the right boundary.
void ApplyRacecraftAlign(uintptr_t exeBase, HudPerElemAlignState& st, uint8_t anchorHAlign, uint8_t anchorVAlign) {
    const bool mirror = (anchorHAlign == 2u);
    const uint32_t textJust = HAlignToTextJust(anchorHAlign);
    // Vanilla scales around the centre: the inner wrapper has a static 0.8 scale with pivot.y=0, and the
    // score_appear / score_size_up / event_appear / event_pulse animations drive scale (score holds at 1.25x)
    // on racecraft_score_section & racecraft_event. Anchor every scaled node's pivot to the alignment edges
    // so the visual edges stay flush with the slot boundary regardless of animation state.
    const float edgePivotX = (anchorHAlign == 0u) ? 0.0f : ((anchorHAlign == 2u) ? 1.0f : 0.5f);
    const float edgePivotY = (anchorVAlign == 0u) ? 0.0f : ((anchorVAlign == 2u) ? 1.0f : 0.5f);
    WriteNodePivotXY(exeBase, st.rcInner, edgePivotX, edgePivotY);
    WriteNodePivotXY(exeBase, st.rcScoreSection, edgePivotX, edgePivotY);
    WriteNodePivotXY(exeBase, st.rcEventBg, edgePivotX, edgePivotY);
    // fade_in_multiplier makes the opacity-0 `racecraft_multiplier_duplicate` visible purely to balance the centred
    // row; in Left/Right it would leave an "X2"-wide hole on the outer edge, so collapse it to zero width there.
    if (st.rcMultDup.valid) {
        if (anchorHAlign == 1u) {
            RestoreNodeSnap(exeBase, st.rcMultDup);
        } else {
            WriteNodeFields(exeBase, st.rcMultDup, 0xFFu, false, 0.0f, 0.0f, 0.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
    }
    if (st.rcInner.valid) {
        WriteNodeFields(exeBase, st.rcInner, anchorHAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (st.rcScoreSection.valid) {
        WriteNodeFields(exeBase, st.rcScoreSection, anchorHAlign, true, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (st.rcScoreStack.valid) {
        WriteNodeFields(exeBase, st.rcScoreStack, 0xFFu, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, mirror ? 1u : 0u, -1000.0f);
    }
    for (auto& kid : st.rcScoreKids) {
        if (!kid.valid || kid.elem == st.rcMultDup.elem) continue;
        const float mL = mirror ? kid.origMarginR : kid.origMarginL;
        const float mR = mirror ? kid.origMarginL : kid.origMarginR;
        WriteNodeFields(exeBase, kid, 0xFFu, true, mL, mR, -1000.0f, kid.isText ? textJust : 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (st.rcEventBg.valid) {
        WriteNodeFields(exeBase, st.rcEventBg, anchorHAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (st.rcEventStack.valid) {
        WriteNodeFields(exeBase, st.rcEventStack, 0xFFu, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, mirror ? 1u : 0u, -1000.0f);
    }
    if (st.rcEventIcon.valid) {
        const float mL = mirror ? st.rcEventIcon.origMarginR : st.rcEventIcon.origMarginL;
        const float mR = mirror ? st.rcEventIcon.origMarginL : st.rcEventIcon.origMarginR;
        WriteNodeFields(exeBase, st.rcEventIcon, 0xFFu, true, mL, mR, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (st.rcEventName.valid) {
        const float mL = mirror ? st.rcEventName.origMarginR : st.rcEventName.origMarginL;
        const float mR = mirror ? st.rcEventName.origMarginL : st.rcEventName.origMarginR;
        WriteNodeFields(exeBase, st.rcEventName, 0xFFu, true, mL, mR, -1000.0f, textJust, 0xFFu, -1000.0f);
    }
}

void ApplyMessagesMirror(uintptr_t exeBase, HudPerElemAlignState& st, uint8_t anchorHAlign, uint8_t anchorVAlign, bool mirror) {
    const float pivX = (anchorHAlign == 0u) ? 0.0f : ((anchorHAlign == 2u) ? 1.0f : 0.5f);
    const float pivY = (anchorVAlign == 0u) ? 0.0f : ((anchorVAlign == 2u) ? 1.0f : 0.5f);
    const uint32_t textJust = HAlignToTextJust(anchorHAlign);
    if (st.msgParent.valid) {
        WriteNodeFields(exeBase, st.msgParent, anchorHAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        WriteNodePivotXY(exeBase, st.msgParent, pivX, pivY);
    }
    for (size_t i = 0; i < st.msgEntryCount; ++i) {
        auto& m = st.msgEntries[i];
        if (!m.valid) continue;
        if (m.wrapper.valid) {
            WriteNodeFields(exeBase, m.wrapper, anchorHAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        if (m.midWrap.valid) {
            WriteNodeFields(exeBase, m.midWrap, anchorHAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
        }
        if (m.bg.valid) {
            WriteNodeFields(exeBase, m.bg, anchorHAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
            WriteNodePivotXY(exeBase, m.bg, pivX, pivY);
        }
        if (m.innerOrder.valid && m.icon.valid && m.innerOrder.count >= 2 && m.innerOrder.origOrder[0] == m.icon.elem) {
            if (mirror) {
                // Move [icon] from front to back while preserving [title, subtext, ...] reading order!
                const void* reordered[HudChildOrderSnap::kMaxChildren]{};
                for (size_t k = 0; k + 1 < m.innerOrder.count; ++k) {
                    reordered[k] = m.innerOrder.origOrder[k + 1];
                }
                reordered[m.innerOrder.count - 1] = m.icon.elem;
                ApplyChildPermutation(exeBase, m.innerOrder, reordered, m.innerOrder.count);
                WriteNodeFields(exeBase, m.icon, 0xFFu, true, m.icon.origMarginR, m.icon.origMarginL, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
                if (m.title.valid) {
                    const float titleW = (m.title.origWidth > 500.0f) ? -1.0f : -1000.0f;
                    WriteNodeFields(exeBase, m.title, 0xFFu, true, 10.0f, 8.0f, titleW, textJust, 0xFFu, -1000.0f);
                }
                if (m.subtext.valid) {
                    WriteNodeFields(exeBase, m.subtext, 0xFFu, true, 0.0f, 10.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
                }
            } else {
                RestoreChildOrder(exeBase, m.innerOrder);
                RestoreNodeSnap(exeBase, m.icon);
                RestoreNodeSnap(exeBase, m.title);
                if (m.title.valid && m.title.origWidth > 500.0f) {
                    WriteNodeFields(exeBase, m.title, 0xFFu, false, 0.0f, 0.0f, -1.0f, textJust, 0xFFu, -1000.0f);
                }
                RestoreNodeSnap(exeBase, m.subtext);
            }
        } else if (m.innerStack.valid && m.innerStack.hasHStack && !m.bg.valid) {
            // message_elimination stacker_main: [elimination_icon, rect0]
            WriteNodeFields(exeBase, m.innerStack, anchorHAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, mirror ? 1u : 0u, -1000.0f);
            if (m.elimIcon.valid) {
                WriteNodePivotXY(exeBase, m.elimIcon, pivX, pivY);
                const float icML = mirror ? -1.0f : 0.0f;
                const float icMR = mirror ? 0.0f : -1.0f;
                WriteNodeFields(exeBase, m.elimIcon, 0xFFu, true, icML, icMR, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
            }
            if (m.elimBg.valid) {
                WriteNodePivotXY(exeBase, m.elimBg, pivX, pivY);
                const float bgML = mirror ? 0.0f : -30.0f;
                const float bgMR = mirror ? -30.0f : 0.0f;
                WriteNodeFields(exeBase, m.elimBg, 0xFFu, true, bgML, bgMR, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
            }
        } else if (m.nemNull0.valid) {
            // nemesis_hud
            WriteNodeFields(exeBase, m.nemNull0, anchorHAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
            WriteNodePivotXY(exeBase, m.nemNull0, pivX, pivY);
            if (m.nemStack2.valid) {
                WriteNodeFields(exeBase, m.nemStack2, anchorHAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
            }
            if (m.nemRect2.valid) {
                WriteNodeFields(exeBase, m.nemRect2, anchorHAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
                WriteNodePivotXY(exeBase, m.nemRect2, pivX, pivY);
            }
            if (m.nemStack0.valid) {
                WriteNodeFields(exeBase, m.nemStack0, anchorHAlign, true, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, mirror ? 0u : 1u, -1000.0f);
            }
            if (m.nemName.valid) {
                WriteNodeFields(exeBase, m.nemName, anchorHAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
            }
            if (m.nemIcon.valid) {
                const float nML = mirror ? -25.0f : 0.0f;
                const float nMR = mirror ? 0.0f : -25.0f;
                WriteNodeFields(exeBase, m.nemIcon, 0xFFu, true, nML, nMR, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
            }
        }
    }
}

void ApplyBankedMirror(uintptr_t exeBase, HudPerElemAlignState& st, uint8_t anchorHAlign, uint8_t anchorVAlign, bool mirror) {
    const float pivX = (anchorHAlign == 0u) ? 0.0f : ((anchorHAlign == 2u) ? 1.0f : 0.5f);
    const float pivY = (anchorVAlign == 0u) ? 0.0f : ((anchorVAlign == 2u) ? 1.0f : 0.5f);
    if (st.bankOuter.valid) {
        WriteNodeFields(exeBase, st.bankOuter, anchorHAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (st.bankScoreSection.valid) {
        WriteNodeFields(exeBase, st.bankScoreSection, anchorHAlign, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, mirror ? 1u : 0u, -1000.0f);
        WriteNodePivotXY(exeBase, st.bankScoreSection, pivX, pivY);
    }
    if (st.bankHealthRoot.valid) {
        WriteNodePivotXY(exeBase, st.bankHealthRoot, pivX, pivY);
    }
}

void ApplyFlashbackMirror(uintptr_t exeBase, HudPerElemAlignState& st, bool mirror) {
    if (st.fbCounterBox.valid && st.fbCounterBox.hasHStack) {
        WriteNodeFields(exeBase, st.fbCounterBox, 0xFFu, false, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, mirror ? 1u : 0u, -1000.0f);
    }
    if (st.fbIcon.valid) {
        WriteNodeFields(exeBase, st.fbIcon, 0xFFu, true, 0.0f, 0.0f, -1000.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
    }
    if (st.fbText.valid) {
        WriteNodeMarginTop(exeBase, st.fbText, -4.0f);
        WriteNodeMarginBottom(exeBase, st.fbText, 4.0f);
    }
}

} // namespace

void SetHudElementVisibleSafe(uintptr_t exeBase, void* elem, bool visible) {
    if (!exeBase || !elem) return;
    void* parent = SafeReadParent(elem);
    __try {
        auto fn = reinterpret_cast<FnSetVisible>(exeBase + kRvaSetVisible);
        fn(elem, visible);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    SafePropagateDirtyUp(parent, true, true, true);
}

void BindPerElemAlignState(uintptr_t exeBase, int slot, void* rootElem, HudPerElemAlignState& st) {
    st.Clear();
    if (!exeBase || !rootElem) return;
    st.slot = slot;

    switch (slot) {
        case HUD_ELEM_RACE_POSITIONS:
            BindRacePositions(exeBase, rootElem, st);
            break;
        case HUD_ELEM_TIMING:
            BindTiming(exeBase, rootElem, st);
            break;
        case HUD_ELEM_OBJECTIVES:
            BindObjectives(exeBase, rootElem, st);
            break;
        case HUD_ELEM_TEAMMATE_INFO:
            BindTeammateInfo(exeBase, rootElem, st);
            break;
        case HUD_ELEM_RACECRAFT:
            BindRacecraft(exeBase, rootElem, st);
            break;
        case HUD_ELEM_MESSAGES:
            BindMessages(exeBase, rootElem, st);
            break;
        case HUD_ELEM_BANKED_RACECRAFT:
            BindBankedRacecraft(exeBase, rootElem, st);
            break;
        case HUD_ELEM_FLASHBACK_COUNTER:
            BindFlashback(exeBase, rootElem, st);
            break;
        default:
            return;
    }
    st.bound = true;
}

void BindBankedHealthBarAlign(uintptr_t exeBase, void* healthBarElem, HudPerElemAlignState& st) {
    if (!exeBase || !healthBarElem) return;
    void* kids[4]{};
    if (SafeReadDirectChildren(healthBarElem, kids, 4) >= 1 && kids[0]) {
        SafeSnapshotNode(exeBase, kids[0], &st.bankHealthRoot);
    }
}

void ApplyPerElemAlignment(uintptr_t exeBase, HudPerElemAlignState& st,
                           uint8_t resolvedHAlign, bool timingCenterLine, bool resolvedMirror,
                           HudDriverIconMode driverIconMode,
                           uint8_t resolvedVAlign) {
    if (!exeBase || !st.bound) return;
    if (st.applied &&
        st.appliedHAlign == resolvedHAlign &&
        st.appliedVAlign == resolvedVAlign &&
        st.appliedCenterLine == timingCenterLine &&
        st.appliedMirror == resolvedMirror &&
        st.appliedDriverIcon == driverIconMode) {
        return;
    }

    switch (st.slot) {
        case HUD_ELEM_RACE_POSITIONS:
            ApplyRacePositionsAlign(exeBase, st, resolvedHAlign, driverIconMode);
            break;
        case HUD_ELEM_TIMING:
            ApplyTimingAlign(exeBase, st, resolvedHAlign, timingCenterLine);
            break;
        case HUD_ELEM_OBJECTIVES:
            ApplyObjectivesAlign(exeBase, st, resolvedHAlign);
            break;
        case HUD_ELEM_TEAMMATE_INFO:
            ApplyTeammateInfoAlign(exeBase, st, resolvedHAlign, resolvedVAlign, driverIconMode);
            break;
        case HUD_ELEM_RACECRAFT:
            ApplyRacecraftAlign(exeBase, st, resolvedHAlign, resolvedVAlign);
            break;
        case HUD_ELEM_MESSAGES:
            ApplyMessagesMirror(exeBase, st, resolvedHAlign, resolvedVAlign, resolvedMirror);
            break;
        case HUD_ELEM_BANKED_RACECRAFT:
            ApplyBankedMirror(exeBase, st, resolvedHAlign, resolvedVAlign, resolvedMirror);
            break;
        case HUD_ELEM_FLASHBACK_COUNTER:
            ApplyFlashbackMirror(exeBase, st, resolvedMirror);
            break;
        default:
            return;
    }

    st.applied = true;
    st.appliedHAlign = resolvedHAlign;
    st.appliedVAlign = resolvedVAlign;
    st.appliedCenterLine = timingCenterLine;
    st.appliedMirror = resolvedMirror;
    st.appliedDriverIcon = driverIconMode;
}

bool RefreshPerElemDynamicIcons(uintptr_t exeBase, HudPerElemAlignState& st) {
    if (!exeBase || !st.bound || !st.applied) {
        return false;
    }
    const HudDriverIconMode mode = st.appliedDriverIcon;
    const bool insideRow = HudDriverIconIsInsideRow(mode);
    const bool isTeammate = (st.slot == HUD_ELEM_TEAMMATE_INFO);
    if (!insideRow && !isTeammate) {
        return false;
    }

    const bool mirrorRight = (st.appliedHAlign == 2u);
    const bool usesMeasuredWidths = (mode == HUD_DRIVER_ICON_AFTER_NAME || mode == HUD_DRIVER_ICON_AFTER_GAP);
    bool needsMoreSync = false;

    auto syncOne = [&](HudEntrantBinding& e, uint8_t rootH) {
        if (!e.valid) return;
        const int vis = CountVisibleEntrantIcons(e);
        bool dirty = (vis != e.lastVisibleIconCount);
        if (usesMeasuredWidths && vis > 0) {
            float nameW = 0.0f, classW = 0.0f, sysW = 0.0f, resW = 0.0f;
            MeasureEntrantPartWidths(e, &nameW, &classW, &sysW, &resW);
            if (nameW <= 1.0f) {
                needsMoreSync = true;
            }
            if (std::fabs(nameW - e.lastNameW) > 1.5f ||
                std::fabs(classW - e.lastClassW) > 1.5f ||
                (mode == HUD_DRIVER_ICON_AFTER_GAP &&
                 (std::fabs(sysW - e.lastSysW) > 1.5f || std::fabs(resW - e.lastResultW) > 1.5f))) {
                dirty = true;
            }
        }
        if (dirty) {
            ApplyEntrantLayout(exeBase, e, mirrorRight, rootH, mode);
            needsMoreSync = true;
        }
    };

    if (st.slot == HUD_ELEM_RACE_POSITIONS) {
        const uint8_t entrantRootH = mirrorRight ? 2u : 0u;
        for (size_t i = 0; i < st.rpEntrantCount; ++i) {
            syncOne(st.rpEntrants[i], entrantRootH);
        }
    } else if (isTeammate) {
        // Collapse idle attack/defend icons (slid off-screen via margin.top +-75 while visible=True) so Center mode stays centered
        auto syncCmdIcon = [&](HudAlignNodeSnap& ic) {
            if (!ic.valid || !SafeReadVisible(ic.elem)) return;
            float mTop = 0.0f;
            if (!SafeReadMarginTop(ic.elem, &mTop)) return;
            const bool isOffscreen = (std::fabs(mTop) >= 50.0f);
            if (isOffscreen) {
                if (!ic.modified) {
                    WriteNodeFields(exeBase, ic, 0xFFu, false, 0.0f, 0.0f, 0.0f, 0xFFFFFFFFu, 0xFFu, -1000.0f);
                }
            } else if (ic.modified) {
                RestoreNodeSnap(exeBase, ic);
            }
        };
        syncCmdIcon(st.tmiAttackIcon);
        syncCmdIcon(st.tmiDefendIcon);
        if (insideRow) {
            syncOne(st.tmiEntrant, 0xFFu);
        }
    }
    return needsMoreSync;
}

void RestorePerElemAlignment(uintptr_t exeBase, HudPerElemAlignState& st) {
    if (!exeBase || !st.bound || !st.applied) return;

    switch (st.slot) {
        case HUD_ELEM_RACE_POSITIONS:
            RestoreNodeSnap(exeBase, st.rpEndOuterStack);
            RestoreNodeSnap(exeBase, st.rpEndClassIcon);
            RestoreNodeSnap(exeBase, st.rpEndClassPosWrap);
            RestoreNodeSnap(exeBase, st.rpEndClassPosText);
            RestoreNodeSnap(exeBase, st.rpStacker1);
            RestoreNodeSnap(exeBase, st.rpPlayerPos);
            RestoreNodeSnap(exeBase, st.rpStacker0);
            RestoreNodeSnap(exeBase, st.rpStacker2);
            RestoreNodeSnap(exeBase, st.rpDividerRect);
            RestoreNodeSnap(exeBase, st.rpClassDisplay);
            for (size_t i = 0; i < st.rpEntrantCount; ++i) RestoreEntrant(exeBase, st.rpEntrants[i]);
            break;
        case HUD_ELEM_TIMING:
            RestoreNodeSnap(exeBase, st.tmLapCount);
            RestoreNodeSnap(exeBase, st.tmStacker0);
            RestoreNodeSnap(exeBase, st.tmEndDistance);
            RestoreNodeSnap(exeBase, st.tmEndTime);
            for (size_t i = 0; i < st.tmRowCount; ++i) {
                RestoreNodeSnap(exeBase, st.tmRows[i].stack);
                RestoreNodeSnap(exeBase, st.tmRows[i].title);
                RestoreNodeSnap(exeBase, st.tmRows[i].pipe, true);
                RestoreNodeSnap(exeBase, st.tmRows[i].timeText);
                RestoreNodeSnap(exeBase, st.tmRows[i].emptyText);
            }
            RestoreChildOrder(exeBase, st.tmSplitOrder);
            RestoreNodeSnap(exeBase, st.tmSponsorWrap);
            RestoreNodeSnap(exeBase, st.tmSplitTitle);
            RestoreNodeSnap(exeBase, st.tmSplitPipe, true);
            RestoreNodeSnap(exeBase, st.tmSplitTime);
            RestoreNodeSnap(exeBase, st.tmSplitStack);
            RestoreNodeSnap(exeBase, st.tmSplitCtrl);
            break;
        case HUD_ELEM_OBJECTIVES:
            RestoreNodeSnap(exeBase, st.objInner);
            RestoreNodeSnap(exeBase, st.objTitleBg);
            RestoreNodeSnap(exeBase, st.objTitleWrap);
            RestoreNodeSnap(exeBase, st.objTitleText);
            for (size_t i = 0; i < st.objRowCount; ++i) {
                RestoreNodeSnap(exeBase, st.objRows[i].bg);
                RestoreNodeSnap(exeBase, st.objRows[i].icon);
                RestoreNodeSnap(exeBase, st.objRows[i].text);
                RestoreNodeSnap(exeBase, st.objRows[i].reward);
            }
            RestoreNodeSnap(exeBase, st.objAltStack);
            for (size_t i = 0; i < st.objAltKidCount; ++i) RestoreNodeSnap(exeBase, st.objAltKids[i]);
            break;
        case HUD_ELEM_TEAMMATE_INFO:
            RestoreNodeSnap(exeBase, st.tmiInner);
            RestoreNodeSnap(exeBase, st.tmiStack);
            RestoreNodeSnap(exeBase, st.tmiAttackIcon);
            RestoreNodeSnap(exeBase, st.tmiDefendIcon);
            RestoreEntrant(exeBase, st.tmiEntrant);
            break;
        case HUD_ELEM_RACECRAFT:
            RestoreNodeSnap(exeBase, st.rcInner);
            RestoreNodeSnap(exeBase, st.rcScoreSection);
            RestoreNodeSnap(exeBase, st.rcScoreStack);
            for (auto& kid : st.rcScoreKids) RestoreNodeSnap(exeBase, kid);
            RestoreNodeSnap(exeBase, st.rcMultDup);
            RestoreNodeSnap(exeBase, st.rcEventBg);
            RestoreNodeSnap(exeBase, st.rcEventStack);
            RestoreNodeSnap(exeBase, st.rcEventIcon);
            RestoreNodeSnap(exeBase, st.rcEventName);
            break;
        case HUD_ELEM_MESSAGES:
            RestoreNodeSnap(exeBase, st.msgParent);
            for (size_t i = 0; i < st.msgEntryCount; ++i) {
                RestoreChildOrder(exeBase, st.msgEntries[i].innerOrder);
                RestoreNodeSnap(exeBase, st.msgEntries[i].icon);
                RestoreNodeSnap(exeBase, st.msgEntries[i].title);
                RestoreNodeSnap(exeBase, st.msgEntries[i].subtext);
                RestoreNodeSnap(exeBase, st.msgEntries[i].innerStack);
                RestoreNodeSnap(exeBase, st.msgEntries[i].elimIcon);
                RestoreNodeSnap(exeBase, st.msgEntries[i].elimBg);
                RestoreNodeSnap(exeBase, st.msgEntries[i].nemIcon);
                RestoreNodeSnap(exeBase, st.msgEntries[i].nemName);
                RestoreNodeSnap(exeBase, st.msgEntries[i].nemStack0);
                RestoreNodeSnap(exeBase, st.msgEntries[i].nemRect2);
                RestoreNodeSnap(exeBase, st.msgEntries[i].nemStack2);
                RestoreNodeSnap(exeBase, st.msgEntries[i].nemNull0);
                RestoreNodeSnap(exeBase, st.msgEntries[i].bg);
                RestoreNodeSnap(exeBase, st.msgEntries[i].midWrap);
                RestoreNodeSnap(exeBase, st.msgEntries[i].wrapper);
            }
            break;
        case HUD_ELEM_BANKED_RACECRAFT:
            RestoreNodeSnap(exeBase, st.bankOuter);
            RestoreNodeSnap(exeBase, st.bankScoreSection);
            RestoreNodeSnap(exeBase, st.bankHealthRoot);
            break;
        case HUD_ELEM_FLASHBACK_COUNTER:
            RestoreNodeSnap(exeBase, st.fbCounterBox);
            RestoreNodeSnap(exeBase, st.fbIcon);
            RestoreNodeSnap(exeBase, st.fbText);
            break;
        default:
            break;
    }

    st.applied = false;
    st.appliedHAlign = 0xFFu;
    st.appliedVAlign = 0xFFu;
    st.appliedCenterLine = false;
    st.appliedMirror = false;
    st.appliedDriverIcon = HUD_DRIVER_ICON_DEFAULT;
}

} // namespace glmod
