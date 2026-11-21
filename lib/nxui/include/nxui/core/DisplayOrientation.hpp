#pragma once

#include <cstdint>

namespace nxui {

// Presentation rotation for the HOME canvas. The framebuffer stays 1280x720;
// the renderer projects a logical canvas (720x1280 when portrait) into it and
// Input unrotates touch/sticks so hit-testing follows what the panel shows.
enum class DisplayOrientation : std::uint8_t {
    Landscape0 = 0,
    Rot90 = 1,
    Rot180 = 2,
    Rot270 = 3,
};

} // namespace nxui
