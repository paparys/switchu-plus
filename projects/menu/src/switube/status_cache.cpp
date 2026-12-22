#include "switube/status_cache.hpp"

#include "core/BackgroundThread.hpp"
#include "core/DebugLog.hpp"
#include "switube/ipc_client.h"
#include "switube/ipc_worker.hpp"

#include <nxui/core/ThreadPool.hpp>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>

namespace switube_status {
namespace {

struct Cache {
    std::mutex mutex;
    SwitubeIpcStatus status{};
    SwitubeIpcBrowseHeader pageHeader{};
    std::vector<SwitubeIpcBrowseItem> pageItems;
    SwitubeIpcDownload download{};
    uint64_t capabilities = 0;
    uint64_t pageGeneration = UINT64_MAX;
    uint64_t statusMs = 0;
    uint64_t downloadMs = 0;
    bool hasStatus = false;
    bool hasCapabilities = false;
    bool hasPage = false;
    bool hasDownload = false;
    bool started = false;
    bool pollFailLogged = false;
    bool headerFailLogged = false;
    std::atomic<bool> run{false};
    std::atomic<bool> enabled{true};
    std::atomic<bool> watchDownload{false};
    std::atomic<bool> wake{false};
};

Cache& cache() {
    // Never destroyed: the poller thread may still touch it at process exit.
    static Cache* instance = new Cache();
    return *instance;
}

uint64_t nowMs() {
    return armTicksToNs(armGetSystemTick()) / UINT64_C(1000000);
}

// Runs on the service thread only. Every call uses the one shared session
// (g_switubeService in ipc_client.c), so no two Switube IPC calls overlap.
void pollOnce(Cache& c, int tick) {
    if (!switubeIpcIsRegistered()) {
        if (switubeIpcIsActive()) switubeIpcExit();
        return;
    }
    if (!switubeIpcIsActive()) {
        // smGetService waits while the service cannot accept a session. This
        // runs on the service thread, so the menu keeps drawing.
        if (R_FAILED(switubeIpcInitialize())) return;
        DebugLog::log("[yt-ipc] service session open");
    }
    SwitubeIpcStatus status{};
    if (R_FAILED(switubeIpcGetStatus(&status)) ||
        status.struct_size != sizeof(status) ||
        status.abi_version != SWITUBE_IPC_STATUS_ABI_VERSION) {
        if (!c.pollFailLogged) {
            c.pollFailLogged = true;
            DebugLog::log("[yt-ipc] status read failed");
        }
        switubeIpcExit();
        return;
    }
    if (c.pollFailLogged) {
        c.pollFailLogged = false;
        DebugLog::log("[yt-ipc] status read ok");
    }
    SwitubeIpcBrowseHeader header{};
    const bool headerOk =
        R_SUCCEEDED(switubeIpcGetBrowseHeader(&header)) &&
        header.struct_size == sizeof(header) &&
        header.abi_version == SWITUBE_IPC_BROWSE_ABI_VERSION;
    if (!headerOk) {
        if (!c.headerFailLogged) {
            c.headerFailLogged = true;
            DebugLog::log("[yt-ipc] header read failed");
        }
    } else if (c.headerFailLogged) {
        c.headerFailLogged = false;
        DebugLog::log("[yt-ipc] header read ok");
    }

    // Read the page items here, off the menu's drawing thread. Only a new
    // generation needs a read, so a page that does not change costs one call.
    std::vector<SwitubeIpcBrowseItem> items;
    bool pageReady = false;
    if (headerOk && header.state == SwitubeBrowseState_Ready) {
        bool needRead = true;
        {
            std::lock_guard<std::mutex> lock(c.mutex);
            needRead = !c.hasPage || c.pageGeneration != header.generation;
        }
        if (needRead) {
            const uint32_t count = std::min<uint32_t>(header.item_count, 32u);
            items.reserve(count);
            pageReady = true;
            for (uint32_t i = 0; i < count; ++i) {
                SwitubeIpcBrowseItem item{};
                if (R_FAILED(switubeIpcGetBrowseItem(i, &item)) ||
                    item.struct_size != sizeof(item) ||
                    item.abi_version != SWITUBE_IPC_BROWSE_ABI_VERSION ||
                    item.generation != header.generation) {
                    pageReady = false;
                    items.clear();
                    break;
                }
                items.push_back(item);
            }
        }
    }

    // Download progress is polled only while a screen or tool watches it, so
    // an idle menu never asks the service about downloads.
    SwitubeIpcDownload download{};
    bool downloadOk = false;
    if (c.watchDownload.load()) {
        downloadOk =
            R_SUCCEEDED(switubeIpcGetDownloadStatus(&download)) &&
            download.struct_size == sizeof(download) &&
            download.abi_version == SWITUBE_IPC_DOWNLOAD_ABI_VERSION;
    }

    // Capabilities are read less often, and always outside the cache lock:
    // a slow reply must never block a menu read.
    uint64_t caps = 0;
    const bool capsOk = tick % 4 == 0 &&
        R_SUCCEEDED(switubeIpcGetCapabilities(&caps));

    std::lock_guard<std::mutex> lock(c.mutex);
    c.status = status;
    c.statusMs = nowMs();
    c.hasStatus = true;
    if (headerOk) {
        c.pageHeader = header;
        c.hasPage = true;
        if (pageReady) {
            c.pageItems = std::move(items);
            c.pageGeneration = header.generation;
        }
    }
    if (downloadOk) {
        c.download = download;
        c.downloadMs = nowMs();
        c.hasDownload = true;
    }
    if (capsOk) {
        c.capabilities = caps;
        c.hasCapabilities = true;
    }
}

void clearLocked(Cache& c) {
    c.hasStatus = false;
    c.hasCapabilities = false;
    c.hasPage = false;
    c.hasDownload = false;
}

void loop() {
    Cache& c = cache();
    // Background cores with a low priority: service work must never take CPU
    // time from the menu's render thread.
    nxui::moveToWorkerCores();
    DebugLog::log("[yt-ipc] service thread started");
    int tick = 0;
    uint64_t lastPollMs = 0;
    bool wasEnabled = c.enabled.load();
    while (c.run.load()) {
        const bool enabled = c.enabled.load();
        if (enabled != wasEnabled) {
            wasEnabled = enabled;
            DebugLog::log("[yt-ipc] feature %s", enabled ? "enabled" : "disabled");
        }
        if (!enabled) {
            // Disabled feature: run the commands already queued (the pause
            // sent by the toggle), then close the session and stay quiet.
            switube_ipc::runQueuedJobs();
            if (switubeIpcIsActive()) switubeIpcExit();
            {
                std::lock_guard<std::mutex> lock(c.mutex);
                clearLocked(c);
            }
            tick = 0;
            lastPollMs = 0;
        } else {
            // Commands first, then one cache refresh every 500 ms. Commands
            // wake the thread at once but do not add extra poll traffic.
            switube_ipc::runQueuedJobs();
            const uint64_t now = nowMs();
            if (lastPollMs == 0 || now - lastPollMs >= 500) {
                lastPollMs = now;
                pollOnce(c, tick++);
            }
        }
        // Sleep until the next poll is due (at most 500 ms) in 10 ms steps. A
        // queued command wakes the thread at once, and the disabled path
        // never spins.
        int steps = 50;
        if (enabled) {
            const uint64_t elapsed = nowMs() - lastPollMs;
            if (elapsed < 500) {
                steps = static_cast<int>((500 - elapsed) / 10);
                if (steps < 1) steps = 1;
                if (steps > 50) steps = 50;
            }
        }
        for (int i = 0; i < steps && c.run.load(); ++i) {
            if (c.wake.exchange(false)) break;
            svcSleepThread(10000000ULL);
            if (!enabled && c.enabled.load()) break;
        }
    }
    if (switubeIpcIsActive()) switubeIpcExit();
}

void start() {
    static std::mutex startMutex;
    std::lock_guard<std::mutex> lock(startMutex);
    Cache& c = cache();
    if (c.started) return;
    c.started = true;
    c.run.store(true);
    // abandonThread: std::thread::detach() throws on this toolchain.
    std::thread thread(loop);
    abandonThread(thread);
}

}  // namespace

void ensureRunning(bool wake) {
    start();
    if (wake) cache().wake.store(true);
}

void setEnabled(bool enabled) {
    Cache& c = cache();
    c.enabled.store(enabled);
    if (enabled) {
        c.wake.store(true);
        return;
    }
    c.watchDownload.store(false);
    std::lock_guard<std::mutex> lock(c.mutex);
    clearLocked(c);
}

void setDownloadWatching(bool watching) {
    Cache& c = cache();
    if (watching && !c.watchDownload.load()) {
        // A new watch starts: drop the old download state so the first status
        // read belongs to the new save, not the one before it.
        std::lock_guard<std::mutex> lock(c.mutex);
        c.hasDownload = false;
    }
    c.watchDownload.store(watching);
}

void invalidateDownload() {
    Cache& c = cache();
    std::lock_guard<std::mutex> lock(c.mutex);
    c.hasDownload = false;
}

bool status(SwitubeIpcStatus& out) {
    Cache& c = cache();
    if (!c.enabled.load()) return false;
    ensureRunning();
    std::lock_guard<std::mutex> lock(c.mutex);
    // A service that stopped answering is reported as missing, so the screens
    // can reconnect instead of showing stale data forever.
    if (!c.hasStatus || nowMs() - c.statusMs > UINT64_C(5000)) return false;
    out = c.status;
    return true;
}

bool capabilities(uint64_t& out) {
    Cache& c = cache();
    if (!c.enabled.load()) return false;
    ensureRunning();
    std::lock_guard<std::mutex> lock(c.mutex);
    if (!c.hasCapabilities) return false;
    out = c.capabilities;
    return true;
}

bool page(SwitubeIpcBrowseHeader& header, std::vector<SwitubeIpcBrowseItem>& items) {
    Cache& c = cache();
    if (!c.enabled.load()) return false;
    ensureRunning();
    std::lock_guard<std::mutex> lock(c.mutex);
    if (!c.hasPage) return false;
    header = c.pageHeader;
    if (c.pageHeader.state == SwitubeBrowseState_Ready &&
        c.pageGeneration == c.pageHeader.generation) {
        items = c.pageItems;
    } else {
        items.clear();
    }
    return true;
}

bool download(SwitubeIpcDownload& out) {
    Cache& c = cache();
    if (!c.enabled.load()) return false;
    ensureRunning();
    std::lock_guard<std::mutex> lock(c.mutex);
    if (!c.hasDownload || nowMs() - c.downloadMs > UINT64_C(5000)) return false;
    out = c.download;
    return true;
}

}  // namespace switube_status
