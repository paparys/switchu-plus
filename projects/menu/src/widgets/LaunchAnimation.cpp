#include "LaunchAnimation.hpp"
#include "CartridgeDraw.hpp"
#include <nxui/core/Renderer.hpp>
#include <nxui/core/Font.hpp>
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
    const bool cartridgeFlip = m_style == static_cast<int>(Style::CartridgeFlip);
    const bool cartridgeInsert = m_style == static_cast<int>(Style::CartridgeInsert);
    const bool cartridgeStyle = cartridgeFlip || cartridgeInsert;
    // Cartridge styles start on the exact card rect the HOME tile drew, so
    // the hand-off picks up without a jump.
    m_from         = cartridgeStyle
        ? switchu::cart::fitRect(from)
        : (preservePosterAspect ? posterFrameInTile(from) : from);
    m_tex          = tex;
    m_cornerRadius = cartridgeStyle ? switchu::cart::shellRadiusFor(m_from)
                                    : cornerRadius;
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
    m_clickFired   = false;
    m_doneCalled   = false;
    m_postLaunchHold = false;

    // Keep the source aspect (square icons stay square; posters stay 2:3).
    // Posters get a larger zoom so they can cover the clock and title caption.
    const bool poster = !cartridgeStyle
        && (preservePosterAspect || m_from.height > m_from.width * 1.15f);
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

    if (cartridgeStyle) {
        // A small zoom toward the centre; the card then turns over (flip) or
        // flies to the console slot (insert). Insert draws its own scene.
        tw = std::max(1.f, m_from.width) * (1.f + 0.85f * amount);
        th = std::max(1.f, m_from.height) * (1.f + 0.85f * amount);
    } else if (m_style == static_cast<int>(Style::Fade)) {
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
    m_clickFired = false;
    m_doneCalled = false;
    m_postLaunchHold = false;
}

void LaunchAnimation::onUpdate(float dt) {
    if (!m_playing) return;
    m_timer += dt;

    if (!m_resume && m_style == static_cast<int>(Style::CartridgeInsert)
        && !m_clickFired && m_timer >= cartridgeClickTime()) {
        m_clickFired = true;
        if (m_onCartridgeClick)
            m_onCartridgeClick();
    }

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
    const bool cartridgeFlip = m_style == static_cast<int>(Style::CartridgeFlip);
    const bool cartridgeInsert = m_style == static_cast<int>(Style::CartridgeInsert);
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

    if (cartridgeInsert) {
        renderCartridgeInsert(ren, t);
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

    // Cartridge Flip turns around the vertical axis: width follows
    // |cos(angle)| and the back shows once the card passes edge-on. Shadow,
    // glow and the card all use the same squashed rect so nothing stays
    // full-width at edge-on frames.
    float cartridgeXScale = 1.f;
    bool cartridgeBack = false;
    if (cartridgeFlip) {
        const float flipStart = zoomDuration * 0.55f;
        const float flipEnd = zoomDuration + holdDuration * 0.90f;
        const float flipRaw = std::clamp(
            (t - flipStart) / std::max(0.001f, flipEnd - flipStart), 0.f, 1.f);
        const float flipT = easeInOutQuint(flipRaw);
        const float cosA = std::cos(flipT * 3.14159265f);
        cartridgeXScale = std::max(0.02f, std::abs(cosA));
        cartridgeBack = cosA < 0.f;
    }
    const nxui::Rect faceRect = cartridgeFlip
        ? switchu::cart::squashX(animRect, cartridgeXScale) : animRect;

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
        {faceRect.x + 1.5f, faceRect.y + shadowDrop, faceRect.width,
         faceRect.height},
        nxui::Color(0.f, 0.f, 0.f, 0.22f * depthAlpha), cr);
    const nxui::Rect glowRect = {faceRect.x - glowPad, faceRect.y - glowPad,
                                 faceRect.width + glowPad * 2.f,
                                 faceRect.height + glowPad * 2.f};
    ren.drawRoundedRect(glowRect,
        m_borderColor.withAlpha(m_borderColor.a * 0.055f * depthAlpha),
        cr + glowPad);
    ren.drawRoundedRectOutline(glowRect,
        m_borderColor.withAlpha(m_borderColor.a * 0.12f * depthAlpha),
        cr + glowPad, 2.f);

    if (cartridgeFlip) {
        // Edge-on frames sit in shadow, like a card turning under a light.
        const float shade = 1.f - 0.32f * (1.f - cartridgeXScale);
        const float alpha = fadeAlpha * shade;
        switchu::cart::drawCartridge(ren, animRect, cartridgeBack, m_tex, m_font,
                                     m_titleId, alpha, false, cartridgeXScale);
        return;
    }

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

namespace {

float easeInOutCubic(float t) {
    t = std::clamp(t, 0.f, 1.f);
    if (t < 0.5f)
        return 4.f * t * t * t;
    const float u = -2.f * t + 2.f;
    return 1.f - u * u * u * 0.5f;
}

// Out-back with a configurable overshoot. Small values pop and settle without
// reading as a cartoon bounce.
float easeOutBackSoft(float t, float c1) {
    t = std::clamp(t, 0.f, 1.f);
    const float c3 = c1 + 1.f;
    const float u = t - 1.f;
    return 1.f + c3 * u * u * u + c1 * u * u;
}

// Shared geometry between the console drawing and the card path. Sizes follow
// Nintendo's published specs: 239 x 102 mm with Joy-Con attached (2.343) and
// a 6.2 inch 16:9 screen. The animation shows the console straight from the
// front, like the reference photo: no top edge and no perspective face.
constexpr float kInsertAspect = 2.343f;
constexpr float kInsertJoyWFrac = 0.138f;
constexpr float kInsertSlotXFrac = 0.80f;
constexpr float kInsertCardHFrac = 0.40f;
// Screen opening measured from the reference console render.
constexpr float kInsertScreenTopFrac = 0.1208f;
constexpr float kInsertScreenBottomFrac = 0.1083f;
// Tablet top rim sits slightly below the Joy-Con shoulders in that render;
// the card slot opening and card clip line follow it.
constexpr float kInsertTabletTopFrac = 0.017f;

struct InsertConsoleGeom {
    float joyW = 0.f;
    float tabX = 0.f;
    float tabW = 0.f;
    float cardW = 0.f;
    float slotCx = 0.f;
    float slotW = 0.f;
    float slotH = 0.f;
    float mouthY = 0.f;
};

inline InsertConsoleGeom insertConsoleGeom(float x, float y, float w, float h) {
    InsertConsoleGeom g;
    g.joyW = w * kInsertJoyWFrac;
    g.tabX = x + g.joyW;
    g.tabW = w - g.joyW * 2.f;
    const float cardH = h * kInsertCardHFrac;
    g.cardW = cardH * switchu::cart::kAspect;
    g.slotCx = g.tabX + g.tabW * kInsertSlotXFrac;
    g.slotW = g.cardW * 1.16f;
    g.slotH = std::max(2.f, h * 0.024f);
    // Clip line just inside the tablet top lip, so the card slides behind it.
    g.mouthY = y + h * kInsertTabletTopFrac + g.slotH * 0.30f;
    return g;
}

// Front-facing handheld console matching the reference: red Joy-Con on both
// sides, black tablet bezel, dark screen with the Switch lockup that hands off
// to the inserted game's icon, and the card slot on the top-right rim.
void drawSwitchConsoleVector(nxui::Renderer& ren, float x, float y, float w, float h,
                             float alpha, const nxui::Texture* tex, float screenOn,
                             float flash, float iconScale, float iconAlpha,
                             nxui::Font* font) {
    if (alpha <= 0.001f || w < 4.f || h < 4.f)
        return;
    auto C = [alpha](float r, float g, float b, float a) {
        return nxui::Color(r, g, b, std::clamp(a * alpha, 0.f, 1.f));
    };

    const float joyW = w * kInsertJoyWFrac;
    const float tabX = x + joyW;
    const float tabW = w - joyW * 2.f;
    const float outerR = joyW * 0.46f;
    const InsertConsoleGeom geom = insertConsoleGeom(x, y, w, h);
    const float rx = x + w - joyW;

    const nxui::Color joyBody = C(1.f, 0.235f, 0.157f, 1.f);      // #FF3C28
    const nxui::Color joyBtn = C(0.118f, 0.039f, 0.039f, 1.f);    // #1E0A0A

    // Joy-Con bodies, both red as in the reference photo.
    ren.drawRoundedRect({x, y, joyW + h * 0.012f, h}, joyBody, outerR);
    ren.drawRoundedRect({rx - h * 0.012f, y, joyW + h * 0.012f, h}, joyBody, outerR);
    auto drawJoyShade = [&](float jx) {
        ren.drawRoundedRect({jx + joyW * 0.055f, y + h * 0.015f,
                             joyW * 0.890f, h * 0.300f},
                            C(1.f, 1.f, 1.f, 0.070f), outerR * 0.80f);
        ren.drawRoundedRect({jx + joyW * 0.050f, y + h * 0.800f,
                             joyW * 0.900f, h * 0.170f},
                            C(0.f, 0.f, 0.f, 0.080f), outerR * 0.80f);
        ren.drawRoundedRectOutline({jx, y, joyW, h},
                                   C(0.f, 0.f, 0.f, 0.22f), outerR, 1.f);
    };
    drawJoyShade(x);
    drawJoyShade(rx);

    // Tablet front: black glass with a thin rim light and dark rails.
    const nxui::Rect tab{tabX - h * 0.006f, y, tabW + h * 0.012f, h};
    ren.drawRoundedRect(tab, C(0.055f, 0.058f, 0.065f, 1.f), h * 0.052f);
    ren.drawRoundedRectOutline(tab.shrunk(0.75f), C(1.f, 1.f, 1.f, 0.075f),
                               h * 0.052f, 1.f);
    ren.drawRect({tabX - h * 0.004f, y + h * 0.026f, h * 0.006f,
                  h * 0.948f}, C(0.f, 0.f, 0.f, 0.55f));
    ren.drawRect({tabX + tabW - h * 0.002f, y + h * 0.026f, h * 0.006f,
                  h * 0.948f}, C(0.f, 0.f, 0.f, 0.55f));

    // Screen glass, 6.2 inch 16:9 inside the bezel.
    const float shore = tabW * 0.100f;
    const float screenTop = h * kInsertScreenTopFrac;
    const float screenBottom = h * kInsertScreenBottomFrac;
    const nxui::Rect screen{tabX + shore, y + screenTop, tabW - shore * 2.f,
                            h - screenTop - screenBottom};
    const float screenR = std::max(2.f, h * 0.015f);
    ren.drawRoundedRect(screen, C(0.012f, 0.014f, 0.018f, 1.f), screenR);
    ren.drawCircle({tabX + tabW * 0.5f, y + screenTop * 0.42f},
                   std::max(1.f, h * 0.006f), C(0.13f, 0.14f, 0.16f, 0.55f), 12);

    if (screenOn > 0.001f) {
        // Plain dark screen; the game icon is the only content.
        const float s = std::clamp(screenOn, 0.f, 1.f);
        ren.drawRoundedRect(screen, C(0.018f, 0.026f, 0.046f, s), screenR);
        const float ia = std::clamp(s * iconAlpha, 0.f, 1.f);
        if (iconScale > 0.01f && ia > 0.002f) {
            const float side =
                std::max(2.f, screen.height * 0.52f * iconScale);
            const nxui::Rect iconR{screen.center().x - side * 0.5f,
                                   screen.center().y - side * 0.5f, side, side};
            ren.drawRoundedRect({iconR.x + side * 0.03f,
                                 iconR.y + side * 0.05f, side, side},
                                C(0.f, 0.f, 0.f, 0.24f * ia), side * 0.17f);
            const float iconR2 = side * 0.17f;
            if (tex && tex->valid()) {
                ren.drawTextureSubRounded(
                    tex, centeredCoverSource(*tex, iconR), iconR, iconR2,
                    nxui::Color::white().withAlpha(
                        std::clamp(ia * alpha, 0.f, 1.f)));
            } else {
                ren.drawRoundedRect(iconR, C(0.78f, 0.82f, 0.88f, ia), iconR2);
                ren.drawRoundedRect(iconR.shrunk(side * 0.22f),
                                    C(1.f, 1.f, 1.f, 0.25f * ia),
                                    side * 0.10f);
            }
        }
    }
    // Glass reflection, flash and rim.
    ren.drawRoundedRect({screen.x + screen.width * 0.035f,
                         screen.y + screen.height * 0.040f,
                         screen.width * 0.440f, screen.height * 0.300f},
                        C(1.f, 1.f, 1.f, 0.035f), h * 0.020f);
    if (flash > 0.001f)
        ren.drawRoundedRect(screen, C(1.f, 1.f, 1.f, 0.55f * flash), screenR);
    ren.drawRoundedRectOutline(screen, C(1.f, 1.f, 1.f, 0.070f), screenR, 1.f);

    // Card slot on the top-right rim. The cartridge clips at mouthY, so
    // it slides behind this lip with no top face shown.
    const nxui::Rect slot{geom.slotCx - geom.slotW * 0.5f,
                          y + h * kInsertTabletTopFrac - geom.slotH * 0.10f,
                          geom.slotW, geom.slotH * 1.10f};
    ren.drawRoundedRect(slot.expanded(1.5f), C(0.35f, 0.37f, 0.41f, 0.35f),
                        slot.height * 0.5f);
    ren.drawRoundedRect(slot, C(0.010f, 0.011f, 0.014f, 1.f),
                        slot.height * 0.46f);
    ren.drawRoundedRect({slot.x + slot.width * 0.06f,
                         slot.y + slot.height * 0.18f,
                         slot.width * 0.88f, slot.height * 0.30f},
                        C(0.f, 0.f, 0.f, 0.85f), slot.height * 0.20f);

    // Small speaker slots in the bottom bezel.
    const float spkH = h * 0.014f;
    const float spkW = tabW * 0.050f;
    const float spkY = y + h * 0.942f;
    ren.drawRoundedRect({tabX + tabW * 0.13f - spkW * 0.5f, spkY, spkW, spkH},
                        C(0.015f, 0.016f, 0.020f, 0.90f), spkH * 0.5f);
    ren.drawRoundedRect({tabX + tabW * 0.87f - spkW * 0.5f, spkY, spkW, spkH},
                        C(0.015f, 0.016f, 0.020f, 0.90f), spkH * 0.5f);

    // Controls.
    auto drawStick = [&](float sx, float sy, float sr) {
        ren.drawCircle({sx, sy}, sr * 1.18f, C(0.02f, 0.022f, 0.026f, 1.f), 28);
        ren.drawCircle({sx, sy}, sr * 0.98f, C(0.075f, 0.08f, 0.09f, 1.f), 28);
        ren.drawCircle({sx, sy}, sr * 0.82f, C(0.115f, 0.12f, 0.135f, 1.f), 28);
        ren.drawCircle({sx - sr * 0.12f, sy - sr * 0.18f}, sr * 0.46f,
                       C(0.185f, 0.195f, 0.22f, 0.9f), 22);
        ren.drawCircle({sx, sy - sr * 0.02f}, sr * 0.30f,
                       C(0.095f, 0.10f, 0.115f, 1.f), 20);
    };
    auto drawFaceBtn = [&](float bx, float by, float br,
                           const nxui::Color& fill, const char* letter) {
        ren.drawCircle({bx, by}, br * 1.08f, C(0.015f, 0.016f, 0.018f, 1.f),
                       20);
        ren.drawCircle({bx, by}, br, fill, 20);
        if (font && letter) {
            const nxui::Vec2 m = font->measure(letter);
            if (m.y > 0.01f) {
                const float sc = (br * 1.18f) / m.y;
                const float tw = m.x * sc;
                const float th = m.y * sc;
                ren.drawText(letter, {bx - tw * 0.5f, by - th * 0.5f}, font,
                             C(0.86f, 0.85f, 0.85f, 0.80f), sc);
            }
        }
    };

    // Left Joy-Con: minus (top inner), stick (upper), directional buttons
    // (middle) and Capture button (lower).
    const float lcx = x + joyW * 0.48f;
    drawStick(lcx, y + h * 0.295f, joyW * 0.205f);
    ren.drawRoundedRect({x + joyW * 0.72f - joyW * 0.10f,
                         y + h * 0.078f - h * 0.0085f,
                         joyW * 0.20f, h * 0.017f},
                        joyBtn, h * 0.0085f);
    const float ldx = joyW * 0.205f;
    const float ldy = h * 0.064f;
    const float lcy = y + h * 0.540f;
    const float lbr = joyW * 0.095f;
    drawFaceBtn(lcx, lcy - ldy, lbr, joyBtn, nullptr);
    drawFaceBtn(lcx, lcy + ldy, lbr, joyBtn, nullptr);
    drawFaceBtn(lcx - ldx, lcy, lbr, joyBtn, nullptr);
    drawFaceBtn(lcx + ldx, lcy, lbr, joyBtn, nullptr);
    const float capSize = joyW * 0.225f;
    const nxui::Rect capture{x + joyW * 0.50f - capSize * 0.5f,
                             y + h * 0.790f - capSize * 0.5f, capSize, capSize};
    ren.drawRoundedRect(capture, joyBtn, joyW * 0.055f);
    ren.drawRoundedRectOutline(capture.shrunk(capSize * 0.26f),
                               C(0.60f, 0.66f, 0.66f, 0.35f), joyW * 0.045f,
                               1.f);

    // Right Joy-Con: plus (top inner), ABXY (upper), stick (middle) and
    // HOME button (lower).
    const float plusCx = rx + joyW * 0.18f;
    const float plusCy = y + h * 0.078f;
    const float barT = h * 0.017f;
    ren.drawRoundedRect({plusCx - joyW * 0.095f, plusCy - barT * 0.5f,
                         joyW * 0.19f, barT},
                        joyBtn, barT * 0.5f);
    ren.drawRoundedRect({plusCx - barT * 0.5f, plusCy - joyW * 0.095f,
                         barT, joyW * 0.19f},
                        joyBtn, barT * 0.5f);
    const float rbcx = rx + joyW * 0.40f;
    const float rbcy = y + h * 0.235f;
    const float rdx = joyW * 0.215f;
    const float rdy = h * 0.068f;
    const float rbr = joyW * 0.105f;
    drawFaceBtn(rbcx, rbcy - rdy, rbr, joyBtn, "X");
    drawFaceBtn(rbcx - rdx, rbcy, rbr, joyBtn, "Y");
    drawFaceBtn(rbcx + rdx, rbcy, rbr, joyBtn, "A");
    drawFaceBtn(rbcx, rbcy + rdy, rbr, joyBtn, "B");
    drawStick(rx + joyW * 0.50f, y + h * 0.490f, joyW * 0.215f);
    const nxui::Vec2 home{rx + joyW * 0.37f, y + h * 0.665f};
    const float hr = joyW * 0.115f;
    ren.drawCircle(home, hr * 1.07f, C(0.015f, 0.016f, 0.018f, 1.f), 20);
    ren.drawCircle(home, hr, joyBtn, 20);
    {
        const nxui::Color hc = C(0.82f, 0.82f, 0.84f, 0.82f);
        const float hw = hr * 0.46f;
        ren.drawTriangle({home.x, home.y - hr * 0.55f},
                         {home.x - hw, home.y - hr * 0.05f},
                         {home.x + hw, home.y - hr * 0.05f}, hc);
        ren.drawRoundedRect({home.x - hw * 0.72f, home.y - hr * 0.12f,
                             hw * 1.44f, hr * 0.62f},
                            hc, hr * 0.08f);
        ren.drawRect({home.x - hw * 0.22f, home.y + hr * 0.18f, hw * 0.44f,
                      hr * 0.32f},
                     joyBtn);
    }
}

// Cleaned real console photo, cached once at startup.
const nxui::Texture* switchConsoleTexture(nxui::Renderer& ren) {
    static nxui::Texture* texture = nullptr;
    static bool attempted = false;
    if (texture && texture->valid())
        return texture;
    if (attempted)
        return nullptr;
    attempted = true;
#ifdef SWITCHU_HOMEBREW
    static constexpr const char* kPaths[] = {
        "romfs:/icons/default/switch_console_front.png"};
#else
    static constexpr const char* kPaths[] = {
        "sdmc:/switch/SwitchU/icons/default/switch_console_front.png",
        "romfs:/icons/default/switch_console_front.png"};
#endif
    for (const char* path : kPaths) {
        nxui::Texture* candidate = new nxui::Texture();
        if (candidate->loadFromFile(ren.gpu(), ren, path, 0)) {
            texture = candidate;
            return texture;
        }
        delete candidate;
    }
    return nullptr;
}

nxui::Rect switchScreenRect(float x, float y, float w, float h) {
    const float joyW = w * kInsertJoyWFrac;
    const float tabX = x + joyW;
    const float tabW = w - joyW * 2.f;
    const float shore = tabW * 0.100f;
    const float screenTop = h * kInsertScreenTopFrac;
    const float screenBottom = h * kInsertScreenBottomFrac;
    return {tabX + shore, y + screenTop, tabW - shore * 2.f,
            h - screenTop - screenBottom};
}

// Runtime screen content drawn over the baked console image: animated Switch
// wallpaper, lockup, game icon reveal, glass sheen, pulse and rim.
void drawSwitchConsoleScreenContent(nxui::Renderer& ren, float x, float y,
                                    float w, float h, float alpha,
                                    const nxui::Texture* tex, float screenOn,
                                    float flash, float iconScale,
                                    float iconAlpha, float time) {
    auto C = [alpha](float r, float g, float b, float a) {
        return nxui::Color(r, g, b, std::clamp(a * alpha, 0.f, 1.f));
    };
    const nxui::Rect screen = switchScreenRect(x, y, w, h);
    const float screenR = std::max(2.f, h * 0.020f);

    if (screenOn > 0.001f) {
        const float s = std::clamp(screenOn, 0.f, 1.f);
        // Plain dark screen: no wallpaper circles, only the game icon.
        ren.drawRoundedRect(screen, C(0.018f, 0.026f, 0.046f, s), screenR);
        ren.pushClipRect(screen.shrunk(screenR * 0.55f));
        ren.drawGradientRect({screen.x, screen.y, screen.width,
                              screen.height * 0.55f},
                             C(0.30f, 0.44f, 0.72f, 0.065f * s),
                             C(0.30f, 0.44f, 0.72f, 0.f));
        ren.popClipRect();

        // Game icon eases in after the card seats.
        const float ia = std::clamp(s * iconAlpha, 0.f, 1.f);
        if (iconScale > 0.01f && ia > 0.002f) {
            const float side =
                std::max(2.f, screen.height * 0.52f * iconScale);
            const nxui::Rect iconR{screen.center().x - side * 0.5f,
                                   screen.center().y - side * 0.5f, side, side};
            const float iconR2 = side * 0.17f;
            ren.drawRoundedRect({iconR.x + side * 0.025f,
                                 iconR.y + side * 0.050f, side, side},
                                C(0.f, 0.f, 0.f, 0.26f * ia), iconR2);
            if (tex && tex->valid()) {
                ren.drawTextureSubRounded(
                    tex, centeredCoverSource(*tex, iconR), iconR, iconR2,
                    nxui::Color::white().withAlpha(
                        std::clamp(ia * alpha, 0.f, 1.f)));
            } else {
                ren.drawRoundedRect(iconR, C(0.78f, 0.82f, 0.88f, ia), iconR2);
                ren.drawRoundedRect(iconR.shrunk(side * 0.22f),
                                    C(1.f, 1.f, 1.f, 0.25f * ia),
                                    side * 0.10f);
            }
        }

        // Slow diagonal glass sheen, clipped to the lit panel.
        ren.pushClipRect(screen.shrunk(screenR * 0.55f));
        ren.pushRotation(-0.42f, screen.center());
        const float sweep = std::fmod(time * 0.16f + 0.12f, 1.f);
        const float bandX = screen.x - screen.width * 0.35f +
                            sweep * screen.width * 1.70f;
        ren.drawRoundedRect({bandX, screen.y - screen.height * 0.30f,
                             screen.width * 0.15f, screen.height * 1.60f},
                            C(1.f, 1.f, 1.f, 0.040f * s),
                            screen.width * 0.075f);
        ren.popRotation();
        ren.popClipRect();
    }
    // Glass reflection, click pulse and rim.
    ren.drawRoundedRect({screen.x + screen.width * 0.040f,
                         screen.y + screen.height * 0.038f,
                         screen.width * 0.430f, screen.height * 0.150f},
                        C(1.f, 1.f, 1.f, 0.032f), screen.height * 0.070f);
    if (flash > 0.001f)
        ren.drawRoundedRect(screen, C(1.f, 1.f, 1.f,
                                      0.34f * std::clamp(flash, 0.f, 1.f) *
                                      std::clamp(screenOn, 0.f, 1.f)),
                            screenR);
    ren.drawRoundedRectOutline(screen.shrunk(0.5f),
                               C(0.f, 0.f, 0.f, 0.50f), screenR,
                               std::max(1.5f, h * 0.007f));
    ren.drawRoundedRectOutline(screen, C(1.f, 1.f, 1.f, 0.085f), screenR, 1.f);
}

// Image-based console with the vector console kept as a missing-asset fallback.
void drawSwitchConsole(nxui::Renderer& ren, float x, float y, float w, float h,
                       float alpha, const nxui::Texture* tex, float screenOn,
                       float flash, float iconScale, float iconAlpha,
                       float time, nxui::Font* font) {
    if (alpha <= 0.001f || w < 4.f || h < 4.f)
        return;
    const nxui::Texture* consoleTex = switchConsoleTexture(ren);
    if (!consoleTex || !consoleTex->valid()) {
        drawSwitchConsoleVector(ren, x, y, w, h, alpha, tex, screenOn, flash,
                                iconScale, iconAlpha, font);
        return;
    }
    ren.drawTexture(consoleTex, {x, y, w, h},
                    nxui::Color(1.f, 1.f, 1.f, std::clamp(alpha, 0.f, 1.f)));
    drawSwitchConsoleScreenContent(ren, x, y, w, h, alpha, tex, screenOn,
                                   flash, iconScale, iconAlpha, time);
}

} // namespace

void preloadSwitchConsoleTexture(nxui::Renderer& ren) {
    (void)switchConsoleTexture(ren);
}

void LaunchAnimation::renderCartridgeInsert(nxui::Renderer& ren, float t) {
    const float zoomD = zoomDur();
    const float holdD = holdDur();
    const float fadeD = fadeDur();
    const float amount = intensity();
    const bool portrait = m_canvasH > m_canvasW + 0.5f;

    const float consoleW = std::min(m_canvasW * (portrait ? 0.86f : 0.80f),
                                    m_canvasH * 0.45f * kInsertAspect);
    const float consoleH = consoleW / kInsertAspect;
    const float targetCx = m_canvasW * 0.5f;
    const float targetCy = m_canvasH * 0.57f;

    // The console pops in with a gentle overshoot and a small lift, then
    // breathes a few pixels while the card lines up over the slot.
    const float popRaw = std::clamp(t / std::max(0.001f, zoomD * 0.88f), 0.f, 1.f);
    const float pop = easeOutBackSoft(popRaw, 1.15f);
    const float consoleAlpha =
        smoothStep01(std::clamp(popRaw / 0.55f, 0.f, 1.f));
    const float idleT = std::max(0.f, t - zoomD * 0.88f);
    const float idleBob = std::sin(idleT * 2.4f) * consoleH * 0.0045f * amount;

    // Card flight from its HOME tile to a hover above the slot.
    const float travelStart = zoomD * 0.06f;
    const float travelRaw = std::clamp(
        (t - travelStart) / std::max(0.001f, zoomD - travelStart), 0.f, 1.f);
    const float travel = easeOutQuint(travelRaw);

    // Insert stroke: an anticipation lift and tilt, then the dive behind the lip.
    const float insertStart = zoomD;
    const float insertDur = std::max(0.12f, holdD * 0.50f);
    const float insertRaw = std::clamp((t - insertStart) / insertDur, 0.f, 1.f);
    const float pushRaw = std::clamp((insertRaw - 0.18f) / 0.82f, 0.f, 1.f);
    const float push = easeInOutCubic(pushRaw);
    const float clickT = insertStart + insertDur;
    const float ts = t - clickT;

    // Damped click recoil: the whole handheld dips and settles when the card
    // locks into the slot, so the click reads as a physical event.
    float recoilY = 0.f;
    float recoilScale = 1.f;
    if (ts >= 0.f) {
        const float env = std::exp(-ts * 13.f);
        recoilY = std::sin(ts * 40.f) * env * consoleH * 0.011f * (0.4f + 0.6f * amount);
        recoilScale = 1.f + std::sin(ts * 32.f) * env * 0.010f * (0.4f + 0.6f * amount);
    }

    const float popOffset = (1.f - pop) * consoleH * 0.14f;
    const float popScale = 0.965f + 0.035f * pop;
    const float cy = targetCy + popOffset + idleBob + recoilY;
    const float wCur = consoleW * popScale * recoilScale;
    const float hCur = consoleH * popScale * recoilScale;
    const float xCur = targetCx - wCur * 0.5f;
    const float yCur = cy - hCur * 0.5f;
    const InsertConsoleGeom geom = insertConsoleGeom(xCur, yCur, wCur, hCur);
    const float slotCx = geom.slotCx;
    const float mouthY = geom.mouthY;

    const float cardH = hCur * kInsertCardHFrac;
    const float cardW = geom.cardW;
    const float hoverGap = hCur * 0.10f;
    // Hover bob fades out at both ends of the hover so the hand-off into the
    // dive has no vertical jump.
    const float hoverBobEnv = (t >= travelStart && t < insertStart)
        ? std::sin(travelRaw * 3.14159265f) : 0.f;
    const float hoverBob = hoverBobEnv
        * std::sin((t - zoomD * 0.45f) * 8.f) * hCur * 0.007f * amount;
    const float hoverY = mouthY - hoverGap - cardH + hoverBob;
    const float seatY = mouthY - hCur * 0.018f;
    const nxui::Rect hoverRect{slotCx - cardW * 0.5f, hoverY, cardW, cardH};

    nxui::Rect cardRect = hoverRect;
    float cardAngle = 0.f;
    if (t < insertStart) {
        const nxui::Rect from = m_from;
        const nxui::Vec2 p0{from.center().x, from.center().y};
        const nxui::Vec2 p2{hoverRect.center().x, hoverRect.center().y};
        const nxui::Vec2 p1{(p0.x + p2.x) * 0.5f,
                           std::min(p0.y, p2.y) - hCur * 0.26f};
        auto bezier = [&](float u) {
            const float v = 1.f - u;
            return nxui::Vec2{
                v * v * p0.x + 2.f * v * u * p1.x + u * u * p2.x,
                v * v * p0.y + 2.f * v * u * p1.y + u * u * p2.y};
        };
        const nxui::Vec2 pos = bezier(travel);
        const float cw = from.width + (cardW - from.width) * travel;
        const float ch = from.height + (cardH - from.height) * travel;
        // The card swells a little mid-air, then lands back at card size.
        const float cardPop = 1.f + 0.055f * std::sin(travel * 3.14159265f)
                                   * (0.5f + 0.5f * amount);
        const float fw = cw * cardPop;
        const float fh = ch * cardPop;
        cardRect = {pos.x - fw * 0.5f, pos.y - fh * 0.5f, fw, fh};
        cardAngle = std::sin(travel * 3.14159265f) * (-0.070f - 0.035f * amount)
                  + std::sin(travel * 6.2831853f) * 0.024f * amount;
    } else {
        // Anticipation: pull up and tilt back a hair before the plunge.
        float lift = 0.f;
        float tilt = 0.f;
        float scale = 1.f;
        if (insertRaw < 0.18f) {
            const float k = std::sin((insertRaw / 0.18f) * 1.5707963f);
            lift = k * hCur * 0.022f * (0.4f + 0.6f * amount);
            tilt = k * (-0.075f);
        } else {
            tilt = -0.075f * (1.f - smoothStep01(pushRaw));
            scale = 1.f - 0.015f * std::sin(pushRaw * 3.14159265f);
        }
        const float fw = cardW * scale;
        const float fh = cardH * scale;
        const float cardTop = hoverY - lift + (seatY - hoverY) * push;
        cardRect = {slotCx - fw * 0.5f, cardTop + (cardH - fh) * 0.5f, fw, fh};
        cardAngle = tilt;
    }

    const float fadeT = std::clamp((t - (zoomD + holdD)) / std::max(0.001f, fadeD),
                                   0.f, 1.f);
    // Hold the completed scene for the first part of the fade window, then
    // dissolve it over the remaining time so the lit screen reads clearly.
    // The scene sits directly on the live wallpaper: no dim/opacity backdrop.
    const float fadeOutRaw = std::clamp((fadeT - 0.40f) / 0.60f, 0.f, 1.f);
    const float sceneAlpha = 1.f - smoothStep01(fadeOutRaw);
    if (sceneAlpha <= 0.001f)
        return;

    // The screen stays dark until the card seats. Then it wakes smoothly and
    // eases in only the game icon, with no wallpaper circles or ripple dots.
    const float screenOn = smoothStep01(std::clamp(ts / 0.24f, 0.f, 1.f));
    float flash = 0.f;
    if (ts > 0.f) {
        const float decay =
            std::pow(1.f - std::clamp(ts / 0.22f, 0.f, 1.f), 2.2f);
        flash = decay * (0.35f + 0.25f * amount);
    }
    const float iconRaw =
        std::clamp((ts - 0.05f) / 0.45f, 0.f, 1.f);
    const float iconEase = smoothStep01(iconRaw);
    const float iconScale = 0.90f + 0.10f * iconEase;
    const float iconAlpha = iconEase;

    drawSwitchConsole(ren, xCur, yCur, wCur, hCur,
                      sceneAlpha * consoleAlpha, m_tex,
                      screenOn, flash, iconScale, iconAlpha, t, m_font);

    // Soft motion ghosts trail the flying card along its arc.
    if (t < insertStart && travelRaw > 0.04f && travelRaw < 0.999f
        && amount > 0.001f) {
        const nxui::Rect from = m_from;
        const nxui::Vec2 p0{from.center().x, from.center().y};
        const nxui::Vec2 p2{hoverRect.center().x, hoverRect.center().y};
        const nxui::Vec2 p1{(p0.x + p2.x) * 0.5f,
                           std::min(p0.y, p2.y) - hCur * 0.26f};
        const float ghostFade = std::sin(travelRaw * 3.14159265f)
                              * sceneAlpha * amount;
        for (int g = 2; g >= 1; --g) {
            const float raw = std::max(0.f,
                travelRaw - 0.045f * static_cast<float>(g));
            const float u = easeOutQuint(raw);
            const float v = 1.f - u;
            const nxui::Vec2 pos{
                v * v * p0.x + 2.f * v * u * p1.x + u * u * p2.x,
                v * v * p0.y + 2.f * v * u * p1.y + u * u * p2.y};
            const float gw = from.width + (cardW - from.width) * u;
            const float gh = from.height + (cardH - from.height) * u;
            const nxui::Rect ghost{pos.x - gw * 0.5f, pos.y - gh * 0.5f,
                                   gw, gh};
            ren.drawRoundedRect(ghost,
                m_borderColor.withAlpha(m_borderColor.a * 0.10f * ghostFade
                                        / static_cast<float>(g)),
                switchu::cart::shellRadiusFor(ghost));
        }
    }

    // Card is clipped at the front lip once insertion starts, so only its
    // front face is visible as it slides behind the console edge.
    if (t >= insertStart)
        ren.pushClipRect({0.f, 0.f, m_canvasW, mouthY});
    const float shellR = switchu::cart::shellRadiusFor(cardRect);
    auto drawCardWithShadow = [&]() {
        const float elevation = (t < insertStart)
            ? (1.f - 0.45f * travel)
            : (1.f - push);
        ren.drawRoundedRect({cardRect.x + 2.f,
                             cardRect.y + 4.f + 5.f * elevation,
                             cardRect.width, cardRect.height},
                            nxui::Color(0.f, 0.f, 0.f,
                                        (0.18f + 0.08f * elevation) * sceneAlpha),
                            shellR);
        switchu::cart::drawCartridge(ren, cardRect, false, m_tex, m_font,
                                     m_titleId, sceneAlpha, false, 1.f);
    };
    if (std::abs(cardAngle) > 0.0005f) {
        ren.pushRotation(cardAngle, {cardRect.center().x, cardRect.center().y});
        drawCardWithShadow();
        ren.popRotation();
    } else {
        drawCardWithShadow();
    }
    if (t >= insertStart)
        ren.popClipRect();
}
