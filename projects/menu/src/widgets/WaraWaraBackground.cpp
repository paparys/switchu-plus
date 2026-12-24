#include "WaraWaraBackground.hpp"
#include "AnimatedWallpaper.hpp"
#include "BackgroundSpeckField.hpp"
#include "core/DebugLog.hpp"
#include "core/FrameProfiler.hpp"
#include <array>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <nxui/third_party/stb/stb_image.h>

namespace {

constexpr int kBackgroundRenderReserveVertices = 13312;
// A rounded square emits 13 triangles per glass layer (39 vertices), not the
// 12/36 the first estimate assumed; the budget and its log were 8% low.
constexpr int kWorstCaseShapeVertices = 39;
constexpr int kGlassShapeLayers = 3;
// Theme manifests are untrusted configuration. A 14x8 grid combined with
// quad symmetry previously expanded to 448 shapes per frame. Preserve the
// composition while bounding fill/geometry cost on the handheld GPU.
constexpr int kGridRenderedShapeBudget = 160;
// The heaviest background (Spiral plus 68 specks) costs about 21k vertices;
// 80 floating copies at three glass layers (~9.4k) keep the whole frame inside
// the 32,768-vertex buffer. The speck cap carries the worst case, so dense
// themes keep every shape they ask for.
constexpr int kFloatingRenderedShapeBudget = 80;
constexpr int kDenseRenderCopyThreshold = 64;
constexpr int kRoundedPointCapacity = 16;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kHalfPi = kPi * 0.5f;
// Main-colour strength as 0..1 coverage over the accent field.
float gradientBaseWash(int mixPct) {
    return static_cast<float>(std::clamp(mixPct, 0, 100)) / 100.f;
}
constexpr float kShapeBodyAlphaMin = 0.84f;
constexpr float kShapeBodyAlphaMax = 0.92f;
constexpr float kShapeHighlightAlpha = 0.18f;
constexpr float kFloatingShapeEdgeAlpha = 0.11f;
constexpr float kGridShapeEdgeAlpha = 0.08f;

float degreesToRadians(float degrees) {
    return degrees * kPi / 180.f;
}

nxui::Color blendColor(const nxui::Color& a, const nxui::Color& b, float t) {
    return nxui::Color::lerp(a, b, std::clamp(t, 0.f, 1.f));
}

float smoothStep01(float edge0, float edge1, float value) {
    if (edge1 <= edge0)
        return value < edge1 ? 0.f : 1.f;
    const float t = std::clamp((value - edge0) / (edge1 - edge0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

#ifndef NXUI_BACKEND_DEKO3D
// The SDL2 fallback has to match the fragment shader's closeness controls so
// the same slider produces the same spacing on both renderers. At 1.0 this is
// the identity; above it features pack toward the middle, below it spreads
// them out, while the outer extremes stay fixed.
float closenessWarp(float t, float closeness) {
    const float x = std::clamp(t, 0.f, 1.f);
    const float k = 2.f * (1.f - closeness);
    return x + k * x * (1.f - x) * (x - 0.5f);
}

float closenessWarpRange(float t, float closeness, float lo, float hi) {
    if (std::fabs(closeness - 1.f) <= 0.0001f)
        return t;
    const float span = std::max(hi - lo, 0.0001f);
    const float u = std::clamp((t - lo) / span, 0.f, 1.f);
    return lo + closenessWarp(u, closeness) * span;
}
#endif

std::uint32_t hash32(std::uint32_t value) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return value;
}

float hash01(std::uint32_t value) {
    return static_cast<float>(hash32(value)) / 4294967295.f;
}

// Console backgrounds need to sit behind text and glass, not compete with them.
// Pull the user's palette toward neutral and a deep console navy so every mode
// shares one lighting range instead of looking like a set of unrelated demos.
nxui::Color consoleGrade(const nxui::Color& color, float depth) {
    const float luma = color.r * 0.2126f + color.g * 0.7152f + color.b * 0.0722f;
    const nxui::Color neutral(luma, luma, luma, 1.f);
    const nxui::Color muted = nxui::Color::lerp(color, neutral, 0.18f);
    const nxui::Color deep(0.018f, 0.028f, 0.055f, 1.f);
    return nxui::Color::lerp(muted, deep, std::clamp(depth, 0.f, 1.f));
}

void appendArcPoints(std::array<nxui::Vec2, kRoundedPointCapacity>& points,
                     int& count,
                     float centerX,
                     float centerY,
                     float radius,
                     float startAngle,
                     float endAngle,
                     int segments,
                     bool includeStart)
{
    int startIndex = includeStart ? 0 : 1;
    for (int i = startIndex; i <= segments && count < kRoundedPointCapacity; ++i) {
        float t = segments > 0 ? (float)i / (float)segments : 0.f;
        float angle = startAngle + (endAngle - startAngle) * t;
        points[count++] = {centerX + std::cos(angle) * radius,
                           centerY + std::sin(angle) * radius};
    }
}

float random01() {
    return (std::rand() % 1000) / 1000.f;
}

float relativeLuma(const nxui::Color& c) {
    return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
}

// Sparse mean luminance of a decoded RGBA image, weighted by alpha.
float sampleRgbaLuminance(const std::uint8_t* rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0)
        return -1.f;
    const std::size_t total = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    const std::size_t step = std::max<std::size_t>(1, total / 4096);
    double sum = 0.0;
    double weight = 0.0;
    for (std::size_t i = 0; i < total; i += step) {
        const std::uint8_t* p = rgba + i * 4u;
        const float a = static_cast<float>(p[3]) / 255.f;
        if (a < 0.05f)
            continue;
        const float l = (0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]) / 255.f;
        sum += static_cast<double>(l) * a;
        weight += a;
    }
    if (weight <= 0.0)
        return -1.f;
    return static_cast<float>(sum / weight);
}

float randomRange(float minValue, float maxValue) {
    return minValue + (maxValue - minValue) * random01();
}

float wrapValue(float value, float minValue, float maxValue) {
    float span = maxValue - minValue;
    if (span <= 0.f)
        return minValue;
    while (value < minValue)
        value += span;
    while (value > maxValue)
        value -= span;
    return value;
}

int symmetryMultiplier(WaraWaraBackground::Symmetry symmetry) {
    switch (symmetry) {
        case WaraWaraBackground::Symmetry::MirrorHorizontal:
        case WaraWaraBackground::Symmetry::MirrorVertical:
            return 2;
        case WaraWaraBackground::Symmetry::Quad:
            return 4;
        case WaraWaraBackground::Symmetry::None:
        default:
            return 1;
    }
}

int maxSafeBaseShapeCount(const WaraWaraBackground::Config& config) {
    const int multiplier = std::max(1, symmetryMultiplier(config.symmetry));
    const int maxBudget = std::max(1, nxui::GpuDevice::MAX_VERTICES - kBackgroundRenderReserveVertices);
    const int perShapeBudget = std::max(1, kWorstCaseShapeVertices * kGlassShapeLayers * multiplier);
    return std::max(1, maxBudget / perShapeBudget);
}

int maxVisualBaseShapeCount(const WaraWaraBackground::Config& config) {
    const int multiplier = std::max(1, symmetryMultiplier(config.symmetry));
    const int renderedBudget = (config.layout == WaraWaraBackground::Layout::Grid)
        ? kGridRenderedShapeBudget
        : kFloatingRenderedShapeBudget;
    return std::max(1, renderedBudget / multiplier);
}

int renderedShapeCopies(const WaraWaraBackground::Config& config, int baseShapeCount) {
    return std::max(0, baseShapeCount) * std::max(1, symmetryMultiplier(config.symmetry));
}

bool useDenseRenderMode(const WaraWaraBackground::Config& config, int baseShapeCount) {
    return config.layout == WaraWaraBackground::Layout::Grid
        && renderedShapeCopies(config, baseShapeCount) >= kDenseRenderCopyThreshold;
}

std::uint64_t estimateVertexCount(const WaraWaraBackground::Config& config, int baseShapeCount) {
    return (std::uint64_t)std::max(0, baseShapeCount)
        * (std::uint64_t)std::max(1, symmetryMultiplier(config.symmetry))
        * (std::uint64_t)kWorstCaseShapeVertices
        * (std::uint64_t)kGlassShapeLayers;
}

} // namespace

WaraWaraBackground::WaraWaraBackground() { regenerate(30); }

void WaraWaraBackground::setShapesEnabled(bool enabled) {
    if (m_shapesEnabled == enabled)
        return;
    m_shapesEnabled = enabled;
    if (!enabled) {
        m_shapes.clear();
        // Release the shared sprite texture when neither consumer is active.
        if (!m_gradientSpecks || m_gradientSpeckAmount <= 0)
            m_spriteAtlas.invalidate();
    } else {
        regenerate(0);
    }
    DebugLog::log("[background] shapes enabled=%d", enabled ? 1 : 0);
}

void WaraWaraBackground::setGradientAnimation(
    bool enabled,
    const std::array<nxui::Color, switchu::ui::kGradientColorSlots>& colors,
    int colorCount,
    switchu::ui::GradientStyle style) {
    const int count = std::clamp(colorCount, 1, switchu::ui::kGradientColorSlots);
    const auto normalizedStyle = switchu::ui::gradientStyleFromInt(
        static_cast<int>(style));
    bool changed = m_gradientAnimated != enabled ||
                   m_gradientColorCount != count ||
                   m_gradientStyle != normalizedStyle;
    for (int i = 0; i < switchu::ui::kGradientColorSlots; ++i) {
        const nxui::Color color = colors[static_cast<std::size_t>(i)].withAlpha(1.f);
        if (m_gradientColors[static_cast<std::size_t>(i)].r != color.r ||
            m_gradientColors[static_cast<std::size_t>(i)].g != color.g ||
            m_gradientColors[static_cast<std::size_t>(i)].b != color.b)
            changed = true;
        m_gradientColors[static_cast<std::size_t>(i)] = color;
    }
    m_gradientAnimated = enabled;
    m_gradientColorCount = count;
    m_gradientStyle = normalizedStyle;
    rebuildGradientPalette();
    m_patternPass.invalidate();
    if (changed)
        DebugLog::log("[background] animated gradient=%d style=%d colors=%d "
                      "a=%.2f,%.2f,%.2f b=%.2f,%.2f,%.2f c=%.2f,%.2f,%.2f "
                      "d=%.2f,%.2f,%.2f e=%.2f,%.2f,%.2f",
                      enabled ? 1 : 0, static_cast<int>(normalizedStyle), count,
                      colors[0].r, colors[0].g, colors[0].b,
                      colors[1].r, colors[1].g, colors[1].b,
                      colors[2].r, colors[2].g, colors[2].b,
                      colors[3].r, colors[3].g, colors[3].b,
                      colors[4].r, colors[4].g, colors[4].b);
}

void WaraWaraBackground::rebuildGradientPalette() {
    // The selected main colour is a backdrop layer, not a palette tint, so an
    // explicit main colour leaves the chosen accents untouched. Auto keeps the
    // old harmonisation around Gradient color 1.
    const nxui::Color neutral{0.055f, 0.075f, 0.13f, 1.f};
    // An explicit main colour leaves the accents untouched. Mesh is a
    // full-screen colour field and always keeps the picks raw, even if the
    // user switches its base to Auto at 0%, so its red/blue range stays
    // faithful to the reference. Other styles keep the existing Auto harmony.
    const bool rawPalette = m_gradientBaseEnabled ||
                            m_gradientStyle == switchu::ui::GradientStyle::Mesh;
    for (int i = 0; i < switchu::ui::kGradientColorSlots; ++i) {
        const nxui::Color source = m_gradientColors[static_cast<std::size_t>(i)];
        m_gradientHarmonizedColors[static_cast<std::size_t>(i)] =
            rawPalette
                ? source
                : blendColor(blendColor(source, m_gradientColors[0], 0.24f),
                             neutral, 0.08f);
    }
}

void WaraWaraBackground::setGradientBase(bool enabled, const nxui::Color& color,
                                         int mixPct) {
    const nxui::Color normalized = color.withAlpha(1.f);
    const int mix = std::clamp(mixPct, 0, 100);
    const bool changed = m_gradientBaseEnabled != enabled ||
                         m_gradientBaseMix != mix ||
                         m_gradientBaseColor.r != normalized.r ||
                         m_gradientBaseColor.g != normalized.g ||
                         m_gradientBaseColor.b != normalized.b;
    m_gradientBaseEnabled = enabled;
    m_gradientBaseColor = normalized;
    m_gradientBaseMix = mix;
    if (changed) {
        rebuildGradientPalette();
        m_patternPass.invalidate();
        DebugLog::log("[background] gradient base=%d rgb=%.2f,%.2f,%.2f mix=%d",
                      enabled ? 1 : 0, normalized.r, normalized.g,
                      normalized.b, mix);
    }
}

void WaraWaraBackground::setGradientStyleTuning(
    const switchu::ui::GradientStyleTuning& tuning) {
    const int speed = std::clamp(tuning.speed, 25, 200);
    const int intensity = std::clamp(tuning.intensity, 0, 150);
    const int scale = std::clamp(tuning.scale, 50, 200);
    const int detail = std::clamp(tuning.detail, 25, 175);
    const int closeness = std::clamp(tuning.closeness, 25, 200);
    const int variation = std::clamp(tuning.variation, 0, 200);
    const bool changed = m_gradientStyleSpeed != speed ||
                         m_gradientStyleIntensity != intensity ||
                         m_gradientStyleScale != scale ||
                         m_gradientStyleDetail != detail ||
                         m_gradientStyleCloseness != closeness ||
                         m_gradientStyleVariation != variation;
    m_gradientStyleSpeed = speed;
    m_gradientStyleIntensity = intensity;
    m_gradientStyleScale = scale;
    m_gradientStyleDetail = detail;
    m_gradientStyleCloseness = closeness;
    m_gradientStyleVariation = variation;
    if (changed) {
        m_patternPass.invalidate();
        DebugLog::log("[background] gradient tuning style=%d speed=%d strength=%d "
                      "scale=%d detail=%d closeness=%d variation=%d",
                      static_cast<int>(m_gradientStyle), speed, intensity,
                      scale, detail, closeness, variation);
    }
}

void WaraWaraBackground::setGradientSpecks(bool enabled, int amount, int speed,
                                           int direction, bool randomSize,
                                           bool randomGlow, int sizePct) {
    const int clampedAmount = std::clamp(amount, 0, 100);
    const int clampedSpeed = std::clamp(speed, 1, 100);
    const int clampedSize = std::clamp(sizePct, 25, 200);
    const int clampedDirection = std::clamp(direction, 0, 4);
    const bool changed = m_gradientSpecks != enabled ||
                         m_gradientSpeckAmount != clampedAmount ||
                         m_gradientSpeckSpeed != clampedSpeed ||
                         m_gradientSpeckSize != clampedSize ||
                         m_gradientSpeckDirection != clampedDirection ||
                         m_gradientSpeckRandomSize != randomSize ||
                         m_gradientSpeckRandomGlow != randomGlow;
    m_gradientSpecks = enabled;
    m_gradientSpeckAmount = clampedAmount;
    m_gradientSpeckSpeed = clampedSpeed;
    m_gradientSpeckSize = clampedSize;
    m_gradientSpeckDirection = clampedDirection;
    m_gradientSpeckRandomSize = randomSize;
    m_gradientSpeckRandomGlow = randomGlow;
    if (changed && (!enabled || clampedAmount <= 0))
        m_spriteAtlas.invalidate();
    if (changed)
        DebugLog::log("[background] gradient specks=%d amount=%d speed=%d "
                      "size=%d direction=%d randomSize=%d randomGlow=%d",
                      enabled ? 1 : 0, clampedAmount, clampedSpeed,
                      clampedSize, clampedDirection, randomSize ? 1 : 0,
                      randomGlow ? 1 : 0);
}

void WaraWaraBackground::setConfig(const Config& config) {
    m_config = config;
    m_config.shapeCount = std::max(1, m_config.shapeCount);
    m_config.gridColumns = std::max(1, m_config.gridColumns);
    m_config.gridRows = std::max(1, m_config.gridRows);
    m_config.spacingX = std::max(1.f, m_config.spacingX);
    m_config.spacingY = std::max(1.f, m_config.spacingY);
    m_config.sizeMin = std::max(1.f, m_config.sizeMin);
    m_config.sizeMax = std::max(m_config.sizeMin, m_config.sizeMax);
    m_config.speedMin = std::max(0.f, m_config.speedMin);
    m_config.speedMax = std::max(m_config.speedMin, m_config.speedMax);
    m_config.wobble = std::max(0.f, m_config.wobble);
    m_config.opacity = std::clamp(m_config.opacity, 0.f, 1.f);
    m_config.cornerRoundness = std::clamp(m_config.cornerRoundness, 0.f, 1.f);
    m_config.imageOpacity = std::clamp(m_config.imageOpacity, 0.f, 1.f);
    regenerate(0);
}

void WaraWaraBackground::drawDepthField(nxui::Renderer& ren,
                                        const nxui::Color& topColor,
                                        const nxui::Color& bottomColor,
                                        float depth, float alpha) const {
    const nxui::Color top = consoleGrade(topColor, depth - 0.06f);
    const nxui::Color bottom = consoleGrade(bottomColor, depth + 0.12f);
    ren.drawGradientRect(m_rect, top.withAlpha(alpha), bottom.withAlpha(alpha));
}

bool WaraWaraBackground::loadSourcePixels(const std::string& path) {
    int w = 0, h = 0, ch = 0;
    uint8_t* raw = stbi_load(path.c_str(), &w, &h, &ch, 4);
    if (!raw || w <= 0 || h <= 0) {
        if (raw)
            stbi_image_free(raw);
        m_sourceRgba.clear();
        m_sourceW = m_sourceH = 0;
        return false;
    }
    // Match Texture::loadFromFile's max-side 1280 nearest downscale so the
    // untreated bake is pixel-identical to the previous upload path.
    constexpr int kMaxSide = 1280;
    if (w > kMaxSide || h > kMaxSide) {
        const float scale = std::min(static_cast<float>(kMaxSide) / w,
                                     static_cast<float>(kMaxSide) / h);
        const int dw = std::max(1, static_cast<int>(w * scale));
        const int dh = std::max(1, static_cast<int>(h * scale));
        m_sourceRgba.resize(static_cast<std::size_t>(dw) * dh * 4u);
        for (int y = 0; y < dh; ++y) {
            const int sy = y * h / dh;
            for (int x = 0; x < dw; ++x) {
                const int sx = x * w / dw;
                std::memcpy(&m_sourceRgba[(static_cast<std::size_t>(y) * dw + x) * 4u],
                            raw + (static_cast<std::size_t>(sy) * w + sx) * 4u, 4u);
            }
        }
        m_sourceW = dw;
        m_sourceH = dh;
    } else {
        m_sourceRgba.assign(raw, raw + static_cast<std::size_t>(w) * h * 4u);
        m_sourceW = w;
        m_sourceH = h;
    }
    stbi_image_free(raw);
    m_wallpaperLuma = sampleRgbaLuminance(m_sourceRgba.data(), m_sourceW, m_sourceH);
    return !m_sourceRgba.empty();
}

bool WaraWaraBackground::bakeTreatment() {
    if (m_sourceRgba.empty() || m_sourceW <= 0 || m_sourceH <= 0 ||
        !m_gpu || !m_ren || hasAnimatedWallpaper() || m_treatInFlight)
        return false;

    const int w = m_sourceW;
    const int h = m_sourceH;
    const int vibrance = std::clamp(m_treatmentVibrance, 0, 100);
    const int sharpness = std::clamp(m_treatmentSharpness, 0, 100);
    const int noise = std::clamp(m_treatmentNoise, 0, 100);
    const std::uint64_t generation = m_treatGeneration;
    std::vector<std::uint8_t> source = m_sourceRgba;

    // The colour passes are CPU-heavy at 1280x720. Run them on a worker so a
    // slider drag never blocks the render thread; the finished pixels are
    // uploaded on the next update.
    try {
        m_treatFuture = std::async(std::launch::async,
            [source = std::move(source), w, h, vibrance, sharpness, noise,
             generation]() mutable -> TreatResult {
            TreatResult out;
            out.rgba = std::move(source);
            out.w = w;
            out.h = h;
            out.generation = generation;

            if (vibrance > 0) {
                const float amount = vibrance / 100.f * 0.65f;
                auto toByte = [](float v) {
                    return static_cast<std::uint8_t>(
                        std::clamp(v * 255.f + 0.5f, 0.f, 255.f));
                };
                for (std::size_t i = 0; i + 3 < out.rgba.size(); i += 4) {
                    std::uint8_t* p = &out.rgba[i];
                    const float r = p[0] / 255.f, g = p[1] / 255.f, b = p[2] / 255.f;
                    const float maxc = std::max({r, g, b});
                    const float minc = std::min({r, g, b});
                    const float sat = maxc > 0.0001f ? (maxc - minc) / maxc : 0.f;
                    // Muted colours gain the most, already-saturated ones barely move.
                    const float boost = 1.f + amount * (1.f - sat);
                    const float lum = 0.299f * r + 0.587f * g + 0.114f * b;
                    p[0] = toByte(lum + (r - lum) * boost);
                    p[1] = toByte(lum + (g - lum) * boost);
                    p[2] = toByte(lum + (b - lum) * boost);
                }
            }

            if (sharpness > 0) {
                const std::vector<std::uint8_t> scratch = out.rgba;
                const float amount = sharpness / 100.f;
                for (int y = 0; y < h; ++y) {
                    for (int x = 0; x < w; ++x) {
                        int sumR = 0, sumG = 0, sumB = 0, taps = 0;
                        for (int oy = -1; oy <= 1; ++oy) {
                            const int sy = std::clamp(y + oy, 0, h - 1);
                            for (int ox = -1; ox <= 1; ++ox) {
                                const int sx = std::clamp(x + ox, 0, w - 1);
                                const std::uint8_t* q =
                                    &scratch[(static_cast<std::size_t>(sy) * w + sx) * 4u];
                                sumR += q[0]; sumG += q[1]; sumB += q[2];
                                ++taps;
                            }
                        }
                        std::uint8_t* p =
                            &out.rgba[(static_cast<std::size_t>(y) * w + x) * 4u];
                        auto sharpen = [amount](int src, int avg) {
                            return static_cast<std::uint8_t>(std::clamp(
                                static_cast<float>(src) +
                                (static_cast<float>(src) - static_cast<float>(avg)) * amount,
                                0.f, 255.f));
                        };
                        p[0] = sharpen(p[0], sumR / taps);
                        p[1] = sharpen(p[1], sumG / taps);
                        p[2] = sharpen(p[2], sumB / taps);
                    }
                }
            }

            if (noise > 0) {
                const float amplitude = noise / 100.f * 20.f;
                for (int y = 0; y < h; ++y) {
                    for (int x = 0; x < w; ++x) {
                        std::uint32_t n = static_cast<std::uint32_t>(x) * 374761393u +
                                          static_cast<std::uint32_t>(y) * 668265263u +
                                          0x9E3779B9u;
                        n = (n ^ (n >> 13)) * 1274126177u;
                        const float delta =
                            ((n & 0xFFFFu) / 65535.f - 0.5f) * 2.f * amplitude;
                        std::uint8_t* p =
                            &out.rgba[(static_cast<std::size_t>(y) * w + x) * 4u];
                        for (int c = 0; c < 3; ++c)
                            p[c] = static_cast<std::uint8_t>(std::clamp(
                                static_cast<float>(p[c]) + delta, 0.f, 255.f));
                    }
                }
            }
            return out;
        });
        m_treatInFlight = true;
        return true;
    } catch (...) {
        m_treatInFlight = false;
        return false;
    }
}

bool WaraWaraBackground::loadImage(nxui::GpuDevice& gpu, nxui::Renderer& ren, const std::string& path) {
    if (path.empty()) {
        clearImage();
        return false;
    }

    // Remember the path even while a wallpaper owns the background slot: the
    // image can then be re-read when the wallpaper is turned off without
    // holding a texture nobody samples (1280x720 RGBA is ~3.7 MB).
    m_imagePath = path;
    ++m_treatGeneration;
    if (hasAnimatedWallpaper()) {
        m_backgroundImage = nxui::Texture{};
        m_wallpaperLuma = -1.f;
        return true;
    }

    m_gpu = &gpu;
    m_ren = &ren;
    if (treatmentActive()) {
        if (!loadSourcePixels(path))
            return false;
        m_sourceIdleSec = 0.f;
        m_treatDirty = true;
        bakeTreatment();
        return true;
    }
    // Untreated wallpapers take the existing path and keep no source pixels.
    nxui::Texture texture;
    // Theme packages are untrusted input and may contain multi-megapixel
    // backgrounds. The display is 1280x720, so larger images only increase
    // decode time, heap pressure and GPU memory use.
    if (!texture.loadFromFile(gpu, ren, path, 1280))
        return false;

    m_backgroundImage = std::move(texture);
    m_sourceRgba.clear();
    m_sourceRgba.shrink_to_fit();
    m_sourceW = m_sourceH = 0;
    m_sourceIdleSec = 0.f;
    m_treatDirty = false;
    // Sample the wallpaper's brightness once per change so chrome text can use
    // white on a dark picture. Decoded separately because the texture upload
    // does not expose pixels.
    {
        int lw = 0, lh = 0, lc = 0;
        stbi_uc* raw = stbi_load(path.c_str(), &lw, &lh, &lc, 4);
        if (raw) {
            m_wallpaperLuma = sampleRgbaLuminance(raw, lw, lh);
            stbi_image_free(raw);
        } else {
            m_wallpaperLuma = -1.f;
        }
    }
    return true;
}

void WaraWaraBackground::clearImage() {
    ++m_treatGeneration;
    m_backgroundImage = nxui::Texture{};
    m_imagePath.clear();
    m_sourceRgba.clear();
    m_sourceRgba.shrink_to_fit();
    m_sourceW = m_sourceH = 0;
    m_sourceIdleSec = 0.f;
    m_treatDirty = false;
    m_wallpaperLuma = -1.f;
}

bool WaraWaraBackground::restoreImage(nxui::GpuDevice& gpu, nxui::Renderer& ren) {
    if (m_backgroundImage.valid())
        return true;
    if (m_imagePath.empty() || hasAnimatedWallpaper())
        return false;
    return loadImage(gpu, ren, m_imagePath);
}

WaraWaraBackground::~WaraWaraBackground() = default;

std::size_t WaraWaraBackground::gpuBytes() const {
    std::size_t bytes = m_backgroundImage.valid() ? m_backgroundImage.allocationSize() : 0;
    bytes += m_spriteAtlas.gpuBytes();
    if (m_animWallpaper)
        bytes += m_animWallpaper->gpuBytes();
    return bytes;
}

bool WaraWaraBackground::hasAnimatedWallpaper() const {
    return m_animWallpaper && m_animWallpaper->valid();
}

bool WaraWaraBackground::loadAnimatedWallpaper(nxui::GpuDevice& gpu,
                                               nxui::Renderer& ren,
                                               const std::string& path, int fps) {
    // Keep the current wallpaper alive until the replacement decodes. A failed
    // reload should leave the last used wallpaper on screen, not the theme.
    if (path.empty())
        return false;
    auto wallpaper = std::make_unique<AnimatedWallpaper>();
    if (!wallpaper->load(gpu, ren, path, fps))
        return false;
    m_animWallpaper = std::move(wallpaper);
    // The wallpaper owns the background slot now: release the still image's
    // texture but keep its path so clearing the wallpaper can restore it.
    m_backgroundImage = nxui::Texture{};
    m_wallpaperLuma = -1.f;
    return true;
}

void WaraWaraBackground::clearAnimatedWallpaper() {
    m_animWallpaper.reset();
}

const nxui::Texture* WaraWaraBackground::activeWallpaperTexture() const {
    if (m_animWallpaper) {
        const nxui::Texture* frame = m_animWallpaper->texture();
        if (frame && frame->valid())
            return frame;
    }
    return m_backgroundImage.valid() ? &m_backgroundImage : nullptr;
}

void WaraWaraBackground::drawWallpaper(nxui::Renderer& ren, float opacityScale) const {
    perf::ScopedPass profile("bg-wallpaper");
    const nxui::Texture* wallpaper = activeWallpaperTexture();
    if (!wallpaper)
        return;
    // A moving wallpaper owns the background slot, so it draws at full strength
    // even when the theme ships no still image. ThemePreset defaults
    // imageOpacity to 0, and gating on it made every wallpaper invisible unless
    // the theme happened to set a background image.
    const bool animated = hasAnimatedWallpaper();
    float alpha = m_opacity * std::clamp(opacityScale, 0.f, 1.f);
    if (!animated)
        alpha *= m_config.imageOpacity;
    if (alpha <= 0.002f)
        return;

    const nxui::Rect dest = backgroundImageRect();
    auto* texture = const_cast<nxui::Texture*>(wallpaper);
    ren.drawTexture(texture, dest, nxui::Color::white().withAlpha(alpha));

    // Multi-tap soften: a handful of offset copies read as a real blur on a
    // still and stay far cheaper than a full-screen shader pass every frame.
    // During motion those extra full-screen taps are pure bandwidth; draw the
    // sharp base layer while scrolling and restore the blur on the next still
    // frame. The wallpaper still fades/animates exactly as before.
    const int blur = std::clamp(m_treatmentBlur, 0, 16);
    if (blur > 0 && !scrollLodActive()) {
        const float spread = static_cast<float>(blur) * 0.9f;
        const float tapAlpha = alpha * 0.22f;
        const float offsets[4][2] = {
            {-spread, 0.f}, {spread, 0.f}, {0.f, -spread}, {0.f, spread}
        };
        for (const auto& offset : offsets) {
            ren.drawTexture(texture,
                {dest.x + offset[0], dest.y + offset[1],
                 dest.width, dest.height},
                nxui::Color::white().withAlpha(tapAlpha));
        }
    }

    const int saturation = std::clamp(m_treatmentSaturation, 0, 150);
    if (saturation < 100) {
        const float amount = (100 - saturation) / 100.f * 0.30f * alpha;
        ren.drawRect(dest, nxui::Color(0.52f, 0.54f, 0.58f, amount));
    } else if (saturation > 100) {
        // Above neutral there is no colour matrix in the flat renderer, so a
        // light accent wash provides the visible boost without a new shader.
        const float amount = (saturation - 100) / 50.f * 0.12f * alpha;
        ren.drawRect(dest, nxui::Color(m_treatmentTintColor.r,
                                       m_treatmentTintColor.g,
                                       m_treatmentTintColor.b, amount));
    }

    const int tintPct = std::clamp(m_treatmentTint, 0, 100);
    if (tintPct > 0) {
        ren.drawRect(dest, m_treatmentTintColor.withAlpha(
            m_treatmentTintColor.a * tintPct / 100.f * 0.35f * alpha));
    }
}

void WaraWaraBackground::setTreatment(int blurPx, int saturationPct, int tintPct,
                                      int sharpnessPct, int vibrancePct,
                                      int noisePct, const nxui::Color& tint) {
    m_treatmentBlur = std::clamp(blurPx, 0, 16);
    m_treatmentSaturation = std::clamp(saturationPct, 0, 150);
    m_treatmentTint = std::clamp(tintPct, 0, 100);
    m_treatmentTintColor = tint;

    const int sharpness = std::clamp(sharpnessPct, 0, 100);
    const int vibrance = std::clamp(vibrancePct, 0, 100);
    const int noise = std::clamp(noisePct, 0, 100);
    if (sharpness == m_treatmentSharpness &&
        vibrance == m_treatmentVibrance &&
        noise == m_treatmentNoise)
        return;
    m_treatmentSharpness = sharpness;
    m_treatmentVibrance = vibrance;
    m_treatmentNoise = noise;
    ++m_treatGeneration;
    m_treatDirty = true;
    m_sourceIdleSec = 0.f;
    // The first change bakes immediately; later ticks coalesce in onUpdate so
    // dragging a slider cannot re-upload the wallpaper on every frame.
    m_lastTreat = std::chrono::steady_clock::time_point{};
}

WaraWaraBackground::ShapeType WaraWaraBackground::pickShapeType() const {
    switch (m_config.shapeSet) {
        case ShapeSet::Circle:
            return Circle;
        case ShapeSet::Triangle:
            return Triangle;
        case ShapeSet::Square:
            return Square;
        case ShapeSet::Diamond:
            return Diamond;
        case ShapeSet::Hexagon:
            return Hexagon;
        case ShapeSet::Mixed:
        default:
            return static_cast<ShapeType>(std::rand() % ShapeCount);
    }
}

void WaraWaraBackground::regenerate(int count) {
    if (!m_shapesEnabled) {
        m_shapes.clear();
        return;
    }
    float areaX = m_rect.x;
    float areaY = m_rect.y;
    float areaW = (m_rect.width > 1.f) ? m_rect.width : 1280.f;
    float areaH = (m_rect.height > 1.f) ? m_rect.height : 720.f;

    int requestedShapeCount = count > 0 ? count : m_config.shapeCount;
    const int requestedGridCells = std::max(1, m_config.gridColumns * m_config.gridRows);
    if (m_config.layout == Layout::Grid)
        requestedShapeCount = requestedGridCells;

    const int safeShapeCount = maxSafeBaseShapeCount(m_config);
    const int visualShapeCount = maxVisualBaseShapeCount(m_config);
    const int shapeCount = std::min(requestedShapeCount, std::min(safeShapeCount, visualShapeCount));
    if (shapeCount != requestedShapeCount) {
        DebugLog::log("[background] shape request clamped: layout=%s requested=%d effective=%d symmetry=%d estVerts=%llu safeVerts=%d visualCap=%d renderedCopies=%d",
                      m_config.layout == Layout::Grid ? "grid" : "floating",
                      requestedShapeCount,
                      shapeCount,
                      symmetryMultiplier(m_config.symmetry),
                      (unsigned long long)estimateVertexCount(m_config, requestedShapeCount),
                      nxui::GpuDevice::MAX_VERTICES - kBackgroundRenderReserveVertices,
                      visualShapeCount,
                      renderedShapeCopies(m_config, shapeCount));
    }

    m_shapes.resize(shapeCount);
    for (int index = 0; index < shapeCount; ++index) {
        Shape& s = m_shapes[index];
        s.type = pickShapeType();
        if (m_config.layout == Layout::Grid) {
            const int cellIndex = std::min(requestedGridCells - 1,
                                           (shapeCount >= requestedGridCells)
                                               ? index
                                               : (int)(((long long)index * requestedGridCells) / shapeCount));
            int col = cellIndex % m_config.gridColumns;
            int row = cellIndex / m_config.gridColumns;
            // Landscape themes use ~14×8 × 88px spacing (~1144×616). On a
            // 720×1280 portrait canvas that overshoots width and only a
            // vertical slice of the lattice shows — a bright center band.
            // Fit spacing to the active canvas so the field fills evenly.
            float spacingX = m_config.spacingX;
            float spacingY = m_config.spacingY;
            const float rawW = std::max(1.f, (m_config.gridColumns - 1) * spacingX);
            const float rawH = std::max(1.f, (m_config.gridRows - 1) * spacingY);
            const float fit = std::min(1.f, std::min((areaW * 0.92f) / rawW,
                                                     (areaH * 0.92f) / rawH));
            spacingX *= fit;
            spacingY *= fit;
            const float gridW = (m_config.gridColumns - 1) * spacingX;
            const float gridH = (m_config.gridRows - 1) * spacingY;
            const float startX = areaX + (areaW - gridW) * 0.5f;
            const float startY = areaY + (areaH - gridH) * 0.5f;
            s.pos = {startX + col * spacingX, startY + row * spacingY};
        } else {
            s.pos = {areaX + random01() * areaW, areaY + random01() * areaH};
        }
        s.size = randomRange(m_config.sizeMin, m_config.sizeMax);
        s.speed = randomRange(m_config.speedMin, m_config.speedMax);
        s.phase = random01() * 6.28f;
        s.wobble = m_config.layout == Layout::Grid ? 0.f : randomRange(m_config.wobble * 0.4f, m_config.wobble);
        if (m_config.fixedOrientation) {
            s.rotation = degreesToRadians(m_config.orientationDegrees);
            s.rotSpeed = m_config.rotationSpeed;
        } else {
            s.rotation = random01() * 6.28f;
            s.rotSpeed = randomRange(m_config.rotationSpeed * 0.35f, m_config.rotationSpeed);
            if (std::rand() % 2) s.rotSpeed = -s.rotSpeed;
        }
        s.glassAlpha = randomRange(kShapeBodyAlphaMin, kShapeBodyAlphaMax) * m_config.opacity;
        s.color = nxui::Color::white().withAlpha(s.glassAlpha);
    }
}

void WaraWaraBackground::setDrift(bool enabled, int speedPercent) {
    const int speed = std::clamp(speedPercent, 1, 100);
    // Restart the pass from centre when the drift is switched on, so the first
    // frame does not jump halfway through a sweep that was never seen.
    if (enabled && !m_driftEnabled)
        m_driftPhase = 0.f;
    const bool changed = m_driftEnabled != enabled || m_driftSpeed != speed;
    m_driftEnabled = enabled;
    m_driftSpeed = speed;
    if (changed)
        DebugLog::log("[background] drift enabled=%d speed=%d", enabled ? 1 : 0, speed);
}

void WaraWaraBackground::onUpdate(float dt) {
    // Blur and rounded corners are the two LOD changes that would visibly pop
    // on a one-frame edge bump. Latch them after a few frames of real motion
    // and hold them briefly through the settle; a single bump never leaves the
    // still appearance. The gradient and speck clocks stay live while the row
    // moves so the field does not freeze under the carousel; overlay scrolls
    // hold them (see holdField below).
    if (m_scrollActive) {
        m_scrollMotionSec = std::min(1.f, m_scrollMotionSec + std::max(0.f, dt));
        m_scrollLodHoldSec = 0.16f;
        if (m_scrollMotionSec >= 0.06f)
            m_scrollLodLatched = true;
    } else {
        m_scrollMotionSec = 0.f;
        m_scrollLodHoldSec = std::max(0.f, m_scrollLodHoldSec - std::max(0.f, dt));
        if (m_scrollLodHoldSec <= 0.f)
            m_scrollLodLatched = false;
    }

    // The field animates while the HOME carousel or a page slide moves. An
    // overlay scroll (settings, Quick Settings) keeps the old freeze: that
    // work happens behind a panel and only the LOD still applies there.
    const bool holdField = fieldHoldActive();
    if (m_gradientAnimated && !m_motionPaused && !holdField) {
        // One geometry cycle every ~4 minutes: perceptible ambient motion, but
        // calm enough to sit under text. Wrap on a common multiple of every
        // style's phase frequency (all are multiples of 0.05), so the palette,
        // hoops offset and stripe sway all wrap exactly.
        // The per-style speed slider scales this clock; 100% still takes about
        // four minutes for one geometry cycle.
        m_gradientPhase += dt * 0.080f *
            (static_cast<float>(m_gradientStyleSpeed) / 100.f);
        if (m_gradientPhase >= 20.f)
            m_gradientPhase = std::fmod(m_gradientPhase, 20.f);
    }
    // The pattern target refresh is timed independently of the phase clock.
    // Only the low-resolution patterned layer is allowed to lag by up to one
    // refresh interval (15 Hz at rest, 10 Hz during carousel motion; overlay
    // scrolls hold the cached target).
    m_patternPass.update(dt);
    if (m_gradientSpecks && !m_motionPaused && !holdField) {
        m_gradientSpeckPhase += static_cast<double>(dt) *
            static_cast<double>(0.014f + 0.0014f *
                                static_cast<float>(m_gradientSpeckSpeed));
        // Deliberately not wrapped: a shared wrap changes each mote's own
        // progress by a different fraction and makes the whole field jump.
    }
    // Treatment bakes run on a worker. Upload the finished pixels on the main
    // thread, and never start a new bake on a scrolling frame.
    if (m_treatInFlight && m_treatFuture.valid() &&
        m_treatFuture.wait_for(std::chrono::seconds(0)) ==
            std::future_status::ready) {
        TreatResult result;
        try {
            result = m_treatFuture.get();
        } catch (...) {
        }
        m_treatInFlight = false;
        m_sourceIdleSec = 0.f;
        if (result.generation == m_treatGeneration && !result.rgba.empty() &&
            m_gpu && m_ren && !hasAnimatedWallpaper()) {
            nxui::Texture baked;
            if (baked.loadFromPixels(*m_gpu, *m_ren, result.rgba.data(),
                                     result.w, result.h)) {
                m_backgroundImage = std::move(baked);
                m_treatDirty = false;
                if (!treatmentActive()) {
                    m_sourceRgba.clear();
                    m_sourceRgba.shrink_to_fit();
                    m_sourceW = m_sourceH = 0;
                }
            }
        }
    }
    if (m_treatDirty && !m_treatInFlight && m_gpu && m_ren && !m_scrollActive) {
        const auto now = std::chrono::steady_clock::now();
        if (m_lastTreat.time_since_epoch().count() == 0 ||
            now - m_lastTreat >= std::chrono::milliseconds(200)) {
            m_lastTreat = now;
            if (m_sourceRgba.empty() && !m_imagePath.empty() &&
                treatmentActive())
                loadSourcePixels(m_imagePath);
            if (bakeTreatment())
                m_treatDirty = false;
        }
    }
    // Quiet spell after the last bake: free the full-size source pixels. A
    // later slider change reloads them in the dirty block above.
    if (!m_treatDirty && !m_treatInFlight && !m_scrollActive &&
        treatmentActive() && !m_sourceRgba.empty()) {
        constexpr float kSourceIdleReleaseSec = 12.f;
        m_sourceIdleSec += dt;
        if (m_sourceIdleSec >= kSourceIdleReleaseSec) {
            m_sourceRgba.clear();
            m_sourceRgba.shrink_to_fit();
            m_sourceW = m_sourceH = 0;
            m_sourceIdleSec = 0.f;
        }
    }
    // A covering hero masks these layers, so their animation (and an animated
    // wallpaper's frame decode/upload) only burns frame budget behind it.
    if (!m_heroCover && m_animWallpaper && !m_motionPaused)
        m_animWallpaper->update(dt);
    if (!m_heroCover && m_driftEnabled && !m_motionPaused) {
        // Percent to seconds: 1% crawls a pass in 75 s, 100% in about 12 s.
        const float period = 75.f - 0.63f * static_cast<float>(m_driftSpeed);
        m_driftPhase += dt * (6.2831853f / std::max(6.f, period));
        if (m_driftPhase > 6.2831853f)
            m_driftPhase -= 6.2831853f;
    }
    // Wii and Wii U HOME walls have their own light motion. Advance it before
    // the shape-field early return so it also runs when shapes are disabled.
    if (!m_motionPaused && (m_wiiuHomeMode || m_wiiHomeMode)) {
        m_wiiAmbientTime += std::max(0.f, dt);
        if (m_wiiAmbientTime > 1000.f)
            m_wiiAmbientTime = std::fmod(m_wiiAmbientTime, 1000.f);
    }
    if (m_heroCover || m_motionPaused || !m_shapesEnabled)
        return;
    m_time += dt;
    for (auto& s : m_shapes) {
        if (m_config.layout == Layout::Floating) {
            float top = m_rect.y - s.size - 20.f;
            float bottom = m_rect.y + ((m_rect.height > 1.f) ? m_rect.height : 720.f) + s.size + 20.f;
            float left = m_rect.x;
            float width = (m_rect.width > 1.f) ? m_rect.width : 1280.f;
            s.pos.y -= s.speed * dt;
            s.pos.x += std::sin(m_time * 0.7f + s.phase) * s.wobble * dt;
            s.pos.x = wrapValue(s.pos.x, left - s.size, left + width + s.size);
            if (s.pos.y + s.size < top) {
                s.pos.y = bottom;
                s.pos.x = left + random01() * width;
            }
        }
        s.rotation += s.rotSpeed * dt;
    }
}

nxui::Rect WaraWaraBackground::backgroundImageRect() const {
    const nxui::Texture* wallpaper = activeWallpaperTexture();
    if (!wallpaper || wallpaper->width() <= 0 || wallpaper->height() <= 0)
        return m_rect;

    float areaX = m_rect.x;
    float areaY = m_rect.y;
    float areaW = (m_rect.width > 1.f) ? m_rect.width : 1280.f;
    float areaH = (m_rect.height > 1.f) ? m_rect.height : 720.f;
    float texW = static_cast<float>(wallpaper->width());
    float texH = static_cast<float>(wallpaper->height());
    float sx = areaW / texW;
    float sy = areaH / texH;
    // Wallpapers always fill the screen; only theme still images may letterbox.
    // Drift needs slack, so a letterboxed still is filled while it is on —
    // sliding a contained image would just rub it against the black bars.
    const bool cover = m_config.imageCover || hasAnimatedWallpaper() || m_driftEnabled;
    float scale = cover ? std::max(sx, sy) : std::min(sx, sy);
    float drawW = texW * scale;
    float drawH = texH * scale;
    // Drift needs slack on both sides or the pan would expose the clear colour
    // at an edge. Overscan the cover art a little and slide it inside that
    // margin; letterboxed still images (cover == false) stay centred.
    if (m_driftEnabled && cover) {
        constexpr float kDriftOverscan = 0.08f;
        drawW *= 1.f + kDriftOverscan;
        drawH *= 1.f + kDriftOverscan;
        const float slack = (drawW - areaW) * 0.5f;
        const float x = areaX + (areaW - drawW) * 0.5f
                      + std::sin(m_driftPhase) * slack;
        return {x, areaY + (areaH - drawH) * 0.5f, drawW, drawH};
    }
    return {areaX + (areaW - drawW) * 0.5f, areaY + (areaH - drawH) * 0.5f, drawW, drawH};
}

nxui::Color WaraWaraBackground::gradientColorAt(float t, int offset) const {
    const int count = std::clamp(m_gradientColorCount, 1,
                                 switchu::ui::kGradientColorSlots);
    offset = std::clamp(offset, 0, count - 1);
    const int live = count - offset;
    if (live <= 1)
        return m_gradientHarmonizedColors[static_cast<std::size_t>(offset)];

    constexpr float kTau = 6.28318530718f;
    const float wrapped = t - std::floor(t);
    if (live == 2) {
        // The two-colour case is a smooth A-B-A cycle, matching the original
        // wave instead of showing a hard seam where the cycle wraps.
        const float wave = 0.5f - 0.5f * std::cos(wrapped * kTau);
        return blendColor(
            m_gradientHarmonizedColors[static_cast<std::size_t>(offset)],
            m_gradientHarmonizedColors[static_cast<std::size_t>(offset + 1)],
            wave);
    }

    // The live-wide span includes the final last-to-first leg, so the cycle
    // stays continuous across the wrap instead of ending on the last colour.
    const float scaled = wrapped * static_cast<float>(live);
    const int index = static_cast<int>(std::floor(scaled)) % live;
    // Smooth each hand-off between palette slots. Linear interpolation leaves
    // a visible crease in the middle of a blend; an S-curve keeps the same
    // colours but makes the transition read as one continuous light.
    const float raw = scaled - std::floor(scaled);
    const float frac = raw * raw * (3.f - 2.f * raw);
    return blendColor(
        m_gradientHarmonizedColors[static_cast<std::size_t>(offset + index)],
        m_gradientHarmonizedColors[static_cast<std::size_t>(
            offset + (index + 1) % live)],
        frac);
}

void WaraWaraBackground::drawBackgroundGradient(nxui::Renderer& ren, float alpha) const {
    perf::ScopedPass profile("bg-gradient");
    alpha = std::clamp(alpha, 0.f, 1.f);
    if (alpha <= 0.001f) {
        // A hidden background can let the pattern clock advance without a new
        // target; do not reuse that target when it becomes visible again.
        m_patternPass.invalidate();
        return;
    }

    // Auto resolves to Gradient color 1 for the animated field, so the main
    // colour is the background layer rather than a palette tint. Static mode
    // has no animated Gradient color 1 and keeps its theme gradient unless a
    // main colour is picked explicitly.
    const bool autoMain = !m_gradientBaseEnabled && m_gradientAnimated;
    const nxui::Color mainColor = m_gradientBaseEnabled
        ? m_gradientBaseColor : m_gradientColors[0];
    const float mainWash = (m_gradientBaseEnabled || autoMain)
        ? gradientBaseWash(m_gradientBaseMix) : 0.f;
    const bool mainBackdrop = mainWash > 0.001f;
    // The main colour is the background, not part of the animated field: the
    // palette wash is drawn first, the flat main colour covers it by strength,
    // and only then does the moving pattern draw on top. Strength therefore
    // reveals the main colour instead of tinting it with the moving palette.
    const float accentAlpha = alpha;
    const float mainAlpha = alpha * mainWash;
    // Cap only bright picks (white, cream) so the HOME text stays readable;
    // darker picks keep their exact chosen tone. Scaling RGB preserves hue.
    const float mainLuma = mainColor.r * 0.2126f + mainColor.g * 0.7152f
        + mainColor.b * 0.0722f;
    constexpr float kMainLumaCap = 0.40f;
    nxui::Color mainFill = mainColor;
    if (mainLuma > kMainLumaCap)
        mainFill = blendColor(mainFill, nxui::Color(0.f, 0.f, 0.f, 1.f),
                              1.f - kMainLumaCap / mainLuma);
    auto drawMainBackdrop = [&] {
        if (!mainBackdrop)
            return;
        // One flat tone so the background reads as one surface; the shared
        // vignette supplies the frame instead of a second hue.
        const nxui::Color fill = mainFill.withAlpha(mainAlpha);
        ren.drawGradientRect(m_rect, fill, fill);
    };

    // Stage the surface like a console backdrop: a deep palette-keyed wash sits
    // behind the patterns, dark enough for text and glass but still carrying
    // the theme's hue instead of collapsing to near-black. A wallpaper keeps
    // the mid-depth wash so the artwork is not buried, and an explicit main
    // colour covers the field at its strength while the pattern stays on top.
    // Static shares this staging, so turning the animation off does not jump to
    // a brighter surface than the one the animated modes sit on.
    const bool keepBackdropVisible = mainBackdrop || wallpaperVisible();
    const float fieldDepth = keepBackdropVisible ? 0.30f : 0.56f;
    // A fully covered field is invisible; skip the full-screen wash instead of
    // drawing it under an opaque main colour.
    const bool fieldVisible = mainAlpha < 0.999f;

    if (!m_gradientAnimated) {
        // Static continues to use the theme pair, but shares the animated
        // modes' deeper grade and light direction so switching animation off
        // does not flip the surface brightness or drop back to an unframed
        // panel.
        if (fieldVisible)
            drawDepthField(ren, m_secondary, m_accent, fieldDepth, accentAlpha);
        drawMainBackdrop();
        drawGradientVignette(ren, alpha);
        return;
    }

    const int colorCount = std::clamp(m_gradientColorCount, 1,
                                      switchu::ui::kGradientColorSlots);
    // A single colour is a deliberate solid background, not an animated field.
    const float w = (m_rect.width > 1.f) ? m_rect.width : 1280.f;
    const float h = (m_rect.height > 1.f) ? m_rect.height : 720.f;
    if (colorCount <= 1) {
        // The shared main colour layer and vignette frame the single accent;
        // at full strength it is a clean flat background.
        if (fieldVisible)
            drawDepthField(ren, m_gradientHarmonizedColors[0],
                           m_gradientHarmonizedColors[0], fieldDepth,
                           accentAlpha);
        drawMainBackdrop();
        drawGradientVignette(ren, alpha);
        return;
    }

    // A coherent field keyed from the palette mean. A five-stop ramp across
    // the full width made the backdrop a rainbow strip that fought the
    // animated palette; two accents at the top and bottom of a vertical grade
    // give it depth while the patterns still carry most of the colour. The
    // first accent also pulls the mean away from a muddy grey when the picks
    // are spread around the wheel.
    nxui::Color fieldTopTone(0.f, 0.f, 0.f, 1.f);
    nxui::Color fieldBottomTone(0.f, 0.f, 0.f, 1.f);
    if (fieldVisible) {
        nxui::Color paletteMean(0.f, 0.f, 0.f, 1.f);
        for (int slot = 0; slot < colorCount; ++slot) {
            const nxui::Color& c =
                m_gradientHarmonizedColors[static_cast<std::size_t>(slot)];
            paletteMean.r += c.r;
            paletteMean.g += c.g;
            paletteMean.b += c.b;
        }
        const float meanDivisor = 1.f / static_cast<float>(colorCount);
        paletteMean.r *= meanDivisor;
        paletteMean.g *= meanDivisor;
        paletteMean.b *= meanDivisor;
        // A restrained two-accent vertical field: the first pick lifts the
        // top, the last pick warms the floor, and the palette mean keeps both
        // in the same family.
        fieldTopTone = blendColor(
            paletteMean, m_gradientHarmonizedColors[0], 0.34f);
        fieldBottomTone = blendColor(
            paletteMean,
            m_gradientHarmonizedColors[static_cast<std::size_t>(colorCount - 1)],
            0.20f);
    }

    const float phase = m_gradientPhase;
    constexpr float kTau = 6.28318530718f;

    // Every mode shares this deep graded field, soft edge framing and a narrow
    // palette range. That shared base is what makes them feel like one console
    // theme rather than nine unrelated effects.
    if (fieldVisible)
        drawDepthField(ren, fieldTopTone, fieldBottomTone, fieldDepth,
                       accentAlpha);
    drawMainBackdrop();

    // Pattern strength is independent of the field: 0% leaves the graded
    // surface alone, 100% is the tuned light, 150% is brighter. Scale changes
    // the feature size of whichever style is selected.
    // With a wallpaper behind it the whole gradient is painted at 55%, which
    // would leave every pattern at half strength. Boost the pattern (not the
    // field) so the selected mode keeps its presence over artwork. Mesh is
    // already a full-screen field and opts out below so the wallpaper remains
    // visible at its default strength.
    const float patternBoost = wallpaperVisible() ? 1.65f : 1.f;
    // Mesh is already a full-screen field, so it does not take the wallpaper
    // compensation boost; at 100% that leaves the wallpaper visible through
    // the field, and Pattern strength can still take it to fully opaque.
    const float styleBoost = m_gradientStyle == switchu::ui::GradientStyle::Mesh
        ? 1.f : patternBoost;
    const float styleAlpha = accentAlpha *
        (static_cast<float>(m_gradientStyleIntensity) / 100.f) * styleBoost;
    const float styleScale = static_cast<float>(m_gradientStyleScale) / 100.f;
    // Auto owns Gradient color 1 as the main background, so the moving pattern
    // samples only the remaining colours; the main colour stays put.
    const int patternOffset =
        (autoMain && mainBackdrop && colorCount > 1) ? 1 : 0;
    const int patternCount = colorCount - patternOffset;
    auto modeColor = [&](float t, float depth) {
        return consoleGrade(gradientColorAt(t, patternOffset), depth);
    };

#ifndef NXUI_BACKEND_DEKO3D
    // The field focal light belongs to the backdrop, not to the pattern layer:
    // it survives a strength of 0%, and the broad outer fan keeps the falloff
    // soft at large screen sizes. This is the main depth cue behind every mode.
    // On Switch this moved into the low-resolution gradient shader; keeping the
    // full-resolution fan here would dominate the frame it was meant to save.
    {
        const nxui::Vec2 focus = {m_rect.x + w * 0.52f,
                                  m_rect.y + h * 0.44f};
        const float focusRadius = std::max(w, h) * 0.62f;
        // Keep the backdrop light on the main colour when one is set, so the
        // whole base layer stays static while the accents move over it. The
        // blend follows the same strength as the main-colour layer.
        nxui::Color key = modeColor(0.16f + phase * 0.05f, 0.04f);
        if (mainBackdrop) {
            const nxui::Color mainLight = consoleGrade(blendColor(
                mainFill, nxui::Color(1.f, 1.f, 1.f, 1.f), 0.10f),
                0.04f);
            key = blendColor(key, mainLight, mainWash);
        }
        const nxui::Color keyEdge = key.withAlpha(0.f);
        constexpr int kFocusSegments = 32;
        // The unit circle never changes. Building it once removes 64 sin/cos
        // calls from every frame that draws the background key light.
        static const std::array<nxui::Vec2, kFocusSegments + 1> kKeyCircle = [] {
            std::array<nxui::Vec2, kFocusSegments + 1> points{};
            for (int seg = 0; seg <= kFocusSegments; ++seg) {
                const float angle = kTau * static_cast<float>(seg) / kFocusSegments;
                points[static_cast<std::size_t>(seg)] = {
                    std::cos(angle), std::sin(angle)};
            }
            return points;
        }();
        auto keyFan = [&](float radius, float peak) {
            const nxui::Color core = key.withAlpha(peak);
            for (int seg = 0; seg < kFocusSegments; ++seg) {
                const nxui::Vec2 u0 = kKeyCircle[static_cast<std::size_t>(seg)];
                const nxui::Vec2 u1 = kKeyCircle[static_cast<std::size_t>(seg + 1)];
                ren.drawGradientTriangle(
                    focus,
                    {focus.x + u0.x * radius, focus.y + u0.y * radius},
                    {focus.x + u1.x * radius, focus.y + u1.y * radius},
                    core, keyEdge, keyEdge);
            }
        };
        keyFan(focusRadius * 1.45f, accentAlpha * 0.035f);
        keyFan(focusRadius, accentAlpha * 0.125f);
    }
#endif

#ifndef NXUI_BACKEND_DEKO3D
    // The SDL fallback still spends geometry on the pattern; keep the zero-
    // strength shortcut there. Switch renders a tiny key-only pattern pass.
    if (styleAlpha <= 0.001f) {
        drawGradientVignette(ren, alpha);
        return;
    }
#endif

#ifdef NXUI_BACKEND_DEKO3D
    // The selected mode runs as one fragment pass into a 288x162 viewport,
    // then composites that content rectangle full-screen. The field remains
    // full resolution; the key light moved into this low-res pass.
    {
        BackgroundPatternPass::Params params;
        params.style = static_cast<int>(m_gradientStyle);
        params.colorCount = patternCount;
        params.alpha = styleAlpha;
        params.keyAlpha = accentAlpha;
        params.backdrop = mainBackdrop
            ? mainFill.withAlpha(mainWash)
            : nxui::Color(0.f, 0.f, 0.f, 0.f);
        params.scale = styleScale;
        params.detail = static_cast<float>(m_gradientStyleDetail) / 100.f;
        params.closeness = static_cast<float>(m_gradientStyleCloseness) / 100.f;
        params.variation = static_cast<float>(m_gradientStyleVariation) / 100.f;
        params.phase = phase;
        params.rect = m_rect;
        params.width = w;
        params.height = h;
        params.scrolling = m_carouselActive;
        params.hold = fieldHoldActive();
        params.palette = m_gradientHarmonizedColors.data() + patternOffset;
        m_patternPass.draw(ren, params);
    }
#else
    // The SDL2 host preview has no shader support, so it keeps the CPU
    // geometry. The Switch build excludes this whole block. PS3 uses detail
    // and variation for its stream count and fold irregularity; Mesh uses them
    // for pool structure and drift, and closeness re-spaces the preview too.
    const float closeness = std::clamp(
        static_cast<float>(m_gradientStyleCloseness) / 100.f, 0.25f, 2.f);
    const float styleDetail = std::clamp(
        static_cast<float>(m_gradientStyleDetail) / 100.f, 0.25f, 1.75f);
    const float styleVariation = std::clamp(
        static_cast<float>(m_gradientStyleVariation) / 100.f, 0.f, 2.f);
    // Sweep is drawn below with the shared ribbon builder: it is the
    // XMB-style silk wave, so it needs the feathered ribbon mesh rather than
    // the old full-screen aurora grid.

    // Ribbons share this feathered mesh builder. The renderer has no MSAA, so
    // a hard-edged triangle strip stair-steps on long diagonals; fading a thin
    // strip on each side gives a smooth silhouette while the inner body keeps
    // the ribbon's full colour.
    auto drawRibbon = [&](const nxui::Vec2* points, const nxui::Vec2* normals,
                          const float* halfWidths, const float* fades,
                          const nxui::Color* colors, int count,
                          float widthScale, float layerAlpha) {
        for (int seg = 0; seg + 1 < count; ++seg) {
            const std::size_t i = static_cast<std::size_t>(seg);
            const float w0 = halfWidths[i] * widthScale;
            const float w1 = halfWidths[i + 1] * widthScale;
            constexpr float kBody = 0.82f;
            const nxui::Vec2 lo0 = points[i] + normals[i] * w0;
            const nxui::Vec2 li0 = points[i] + normals[i] * (w0 * kBody);
            const nxui::Vec2 ri0 = points[i] - normals[i] * (w0 * kBody);
            const nxui::Vec2 ro0 = points[i] - normals[i] * w0;
            const nxui::Vec2 lo1 = points[i + 1] + normals[i + 1] * w1;
            const nxui::Vec2 li1 = points[i + 1] + normals[i + 1] * (w1 * kBody);
            const nxui::Vec2 ri1 = points[i + 1] - normals[i + 1] * (w1 * kBody);
            const nxui::Vec2 ro1 = points[i + 1] - normals[i + 1] * w1;
            const float a0 = styleAlpha * layerAlpha * fades[i];
            const float a1 = styleAlpha * layerAlpha * fades[i + 1];
            const nxui::Color c0 = colors[i];
            const nxui::Color c1 = colors[i + 1];
            const nxui::Color lo0c = c0.withAlpha(0.f);
            const nxui::Color lo1c = c1.withAlpha(0.f);
            const nxui::Color ro0c = c0.withAlpha(0.f);
            const nxui::Color ro1c = c1.withAlpha(0.f);
            const nxui::Color li0c = c0.withAlpha(a0);
            const nxui::Color li1c = c1.withAlpha(a1);
            const nxui::Color ri0c = c0.withAlpha(a0);
            const nxui::Color ri1c = c1.withAlpha(a1);
            // Body first, then the two transparent-to-solid side strips.
            ren.drawGradientTriangle(li0, ri0, ri1, li0c, ri0c, ri1c);
            ren.drawGradientTriangle(li0, ri1, li1, li0c, ri1c, li1c);
            ren.drawGradientTriangle(lo0, li0, li1, lo0c, li0c, li1c);
            ren.drawGradientTriangle(lo0, li1, lo1, lo0c, li1c, lo1c);
            ren.drawGradientTriangle(ri0, ro0, ro1, ri0c, ro0c, ro1c);
            ren.drawGradientTriangle(ri0, ro1, ri1, ri0c, ro1c, ri1c);
        }
    };

    switch (m_gradientStyle) {
    case switchu::ui::GradientStyle::Sweep: {
        // The XMB-style wave: broad translucent ribbons crossing a dark field.
        // Each band carries a slow slice of the palette, a soft halo and a
        // polished crest, so the surface reads as lit silk instead of a flat
        // gradient. Bands run at different phase offsets, which produces the
        // characteristic crossing streams without any per-pixel work.
        constexpr int kRibbons = 5;
        constexpr int kSegments = 32;
        auto fract = [](float value) { return value - std::floor(value); };
        // 0.20 keeps the wave exact at the 20-unit phase wrap (4 full cycles),
        // so the silk never jumps when the ambient clock rolls over.
        const float flow = phase * kTau * 0.20f;
        const float amplitude = h * 0.038f * (0.72f + 0.42f * styleScale);
        // The shared patternBoost already compensates the 55% wallpaper tint,
        // so the silk uses the same level as the other eight modes.
        for (int ribbon = 0; ribbon < kRibbons; ++ribbon) {
            std::array<nxui::Vec2, kSegments + 1> points {};
            std::array<nxui::Vec2, kSegments + 1> normals {};
            std::array<float, kSegments + 1> halfWidths {};
            std::array<float, kSegments + 1> fades {};
            std::array<nxui::Color, kSegments + 1> colors {};
            std::array<nxui::Color, kSegments + 1> crest {};
            const float laneBase = (static_cast<float>(ribbon) + 0.5f) /
                                   static_cast<float>(kRibbons);
            const float lane = closenessWarpRange(laneBase, closeness,
                                                  0.04f, 0.96f);
            // Alternate streams drift in opposite directions and carry a
            // shallow shared diagonal, so they weave across each other the way
            // the XMB wave folds instead of marching in parallel.
            const float direction = (ribbon % 2 == 0) ? 1.f : -1.f;
            const float baseY = m_rect.y + h * (0.08f + 0.84f * lane);
            // Fine streams rather than wide sheets: at rest there is real
            // black between them, which is what makes the field read as XMB
            // lighting instead of a wavy wash.
            const float thickness = h *
                (0.020f + 0.010f * fract(0.23f + ribbon * 0.37f)) *
                styleScale;
            for (int seg = 0; seg <= kSegments; ++seg) {
                const float u = static_cast<float>(seg) / kSegments;
                // Slightly different wavelengths per band keep them weaving
                // through each other instead of reading as parallel stripes.
                const float wave =
                    std::sin(u * kTau * (0.85f + 0.12f * ribbon) +
                             flow * direction + ribbon * 1.9f) +
                    0.35f * std::sin(u * kTau * (1.95f + 0.16f * ribbon) -
                                     flow * 0.5f * direction + ribbon * 0.7f) +
                    (u - 0.5f) * 1.2f * direction;
                points[static_cast<std::size_t>(seg)] = {
                    m_rect.x + w * u,
                    baseY + wave * amplitude};
                // Every flow multiple is on the 0.05 phase grid (0.20 primary,
                // 0.50 secondary and width) so phase 20 lands exactly on phase
                // 0 and the ambient wrap has no visible snap.
                halfWidths[static_cast<std::size_t>(seg)] = thickness *
                    (0.80f + 0.20f * std::sin(u * kTau * 1.6f + ribbon * 1.1f +
                                              flow * 0.5f));
                fades[static_cast<std::size_t>(seg)] =
                    smoothStep01(0.f, 0.05f, u) *
                    (1.f - smoothStep01(0.95f, 1.f, u));
                const nxui::Color color = modeColor(
                    0.04f + u * 0.38f + ribbon * 0.07f + phase * 0.05f, 0.05f);
                colors[static_cast<std::size_t>(seg)] = color;
                crest[static_cast<std::size_t>(seg)] =
                    nxui::Color::lerp(color, nxui::Color::white(), 0.35f);
            }
            for (int seg = 0; seg <= kSegments; ++seg) {
                const int prev = std::max(0, seg - 1);
                const int next = std::min(kSegments, seg + 1);
                const nxui::Vec2 tangent =
                    points[static_cast<std::size_t>(next)] -
                    points[static_cast<std::size_t>(prev)];
                const float length = std::sqrt(tangent.x * tangent.x +
                                               tangent.y * tangent.y);
                normals[static_cast<std::size_t>(seg)] = length > 0.0001f
                    ? nxui::Vec2{-tangent.y / length, tangent.x / length}
                    : nxui::Vec2{0.f, -1.f};
            }
            // Light gathers toward the middle of the frame and falls off at the
            // top and bottom, so the field has a clear focal band instead of
            // evenly lit stripes.
            const float centre = 1.f - std::fabs(lane - 0.5f) * 2.f;
            const float depth = 0.72f + 0.28f * centre;
            drawRibbon(points.data(), normals.data(), halfWidths.data(),
                       fades.data(), colors.data(), kSegments + 1, 2.4f,
                       0.06f * depth);
            drawRibbon(points.data(), normals.data(), halfWidths.data(),
                       fades.data(), colors.data(), kSegments + 1, 1.f,
                       0.30f * depth);
            drawRibbon(points.data(), normals.data(), halfWidths.data(),
                       fades.data(), crest.data(), kSegments + 1, 0.12f,
                       0.26f * depth);
        }
        break;
    }
    case switchu::ui::GradientStyle::Hoops: {
        const float cx = m_rect.x + w * 0.5f +
            std::sin(phase * kTau * 0.05f) * w * 0.035f;
        const float cy = m_rect.y + h * 0.5f +
            std::cos(phase * kTau * 0.05f) * h * 0.040f;
        const float maxRadius = std::sqrt(w * w + h * h) *
            (0.58f + 0.012f * std::sin(phase * kTau * 0.05f));
        // A continuous radial light field instead of a target: the alpha is a
        // smooth ring oscillation inside a soft envelope, sampled across 24
        // bands so no boundary reads as a hard circle. The ellipse keeps the
        // composition cinematic on a 16:9 panel.
        // 40 bands stay inside the background vertex reserve. Closeness is
        // square-rooted here so the maximum scale/close combination still
        // leaves enough samples per ring instead of aliasing into uneven hoops.
        constexpr int kBands = 40;
        constexpr int kSegments = 40;
        const float ringFreq = std::sqrt(closeness);
        constexpr float kSquash = 0.74f;
        auto ringColor = [&](float t) {
            return modeColor(0.04f + t * 0.50f + phase * 0.05f, 0.10f);
        };
        auto centreAt = [&](float t) {
            // Offset each shell a little more as it grows, so the field reads
            // as a slow wake rather than a printed target.
            const float swirl = t * t * 0.05f;
            return nxui::Vec2{
                cx + std::sin(t * 4.2f + phase * kTau * 0.05f) * w * swirl,
                cy + std::cos(t * 3.4f + phase * kTau * 0.05f) * h * swirl};
        };
        auto squashAt = [&](float t) {
            return kSquash + 0.05f * std::sin(
                t * 3.1f + phase * kTau * 0.05f);
        };
        auto ringAlpha = [&](float t) {
            // Soft ripples around a lit centre: a broad envelope and a gentle
            // ring contrast read as light in water, not as a printed target.
            const float envelope = smoothStep01(0.02f, 0.20f, t) *
                (1.f - smoothStep01(0.48f, 0.95f, t));
            const float rings = 0.5f + 0.5f * std::sin(
                t * kTau * (3.8f + 1.8f * styleScale) * ringFreq -
                phase * kTau * 0.05f);
            return styleAlpha * 0.24f * envelope * (0.45f + 0.55f * rings);
        };
        for (int band = 0; band < kBands; ++band) {
            const float t0 = static_cast<float>(band) / kBands;
            const float t1 = static_cast<float>(band + 1) / kBands;
            const float r0 = maxRadius * t0;
            const float r1 = maxRadius * t1;
            const nxui::Color c0 = ringColor(t0).withAlpha(ringAlpha(t0));
            const nxui::Color c1 = ringColor(t1).withAlpha(ringAlpha(t1));
            const nxui::Vec2 centre0 = centreAt(t0);
            const nxui::Vec2 centre1 = centreAt(t1);
            const float squash0 = squashAt(t0);
            const float squash1 = squashAt(t1);
            for (int seg = 0; seg < kSegments; ++seg) {
                const float a0 = kTau * static_cast<float>(seg) / kSegments;
                const float a1 = kTau * static_cast<float>(seg + 1) / kSegments;
                const nxui::Vec2 p0 = {centre0.x + std::cos(a0) * r0,
                                       centre0.y + std::sin(a0) * r0 * squash0};
                const nxui::Vec2 p1 = {centre0.x + std::cos(a1) * r0,
                                       centre0.y + std::sin(a1) * r0 * squash0};
                const nxui::Vec2 p2 = {centre1.x + std::cos(a1) * r1,
                                       centre1.y + std::sin(a1) * r1 * squash1};
                const nxui::Vec2 p3 = {centre1.x + std::cos(a0) * r1,
                                       centre1.y + std::sin(a0) * r1 * squash1};
                ren.drawGradientTriangle(p0, p1, p2, c0, c0, c1);
                ren.drawGradientTriangle(p0, p2, p3, c0, c1, c1);
            }
        }
        // A soft core keeps the middle from going hollow after the envelope
        // fades the innermost rings down to zero.
        const nxui::Color core = ringColor(0.06f);
        const nxui::Color coreEdge = core.withAlpha(0.f);
        const nxui::Color coreCentre = core.withAlpha(styleAlpha * 0.12f);
        const float coreRadius = std::min(w, h) * 0.20f;
        constexpr int kCoreSegments = 24;
        for (int seg = 0; seg < kCoreSegments; ++seg) {
            const float a0 = kTau * static_cast<float>(seg) / kCoreSegments;
            const float a1 = kTau * static_cast<float>(seg + 1) / kCoreSegments;
            ren.drawGradientTriangle(
                {cx, cy},
                {cx + std::cos(a0) * coreRadius,
                 cy + std::sin(a0) * coreRadius * kSquash},
                {cx + std::cos(a1) * coreRadius,
                 cy + std::sin(a1) * coreRadius * kSquash},
                coreCentre, coreEdge, coreEdge);
        }
        break;
    }
    case switchu::ui::GradientStyle::Dots: {
        // Light pools with depth, not a jittered grid. Each pool has a gradient
        // heart instead of a flat disc, and three size tiers give the field a
        // foreground/background separation that flat circles cannot.
        constexpr int kDots = 22;
        const float shortSide = std::min(w, h);
        auto fract = [](float value) { return value - std::floor(value); };
        auto drawPool = [&](float px, float py, float radius,
                            const nxui::Color& tint, float peak, bool large) {
            const int segs = large ? 14 : 10;
            const float halo = radius * (large ? 3.4f : 2.8f);
            auto ring = [&](float r0, float r1, float a0, float a1) {
                const nxui::Color c0 = tint.withAlpha(std::clamp(a0, 0.f, 1.f));
                const nxui::Color c1 = tint.withAlpha(std::clamp(a1, 0.f, 1.f));
                for (int seg = 0; seg < segs; ++seg) {
                    const float t0 = kTau * static_cast<float>(seg) / segs;
                    const float t1 = kTau * static_cast<float>(seg + 1) / segs;
                    const nxui::Vec2 i0 = {px + std::cos(t0) * r0,
                                           py + std::sin(t0) * r0};
                    const nxui::Vec2 i1 = {px + std::cos(t1) * r0,
                                           py + std::sin(t1) * r0};
                    const nxui::Vec2 o0 = {px + std::cos(t0) * r1,
                                           py + std::sin(t0) * r1};
                    const nxui::Vec2 o1 = {px + std::cos(t1) * r1,
                                           py + std::sin(t1) * r1};
                    ren.drawGradientTriangle(i0, i1, o1, c0, c0, c1);
                    ren.drawGradientTriangle(i0, o1, o0, c0, c1, c1);
                }
            };
            const float heartR = radius * 0.30f;
            if (heartR > 0.2f) {
                const nxui::Color heart = tint.withAlpha(peak);
                for (int seg = 0; seg < segs; ++seg) {
                    const float t0 = kTau * static_cast<float>(seg) / segs;
                    const float t1 = kTau * static_cast<float>(seg + 1) / segs;
                    ren.drawGradientTriangle(
                        {px, py},
                        {px + std::cos(t0) * heartR, py + std::sin(t0) * heartR},
                        {px + std::cos(t1) * heartR, py + std::sin(t1) * heartR},
                        heart, heart, heart);
                }
            }
            ring(heartR, radius * 0.62f, peak, peak * 0.38f);
            ring(radius * 0.62f, halo, peak * 0.38f, 0.f);
            if (!large) {
                const nxui::Color glint =
                    nxui::Color::lerp(tint, nxui::Color::white(), 0.55f);
                ren.drawCircle({px, py}, std::max(0.7f, radius * 0.14f),
                               glint.withAlpha(std::min(1.f, peak * 0.85f)), 8);
            }
        };
        for (int i = 0; i < kDots; ++i) {
            const std::uint32_t seed = static_cast<std::uint32_t>(i) * 747796405u;
            const float depth = hash01(seed + 11u);
            const float gx = fract(0.5f + 0.7548776662f * static_cast<float>(i) +
                                   0.02f * hash01(seed + 23u));
            const float gy = fract(0.5f + 0.5698402910f * static_cast<float>(i) +
                                   0.02f * hash01(seed + 37u));
            const float nx = closenessWarpRange(
                0.10f + 0.80f * gx, closeness, 0.10f, 0.90f);
            const float ny = closenessWarpRange(
                0.10f + 0.80f * gy, closeness, 0.10f, 0.90f);
            float x = m_rect.x + w * nx;
            float y = m_rect.y + h * ny;
            // Pull the pools slightly toward the key light so the field has a
            // luminous centre instead of an even scatter.
            x = m_rect.x + w * 0.52f + (x - (m_rect.x + w * 0.52f)) * 0.84f;
            y = m_rect.y + h * 0.46f + (y - (m_rect.y + h * 0.46f)) * 0.84f;
            const bool large = (i % 5) == 2;
            const bool medium = !large && (i % 3) == 1;
            float radius = shortSide * styleScale *
                (large ? (0.042f + 0.010f * depth)
                       : (medium ? (0.020f + 0.008f * depth)
                                 : (0.006f + 0.005f * depth)));
            radius *= 0.94f + 0.06f * std::sin(
                phase * kTau * 0.05f + static_cast<float>(i) * 1.1f);
            x += std::sin(phase * kTau * 0.05f + static_cast<float>(i) * 1.7f) *
                 w * 0.010f;
            y += std::cos(phase * kTau * 0.05f + static_cast<float>(i) * 2.3f) *
                 h * 0.012f;
            const float margin = radius * (large ? 3.4f : 2.8f);
            x = std::clamp(x, m_rect.x + margin, m_rect.x + w - margin);
            y = std::clamp(y, m_rect.y + margin, m_rect.y + h - margin);
            const float peak = styleAlpha *
                (large ? 0.18f : (medium ? 0.30f : 0.50f)) *
                (0.85f + 0.30f * depth);
            const nxui::Color tint = modeColor(
                0.04f + depth * 0.38f + phase * 0.05f, 0.08f);
            drawPool(x, y, radius, tint, peak, large);
        }
        break;
    }
    case switchu::ui::GradientStyle::Curves: {
        constexpr int kCurves = 5;
        constexpr int kSegments = 52;
        constexpr float kCurveY[kCurves] = {0.16f, 0.31f, 0.48f, 0.66f, 0.83f};
        // Curves respond vertically: raising closeness pulls every filament
        // toward the centre so their glows cross and overlap. At 200% the five
        // tuned filaments sit within about 42..58% of the height.
        const float curveGap = closeness >= 1.f
            ? 1.f - 0.75f * (closeness - 1.f)
            : 1.f + 0.30f * (1.f - closeness);
        auto drawLayer = [&](float widthScale, float layerAlpha) {
            for (int curve = 0; curve < kCurves; ++curve) {
                const float t = static_cast<float>(curve) / (kCurves - 1);
                const float base =
                    0.5f + (kCurveY[curve] - 0.5f) * curveGap;
                const float baseY = m_rect.y + h * base +
                    std::sin(phase * kTau * 0.05f +
                             static_cast<float>(curve) * 1.4f) * h * 0.012f;
                const float amp = h * styleScale *
                    (0.030f + 0.022f * std::fabs(std::sin(
                        static_cast<float>(curve) * 1.7f + 0.4f)));
                const float freq = 0.95f + 0.22f * static_cast<float>(curve);
                const float freq2 = 1.90f + 0.30f * static_cast<float>(curve);
                std::array<nxui::Vec2, kSegments + 1> points {};
                std::array<nxui::Vec2, kSegments + 1> normals {};
                std::array<float, kSegments + 1> halfWidths {};
                std::array<float, kSegments + 1> fades {};
                std::array<nxui::Color, kSegments + 1> colors {};
                for (int seg = 0; seg <= kSegments; ++seg) {
                    const float u = static_cast<float>(seg) / kSegments;
                    points[static_cast<std::size_t>(seg)] = {
                        m_rect.x + w * u,
                        baseY + std::sin(u * kTau * freq + phase * kTau +
                                         static_cast<float>(curve) * 0.8f) * amp +
                        std::sin(u * kTau * freq2 - phase * kTau * 0.6f +
                                 static_cast<float>(curve) * 1.7f) *
                            h * 0.012f * styleScale};
                    halfWidths[static_cast<std::size_t>(seg)] =
                        h * styleScale *
                        (0.010f + 0.003f * static_cast<float>(curve % 3)) *
                        (0.86f + 0.14f * std::sin(
                            u * kTau * 1.7f + phase * kTau +
                            static_cast<float>(curve) * 0.9f));
                    fades[static_cast<std::size_t>(seg)] =
                        smoothStep01(0.f, 0.07f, u) *
                        (1.f - smoothStep01(0.93f, 1.f, u));
                    colors[static_cast<std::size_t>(seg)] = modeColor(
                        0.04f + t * 0.42f + u * 0.03f + phase * 0.05f, 0.08f);
                }
                for (int seg = 0; seg <= kSegments; ++seg) {
                    const int prev = std::max(0, seg - 1);
                    const int next = std::min(kSegments, seg + 1);
                    const nxui::Vec2 tangent =
                        points[static_cast<std::size_t>(next)] -
                        points[static_cast<std::size_t>(prev)];
                    const float length = std::sqrt(tangent.x * tangent.x +
                                                   tangent.y * tangent.y);
                    normals[static_cast<std::size_t>(seg)] = length > 0.0001f
                        ? nxui::Vec2{-tangent.y / length, tangent.x / length}
                        : nxui::Vec2{0.f, -1.f};
                }
                // One hero filament carries the composition; the rest sit back
                // at a quieter level instead of five equal ribbons.
                const float curveWeight =
                    (0.72f + 0.08f * static_cast<float>(curve)) *
                    (curve == 2 ? 1.30f : 0.88f);
                drawRibbon(points.data(), normals.data(), halfWidths.data(),
                           fades.data(), colors.data(), kSegments + 1,
                           widthScale, layerAlpha * curveWeight);
            }
        };
        drawLayer(3.0f, 0.055f);
        drawLayer(1.f, 0.46f);
        break;
    }
    case switchu::ui::GradientStyle::Lines: {
        // Architectural beams with real depth: far beams are thin and faint,
        // near ones broad and bright, and one soft wash along the shared
        // diagonal gives the set a lit volume instead of floating stripes.
        constexpr int kLines = 16;
        const float baseThickness = std::max(8.f, h * 0.020f) * styleScale;
        const float sweep = 0.5f - 0.5f * std::cos(phase * kTau);
        auto beam = [&](float x, float slope, float thickness,
                        const nxui::Color& color, float centreAlpha) {
            const nxui::Vec2 from = {x, m_rect.y - h * 0.08f};
            const nxui::Vec2 to = {x + slope, m_rect.y + h * 1.08f};
            const nxui::Vec2 direction = (to - from).normalized();
            const nxui::Vec2 normal = {-direction.y, direction.x};
            const float half = thickness * 0.5f;
            const nxui::Color edge = color.withAlpha(0.f);
            const nxui::Color centre = color.withAlpha(centreAlpha);
            const nxui::Vec2 l0 = from + normal * half;
            const nxui::Vec2 r0 = from - normal * half;
            const nxui::Vec2 l1 = to + normal * half;
            const nxui::Vec2 r1 = to - normal * half;
            // Transparent outer vertices feather each band instead of leaving
            // a hard, aliased diagonal edge.
            ren.drawGradientTriangle(l0, from, to, edge, centre, centre);
            ren.drawGradientTriangle(l0, to, l1, edge, centre, edge);
            ren.drawGradientTriangle(from, r0, r1, centre, edge, edge);
            ren.drawGradientTriangle(from, r1, to, centre, edge, centre);
        };
        beam(m_rect.x + w * 0.52f + sweep * w * 0.10f, w * 0.18f,
             w * 0.26f, modeColor(0.22f + phase * 0.05f, 0.10f),
             styleAlpha * 0.035f);
        for (int line = 0; line < kLines; ++line) {
            const float baseT = static_cast<float>(line) /
                                static_cast<float>(kLines);
            // Pack the interior beams without popping new ones in as the
            // slider moves; the outer beams stay put at every setting.
            const float t = closenessWarpRange(baseT, closeness, 0.f, 1.f);
            const float depth = std::fmod(baseT * 1.618f + 0.17f, 1.f);
            const float x = m_rect.x - w * 0.22f + t * w * 1.44f +
                sweep * w * (0.08f + 0.12f * depth);
            const float slope = w * (0.18f + 0.020f * (depth - 0.5f) +
                0.012f * std::sin(
                    phase * kTau + static_cast<float>(line) * 0.7f));
            const float thickness = baseThickness * (0.42f + 1.15f * depth);
            const float alpha = styleAlpha * (0.10f + 0.30f * depth);
            const nxui::Color color = modeColor(
                baseT * 0.42f + phase * 0.05f, 0.08f);
            beam(x, slope, thickness, color, alpha);
        }
        break;
    }
    case switchu::ui::GradientStyle::Splotches: {
        constexpr int kBlobs = 6;
        constexpr int kRings = 7;
        constexpr int kSegments = 36;
        auto fract = [](float value) { return value - std::floor(value); };
        constexpr float kWeight[kBlobs] =
            {1.0f, 0.64f, 0.86f, 0.52f, 0.92f, 0.60f};
        for (int blob = 0; blob < kBlobs; ++blob) {
            const float t = static_cast<float>(blob) / kBlobs;
            const float weight = kWeight[blob];
            float nx = fract(0.08f + blob * 0.382f) +
                std::sin(phase * kTau * 0.05f + blob * 1.7f) * 0.035f;
            float ny = fract(0.11f + blob * 0.618f) +
                std::cos(phase * kTau * 0.05f + blob * 1.3f) * 0.045f;
            // The phase wobble can push a source coordinate just past 1.0;
            // leave that headroom so moving off exactly 100% never clamps an
            // outer cloud onto the range edge.
            nx = closenessWarpRange(nx, closeness, 0.f, 1.05f);
            ny = closenessWarpRange(ny, closeness, 0.f, 1.05f);
            float baseX = m_rect.x + w * nx;
            float baseY = m_rect.y + h * ny;
            // Compose the pools around the key light instead of scattering
            // them evenly into the corners.
            baseX = m_rect.x + w * 0.52f +
                (baseX - (m_rect.x + w * 0.52f)) * 0.84f;
            baseY = m_rect.y + h * 0.46f +
                (baseY - (m_rect.y + h * 0.46f)) * 0.84f;
            const float size = std::min(w, h) * styleScale *
                (0.17f + 0.060f * fract(0.43f + blob * 0.617f)) *
                (0.82f + 0.22f * weight) *
                (1.f + 0.04f * std::sin(phase * kTau * 0.05f + blob * 2.1f));
            float radiusX = size * (0.84f + 0.20f * fract(0.21f + blob * 0.37f));
            float radiusY = size * (0.70f + 0.20f * fract(0.67f + blob * 0.29f));
            // Keep the whole rim on-canvas at every scale: oversized pools stop
            // growing at the frame instead of acquiring a hard clipped edge.
            const float rawOuter = std::sqrt(radiusX * radiusX + radiusY * radiusY);
            const float fit = std::min(1.f, (std::min(w, h) * 0.40f) /
                                             std::max(1.f, rawOuter));
            radiusX *= fit;
            radiusY *= fit;
            // Keep the whole rim on the canvas, with room for the wobble;
            // a clipped blob reads as a hard circular cut at the screen edge.
            const float outerRadius = std::sqrt(radiusX * radiusX +
                                                radiusY * radiusY);
            const float marginX = std::min(outerRadius * 1.16f, w * 0.49f);
            const float marginY = std::min(outerRadius * 1.16f, h * 0.49f);
            const float centerX = std::clamp(baseX,
                m_rect.x + marginX, m_rect.x + w - marginX);
            const float centerY = std::clamp(baseY,
                m_rect.y + marginY, m_rect.y + h - marginY);
            const float rotation = phase * kTau * 0.05f +
                                   fract(0.41f + blob * 0.53f) * kTau;
            const float cs = std::cos(rotation);
            const float sn = std::sin(rotation);
            auto pointAt = [&](float radial, float angle) {
                // A low-frequency wobble keeps the silhouette organic instead
                // of reading as a perfect bokeh circle.
                const float wobble = 1.f +
                    0.08f * std::sin(angle * 3.f + blob * 1.7f +
                                     phase * kTau * 0.05f) +
                    0.04f * std::sin(angle * 5.f - blob * 2.3f +
                                     phase * kTau * 0.10f);
                const float lx = std::cos(angle) * radiusX * radial * wobble;
                const float ly = std::sin(angle) * radiusY * radial * wobble;
                return nxui::Vec2{centerX + lx * cs - ly * sn,
                                  centerY + lx * sn + ly * cs};
            };
            for (int ring = 0; ring < kRings; ++ring) {
                const float t0 = static_cast<float>(ring) / kRings;
                const float t1 = static_cast<float>(ring + 1) / kRings;
                const float a0 = styleAlpha * (0.16f + 0.16f * weight) *
                                 std::pow(1.f - t0, 1.8f);
                const float a1 = styleAlpha * (0.16f + 0.16f * weight) *
                                 std::pow(1.f - t1, 1.8f);
                const nxui::Color c0 = modeColor(
                    0.05f + blob * 0.08f + phase * 0.05f + t0 * 0.02f,
                    0.08f).withAlpha(a0);
                const nxui::Color c1 = modeColor(
                    0.05f + blob * 0.08f + phase * 0.05f + t1 * 0.02f,
                    0.08f).withAlpha(a1);
                for (int seg = 0; seg < kSegments; ++seg) {
                    const float ang0 = kTau * static_cast<float>(seg) / kSegments;
                    const float ang1 = kTau * static_cast<float>(seg + 1) / kSegments;
                    const nxui::Vec2 p00 = pointAt(t0, ang0);
                    const nxui::Vec2 p01 = pointAt(t0, ang1);
                    const nxui::Vec2 p11 = pointAt(t1, ang1);
                    const nxui::Vec2 p10 = pointAt(t1, ang0);
                    // Per-vertex alpha falls off smoothly to the rim.
                    if (t0 > 0.0001f)
                        ren.drawGradientTriangle(p00, p01, p11, c0, c0, c1);
                    ren.drawGradientTriangle(p00, p11, p10, c0, c1, c1);
                }
            }
        }
        break;
    }
    case switchu::ui::GradientStyle::Spiral: {
        constexpr int kSegments = 160;
        constexpr int kArms = 2;
        const float cx = m_rect.x + w * 0.52f +
            std::sin(phase * kTau * 0.05f) * w * 0.02f;
        const float cy = m_rect.y + h * 0.47f +
            std::cos(phase * kTau * 0.05f) * h * 0.03f;
        // Fit the spiral inside the frame. A circular field large enough to
        // cover a 16:9 canvas is necessarily clipped at the top and bottom;
        // an elliptical spiral keeps every turn and both arm ends on-canvas.
        const float pulse = 1.f + 0.01f * std::sin(phase * kTau * 0.05f);
        const float maxRadiusX = w * 0.40f * pulse;
        const float maxRadiusY = h * 0.38f * pulse;
        // Scale changes the number of turns, so the arms read as a tighter or
        // more open spiral without changing its footprint.
        const float baseTurns = std::clamp(
            2.60f * styleScale, 1.25f, 4.60f);
        const float turns = std::min(baseTurns * closeness, 9.20f);

        // A soft nucleus anchors the arms and keeps the centre from pinching
        // to a mathematical point.
        const nxui::Color core = modeColor(0.10f + phase * 0.05f, 0.05f);
        const nxui::Color coreEdge = core.withAlpha(0.f);
        const nxui::Color coreCentre = core.withAlpha(styleAlpha * 0.10f);
        const float coreRadius = std::min(w, h) * 0.15f;
        constexpr int kCoreSegments = 24;
        for (int seg = 0; seg < kCoreSegments; ++seg) {
            const float a0 = kTau * static_cast<float>(seg) / kCoreSegments;
            const float a1 = kTau * static_cast<float>(seg + 1) / kCoreSegments;
            ren.drawGradientTriangle(
                {cx, cy},
                {cx + std::cos(a0) * coreRadius,
                 cy + std::sin(a0) * coreRadius},
                {cx + std::cos(a1) * coreRadius,
                 cy + std::sin(a1) * coreRadius},
                coreCentre, coreEdge, coreEdge);
        }

        auto drawLayer = [&](float widthScale, float layerAlpha) {
            for (int arm = 0; arm < kArms; ++arm) {
                // One dominant arm and a shorter, fainter echo: a perfect
                // two-armed Archimedean spiral reads as a chart, not a light.
                const float armLength = (arm == 0) ? 1.f : 0.88f;
                const float armAlpha = (arm == 0) ? 1.f : 0.55f;
                std::array<nxui::Vec2, kSegments + 1> points {};
                std::array<nxui::Vec2, kSegments + 1> normals {};
                std::array<float, kSegments + 1> halfWidths {};
                std::array<float, kSegments + 1> fades {};
                std::array<nxui::Color, kSegments + 1> colors {};
                for (int seg = 0; seg <= kSegments; ++seg) {
                    const float u = static_cast<float>(seg) / kSegments;
                    const float uu = u * armLength;
                    const float angle = uu * kTau * turns + phase * kTau +
                                        static_cast<float>(arm) * kPi;
                    // A gentle radial wobble keeps the arms organic.
                    const float wobble = 1.f + 0.022f * std::sin(
                        angle * 3.f + phase * kTau * 0.05f);
                    const nxui::Vec2 point = {
                        cx + std::cos(angle) * maxRadiusX * uu * wobble,
                        cy + std::sin(angle) * maxRadiusY * uu * wobble};
                    points[static_cast<std::size_t>(seg)] = point;
                    halfWidths[static_cast<std::size_t>(seg)] =
                        std::min(w, h) * (0.0045f + 0.012f * uu) *
                        smoothStep01(0.f, 0.16f, uu) *
                        (1.f - 0.45f * smoothStep01(0.88f, 1.f, uu));
                    fades[static_cast<std::size_t>(seg)] =
                        smoothStep01(0.02f, 0.16f, u) *
                        (1.f - smoothStep01(0.80f, 0.98f, u));
                    colors[static_cast<std::size_t>(seg)] = modeColor(
                        0.04f + uu * 0.42f +
                        static_cast<float>(arm) * 0.08f +
                        phase * 0.05f, 0.08f);
                }
                for (int seg = 0; seg <= kSegments; ++seg) {
                    const int prev = std::max(0, seg - 1);
                    const int next = std::min(kSegments, seg + 1);
                    const nxui::Vec2 tangent =
                        points[static_cast<std::size_t>(next)] -
                        points[static_cast<std::size_t>(prev)];
                    const float length = std::sqrt(tangent.x * tangent.x +
                                                   tangent.y * tangent.y);
                    normals[static_cast<std::size_t>(seg)] = length > 0.0001f
                        ? nxui::Vec2{-tangent.y / length, tangent.x / length}
                        : nxui::Vec2{0.f, -1.f};
                }
                drawRibbon(points.data(), normals.data(), halfWidths.data(),
                           fades.data(), colors.data(), kSegments + 1,
                           widthScale, layerAlpha * armAlpha);
            }
        };
        // Keep the glow close to the ribbon. A wider underlay folds over
        // itself inside the tight turns and shows as bright flaps.
        drawLayer(1.8f, 0.06f);
        drawLayer(1.f, 0.46f);
        break;
    }
    case switchu::ui::GradientStyle::Ps3: {
        // PS3: the XMB wave is a low silk shelf on the left that rises into a
        // broad fold at the upper right, over a smoky violet field with a mauve
        // floor bloom. The sheet is layered so the CPU preview follows the
        // shader's soft leading edge, wide body and fine folds. Every colour is
        // taken from the active palette.
        constexpr int kSegments = 64;
        const float flow = phase * kTau * 0.20f;
        auto centerAt = [&](float u) {
            const float bend = smoothStep01(0.30f, 0.95f, u);
            const float wave =
                0.012f * std::sin(u * kTau * 0.70f + flow) +
                0.007f * std::sin(u * kTau * 1.45f -
                                  phase * kTau * 0.20f + 0.9f) *
                    styleVariation +
                0.003f * std::sin(u * kTau * 2.90f +
                                  phase * kTau * 0.40f + 2.1f) *
                    styleVariation * styleDetail;
            return m_rect.y + h * (0.760f - 0.210f * bend) +
                   wave * h * styleScale;
        };
        auto halfAt = [&](float u) {
            return h * 0.126f * (1.f - 0.08f * u) *
                (0.94f + 0.06f * styleVariation *
                    std::sin(u * kTau * 0.60f -
                             phase * kTau * 0.10f + 1.4f)) *
                (0.88f + 0.12f * styleScale);
        };
        auto edgeGainAt = [&](float u) {
            return smoothStep01(0.f, 0.18f, u) *
                (0.72f + 0.28f * (1.f - smoothStep01(0.65f, 1.f, u)));
        };

        // A smoky left/top wash and a wide mauve floor bloom. The CPU fallback
        // approximates the shader's masks with a pair of vertex-alpha quads and
        // a radial fan; the full-screen shader evaluates the smooth masks.
        const nxui::Color shadeTone = blendColor(
            modeColor(0.30f, 0.72f),
            nxui::Color(0.10f, 0.12f, 0.19f, 1.f), 0.52f);
        // A palette-derived darkening layer first, matching the shader's
        // slightly deeper PS3 field before the smoky left and top washes.
        const nxui::Color darkOn =
            modeColor(0.02f, 0.80f).withAlpha(styleAlpha * 0.18f);
        ren.drawGradientRect(m_rect, darkOn, darkOn);
        const nxui::Color shadeOn = shadeTone.withAlpha(styleAlpha * 0.52f);
        const nxui::Color shadeOff = shadeTone.withAlpha(0.f);
        const nxui::Vec2 tl{m_rect.x, m_rect.y};
        const nxui::Vec2 tr{m_rect.x + w, m_rect.y};
        const nxui::Vec2 bl{m_rect.x, m_rect.y + h};
        const nxui::Vec2 leftR{m_rect.x + w * 0.66f, m_rect.y};
        const nxui::Vec2 leftBR{m_rect.x + w * 0.66f, m_rect.y + h};
        ren.drawGradientTriangle(tl, bl, leftR, shadeOn, shadeOn, shadeOff);
        ren.drawGradientTriangle(bl, leftBR, leftR, shadeOn, shadeOff, shadeOff);
        const nxui::Color topOn =
            shadeTone.withAlpha(styleAlpha * 0.52f * 0.42f);
        const nxui::Vec2 topL{m_rect.x + w * 0.66f, m_rect.y};
        const nxui::Vec2 topBL{m_rect.x + w * 0.66f,
                               m_rect.y + h * 0.58f};
        const nxui::Vec2 topBL0{m_rect.x, m_rect.y + h * 0.58f};
        const nxui::Vec2 topTR{m_rect.x + w, m_rect.y};
        const nxui::Vec2 topBR{m_rect.x + w, m_rect.y + h * 0.58f};
        // The top wash fades in from the left edge, so it strengthens the
        // smoky left field without laying a second full-alpha coat over the
        // upper-left corner. From 66% onward it keeps its full strength.
        ren.drawGradientTriangle(tl, topBL0, topL, shadeOff, shadeOff, topOn);
        ren.drawGradientTriangle(topBL0, topBL, topL, shadeOff, topOn, topOn);
        ren.drawGradientTriangle(topL, topBL, topTR, topOn, shadeOff, topOn);
        ren.drawGradientTriangle(topBL, topBR, topTR, shadeOff, shadeOff,
                                 topOn);

        const nxui::Color floorColor = blendColor(
            modeColor(0.18f, 0.05f), nxui::Color::white(), 0.38f);
        const nxui::Color glowCore = floorColor.withAlpha(styleAlpha * 0.34f);
        const nxui::Color glowEdge = floorColor.withAlpha(0.f);
        const nxui::Vec2 glowCentre{m_rect.x + w * 0.38f,
                                    m_rect.y + h * 0.80f};
        const float glowRadius = std::max(w, h) * 0.56f;
        constexpr int kGlowSegments = 32;
        for (int seg = 0; seg < kGlowSegments; ++seg) {
            const float a0 = kTau * static_cast<float>(seg) /
                             static_cast<float>(kGlowSegments);
            const float a1 = kTau * static_cast<float>(seg + 1) /
                             static_cast<float>(kGlowSegments);
            ren.drawGradientTriangle(
                glowCentre,
                {glowCentre.x + std::cos(a0) * glowRadius,
                 glowCentre.y + std::sin(a0) * glowRadius},
                {glowCentre.x + std::cos(a1) * glowRadius,
                 glowCentre.y + std::sin(a1) * glowRadius},
                glowCore, glowEdge, glowEdge);
        }
        const nxui::Color floorLift = blendColor(
            modeColor(0.10f, 0.05f), nxui::Color::white(), 0.14f);
        ren.drawGradientRect(
            m_rect, floorLift.withAlpha(0.f),
            floorLift.withAlpha(styleAlpha * 0.16f));
        const nxui::Color bottomLift = blendColor(
            modeColor(0.26f, 0.05f), nxui::Color::white(), 0.24f);
        ren.drawGradientRect(
            m_rect, bottomLift.withAlpha(0.f),
            bottomLift.withAlpha(styleAlpha * 0.20f));
        // The shader's final edge shade is a radial frame, strongest in the
        // four corners. Four centre-to-corner triangles approximate that
        // without adding another full-screen pass in the SDL fallback.
        const nxui::Color edgeOn =
            modeColor(0.10f, 0.34f).withAlpha(styleAlpha * 0.24f);
        const nxui::Color edgeOff = edgeOn.withAlpha(0.f);
        const nxui::Vec2 br{m_rect.x + w, m_rect.y + h};
        const nxui::Vec2 centre{m_rect.x + w * 0.5f, m_rect.y + h * 0.5f};
        ren.drawGradientTriangle(tl, tr, centre, edgeOn, edgeOn, edgeOff);
        ren.drawGradientTriangle(tr, br, centre, edgeOn, edgeOn, edgeOff);
        ren.drawGradientTriangle(br, bl, centre, edgeOn, edgeOn, edgeOff);
        ren.drawGradientTriangle(bl, tl, centre, edgeOn, edgeOn, edgeOff);

        std::array<float, kSegments + 1> fades {};
        std::array<float, kSegments + 1> bodyFades {};
        std::array<nxui::Color, kSegments + 1> haloColors {};
        std::array<nxui::Color, kSegments + 1> bloomColors {};
        std::array<nxui::Color, kSegments + 1> bodyColors {};
        std::array<nxui::Color, kSegments + 1> lowerColors {};
        std::array<nxui::Color, kSegments + 1> underColors {};
        std::array<nxui::Color, kSegments + 1> crestColors {};
        for (int seg = 0; seg <= kSegments; ++seg) {
            const float u = static_cast<float>(seg) / kSegments;
            fades[static_cast<std::size_t>(seg)] =
                smoothStep01(0.f, 0.05f, u) * edgeGainAt(u);
            bodyFades[static_cast<std::size_t>(seg)] =
                fades[static_cast<std::size_t>(seg)] *
                (0.72f + 0.28f * std::sin(
                    u * kTau * 1.10f + phase * kTau * 0.10f));
            const nxui::Color base = modeColor(
                0.04f + u * 0.36f + phase * 0.05f, 0.05f);
            const float shimmer = 0.5f + 0.5f * std::sin(
                u * kTau * 0.80f - phase * kTau * 0.30f + 1.f);
            haloColors[static_cast<std::size_t>(seg)] =
                nxui::Color::lerp(base, nxui::Color::white(), 0.18f);
            bloomColors[static_cast<std::size_t>(seg)] =
                nxui::Color::lerp(base, nxui::Color::white(), 0.34f);
            bodyColors[static_cast<std::size_t>(seg)] =
                nxui::Color::lerp(base, nxui::Color::white(),
                                  0.50f + 0.08f * shimmer);
            lowerColors[static_cast<std::size_t>(seg)] =
                nxui::Color::lerp(base, nxui::Color::white(), 0.22f);
            underColors[static_cast<std::size_t>(seg)] =
                nxui::Color::lerp(base, nxui::Color::white(), 0.34f);
            crestColors[static_cast<std::size_t>(seg)] =
                nxui::Color::lerp(base, nxui::Color::white(),
                                  0.72f + 0.05f * shimmer);
        }

        // Build an offset copy of the centreline for a layer whose profile sits
        // above or below the body. The layer widths are in pixels so the same
        // builder can produce the wide halo, the sheet and its fine folds.
        auto buildLayer = [&](float qOffset, float widthScale,
                              std::array<nxui::Vec2, kSegments + 1>& pts,
                              std::array<nxui::Vec2, kSegments + 1>& nrm,
                              std::array<float, kSegments + 1>& widths) {
            for (int seg = 0; seg <= kSegments; ++seg) {
                const float u = static_cast<float>(seg) / kSegments;
                const float half = halfAt(u);
                pts[static_cast<std::size_t>(seg)] = {
                    m_rect.x + w * u, centerAt(u) + qOffset * half};
                widths[static_cast<std::size_t>(seg)] = half * widthScale;
            }
            for (int seg = 0; seg <= kSegments; ++seg) {
                const int prev = std::max(0, seg - 1);
                const int next = std::min(kSegments, seg + 1);
                const nxui::Vec2 tangent =
                    pts[static_cast<std::size_t>(next)] -
                    pts[static_cast<std::size_t>(prev)];
                const float length = std::sqrt(tangent.x * tangent.x +
                                               tangent.y * tangent.y);
                nrm[static_cast<std::size_t>(seg)] = length > 0.0001f
                    ? nxui::Vec2{-tangent.y / length, tangent.x / length}
                    : nxui::Vec2{0.f, -1.f};
            }
        };

        std::array<nxui::Vec2, kSegments + 1> layerPoints {};
        std::array<nxui::Vec2, kSegments + 1> layerNormals {};
        std::array<float, kSegments + 1> layerWidths {};
        struct Ps3Layer {
            float offset;
            float width;
            float alpha;
            const std::array<nxui::Color, kSegments + 1>* colors;
            const float* fades;
        };
        const Ps3Layer layers[] = {
            {0.16f, 1.90f, 0.10f, &bloomColors, fades.data()},
            {0.f, 1.25f, 0.18f, &haloColors, fades.data()},
            {0.16f, 1.25f, 0.56f, &bodyColors, bodyFades.data()},
            {0.40f, 0.62f, 0.18f, &underColors, fades.data()},
            {0.78f, 0.72f, 0.20f, &lowerColors, fades.data()},
            {-0.45f, 0.36f, 0.44f, &crestColors, fades.data()},
        };
        for (const auto& layer : layers) {
            buildLayer(layer.offset, layer.width,
                       layerPoints, layerNormals, layerWidths);
            drawRibbon(layerPoints.data(), layerNormals.data(),
                       layerWidths.data(), layer.fades,
                       layer.colors->data(), kSegments + 1, 1.f,
                       layer.alpha);
        }

        // Five folds at the tuned detail, seven above 100, three below 45%.
        // They are biased below the bright leading edge and drift independently
        // so the preview reads as folded silk rather than parallel lines.
        const float foldScale = closeness >= 1.f
            ? 1.f - 0.65f * std::min(closeness - 1.f, 1.f)
            : 1.f + 0.25f * (1.f - closeness) / 0.75f;
        const float midGate = smoothStep01(0.45f, 0.85f, styleDetail);
        const float extraGate = smoothStep01(1.f, 1.35f, styleDetail);
        for (int line = 0; line < 7; ++line) {
            const float gate = (line == 1 || line == 5) ? midGate
                : ((line == 0 || line == 6) ? extraGate : 1.f);
            if (gate <= 0.001f)
                continue;
            const float fi = static_cast<float>(line);
            std::array<nxui::Vec2, kSegments + 1> linePoints {};
            std::array<nxui::Vec2, kSegments + 1> lineNormals {};
            std::array<float, kSegments + 1> lineWidths {};
            std::array<float, kSegments + 1> lineFades {};
            std::array<nxui::Color, kSegments + 1> lineColors {};
            for (int seg = 0; seg <= kSegments; ++seg) {
                const float u = static_cast<float>(seg) / kSegments;
                const float half = halfAt(u);
                const float pos = (-0.62f + fi * 0.24f +
                        0.035f * std::sin(fi * 2.3f + 0.7f)) *
                        foldScale * (1.f - 0.16f * u) +
                    0.12f * std::sin(fi * 1.7f + u * 7.3f + flow) +
                    0.035f * std::sin(u * 3.2f + fi * 2.1f);
                linePoints[static_cast<std::size_t>(seg)] = {
                    m_rect.x + w * u, centerAt(u) + pos * half};
                lineWidths[static_cast<std::size_t>(seg)] =
                    half * (0.044f + 0.013f * (2.f - std::fabs(fi - 3.f)));
                const float shimmer = 0.5f + 0.5f * std::sin(
                    u * kTau * 0.80f - phase * kTau * 0.30f + 1.f);
                const float lineSheen = std::max(0.f,
                    1.f - std::fabs(pos + 0.45f) / 0.95f);
                lineFades[static_cast<std::size_t>(seg)] =
                    smoothStep01(0.f, 0.05f, u) *
                    edgeGainAt(u) *
                    (0.26f + 0.11f * lineSheen * lineSheen +
                     0.03f * shimmer);
                const nxui::Color base = modeColor(
                    0.05f + u * 0.36f + fi * 0.055f + phase * 0.05f,
                    0.055f);
                lineColors[static_cast<std::size_t>(seg)] =
                    nxui::Color::lerp(base, nxui::Color::white(),
                        0.40f + 0.18f * lineSheen * lineSheen +
                        0.05f * shimmer);
            }
            for (int seg = 0; seg <= kSegments; ++seg) {
                const int prev = std::max(0, seg - 1);
                const int next = std::min(kSegments, seg + 1);
                const nxui::Vec2 tangent =
                    linePoints[static_cast<std::size_t>(next)] -
                    linePoints[static_cast<std::size_t>(prev)];
                const float length = std::sqrt(tangent.x * tangent.x +
                                               tangent.y * tangent.y);
                lineNormals[static_cast<std::size_t>(seg)] = length > 0.0001f
                    ? nxui::Vec2{-tangent.y / length, tangent.x / length}
                    : nxui::Vec2{0.f, -1.f};
            }
            drawRibbon(linePoints.data(), lineNormals.data(),
                       lineWidths.data(), lineFades.data(),
                       lineColors.data(), kSegments + 1, 1.f, gate);
        }
        break;
    }
    case switchu::ui::GradientStyle::Mesh: {
        // Mesh: a full-screen colour field of four broad palette pools. This
        // CPU fallback uses a shared vertex grid, so it follows the same slow
        // warp and colour mix as the shader without needing per-pixel work.
        // Every channel comes from Gradient color 1..5; the saturation lift
        // only preserves the seed palette's vividness after palette blending.
        // Two and four exact cycles across the 20-unit ambient clock, matching
        // the shader and avoiding any snap at the phase wrap.
        const float flow = phase * kTau * 0.10f;
        const float flow2 = phase * kTau * 0.20f;
        const float va = styleVariation;
        const float drift = 0.021f * (0.70f + 0.30f * styleScale);
        auto meshColorAt = [&](float u, float v) {
            const nxui::Vec2 c0{
                0.04f + std::sin(flow + 0.20f * va) * drift,
                0.02f + std::cos(flow + 0.90f * va) * drift};
            const nxui::Vec2 c1{
                0.39f + std::sin(flow + 1.70f + 0.40f * va) * drift * 0.90f,
                0.25f + std::cos(flow2 + 0.40f - 0.30f * va) * drift * 0.90f};
            const nxui::Vec2 c2{
                1.02f + std::sin(flow2 + 2.40f + 0.30f * va) * drift,
                0.40f + std::cos(flow + 1.10f + 0.50f * va) * drift};
            const nxui::Vec2 c3{
                0.47f + std::sin(flow + 0.80f + 0.20f * va) * drift * 0.80f,
                1.03f + std::cos(flow2 + 2.00f - 0.40f * va) * drift * 0.80f};

            const float warp = (0.024f + 0.012f * styleDetail) *
                (0.15f + 0.85f * std::min(va, 1.f)) *
                (0.80f + 0.20f * styleScale);
            const float qx = u +
                std::sin(v * 3.2f + flow + 0.5f) * warp +
                std::sin(v * 6.4f - flow2 + 1.4f) * warp * 0.35f;
            const float qy = v +
                std::cos(u * 3.0f - flow + 1.1f) * warp +
                std::cos(u * 6.2f + flow2 + 0.3f) * warp * 0.35f;

            const float pack = std::clamp(closeness - 1.f, 0.f, 1.f);
            const float spread = std::clamp(
                (1.f - closeness) / 0.75f, 0.f, 1.f);
            const float sharp = 2.55f + 0.90f * pack - 0.55f * spread;
            const float broad = 0.78f + 0.22f * styleScale;
            const float d0x = (qx - c0.x) / (0.46f * broad);
            const float d0y = (qy - c0.y) / (0.40f * broad);
            const float d1x = (qx - c1.x) / (0.40f * broad);
            const float d1y = (qy - c1.y) / (0.36f * broad);
            const float d2x = (qx - c2.x) / (0.40f * broad);
            const float d2y = (qy - c2.y) / (0.40f * broad);
            const float d3x = (qx - c3.x) / (0.55f * broad);
            const float d3y = (qy - c3.y) / (0.38f * broad);
            const float w0 = 1.20f * std::exp(
                -(d0x * d0x + d0y * d0y) * sharp);
            const float w1 = 0.95f * std::exp(
                -(d1x * d1x + d1y * d1y) * sharp);
            const float w2 = 1.05f * std::exp(
                -(d2x * d2x + d2y * d2y) * sharp);
            const float w3 = 1.05f * std::exp(
                -(d3x * d3x + d3y * d3y) * sharp);
            const float sum = w0 + w1 + w2 + w3 + 1e-4f;
            auto weighted = [&](float t, float weight) {
                const nxui::Color col = gradientColorAt(t, patternOffset);
                return nxui::Color{col.r * weight, col.g * weight,
                                   col.b * weight, 1.f};
            };
            const nxui::Color p0 = weighted(0.00f, w0);
            const nxui::Color p1 = weighted(0.18f, w1);
            const nxui::Color p2 = weighted(0.40f, w2);
            const nxui::Color p3 = weighted(0.76f, w3);
            nxui::Color c{(p0.r + p1.r + p2.r + p3.r) / sum,
                          (p0.g + p1.g + p2.g + p3.g) / sum,
                          (p0.b + p1.b + p2.b + p3.b) / sum,
                          1.f};

            const float cloud = 0.5f + 0.5f *
                std::sin(qx * kTau * 0.80f + qy * kTau * 0.50f + flow) *
                std::sin(qx * kTau * 0.45f - qy * kTau * 0.75f + 1.3f);
            c = blendColor(c, gradientColorAt(0.28f, patternOffset),
                           0.08f * cloud * std::min(va, 1.f));

            const float luma = c.r * 0.2126f + c.g * 0.7152f + c.b * 0.0722f;
            c.r = std::clamp(luma + (c.r - luma) * 1.32f, 0.f, 1.f);
            c.g = std::clamp(luma + (c.g - luma) * 1.32f, 0.f, 1.f);
            c.b = std::clamp(luma + (c.b - luma) * 1.32f, 0.f, 1.f);

            const float darkCentre =
                (qx - 0.35f) / 0.30f;
            const float darkRight =
                (qx - 0.90f) / 0.25f;
            const float darkThreshold = 0.62f
                - 0.15f * std::exp(-darkCentre * darkCentre)
                + 0.08f * std::exp(-darkRight * darkRight);
            const float dark = smoothStep01(darkThreshold, 1.10f, qy);
            c = blendColor(c, nxui::Color{0.018f, 0.028f, 0.055f, 1.f},
                           0.04f + 0.18f * dark);

            const float warmX = (qx - 0.15f) / 0.42f;
            const float warmY = (qy - 0.10f) / 0.40f;
            const float warm = std::exp(-(warmX * warmX + warmY * warmY) * 4.f);
            c = blendColor(c, gradientColorAt(0.0f, patternOffset),
                           0.10f * warm);
            return c.withAlpha(1.f);
        };

        constexpr int kCols = 20;
        constexpr int kRows = 12;
        const float meshOpacity = 0.80f + 0.05f * (styleDetail - 1.f);
        const float meshAlpha = std::clamp(
            styleAlpha * meshOpacity, 0.f, 1.f);
        for (int row = 0; row < kRows; ++row) {
            const float v0 = static_cast<float>(row) / kRows;
            const float v1 = static_cast<float>(row + 1) / kRows;
            for (int col = 0; col < kCols; ++col) {
                const float u0 = static_cast<float>(col) / kCols;
                const float u1 = static_cast<float>(col + 1) / kCols;
                const nxui::Vec2 p00{m_rect.x + w * u0, m_rect.y + h * v0};
                const nxui::Vec2 p10{m_rect.x + w * u1, m_rect.y + h * v0};
                const nxui::Vec2 p01{m_rect.x + w * u0, m_rect.y + h * v1};
                const nxui::Vec2 p11{m_rect.x + w * u1, m_rect.y + h * v1};
                const nxui::Color c00 = meshColorAt(u0, v0).withAlpha(meshAlpha);
                const nxui::Color c10 = meshColorAt(u1, v0).withAlpha(meshAlpha);
                const nxui::Color c01 = meshColorAt(u0, v1).withAlpha(meshAlpha);
                const nxui::Color c11 = meshColorAt(u1, v1).withAlpha(meshAlpha);
                ren.drawGradientTriangle(p00, p10, p11, c00, c10, c11);
                ren.drawGradientTriangle(p00, p11, p01, c00, c11, c01);
            }
        }
        break;
    }
    case switchu::ui::GradientStyle::Count:
    default:
        break;
    }
#endif // NXUI_BACKEND_DEKO3D

    drawGradientVignette(ren, alpha);
}

void WaraWaraBackground::drawGradientVignette(nxui::Renderer& ren,
                                               float alpha) const {
    // A full four-edge vignette gives the animated field a finished, framed
    // look and keeps the top rail, bottom hints and side chrome readable. The
    // top is kept lighter than the bottom so the field still feels lit.
    const float w = (m_rect.width > 1.f) ? m_rect.width : 1280.f;
    const float h = (m_rect.height > 1.f) ? m_rect.height : 720.f;
    const float top = 0.18f;
    const float bottom = 0.24f;
    const float side = 0.08f;
    const nxui::Color clear(0.f, 0.f, 0.f, 0.f);
    const nxui::Color topShade(0.f, 0.f, 0.f, alpha * 0.08f);
    const nxui::Color bottomShade(0.f, 0.f, 0.f, alpha * 0.20f);
    const nxui::Color sideShade(0.f, 0.f, 0.f, alpha * 0.07f);
    ren.drawGradientRect({m_rect.x, m_rect.y, w, h * top},
                         topShade, clear);
    ren.drawGradientRect({m_rect.x, m_rect.y + h * (1.f - bottom), w, h * bottom},
                         clear, bottomShade);
    ren.drawGradientRectH({m_rect.x, m_rect.y, w * side, h},
                          sideShade, clear);
    ren.drawGradientRectH({m_rect.x + w * (1.f - side), m_rect.y, w * side, h},
                          clear, sideShade);
}

void WaraWaraBackground::drawGradientSpecks(nxui::Renderer& ren, float alpha,
                                            float width, float height) const {
    BackgroundSpeckField::Params params;
    params.rect = m_rect;
    params.width = width;
    params.height = height;
    params.alpha = alpha;
    params.phase = m_gradientSpeckPhase;
    params.palettePhase = m_gradientPhase;
    params.cornerRoundness = m_config.cornerRoundness;
    params.amount = m_gradientSpeckAmount;
    params.sizeScale =
        static_cast<float>(std::clamp(m_gradientSpeckSize, 25, 200)) / 100.f;
    params.direction = m_gradientSpeckDirection;
    params.randomSize = m_gradientSpeckRandomSize;
    params.randomGlow = m_gradientSpeckRandomGlow;
    // Match the pattern palette: Auto keeps Gradient color 1 out of the motes
    // too, so the main background colour never travels with the moving field.
    const int colorCount = std::clamp(m_gradientColorCount, 1,
                                      switchu::ui::kGradientColorSlots);
    const bool autoMain = !m_gradientBaseEnabled && m_gradientAnimated;
    const bool mainBackdrop = m_gradientBaseMix > 0 &&
        (m_gradientBaseEnabled || autoMain);
    const int patternOffset =
        (autoMain && mainBackdrop && colorCount > 1) ? 1 : 0;
    params.paletteCount = colorCount - patternOffset;
    params.enabled = m_gradientSpecks;
    params.animated = m_gradientAnimated;
    params.wallpaperVisible = wallpaperVisible();
    params.palette = m_gradientHarmonizedColors.data() + patternOffset;
    params.secondary = m_secondary;
    params.accent = m_accent;
    params.atlas = &m_spriteAtlas;
    BackgroundSpeckField::draw(ren, params);
}

bool WaraWaraBackground::backgroundCoversGradient() const {
    // Only a fully opaque, full-bleed animated wallpaper hides the gradient.
    // Theme still images are not included: a PNG may carry transparency and
    // the load path does not report it, so their gradient always stays.
    return hasAnimatedWallpaper()
        && m_opacity >= 0.999f
        && m_animWallpaper->opaque();
}

bool WaraWaraBackground::wallpaperVisible() const {
    if (!activeWallpaperTexture() || m_opacity <= 0.002f)
        return false;
    // Animated wallpapers ignore imageOpacity; still images are faded by it.
    return hasAnimatedWallpaper() || m_config.imageOpacity > 0.002f;
}

bool WaraWaraBackground::hasCustomBackground() const {
    // Theme stills and GIF wallpapers may be present before the first frame is
    // uploaded (or with a theme opacity that hides the image); either way the
    // normal background stack owns the screen instead of the default wall. The
    // animated gradient is the shader-based background and always counts.
    return activeWallpaperTexture() != nullptr || !m_imagePath.empty()
        || m_gradientAnimated;
}

float WaraWaraBackground::backdropLuminance() const {
    // The default Wii U and Wii walls are pale, so chrome on them needs dark
    // text unless the user's own background overrides the wall.
    if ((m_wiiHomeMode || m_wiiuHomeMode) && !hasCustomBackground()) {
        return 0.84f;
    }
    // Field brightness the gradient stack paints after its depth grade.
    const float depth = wallpaperVisible() ? 0.30f : 0.56f;
    float gradLum = 0.f;
    if (!m_gradientAnimated) {
        const float base = 0.5f * (relativeLuma(m_secondary) + relativeLuma(m_accent));
        gradLum = base * (1.f - depth) + 0.03f * depth;
    } else {
        const int count = std::clamp(m_gradientColorCount, 1,
                                     switchu::ui::kGradientColorSlots);
        const nxui::Color main =
            m_gradientBaseEnabled ? m_gradientBaseColor : m_gradientColors[0];
        // Bright main picks are capped at 0.40 luminance in the draw path.
        const float mainLum = std::min(relativeLuma(main), 0.40f);
        float palSum = 0.f;
        for (int i = 0; i < count; ++i)
            palSum += relativeLuma(m_gradientHarmonizedColors[static_cast<std::size_t>(i)]);
        float fieldLum = palSum / static_cast<float>(count);
        fieldLum = fieldLum * (1.f - depth) + 0.03f * depth;
        const bool autoMain = !m_gradientBaseEnabled && m_gradientAnimated;
        const float wash = (m_gradientBaseEnabled || autoMain)
            ? static_cast<float>(std::clamp(m_gradientBaseMix, 0, 100)) / 100.f
            : 0.f;
        gradLum = fieldLum * (1.f - wash) + mainLum * wash;
    }
    if (wallpaperVisible() && m_wallpaperLuma >= 0.f) {
        if (m_gradientAnimated)
            return std::clamp(m_wallpaperLuma * 0.45f + gradLum * 0.55f,
                              0.f, 1.f);
        const float opacity = hasAnimatedWallpaper()
            ? 1.f : std::clamp(m_config.imageOpacity, 0.f, 1.f);
        return std::clamp(m_wallpaperLuma * opacity + gradLum * (1.f - opacity),
                          0.f, 1.f);
    }
    return std::clamp(gradLum, 0.f, 1.f);
}

void WaraWaraBackground::drawHeroCoverBase(nxui::Renderer& ren) const {
    // A full-opacity hero covers 94% of this layer. Drawing the animated
    // gradient, wallpaper (with its blur taps and washes), specks and glass
    // shapes under it costs full-screen fill for almost no visible pixels.
    // One flat theme-colour fill keeps the slight show-through of the hero
    // without the stack behind it.
    ren.drawRect(m_rect, m_secondary.withAlpha(m_opacity));
    ren.flush();
}

void WaraWaraBackground::onRender(nxui::Renderer& ren) {
    perf::ScopedPass profile("bg-total");
    // A full-opacity single-row hero hides almost the whole wall. Draw one flat
    // base behind it for the slight show-through, in every layout mode.
    if (m_heroCover) {
        drawHeroCoverBase(ren);
        return;
    }
    // The Wii U and Wii walls are the default look for those layouts. When the
    // user has a wallpaper or an animated gradient, use the normal background
    // stack so the chosen background keeps working there too. Dimmed grid
    // heroes draw above the wall in their own widget.
    const bool customBackground = hasCustomBackground();
    if (m_wiiHomeMode && !customBackground) {
        const float w = ren.layoutWidth();
        const float h = ren.layoutHeight();
        const float t = m_wiiAmbientTime;
        // Page slides and edge bumps use the LOD path: keep the wall and its
        // main light swath, drop the dot lattice and fine bands. The Wii wall
        // used to draw 340 tiny circles every frame, even during a slide.
        const bool lod = m_scrollActive || m_scrollLodLatched;
        // Wii Menu backdrop (matching the 4.3 home screen): a soft neutral
        // grey-white wall with a gentle centre light, faint brushed bands and
        // a cool blue-grey haze behind the bottom wave bar.
        ren.drawGradientRect({0.f, 0.f, w, h},
                             nxui::Color(0.972f, 0.972f, 0.975f, 1.f),
                             nxui::Color(0.925f, 0.932f, 0.944f, 1.f));
        // Slightly darker gutters, brighter centre.
        ren.drawGradientRectH({0.f, 0.f, w * 0.5f, h},
                              nxui::Color(0.78f, 0.80f, 0.83f, 0.07f),
                              nxui::Color(0.80f, 0.82f, 0.84f, 0.f));
        ren.drawGradientRectH({w * 0.5f, 0.f, w * 0.5f, h},
                              nxui::Color(0.80f, 0.82f, 0.84f, 0.f),
                              nxui::Color(0.78f, 0.80f, 0.83f, 0.07f));
        // Soft centre-top bloom and cool lower-left reflection, breathing
        // very slowly so the wall is never completely frozen.
        const float breathe = std::sin(t * 0.22f);
        ren.drawCircle({w * (0.50f + 0.008f * breathe), h * 0.12f},
                       w * (0.46f + 0.006f * breathe),
                       nxui::Color(1.f, 1.f, 1.f, 0.26f + 0.02f * breathe), 40);
        ren.drawCircle({w * 0.08f, h * 0.90f}, w * 0.36f,
                       nxui::Color(0.78f, 0.87f, 0.96f, 0.26f), 36);
        ren.drawCircle({w * 0.94f, h * 0.78f}, w * 0.30f,
                       nxui::Color(0.80f, 0.88f, 0.96f, 0.18f), 36);
        // Faint horizontal brushed gloss bands, like the Wii wall sheen.
        const int bandCount = lod ? 3 : 6;
        for (int i = 0; i < bandCount; ++i) {
            const float y = h * (0.035f + 0.155f * static_cast<float>(i));
            ren.drawGradientRect({0.f, y, w, 5.f},
                                 nxui::Color(1.f, 1.f, 1.f, 0.07f),
                                 nxui::Color(1.f, 1.f, 1.f, 0.f));
        }
        // One broad diagonal light swath from the lower left, drifting a few
        // pixels with the ambient clock.
        const float swath = w * 0.010f * std::sin(t * 0.10f);
        ren.drawLine({-w * 0.05f + swath, h * 1.05f}, {w * 0.62f + swath, -h * 0.05f},
                     nxui::Color(1.f, 1.f, 1.f, 0.11f), 150.f);
        if (!lod) {
            ren.drawLine({w * 0.22f - swath, h * 1.02f}, {w * 0.92f - swath, -h * 0.02f},
                         nxui::Color(1.f, 1.f, 1.f, 0.06f), 70.f);
            // Soft gloss sweep across the middle of the wall.
            const float sweep = w * (0.5f + 0.5f * std::sin(t * 0.16f));
            const float sweepW = w * 0.18f;
            const float sweepY = h * 0.36f;
            ren.drawGradientRectH({sweep - sweepW, sweepY, sweepW, 5.f},
                                  nxui::Color(1.f, 1.f, 1.f, 0.f),
                                  nxui::Color(1.f, 1.f, 1.f, 0.09f));
            ren.drawGradientRectH({sweep, sweepY, sweepW, 5.f},
                                  nxui::Color(1.f, 1.f, 1.f, 0.09f),
                                  nxui::Color(1.f, 1.f, 1.f, 0.f));
        }
        // Sparse Wii Menu dot lattice across the upper wall. Fewer dots and
        // skipped during scroll keeps the wall clean and cheap.
        if (!lod) {
            for (int row = 0; row < 5; ++row) {
                for (int col = 0; col < 20; ++col) {
                    const float dx = w * (0.022f + 0.049f * static_cast<float>(col));
                    const float dy = h * (0.068f + 0.105f * static_cast<float>(row));
                    if (dy > h * 0.58f) continue;
                    const float tw = 0.7f + 0.3f * std::sin(t * 0.7f
                        + static_cast<float>(row * 20 + col) * 0.45f);
                    ren.drawCircle({dx, dy}, 1.2f,
                                   nxui::Color(1.f, 1.f, 1.f, 0.05f * tw), 8);
                }
            }
        }
        // Top light bloom and cool haze under the bottom bar.
        ren.drawGradientRect({0.f, 0.f, w, h * 0.30f},
                             nxui::Color(1.f, 1.f, 1.f, 0.22f),
                             nxui::Color(1.f, 1.f, 1.f, 0.f));
        ren.drawGradientRect({0.f, h * 0.62f, w, h * 0.38f},
                             nxui::Color(0.72f, 0.78f, 0.86f, 0.f),
                             nxui::Color(0.62f, 0.70f, 0.80f, 0.34f));
        ren.flush();
        return;
    }
    if (m_wiiuHomeMode && !customBackground) {
        const float w = ren.layoutWidth();
        const float h = ren.layoutHeight();
        const float t = m_wiiAmbientTime;
        // Wii U HOME backdrop: pale grey-white wall with soft pale-green cool
        // tint, diagonal white light rays from the lower left and a bright
        // central pool behind the tile wall. No blue tiled pattern.
        ren.drawGradientRect({0.f, 0.f, w, h},
                             nxui::Color(0.895f, 0.915f, 0.900f, 1.f),
                             nxui::Color(0.800f, 0.838f, 0.818f, 1.f));
        ren.drawGradientRectH({0.f, 0.f, w, h},
                              nxui::Color(0.858f, 0.892f, 0.868f, 0.45f),
                              nxui::Color(0.842f, 0.864f, 0.858f, 0.25f));
        // Bright white pools behind the tile wall, drifting slowly so the
        // soft light feels alive without distracting from the icons.
        const float driftA = std::sin(t * 0.15f);
        const float driftB = std::cos(t * 0.11f);
        ren.drawCircle({w * (0.55f + 0.015f * driftA), h * 0.44f}, w * 0.42f,
                       nxui::Color(1.f, 1.f, 1.f, 0.30f), 40);
        ren.drawCircle({w * (0.62f - 0.012f * driftB), h * 0.36f}, w * 0.28f,
                       nxui::Color(1.f, 1.f, 1.f, 0.24f), 36);
        ren.drawCircle({w * 0.20f, h * (0.18f + 0.02f * driftB)}, w * 0.24f,
                       nxui::Color(1.f, 1.f, 1.f, 0.18f), 32);
        // Broad diagonal glossy light rays, strongest toward the left. They
        // sway a little with the ambient clock. The same set is drawn while
        // scrolling and at rest, so the white haze never changes in one frame.
        for (int i = 0; i < 4; ++i) {
            const float f = static_cast<float>(i);
            const float sway = 0.006f * std::sin(t * 0.09f + f * 0.9f);
            const float x0 = w * (-0.12f + 0.155f * f + sway);
            const float width = 46.f + 28.f * static_cast<float>(i % 3);
            const float alpha = (i < 3 ? 0.18f : 0.10f) * (1.f - 0.10f * f)
                * (0.92f + 0.08f * std::sin(t * 0.20f + f * 1.3f));
            ren.drawLine({x0, h * 1.08f}, {x0 + w * 0.52f, -h * 0.08f},
                         nxui::Color(1.f, 1.f, 1.f, alpha), width);
        }
        // Fine horizontal sheen near the top, constant in every state.
        for (int i = 0; i < 4; ++i) {
            const float y = h * (0.025f + 0.105f * static_cast<float>(i));
            ren.drawGradientRect({0.f, y, w, 5.f},
                                 nxui::Color(1.f, 1.f, 1.f, 0.075f),
                                 nxui::Color(1.f, 1.f, 1.f, 0.f));
        }
        ren.drawGradientRect({0.f, 0.f, w, h * 0.20f},
                             nxui::Color(1.f, 1.f, 1.f, 0.16f),
                             nxui::Color(1.f, 1.f, 1.f, 0.f));
        ren.drawGradientRect({0.f, h * 0.78f, w, h * 0.22f},
                             nxui::Color(0.55f, 0.62f, 0.60f, 0.f),
                             nxui::Color(0.50f, 0.58f, 0.56f, 0.16f));
        // Subtle side edge shading keeps the center airy.
        ren.drawGradientRectH({0.f, 0.f, w * 0.10f, h},
                              nxui::Color(0.64f, 0.70f, 0.68f, 0.16f),
                              nxui::Color(0.64f, 0.70f, 0.68f, 0.f));
        ren.drawGradientRectH({w * 0.90f, 0.f, w * 0.10f, h},
                              nxui::Color(0.64f, 0.70f, 0.68f, 0.f),
                              nxui::Color(0.64f, 0.70f, 0.68f, 0.14f));
        ren.flush();
        return;
    }
    // Keep the first fullscreen draw on the basic renderer path. The animated
    // gradient shader was attractive but fragile as the very first draw after a
    // menu applet launch: if shader constants or descriptor state are rejected
    // on-device, the whole tree can fail before the activity debug pass runs.
    // A batched gradient is cheaper, deterministic and visually close enough.
    // With the animated gradient on, a wallpaper would otherwise cover the
    // requested colours completely. Draw the wallpaper first and tint it with
    // the moving gradient so both stay visible; this is the only time the
    // gradient is painted above the wallpaper. Without animation, keep the
    // gradient behind it and skip the fill when an opaque one covers it.
    if (m_gradientAnimated && wallpaperVisible()) {
        drawWallpaper(ren, 1.f);
        drawBackgroundGradient(ren, m_opacity * 0.55f);
    } else {
        if (!backgroundCoversGradient())
            drawBackgroundGradient(ren, m_opacity);
        drawWallpaper(ren, 1.f);
    }

    // Specks live above the wallpaper (so they survive an opaque still) but
    // below the glass shapes, which keeps them reading as background dust.
    // A full-screen hero is opaque artwork: its dust is intentionally covered,
    // not suppressed for motion; it returns as soon as the hero does.
    if (!m_heroCover) {
        drawGradientSpecks(ren, m_opacity,
                           (m_rect.width > 1.f) ? m_rect.width : 1280.f,
                           (m_rect.height > 1.f) ? m_rect.height : 720.f);
    }

    // A full-screen hero covers the shapes entirely, so skip their draw too.
    if (!m_heroCover && m_shapesEnabled) {
        perf::ScopedPass shapesProfile("bg-shapes");
        for (const auto& s : m_shapes)
            drawShapeWithSymmetry(ren, s);
    }

    ren.flush();
}

void WaraWaraBackground::renderLetterboxOverlay(nxui::Renderer& ren, float opacityMul) {
    const float prev = m_opacity;
    m_opacity = prev * std::clamp(opacityMul, 0.f, 1.f);
    // Skip the opaque gradient so the blurred cover stays visible in the bars.
    // Letterbox bars deliberately use wallpaper and shapes only; specks are a
    // HOME-surface layer and return on the normal render path.
    drawWallpaper(ren, 0.55f);
    if (m_shapesEnabled) {
        for (const auto& s : m_shapes)
            drawShapeWithSymmetry(ren, s);
    }
    ren.flush();
    m_opacity = prev;
}

void WaraWaraBackground::renderShifted(nxui::Renderer& ren, float dy, float opacityMul,
                                       float scale) {
    const nxui::Rect savedRect = m_rect;
    const float prev = m_opacity;
    const float s = std::max(0.01f, scale);
    const float cx = savedRect.x + savedRect.width * 0.5f;
    const float cy = savedRect.y + savedRect.height * 0.5f;

    m_opacity = prev * std::clamp(opacityMul, 0.f, 1.f);
    // Scale around screen center, then apply curtain dy.
    m_rect.x = cx + (savedRect.x - cx) * s;
    m_rect.y = cy + (savedRect.y - cy) * s + dy;
    m_rect.width = savedRect.width * s;
    m_rect.height = savedRect.height * s;

    // Same cover shortcut as onRender: a full hero hides the gradient,
    // wallpaper, specks and shapes during the shifted transition too.
    if (m_heroCover) {
        drawHeroCoverBase(ren);
        m_opacity = prev;
        m_rect = savedRect;
        return;
    }

    m_savedShapePos.clear();
    m_savedShapeSize.clear();
    m_savedShapePos.reserve(m_shapes.size());
    m_savedShapeSize.reserve(m_shapes.size());
    for (auto& sh : m_shapes) {
        m_savedShapePos.push_back(sh.pos);
        m_savedShapeSize.push_back(sh.size);
        sh.pos.x = cx + (sh.pos.x - cx) * s;
        sh.pos.y = cy + (sh.pos.y - cy) * s + dy;
        sh.size *= s;
    }

    // Match onRender: an animated gradient must stay visible over a wallpaper.
    if (m_gradientAnimated && wallpaperVisible()) {
        drawWallpaper(ren, 1.f);
        drawBackgroundGradient(ren, m_opacity * 0.55f);
    } else {
        if (!backgroundCoversGradient())
            drawBackgroundGradient(ren, m_opacity);
        drawWallpaper(ren, 1.f);
    }
    if (!m_heroCover) {
        drawGradientSpecks(ren, m_opacity,
                           (m_rect.width > 1.f) ? m_rect.width : 1280.f,
                           (m_rect.height > 1.f) ? m_rect.height : 720.f);
    }
    if (m_shapesEnabled) {
        for (const auto& sh : m_shapes)
            drawShapeWithSymmetry(ren, sh);
    }
    ren.flush();

    for (size_t i = 0; i < m_shapes.size(); ++i) {
        m_shapes[i].pos = m_savedShapePos[i];
        m_shapes[i].size = m_savedShapeSize[i];
    }
    m_opacity = prev;
    m_rect = savedRect;
}

void WaraWaraBackground::drawShapeWithSymmetry(nxui::Renderer& ren, const Shape& s) const {
    drawGlassShape(ren, s);

    float left = m_rect.x;
    float top = m_rect.y;
    float width = (m_rect.width > 1.f) ? m_rect.width : 1280.f;
    float height = (m_rect.height > 1.f) ? m_rect.height : 720.f;

    auto mirrorHorizontal = [&](const Shape& source) {
        Shape mirrored = source;
        mirrored.pos.x = left + width - (source.pos.x - left);
        return mirrored;
    };

    auto mirrorVertical = [&](const Shape& source) {
        Shape mirrored = source;
        mirrored.pos.y = top + height - (source.pos.y - top);
        return mirrored;
    };

    if (m_config.symmetry == Symmetry::MirrorHorizontal || m_config.symmetry == Symmetry::Quad)
        drawGlassShape(ren, mirrorHorizontal(s));

    if (m_config.symmetry == Symmetry::MirrorVertical || m_config.symmetry == Symmetry::Quad)
        drawGlassShape(ren, mirrorVertical(s));

    if (m_config.symmetry == Symmetry::Quad)
        drawGlassShape(ren, mirrorVertical(mirrorHorizontal(s)));
}

void WaraWaraBackground::drawGlassShape(nxui::Renderer& ren, const Shape& s) const {
    float a = s.color.a * m_opacity;
    if (a < 0.003f) return;

    // Floating shapes wrap outside the screen and mirrored copies are drawn
    // independently, so cull each copy by its own bounds. The reach covers the
    // rotated silhouette (sqrt(2) * size) with a little slack.
    const float reach = s.size * 1.6f;
    if (s.pos.x + reach < m_rect.x || s.pos.x - reach > m_rect.right()
        || s.pos.y + reach < m_rect.y || s.pos.y - reach > m_rect.bottom())
        return;

    // Every glass layer shares the shape rotation. Compute it once here rather
    // than once per layer inside drawRoundedShape.
    float cs = 1.f, sn = 0.f;
    if (s.type != Circle) {
        cs = std::cos(s.rotation);
        sn = std::sin(s.rotation);
    }

    nxui::Color body = m_shapeColor.withAlpha(a);
    drawRoundedShape(ren, s, body, cs, sn);

    if (m_scrollActive || useDenseRenderMode(m_config, (int)m_shapes.size()))
        return;

    Shape highlight = s;
    highlight.pos.y -= s.size * 0.08f;
    highlight.size   = s.size * 0.85f;
    const float effectAlpha = m_config.opacity * m_opacity;
    nxui::Color hi = nxui::Color(1.f, 1.f, 1.f, kShapeHighlightAlpha * effectAlpha);
    drawRoundedShape(ren, highlight, hi, cs, sn);

    Shape edge = s;
    edge.size = s.size * 1.06f;
    const float edgeAlpha = (m_config.layout == Layout::Grid) ? kGridShapeEdgeAlpha : kFloatingShapeEdgeAlpha;
    nxui::Color edgeC = nxui::Color(1.f, 1.f, 1.f, edgeAlpha * effectAlpha);
    drawRoundedShape(ren, edge, edgeC, cs, sn);
}

void WaraWaraBackground::drawRoundedShape(nxui::Renderer& ren, const Shape& s,
                                          const nxui::Color& c,
                                          float cs, float sn) const {
    const float sz = s.size;

    auto rot = [&](float lx, float ly) -> nxui::Vec2 {
        return {s.pos.x + lx * cs - ly * sn,
                s.pos.y + lx * sn + ly * cs};
    };

    const float roundness = std::clamp(m_config.cornerRoundness, 0.f, 1.f);
    // At rest every shape layer is one atlas quad instead of a circle fan or
    // a twelve-triangle rounded-square corner fan. The same texture also holds
    // the specks, so shapes and dust share one batch. Motion keeps the cheap
    // geometry LOD, and an atlas failure falls through to the old paths.
    const bool shapeAtlasReady =
        !scrollLodActive() && m_spriteAtlas.ensure(ren, roundness);
    if (shapeAtlasReady) {
        BackgroundSpriteAtlas::Shape shape = BackgroundSpriteAtlas::Shape::Circle;
        switch (s.type) {
        case Circle: shape = BackgroundSpriteAtlas::Shape::Circle; break;
        case Triangle: shape = BackgroundSpriteAtlas::Shape::Triangle; break;
        case Square: shape = BackgroundSpriteAtlas::Shape::Square; break;
        case Diamond: shape = BackgroundSpriteAtlas::Shape::Diamond; break;
        case Hexagon: shape = BackgroundSpriteAtlas::Shape::Hexagon; break;
        default: return;
        }
        const float extent = (s.type == Square) ? sz * 0.707f : sz;
        nxui::Vec2 corners[4] = {
            rot(-extent, -extent), rot(extent, -extent),
            rot(extent, extent), rot(-extent, extent)};
        ren.drawTextureSubQuad(
            m_spriteAtlas.texture(),
            m_spriteAtlas.region(m_spriteAtlas.shapeTile(shape)),
            corners, c);
        return;
    }

    switch (s.type) {
    case Circle:
        ren.drawCircle(s.pos, sz, c, 12);
        break;
    case Triangle: {
        nxui::Vec2 p0 = rot(0,             -sz);
        nxui::Vec2 p1 = rot(-sz * 0.866f,   sz * 0.5f);
        nxui::Vec2 p2 = rot( sz * 0.866f,   sz * 0.5f);
        ren.drawTriangle(p0, p1, p2, c);
        break;
    }
    case Square: {
        float h = sz * 0.707f;
        // Scroll LOD: a rounded shape costs sixteen triangles per copy even
        // before symmetry. A plain quad is visually identical at motion speed
        // and keeps every shape on screen; the rounded corners return at rest.
        if (scrollLodActive()) {
            nxui::Vec2 p0 = rot(-h, -h);
            nxui::Vec2 p1 = rot( h, -h);
            nxui::Vec2 p2 = rot( h,  h);
            nxui::Vec2 p3 = rot(-h,  h);
            ren.drawTriangle(p0, p1, p2, c);
            ren.drawTriangle(p0, p2, p3, c);
            break;
        }
        if (roundness > 0.001f) {
            if (roundness != m_roundedUnitRoundness) {
                std::array<nxui::Vec2, kRoundedUnitCapacity> unit{};
                int unitCount = 0;
                const float radius = roundness;
                appendArcPoints(unit, unitCount,  1.f - radius, -1.f + radius, radius, -kHalfPi, 0.f,      3, true);
                appendArcPoints(unit, unitCount,  1.f - radius,  1.f - radius, radius,  0.f,      kHalfPi,  3, false);
                appendArcPoints(unit, unitCount, -1.f + radius,  1.f - radius, radius,  kHalfPi,  kPi,      3, false);
                appendArcPoints(unit, unitCount, -1.f + radius, -1.f + radius, radius,  kPi,      kPi * 1.5f, 3, false);
                m_roundedUnitPoints = unit;
                m_roundedUnitCount = unitCount;
                m_roundedUnitRoundness = roundness;
            }

            std::array<nxui::Vec2, kRoundedPointCapacity> points{};
            const int pointCount = m_roundedUnitCount;
            for (int i = 0; i < pointCount; ++i)
                points[i] = rot(m_roundedUnitPoints[(std::size_t)i].x * h,
                                m_roundedUnitPoints[(std::size_t)i].y * h);

            for (int i = 0; i < pointCount; ++i)
                ren.drawTriangle(s.pos, points[i], points[(i + 1) % pointCount], c);
            break;
        }

        nxui::Vec2 p0 = rot(-h, -h);
        nxui::Vec2 p1 = rot( h, -h);
        nxui::Vec2 p2 = rot( h,  h);
        nxui::Vec2 p3 = rot(-h,  h);
        ren.drawTriangle(p0, p1, p2, c);
        ren.drawTriangle(p0, p2, p3, c);
        break;
    }
    case Diamond: {
        nxui::Vec2 p0 = rot(0,            -sz);
        nxui::Vec2 p1 = rot( sz * 0.6f,    0);
        nxui::Vec2 p2 = rot(0,             sz);
        nxui::Vec2 p3 = rot(-sz * 0.6f,    0);
        ren.drawTriangle(p0, p1, p2, c);
        ren.drawTriangle(p0, p2, p3, c);
        break;
    }
    case Hexagon: {
        constexpr int N = 6;
        // Unit hexagon vertices never change; only rotation and size do.
        static const std::array<nxui::Vec2, N> kUnit = [] {
            std::array<nxui::Vec2, N> out{};
            constexpr float step = 6.2831853f / N;
            for (int i = 0; i < N; ++i)
                out[(std::size_t)i] = {std::cos(step * i), std::sin(step * i)};
            return out;
        }();
        nxui::Vec2 pts[N];
        for (int i = 0; i < N; ++i)
            pts[i] = rot(kUnit[(std::size_t)i].x * sz, kUnit[(std::size_t)i].y * sz);
        for (int i = 1; i < N - 1; ++i)
            ren.drawTriangle(pts[0], pts[i], pts[i + 1], c);
        break;
    }
    default: break;
    }
}
