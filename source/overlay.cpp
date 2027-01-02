// The context menu panel: text drawn with the console's own font (FreeType), composited over the
// frame the Menu made. The GX2 copy pattern (resolve anti-aliasing, copy to a linear surface, let the
// CPU draw, copy back, present the copy) follows what HomeSwap does for its screen swap.
#include <coreinit/cache.h>
#include <coreinit/memory.h>
#include <coreinit/time.h>
#include <gx2/enum.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/surface.h>
#include <memory/mappedmemory.h>

#include <ft2build.h>
#include FT_FREETYPE_H

#include <cstring>
#include <map>
#include <mutex>

#include "draw.h"
#include "platform.h"

namespace wc::overlay {

namespace {

// The panel's colors, with the contrast on the panel background: text 12:1, muted text 6:1, white on the accent 5.2:1,
// white on the danger fill 5.0:1, the light red of an unselected danger row 8:1.
constexpr uint32_t kPanel      = rgba(21, 27, 43);
constexpr uint32_t kBorder     = rgba(52, 63, 92);
constexpr uint32_t kRule       = rgba(44, 54, 80);
constexpr uint32_t kTitle      = rgba(255, 255, 255);
constexpr uint32_t kText       = rgba(219, 225, 238);
constexpr uint32_t kMuted      = rgba(143, 155, 179);
constexpr uint32_t kAccent     = rgba(37, 99, 235);
constexpr uint32_t kDanger     = rgba(211, 47, 47);
constexpr uint32_t kDangerText = rgba(255, 138, 128);

FT_Library sLib  = nullptr;
FT_Face sFace    = nullptr;

std::mutex sMutex;
Screen sScreen;
uint32_t sRev = 0;

/// A rendered glyph kept for the next frame: drawing the same few characters again and again is what navigating
/// the menu does, and rendering them is the slow part of a redraw.
struct Glyph {
    std::vector<uint8_t> bmp;
    int w = 0, h = 0, pitch = 0, left = 0, top = 0, advance = 0;
};
std::map<uint64_t, Glyph> sGlyphs; // key: pixel size and code point
int sGlyphPx = 0;

struct Panel {
    std::vector<uint32_t> px;
    std::vector<uint32_t> base; ///< Shadow, border and fill for the current size: a redraw starts from a copy of it.
    int baseW = 0, baseH = 0;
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

/// The Menu's frame as it was when Y was pressed (with a small "working" pill on it), shown until the plugin knows
/// which icon it is: a folder opening or a start dialog flashing underneath is not something to watch.
struct Frozen {
    Scratch mem;
    GX2Surface surf{};
    bool has = false;
};
Frozen sFrozen[2]; // 0: TV, 1: GamePad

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

const Glyph &glyphFor(uint32_t cp)
{
    const uint64_t key = (uint64_t(uint32_t(sGlyphPx)) << 32) | cp;
    auto it            = sGlyphs.find(key);
    if (it != sGlyphs.end()) {
        return it->second;
    }
    Glyph g;
    if (FT_Load_Char(sFace, cp, FT_LOAD_RENDER) == 0) {
        const FT_GlyphSlot slot = sFace->glyph;
        g.w       = int(slot->bitmap.width);
        g.h       = int(slot->bitmap.rows);
        g.pitch   = slot->bitmap.pitch;
        g.left    = slot->bitmap_left;
        g.top     = slot->bitmap_top;
        g.advance = int(slot->advance.x >> 6);
        if (g.w > 0 && g.h > 0 && g.pitch > 0) {
            g.bmp.assign(slot->bitmap.buffer, slot->bitmap.buffer + size_t(g.pitch) * size_t(g.h));
        }
    }
    return sGlyphs.emplace(key, std::move(g)).first->second;
}

/// Width of a text run in pixels at the current face size.
int textWidth(const char *s)
{
    int w = 0;
    for (const char *p = s; *p != '\0';) {
        w += glyphFor(nextCodepoint(p)).advance;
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
        const Glyph &g = glyphFor(nextCodepoint(p));
        if (!g.bmp.empty()) {
            blendMask(c, pen + g.left, baseline - g.top, g.bmp.data(), g.w, g.h, g.pitch, color);
        }
        pen += g.advance;
    }
}

/// Width of a string at the current face size.
int widthOf(const std::string &t)
{
    return textWidth(t.c_str());
}

void setSize(int px)
{
    FT_Set_Pixel_Sizes(sFace, 0, FT_UInt(px));
    sGlyphPx = px;
}

void render(Panel &panel, int screenW, int screenH)
{
    const Look L    = lookFor(screenW, screenH);
    const int inner = L.panelW - 2 * L.pad;
    const int gap   = L.pad / 4 < 2 ? 2 : L.pad / 4;

    // what goes where, measured first so the panel is as tall as its content
    setSize(L.headPx);
    const std::vector<std::string> head = wrapText(sScreen.header, inner, 3, widthOf);
    const int headLineH                 = L.headPx * 13 / 10;
    const int headH                     = int(head.size()) * headLineH;

    setSize(L.fontPx);
    const bool block = sScreen.sel < 0; // a message: wrapped text, no rows
    std::vector<std::string> text;
    int first = 0, last = int(sScreen.lines.size());
    int rowsH = 0;
    const int textLineH = L.fontPx * 3 / 2;
    const int hintH     = sScreen.hint.empty() ? 0 : L.hintPx * 3 / 2 + L.pad / 2;
    const int fixedH    = L.pad + headH + L.pad * 2 / 3 + L.pad / 2 + hintH + L.pad; // everything but the rows
    const int roomH     = screenH - 2 * L.shadow - L.pad;
    if (block) {
        for (const std::string &l : sScreen.lines) {
            for (const std::string &w : wrapText(l, inner, 4, widthOf)) {
                text.push_back(w);
            }
        }
        rowsH = int(text.size()) * textLineH + L.pad / 2;
    } else {
        int fit = (roomH - fixedH + gap) / (L.rowH + gap);
        fit     = fit < 1 ? 1 : fit;
        if (int(sScreen.lines.size()) > fit) { // a long list scrolls with the selection in view
            first = sScreen.sel - fit / 2;
            first = first < 0 ? 0 : first;
            first = first > int(sScreen.lines.size()) - fit ? int(sScreen.lines.size()) - fit : first;
            last  = first + fit;
        }
        rowsH = (last - first) * (L.rowH + gap) - gap;
    }
    int panelH = fixedH + rowsH;
    panelH     = panelH > roomH ? roomH : panelH;

    // the canvas: panel plus the room its shadow needs, transparent where the shadow ends
    const int cw  = L.panelW + 2 * L.shadow;
    const int ch  = panelH + 2 * L.shadow;
    panel.w       = cw;
    panel.h       = ch;
    panel.screenW = screenW;
    panel.screenH = screenH;
    panel.rev     = sRev;
    const int px = L.shadow, py = L.shadow;
    if (panel.baseW != cw || panel.baseH != ch) { // the shadow and the fill only change when the panel's size does
        panel.base.assign(size_t(cw) * size_t(ch), 0);
        const Canvas b{panel.base.data(), cw, ch, cw};
        dropShadow(b, px, py, L.panelW, panelH, L.radius, L.shadow, 120);
        fillRoundRect(b, px, py, L.panelW, panelH, L.radius, kBorder);
        fillRoundRect(b, px + 2, py + 2, L.panelW - 4, panelH - 4, L.radius - 2, kPanel);
        panel.baseW = cw;
        panel.baseH = ch;
    }
    panel.px = panel.base;
    const Canvas c{panel.px.data(), cw, ch, cw};

    const int left = px + L.pad;
    int y          = py + L.pad;
    setSize(L.headPx);
    for (const std::string &l : head) {
        drawText(c, l.c_str(), left, y + L.headPx, inner, kTitle);
        y += headLineH;
    }
    y += L.pad / 3;
    fillRect(c, left, y, inner, 1, kRule);
    y += L.pad / 3 + L.pad / 2;

    setSize(L.fontPx);
    if (block) {
        for (const std::string &l : text) {
            drawText(c, l.c_str(), left, y + L.fontPx + (textLineH - L.fontPx) / 3, inner, kText);
            y += textLineH;
        }
        y += L.pad / 2;
    } else {
        const int rowPad  = L.fontPx * 2 / 5;
        const int pointer = L.fontPx * 2 / 3;
        const int mid     = L.fontPx / 3;
        for (int i = first; i < last; i++) {
            const bool on     = i == sScreen.sel;
            const int level   = size_t(i) < sScreen.danger.size() ? sScreen.danger[size_t(i)] : 0;
            const bool danger = level > 0;
            const Icon icon   = size_t(i) < sScreen.icons.size() ? sScreen.icons[size_t(i)] : Icon::None;
            if (on) {
                fillRoundRect(c, left, y, inner, L.rowH, L.rowH / 3, level == 2 ? kDanger : kAccent);
                drawPointer(c, left + rowPad, y + (L.rowH - pointer) / 2, pointer, kTitle);
            }
            int x = left + rowPad + pointer + L.fontPx / 3;
            const uint32_t ink = on ? kTitle : danger ? kDangerText : kText;
            if (icon != Icon::None) {
                drawIcon(c, icon, x, y + (L.rowH - L.iconPx) / 2, L.iconPx, on ? kTitle : danger ? kDangerText : kMuted);
                x += L.iconPx + L.fontPx / 3;
            }
            drawText(c, sScreen.lines[size_t(i)].c_str(), x, y + L.rowH / 2 + mid, left + inner - rowPad - x, ink);
            if (i == first && first > 0) { // rows hidden above / below
                drawCaret(c, left + inner - rowPad - pointer, y + (L.rowH - pointer) / 2, pointer, true, on ? kTitle : kMuted);
            }
            if (i == last - 1 && last < int(sScreen.lines.size())) {
                drawCaret(c, left + inner - rowPad - pointer, y + (L.rowH - pointer) / 2, pointer, false, on ? kTitle : kMuted);
            }
            y += L.rowH + gap;
        }
        y += L.pad / 2 - gap;
    }
    if (!sScreen.hint.empty()) {
        fillRect(c, left, y, inner, 1, kRule);
        setSize(L.hintPx);
        drawText(c, sScreen.hint.c_str(), left, y + L.pad / 2 + L.hintPx, inner, kMuted);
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

namespace {

/// A one-sample copy of the Menu's frame (`comp`) and a linear copy the CPU can draw on (`linear`).
bool grabFrame(GX2ColorBuffer *colorBuffer, GX2Surface &comp, GX2Surface &linear)
{
    comp     = colorBuffer->surface;
    comp.aa  = GX2_AA_MODE1X;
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

    linear            = comp;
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
    return true;
}

/// Sends what the CPU drew on `linear` back into `comp`.
void returnFrame(GX2Surface &comp, GX2Surface &linear)
{
    DCFlushRange(linear.image, linear.imageSize);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, linear.image, linear.imageSize);
    GX2CopySurface(&linear, 0, 0, &comp, 0, 0);
}

/// A small rounded label near the bottom of the screen.
void drawPill(const Canvas &screen, const char *label)
{
    const Look L = lookFor(screen.w, screen.h);
    setSize(L.fontPx);
    const int tw = textWidth(label);
    const int w  = tw + L.pad * 3;
    const int h  = L.fontPx * 2;
    const int x  = (screen.w - w) / 2;
    const int y  = screen.h * 5 / 6 - h / 2;
    dropShadow(screen, x, y, w, h, h / 2, L.shadow / 2 < 4 ? 4 : L.shadow / 2, 90);
    fillRoundRect(screen, x, y, w, h, h / 2, kBorder);
    fillRoundRect(screen, x + 2, y + 2, w - 4, h - 4, h / 2 - 2, kPanel);
    drawText(screen, label, x + (w - tw) / 2, y + h / 2 + L.fontPx / 3, w, kText);
}

} // namespace

bool compose(GX2ColorBuffer *colorBuffer, GX2ScanTarget target, GX2Surface *out)
{
    const OSTime frameStart = OSGetSystemTime();
    std::lock_guard<std::mutex> lock(sMutex); // release() runs on another thread at teardown
    if (sFace == nullptr || colorBuffer->surface.format != GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8) {
        return false;
    }
    const int idx = target == GX2_SCAN_TARGET_DRC ? 1 : 0;
    GX2Surface comp, linear;
    if (!grabFrame(colorBuffer, comp, linear)) {
        return false;
    }
    Panel &panel = sPanel[idx];
    static int timed = 0; // the first redraws go to the log with their cost, to see how the console's CPU copes
    if (panel.rev != sRev || panel.screenW != int(linear.width) || panel.screenH != int(linear.height)) {
        const OSTime t0 = OSGetSystemTime();
        render(panel, int(linear.width), int(linear.height));
        if (timed < 16) {
            timed++;
            logf("overlay: redraw for %s took %llu ms (%dx%d)", idx == 0 ? "the TV" : "the GamePad",
                 static_cast<unsigned long long>(OSTicksToMilliseconds(OSGetSystemTime() - t0)), panel.w, panel.h);
        }
    }
    const Canvas screen{static_cast<uint32_t *>(linear.image), int(linear.width), int(linear.height), int(linear.pitch)};
    const Canvas p{panel.px.data(), panel.w, panel.h, panel.w};
    blitOver(screen, (screen.w - panel.w) / 2, (screen.h - panel.h) / 2, p);
    returnFrame(comp, linear);
    *out = comp;
    static int slow = 0; // a frame that took long enough to be felt
    const uint64_t frameMs = uint64_t(OSTicksToMilliseconds(OSGetSystemTime() - frameStart));
    if (frameMs >= 40 && slow < 12) {
        slow++;
        logf("overlay: a frame with the panel took %llu ms", static_cast<unsigned long long>(frameMs));
    }
    return true;
}

bool freeze(GX2ColorBuffer *colorBuffer, GX2ScanTarget target, const char *label, GX2Surface *out)
{
    std::lock_guard<std::mutex> lock(sMutex);
    if (sFace == nullptr || colorBuffer->surface.format != GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8) {
        return false;
    }
    Frozen &f = sFrozen[target == GX2_SCAN_TARGET_DRC ? 1 : 0];
    if (f.has) {
        *out = f.surf;
        return true;
    }
    GX2Surface comp, linear;
    if (!grabFrame(colorBuffer, comp, linear)) {
        return false;
    }
    const Canvas screen{static_cast<uint32_t *>(linear.image), int(linear.width), int(linear.height), int(linear.pitch)};
    drawPill(screen, label);
    returnFrame(comp, linear);
    f.surf       = comp;
    f.surf.image = scratchFor(f.mem, comp.imageSize, comp.alignment);
    if (f.surf.image == nullptr) {
        return false;
    }
    GX2CopySurface(&comp, 0, 0, &f.surf, 0, 0); // keep this frame; the scratch `comp` is reused next time
    GX2DrawDone();
    f.has = true;
    *out  = f.surf;
    return true;
}

void thaw()
{
    std::lock_guard<std::mutex> lock(sMutex);
    for (Frozen &f : sFrozen) {
        f.has = false;
    }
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
    for (Frozen &f : sFrozen) {
        freeScratch(f.mem);
        f.has = false;
    }
    sGlyphs.clear();
    for (Panel &p : sPanel) {
        p = Panel{};
    }
}

} // namespace wc::overlay
