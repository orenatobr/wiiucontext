// Kept in a unit of its own: libfunctionpatcher and WUPS both define DECL_FUNCTION.
#include <coreinit/dynload.h>
#include <coreinit/memorymap.h>
#include <function_patcher/function_patching.h>

#include <cstdio>
#include <cstring>
#include <vector>

#include "platform.h"
#include "selecthook.h"

namespace wc::selecthook {

namespace {

// men.rpx of the EUR Wii U Menu (text offsets from the loader's text address). The two functions store the id of the title an
// icon press selected at this+0x200 and this+0x204 (the id arrives in r5 and r6). The first words of each are
// compared before patching, so another version of the Menu is left alone.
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

char sReason[160] = "not tried";

/// The text address of men.rpx as the loader reports it, or 0.
uint32_t menuText(uint32_t *size)
{
    const int n = OSDynLoad_GetNumberOfRPLs();
    if (n <= 0 || n > 512) {
        return 0;
    }
    std::vector<OSDynLoad_NotifyData> infos(static_cast<size_t>(n));
    if (!OSDynLoad_GetRPLInfo(0, static_cast<uint32_t>(n), infos.data())) {
        return 0;
    }
    for (const OSDynLoad_NotifyData &info : infos) {
        const char *name = info.name;
        const size_t len = name != nullptr ? std::strlen(name) : 0;
        if (len >= 7 && std::strcmp(name + len - 7, "men.rpx") == 0) {
            *size = info.textSize;
            return info.textAddr;
        }
    }
    return 0;
}

/// Compares the first words of a function with what was analysed, reading nothing that is not mapped.
bool matches(uint32_t text, uint32_t textSize, uint32_t offset, const uint32_t *expect, int words)
{
    const uint32_t start = text + offset;
    if (offset + uint32_t(words) * 4 > textSize) {
        std::snprintf(sReason, sizeof sReason, "function at +%X is outside the text (size %X)", offset, textSize);
        return false;
    }
    for (uint32_t a = start & ~0xFFFu; a < start + uint32_t(words) * 4; a += 0x1000) {
        if (!OSIsAddressValid(a)) {
            std::snprintf(sReason, sizeof sReason, "page %08X is not mapped", a);
            return false;
        }
    }
    const auto *code = reinterpret_cast<const volatile uint32_t *>(start);
    for (int i = 0; i < words; i++) {
        if (code[i] != expect[i]) {
            std::snprintf(sReason, sizeof sReason, "bytes differ at %08X: word %d is %08X, expected %08X", start, i, code[i], expect[i]);
            return false;
        }
    }
    return true;
}

} // namespace

// The extra arguments are forwarded as they came: registers r7 and r8 of the call.
DECL_FUNCTION(uint32_t, selectA, void *self, uint32_t a, uint32_t hi, uint32_t lo, uint32_t e, uint32_t f)
{
    const bool watch = sCallback != nullptr && sCallback((uint64_t(hi) << 32) | lo, 0);
    if (watch) {
        ops::markerSet("patch.lock"); // a crash inside the Menu's own code now switches the patch off at the next start
    }
    const uint32_t result = real_selectA(self, a, hi, lo, e, f);
    if (watch) {
        ops::markerClear("patch.lock");
    }
    return result;
}

DECL_FUNCTION(uint32_t, selectB, void *self, uint32_t a, uint32_t hi, uint32_t lo, uint32_t e, uint32_t f)
{
    const bool watch = sCallback != nullptr && sCallback((uint64_t(hi) << 32) | lo, 1);
    if (watch) {
        ops::markerSet("patch.lock");
    }
    const uint32_t result = real_selectB(self, a, hi, lo, e, f);
    if (watch) {
        ops::markerClear("patch.lock");
    }
    return result;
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
    if (!init()) {
        std::snprintf(sReason, sizeof sReason, "the function patcher module is not there");
        return false;
    }
    uint32_t size        = 0;
    const uint32_t text  = menuText(&size);
    if (text == 0) {
        std::snprintf(sReason, sizeof sReason, "men.rpx is not in the loader's list");
        return false;
    }
    logf("select hook: men.rpx text at %08X, size %X", text, size);
    if (!matches(text, size, kOffsetA, kExpectA, 12) || !matches(text, size, kOffsetB, kExpectB, 12)) {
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
    std::snprintf(sReason, sizeof sReason, "patches added A=%d B=%d, applied A=%d B=%d", int(okA), int(okB), int(appliedA), int(appliedB));
    return sInstalled;
}

const char *lastReason()
{
    return sReason;
}

bool installed()
{
    return sInstalled;
}

} // namespace wc::selecthook
