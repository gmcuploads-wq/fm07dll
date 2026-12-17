#include "match_helper.h"
#include <Windows.h>
#include <cstdint>
#include "MinHook.h"

namespace
{
    constexpr uint32_t PREF_MATCH_LAYOUT_MODE = 0x6D706C6D; // 'mplm'
    constexpr int      MATCH_VIEW_SPLIT       = 2;          // 0 = Overview, 2 = Split View

    // FM 2007 native SI_Variant helpers & preference getter
    typedef void* (__cdecl* GetPreference_t)(void* outVariant, uint32_t prefFourCC);
    typedef int(__thiscall* VariantGetInt_t)(void* variantPtr);
    typedef void(__thiscall* VariantSetInt_t)(void* variantPtr, int value);

    GetPreference_t fpGetPreference = nullptr;
    const VariantGetInt_t fnVariantGetInt = reinterpret_cast<VariantGetInt_t>(0x00DF1D00);
    const VariantSetInt_t fnVariantSetInt = reinterpret_cast<VariantSetInt_t>(0x00DF4330);

    void* __cdecl Hooked_GetPreference(void* outVariant, uint32_t prefFourCC)
    {
        void* result = fpGetPreference(outVariant, prefFourCC);

        if (prefFourCC == PREF_MATCH_LAYOUT_MODE && result != nullptr)
        {
            // If 'mplm' is unset / default Overview (0), return Split View (2)
            if (fnVariantGetInt(result) == 0)
            {
                fnVariantSetInt(result, MATCH_VIEW_SPLIT);
            }
        }

        return result;
    }
}

void InitMatchHelperHooks()
{
    LPVOID pTarget = reinterpret_cast<LPVOID>(0x004EE8D0);
    if (MH_CreateHook(pTarget, &Hooked_GetPreference, reinterpret_cast<LPVOID*>(&fpGetPreference)) == MH_OK)
    {
        MH_EnableHook(pTarget);
    }
}
