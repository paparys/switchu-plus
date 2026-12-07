#include "BackgroundSpriteAtlas.hpp"

#include "core/DebugLog.hpp"

#include <nxui/core/Renderer.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {

// One 64 px cell with a 2 px transparent gutter. The motes are only a few
// pixels across on screen, so a smaller tile both fits the cache better and
// avoids minifying a 128 px sprite down to a handful of pixels without
// mipmaps.
constexpr int kCell = BackgroundSpriteAtlas::kCellSize;
constexpr int kInset = BackgroundSpriteAtlas::kInset;
constexpr int kContent = BackgroundSpriteAtlas::kContent;
constexpr int kColumns = BackgroundSpriteAtlas::kColumns;
constexpr int kAtlasWidth = BackgroundSpriteAtlas::kAtlasWidth;
constexpr int kAtlasHeight = BackgroundSpriteAtlas::kAtlasHeight;
constexpr float kHalfContent = kContent * 0.5f;

int tileX(BackgroundSpriteAtlas::Tile tile) {
    return (static_cast<int>(tile) % kColumns) * kCell;
}

int tileY(BackgroundSpriteAtlas::Tile tile) {
    return (static_cast<int>(tile) / kColumns) * kCell;
}

void addLayer(float& alpha, float layerAlpha) {
    layerAlpha = std::clamp(layerAlpha, 0.f, 1.f);
    alpha = layerAlpha + alpha * (1.f - layerAlpha);
}

void putPixel(std::vector<std::uint8_t>& pixels, int px, int py, float alpha) {
    const std::size_t offset = (static_cast<std::size_t>(py) * kAtlasWidth +
                                static_cast<std::size_t>(px)) * 4u;
    pixels[offset + 0] = 255;
    pixels[offset + 1] = 255;
    pixels[offset + 2] = 255;
    pixels[offset + 3] = static_cast<std::uint8_t>(
        std::lround(std::clamp(alpha, 0.f, 1.f) * 255.f));
}

// One resting mote, already composited as far as its shared tint allows. q is
// 0 at the centre and 1 at the halo edge. This mirrors drawMote()/ring() in
// WaraWaraBackground.cpp: heart, shoulder and either the outer halo or the
// bokeh aperture. The white glint is a separate tile so it stays white when
// the mote itself is tinted.
void paintMote(std::vector<std::uint8_t>& pixels,
               BackgroundSpriteAtlas::Tile tile,
               bool bokeh, float haloScale) {
    const int x0 = tileX(tile) + kInset;
    const int y0 = tileY(tile) + kInset;

    const float heartRadius = bokeh ? 0.45f : 0.30f;
    const float shoulderRadius = bokeh ? 0.78f : 0.62f;
    const float rimRadius = 0.90f;
    const float heartAlpha = bokeh ? 0.72f : 1.f;
    const float shoulderAlpha = bokeh ? 0.40f : 0.38f;
    const float rimAlpha = 0.42f;

    for (int y = 0; y < kContent; ++y) {
        for (int x = 0; x < kContent; ++x) {
            const float nx = (static_cast<float>(x) + 0.5f - kHalfContent) /
                             kHalfContent;
            const float ny = (static_cast<float>(y) + 0.5f - kHalfContent) /
                             kHalfContent;
            const float q = std::sqrt(nx * nx + ny * ny);
            float alpha = 0.f;

            const float heartEnd = heartRadius / haloScale;
            const float shoulderEnd = shoulderRadius / haloScale;
            const float rimEnd = rimRadius / haloScale;

            if (q < heartEnd)
                addLayer(alpha, heartAlpha);
            if (q >= heartEnd && q < shoulderEnd) {
                const float t = (q - heartEnd) /
                                std::max(1e-4f, shoulderEnd - heartEnd);
                addLayer(alpha, heartAlpha +
                                (shoulderAlpha - heartAlpha) * t);
            }
            if (bokeh) {
                if (q >= shoulderEnd && q < rimEnd) {
                    const float t = (q - shoulderEnd) /
                                    std::max(1e-4f, rimEnd - shoulderEnd);
                    addLayer(alpha, shoulderAlpha +
                                    (rimAlpha - shoulderAlpha) * t);
                }
                if (q >= rimEnd && q < 1.f) {
                    const float t = (q - rimEnd) /
                                    std::max(1e-4f, 1.f - rimEnd);
                    addLayer(alpha, rimAlpha * (1.f - t));
                }
            } else if (q >= shoulderEnd && q < 1.f) {
                const float t = (q - shoulderEnd) /
                                std::max(1e-4f, 1.f - shoulderEnd);
                addLayer(alpha, shoulderAlpha * (1.f - t));
            }

            if (alpha > 0.0005f)
                putPixel(pixels, x0 + x, y0 + y, alpha);
        }
    }
}

void padTile(std::vector<std::uint8_t>& pixels,
             BackgroundSpriteAtlas::Tile tile) {
    const int x0 = tileX(tile) + kInset;
    const int y0 = tileY(tile) + kInset;
    const int last = kContent - 1;
    auto alphaAt = [&](int x, int y) {
        return pixels[(static_cast<std::size_t>(y) * kAtlasWidth +
                       static_cast<std::size_t>(x)) * 4u + 3u];
    };
    auto copyAlpha = [&](int sx, int sy, int dx, int dy) {
        const std::size_t offset =
            (static_cast<std::size_t>(dy) * kAtlasWidth +
             static_cast<std::size_t>(dx)) * 4u;
        pixels[offset + 3] = alphaAt(sx, sy);
    };
    for (int i = 0; i < kContent; ++i) {
        copyAlpha(x0 + i, y0, x0 + i, y0 - 1);
        copyAlpha(x0 + i, y0 + last, x0 + i, y0 + kContent);
        copyAlpha(x0, y0 + i, x0 - 1, y0 + i);
        copyAlpha(x0 + last, y0 + i, x0 + kContent, y0 + i);
    }
    copyAlpha(x0, y0, x0 - 1, y0 - 1);
    copyAlpha(x0 + last, y0, x0 + kContent, y0 - 1);
    copyAlpha(x0, y0 + last, x0 - 1, y0 + kContent);
    copyAlpha(x0 + last, y0 + last, x0 + kContent, y0 + kContent);
}

void paintGlint(std::vector<std::uint8_t>& pixels,
                BackgroundSpriteAtlas::Tile tile) {
    const int x0 = tileX(tile) + kInset;
    const int y0 = tileY(tile) + kInset;
    for (int y = 0; y < kContent; ++y) {
        for (int x = 0; x < kContent; ++x) {
            const float nx = (static_cast<float>(x) + 0.5f - kHalfContent) /
                             kHalfContent;
            const float ny = (static_cast<float>(y) + 0.5f - kHalfContent) /
                             kHalfContent;
            const float q = std::sqrt(nx * nx + ny * ny);
            // A flat disc with a one-pixel-ish feather. The renderer's SDF
            // circle was the same shape; sampling the atlas keeps the edge
            // smooth at every glint size.
            const float alpha = 1.f - std::clamp((q - 0.90f) / 0.10f, 0.f, 1.f);
            if (alpha > 0.0005f)
                putPixel(pixels, x0 + x, y0 + y, alpha);
        }
    }
}

bool insideTriangle(float x, float y) {
    const float ax = 0.f, ay = -1.f;
    const float bx = -0.8660254f, by = 0.5f;
    const float cx = 0.8660254f, cy = 0.5f;
    const float d1 = (bx - ax) * (y - ay) - (by - ay) * (x - ax);
    const float d2 = (cx - bx) * (y - by) - (cy - by) * (x - bx);
    const float d3 = (ax - cx) * (y - cy) - (ay - cy) * (x - cx);
    const bool neg = d1 < 0.f || d2 < 0.f || d3 < 0.f;
    const bool pos = d1 > 0.f || d2 > 0.f || d3 > 0.f;
    return !(neg && pos);
}

bool insideDiamond(float x, float y) {
    return std::fabs(x) / 0.6f + std::fabs(y) <= 1.f;
}

bool insideHexagon(float x, float y) {
    constexpr int n = 6;
    constexpr float step = 6.2831853f / n;
    bool positive = false;
    bool negative = false;
    for (int i = 0; i < n; ++i) {
        const float ax = std::cos(step * i);
        const float ay = std::sin(step * i);
        const float bx = std::cos(step * (i + 1));
        const float by = std::sin(step * (i + 1));
        const float d = (bx - ax) * (y - ay) - (by - ay) * (x - ax);
        if (d > 0.f) positive = true;
        if (d < 0.f) negative = true;
        if (positive && negative) return false;
    }
    return true;
}

void paintFlare(std::vector<std::uint8_t>& pixels,
                BackgroundSpriteAtlas::Tile tile) {
    const int x0 = tileX(tile) + kInset;
    const int y0 = tileY(tile) + kInset;
    constexpr float kArmHalfWidth = 0.12f;
    for (int y = 0; y < kContent; ++y) {
        for (int x = 0; x < kContent; ++x) {
            const float nx = (static_cast<float>(x) + 0.5f - kHalfContent) /
                             kHalfContent;
            const float ny = (static_cast<float>(y) + 0.5f - kHalfContent) /
                             kHalfContent;
            const float ax = std::fabs(nx);
            const float ay = std::fabs(ny);
            const float horizontal = ay <= kArmHalfWidth * (1.f - ax)
                ? (1.f - ax) : 0.f;
            const float vertical = ax <= kArmHalfWidth * (1.f - ay)
                ? (1.f - ay) : 0.f;
            const float alpha = std::max(horizontal, vertical);
            if (alpha > 0.0005f)
                putPixel(pixels, x0 + x, y0 + y, alpha);
        }
    }
}

void paintShape(std::vector<std::uint8_t>& pixels,
                BackgroundSpriteAtlas::Tile tile,
                BackgroundSpriteAtlas::Shape shape, float roundness) {
    const int x0 = tileX(tile) + kInset;
    const int y0 = tileY(tile) + kInset;
    const float edge = 2.f / kContent;
    for (int y = 0; y < kContent; ++y) {
        for (int x = 0; x < kContent; ++x) {
            const float nx = (static_cast<float>(x) + 0.5f - kHalfContent) /
                             kHalfContent;
            const float ny = (static_cast<float>(y) + 0.5f - kHalfContent) /
                             kHalfContent;
            float alpha = 0.f;
            if (shape == BackgroundSpriteAtlas::Shape::Circle) {
                const float q = std::sqrt(nx * nx + ny * ny);
                alpha = 1.f - std::clamp((q - 1.f + edge) / edge, 0.f, 1.f);
            } else if (shape == BackgroundSpriteAtlas::Shape::Square) {
                const float r = roundness;
                const float qx = std::fabs(nx) - (1.f - r);
                const float qy = std::fabs(ny) - (1.f - r);
                const float outside = std::sqrt(std::max(qx, 0.f) * std::max(qx, 0.f) +
                                                std::max(qy, 0.f) * std::max(qy, 0.f));
                const float d = outside + std::min(std::max(qx, qy), 0.f) - r;
                alpha = 1.f - std::clamp((d + edge) / edge, 0.f, 1.f);
            } else {
                // Four samples per texel keep the diagonal and hexagonal edges
                // from looking stepped when a 60 px tile covers a 100 px shape.
                const float ox[4] = {-0.25f, 0.25f, -0.25f, 0.25f};
                const float oy[4] = {-0.25f, -0.25f, 0.25f, 0.25f};
                int hits = 0;
                for (int i = 0; i < 4; ++i) {
                    const float sx = nx + ox[i] * edge;
                    const float sy = ny + oy[i] * edge;
                    const bool inside = shape == BackgroundSpriteAtlas::Shape::Triangle
                        ? insideTriangle(sx, sy)
                        : (shape == BackgroundSpriteAtlas::Shape::Diamond
                            ? insideDiamond(sx, sy) : insideHexagon(sx, sy));
                    hits += inside ? 1 : 0;
                }
                alpha = static_cast<float>(hits) * 0.25f;
            }
            if (alpha > 0.0005f)
                putPixel(pixels, x0 + x, y0 + y, alpha);
        }
    }
}

int tierFor(float value, float minValue, float maxValue) {
    const float t = (value - minValue) / std::max(1e-4f, maxValue - minValue);
    return std::clamp(static_cast<int>(std::lround(t * 3.f)), 0, 3);
}

float normalHaloScale(int tier) {
    return 3.4f + 1.2f * (static_cast<float>(tier) / 3.f);
}

float bokehHaloScale(int tier) {
    return 2.8f + 0.6f * (static_cast<float>(tier) / 3.f);
}

} // namespace

void BackgroundSpriteAtlas::invalidate() {
    m_texture = nxui::Texture{};
    m_owner = nullptr;
    m_ownerEpoch = 0;
    m_shapeRoundness = -1.f;
    m_failed = false;
}

bool BackgroundSpriteAtlas::ensure(nxui::Renderer& ren, float shapeRoundness) {
    const float roundness = std::clamp(shapeRoundness, 0.f, 1.f);
    const std::uint64_t epoch = ren.resourceEpoch();
    if (m_texture.valid() && m_shapeRoundness != roundness) {
        // The square tile carries the rounded-corner profile, so a theme
        // change makes the atlas stale just as a renderer reset does.
        m_texture = nxui::Texture{};
        m_failed = false;
    }
    // The renderer can rebuild its descriptor table after sleep, device
    // recreation or texture-slot resets. Rebuild the atlas in that case rather
    // than sampling a descriptor that now belongs to another resource.
    if (m_owner != &ren || m_ownerEpoch != epoch) {
        m_texture = nxui::Texture{};
        m_owner = &ren;
        m_ownerEpoch = epoch;
        m_failed = false;
    }
    if (m_texture.valid()) {
        m_shapeRoundness = roundness;
        return true;
    }
    // A failed upload is almost always GPU-memory pressure. Retrying a 256 KB
    // allocation and upload every frame would turn the fallback path into a
    // hitch, so keep the triangle fallback until invalidate() is requested.
    if (m_failed)
        return false;

    std::vector<std::uint8_t> pixels(
        static_cast<std::size_t>(kAtlasWidth) * kAtlasHeight * 4u, 0);
    // Keep every texel white: Basic multiplies texture RGBA by the vertex
    // tint, so the tile carries coverage only.
    for (std::size_t i = 0; i < pixels.size(); i += 4) {
        pixels[i + 0] = 255;
        pixels[i + 1] = 255;
        pixels[i + 2] = 255;
    }

    for (int tier = 0; tier < 4; ++tier) {
        paintMote(pixels,
                  static_cast<Tile>(static_cast<int>(Tile::Mote0) + tier),
                  false, normalHaloScale(tier));
        paintMote(pixels,
                  static_cast<Tile>(static_cast<int>(Tile::Bokeh0) + tier),
                  true, bokehHaloScale(tier));
    }
    paintGlint(pixels, Tile::Glint);
    paintFlare(pixels, Tile::Flare);
    paintShape(pixels, Tile::ShapeCircle, Shape::Circle, 0.f);
    paintShape(pixels, Tile::ShapeTriangle, Shape::Triangle, 0.f);
    paintShape(pixels, Tile::ShapeSquare, Shape::Square, roundness);
    paintShape(pixels, Tile::ShapeDiamond, Shape::Diamond, 0.f);
    paintShape(pixels, Tile::ShapeHexagon, Shape::Hexagon, 0.f);
    // Extend edge coverage one texel into the transparent gutter so linear
    // sampling at the content boundary never fades a solid square or leaves a
    // half-alpha fringe around a mote. The second gutter texel stays clear so
    // neighbouring tiles cannot bleed into each other.
    for (int i = 0; i < static_cast<int>(Tile::Count); ++i)
        padTile(pixels, static_cast<Tile>(i));
    m_shapeRoundness = roundness;

    if (!m_texture.loadFromPixels(ren.gpu(), ren, pixels.data(),
                                  kAtlasWidth, kAtlasHeight)) {
        m_texture = nxui::Texture{};
        m_failed = true;
        DebugLog::log("[background] speck/shape atlas upload FAILED; using CPU fallback");
        return false;
    }
    DebugLog::log("[background] atlas uploaded %dx%d roundness=%.2f bytes=%zu",
                  kAtlasWidth, kAtlasHeight, roundness, m_texture.allocationSize());
    return true;
}

nxui::Rect BackgroundSpriteAtlas::region(Tile tile) const {
    const int index = std::clamp(static_cast<int>(tile), 0,
                                 static_cast<int>(Tile::Count) - 1);
    const int x = (index % kColumns) * kCellSize + kInset;
    const int y = (index / kColumns) * kCellSize + kInset;
    return {static_cast<float>(x), static_cast<float>(y),
            static_cast<float>(kCellSize - 2 * kInset),
            static_cast<float>(kCellSize - 2 * kInset)};
}

BackgroundSpriteAtlas::Tile BackgroundSpriteAtlas::moteTile(
    bool bokeh, float haloScale) const {
    if (bokeh) {
        const int tier = tierFor(haloScale, 2.8f, 3.4f);
        return static_cast<Tile>(static_cast<int>(Tile::Bokeh0) + tier);
    }
    const int tier = tierFor(haloScale, 3.4f, 4.6f);
    return static_cast<Tile>(static_cast<int>(Tile::Mote0) + tier);
}
