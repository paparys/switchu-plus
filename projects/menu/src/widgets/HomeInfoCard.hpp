#pragma once

#include <nxui/widgets/GlassWidget.hpp>
#include <nxui/core/Font.hpp>
#include <nxui/core/Types.hpp>
#include <string>
#include <unordered_map>

namespace nxui { class Texture; }

// Bottom HOME card for the focused game: cover, title, play time, version and
// a Play pill. DOWN from the cover row focuses it; A (or tapping the pill)
// launches the same game. Colours come from the live chrome (theme + accent +
// opacity tint), and the panel itself is a normal GlassWidget so the Opacity
// tab's "solid" mode applies to it like every other plate.
class HomeInfoCard : public nxui::GlassWidget {
public:
    HomeInfoCard();

    void setFont(nxui::Font* font) {
        m_font = font;
        m_measureTitle.clear();
        m_measureTitleWidth = -1.f;
        m_titleFits.clear();
        m_textCacheDirty = true;
    }
    void setSmallFont(nxui::Font* font) {
        m_smallFont = font;
        m_measureVersion.clear();
        m_measurePlaytime.clear();
        m_measurePlayLabel.clear();
        m_textCacheDirty = true;
    }
    void setTextColor(const nxui::Color& c) { m_textColor = c; }
    void setSecondaryTextColor(const nxui::Color& c) { m_secondaryColor = c; }
    void setAccentColor(const nxui::Color& c) { m_accentColor = c; }
    // The thumbnail is a game icon, so its seat follows the tile-shadow sliders.
    void setIconShadow(float offsetY, float alpha) {
        m_iconShadowOffset = offsetY;
        m_iconShadowAlpha = alpha;
    }

    void setInfo(nxui::Texture* cover, const std::string& title,
                 const std::string& playtime, const std::string& state,
                 const std::string& version, const std::string& playLabel);
    // Follows the row's artwork during a scroll without rebuilding any text.
    void setCover(nxui::Texture* cover) {
        if (m_cover != cover)
            m_cover = cover;
    }
    // Touch targets for the Play pill and the "..." options circle. The app
    // claims these taps before the grid sees them, so a tap acts instead of
    // starting a carousel drag.
    bool playButtonContains(float x, float y) const;
    bool moreButtonContains(float x, float y) const;
    // LEFT/RIGHT moves the card's internal focus between Play and options.
    void setMoreSelected(bool selected) { m_moreSelected = selected; }
    bool moreSelected() const { return m_moreSelected; }

protected:
    void onRender(nxui::Renderer& ren) override;
    void onContentRender(nxui::Renderer& ren) override;
    void onFocusGained() override { m_focused = true; }
    void onFocusLost() override { m_focused = false; m_moreSelected = false; }

private:
    // Ellipsized strings and their measurements are stable for a given card
    // width. Rebuilding them every frame allocated and re-measured text even
    // when nothing changed, which showed up as a hitch while the row moved.
    void ensureTextCache();
    // Cheap two-layer card shadow that follows the shared panel-shadow setting.
    void drawCardShadow(nxui::Renderer& ren);

    nxui::Font*   m_font = nullptr;
    nxui::Font*   m_smallFont = nullptr;
    nxui::Texture* m_cover = nullptr;
    std::string   m_title;
    std::string   m_playtime;
    std::string   m_state;
    std::string   m_version;
    std::string   m_playLabel;
    nxui::Color   m_textColor {1.f, 1.f, 1.f, 1.f};
    nxui::Color   m_secondaryColor {0.80f, 0.82f, 0.88f, 1.f};
    nxui::Color   m_accentColor {0.32f, 0.56f, 0.96f, 1.f};
    float         m_iconShadowOffset = 6.f;
    float         m_iconShadowAlpha = 0.20f;
    // Text is only measured when the card receives new info or its width
    // changes. The per-frame draw path skips the string comparisons otherwise.
    float         m_textCacheWidth = -1.f;
    bool          m_textCacheDirty = true;
    // Each key below is the last value measured for that part of the card.
    // A game change then re-measures only the title, not the version, play
    // time and Play label that did not change.
    std::string   m_measureTitle;
    std::string   m_measureVersion;
    std::string   m_measurePlaytime;
    std::string   m_measurePlayLabel;
    float         m_measureTitleWidth = -1.f;
    struct TitleFit {
        std::string text;
        float height = 0.f;
    };
    // A title that was fitted once is instant when scrolled back to.
    std::unordered_map<std::string, TitleFit> m_titleFits;
    std::string   m_titleShown;
    std::string   m_versionShown;
    float         m_versionShownW = 0.f;
    float         m_versionShownH = 0.f;
    float         m_titleShownH = 0.f;
    float         m_chipW = 0.f;
    float         m_playtimeW = 0.f;
    nxui::Vec2    m_playLabelSize {};
    bool          m_focused = false;
    bool          m_moreSelected = false;
};
