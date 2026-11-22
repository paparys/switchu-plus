#pragma once

#include <nxui/core/Renderer.hpp>
#include <nxui/core/Types.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace switchu::ui::highlight {

// The accent selected in Settings is shared by every focus ring in the UI.
// Keeping it here means new cursors pick up the gradient without each screen
// having to copy the config into its own widget.
struct Style {
    bool enabled = false;
    nxui::Color a {0.f, 0.75f, 1.f, 1.f};
    nxui::Color b {0.65f, 0.40f, 1.f, 1.f};
    float thicknessPx = 3.f;
};

inline Style& style() {
    static Style s;
    return s;
}

inline void configure(bool enabled, const nxui::Color& a, const nxui::Color& b,
                      float thicknessPx) {
    Style& s = style();
    s.enabled = enabled;
    s.a = a;
    s.b = b;
    s.thicknessPx = std::clamp(thicknessPx, 1.f, 8.f);
}

inline bool gradientEnabled() {
    return style().enabled;
}

inline float thicknessPx() {
    return style().thicknessPx;
}

inline nxui::Color colorAt(float t, float alpha) {
    const Style& s = style();
    const float wave = 0.5f - 0.5f * std::cos(t * 6.28318530718f);
    return {
        s.a.r + (s.b.r - s.a.r) * wave,
        s.a.g + (s.b.g - s.a.g) * wave,
        s.a.b + (s.b.b - s.a.b) * wave,
        std::clamp(alpha, 0.f, 1.f)
    };
}

inline nxui::Vec2 roundedRectPoint(const nxui::Rect& r, float radius, float t) {
    const float cr = std::max(0.001f,
        std::clamp(radius, 0.f, std::min(r.width, r.height) * 0.5f));
    const float top = std::max(0.f, r.width - cr * 2.f);
    const float side = std::max(0.f, r.height - cr * 2.f);
    const float arc = cr * 1.57079632679f;
    const float total = top * 2.f + side * 2.f + arc * 4.f;
    if (total <= 0.001f)
        return {r.x + r.width * 0.5f, r.y + r.height * 0.5f};

    float d = std::clamp(t, 0.f, 1.f) * total;
    if (d < top)
        return {r.x + cr + d, r.y};
    d -= top;
    if (d < arc) {
        const float a = -1.57079632679f + d / cr;
        return {r.x + r.width - cr + std::cos(a) * cr,
                r.y + cr + std::sin(a) * cr};
    }
    d -= arc;
    if (d < side)
        return {r.x + r.width, r.y + cr + d};
    d -= side;
    if (d < arc) {
        const float a = d / cr;
        return {r.x + r.width - cr + std::cos(a) * cr,
                r.y + r.height - cr + std::sin(a) * cr};
    }
    d -= arc;
    if (d < top)
        return {r.x + r.width - cr - d, r.y + r.height};
    d -= top;
    if (d < arc) {
        const float a = 1.57079632679f + d / cr;
        return {r.x + cr + std::cos(a) * cr,
                r.y + r.height - cr + std::sin(a) * cr};
    }
    d -= arc;
    if (d < side)
        return {r.x, r.y + r.height - cr - d};
    d -= side;
    const float a = 3.14159265359f + d / cr;
    return {r.x + cr + std::cos(a) * cr,
            r.y + cr + std::sin(a) * cr};
}

inline nxui::Vec2 roundedRectNormal(const nxui::Rect& r, float radius, float t) {
    constexpr float kEpsilon = 0.0008f;
    float before = t - kEpsilon;
    float after = t + kEpsilon;
    if (before < 0.f)
        before += 1.f;
    if (after >= 1.f)
        after -= 1.f;
    const nxui::Vec2 d = roundedRectPoint(r, radius, after) -
                         roundedRectPoint(r, radius, before);
    const float length = std::sqrt(d.x * d.x + d.y * d.y);
    if (length <= 0.00001f)
        return {0.f, -1.f};
    // The ring travels clockwise, so the outward normal is (dy, -dx).
    return {d.y / length, -d.x / length};
}

inline nxui::Color withAlpha(const nxui::Color& c, float alpha) {
    return {c.r, c.g, c.b, std::clamp(alpha, 0.f, 1.f)};
}

inline void drawGradientTriangle(nxui::Renderer& ren,
                                 const nxui::Vec2& p0, const nxui::Vec2& p1,
                                 const nxui::Vec2& p2, const nxui::Color& c0,
                                 const nxui::Color& c1, const nxui::Color& c2) {
    ren.drawGradientTriangle(p0, p1, p2, c0, c1, c2);
}

inline void drawGradientRing(nxui::Renderer& ren, const nxui::Rect& rect,
                             float radius, float alpha, float thicknessPx,
                             const nxui::Color& a, const nxui::Color& b,
                             float time) {
    if (alpha <= 0.001f || rect.width <= 1.f || rect.height <= 1.f ||
        thicknessPx <= 0.f)
        return;

    const float pulse = 0.94f + 0.06f * std::sin(time * 2.4f);
    const float thickness = std::clamp(
        thicknessPx * pulse, 1.f,
        std::max(1.f, std::min(rect.width, rect.height) * 0.25f));
    const float rad = std::clamp(radius, 0.f, std::min(rect.width, rect.height) * 0.5f);
    const float phase = std::fmod(time * 0.32f, 1.f);

    // Corner-aware tessellation. Uniform arc-length sampling spent only about
    // four of the old 96 points on a 24 px corner, so a settled ring showed a
    // chopped facet at every corner. Each corner now gets a budget from its own
    // sagitta (well under a pixel), each straight run is subdivided just enough
    // for the two-colour sweep, and t is the fraction of the already-walked
    // perimeter so the gradient stays continuous across every joint.
    struct RingPoint { nxui::Vec2 pos; nxui::Vec2 normal; float t; };
    constexpr int kMaxRingPoints = 448;
    std::array<RingPoint, kMaxRingPoints> points {};
    int pointCount = 0;
    const float w = rect.width;
    const float h = rect.height;
    const float topLen = std::max(0.f, w - rad * 2.f);
    const float sideLen = std::max(0.f, h - rad * 2.f);
    const int nCorner = std::clamp(
        static_cast<int>(std::ceil(2.2f * std::sqrt(std::max(rad, 0.0001f)))), 6, 48);
    const int nTop = std::clamp(static_cast<int>(std::ceil(topLen / 22.f)), 2, 40);
    const int nSide = std::clamp(static_cast<int>(std::ceil(sideLen / 22.f)), 2, 40);
    const auto push = [&](const nxui::Vec2& p, const nxui::Vec2& n) {
        if (pointCount < kMaxRingPoints) {
            points[(std::size_t)pointCount].pos = p;
            points[(std::size_t)pointCount].normal = n;
            ++pointCount;
        }
    };
    const auto arc = [&](float cx, float cy, float a0, float a1, int n) {
        for (int i = 0; i < n; ++i) {
            const float ang = a0 + (a1 - a0) *
                (static_cast<float>(i) / static_cast<float>(n));
            const nxui::Vec2 nrm {std::cos(ang), std::sin(ang)};
            push({cx + nrm.x * rad, cy + nrm.y * rad}, nrm);
        }
    };
    constexpr float kHalfPi = 1.57079632679f;
    // Clockwise from the top-left joint: edge, corner, edge, corner, ...
    for (int i = 0; i < nTop; ++i)
        push({rect.x + rad + topLen * (static_cast<float>(i) / static_cast<float>(nTop)),
              rect.y}, {0.f, -1.f});
    arc(rect.x + w - rad, rect.y + rad, -kHalfPi, 0.f, nCorner);
    for (int i = 0; i < nSide; ++i)
        push({rect.right(),
              rect.y + rad + sideLen * (static_cast<float>(i) / static_cast<float>(nSide))},
             {1.f, 0.f});
    arc(rect.x + w - rad, rect.y + h - rad, 0.f, kHalfPi, nCorner);
    for (int i = 0; i < nTop; ++i)
        push({rect.right() - rad - topLen * (static_cast<float>(i) / static_cast<float>(nTop)),
              rect.bottom()}, {0.f, 1.f});
    arc(rect.x + rad, rect.y + h - rad, kHalfPi, 2.f * kHalfPi, nCorner);
    for (int i = 0; i < nSide; ++i)
        push({rect.x,
              rect.bottom() - rad - sideLen * (static_cast<float>(i) / static_cast<float>(nSide))},
             {-1.f, 0.f});
    arc(rect.x + rad, rect.y + rad, 2.f * kHalfPi, 3.f * kHalfPi, nCorner);
    if (pointCount < 8)
        return;
    const auto segLength = [&](int i) {
        const nxui::Vec2& p0 = points[(std::size_t)i].pos;
        const nxui::Vec2& p1 = points[(std::size_t)((i + 1) % pointCount)].pos;
        const float dx = p1.x - p0.x;
        const float dy = p1.y - p0.y;
        return std::sqrt(dx * dx + dy * dy);
    };
    float perimeter = 0.f;
    for (int i = 0; i < pointCount; ++i)
        perimeter += segLength(i);
    if (perimeter <= 0.001f)
        return;
    float walked = 0.f;
    for (int i = 0; i < pointCount; ++i) {
        points[(std::size_t)i].t = walked / perimeter;
        walked += segLength(i);
    }

    const auto vertex = [&](int i, float offset) {
        const RingPoint& p = points[(std::size_t)i];
        return p.pos + p.normal * offset;
    };
    const auto color = [&](int i, float vertexAlpha) {
        const float t = points[(std::size_t)i].t + phase;
        const float wave = 0.5f - 0.5f * std::cos(t * 6.28318530718f);
        return nxui::Color {
            a.r + (b.r - a.r) * wave,
            a.g + (b.g - a.g) * wave,
            a.b + (b.b - a.b) * wave,
            std::clamp(vertexAlpha, 0.f, 1.f)
        };
    };

    // Ribbon edges share endpoints, so the ring has no butt-cap gaps around
    // corners. One-pixel alpha feathers on both sides keep the silhouette soft.
    const auto ribbon = [&](float outerOffset, float innerOffset,
                            float outerAlpha, float innerAlpha) {
        for (int i = 0; i < pointCount; ++i) {
            const int next = (i + 1) % pointCount;
            const nxui::Vec2 v00 = vertex(i, outerOffset);
            const nxui::Vec2 v10 = vertex(next, outerOffset);
            const nxui::Vec2 v11 = vertex(next, innerOffset);
            const nxui::Vec2 v01 = vertex(i, innerOffset);
            const nxui::Color c00 = color(i, outerAlpha);
            const nxui::Color c10 = color(next, outerAlpha);
            const nxui::Color c11 = color(next, innerAlpha);
            const nxui::Color c01 = color(i, innerAlpha);
            drawGradientTriangle(ren, v00, v10, v11, c00, c10, c11);
            drawGradientTriangle(ren, v00, v11, v01, c00, c11, c01);
        }
    };

    ribbon(1.f, 0.f, 0.f, alpha);
    ribbon(-thickness, -thickness - 1.f, alpha, 0.f);
    ribbon(0.f, -thickness, alpha, alpha);
}

inline void drawGradientRing(nxui::Renderer& ren, const nxui::Rect& rect,
                             float radius, float alpha, float time) {
    const Style& s = style();
    if (!s.enabled)
        return;
    drawGradientRing(ren, rect, radius, alpha, s.thicknessPx, s.a, s.b, time);
}

} // namespace switchu::ui::highlight
