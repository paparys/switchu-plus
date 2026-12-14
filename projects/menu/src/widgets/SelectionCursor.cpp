#include "SelectionCursor.hpp"
#include "../ui/ChromeTokens.hpp"
#include "../ui/FocusHighlight.hpp"
#include <nxui/core/Renderer.hpp>
#include <algorithm>
#include <cmath>

SelectionCursor::SelectionCursor() {
    m_x.setImmediate(0); m_y.setImmediate(0);
    m_w.setImmediate(0); m_h.setImmediate(0);
    m_cornerRadius.setImmediate(18.f);
}

void SelectionCursor::setInstantMotion(bool instant) {
    m_instantMotion = instant;
    if (!instant || !m_initialized)
        return;

    // Switching modes while the cursor is already travelling should take
    // effect immediately, rather than waiting for the next focus change.
    m_x.setImmediate(m_x.target());
    m_y.setImmediate(m_y.target());
    m_w.setImmediate(m_w.target());
    m_h.setImmediate(m_h.target());
    m_cornerRadius.setImmediate(m_cornerRadius.target());
    m_teleportPulse = 1.f;
}

void SelectionCursor::setMotionPaused(bool paused) {
    if (paused == m_motionPaused)
        return;
    if (paused && m_initialized) {
        // Tweens live on AnimationManager (not onUpdate) — kill in-flight
        // translates so leave-splash / freeze cannot bake a mid-journey ring.
        m_x.setImmediate(m_x.value());
        m_y.setImmediate(m_y.value());
        m_w.setImmediate(m_w.value());
        m_h.setImmediate(m_h.value());
        m_cornerRadius.setImmediate(m_cornerRadius.value());
    }
    m_motionPaused = paused;
}

float SelectionCursor::computeAdaptiveDuration(const nxui::Rect& target,
                                               float targetCornerRadius,
                                               float baseDuration) const {
    float sx = m_x.value();
    float sy = m_y.value();
    float sw = std::max(1.f, m_w.value());
    float sh = std::max(1.f, m_h.value());
    float sr = m_cornerRadius.value();

    float sourceCx = sx + sw * 0.5f;
    float sourceCy = sy + sh * 0.5f;
    float targetCx = target.x + target.width * 0.5f;
    float targetCy = target.y + target.height * 0.5f;

    float dx = targetCx - sourceCx;
    float dy = targetCy - sourceCy;
    float distance = std::sqrt(dx * dx + dy * dy);

    float sourceDiag = std::sqrt(sw * sw + sh * sh);
    float targetW = std::max(1.f, target.width);
    float targetH = std::max(1.f, target.height);
    float targetDiag = std::sqrt(targetW * targetW + targetH * targetH);

    float sizeDelta = std::abs(targetDiag - sourceDiag) / std::max(1.f, sourceDiag);

    float sourceAspect = sw / sh;
    float targetAspect = targetW / targetH;
    float aspectDelta = std::abs(targetAspect - sourceAspect) / std::max(0.35f, sourceAspect);

    float radiusNorm = std::max(4.f, std::max(std::abs(sr), std::abs(targetCornerRadius)));
    float radiusDelta = std::abs(targetCornerRadius - sr) / radiusNorm;

    // A tile-to-tile step should stay close to the base duration; only long
    // jumps (page corners, grid -> wide poster) earn extra time. The old 2.8x
    // cap let the ring trail more than half a second behind focus.
    float distFactor = std::clamp(distance / 420.f, 0.f, 1.5f);
    float deformFactor = std::clamp(sizeDelta + aspectDelta + radiusDelta, 0.f, 1.2f);

    float scale = 1.f + distFactor * 0.35f + deformFactor * 0.22f;
    float adaptive = baseDuration * scale;

    return std::clamp(adaptive, baseDuration, baseDuration * 1.85f);
}

void SelectionCursor::moveTo(const nxui::Rect& target, float duration) {
    if (!m_initialized) {
        m_x.setImmediate(target.x);
        m_y.setImmediate(target.y);
        m_w.setImmediate(target.width);
        m_h.setImmediate(target.height);
        m_initialized = true;
        return;
    }
    constexpr float eps = 0.5f;
    if (std::abs(m_x.target() - target.x) < eps &&
        std::abs(m_y.target() - target.y) < eps &&
        std::abs(m_w.target() - target.width) < eps &&
        std::abs(m_h.target() - target.height) < eps)
        return;
    if (m_instantMotion || m_motionPaused || duration <= 0.f) {
        m_x.setImmediate(target.x);
        m_y.setImmediate(target.y);
        m_w.setImmediate(target.width);
        m_h.setImmediate(target.height);
        m_teleportPulse = 1.f;
        return;
    }
    const float adaptiveDuration = motion::scaled(
        computeAdaptiveDuration(target, m_cornerRadius.value(), duration), m_motionStyle);
    float (*curve)(float) = motion::ease(m_motionStyle);
    m_x.set(target.x, adaptiveDuration, curve);
    m_y.set(target.y, adaptiveDuration, curve);
    m_w.set(target.width, adaptiveDuration, curve);
    m_h.set(target.height, adaptiveDuration, curve);
}

void SelectionCursor::moveTo(const nxui::Rect& target, float cornerRadius, float duration) {
    if (!m_initialized) {
        m_x.setImmediate(target.x);
        m_y.setImmediate(target.y);
        m_w.setImmediate(target.width);
        m_h.setImmediate(target.height);
        m_cornerRadius.setImmediate(cornerRadius);
        m_initialized = true;
        return;
    }
    constexpr float eps = 0.5f;
    if (std::abs(m_x.target() - target.x) < eps &&
        std::abs(m_y.target() - target.y) < eps &&
        std::abs(m_w.target() - target.width) < eps &&
        std::abs(m_h.target() - target.height) < eps &&
        std::abs(m_cornerRadius.target() - cornerRadius) < eps)
        return;
    if (m_instantMotion || m_motionPaused || duration <= 0.f) {
        m_x.setImmediate(target.x);
        m_y.setImmediate(target.y);
        m_w.setImmediate(target.width);
        m_h.setImmediate(target.height);
        m_cornerRadius.setImmediate(cornerRadius);
        m_teleportPulse = 1.f;
        return;
    }
    const float adaptiveDuration = motion::scaled(
        computeAdaptiveDuration(target, cornerRadius, duration), m_motionStyle);
    float (*curve)(float) = motion::ease(m_motionStyle);
    m_x.set(target.x, adaptiveDuration, curve);
    m_y.set(target.y, adaptiveDuration, curve);
    m_w.set(target.width, adaptiveDuration, curve);
    m_h.set(target.height, adaptiveDuration, curve);
    m_cornerRadius.set(cornerRadius, adaptiveDuration, curve);
}

nxui::Rect SelectionCursor::currentRect() const {
    return nxui::Rect{
        std::roundf(m_x.value()),
        std::roundf(m_y.value()),
        std::roundf(m_w.value()),
        std::roundf(m_h.value())
    };
}

void SelectionCursor::onUpdate(float dt) {
    if (m_motionPaused)
        return;
    m_time += dt;
    m_teleportPulse = std::max(0.f, m_teleportPulse - dt / 0.18f);
}

void SelectionCursor::onRender(nxui::Renderer& ren) {
    if (!m_initialized || m_opacity <= 0.01f) return;

    float x = m_x.value(), y = m_y.value();
    float w = m_w.value(), h = m_h.value();
    if (w < 1.f || h < 1.f) return;

    const float arrival = m_teleportPulse * (2.f - m_teleportPulse);
    // Target rect is the card itself. Rings only expand outward — same geometry
    // as GlossyIcon's green suspended outline — so posters are never inset.
    nxui::Rect r = nxui::Rect{x, y, w, h};
    float cr = m_cornerRadius.value();
    if (arrival > 0.01f) {
        r = r.expanded(4.f * arrival);
        cr += 4.f * arrival;
    }

    const bool sharedGradient = m_useSharedGradient
        && switchu::ui::highlight::gradientEnabled();
    const bool gradient = m_gradient || sharedGradient;
    const nxui::Color gradientA = sharedGradient
        ? switchu::ui::highlight::style().a : m_gradientA;
    const nxui::Color gradientB = sharedGradient
        ? switchu::ui::highlight::style().b : m_gradientB;
    const float stroke = sharedGradient
        ? switchu::ui::highlight::thicknessPx() : m_borderWidth;
    const nxui::Color ringColor = gradient ? gradientA : m_color;

    float wave = std::sin(m_time * m_waveSpeed) * 0.5f + 0.5f;
    // The pace of the glow stays subtle. Settings turns the shared gradient
    // off, so the solid ring reads as a clean console outline.
    const float innerAlpha = (0.82f + 0.14f * wave) * m_opacity;

    if (arrival > 0.01f) {
        ren.drawRoundedRectOutline(
            r.expanded(7.f * arrival),
            ringColor.withAlpha(0.28f * arrival * m_opacity),
            cr + 7.f * arrival, 2.f);
    }
    ren.drawRoundedRectOutline(r.expanded(switchu::ui::chrome::kFocusGlowSpread),
                               ringColor.withAlpha(switchu::ui::chrome::kFocusGlowAlpha
                                                  * (0.55f + 0.45f * wave) * m_opacity),
                               cr + switchu::ui::chrome::kFocusGlowSpread,
                               stroke + 2.f);
    const nxui::Rect ringRect = r.expanded(switchu::ui::chrome::kFocusExpansion);
    const float ringRadius = cr + switchu::ui::chrome::kFocusExpansion;
    if (!gradient) {
        ren.drawRoundedRectOutline(ringRect, ringColor.withAlpha(innerAlpha),
                                   ringRadius, stroke);
        return;
    }

    // One continuous ribbon around the rounded silhouette. Shared vertices
    // close every corner instead of leaving the butt-capped seams that the old
    // per-segment line ring showed at larger stroke widths.
    switchu::ui::highlight::drawGradientRing(
        ren, ringRect, ringRadius, innerAlpha, stroke, gradientA, gradientB, m_time);
}
