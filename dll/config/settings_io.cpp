#include "config/settings.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cctype>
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

bool ParseBool(const std::string& val, bool fallback) {
    std::string lower = val;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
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

std::wstring GetIniFilePath() {
    return GetGameDirectory() + L"\\gridlegends_enhanced.ini";
}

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
        "; Adjust settings in-game under Options -> Gameplay -> Field of View\n"
        "; and Options -> Video -> Basic.\n\n"
        "[General]\n"
        "Enabled = true\n"
        "SkipIntro = false\n"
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
        "Rotation = true\n";

    std::fputs(kDefaultIni, f);
    std::fclose(f);
    return true;
}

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
            } else {
                for (int i = 0; i < HUD_MOTION_COUNT; ++i) {
                    if (key == kHudMotionSlots[i].iniKey) {
                        parsed.hudMotion[i] = SanitizeHudMotion(ParseFloat(val, kHudMotionSlots[i].defaultVal));
                    }
                }
            }
        }
    }

    parsed.pollIntervalMs = std::clamp(parsed.pollIntervalMs, 1, 100);
    g_settings = parsed;
    LogInfo(
        "Loaded settings: enabled=%d skipIntro=%d fixSponsorProgress=%d keepSponsorProgressOnSwitch=%d | Bumper=%.0f Bonnet=%.0f Dash=%.0f Pillar=%.0f Cockpit=%.0f NearChase=%.0f FarChase=%.0f | HUD(2DH=%.0f 2DV=%.0f 3D=%.0f Zoom=%.0f Roll=%d)",
        g_settings.enabled ? 1 : 0,
        g_settings.skipIntro ? 1 : 0,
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
        g_settings.hudMotionRoll ? 1 : 0
    );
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

bool SaveHudMotionToIni(int slot, float val) {
    if (slot < 0 || slot >= HUD_MOTION_COUNT) return false;
    wchar_t wKey[48]{};
    MultiByteToWideChar(CP_UTF8, 0, kHudMotionSlots[slot].iniKey, -1, wKey, 48);
    wchar_t wVal[32]{};
    std::swprintf(wVal, 32, L"%.0f", SanitizeHudMotion(val));
    const std::wstring path = GetIniFilePath();
    return WritePrivateProfileStringW(L"HUD", wKey, wVal, path.c_str()) != 0;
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

bool SaveSkipIntroToIni(bool skipIntro) {
    const std::wstring path = GetIniFilePath();
    return WritePrivateProfileStringW(L"General", L"SkipIntro", skipIntro ? L"true" : L"false", path.c_str()) != 0;
}

} // namespace glmod
