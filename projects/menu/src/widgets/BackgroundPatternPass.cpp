#include "BackgroundPatternPass.hpp"

#include "core/DebugLog.hpp"
#include "core/FrameProfiler.hpp"

#include <algorithm>
#include <cmath>

void BackgroundPatternPass::invalidate() {
    m_cache.valid = false;
}

void BackgroundPatternPass::update(float dt) {
    m_refreshSec = std::min(1.f, m_refreshSec + std::max(0.f, dt));
}

bool BackgroundPatternPass::matches(const Params& p, std::uint64_t epoch) const {
    constexpr float kPosEpsilon = 0.01f;
    // phase is deliberately absent: it changes every frame and the refresh
    // timer decides when the target is re-rendered. Everything else baked into
    // the target must match, including the main backdrop and the aspect, so a
    // long overlay hold cannot show a stale colour or shape.
    return epoch != 0 && m_cache.valid &&
           m_cache.epoch == epoch &&
           m_cache.style == p.style &&
           m_cache.colorCount == p.colorCount &&
           std::abs(m_cache.alpha - p.alpha) <= 0.001f &&
           std::abs(m_cache.keyAlpha - p.keyAlpha) <= 0.001f &&
           std::abs(m_cache.scale - p.scale) <= 0.0001f &&
           std::abs(m_cache.detail - p.detail) <= 0.0001f &&
           std::abs(m_cache.closeness - p.closeness) <= 0.0001f &&
           std::abs(m_cache.variation - p.variation) <= 0.0001f &&
           std::abs(m_cache.width - p.width) <= 0.5f &&
           std::abs(m_cache.height - p.height) <= 0.5f &&
           std::abs(m_cache.backdrop.r - p.backdrop.r) <= 0.001f &&
           std::abs(m_cache.backdrop.g - p.backdrop.g) <= 0.001f &&
           std::abs(m_cache.backdrop.b - p.backdrop.b) <= 0.001f &&
           std::abs(m_cache.backdrop.a - p.backdrop.a) <= 0.001f &&
           std::abs(m_cache.rect.x - p.rect.x) <= kPosEpsilon &&
           std::abs(m_cache.rect.y - p.rect.y) <= kPosEpsilon &&
           std::abs(m_cache.rect.width - p.rect.width) <= kPosEpsilon &&
           std::abs(m_cache.rect.height - p.rect.height) <= kPosEpsilon;
}

void BackgroundPatternPass::draw(nxui::Renderer& ren, const Params& p) {
#ifdef NXUI_BACKEND_DEKO3D
    if (!p.palette)
        return;

    const bool cacheMatches = matches(p, ren.patternEpoch());
    // Carousel motion refreshes slower than rest instead of freezing: the
    // gradient keeps moving, and the low-res pass costs less during the
    // carousel than it does on an idle frame. Overlay scrolling holds instead.
    const float refresh = p.scrolling ? kScrollRefreshInterval : kRefreshInterval;
    const bool cacheFresh = m_refreshSec < refresh;
    ++m_decisions;
    if (cacheMatches && (p.hold || cacheFresh)) {
        ++m_hits;
        perf::ScopedPass cacheProfile("bg-pattern-cache");
        ren.drawPatternTargetCover(m_cache.target);
    } else {
        ++m_renders;
        perf::ScopedPass renderProfile("bg-pattern-render");
        // FsUniforms.extra is the shader's std140 block: five palette vec4s
        // occupy [0..19], then scale, colour count, width and height at
        // [20..23], the low-resolution key-light alpha at [24], the per-style
        // detail, closeness and variation at [25..27], and the main colour
        // plus its strength at [28..31] (uBackdrop).
        nxui::FsUniforms fs{};
        fs.useTexture = 0;
        fs.param1 = p.phase;
        fs.param2 = static_cast<float>(p.style);
        fs.param3 = p.alpha;
        const int paletteCount = std::clamp(
            p.colorCount, 0, switchu::ui::kGradientColorSlots);
        for (int slot = 0; slot < paletteCount; ++slot) {
            const nxui::Color& c = p.palette[slot];
            fs.extra[slot * 4 + 0] = c.r;
            fs.extra[slot * 4 + 1] = c.g;
            fs.extra[slot * 4 + 2] = c.b;
            fs.extra[slot * 4 + 3] = 1.f;
        }
        fs.extra[20] = p.scale;
        fs.extra[21] = static_cast<float>(p.colorCount);
        fs.extra[22] = p.width;
        fs.extra[23] = p.height;
        fs.extra[24] = p.keyAlpha;
        fs.extra[25] = p.detail;
        fs.extra[26] = p.closeness;
        fs.extra[27] = p.variation;
        fs.extra[28] = p.backdrop.r;
        fs.extra[29] = p.backdrop.g;
        fs.extra[30] = p.backdrop.b;
        fs.extra[31] = p.backdrop.a;

        const int target = ren.beginPatternTarget(kRenderScale);
        ren.useShader(nxui::ShaderProgram::Gradient);
        ren.pushFsUniforms(fs);
        ren.drawRect(p.rect, nxui::Color::white());
        ren.useShader(nxui::ShaderProgram::Basic);
        if (target >= 0) {
            ren.endPatternTarget();
            ren.drawPatternTargetCover(target);
            m_refreshSec = 0.f;
            m_cache.target = target;
            m_cache.valid = true;
            m_cache.rect = p.rect;
            m_cache.alpha = p.alpha;
            m_cache.keyAlpha = p.keyAlpha;
            m_cache.scale = p.scale;
            m_cache.detail = p.detail;
            m_cache.closeness = p.closeness;
            m_cache.variation = p.variation;
            m_cache.width = p.width;
            m_cache.height = p.height;
            m_cache.style = p.style;
            m_cache.colorCount = p.colorCount;
            m_cache.backdrop = p.backdrop;
            m_cache.epoch = ren.patternEpoch();
        } else {
            // Direct full-resolution fallback; do not composite an older target.
            m_cache.valid = false;
        }
    }

    if (m_decisions >= 1200) {
        DebugLog::log("[background] pattern cache hits=%u renders=%u hit_rate=%u%%",
                      m_hits, m_renders,
                      (m_hits * 100u) / m_decisions);
        m_decisions = 0;
        m_hits = 0;
        m_renders = 0;
    }

    const int styleIndex = p.style;
    if (styleIndex >= 0 &&
        styleIndex < static_cast<int>(switchu::ui::kGradientStyleCount)
        && !m_styleLogged[static_cast<std::size_t>(styleIndex)]) {
        m_styleLogged[static_cast<std::size_t>(styleIndex)] = true;
        DebugLog::log("[background] gradient shader style=%d verts=%u draws=%u",
                      styleIndex, ren.vertexCount(), ren.drawCallCount());
    }
#else
    (void)ren;
    (void)p;
#endif
}
