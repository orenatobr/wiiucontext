// Pixel helpers and panel geometry for the overlay. Pure, no console or font calls.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace wc {

/// A view over 32-bit pixels laid out R, G, B, A from the top byte (GX2's R8_G8_B8_A8 on the big-endian CPU).
struct Canvas {
    uint32_t *px = nullptr;
    int w        = 0;
    int h        = 0;
    int pitch    = 0; ///< Pixels per row.
};

constexpr uint32_t rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a = 255)
{
    return (r << 24) | (g << 16) | (b << 8) | a;
}

inline void fillRect(const Canvas &c, int x, int y, int w, int h, uint32_t color)
{
    const int x0 = x < 0 ? 0 : x;
    const int y0 = y < 0 ? 0 : y;
    const int x1 = x + w > c.w ? c.w : x + w;
    const int y1 = y + h > c.h ? c.h : y + h;
    for (int yy = y0; yy < y1; yy++) {
        uint32_t *row = c.px + size_t(yy) * size_t(c.pitch);
        for (int xx = x0; xx < x1; xx++) {
            row[xx] = color;
        }
    }
}

/// Draws an 8-bit coverage mask (a glyph) in `color` over what is there.
inline void blendMask(const Canvas &c, int x, int y, const uint8_t *mask, int mw, int mh, int stride, uint32_t color)
{
    const uint32_t cr = color >> 24, cg = (color >> 16) & 255, cb = (color >> 8) & 255;
    for (int j = 0; j < mh; j++) {
        const int yy = y + j;
        if (yy < 0 || yy >= c.h) {
            continue;
        }
        uint32_t *row = c.px + size_t(yy) * size_t(c.pitch);
        for (int i = 0; i < mw; i++) {
            const int xx = x + i;
            const uint32_t a = mask[size_t(j) * size_t(stride) + size_t(i)];
            if (xx < 0 || xx >= c.w || a == 0) {
                continue;
            }
            const uint32_t d = row[xx];
            const uint32_t r = (cr * a + (d >> 24) * (255 - a)) / 255;
            const uint32_t g = (cg * a + ((d >> 16) & 255) * (255 - a)) / 255;
            const uint32_t b = (cb * a + ((d >> 8) & 255) * (255 - a)) / 255;
            row[xx]          = (r << 24) | (g << 16) | (b << 8) | 255;
        }
    }
}

/// Copies an opaque panel onto a screen at (x, y), clipped to the screen.
inline void blit(const Canvas &dst, int x, int y, const Canvas &src)
{
    for (int j = 0; j < src.h; j++) {
        const int yy = y + j;
        if (yy < 0 || yy >= dst.h) {
            continue;
        }
        for (int i = 0; i < src.w; i++) {
            const int xx = x + i;
            if (xx >= 0 && xx < dst.w) {
                dst.px[size_t(yy) * size_t(dst.pitch) + size_t(xx)] = src.px[size_t(j) * size_t(src.pitch) + size_t(i)];
            }
        }
    }
}

/// Reads one code point of UTF-8 and moves `p` past it. Bad bytes come out as U+FFFD; "\0" stays put.
inline uint32_t nextCodepoint(const char *&p)
{
    const unsigned char c = static_cast<unsigned char>(*p);
    if (c == 0) {
        return 0;
    }
    int extra    = 0;
    uint32_t cp  = c;
    if (c < 0x80) {
        p++;
        return c;
    } else if ((c & 0xE0) == 0xC0) {
        extra = 1;
        cp    = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
        extra = 2;
        cp    = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
        extra = 3;
        cp    = c & 0x07;
    } else {
        p++;
        return 0xFFFD;
    }
    p++;
    for (int i = 0; i < extra; i++) {
        const unsigned char n = static_cast<unsigned char>(*p);
        if ((n & 0xC0) != 0x80) {
            return 0xFFFD;
        }
        cp = (cp << 6) | (n & 0x3F);
        p++;
    }
    return cp;
}

// ---------------------------------------------------------------- alpha and shapes

/// Composites `src` over `dst` (both R, G, B, A with a straight alpha).
inline uint32_t over(uint32_t dst, uint32_t src)
{
    const uint32_t sa = src & 255;
    if (sa == 255) {
        return src;
    }
    if (sa == 0) {
        return dst;
    }
    const uint32_t da = dst & 255;
    const uint32_t oa = sa + da * (255 - sa) / 255;
    if (oa == 0) {
        return 0;
    }
    auto channel = [&](int shift) {
        const uint32_t sc = (src >> shift) & 255, dc = (dst >> shift) & 255;
        const uint32_t v  = (sc * sa * 255 + dc * da * (255 - sa)) / (oa * 255);
        return v > 255 ? 255u : v;
    };
    return (channel(24) << 24) | (channel(16) << 16) | (channel(8) << 8) | oa;
}

/// Paints a horizontal run in one color: a plain store when it is opaque (the common case, no per-pixel work).
inline void fillSpan(uint32_t *row, int x0, int x1, uint32_t color)
{
    if ((color & 255) == 255) {
        for (int xx = x0; xx < x1; xx++) {
            row[xx] = color;
        }
    } else {
        for (int xx = x0; xx < x1; xx++) {
            row[xx] = over(row[xx], color);
        }
    }
}

/// A rounded rectangle with smooth corners, composited over what is there. Only the corner pixels cost anything:
/// the straight part of every row is painted as one run.
inline void fillRoundRect(const Canvas &c, int x, int y, int w, int h, int r, uint32_t color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    if (r * 2 > w) {
        r = w / 2;
    }
    if (r * 2 > h) {
        r = h / 2;
    }
    if (r < 0) {
        r = 0;
    }
    const uint32_t alpha = color & 255;
    const int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    const int x1 = x + w > c.w ? c.w : x + w, y1 = y + h > c.h ? c.h : y + h;
    auto inside = [&](int a, int b) { // clip a run to the canvas
        return std::pair<int, int>{a < x0 ? x0 : a, b > x1 ? x1 : b};
    };
    for (int yy = y0; yy < y1; yy++) {
        uint32_t *row = c.px + size_t(yy) * size_t(c.pitch);
        const float fy = float(yy) + 0.5f;
        float dy       = 0.0f;
        if (fy < float(y + r)) {
            dy = float(y + r) - fy;
        } else if (fy > float(y + h - r)) {
            dy = fy - float(y + h - r);
        }
        if (dy <= 0.0f) {
            fillSpan(row, x0, x1, color);
            continue;
        }
        const auto mid = inside(x + r, x + w - r);
        if (mid.first < mid.second) {
            fillSpan(row, mid.first, mid.second, color);
        }
        const std::pair<int, int> zones[2] = {inside(x, x + r), inside(x + w - r, x + w)};
        for (const auto &z : zones) {
            for (int xx = z.first; xx < z.second; xx++) {
                const float fx = float(xx) + 0.5f;
                const float dx = fx < float(x + r) ? float(x + r) - fx : fx - float(x + w - r);
                const float cover = float(r) - std::sqrt(dx * dx + dy * dy) + 0.5f;
                if (cover <= 0.0f) {
                    continue;
                }
                const uint32_t a = cover >= 1.0f ? alpha : uint32_t(float(alpha) * cover);
                row[xx]          = over(row[xx], (color & ~255u) | a);
            }
        }
    }
}

/// A thick line made of round dots (icons only: a handful of pixels).
inline void drawLine(const Canvas &c, int x0, int y0, int x1, int y1, int thick, uint32_t color)
{
    const int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y1 - y0 : y0 - y1;
    const int steps = dx > dy ? dx : dy;
    const int r     = thick / 2 < 1 ? 1 : thick / 2;
    for (int i = 0; i <= steps; i++) {
        const int px = steps == 0 ? x0 : x0 + (x1 - x0) * i / steps;
        const int py = steps == 0 ? y0 : y0 + (y1 - y0) * i / steps;
        fillRoundRect(c, px - r, py - r, r * 2, r * 2, r, color);
    }
}

/// A soft shadow under a rounded rectangle, in one pass: the alpha falls off with the square of the distance from the
/// panel's edge, from `maxAlpha` next to it to nothing at `spread` pixels. The shadow sits a little lower than the panel.
inline void dropShadow(const Canvas &c, int x, int y, int w, int h, int r, int spread, int maxAlpha)
{
    if (w <= 0 || h <= 0 || spread <= 0) {
        return;
    }
    const int oy = spread / 3;
    if (r * 2 > w) {
        r = w / 2;
    }
    if (r * 2 > h) {
        r = h / 2;
    }
    const float cx = float(x) + float(w) * 0.5f, cy = float(y + oy) + float(h) * 0.5f;
    const float hx = float(w) * 0.5f - float(r), hy = float(h) * 0.5f - float(r);
    const int x0 = x - spread < 0 ? 0 : x - spread, x1 = x + w + spread > c.w ? c.w : x + w + spread;
    const int y0 = y + oy - spread < 0 ? 0 : y + oy - spread, y1 = y + oy + h + spread > c.h ? c.h : y + oy + h + spread;
    const float inv = 1.0f / float(spread);
    for (int yy = y0; yy < y1; yy++) {
        uint32_t *row = c.px + size_t(yy) * size_t(c.pitch);
        const float qy = std::fabs(float(yy) + 0.5f - cy) - hy;
        for (int xx = x0; xx < x1; xx++) {
            const float qx = std::fabs(float(xx) + 0.5f - cx) - hx;
            float d;
            if (qx > 0.0f && qy > 0.0f) {
                d = std::sqrt(qx * qx + qy * qy) - float(r);
            } else {
                d = (qx > qy ? qx : qy) - float(r);
            }
            if (d >= float(spread)) {
                continue;
            }
            const float t = d <= 0.0f ? 1.0f : 1.0f - d * inv;
            const uint32_t a = uint32_t(float(maxAlpha) * t * t);
            if (a != 0) {
                row[xx] = (row[xx] & 255) == 0 ? rgba(0, 0, 0, a) : over(row[xx], rgba(0, 0, 0, a));
            }
        }
    }
}

/// Puts a panel with an alpha channel on a screen at (x, y), clipped: opaque pixels are copied, soft ones blended.
inline void blitOver(const Canvas &dst, int x, int y, const Canvas &src)
{
    for (int j = 0; j < src.h; j++) {
        const int yy = y + j;
        if (yy < 0 || yy >= dst.h) {
            continue;
        }
        const uint32_t *from = src.px + size_t(j) * size_t(src.pitch);
        uint32_t *to         = dst.px + size_t(yy) * size_t(dst.pitch);
        for (int i = 0; i < src.w; i++) {
            const int xx = x + i;
            const uint32_t v = from[i];
            if (xx < 0 || xx >= dst.w || (v & 255) == 0) {
                continue;
            }
            to[xx] = (v & 255) == 255 ? v : over(to[xx], v);
        }
    }
}

// ---------------------------------------------------------------- icons

enum class Icon : uint8_t { None, Trash, Folder, Home, Close, Check };

/// Draws an icon inside a square of `s` pixels at (x, y), in one color.
inline void drawIcon(const Canvas &c, Icon icon, int x, int y, int s, uint32_t color)
{
    auto u = [&](int num) { return num * s / 20; }; // the icon is laid out on a 20 x 20 grid
    const int stroke = s / 8 < 2 ? 2 : s / 8;
    switch (icon) {
        case Icon::Trash:
            fillRoundRect(c, x + u(8), y + u(1), u(4), u(3), u(1), color);        // handle
            fillRoundRect(c, x + u(2), y + u(3), u(16), u(3), u(1), color);       // lid
            fillRoundRect(c, x + u(4), y + u(7), u(12), u(12), u(2), color);      // can
            break;
        case Icon::Folder:
            fillRoundRect(c, x + u(1), y + u(3), u(8), u(5), u(2), color);        // tab
            fillRoundRect(c, x + u(1), y + u(6), u(18), u(12), u(2), color);      // body
            break;
        case Icon::Home:
            drawLine(c, x + u(2), y + u(10), x + u(10), y + u(2), stroke, color); // roof
            drawLine(c, x + u(18), y + u(10), x + u(10), y + u(2), stroke, color);
            fillRoundRect(c, x + u(4), y + u(10), u(12), u(8), u(1), color);      // walls
            break;
        case Icon::Close:
            drawLine(c, x + u(4), y + u(4), x + u(16), y + u(16), stroke, color);
            drawLine(c, x + u(16), y + u(4), x + u(4), y + u(16), stroke, color);
            break;
        case Icon::Check:
            drawLine(c, x + u(3), y + u(10), x + u(8), y + u(15), stroke, color);
            drawLine(c, x + u(8), y + u(15), x + u(17), y + u(5), stroke, color);
            break;
        case Icon::None:
            break;
    }
}

/// A small triangle pointing right: the marker of the selected row (focus that does not rely on color alone).
inline void drawPointer(const Canvas &c, int x, int y, int s, uint32_t color)
{
    for (int j = 0; j < s; j++) {
        const int half = j < s / 2 ? j : s - 1 - j;
        fillRect(c, x, y + j, half + 1 > s / 2 ? s / 2 : half + 1, 1, color);
    }
}

/// A small triangle pointing up or down: "more rows above / below" in a list that scrolls.
inline void drawCaret(const Canvas &c, int x, int y, int s, bool up, uint32_t color)
{
    for (int j = 0; j < s / 2 + 1; j++) {
        const int w = up ? j * 2 + 1 : (s / 2 - j) * 2 + 1;
        fillRect(c, x + s / 2 - w / 2, y + j, w, 1, color);
    }
}

// ---------------------------------------------------------------- text layout

/// Breaks UTF-8 text into lines no wider than `maxW` (a measuring function says how wide a piece is), at spaces when
/// it can and between characters when a word is too long. More than `maxLines` lines are folded into the last one,
/// which the caller then cuts with "...".
template <class Width>
std::vector<std::string> wrapText(const std::string &text, int maxW, size_t maxLines, Width width)
{
    std::vector<std::string> lines;
    std::string cur;
    long lastSpace = -1; // byte index of the last space in `cur`
    const char *p = text.c_str();
    while (*p != '\0') {
        const char *start = p;
        const uint32_t cp = nextCodepoint(p);
        if (cp == 0) {
            break;
        }
        const std::string piece(start, size_t(p - start));
        if (cp == ' ' && cur.empty()) {
            continue; // no space at the start of a line
        }
        if (cp == ' ') {
            lastSpace = long(cur.size());
        }
        cur += piece;
        if (width(cur) <= maxW) {
            continue;
        }
        if (lastSpace >= 0) {
            lines.push_back(cur.substr(0, size_t(lastSpace)));
            cur       = cur.substr(size_t(lastSpace) + 1);
            lastSpace = -1;
            for (size_t i = 0; i < cur.size(); i++) {
                if (cur[i] == ' ') {
                    lastSpace = long(i);
                }
            }
        } else if (cur.size() > piece.size()) {
            cur.resize(cur.size() - piece.size());
            lines.push_back(cur);
            cur = piece;
        }
        // else: one character wider than the line: keep it alone
    }
    if (!cur.empty() || lines.empty()) {
        lines.push_back(cur);
    }
    while (lines.size() > maxLines && maxLines > 0) {
        lines[maxLines - 1] += " " + lines[maxLines];
        lines.erase(lines.begin() + long(maxLines));
    }
    return lines;
}

// ---------------------------------------------------------------- the look of the panel

/// Sizes of the panel for a screen, all from the font size so the TV and the GamePad share one design.
struct Look {
    int fontPx = 0;  ///< Rows and messages.
    int headPx = 0;  ///< The title.
    int hintPx = 0;  ///< The hint at the bottom.
    int pad    = 0;  ///< Inside the panel, and between its parts.
    int rowH   = 0;  ///< One row: a target big enough to read from the couch.
    int radius = 0;  ///< Panel corners; rows use a smaller one.
    int shadow = 0;  ///< Room the soft shadow needs around the panel.
    int panelW = 0;  ///< Panel width without the shadow.
    int iconPx = 0;
};

inline Look lookFor(int screenW, int screenH)
{
    Look l;
    l.fontPx = screenH / 24 < 14 ? 14 : screenH / 24;
    l.headPx = l.fontPx * 9 / 8;
    l.hintPx = l.fontPx * 4 / 5 < 12 ? 12 : l.fontPx * 4 / 5;
    l.pad    = l.fontPx * 7 / 10 < 8 ? 8 : l.fontPx * 7 / 10;
    l.rowH   = l.fontPx * 2;
    l.radius = l.fontPx * 7 / 10;
    l.shadow = l.fontPx * 3 / 5 < 8 ? 8 : l.fontPx * 3 / 5;
    l.iconPx = l.fontPx * 6 / 5;
    l.panelW = screenW >= 1000 ? screenW * 11 / 20 : screenW * 17 / 20;
    return l;
}

} // namespace wc
