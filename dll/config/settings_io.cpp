#include "config/settings.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace glmod {
namespace {

ModSettings g_settings;

std::string Trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string ToLowerCopy(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool ParseBool(const std::string& val, bool fallback) {
    const std::string lower = ToLowerCopy(val);
    if (lower == "1" || lower == "true" || lower == "yes" || lower == "on") return true;
    if (lower == "0" || lower == "false" || lower == "no" || lower == "off") return false;
    return fallback;
}

float ParseFloat(const std::string& val, float fallback) {
    char* end = nullptr;
    float out = std::strtof(val.c_str(), &end);
    return (end != val.c_str()) ? out : fallback;
}

int ParseInt(const std::string& val, int fallback) {
    char* end = nullptr;
    long out = std::strtol(val.c_str(), &end, 0);
    return (end != val.c_str()) ? static_cast<int>(out) : fallback;
}

float SanitizeFovDeg(float v) {
    if (v <= 0.0f) return 0.0f;
    return std::clamp(v, kFovMinDeg, kFovMaxDeg);
}

float SanitizeHudMotion(float v) {
    return std::clamp(v, kHudMotionMin, kHudMotionMax);
}

float SanitizeSteppedFloat(float v, float minVal, float maxVal, float step) {
    const float clamped = std::clamp(v, minVal, maxVal);
    return std::round(clamped / step) * step;
}

float SanitizeHudScalePct(float v) {
    return SanitizeSteppedFloat(v, kHudScaleMinPct, kHudScaleMaxPct, kHudScaleStepPct);
}

float SanitizeHudSafeZonePct(float v, float minPct) {
    return SanitizeSteppedFloat(v, minPct, kHudSafeZoneMaxPct, kHudSafeZoneStepPct);
}

float SanitizeHudMinimapRadiusPct(float v) {
    return SanitizeSteppedFloat(v, kHudMinimapRadiusMinPct, kHudMinimapRadiusMaxPct, kHudMinimapRadiusStepPct);
}

float SanitizeHudMinimapIconSizePct(float v) {
    return SanitizeSteppedFloat(v, kHudMinimapIconSizeMinPct, kHudMinimapIconSizeMaxPct, kHudMinimapIconSizeStepPct);
}

float SanitizeHudMinimapBgOpacityPct(float v) {
    return SanitizeSteppedFloat(v, kHudMinimapBgOpacityMinPct, kHudMinimapBgOpacityMaxPct, kHudMinimapBgOpacityStepPct);
}

float SanitizeHudCurveStrengthPct(float v) {
    return SanitizeSteppedFloat(v, kHudCurveStrengthMin, kHudCurveStrengthMax, kHudCurveStrengthStep);
}

std::string CompactToken(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (std::isalnum(c)) {
            out.push_back(static_cast<char>(std::tolower(c)));
        }
    }
    return out;
}

template <typename Enum, size_t N>
bool MatchOptionTable(const std::string& lo, const std::array<const char*, N>& table, Enum* out) {
    const std::string compact = CompactToken(lo);
    for (size_t i = 0; i < N; ++i) {
        const std::string iniLo = ToLowerCopy(table[i]);
        if (lo == iniLo || compact == iniLo) {
            if (out) *out = static_cast<Enum>(i);
            return true;
        }
    }
    return false;
}

bool ParseHudAnchor(const std::string& token, HudAnchor* out) {
    return MatchOptionTable(ToLowerCopy(Trim(token)), kHudAnchorIniNames, out);
}

bool ParseHudPreviewMode(const std::string& token, HudPreviewMode* out) {
    std::string lo = ToLowerCopy(Trim(token));
    if (lo == "panel (boxes)") lo = "panel";
    else if (lo == "panel (actual hud)") lo = "panelactual";
    else if (lo == "full-screen (boxes)") lo = "fullscreen";
    else if (lo == "full-screen (actual hud)") lo = "fullscreenactual";
    else if (lo == "both (boxes)") lo = "both";
    else if (lo == "both (actual hud)") lo = "bothactual";
    return MatchOptionTable(lo, kHudPreviewModeIniNames, out);
}

bool ParseHudContentAlign(const std::string& token, HudContentAlign* out) {
    std::string lo = ToLowerCopy(Trim(token));
    if (lo == "centre") lo = "center";
    if (lo == "center (space)" || lo == "centerspace") lo = "center";
    if (lo == "centreline" || lo == "center (line)" || lo == "centerline") lo = "centerline";
    return MatchOptionTable(lo, kHudContentAlignIniNames, out);
}

bool ParseHudMirrorMode(const std::string& token, HudMirrorMode* out) {
    std::string lo = ToLowerCopy(Trim(token));
    if (lo == "right" || lo == "true" || lo == "1" || lo == "yes") lo = "on";
    if (lo == "left" || lo == "center" || lo == "centre" || lo == "false" || lo == "0" || lo == "no") lo = "off";
    return MatchOptionTable(lo, kHudMirrorModeIniNames, out);
}

bool ParseHudTeammateInfoMode(const std::string& token, HudTeammateInfoMode* out) {
    std::string lo = ToLowerCopy(Trim(token));
    if (lo == "withcontrols" || lo == "belowdpadcontrols" || lo == "below d-pad controls") lo = "belowcontrols";
    if (lo == "separate") lo = "floating";
    return MatchOptionTable(lo, kHudTeammateInfoModeIniNames, out);
}

bool ParseHudDriverIconMode(const std::string& token, HudDriverIconMode* out) {
    std::string lo = ToLowerCopy(Trim(token));
    if (lo == "hang" || lo == "overhang" || lo == "outside") lo = "hanging";
    if (lo == "insiderow" || lo == "inside row" || lo == "inside" || lo == "inline") lo = "beforename";
    if (lo == "aftertimer" || lo == "after timer" || lo == "endofrow" || lo == "end of row" || lo == "rowend" || lo == "row end") lo = "aftergap";
    return MatchOptionTable(lo, kHudDriverIconModeIniNames, out);
}

bool ParseHudMinimapType(const std::string& token, HudMinimapType* out) {
    std::string lo = ToLowerCopy(Trim(token));
    if (lo == "expanded" || lo == "circle" || lo == "circle expanded") lo = "circleexpanded";
    if (lo == "full" || lo == "gt" || lo == "granturismo" || lo == "gran turismo" ||
        lo == "full view" || lo == "full view (gran turismo)") {
        lo = "fullview";
    }
    return MatchOptionTable(lo, kHudMinimapTypeIniNames, out);
}

bool ParseHudCurveMode(const std::string& token, HudCurveMode* out) {
    std::string lo = ToLowerCopy(Trim(token));
    if (lo == "fm5") lo = "spherical";
    else if (lo == "hd2") lo = "visor";
    else if (lo == "fm7") lo = "angled";
    return MatchOptionTable(lo, kHudCurveModeIniNames, out);
}

bool ParseCollisionFixPreset(const std::string& token, CollisionFixPreset* out) {
    std::string lo = ToLowerCopy(Trim(token));
    if (lo == "off" || lo == "default") lo = "vanilla";
    else if (lo == "symmetric") lo = "fair";
    else if (lo == "raw" || lo == "raw physics") lo = "rawphysics";
    else if (lo == "custom (ini)") lo = "custom";
    return MatchOptionTable(lo, kCollisionFixPresetIniNames, out);
}

std::optional<bool> ParseOptionalBool(const std::string& val) {
    const std::string lo = ToLowerCopy(Trim(val));
    if (lo.empty() || lo == "default" || lo == "auto" || lo == "vanilla") {
        return std::nullopt;
    }
    if (lo == "1" || lo == "true" || lo == "yes" || lo == "on") return true;
    if (lo == "0" || lo == "false" || lo == "no" || lo == "off") return false;
    return std::nullopt;
}

std::optional<float> ParseOptionalFloat(const std::string& val) {
    const std::string trimmed = Trim(val);
    const std::string lo = ToLowerCopy(trimmed);
    if (lo.empty() || lo == "default" || lo == "auto" || lo == "vanilla") {
        return std::nullopt;
    }
    char* end = nullptr;
    float out = std::strtof(trimmed.c_str(), &end);
    if (end != trimmed.c_str() && std::isfinite(out)) {
        return out;
    }
    return std::nullopt;
}

std::optional<int> ParseOptionalInt(const std::string& val) {
    const std::string trimmed = Trim(val);
    const std::string lo = ToLowerCopy(trimmed);
    if (lo.empty() || lo == "default" || lo == "auto" || lo == "vanilla") {
        return std::nullopt;
    }
    char* end = nullptr;
    long out = std::strtol(trimmed.c_str(), &end, 10);
    if (end != trimmed.c_str()) {
        return static_cast<int>(out);
    }
    return std::nullopt;
}

void ApplyCollisionFixKey(const std::string& key, const std::string& val, CollisionFixSettings& out) {
    if (key == "Preset") {
        CollisionFixPreset p = out.preset;
        if (ParseCollisionFixPreset(val, &p)) {
            out.preset = p;
        }
    } else if (key == "LogChanges") {
        out.logChanges = ParseBool(val, out.logChanges);
    } else if (key == "LogContacts") {
        out.logContacts = ParseBool(val, out.logContacts);
    } else if (key == "ForceSymmetricScales") {
        out.forceSymmetricScales = ParseBool(val, out.forceSymmetricScales);
    } else if (key == "BypassNormalRewrite") {
        out.bypassNormalRewrite = ParseBool(val, out.bypassNormalRewrite);
    } else if (key == "EnableComInterp") {
        out.enableComInterp = ParseOptionalBool(val);
    } else if (key == "EnableUpDirResolve") {
        out.enableUpDirResolve = ParseOptionalBool(val);
    } else if (key == "EnableAiVsAi") {
        out.enableAiVsAi = ParseOptionalBool(val);
    } else if (key == "VehVsVehFrictionless") {
        out.vehVsVehFrictionless = ParseOptionalBool(val);
    } else if (key == "ComInterpAIMin") {
        out.comInterpAIMin = ParseOptionalFloat(val);
    } else if (key == "ComInterpAIMax") {
        out.comInterpAIMax = ParseOptionalFloat(val);
    } else if (key == "ComInterpHumanMin") {
        out.comInterpHumanMin = ParseOptionalFloat(val);
    } else if (key == "ComInterpHumanMax") {
        out.comInterpHumanMax = ParseOptionalFloat(val);
    } else if (key == "UpDirInterp") {
        out.upDirInterp = ParseOptionalFloat(val);
    } else if (key == "AbsTriggerSpeed") {
        out.absTriggerSpeed = ParseOptionalFloat(val);
    } else if (key == "RelTriggerSpeed") {
        out.relTriggerSpeed = ParseOptionalFloat(val);
    } else if (key == "MinMassScale") {
        out.minMassScale = ParseOptionalFloat(val);
    } else if (key == "MaxMassScale") {
        out.maxMassScale = ParseOptionalFloat(val);
    } else if (key == "MinInertiaScale") {
        out.minInertiaScale = ParseOptionalFloat(val);
    } else if (key == "MaxInertiaScale") {
        out.maxInertiaScale = ParseOptionalFloat(val);
    } else if (key == "MinAngle") {
        out.minAngle = ParseOptionalFloat(val);
    } else if (key == "MaxAngle") {
        out.maxAngle = ParseOptionalFloat(val);
    } else if (key == "MinDistance") {
        out.minDistance = ParseOptionalFloat(val);
    } else if (key == "MaxDistance") {
        out.maxDistance = ParseOptionalFloat(val);
    } else if (key == "MinVelocityToContactDelta") {
        out.minVelocityToContactDelta = ParseOptionalFloat(val);
    } else if (key == "WheelToWheelFriction") {
        out.wheelToWheelFriction = ParseOptionalFloat(val);
    } else if (key == "WheelToWheelMultiple") {
        out.wheelToWheelMultiple = ParseOptionalFloat(val);
    } else if (key == "WheelToWheelMaxImpulse") {
        out.wheelToWheelMaxImpulse = ParseOptionalFloat(val);
    } else if (key == "AiBiasingPercentage") {
        out.aiBiasingPercentage = ParseOptionalFloat(val);
    } else if (key == "EnableDullAngularEffect") {
        out.enableDullAngularEffect = ParseOptionalBool(val);
    } else if (key == "MaxInertiaScaleDullAngularEffect") {
        out.maxInertiaScaleDullAngularEffect = ParseOptionalFloat(val);
    } else if (key == "DisableAiAntiSlideGrip") {
        out.disableAiAntiSlideGrip = ParseOptionalBool(val);
    } else if (key == "AiAntiSlideGripOutward") {
        out.aiAntiSlideGripOutward = ParseOptionalFloat(val);
    } else if (key == "AiAntiSlideGripInward") {
        out.aiAntiSlideGripInward = ParseOptionalFloat(val);
    } else if (key == "DisableAiGripMultipliers") {
        out.disableAiGripMultipliers = ParseOptionalBool(val);
    } else if (key == "EqualizeAiPower") {
        out.equalizeAiPower = ParseOptionalBool(val);
    } else if (key == "EqualizeAiPlayerContact") {
        out.equalizeAiPlayerContact = ParseOptionalBool(val);
    } else if (key == "DisableAiBarge") {
        out.disableAiBarge = ParseOptionalBool(val);
    } else if (key == "AiContactPlayerMergeFactor") {
        out.aiContactPlayerMergeFactor = ParseOptionalFloat(val);
    } else if (key == "AiAlongsidePlayerMult") {
        out.aiAlongsidePlayerMult = ParseOptionalFloat(val);
    } else if (key == "AiCollisionOffsetMergeFactor") {
        out.aiCollisionOffsetMergeFactor = ParseOptionalFloat(val);
    } else if (key == "AiOffsetPowerMultiplier") {
        out.aiOffsetPowerMultiplier = ParseOptionalFloat(val);
    } else if (key == "AiSteerAngVelFactor") {
        out.aiSteerAngVelFactor = ParseOptionalFloat(val);
    } else if (key == "AiSteerAngleFactorMax") {
        out.aiSteerAngleFactorMax = ParseOptionalFloat(val);
    } else if (key == "AiSteerSlideFactor") {
        out.aiSteerSlideFactor = ParseOptionalFloat(val);
    } else if (key == "DisableAiAggression") {
        out.disableAiAggression = ParseOptionalBool(val);
    } else if (key == "DisableAiAssists") {
        out.disableAiAssists = ParseOptionalBool(val);
    } else if (key == "AiAssistAbs") {
        out.aiAssistAbs = ParseOptionalFloat(val);
    } else if (key == "AiAssistAtc") {
        out.aiAssistAtc = ParseOptionalFloat(val);
    } else if (key == "AiAssistEsp") {
        out.aiAssistEsp = ParseOptionalFloat(val);
    } else if (key == "AiTcLevel") {
        out.aiTcLevel = ParseOptionalFloat(val);
    } else if (key == "AiCollisionReactionDelayMs") {
        out.aiCollisionReactionDelayMs = ParseOptionalInt(val);
    } else if (key == "ForceAiFullPhysicsLod") {
        out.forceAiFullPhysicsLod = ParseOptionalBool(val);
    } else if (key == "EqualizeAiSteeringClamp") {
        out.equalizeAiSteeringClamp = ParseOptionalBool(val);
    }
}

void ParseHudElementEntry(int slot, const std::string& val, HudLayoutSettings& layout) {
    std::string trimmed = Trim(val);
    if (trimmed.empty() || ToLowerCopy(trimmed) == "default") {
        // Reset only per-element transform fields; preserve standalone MinimapRadius/Icon settings
        const auto& info = kHudElementSlots[slot];
        layout.elements[slot].customized = false;
        layout.elements[slot].anchor = info.defaultAnchor;
        layout.elements[slot].x = info.defaultX;
        layout.elements[slot].y = info.defaultY;
        layout.elements[slot].scalePct = kHudScaleDefaultPct;
        layout.elements[slot].align = HUD_ALIGN_AUTO;
        layout.elements[slot].mirror = HUD_MIRROR_AUTO;
        return;
    }

    // Parse CSV: Anchor, X, Y[, Scale%[, AlignOrMirror]]
    std::string parts[5];
    int count = 0;
    size_t pos = 0;
    while (count < 5 && pos <= trimmed.size()) {
        size_t comma = trimmed.find(',', pos);
        if (comma == std::string::npos) {
            parts[count++] = Trim(trimmed.substr(pos));
            break;
        }
        parts[count++] = Trim(trimmed.substr(pos, comma - pos));
        pos = comma + 1;
    }

    if (slot == HUD_ELEM_PROXIMITY) {
        const auto& info = kHudElementSlots[slot];
        float scalePct = kHudScaleDefaultPct;
        if (count == 1) {
            scalePct = SanitizeHudScalePct(ParseFloat(parts[0], kHudScaleDefaultPct));
        } else if (count >= 4) {
            scalePct = SanitizeHudScalePct(ParseFloat(parts[3], kHudScaleDefaultPct));
        }
        layout.elements[slot].anchor = info.defaultAnchor;
        layout.elements[slot].x = info.defaultX;
        layout.elements[slot].y = info.defaultY;
        layout.elements[slot].align = HUD_ALIGN_AUTO;
        layout.elements[slot].mirror = HUD_MIRROR_AUTO;
        layout.elements[slot].scalePct = scalePct;
        layout.elements[slot].customized = (std::fabs(scalePct - kHudScaleDefaultPct) >= 0.5f);
        return;
    }

    HudAnchor anchor = kHudElementSlots[slot].defaultAnchor;
    if (count < 3 || !ParseHudAnchor(parts[0], &anchor)) {
        return;
    }

    float x = ParseFloat(parts[1], kHudElementSlots[slot].defaultX);
    float y = ParseFloat(parts[2], kHudElementSlots[slot].defaultY);
    float scalePct = (count >= 4) ? SanitizeHudScalePct(ParseFloat(parts[3], kHudScaleDefaultPct)) : kHudScaleDefaultPct;
    HudContentAlign align = HUD_ALIGN_AUTO;
    HudMirrorMode mirror = HUD_MIRROR_AUTO;
    if (count >= 5) {
        if (GetHudSlotAlignKind(slot) == HUD_ALIGN_KIND_MIRROR) {
            ParseHudMirrorMode(parts[4], &mirror);
        } else {
            ParseHudContentAlign(parts[4], &align);
            if (slot == HUD_ELEM_RACECRAFT) {
                // Legacy Racecraft `Mirror` values (Off/On) -> Left/Right alignment.
                const std::string lo = ToLowerCopy(parts[4]);
                if (lo == "off") align = HUD_ALIGN_LEFT;
                else if (lo == "on") align = HUD_ALIGN_RIGHT;
            }
            if (GetHudSlotAlignKind(slot) != HUD_ALIGN_KIND_TIMING && align == HUD_ALIGN_CENTER_LINE) {
                align = HUD_ALIGN_CENTER;
            }
        }
    }

    layout.elements[slot].customized = true;
    layout.elements[slot].anchor = anchor;
    layout.elements[slot].x = std::clamp(x, -400.0f, 400.0f);
    layout.elements[slot].y = std::clamp(y, -100.0f, 100.0f);
    layout.elements[slot].scalePct = scalePct;
    layout.elements[slot].align = align;
    layout.elements[slot].mirror = mirror;
}

} // namespace

ModSettings& GetSettings() {
    return g_settings;
}

std::wstring GetGameDirectory() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        return L".";
    }
    std::wstring full(buf, n);
    size_t slash = full.find_last_of(L"\\/");
    return (slash != std::wstring::npos) ? full.substr(0, slash) : L".";
}

namespace {

std::wstring GetIniFilePath() {
    return GetGameDirectory() + L"\\gridlegends_enhanced.ini";
}

FILETIME g_lastCollisionIniWriteTime{};
bool g_hasCollisionIniWriteTime = false;

bool WriteDefaultIniIfMissing() {
    const std::wstring path = GetIniFilePath();
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES) {
        return true;
    }

    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wt") != 0 || !f) {
        return false;
    }

    const char* kDefaultIni =
        "; gridlegends-enhanced configuration\n"
        "; Adjust settings in-game under Options -> Gameplay -> Field of View,\n"
        "; Options -> Gameplay -> On-Screen Display, and Options -> Video -> Basic.\n\n"
        "[General]\n"
        "Enabled = true\n"
        "SkipIntro = false\n"
        "PauseWhileUnfocused = true\n"
        "AutosaveSettings = false\n"
        "FixSponsorProgress = true\n"
        "KeepSponsorProgressOnSwitch = true\n"
        "LogVerbose = true\n"
        "PollIntervalMs = 8\n\n"
        "[CameraFOV]\n"
        "; Per-camera horizontal FOV in degrees (30 to 120, step 5). 0 = vanilla default.\n"
        "Bumper = 0\n"
        "Bonnet = 0\n"
        "Dash = 0\n"
        "Pillar = 0\n"
        "Cockpit = 0\n"
        "NearChase = 0\n"
        "FarChase = 0\n\n"
        "[HUD]\n"
        "; HUD motion intensities (0 to 100, step 5). Set all to 0 to disable.\n"
        "Motion2DHorizontal = 50\n"
        "Motion2DVertical = 50\n"
        "Motion3D = 50\n"
        "SpeedZoomOut = 50\n"
        "Rotation = true\n"
        "; HUD curve effect: Off, Spherical, Visor, Angled\n"
        "HudCurve = Off\n"
        "HudCurveStrength = 50\n\n"
        "[HUDLayout]\n"
        "; Customizable HUD element anchors, vertical-aspect positions (178x100 on 16:9), safe zone, and scales.\n"
        "Enabled = false\n"
        "GlobalScale = 100\n"
        "SafeZoneWidth = 100\n"
        "SafeZoneHeight = 100\n"
        "MinimapRadius = 100\n"
        "MinimapIconSize = 100\n"
        "MinimapIconAutoScale = false\n"
        "MinimapType = Default\n"
        "MinimapAutoRotate = true\n"
        "MinimapBgOpacity = 20\n"
        "PreventOverlap = true\n"
        "PreviewMode = Panel\n"
        "TeammateInfoMode = BelowControls\n"
        "DriverIcon = Default\n"
        "; Per-element format: Anchor, X, Y, Scale%[, AlignOrMirror] (or Default)\n"
        "; Proximity format: Scale% (or Default)\n"
        "; Anchors: TopLeft, TopCenter, TopRight, CenterLeft, CenterRight, BottomLeft, BottomCenter, BottomRight\n"
        "; Align: Auto, Left, Center, CenterLine (Timing), Right | Mirror: Auto, Off, On\n"
        "Speedometer = Default\n"
        "MiniMap = Default\n"
        "RacePositions = Default\n"
        "Timing = Default\n"
        "Proximity = Default\n"
        "FlashbackCounter = Default\n"
        "TeammateControls = Default\n"
        "DriftScore = Default\n"
        "Objectives = Default\n"
        "Racecraft = Default\n"
        "BankedRacecraft = Default\n"
        "Messages = Default\n"
        "TeammateInfo = Default\n\n"
        "[CollisionFix]\n"
        "; Live-reloaded AI collision & recovery equalizer (edits apply within ~0.5s).\n"
        "; Preset: Vanilla (Off), Fair (balanced collision assist + no AI anti-slide/player-target bias + reaction limits, keeps vanilla AI pace), RawPhysics (full parity + 960 Hz AI), Custom\n"
        "Preset = Vanilla\n"
        "LogChanges = true\n"
        "; AI anti-slide lateral grip, power/catchup, steering clamp & AIConfig overrides (commented = preset default):\n"
        "; DisableAiAntiSlideGrip = true\n"
        "; AiAntiSlideGripOutward = 0.0\n"
        "; AiAntiSlideGripInward = 0.0\n"
        "; DisableAiGripMultipliers = false\n"
        "; EqualizeAiPower = false\n"
        "; EqualizeAiPlayerContact = true\n"
        "; DisableAiBarge = false\n"
        "; AiContactPlayerMergeFactor = 1.0\n"
        "; AiAlongsidePlayerMult = 1.0\n"
        "; AiCollisionOffsetMergeFactor = 1.0\n"
        "; AiOffsetPowerMultiplier = 1.0\n"
        "; AiSteerAngVelFactor = -0.4\n"
        "; AiSteerAngleFactorMax = 2.7\n"
        "; AiSteerSlideFactor = 0.5\n"
        "; DisableAiAggression = true\n"
        "; DisableAiAssists = true\n"
        "; AiAssistAbs = 0.0\n"
        "; AiAssistAtc = 0.0\n"
        "; AiAssistEsp = 0.0\n"
        "; AiTcLevel = 0.0\n"
        "; AiCollisionReactionDelayMs = 250\n"
        "; ForceAiFullPhysicsLod = true\n"
        "; EqualizeAiSteeringClamp = true\n"
        "; Optional collision_assistance.* per-field overrides (Default/commented = keep preset value):\n"
        "; EnableComInterp = true\n"
        "; EnableUpDirResolve = true\n"
        "; EnableAiVsAi = false\n"
        "; VehVsVehFrictionless = true\n"
        "; ComInterpAIMin = 0.1\n"
        "; ComInterpAIMax = 0.2\n"
        "; ComInterpHumanMin = 0.5\n"
        "; ComInterpHumanMax = 0.775\n"
        "; MinMassScale = 1.125\n"
        "; MaxMassScale = 1.5\n"
        "; MinInertiaScale = 1.125\n"
        "; MaxInertiaScale = 1.5\n"
        "; AiBiasingPercentage = 0.05\n"
        "; EnableDullAngularEffect = true\n"
        "; MaxInertiaScaleDullAngularEffect = 500.0\n";

    std::fputs(kDefaultIni, f);
    std::fclose(f);
    return true;
}

bool SaveHudMotionToIni(int slot, float val) {
    if (slot < 0 || slot >= HUD_MOTION_COUNT) return false;
    wchar_t wKey[48]{};
    MultiByteToWideChar(CP_UTF8, 0, kHudMotionSlots[slot].iniKey, -1, wKey, 48);
    wchar_t wVal[32]{};
    std::swprintf(wVal, 32, L"%.0f", SanitizeHudMotion(val));
    const std::wstring path = GetIniFilePath();
    return WritePrivateProfileStringW(L"HUD", wKey, wVal, path.c_str()) != 0;
}

} // namespace

bool LoadSettingsFromIni() {
    WriteDefaultIniIfMissing();
    const std::wstring path = GetIniFilePath();

    std::ifstream in(path);
    if (!in.is_open()) {
        LogWarn("Could not open INI file; using defaults.");
        return false;
    }

    ModSettings parsed;
    std::string section;
    std::string line;
    while (std::getline(in, line)) {
        std::string trimmed = Trim(line);
        if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#') {
            continue;
        }
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            section = Trim(trimmed.substr(1, trimmed.size() - 2));
            continue;
        }
        size_t eq = trimmed.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        std::string key = Trim(trimmed.substr(0, eq));
        std::string val = Trim(trimmed.substr(eq + 1));

        if (section == "General") {
            if (key == "Enabled") parsed.enabled = ParseBool(val, parsed.enabled);
            else if (key == "SkipIntro") parsed.skipIntro = ParseBool(val, parsed.skipIntro);
            else if (key == "PauseWhileUnfocused") parsed.pauseWhileUnfocused = ParseBool(val, parsed.pauseWhileUnfocused);
            else if (key == "AutosaveSettings") parsed.autosaveSettings = ParseBool(val, parsed.autosaveSettings);
            else if (key == "FixSponsorProgress") parsed.fixSponsorProgress = ParseBool(val, parsed.fixSponsorProgress);
            else if (key == "KeepSponsorProgressOnSwitch") parsed.keepSponsorProgressOnSwitch = ParseBool(val, parsed.keepSponsorProgressOnSwitch);
            else if (key == "LogVerbose") parsed.logVerbose = ParseBool(val, parsed.logVerbose);
            else if (key == "PollIntervalMs") parsed.pollIntervalMs = ParseInt(val, parsed.pollIntervalMs);
        } else if (section == "CameraFOV") {
            for (int i = 0; i < CAM_COUNT; ++i) {
                if (key == kCameraSlots[i].iniKey) {
                    parsed.cameraFovDeg[i] = SanitizeFovDeg(ParseFloat(val, 0.0f));
                }
            }
            // Support legacy keys only if modern key wasn't already loaded
            if (key == "Dashboard" && parsed.cameraFovDeg[CAM_DASH] == 0.0f) parsed.cameraFovDeg[CAM_DASH] = SanitizeFovDeg(ParseFloat(val, 0.0f));
            else if (key == "ChaseNear" && parsed.cameraFovDeg[CAM_CHASE_NEAR] == 0.0f) parsed.cameraFovDeg[CAM_CHASE_NEAR] = SanitizeFovDeg(ParseFloat(val, 0.0f));
            else if (key == "ChaseFar" && parsed.cameraFovDeg[CAM_CHASE_FAR] == 0.0f) parsed.cameraFovDeg[CAM_CHASE_FAR] = SanitizeFovDeg(ParseFloat(val, 0.0f));
        } else if (section == "HUD") {
            if (key == "Rotation" || key == "RollMotion") {
                parsed.hudMotionRoll = ParseBool(val, parsed.hudMotionRoll);
            } else if (key == "HudCurve") {
                HudCurveMode cm = parsed.hudCurveMode;
                if (ParseHudCurveMode(val, &cm)) {
                    parsed.hudCurveMode = cm;
                }
            } else if (key == "HudCurveStrength") {
                parsed.hudCurveStrengthPct = SanitizeHudCurveStrengthPct(ParseFloat(val, kHudCurveStrengthDefault));
            } else {
                for (int i = 0; i < HUD_MOTION_COUNT; ++i) {
                    if (key == kHudMotionSlots[i].iniKey) {
                        parsed.hudMotion[i] = SanitizeHudMotion(ParseFloat(val, kHudMotionSlots[i].defaultVal));
                    }
                }
            }
        } else if (section == "HUDLayout") {
            if (key == "Enabled") {
                parsed.hudLayout.enabled = ParseBool(val, parsed.hudLayout.enabled);
            } else if (key == "GlobalScale") {
                parsed.hudLayout.globalScalePct = SanitizeHudScalePct(ParseFloat(val, kHudScaleDefaultPct));
            } else if (key == "SafeZoneWidth") {
                parsed.hudLayout.safeZoneWidthPct = SanitizeHudSafeZonePct(ParseFloat(val, kHudSafeZoneDefaultPct), kHudSafeZoneWidthMinPct);
            } else if (key == "SafeZoneHeight") {
                parsed.hudLayout.safeZoneHeightPct = SanitizeHudSafeZonePct(ParseFloat(val, kHudSafeZoneDefaultPct), kHudSafeZoneHeightMinPct);
            } else if (key == "MinimapRadius") {
                parsed.hudLayout.minimapRadiusPct = SanitizeHudMinimapRadiusPct(ParseFloat(val, kHudMinimapRadiusDefaultPct));
            } else if (key == "MinimapIconSize") {
                parsed.hudLayout.minimapIconSizePct = SanitizeHudMinimapIconSizePct(ParseFloat(val, kHudMinimapIconSizeDefaultPct));
            } else if (key == "MinimapIconAutoScale") {
                parsed.hudLayout.minimapIconAutoScale = ParseBool(val, kHudMinimapIconAutoScaleDefault);
            } else if (key == "MinimapType") {
                HudMinimapType mt = parsed.hudLayout.minimapType;
                if (ParseHudMinimapType(val, &mt)) {
                    parsed.hudLayout.minimapType = mt;
                }
            } else if (key == "MinimapAutoRotate") {
                parsed.hudLayout.minimapAutoRotate = ParseBool(val, kHudMinimapAutoRotateDefault);
            } else if (key == "MinimapBgOpacity") {
                parsed.hudLayout.minimapBgOpacityPct = SanitizeHudMinimapBgOpacityPct(ParseFloat(val, kHudMinimapBgOpacityDefaultPct));
            } else if (key == "PreventOverlap") {
                parsed.hudLayout.preventOverlap = ParseBool(val, parsed.hudLayout.preventOverlap);
            } else if (key == "PreviewMode") {
                HudPreviewMode pm = parsed.hudLayout.previewMode;
                if (ParseHudPreviewMode(val, &pm)) {
                    parsed.hudLayout.previewMode = pm;
                }
            } else if (key == "TeammateInfoMode") {
                HudTeammateInfoMode tm = parsed.hudLayout.teammateInfoMode;
                if (ParseHudTeammateInfoMode(val, &tm)) {
                    parsed.hudLayout.teammateInfoMode = tm;
                }
            } else if (key == "DriverIcon") {
                HudDriverIconMode dm = parsed.hudLayout.driverIconMode;
                if (ParseHudDriverIconMode(val, &dm)) {
                    parsed.hudLayout.driverIconMode = dm;
                }
            } else {
                for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
                    if (key == kHudElementSlots[i].iniKey) {
                        ParseHudElementEntry(i, val, parsed.hudLayout);
                        break;
                    }
                }
            }
        } else if (section == "CollisionFix") {
            ApplyCollisionFixKey(key, val, parsed.collisionFix);
        }
    }

    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        g_lastCollisionIniWriteTime = fad.ftLastWriteTime;
        g_hasCollisionIniWriteTime = true;
    }

    parsed.pollIntervalMs = std::clamp(parsed.pollIntervalMs, 1, 100);
    g_settings = parsed;
    LogInfo(
        "Loaded settings: enabled=%d skipIntro=%d pauseWhileUnfocused=%d autosaveSettings=%d fixSponsorProgress=%d keepSponsorProgressOnSwitch=%d | Bumper=%.0f Bonnet=%.0f Dash=%.0f Pillar=%.0f Cockpit=%.0f NearChase=%.0f FarChase=%.0f | HUD(2DH=%.0f 2DV=%.0f 3D=%.0f Zoom=%.0f Roll=%d Curve=%s@%.0f%%) | HUDLayout(en=%d scale=%.0f%% safe=%.0f%%x%.0f%% mapRad=%.0f%% mapIcon=%.0f%% auto=%d mapType=%s mapRot=%d mapBg=%.0f%% overlap=%d preview=%s) | CollisionFix(preset=%s logContacts=%d forceSym=%d bypassNorm=%d)",
        g_settings.enabled ? 1 : 0,
        g_settings.skipIntro ? 1 : 0,
        g_settings.pauseWhileUnfocused ? 1 : 0,
        g_settings.autosaveSettings ? 1 : 0,
        g_settings.fixSponsorProgress ? 1 : 0,
        g_settings.keepSponsorProgressOnSwitch ? 1 : 0,
        g_settings.cameraFovDeg[CAM_BUMPER],
        g_settings.cameraFovDeg[CAM_BONNET],
        g_settings.cameraFovDeg[CAM_DASH],
        g_settings.cameraFovDeg[CAM_PILLAR],
        g_settings.cameraFovDeg[CAM_COCKPIT],
        g_settings.cameraFovDeg[CAM_CHASE_NEAR],
        g_settings.cameraFovDeg[CAM_CHASE_FAR],
        g_settings.hudMotion[HUD_MOTION_2D_HORIZONTAL],
        g_settings.hudMotion[HUD_MOTION_2D_VERTICAL],
        g_settings.hudMotion[HUD_MOTION_3D],
        g_settings.hudMotion[HUD_MOTION_SPEED_ZOOM],
        g_settings.hudMotionRoll ? 1 : 0,
        kHudCurveModeIniNames[static_cast<size_t>(g_settings.hudCurveMode) % HUD_CURVE_COUNT],
        g_settings.hudCurveStrengthPct,
        g_settings.hudLayout.enabled ? 1 : 0,
        g_settings.hudLayout.globalScalePct,
        g_settings.hudLayout.safeZoneWidthPct,
        g_settings.hudLayout.safeZoneHeightPct,
        g_settings.hudLayout.minimapRadiusPct,
        g_settings.hudLayout.minimapIconSizePct,
        g_settings.hudLayout.minimapIconAutoScale ? 1 : 0,
        kHudMinimapTypeIniNames[static_cast<size_t>(g_settings.hudLayout.minimapType) % HUD_MINIMAP_TYPE_COUNT],
        g_settings.hudLayout.minimapAutoRotate ? 1 : 0,
        g_settings.hudLayout.minimapBgOpacityPct,
        g_settings.hudLayout.preventOverlap ? 1 : 0,
        kHudPreviewModeIniNames[static_cast<size_t>(g_settings.hudLayout.previewMode) % HUD_PREVIEW_COUNT],
        kCollisionFixPresetIniNames[static_cast<size_t>(g_settings.collisionFix.preset) % COLLISION_FIX_PRESET_COUNT],
        g_settings.collisionFix.logContacts ? 1 : 0,
        g_settings.collisionFix.forceSymmetricScales ? 1 : 0,
        g_settings.collisionFix.bypassNormalRewrite ? 1 : 0
    );
    return true;
}

bool ReloadCollisionFixSettingsFromIni() {
    const std::wstring path = GetIniFilePath();
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        return false;
    }
    if (g_hasCollisionIniWriteTime &&
        CompareFileTime(&fad.ftLastWriteTime, &g_lastCollisionIniWriteTime) == 0) {
        return false;
    }

    std::ifstream in(path);
    if (!in.is_open()) {
        return false;
    }

    CollisionFixSettings parsed;
    std::string section;
    std::string line;
    while (std::getline(in, line)) {
        std::string trimmed = Trim(line);
        if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#') {
            continue;
        }
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            section = Trim(trimmed.substr(1, trimmed.size() - 2));
            continue;
        }
        if (section != "CollisionFix") {
            continue;
        }
        size_t eq = trimmed.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        std::string key = Trim(trimmed.substr(0, eq));
        std::string val = Trim(trimmed.substr(eq + 1));
        ApplyCollisionFixKey(key, val, parsed);
    }

    g_settings.collisionFix = parsed;
    g_lastCollisionIniWriteTime = fad.ftLastWriteTime;
    g_hasCollisionIniWriteTime = true;
    return true;
}

bool SaveCameraFovToIni(int slot, float deg) {
    if (slot < 0 || slot >= CAM_COUNT) return false;
    wchar_t wKey[32]{};
    MultiByteToWideChar(CP_UTF8, 0, kCameraSlots[slot].iniKey, -1, wKey, 32);
    wchar_t wVal[32]{};
    if (deg <= 0.0f) {
        std::swprintf(wVal, 32, L"0");
    } else {
        std::swprintf(wVal, 32, L"%.0f", deg);
    }
    const std::wstring path = GetIniFilePath();
    return WritePrivateProfileStringW(L"CameraFOV", wKey, wVal, path.c_str()) != 0;
}

bool SaveAllCameraFovsToIni() {
    bool ok = true;
    const auto& cfg = GetSettings();
    for (int i = 0; i < CAM_COUNT; ++i) {
        if (!SaveCameraFovToIni(i, cfg.cameraFovDeg[i])) {
            ok = false;
        }
    }
    return ok;
}

bool SaveAllHudMotionToIni() {
    bool ok = true;
    const auto& cfg = GetSettings();
    for (int i = 0; i < HUD_MOTION_COUNT; ++i) {
        if (!SaveHudMotionToIni(i, cfg.hudMotion[i])) {
            ok = false;
        }
    }
    const std::wstring path = GetIniFilePath();
    if (!WritePrivateProfileStringW(L"HUD", L"Rotation", cfg.hudMotionRoll ? L"true" : L"false", path.c_str())) {
        ok = false;
    }
    return ok;
}

bool SaveHudCurveToIni() {
    bool ok = true;
    const auto& cfg = GetSettings();
    const std::wstring path = GetIniFilePath();
    wchar_t wMode[32]{};
    const char* modeName = kHudCurveModeIniNames[static_cast<size_t>(cfg.hudCurveMode) % HUD_CURVE_COUNT];
    MultiByteToWideChar(CP_UTF8, 0, modeName, -1, wMode, 32);
    if (!WritePrivateProfileStringW(L"HUD", L"HudCurve", wMode, path.c_str())) {
        ok = false;
    }
    wchar_t wStrength[32]{};
    std::swprintf(wStrength, 32, L"%.0f", SanitizeHudCurveStrengthPct(cfg.hudCurveStrengthPct));
    if (!WritePrivateProfileStringW(L"HUD", L"HudCurveStrength", wStrength, path.c_str())) {
        ok = false;
    }
    return ok;
}

bool SaveHudLayoutToIni() {
    bool ok = true;
    const auto& hl = GetSettings().hudLayout;
    const std::wstring path = GetIniFilePath();

    const auto writeBool = [&](const wchar_t* key, bool v) {
        if (!WritePrivateProfileStringW(L"HUDLayout", key, v ? L"true" : L"false", path.c_str())) ok = false;
    };
    const auto writeRoundedPct = [&](const wchar_t* key, float v) {
        wchar_t buf[32]{};
        std::swprintf(buf, 32, L"%.0f", v);
        if (!WritePrivateProfileStringW(L"HUDLayout", key, buf, path.c_str())) ok = false;
    };
    const auto writeAscii = [&](const wchar_t* key, const char* ascii) {
        wchar_t buf[32]{};
        MultiByteToWideChar(CP_UTF8, 0, ascii, -1, buf, 32);
        if (!WritePrivateProfileStringW(L"HUDLayout", key, buf, path.c_str())) ok = false;
    };

    writeBool(L"Enabled", hl.enabled);
    writeRoundedPct(L"GlobalScale", SanitizeHudScalePct(hl.globalScalePct));
    writeRoundedPct(L"SafeZoneWidth", SanitizeHudSafeZonePct(hl.safeZoneWidthPct, kHudSafeZoneWidthMinPct));
    writeRoundedPct(L"SafeZoneHeight", SanitizeHudSafeZonePct(hl.safeZoneHeightPct, kHudSafeZoneHeightMinPct));
    writeRoundedPct(L"MinimapRadius", SanitizeHudMinimapRadiusPct(hl.minimapRadiusPct));
    writeRoundedPct(L"MinimapIconSize", SanitizeHudMinimapIconSizePct(hl.minimapIconSizePct));
    writeBool(L"MinimapIconAutoScale", hl.minimapIconAutoScale);
    writeAscii(L"MinimapType", kHudMinimapTypeIniNames[static_cast<size_t>(hl.minimapType) % HUD_MINIMAP_TYPE_COUNT]);
    writeBool(L"MinimapAutoRotate", hl.minimapAutoRotate);
    writeRoundedPct(L"MinimapBgOpacity", SanitizeHudMinimapBgOpacityPct(hl.minimapBgOpacityPct));
    writeBool(L"PreventOverlap", hl.preventOverlap);
    writeAscii(L"PreviewMode", kHudPreviewModeIniNames[static_cast<size_t>(hl.previewMode) % HUD_PREVIEW_COUNT]);
    writeAscii(L"TeammateInfoMode", kHudTeammateInfoModeIniNames[static_cast<size_t>(hl.teammateInfoMode) % HUD_TEAMMATE_MODE_COUNT]);
    writeAscii(L"DriverIcon", kHudDriverIconModeIniNames[static_cast<size_t>(hl.driverIconMode) % HUD_DRIVER_ICON_COUNT]);

    for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
        wchar_t wKey[48]{};
        MultiByteToWideChar(CP_UTF8, 0, kHudElementSlots[i].iniKey, -1, wKey, 48);

        wchar_t wVal[96]{};
        const auto& el = hl.elements[i];
        if (i == HUD_ELEM_PROXIMITY) {
            const float proxScale = SanitizeHudScalePct(el.scalePct);
            if (!el.customized || std::fabs(proxScale - kHudScaleDefaultPct) < 0.5f) {
                std::swprintf(wVal, 96, L"Default");
            } else {
                std::swprintf(wVal, 96, L"%.0f", proxScale);
            }
        } else if (!el.customized) {
            std::swprintf(wVal, 96, L"Default");
        } else {
            wchar_t wAnchor[32]{};
            const char* anchorName = kHudAnchorIniNames[static_cast<size_t>(el.anchor) % HUD_ANCHOR_COUNT];
            MultiByteToWideChar(CP_UTF8, 0, anchorName, -1, wAnchor, 32);
            const HudSlotAlignKind kind = GetHudSlotAlignKind(i);
            if (kind == HUD_ALIGN_KIND_MIRROR && el.mirror != HUD_MIRROR_AUTO) {
                wchar_t wMir[16]{};
                const char* mirName = kHudMirrorModeIniNames[static_cast<size_t>(el.mirror) % HUD_MIRROR_COUNT];
                MultiByteToWideChar(CP_UTF8, 0, mirName, -1, wMir, 16);
                std::swprintf(wVal, 96, L"%s, %.1f, %.1f, %.0f, %s",
                              wAnchor, el.x, el.y, SanitizeHudScalePct(el.scalePct), wMir);
            } else if ((kind == HUD_ALIGN_KIND_ALIGN || kind == HUD_ALIGN_KIND_TIMING) && el.align != HUD_ALIGN_AUTO) {
                wchar_t wAlign[24]{};
                const char* alignName = kHudContentAlignIniNames[static_cast<size_t>(el.align) % HUD_ALIGN_COUNT];
                MultiByteToWideChar(CP_UTF8, 0, alignName, -1, wAlign, 24);
                std::swprintf(wVal, 96, L"%s, %.1f, %.1f, %.0f, %s",
                              wAnchor, el.x, el.y, SanitizeHudScalePct(el.scalePct), wAlign);
            } else {
                std::swprintf(wVal, 96, L"%s, %.1f, %.1f, %.0f",
                              wAnchor, el.x, el.y, SanitizeHudScalePct(el.scalePct));
            }
        }
        if (!WritePrivateProfileStringW(L"HUDLayout", wKey, wVal, path.c_str())) {
            ok = false;
        }
    }
    return ok;
}

bool SaveSkipIntroToIni(bool skipIntro) {
    const std::wstring path = GetIniFilePath();
    return WritePrivateProfileStringW(L"General", L"SkipIntro", skipIntro ? L"true" : L"false", path.c_str()) != 0;
}

bool SavePauseWhileUnfocusedToIni(bool pauseWhileUnfocused) {
    const std::wstring path = GetIniFilePath();
    return WritePrivateProfileStringW(L"General", L"PauseWhileUnfocused", pauseWhileUnfocused ? L"true" : L"false", path.c_str()) != 0;
}

bool SaveAutosaveSettingsToIni(bool autosaveSettings) {
    const std::wstring path = GetIniFilePath();
    return WritePrivateProfileStringW(L"General", L"AutosaveSettings", autosaveSettings ? L"true" : L"false", path.c_str()) != 0;
}

bool SaveCollisionFixPresetToIni(CollisionFixPreset preset) {
    const std::wstring path = GetIniFilePath();
    const char* presetName =
        kCollisionFixPresetIniNames[static_cast<size_t>(preset) % COLLISION_FIX_PRESET_COUNT];
    wchar_t wVal[32]{};
    MultiByteToWideChar(CP_UTF8, 0, presetName, -1, wVal, 32);
    if (WritePrivateProfileStringW(L"CollisionFix", L"Preset", wVal, path.c_str()) == 0) {
        return false;
    }
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        g_lastCollisionIniWriteTime = fad.ftLastWriteTime;
        g_hasCollisionIniWriteTime = true;
    }
    return true;
}

} // namespace glmod
