// Console side of the actions: the log, SD card files, MCP uninstall and the layout file.
#include <coreinit/cache.h>
#include <coreinit/mcp.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <dirent.h>
#include <mocha/mocha.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <malloc.h>

#include "platform.h"

namespace wc {

namespace {

constexpr const char *kSdRoot   = "fs:/vol/external01";
constexpr const char *kAppsDir  = "fs:/vol/external01/wiiu/apps";
constexpr const char *kDataDir  = "fs:/vol/external01/wiiu/wiiucontext";
constexpr const char *kLogPath  = "fs:/vol/external01/wiiu/wiiucontext/wiiucontext.log";
constexpr const char *kLayout   = "BaristaAccountSaveFile.dat";
constexpr long kLogMaxBytes     = 256 * 1024;

bool sLogOn = false;

std::vector<std::string> listDir(const std::string &dir)
{
    std::vector<std::string> out;
    DIR *d = opendir(dir.c_str());
    if (d == nullptr) {
        return out;
    }
    while (const dirent *e = readdir(d)) {
        if (std::strcmp(e->d_name, ".") != 0 && std::strcmp(e->d_name, "..") != 0) {
            out.emplace_back(e->d_name);
        }
    }
    closedir(d);
    std::sort(out.begin(), out.end());
    return out;
}

bool isDir(const std::string &path)
{
    struct stat st {};
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool isFile(const std::string &path)
{
    struct stat st {};
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool isExecutable(const std::string &name)
{
    return hasExt(name, ".rpx") || hasExt(name, ".wuhb");
}

bool readFile(const std::string &path, std::vector<uint8_t> &out)
{
    FILE *f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) {
        return false;
    }
    out.clear();
    uint8_t buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) {
        out.insert(out.end(), buf, buf + n);
    }
    const bool ok = std::ferror(f) == 0;
    std::fclose(f);
    return ok;
}

bool writeFile(const std::string &path, const std::vector<uint8_t> &bytes)
{
    FILE *f = std::fopen(path.c_str(), "wb");
    if (f == nullptr) {
        return false;
    }
    const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size() && std::fflush(f) == 0;
    std::fclose(f);
    return ok;
}

/// Deletes a folder and everything in it. Only ever runs below the SD card's wiiu/apps.
bool removeTree(const std::string &path, int depth = 0)
{
    const std::string apps = std::string(kAppsDir) + "/";
    if (depth > 8 || path.size() <= apps.size() || path.compare(0, apps.size(), apps) != 0 || path.find("..") != std::string::npos) {
        return false;
    }
    bool ok = true;
    for (const std::string &name : listDir(path)) {
        const std::string child = path + "/" + name;
        if (isDir(child)) {
            ok = removeTree(child, depth + 1) && ok;
        } else {
            ok = std::remove(child.c_str()) == 0 && ok;
        }
    }
    return rmdir(path.c_str()) == 0 && ok;
}

std::string stamp()
{
    const std::time_t t = std::time(nullptr);
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y%m%d_%H%M%S", std::localtime(&t));
    return buf;
}

time_t mtimeOf(const std::string &path)
{
    struct stat st {};
    return stat(path.c_str(), &st) == 0 ? st.st_mtime : 0;
}

/// Layout files on the SD card (Homebrew on Menu keeps the Menu's saves there) and, through Mocha, on the console.
std::vector<std::string> layoutPaths(bool &mochaUsed)
{
    std::vector<std::string> out;
    const std::string plugin = std::string(kSdRoot) + "/wiiu/homebrew_on_menu_plugin";
    for (const std::string &serial : listDir(plugin)) {
        for (const std::string &account : listDir(plugin + "/" + serial + "/save")) {
            const std::string p = plugin + "/" + serial + "/save/" + account + "/" + kLayout;
            if (isFile(p)) {
                out.push_back(p);
            }
        }
    }
    mochaUsed = false;
    if (out.empty() && Mocha_InitLibrary() == MOCHA_RESULT_SUCCESS) {
        if (Mocha_MountFS("wc_mlc", nullptr, "/vol/storage_mlc01") == MOCHA_RESULT_SUCCESS) {
            mochaUsed = true;
            for (const char *region : {"10040000", "10040100", "10040200"}) {
                const std::string user = std::string("wc_mlc:/usr/save/00050010/") + region + "/user";
                for (const std::string &account : listDir(user)) {
                    const std::string p = user + "/" + account + "/" + kLayout;
                    if (isFile(p)) {
                        out.push_back(p);
                    }
                }
            }
        }
        if (!mochaUsed) {
            Mocha_DeInitLibrary();
        }
    }
    return out;
}

void closeMocha(bool used)
{
    if (used) {
        Mocha_UnmountFS("wc_mlc");
        Mocha_DeInitLibrary();
    }
}

} // namespace

// ---------------------------------------------------------------- log

// Every line opens the file, appends and closes it, so the log can be read over FTP while the Menu runs.
void openLog()
{
    mkdir((std::string(kSdRoot) + "/wiiu").c_str(), 0777);
    mkdir(kDataDir, 0777);
    struct stat st {};
    if (stat(kLogPath, &st) == 0 && st.st_size > kLogMaxBytes) {
        std::remove(kLogPath);
    }
    sLogOn = true;
}

void closeLog()
{
    sLogOn = false;
}

void logf(const char *fmt, ...)
{
    if (!sLogOn) {
        return;
    }
    FILE *f = std::fopen(kLogPath, "ab");
    if (f == nullptr) {
        return;
    }
    std::fprintf(f, "[%llu] ", static_cast<unsigned long long>(OSTicksToMilliseconds(OSGetSystemTime())));
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(f, fmt, ap);
    va_end(ap);
    std::fputc('\n', f);
    std::fclose(f);
}

namespace ops {

// ---------------------------------------------------------------- homebrew

std::vector<std::string> scanHomebrew()
{
    std::vector<std::string> out;
    for (const std::string &name : listDir(kAppsDir)) {
        const std::string path = std::string(kAppsDir) + "/" + name;
        if (isDir(path)) {
            for (const std::string &inner : listDir(path)) {
                if (isExecutable(inner)) {
                    out.push_back("wiiu/apps/" + name + "/" + inner);
                }
            }
        } else if (isExecutable(name)) {
            out.push_back("wiiu/apps/" + name);
        }
    }
    return out;
}

bool removeHomebrew(const std::string &relative)
{
    const size_t slash = relative.rfind('/');
    std::vector<std::string> siblings;
    if (slash != std::string::npos) {
        for (const std::string &name : listDir(std::string(kSdRoot) + "/" + relative.substr(0, slash))) {
            if (isExecutable(name)) {
                siblings.push_back(name);
            }
        }
    }
    const RemovalPlan plan = planRemoval(relative, siblings);
    if (!plan.ok) {
        logf("remove homebrew: refused %s", relative.c_str());
        return false;
    }
    if (plan.wholeDir) {
        logf("remove homebrew: folder %s", plan.dir.c_str());
        removeTree(std::string(kSdRoot) + "/" + plan.dir);
    } else {
        for (const std::string &file : plan.files) {
            const std::string full = std::string(kSdRoot) + "/" + file;
            if (isFile(full)) {
                logf("remove homebrew: file %s (%d)", file.c_str(), std::remove(full.c_str()));
            }
        }
    }
    return !isFile(std::string(kSdRoot) + "/" + relative);
}

// ---------------------------------------------------------------- MCP uninstall

namespace {
constexpr uint32_t kStackBytes = 0x10000;
constexpr int kPollMs          = 200;
constexpr int kIdlePolls       = 25;    // 5 s: how long to wait for MCP to start before believing it is done
constexpr int kMaxPolls        = 1500;  // 5 min

alignas(16) uint8_t sStack[kStackBytes];
OSThread sThread;
bool sThreadMade = false; // the thread of an earlier uninstall is joined before its stack is used again
Uninstaller *sRunning = nullptr;
} // namespace

int32_t uninstallEntry(int32_t, const char **)
{
    if (sRunning != nullptr) {
        sRunning->run();
    }
    return 0;
}

bool Uninstaller::start(const Target &target)
{
    if (state_.load() == State::Working || classify(target) != Kind::Installed) {
        return false;
    }
    if (sThreadMade) { // a folder uninstalls several titles in a row: the last thread is over (state Done), wait for its exit
        int exitCode = 0;
        OSJoinThread(&sThread, &exitCode);
        sThreadMade = false;
    }
    target_    = target;
    sRunning   = this;
    state_.store(State::Working);
    logf("uninstall: starting %s", target_.path);
    if (!OSCreateThread(&sThread, uninstallEntry, 0, nullptr, sStack + kStackBytes, kStackBytes, 16, OS_THREAD_ATTRIB_AFFINITY_ANY)) {
        logf("uninstall: could not create the thread");
        state_.store(State::Failed);
        return false;
    }
    sThreadMade = true;
    OSResumeThread(&sThread);
    return true;
}

void Uninstaller::run()
{
    logf("uninstall: thread running");
    const int32_t mcp = MCP_Open();
    logf("uninstall: MCP_Open -> %d", mcp);
    if (mcp < 0) {
        state_.store(State::Failed);
        return;
    }
    alignas(0x40) static MCPInstallTitleInfo info;
    alignas(0x40) static MCPInstallProgress progress;
    alignas(0x40) static MCPTitleListType titleInfo;
    if (target_.path[0] == '\0') { // only the id is known: ask MCP where the title is installed
        std::memset(&titleInfo, 0, sizeof titleInfo);
        const MCPError gerr = MCP_GetTitleInfo(mcp, target_.id, &titleInfo);
        logf("uninstall: MCP_GetTitleInfo(%016llX) -> %d path '%s'", static_cast<unsigned long long>(target_.id), int(gerr), titleInfo.path);
        if (gerr != 0 || !isTitlePath(titleInfo.path)) {
            logf("uninstall: refused, not an installed title path");
            MCP_Close(mcp);
            state_.store(State::Failed);
            return;
        }
        std::strncpy(target_.path, titleInfo.path, sizeof target_.path - 1);
    }
    std::memset(&info, 0, sizeof info);
    const MCPError err = MCP_UninstallTitleAsync(mcp, target_.path, &info);
    logf("uninstall: MCP_UninstallTitleAsync(%s) -> %d", target_.path, int(err));
    bool ok = err == 0;
    if (ok) {
        bool seen = false;
        int polls = 0;
        ok        = false;
        while (polls++ < kMaxPolls) {
            OSSleepTicks(OSMillisecondsToTicks(kPollMs));
            std::memset(&progress, 0, sizeof progress);
            const MCPError perr = MCP_InstallGetProgress(mcp, &progress);
            if (perr != 0) {
                logf("uninstall: progress query failed %d", int(perr));
                break;
            }
            if (progress.inProgress == 1) {
                seen = true;
            } else if (seen || polls > kIdlePolls) {
                ok = true;
                logf("uninstall: finished (seen running=%d, polls=%d)", int(seen), polls);
                break;
            }
        }
    }
    MCP_Close(mcp);
    state_.store(ok ? State::Done : State::Failed);
    logf("uninstall: %s", ok ? "done" : "failed");
}

// ---------------------------------------------------------------- markers

bool markerExists(const char *name)
{
    return isFile(std::string(kDataDir) + "/" + name);
}

void markerSet(const char *name)
{
    mkdir((std::string(kSdRoot) + "/wiiu").c_str(), 0777);
    mkdir(kDataDir, 0777);
    FILE *f = std::fopen((std::string(kDataDir) + "/" + name).c_str(), "wb");
    if (f != nullptr) {
        std::fputs("wiiucontext marker\n", f);
        std::fflush(f);
        std::fclose(f);
    }
}

void markerClear(const char *name)
{
    std::remove((std::string(kDataDir) + "/" + name).c_str());
}

// ---------------------------------------------------------------- layout

namespace {

bool loadNewest(const std::vector<std::string> &paths, uint64_t id, std::string &outPath, Layout &out)
{
    time_t best = -1;
    for (const std::string &p : paths) {
        std::vector<uint8_t> bytes;
        if (!readFile(p, bytes)) {
            continue;
        }
        std::optional<Layout> l = Layout::parse(std::move(bytes));
        if (!l || (id != 0 && !l->find(id))) {
            continue;
        }
        const time_t m = mtimeOf(p);
        if (m > best) {
            best    = m;
            outPath = p;
            out     = *l;
        }
    }
    return best >= 0;
}

} // namespace

bool findLayout(uint64_t id, std::string &path, Layout &out)
{
    bool mocha = false;
    const std::vector<std::string> paths = layoutPaths(mocha);
    const bool ok                        = loadNewest(paths, id, path, out);
    closeMocha(mocha);
    logf("layout: %zu file(s), id %016llx -> %s", paths.size(), static_cast<unsigned long long>(id), ok ? path.c_str() : "none");
    return ok;
}

bool findAnyLayout(std::string &path, Layout &out)
{
    return findLayout(0, path, out);
}

bool writeLayout(const std::string &path, const Layout &layout)
{
    // The console's own copy is reachable only through Mocha, which this call opens again.
    const bool onMlc = path.compare(0, 7, "wc_mlc:") == 0;
    bool mocha       = false;
    if (onMlc) {
        mocha = Mocha_InitLibrary() == MOCHA_RESULT_SUCCESS && Mocha_MountFS("wc_mlc", nullptr, "/vol/storage_mlc01") == MOCHA_RESULT_SUCCESS;
        if (!mocha) {
            return false;
        }
    }
    std::vector<uint8_t> before;
    bool ok = readFile(path, before);
    if (ok) {
        mkdir((std::string(kSdRoot) + "/wiiu").c_str(), 0777);
        mkdir(kDataDir, 0777);
        const std::string backupDir = std::string(kDataDir) + "/backup";
        mkdir(backupDir.c_str(), 0777);
        char ms[16];
        std::snprintf(ms, sizeof ms, "_%03u", unsigned(OSTicksToMilliseconds(OSGetSystemTime()) % 1000));
        const std::string backup = backupDir + "/BaristaAccountSaveFile_" + stamp() + ms + ".dat";
        std::vector<uint8_t> check;
        ok = writeFile(backup, before) && readFile(backup, check) && check == before;
        logf("layout: backup %s %s", backup.c_str(), ok ? "ok" : "FAILED");
    }
    if (ok) {
        std::vector<uint8_t> after;
        ok = writeFile(path, layout.bytes()) && readFile(path, after) && after == layout.bytes();
        if (!ok) {
            logf("layout: write did not verify, restoring the old file (the backup is intact)");
            logf("layout: restore %s", writeFile(path, before) ? "ok" : "FAILED, copy the backup over the layout file by hand");
        } else {
            logf("layout: wrote %s", path.c_str());
        }
    }
    closeMocha(mocha);
    return ok;
}

} // namespace ops

} // namespace wc
