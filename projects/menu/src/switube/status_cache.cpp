#include "switube/status_cache.hpp"

#include "core/BackgroundThread.hpp"
#include "switube/ipc_client.h"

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
    uint64_t capabilities = 0;
    uint64_t pageGeneration = UINT64_MAX;
    uint64_t statusMs = 0;
    bool hasStatus = false;
    bool hasCapabilities = false;
    bool hasPage = false;
    bool started = false;
    std::atomic<bool> run{false};
};

Cache& cache() {
    // Never destroyed: the poller thread may still touch it at process exit.
    static Cache* instance = new Cache();
    return *instance;
}

uint64_t nowMs() {
    return armTicksToNs(armGetSystemTick()) / UINT64_C(1000000);
}

void pollOnce(Service& service, Cache& c, int tick) {
    if (!switubeIpcIsRegistered()) {
        serviceClose(&service);
        return;
    }
    if (!serviceIsActive(&service)) {
        // smGetService waits while the service cannot accept a session. This
        // runs on the poller thread, so the menu keeps drawing.
        if (R_FAILED(smGetService(&service, SWITUBE_IPC_SERVICE_NAME))) return;
    }
    SwitubeIpcStatus status{};
    if (R_FAILED(serviceDispatchOut(&service, SwitubeIpcCommand_GetStatus, status)) ||
        status.struct_size != sizeof(status) ||
        status.abi_version != SWITUBE_IPC_STATUS_ABI_VERSION) {
        serviceClose(&service);
        return;
    }
    SwitubeIpcBrowseHeader header{};
    const bool headerOk =
        R_SUCCEEDED(serviceDispatchOut(&service, SwitubeIpcCommand_GetBrowseHeader, header)) &&
        header.struct_size == sizeof(header) &&
        header.abi_version == SWITUBE_IPC_BROWSE_ABI_VERSION;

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
                if (R_FAILED(serviceDispatchInOut(&service, SwitubeIpcCommand_GetBrowseItem,
                                                  i, item)) ||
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
    if (tick % 4 == 0) {
        uint64_t caps = 0;
        if (R_SUCCEEDED(serviceDispatchOut(&service, SwitubeIpcCommand_GetCapabilities,
                                          caps))) {
            c.capabilities = caps;
            c.hasCapabilities = true;
        }
    }
}

void loop() {
    Cache& c = cache();
    Service service{};
    int tick = 0;
    while (c.run.load()) {
        pollOnce(service, c, tick++);
        for (int i = 0; i < 5 && c.run.load(); ++i) svcSleepThread(100000000ULL);
    }
    serviceClose(&service);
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

bool status(SwitubeIpcStatus& out) {
    Cache& c = cache();
    start();
    std::lock_guard<std::mutex> lock(c.mutex);
    // A service that stopped answering is reported as missing, so the screens
    // can reconnect instead of showing stale data forever.
    if (!c.hasStatus || nowMs() - c.statusMs > UINT64_C(5000)) return false;
    out = c.status;
    return true;
}

bool capabilities(uint64_t& out) {
    Cache& c = cache();
    start();
    std::lock_guard<std::mutex> lock(c.mutex);
    if (!c.hasCapabilities) return false;
    out = c.capabilities;
    return true;
}

bool page(SwitubeIpcBrowseHeader& header, std::vector<SwitubeIpcBrowseItem>& items) {
    Cache& c = cache();
    start();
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

}  // namespace switube_status
