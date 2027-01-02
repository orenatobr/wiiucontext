// WiiUContext: press Y on an icon of the Wii U Menu for a context menu (uninstall, move to a folder).
//
// How it learns which icon is focused: the Menu does not say, so the plugin presses A for it. The
// Menu then checks whether the title can launch and hands over the title, and the plugin swallows
// the launch and restarts the Menu instead. The fresh Menu shows the context menu over the Home.
// Moving an icon needs one more restart: the layout file is edited between two Menu runs, before the
// Menu reads it. The function patching and input hooks follow HomeSwap, the launch hooks Homebrew on
// Menu (both GPLv3).
#include <coreinit/debug.h>
#include <coreinit/memory.h>
#include <coreinit/mcp.h>
#include <coreinit/time.h>
#include <coreinit/title.h>
#include <coreinit/userconfig.h>
#include <gx2/enum.h>
#include <gx2/surface.h>
#include <nn/acp/title.h>
#include <padscore/kpad.h>
#include <sysapp/launch.h>
#include <sysapp/title.h>
#include <vpad/input.h>
#include <wups.h>
#include <wups/config/WUPSConfigItemBoolean.h>
#include <wups/config_api.h>

#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <mutex>

#include "flow.h"
#include "platform.h"
#include "selecthook.h"

WUPS_PLUGIN_NAME("WiiUContext");
WUPS_PLUGIN_DESCRIPTION("Y on a Wii U Menu icon: uninstall it or move it to a folder");
WUPS_PLUGIN_VERSION("v0.3.3");
WUPS_PLUGIN_AUTHOR("orenatobr");
WUPS_PLUGIN_LICENSE("GPLv3");

WUPS_USE_STORAGE("WiiUContext");
WUPS_USE_WUT_DEVOPTAB();

using namespace wc;

namespace {

bool sEnabled     = true;
bool sConfigOpen  = false;
bool sInMenu      = false;
Lang sLang        = Lang::En;
uint64_t sMenuTitleId   = 0;
uint64_t sHealthTitleId = 0;

Session sSession;
YGate sGate;
Nav sNav;
Injector sInjector;
Injector sInjectorB;          // the B that closes the Menu's start dialog once the panel is open
uint64_t sBAt = 0;          // when that B goes out
enum class Pad : uint8_t { GamePad, Pro, Classic } sInjectPad = Pad::GamePad;
KPADChan sInjectChan = WPAD_CHAN_0;

std::mutex sMutex; // guards sUi and the flags below
Ui sUi;
bool sUiReady         = false;
uint32_t sUiShownRev  = ~0u;
bool sRestartOnClose  = false;
bool sWorking         = false;
bool sPatchTried      = false;
uint64_t sPatchAt     = 0;
uint64_t sWorkStart   = 0;
uint64_t sLastPoll    = 0;
ops::Uninstaller sUninstaller;
// Folder mode: the titles still to remove, the ones removed so far, and the homebrew list read once.
std::vector<uint64_t> sFolderQueue;
std::vector<uint64_t> sFolderDone;
std::vector<std::string> sFolderHomebrew;
bool sFolderRun     = false;
bool sFolderAllOk   = true;
uint64_t sFolderNow = 0; // the installed title the uninstaller is working on

uint64_t nowMs()
{
    return uint64_t(OSTicksToMilliseconds(OSGetSystemTime()));
}

bool active()
{
    return sEnabled && sInMenu && !sConfigOpen;
}

Lang readLanguage()
{
    alignas(0x40) static UCSysConfig config;
    alignas(0x40) static uint32_t value;
    const UCHandle handle = UCOpen();
    if (handle < 0) {
        return Lang::En;
    }
    std::memset(&config, 0, sizeof config);
    std::strncpy(config.name, "cafe.language", sizeof config.name - 1);
    config.dataType = UC_DATATYPE_UNSIGNED_INT;
    config.dataSize = sizeof value;
    config.data     = &value;
    value           = uint32_t(Lang::En);
    const UCError err = UCReadSysConfig(handle, 1, &config);
    UCClose(handle);
    logf("language: cafe.language=%u err=%d", value, int(err));
    return err == 0 ? langFromConfig(value) : Lang::En;
}

// The Menu starts itself again: the call Homebrew on Menu makes with its own title id to restart the running title.
bool sInstant = false; // experimental: the context menu opens in place through the Menu patch (off until tried on a console)
bool sProbe = false; // developer probe: Y scans the Menu's memory instead of opening the menu
bool sSeenVpad = false, sSeenKpad = false, sSeenFrame = false; // for the log: which hooks run
bool sSelfLaunch = false; // our own restart passes through the launch hooks

void relaunchMenu()
{
    logf("relaunching the menu");
    sSelfLaunch = true;
    _SYSLaunchTitleWithStdArgsInNoSplash(OSGetTitleID(), nullptr);
    sSelfLaunch = false;
}

/// The Menu's selection functions named a title (see selecthook.cpp). While the plugin waits after Y, this is the
/// focused icon: the panel opens at once, and a B closes the Menu's own start dialog so nothing launches.
bool onSelected(uint64_t id, int which)
{
    if (!sInMenu) {
        return false;
    }
    const Phase phase = sSession.phase();
    logf("select hook %c: %016llX (phase %d)", 'A' + which, static_cast<unsigned long long>(id), int(phase));
    if (phase != Phase::Arming) {
        return false;
    }
    Target t;
    t.id    = id;
    t.valid = true; // the path is looked up through MCP when it is needed
    {
        std::lock_guard<std::mutex> lock(sMutex);
        sUiReady        = false;
        sUiShownRev     = ~0u;
        sRestartOnClose = false;
        sWorking        = false;
    }
    if (sSession.openNow(t)) {
        sBAt = nowMs() + 400; // the dialog needs a moment to open before B can close it
        logf("the context menu opens in place (no restart)");
    }
    return true;
}

/// Installs the patch inside the Menu a few seconds after the Menu started, never at the start itself: the Menu's code
/// is read only once the loader lists it. A marker file brackets the step; if it is still there at the next start the
/// Menu crashed inside it, and the patch stays off for good (the slow path still works).
void maybeInstallPatch(uint64_t now)
{
    if (!sInstant || sPatchTried || now < sPatchAt || selecthook::installed()) {
        return;
    }
    sPatchTried = true;
    if (ops::markerExists("patch.disabled")) {
        logf("select hook: off (wiiu/wiiucontext/patch.disabled exists); delete it to try again");
        return;
    }
    ops::markerSet("patch.lock");
    const bool ok = selecthook::install(sMenuTitleId, onSelected);
    ops::markerClear("patch.lock");
    logf("select hook: %s (%s)", ok ? "installed" : "not installed, the slow path is used", selecthook::lastReason());
}

/// Starts the B that closes the start dialog, a moment after the panel opened.
void dialogCloser(uint64_t now)
{
    if (sBAt != 0 && now >= sBAt && !sInjectorB.active()) {
        sBAt = 0;
        sInjectorB.start();
    }
}

/// Advances the session's clock and says so in the log when arming gave up.
void tickSession(uint64_t now)
{
    const Phase before = sSession.phase();
    sSession.tick(now);
    if (before == Phase::Arming && sSession.phase() == Phase::Idle) {
        // Not even the second A revealed a title: an empty folder or an empty position. B closes what A opened.
        logf("arming gave up: no title was revealed (an empty folder or position); B closes what A opened");
        sInjectorB.start();
    } else if (before == Phase::Bouncing && sSession.phase() == Phase::Idle) {
        logf("the Menu did not restart in time: starting over");
    }
}

/// Developer probe: one scan of the Menu's memory (see probe.cpp), three of them report what follows the focus.
void runProbe()
{
    static std::atomic<bool> busy{false};
    if (busy.exchange(true)) {
        return;
    }
    if (ops::markerExists("probe.disabled")) {
        logf("probe: off (wiiu/wiiucontext/probe.disabled exists, the Menu crashed during a scan); delete it to try again");
        busy.store(false);
        return;
    }
    std::string path;
    Layout layout;
    if (ops::findAnyLayout(path, layout)) {
        logf("probe: scan %d of 3", probe::taken() + 1);
        ops::markerSet("probe.lock"); // a crash inside the scan switches the probe off at the next start
        probe::trigger(layout.ids());
        ops::markerClear("probe.lock");
    } else {
        logf("probe: no layout file to take the ids from");
    }
    busy.store(false);
}

/// Called by every launch hook. True when the launch has to be dropped: the Menu is about to restart (or is
/// restarting) and must not start the title as well. `title` is what the call itself names, when it does.
bool swallowLaunch(const char *who, const Target *title)
{
    if (!sInMenu || sSelfLaunch) {
        return false;
    }
    const Phase phase = sSession.phase();
    logf("launch call: %s (phase %d)", who, int(phase)); // which function the Menu uses, Y pressed or not
    if (phase == Phase::Arming) {
        if (sSession.intercept(title, nowMs())) {
            logf("launch swallowed, restarting the menu");
            relaunchMenu();
            return true;
        }
    } else if (phase == Phase::Bouncing) {
        logf("launch via %s dropped: the menu is restarting", who);
        return true;
    } else if (phase == Phase::Overlay) {
        logf("launch via %s dropped: the context menu is open", who);
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- the context menu's data

/// The name the menu shows for the title.
std::string nameFor(const Target &t, const std::string &homebrewFile)
{
    if (!homebrewFile.empty()) {
        const size_t slash = homebrewFile.rfind('/');
        return stem(homebrewFile.substr(slash == std::string::npos ? 0 : slash + 1));
    }
    if (t.valid) {
        auto *meta = static_cast<ACPMetaXml *>(memalign(0x40, sizeof(ACPMetaXml)));
        if (meta != nullptr) {
            std::memset(meta, 0, sizeof(ACPMetaXml));
            std::string name;
            if (ACPGetTitleMetaXml(t.id, meta) == ACP_RESULT_SUCCESS) {
                const char *first = meta->longname_ja;
                const char *pick  = first + size_t(sLang) * sizeof meta->longname_ja;
                const char *en    = meta->longname_en;
                name              = pick[0] != '\0' ? pick : en;
                for (char &c : name) {
                    if (c == '\n' || c == '\r') {
                        c = ' ';
                    }
                }
            }
            free(meta);
            if (!name.empty()) {
                return name;
            }
        }
    }
    char buf[20];
    std::snprintf(buf, sizeof buf, "%016llX", static_cast<unsigned long long>(t.id));
    return buf;
}

void folderStep();

/// Builds the menu's data the first time a frame is drawn (the Menu is running by then).
bool prepareUi()
{
    std::lock_guard<std::mutex> lock(sMutex);
    if (!overlay::ready() && !overlay::init(sLang)) {
        logf("menu: no font, the context menu is skipped");
        sSession.close();
        return false;
    }
    if (!sUiReady && sSession.folderMode()) {
        const Target t = sSession.target();
        std::string path;
        Layout layout;
        const bool haveLayout = t.valid && ops::findLayout(t.id, path, layout);
        sUi                   = openFolderUi(t, haveLayout ? &layout : nullptr);
        sUiReady              = true;
        logf("menu: folder %d, %zu item(s), page %d (first icon inside: %016llX, layout %d)", sUi.folderNo, sUi.items.size(), int(sUi.page),
             static_cast<unsigned long long>(t.id), int(haveLayout));
    }
    if (!sUiReady) {
        const Target t = sSession.target();
        std::string homebrewFile;
        if (t.valid && classify(t) == Kind::Homebrew) {
            homebrewFile = findHomebrew(t.id, ops::scanHomebrew());
        }
        std::string path;
        Layout layout;
        const bool haveLayout = t.valid && ops::findLayout(t.id, path, layout);
        sUi                   = openUi(t, nameFor(t, homebrewFile), haveLayout ? &layout : nullptr);
        sUiReady              = true;
        logf("menu: %s kind=%d layout=%d found=%d in=%d folders=%zu", sUi.name.c_str(), int(sUi.kind), int(sUi.hasLayout), int(sUi.found),
             sUi.inFolder, sUi.folders.size());
    }
    if (sWorking && sFolderRun && nowMs() - sLastPoll >= 200) {
        sLastPoll = nowMs();
        const auto state = sUninstaller.poll();
        if (state == ops::Uninstaller::State::Done || state == ops::Uninstaller::State::Failed) {
            if (state == ops::Uninstaller::State::Done) {
                sFolderDone.push_back(sFolderNow);
            } else {
                sFolderAllOk = false;
            }
            logf("folder: %016llX %s", static_cast<unsigned long long>(sFolderNow), state == ops::Uninstaller::State::Done ? "removed" : "failed");
            sWorking = false;
            folderStep();
        }
    } else if (sWorking && nowMs() - sLastPoll >= 200) {
        sLastPoll = nowMs();
        const auto state = sUninstaller.poll();
        if (state == ops::Uninstaller::State::Done || state == ops::Uninstaller::State::Failed) {
            sWorking = false;
            finishUninstall(sUi, state == ops::Uninstaller::State::Done);
            sRestartOnClose = state == ops::Uninstaller::State::Done;
        }
    }
    if (sUi.rev != sUiShownRev) {
        sUiShownRev = sUi.rev;
        overlay::show(buildScreen(sUi, sLang), sUi.rev);
    }
    return true;
}

/// Folder mode: removes the next title of the queue. Homebrew goes at once; an installed title is handed to the
/// uninstaller and the poll in prepareUi calls this again when it is over. Called with sMutex held.
void folderStep()
{
    while (!sFolderQueue.empty()) {
        const uint64_t id = sFolderQueue.back();
        sFolderQueue.pop_back();
        Target t;
        t.id         = id;
        t.valid      = true;
        const Kind k = classify(t);
        bool ok      = false;
        if (k == Kind::Homebrew) {
            const std::string file = findHomebrew(id, sFolderHomebrew);
            ok                     = !file.empty() && ops::removeHomebrew(file);
            logf("folder: homebrew %016llX %s -> %d", static_cast<unsigned long long>(id), file.c_str(), int(ok));
        } else if (k == Kind::Installed) {
            if (sUninstaller.start(t)) {
                sFolderNow = id;
                sWorking   = true;
                sLastPoll  = nowMs();
                sWorkStart = sLastPoll;
                return;
            }
            logf("folder: the uninstall of %016llX did not start", static_cast<unsigned long long>(id));
        }
        if (ok) {
            sFolderDone.push_back(id);
        } else {
            sFolderAllOk = false;
        }
    }
    sFolderRun = false;
    sWorking   = false;
    finishUninstall(sUi, sFolderAllOk);
    sRestartOnClose = !sFolderDone.empty();
    logf("folder: finished, %zu removed, all ok: %d", sFolderDone.size(), int(sFolderAllOk));
}

void startFolderUninstall()
{
    sFolderQueue.assign(sUi.items.rbegin(), sUi.items.rend()); // popped from the back: slot order
    sFolderDone.clear();
    sFolderAllOk    = true;
    sFolderRun      = true;
    sFolderHomebrew = ops::scanHomebrew();
    logf("folder %d: removing %zu title(s)", sUi.folderNo, sFolderQueue.size());
    folderStep();
}

void startUninstall()
{
    const Target t = sSession.target();
    if (sUi.kind == Kind::Homebrew) {
        const std::string file = findHomebrew(t.id, ops::scanHomebrew());
        const bool ok          = !file.empty() && ops::removeHomebrew(file);
        logf("uninstall homebrew %s -> %d", file.c_str(), int(ok));
        finishUninstall(sUi, ok);
        sRestartOnClose = ok;
    } else {
        sWorking   = sUninstaller.start(t);
        sLastPoll  = nowMs();
        sWorkStart = sLastPoll;
        if (!sWorking) {
            finishUninstall(sUi, false);
        }
    }
}

/// One button on the menu.
void menuButton(Btn b)
{
    Out out;
    int moveTo        = -1;
    bool folderMode   = false;
    int folderNo      = 0;
    {
        std::lock_guard<std::mutex> lock(sMutex);
        if (!sUiReady) {
            return;
        }
        out    = press(sUi, b);
        moveTo     = sUi.moveTo;
        folderMode = sUi.folderMode;
        folderNo   = sUi.folderNo;
        if (out == Out::Uninstall) {
            startUninstall();
        } else if (out == Out::UninstallFolder) {
            startFolderUninstall();
        }
    }
    if (out == Out::Close) {
        if (sRestartOnClose) {
            sSession.request(folderMode ? Op::PruneFolder : Op::Prune, folderNo, nowMs());
            relaunchMenu();
        } else {
            sSession.close();
        }
    } else if (out == Out::Move) {
        sSession.request(Op::Move, moveTo, nowMs());
        relaunchMenu();
    }
}

/// The edit that has to happen between two Menu runs.
void applyPending(Op op)
{
    const Target t = sSession.target();
    std::string path;
    Layout layout;
    if (!ops::findLayout(t.id, path, layout)) {
        logf("apply: layout with %016llX not found", static_cast<unsigned long long>(t.id));
        return;
    }
    bool changed = false;
    if (op == Op::PruneFolder) {
        for (const uint64_t id : sFolderDone) {
            changed = layout.remove(id) || changed;
        }
        if (sFolderAllOk) { // everything in it is gone: the folder goes too
            const bool gone = layout.removeFolder(sSession.folder());
            logf("apply: folder %d deleted -> %d", sSession.folder(), int(gone));
            changed = gone || changed;
        } else {
            logf("apply: folder %d kept, something in it did not go", sSession.folder());
        }
        logf("apply: %zu icon(s) cleared from the layout", sFolderDone.size());
    } else if (op == Op::Move) {
        const MoveResult r = layout.move(t.id, sSession.folder());
        logf("apply: move %016llX to folder %d -> %d", static_cast<unsigned long long>(t.id), sSession.folder(), int(r));
        changed = r == MoveResult::Ok;
    } else {
        changed = layout.remove(t.id);
        logf("apply: prune %016llX -> %d", static_cast<unsigned long long>(t.id), int(changed));
    }
    if (changed && !ops::writeLayout(path, layout)) {
        logf("apply: the layout file was not changed");
    }
}

// ---------------------------------------------------------------- controllers

Btn buttonFrom(uint32_t triggered, uint32_t up, uint32_t down, uint32_t a, uint32_t b)
{
    return (triggered & a) ? Btn::A : (triggered & b) ? Btn::B : (triggered & up) ? Btn::Up : (triggered & down) ? Btn::Down : Btn::None;
}

void overlayInput(Btn b, uint64_t now)
{
    if (b == Btn::B && sWorking && now - sWorkStart > 20000 && sNav.accept(b, now)) {
        logf("the uninstall did not answer in 20 s: closing the menu");
        sWorking = false;
        sSession.close();
        return;
    }
    if (sNav.accept(b, now)) {
        menuButton(b);
    }
}

} // namespace

// ---------------------------------------------------------------- plugin

static void enabledChanged(ConfigItemBoolean *, bool value)
{
    sEnabled = value;
    WUPSStorageAPI::Store("enabled", value);
}

static void instantChanged(ConfigItemBoolean *, bool value)
{
    sInstant = value;
    WUPSStorageAPI::Store("instant", value);
}

static void probeChanged(ConfigItemBoolean *, bool value)
{
    sProbe = value;
    WUPSStorageAPI::Store("probe", value);
}

static WUPSConfigAPICallbackStatus configOpened(WUPSConfigCategoryHandle rootHandle)
{
    sConfigOpen = true;
    WUPSConfigCategory root(rootHandle);
    try {
        root.add(WUPSConfigItemBoolean::Create("enabled", tr(sLang, Str::Config), true, sEnabled, enabledChanged));
        root.add(WUPSConfigItemBoolean::Create("instant", "Instant menu (experimental, takes effect after a reboot)", false, sInstant, instantChanged));
        root.add(WUPSConfigItemBoolean::Create("probe", "Probe (developer): Y scans the Menu's memory", false, sProbe, probeChanged));
    } catch (...) {
        return WUPSCONFIG_API_CALLBACK_RESULT_ERROR;
    }
    return WUPSCONFIG_API_CALLBACK_RESULT_SUCCESS;
}

static void configClosed()
{
    WUPSStorageAPI::SaveStorage();
    sConfigOpen = false;
}

INITIALIZE_PLUGIN()
{
    selecthook::init();
    sMenuTitleId   = _SYSGetSystemApplicationTitleId(SYSTEM_APP_ID_WII_U_MENU);
    sHealthTitleId = _SYSGetSystemApplicationTitleId(SYSTEM_APP_ID_HEALTH_AND_SAFETY);
    sLang        = readLanguage();
    WUPSConfigAPIOptionsV1 opts = {.name = "WiiUContext"};
    if (WUPSConfigAPI_Init(opts, configOpened, configClosed) != WUPSCONFIG_API_RESULT_SUCCESS) {
        OSReport("WiiUContext: failed to init config api\n");
    }
    WUPSStorageAPI::GetOrStoreDefault("enabled", sEnabled, true);
    WUPSStorageAPI::GetOrStoreDefault("probe", sProbe, false);
    WUPSStorageAPI::GetOrStoreDefault("instant", sInstant, false);
    WUPSStorageAPI::SaveStorage();
}

ON_APPLICATION_START()
{
    sInMenu = OSGetTitleID() == sMenuTitleId;
    const Op op = sSession.onStart(sInMenu);
    if (!sInMenu) {
        return;
    }
    openLog();
    sSeenVpad = sSeenKpad = sSeenFrame = false;
    sLang = readLanguage();
    {
        std::lock_guard<std::mutex> lock(sMutex);
        sUiReady        = false;
        sUiShownRev     = ~0u;
        sRestartOnClose = false;
        sWorking        = false;
    }
    logf("menu start: enabled=%d op=%d phase=%d", int(sEnabled), int(op), int(sSession.phase()));
    if (ops::markerExists("patch.lock")) {
        ops::markerSet("patch.disabled");
        ops::markerClear("patch.lock");
        logf("select hook: the last run did not get past the patch: it is switched off for good (delete wiiu/wiiucontext/patch.disabled to try again)");
    }
    if (ops::markerExists("probe.lock")) {
        ops::markerSet("probe.disabled");
        ops::markerClear("probe.lock");
        logf("probe: the last run did not get past a scan: the probe is switched off for good (delete wiiu/wiiucontext/probe.disabled to try again)");
    }
    sPatchTried = false;
    sPatchAt    = nowMs() + 4000;
    if (!sEnabled) {
        sSession.close();
        return;
    }
    if (op == Op::Move || op == Op::Prune || op == Op::PruneFolder) {
        applyPending(op);
    }
}

ON_APPLICATION_ENDS()
{
    overlay::release();
    closeLog();
}

// ---------------------------------------------------------------- hooks

DECL_FUNCTION(int32_t, VPADRead, VPADChan chan, VPADStatus *buffers, uint32_t count, VPADReadError *outError)
{
    VPADReadError error  = VPAD_READ_NO_SAMPLES;
    const int32_t result = real_VPADRead(chan, buffers, count, &error);
    if (outError != nullptr) {
        *outError = error;
    }
    if (chan != VPAD_CHAN_0 || error != VPAD_READ_SUCCESS || result <= 0 || !active()) {
        return result;
    }
    const uint64_t now = nowMs();
    if (!sSeenVpad) {
        sSeenVpad = true;
        logf("VPADRead hook is running");
    }
    tickSession(now);
    if (sSession.phase() == Phase::Overlay) {
        uint32_t triggered = 0;
        for (int32_t i = 0; i < result; i++) {
            triggered |= buffers[i].trigger;
        }
        overlayInput(buttonFrom(triggered, VPAD_BUTTON_UP, VPAD_BUTTON_DOWN, VPAD_BUTTON_A, VPAD_BUTTON_B), now);
        for (int32_t i = 0; i < result; i++) { // the Menu sees nothing while the context menu is open
            VPADStatus &s = buffers[i];
            s.hold &= VPAD_BUTTON_HOME;
            s.trigger &= VPAD_BUTTON_HOME;
            s.release &= VPAD_BUTTON_HOME;
            s.leftStick.x = s.leftStick.y = s.rightStick.x = s.rightStick.y = 0;
            s.tpNormal.touched = s.tpFiltered1.touched = s.tpFiltered2.touched = 0;
        }
        dialogCloser(now);
        if (sInjectorB.active() && sInjectPad == Pad::GamePad) {
            const Injector::Out o = sInjectorB.next();
            for (int32_t i = 0; i < result; i++) {
                applyInjected(o, VPAD_BUTTON_B, buffers[i].hold, buffers[i].trigger, buffers[i].release);
            }
        }
        return result;
    }
    for (int32_t i = 0; i < result; i++) {
        const bool yTrigger = (buffers[i].trigger & VPAD_BUTTON_Y) != 0;
        const bool fresh    = sGate.feed(now, VPAD_BUTTON_Y, buffers[i].hold, buffers[i].trigger, buffers[i].release);
        if (yTrigger && !fresh) {
            continue; // the same press seen again
        }
        if (fresh && sProbe) {
            runProbe();
            continue;
        }
        if (fresh) {
            const bool armed = sSession.arm(now);
            logf("Y on the GamePad (%s, phase %d)", armed ? "arming" : "busy", int(sSession.phase()));
            if (armed) {
                sInjectPad = Pad::GamePad;
                sInjector.start();
            }
        }
    }
    if (sSession.phase() == Phase::Arming && sInjectPad == Pad::GamePad) {
        if (!sInjector.active() && sSession.wantsSecondPress(now)) {
            sInjector.start();
            logf("A again: the first one revealed no title (a folder opens at the first A; the second lands on its first icon)");
        }
        const Injector::Out o = sInjector.next();
        for (int32_t i = 0; i < result; i++) {
            applyInjected(o, VPAD_BUTTON_A, buffers[i].hold, buffers[i].trigger, buffers[i].release);
        }
    }
    if (sInjectorB.active() && sInjectPad == Pad::GamePad) { // the B that closes a folder A opened
        const Injector::Out o = sInjectorB.next();
        for (int32_t i = 0; i < result; i++) {
            applyInjected(o, VPAD_BUTTON_B, buffers[i].hold, buffers[i].trigger, buffers[i].release);
        }
    }
    return result;
}

// One controller sample of the Pro or the Classic Controller: the same handling as the GamePad's.
static void padSample(KPADChan chan, Pad pad, uint32_t yBit, uint32_t aBit, uint32_t upBit, uint32_t downBit, uint32_t bBit, uint32_t &hold,
                      uint32_t &trigger, uint32_t &release, KPADVec2D &left, KPADVec2D &right, Btn &nav, uint64_t now)
{
    if (sSession.phase() == Phase::Overlay) {
        const Btn b = buttonFrom(trigger, upBit, downBit, aBit, bBit);
        nav         = b != Btn::None ? b : nav;
        hold = trigger = release = 0;
        left = right = KPADVec2D{0, 0};
        return;
    }
    if (!sGate.feed(now, yBit, hold, trigger, release)) {
        return;
    }
    if (sProbe) {
        runProbe();
    } else if (sSession.arm(now)) {
        sInjectPad  = pad;
        sInjectChan = chan;
        sInjector.start();
        logf("Y on a controller (%d)", int(pad));
    }
}

DECL_FUNCTION(uint32_t, KPADReadEx, KPADChan chan, KPADStatus *data, uint32_t size, KPADError *outError)
{
    const uint32_t result = real_KPADReadEx(chan, data, size, outError);
    if (data == nullptr || result == 0 || !active()) {
        return result;
    }
    const uint64_t now = nowMs();
    if (!sSeenKpad) {
        sSeenKpad = true;
        logf("KPADReadEx hook is running (extension %d)", int(data[0].extensionType));
    }
    tickSession(now);
    Btn nav          = Btn::None;
    const Phase phase = sSession.phase();
    Injector::Out inject = Injector::Out::None;
    Injector::Out injectB = Injector::Out::None;
    if (phase == Phase::Overlay) {
        dialogCloser(now);
    }
    if (sInjectorB.active() && sInjectPad != Pad::GamePad && sInjectChan == chan) {
        injectB = sInjectorB.next();
    }
    if (phase == Phase::Arming && sInjectPad != Pad::GamePad && sInjectChan == chan) {
        if (!sInjector.active() && sSession.wantsSecondPress(now)) {
            sInjector.start();
            logf("A again: the first one revealed no title (a folder opens at the first A; the second lands on its first icon)");
        }
        inject = sInjector.next();
    }
    for (uint32_t i = 0; i < result && i < size; i++) {
        KPADStatus &s = data[i];
        if (s.extensionType == WPAD_EXT_PRO_CONTROLLER) {
            padSample(chan, Pad::Pro, WPAD_PRO_BUTTON_Y, WPAD_PRO_BUTTON_A, WPAD_PRO_BUTTON_UP, WPAD_PRO_BUTTON_DOWN, WPAD_PRO_BUTTON_B,
                      s.pro.hold, s.pro.trigger, s.pro.release, s.pro.leftStick, s.pro.rightStick, nav, now);
            if (inject != Injector::Out::None && sInjectPad == Pad::Pro) {
                applyInjected(inject, WPAD_PRO_BUTTON_A, s.pro.hold, s.pro.trigger, s.pro.release);
            }
            if (injectB != Injector::Out::None && sInjectPad == Pad::Pro) {
                applyInjected(injectB, WPAD_PRO_BUTTON_B, s.pro.hold, s.pro.trigger, s.pro.release);
            }
        } else if (s.extensionType == WPAD_EXT_CLASSIC || s.extensionType == WPAD_EXT_MPLUS_CLASSIC) {
            padSample(chan, Pad::Classic, WPAD_CLASSIC_BUTTON_Y, WPAD_CLASSIC_BUTTON_A, WPAD_CLASSIC_BUTTON_UP, WPAD_CLASSIC_BUTTON_DOWN,
                      WPAD_CLASSIC_BUTTON_B, s.classic.hold, s.classic.trigger, s.classic.release, s.classic.leftStick, s.classic.rightStick, nav, now);
            if (inject != Injector::Out::None && sInjectPad == Pad::Classic) {
                applyInjected(inject, WPAD_CLASSIC_BUTTON_A, s.classic.hold, s.classic.trigger, s.classic.release);
            }
            if (injectB != Injector::Out::None && sInjectPad == Pad::Classic) {
                applyInjected(injectB, WPAD_CLASSIC_BUTTON_B, s.classic.hold, s.classic.trigger, s.classic.release);
            }
        } else if (phase == Phase::Overlay) { // a Wii Remote on its own: navigate with it, hide it from the Menu
            const Btn b = buttonFrom(s.trigger, WPAD_BUTTON_UP, WPAD_BUTTON_DOWN, WPAD_BUTTON_A, WPAD_BUTTON_B);
            nav         = b != Btn::None ? b : nav;
            s.hold = s.trigger = s.release = 0;
        }
    }
    if (phase == Phase::Overlay) {
        overlayInput(nav, now);
    }
    return result;
}

// A result the Menu treats as "this title cannot start" (one of the codes its launch error handler knows).
constexpr int32_t kAbortLaunch = -0x835;

DECL_FUNCTION(int32_t, ACPCheckTitleLaunchByTitleListTypeEx, MCPTitleListType *title, uint32_t u2)
{
    if (sInMenu && title != nullptr) {
        static uint64_t lastLogged = 0;
        if (title->titleId != lastLogged) { // does the Menu check on focus, or only on launch?
            lastLogged = title->titleId;
            logf("launch check seen: %016llX %s (phase %d)", static_cast<unsigned long long>(title->titleId), title->path, int(sSession.phase()));
        }
        if (sSession.phase() == Phase::Overlay && !sSelfLaunch) {
            logf("launch check stopped: the context menu is open");
            return kAbortLaunch;
        }
        if (sSession.phase() == Phase::Arming && !sSelfLaunch) {
            // Every launch passes this check first, whichever function then starts the title: stop it here,
            // whatever it is, and have the Menu restart. The Menu may flash its "cannot start" message once.
            Target t;
            t.id = title->titleId;
            std::strncpy(t.path, title->path, sizeof t.path - 1);
            std::strncpy(t.device, title->indexedDevice, sizeof t.device - 1);
            t.valid = true;
            sSession.capture(t, nowMs());
            if (sSession.intercept(&t, nowMs())) {
                logf("launch check stopped for %016llX, restarting the menu (%s)", static_cast<unsigned long long>(t.id),
                     sSession.folderMode() ? "named late: the second A, so Y was on a folder" : "a game");
                relaunchMenu();
                return kAbortLaunch;
            }
        }
    }
    return real_ACPCheckTitleLaunchByTitleListTypeEx(title, u2);
}

DECL_FUNCTION(int32_t, _SYSLaunchTitleByPathFromLauncher, char *path, uint32_t u2)
{
    if (sInMenu && sSession.phase() == Phase::Arming) {
        const Target fromPath = targetFromPath(path != nullptr ? path : "");
        if (fromPath.valid && fromPath.id == sHealthTitleId) {
            // Homebrew on Menu already turned a homebrew launch into Health and Safety (it loads before this
            // plugin): the app is on its way, restarting the Menu now would start it instead.
            logf("a homebrew launch reached the plugin after Homebrew on Menu: it starts");
            sSession.close();
            return real__SYSLaunchTitleByPathFromLauncher(path, u2);
        }
        if (swallowLaunch("path", &fromPath)) {
            return 0;
        }
    } else if (swallowLaunch("path", nullptr)) {
        return 0;
    }
    return real__SYSLaunchTitleByPathFromLauncher(path, u2);
}

DECL_FUNCTION(void, _SYSLaunchTitleWithStdArgsInNoSplash, uint64_t titleId, SYSStandardArgsIn *stdArgs)
{
    Target t;
    t.id    = titleId;
    t.valid = true;
    if (swallowLaunch("stdargs", &t)) {
        return;
    }
    real__SYSLaunchTitleWithStdArgsInNoSplash(titleId, stdArgs);
}

// The Menu starts system apps by id. Varargs travel in registers r6 to r10 on this ABI: forward them all.
DECL_FUNCTION(void, OSLaunchTitlel, uint64_t titleId, int argc, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    Target t;
    t.id    = titleId;
    t.valid = true;
    if (swallowLaunch("OSLaunchTitlel", &t)) {
        return;
    }
    real_OSLaunchTitlel(titleId, argc, a0, a1, a2, a3, a4);
}

DECL_FUNCTION(void, OSLaunchTitlev, uint64_t titleId, int argc, char *argv[])
{
    Target t;
    t.id    = titleId;
    t.valid = true;
    if (swallowLaunch("OSLaunchTitlev", &t)) {
        return;
    }
    real_OSLaunchTitlev(titleId, argc, argv);
}

DECL_FUNCTION(int32_t, _SYSLaunchTitleWithPackFromLauncher, void *pack, uint32_t a, uint32_t b)
{
    if (swallowLaunch("pack", nullptr)) {
        return 0;
    }
    return real__SYSLaunchTitleWithPackFromLauncher(pack, a, b);
}

DECL_FUNCTION(void, GX2CopyColorBufferToScanBuffer, GX2ColorBuffer *colorBuffer, GX2ScanTarget scan_target)
{
    if (sInMenu) {
        maybeInstallPatch(nowMs());
    }
    if (sInMenu && !sSeenFrame) {
        sSeenFrame = true;
        logf("GX2 frame hook is running (format %d aa %d)", int(colorBuffer->surface.format), int(colorBuffer->surface.aa));
    }
    const Phase phase    = sInMenu ? sSession.phase() : Phase::Idle;
    const bool wantedTarget = scan_target == GX2_SCAN_TARGET_TV || scan_target == GX2_SCAN_TARGET_DRC;
    if (phase == Phase::Arming || phase == Phase::Bouncing) {
        // Hold the Menu's picture while the plugin finds the icon (a folder opening, a start dialog): see overlay::freeze.
        static int freezeFailures = 0;
        GX2Surface held;
        if (wantedTarget && (overlay::ready() || overlay::init(sLang)) && overlay::freeze(colorBuffer, scan_target, tr(sLang, Str::Working), &held)) {
            freezeFailures                = 0;
            const GX2Surface original = colorBuffer->surface;
            colorBuffer->surface      = held;
            real_GX2CopyColorBufferToScanBuffer(colorBuffer, scan_target);
            colorBuffer->surface = original;
            return;
        }
        if (++freezeFailures == 1) {
            logf("overlay: the frame could not be held, the Menu stays visible");
        }
    } else if (sInMenu) {
        overlay::thaw();
    }
    if (phase == Phase::Overlay && wantedTarget && prepareUi()) {
        GX2Surface composed;
        static int failures = 0;
        if (overlay::compose(colorBuffer, scan_target, &composed)) {
            failures = 0;
            const GX2Surface original = colorBuffer->surface;
            colorBuffer->surface      = composed;
            real_GX2CopyColorBufferToScanBuffer(colorBuffer, scan_target);
            colorBuffer->surface = original;
            return;
        }
        if (++failures >= 120) { // a panel that cannot be drawn must not keep the buttons away from the Menu
            logf("overlay: the panel could not be drawn, closing it");
            failures = 0;
            sSession.close();
        }
    }
    real_GX2CopyColorBufferToScanBuffer(colorBuffer, scan_target);
}

WUPS_MUST_REPLACE_FOR_PROCESS(VPADRead, WUPS_LOADER_LIBRARY_VPAD, VPADRead, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(KPADReadEx, WUPS_LOADER_LIBRARY_PADSCORE, KPADReadEx, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(GX2CopyColorBufferToScanBuffer, WUPS_LOADER_LIBRARY_GX2, GX2CopyColorBufferToScanBuffer, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPCheckTitleLaunchByTitleListTypeEx, WUPS_LOADER_LIBRARY_NN_ACP, ACPCheckTitleLaunchByTitleListTypeEx, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(_SYSLaunchTitleByPathFromLauncher, WUPS_LOADER_LIBRARY_SYSAPP, _SYSLaunchTitleByPathFromLauncher, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(_SYSLaunchTitleWithStdArgsInNoSplash, WUPS_LOADER_LIBRARY_SYSAPP, _SYSLaunchTitleWithStdArgsInNoSplash, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(OSLaunchTitlel, WUPS_LOADER_LIBRARY_COREINIT, OSLaunchTitlel, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(OSLaunchTitlev, WUPS_LOADER_LIBRARY_COREINIT, OSLaunchTitlev, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(_SYSLaunchTitleWithPackFromLauncher, WUPS_LOADER_LIBRARY_SYSAPP, _SYSLaunchTitleWithPackFromLauncher, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
