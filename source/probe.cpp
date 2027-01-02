// Developer probe: where does the Wii U Menu keep the id of the focused icon?
//
// The user puts the cursor on icon 1 and triggers the probe, on icon 2 and triggers it, on icon 1 again and
// triggers it a third time. Each trigger scans the Menu's memory for the ids of the titles in the layout file.
// A place that holds icon 1's id, then icon 2's, then icon 1's again follows the focus. The result goes to the log:
// those places, the words around them and the words of the Menu's global data that point close before them,
// which is the way to find them again without scanning.
#include <coreinit/memorymap.h>

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstring>

#include "platform.h"

namespace wc::probe {

namespace {

constexpr uint32_t kScanStart = 0x10000000;
constexpr uint32_t kScanEnd   = 0x50000000;
constexpr uint32_t kPage      = 0x1000;
constexpr uint32_t kDataStart = 0x100f2dc0; // the Menu's .data and .bss (from men.rpx)
constexpr uint32_t kDataEnd   = 0x1016a908;
constexpr uint64_t kScramble  = 0xA5A5A5A5A5A5A5A5ULL; // keeps our own tables from matching the scan
constexpr size_t kMaxHits     = 400000;

struct Hit {
    uint32_t addr;
    uint64_t id; // scrambled
};

std::vector<uint64_t> sIds; // scrambled, sorted
std::vector<Hit> sSnap[3];
int sTaken = 0;
std::vector<uint32_t> sHolders; // the places that followed the focus, kept to read again (a folder, a game)

bool known(uint64_t id)
{
    return std::binary_search(sIds.begin(), sIds.end(), id ^ kScramble);
}

/// Every place in the Menu's memory that holds one of the layout's ids.
std::vector<Hit> scan()
{
    std::vector<Hit> hits;
    for (uint64_t page = kScanStart; page < kScanEnd; page += kPage) {
        if (!OSIsAddressValid(uint32_t(page))) {
            continue;
        }
        const auto *w = reinterpret_cast<const volatile uint32_t *>(page);
        for (uint32_t i = 0; i + 1 < kPage / 4; i++) { // the last word of a page is left out: its pair may be unmapped
            const uint32_t hi = w[i];
            if ((hi & 0xFFFFFF00u) != 0x00050000u) {
                continue;
            }
            const uint64_t id = (uint64_t(hi) << 32) | w[i + 1];
            if (known(id) && hits.size() < kMaxHits) {
                hits.push_back({uint32_t(page) + i * 4, id ^ kScramble});
            }
        }
    }
    return hits;
}

const Hit *find(const std::vector<Hit> &v, uint32_t addr)
{
    const auto it = std::lower_bound(v.begin(), v.end(), addr, [](const Hit &h, uint32_t a) { return h.addr < a; });
    return it != v.end() && it->addr == addr ? &*it : nullptr;
}

void report()
{
    int shown = 0;
    sHolders.clear();
    for (const Hit &h1 : sSnap[0]) {
        const Hit *h2 = find(sSnap[1], h1.addr);
        const Hit *h3 = find(sSnap[2], h1.addr);
        if (h2 == nullptr || h3 == nullptr || h2->id == h1.id || h3->id != h1.id) {
            continue;
        }
        const uint64_t a = h1.id ^ kScramble, b = h2->id ^ kScramble;
        logf("probe: FOCUS %08X holds %016" PRIX64 " then %016" PRIX64 " then %016" PRIX64, h1.addr, a, b, a);
        sHolders.push_back(h1.addr);
        const auto *w = reinterpret_cast<const volatile uint32_t *>(h1.addr & ~3u);
        char line[160];
        for (int row = -8; row < 12; row += 4) { // words around it, 4 per line
            int n = 0;
            for (int k = 0; k < 4; k++) {
                const uint32_t at = h1.addr + uint32_t((row + k) * 4);
                n += std::snprintf(line + n, sizeof line - size_t(n), OSIsAddressValid(at) ? "%08X " : "???????? ", OSIsAddressValid(at) ? w[row + k] : 0u);
            }
            logf("probe:   %08X: %s", h1.addr + uint32_t(row * 4), line);
        }
        // Global words that point shortly before the place: the objects that hold it.
        int parents = 0;
        for (uint32_t g = kDataStart; g < kDataEnd && parents < 8; g += 4) {
            const uint32_t p = *reinterpret_cast<const volatile uint32_t *>(g);
            if (p + 0x1000 >= h1.addr && p <= h1.addr && p >= kScanStart) {
                logf("probe:   global %08X -> %08X (+%X to the id)", g, p, h1.addr - p);
                parents++;
            }
        }
        if (++shown >= 24) {
            break;
        }
    }
    logf("probe: %d place(s) follow the focus (snapshots: %zu, %zu, %zu hits)", shown, sSnap[0].size(), sSnap[1].size(), sSnap[2].size());
}

} // namespace

/// After a report, every press only reads the places that followed the focus again and logs what they hold: put the
/// cursor on a folder, on a game, on a game in a folder, and press Y to see how each looks.
static void readHolders()
{
    for (uint32_t addr : sHolders) {
        if (!OSIsAddressValid(addr) || !OSIsAddressValid(addr + 7)) {
            logf("probe: holder %08X is no longer mapped", addr);
            continue;
        }
        const auto *w = reinterpret_cast<const volatile uint32_t *>(addr & ~3u);
        logf("probe: holder %08X now holds %08X %08X (before: %08X %08X, after: %08X %08X)", addr, w[0], w[1], w[-2], w[-1], w[2], w[3]);
    }
}

void trigger(const std::vector<uint64_t> &layoutIds)
{
    if (!sHolders.empty()) {
        logf("probe: reading the %zu holder(s) again", sHolders.size());
        readHolders();
        return;
    }
    if (sTaken == 0) {
        sIds.clear();
        for (uint64_t id : layoutIds) {
            sIds.push_back(id ^ kScramble);
        }
        std::sort(sIds.begin(), sIds.end());
    }
    sSnap[sTaken] = scan();
    logf("probe: snapshot %d has %zu hits", sTaken + 1, sSnap[sTaken].size());
    if (++sTaken == 3) {
        report();
        sTaken = 0;
        for (auto &v : sSnap) {
            v.clear();
            v.shrink_to_fit();
        }
    }
}

int taken()
{
    return sTaken;
}

} // namespace wc::probe
