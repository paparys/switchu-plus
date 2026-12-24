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
        m_velX = m_velY = 0.f;
        m_hadPrev = false;
        m_wasTravelling = false;
        m_landingPulse = 0.f;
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
        m_velX = m_velY = 0.f;
        m_hadPrev = false;
        m_wasTravelling = false;
        m_landingPulse = 0.f;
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
    if (!m_initialized) {
        m_hadPrev = false;
        return;
    }
    const float cx = m_x.value() + m_w.value() * 0.5f;
    const float cy = m_y.value() + m_h.value() * 0.5f;
    if (m_hadPrev && dt > 0.0005f) {
        const float instX = std::clamp((cx - m_prevCx) / dt, -8000.f, 8000.f);
        const float instY = std::clamp((cy - m_prevCy) / dt, -8000.f, 8000.f);
        const float blend = 1.f - std::exp(-dt / 0.04f);
        m_velX += (instX - m_velX) * blend;
        m_velY += (instY - m_velY) * blend;
    }
    m_prevCx = cx;
    m_prevCy = cy;
    m_hadPrev = true;

    const bool travelling = m_x.animating() || m_y.animating()
        || m_w.animating() || m_h.animating() || m_cornerRadius.animating();
    if (travelling) {
        m_wasTravelling = true;
    } else if (m_wasTravelling) {
        m_wasTravelling = false;
        if (!m_instantMotion) {
            m_velX = 0.f;
            m_velY = 0.f;
            m_landingPulse = 1.f;
        }
    }
    if (m_landingPulse > 0.f)
        m_landingPulse = std::max(0.f, m_landingPulse - dt / 0.26f);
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

    // Travel echo: two faint copies of the ring trail behind a fast move so
    // the cursor reads as motion, not as a cut. Speed comes from the cursor's
    // own movement, so a held direction keeps the echo and a stop drops it.
    const float speed = std::sqrt(m_velX * m_velX + m_velY * m_velY);
    const float ux = speed > 0.001f ? m_velX / speed : 0.f;
    const float uy = speed > 0.001f ? m_velY / speed : 0.f;
    // Soft stretch along the direction of travel. The ring grows a couple of
    // pixels on its leading sides while it moves and relaxes as it lands, so a
    // fast run of steps reads as momentum instead of a rigid box sliding.
    const float stretch = (speed > 120.f && !m_instantMotion)
        ? std::clamp(speed / 2600.f, 0.f, 1.f) * 2.4f : 0.f;
    if (stretch > 0.01f) {
        r.x -= std::abs(ux) * stretch * 0.5f;
        r.width += std::abs(ux) * stretch;
        r.y -= std::abs(uy) * stretch * 0.5f;
        r.height += std::abs(uy) * stretch;
    }
    if (speed > 160.f && !m_instantMotion && m_opacity > 0.01f) {
        const float echoFade = std::clamp(speed / 2000.f, 0.f, 1.f) * m_opacity;
        const nxui::Rect echo1{r.x - ux * 9.f, r.y - uy * 9.f, r.width, r.height};
        const nxui::Rect echo2{r.x - ux * 17.f, r.y - uy * 17.f, r.width, r.height};
        ren.drawRoundedRectOutline(echo1, ringColor.withAlpha(0.15f * echoFade),
                                   cr, stroke * 0.80f);
        ren.drawRoundedRectOutline(echo2, ringColor.withAlpha(0.07f * echoFade),
                                   cr, stroke * 0.65f);
    }

    float wave = std::sin(m_time * m_waveSpeed) * 0.5f + 0.5f;
    // The pace of the glow stays subtle. Settings turns the shared gradient
    // off, so the solid ring reads as a clean console outline.
    const float innerAlpha =
        (0.82f + 0.14f * wave + 0.12f * m_landingPulse) * m_opacity;

    // Settle pulse: one ring expands and fades when the cursor lands, so each
    // navigation step ends with a small, satisfying stop.
    const float expansion = m_tightFit ? 0.f : switchu::ui::chrome::kFocusExpansion;
    if (m_landingPulse > 0.001f) {
        const float prog = 1.f - m_landingPulse;
        const float ease = 1.f - std::pow(1.f - prog, 3.f);
        const float spread = 3.f + 15.f * ease;
        ren.drawRoundedRectOutline(
            r.expanded(expansion + spread),
            ringColor.withAlpha(0.34f * m_landingPulse * m_landingPulse * m_opacity),
            cr + expansion + spread,
            std::max(1.4f, stroke * 0.72f));
    }

    if (arrival > 0.01f) {
        ren.drawRoundedRectOutline(
            r.expanded(expansion + 7.f * arrival),
            ringColor.withAlpha(0.28f * arrival * m_opacity),
            cr + expansion + 7.f * arrival, 2.f);
    }
    const float glowSpread = m_tightFit ? 1.5f : switchu::ui::chrome::kFocusGlowSpread;
    ren.drawRoundedRectOutline(r.expanded(glowSpread),
                               ringColor.withAlpha(switchu::ui::chrome::kFocusGlowAlpha
                                                  * (0.55f + 0.45f * wave) * m_opacity),
                               cr + glowSpread,
                               stroke + (m_tightFit ? 1.f : 2.f));
    const nxui::Rect ringRect = r.expanded(expansion);
    const float ringRadius = cr + expansion;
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
