// A patch inside the Wii U Menu itself: the two functions that store the title an icon press selected.
#pragma once

#include <cstdint>

namespace wc::selecthook {

/// Called on the Menu's thread when a selection names a title. `which` is 0 or 1 (the function).
/// Returns true while the plugin is waiting for this selection: the crash guard then covers the Menu's own code.
using Callback = bool (*)(uint64_t titleId, int which);

/// Connects to the function patcher module. False when it is not there.
bool init();

/// Patches the two functions when the Menu's code is the one this plugin was written against (its bytes
/// are compared first). Safe to call at every Menu start; it patches once.
bool install(uint64_t menuTitleId, Callback callback);

/// Why the last install did not happen (for the log).
const char *lastReason();

bool installed();

} // namespace wc::selecthook
