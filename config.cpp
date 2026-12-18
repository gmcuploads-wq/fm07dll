#include "config.h"
#include <cstdio>
#include <string>

FM07Config g_Config;

static std::string GetConfigIniPath() {
    char exePath[MAX_PATH] = { 0 };
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::string dir(exePath);
    size_t pos = dir.find_last_of("\\/");
    if (pos != std::string::npos) {
        dir = dir.substr(0, pos + 1);
    }
    return dir + "fm07_fixes.ini";
}

static void WriteDefaultIniIfMissing(const std::string& iniPath) {
    if (GetFileAttributesA(iniPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        return;
    }

    FILE* f = nullptr;
    if (fopen_s(&f, iniPath.c_str(), "w") != 0 || !f) {
        return;
    }

    fprintf(f,
        "[MatchAI]\n"
        "; Triggers earlier AI substitutions when player condition drops below threshold (1 = on, 0 = off)\n"
        "SmartSubstitutions=1\n"
        "; Adjusts late-game AI mentality when chasing a 1-goal deficit or protecting a late lead\n"
        "AdaptiveAIMentality=1\n"
        "; Improves cross zone targeting toward unmarked aerial threats\n"
        "BetterCrossTargeting=1\n"
        "; Encourages players at tight byline angles to square/cut back for open teammates instead of shooting\n"
        "SquarePassPriority=1\n"
    );

    fclose(f);
}

void LoadFM07Config() {
    std::string iniPath = GetConfigIniPath();
    WriteDefaultIniIfMissing(iniPath);

    const char* p = iniPath.c_str();
    g_Config.SmartSubstitutions   = GetPrivateProfileIntA("MatchAI", "SmartSubstitutions",   1, p) != 0;
    g_Config.AdaptiveAIMentality  = GetPrivateProfileIntA("MatchAI", "AdaptiveAIMentality",  1, p) != 0;
    g_Config.BetterCrossTargeting = GetPrivateProfileIntA("MatchAI", "BetterCrossTargeting", 1, p) != 0;
    g_Config.SquarePassPriority   = GetPrivateProfileIntA("MatchAI", "SquarePassPriority",   1, p) != 0;
}

