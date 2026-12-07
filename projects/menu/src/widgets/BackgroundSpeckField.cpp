#include "BackgroundSpeckField.hpp"

#include "core/FrameProfiler.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace {

constexpr float kTau = 6.28318530718f;

float hash01(std::uint32_t value) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return static_cast<float>(value) / 4294967295.f;
}

float smoothStep01(float edge0, float edge1, float value) {
    if (edge1 <= edge0)
        return value < edge1 ? 0.f : 1.f;
    const float t = std::clamp((value - edge0) / (edge1 - edge0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

nxui::Color blendColor(const nxui::Color& a, const nxui::Color& b, float t) {
    return nxui::Color::lerp(a, b, std::clamp(t, 0.f, 1.f));
}

nxui::Color consoleGrade(const nxui::Color& color, float depth) {
    const float luma = color.r * 0.2126f + color.g * 0.7152f + color.b * 0.0722f;
    const nxui::Color neutral(luma, luma, luma, 1.f);
    const nxui::Color muted = nxui::Color::lerp(color, neutral, 0.18f);
    const nxui::Color deep(0.018f, 0.028f, 0.055f, 1.f);
    return nxui::Color::lerp(muted, deep, std::clamp(depth, 0.f, 1.f));
}

nxui::Color gradientAt(const nxui::Color* palette, int count, float t) {
    count = std::clamp(count, 1, 5);
    if (!palette || count <= 1)
        return palette ? palette[0] : nxui::Color::white();
    const float wrapped = t - std::floor(t);
    if (count == 2) {
        const float wave = 0.5f - 0.5f * std::cos(wrapped * kTau);
        return blendColor(palette[0], palette[1], wave);
    }
    const float scaled = wrapped * static_cast<float>(count);
    const int index = static_cast<int>(std::floor(scaled)) % count;
    const float raw = scaled - std::floor(scaled);
    const float frac = raw * raw * (3.f - 2.f * raw);
    return blendColor(palette[index], palette[(index + 1) % count], frac);
}

struct RingTable {
    std::array<nxui::Vec2, 14> points{};
};

const std::array<RingTable, 3>& ringTables() {
    static const std::array<RingTable, 3> tables = [] {
        std::array<RingTable, 3> built{};
        const int counts[3] = {8, 10, 14};
        for (int t = 0; t < 3; ++t) {
            for (int s = 0; s < counts[t]; ++s) {
                const float angle = kTau * static_cast<float>(s) /
                                    static_cast<float>(counts[t]);
                built[static_cast<std::size_t>(t)]
                     .points[static_cast<std::size_t>(s)] = {
                         std::cos(angle), std::sin(angle)};
            }
        }
        return built;
    }();
    return tables;
}

} // namespace

void BackgroundSpeckField::draw(nxui::Renderer& ren, const Params& p) {
    perf::ScopedPass profile("bg-specks");
    if (!p.enabled || p.amount <= 0 || p.alpha <= 0.001f || !p.palette)
        return;

    // The atlas path costs two or three quads per mote instead of a layered
    // fan, so the top end no longer needs a per-style vertex budget: every
    // style can carry the same 80-mote field.
    const int count = std::clamp((p.amount * 80 + 50) / 100, 1, 80);
    const float shortSide = std::min(p.width, p.height);
    // Size scaling happens after the optional random factor, preserving each
    // mote's relative size when the slider moves. The glint's old 0.8 px floor
    // would otherwise stay huge on the smallest motes, so let that floor scale
    // down with the slider while keeping the default look unchanged.
    const float sizeScale = std::clamp(p.sizeScale, 0.25f, 2.0f);
    const float glintFloor = 0.8f * std::min(sizeScale, 1.f);
    const nxui::Color white = nxui::Color::white();
    // The atlas is built lazily on the first draw: the widget exists before
    // the GPU/renderer do, so it cannot own an uploaded texture from its
    // constructor. A failure falls back to the original triangle path below.
    // The same atlas serves the scrolling field: the widget can hold the phase
    // during overlay scrolls, so pausing must not change how a mote looks.
    const bool atlasReady = p.atlas &&
        p.atlas->ensure(ren, p.cornerRoundness);
    // A bright wallpaper swallows white dust, so give the field a little more
    // energy when one is behind it.
    const float wallLift = p.wallpaperVisible ? 1.22f : 1.f;
    auto fract = [](float value) { return value - std::floor(value); };
    auto alpha01 = [](float value) { return std::clamp(value, 0.f, 1.f); };

    const auto& tables = ringTables();

    // One soft mote: a flat heart, a gradient shoulder and, for the large
    // defocused tier, a faint aperture rim. Every layer shares the same tint
    // so the joins stay invisible; only the tiny glint goes white.
    auto drawMote = [&](float cx, float cy, float radius, float halo,
                        const nxui::Color& tint, const nxui::Color& core,
                        float strength, bool bokeh) {
        const int segs = radius < 2.2f ? 8 : (radius < 4.5f ? 10 : 14);
        const auto& circle = tables[segs == 8 ? 0 : (segs == 10 ? 1 : 2)];
        const float heartR = radius * (bokeh ? 0.45f : 0.30f);
        const float heartA = alpha01(strength * (bokeh ? 0.72f : 1.0f));
        const float shoulderR = radius * (bokeh ? 0.78f : 0.62f);
        const float shoulderA = alpha01(strength * (bokeh ? 0.40f : 0.38f));
        const float rimR = radius * 0.90f;
        const float rimA = alpha01(strength * 0.42f);

        auto ring = [&](float r0, float r1, float a0, float a1) {
            if (r1 <= r0 + 0.0001f)
                return;
            const nxui::Color c0 = tint.withAlpha(alpha01(a0));
            const nxui::Color c1 = tint.withAlpha(alpha01(a1));
            for (int s = 0; s < segs; ++s) {
                const nxui::Vec2 u0 = circle.points[static_cast<std::size_t>(s)];
                const nxui::Vec2 u1 =
                    circle.points[static_cast<std::size_t>((s + 1) % segs)];
                const nxui::Vec2 i0 = {cx + u0.x * r0, cy + u0.y * r0};
                const nxui::Vec2 i1 = {cx + u1.x * r0, cy + u1.y * r0};
                const nxui::Vec2 o0 = {cx + u0.x * r1, cy + u0.y * r1};
                const nxui::Vec2 o1 = {cx + u1.x * r1, cy + u1.y * r1};
                ren.drawGradientTriangle(i0, i1, o1, c0, c0, c1);
                ren.drawGradientTriangle(i0, o1, o0, c0, c1, c1);
            }
        };

        const float glintR = std::max(glintFloor,
                                      radius * (bokeh ? 0.16f : 0.135f));
        auto drawGlint = [&] {
            ren.drawCircle({cx, cy}, glintR,
                           core.withAlpha(alpha01(strength * 1.08f)), 10);
        };

        // The heart is a fan on the same ring vertices as the first band, not
        // a separate circle: the two surfaces share an edge, so no AA seam can
        // appear where the flat core hands over to the halo.
        if (heartR >= 0.2f) {
            const nxui::Color heart = tint.withAlpha(heartA);
            for (int s = 0; s < segs; ++s) {
                const nxui::Vec2 u0 = circle.points[static_cast<std::size_t>(s)];
                const nxui::Vec2 u1 =
                    circle.points[static_cast<std::size_t>((s + 1) % segs)];
                ren.drawGradientTriangle(
                    {cx, cy},
                    {cx + u0.x * heartR, cy + u0.y * heartR},
                    {cx + u1.x * heartR, cy + u1.y * heartR},
                    heart, heart, heart);
            }
        }
        ring(heartR, shoulderR, heartA, shoulderA);
        if (bokeh) {
            ring(shoulderR, rimR, shoulderA, rimA);
            ring(rimR, halo, rimA, 0.f);
        } else {
            ring(shoulderR, halo, shoulderA, 0.f);
        }
        drawGlint();
    };

    // A lens sparkle: four tapered diamonds whose alpha falls to zero at the
    // tips, so the flare fades out instead of ending in a hard line.
    auto drawFlare = [&](float cx, float cy, float len, float halfWidth,
                         const nxui::Color& color, float strength) {
        const float a = alpha01(strength);
        if (a <= 0.01f)
            return;
        const nxui::Color tip = color.withAlpha(0.f);
        const nxui::Color mid = color.withAlpha(a * 0.45f);
        const nxui::Color centre = color.withAlpha(a);
        const float knee = len * 0.30f;
        const float w = std::max(0.6f, halfWidth);
        ren.drawGradientTriangle({cx, cy}, {cx + knee, cy - w}, {cx + len, cy},
                                 centre, mid, tip);
        ren.drawGradientTriangle({cx, cy}, {cx + len, cy}, {cx + knee, cy + w},
                                 centre, tip, mid);
        ren.drawGradientTriangle({cx, cy}, {cx - len, cy}, {cx - knee, cy + w},
                                 centre, tip, mid);
        ren.drawGradientTriangle({cx, cy}, {cx - knee, cy - w}, {cx - len, cy},
                                 centre, mid, tip);
        ren.drawGradientTriangle({cx, cy}, {cx - w, cy - knee}, {cx, cy - len},
                                 centre, mid, tip);
        ren.drawGradientTriangle({cx, cy}, {cx, cy - len}, {cx + w, cy - knee},
                                 centre, tip, mid);
        ren.drawGradientTriangle({cx, cy}, {cx, cy + len}, {cx + w, cy + knee},
                                 centre, tip, mid);
        ren.drawGradientTriangle({cx, cy}, {cx + w, cy + knee}, {cx, cy + len},
                                 centre, mid, tip);
    };

    // Speck descriptors are seed-derived constants. Rebuilding the same ten
    // hashes and radius formulas for every mote on every frame was pure CPU
    // work; build each mote once and only advance its progress here. A fixed
    // 80-entry array keeps the scroll path allocation-free. These fields must
    // stay independent of palette and screen size; size and glow are derived
    // from the current randomize switches each frame.
    struct SpeckDescriptor {
        float depth;
        float rate;
        float phaseOffset;
        float lane;
        float swayCycles;
        float twinkleOffset;
        float twinkleSpeed;
        float temperature;
        float sizeSeed;
        std::uint32_t seed;
        bool bokeh;
        bool medium;
        bool flare;
    };
    static std::array<SpeckDescriptor, 80> descriptors{};
    static int descriptorCount = 0;
    for (int i = descriptorCount; i < count; ++i) {
        const std::uint32_t seed = static_cast<std::uint32_t>(i) * 2654435761u;
        SpeckDescriptor d{};
        d.depth = hash01(seed + 11u);
        const float sizeSeed = hash01(seed + 53u);
        // A balanced split, not a hashed roll: with 44 motes the field always
        // gets four large orbs and eleven medium ones instead of whatever the
        // hash happened to produce. Lanes still spread them across the frame.
        d.bokeh = (i % 10) == 4;
        d.medium = !d.bokeh && (i % 4) == 1;

        // Near motes cross faster than far ones, which reads as parallax;
        // the jitter keeps them from moving as one curtain.
        d.rate = (0.30f + 0.85f * d.depth) *
                 (0.85f + 0.30f * hash01(seed + 37u));
        d.phaseOffset = hash01(seed + 43u);
        d.lane = fract(0.5f + 0.61803398875f * static_cast<float>(i) +
                       0.07f * hash01(seed + 23u));
        d.swayCycles = 0.7f + 0.9f * hash01(seed + 67u);
        d.twinkleOffset = hash01(seed + 107u) * kTau;
        d.twinkleSpeed = 1.2f + 1.6f * hash01(seed + 101u);
        d.temperature = hash01(seed + 113u);
        d.sizeSeed = sizeSeed;
        d.seed = seed;
        d.flare = !d.bokeh && hash01(seed + 97u) > 0.92f;
        descriptors[static_cast<std::size_t>(i)] = d;
        descriptorCount = i + 1;
    }

    // Size and glow are derived here, not baked into the descriptor, so the
    // two randomize switches take effect immediately without rebuilding the
    // field. Turning a switch off keeps the bokeh/medium/fine tiers but evens
    // out the variation inside each tier.
    auto radiusFactorFor = [&](const SpeckDescriptor& d) {
        // Off means one shared size for the whole field, not merely a fixed
        // choice inside each tier. The bokeh/medium/fine shapes remain, but
        // their dimensions no longer vary.
        if (!p.randomSize) return 0.0035f;
        if (d.bokeh)
            return (0.0060f + 0.0038f * d.sizeSeed) *
                   (0.92f + 0.30f * d.depth);
        if (d.medium)
            return (0.0021f + 0.0024f * d.sizeSeed) *
                   (0.88f + 0.30f * d.depth);
        return (0.0010f + 0.0020f * d.sizeSeed * d.sizeSeed) *
               (0.85f + 0.28f * d.depth);
    };
    auto peakAlphaFor = [&](const SpeckDescriptor& d) {
        if (!p.randomGlow) return 0.58f;
        if (d.bokeh) return 0.40f + 0.22f * d.depth;
        if (d.medium) return 0.42f + 0.30f * d.depth;
        return 0.50f + 0.40f * d.depth;
    };
    auto haloScaleFor = [&](const SpeckDescriptor& d) {
        if (!p.randomGlow) return 3.4f;
        return d.bokeh ? (2.8f + 0.6f * d.depth)
                       : (3.4f + 1.2f * d.depth);
    };
    const int direction = std::clamp(p.direction, 0, 4);

    for (int i = 0; i < count; ++i) {
        const SpeckDescriptor& d = descriptors[static_cast<std::size_t>(i)];
        const double phase = p.phase * static_cast<double>(d.rate) +
                             static_cast<double>(d.phaseOffset);
        const float progress = static_cast<float>(phase - std::floor(phase));
        const float life = smoothStep01(0.f, 0.12f, progress) *
                           (1.f - smoothStep01(0.82f, 1.f, progress));
        if (life <= 0.01f)
            continue;

        const float radius = shortSide * radiusFactorFor(d) * sizeScale;
        const float halo = radius * haloScaleFor(d);

        float dirX = 0.f;
        float dirY = -1.f;
        switch (direction) {
        case 1: dirY = 1.f; break;
        case 2: dirX = -1.f; dirY = 0.f; break;
        case 3: dirX = 1.f; dirY = 0.f; break;
        case 4: {
            // Re-roll the heading once per travel cycle. The cycle boundary is
            // the fade-out/fade-in point, so the new heading starts unseen and
            // the mote keeps moving instead of following one fixed diagonal
            // forever. The slope cap keeps Random horizontal-biased.
            const std::uint32_t cycle = static_cast<std::uint32_t>(
                std::floor(phase));
            const std::uint32_t dirSeed =
                d.seed + 149u + cycle * 0x9e3779b9u;
            const float slope = (hash01(dirSeed) * 2.f - 1.f) * 0.58f;
            const float side = hash01(dirSeed + 2u) < 0.5f ? -1.f : 1.f;
            const float length = std::sqrt(1.f + slope * slope);
            dirX = side / length;
            dirY = slope / length;
            break;
        }
        default: break;
        }
        const float dirLength = std::sqrt(dirX * dirX + dirY * dirY);
        dirX /= dirLength;
        dirY /= dirLength;
        const float perpX = -dirY;
        const float perpY = dirX;

        // The same path model covers all five directions: a centre line along
        // the heading, a lane perpendicular to it and a gentle sway. Random
        // diagonal headings cross the same box but never at 90 degrees.
        const float travel = std::abs(dirX) * p.width +
                             std::abs(dirY) * p.height +
                             shortSide * 0.12f;
        const float laneSpan = std::abs(perpX) * p.width +
                               std::abs(perpY) * p.height;
        // A diagonal lane covers more screen than an axis lane; keep the
        // random field inside a slightly tighter band so its faster corner
        // exits do not make Random look noticeably emptier.
        const float laneScale = direction == 4 ? 0.72f : 0.92f;
        const float laneOffset = (d.lane - 0.5f) * laneSpan * laneScale;
        const float sway = std::sin(progress * kTau * d.swayCycles +
                                    d.twinkleOffset) *
                           p.width * (0.003f + 0.011f * d.depth);
        const float glide = (d.depth - 0.5f) * p.width * 0.010f * progress;
        // Random gets a second, slower perpendicular wander. Its base heading
        // stays diagonal, but the visible path curves through the field
        // instead of being one fixed straight line.
        const float wander = direction == 4
            ? std::sin(progress * kTau * 0.72f + d.twinkleOffset) *
                  p.width * 0.016f
            : 0.f;
        const float sideOffset = laneOffset + sway + glide + wander;
        const float centreX = p.rect.x + p.width * 0.5f;
        const float centreY = p.rect.y + p.height * 0.5f;
        const float x = centreX + dirX * ((progress - 0.5f) * travel) +
                        perpX * sideOffset;
        const float y = centreY + dirY * ((progress - 0.5f) * travel) +
                        perpY * sideOffset;
        // Sway can carry a mote just past an edge; a fully outside halo has no
        // visible pixels, so skip its quads instead of submitting them.
        if (x + halo < p.rect.x || x - halo > p.rect.right() ||
            y + halo < p.rect.y || y - halo > p.rect.bottom())
            continue;

        const float tw = 0.5f + 0.5f * std::sin(
            progress * kTau * d.twinkleSpeed + d.twinkleOffset);
        const float pulse = !p.randomGlow
            ? 1.f
            : (d.bokeh ? (0.85f + 0.15f * tw)
                       : (0.45f + 0.55f * tw));
        const float a = std::min(0.95f,
                                 p.alpha * peakAlphaFor(d) * pulse * life * wallLift);
        // The fade-in/out tails are visually empty; skipping them removes a
        // few quads per frame without changing the field.
        if (a <= 0.004f)
            continue;

        // When the animated field is off, the background is the theme's static
        // gradient, so tint the motes from that pair rather than from an
        // unrelated animated palette.
        const nxui::Color sourceTint = p.animated
            ? gradientAt(p.palette, p.paletteCount,
                         d.lane * 0.8f + d.depth * 0.2f + p.palettePhase * 0.15f)
            : blendColor(p.secondary, p.accent, d.lane);
        nxui::Color tint = nxui::Color::lerp(
            consoleGrade(sourceTint, 0.04f), white, d.bokeh ? 0.36f : 0.52f);
        if (d.temperature > 0.74f) {
            tint = nxui::Color::lerp(tint, {1.0f, 0.84f, 0.64f, 1.f}, 0.30f);
        } else if (d.temperature < 0.18f) {
            tint = nxui::Color::lerp(tint, {0.70f, 0.85f, 1.0f, 1.f}, 0.32f);
        }
        const nxui::Color core = nxui::Color::lerp(tint, white, 0.72f);

        if (atlasReady) {
            const nxui::Texture* atlasTex = p.atlas->texture();
            const BackgroundSpriteAtlas::Tile tile =
                p.atlas->moteTile(d.bokeh, haloScaleFor(d));
            const nxui::Rect baseDest{x - halo, y - halo,
                                      halo * 2.f, halo * 2.f};
            ren.drawTextureSub(atlasTex, p.atlas->region(tile), baseDest,
                               tint.withAlpha(a));

            const float glintR = std::max(glintFloor, radius *
                                          (d.bokeh ? 0.16f : 0.135f));
            ren.drawTextureSub(
                atlasTex, p.atlas->region(BackgroundSpriteAtlas::Tile::Glint),
                {x - glintR, y - glintR, glintR * 2.f, glintR * 2.f},
                core.withAlpha(std::min(1.f, a * 1.08f)));

            // The flare is a rare accent. Keep it in the same atlas texture as
            // the mote and glint so every resting speck remains in one batch;
            // the tile bakes the four tapered diamonds that used to cost eight
            // gradient triangles and a texture switch per flare.
            if (d.flare && p.randomGlow && radius > 1.0f) {
                const float flareHalo = halo * 1.10f;
                ren.drawTextureSub(
                    atlasTex,
                    p.atlas->region(BackgroundSpriteAtlas::Tile::Flare),
                    {x - flareHalo, y - flareHalo,
                     flareHalo * 2.f, flareHalo * 2.f},
                    core.withAlpha(std::min(1.f, a * 0.65f)));
            }
        } else {
            drawMote(x, y, radius, halo, tint, core, a, d.bokeh);
            if (d.flare && p.randomGlow && radius > 1.0f) {
                drawFlare(x, y, halo * 1.10f,
                          std::max(0.9f, radius * 0.42f), core, a * 0.65f);
            }
        }
    }
}
