#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

struct FM07Config {
    // [System]
    bool UseZstdCompression             = true;
    int  ZstdCompressionLevel           = 3;

    // [Economy]
    bool DynamicLeagueRep               = true;
    bool DynamicTVMoney                 = true;

    // [Helpers]
    bool MediaHelper                    = true;
    bool AutoSplitViewPlay              = true;
    bool PromotedBoardFix               = true;
    bool ShowCAAndPAInProfile           = true;

    // [Training]
    bool DisableNegativeTrainingEffects = true;
    bool FastPositionTraining = true;
    int  PositionTrainingMultiplier = 3;
    bool DisablePositionDecay = true;

    // [MatchAI]
    bool SmartSubstitutions             = true;
    bool FreezeAITactics                = true;
    bool BetterCrossTargeting           = true;
    bool SquarePassPriority             = true;
    bool LongShotDiscipline             = true;
    bool ThroughBallVision              = true;
    bool FixPassiveOffside              = true;

    // [Newgens]
    bool NewgenPositionBalance          = true;
    bool YouthAcademyScaling            = true;

    // [BugFixes]
    bool RegenStaffAttributes           = true;
    bool UnifiedManagerHiring           = true;

    // [Contracts]
    bool ForceContractExpiryRelease     = true;
    bool ApplyContractExpiryToHuman     = true;

    // [Competitions]
    bool EnableSwissFirstLeague         = true;
    bool EnableGermanOberliga           = true;

    // [Diagnostics]
    bool DebugLogging                   = false;
};

extern FM07Config g_Config;

void LoadFM07Config();
