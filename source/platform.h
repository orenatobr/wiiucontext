// What needs the console: the log, the SD card and layout files, MCP, and the overlay drawing.
#pragma once

#include <gx2/surface.h>
#include <gx2/texture.h>

#include <cstdint>
#include <string>
#include <vector>

#include "flow.h"

namespace wc {

/// Appends a line to sd:/wiiu/wiiucontext/wiiucontext.log (flushed at once; a no-op while closed).
void logf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void openLog();
void closeLog();

namespace ops {

/// Every .rpx and .wuhb Homebrew on Menu can list, as paths relative to the SD root.
std::vector<std::string> scanHomebrew();

/// Deletes a homebrew app from the SD card as planRemoval decides. True when the executable is gone.
bool removeHomebrew(const std::string &relative);

/// Uninstalls an installed title, with its update and DLC, through MCP. Drive it with poll().
class Uninstaller {
public:
    enum class State { Idle, Working, Done, Failed };
    bool start(const Target &target);
    State poll();
    ~Uninstaller() { finish(); }

private:
    void finish();
    bool startNext();
    bool stillInstalled();
    static constexpr int kIdlePolls = 25; ///< 200 ms each: how long to wait for MCP to start before believing it is done.
    uint64_t id_ = 0;
    int32_t mcp_ = -1;
    std::vector<std::string> queue_;
    size_t next_ = 0;
    bool seenActive_ = false;
    int polls_       = 0;
    State state_     = State::Idle;
};

/// Finds the Menu layout file that holds `id` (the newest one when several do).
bool findLayout(uint64_t id, std::string &path, Layout &out);

/// Reads any layout file (the newest), to list folders when the icon itself is not in it.
bool findAnyLayout(std::string &path, Layout &out);

/// Backs the file up, writes the new layout and reads it back. False (and the old file restored) on a mismatch.
bool writeLayout(const std::string &path, const Layout &layout);

} // namespace ops

namespace overlay {

/// Loads the console font for the language. False when no font could be loaded.
bool init(Lang lang);
bool ready();

/// Sets what the panel shows.
void show(const Screen &screen, uint32_t rev);

/// Draws the panel over a frame the Menu made for one screen. `out` is the surface to present.
bool compose(GX2ColorBuffer *colorBuffer, GX2ScanTarget target, GX2Surface *out);

void release();

} // namespace overlay

} // namespace wc
