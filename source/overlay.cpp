// The context menu panel: text drawn with the console's own font (FreeType), composited over the
// frame the Menu made. The GX2 copy pattern (resolve anti-aliasing, copy to a linear surface, let the
// CPU draw, copy back, present the copy) follows what HomeSwap does for its screen swap.
#include <coreinit/cache.h>
#include <coreinit/memory.h>
#include <gx2/enum.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/surface.h>
#include <memory/mappedmemory.h>

#include <ft2build.h>
#include FT_FREETYPE_H

#include <cstring>
#include <mutex>

#include "draw.h"
#include "platform.h"

namespace wc::overlay {

namespace {

constexpr uint32_t kBg        = rgba(24, 28, 38);
constexpr uint32_t kBorder    = rgba(110, 125, 160);
constexpr uint32_t kHeader    = rgba(255, 255, 255);
constexpr uint32_t kText      = rgba(215, 220, 230);
constexpr uint32_t kSelected  = rgba(40, 110, 215);
constexpr uint32_t kHint      = rgba(140, 150, 170);

FT_Library sLib  = nullptr;
FT_Face sFace    = nullptr;

std::mutex sMutex;
Screen sScreen;
uint32_t sRev = 0;

struct Panel {
    std::vector<uint32_t> px;
    int w = 0, h = 0;
    int screenW = 0, screenH = 0;
    uint32_t rev = ~0u;
};
Panel sPanel[2]; // 0: TV, 1: GamePad

struct Scratch {
    void *ptr      = nullptr;
    uint32_t size  = 0;
    uint32_t align = 0;
};
Scratch sComposite, sLinear;

void *scratchFor(Scratch &s, uint32_t size, uint32_t align)
{
    if (s.ptr == nullptr || s.size < size || s.align < align) {
        if (s.ptr != nullptr) {
            MEMFreeToMappedMemory(s.ptr);
        }
        s.ptr   = MEMAllocFromMappedMemoryForGX2Ex(size, align);
        s.size  = s.ptr != nullptr ? size : 0;
        s.align = s.ptr != nullptr ? align : 0;
    }
    return s.ptr;
}

void freeScratch(Scratch &s)
{
    if (s.ptr != nullptr) {
        MEMFreeToMappedMemory(s.ptr);
    }
    s = Scratch{};
}

OSSharedDataType sharedFont(FontKind kind)
{
    switch (kind) {
        case FontKind::Chinese: return OS_SHAREDDATATYPE_FONT_CHINESE;
        case FontKind::Korean: return OS_SHAREDDATATYPE_FONT_KOREAN;
        case FontKind::Taiwanese: return OS_SHAREDDATATYPE_FONT_TAIWANESE;
        default: return OS_SHAREDDATATYPE_FONT_STANDARD;
    }
}

/// Width of a text run in pixels at the current face size.
int textWidth(const char *s)
{
    int w = 0;
    for (const char *p = s; *p != '\0';) {
        const uint32_t cp = nextCodepoint(p);
        if (FT_Load_Char(sFace, cp, FT_LOAD_DEFAULT) == 0) {
            w += int(sFace->glyph->advance.x >> 6);
        }
    }
    return w;
}

/// Draws one line, cut with "..." when it does not fit in maxW.
void drawText(const Canvas &c, const char *text, int x, int baseline, int maxW, uint32_t color)
{
    std::string s = text;
    if (textWidth(s.c_str()) > maxW) {
        const int dots = textWidth("...");
        while (!s.empty() && textWidth(s.c_str()) + dots > maxW) {
            size_t cut = s.size() - 1; // drop one whole code point
            while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) {
                cut--;
            }
            s.resize(cut);
        }
        s += "...";
    }
    int pen = x;
    for (const char *p = s.c_str(); *p != '\0';) {
        const uint32_t cp = nextCodepoint(p);
        if (FT_Load_Char(sFace, cp, FT_LOAD_RENDER) != 0) {
            continue;
        }
        const FT_GlyphSlot g = sFace->glyph;
        blendMask(c, pen + g->bitmap_left, baseline - g->bitmap_top, g->bitmap.buffer, int(g->bitmap.width), int(g->bitmap.rows),
                  g->bitmap.pitch, color);
        pen += int(g->advance.x >> 6);
    }
}

void render(Panel &panel, int screenW, int screenH)
{
    const int rows    = 1 + int(sScreen.lines.size()) + (sScreen.hint.empty() ? 0 : 1);
    const Metrics m   = metrics(screenW, screenH, rows);
    panel.w           = m.w;
    panel.h           = m.h;
    panel.screenW     = screenW;
    panel.screenH     = screenH;
    panel.rev         = sRev;
    panel.px.assign(size_t(m.w) * size_t(m.h), kBg);
    const Canvas c{panel.px.data(), m.w, m.h, m.w};
    fillRect(c, 0, 0, m.w, 3, kBorder);
    fillRect(c, 0, m.h - 3, m.w, 3, kBorder);
    fillRect(c, 0, 0, 3, m.h, kBorder);
    fillRect(c, m.w - 3, 0, 3, m.h, kBorder);

    FT_Set_Pixel_Sizes(sFace, 0, FT_UInt(m.fontPx));
    const int inner = m.w - m.pad * 2;
    int y           = m.pad;
    auto baseline   = [&](int top) { return top + m.lineH * 3 / 4; };

    drawText(c, sScreen.header.c_str(), m.pad, baseline(y), inner, kHeader);
    y += m.lineH;
    for (size_t i = 0; i < sScreen.lines.size(); i++) {
        const bool on = int(i) == sScreen.sel;
        if (on) {
            fillRect(c, m.pad / 2, y, m.w - m.pad, m.lineH, kSelected);
        }
        drawText(c, sScreen.lines[i].c_str(), m.pad, baseline(y), inner, on ? kHeader : kText);
        y += m.lineH;
    }
    if (!sScreen.hint.empty()) {
        drawText(c, sScreen.hint.c_str(), m.pad, baseline(y), inner, kHint);
    }
}

} // namespace

bool init(Lang lang)
{
    release();
    void *data    = nullptr;
    uint32_t size = 0;
    if (!OSGetSharedData(sharedFont(fontFor(lang)), 0, &data, &size) || data == nullptr || size == 0) {
        // The language's own font is missing: the standard one covers Latin and Cyrillic.
        if (!OSGetSharedData(OS_SHAREDDATATYPE_FONT_STANDARD, 0, &data, &size) || data == nullptr || size == 0) {
            logf("overlay: no shared font");
            return false;
        }
    }
    std::lock_guard<std::mutex> lock(sMutex);
    if (FT_Init_FreeType(&sLib) != 0) {
        logf("overlay: FreeType init failed");
        return false;
    }
    if (FT_New_Memory_Face(sLib, static_cast<const FT_Byte *>(data), FT_Long(size), 0, &sFace) != 0) {
        logf("overlay: font face failed");
        FT_Done_FreeType(sLib);
        sLib = nullptr;
        return false;
    }
    logf("overlay: font ready (%u bytes)", size);
    return true;
}

bool ready()
{
    std::lock_guard<std::mutex> lock(sMutex);
    return sFace != nullptr;
}

void show(const Screen &screen, uint32_t rev)
{
    std::lock_guard<std::mutex> lock(sMutex);
    sScreen = screen;
    sRev    = rev;
}

bool compose(GX2ColorBuffer *colorBuffer, GX2ScanTarget target, GX2Surface *out)
{
    std::lock_guard<std::mutex> lock(sMutex); // release() runs on another thread at teardown
    if (sFace == nullptr || colorBuffer->surface.format != GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8) {
        return false;
    }
    const int idx = target == GX2_SCAN_TARGET_DRC ? 1 : 0;

    // A one-sample copy of the Menu's frame that the GPU can read back as a texture.
    GX2Surface comp = colorBuffer->surface;
    comp.aa         = GX2_AA_MODE1X;
    GX2CalcSurfaceSizeAndAlignment(&comp);
    comp.image = scratchFor(sComposite, comp.imageSize, comp.alignment);
    if (comp.image == nullptr) {
        return false;
    }
    if (colorBuffer->surface.aa != GX2_AA_MODE1X) {
        GX2ResolveAAColorBuffer(colorBuffer, &comp, 0, 0);
    } else {
        GX2CopySurface(&colorBuffer->surface, 0, 0, &comp, 0, 0);
    }

    GX2Surface linear = comp;
    linear.tileMode   = GX2_TILE_MODE_LINEAR_ALIGNED;
    linear.swizzle    = 0;
    linear.mipLevels  = 1;
    linear.mipmaps    = nullptr;
    GX2CalcSurfaceSizeAndAlignment(&linear);
    linear.image = scratchFor(sLinear, linear.imageSize, linear.alignment);
    if (linear.image == nullptr) {
        return false;
    }
    DCFlushRange(linear.image, linear.imageSize);
    GX2CopySurface(&comp, 0, 0, &linear, 0, 0);
    GX2DrawDone();
    DCInvalidateRange(linear.image, linear.imageSize);

    {
        Panel &panel = sPanel[idx];
        if (panel.rev != sRev || panel.screenW != int(linear.width) || panel.screenH != int(linear.height)) {
            render(panel, int(linear.width), int(linear.height));
        }
        const Canvas screen{static_cast<uint32_t *>(linear.image), int(linear.width), int(linear.height), int(linear.pitch)};
        const Canvas p{panel.px.data(), panel.w, panel.h, panel.w};
        const Metrics m = metrics(screen.w, screen.h, 1 + int(sScreen.lines.size()) + (sScreen.hint.empty() ? 0 : 1));
        blit(screen, m.x, m.y, p);
    }

    DCFlushRange(linear.image, linear.imageSize);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, linear.image, linear.imageSize);
    GX2CopySurface(&linear, 0, 0, &comp, 0, 0);
    *out = comp;
    return true;
}

void release()
{
    std::lock_guard<std::mutex> lock(sMutex);
    if (sFace != nullptr) {
        FT_Done_Face(sFace);
        sFace = nullptr;
    }
    if (sLib != nullptr) {
        FT_Done_FreeType(sLib);
        sLib = nullptr;
    }
    freeScratch(sComposite);
    freeScratch(sLinear);
    for (Panel &p : sPanel) {
        p = Panel{};
    }
}

} // namespace wc::overlay
