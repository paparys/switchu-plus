#pragma once

#include "switube/ipc_protocol.h"

#include <switch.h>
#include <cstdint>
#include <vector>

namespace switube_status {

// One service thread owns the only Switube IPC session. It runs the commands
// queued through switube_ipc and polls the player, page and download state
// into this cache. Every read below returns cached data and never waits on
// the service, so the menu cannot freeze when the service is slow or stopped.
bool status(SwitubeIpcStatus& out);
bool capabilities(uint64_t& out);
// The service's current library page: header plus up to 32 items. False when
// no page has been read yet.
bool page(SwitubeIpcBrowseHeader& header,
          std::vector<SwitubeIpcBrowseItem>& items);

// Cached download progress. The poller reads it only while a screen watches it.
bool download(SwitubeIpcDownload& out);
void setDownloadWatching(bool watching);
// Drops the cached download state, so the next read is a fresh poll.
void invalidateDownload();

// Master switch for YouTube Music. When off, the poller closes its session and
// sleeps, and every cached read returns false, so no Switube IPC runs.
void setEnabled(bool enabled);

// Starts the service thread if it is not running yet. `wake` also interrupts
// its short sleep so a queued command runs at once.
void ensureRunning(bool wake = false);

}  // namespace switube_status
