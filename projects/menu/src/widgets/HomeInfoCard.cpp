#include "HomeInfoCard.hpp"

#include <nxui/core/Renderer.hpp>
#include <nxui/core/Texture.hpp>
#include "ui/ChromeTokens.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

constexpr float kTitleScale = 1.18f;
constexpr float kTitleBandTop = 8.f;
constexpr float kTitleBandH = 38.f;
constexpr float kMetaY = 51.f;
constexpr float kMetaScale = 0.92f;

std::string ellipsize(nxui::Font* font, const std::string& text, float maxWidth) {
    if (!font || maxWidth <= 1.f || font->measure(text).x <= maxWidth)
        return text;
    constexpr const char* suffix = "...";

    // Find the longest UTF-8 prefix that fits with the suffix. The old loop
    // removed one codepoint at a time and measured every reduction, which cost
    // dozens of measurements on each game during a fast scroll. A binary search
    // over codepoint boundaries gives the same string in about six measurements.
    std::vector<std::size_t> starts;
    starts.reserve(text.size() + 1);
    for (std::size_t i = 0; i < text.size();) {
        starts.push_back(i);
        ++i;
        while (i < text.size()
               && (static_cast<unsigned char>(text[i]) & 0xC0u) == 0x80u)
            ++i;
    }
    starts.push_back(text.size());

    std::size_t low = 0;
    std::size_t high = starts.size() - 1;
    while (low < high) {
        const std::size_t mid = low + (high - low + 1) / 2;
        const std::string candidate =
            text.substr(0, starts[mid]) + suffix;
        if (font->measure(candidate).x <= maxWidth)
            low = mid;
        else
            high = mid - 1;
    }
    if (low == 0)
        return suffix;
    return text.substr(0, starts[low]) + suffix;
}

float luma(const nxui::Color& c) {
    return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
}

} // namespace

HomeInfoCard::HomeInfoCard() {
    setCornerRadius(26.f);
    setBorderWidth(1.f);
    // The universal Opacity setting owns this plate, like every other panel.
    // Do not multiply it by a separate card or capsule strength.
    setPanelOpacity(1.f);
    setBlurEnabled(false);
    setFocusable(false);
    setAccessibilityRole("button");
}

void HomeInfoCard::setInfo(nxui::Texture* cover, const std::string& title,
                           const std::string& playtime, const std::string& state,
                           const std::string& version, const std::string& playLabel) {
    m_cover = cover;
    m_title = title;
    m_playtime = playtime;
    m_state = state;
    m_version = version;
    m_playLabel = playLabel;
    m_textCacheDirty = true;
}

void HomeInfoCard::ensureTextCache() {
    if (!m_textCacheDirty && m_textCacheWidth == m_rect.width)
        return;
    m_textCacheDirty = false;
    m_textCacheWidth = m_rect.width;
    constexpr float kVersionScale = 0.76f;
    const float textX = m_rect.x + 14.f + 80.f + 16.f;

    // Version chip. It changes only when the version string changes, so its
    // measurement survives every title change.
    if (m_version != m_measureVersion) {
        m_measureVersion = m_version;
        m_versionShown.clear();
        m_versionShownW = 0.f;
        m_versionShownH = 0.f;
        m_chipW = 0.f;
        if (m_smallFont && !m_version.empty()) {
            m_versionShown = ellipsize(m_smallFont, m_version,
                                       92.f / kVersionScale);
            const nxui::Vec2 size = m_smallFont->measure(m_versionShown);
            m_versionShownW = size.x * kVersionScale;
            m_versionShownH = size.y * kVersionScale;
            m_chipW = 11.f + 6.f + m_versionShownW + 12.f;
        }
    }

    const float titleRight = m_versionShown.empty()
        ? m_rect.right() - 16.f
        : m_rect.right() - 16.f - m_chipW - 14.f;
    const float textW = std::max(40.f, titleRight - textX);
    if (m_title != m_measureTitle || textW != m_measureTitleWidth) {
        m_measureTitle = m_title;
        m_measureTitleWidth = textW;
        m_titleShown.clear();
        m_titleShownH = 0.f;
        if (m_font && !m_title.empty()) {
            const std::string key = m_title + '\x1f'
                + std::to_string(static_cast<int>(textW));
            const auto fit = m_titleFits.find(key);
            if (fit != m_titleFits.end()) {
                m_titleShown = fit->second.text;
                m_titleShownH = fit->second.height;
            } else {
                m_titleShown = ellipsize(m_font, m_title,
                                         textW / kTitleScale);
                m_titleShownH = m_font->measure(m_titleShown).y * kTitleScale;
                if (m_titleFits.size() >= 64)
                    m_titleFits.clear();
                m_titleFits.emplace(key, TitleFit{m_titleShown, m_titleShownH});
            }
        }
    }

    // Play time and Play label are shared by most games. Measure them only
    // when their text changes, not once per crossed tile.
    if (m_playtime != m_measurePlaytime) {
        m_measurePlaytime = m_playtime;
        m_playtimeW = m_smallFont
            ? m_smallFont->measure(m_playtime).x : 0.f;
    }
    if (m_playLabel != m_measurePlayLabel) {
        m_measurePlayLabel = m_playLabel;
        m_playLabelSize = m_smallFont
            ? m_smallFont->measure(m_playLabel) : nxui::Vec2{};
    }
}

bool HomeInfoCard::playButtonContains(float x, float y) const {
    // Matches the pill rectangle drawn below.
    return nxui::Rect{m_rect.x + 14.f, m_rect.y + 100.f, 218.f, 38.f}
        .contains(x, y);
}

bool HomeInfoCard::moreButtonContains(float x, float y) const {
    // Play pill (218 wide) + 10 gap; matches the circle drawn below.
    return nxui::Rect{m_rect.x + 242.f, m_rect.y + 100.f, 38.f, 38.f}
        .contains(x, y);
}

void HomeInfoCard::drawCardShadow(nxui::Renderer& ren) {
    const float strength = std::clamp(ren.panelShadowPct() / 100.f, 0.f, 1.f);
    if (strength <= 0.001f || m_opacity <= 0.001f
        || m_rect.width <= 1.f || m_rect.height <= 1.f)
        return;
    // Two layers instead of the generic three-layer panel shadow: the card is
    // wide and sits over moving art, so a short halo is enough and stays cheap.
    const float spread = 2.f + 4.f * strength;
    const float radius = cornerRadius();
    ren.drawRoundedRect(
        {m_rect.x - spread, m_rect.y + 3.f + spread * 0.45f,
         m_rect.width + spread * 2.f, m_rect.height + spread * 2.f},
        nxui::Color(0.f, 0.f, 0.f, 0.10f * strength * m_opacity),
        radius + spread);
    ren.drawRoundedRect(
        {m_rect.x, m_rect.y + 3.f, m_rect.width, m_rect.height},
        nxui::Color(0.f, 0.f, 0.f, 0.07f * strength * m_opacity),
        radius);
}

void HomeInfoCard::onRender(nxui::Renderer& ren) {
    drawCardShadow(ren);
    nxui::GlassWidget::onRender(ren);
}

void HomeInfoCard::onContentRender(nxui::Renderer& ren) {
    if (m_rect.width <= 1.f || m_rect.height <= 1.f)
        return;
    const float op = m_opacity;
    if (op <= 0.001f)
        return;

    const float pad = 14.f;
    const float cover = 80.f;
    const nxui::Rect art{m_rect.x + pad, m_rect.y + pad, cover, cover};
    // The thumbnail is a game icon: its seat follows the tile-shadow depth and
    // strength. Depth 0 removes it completely.
    if (m_iconShadowOffset > 0.01f && m_iconShadowAlpha > 0.001f) {
        const float seatY = 2.f + m_iconShadowOffset * 0.25f;
        const float seatAlpha = std::min(0.30f, m_iconShadowAlpha * 1.1f);
        ren.drawRoundedRect({art.x - 1.f, art.y + seatY,
                             art.width + 2.f, art.height + 2.f},
                            nxui::Color(0.f, 0.f, 0.f, seatAlpha * op),
                            switchu::ui::chrome::kRadiusRow + 1.f);
    }
    if (m_cover && m_cover->valid()) {
        // Centre-crop a non-square custom icon instead of stretching it. The
        // card keeps a square face even when the source image is not square.
        const float texW = static_cast<float>(m_cover->width());
        const float texH = static_cast<float>(m_cover->height());
        const float side = std::min(texW, texH);
        const nxui::Rect src{(texW - side) * 0.5f, (texH - side) * 0.5f,
                             side, side};
        ren.drawTextureSubRounded(m_cover, src, art,
                                  switchu::ui::chrome::kRadiusRow,
                                  nxui::Color::white().withAlpha(op));
    } else {
        ren.drawRoundedRect(art, m_accentColor.withAlpha(0.16f * op),
                            switchu::ui::chrome::kRadiusRow);
        ren.drawRoundedRect(art, nxui::Color(1.f, 1.f, 1.f, 0.05f * op),
                            switchu::ui::chrome::kRadiusRow);
        const nxui::Vec2 c{art.x + art.width * 0.5f,
                           art.y + art.height * 0.5f};
        ren.drawTriangle({c.x - 6.f, c.y - 9.f},
                         {c.x - 6.f, c.y + 9.f},
                         {c.x + 10.f, c.y},
                         nxui::Color::white().withAlpha(0.42f * op));
    }
    ren.drawRoundedRectOutline(art, nxui::Color(1.f, 1.f, 1.f, 0.13f * op),
                               switchu::ui::chrome::kRadiusRow, 1.f);

    const float textX = art.right() + 16.f;
    const float padRight = 16.f;
    ensureTextCache();

    // Draw every shape before the text strings. Text strings are separate
    // cached textures, and each bind flushes the renderer's vertex batch.
    // Mixing shapes between strings forced an extra draw call per switch.

    // Version as a small chip on the top-right keeps the left column to title
    // and play time instead of stacking three text sizes over each other.
    nxui::Rect chip{};
    if (!m_versionShown.empty()) {
        chip = {m_rect.right() - padRight - m_chipW, m_rect.y + 12.f,
                m_chipW, 24.f};
        ren.drawRoundedRect(chip, nxui::Color(1.f, 1.f, 1.f, 0.055f * op),
                            switchu::ui::chrome::kRadiusControl);
        ren.drawRoundedRectOutline(chip, m_secondaryColor.withAlpha(0.14f * op),
                                   switchu::ui::chrome::kRadiusControl, 1.f);
        ren.drawCircle({chip.x + 11.f, chip.y + chip.height * 0.5f},
                       2.2f, m_accentColor.withAlpha(0.90f * op), 12);
    }

    const nxui::Rect pill{m_rect.x + pad, m_rect.y + 100.f, 218.f, 38.f};
    ren.drawRoundedRect(pill, m_accentColor.withAlpha(0.94f * op),
                        switchu::ui::chrome::kRadiusPill);
    // Thin inner rim reads as a bevel without needing a second fill colour.
    ren.drawRoundedRectOutline(pill.shrunk(1.f),
                               nxui::Color(1.f, 1.f, 1.f, 0.10f * op),
                               switchu::ui::chrome::kRadiusPill, 1.f);
    const float cy = pill.y + pill.height * 0.5f;
    ren.drawTriangle({pill.x + 24.f, cy - 7.f},
                     {pill.x + 24.f, cy + 7.f},
                     {pill.x + 37.f, cy},
                     nxui::Color::white().withAlpha(op));

    const nxui::Rect more{pill.right() + 10.f, pill.y, 38.f, 38.f};
    ren.drawRoundedRect(more, nxui::Color(1.f, 1.f, 1.f, 0.07f * op),
                        switchu::ui::chrome::kRadiusPill);
    ren.drawRoundedRectOutline(more, m_secondaryColor.withAlpha(0.20f * op),
                               switchu::ui::chrome::kRadiusPill, 1.f);
    for (int i = -1; i <= 1; ++i) {
        ren.drawCircle({more.x + 19.f + static_cast<float>(i) * 5.5f,
                        more.y + 19.f},
                       1.8f, m_textColor.withAlpha(0.80f * op), 10);
    }
    // Meta separator dot: drawn with the shapes so the play-time and state
    // labels stay back-to-back in the text batch.
    if (m_smallFont && !m_playtime.empty() && !m_state.empty()) {
        const float dotX = textX + m_playtimeW * kMetaScale;
        ren.drawCircle({dotX + 9.f, m_rect.y + kMetaY + 7.f}, 1.7f,
                       m_secondaryColor.withAlpha(0.55f * op), 10);
    }

    // The app hides the selection cursor while the card owns focus; these
    // outlines are the focus cues instead: the panel, plus the selected action.
    // They draw before the labels: the outlines sit on the card and pill edges
    // and never cover the text inside.
    if (m_focused) {
        ren.drawRoundedRectOutline(m_rect.shrunk(1.5f),
                                   m_accentColor.withAlpha(
                                       switchu::ui::chrome::kFocusRingAlpha * op),
                                   cornerRadius(),
                                   switchu::ui::chrome::kFocusRingWidth);
        const nxui::Rect& selected = m_moreSelected ? more : pill;
        ren.drawRoundedRectOutline(selected.expanded(2.f),
                                   m_textColor.withAlpha(0.95f * op),
                                   switchu::ui::chrome::kRadiusPill,
                                   switchu::ui::chrome::kFocusRingWidth);
    }

    if (m_smallFont && !m_versionShown.empty()) {
        ren.drawText(m_versionShown,
                     {chip.x + 19.f,
                      chip.y + (chip.height - m_versionShownH) * 0.5f},
                     m_smallFont,
                     m_secondaryColor.withAlpha(0.82f * op), 0.76f);
    }

    if (m_font && !m_titleShown.empty()) {
        // Centre the title's line box in its own band. The old top-anchored draw
        // ended below the meta row, so long names visually collided with it.
        const float titleY = m_rect.y + kTitleBandTop
            + std::max(0.f, (kTitleBandH - m_titleShownH) * 0.5f);
        ren.drawText(m_titleShown, {textX, titleY}, m_font,
                     m_textColor.withAlpha(op), kTitleScale);
    }

    if (m_smallFont) {
        const float metaScale = kMetaScale;
        const float metaY = m_rect.y + kMetaY;
        float metaX = textX;
        if (!m_playtime.empty()) {
            ren.drawText(m_playtime, {metaX, metaY}, m_smallFont,
                         m_textColor.withAlpha(0.95f * op), metaScale);
            metaX += m_playtimeW * metaScale;
            if (!m_state.empty()) {
                ren.drawText(m_state, {metaX + 17.f, metaY}, m_smallFont,
                             m_secondaryColor.withAlpha(0.86f * op), metaScale);
            }
        } else if (!m_state.empty()) {
            ren.drawText(m_state, {metaX, metaY}, m_smallFont,
                         m_secondaryColor.withAlpha(0.86f * op), metaScale);
        }
    }

    if (m_smallFont && !m_playLabel.empty()) {
        const float playScale = 0.92f;
        const nxui::Color onAccent = luma(m_accentColor) > 0.66f
            ? nxui::Color(0.06f, 0.07f, 0.09f, op)
            : nxui::Color(1.f, 1.f, 1.f, op);
        ren.drawText(m_playLabel,
                     {pill.x + 48.f,
                      pill.y + (pill.height - m_playLabelSize.y * playScale) * 0.5f},
                     m_smallFont, onAccent, playScale);
    }
}
