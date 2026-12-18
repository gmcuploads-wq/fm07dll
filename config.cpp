#include "pch.h"
#include "config.h"
#include <cstdio>
#include <cstring>

Config g_Config;

static void WriteDefaultIniIfMissing(const char* iniPath) {
    DWORD attr = GetFileAttributesA(iniPath);
    if (attr != INVALID_FILE_ATTRIBUTES) {
        return; // File already exists
    }

    FILE* f = nullptr;
    if (fopen_s(&f, iniPath, "w") != 0 || !f) {
        return;
    }

    fprintf(f,
        "[BugFixes]\n"
        "; Fixes GetInjuryProneness (0x004D4848) reading wrong struct offset (0x54 instead of 0x45)\n"
        "FixInjuryProneBug=1\n"
        "; Fixes newly generated non-player staff having zeroed-out tactical/coaching attributes (0x0048A776)\n"
        "FixRegenStaffAttributes=1\n\n"
        "[Atmosphere]\n"
        "; Smooths attendance cliffs using team reputation, form streak, league position, rivalry & weather\n"
        "DynamicAttendance=1\n\n"
        "[TransferAI]\n"
        "; Prevents AI clubs from stockpiling excessive high-CA players in the same position\n"
        "MaxSamePosHighCA=3\n"
        "; Encourages AI clubs to recruit high-potential young players\n"
        "YouthSigningBoost=1\n"
        "; Relaxes AI transfer listing thresholds so surplus players don't rot in reserves\n"
        "AIQuickTransferList=1\n\n"
        "[ContractAI]\n"
        "; Allows AI clubs to renew key players earlier (days remaining before expiry)\n"
        "EarlyRenewalWindowDays=540\n"
        "; Replaces flat lowball AI wage counters with CA/reputation-proportional offers\n"
        "RealisticWageOffers=1\n"
        "; Scales down contract length offered to 33+ veterans\n"
        "VeteranContractScaling=1\n\n"
        "[MatchAI]\n"
        "; Triggers earlier AI substitutions when player condition drops below threshold\n"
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

void LoadConfig(HMODULE hModule) {
    char iniPath[MAX_PATH] = { 0 };
    GetModuleFileNameA(hModule, iniPath, MAX_PATH);

    // Strip filename to get the directory containing the DLL/ASI
    char* lastSlash = strrchr(iniPath, '\\');
    if (lastSlash) {
        *(lastSlash + 1) = '\0';
        strcat_s(iniPath, "fm07_fixes.ini");
    } else {
        strcpy_s(iniPath, "fm07_fixes.ini");
    }

    WriteDefaultIniIfMissing(iniPath);

    // [BugFixes]
    g_Config.FixInjuryProneBug       = GetPrivateProfileIntA("BugFixes", "FixInjuryProneBug",       1, iniPath) != 0;
    g_Config.FixRegenStaffAttributes = GetPrivateProfileIntA("BugFixes", "FixRegenStaffAttributes", 1, iniPath) != 0;

    // [Atmosphere]
    g_Config.DynamicAttendance       = GetPrivateProfileIntA("Atmosphere", "DynamicAttendance",     1, iniPath) != 0;

    // [TransferAI]
    g_Config.MaxSamePosHighCA        = GetPrivateProfileIntA("TransferAI", "MaxSamePosHighCA",      3, iniPath);
    g_Config.YouthSigningBoost       = GetPrivateProfileIntA("TransferAI", "YouthSigningBoost",     1, iniPath) != 0;
    g_Config.AIQuickTransferList     = GetPrivateProfileIntA("TransferAI", "AIQuickTransferList",   1, iniPath) != 0;

    // [ContractAI]
    g_Config.EarlyRenewalWindowDays  = GetPrivateProfileIntA("ContractAI", "EarlyRenewalWindowDays", 540, iniPath);
    g_Config.RealisticWageOffers     = GetPrivateProfileIntA("ContractAI", "RealisticWageOffers",    1, iniPath) != 0;
    g_Config.VeteranContractScaling  = GetPrivateProfileIntA("ContractAI", "VeteranContractScaling", 1, iniPath) != 0;

    // [MatchAI]
    g_Config.SmartSubstitutions      = GetPrivateProfileIntA("MatchAI", "SmartSubstitutions",       1, iniPath) != 0;
    g_Config.AdaptiveAIMentality     = GetPrivateProfileIntA("MatchAI", "AdaptiveAIMentality",      1, iniPath) != 0;
    g_Config.BetterCrossTargeting    = GetPrivateProfileIntA("MatchAI", "BetterCrossTargeting",     1, iniPath) != 0;
    g_Config.SquarePassPriority      = GetPrivateProfileIntA("MatchAI", "SquarePassPriority",       1, iniPath) != 0;
}
