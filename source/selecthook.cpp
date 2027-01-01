// Kept in a unit of its own: libfunctionpatcher and WUPS both define DECL_FUNCTION.
#include <function_patcher/function_patching.h>

#include "selecthook.h"

namespace wc::selecthook {

namespace {

// men.rpx of the EUR Wii U Menu: the text starts at 0x02000020. The two functions store the id of the title an
// icon press selected at this+0x200 and this+0x204 (the id arrives in r5 and r6). The first words of each are
// compared before patching, so another version of the Menu is left alone.
constexpr uint32_t kTextBase  = 0x02000020;
constexpr uint32_t kOffsetA   = 0xD7D38; // 0x020D7D58
constexpr uint32_t kOffsetB   = 0xD7DF0; // 0x020D7E10
constexpr uint32_t kExpectA[] = {0x7C0802A6, 0x9421FFE8, 0x93810008, 0x93C10010, 0x93A1000C, 0x93E10014, 0x9001001C, 0x88030018, 0x90A30200, 0x90C30204, 0x3BE00000, 0x83C301D8};
constexpr uint32_t kExpectB[] = {0x7C0802A6, 0x9421FFF0, 0x93E1000C, 0x3D801002, 0xC00CDAA0, 0x7C7F1B78, 0x90010014, 0x38000000, 0xD01F1440, 0x981F143D, 0x90DF0204, 0x389F0048};

Callback sCallback = nullptr;
bool sInit         = false;
bool sInstalled    = false;
uint64_t sTitleIds[1];
PatchedFunctionHandle sHandleA = 0;
PatchedFunctionHandle sHandleB = 0;

bool matches(uint32_t offset, const uint32_t *expect, int words)
{
    const auto *code = reinterpret_cast<const volatile uint32_t *>(kTextBase + offset);
    for (int i = 0; i < words; i++) {
        if (code[i] != expect[i]) {
            return false;
        }
    }
    return true;
}

} // namespace

// The extra arguments are forwarded as they came: registers r7 and r8 of the call.
DECL_FUNCTION(uint32_t, selectA, void *self, uint32_t a, uint32_t hi, uint32_t lo, uint32_t e, uint32_t f)
{
    if (sCallback != nullptr) {
        sCallback((uint64_t(hi) << 32) | lo, 0);
    }
    return real_selectA(self, a, hi, lo, e, f);
}

DECL_FUNCTION(uint32_t, selectB, void *self, uint32_t a, uint32_t hi, uint32_t lo, uint32_t e, uint32_t f)
{
    if (sCallback != nullptr) {
        sCallback((uint64_t(hi) << 32) | lo, 1);
    }
    return real_selectB(self, a, hi, lo, e, f);
}

bool init()
{
    if (!sInit) {
        sInit = FunctionPatcher_InitLibrary() == FUNCTION_PATCHER_RESULT_SUCCESS;
    }
    return sInit;
}

bool install(uint64_t menuTitleId, Callback callback)
{
    if (sInstalled) {
        return true;
    }
    if (!init() || !matches(kOffsetA, kExpectA, 12) || !matches(kOffsetB, kExpectB, 12)) {
        return false;
    }
    sCallback    = callback;
    sTitleIds[0] = menuTitleId;
    function_replacement_data_t a = REPLACE_FUNCTION_OF_EXECUTABLE_BY_ADDRESS(selectA, sTitleIds, 1, "men.rpx", kOffsetA);
    function_replacement_data_t b = REPLACE_FUNCTION_OF_EXECUTABLE_BY_ADDRESS(selectB, sTitleIds, 1, "men.rpx", kOffsetB);
    bool appliedA = false, appliedB = false;
    const bool okA = FunctionPatcher_AddFunctionPatch(&a, &sHandleA, &appliedA) == FUNCTION_PATCHER_RESULT_SUCCESS;
    const bool okB = FunctionPatcher_AddFunctionPatch(&b, &sHandleB, &appliedB) == FUNCTION_PATCHER_RESULT_SUCCESS;
    sInstalled     = okA && okB;
    return sInstalled;
}

bool installed()
{
    return sInstalled;
}

} // namespace wc::selecthook
