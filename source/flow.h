// The context menu's behavior: pages and navigation, the Y gate, the A injector and the session
// that carries a request across the Menu's restart. Pure logic, tested on the host.
#pragma once

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "draw.h"
#include "i18n.h"
#include "layout.h"
#include "title.h"

namespace wc {

// ---------------------------------------------------------------- the context menu

enum class Btn : uint8_t { None, Up, Down, A, B };
enum class Page : uint8_t { Actions, Confirm, Folders, Message, Working };
enum class Out : uint8_t { None, Close, Uninstall, Move, UninstallFolder };

/// A place to move an icon to. Number 0 is the Home, outside every folder.
struct Choice {
    int number = 0;
    std::string name;
    int used  = 0;
    bool full = false;
};

struct Ui {
    Page page = Page::Actions;
    int sel   = 0;
    Target target;
    Kind kind = Kind::Unknown;
    std::string name;               ///< What the header shows: the title's name.
    bool hasLayout = false;         ///< The layout file was read.
    bool found     = false;         ///< The icon is in the layout.
    int inFolder   = 0;             ///< Where the icon sits now (0: Home).
    std::vector<FolderRef> folders; ///< Folder icons of the Home.
    Str message = Str::Failed;      ///< Text of Page::Message.
    bool fatal  = false;            ///< Closing the message closes the menu.
    int moveTo  = -1;               ///< Set with Out::Move.
    uint32_t rev = 0;               ///< Changes whenever something the screen shows changes.
    // Folder mode: Y was pressed on a folder, and the menu offers to uninstall what is inside and delete it.
    bool folderMode = false;
    int folderNo    = 0;
    std::vector<uint64_t> items; ///< Title ids inside the folder.
};

constexpr int kActionCount = 3; // Uninstall, Move, Cancel

/// Places the icon can go: the Home (when it is in a folder) and every other folder.
inline std::vector<Choice> choices(const Ui &ui)
{
    std::vector<Choice> out;
    if (ui.inFolder != 0) {
        out.push_back({0, "", 0, false});
    }
    for (const FolderRef &f : ui.folders) {
        if (f.number != ui.inFolder) {
            out.push_back({f.number, f.name, f.used, f.full});
        }
    }
    return out;
}

inline Ui openUi(const Target &t, const std::string &name, const Layout *layout)
{
    Ui ui;
    ui.target = t;
    ui.kind   = classify(t);
    ui.name   = name;
    if (layout != nullptr) {
        ui.hasLayout = true;
        ui.folders   = layout->folders();
        if (t.valid) {
            if (const auto at = layout->find(t.id)) {
                ui.found    = true;
                ui.inFolder = at->folder;
            }
        }
    }
    if (!t.valid) {
        ui.page    = Page::Message;
        ui.message = Str::Unknown;
        ui.fatal   = true;
    }
    return ui;
}

inline void say(Ui &ui, Str message, bool fatal);
inline void goTo(Ui &ui, Page p, int sel);

/// The menu for a folder, opened from one icon found inside it (the first one the Menu revealed after A opened
/// the folder). A title that is not in any folder means the press was not on a folder: nothing is offered.
inline Ui openFolderUi(const Target &inside, const Layout *layout)
{
    Ui ui;
    ui.folderMode = true;
    ui.target     = inside;
    if (layout == nullptr) {
        ui.hasLayout = false;
        say(ui, Str::NoLayout, true);
        return ui;
    }
    ui.hasLayout = true;
    ui.folders   = layout->folders();
    const auto at = inside.valid ? layout->find(inside.id) : std::nullopt;
    if (!at || at->folder == 0) {
        say(ui, Str::Unknown, true);
        return ui;
    }
    ui.found    = true;
    ui.folderNo = at->folder;
    ui.inFolder = at->folder;
    ui.items    = layout->folderIds(at->folder);
    for (const FolderRef &f : ui.folders) {
        if (f.number == at->folder) {
            ui.name = f.name;
        }
    }
    for (const uint64_t id : ui.items) {
        Target t;
        t.id    = id;
        t.valid = true;
        const Kind k = classify(t);
        if (k != Kind::Homebrew && k != Kind::Installed) {
            say(ui, Str::FolderBlocked, true); // a system title or a disc sits in there: the folder cannot be emptied
            return ui;
        }
    }
    goTo(ui, Page::Confirm, 1); // "No" is the default
    return ui;
}

inline void say(Ui &ui, Str message, bool fatal)
{
    ui.page    = Page::Message;
    ui.message = message;
    ui.fatal   = fatal;
    ui.sel     = -1;
}

inline void goTo(Ui &ui, Page p, int sel)
{
    ui.page = p;
    ui.sel  = sel;
}

/// One button press on the menu; says what the caller has to do.
inline Out press(Ui &ui, Btn b)
{
    Out out   = Out::None;
    auto step = [&](int count) {
        if (count <= 0) {
            return;
        }
        if (b == Btn::Up) {
            ui.sel = (ui.sel + count - 1) % count;
        } else if (b == Btn::Down) {
            ui.sel = (ui.sel + 1) % count;
        }
    };
    switch (ui.page) {
        case Page::Actions:
            step(kActionCount);
            if (b == Btn::B || (b == Btn::A && ui.sel == 2)) {
                out = Out::Close;
            } else if (b == Btn::A && ui.sel == 0) {
                if (ui.kind == Kind::Homebrew || ui.kind == Kind::Installed) {
                    goTo(ui, Page::Confirm, 1);
                } else {
                    say(ui, ui.kind == Kind::Protected ? Str::Protected : ui.kind == Kind::Disc ? Str::Disc : Str::Unknown, false);
                }
            } else if (b == Btn::A && ui.sel == 1) {
                if (!ui.hasLayout || !ui.found) {
                    say(ui, Str::NoLayout, false);
                } else if (choices(ui).empty()) {
                    say(ui, Str::NoFolders, false);
                } else {
                    goTo(ui, Page::Folders, 0);
                }
            }
            break;
        case Page::Confirm:
            step(2);
            if (b == Btn::B || (b == Btn::A && ui.sel != 0)) {
                if (ui.folderMode) {
                    out = Out::Close; // there is no list of actions behind a folder
                } else {
                    goTo(ui, Page::Actions, 0);
                }
            } else if (b == Btn::A) {
                goTo(ui, Page::Working, -1);
                out = ui.folderMode ? Out::UninstallFolder : Out::Uninstall;
            }
            break;
        case Page::Folders: {
            const std::vector<Choice> list = choices(ui);
            step(int(list.size()));
            if (list.empty() || b == Btn::B) {
                goTo(ui, Page::Actions, 1);
            } else if (b == Btn::A) {
                const Choice &c = list[size_t(ui.sel)];
                if (c.full) {
                    say(ui, Str::FolderFull, false);
                } else {
                    ui.moveTo = c.number;
                    goTo(ui, Page::Working, -1);
                    out = Out::Move;
                }
            }
            break;
        }
        case Page::Message:
            if (b == Btn::A || b == Btn::B) {
                if (ui.fatal) {
                    out = Out::Close;
                } else {
                    goTo(ui, Page::Actions, 0);
                }
            }
            break;
        case Page::Working:
            break;
    }
    ui.rev++;
    return out;
}

/// The result of the uninstall, once it is over.
inline void finishUninstall(Ui &ui, bool ok)
{
    say(ui, ok ? Str::Done : Str::Failed, ok);
    ui.rev++;
}

/// What the panel shows: a header, lines, which line is selected (-1: none) and the hint.
struct Screen {
    std::string header;
    std::vector<std::string> lines;
    std::vector<Icon> icons;   ///< One per line (None for a plain text block).
    std::vector<uint8_t> danger; ///< One per line: 0 plain, 1 the action removes something (red text), 2 as 1, and red when selected.
    int sel = -1;
    std::string hint;
};

inline std::string formatted(const char *format, const std::string &arg)
{
    char buf[256];
    std::snprintf(buf, sizeof buf, format, arg.c_str()); // NOLINT: the format comes from the constant text table
    return buf;
}

inline Screen buildScreen(const Ui &ui, Lang lang)
{
    Screen s;
    s.sel  = ui.sel;
    s.hint = tr(lang, Str::Hint);
    switch (ui.page) {
        case Page::Actions:
            s.header = ui.name;
            s.lines  = {tr(lang, Str::Uninstall), tr(lang, Str::Move), tr(lang, Str::Cancel)};
            s.icons  = {Icon::Trash, Icon::Folder, Icon::Close};
            s.danger = {1, 0, 0};
            break;
        case Page::Confirm:
            if (ui.folderMode) {
                std::string label = ui.name;
                if (label.empty()) {
                    char buf[64];
                    std::snprintf(buf, sizeof buf, tr(lang, Str::FolderN), ui.folderNo); // NOLINT: constant text table
                    label = buf;
                }
                label += " (" + std::to_string(ui.items.size()) + ")";
                s.header = formatted(tr(lang, Str::ConfirmFolder), label);
            } else {
                s.header = formatted(tr(lang, ui.kind == Kind::Homebrew ? Str::ConfirmHomebrew : Str::ConfirmInstalled), ui.name);
            }
            s.lines  = {tr(lang, Str::Yes), tr(lang, Str::No)};
            s.icons  = {Icon::Check, Icon::Close};
            s.danger = {2, 0};
            break;
        case Page::Folders:
            s.header = tr(lang, Str::PickFolder);
            for (const Choice &c : choices(ui)) {
                std::string label;
                if (c.number == 0) {
                    label = tr(lang, Str::HomeOutside);
                } else {
                    char buf[64];
                    std::snprintf(buf, sizeof buf, tr(lang, Str::FolderN), c.number); // NOLINT: constant text table
                    label = c.name.empty() ? buf : c.name;
                    label += "  " + std::to_string(c.used) + "/" + std::to_string(kFolderSlots);
                }
                s.lines.push_back(label);
                s.icons.push_back(c.number == 0 ? Icon::Home : Icon::Folder);
                s.danger.push_back(0);
            }
            break;
        case Page::Message:
            s.header = ui.name;
            s.lines  = {tr(lang, ui.message)};
            s.icons  = {Icon::None};
            s.danger = {0};
            s.sel    = -1;
            break;
        case Page::Working:
            s.header = ui.name;
            s.lines  = {tr(lang, Str::Working)};
            s.icons  = {Icon::None};
            s.danger = {0};
            s.sel    = -1;
            s.hint.clear();
            break;
    }
    return s;
}

// ---------------------------------------------------------------- controllers

/// Hides Y from the Menu and reports a fresh press. One physical press reaches the plugin several
/// times on the console (HomeSwap measured three for X), so presses closer than kDebounceMs count once.
struct YGate {
    static constexpr uint64_t kDebounceMs = 300;
    uint64_t last = 0;
    bool latched  = false;
    bool any      = false;

    bool feed(uint64_t now, uint32_t yBit, uint32_t &hold, uint32_t &trigger, uint32_t &release)
    {
        bool fresh = false;
        if (trigger & yBit) {
            if (!any || now - last >= kDebounceMs) {
                fresh = true;
                last  = now;
                any   = true;
            }
            latched = true;
        }
        if (latched) {
            hold &= ~yBit;
            trigger &= ~yBit;
            if (release & yBit) {
                latched = false;
            }
            release &= ~yBit;
        }
        return fresh;
    }
};

/// Navigation presses, each counted once: the same press reaches the plugin several times.
struct Nav {
    static constexpr uint64_t kDebounceMs = 250;
    uint64_t last[5] = {};
    bool seen[5]     = {};

    bool accept(Btn b, uint64_t now)
    {
        const int i = int(b);
        if (b == Btn::None || (seen[i] && now - last[i] < kDebounceMs)) {
            return false;
        }
        seen[i] = true;
        last[i] = now;
        return true;
    }
};

/// A button press made up sample by sample: one trigger, a few holds, one release (HomeSwap's shape,
/// which the Menu accepted).
class Injector {
public:
    enum class Out : uint8_t { None, Trigger, Hold, Release };
    static constexpr int kHoldSamples = 2; ///< A short press: a long hold may repeat in the Menu ("turbo A").

    void start() { step_ = 1; }
    bool active() const { return step_ != 0; }

    Out next()
    {
        if (step_ == 0) {
            return Out::None;
        }
        if (step_ == 1) {
            step_ = 2;
            return Out::Trigger;
        }
        if (step_ < 2 + kHoldSamples) {
            step_++;
            return Out::Hold;
        }
        step_ = 0;
        return Out::Release;
    }

private:
    int step_ = 0;
};

inline void applyInjected(Injector::Out o, uint32_t bit, uint32_t &hold, uint32_t &trigger, uint32_t &release)
{
    switch (o) {
        case Injector::Out::Trigger:
            hold |= bit;
            trigger |= bit;
            break;
        case Injector::Out::Hold:
            hold |= bit;
            break;
        case Injector::Out::Release:
            hold &= ~bit;
            release |= bit;
            break;
        case Injector::Out::None:
            break;
    }
}

// ---------------------------------------------------------------- the request that crosses the restart

enum class Phase : uint8_t {
    Idle,     ///< Nothing going on.
    Arming,   ///< Y was pressed; A is being sent so the Menu reveals which title is focused.
    Bouncing, ///< The Menu was told to restart.
    Overlay   ///< The context menu is on screen.
};

/// What the next Menu start has to do before the Menu reads its layout.
enum class Op : uint8_t { None, Show, Move, Prune, PruneFolder };

class Session {
public:
    static constexpr uint64_t kArmMs    = 4500; ///< The Menu checks the launch about 2.9 s after A (console log); a folder shows nothing, so waiting longer only keeps it open.
    static constexpr uint64_t kBounceMs = 15000; ///< The Menu should have restarted by now; if not, start over.
    /// A second A goes out this long after Y when the first revealed nothing: on a folder (opened by the first A) it lands
    /// on the first icon inside. The console log of v0.2.2 shows it is safe on a game too.
    static constexpr uint64_t kSecondMs = 900;
    /// The Menu names a title 1.9 to 2.4 s after the A that started it (game: 1.9 to 2.4 s after Y; first icon of a folder,
    /// reached by the second A: 2.87 s after Y, twice). A title named later than this came from the second A, so Y was on a folder.
    static constexpr uint64_t kFolderMs = 2650;

    Phase phase() const { return phase_.load(); }
    Op op() const { return op_; }
    const Target &target() const { return target_; }
    int folder() const { return folder_; }

    /// Y pressed in the Menu: start revealing the focused title. False when busy.
    bool arm(uint64_t now)
    {
        if (phase_.load() != Phase::Idle) {
            return false;
        }
        armedAt_  = now;
        captured_ = false;
        second_   = false;
        capturedAt_ = 0;
        target_   = Target{};
        phase_.store(Phase::Arming);
        return true;
    }

    /// The Menu's launch check reported the title it is about to start.
    void capture(const Target &t, uint64_t now = 0)
    {
        if (phase_.load() == Phase::Arming && !captured_) {
            target_     = t;
            captured_   = true;
            capturedAt_ = now;
        }
    }

    /// The Menu told, at once, which title the press selected: open the context menu now, with no restart.
    bool openNow(const Target &t)
    {
        if (phase_.load() != Phase::Arming) {
            return false;
        }
        target_     = t;
        captured_   = true;
        capturedAt_ = armedAt_; // named at once: a game
        op_         = Op::None;
        phase_.store(Phase::Overlay);
        return true;
    }

    /// The Menu is about to launch something. True when the launch must be swallowed and the Menu
    /// restarted instead. `fromArgs` is a title the launch call names itself, when it does.
    bool intercept(const Target *fromArgs, uint64_t now = 0)
    {
        if (phase_.load() != Phase::Arming) {
            return false;
        }
        if (!captured_ && fromArgs != nullptr) {
            target_     = *fromArgs;
            captured_   = true;
            capturedAt_ = now;
        }
        op_       = Op::Show;
        bouncedAt_ = now;
        phase_.store(Phase::Bouncing);
        return true;
    }

    /// The overlay asks for an action that needs the Menu restarted: the next start applies it.
    void request(Op op, int folder, uint64_t now = 0)
    {
        op_        = op;
        folder_    = folder;
        bouncedAt_ = now;
        phase_.store(Phase::Bouncing);
    }

    /// Gives up arming when the Menu never revealed a title (a folder, an empty position).
    void tick(uint64_t now)
    {
        const Phase p = phase_.load();
        if (p == Phase::Arming && now - armedAt_ >= kArmMs) {
            phase_.store(Phase::Idle);
        } else if (p == Phase::Bouncing && bouncedAt_ != 0 && now - bouncedAt_ >= kBounceMs) {
            op_ = Op::None; // the restart never came: forget the request
            phase_.store(Phase::Idle);
        }
    }

    /// True once, kSecondMs after Y, when the first A revealed no title yet: a second A is due.
    bool wantsSecondPress(uint64_t now)
    {
        if (phase_.load() == Phase::Arming && !captured_ && !second_ && now - armedAt_ >= kSecondMs) {
            second_ = true;
            return true;
        }
        return false;
    }

    /// The title came late enough to be the second A's: Y was pressed on a folder and the title is the first one inside it.
    bool folderMode() const { return captured_ && capturedAt_ >= armedAt_ && capturedAt_ - armedAt_ >= kFolderMs; }

    /// The overlay is over without a restart.
    void close()
    {
        op_ = Op::None;
        phase_.store(Phase::Idle);
    }

    /// A process starts. Returns what to do before the Menu reads its layout (Show is handled by the
    /// caller drawing the overlay).
    Op onStart(bool inMenu)
    {
        if (!inMenu || phase_.load() != Phase::Bouncing) {
            op_ = Op::None;
            phase_.store(Phase::Idle);
            return Op::None;
        }
        const Op todo = op_;
        op_           = Op::None;
        phase_.store(todo == Op::Show ? Phase::Overlay : Phase::Idle);
        return todo;
    }

private:
    std::atomic<Phase> phase_{Phase::Idle};
    Op op_ = Op::None;
    Target target_;
    int folder_       = 0;
    bool captured_    = false;
    bool second_      = false;
    uint64_t capturedAt_ = 0;
    uint64_t armedAt_ = 0;
    uint64_t bouncedAt_ = 0;
};

} // namespace wc
