#pragma once

// The style enum and its per-style tuning live in core so config and renderer
// code do not depend on the UI layer. This forwarding header keeps the long-
// standing <ui/GradientStyle.hpp> include working for settings and widgets.
#include <core/GradientStyle.hpp>
