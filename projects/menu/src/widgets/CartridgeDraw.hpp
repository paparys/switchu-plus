#pragma once

#include <nxui/core/Renderer.hpp>
#include <nxui/core/Texture.hpp>
#include <nxui/core/Font.hpp>
#include "NintendoSwitchLogo.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

// Shared Nintendo Switch game-card look for HOME tiles (GlossyIcon) and the
// cartridge launch transitions (LaunchAnimation). Header-only so both call
// sites share one geometry and one set of colours.
namespace switchu::cart {

// Width / height of a real game card (21 x 31 mm).
constexpr float kAspect = 600.f / 886.f;

// Fit a cartridge inside a tile without stretching it. LaunchAnimation uses
// the same helper so the flip starts exactly where the HOME tile sits.
inline nxui::Rect fitRect(const nxui::Rect& tile, float heightPct = 0.94f) {
    if (tile.width <= 1.f || tile.height <= 1.f)
        return tile;
    float h = tile.height * std::clamp(heightPct, 0.1f, 1.f);
    float w = h * kAspect;
    if (w > tile.width * 0.94f) {
        w = tile.width * 0.94f;
        h = w / kAspect;
    }
    return {tile.x + (tile.width - w) * 0.5f,
            tile.y + (tile.height - h) * 0.5f, w, h};
}

// Outer shell corner radius that matches drawShell().
inline float shellRadiusFor(const nxui::Rect& r) {
    return r.width * 0.100f;
}

// Extra cartridge size for the Icon size setting. 100 % and below keep the
// normal size; 130 % (the slider maximum) targets 4x the 100 % tile size
// (the tile already carries the 1.3x scale, so the extra factor is 1.3^4.284).
inline float sizeBoost(float iconScalePct) {
    const float s = std::clamp(iconScalePct, 70.f, 130.f) / 100.f;
    if (s <= 1.f)
        return 1.f;
    return std::pow(s, 4.284f);
}

namespace detail {

inline nxui::Color rgba(float r, float g, float b, float a) {
    return nxui::Color(r, g, b, std::clamp(a, 0.f, 1.f));
}

// Horizontal squash around the vertical centre line for the flip turn.
inline nxui::Rect squashX(const nxui::Rect& r, float xScale) {
    const float k = std::clamp(xScale, 0.02f, 1.f);
    const float w = std::max(0.5f, r.width * k);
    return {r.x + (r.width - w) * 0.5f, r.y, w, r.height};
}

inline nxui::Vec2 measureCached(nxui::Font* font, const std::string& text) {
    if (!font)
        return {0.f, 0.f};
    struct Entry {
        const nxui::Font* font;
        std::string text;
        nxui::Vec2 size;
    };
    static std::vector<Entry> cache;
    for (const auto& e : cache) {
        if (e.font == font && e.text == text)
            return e.size;
    }
    if (cache.size() >= 512)
        cache.clear();
    const nxui::Vec2 size = font->measure(text);
    cache.push_back({font, text, size});
    return size;
}

// Cover-crop source rect so artwork fills the label window with no bars.
inline nxui::Rect coverSource(const nxui::Texture& tex,
                              const nxui::Rect& dst) {
    const float sw = static_cast<float>(tex.width());
    const float sh = static_cast<float>(tex.height());
    if (sw <= 0.f || sh <= 0.f || dst.width <= 0.f || dst.height <= 0.f)
        return {0.f, 0.f, sw, sh};
    const float srcAspect = sw / sh;
    const float dstAspect = dst.width / dst.height;
    if (srcAspect > dstAspect) {
        const float cw = sh * dstAspect;
        return {(sw - cw) * 0.5f, 0.f, cw, sh};
    }
    const float ch = sw / dstAspect;
    return {0.f, (sh - ch) * 0.5f, sw, ch};
}

struct FrontLayout {
    nxui::Rect label;
    float labelR = 0.f;
    float bandH = 0.f;
    float artH = 0.f;
    nxui::Rect art;
};

inline FrontLayout frontLayout(const nxui::Rect& r) {
    FrontLayout l;
    // Matches the cartridge_front.png template print layout: the red band is
    // about 28 % of a tall label and the white print area runs to its bottom.
    l.label = {r.x + r.width * 0.072f, r.y + r.height * 0.082f,
               r.width * 0.856f, r.height * 0.708f};
    l.labelR = r.width * 0.032f;
    l.bandH = r.height * 0.198f;
    l.artH = l.label.height - l.bandH;
    l.art = {l.label.x, l.label.y + l.bandH, l.label.width, l.artH};
    return l;
}

// One cached RGBA image holds the full printed game-card front: dark shell,
// grip slot, label bay, red band, Switch logo and the bottom triangle.
// Drawing it is one textured quad instead of the shell shapes plus the several
// hundred logo triangles that used to run for every cartridge tile each frame.
inline nxui::Texture* frontTemplate(nxui::Renderer& ren) {
    static nxui::Texture* texture = nullptr;
    static bool attempted = false;
    if (texture && texture->valid())
        return texture;
    if (attempted)
        return nullptr;
    attempted = true;
#ifdef SWITCHU_HOMEBREW
    static constexpr const char* kPaths[] = {
        "romfs:/icons/default/cartridge_front.png"};
#else
    static constexpr const char* kPaths[] = {
        "sdmc:/switch/SwitchU/icons/default/cartridge_front.png",
        "romfs:/icons/default/cartridge_front.png"};
#endif
    for (const char* path : kPaths) {
        nxui::Texture* candidate = new nxui::Texture();
        if (candidate->loadFromFile(ren.gpu(), ren, path, 0)) {
            texture = candidate;
            return texture;
        }
        delete candidate;
    }
    return nullptr;
}

// Simple, clean game-card shell: one body fill, the top grip slot and one
// outline. Keeps the silhouette while using only three draw calls.
inline void drawShell(nxui::Renderer& ren, const nxui::Rect& r,
                      float opacity) {
    const float w = r.width;
    const float h = r.height;
    if (w < 2.f || h < 2.f || opacity <= 0.001f)
        return;
    const float shellR = shellRadiusFor(r);
    ren.drawRoundedRect(r, rgba(0.125f, 0.132f, 0.146f, opacity), shellR);
    // Wide recessed grip slot along the top edge, like a real game card.
    ren.drawRoundedRect({r.x + w * 0.335f, r.y + h * 0.030f, w * 0.33f,
                         h * 0.042f},
                        rgba(0.035f, 0.038f, 0.044f, 0.95f * opacity),
                        h * 0.021f);
    ren.drawRoundedRectOutline(r, rgba(0.025f, 0.027f, 0.032f, 0.85f * opacity),
                               shellR, std::max(1.f, w * 0.012f));
}

inline void drawFront(nxui::Renderer& ren, const nxui::Rect& rawRect,
                      const nxui::Texture* tex, nxui::Font* font,
                      uint64_t titleId, float opacity, bool dimmed,
                      float xScale) {
    const nxui::Rect r = squashX(rawRect, xScale);
    const float w = r.width;
    const float h = r.height;
    if (w < 4.f || h < 4.f)
        return;

    (void)font;
    (void)titleId;
    const FrontLayout lay = frontLayout(r);
    const nxui::Texture* chrome = frontTemplate(ren);
    if (chrome) {
        // Cached card image: one quad instead of shell, label, strip and the
        // vector Switch logo (hundreds of triangles) for every tile.
        ren.drawTexture(chrome, r, nxui::Color::white().withAlpha(opacity));
    } else {
        // Fallback when the template asset is missing (old SD card copy).
        drawShell(ren, r, opacity);
        const nxui::Color paper = rgba(0.969f, 0.969f, 0.961f, opacity);
        ren.drawRoundedRect(lay.label, paper, lay.labelR);
        ren.drawRect({lay.label.x, lay.label.y + lay.labelR,
                      lay.label.width, lay.label.height - lay.labelR}, paper);
        const nxui::Color bandRed = rgba(0.902f, 0.f, 0.071f, opacity);
        ren.drawRoundedRect(
            {lay.label.x, lay.label.y, lay.label.width, lay.bandH},
            bandRed, lay.labelR);
        ren.drawRect({lay.label.x, lay.label.y + lay.bandH - lay.labelR,
                      lay.label.width, lay.labelR}, bandRed);
        ren.drawRect(lay.art, paper);
    }

    // Full-bleed game art (cover-fit) over the paper square in the label.
    nxui::Color artTint = nxui::Color::white().withAlpha(opacity);
    if (dimmed) {
        artTint.r = 0.80f;
        artTint.g = 0.80f;
        artTint.b = 0.80f;
    }
    if (tex && tex->valid()) {
        ren.drawTextureSub(tex, coverSource(*tex, lay.art), lay.art, artTint);
    } else {
        const float side = std::min(lay.art.width, lay.art.height) * 0.70f;
        const nxui::Rect mark{
            lay.art.x + (lay.art.width - side) * 0.5f,
            lay.art.y + (lay.art.height - side) * 0.5f, side, side};
        nxui::Color fallback =
            dimmed ? rgba(0.50f, 0.52f, 0.56f, opacity)
                   : rgba(0.70f, 0.74f, 0.80f, opacity);
        ren.drawRoundedRect(mark, fallback, side * 0.18f);
        ren.drawRoundedRect(mark.shrunk(side * 0.24f),
                            rgba(1.f, 1.f, 1.f, 0.20f * opacity),
                            side * 0.12f);
    }

    if (!chrome) {
        // Official Nintendo Switch lockup, centred in the red band.
        const nxui::Color white = rgba(1.f, 1.f, 1.f, 0.98f * opacity);
        const nxui::Color bandRed = rgba(0.902f, 0.f, 0.071f, opacity);
        constexpr float kIconToHeight = 1.f;
        constexpr float kIconGap = 0.256f;
        constexpr float kWordToHeight =
            logo::kWordRawW / logo::kWordNominalHeight;
        const float logoUnit = kIconToHeight + kIconGap + kWordToHeight;
        const float blockH = std::min(lay.bandH * 0.455f,
                                      lay.label.width * 0.74f / logoUnit);
        const float totalW = blockH * logoUnit;
        const float markX = lay.label.x + (lay.label.width - totalW) * 0.5f;
        const float logoScale = blockH / logo::kWordNominalHeight;
        const float bandMidY = lay.label.y + lay.bandH * 0.5f;
        const float blockTop = bandMidY - blockH * 0.5f;
        const float textX = markX + blockH * kIconToHeight + blockH * kIconGap;
        logo::drawIcon(ren, markX, blockTop, blockH, white, bandRed);
        logo::drawWordmark(ren, textX,
                           blockTop - logo::kWordNominalTop * logoScale,
                           logoScale, white, bandRed);
    }

}

inline void drawBack(nxui::Renderer& ren, const nxui::Rect& rawRect,
                     nxui::Font* font, uint64_t titleId, float opacity,
                     float xScale) {
    const nxui::Rect r = squashX(rawRect, xScale);
    drawShell(ren, r, opacity);
    const float w = r.width;
    const float h = r.height;
    if (w < 4.f || h < 4.f)
        return;

    const nxui::Color emboss = rgba(1.f, 1.f, 1.f, 0.10f * opacity);
    const nxui::Color recess = rgba(0.03f, 0.03f, 0.035f, 0.72f * opacity);

    // Moulded Nintendo oval on the top shell.
    const nxui::Rect oval{r.x + w * 0.175f, r.y + h * 0.075f, w * 0.65f,
                          h * 0.092f};
    ren.drawRoundedRect(oval, rgba(0.10f, 0.105f, 0.115f, opacity),
                        oval.height * 0.5f);
    ren.drawRoundedRectOutline(oval, emboss, oval.height * 0.5f,
                               std::max(1.f, w * 0.010f));
    if (font) {
        const nxui::Vec2 nm = measureCached(font, "Nintendo");
        if (nm.x > 0.f && nm.y > 0.f) {
            const float sc = std::min(oval.width * 0.62f / nm.x,
                                      oval.height * 0.58f / nm.y);
            ren.drawText("Nintendo",
                         {oval.center().x - nm.x * sc * 0.5f,
                          oval.center().y - nm.y * sc * 0.5f},
                         font, rgba(1.f, 1.f, 1.f, 0.16f * opacity), sc);
        }
    }

    // Model and card code stamped into the shell.
    if (font) {
        auto stamp = [&](const std::string& text, float yFrac, float alpha) {
            const nxui::Vec2 m = measureCached(font, text);
            if (m.x <= 0.f || m.y <= 0.f)
                return;
            const float sc = std::min((w * 0.62f) / m.x, (h * 0.045f) / m.y);
            ren.drawText(text, {r.x + w * 0.105f, r.y + h * yFrac}, font,
                         rgba(1.f, 1.f, 1.f, alpha * opacity), sc);
        };
        stamp("HAC-008", 0.225f, 0.13f);
        char serial[32]{};
        std::snprintf(serial, sizeof(serial), "SLD%08X",
                      static_cast<unsigned>(titleId & 0xFFFFFFFFu));
        stamp(serial, 0.285f, 0.16f);
    }

    // Exposed PCB window with gold contact fingers.
    const nxui::Rect pcb{r.x + w * 0.105f, r.y + h * 0.435f, w * 0.79f,
                         h * 0.50f};
    const float pcbR = w * 0.045f;
    ren.drawRoundedRect(pcb.expanded(w * 0.022f), recess, pcbR + w * 0.014f);
    ren.drawRoundedRect(pcb, rgba(0.055f, 0.27f, 0.135f, opacity), pcbR);
    ren.pushClipRect(pcb.shrunk(w * 0.02f));
    const int fingers = 9;
    const float padX = pcb.width * 0.055f;
    const float usableW = pcb.width - padX * 2.f;
    const float pitch = usableW / static_cast<float>(fingers);
    const float barW = pitch * 0.62f;
    for (int i = 0; i < fingers; ++i) {
        const float cx =
            pcb.x + padX + pitch * (static_cast<float>(i) + 0.5f);
        const float bx = cx - barW * 0.5f;
        ren.drawRoundedRect({bx, pcb.y + pcb.height * 0.055f, barW,
                             pcb.height * 0.36f},
                            rgba(0.19f, 0.55f, 0.30f, opacity), barW * 0.28f);
        const nxui::Rect pad{bx, pcb.y + pcb.height * 0.36f, barW,
                             pcb.height * 0.60f};
        ren.drawGradientRect(pad, rgba(0.84f, 0.68f, 0.38f, opacity),
                             rgba(0.66f, 0.48f, 0.24f, opacity));
        ren.drawRect(
            {pad.x, pad.y + pad.height * 0.46f, pad.width,
             std::max(1.f, pad.height * 0.025f)},
            rgba(0.40f, 0.27f, 0.12f, 0.55f * opacity));
    }
    ren.popClipRect();
    ren.drawRoundedRectOutline(pcb.shrunk(w * 0.005f),
                               rgba(0.f, 0.f, 0.f, 0.35f * opacity), pcbR,
                               std::max(1.f, w * 0.014f));
}

} // namespace detail

// Horizontal squash around the vertical centre line for the flip turn.
inline nxui::Rect squashX(const nxui::Rect& r, float xScale) {
    return detail::squashX(r, xScale);
}

// Warm the cached game-card image at startup so the first cartridge frame
// does not decode and upload the PNG on the render path.
inline void preloadFrontTemplate(nxui::Renderer& ren) {
    detail::frontTemplate(ren);
}

inline void drawFront(nxui::Renderer& ren, const nxui::Rect& rect,
                      const nxui::Texture* tex, nxui::Font* font,
                      uint64_t titleId, float opacity, bool dimmed = false,
                      float xScale = 1.f) {
    detail::drawFront(ren, rect, tex, font, titleId, opacity, dimmed, xScale);
}

inline void drawBack(nxui::Renderer& ren, const nxui::Rect& rect,
                     nxui::Font* font, uint64_t titleId, float opacity,
                     float xScale = 1.f) {
    detail::drawBack(ren, rect, font, titleId, opacity, xScale);
}

inline void drawCartridge(nxui::Renderer& ren, const nxui::Rect& rect,
                          bool back, const nxui::Texture* tex,
                          nxui::Font* font, uint64_t titleId, float opacity,
                          bool dimmed = false, float xScale = 1.f) {
    if (back)
        drawBack(ren, rect, font, titleId, opacity, xScale);
    else
        drawFront(ren, rect, tex, font, titleId, opacity, dimmed, xScale);
}

} // namespace switchu::cart
