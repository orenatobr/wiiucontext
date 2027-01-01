// What an icon is, and how to get rid of it. Pure logic, no console calls.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace wc {

/// The title behind the focused icon, as the Menu passes it to its launch check
/// (an MCPTitleListType: id, path, device).
struct Target {
    uint64_t id = 0;
    char path[64]   = {};
    char device[12] = {};
    bool valid      = false; ///< False when the icon could not be identified.
};

enum class Kind {
    Homebrew,  ///< A .wuhb or .rpx listed by Homebrew on Menu (id 0005000F...), removed from the SD card.
    Installed, ///< An installed title: game, forwarder, WUP install, Virtual Console, demo (mlc or usb).
    Protected, ///< System software: never removed.
    Disc,      ///< A disc: nothing to uninstall.
    Unknown
};

constexpr uint32_t kHomebrewHi = 0x0005000F;

inline bool startsWith(const char *s, const char *prefix)
{
    return std::strncmp(s, prefix, std::strlen(prefix)) == 0;
}

/// True for the only two places an installed title lives.
inline bool isTitlePath(const char *path)
{
    return startsWith(path, "/vol/storage_mlc01/usr/title/") || startsWith(path, "/vol/storage_usb01/usr/title/");
}

inline Kind classify(const Target &t)
{
    if (!t.valid) {
        return Kind::Unknown;
    }
    const uint32_t hi = uint32_t(t.id >> 32);
    if (hi == kHomebrewHi) {
        return Kind::Homebrew;
    }
    if (startsWith(t.path, "/vol/storage_odd") || std::strcmp(t.device, "odd") == 0) {
        return Kind::Disc;
    }
    // 00050000: eShop and installed apps, forwarders, WUP installs. 00050002: demos and Virtual Console.
    // The path may be empty when only the id is known: it is looked up through MCP when the uninstall starts.
    if ((hi == 0x00050000 || hi == 0x00050002) && (isTitlePath(t.path) || t.path[0] == '\0')) {
        return Kind::Installed;
    }
    // 00050010 system apps, 0005001B system data, 00050030 applets, 00050011 system.
    if (hi == 0x00050010 || hi == 0x0005001B || hi == 0x00050030 || hi == 0x00050011) {
        return Kind::Protected;
    }
    return Kind::Unknown;
}

inline bool parseHex(const char *s, int digits, uint32_t &out)
{
    uint32_t v = 0;
    for (int i = 0; i < digits; i++) {
        const char c = s[i];
        uint32_t d;
        if (c >= '0' && c <= '9') {
            d = uint32_t(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            d = uint32_t(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            d = uint32_t(c - 'A' + 10);
        } else {
            return false;
        }
        v = (v << 4) | d;
    }
    out = v;
    return true;
}

/// A title named only by the path the Menu hands to its launcher: "/custom/0005000F12345678" (a
/// Homebrew on Menu entry) or "/vol/storage_mlc01/usr/title/00050000/1010a000".
inline Target targetFromPath(const char *path)
{
    Target t;
    uint32_t hi = 0, lo = 0;
    if (startsWith(path, "/custom/") && parseHex(path + 8, 8, hi) && parseHex(path + 16, 8, lo) && path[24] == '\0') {
        // valid
    } else if (isTitlePath(path) || startsWith(path, "/vol/storage_mlc01/sys/title/")) {
        const char *p = std::strstr(path, "/title/") + 7;
        if (!(parseHex(p, 8, hi) && p[8] == '/' && parseHex(p + 9, 8, lo) && p[17] == '\0')) {
            return t;
        }
    } else {
        return t;
    }
    t.id    = (uint64_t(hi) << 32) | lo;
    t.valid = true;
    std::strncpy(t.path, path, sizeof t.path - 1);
    std::strncpy(t.device, startsWith(path, "/vol/storage_usb01") ? "usb" : "mlc", sizeof t.device - 1);
    return t;
}

/// Homebrew on Menu derives the low half of the id from the path relative to the SD card root.
inline uint32_t homebrewHash(const char *relativePath)
{
    uint32_t h = 0;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(relativePath); *p != '\0'; p++) {
        h = 37 * h + *p;
    }
    return h;
}

/// The executable among `candidates` (paths relative to the SD root) that owns this id, or "".
inline std::string findHomebrew(uint64_t id, const std::vector<std::string> &candidates)
{
    if (uint32_t(id >> 32) != kHomebrewHi) {
        return "";
    }
    for (const std::string &c : candidates) {
        if (homebrewHash(c.c_str()) == uint32_t(id & 0xFFFFFFFF)) {
            return c;
        }
    }
    return "";
}

/// What to delete for a homebrew executable.
struct RemovalPlan {
    bool ok = false;
    bool wholeDir = false;          ///< Delete `dir` with everything in it.
    std::string dir;                ///< The app folder, e.g. "wiiu/apps/Foo".
    std::vector<std::string> files; ///< Otherwise these files, relative to the SD root.
};

inline bool hasExt(const std::string &name, const char *ext)
{
    const size_t n = std::strlen(ext);
    if (name.size() < n) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        const char a = name[name.size() - n + i];
        const char b = ext[i];
        if ((a >= 'A' && a <= 'Z' ? char(a + 32) : a) != b) {
            return false;
        }
    }
    return true;
}

inline std::string stem(const std::string &name)
{
    const size_t dot = name.rfind('.');
    return dot == std::string::npos ? name : name.substr(0, dot);
}

/// Decides what removing `rel` (for example "wiiu/apps/Foo/Foo.wuhb") deletes.
///
/// `siblings` are the names of the executables (.rpx and .wuhb) in the same folder, this one included.
/// An app in its own folder loses the whole folder, unless another app shares it (then only the
/// executable and its same-name twin go). An app straight in wiiu/apps loses just its own files.
inline RemovalPlan planRemoval(const std::string &rel, const std::vector<std::string> &siblings)
{
    RemovalPlan plan;
    std::vector<std::string> parts;
    size_t from = 0;
    while (true) {
        const size_t slash = rel.find('/', from);
        parts.push_back(rel.substr(from, slash == std::string::npos ? std::string::npos : slash - from));
        if (slash == std::string::npos) {
            break;
        }
        from = slash + 1;
    }
    for (const std::string &p : parts) {
        if (p.empty() || p == "." || p == "..") {
            return plan;
        }
    }
    const bool depthOk = parts.size() == 3 || parts.size() == 4;
    if (!depthOk || parts[0] != "wiiu" || parts[1] != "apps" || !(hasExt(rel, ".wuhb") || hasExt(rel, ".rpx"))) {
        return plan;
    }
    const std::string &file = parts.back();
    const std::string dir   = rel.substr(0, rel.size() - file.size() - 1);
    const std::string base  = stem(file);
    bool alone              = true;
    for (const std::string &s : siblings) {
        if (stem(s) != base) {
            alone = false;
        }
    }
    plan.ok = true;
    if (parts.size() == 4 && alone) {
        plan.wholeDir = true;
        plan.dir      = dir;
        return plan;
    }
    for (const char *ext : {".wuhb", ".rpx"}) {
        plan.files.push_back(dir + "/" + base + ext);
    }
    return plan;
}

} // namespace wc
