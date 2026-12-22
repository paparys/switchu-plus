#include "AppletButton.hpp"
#include "../ui/ChromeTokens.hpp"
#include <nxui/core/Renderer.hpp>
#include <algorithm>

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

void AppletButton::onContentRender(nxui::Renderer& ren) {
    nxui::Texture* tex = m_icon;
    if (m_drawContrastMask && m_iconContrastMask && m_iconContrastMask->valid())
        tex = m_iconContrastMask;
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
