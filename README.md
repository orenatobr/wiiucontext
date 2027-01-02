# wiiu-contextmenu

The plugin is called **WiiUContext** (`wiiucontext.wps`); this repository was renamed to `wiiu-contextmenu`.

An [Aroma](https://aroma.foryour.cafe) (WUPS) plugin that adds a context menu to the Wii U Menu. Put the cursor on an icon and press **Y**:

- **Uninstall** removes the title the right way for what it is:
  - a homebrew app listed by the Homebrew on Menu plugin (`.wuhb` or `.rpx` on the SD card) is deleted from `wiiu/apps`, together with its folder when the app is alone in it;
  - an installed title (an eShop game, a forwarder, a WUP install, a Virtual Console or Wii title, a demo) is uninstalled through the console's own MCP service, with its update and DLC, from the internal memory or the USB drive;
  - system software and discs are refused, with the reason.
- **Move to folder** lists the folders you made on the Home and moves the icon into the one you pick (or back out to the Home).

The menu text follows the console's language (all 12: Japanese, English, French, German, Italian, Spanish, Chinese, Korean, Dutch, Portuguese, Russian, Traditional Chinese), drawn with the console's own fonts.

> **Status: not tried on a console yet.** The logic (layout editing, what an icon is, the menu pages, the button handling, the text table) has a host test with sanitizers and the plugin builds clean. The parts that need a running Wii U Menu (the Y press revealing the focused icon, the restart, the overlay, the MCP uninstall) were written from the Menu's own code and from how Homebrew on Menu and HomeSwap work, and have not run on hardware. See [What to expect](#what-to-expect) and [Limits](#limits) before installing, and keep a copy of your SD card.

## Install
1. Download `wiiucontext.wps` from the [latest release](https://github.com/orenatobr/wiiu-contextmenu/releases/latest).
2. Copy it to `wiiu/environments/aroma/plugins/` on the SD card. Copy it **after** Homebrew on Menu (`homebrew_on_menu.wps`) so it loads after it: a file added later loads later on FAT cards.
3. Remove the `._*` files macOS leaves next to it (Aroma loads everything that ends in `.wps`), and reboot the console.

It needs `MemoryMappingModule` and `FunctionPatcherModule`, which come with Aroma. To move icons on a console without Homebrew on Menu it also needs Mocha (Aroma with Tiramisu or Mocha CFW), the same access HomeTidy uses.

## What to expect
Put the cursor on an icon and press **Y**. The Menu does not say which icon is focused, so the plugin asks it the only way it answers: it presses **A** for you.

- **Default (seen working on a console):** the Menu starts to launch the title; the plugin stops the launch at the Menu's launch check, restarts the Menu (a few seconds, with the loading screen) and shows the context menu over the Home.
- **Instant menu (experimental, off by default):** turn it on in the Aroma plugin menu and reboot. The plugin then patches, inside the Menu, the two functions that store the title an icon press selects, learns the title in milliseconds, shows the panel in place and presses B to close the Menu's own "start" dialog. No restart. It has not run on a console yet, so it guards itself: it installs a few seconds after the Menu started, reads only mapped memory, and if the Menu ever crashes inside it the plugin switches the patch off for good (`wiiu/wiiucontext/patch.disabled`; delete it to try again).

1. The panel shows the title's name, **Uninstall**, **Move to folder** and **Cancel**. Up and Down move, **A** selects, **B** goes back. GamePad, Pro Controller, Classic Controller and a lone Wii Remote work.
2. **Uninstall** asks once ("No" is the default). Then the Menu restarts once so the icon is gone, and the title's place in the Home layout is cleared.
3. **Move to folder** restarts the Menu once. The Menu keeps its layout in memory and overwrites the file when it closes, so the plugin edits `BaristaAccountSaveFile.dat` between two Menu runs, after saving a copy to `wiiu/wiiucontext/backup/` and reading the result back.
4. **Cancel** or **B** closes the panel; nothing else happens.

With the instant menu on, the patch is applied only if the first instructions of the two Menu functions are the ones the plugin was written against (the EUR Menu of this console); on another version it falls back to the default way.

Y only hides from the Menu while the plugin is on. On a **folder**, Y asks whether to uninstall everything inside it and delete the folder (No is the default). The Menu does not say which icon is focused, so the plugin finds the folder through the first icon inside it: it presses A a second time 0.9 seconds after Y, which lands on the first icon inside the folder; the Menu names that title later than a game's (about 2.9 s against 1.9 to 2.4 s after Y), and the plugin takes a late name to mean a folder. The menu appears about 3 seconds after Y. A folder that holds system software or a disc is left alone. An empty folder or an empty position shows nothing and the plugin presses B to close what A opened. System apps that start through their own calls (Settings, the eShop) open as usual.

The plugin writes what it does to `wiiu/wiiucontext/wiiucontext.log` on the SD card, a line at a time. If something misbehaves, that file says how far it got.

## First run on a console
Nothing here has run on hardware yet, so the first run doubles as the test. Back up the SD card, copy the plugin, reboot, and follow the log (`wiiu/wiiucontext/wiiucontext.log`, read it on a computer with the console off):

| Step | What you should see | Log line |
| --- | --- | --- |
| Menu starts | the Home as usual | `menu start: enabled=1 op=0 phase=0` and `language: cafe.language=<n>` |
| Y on a game | the game seems to start, the Menu restarts | `Y on the GamePad`, `launch check: <id> <path> mlc`, `launch swallowed (...), restarting the menu` |
| Menu is back | the panel over the Home, the game's name on top | `menu start: enabled=1 op=1 phase=3`, `overlay: font ready`, `menu: <name> kind=1 layout=1 found=1 ...` |
| Move | pick a folder, the Menu restarts, the icon is in the folder | `apply: move <id> to folder <n> -> 0`, `layout: wrote ...` |
| Uninstall | confirm, wait, the Menu restarts, the icon is gone | `uninstall: <path> -> 0`, `uninstall: step 0 done`, `apply: prune <id> -> 1` |

If a step fails, the last line of the log is where it stopped. `kind` is 0 for homebrew, 1 for an installed title, 2 for system software, 3 for a disc. On a folder the log says `no title after the first A`, then `menu: folder <n>, <k> item(s)`, one `folder: <id> removed` per title and `apply: folder <n> deleted -> 1`. On an empty folder or position it says `arming gave up: no title was revealed` and the plugin presses B to close what A opened.

## Settings
Open the Aroma plugin menu (L + Down + Minus). One item turns the Y menu on or off. **Instant menu (experimental)** is off by default: it opens the panel in place by patching two functions of the Menu, which has not run on a console yet (turn it on, then reboot). **Probe (developer)** is off by default too: see the next section.

## Probe (developer)
The Menu does not say which icon is focused, so the plugin learns it by pressing A and stopping the launch, which costs a restart of the Menu. A menu that pops up over the icon like a right click needs the focused icon read straight from the Menu's memory. With **Probe** on, Y scans the Menu's memory for the ids of your titles (about two seconds) instead of opening the menu. Put the cursor on a game, press Y, move to another game, press Y, go back to the first game, press Y. The log then lists the places that followed the cursor. Every further Y only reads those places again, so move the cursor to a folder, press Y, then to a game inside a folder, press Y, and the log shows how each looks. Turn the item off again when done. A marker file switches the probe off for good if the Menu ever crashes inside a scan.

## Limits
- **Not tried on hardware.** The restart, the overlay and the MCP uninstall are the parts most likely to need a fix. The first thing to send with a report is the log file.
- Load order matters for homebrew icons. If Homebrew on Menu loads after this plugin, Y on a homebrew icon starts the app instead of opening the menu. The plugin notices that case and lets the app start.
- Uninstalling a homebrew app that sits alone in its `wiiu/apps/<name>` folder deletes the whole folder, settings and saves kept there included. An app that shares its folder with other apps loses only its own files.
- Titles on a disc, system software and the homebrew launcher's own menu entries cannot be uninstalled.
- The layout edit picks the layout file that holds the icon and was written last, so it follows the account that used the Menu most recently. Accounts that keep their own layout are not touched.
- The panel is not translated by a native speaker for every language; corrections are welcome.

## Recovery
Turn the item off in the Aroma plugin menu, or delete `wiiucontext.wps` from the plugins folder. A layout edit can be undone by copying a file from `wiiu/wiiucontext/backup/` back over `BaristaAccountSaveFile.dat` while the Menu is closed.

## How it works
The plugin patches these functions, only inside the Wii U Menu:

| Function | Why |
| --- | --- |
| `VPADRead`, `KPADReadEx` | see Y, hide it from the Menu, press A for the Menu, and take over the buttons while the panel is open |
| `ACPCheckTitleLaunchByTitleListTypeEx` | receives the title the Menu is about to start (id, path, device) |
| `_SYSLaunchTitleByPathFromLauncher`, `_SYSLaunchTitleWithStdArgsInNoSplash` | swallow that launch and restart the Menu with `SYSRelaunchTitle` |
| `GX2CopyColorBufferToScanBuffer` | draw the panel over the TV and the GamePad frame |
| two functions of `men.rpx` itself (`0x020D7D58`, `0x020D7E10`), through the function patcher | receive the title an icon press selects, so the panel opens in place; checked byte for byte before patching |

Homebrew icons carry the id `0005000F` plus a hash of the file's path that Homebrew on Menu computes; the plugin scans `wiiu/apps`, finds the file with the same hash and plans what to delete. Installed titles are uninstalled with `MCP_UninstallTitleAsync` on the path the Menu itself reported. The layout format (300 Home positions on NAND and USB, folders as entries of type `0x10`, 60 positions per folder) is the one HomeTidy documents.

The decision logic lives in headers (`source/layout.h`, `title.h`, `flow.h`, `i18n.h`, `draw.h`) with no console calls, so it runs in the host test.

## Build
```
docker build --platform linux/amd64 -t wiiucontext_builder .
docker run --rm --platform linux/amd64 -v "$PWD":/project wiiucontext_builder make
```
Build from an APFS or ext4 folder: `._*` files on exFAT break `docker build`.

Host test (layout, titles, text, menu flow, input, session), with the address and undefined-behavior sanitizers:
```
tests/run.sh
```

## Credits and license
GPL-3.0. The function patching, the screen copy and the input handling follow [HomeSwap](https://github.com/orenatobr/homeswap); the launch hooks follow [Homebrew on Menu](https://github.com/wiiu-env/homebrew_on_menu_plugin) by Maschell; the uninstall call follows [TitleUninstaller](https://github.com/Sudachi-E/TitleUninstaller); the layout file format was worked out by Yardape8000 (menu_sort) and is used the way [HomeTidy](https://github.com/orenatobr/hometidy-wiiu) uses it.
