#pragma once

#include <nxui/core/Renderer.hpp>
#include <nxui/core/Types.hpp>

#include "BackgroundSpriteAtlas.hpp"

// Self-contained dust field. It owns the deterministic mote descriptors and
// the atlas/untextured draw policy; WaraWaraBackground only supplies the current
// palette, geometry and motion state. Keeping this out of the widget prevents
// the speck tier from growing another branch beside every gradient style.
class BackgroundSpeckField {
public:
    struct Params {
        nxui::Rect rect{};
        float width = 1280.f;
        float height = 720.f;
        float alpha = 1.f;
        double phase = 0.0;
        float palettePhase = 0.f;
        float cornerRoundness = 0.f;
        int amount = 0;
        // 0 Up, 1 Down, 2 Left, 3 Right, 4 Random. Random chooses a
        // horizontal-biased heading per mote; it is never a straight vertical
        // pass unless Up or Down was explicitly selected.
        int direction = 0;
        // Global multiplier for every mote. It is applied after the optional
        // per-mote random size, so one slider scales the whole field without
        // flattening the random variation.
        float sizeScale = 1.f;
        bool randomSize = true;
        bool randomGlow = true;
        int paletteCount = 1;
        bool enabled = false;
        bool animated = false;
        bool wallpaperVisible = false;
        const nxui::Color* palette = nullptr;
        nxui::Color secondary{};
        nxui::Color accent{};
        BackgroundSpriteAtlas* atlas = nullptr;
    };

    static void draw(nxui::Renderer& ren, const Params& params);
};
