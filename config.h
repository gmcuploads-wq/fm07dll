#pragma once
#include <windows.h>

struct FM07Config {
    // [System]
    bool UseZstdCompression    = true;

    // [Economy]
    bool DynamicLeagueRep      = true;
    bool DynamicTVMoney        = true;

    // [Helpers]
    bool MediaHelper          = true;
    bool AutoSplitViewPlay    = true;
    bool PromotedBoardFix     = true;
    bool ShowCAAndPAInProfile = true;
    bool DisableNegativeTrainingEffects = true;

    // [MatchAI]
    bool SmartSubstitutions    = true;
    bool AdaptiveAIMentality   = true;
    bool BetterCrossTargeting  = true;
    bool SquarePassPriority    = true;
    bool LongShotDiscipline    = true;
    bool ThroughBallVision     = true;

    // [Newgens]
    bool NewgenPositionBalance = true;
    bool YouthAcademyScaling   = true;

    // [BugFixes]
    bool RegenStaffAttributes  = true;
    bool FixPassiveOffside = true;

    // [Diagnostics]
    bool DebugLogging          = false;

    // [Staff  Contracts]
    bool ForceContractExpiryRelease = true;
    bool ApplyContractExpiryToHuman = true;

};

extern FM07Config g_Config;

void LoadFM07Config();
