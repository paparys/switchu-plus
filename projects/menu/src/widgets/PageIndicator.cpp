#include "PageIndicator.hpp"
#include <nxui/core/Renderer.hpp>
#include <algorithm>
#include <cmath>

PageIndicator::PageIndicator() {
    setPadding(10.f, 18.f, 10.f, 18.f);
    // Flat capsule: the dot track still draws over the panel fill and rim, but
    // the plate must not sample the scene on every HOME frame.
}

void PageIndicator::setPageCount(int total) {
    int clampedTotal = std::max(1, total);
    if (clampedTotal == m_total && m_geometryReady) return;

    m_total = clampedTotal;
    m_current = std::clamp(m_current, 0, m_total - 1);
    updateGeometryFromContent();
}

void PageIndicator::setCurrentPage(int page) {
    int clamped = std::clamp(page, 0, std::max(0, m_total - 1));
    if (clamped == m_current) return;
    m_prevPage = m_current;
    m_current = clamped;
    m_popT = 0.f;
    if (!m_geometryReady)
        m_slide.setImmediate(static_cast<float>(clamped));
    else
        m_slide.set(static_cast<float>(clamped), 0.24f, nxui::Easing::outBack);
}

void PageIndicator::placeOnCanvas(float canvasWidth, float y) {
    m_layoutWidth = std::max(1.f, canvasWidth);
    m_rect.y = y;
    // Width/height come from sizeToFit; force a re-fit even when page count
    // is unchanged (orientation cycling used to leave a full-strip pill).
    m_geometryReady = false;
    updateGeometryFromContent();
}

void PageIndicator::onUpdate(float dt) {
    m_slide.update(dt);
    if (m_popT < kDotPopDuration)
        m_popT = std::min(kDotPopDuration, m_popT + dt);
}

void PageIndicator::updateGeometryFromContent() {
    if (m_rect.width > 0.f)
        m_layoutWidth = std::max(m_layoutWidth, m_rect.width);

    float topY = m_rect.y;
    sizeToFit();
    setCornerRadius(m_rect.height * 0.5f);
    m_rect.x = (m_layoutWidth - m_rect.width) * 0.5f;
    m_rect.y = topY;
    m_geometryReady = true;
}

void PageIndicator::onContentRender(nxui::Renderer& ren) {
    nxui::Rect cr = contentRect();
    if (m_total <= 1) return;

    // One capsule, not a row of dots: a low track with a single bright pill that
    // slides to the active page. Stretching a pill reads as a position on a line
    // rather than as N unrelated pips, and it cannot go out of sync with the
    // page slide because it is driven by the same page index.
    constexpr float kSegW = 18.f;
    constexpr float kGap  = 6.f;
    constexpr float kH    = 6.f;

    const float trackW = m_total * kSegW + (m_total - 1) * kGap;
    const float x0 = cr.x + (cr.width - trackW) * 0.5f;
    const float top = cr.y + cr.height * 0.5f - kH * 0.5f;
    const float op = m_opacity;

    nxui::Color inactive = m_theme ? m_theme->pageIndicator
                                   : nxui::Color(1.f, 1.f, 1.f, 0.35f);
    nxui::Color active   = m_hasActiveColor
        ? m_activeColor
        : (m_theme ? m_theme->pageIndicatorActive
                   : nxui::Color(1.f, 1.f, 1.f, 0.95f));

    ren.drawRoundedRect({x0, top, trackW, kH},
                        inactive.withAlpha(inactive.a * 0.55f * op), kH * 0.5f);

    const float slot = kSegW + kGap;
    const float pos = std::clamp(m_slide.value(), 0.f, static_cast<float>(m_total - 1));
    const float px = x0 + pos * slot;
    // Newly active pill swells and throws one soft ring, echoing the page slide.
    float popProgress = 1.f;
    if (m_popT < kDotPopDuration)
        popProgress = std::clamp(m_popT / kDotPopDuration, 0.f, 1.f);
    // Trailing comet: the previous slot follows the active pill and fades as
    // the pop settles, so a page change still reads as travel after the slide.
    if (m_prevPage != m_current && popProgress < 1.f) {
        const float progress = 1.f - popProgress;
        const float ease = 1.f - (1.f - progress) * (1.f - progress);
        const float ghostPos = static_cast<float>(m_prevPage)
            + (pos - static_cast<float>(m_prevPage)) * ease;
        const float remain = (1.f - progress) * (1.f - progress);
        ren.drawRoundedRect({x0 + ghostPos * slot, top, kSegW, kH},
                            active.withAlpha(std::min(active.a, 0.30f) * remain * op),
                            kH * 0.5f);
    }
    const float swell = std::sin(popProgress * 3.14159265f) * 0.55f;
    const float activeW = kSegW * (1.f + swell);
    ren.drawRoundedRect({px + (kSegW - activeW) * 0.5f, top, activeW, kH},
                        active.withAlpha(active.a * op), kH * 0.5f);
    if (popProgress < 1.f) {
        const float glow = std::sin(popProgress * 3.14159265f);
        const float pad = 2.f + 3.f * popProgress;
        ren.drawRoundedRectOutline(
            {px - pad, top - pad, kSegW + pad * 2.f, kH + pad * 2.f},
            active.withAlpha(active.a * 0.32f * glow * op),
            (kH + pad * 2.f) * 0.5f, 1.4f);
    }
}

nxui::Vec2 PageIndicator::computeContentSize() const {
    if (m_total <= 1) return {0.f, 0.f};
    constexpr float kSegW = 18.f;
    constexpr float kGap  = 6.f;
    constexpr float kH    = 6.f;
    return {m_total * kSegW + (m_total - 1) * kGap, kH};
}
