
#include "core/WiiUMenuApp.hpp"
#include "core/DebugLog.hpp"
#include "core/Config.hpp"
#include "tutorial/TutorialActivity.hpp"
#include "screen_fit.hpp"
#include "usb/Mtp.hpp"
#include "services/SystemTime.hpp"
#include <nxui/Application.hpp>
#include <nxui/core/GpuDevice.hpp>
#include <fmt/format.h>
#ifdef SWITCHU_MENU
#include <nxui/core/Renderer.hpp>
#include <switchu/smi_protocol.hpp>
#include <switchu/file_log.hpp>
#endif
#include <switch.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#ifdef SWITCHU_MENU
#include <cstring>
#endif
#include <memory>

namespace {
constexpr size_t kMenuAppletHeapSize = 224u * 1024u * 1024u;
}

extern "C" {
#ifdef SWITCHU_HOMEBREW
    u32 __nx_applet_type = AppletType_Application;

    size_t __nx_heap_size = 0xD000000;
#else
    u32 __nx_applet_type = AppletType_LibraryApplet;
    u32 __nx_fs_num_sessions = 1;

    size_t __nx_heap_size = kMenuAppletHeapSize;

    TimeServiceType __nx_time_service_type = TimeServiceType_Menu;

    void __libnx_init_time(void);

    void __nx_win_init(void);
    void __nx_win_exit(void);

    // Weak in libnx (0): __nx_win_init opens this layer instead of creating one.
    extern u64 __nx_vi_layer_id;
#endif
}

namespace switchu::menu {

namespace {
// One default-display handle for both screen fit and vsync pacing. Screen fit
// used to open and close its own handle for every settings change; reusing this
// one keeps a single stable display so the vsync event stays valid.
ViDisplay g_display{};
Event g_displayVsync{};
bool g_displayOpen = false;
bool g_displayVsyncOpen = false;
bool g_displayVsyncTried = false;
// Set while the main loop exists, so a recreated display handle can also reset
// the frame pacer's measured panel period.
nxui::Application* g_pacingApp = nullptr;
}

bool initDisplayVsync() {
    if (!g_displayOpen) {
        if (R_FAILED(viOpenDefaultDisplay(&g_display)))
            return false;
        g_displayOpen = true;
        g_displayVsyncTried = false;
    }
    if (!g_displayVsyncOpen && !g_displayVsyncTried) {
        g_displayVsyncTried = true;
        if (R_SUCCEEDED(viGetDisplayVsyncEvent(&g_display, &g_displayVsync)))
            g_displayVsyncOpen = true;
    }
    return g_displayVsyncOpen;
}

bool waitDisplayVsync() {
    // The display/event is opened once at startup (and reacquired after wake
    // or a remount). Do not retry vi here every frame on hosts where it is not
    // available; the Application falls back to a swapchain-measured timer.
    if (!g_displayVsyncOpen)
        return false;
    // One signal per display refresh: 60 Hz stays 60, 70/120 Hz run faster. A
    // timeout only means the output stopped; the software pacer takes over
    // rather than parking the menu on a dead event.
    const Result rc = eventWait(&g_displayVsync, 50'000'000ULL);
    if (R_SUCCEEDED(rc)) {
        // Report the measured refresh once so a 70 Hz output can be told
        // apart from a 60 Hz event when diagnosing pacing.
        static uint64_t s_lastVsyncTick = 0;
        static uint64_t s_vsyncSum = 0;
        static uint32_t s_vsyncCount = 0;
        static bool s_vsyncRateLogged = false;
        if (!s_vsyncRateLogged) {
            const uint64_t vsyncNow = armGetSystemTick();
            if (s_lastVsyncTick != 0) {
                s_vsyncSum += vsyncNow - s_lastVsyncTick;
                if (++s_vsyncCount >= 300) {
                    const uint64_t freq = armGetSystemTickFreq();
                    DebugLog::log("[main] display vsync measured %.1f Hz",
                                  freq > 0 ? 300.0 * static_cast<double>(freq)
                                           / static_cast<double>(s_vsyncSum)
                                         : 0.0);
                    s_vsyncRateLogged = true;
                }
            }
            s_lastVsyncTick = vsyncNow;
        }
        return true;
    }
    // A timeout is a dead event (it happens on a HOME return opened while the
    // previous layer still owns the display). Returning success here made the
    // Application wait the full 50 ms timeout on every frame instead of falling
    // back to its timer pacer, which looked like a locked ~20 fps menu. Close
    // the event and report failure so the pacer takes over.
    eventClose(&g_displayVsync);
    g_displayVsyncOpen = false;
    g_displayVsyncTried = true;
    DebugLog::log("[main] display vsync timed out; using timer pacing");
    return false;
}

void refreshDisplayVsync() {
    // A new handle has its own vblank phase, so the pacer measures it again.
    if (g_pacingApp)
        g_pacingApp->invalidateDisplayPacing();
    if (g_displayVsyncOpen) {
        eventClose(&g_displayVsync);
        g_displayVsyncOpen = false;
    }
    if (g_displayOpen) {
        viCloseDisplay(&g_display);
        g_displayOpen = false;
    }
    g_displayVsyncTried = false;
    initDisplayVsync();
}

void shutdownDisplayVsync() {
    if (g_displayVsyncOpen) {
        eventClose(&g_displayVsync);
        g_displayVsyncOpen = false;
    }
    if (g_displayOpen) {
        viCloseDisplay(&g_display);
        g_displayOpen = false;
    }
    g_displayVsyncTried = false;
}

#ifdef SWITCHU_HOMEBREW
bool initScreenFitLayer(std::uint64_t) { return false; }
bool applyScreenUnderscan(int) { return true; }
#else
namespace {
bool ensureDisplay() {
    initDisplayVsync();
    return g_displayOpen;
}

u64 g_managedLayerId = 0;
// Daemon-forwarded Console/Handheld. Menu's appletGetOperationMode() cache is
// often frozen (library applet) — prefer this when callers pass -1 (#214).
int g_lastKnownOperationMode = -1;

// Stock "Adjust Screen Size" also updates display magnification so games and
// other layers shrink/grow — setsys alone is not enough (#214).
void applyTvDisplayMagnification(s32 fullW, s32 fullH, s32 w, s32 h) {
    if (!ensureDisplay())
        return;
    const s32 x = (fullW - w) / 2;
    const s32 y = (fullH - h) / 2;
    const Result rc = viSetDisplayMagnification(&g_display, x, y, w, h);
    DebugLog::log("[menu] display magnification %dx%d @ (%d,%d) rc=0x%X",
                  w, h, x, y, rc);
}
} // namespace

bool initScreenFitLayer(std::uint64_t managedLayerId) {
    if (managedLayerId == 0)
        return false;
    g_managedLayerId = managedLayerId;
    return applyScreenUnderscan(g_lastKnownOperationMode);
}

bool applyScreenUnderscan(int operationMode) {
    if (g_managedLayerId == 0)
        return false;

    // Open the display once here too: startup may be handheld, where the docked
    // logical-resolution query below is skipped, but the vsync pacer still
    // needs the event.
    ensureDisplay();

    ViLayer layer{};
    layer.initialized = true;
    layer.layer_id = g_managedLayerId;

    if (operationMode >= 0)
        g_lastKnownOperationMode = operationMode;

    int resolvedMode = operationMode;
    if (resolvedMode < 0)
        resolvedMode = g_lastKnownOperationMode;
    if (resolvedMode < 0)
        resolvedMode = static_cast<int>(appletGetOperationMode());
    else
        g_lastKnownOperationMode = resolvedMode;

    const AppletOperationMode mode = static_cast<AppletOperationMode>(resolvedMode);

    // Docked: size the managed layer toward the display's logical resolution
    // (underscan %). Handheld: always reset to 1280x720 — otherwise a prior dock
    // pass leaves the LCD stuck on a TV-sized layer.
    if (mode != AppletOperationMode_Console) {
        constexpr s32 kHandW = 1280;
        constexpr s32 kHandH = 720;
        const Result rc = viSetLayerSize(&layer, kHandW, kHandH);
        if (R_SUCCEEDED(rc))
            viSetLayerPosition(&layer, 0.f, 0.f);
        DebugLog::log("[menu] display mode=handheld layer %dx%d rc=0x%X",
                      kHandW, kHandH, rc);
        return R_SUCCEEDED(rc);
    }

    s32 fullW = 1920;
    s32 fullH = 1080;
    if (g_displayOpen) {
        s32 lw = 0, lh = 0;
        if (R_SUCCEEDED(viGetDisplayLogicalResolution(&g_display, &lw, &lh))
            && lw > 0 && lh > 0) {
            fullW = lw;
            fullH = lh;
        }
    }

    u32 underscan = 100;
    SetSysTvSettings tv{};
    if (R_SUCCEEDED(setsysGetTvSettings(&tv)) && tv.underscan >= 1 && tv.underscan <= 100)
        underscan = tv.underscan;

    const s32 w = fullW * static_cast<s32>(underscan) / 100;
    const s32 h = fullH * static_cast<s32>(underscan) / 100;

    const Result rc = viSetLayerSize(&layer, w, h);
    if (R_SUCCEEDED(rc)) {
        viSetLayerPosition(&layer, static_cast<float>(fullW - w) / 2.f,
                           static_cast<float>(fullH - h) / 2.f);
    }

    // Match stock System Settings: underscan must also resize the display
    // magnification, or games keep a black frame until you leave SwitchU (#214).
    applyTvDisplayMagnification(fullW, fullH, w, h);

    DebugLog::log("[menu] display mode=docked underscan=%u%% logical=%dx%d -> layer %dx%d rc=0x%X",
                  underscan, fullW, fullH, w, h, rc);
    return R_SUCCEEDED(rc);
}
#endif

} // namespace switchu::menu

#ifndef SWITCHU_HOMEBREW
extern "C" size_t g_switchuHeapSize;
extern "C" char* fake_heap_start;
extern "C" char* fake_heap_end;

namespace {
// Lean boot ladder. __libnx_initheap cannot see SD (sm/fs not up yet), so this
// is the only place the menu chooses how much Applet-pool memory it takes.
// A big heap (the old 304 MB -> 416 MB growth) squeezed the pool that games and
// other applets need, which made leaving a game stall. The heap now stays lean
// and never grows: image art is capped by GpuDevice's image budget instead.
// Returning HOME over a suspended game leaves much less pool memory, so keep
// lower rungs too; without a granted heap the menu cannot even start, which
// looks like a freeze on exit.
constexpr size_t kHeapLadderBootLean[] = {
    272u * 1024u * 1024u,
    256u * 1024u * 1024u,
    240u * 1024u * 1024u,
    kMenuAppletHeapSize,
    208u * 1024u * 1024u,
    192u * 1024u * 1024u,
    160u * 1024u * 1024u,
    128u * 1024u * 1024u,
    96u * 1024u * 1024u,
};

// Keep 64 MiB of the applet pool free for background services while a title
// is suspended, so HOME still has enough memory to paint instead of freezing
// or showing a black screen.
constexpr size_t kHeapHeadroom = 64u * 1024u * 1024u;

size_t heapCeilingLeavingHeadroom() {
    u64 total = 0, used = 0;
    if (R_SUCCEEDED(svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0)) &&
        R_SUCCEEDED(svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0)) &&
        total > used) {
        const size_t available = static_cast<size_t>(total - used);
        return available > kHeapHeadroom ? available - kHeapHeadroom : 0;
    }
    return 0; // unknown: do not filter rungs
}
}

size_t g_switchuHeapSize = 0;

extern "C" void __libnx_initheap(void) {
    void* address = nullptr;
    size_t granted = 0;
    const size_t ceiling = heapCeilingLeavingHeadroom();
    constexpr size_t lastRung =
        kHeapLadderBootLean[sizeof(kHeapLadderBootLean) / sizeof(kHeapLadderBootLean[0]) - 1];
    for (size_t requested : kHeapLadderBootLean) {
        if (ceiling != 0 && requested > ceiling && requested > lastRung)
            continue;
        if (R_SUCCEEDED(svcSetHeapSize(&address, requested))) {
            granted = requested;
            break;
        }
    }

    g_switchuHeapSize = granted;
    fake_heap_start = static_cast<char*>(address);
    fake_heap_end = static_cast<char*>(address) + granted;
    if (granted == 0) {
        static constexpr char kMsg[] = "[SwitchU-menu] heap grant failed: no rung fit\n";
        svcOutputDebugString(kMsg, sizeof(kMsg) - 1);
    }
}
#endif

#ifdef SWITCHU_HOMEBREW
extern "C" void userAppInit(void) {
    timeInitialize();
    // pl:u — shared fonts (JP/CN/KO) are unavailable through pl:s on [16.0.0+].
    plInitialize(PlServiceType_User);
    setInitialize();
    setsysInitialize();
    hidsysInitialize();
    accountInitialize(AccountServiceType_Application);
    psmInitialize();
    lblInitialize();
    romfsInit();
}

extern "C" void userAppExit(void) {
    lblExit();
    psmExit();
    accountExit();
    hidsysExit();
    setsysExit();
    setExit();
    plExit();
    timeExit();
    romfsExit();
}
#else
extern "C" void __appInit(void) {
    Result rc;

    svcOutputDebugString("[SwitchU-menu] __appInit start", 30);

    rc = smInitialize();
    if (R_FAILED(rc)) diagAbortWithResult(MAKERESULT(Module_Libnx, 500));

    rc = fsInitialize();
    if (R_FAILED(rc)) diagAbortWithResult(MAKERESULT(Module_Libnx, 501));

    rc = appletInitialize();
    if (R_FAILED(rc)) {
        svcOutputDebugString("[SwitchU-menu] appletInitialize FAIL", 37);
        diagAbortWithResult(MAKERESULT(Module_Libnx, 502));
    }
    svcOutputDebugString("[SwitchU-menu] appletInitialize OK", 34);

    rc = hidInitialize();
    if (R_FAILED(rc)) svcOutputDebugString("[SwitchU-menu] hidInitialize FAIL", 33);

    // On a HOME return / wake→Lock this can fail or answer before the clocks
    // are set; services/SystemTime recovers both later (and the daemon may
    // push a POSIX seed via applet InData).
    Result timeRc = timeInitialize();
    if (R_FAILED(timeRc)) {
        for (int attempt = 0; attempt < 3 && R_FAILED(timeRc); ++attempt) {
            svcSleepThread(50'000'000ULL);
            timeExit();
            timeRc = timeInitialize();
        }
    }
    __libnx_init_time();
    setsysInitialize();
    hidsysInitialize();
    setInitialize();
    hidsysInitialize();
    // pl:u — shared fonts (JP/CN/KO) are unavailable through pl:s on [16.0.0+].
    plInitialize(PlServiceType_User);
    psmInitialize();
    lblInitialize();
    splInitialize();
    accountInitialize(AccountServiceType_System);

    {
        SetSysFirmwareVersion fw = {};
        if (R_SUCCEEDED(setsysGetFirmwareVersion(&fw)))
            hosversionSet(MAKEHOSVERSION(fw.major, fw.minor, fw.micro) | BIT(31));
    }

    rc = fsdevMountSdmc();
    if (R_FAILED(rc)) {
        svcOutputDebugString("[SwitchU-menu] fsdevMountSdmc FAIL, retry", 42);
        svcSleepThread(100'000'000ULL);
        rc = fsdevMountSdmc();
    }

    switchu::FileLog::open("menu");
    DebugLog::openFileLog();
    DebugLog::log("[menu] __appInit complete (sd mount: 0x%X)", rc);
    DebugLog::log("[time] timeInitialize rc=0x%X", timeRc);
    switchu::services::system_time::logBootState();
    if (R_FAILED(timeRc))
        switchu::services::system_time::tryRecoverNow("appInit-retry");
    DebugLog::log("[menu] applet heap granted %zuKB (lean, no growth)",
                  g_switchuHeapSize / 1024u);

    rc = nsInitialize();
    if (R_FAILED(rc))
        DebugLog::log("[menu] nsInitialize FAILED: 0x%X", rc);
    else
        DebugLog::log("[menu] nsInitialize OK");

    // Single VI/layer probe before libnx's fatal BadGfxInit path.
    // Retrying viInitialize after a failure (e.g. 0xF601) was observed to panic VI
    // itself. Prefer an immediate clean exit; daemon delays at most one relaunch.
    {
        auto failGfxProbe = [](const char* step, Result rc) {
            // Sticky marker so daemon.log can correlate after a hard reboot.
            if (FILE* f = std::fopen("sdmc:/config/SwitchU/last_gfx_fail.txt", "w")) {
                std::fprintf(f, "step=%s rc=0x%X\n", step, rc);
                std::fflush(f);
                std::fclose(f);
                fsdevCommitDevice("sdmc");
            }
            switchu::FileLog::logCommit(
                "[menu] gfx probe %s fail rc=0x%X; clean exit (daemon may delay/skip relaunch)",
                step, rc);
            DebugLog::closeFileLog();
            switchu::FileLog::close();
            svcExitProcess();
        };

        // Only prove vi can be opened. Creating a probe layer here is
        // destructive: for an applet viCreateLayer asks AE for the managed
        // display layer, and closing it before libnx builds the real window
        // leaves the applet visible on the LCD but missing from the TV stack.
        const Result viRc = viInitialize(ViServiceType_Default);
        if (R_FAILED(viRc))
            failGfxProbe("viInitialize", viRc);
        viExit();
    }

    // A library applet's managed layer is left at 1280x720 by libnx, so docked
    // the UI sat unscaled in the middle of the 1080p output. Open the managed
    // layer ourselves (its id is needed to size it) and point libnx's default
    // window at it, then size it to the output with the console's TV underscan
    // setting (#214). Without an applet resource user id libnx would create a
    // stray layer that never follows the console to the TV.
    u64 managedLayerId = 0;
    {
        const u64 aruid = appletGetAppletResourceUserId();
        DebugLog::log("[menu] applet aruid=0x%llx type=%d mode=%d",
                      (unsigned long long)aruid, (int)appletGetAppletType(),
                      (int)appletGetOperationMode());
        const Result layerRc = appletCreateManagedDisplayLayer(&managedLayerId);
        DebugLog::log("[menu] managed layer rc=0x%X layer=0x%llx",
                      layerRc, (unsigned long long)managedLayerId);
        if (R_SUCCEEDED(layerRc) && managedLayerId)
            ::__nx_vi_layer_id = managedLayerId;
        else
            managedLayerId = 0;
    }

    __nx_win_init();
    {
        u32 winW = 0;
        u32 winH = 0;
        nwindowGetDimensions(nwindowGetDefault(), &winW, &winH);
        DebugLog::log("[menu] __nx_win_init done window=%ux%u", winW, winH);
    }

    if (managedLayerId)
        switchu::menu::initScreenFitLayer(managedLayerId);

    svcOutputDebugString("[SwitchU-menu] __appInit done", 29);
}

extern "C" void __appExit(void) {
    DebugLog::closeFileLog();
    switchu::FileLog::close();

    __nx_win_exit();

    nsExit();
    accountExit();
    splExit();
    lblExit();
    psmExit();
    plExit();

    hidExit();
    appletExit();

    setExit();
    hidsysExit();
    setsysExit();
    timeExit();

    fsdevUnmountAll();
    fsExit();
    smExit();
}

static switchu::smi::MenuStartMode readStartMode() {
    LibAppletArgs args{};
    AppletStorage stor{};
    if (R_SUCCEEDED(appletPopInData(&stor))) {
        s64 sz = 0;
        appletStorageGetSize(&stor, &sz);
        if (sz >= (s64)sizeof(LibAppletArgs)) {
            appletStorageRead(&stor, 0, &args, sizeof(args));
        }
        appletStorageClose(&stor);
    }
    return static_cast<switchu::smi::MenuStartMode>(args.LaVersion);
}

static switchu::smi::SystemStatus readSystemStatus() {
    switchu::smi::SystemStatus status{};
    AppletStorage stor{};
    if (R_SUCCEEDED(appletPopInData(&stor))) {
        s64 sz = 0;
        appletStorageGetSize(&stor, &sz);
        if (sz >= (s64)sizeof(switchu::smi::SystemStatus)) {
            appletStorageRead(&stor, 0, &status, sizeof(status));
        }
        appletStorageClose(&stor);
    }
    return status;
}

// Optional third InData from the daemon: POSIX UTC (+ TZ) for wall-clock
// seeding when time:s failed at __appInit (wake→Lock path).
static void readAndApplyDaemonPosixSeed() {
    AppletStorage stor{};
    if (R_FAILED(appletPopInData(&stor)))
        return;
    s64 sz = 0;
    appletStorageGetSize(&stor, &sz);
    switchu::smi::MenuTimeSeed seed{};
    if (sz >= (s64)sizeof(seed))
        appletStorageRead(&stor, 0, &seed, sizeof(seed));
    else if (sz >= (s64)sizeof(seed.posix_utc))
        appletStorageRead(&stor, 0, &seed.posix_utc, sizeof(seed.posix_utc));
    appletStorageClose(&stor);
    if (seed.posix_utc == 0)
        return;
    if (switchu::services::system_time::wallClockAvailable()) {
        DebugLog::log("[time] daemon time seed ignored (wall already ok) posix=%llu",
                      static_cast<unsigned long long>(seed.posix_utc));
        return;
    }
    switchu::services::system_time::seedFromDaemonPosix(
        seed.posix_utc, seed.tz_offset_sec, "applet-indata");
}
#endif

int main(int argc, char* argv[]) {
    (void)argc; (void)argv;

    std::srand(static_cast<unsigned>(std::time(nullptr)));

#ifdef SWITCHU_HOMEBREW
    DebugLog::openFileLog();
    DebugLog::log("[hb] main() entry");
    DebugLog::log("[main] applet config...");
#else
    DebugLog::log("[menu] main() entry");

    auto startMode = readStartMode();
    auto sysStatus = readSystemStatus();
    readAndApplyDaemonPosixSeed();

    DebugLog::log("[menu] start mode=%d lock_wake=%u parental=%u suspended=0x%016lX running=%d",
                  (int)startMode, static_cast<unsigned>(sysStatus.lock_wake),
                  static_cast<unsigned>(sysStatus.parental_lock),
                  sysStatus.suspended_app_id, sysStatus.app_running);

    {
        std::string sdPath = fmt::format("{}/shaders/", SD_ASSETS);
        nxui::Renderer::setShaderBasePath(sdPath);
        DebugLog::log("[menu] shader path: %s", sdPath.c_str());
    }
#endif

    nxui::GpuDevice::setLogSink([](const char* msg) { DebugLog::log("%s", msg); });

    DebugLog::log("[main] SDL_Init");
    if (SDL_Init(SDL_INIT_AUDIO) < 0)
        DebugLog::log("[main] SDL_Init FAILED: %s", SDL_GetError());

    DebugLog::log("[main] TTF_Init");
    if (TTF_Init() < 0)
        DebugLog::log("[main] TTF_Init FAILED: %s", TTF_GetError());

    DebugLog::log("[main] creating app...");
    const bool displayVsync = switchu::menu::initDisplayVsync();
    DebugLog::log("[main] display vsync pacing: %s",
                  displayVsync ? "on" : "fallback auto");
    {
        nxui::Application app;
        switchu::menu::g_pacingApp = &app;
        app.setFrameWaitCallback([]() { return switchu::menu::waitDisplayVsync(); });
#ifdef SWITCHU_HOMEBREW
        auto makeMenuActivity = [](bool fromTutorial = false) -> std::unique_ptr<nxui::Activity> {
            auto activity = std::make_unique<WiiUMenuApp>();
            activity->setTutorialStartupFade(fromTutorial);
            return activity;
        };
        AppConfig startupConfig;
        startupConfig.load();
        if (startupConfig.tutorialCompleted)
            app.setActivity(makeMenuActivity(false));
        else
            app.setActivity(std::make_unique<TutorialActivity>(makeMenuActivity));
        DebugLog::log("[hb] app.initialize...");
        if (app.initialize()) {
            DebugLog::log("[hb] app.run...");
            app.run();
        } else {
            DebugLog::log("[hb] app.initialize FAILED");
        }
        DebugLog::log("[hb] app.shutdown...");
        app.shutdown();
#else
        auto makeMenuActivity = [sysStatus, startMode](bool fromTutorial = false) -> std::unique_ptr<nxui::Activity> {
            auto activity = std::make_unique<WiiUMenuApp>();
            const bool startLocked =
                startMode == switchu::smi::MenuStartMode::LockScreen
                || sysStatus.lock_wake != 0
                || sysStatus.parental_lock != 0;
            activity->setStartupStatus(sysStatus,
                startMode == switchu::smi::MenuStartMode::AppletReturn,
                startLocked,
                startMode == switchu::smi::MenuStartMode::StartupBoot);
            activity->setTutorialStartupFade(fromTutorial);
            return activity;
        };
        AppConfig startupConfig;
        startupConfig.load();
        if (startupConfig.tutorialCompleted)
            app.setActivity(makeMenuActivity(false));
        else
            app.setActivity(std::make_unique<TutorialActivity>(makeMenuActivity));
        DebugLog::log("[menu] app.initialize...");
        if (app.initialize()) {
            DebugLog::log("[menu] starting USB MTP server...");
            switchu::usb::mtpStart();
            DebugLog::log("[menu] app.run...");
            app.run();
        } else {
            DebugLog::log("[menu] app.initialize FAILED");
        }
        DebugLog::log("[menu] stopping USB MTP server...");
        switchu::usb::mtpStop();
        DebugLog::log("[menu] app.shutdown...");
        app.shutdown();
#endif
    }

    switchu::menu::shutdownDisplayVsync();
    TTF_Quit();
    SDL_Quit();
#ifdef SWITCHU_HOMEBREW
    DebugLog::log("[hb] exit");
    DebugLog::closeFileLog();
#endif
#ifdef SWITCHU_MENU
    DebugLog::log("[menu] exit");
#endif
    return 0;
}
