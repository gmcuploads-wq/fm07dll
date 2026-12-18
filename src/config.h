#pragma once
#include <windows.h>

struct Config {
    // [BugFixes]
    bool FixInjuryProneBug       = true;
    bool FixRegenStaffAttributes = true;

    // [Atmosphere]
    bool DynamicAttendance       = true;

    // [TransferAI]
    int  MaxSamePosHighCA        = 3;
    bool YouthSigningBoost       = true;
    bool AIQuickTransferList     = true;

    // [ContractAI]
    int  EarlyRenewalWindowDays  = 540;
    bool RealisticWageOffers     = true;
    bool VeteranContractScaling  = true;

    // [MatchAI]
    bool SmartSubstitutions      = true;
    bool AdaptiveAIMentality     = true;
    bool BetterCrossTargeting    = true;
    bool SquarePassPriority      = true;
};

extern Config g_Config;

void LoadConfig(HMODULE hModule);
