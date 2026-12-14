#pragma once

#include "switube/ipc_protocol.h"

#include <switch.h>
#include <cstdint>
#include <vector>

namespace switube_status {

// Starts a small poller thread on first use and returns the newest cached
// answers from the background service. These reads never wait on the service,
// so the menu cannot freeze when the service is slow, busy or stopped.
bool status(SwitubeIpcStatus& out);
bool capabilities(uint64_t& out);
// The service's current library page: header plus up to 32 items. False when
// no page has been read yet.
bool page(SwitubeIpcBrowseHeader& header,
          std::vector<SwitubeIpcBrowseItem>& items);

}  // namespace switube_status
