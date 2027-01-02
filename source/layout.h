// Reader and editor for the Wii U Menu layout file "BaristaAccountSaveFile.dat".
//
// Format (reverse engineered by Yardape8000/menu_sort, confirmed on a console by HomeTidy):
//   - Home page: 300 NAND entries at 0x0, then 300 USB entries at 0x12C0.
//   - Folder N (1-based) at 0x2D24 + (N - 1) * 1976: 60 NAND entries, 60 USB entries, then 56
//     bytes of info (folder name as UTF-16BE, 17 chars).
//   - Entry (16 bytes, big endian): title hi, title lo, type, padding. A folder icon on the Home
//     is an entry of type 0x10 whose lo is the folder number.
//   - A position holds its title in the NAND entry or the USB entry; the other stays empty
//     (hi = lo = 0, type 1 for NAND and 2 for USB).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

namespace wc {

constexpr size_t kEntrySize     = 16;
constexpr size_t kHomeSlots     = 300;
constexpr size_t kHomeUsbBase   = kHomeSlots * kEntrySize;
constexpr size_t kFolderBase    = 0x2D24;
constexpr size_t kFolderStride  = 1976;
constexpr size_t kFolderSlots   = 60;
constexpr size_t kFolderInfo    = 2 * kFolderSlots * kEntrySize;
constexpr uint32_t kFolderType  = 0x10;
constexpr uint32_t kEmptyNand   = 1;
constexpr uint32_t kEmptyUsb    = 2;

/// A folder icon on the Home, as the move list shows it.
struct FolderRef {
    int number = 0;    ///< 1-based folder number.
    std::string name;  ///< UTF-8, empty when the folder has no name.
    int used           = 0;
    bool full          = false;
};

enum class MoveResult { Ok, NotFound, AlreadyThere, Full, BadFolder, IsFolder, Ambiguous };

/// Where a title sits: folder 0 is the Home.
struct Place {
    int folder = 0;
    size_t slot = 0;
    bool usb    = false;
};

class Layout {
public:
    /// Parses a layout file; nothing when the size does not match the format.
    static std::optional<Layout> parse(std::vector<uint8_t> bytes)
    {
        if (bytes.size() < kFolderBase) {
            return std::nullopt;
        }
        const size_t rest = bytes.size() - kFolderBase;
        if (rest % kFolderStride != 0) {
            return std::nullopt;
        }
        Layout l;
        l.data_    = std::move(bytes);
        l.folders_ = int(rest / kFolderStride);
        return l;
    }

    const std::vector<uint8_t> &bytes() const { return data_; }

    /// The folder icons of the Home in position order, with name and fill.
    std::vector<FolderRef> folders() const
    {
        std::vector<FolderRef> out;
        for (size_t i = 0; i < kHomeSlots; i++) {
            for (bool usb : {false, true}) {
                const uint8_t *e = entry(0, i, usb);
                const uint32_t n = be32(e + 4);
                if (be32(e + 8) != kFolderType || isEmpty(e) || n < 1 || n > uint32_t(folders_)) { // unsigned: a huge number must not wrap
                    continue;
                }
                FolderRef f;
                f.number = int(n);
                f.name   = folderName(f.number);
                for (size_t s = 0; s < kFolderSlots; s++) {
                    if (!isEmpty(entry(f.number, s, false)) || !isEmpty(entry(f.number, s, true))) {
                        f.used++;
                    }
                }
                f.full = f.used >= int(kFolderSlots);
                out.push_back(std::move(f));
            }
        }
        return out;
    }

    /// Every title id in the layout (folder icons excluded), with repeats removed, sorted.
    std::vector<uint64_t> ids() const
    {
        std::vector<uint64_t> out;
        for (int f = 0; f <= folders_; f++) {
            const size_t slots = f == 0 ? kHomeSlots : kFolderSlots;
            for (size_t s = 0; s < slots; s++) {
                for (bool usb : {false, true}) {
                    const uint8_t *e = entry(f, s, usb);
                    if (!isEmpty(e) && !(f == 0 && be32(e + 8) == kFolderType)) {
                        out.push_back(id64(e));
                    }
                }
            }
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    /// Finds a title on the Home or in a folder.
    std::optional<Place> find(uint64_t id) const
    {
        for (int f = 0; f <= folders_; f++) {
            const size_t slots = f == 0 ? kHomeSlots : kFolderSlots;
            for (size_t s = 0; s < slots; s++) {
                for (bool usb : {false, true}) {
                    const uint8_t *e = entry(f, s, usb);
                    if (!isEmpty(e) && id64(e) == id && !(f == 0 && be32(e + 8) == kFolderType)) {
                        return Place{f, s, usb};
                    }
                }
            }
        }
        return std::nullopt;
    }

    /// Moves a title to a folder (1..n) or to the Home (0): same side, same type, first free position.
    MoveResult move(uint64_t id, int target)
    {
        if (target < 0 || target > folders_) {
            return MoveResult::BadFolder;
        }
        const std::optional<Place> from = find(id);
        if (!from) {
            return MoveResult::NotFound;
        }
        if (from->folder == target) {
            return MoveResult::AlreadyThere;
        }
        uint8_t *src = entry(from->folder, from->slot, from->usb);
        if (be32(src + 8) == kFolderType && from->folder == 0) {
            return MoveResult::IsFolder;
        }
        const uint8_t *other = entry(from->folder, from->slot, !from->usb);
        if (!isEmpty(other)) {
            return MoveResult::Ambiguous;
        }
        const size_t slots = target == 0 ? kHomeSlots : kFolderSlots;
        for (size_t s = 0; s < slots; s++) {
            if (isEmpty(entry(target, s, false)) && isEmpty(entry(target, s, true))) {
                uint8_t *dst = entry(target, s, from->usb);
                for (size_t i = 0; i < kEntrySize; i++) {
                    dst[i] = src[i];
                }
                writeEmpty(src, from->usb ? kEmptyUsb : kEmptyNand);
                return MoveResult::Ok;
            }
        }
        return MoveResult::Full;
    }

    /// The title ids inside folder `n` (1..), in slot order; empty for a bad number.
    std::vector<uint64_t> folderIds(int n) const
    {
        std::vector<uint64_t> out;
        if (n < 1 || n > folders_) {
            return out;
        }
        for (size_t s = 0; s < kFolderSlots; s++) {
            for (bool usb : {false, true}) {
                const uint8_t *e = entry(n, s, usb);
                if (!isEmpty(e)) {
                    out.push_back(id64(e));
                }
            }
        }
        return out;
    }

    /// Deletes folder `n`: its icon on the Home, every position inside it and its name. The other folders keep
    /// their numbers (the Home icons point at them). False when the folder has no icon on the Home.
    bool removeFolder(int n)
    {
        if (n < 1 || n > folders_) {
            return false;
        }
        bool found = false;
        for (size_t i = 0; i < kHomeSlots; i++) {
            for (bool usb : {false, true}) {
                uint8_t *e = entry(0, i, usb);
                if (be32(e + 8) == kFolderType && !isEmpty(e) && be32(e + 4) == uint32_t(n)) {
                    writeEmpty(e, usb ? kEmptyUsb : kEmptyNand);
                    found = true;
                }
            }
        }
        if (!found) {
            return false;
        }
        for (size_t s = 0; s < kFolderSlots; s++) {
            writeEmpty(entry(n, s, false), kEmptyNand);
            writeEmpty(entry(n, s, true), kEmptyUsb);
        }
        uint8_t *info = data_.data() + base(n) + kFolderInfo;
        for (size_t i = 0; i < kFolderStride - kFolderInfo; i++) {
            info[i] = 0;
        }
        return true;
    }

    /// Clears a title's position (used after an uninstall); true when it was there.
    bool remove(uint64_t id)
    {
        const std::optional<Place> at = find(id);
        if (!at) {
            return false;
        }
        writeEmpty(entry(at->folder, at->slot, at->usb), at->usb ? kEmptyUsb : kEmptyNand);
        return true;
    }

private:
    static uint32_t be32(const uint8_t *p)
    {
        return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
    }
    static void putBe32(uint8_t *p, uint32_t v)
    {
        p[0] = uint8_t(v >> 24);
        p[1] = uint8_t(v >> 16);
        p[2] = uint8_t(v >> 8);
        p[3] = uint8_t(v);
    }
    static uint64_t id64(const uint8_t *e) { return (uint64_t(be32(e)) << 32) | be32(e + 4); }
    static bool isEmpty(const uint8_t *e) { return be32(e) == 0 && be32(e + 4) == 0; }
    static void writeEmpty(uint8_t *e, uint32_t type)
    {
        putBe32(e, 0);
        putBe32(e + 4, 0);
        putBe32(e + 8, type);
        putBe32(e + 12, 0);
    }

    // Callers pass folders 0..folders_ and slots inside the block; anything else would read outside the file.
    bool inRange(int folder, size_t slot) const
    {
        return folder >= 0 && folder <= folders_ && slot < (folder == 0 ? kHomeSlots : kFolderSlots);
    }

    uint8_t *entry(int folder, size_t slot, bool usb)
    {
        if (!inRange(folder, slot)) {
            std::abort(); // a bug, not a bad file: the callers validate
        }
        return data_.data() + base(folder) + (usb ? (folder == 0 ? kHomeUsbBase : kFolderSlots * kEntrySize) : 0) + slot * kEntrySize;
    }
    const uint8_t *entry(int folder, size_t slot, bool usb) const
    {
        if (!inRange(folder, slot)) {
            std::abort();
        }
        return data_.data() + base(folder) + (usb ? (folder == 0 ? kHomeUsbBase : kFolderSlots * kEntrySize) : 0) + slot * kEntrySize;
    }
    static size_t base(int folder) { return folder == 0 ? 0 : kFolderBase + size_t(folder - 1) * kFolderStride; }

    std::string folderName(int number) const
    {
        const uint8_t *info = data_.data() + base(number) + kFolderInfo;
        std::string out;
        for (int i = 0; i < 17; i++) {
            const uint32_t c = (uint32_t(info[i * 2]) << 8) | info[i * 2 + 1];
            if (c == 0) {
                break;
            }
            if (c < 0x80) {
                out += char(c);
            } else if (c < 0x800) {
                out += char(0xC0 | (c >> 6));
                out += char(0x80 | (c & 0x3F));
            } else {
                out += char(0xE0 | (c >> 12));
                out += char(0x80 | ((c >> 6) & 0x3F));
                out += char(0x80 | (c & 0x3F));
            }
        }
        return out;
    }

    std::vector<uint8_t> data_;
    int folders_ = 0;
};

} // namespace wc
