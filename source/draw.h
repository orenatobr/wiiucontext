// Pixel helpers and panel geometry for the overlay. Pure, no console or font calls.
#pragma once

#include <cstddef>
#include <cstdint>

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

/// Where the panel goes on a screen of the given size.
struct Metrics {
    int fontPx = 0;
    int lineH  = 0;
    int pad    = 0;
    int x = 0, y = 0, w = 0, h = 0;
};

/// `lines` is the number of text rows: header, entries and hint.
inline Metrics metrics(int screenW, int screenH, int lines)
{
    Metrics m;
    m.fontPx = screenH / 24 < 12 ? 12 : screenH / 24;
    m.lineH  = m.fontPx * 8 / 5;
    m.pad    = m.fontPx;
    m.w      = screenW * 11 / 20;
    m.h      = m.pad * 2 + m.lineH * lines;
    if (m.h > screenH - m.pad * 2) {
        m.h = screenH - m.pad * 2;
    }
    m.x = (screenW - m.w) / 2;
    m.y = (screenH - m.h) / 2;
    return m;
}

} // namespace wc
