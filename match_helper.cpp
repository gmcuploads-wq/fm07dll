#include "match_helper.h"
#include <Windows.h>
#include <cstdint>
#include "MinHook.h"

namespace
{
    constexpr uint32_t PROP_MATCH_LAYOUT_MODE = 0x6D706C6D; // 'mplm'
    constexpr int      MATCH_VIEW_SPLIT       = 2;          // 0 = Overview, 2 = Split View

    // WIDGET::get_property @ 0x00DED330 (__thiscall)
    typedef uint32_t(__thiscall* WidgetGetProperty_t)(void* thisPtr, uint32_t propFourCC, void* outVariant);
    typedef int(__thiscall* VariantGetInt_t)(void* variantPtr);
    typedef void(__thiscall* VariantSetInt_t)(void* variantPtr, int value);

    WidgetGetProperty_t fpWidgetGetProperty = nullptr;
    const VariantGetInt_t fnVariantGetInt = reinterpret_cast<VariantGetInt_t>(0x00DF1D00);
    const VariantSetInt_t fnVariantSetInt = reinterpret_cast<VariantSetInt_t>(0x00DF4330);

    uint32_t __fastcall Hooked_WidgetGetProperty(void* thisPtr, void* /*edx*/, uint32_t propFourCC, void* outVariant)
    {
        uint32_t result = fpWidgetGetProperty(thisPtr, propFourCC, outVariant);

        if (propFourCC == PROP_MATCH_LAYOUT_MODE && outVariant != nullptr)
        {
            // When Match Screen queries 'mplm' and gets 0 (Overview), return 2 (Split View)
            if (result == 0 || fnVariantGetInt(outVariant) == 0)
            {
                fnVariantSetInt(outVariant, MATCH_VIEW_SPLIT);
                return 1;
            }
        }

        return result;
    }
}

void InitMatchHelperHooks()
{
    LPVOID pTarget = reinterpret_cast<LPVOID>(0x00DED330);
    if (MH_CreateHook(pTarget, &Hooked_WidgetGetProperty, reinterpret_cast<LPVOID*>(&fpWidgetGetProperty)) == MH_OK)
    {
        MH_EnableHook(pTarget);
    }
}
