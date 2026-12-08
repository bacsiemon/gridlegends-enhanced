#include "config/settings.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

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

uint64_t ParseU64(const std::string& val, uint64_t fallback) {
    char* end = nullptr;
    unsigned long long out = std::strtoull(val.c_str(), &end, 0);
    return (end != val.c_str()) ? static_cast<uint64_t>(out) : fallback;
}

std::vector<int64_t> ParseOffsets(const std::string& csv) {
    std::vector<int64_t> res;
    std::stringstream ss(csv);
    std::string tok;
    while (std::getline(ss, tok, ',')) {
        tok = Trim(tok);
        if (tok.empty()) continue;
        char* end = nullptr;
        long long v = std::strtoll(tok.c_str(), &end, 0);
        if (end != tok.c_str()) {
            res.push_back(static_cast<int64_t>(v));
        }
    }
    return res;
}

std::vector<float> ParseFloatList(const std::string& csv) {
    std::vector<float> res;
    std::stringstream ss(csv);
    std::string tok;
    while (std::getline(ss, tok, ',')) {
        tok = Trim(tok);
        if (tok.empty()) continue;
        char* end = nullptr;
        float v = std::strtof(tok.c_str(), &end);
        if (end != tok.c_str()) {
            res.push_back(v);
        }
    }
    return res;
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
        "; Press F9 in-game to reload this file.\n\n"
        "[General]\n"
        "Enabled = true\n"
        "LogVerbose = true\n"
        "AudioFeedback = true\n\n"
        "[FOV]\n"
        "; Set OverrideEnabled = true once a valid FOV address or pointer is active.\n"
        "OverrideEnabled = false\n"
        "; Vanilla slider 65 corresponds to 0.65, 100 to 1.00, etc.\n"
        "TargetFovScale = 0.75\n"
        "Step = 0.05\n"
        "MinScale = 0.25\n"
        "MaxScale = 1.60\n"
        "PollIntervalMs = 16\n\n"
        "[CameraFOV]\n"
        "; Per-camera FOV overrides (0.0 = vanilla / unchanged).\n"
        "Bumper = 0.0\n"
        "Bonnet = 0.0\n"
        "Cockpit = 0.0\n"
        "Dashboard = 0.0\n"
        "ChaseNear = 0.0\n"
        "ChaseFar = 0.0\n\n"
        "[Pointer]\n"
        "; Populated once runtime pointer chains are mapped for GridLegends.exe.\n"
        "BaseRva = 0x0\n"
        "Offsets = \n"
        "ActiveCamBaseRva = 0x0\n"
        "ActiveCamOffsets = \n\n"
        "[Scanner]\n"
        "; F10 = FOV float scan step (Shift+F10 resets)\n"
        "; F11 = Active Camera ID scan step (Shift+F11 resets)\n"
        "; F12 = Options -> Gameplay UI memory probe\n"
        "Enabled = true\n"
        "Sequence = 0.65, 0.55, 0.75, 0.85\n"
        "Tolerance = 0.0005\n\n"
        "[Hotkeys]\n"
        "; Win32 Virtual-Key codes (hex or decimal). Defaults: F6..F12\n"
        "ToggleMod = 0x75\n"
        "DecreaseFov = 0x76\n"
        "IncreaseFov = 0x77\n"
        "ReloadConfig = 0x78\n"
        "FovScanStep = 0x79\n"
        "CamScanStep = 0x7A\n"
        "UiProbe = 0x7B\n";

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
            else if (key == "LogVerbose") parsed.logVerbose = ParseBool(val, parsed.logVerbose);
            else if (key == "AudioFeedback") parsed.audioFeedback = ParseBool(val, parsed.audioFeedback);
        } else if (section == "FOV") {
            if (key == "OverrideEnabled") parsed.fovOverrideEnabled = ParseBool(val, parsed.fovOverrideEnabled);
            else if (key == "TargetFovScale") parsed.targetFovScale = ParseFloat(val, parsed.targetFovScale);
            else if (key == "Step") parsed.fovStep = ParseFloat(val, parsed.fovStep);
            else if (key == "MinScale") parsed.minFovScale = ParseFloat(val, parsed.minFovScale);
            else if (key == "MaxScale") parsed.maxFovScale = ParseFloat(val, parsed.maxFovScale);
            else if (key == "PollIntervalMs") parsed.pollIntervalMs = ParseInt(val, parsed.pollIntervalMs);
        } else if (section == "CameraFOV") {
            if (key == "Bumper") parsed.fovBumper = ParseFloat(val, parsed.fovBumper);
            else if (key == "Bonnet") parsed.fovBonnet = ParseFloat(val, parsed.fovBonnet);
            else if (key == "Cockpit") parsed.fovCockpit = ParseFloat(val, parsed.fovCockpit);
            else if (key == "Dashboard") parsed.fovDashboard = ParseFloat(val, parsed.fovDashboard);
            else if (key == "ChaseNear") parsed.fovChaseNear = ParseFloat(val, parsed.fovChaseNear);
            else if (key == "ChaseFar") parsed.fovChaseFar = ParseFloat(val, parsed.fovChaseFar);
        } else if (section == "Pointer") {
            if (key == "BaseRva") parsed.pointerBaseRva = ParseU64(val, parsed.pointerBaseRva);
            else if (key == "Offsets") parsed.pointerOffsets = ParseOffsets(val);
            else if (key == "ActiveCamBaseRva") parsed.activeCamBaseRva = ParseU64(val, parsed.activeCamBaseRva);
            else if (key == "ActiveCamOffsets") parsed.activeCamOffsets = ParseOffsets(val);
        } else if (section == "Scanner") {
            if (key == "Enabled") parsed.scannerEnabled = ParseBool(val, parsed.scannerEnabled);
            else if (key == "Sequence") {
                auto seq = ParseFloatList(val);
                if (!seq.empty()) parsed.scannerSequence = std::move(seq);
            } else if (key == "Tolerance") parsed.scannerTolerance = ParseFloat(val, parsed.scannerTolerance);
        } else if (section == "Hotkeys") {
            if (key == "ToggleMod") parsed.keyToggleMod = ParseInt(val, parsed.keyToggleMod);
            else if (key == "DecreaseFov") parsed.keyDecreaseFov = ParseInt(val, parsed.keyDecreaseFov);
            else if (key == "IncreaseFov") parsed.keyIncreaseFov = ParseInt(val, parsed.keyIncreaseFov);
            else if (key == "ReloadConfig") parsed.keyReloadConfig = ParseInt(val, parsed.keyReloadConfig);
            else if (key == "FovScanStep" || key == "ScanStep") parsed.keyFovScanStep = ParseInt(val, parsed.keyFovScanStep);
            else if (key == "CamScanStep") parsed.keyCamScanStep = ParseInt(val, parsed.keyCamScanStep);
            else if (key == "UiProbe") parsed.keyUiProbe = ParseInt(val, parsed.keyUiProbe);
        }
    }

    parsed.pollIntervalMs = std::clamp(parsed.pollIntervalMs, 1, 250);
    parsed.minFovScale = std::clamp(parsed.minFovScale, 0.05f, 2.0f);
    parsed.maxFovScale = std::clamp(parsed.maxFovScale, parsed.minFovScale, 3.0f);
    parsed.targetFovScale = std::clamp(parsed.targetFovScale, parsed.minFovScale, parsed.maxFovScale);

    g_settings = std::move(parsed);
    LogInfo(
        "Loaded settings: enabled=%d override=%d targetFov=%.3f step=%.3f range=[%.2f..%.2f] baseRva=0x%llX camRva=0x%llX scanner=%d",
        g_settings.enabled ? 1 : 0,
        g_settings.fovOverrideEnabled ? 1 : 0,
        g_settings.targetFovScale,
        g_settings.fovStep,
        g_settings.minFovScale,
        g_settings.maxFovScale,
        static_cast<unsigned long long>(g_settings.pointerBaseRva),
        static_cast<unsigned long long>(g_settings.activeCamBaseRva),
        g_settings.scannerEnabled ? 1 : 0
    );
    return true;
}

bool SaveFovScaleToIni(float scale) {
    wchar_t buf[32]{};
    std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%.3f", scale);
    const std::wstring path = GetIniFilePath();
    return WritePrivateProfileStringW(L"FOV", L"TargetFovScale", buf, path.c_str()) != 0;
}

} // namespace glmod
