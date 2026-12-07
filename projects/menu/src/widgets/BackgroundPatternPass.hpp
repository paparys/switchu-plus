#pragma once

#include <nxui/core/Renderer.hpp>
#include <nxui/core/Types.hpp>

#include "ui/GradientStyle.hpp"

#include <array>
#include <cstdint>

// Owns the animated-gradient target, its 15 Hz idle / 10 Hz carousel freshness
// window and the pattern-cache policy. Overlay scrolls hold the matching
// target instead of refreshing. Keeping this out of WaraWaraBackground makes
// the render-scale/composite contract one component instead of a set of
// constants duplicated in the widget.
class BackgroundPatternPass {
public:
    struct Params {
        int style = 0;
        int colorCount = 0;
        float alpha = 0.f;
        float keyAlpha = 0.f;
        float scale = 1.f;
        float detail = 1.f;
        // 0.25..2.0: higher packs the mode's features closer together.
        float closeness = 1.f;
        // 0.0..2.0: 0 is regular, 1 the tuned look, 2 exaggerated.
        float variation = 1.f;
        float phase = 0.f;
        nxui::Rect rect{};
        float width = 1280.f;
        float height = 720.f;
        // Carousel motion: refresh at the slower carousel cadence rather than
        // reusing the target unchanged, so the pattern keeps moving.
        bool scrolling = false;
        // Overlay scrolling: reuse the matching target and keep the field
        // frozen behind the panel.
        bool hold = false;
        // Explicit main background colour; alpha is how much it covers the
        // accent field (0 keeps the animated palette key light).
        nxui::Color backdrop {};
        const nxui::Color* palette = nullptr;
    };

    void invalidate();
    void update(float dt);
    void draw(nxui::Renderer& ren, const Params& params);

private:
    static constexpr float kRefreshInterval = 1.f / 15.f;
    static constexpr float kScrollRefreshInterval = 1.f / 10.f;
    static constexpr float kRenderScale = 0.45f;

    struct Cache {
        int target = -1;
        bool valid = false;
        nxui::Rect rect{};
        float alpha = 0.f;
        float keyAlpha = 0.f;
        float scale = 1.f;
        float detail = 1.f;
        float closeness = 1.f;
        float variation = 1.f;
        float width = 0.f;
        float height = 0.f;
        int style = -1;
        int colorCount = 0;
        nxui::Color backdrop{};
        std::uint64_t epoch = 0;
    };

    bool matches(const Params& p, std::uint64_t epoch) const;
    float m_refreshSec = 0.f;
    std::uint32_t m_decisions = 0;
    std::uint32_t m_hits = 0;
    std::uint32_t m_renders = 0;
    mutable Cache m_cache{};
    std::array<bool, switchu::ui::kGradientStyleCount> m_styleLogged{};
};
