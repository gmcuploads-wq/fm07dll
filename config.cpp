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
        "[System]\n"
        "; Uses Zstandard compression for new .fm saves while remaining 100%% compatible with older zlib saves (1 = on, 0 = off)\n"
        "UseZstdCompression=1\n"
        "; Zstandard compression level (1..22, default = 3)\n"
        "CompressionLevel=3\n"
        "\n"
        "[Economy]\n"
        "; Dynamically adjusts league reputation, nation reputation, and youth rating every June 25\n"
        "DynamicLeagueRep=1\n"
        "; Scales TV and competition prize payouts proportionally to updated division reputation\n"
        "DynamicTVMoney=1\n"
        "\n"
        "[Helpers]\n"
        "; Marks positive journalist responses with [+] and locks unanswered media questions as Must Respond\n"
        "MediaHelper=1\n"
        "; Automatically switches human matches to Split View and presses Play once per match day\n"
        "AutoSplitViewPlay=1\n"
        "; Prevents unrealistic mid-table board expectations for newly promoted clubs\n"
        "PromotedBoardFix=1\n"
        "; Replaces player Height with Current Ability (CA) and strips 'cm' / 'kg' units in profiles\n"
        "ShowCAAndPAInProfile=1\n"
        "\n"
        "[Training]\n"
        "; Disables negative training effects and morale/progression penalties\n"
        "DisableNegativeTrainingEffects=1\n"
        "; Multiplies positive position-training familiarity rolls per training tick\n"
        "FastPositionTraining=1\n"
        "; Number of familiarity gain rolls per training tick (1..20, default = 3)\n"
        "PositionTrainingMultiplier=3\n"
        "; Prevents retrained positions from decaying when position training stops\n"
        "DisablePositionDecay=1\n"
        "\n"
        "[MatchAI]\n"
        "; Allows AI managers to react earlier when outfield players become heavily fatigued\n"
        "SmartSubstitutions=1\n"
        "; Freezes AI tactical sliders to their pre-kickoff values to prevent mid-match rubberbanding\n"
        "FreezeAITactics=1\n"
        "; Redirects open-play crosses toward stronger aerial threats in the box\n"
        "BetterCrossTargeting=1\n"
        "; Encourages players at tight byline angles to square/cut back for open teammates instead of shooting\n"
        "SquarePassPriority=1\n"
        "; Discourages low-Long-Shots players from blasting speculative shots outside the box when a progressive pass is open\n"
        "LongShotDiscipline=1\n"
        "; Rewards high-Creativity/Passing playmakers for attempting open-play through-balls\n"
        "ThroughBallVision=1\n"
        "; Suppresses false offside flags on non-interfering attackers more than ~9.5m away from the ball or pass target\n"
        "FixPassiveOffside=1\n"
        "\n"
        "[Newgens]\n"
        "; Rebalances newgen position generation so long-term saves produce natural fullbacks and wingbacks (DL/DR/WBL/WBR)\n"
        "NewgenPositionBalance=1\n"
        "; Rewards clubs with upgraded Youth Facilities and Youth Academies (>= 75 rating) with higher youth intake PA ceilings\n"
        "YouthAcademyScaling=1\n"
        "\n"
        "[Contracts]\n"
        "; Forces fixed-term staff and manager contracts to expire on their end date instead of rolling over indefinitely\n"
        "ForceContractExpiryRelease=1\n"
        "; Applies hard contract expiry to the human manager as well (1 = yes, 0 = AI only)\n"
        "ApplyToHuman=1\n"
        "\n"
        "[BugFixes]\n"
        "; Prevents newly generated regen staff from spawning with 0 in coaching and judging attributes\n"
        "RegenStaffAttributes=1\n"
        "; Evaluates AI and human managers by identical reputation and trophy rules instead of static AI CA floors\n"
        "UnifiedManagerHiring=1\n"
         "\n"
        "[Competitions]\n"
        "; Unlocks Swiss First League (Groups 1-3) as playable Tier 3 in Switzerland (1 = on, 0 = off)\n"
        "EnableSwissFirstLeague=1\n"
        "; Unlocks German Oberliga (9 regional divisions) as playable Tier 4 in Germany (1 = on, 0 = off)\n"
        "EnableGermanOberliga=1\n"
        "\n"
        "[Diagnostics]\n"
        "; Logs per-match AI trigger counts and newgen/regen telemetry to fm07_match_ai.log (1 = on, 0 = off)\n"
        "DebugLogging=0\n"
    );

    fclose(f);
}

void LoadFM07Config() {
    std::string iniPath = GetConfigIniPath();
    WriteDefaultIniIfMissing(iniPath);

    const char* p = iniPath.c_str();
    g_Config.UseZstdCompression             = GetPrivateProfileIntA("System",      "UseZstdCompression",             1, p) != 0;
    int compLvl = static_cast<int>(GetPrivateProfileIntA("System", "CompressionLevel", -1, p));
    if (compLvl < 0) {
        compLvl = static_cast<int>(GetPrivateProfileIntA("Compression", "CompressionLevel", 3, p));
    }
    g_Config.ZstdCompressionLevel           = (compLvl >= 1 && compLvl <= 22) ? compLvl : 3;

    g_Config.DynamicLeagueRep               = GetPrivateProfileIntA("Economy",     "DynamicLeagueRep",               1, p) != 0;
    g_Config.DynamicTVMoney                 = GetPrivateProfileIntA("Economy",     "DynamicTVMoney",                 1, p) != 0;

    g_Config.MediaHelper                    = GetPrivateProfileIntA("Helpers",     "MediaHelper",                    1, p) != 0;
    g_Config.AutoSplitViewPlay              = GetPrivateProfileIntA("Helpers",     "AutoSplitViewPlay",              1, p) != 0;
    g_Config.PromotedBoardFix               = GetPrivateProfileIntA("Helpers",     "PromotedBoardFix",               1, p) != 0;
    g_Config.ShowCAAndPAInProfile           = GetPrivateProfileIntA("Helpers",     "ShowCAAndPAInProfile",           1, p) != 0;

    g_Config.DisableNegativeTrainingEffects = GetPrivateProfileIntA("Training",    "DisableNegativeTrainingEffects", 1, p) != 0;
    g_Config.FastPositionTraining           = GetPrivateProfileIntA("Training",    "FastPositionTraining",           1, p) != 0;
    int posMult = static_cast<int>(GetPrivateProfileIntA("Training", "PositionTrainingMultiplier", 3, p));
    g_Config.PositionTrainingMultiplier     = (posMult >= 1 && posMult <= 20) ? posMult : 3;
    g_Config.DisablePositionDecay           = GetPrivateProfileIntA("Training",    "DisablePositionDecay",           1, p) != 0;

    g_Config.SmartSubstitutions             = GetPrivateProfileIntA("MatchAI",     "SmartSubstitutions",             1, p) != 0;
    g_Config.FreezeAITactics                = GetPrivateProfileIntA("MatchAI",     "FreezeAITactics",                1, p) != 0;
    g_Config.BetterCrossTargeting           = GetPrivateProfileIntA("MatchAI",     "BetterCrossTargeting",           1, p) != 0;
    g_Config.SquarePassPriority             = GetPrivateProfileIntA("MatchAI",     "SquarePassPriority",             1, p) != 0;
    g_Config.LongShotDiscipline             = GetPrivateProfileIntA("MatchAI",     "LongShotDiscipline",             1, p) != 0;
    g_Config.ThroughBallVision              = GetPrivateProfileIntA("MatchAI",     "ThroughBallVision",              1, p) != 0;
    g_Config.FixPassiveOffside              = GetPrivateProfileIntA("MatchAI",     "FixPassiveOffside",              1, p) != 0;

    g_Config.NewgenPositionBalance          = GetPrivateProfileIntA("Newgens",     "NewgenPositionBalance",          1, p) != 0;
    g_Config.YouthAcademyScaling            = GetPrivateProfileIntA("Newgens",     "YouthAcademyScaling",            1, p) != 0;

    g_Config.RegenStaffAttributes           = GetPrivateProfileIntA("BugFixes",    "RegenStaffAttributes",           1, p) != 0;
    g_Config.UnifiedManagerHiring           = GetPrivateProfileIntA("BugFixes",    "UnifiedManagerHiring",           1, p) != 0;

    g_Config.EnableSwissFirstLeague         = GetPrivateProfileIntA("Leagues",     "EnableSwissFirstLeague",         1, p) != 0;
    g_Config.EnableGermanOberliga           = GetPrivateProfileIntA("Leagues",     "EnableGermanOberliga",           1, p) != 0;
    
    g_Config.ForceContractExpiryRelease     = GetPrivateProfileIntA("Contracts",   "ForceContractExpiryRelease",     1, p) != 0;
    g_Config.ApplyContractExpiryToHuman     = GetPrivateProfileIntA("Contracts",   "ApplyToHuman",                   1, p) != 0;

    g_Config.DebugLogging                   = GetPrivateProfileIntA("Diagnostics", "DebugLogging",                   0, p) != 0;
}
