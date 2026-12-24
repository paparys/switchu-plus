#pragma once
#include "AdaptiveIconLoad.hpp"
#include <nxui/widgets/GlassWidget.hpp>
#include <nxui/core/Font.hpp>
#include <nxui/core/Texture.hpp>
#include <nxui/core/I18n.hpp>
#include <nxui/core/Types.hpp>
#include <cstdint>
#include <string>
#include <vector>



class AppletButton : public nxui::GlassWidget {
public:
    AppletButton();
    ~AppletButton() override;

    void setIcon(nxui::Texture* tex)        { m_icon = tex; }
    void setIconCircular(bool enabled)      { m_iconCircular = enabled; }
    // When true, chrome tint (textPrimary) is applied; colour icons leave this
    // false so multiply tint stays white (identity).
    void setIconAdaptive(bool adaptive) { m_iconAdaptive = adaptive; syncIconTint(); }
    void setIconChromeTint(const nxui::Color& tint) {
        m_iconChromeTint = tint;
        syncIconTint();
    }
    // Temporary override while a colourful WebP frame is showing.
    void setIconUsesColorArtwork(bool colorArt) {
        m_iconUsesColorArtwork = colorArt;
        syncIconTint();
    }
    // Colour-pack contrast adapt (Theme > Options). Mask is white×alpha twin.
    void setIconMeanLuma(float luma) { m_iconMeanLuma = luma; syncIconTint(); }
    void setIconContrastMask(nxui::Texture* mask) {
        m_iconContrastMask = mask;
        syncIconTint();
    }
    // When true (Theme > Options adapt + single-row hero), colour icons follow
    // chrome textPrimary — same hero-aware light/dark flip as mono HOME glyphs.
    void setColourContrastAdapt(bool enabled) {
        if (m_colourContrastAdapt == enabled)
            return;
        m_colourContrastAdapt = enabled;
        syncIconTint();
    }
    // Custom tint is baked into the glyph texture on reload; this flag is only
    // used so chrome-follow can still win while a hero is up.
    void setIconCustomTintEnabled(bool enabled) {
        if (m_iconCustomTint == enabled)
            return;
        m_iconCustomTint = enabled;
        syncIconTint();
    }
    bool iconAdaptive() const { return m_iconAdaptive; }
    nxui::Texture* icon() const             { return m_icon; }

    void setLabel(const std::string& l);
    void setLabelKey(const std::string& key, const std::string& fallback = "");
    const std::string& label() const    { return m_label; }

    // Shortcut layouts after CardsNX: Cards puts the glyph on a card with a
    // name plate under it; Halo also lifts and rings the focused card.
    void setCardStyle(bool enabled)        { m_cardStyle = enabled; invalidateLabelCache(); }
    void setHaloStyle(bool enabled)        { m_haloStyle = enabled; }
    // Switch HOME bottom row: round white shortcut plate with a coloured glyph
    // and a label under the focused button.
    void setSwitchStyle(bool enabled)      { m_switchStyle = enabled; invalidateLabelCache(); }
    void setWiiUStyle(bool enabled)        { m_wiiuStyle = enabled; invalidateLabelCache(); }
    // Wii HOME corner shortcuts: glossy white rounded buttons with grey lip.
    void setWiiStyle(bool enabled)         { m_wiiStyle = enabled; invalidateLabelCache(); }
    // 0..8 selects a Wii U applet glyph (TV, Mii, group, bag, globe, monitor,
    // chat, download, power); -1 draws the shortcut's own game artwork.
    void setWiiUIconIndex(int index)       { m_wiiuIconIndex = index; }
    int  wiiUIconIndex() const             { return m_wiiuIconIndex; }
    void setLabelFont(nxui::Font* font)    { m_labelFont = font; invalidateLabelCache(); }
    void setLabelColor(const nxui::Color& c)     { m_labelColor = c; }
    void setLabelPlateColor(const nxui::Color& c) { m_labelPlateColor = c; }
    void setHaloColor(const nxui::Color& c)      { m_haloColor = c; }

    void onFocusGained() override;
    void onFocusLost() override;

    bool hitTest(float sx, float sy) const { return m_rect.contains(sx, sy); }

protected:
    void onContentRender(nxui::Renderer& ren) override;
    void onContentUpdate(float dt) override;

private:
    void refreshLocalizedLabel();
    void syncIconTint();

    nxui::Texture* m_icon = nullptr;
    nxui::Texture* m_iconContrastMask = nullptr;
    nxui::Color    m_iconTint = nxui::Color::white();
    nxui::Color    m_iconChromeTint = nxui::Color::white();
    float          m_iconMeanLuma = 0.5f;
    bool           m_iconAdaptive = false;
    bool           m_iconUsesColorArtwork = false;
    bool           m_colourContrastAdapt = false;
    switchu::icons::ColourIconForce m_lastForce = switchu::icons::ColourIconForce::None;
    bool           m_iconCustomTint = false;
    bool           m_drawContrastMask = false;
    bool           m_iconCircular = false;
    bool           m_cardStyle = false;
    bool           m_haloStyle = false;
    bool           m_switchStyle = false;
    bool           m_wiiuStyle = false;
    bool           m_wiiStyle = false;
    int            m_wiiuIconIndex = -1;
    nxui::Font*    m_labelFont = nullptr;
    nxui::Color    m_labelColor {1.f, 1.f, 1.f, 1.f};
    nxui::Color    m_labelPlateColor {1.f, 1.f, 1.f, 0.10f};
    nxui::Color    m_haloColor {1.f, 1.f, 1.f, 0.65f};
    float          m_focus = 0.f;
    float          m_focusTarget = 0.f;
    std::string    m_label;
    std::string    m_labelSource;
    std::string    m_labelKey;
    std::string    m_labelFallback;
    bool           m_useLabelKey = false;
    int            m_i18nListenerId = -1;

    // Card-style shortcut label layout. Splitting and fitting the name is a
    // few measurements plus substrings, so keep the result per label/size.
    std::vector<std::string> m_labelLinesCache;
    std::string    m_labelCacheSource;
    nxui::Font*    m_labelCacheFont = nullptr;
    std::uint64_t  m_labelCacheRevision = 0;
    float          m_labelCacheMaxW = -1.f;
    float          m_labelCacheCrH = -1.f;
    float          m_labelCacheGlyphH = 0.f;
    float          m_labelCacheScale = 0.f;
    float          m_labelCacheH = 0.f;
    bool           m_labelCacheValid = false;
    void invalidateLabelCache() { m_labelCacheValid = false; }
};
