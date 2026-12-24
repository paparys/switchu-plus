#include "AppletButton.hpp"
#include "../ui/ChromeTokens.hpp"
#include <nxui/core/Renderer.hpp>
#include <algorithm>
#include <cmath>

namespace {

// Drop whole UTF-8 characters until the text (plus "...") fits the plate.
std::string fitLabel(nxui::Font* font, std::string text, float maxW, float scale) {
    if (!font || font->measure(text).x * scale <= maxW) return text;
    while (!text.empty()) {
        while (!text.empty()) {
            const unsigned char c = static_cast<unsigned char>(text.back());
            text.pop_back();
            if ((c & 0xC0) != 0x80) break;
        }
        if (font->measure(text + "...").x * scale <= maxW) return text + "...";
    }
    return "...";
}

} // namespace


AppletButton::AppletButton() {
    setCornerRadius(switchu::ui::chrome::kRadiusRow);
    setPadding(6.f);
    // Shortcut pills are a flat, tinted surface: the liquid-glass pass only
    // shaded the rim around the glyph and sampled the backdrop per button.
    // The rim now follows the icon itself, while the base alpha still carries
    // the pill's opacity and theme colour underneath.
    setPanelHighlightEnabled(false);
    setBlurEnabled(false);
    setBorderWidth(2.2f);
    m_i18nListenerId = nxui::I18n::instance().addLanguageChangedListener([this]() {
        refreshLocalizedLabel();
    });
}

AppletButton::~AppletButton() {
    nxui::I18n::instance().removeLanguageChangedListener(m_i18nListenerId);
}

void AppletButton::setLabel(const std::string& l) {
    m_useLabelKey = false;
    m_labelSource = l;
    refreshLocalizedLabel();
}

void AppletButton::setLabelKey(const std::string& key, const std::string& fallback) {
    m_useLabelKey = true;
    m_labelKey = key;
    m_labelFallback = fallback.empty() ? key : fallback;
    refreshLocalizedLabel();
}

void AppletButton::refreshLocalizedLabel() {
    if (m_useLabelKey)
        m_label = nxui::I18n::instance().tr(m_labelKey, m_labelFallback);
    else
        m_label = nxui::I18n::instance().tr(m_labelSource, m_labelSource);
    setAccessibilityLabel(m_label);
}

void AppletButton::onFocusGained() { m_focusTarget = 1.f; }

void AppletButton::onFocusLost() { m_focusTarget = 0.f; }

void AppletButton::onContentUpdate(float dt) {
    const float step = std::clamp(dt, 0.f, 0.1f) * 9.f;
    if (m_focus < m_focusTarget)
        m_focus = std::min(m_focusTarget, m_focus + step);
    else if (m_focus > m_focusTarget)
        m_focus = std::max(m_focusTarget, m_focus - step);
}

void AppletButton::syncIconTint() {
    m_drawContrastMask = false;
    if (m_iconAdaptive && !m_iconUsesColorArtwork) {
        m_iconTint = m_iconChromeTint;
        return;
    }

    // Animated WebP frames keep authored colour.
    if (m_iconUsesColorArtwork) {
        m_iconTint = nxui::Color::white();
        return;
    }

    // Theme > Options > Adaptive icon contrast: when armed (single-row + hero),
    // colour packs follow HOME chrome textPrimary — same light/dark flip as
    // mono glyphs. Off / no hero keeps authored (or custom-tint) pixels.
    if (m_colourContrastAdapt && m_iconContrastMask && m_iconContrastMask->valid()
        && !m_iconAdaptive) {
        m_drawContrastMask = true;
        m_iconTint = m_iconChromeTint;
        return;
    }

    // Custom tint is baked into the colour texture via HSL adjust on load —
    // draw authored (shifted) pixels with identity multiply.
    m_iconTint = nxui::Color::white();
}

namespace {

// Wii U bottom shortcut glyphs, drawn with primitive shapes to match the
// reference HOME screen. They are bare icons only: no plate, no shadow, no
// background of any kind behind them.
void drawWiiUAppletGlyph(nxui::Renderer& ren, const nxui::Rect& r,
                         int index, float alpha, float focus) {
    const float side = std::min(r.width, r.height);
    if (side <= 2.f || alpha <= 0.01f)
        return;
    const float cx = r.x + r.width * 0.5f;
    const float cy = r.y + r.height * 0.5f;
    const float s = side * (1.15f + 0.05f * std::clamp(focus, 0.f, 1.f));
    auto col = [&](float cr, float cg, float cb, float ca = 1.f) {
        return nxui::Color(cr, cg, cb, ca * alpha);
    };
    auto rr = [&](float x, float y, float w, float h, float rad,
                  const nxui::Color& c) {
        ren.drawRoundedRect({cx + x * s, cy + y * s, w * s, h * s}, c, rad * s);
    };
    auto cc = [&](float x, float y, float rad, const nxui::Color& c) {
        ren.drawCircle({cx + x * s, cy + y * s}, rad * s, c, 20);
    };
    const nxui::Color white = col(1.f, 1.f, 1.f, 0.99f);
    switch (index) {
        case 0: { // Cyan TV / GamePad: white screen over an aqua base
            const nxui::Color aqua = col(0.10f, 0.76f, 0.86f);
            const nxui::Color aquaDark = col(0.04f, 0.60f, 0.74f);
            const nxui::Color aquaPale = col(0.68f, 0.95f, 0.98f);
            rr(-0.34f, -0.30f, 0.68f, 0.62f, 0.15f, aquaDark);
            rr(-0.32f, -0.32f, 0.64f, 0.56f, 0.14f, aqua);
            // White arched screen window.
            rr(-0.24f, -0.25f, 0.48f, 0.29f, 0.11f, white);
            // White curved smile along the base.
            ren.drawLine({cx - 0.18f * s, cy + 0.14f * s},
                         {cx - 0.02f * s, cy + 0.20f * s},
                         aquaPale, 0.075f * s);
            ren.drawLine({cx + 0.18f * s, cy + 0.14f * s},
                         {cx + 0.02f * s, cy + 0.20f * s},
                         aquaPale, 0.075f * s);
            cc(-0.18f, 0.14f, 0.037f, aquaPale);
            cc(0.18f, 0.14f, 0.037f, aquaPale);
            break;
        }
        case 1: { // Orange Mii smiley square
            const nxui::Color orange = col(0.98f, 0.62f, 0.10f);
            const nxui::Color orangeDark = col(0.84f, 0.42f, 0.05f);
            const nxui::Color cream = col(1.f, 0.98f, 0.93f);
            rr(-0.32f, -0.34f, 0.64f, 0.66f, 0.14f, orangeDark);
            rr(-0.31f, -0.36f, 0.62f, 0.60f, 0.13f, orange);
            rr(-0.22f, -0.27f, 0.44f, 0.42f, 0.05f, cream);
            cc(-0.085f, -0.09f, 0.038f, orangeDark);
            cc(0.085f, -0.09f, 0.038f, orangeDark);
            ren.drawLine({cx - 0.11f * s, cy + 0.02f * s},
                         {cx, cy + 0.085f * s}, orangeDark, 0.05f * s);
            ren.drawLine({cx, cy + 0.085f * s},
                         {cx + 0.11f * s, cy + 0.02f * s}, orangeDark, 0.05f * s);
            cc(-0.11f, 0.02f, 0.025f, orangeDark);
            cc(0.f, 0.085f, 0.025f, orangeDark);
            cc(0.11f, 0.02f, 0.025f, orangeDark);
            break;
        }
        case 2: { // Green Mii group: three figures
            const nxui::Color green = col(0.26f, 0.72f, 0.14f);
            const nxui::Color greenDark = col(0.12f, 0.52f, 0.08f);
            const nxui::Color pale = col(0.96f, 1.f, 0.92f);
            auto figure = [&](float ox, float oy, float fs) {
                cc(ox, oy - 0.20f * fs, 0.150f * fs, greenDark);
                rr(ox - 0.175f * fs, oy - 0.08f * fs, 0.35f * fs,
                   0.38f * fs, 0.15f * fs, greenDark);
                cc(ox, oy - 0.20f * fs, 0.135f * fs, green);
                rr(ox - 0.155f * fs, oy - 0.08f * fs, 0.31f * fs,
                   0.36f * fs, 0.13f * fs, green);
                cc(ox, oy - 0.20f * fs, 0.105f * fs, pale);
                rr(ox - 0.120f * fs, oy - 0.04f * fs, 0.24f * fs,
                   0.27f * fs, 0.095f * fs, pale);
                cc(ox - 0.045f * fs, oy - 0.215f * fs, 0.018f * fs, greenDark);
                cc(ox + 0.045f * fs, oy - 0.215f * fs, 0.018f * fs, greenDark);
            };
            figure(-0.21f, 0.07f, 0.78f);
            figure(0.21f, 0.07f, 0.78f);
            figure(0.f, 0.02f, 1.0f);
            break;
        }
        case 3: { // Yellow-orange shopping bag
            const nxui::Color yellow = col(0.99f, 0.68f, 0.05f);
            const nxui::Color deep = col(0.86f, 0.46f, 0.02f);
            const nxui::Color bottom = col(0.88f, 0.48f, 0.0f);
            ren.drawRoundedRectOutline({cx - 0.14f * s, cy - 0.35f * s,
                                        0.28f * s, 0.28f * s},
                                       deep, 0.11f * s, 0.058f * s);
            rr(-0.28f, -0.12f, 0.56f, 0.44f, 0.055f, yellow);
            rr(-0.28f, 0.21f, 0.56f, 0.11f, 0.05f, bottom);
            rr(-0.25f, -0.10f, 0.50f, 0.09f, 0.04f,
               col(1.f, 0.80f, 0.22f, 0.50f));
            break;
        }
        case 4: { // Blue Internet globe with round grid lines
            const nxui::Color blue = col(0.10f, 0.46f, 0.90f);
            const nxui::Color blueDark = col(0.04f, 0.28f, 0.72f);
            cc(0.f, 0.f, 0.325f, blueDark);
            cc(0.f, 0.f, 0.295f, blue);
            const float rG = 0.275f;
            for (float dy : {-0.14f, 0.f, 0.14f}) {
                const float chord = std::sqrt(std::max(0.f,
                    rG * rG - dy * dy)) * 0.94f;
                rr(-chord, dy - 0.028f, chord * 2.f, 0.056f, 0.028f,
                   white);
            }
            // Meridian oval outline.
            constexpr int kSeg = 30;
            nxui::Vec2 prev{cx + 0.13f * s, cy};
            for (int i = 1; i <= kSeg; ++i) {
                const float a = 6.2831853f * static_cast<float>(i)
                              / static_cast<float>(kSeg);
                const nxui::Vec2 p{cx + std::cos(a) * 0.125f * s,
                                   cy + std::sin(a) * 0.27f * s};
                ren.drawLine(prev, p, white, 0.045f * s);
                prev = p;
            }
            break;
        }
        case 5: { // Red TV screen with a small stand
            const nxui::Color red = col(0.90f, 0.10f, 0.16f);
            const nxui::Color redDark = col(0.68f, 0.04f, 0.10f);
            rr(-0.34f, -0.30f, 0.68f, 0.54f, 0.11f, redDark);
            rr(-0.33f, -0.31f, 0.66f, 0.50f, 0.11f, red);
            rr(-0.25f, -0.24f, 0.50f, 0.35f, 0.045f, white);
            rr(-0.09f, 0.19f, 0.18f, 0.09f, 0.03f, redDark);
            rr(-0.18f, 0.26f, 0.36f, 0.08f, 0.04f, redDark);
            break;
        }
        case 6: { // Teal chat bubble with three lines
            const nxui::Color teal = col(0.06f, 0.70f, 0.74f);
            const nxui::Color tealDark = col(0.02f, 0.50f, 0.54f);
            ren.drawTriangle({cx - 0.10f * s, cy + 0.21f * s},
                             {cx + 0.09f * s, cy + 0.21f * s},
                             {cx - 0.02f * s, cy + 0.36f * s}, tealDark);
            rr(-0.34f, -0.29f, 0.68f, 0.56f, 0.13f, tealDark);
            rr(-0.32f, -0.31f, 0.64f, 0.52f, 0.12f, teal);
            rr(-0.24f, -0.23f, 0.48f, 0.36f, 0.065f, white);
            rr(-0.17f, -0.15f, 0.34f, 0.042f, 0.021f, teal);
            rr(-0.17f, -0.06f, 0.28f, 0.042f, 0.021f, teal);
            rr(-0.17f, 0.03f, 0.32f, 0.042f, 0.021f, teal);
            break;
        }
        default: { // Blue package with a pale up arrow
            const nxui::Color blue = col(0.10f, 0.60f, 0.94f);
            const nxui::Color blueDark = col(0.02f, 0.38f, 0.76f);
            const nxui::Color pale = col(0.72f, 0.94f, 1.f);
            const nxui::Color whiteBlue = col(0.92f, 0.98f, 1.f);
            // Arrow rising out of the top.
            ren.drawTriangle({cx, cy - 0.47f * s},
                             {cx - 0.21f * s, cy - 0.19f * s},
                             {cx + 0.21f * s, cy - 0.19f * s}, blueDark);
            ren.drawTriangle({cx, cy - 0.42f * s},
                             {cx - 0.13f * s, cy - 0.22f * s},
                             {cx + 0.13f * s, cy - 0.22f * s}, pale);
            rr(-0.085f, -0.25f, 0.17f, 0.19f, 0.03f, blueDark);
            rr(-0.070f, -0.25f, 0.14f, 0.17f, 0.025f, pale);
            // Box body with a lighter right face and white label.
            rr(-0.27f, -0.11f, 0.54f, 0.48f, 0.11f, blueDark);
            rr(-0.25f, -0.13f, 0.50f, 0.46f, 0.10f, blue);
            rr(0.06f, -0.10f, 0.16f, 0.37f, 0.06f,
               col(0.40f, 0.82f, 1.f, 0.55f));
            rr(-0.19f, -0.08f, 0.21f, 0.25f, 0.04f, whiteBlue);
            rr(-0.14f, -0.03f, 0.11f, 0.15f, 0.025f, white);
            break;
        }
    }
}

} // namespace

void AppletButton::onContentRender(nxui::Renderer& ren) {
    nxui::Texture* tex = m_icon;
    if (m_drawContrastMask && m_iconContrastMask && m_iconContrastMask->valid())
        tex = m_iconContrastMask;

    if (m_wiiuStyle) {
        const float focus = std::clamp(m_focus, 0.f, 1.f);
        const nxui::Rect r = rect();
        const float side = std::min(r.width, r.height);
        const bool hasTex = tex && tex->valid();
        // Bare icon images only: no plate, shadow or highlight behind them.
        if (m_wiiuIconIndex >= 0 && hasTex) {
            // Icon-pack glyph: drawn as-is, tinted only for mono packs.
            const float glyph = side * (0.86f + 0.05f * focus);
            ren.drawTexture(tex,
                {r.center().x - glyph * 0.5f, r.center().y - glyph * 0.5f,
                 glyph, glyph},
                m_iconTint.withAlpha(m_opacity));
        } else if (m_wiiuIconIndex >= 0 || !hasTex) {
            drawWiiUAppletGlyph(ren, r, std::max(0, m_wiiuIconIndex),
                                m_opacity, focus);
        } else {
            // Pinned game shortcut: bare game art only.
            const float artSide = side * (0.86f + 0.05f * focus);
            ren.drawTexture(tex,
                {r.center().x - artSide * 0.5f,
                 r.center().y - artSide * 0.5f, artSide, artSide},
                nxui::Color::white().withAlpha(m_opacity));
        }
        return;
    }

    if (m_wiiStyle) {
        // Wii Menu style shortcut: glossy white rounded button with a cool grey
        // outer lip and silver bevel, like the Wii / SD / mail corner buttons.
        const float focus = std::clamp(m_focus, 0.f, 1.f);
        const nxui::Rect r = rect();
        const float side = std::min(r.width, r.height);
        const nxui::Rect plate{r.center().x - side * 0.46f,
                               r.center().y - side * 0.46f,
                               side * 0.92f, side * 0.92f};
        const float rad = std::max(4.f, side * 0.26f);
        ren.drawRoundedRect({plate.x, plate.y + side * 0.07f,
                             plate.width, plate.height},
            nxui::Color(0.05f, 0.08f, 0.13f, 0.28f * m_opacity), rad);
        ren.drawRoundedRect(plate,
            nxui::Color(0.60f, 0.64f, 0.69f, 0.95f * m_opacity), rad);
        const float lip = std::max(1.5f, side * 0.045f);
        const nxui::Rect inner = plate.shrunk(lip);
        const float ir = std::max(3.f, rad - lip);
        ren.drawRoundedRect(inner,
            nxui::Color(0.97f, 0.98f, 0.99f, 0.995f * m_opacity), ir);
        if (m_opacity > 0.01f) {
            ren.drawRoundedRect({inner.x + 1.5f, inner.y + 1.5f,
                                 std::max(0.f, inner.width - 3.f),
                                 std::max(0.f, inner.height * 0.44f)},
                nxui::Color(1.f, 1.f, 1.f, 0.72f * m_opacity),
                std::max(2.f, ir - 1.5f));
            ren.drawRoundedRect({inner.x + 2.f,
                                 inner.bottom() - std::max(4.f, side * 0.09f),
                                 std::max(0.f, inner.width - 4.f),
                                 std::max(2.f, side * 0.05f)},
                nxui::Color(0.68f, 0.73f, 0.79f, 0.34f * m_opacity),
                std::max(1.f, side * 0.025f));
        }
        if (m_iconUsesColorArtwork && tex && tex->valid()) {
            // Pinned game shortcut: its art fills the glossy Wii frame.
            const nxui::Rect art = inner.shrunk(std::max(1.5f, side * 0.055f));
            ren.drawTextureRounded(tex, art,
                std::max(3.f, ir - side * 0.05f),
                nxui::Color::white().withAlpha(m_opacity));
        } else if (tex && tex->valid()) {
            // Selected icon-pack glyph on the Wii corner button. m_iconTint
            // is white for colour packs and the accent tint for mono packs.
            const float glyph = side * 0.54f;
            ren.drawTextureRounded(tex,
                {r.center().x - glyph * 0.5f, r.center().y - glyph * 0.5f,
                 glyph, glyph},
                0.f, m_iconTint.withAlpha(m_opacity));
        }
        ren.drawRoundedRectOutline(plate.shrunk(0.6f),
            nxui::Color(0.f, 0.f, 0.f, 0.28f * m_opacity), rad, 1.3f);
        if (focus > 0.001f) {
            const nxui::Color wiiBlue(0.25f, 0.65f, 0.95f, 1.f);
            ren.drawRoundedRectOutline(plate.expanded(side * 0.10f),
                wiiBlue.withAlpha(0.90f * focus * m_opacity),
                rad + side * 0.10f, 2.4f);
        }
        return;
    }

    if (!tex || !tex->valid()) return;

    if (m_switchStyle) {
        const float focus = std::clamp(m_focus, 0.f, 1.f);
        const nxui::Rect r = rect();
        const nxui::Vec2 c = r.center();
        const float side = std::min(r.width, r.height);
        const float iconSz = side * 0.50f;
        // Switch shortcuts use one Switch-style accent per applet, so every
        // glyph reads as a clean coloured mark on its white circle.
        ren.drawTextureRounded(tex,
            {c.x - iconSz * 0.5f, c.y - iconSz * 0.5f, iconSz, iconSz},
            0.f, m_iconChromeTint.withAlpha(m_opacity));
        if (focus > 0.001f) {
            const nxui::Color teal(0.07f, 0.72f, 0.67f, 1.f);
            const float ringPad = 4.f;
            ren.drawRoundedRectOutline(r.expanded(ringPad),
                teal.withAlpha(focus * m_opacity), side * 0.5f + ringPad, 2.6f);
        }
        return;
    }

    nxui::Rect cr = contentRect();
    // CardsNX cards give the name its own plate under the glyph, so the art
    // shrinks to the room above that plate instead of filling the square.
    // Long names wrap to two short lines instead of turning into "YouTu...",
    // the way a CardsNX card keeps a readable title.
    float labelScale = 0.40f;
    float labelH = 0.f;
    float glyphH = 1.f;
    if (m_cardStyle && m_labelFont && !m_label.empty()) {
        const float maxW = std::max(10.f, cr.width - 8.f);
        const std::uint64_t revision = m_labelFont->revision();
        const bool cacheHit = m_labelCacheValid
            && m_labelCacheFont == m_labelFont
            && m_labelCacheRevision == revision
            && m_labelCacheSource == m_label
            && std::abs(m_labelCacheMaxW - maxW) < 0.5f
            && std::abs(m_labelCacheCrH - cr.height) < 0.5f;
        if (!cacheHit) {
            m_labelLinesCache.clear();
            float scale = 0.40f;
            const float glyph = std::max(1.f, m_labelFont->measure("Ag").y);
            auto fitsAt = [&](const std::string& s, float sc) {
                return m_labelFont->measure(s).x * sc <= maxW;
            };
            if (fitsAt(m_label, scale)) {
                m_labelLinesCache.push_back(m_label);
            } else {
                // Split at the space that balances the two lines best.
                std::size_t best = std::string::npos;
                float bestW = 1e9f;
                for (std::size_t sp = m_label.find(' '); sp != std::string::npos;
                     sp = m_label.find(' ', sp + 1)) {
                    const std::string first = m_label.substr(0, sp);
                    const std::string second = m_label.substr(sp + 1);
                    const float w = std::max(m_labelFont->measure(first).x,
                                             m_labelFont->measure(second).x);
                    if (w < bestW) {
                        bestW = w;
                        best = sp;
                    }
                }
                if (best != std::string::npos) {
                    m_labelLinesCache.push_back(m_label.substr(0, best));
                    m_labelLinesCache.push_back(m_label.substr(best + 1));
                    scale = std::max(0.24f, std::min(scale,
                                                    maxW / std::max(1.f, bestW)));
                } else {
                    m_labelLinesCache.push_back(m_label);
                }
                for (auto& line : m_labelLinesCache)
                    line = fitLabel(m_labelFont, line, maxW, scale);
            }
            m_labelCacheSource = m_label;
            m_labelCacheFont = m_labelFont;
            m_labelCacheRevision = revision;
            m_labelCacheMaxW = maxW;
            m_labelCacheCrH = cr.height;
            m_labelCacheGlyphH = glyph;
            m_labelCacheScale = scale;
            m_labelCacheH = std::clamp(
                static_cast<float>(m_labelLinesCache.size()) * glyph * scale + 6.f,
                12.f, cr.height * 0.48f);
            m_labelCacheValid = true;
        }
        labelScale = m_labelCacheScale;
        labelH = m_labelCacheH;
        glyphH = m_labelCacheGlyphH;
    }
    const bool hasLabel = m_cardStyle && m_labelFont && !m_label.empty()
        && !m_labelLinesCache.empty();
    const float artH = std::max(1.f, cr.height - labelH - (hasLabel ? 2.f : 0.f));

    float iconSz = std::min(cr.width, artH);
    float ix = cr.x + (cr.width  - iconSz) * 0.5f;
    float iy = cr.y + (artH - iconSz) * 0.5f;

    // Square shortcuts set the chrome radius to 0; the old -4.f then went
    // negative and asked the renderer for an inverted corner.
    float iconCorner = m_iconCircular
        ? (iconSz * 0.5f)
        : std::clamp(cornerRadius() - 4.f, 0.f, iconSz * 0.5f);

    const float focus = std::clamp(m_focus, 0.f, 1.f);
    if (m_haloStyle && focus > 0.001f) {
        // CardsNX's Halo layout brings the chosen card forward: a soft wash
        // under the glyph plus one bright ring, and the art itself lifts a
        // little. It is drawn inside the button so neighbours never shift.
        const float grow = iconSz * 0.05f * focus;
        const nxui::Rect halo{ix - grow * 0.5f - 3.f, iy - grow * 0.5f - 3.f,
                              iconSz + grow + 6.f, iconSz + grow + 6.f};
        const float haloCorner = std::min(iconCorner + grow * 0.5f + 3.f,
                                          halo.height * 0.5f);
        ren.drawRoundedRect(halo, m_haloColor.withAlpha(0.12f * focus * m_opacity), haloCorner);
        ren.drawRoundedRectOutline(halo,
                                   m_haloColor.withAlpha(0.62f * focus * m_opacity),
                                   haloCorner, 2.f);
        ix -= grow * 0.5f;
        iy -= grow * 0.5f;
        iconSz += grow;
        iconCorner = std::min(iconCorner + grow * 0.5f, iconSz * 0.5f);
    }
    ren.drawTextureRounded(tex, {ix, iy, iconSz, iconSz},
                           iconCorner,
                           m_iconTint.withAlpha(m_iconTint.a * m_opacity));

    if (hasLabel) {
        const float bandY = cr.y + cr.height - labelH;
        const nxui::Rect band{cr.x + 1.f, bandY, cr.width - 2.f, labelH - 1.f};
        ren.drawRoundedRect(band,
                            m_labelPlateColor.withAlpha(m_labelPlateColor.a * m_opacity),
                            std::max(4.f, std::min(iconCorner * 0.6f, band.height * 0.5f)));

        const float lineH = glyphH * labelScale;
        float ty = band.y + (band.height - lineH * static_cast<float>(m_labelLinesCache.size())) * 0.5f;
        for (const auto& line : m_labelLinesCache) {
            const float tx = band.x + (band.width - m_labelFont->measure(line).x * labelScale) * 0.5f;
            ren.drawText(line, {tx, ty}, m_labelFont,
                         m_labelColor.withAlpha(m_labelColor.a * m_opacity), labelScale);
            ty += lineH;
        }
    }

    // The glass pill is gone, so its rim light sits on the glyph instead of
    // circling an empty plate around it. When the strip plate owns the chrome
    // it sets this colour transparent, which skips the rim entirely.
    if (m_opacity > 0.01f && highlightColor().a > 0.001f) {
        const nxui::Rect iconRect{ix, iy, iconSz, iconSz};
        ren.drawRoundedRectOutline(
            iconRect.shrunk(0.5f),
            highlightColor().withAlpha(highlightColor().a * 0.65f * m_opacity),
            std::max(0.f, iconCorner - 0.5f), 1.f);
    }
}
