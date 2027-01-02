// What needs the console: the log, the SD card and layout files, MCP, and the overlay drawing.
#pragma once

#include <gx2/surface.h>
#include <gx2/texture.h>

#include <atomic>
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

/// Uninstalls an installed title through MCP on a thread of its own, so a slow or stuck MCP call never freezes
/// the Menu. Every step goes to the log. Drive it with poll().
class Uninstaller {
public:
    enum class State { Idle, Working, Done, Failed };
    bool start(const Target &target);
    State poll() const { return state_.load(); }

private:
    friend int32_t uninstallEntry(int32_t, const char **);
    void run();
    Target target_;
    std::atomic<State> state_{State::Idle};
};

/// Small marker files in wiiu/wiiucontext, used to notice a crash during a risky step (see main.cpp).
bool markerExists(const char *name);
void markerSet(const char *name);
void markerClear(const char *name);

/// Finds the Menu layout file that holds `id` (the newest one when several do).
bool findLayout(uint64_t id, std::string &path, Layout &out);

/// Reads any layout file (the newest), to list folders when the icon itself is not in it.
bool findAnyLayout(std::string &path, Layout &out);

/// Backs the file up, writes the new layout and reads it back. False (and the old file restored) on a mismatch.
bool writeLayout(const std::string &path, const Layout &layout);

} // namespace ops

namespace probe {

/// One step of the developer probe (see probe.cpp): the third call reports what follows the focus.
void trigger(const std::vector<uint64_t> &layoutIds);
int taken();

} // namespace probe

namespace overlay {

/// Loads the console font for the language. False when no font could be loaded.
bool init(Lang lang);
bool ready();

/// Sets what the panel shows.
void show(const Screen &screen, uint32_t rev);

/// Draws the panel over a frame the Menu made for one screen. `out` is the surface to present.
bool compose(GX2ColorBuffer *colorBuffer, GX2ScanTarget target, GX2Surface *out);

/// Keeps the Menu's current frame, with `label` on a small pill, and returns it on every later call until thaw():
/// the screen stops changing while the plugin finds out which icon Y was on.
bool freeze(GX2ColorBuffer *colorBuffer, GX2ScanTarget target, const char *label, GX2Surface *out);
void thaw();

void release();

} // namespace overlay

} // namespace wc
