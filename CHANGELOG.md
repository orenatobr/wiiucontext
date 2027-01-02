# Changelog

All notable changes to wiiucontext are listed here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the versions follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.3.3] - 2027-01-02

### Changed
- **The log says how long the panel takes on the console.** The first sixteen redraws are logged with their cost (`overlay: redraw for the TV took N ms`), and so are frames with the panel that take 40 ms or more (`a frame with the panel took N ms`, twelve at most). The 17 ms to 0.14 ms figure of 0.3.2 is a desktop measurement; this shows what the console's CPU does with it.

## [0.3.2] - 2027-01-02

### Fixed
- **The context menu took about two seconds to react to each button.** Every press redrew the whole panel, twice (TV and GamePad), and the new look of 0.3.1 made that redraw expensive: a shadow built from 18 translucent layers with a division per pixel, and text measured one character at a time. The shadow is now computed in one pass, the straight part of every rounded shape is painted as a run instead of pixel by pixel, the shadow, border and fill are kept between redraws (they only change when the panel's size does), and rendered glyphs and their widths are cached. On a desktop the redraw went from 17 ms to 0.14 ms; the console's CPU is slower, but the work is about 120 times smaller.

### Changed
- **The Menu's picture is held while the plugin finds the icon.** After Y the plugin lets the Menu react to the injected A for about 2 to 3 seconds; on a folder that used to show the folder opening. The frame from the moment Y was pressed is now kept (with a small "Working..." pill) and shown until the context menu takes over, so neither a folder opening nor a start dialog flashing is visible. If the frame cannot be held, the Menu stays visible and the log says so.

## [0.3.1] - 2027-01-02

### Fixed
- **Y on a folder only opened the folder (v0.3.0).** The console log of the first test showed the second A, sent 4.5 s after Y, revealed no title, while v0.2.2's second A, sent 0.9 s after Y, reached the first icon of a folder every time. The second A is back at 0.9 s. A game and a folder are told apart by the time the Menu names the title: in the console logs a game is named 1.9 to 2.4 s after Y, the first icon of a folder 2.87 s after Y (twice, both Mega Man 6, which sits in folder 6). A title named after 2.65 s came from the second A, so Y was on a folder. The layout file is the second guard: a title that is not inside a folder never gets the folder menu. The log says which one it decided ("a game" or "named late: the second A").

### Changed
- **A new look for the context menu**, drawn with the design rules of the UI guidelines: a rounded panel with a soft shadow, a title with a rule under it, rows sized for a couch (twice the font height), icons (trash, folder, home, cross, check), a pointer on the selected row so focus does not depend on color alone, red only for what removes something (red text on Uninstall, a red bar on the selected "Yes" of a confirmation), muted hint line, wrapped titles and messages instead of a cut-off line, and a scrolling list with arrows when there are more folders than fit. Colors keep at least 4.5:1 contrast. The TV and the GamePad share one design scaled from the font size.

## [0.3.0] - 2027-01-02

### Added
- **Y on a folder offers to uninstall everything inside it and delete the folder.** The probe showed the Menu does not keep the focused icon anywhere readable, so the plugin cannot know in advance that Y is on a folder. What it can see is what A does: on a game the Menu's launch check names the title about 2.9 s later; on a folder nothing is named. When 4.5 s pass with no title, the plugin presses A once more, which lands on the first icon inside the folder the first A opened. The title that check names sits in a folder of the layout file, so the plugin knows which folder it is (a title outside every folder is never offered this menu). The panel asks "Uninstall everything in <folder> (<n>) and delete the folder?", with No as the default. Installed titles go through MCP one after the other, homebrew is deleted from the SD card, and at the next Menu start the plugin clears those icons and the folder from the layout file (backup and read-back as for Move). A folder that holds system software or a disc is not touched: the panel says it cannot be emptied. Other folders keep their numbers. An empty folder, or an empty position, still ends with B closing what A opened, about 9 s after Y.

### Fixed
- The uninstaller reused one thread and stack without joining the previous thread; it now waits for the earlier thread before starting the next (a folder uninstalls several titles in a row).

## [0.2.4] - 2027-01-02

### Changed
- **The probe is safer and answers the folder question.** Y on a folder should do nothing at all, which needs the focused icon to be known before A is pressed; the probe looks for where the Menu keeps it. It is now bracketed by a marker file (`probe.lock`): if the Menu crashes inside a scan, the next start switches the probe off for good (`probe.disabled`, with a line in the log). After the three scans report the places that follow the focus, every further Y only reads those places again and logs what they hold, so the same run shows how a folder, a game and a game inside a folder look there.

## [0.2.3] - 2027-01-02

### Fixed
- **Y on a folder opened the context menu of the first icon inside it.** The plugin pressed A twice, 0.9 s apart; the first A opened the folder and the second landed on the first title inside. One A is enough for a title (the Menu checks the launch about 2.9 s later, as the console log showed), so the second press is gone. The context menu is not for folders: if no title is revealed within 4.5 s (a folder, or an empty position), the plugin presses B once to close what A opened.

### Confirmed on a console
- Uninstall works: four uninstalls in the log went through `MCP_UninstallTitleAsync -> 0`, `finished`, `done`, a Menu restart and `apply: prune ... -> 1` with a layout backup. The freeze of 0.1.4 is gone.

## [0.2.2] - 2027-01-02

### Changed
- **The instant menu is now opt-in.** The in-place panel patches two functions inside the Wii U Menu, and that path has never run on a console (v0.2.0 put one in a boot loop). It is off by default: the plugin opens the panel the way v0.1.x did (stop the launch at the Menu's launch check, restart the Menu, show the panel), which the console log showed working. Turn on **Instant menu (experimental)** in the Aroma plugin menu, then reboot, to try the patch; the crash guard of 0.2.1 stays on.

## [0.2.1] - 2027-01-01

### Fixed
- **v0.2.0 left the Wii U in a boot loop.** The plugin read the bytes of two Menu functions at the very start of the Menu, without checking that the code was mapped, and the Menu crashed (the log stops after the second `menu start`). The patch is now installed about four seconds after the Menu started, never at the start; the address comes from the loader's own list (`OSDynLoad_GetRPLInfo`, `men.rpx`) and every page is checked with `OSIsAddressValid` before it is read. The log says why an install did not happen.
- **A crash guard for the patch.** A marker file (`wiiu/wiiucontext/patch.lock`) brackets the install and every selection the plugin watches. If it is still there at the next start, the Menu crashed inside the step: the plugin switches the patch off for good (`patch.disabled`, with a line in the log) and the slow path of 0.1.x keeps working, so the console cannot loop on this plugin. Delete `patch.disabled` to try again.

## [0.2.0] - 2027-01-01

### Changed
- **The context menu opens in place.** No Menu restart, no loading screen, no launch error. The plugin patches, inside the Menu itself, the two functions that store the title an icon press selects (`men.rpx` at `0x020D7D58` and `0x020D7E10`, found by reading the Menu's code). Y presses A for you, the function names the title in milliseconds, the panel opens, and a B a moment later closes the Menu's own "start" dialog so nothing launches. The patch is only applied when the first instructions of both functions are the ones this plugin was written against; on any other Menu version the plugin keeps the slower path of 0.1.x (restart the Menu, then the panel).
- The uninstall looks the title's path up through MCP (`MCP_GetTitleInfo`) when only the id is known, and refuses anything that is not under the two title folders.

## [0.1.5] - 2027-01-01

### Fixed
- **Uninstall froze the Menu.** The console log of v0.1.4 ends right after the panel opened: the MCP calls ran on the Menu's own thread with the panel's lock held. The uninstall now runs on a thread of its own and logs every step (`MCP_Open`, `MCP_UninstallTitleAsync`, progress, done). It no longer looks up the update and DLC first (that lookup is the likeliest call that hung); the update and DLC stay installed. **B** closes the panel if an uninstall has not answered after 20 seconds.

### Added
- **Probe (developer), off by default**: an item in the Aroma plugin menu. With it on, Y does not open the context menu; it scans the Menu's memory for the ids of the titles in the layout file, and the third scan reports in the log which places followed the focus (icon 1, icon 2, icon 1 again), with the words around them and the globals that point near them. It is the way to read the focused icon without pressing A, which the restart-free context menu needs.

## [0.1.4] - 2027-01-01

### Fixed
- **The launch no longer depends on which function the Menu uses.** Two console tests showed the title still starting after Y. Every launch passes `ACPCheckTitleLaunchByTitleListTypeEx` first, so while the plugin waits for the launch it now stops the launch there, with a result the Menu reads as "this title cannot start", and restarts the Menu. The launch functions stay watched as a second net. The Menu may flash its "cannot start" message once before it restarts.
- **The plugin gave up before the Menu answered.** The console log of v0.1.2 shows the Menu checking the launch 2 to 3 seconds after the plugin's A and starting the title about 3.5 seconds after that, while the plugin had stopped waiting after 3 seconds, so the launch went through. The plugin now waits 10 seconds.

## [0.1.3] - 2027-01-01

### Fixed
- **Y acted like a "turbo" A.** The A the plugin presses for the Menu was one trigger and twelve held samples; a key held that long can repeat in the Menu. It is now a short press: one trigger, two held samples, one release.

### Changed
- The log records every launch check the Menu makes (`launch check seen`, once per title, with the plugin's phase), which tells whether the Menu checks a title when it is focused or only when it starts, and every Y press with whether it started arming or found the plugin busy.

## [0.1.2] - 2027-01-01

### Changed
- The log now says which launch function the Menu calls, even when Y is not involved (`launch call: <function> (phase n)`), that each hook is running (`VPADRead hook is running`, `KPADReadEx hook is running`, `GX2 frame hook is running`), and when arming gives up because the Menu made no launch call after Y. Starting a game the normal way is enough to learn which function the Menu uses.

## [0.1.1] - 2027-01-01

### Fixed
- **Y let the title start.** The plugin pressed A for the Menu and watched two launch functions, but the Menu can start a title through others too (by id with `OSLaunchTitlel` and `OSLaunchTitlev`, and through `_SYSLaunchTitleWithPackFromLauncher`). While the plugin waits for the launch, and while the Menu restarts, it now drops a launch made through any of them; only its own restart goes through.
- **The log could not be read while the Menu ran.** The file stayed open, so FTP answered "busy". Every line now opens the file, appends and closes it, and the log records which launch function the Menu used.

## [0.1.0] - 2027-01-01

### Added
- A context menu on **Y** in the Wii U Menu, with **Uninstall** and **Move to folder**.
- Uninstall by kind of icon: a homebrew app (`.wuhb` or `.rpx` from Homebrew on Menu) is deleted from the SD card, an installed title (game, forwarder, WUP install, Virtual Console, demo) is uninstalled through MCP with its update and DLC, system software and discs are refused.
- Move to folder: lists the Home's folders (with their names and how full they are) and edits `BaristaAccountSaveFile.dat` between two Menu runs, after saving a backup and reading the result back.
- Menu text in the console's language (12 languages, English as the fallback), drawn with the console's own fonts.
- A log file, `wiiu/wiiucontext/wiiucontext.log`, and an on/off item in the Aroma plugin menu.

### Not tried on hardware
- The whole plugin. The host test covers the logic and the plugin builds, but the Y press, the Menu restart, the overlay and the MCP uninstall have not run on a console.
