#pragma once

#include <cstdint>

namespace switchu::menu {

// Size SwitchU's managed display layer for the current operation mode.
// Docked: toward the display's logical resolution with the console's
// "Adjust Screen Size" underscan %, mirrored into viSetDisplayMagnification so
// games and other layers shrink too (#214). Handheld: reset to 1280x720 at
// (0,0).
//
// initScreenFitLayer stores the layer created in __appInit and applies once.
// applyScreenUnderscan re-reads mode + setsys and resizes the layer (settings
// preview, wake, and live dock/undock).

// Returns true when the layer was initialized successfully.
bool initScreenFitLayer(std::uint64_t managedLayerId);

// Re-reads operation mode + tv.underscan, resizes the managed layer, and when
// docked also applies viSetDisplayMagnification (stock Adjust Screen Size).
// Returns true on success, or when there is nothing to adjust (standalone
// homebrew / no layer). operationMode: <0 = last daemon-known mode, else
// appletGetOperationMode(); >=0 = an AppletOperationMode (menu's libnx cache is
// often stale inside a library applet — prefer the mode the daemon forwarded).
bool applyScreenUnderscan(int operationMode = -1);

// The menu's frame clock. The vsync event comes from the same default display
// used for screen fit and signals once per real display refresh (60 Hz, 70 Hz,
// 120 Hz, ...). The frame loop falls back to a swapchain-measured timer when
// this is unavailable.
bool initDisplayVsync();
bool waitDisplayVsync();
// Drop and reacquire the display/event after sleep or a window remount.
void refreshDisplayVsync();
void shutdownDisplayVsync();

} // namespace switchu::menu
