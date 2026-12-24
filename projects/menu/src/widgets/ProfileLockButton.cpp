#include "ProfileLockButton.hpp"
#include "ProfileDrawing.hpp"

#include <nxui/core/I18n.hpp>

#include <algorithm>

ProfileLockButton::ProfileLockButton() {
    setTag("profileLock");
    setFocusable(true);
    setCornerRadius(26.f);
    setPadding(6.f);
    // Flat capsule: the theme colour, alpha and the panel's own rim stay, but
    // the plate no longer samples or blurs the scene behind it.
    setBlurEnabled(false);
    setPanelOpacity(0.90f);
    setBorderWidth(1.8f);
    setBaseColor(nxui::Color(0.20f, 0.22f, 0.28f, 0.94f));
    setBorderColor(nxui::Color::white().withAlpha(0.24f));
    setHighlightColor(nxui::Color::white().withAlpha(0.08f));
    refreshAccessibility();
}

void ProfileLockButton::setTheme(const nxui::Theme* theme) {
    m_theme = theme;
    if (!theme)
        return;
    setBaseColor(theme->iconDefault.withAlpha(theme->mode == nxui::ThemeMode::Dark ? 0.92f : 0.94f));
    setBorderColor(theme->panelBorder);
    setHighlightColor(theme->panelHighlight);
}

void ProfileLockButton::setSwitchStyle(bool enabled) {
    if (m_switchStyle == enabled)
        return;
    m_switchStyle = enabled;
    setPadding(enabled ? 0.f : 6.f);
    setCornerRadius(enabled ? 25.f : 26.f);
    setBackgroundVisible(!enabled);
    setBorderWidth(enabled ? 0.f : 1.8f);
}

void ProfileLockButton::setWiiUStyle(bool enabled) {
    if (m_wiiuStyle == enabled)
        return;
    m_wiiuStyle = enabled;
    if (enabled) {
        m_switchStyle = false;
        setPadding(0.f);
        setCornerRadius(24.f);
        setBackgroundVisible(false);
        setBorderWidth(0.f);
        setBaseColor(nxui::Color(0.99f, 0.99f, 0.99f, 1.f));
        setBorderColor(nxui::Color(0.f, 0.f, 0.f, 0.22f));
    } else {
        setPadding(6.f);
        setCornerRadius(26.f);
        setBackgroundVisible(true);
        setBorderWidth(1.8f);
        if (m_theme) {
            setBaseColor(m_theme->iconDefault.withAlpha(
                m_theme->mode == nxui::ThemeMode::Dark ? 0.92f : 0.94f));
            setBorderColor(m_theme->panelBorder);
            setHighlightColor(m_theme->panelHighlight);
        }
    }
}

void ProfileLockButton::setLockedProfile(std::shared_ptr<nxui::Texture> avatar,
                                         const std::string& nickname) {
    m_avatar = std::move(avatar);
    m_nickname = nickname;
    m_locked = true;
    refreshAccessibility();
}

void ProfileLockButton::clearLockedProfile() {
    m_avatar.reset();
    m_nickname.clear();
    m_locked = false;
    refreshAccessibility();
}

void ProfileLockButton::refreshAccessibility() {
    auto& i18n = nxui::I18n::instance();
    m_statusText = m_locked
        ? i18n.tr("profilelock.pill_locked", "Playing as") + " " + m_nickname
        : i18n.tr("profilelock.pill_unlocked", "Ask who's playing");
    setAccessibilityLabel(m_statusText);
    setAccessibilityRole(i18n.tr("accessibility.roles.profile", "profile"));
    setAccessibilityHint(i18n.tr("profilelock.button_hint", "A to change."));
}

void ProfileLockButton::onContentRender(nxui::Renderer& ren) {
    const float alpha = opacity();
    nxui::Rect avatarRect = (m_switchStyle || m_wiiuStyle)
        ? contentRect() : glassContentRect();
    float radius = 0.f;
    if (m_wiiuStyle) {
        // Wii U HOME user card: square white glossy frame with a soft shadow
        // and the Mii avatar inset inside, matching the top-left tile.
        const nxui::Rect card = rect();
        const float cardSide = std::min(card.width, card.height);
        const float cardRad = cardSide * 0.235f;
        ren.drawRoundedRect({card.x + 2.f, card.y + 4.f, card.width, card.height},
            nxui::Color(0.f, 0.f, 0.f, 0.20f * alpha), cardRad);
        ren.drawRoundedRect(card,
            nxui::Color(0.94f, 0.95f, 0.96f, 0.94f * alpha), cardRad);
        const nxui::Rect frame = card.shrunk(cardSide * 0.035f);
        ren.drawRoundedRect(frame,
            nxui::Color(0.995f, 0.997f, 1.f, 0.99f * alpha),
            std::max(0.f, cardRad - cardSide * 0.035f));
        ren.drawRoundedRect({frame.x + 3.f, frame.y + 2.5f,
                             std::max(0.f, frame.width - 6.f),
                             frame.height * 0.36f},
            nxui::Color(1.f, 1.f, 1.f, 0.72f * alpha),
            std::max(0.f, cardRad - cardSide * 0.06f));
        ren.drawRoundedRectOutline(card.shrunk(0.8f),
            nxui::Color(0.f, 0.f, 0.f, 0.24f * alpha), cardRad, 1.6f);
        const float inset = cardSide * 0.128f;
        avatarRect = card.shrunk(inset);
        radius = std::max(3.f, cardRad - inset * 0.72f);
        ren.drawRoundedRect(avatarRect,
            nxui::Color(0.72f, 0.76f, 0.78f, 0.95f * alpha), radius);
    } else {
        const float side = std::min(avatarRect.width, avatarRect.height);
        if (!m_switchStyle)
            avatarRect.x += (avatarRect.width - side) * 0.5f;
        avatarRect.y += (avatarRect.height - side) * 0.5f;
        avatarRect.width = side;
        avatarRect.height = side;
        radius = m_switchStyle
            ? side * 0.5f
            : std::max(0.f, cornerRadius() - padding().top);
    }

    if (m_locked && m_avatar && m_avatar->valid()) {
        ren.drawTextureRounded(m_avatar.get(), avatarRect, radius,
                               nxui::Color::white().withAlpha(alpha));
    } else {
        const nxui::Color fill = m_wiiuStyle
            ? nxui::Color(0.78f, 0.82f, 0.84f, 0.95f * alpha)
            : (m_theme
                ? m_theme->panelBase.withAlpha(0.55f * alpha)
                : nxui::Color(0.42f, 0.42f, 0.50f, 0.42f * alpha));
        ren.drawRoundedRect(avatarRect, fill, radius);
        const nxui::Color glyph = m_theme
            ? m_theme->textSecondary.withAlpha(0.70f * alpha)
            : nxui::Color::white().withAlpha(0.70f * alpha);
        switchu::ui::drawProfileSilhouette(ren, avatarRect.shrunk(
            std::min(avatarRect.width, avatarRect.height) * 0.12f), glyph);
    }
    // Switch HOME: the user icon is a round avatar with a white rim.
    if (m_switchStyle && alpha > 0.01f) {
        ren.drawRoundedRectOutline(avatarRect,
            nxui::Color(1.f, 1.f, 1.f, 0.95f * alpha), radius, 2.2f);
    }
    // Wii U HOME: fine inner rim around the inset avatar.
    if (m_wiiuStyle && alpha > 0.01f) {
        ren.drawRoundedRectOutline(avatarRect.shrunk(0.5f),
            nxui::Color(1.f, 1.f, 1.f, 0.85f * alpha), radius, 1.8f);
    }
}
