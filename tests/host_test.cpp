// Host test for the plugin's logic: layout editing, title handling, text table, menu flow.
// Build and run with tests/run.sh (or: c++ -std=c++20 -Isource tests/host_test.cpp && ./a.out).
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../source/draw.h"
#include "../source/flow.h"
#include "../source/i18n.h"
#include "../source/layout.h"
#include "../source/title.h"

using namespace wc;

static int gChecks = 0;
#define CHECK(cond)                                                                   \
    do {                                                                              \
        gChecks++;                                                                    \
        if (!(cond)) {                                                                \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            std::exit(1);                                                             \
        }                                                                             \
    } while (0)

// ------------------------------------------------------------------ layout fixture

static void put32(std::vector<uint8_t> &b, size_t at, uint32_t v)
{
    b[at] = uint8_t(v >> 24);
    b[at + 1] = uint8_t(v >> 16);
    b[at + 2] = uint8_t(v >> 8);
    b[at + 3] = uint8_t(v);
}

static void put(std::vector<uint8_t> &b, size_t at, uint64_t id, uint32_t type)
{
    put32(b, at, uint32_t(id >> 32));
    put32(b, at + 4, uint32_t(id));
    put32(b, at + 8, type);
    put32(b, at + 12, 0);
}

static size_t homeAt(size_t slot, bool usb) { return (usb ? kHomeUsbBase : 0) + slot * kEntrySize; }
static size_t folderAt(int n, size_t slot, bool usb)
{
    return kFolderBase + size_t(n - 1) * kFolderStride + (usb ? kFolderSlots * kEntrySize : 0) + slot * kEntrySize;
}

static void setName(std::vector<uint8_t> &b, int n, const char *ascii)
{
    const size_t info = kFolderBase + size_t(n - 1) * kFolderStride + kFolderInfo;
    for (size_t i = 0; ascii[i] != '\0'; i++) {
        b[info + i * 2 + 1] = uint8_t(ascii[i]);
    }
}

/// Three folders. Home: game A (nand), game B (usb), folder 1, folder 2 (named "Mario"), folder 3 (full).
/// Folder 1 holds C (nand). Folder 3 has all 60 positions taken.
static std::vector<uint8_t> fixture()
{
    std::vector<uint8_t> b(kFolderBase + 3 * kFolderStride, 0);
    for (size_t s = 0; s < kHomeSlots; s++) {
        put(b, homeAt(s, false), 0, kEmptyNand);
        put(b, homeAt(s, true), 0, kEmptyUsb);
    }
    for (int f = 1; f <= 3; f++) {
        for (size_t s = 0; s < kFolderSlots; s++) {
            put(b, folderAt(f, s, false), 0, kEmptyNand);
            put(b, folderAt(f, s, true), 0, kEmptyUsb);
        }
    }
    put(b, homeAt(0, false), 0x000500001010A000ULL, 0x1);
    put(b, homeAt(1, true), 0x000500001010B000ULL, 0x2);
    put(b, homeAt(2, false), 1, kFolderType);
    put(b, homeAt(3, false), 2, kFolderType);
    put(b, homeAt(4, false), 3, kFolderType);
    put(b, folderAt(1, 0, false), 0x000500001010C000ULL, 0x1);
    for (size_t s = 0; s < kFolderSlots; s++) {
        put(b, folderAt(3, s, false), 0x0005000020000000ULL + s, 0x1);
    }
    setName(b, 2, "Mario");
    return b;
}

static size_t diffBytes(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b)
{
    size_t n = 0;
    for (size_t i = 0; i < a.size(); i++) {
        n += a[i] != b[i];
    }
    return n;
}

static void testLayout()
{
    CHECK(!Layout::parse(std::vector<uint8_t>(100)));
    CHECK(!Layout::parse(std::vector<uint8_t>(kFolderBase + 5)));
    auto parsed = Layout::parse(fixture());
    CHECK(parsed);
    Layout l = *parsed;

    const auto folders = l.folders();
    CHECK(folders.size() == 3);
    CHECK(folders[0].number == 1 && folders[0].used == 1 && folders[0].name.empty() && !folders[0].full);
    CHECK(folders[1].number == 2 && folders[1].name == "Mario" && folders[1].used == 0);
    CHECK(folders[2].number == 3 && folders[2].full);

    // a damaged file with absurd folder numbers on the Home must not be followed
    {
        std::vector<uint8_t> bad = fixture();
        put(bad, homeAt(10, false), 0x80000000u, kFolderType);
        put(bad, homeAt(11, false), 0xFFFFFFFFu, kFolderType);
        put(bad, homeAt(12, true), 4, kFolderType); // one past the last folder
        put(bad, homeAt(13, false), 0, kFolderType); // zero
        put32(bad, homeAt(14, false), 0xFFFFFFFFu);
        put32(bad, homeAt(14, false) + 4, 0xFFFFFFFFu);
        put32(bad, homeAt(14, false) + 8, kFolderType);
        Layout hostile = *Layout::parse(bad);
        CHECK(hostile.folders().size() == 3); // only the three real ones
        CHECK(hostile.move(0x000500001010A000ULL, 2) == MoveResult::Ok);
        CHECK(hostile.move(0x000500001010A000ULL, -1) == MoveResult::BadFolder);
        CHECK(hostile.move(0x000500001010A000ULL, 0x7FFFFFFF) == MoveResult::BadFolder);
    }

    const std::vector<uint64_t> all = l.ids();
    CHECK(all.size() >= 3 + 60); // A, B, C and the 60 of the full folder
    CHECK(std::is_sorted(all.begin(), all.end()));
    CHECK(std::binary_search(all.begin(), all.end(), 0x000500001010A000ULL));
    CHECK(!std::binary_search(all.begin(), all.end(), uint64_t(1))); // a folder icon is not a title
    CHECK(l.find(0x000500001010A000ULL)->folder == 0);
    CHECK(l.find(0x000500001010B000ULL)->usb);
    CHECK(l.find(0x000500001010C000ULL)->folder == 1);
    CHECK(!l.find(0x1234));
    CHECK(!l.find(1)); // a folder icon is not a title

    const std::vector<uint8_t> before = l.bytes();
    CHECK(l.move(0x000500001010A000ULL, 2) == MoveResult::Ok);
    CHECK(l.find(0x000500001010A000ULL)->folder == 2);
    CHECK(l.find(0x000500001010A000ULL)->slot == 0);
    CHECK(!l.find(0x000500001010A000ULL)->usb);
    CHECK(l.folders()[1].used == 1);
    // exactly two entries changed: the source (emptied) and the target (filled)
    CHECK(diffBytes(before, l.bytes()) <= 2 * kEntrySize);

    // the side (USB) and the type travel with the title
    CHECK(l.move(0x000500001010B000ULL, 2) == MoveResult::Ok);
    const Place b = *l.find(0x000500001010B000ULL);
    CHECK(b.folder == 2 && b.usb && b.slot == 1);
    CHECK(l.bytes()[folderAt(2, 1, true) + 11] == 0x2);

    // out of a folder to the Home: first free position
    CHECK(l.move(0x000500001010C000ULL, 0) == MoveResult::Ok);
    const Place c = *l.find(0x000500001010C000ULL);
    CHECK(c.folder == 0 && c.slot == 0 && !c.usb); // slot 0 was freed by A

    CHECK(l.move(0x000500001010C000ULL, 0) == MoveResult::AlreadyThere);
    CHECK(l.move(0x000500001010C000ULL, 3) == MoveResult::Full);
    CHECK(l.move(0x000500001010C000ULL, 9) == MoveResult::BadFolder);
    CHECK(l.move(0x1234, 1) == MoveResult::NotFound);

    // remove clears the position
    CHECK(l.remove(0x000500001010C000ULL));
    CHECK(!l.find(0x000500001010C000ULL));
    CHECK(!l.remove(0x000500001010C000ULL));
}

// ------------------------------------------------------------------ titles

static Target mk(uint64_t id, const char *path, const char *dev)
{
    Target t;
    t.id = id;
    std::strncpy(t.path, path, sizeof t.path - 1);
    std::strncpy(t.device, dev, sizeof t.device - 1);
    t.valid = true;
    return t;
}

static void testTitles()
{
    CHECK(classify(mk(0x000500001010A000ULL, "/vol/storage_mlc01/usr/title/00050000/1010a000", "mlc")) == Kind::Installed);
    CHECK(classify(mk(0x000500001010A000ULL, "/vol/storage_usb01/usr/title/00050000/1010a000", "usb")) == Kind::Installed);
    CHECK(classify(mk(0x000500021010A000ULL, "/vol/storage_mlc01/usr/title/00050002/1010a000", "mlc")) == Kind::Installed);
    CHECK(classify(mk(0x000500101004A000ULL, "/vol/storage_mlc01/sys/title/00050010/1004a000", "mlc")) == Kind::Protected);
    CHECK(classify(mk(0x0005001B10050000ULL, "/vol/storage_mlc01/sys/title/0005001b/10050000", "mlc")) == Kind::Protected);
    CHECK(classify(mk(0x000500301001A000ULL, "/vol/storage_mlc01/sys/title/00050030/1001a000", "mlc")) == Kind::Protected);
    CHECK(classify(mk(0x0005000F12345678ULL, "/custom/0005000F12345678", "mlc")) == Kind::Homebrew);
    CHECK(classify(mk(0x000500001010A000ULL, "/vol/storage_odd_content/x", "odd")) == Kind::Disc);
    // an "installed" id with a path outside the two title folders is never uninstalled
    CHECK(classify(mk(0x000500001010A000ULL, "/vol/storage_mlc01/sys/title/00050000/1010a000", "mlc")) == Kind::Unknown);
    CHECK(classify(mk(0x000500001010A000ULL, "/vol/storage_mlc01/usr/../sys/x", "mlc")) == Kind::Unknown);
    CHECK(classify(Target{}) == Kind::Unknown);
    // only the id is known (the selection hook): an installed kind of id is an installed title, a system one is protected
    Target idOnly;
    idOnly.id    = 0x000500021010A000ULL;
    idOnly.valid = true;
    CHECK(classify(idOnly) == Kind::Installed);
    idOnly.id = 0x000500101004A000ULL;
    CHECK(classify(idOnly) == Kind::Protected);
    idOnly.id = 0x0005000F00000001ULL;
    CHECK(classify(idOnly) == Kind::Homebrew);
    idOnly.id = 0x000500021010A000ULL;
    std::strncpy(idOnly.path, "/vol/storage_mlc01/sys/title/00050002/1010a000", sizeof idOnly.path - 1);
    CHECK(classify(idOnly) == Kind::Unknown); // a path outside the two title folders still refuses

    CHECK(homebrewHash("") == 0);
    CHECK(homebrewHash("a") == 97);
    CHECK(homebrewHash("ab") == 37 * 97 + 98);

    const std::vector<std::string> files = {"wiiu/apps/Foo/Foo.wuhb", "wiiu/apps/bar.rpx", "wiiu/apps/Baz/Baz.rpx"};
    const uint64_t id = (uint64_t(kHomebrewHi) << 32) | homebrewHash("wiiu/apps/bar.rpx");
    CHECK(findHomebrew(id, files) == "wiiu/apps/bar.rpx");
    CHECK(findHomebrew(id + 1, files).empty());
    CHECK(findHomebrew(0x000500001010A000ULL, files).empty()); // not a homebrew id

    // an app in its own folder: the folder goes
    RemovalPlan p = planRemoval("wiiu/apps/Foo/Foo.wuhb", {"Foo.wuhb"});
    CHECK(p.ok && p.wholeDir && p.dir == "wiiu/apps/Foo");
    // wuhb and rpx of the same app: still the folder
    p = planRemoval("wiiu/apps/Foo/Foo.wuhb", {"Foo.wuhb", "Foo.rpx"});
    CHECK(p.ok && p.wholeDir);
    // a folder shared with another app: only this app's files
    p = planRemoval("wiiu/apps/Pack/One.wuhb", {"One.wuhb", "Two.wuhb"});
    CHECK(p.ok && !p.wholeDir && p.files.size() == 2 && p.files[0] == "wiiu/apps/Pack/One.wuhb" && p.files[1] == "wiiu/apps/Pack/One.rpx");
    // straight in wiiu/apps: never a folder
    p = planRemoval("wiiu/apps/bar.rpx", {"bar.rpx"});
    CHECK(p.ok && !p.wholeDir && p.files[0] == "wiiu/apps/bar.wuhb" && p.files[1] == "wiiu/apps/bar.rpx");
    // refused
    CHECK(!planRemoval("wiiu/apps/../x.wuhb", {}).ok); // would resolve to wiiu/x.wuhb
    CHECK(!planRemoval("wiiu/apps/./x.wuhb", {}).ok);
    CHECK(!planRemoval("wiiu/apps/../../x.wuhb", {}).ok);
    CHECK(!planRemoval("wiiu/apps/Foo/../Foo.wuhb", {}).ok);
    CHECK(!planRemoval("wiiu/other/Foo.wuhb", {}).ok);
    CHECK(!planRemoval("wiiu/apps/Foo/Bar/Baz.wuhb", {}).ok);
    CHECK(!planRemoval("wiiu/apps/Foo/readme.txt", {}).ok);
    CHECK(!planRemoval("wiiu/apps//Foo.wuhb", {}).ok);
    CHECK(!planRemoval("/wiiu/apps/Foo.wuhb", {}).ok);
    CHECK(!planRemoval("wiiu/apps", {}).ok);
    CHECK(planRemoval("wiiu/apps/Foo/FOO.WUHB", {"FOO.WUHB"}).ok); // case-insensitive extension
}

static void testPaths()
{
    Target t = targetFromPath("/custom/0005000F12ABCDEF");
    CHECK(t.valid && t.id == 0x0005000F12ABCDEFULL && classify(t) == Kind::Homebrew);
    t = targetFromPath("/vol/storage_mlc01/usr/title/00050000/1010a000");
    CHECK(t.valid && t.id == 0x000500001010A000ULL && classify(t) == Kind::Installed && std::strcmp(t.device, "mlc") == 0);
    t = targetFromPath("/vol/storage_usb01/usr/title/00050002/1010A000");
    CHECK(t.valid && classify(t) == Kind::Installed && std::strcmp(t.device, "usb") == 0);
    t = targetFromPath("/vol/storage_mlc01/sys/title/00050010/1004a000");
    CHECK(t.valid && classify(t) == Kind::Protected);
    CHECK(!targetFromPath("").valid);
    CHECK(!targetFromPath("/custom/0005000F12ABCDE").valid);
    CHECK(!targetFromPath("/custom/0005000F12ABCDEFG").valid);
    CHECK(!targetFromPath("/custom/0005000F12ABCDEZ").valid);
    CHECK(!targetFromPath("/vol/storage_mlc01/usr/title/00050000/1010a00").valid);
    CHECK(!targetFromPath("/vol/storage_mlc01/usr/title/00050000/1010a000/x").valid);
    CHECK(!targetFromPath("/vol/external01/wiiu/apps/x.rpx").valid);
}

static void testDraw()
{
    uint32_t px[8 * 4] = {};
    Canvas c{px, 8, 4, 8};
    fillRect(c, -2, -2, 4, 3, rgba(1, 2, 3)); // clipped on the top-left
    CHECK(px[0] == rgba(1, 2, 3) && px[1] == rgba(1, 2, 3) && px[2] == 0);
    CHECK(px[8] == 0); // the rect spans y -2..0: only the first row is inside
    fillRect(c, 6, 3, 10, 10, rgba(9, 9, 9)); // clipped on the bottom-right
    CHECK(px[3 * 8 + 7] == rgba(9, 9, 9) && px[3 * 8 + 5] == 0);

    uint32_t bg[4] = {rgba(0, 0, 0), rgba(0, 0, 0), rgba(200, 100, 0), rgba(0, 0, 0)};
    Canvas g{bg, 4, 1, 4};
    const uint8_t mask[3] = {255, 128, 0};
    blendMask(g, 0, 0, mask, 3, 1, 3, rgba(255, 255, 255));
    CHECK(bg[0] == rgba(255, 255, 255));
    CHECK((bg[1] >> 24) == 128 && (bg[1] & 255) == 255);
    CHECK(bg[2] == rgba(200, 100, 0)); // zero coverage leaves the pixel alone
    blendMask(g, 3, 0, mask, 3, 1, 3, rgba(255, 255, 255)); // clipped on the right
    CHECK(bg[3] == rgba(255, 255, 255));
    blendMask(g, 0, 5, mask, 3, 1, 3, rgba(255, 255, 255)); // off screen: nothing, no crash

    uint32_t small[2 * 2] = {1, 2, 3, 4};
    Canvas s{small, 2, 2, 2};
    uint32_t big[3 * 3] = {};
    Canvas d{big, 3, 3, 3};
    blit(d, 2, 2, s); // only one pixel fits
    CHECK(big[8] == 1 && big[7] == 0);
    blit(d, -1, -1, s);
    CHECK(big[0] == 4);

    const char *u = "a\xC3\xA9\xE3\x81\x82\xF0\x9F\x98\x80";
    CHECK(nextCodepoint(u) == 'a' && nextCodepoint(u) == 0xE9 && nextCodepoint(u) == 0x3042 && nextCodepoint(u) == 0x1F600);
    CHECK(nextCodepoint(u) == 0 && *u == '\0');
    const char *bad = "\xC3(\xFF";
    CHECK(nextCodepoint(bad) == 0xFFFD && *bad == '(');
    CHECK(nextCodepoint(bad) == '(' && nextCodepoint(bad) == 0xFFFD && *bad == '\0');

    const Metrics m = metrics(1280, 720, 6);
    CHECK(m.fontPx == 30 && m.lineH == 48 && m.w == 704 && m.x == (1280 - m.w) / 2 && m.y == (720 - m.h) / 2);
    CHECK(m.h == m.pad * 2 + m.lineH * 6);
    const Metrics drc = metrics(854, 480, 6);
    CHECK(drc.fontPx == 20 && drc.h == 20 * 2 + 32 * 6);
    const Metrics tall = metrics(854, 480, 40); // never taller than the screen
    CHECK(tall.h <= 480 - tall.pad * 2 && tall.y >= 0);
    CHECK(metrics(100, 100, 1).fontPx == 12);
}

// ------------------------------------------------------------------ text

static int countOf(const char *s, const char *needle)
{
    int n = 0;
    for (const char *p = std::strstr(s, needle); p != nullptr; p = std::strstr(p + 1, needle)) {
        n++;
    }
    return n;
}

static void testText()
{
    for (int l = 0; l < int(Lang::Count); l++) {
        for (int s = 0; s < int(Str::Count); s++) {
            const char *t = kText[l][s];
            CHECK(t != nullptr && t[0] != '\0'); // every language has every string
            CHECK(std::strstr(t, "\xE2\x80\x94") == nullptr); // no em dash
        }
        CHECK(countOf(kText[l][int(Str::ConfirmInstalled)], "%s") == 1);
        CHECK(countOf(kText[l][int(Str::ConfirmHomebrew)], "%s") == 1);
        CHECK(countOf(kText[l][int(Str::ConfirmFolder)], "%s") == 1 && countOf(kText[l][int(Str::ConfirmFolder)], "%") == 1);
        CHECK(countOf(kText[l][int(Str::FolderBlocked)], "%") == 0);
        CHECK(countOf(kText[l][int(Str::FolderN)], "%d") == 1);
        CHECK(countOf(kText[l][int(Str::ConfirmInstalled)], "%") == 1);
        CHECK(countOf(kText[l][int(Str::FolderN)], "%") == 1);
    }
    CHECK(langFromConfig(0) == Lang::Ja && langFromConfig(1) == Lang::En && langFromConfig(9) == Lang::Pt);
    CHECK(langFromConfig(11) == Lang::Zht && langFromConfig(12) == Lang::En && langFromConfig(0xFFFFFFFF) == Lang::En);
    CHECK(fontFor(Lang::Zhs) == FontKind::Chinese && fontFor(Lang::Ko) == FontKind::Korean);
    CHECK(fontFor(Lang::Zht) == FontKind::Taiwanese && fontFor(Lang::Ru) == FontKind::Standard);
    CHECK(std::strcmp(tr(Lang::Pt, Str::Uninstall), "Desinstalar") == 0);
    CHECK(std::strcmp(tr(Lang::Count, Str::Uninstall), "Uninstall") == 0); // out of range falls back to English
}

// ------------------------------------------------------------------ flow

static Ui uiFor(const Target &t, const Layout *l) { return openUi(t, "Game", l); }

static void testMenu()
{
    const Target game = mk(0x000500001010A000ULL, "/vol/storage_mlc01/usr/title/00050000/1010a000", "mlc");
    Layout lay        = *Layout::parse(fixture());

    // an icon that could not be identified only says so
    Ui u = uiFor(Target{}, &lay);
    CHECK(u.page == Page::Message && u.fatal);
    CHECK(press(u, Btn::A) == Out::Close);

    // uninstall an installed title: Actions -> Confirm (No is the default) -> Yes
    u = uiFor(game, &lay);
    CHECK(u.page == Page::Actions && u.sel == 0);
    CHECK(press(u, Btn::A) == Out::None && u.page == Page::Confirm && u.sel == 1);
    CHECK(press(u, Btn::A) == Out::None && u.page == Page::Actions); // No goes back
    CHECK(press(u, Btn::A) == Out::None && u.page == Page::Confirm);
    CHECK(press(u, Btn::Up) == Out::None && u.sel == 0);
    CHECK(press(u, Btn::A) == Out::Uninstall && u.page == Page::Working);
    CHECK(press(u, Btn::A) == Out::None && u.page == Page::Working); // ignored while working
    finishUninstall(u, true);
    CHECK(u.page == Page::Message && u.message == Str::Done && u.fatal);
    CHECK(press(u, Btn::A) == Out::Close);

    // system titles and discs are refused with a reason, not closed
    Ui sys = uiFor(mk(0x000500101004A000ULL, "/vol/storage_mlc01/sys/title/00050010/1004a000", "mlc"), &lay);
    CHECK(press(sys, Btn::A) == Out::None && sys.page == Page::Message && sys.message == Str::Protected && !sys.fatal);
    CHECK(press(sys, Btn::A) == Out::None && sys.page == Page::Actions);

    // move: Actions -> Folders -> pick
    u = uiFor(game, &lay);
    CHECK(u.found && u.inFolder == 0 && u.folders.size() == 3);
    CHECK(press(u, Btn::Down) == Out::None && u.sel == 1);
    CHECK(press(u, Btn::A) == Out::None && u.page == Page::Folders && u.sel == 0);
    CHECK(choices(u).size() == 3);
    CHECK(press(u, Btn::B) == Out::None && u.page == Page::Actions && u.sel == 1);
    press(u, Btn::A);
    press(u, Btn::Down); // folder 2
    CHECK(press(u, Btn::A) == Out::Move && u.moveTo == 2 && u.page == Page::Working);

    // a full folder is refused
    u = uiFor(game, &lay);
    press(u, Btn::Down);
    press(u, Btn::A);
    press(u, Btn::Down);
    press(u, Btn::Down);
    CHECK(press(u, Btn::A) == Out::None && u.page == Page::Message && u.message == Str::FolderFull);

    // from a folder, the Home is offered first
    Ui inF = uiFor(mk(0x000500001010C000ULL, "/vol/storage_mlc01/usr/title/00050000/1010c000", "mlc"), &lay);
    CHECK(inF.inFolder == 1);
    const auto ch = choices(inF);
    CHECK(ch.size() == 3 && ch[0].number == 0 && ch[1].number == 2 && ch[2].number == 3);
    press(inF, Btn::Down);
    press(inF, Btn::A);
    CHECK(press(inF, Btn::A) == Out::Move && inF.moveTo == 0);

    // no layout: move says so
    Ui nl = uiFor(game, nullptr);
    press(nl, Btn::Down);
    CHECK(press(nl, Btn::A) == Out::None && nl.message == Str::NoLayout);
    // an icon missing from the layout: same
    Ui miss = uiFor(mk(0x0005000099999999ULL, "/vol/storage_mlc01/usr/title/00050000/99999999", "mlc"), &lay);
    press(miss, Btn::Down);
    press(miss, Btn::A);
    CHECK(miss.message == Str::NoLayout);

    // Cancel and B close
    u = uiFor(game, &lay);
    CHECK(press(u, Btn::B) == Out::Close);
    u = uiFor(game, &lay);
    press(u, Btn::Up); // wraps to Cancel
    CHECK(u.sel == 2 && press(u, Btn::A) == Out::Close);

    // the screen text
    Screen s = buildScreen(uiFor(game, &lay), Lang::Pt);
    CHECK(s.header == "Game" && s.lines.size() == 3 && s.lines[0] == "Desinstalar" && s.sel == 0);
    u = uiFor(game, &lay);
    press(u, Btn::A);
    s = buildScreen(u, Lang::En);
    CHECK(s.header == "Uninstall Game?" && s.lines[0] == "Yes" && s.sel == 1);
    Ui hb = uiFor(mk(0x0005000F00000001ULL, "/custom/0005000F00000001", "mlc"), &lay);
    press(hb, Btn::A);
    CHECK(buildScreen(hb, Lang::En).header == "Delete Game from the SD card?");
    u = uiFor(game, &lay);
    press(u, Btn::Down);
    press(u, Btn::A);
    s = buildScreen(u, Lang::En);
    CHECK(s.lines.size() == 3 && s.lines[0] == "Folder 1  1/60" && s.lines[1] == "Mario  0/60");
    CHECK(s.hint == "A: OK    B: Back");
    const uint32_t rev = u.rev;
    press(u, Btn::Down);
    CHECK(u.rev != rev);
}

static void testFolder()
{
    const Target inA = mk(0x000500001010C000ULL, "", "");
    Layout lay       = *Layout::parse(fixture());

    // what a folder holds
    CHECK(lay.folderIds(1).size() == 1 && lay.folderIds(1)[0] == 0x000500001010C000ULL);
    CHECK(lay.folderIds(2).empty() && lay.folderIds(3).size() == kFolderSlots);
    CHECK(lay.folderIds(0).empty() && lay.folderIds(4).empty() && lay.folderIds(-1).empty());

    // deleting a folder: the icon, the positions and the name go; the other folders keep their numbers
    Layout gone = lay;
    CHECK(!gone.removeFolder(0) && !gone.removeFolder(4) && !gone.removeFolder(-2));
    CHECK(gone.removeFolder(1));
    CHECK(!gone.find(0x000500001010C000ULL) && gone.folderIds(1).empty());
    const auto left = gone.folders();
    CHECK(left.size() == 2 && left[0].number == 2 && left[0].name == "Mario" && left[1].number == 3 && left[1].used == 60);
    CHECK(gone.find(0x000500001010A000ULL) && gone.find(0x000500001010B000ULL));
    CHECK(!gone.removeFolder(1)); // no icon any more
    CHECK(gone.bytes().size() == lay.bytes().size());
    // a layout that is not touched by removeFolder on a bad number stays identical
    Layout same = lay;
    same.removeFolder(7);
    CHECK(same.bytes() == lay.bytes());
    // deleting the named folder wipes the name
    Layout named = *Layout::parse(fixture());
    CHECK(named.move(0x000500001010A000ULL, 2) == MoveResult::Ok);
    CHECK(named.removeFolder(2) && !named.find(0x000500001010A000ULL));
    for (const FolderRef &f : named.folders()) {
        CHECK(f.number != 2);
    }

    // the menu of a folder: Confirm with No as the default, then the folder is uninstalled
    Ui u = openFolderUi(inA, &lay);
    CHECK(u.folderMode && u.page == Page::Confirm && u.sel == 1 && u.folderNo == 1 && u.items.size() == 1);
    Screen sc = buildScreen(u, Lang::En);
    CHECK(sc.header == "Uninstall everything in Folder 1 (1) and delete the folder?" && sc.lines.size() == 2);
    CHECK(press(u, Btn::B) == Out::Close);
    u = openFolderUi(inA, &lay);
    CHECK(press(u, Btn::A) == Out::Close); // No
    u = openFolderUi(inA, &lay);
    CHECK(press(u, Btn::Up) == Out::None && u.sel == 0);
    CHECK(press(u, Btn::A) == Out::UninstallFolder && u.page == Page::Working);
    CHECK(press(u, Btn::A) == Out::None && u.page == Page::Working);
    finishUninstall(u, true);
    CHECK(u.page == Page::Message && u.message == Str::Done && u.fatal);

    // a named folder shows its name
    Layout two = *Layout::parse(fixture());
    two.move(0x000500001010A000ULL, 2);
    Ui n = openFolderUi(mk(0x000500001010A000ULL, "", ""), &two);
    CHECK(buildScreen(n, Lang::Pt).header == "Desinstalar tudo em Mario (1) e apagar a pasta?");

    // an icon outside every folder, an unknown one and a missing layout are never offered a folder menu
    Ui home = openFolderUi(mk(0x000500001010A000ULL, "", ""), &lay);
    CHECK(home.page == Page::Message && home.message == Str::Unknown && home.fatal && home.items.empty());
    Ui nobody = openFolderUi(Target{}, &lay);
    CHECK(nobody.page == Page::Message && nobody.message == Str::Unknown && nobody.fatal);
    Ui nolay = openFolderUi(inA, nullptr);
    CHECK(nolay.page == Page::Message && nolay.message == Str::NoLayout && nolay.fatal);
    Ui missing = openFolderUi(mk(0x0005000099999999ULL, "", ""), &lay);
    CHECK(missing.message == Str::Unknown);

    // a folder with system software or a disc in it cannot be emptied, so it is left alone
    std::vector<uint8_t> raw = fixture();
    put(raw, folderAt(1, 1, false), 0x000500101004A000ULL, 0x1);
    Layout mixed = *Layout::parse(raw);
    Ui blocked   = openFolderUi(inA, &mixed);
    CHECK(blocked.page == Page::Message && blocked.message == Str::FolderBlocked && blocked.fatal);
    CHECK(press(blocked, Btn::A) == Out::Close);
}

static void testInput()
{
    // Y: a fresh press is reported once, Y is hidden from the Menu, and a repeat within 300 ms is not new
    YGate g;
    uint32_t hold = 0x8, trig = 0x8, rel = 0;
    CHECK(g.feed(1000, 0x8, hold, trig, rel));
    CHECK(hold == 0 && trig == 0);
    hold = 0x8;
    trig = 0x8;
    CHECK(!g.feed(1100, 0x8, hold, trig, rel)); // the same press seen again
    CHECK(hold == 0 && trig == 0);
    hold = 0x8 | 0x1;
    trig = 0;
    CHECK(!g.feed(1200, 0x8, hold, trig, rel));
    CHECK(hold == 0x1); // other buttons pass
    hold = 0;
    rel  = 0x8;
    CHECK(!g.feed(1300, 0x8, hold, trig, rel));
    CHECK(rel == 0 && !g.latched);
    hold = 0x1;
    trig = 0x1;
    rel  = 0x1;
    CHECK(!g.feed(1400, 0x8, hold, trig, rel));
    CHECK(hold == 0x1 && trig == 0x1 && rel == 0x1); // untouched once released
    trig = 0x8;
    hold = 0x8;
    CHECK(g.feed(2000, 0x8, hold, trig, rel)); // a later press is new

    // menu navigation counts a press once, per button
    Nav nav;
    CHECK(nav.accept(Btn::Down, 1000) && !nav.accept(Btn::Down, 1100) && nav.accept(Btn::A, 1100));
    CHECK(nav.accept(Btn::Down, 1250) && !nav.accept(Btn::None, 5000));

    // the injected A: trigger, holds, release, then nothing
    Injector inj;
    CHECK(!inj.active() && inj.next() == Injector::Out::None);
    inj.start();
    CHECK(inj.next() == Injector::Out::Trigger);
    int holds = 0;
    Injector::Out o;
    while ((o = inj.next()) == Injector::Out::Hold) {
        holds++;
    }
    CHECK(holds == Injector::kHoldSamples && o == Injector::Out::Release);
    CHECK(!inj.active() && inj.next() == Injector::Out::None);
    uint32_t h = 0, t = 0, r = 0;
    applyInjected(Injector::Out::Trigger, 0x1, h, t, r);
    CHECK(h == 1 && t == 1 && r == 0);
    t = 0;
    applyInjected(Injector::Out::Hold, 0x1, h, t, r);
    CHECK(h == 1 && t == 0);
    applyInjected(Injector::Out::Release, 0x1, h, t, r);
    CHECK(h == 0 && r == 1);
}

static void testSession()
{
    const Target game = mk(0x000500001010A000ULL, "/vol/storage_mlc01/usr/title/00050000/1010a000", "mlc");
    Session s;
    CHECK(s.phase() == Phase::Idle);
    CHECK(!s.intercept(nullptr)); // an ordinary launch passes through

    // Y -> A reveals the title at the launch check -> the launch is swallowed -> the Menu restarts
    CHECK(s.arm(100));
    CHECK(!s.arm(150)); // busy
    s.capture(game);
    CHECK(s.intercept(nullptr));
    CHECK(s.phase() == Phase::Bouncing && s.op() == Op::Show && s.target().id == game.id);
    CHECK(!s.intercept(nullptr)); // only the first launch
    CHECK(s.onStart(true) == Op::Show);
    CHECK(s.phase() == Phase::Overlay);
    s.close();
    CHECK(s.phase() == Phase::Idle);

    // the Menu names the selected title at once: the menu opens in place, no restart
    CHECK(!s.openNow(game)); // not while idle
    CHECK(s.arm(150));
    CHECK(s.openNow(game));
    CHECK(s.phase() == Phase::Overlay && s.target().id == game.id && s.op() == Op::None);
    s.close();
    CHECK(s.phase() == Phase::Idle);

    // a launch that only names a title (no check seen) still works
    CHECK(s.arm(200));
    CHECK(s.intercept(&game) && s.target().id == game.id);
    CHECK(s.onStart(true) == Op::Show);
    s.close();

    // a restart that never comes does not leave the plugin stuck
    CHECK(s.arm(100));
    s.capture(game);
    CHECK(s.intercept(nullptr, 1000));
    s.tick(1000 + Session::kBounceMs - 1);
    CHECK(s.phase() == Phase::Bouncing);
    s.tick(1000 + Session::kBounceMs);
    CHECK(s.phase() == Phase::Idle && s.op() == Op::None);
    CHECK(s.arm(20000)); // Y works again
    s.close();

    // nothing after the first A (a folder opened, or an empty position): one more A goes to the first icon inside
    CHECK(s.arm(500));
    CHECK(!s.folderMode());
    s.tick(500 + Session::kArmMs - 1);
    CHECK(s.phase() == Phase::Arming && !s.takeSecondPress());
    s.tick(500 + Session::kArmMs);
    CHECK(s.phase() == Phase::Arming && s.takeSecondPress() && !s.takeSecondPress() && s.folderMode());
    s.tick(500 + 2 * Session::kArmMs - 1);
    CHECK(s.phase() == Phase::Arming);
    s.capture(game); // the launch check of the icon inside the folder
    CHECK(s.intercept(nullptr, 9000));
    CHECK(s.folderMode() && s.op() == Op::Show && s.target().id == game.id);
    CHECK(s.onStart(true) == Op::Show && s.folderMode());
    s.close();
    CHECK(s.arm(20000) && !s.folderMode()); // the next Y starts from scratch
    s.close();

    // the second A reveals nothing either (an empty folder or position): give up for good
    CHECK(s.arm(1000));
    s.tick(1000 + Session::kArmMs);
    CHECK(s.takeSecondPress());
    s.tick(1000 + 2 * Session::kArmMs - 1);
    CHECK(s.phase() == Phase::Arming);
    s.tick(1000 + 2 * Session::kArmMs);
    CHECK(s.phase() == Phase::Idle && !s.takeSecondPress());

    // a folder's clean-up is applied at the next Menu start, once
    CHECK(s.arm(3000));
    s.capture(game);
    s.intercept(nullptr);
    s.onStart(true);
    s.request(Op::PruneFolder, 1);
    CHECK(s.phase() == Phase::Bouncing && s.folder() == 1);
    CHECK(s.onStart(true) == Op::PruneFolder && s.phase() == Phase::Idle);

    // a move asked from the overlay is applied at the next Menu start, once
    CHECK(s.arm(5000));
    s.capture(game);
    s.intercept(nullptr);
    s.onStart(true);
    s.request(Op::Move, 2);
    CHECK(s.phase() == Phase::Bouncing && s.folder() == 2);
    CHECK(s.onStart(true) == Op::Move);
    CHECK(s.phase() == Phase::Idle);
    CHECK(s.onStart(true) == Op::None);

    // the first capture wins; a restart into another title drops the request
    CHECK(s.arm(6000));
    s.capture(game);
    s.capture(mk(1, "/x", "mlc"));
    CHECK(s.target().id == game.id);
    s.intercept(nullptr);
    CHECK(s.onStart(false) == Op::None && s.phase() == Phase::Idle && s.op() == Op::None);
}

int main()
{
    testLayout();
    testTitles();
    testPaths();
    testDraw();
    testText();
    testMenu();
    testFolder();
    testInput();
    testSession();
    std::printf("ok: %d checks\n", gChecks);
    return 0;
}
