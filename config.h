#pragma once
#include <windows.h>

struct FM07Config {
    // [MatchAI]
    bool SmartSubstitutions   = true;
    bool AdaptiveAIMentality  = true;
    bool BetterCrossTargeting = true;
    bool SquarePassPriority   = true;
    bool LongShotDiscipline   = true;
    bool ThroughBallVision    = true;
};

extern FM07Config g_Config;

void LoadFM07Config();
