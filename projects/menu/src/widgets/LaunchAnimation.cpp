#include "LaunchAnimation.hpp"
#include <nxui/core/Renderer.hpp>
#include <algorithm>
#include <cmath>

namespace {

float easeOutQuint(float t) {
    t = std::clamp(t, 0.f, 1.f);
    const float inv = 1.f - t;
    return 1.f - inv * inv * inv * inv * inv;
}

float easeInOutQuint(float t) {
    t = std::clamp(t, 0.f, 1.f);
    if (t < 0.5f)
        return 16.f * t * t * t * t * t;
    const float inv = -2.f * t + 2.f;
    return 1.f - inv * inv * inv * inv * inv * 0.5f;
}

float smoothStep01(float t) {
    t = std::clamp(t, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

nxui::Rect centeredCoverSource(const nxui::Texture& texture,
                               const nxui::Rect& destination) {
    const float sourceWidth = static_cast<float>(texture.width());
    const float sourceHeight = static_cast<float>(texture.height());
    if (sourceWidth <= 0.f || sourceHeight <= 0.f ||
        destination.width <= 0.f || destination.height <= 0.f)
        return {0.f, 0.f, sourceWidth, sourceHeight};

    const float sourceAspect = sourceWidth / sourceHeight;
    const float targetAspect = destination.width / destination.height;
    if (sourceAspect > targetAspect) {
        const float croppedWidth = sourceHeight * targetAspect;
        return {(sourceWidth - croppedWidth) * 0.5f, 0.f,
                croppedWidth, sourceHeight};
    }
    const float croppedHeight = sourceWidth / targetAspect;
    return {0.f, (sourceHeight - croppedHeight) * 0.5f,
            sourceWidth, croppedHeight};
}

nxui::Rect posterFrameInTile(const nxui::Rect& tile) {
    // Match single-row poster cells: 2:3, centered inside the source tile.
    constexpr float kPosterAspect = 2.f / 3.f;
    if (tile.width <= 1.f || tile.height <= 1.f)
        return tile;
    float w = tile.width;
    float h = w / kPosterAspect;
    if (h > tile.height) {
        h = tile.height;
        w = h * kPosterAspect;
    }
    return {tile.x + (tile.width - w) * 0.5f,
            tile.y + (tile.height - h) * 0.5f, w, h};
}

} // namespace


void LaunchAnimation::start(const nxui::Rect& from, const nxui::Texture* tex, float cornerRadius,
                            const nxui::Color& panelColor, const nxui::Color& borderColor,
                            uint64_t titleId, AccountUid uid,
                            LaunchCallback onLaunch, nxui::VoidCallback onDone,
                            bool preservePosterAspect)
{
    m_from         = preservePosterAspect ? posterFrameInTile(from) : from;
    m_tex          = tex;
    m_cornerRadius = cornerRadius;
    m_panelColor   = panelColor;
    m_borderColor  = borderColor;
    m_titleId      = titleId;
    m_uid          = uid;
    m_onLaunch     = std::move(onLaunch);
    m_onDone       = std::move(onDone);
    m_timer        = 0.f;
    m_playing      = true;
    m_resume       = false;
    m_launched     = false;
    m_doneCalled   = false;
    m_postLaunchHold = false;

    // Keep the source aspect (square icons stay square; posters stay 2:3).
    // Posters get a larger zoom so they can cover the clock and title caption.
    const bool poster = preservePosterAspect
        || m_from.height > m_from.width * 1.15f;
    const bool portrait = m_canvasH > m_canvasW + 0.5f;
    const float maxW = m_canvasW * (portrait ? (poster ? 0.72f : 0.62f)
                                             : (poster ? 0.42f : 0.55f));
    const float maxH = m_canvasH * (portrait ? (poster ? 0.48f : 0.42f)
                                             : (poster ? 0.92f : 0.72f));
    const float amount = intensity();
    const float fromCenterX = m_from.x + m_from.width * 0.5f;
    const float fromCenterY = m_from.y + m_from.height * 0.5f;
    // At 0% every style ends where it started, so the motion slider is honest:
    // it scales both the size change and the travel toward the centre.
    float centerX = fromCenterX + (m_canvasW * 0.5f - fromCenterX) * amount;
    float centerY = fromCenterY + (m_canvasH * 0.5f - fromCenterY) * amount;
    float tw = 0.f;
    float th = 0.f;

    if (m_style == static_cast<int>(Style::Fade)) {
        // Fade grows only a hair in place. The dissolve, not a large zoom, is
        // the transition, so a tile near the edge does not lunge off-screen.
        tw = std::max(1.f, m_from.width) * (1.f + 0.07f * amount);
        th = std::max(1.f, m_from.height) * (1.f + 0.07f * amount);
        centerX = fromCenterX;
        centerY = fromCenterY;
    } else if (m_style == static_cast<int>(Style::Slide)) {
        // Slide travels to the centre at its own size, then dissolves. Keeping
        // the tile compact is what distinguishes it from the existing zoom.
        tw = std::max(1.f, m_from.width) * (1.f + 0.10f * amount);
        th = std::max(1.f, m_from.height) * (1.f + 0.10f * amount);
    } else if (m_style == static_cast<int>(Style::Pulse)) {
        // Pulse lands at a moderate size and breathes there, with expanding
        // rings carrying the energy instead of a full-screen zoom.
        tw = std::max(1.f, m_from.width) * (1.f + 0.34f * amount);
        th = std::max(1.f, m_from.height) * (1.f + 0.34f * amount);
    } else {
        const float baseZoom = poster ? 2.55f : 1.8f;
        const float zoomScale = 1.f + (baseZoom - 1.f) * amount;
        tw = std::max(1.f, m_from.width) * zoomScale;
        th = std::max(1.f, m_from.height) * zoomScale;
    }

    const float rawFit = std::min(1.f, std::min(maxW / tw, maxH / th));
    // At 0% do not let the max-size fit pull a large tile toward the centre.
    const float fit = 1.f + (rawFit - 1.f) * amount;
    tw *= fit;
    th *= fit;
    const float targetX = std::clamp(centerX - tw * 0.5f, 0.f,
                                     std::max(0.f, m_canvasW - tw));
    const float targetY = std::clamp(centerY - th * 0.5f, 0.f,
                                     std::max(0.f, m_canvasH - th));
    m_target = {targetX, targetY, tw, th};
}

void LaunchAnimation::startResume(nxui::VoidCallback onDone) {
    m_from = {};
    m_target = {};
    m_tex = nullptr;
    m_titleId = 0;
    m_uid = {};
    m_onLaunch = {};
    m_onDone = std::move(onDone);
    m_timer = 0.f;
    m_playing = true;
    m_resume = true;
    m_launched = false;
    m_doneCalled = false;
    m_postLaunchHold = false;
}

void LaunchAnimation::onUpdate(float dt) {
    if (!m_playing) return;
    m_timer += dt;

    if (m_resume) {
        if (m_timer >= kResumeTotalDur) {
            if (!m_doneCalled) {
                m_doneCalled = true;
                if (m_onDone)
                    m_onDone();
                m_postLaunchHold = true;
            }
            // Keep black briefly after the resume command, then ease the
            // remaining black away if the applet has not taken over yet. A
            // hard stop at full opacity was the visible snap on slow returns.
            if (!m_postLaunchHold ||
                m_timer >= kResumeTotalDur + kResumePostHold + kResumeFadeOut)
                m_playing = false;
        }
        return;
    }

    if (m_timer >= totalDur()) {
        // Restore the menu-owned layer before handing off to the foreground.
        // The black cover still hides it, and a launch that never switches
        // foreground cannot leave HOME hidden.
        if (!m_doneCalled) {
            m_doneCalled = true;
            if (m_onDone) {
                m_onDone();
                m_postLaunchHold = true;
            }
        }
        if (!m_launched) {
            m_launched = true;
            if (m_titleId != 0 && m_onLaunch) {
                m_onLaunch(m_titleId, m_uid);
                m_postLaunchHold = true;
            }
        }
        if (!m_postLaunchHold ||
            m_timer >= totalDur() + kPostLaunchBlackHold + kPostBlackFade) {
            m_playing = false;
        }
    }
}

void LaunchAnimation::onRender(nxui::Renderer& ren) {
    if (!m_playing) return;

    if (m_resume) {
        float alpha = 1.f;
        if (m_timer < kResumeFadeDur) {
            alpha = smoothStep01(m_timer / kResumeFadeDur);
        } else if (m_timer > kResumeTotalDur + kResumePostHold) {
            const float out = (m_timer - kResumeTotalDur - kResumePostHold) /
                              kResumeFadeOut;
            alpha = 1.f - smoothStep01(out);
        }
        ren.drawRect({0, 0, m_canvasW, m_canvasH}, nxui::Color(0, 0, 0, alpha));
        return;
    }

    float t = m_timer;
    const float zoomDuration = zoomDur();
    const float holdDuration = holdDur();
    const float fadeDuration = fadeDur();
    const float iconDuration = iconEnd();
    const float amount = intensity();
    const bool fadeStyle = m_style == static_cast<int>(Style::Fade);
    const bool slideStyle = m_style == static_cast<int>(Style::Slide);
    const bool pulseStyle = m_style == static_cast<int>(Style::Pulse);
    const float dimBase = fadeStyle ? 0.30f : 0.44f;
    const float dimFloor = dimBase + 0.14f * amount;

    if (t >= iconDuration) {
        const float bt = (t - iconDuration) / kBlackDur;
        // Start the black hand-off at the dim level the tile dissolved over
        // and ease both ends; a linear ramp began with an abrupt velocity
        // change even though its first value was continuous.
        float blackAlpha = dimFloor +
            (1.f - dimFloor) * smoothStep01(bt);
        // Hold full black before easing it away. The fade only becomes visible
        // if the foreground hand-off is slower than the hold or fails.
        const float fadeStart = totalDur() + kPostLaunchBlackHold;
        if (t > fadeStart) {
            const float out = (t - fadeStart) / kPostBlackFade;
            blackAlpha *= 1.f - smoothStep01(out);
        }
        ren.drawRect({0, 0, m_canvasW, m_canvasH}, nxui::Color(0, 0, 0, blackAlpha));
        return;
    }

    const float zoomT = std::min(t / zoomDuration, 1.f);
    // Zoom and pulse have their own snap; fade and slide use a symmetric ease
    // so the hand-off into the hold feels deliberate rather than abrupt.
    const float ez = (fadeStyle || slideStyle)
        ? easeInOutQuint(zoomT)
        : easeOutQuint(zoomT);

    const float x = m_from.x + (m_target.x - m_from.x) * ez;
    const float y = m_from.y + (m_target.y - m_from.y) * ez;
    const float w = m_from.width  + (m_target.width  - m_from.width)  * ez;
    const float h = m_from.height + (m_target.height - m_from.height) * ez;
    float cr = m_cornerRadius * (1.f + 0.3f * ez * amount);

    float pulseScale = 1.f;
    if (t > zoomDuration && t < zoomDuration + holdDuration) {
        const float pt = (t - zoomDuration) / holdDuration;
        const float pulseAmount = pulseStyle ? 0.055f : (slideStyle ? 0.018f : 0.035f);
        pulseScale = 1.f + pulseAmount * amount * std::sin(pt * 3.14159f * 2.f);
    }

    float fadeAlpha = 1.f;
    if (t > zoomDuration + holdDuration) {
        const float ft = (t - zoomDuration - holdDuration) / fadeDuration;
        // Smoothstep has zero velocity at both ends, so the dissolve eases
        // out of the hold instead of starting with a visible jolt.
        fadeAlpha = 1.f - smoothStep01(ft);
    }

    const float pw = w * pulseScale;
    const float ph = h * pulseScale;
    const float px = x + (w - pw) * 0.5f;
    const float py = y + (h - ph) * 0.5f;
    const nxui::Rect animRect = {px, py, pw, ph};

    // Slide leaves a faint short trail behind its direction of travel; Pulse
    // sends two soft rings outward during the hold. Both are deliberately low
    // contrast so the icon stays the subject.
    if (slideStyle && amount > 0.001f && ez < 0.999f) {
        const float dx = (m_target.x - m_from.x) * ez;
        const float dy = (m_target.y - m_from.y) * ez;
        // Fade the trail in and out across the travel. Drawing it at a fixed
        // alpha made it pop on at the first frame and disappear at the end.
        const float trailFade = std::sin(ez * 3.14159265f) * fadeAlpha * 0.12f;
        const nxui::Rect trail = {animRect.x - dx * 0.07f,
                                  animRect.y - dy * 0.07f,
                                  animRect.width * 1.02f,
                                  animRect.height * 1.02f};
        ren.drawRoundedRect(trail,
            m_panelColor.withAlpha(m_panelColor.a * trailFade),
            cr + 2.f);
    }

    if (pulseStyle && amount > 0.001f) {
        // Spread the rings across the whole visible transition, including the
        // dissolve, so they are already at zero opacity when the black cover
        // takes over instead of being cut off mid-ring.
        const float ringT = std::clamp(t / std::max(0.001f, iconDuration),
                                       0.f, 1.f);
        for (int ring = 0; ring < 2; ++ring) {
            const float phase = std::clamp(ringT - static_cast<float>(ring) * 0.22f,
                                           0.f, 1.f);
            if (phase <= 0.f || phase >= 0.999f)
                continue;
            const float ringScale = 1.f +
                (0.10f + 0.24f * amount) * phase;
            const float rw = animRect.width * ringScale;
            const float rh = animRect.height * ringScale;
            const nxui::Rect ringRect = {animRect.x + (animRect.width - rw) * 0.5f,
                                         animRect.y + (animRect.height - rh) * 0.5f,
                                         rw, rh};
            // A full-strength ring appearing at phase 0 was the visible pop.
            // The sine envelope starts and ends at zero while still peaking
            // early enough to carry the pulse.
            const float ringAlpha = std::sin(phase * 3.14159265f) *
                                    0.30f * fadeAlpha;
            ren.drawRoundedRectOutline(ringRect,
                m_borderColor.withAlpha(m_borderColor.a * ringAlpha),
                cr + 6.f * phase, 1.5f);
        }
    }

    // Keep the backdrop at its plateau while the tile dissolves; the black
    // hand-off then continues from exactly this value instead of resetting.
    const float dimAlpha = dimFloor * ez;
    ren.drawRect({0, 0, m_canvasW, m_canvasH}, nxui::Color(0, 0, 0, dimAlpha));

    // A soft drop shadow and restrained outer glow lift the tile off the dim
    // backdrop. Both fade in with the transition and scale with the motion
    // amount, so 0% stays a flat, simple dissolve with no halo on the first
    // frame.
    const float glowPad = 2.f + 9.f * amount;
    const float shadowDrop = (5.f + 10.f * amount) * ez;
    const float depthAlpha = amount * ez * fadeAlpha;
    ren.drawRoundedRect(
        {animRect.x + 1.5f, animRect.y + shadowDrop, animRect.width,
         animRect.height},
        nxui::Color(0.f, 0.f, 0.f, 0.22f * depthAlpha), cr);
    const nxui::Rect glowRect = {animRect.x - glowPad, animRect.y - glowPad,
                                 animRect.width + glowPad * 2.f,
                                 animRect.height + glowPad * 2.f};
    ren.drawRoundedRect(glowRect,
        m_borderColor.withAlpha(m_borderColor.a * 0.055f * depthAlpha),
        cr + glowPad);
    ren.drawRoundedRectOutline(glowRect,
        m_borderColor.withAlpha(m_borderColor.a * 0.12f * depthAlpha),
        cr + glowPad, 2.f);

    nxui::Color body = m_panelColor.withAlpha(m_panelColor.a * fadeAlpha);
    ren.drawRoundedRect(animRect, body, cr);

    nxui::Rect shine = {animRect.x, animRect.y, animRect.width, animRect.height * 0.4f};
    ren.drawRoundedRect(shine, nxui::Color(1, 1, 1, 0.06f * fadeAlpha), cr);

    nxui::Color border = m_borderColor.withAlpha(m_borderColor.a * fadeAlpha);
    ren.drawRoundedRectOutline(animRect, border, cr, 1.f);

    if (m_tex && m_tex->valid()) {
        nxui::Rect texRect = animRect.shrunk(8.f);
        // Cover-fit like GlossyIcon posters — never stretch into the frame.
        ren.drawTextureSubRounded(
            m_tex, centeredCoverSource(*m_tex, texRect), texRect, cr - 4.f,
            nxui::Color::white().withAlpha(fadeAlpha));
    }
}
