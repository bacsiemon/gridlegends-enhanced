#pragma once

#include "config/settings.h"

#include <cstddef>
#include <cstdint>

namespace glmod {

// Snapshot of a single UIElement's alignment/layout/text/hstack properties for lossless apply & restore.
struct HudAlignNodeSnap {
    void* elem = nullptr;
    void* parent = nullptr;
    bool valid = false;
    bool modified = false;
    bool isText = false;
    bool hasHStack = false;
    uint8_t origHAlign = 0;
    uint8_t origVisible = 1;
    uint8_t origHStackInverted = 0;
    float origWidth = -1.0f;
    float origHeight = -1.0f;
    float origMarginL = 0.0f;
    float origMarginR = 0.0f;
    float origMarginT = 0.0f;
    float origMarginB = 0.0f;
    float origHStackSpacing = 0.0f;
    uint32_t origTextJust = 0;
    float origDesiredW = 0.0f;
    float origPivotX = 0.5f;      // transform pivot.x (0..1); animated scale/rotation grows around this point
    float origPivotY = 0.5f;      // transform pivot.y (0..1); animated scale/rotation grows around this point
    bool pivotModified = false;
    bool pivotYModified = false;
    bool marginTopModified = false;
    bool marginBottomModified = false;
};

// Snapshot of a UIElement's direct child pointer order for safe, in-place permutation & restore.
struct HudChildOrderSnap {
    static constexpr size_t kMaxChildren = 8;
    void* parent = nullptr;
    size_t count = 0;
    void* origOrder[kMaxChildren]{};
    bool valid = false;
    bool modified = false;
};

// Entrant row binding (used by Race Positions entrants and Teammate Info's teammate_entrant).
struct HudEntrantBinding {
    HudAlignNodeSnap rootSnap{};
    HudAlignNodeSnap iconOuter{};
    HudAlignNodeSnap iconStack{};
    HudAlignNodeSnap iconKids[6]{};
    size_t iconKidCount = 0;
    HudAlignNodeSnap posText{};
    HudAlignNodeSnap pipeRect{};
    HudAlignNodeSnap nameStack{};
    HudAlignNodeSnap classIcon{};
    HudAlignNodeSnap nameText{};
    HudAlignNodeSnap sysIcon{};
    HudAlignNodeSnap resultText{};
    HudAlignNodeSnap dlc3PosBg{};
    HudAlignNodeSnap dlc3Bg{};
    int lastVisibleIconCount = -1;
    float lastNameW = -1.0f;
    float lastClassW = -1.0f;
    float lastSysW = -1.0f;
    float lastResultW = -1.0f;
    bool valid = false;
};

// Timing row binding (session_time_stacker, current_lap_time_stacker, best_lap_stacker, session_time_remaining_stacker).
struct HudTimingRowBinding {
    HudAlignNodeSnap stack{};
    HudAlignNodeSnap title{};
    HudAlignNodeSnap pipe{};
    HudAlignNodeSnap timeText{};
    HudAlignNodeSnap emptyText{};
    bool valid = false;
};

// Objective row binding (bg_obj_01..03).
struct HudObjectiveRowBinding {
    HudAlignNodeSnap bg{};
    HudAlignNodeSnap icon{};
    HudAlignNodeSnap text{};
    HudAlignNodeSnap reward{};
    bool valid = false;
};

// Message entry binding (message_general, message_wrong_way, etc.).
struct HudMessageEntryBinding {
    HudAlignNodeSnap wrapper{};
    HudAlignNodeSnap midWrap{};
    HudAlignNodeSnap bg{};
    HudAlignNodeSnap innerStack{};
    HudChildOrderSnap innerOrder{};
    HudAlignNodeSnap icon{};
    HudAlignNodeSnap title{};
    HudAlignNodeSnap subtext{};
    HudAlignNodeSnap elimIcon{};
    HudAlignNodeSnap elimBg{};
    HudAlignNodeSnap nemNull0{};
    HudAlignNodeSnap nemStack2{};
    HudAlignNodeSnap nemRect2{};
    HudAlignNodeSnap nemStack0{};
    HudAlignNodeSnap nemName{};
    HudAlignNodeSnap nemIcon{};
    bool valid = false;
};

// Complete per-slot alignment / mirroring state, usable identically by live HUD and Actual HUD preview.
struct HudPerElemAlignState {
    int slot = -1;
    bool bound = false;
    bool applied = false;
    uint8_t appliedHAlign = 0xFFu;
    uint8_t appliedVAlign = 0xFFu;
    bool appliedCenterLine = false;
    bool appliedMirror = false;
    HudDriverIconMode appliedDriverIcon = HUD_DRIVER_ICON_DEFAULT;

    // 1. Race Positions
    HudAlignNodeSnap rpStacker1{};
    HudAlignNodeSnap rpPlayerPos{};
    HudAlignNodeSnap rpStacker0{};
    HudAlignNodeSnap rpStacker2{};
    HudAlignNodeSnap rpDividerRect{};
    HudAlignNodeSnap rpClassDisplay{};
    bool rpStackerIsRoot = false;
    HudAlignNodeSnap rpEndOuterStack{};
    HudAlignNodeSnap rpEndClassIcon{};
    HudAlignNodeSnap rpEndClassPosWrap{};
    HudAlignNodeSnap rpEndClassPosText{};
    HudEntrantBinding rpEntrants[8]{};
    size_t rpEntrantCount = 0;

    // 2. Timing
    HudAlignNodeSnap tmLapCount{};
    HudAlignNodeSnap tmStacker0{};
    HudTimingRowBinding tmRows[4]{};
    size_t tmRowCount = 0;
    HudAlignNodeSnap tmSplitCtrl{};
    HudAlignNodeSnap tmSplitStack{};
    HudChildOrderSnap tmSplitOrder{};
    HudAlignNodeSnap tmSponsorWrap{};
    HudAlignNodeSnap tmSponsorIcon{};
    HudAlignNodeSnap tmArrowIcon{};
    HudAlignNodeSnap tmSplitTitle{};
    HudAlignNodeSnap tmSplitPipe{};
    HudAlignNodeSnap tmSplitTime{};
    HudAlignNodeSnap tmEndDistance{};
    HudAlignNodeSnap tmEndTime{};

    // 3. Objectives
    HudAlignNodeSnap objInner{};
    HudAlignNodeSnap objTitleBg{};
    HudAlignNodeSnap objTitleWrap{};
    HudAlignNodeSnap objTitleText{};
    HudObjectiveRowBinding objRows[3]{};
    size_t objRowCount = 0;
    // Alt objective template (demo_derby / shared objective)
    HudAlignNodeSnap objAltStack{};
    HudAlignNodeSnap objAltKids[6]{};
    size_t objAltKidCount = 0;

    // 4. Teammate Info (session_standings_teammate)
    HudAlignNodeSnap tmiInner{};
    HudAlignNodeSnap tmiStack{};
    HudAlignNodeSnap tmiAttackIcon{};
    HudAlignNodeSnap tmiDefendIcon{};
    HudEntrantBinding tmiEntrant{};

    // 5. Racecraft Feed
    HudAlignNodeSnap rcInner{};
    HudAlignNodeSnap rcScoreSection{};
    HudAlignNodeSnap rcScoreStack{};
    HudAlignNodeSnap rcScoreKids[4]{};   // stacker0: [multiplier_duplicate, r_icon, racecraft_score, racecraft_multiplier]
    HudAlignNodeSnap rcMultDup{};        // opacity-0 spacer toggled visible with the multiplier to keep vanilla centring
    HudAlignNodeSnap rcEventBg{};
    HudAlignNodeSnap rcEventStack{};
    HudAlignNodeSnap rcEventIcon{};
    HudAlignNodeSnap rcEventName{};

    // 6. Messages
    HudAlignNodeSnap msgParent{};
    HudMessageEntryBinding msgEntries[10]{};
    size_t msgEntryCount = 0;

    // 7. Banked Racecraft
    HudAlignNodeSnap bankOuter{};
    HudAlignNodeSnap bankScoreSection{};
    HudAlignNodeSnap bankHealthRoot{};

    // 8. Flashback Counter
    HudAlignNodeSnap fbCounterBox{};
    HudAlignNodeSnap fbIcon{};
    HudAlignNodeSnap fbText{};

    void Clear() {
        *this = {};
    }
};

// Bind a live HUD element tree or Actual HUD preview root for per-element alignment & mirroring.
// Pass the element root for the given slot:
//   HUD_ELEM_RACE_POSITIONS    -> session_standings
//   HUD_ELEM_TIMING            -> lap_info
//   HUD_ELEM_OBJECTIVES        -> objective_section (or objective)
//   HUD_ELEM_TEAMMATE_INFO     -> session_standings_teammate
//   HUD_ELEM_RACECRAFT         -> racecraft_section
//   HUD_ELEM_MESSAGES          -> message_control_group (or standalone message_general for preview)
//   HUD_ELEM_BANKED_RACECRAFT  -> racecraft_banked_section
//   HUD_ELEM_FLASHBACK_COUNTER -> flashback_info's inner NullElement0 (parent of flashbacks_remaining)
void BindPerElemAlignState(uintptr_t exeBase, int slot, void* rootElem, HudPerElemAlignState& st);
void BindBankedHealthBarAlign(uintptr_t exeBase, void* healthBarElem, HudPerElemAlignState& st);

// Apply per-element alignment / mirroring rules.
//   resolvedHAlign: 0=Left, 1=Center, 2=Right (from ResolveHudContentHAlign or anchor for Mirror slots)
//   timingCenterLine: true => Timing Center (Line), false => Timing Center (Space)
//   resolvedMirror: true => mirrored icon side (for Mirror slots #6..8)
//   driverIconMode: Default / Hanging / BeforeName / AfterName / AfterGap (for Race Positions & Teammate Info)
//   resolvedVAlign: 0=Top, 1=Center, 2=Bottom (anchor vertical alignment for pivot.y anchoring)
void ApplyPerElemAlignment(uintptr_t exeBase, HudPerElemAlignState& st,
                           uint8_t resolvedHAlign, bool timingCenterLine, bool resolvedMirror,
                           HudDriverIconMode driverIconMode = HUD_DRIVER_ICON_DEFAULT,
                           uint8_t resolvedVAlign = 0u);

// Lightweight per-frame sync for inside-row Driver Icon modes (BeforeName / AfterName / AfterGap):
// updates entrant margins & icon offset immediately when badges or driver/gap widths change.
// Returns true if any row still awaits its first layout measurement or was updated.
bool RefreshPerElemDynamicIcons(uintptr_t exeBase, HudPerElemAlignState& st);

// Restore every modified node and child order in st back to its exact vanilla snapshot.
void RestorePerElemAlignment(uintptr_t exeBase, HudPerElemAlignState& st);

// SEH-safe visibility helper (calls UIElement::SetVisible + propagates dirty flags up tree).
void SetHudElementVisibleSafe(uintptr_t exeBase, void* elem, bool visible);

} // namespace glmod
