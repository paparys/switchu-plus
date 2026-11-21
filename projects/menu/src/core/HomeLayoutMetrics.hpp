#pragma once

#include "core/HomeOrientation.hpp"
#include <algorithm>
#include <utility>

// Logical HOME layout for Flip-Grip portrait, built on the fork's own grid
// configuration: the user's saved columns/rows stay untouched in landscape and
// portrait packs a fixed 3x5 canvas of 720x1280.
struct HomeLayoutMetrics {
    static constexpr float kFbW = 1280.f;
    static constexpr float kFbH = 720.f;
    static constexpr float kPortraitW = 720.f;
    static constexpr float kPortraitH = 1280.f;

    static constexpr int kPortraitColumns = 3;
    static constexpr int kPortraitRows = 5;
    static constexpr int kMaxLandscapeColumns = 8;
    static constexpr int kMaxLandscapeRows = 5;

    HomeOrientation orientation = HomeOrientation::Landscape0;

    bool isPortrait() const { return homeOrientationIsPortrait(orientation); }

    float logicalW() const { return isPortrait() ? kPortraitW : kFbW; }
    float logicalH() const { return isPortrait() ? kPortraitH : kFbH; }

    int gridColumns(int savedCols) const {
        return isPortrait() ? kPortraitColumns
                            : std::clamp(savedCols, 1, kMaxLandscapeColumns);
    }

    int gridRows(int savedRows) const {
        return isPortrait() ? kPortraitRows
                            : std::clamp(savedRows, 1, kMaxLandscapeRows);
    }

    // A saved span that does not fit the active grid shrinks by halves until it
    // does (4x2 -> 2x2 on a 3x5 portrait grid). The stored size is untouched, so
    // returning to landscape restores the original tile.
    static std::pair<int, int> fitSpanToGrid(int columns, int rows,
                                            int maxColumns, int maxRows) {
        int c = std::max(1, columns);
        int r = std::max(1, rows);
        while (c > maxColumns && c > 1)
            c = std::max(1, c / 2);
        while (r > maxRows && r > 1)
            r = std::max(1, r / 2);
        return {std::min(c, maxColumns), std::min(r, maxRows)};
    }

    std::pair<int, int> fitSpan(int columns, int rows) const {
        return fitSpanToGrid(columns, rows,
                             gridColumns(columns), gridRows(rows));
    }
};
