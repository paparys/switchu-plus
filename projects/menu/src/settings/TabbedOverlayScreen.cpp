#include "TabbedOverlayScreen.hpp"
#include "core/FrameProfiler.hpp"
#include "core/UiTokens.hpp"
#include "SettingItemWidgets.hpp"
#include "core/DebugLog.hpp"
#include <nxui/core/I18n.hpp>
#include <nxui/core/Renderer.hpp>
#include <nxui/widgets/GlassBox.hpp>
#include <nxui/widgets/Label.hpp>
#include <switch.h>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include "ui/ChromeTokens.hpp"
#include "ui/DrawChrome.hpp"
#include "ui/TextFit.hpp"

namespace chrome = switchu::ui::chrome;

static constexpr float kSettingsBlurRadius = 6.0f;
static constexpr int kSettingsBlurIter = 1;

namespace {

static constexpr float kTabCardGap = 10.f;
static constexpr float kContentCardInsetX = 8.f;
static constexpr float kContentCardInsetY = 8.f;

// Console settings keep the theme accent but sit on a calmer, nearly neutral
// surface. A fully tinted panel made every category look like the wallpaper;
// PlayStation-style settings read as their own quiet workspace.
nxui::Color settingsSurface(const nxui::Theme* theme, float alpha) {
    if (!theme)
        return nxui::Color(0.055f, 0.062f, 0.075f, alpha);
    const bool dark = theme->mode == nxui::ThemeMode::Dark;
    const nxui::Color target = dark
        ? nxui::Color(0.050f, 0.058f, 0.072f, 1.f)
        : nxui::Color(0.930f, 0.938f, 0.955f, 1.f);
    return nxui::Color::lerp(theme->panelBase, target, dark ? 0.52f : 0.34f)
        .withAlpha(alpha);
}

constexpr size_t kWrapHeightCacheLimit = 256;
std::unordered_map<std::string, float> g_wrapHeightCache;

std::string wrapHeightCacheKey(nxui::Font* font, const std::string& label, float labelWidth) {
    return std::to_string((std::uintptr_t)font)
         + "\n" + std::to_string(font ? font->revision() : 0)
         + "\n" + std::to_string((int)std::lround(labelWidth * 4.f))
         + "\n" + label;
}

static void drawTabGlyph(nxui::Renderer& ren,
                         TabbedOverlayScreen::TabGlyph glyph,
                         nxui::Vec2 c,
                         const nxui::Color& color,
                         float scale) {
    using Glyph = TabbedOverlayScreen::TabGlyph;
    const float s = scale;
    const float t = 1.7f * s;
    switch (glyph) {
    case Glyph::System: {
        ren.drawCircle(c, 7.2f * s, color.withAlpha(color.a * 0.18f));
        ren.drawCircle(c, 3.2f * s, color);
        for (int i = 0; i < 6; ++i) {
            const float a = (float)i * (3.14159265f / 3.f);
            const nxui::Vec2 a0 = {c.x + std::cos(a) * 5.2f * s, c.y + std::sin(a) * 5.2f * s};
            const nxui::Vec2 a1 = {c.x + std::cos(a) * 9.0f * s, c.y + std::sin(a) * 9.0f * s};
            ren.drawLine(a0, a1, color, t);
        }
        break;
    }
    case Glyph::Accessibility: {
        ren.drawCircle({c.x, c.y - 6.0f * s}, 2.4f * s, color);
        ren.drawLine({c.x, c.y - 3.2f * s}, {c.x, c.y + 2.5f * s}, color, t);
        ren.drawLine({c.x - 5.5f * s, c.y - 0.5f * s}, {c.x + 5.5f * s, c.y - 0.5f * s}, color, t);
        ren.drawLine({c.x, c.y + 2.5f * s}, {c.x - 4.0f * s, c.y + 8.5f * s}, color, t);
        ren.drawLine({c.x, c.y + 2.5f * s}, {c.x + 4.0f * s, c.y + 8.5f * s}, color, t);
        break;
    }
    case Glyph::Storage: {
        ren.drawRoundedRect({c.x - 8.5f * s, c.y - 7.5f * s, 17.f * s, 5.2f * s}, color, 1.6f * s);
        ren.drawRoundedRect({c.x - 8.5f * s, c.y - 1.6f * s, 17.f * s, 5.2f * s},
                            color.withAlpha(color.a * 0.78f), 1.6f * s);
        ren.drawRoundedRect({c.x - 8.5f * s, c.y + 4.3f * s, 17.f * s, 5.2f * s},
                            color.withAlpha(color.a * 0.55f), 1.6f * s);
        break;
    }
    case Glyph::Audio: {
        ren.drawRoundedRect({c.x - 8.0f * s, c.y - 2.8f * s, 4.8f * s, 5.6f * s}, color, 1.2f * s);
        ren.drawTriangle({c.x - 3.4f * s, c.y - 6.2f * s},
                         {c.x + 2.8f * s, c.y},
                         {c.x - 3.4f * s, c.y + 6.2f * s}, color);
        for (float r : {5.5f * s, 8.5f * s}) {
            ren.drawLine({c.x + 3.5f * s, c.y - r * 0.55f},
                         {c.x + 3.5f * s + r * 0.35f, c.y - r}, color, t);
            ren.drawLine({c.x + 3.5f * s, c.y + r * 0.55f},
                         {c.x + 3.5f * s + r * 0.35f, c.y + r}, color, t);
        }
        break;
    }
    case Glyph::Display: {
        ren.drawRoundedRect({c.x - 9.0f * s, c.y - 6.5f * s, 18.f * s, 12.5f * s},
                            color.withAlpha(color.a * 0.22f), 2.2f * s);
        ren.drawRoundedRectOutline({c.x - 9.0f * s, c.y - 6.5f * s, 18.f * s, 12.5f * s},
                                   color, 2.2f * s, t);
        ren.drawLine({c.x - 3.5f * s, c.y + 8.0f * s}, {c.x + 3.5f * s, c.y + 8.0f * s}, color, t);
        ren.drawLine({c.x, c.y + 6.0f * s}, {c.x, c.y + 8.0f * s}, color, t);
        break;
    }
    case Glyph::Internet: {
        ren.drawCircle(c, 1.6f * s, color);
        for (float r : {5.0f * s, 8.5f * s}) {
            constexpr int steps = 7;
            nxui::Vec2 prev;
            for (int i = 0; i <= steps; ++i) {
                const float deg = 225.f + (90.f * (float)i / (float)steps);
                const float rad = deg * (3.14159265f / 180.f);
                const nxui::Vec2 pt = {c.x + r * std::cos(rad), c.y + r * std::sin(rad)};
                if (i > 0) ren.drawLine(prev, pt, color, t);
                prev = pt;
            }
        }
        break;
    }
    case Glyph::SteamGridDb: {
        const float cell = 5.2f * s;
        const float gap = 1.6f * s;
        for (int row = 0; row < 2; ++row) {
            for (int col = 0; col < 2; ++col) {
                ren.drawRoundedRect({
                    c.x - cell - gap * 0.5f + (float)col * (cell + gap),
                    c.y - cell - gap * 0.5f + (float)row * (cell + gap),
                    cell, cell
                }, color, 1.2f * s);
            }
        }
        break;
    }
    case Glyph::Controllers: {
        const nxui::Rect body = {c.x - 10.f * s, c.y - 5.5f * s, 20.f * s, 11.f * s};
        ren.drawRoundedRect(body, color.withAlpha(color.a * 0.18f), 4.5f * s);
        ren.drawRoundedRectOutline(body, color, 4.5f * s, t);
        ren.drawCircle({c.x - 4.2f * s, c.y}, 1.7f * s, color);
        ren.drawCircle({c.x + 3.6f * s, c.y - 1.8f * s}, 1.2f * s, color);
        ren.drawCircle({c.x + 5.6f * s, c.y}, 1.2f * s, color);
        ren.drawCircle({c.x + 3.6f * s, c.y + 1.8f * s}, 1.2f * s, color);
        break;
    }
    case Glyph::Bluetooth: {
        ren.drawLine({c.x, c.y - 8.5f * s}, {c.x, c.y + 8.5f * s}, color, t);
        ren.drawLine({c.x, c.y - 8.5f * s}, {c.x + 5.5f * s, c.y - 3.5f * s}, color, t);
        ren.drawLine({c.x + 5.5f * s, c.y - 3.5f * s}, {c.x - 5.0f * s, c.y + 3.0f * s}, color, t);
        ren.drawLine({c.x - 5.0f * s, c.y - 3.0f * s}, {c.x + 5.5f * s, c.y + 3.5f * s}, color, t);
        ren.drawLine({c.x + 5.5f * s, c.y + 3.5f * s}, {c.x, c.y + 8.5f * s}, color, t);
        break;
    }
    case Glyph::Sleep: {
        const int R = (int)std::round(7.0f * s);
        const float r = 5.8f * s;
        const float dx = 2.4f * s;
        for (int yOff = -R; yOff <= R; ++yOff) {
            const float valOut = (float)(R * R - yOff * yOff);
            if (valOut < 0.f) continue;
            const float xOutL = -std::sqrt(valOut);
            const float xOutR = std::sqrt(valOut);
            const float valIn = r * r - (float)(yOff * yOff);
            const float xInL = (valIn >= 0.f) ? (dx - std::sqrt(valIn)) : xOutR;
            const float x1 = c.x + xOutL;
            const float x2 = c.x + std::min(xOutR, xInL);
            if (x2 > x1)
                ren.drawLine({x1, c.y + (float)yOff}, {x2, c.y + (float)yOff}, color, 1.f);
        }
        break;
    }
    case Glyph::About: {
        ren.drawCircle(c, 9.0f * s, color.withAlpha(color.a * 0.16f));
        ren.drawRoundedRectOutline({c.x - 9.0f * s, c.y - 9.0f * s, 18.f * s, 18.f * s},
                                   color, 9.0f * s, t);
        ren.drawCircle({c.x, c.y - 4.2f * s}, 1.5f * s, color);
        ren.drawRoundedRect({c.x - 1.2f * s, c.y - 0.8f * s, 2.4f * s, 7.2f * s}, color, 1.1f * s);
        break;
    }
    case Glyph::Themes: {
        ren.drawCircle({c.x - 3.2f * s, c.y - 1.5f * s}, 5.2f * s, color.withAlpha(color.a * 0.55f));
        ren.drawCircle({c.x + 3.2f * s, c.y - 1.5f * s}, 5.2f * s, color.withAlpha(color.a * 0.75f));
        ren.drawCircle({c.x, c.y + 3.2f * s}, 5.2f * s, color);
        break;
    }
    case Glyph::ThemeShop: {
        ren.drawRoundedRect({c.x - 7.5f * s, c.y - 2.0f * s, 15.f * s, 9.5f * s},
                            color.withAlpha(color.a * 0.22f), 2.0f * s);
        ren.drawRoundedRectOutline({c.x - 7.5f * s, c.y - 2.0f * s, 15.f * s, 9.5f * s},
                                   color, 2.0f * s, t);
        ren.drawLine({c.x - 4.5f * s, c.y - 2.0f * s}, {c.x - 2.5f * s, c.y - 7.0f * s}, color, t);
        ren.drawLine({c.x + 4.5f * s, c.y - 2.0f * s}, {c.x + 2.5f * s, c.y - 7.0f * s}, color, t);
        ren.drawLine({c.x - 2.5f * s, c.y - 7.0f * s}, {c.x + 2.5f * s, c.y - 7.0f * s}, color, t);
        break;
    }
    case Glyph::ThemeIcons: {
        const float cell = 4.6f * s;
        const float gap = 1.5f * s;
        for (int row = 0; row < 2; ++row) {
            for (int col = 0; col < 2; ++col) {
                ren.drawRoundedRect({
                    c.x - cell - gap * 0.5f + (float)col * (cell + gap),
                    c.y - cell - gap * 0.5f + (float)row * (cell + gap),
                    cell, cell
                }, color, 1.1f * s);
            }
        }
        break;
    }
    case Glyph::IconShop: {
        ren.drawRoundedRect({c.x - 7.5f * s, c.y - 1.2f * s, 15.f * s, 8.8f * s},
                            color.withAlpha(color.a * 0.20f), 2.0f * s);
        ren.drawRoundedRectOutline({c.x - 7.5f * s, c.y - 1.2f * s, 15.f * s, 8.8f * s},
                                   color, 2.0f * s, t);
        ren.drawRoundedRect({c.x - 3.2f * s, c.y - 7.8f * s, 6.4f * s, 6.4f * s}, color, 1.2f * s);
        break;
    }
    case Glyph::Sounds: {
        ren.drawRoundedRect({c.x - 8.0f * s, c.y - 2.8f * s, 4.8f * s, 5.6f * s}, color, 1.2f * s);
        ren.drawTriangle({c.x - 3.4f * s, c.y - 6.2f * s},
                         {c.x + 2.8f * s, c.y},
                         {c.x - 3.4f * s, c.y + 6.2f * s}, color);
        for (float r : {5.5f * s, 8.5f * s}) {
            ren.drawLine({c.x + 3.5f * s, c.y - r * 0.55f},
                         {c.x + 3.5f * s + r * 0.35f, c.y - r}, color, t);
            ren.drawLine({c.x + 3.5f * s, c.y + r * 0.55f},
                         {c.x + 3.5f * s + r * 0.35f, c.y + r}, color, t);
        }
        break;
    }
    case Glyph::Interface: {
        ren.drawRoundedRect({c.x - 8.5f * s, c.y - 6.5f * s, 17.f * s, 3.2f * s}, color, 1.4f * s);
        ren.drawRoundedRect({c.x - 8.5f * s, c.y - 1.6f * s, 11.f * s, 3.2f * s},
                            color.withAlpha(color.a * 0.75f), 1.4f * s);
        ren.drawRoundedRect({c.x - 8.5f * s, c.y + 3.3f * s, 14.f * s, 3.2f * s},
                            color.withAlpha(color.a * 0.55f), 1.4f * s);
        break;
    }
    case Glyph::LockScreen: {
        ren.drawRoundedRect({c.x - 6.5f * s, c.y - 1.0f * s, 13.f * s, 9.5f * s},
                            color.withAlpha(color.a * 0.22f), 2.0f * s);
        ren.drawRoundedRectOutline({c.x - 6.5f * s, c.y - 1.0f * s, 13.f * s, 9.5f * s},
                                   color, 2.0f * s, t);
        ren.drawRoundedRectOutline({c.x - 3.5f * s, c.y - 7.5f * s, 7.f * s, 7.f * s},
                                   color, 3.5f * s, t);
        ren.drawCircle({c.x, c.y + 3.2f * s}, 1.4f * s, color);
        break;
    }
    case Glyph::Image: {
        // Picture frame: sun plus a hill line, for Icons & Wallpaper.
        ren.drawRoundedRectOutline({c.x - 9.f * s, c.y - 7.f * s, 18.f * s, 14.f * s},
                                   color, 2.2f * s, t);
        ren.drawCircle({c.x - 4.2f * s, c.y - 2.8f * s}, 1.7f * s, color);
        ren.drawLine({c.x - 6.0f * s, c.y + 5.2f * s},
                     {c.x - 1.2f * s, c.y + 0.4f * s}, color, t);
        ren.drawLine({c.x - 1.2f * s, c.y + 0.4f * s},
                     {c.x + 2.0f * s, c.y + 3.4f * s}, color, t);
        ren.drawLine({c.x + 2.0f * s, c.y + 3.4f * s},
                     {c.x + 4.6f * s, c.y + 1.0f * s}, color, t);
        ren.drawLine({c.x + 4.6f * s, c.y + 1.0f * s},
                     {c.x + 7.2f * s, c.y + 3.8f * s}, color, t);
        break;
    }
    case Glyph::Carousel: {
        // Three fanned cards, the centre one taller.
        const float w = 6.4f * s;
        const float sideH = 9.0f * s;
        const float midH = 13.0f * s;
        ren.drawRoundedRect({c.x - 9.6f * s, c.y - sideH * 0.5f, w, sideH},
                            color.withAlpha(color.a * 0.5f), 1.5f * s);
        ren.drawRoundedRect({c.x + 3.2f * s, c.y - sideH * 0.5f, w, sideH},
                            color.withAlpha(color.a * 0.5f), 1.5f * s);
        ren.drawRoundedRect({c.x - w * 0.5f, c.y - midH * 0.5f, w, midH},
                            color, 1.6f * s);
        break;
    }
    case Glyph::Treatment: {
        // Three sliders with knobs.
        for (int i = 0; i < 3; ++i) {
            const float y = c.y - 6.0f * s + (float)i * 6.0f * s;
            ren.drawLine({c.x - 8.5f * s, y}, {c.x + 8.5f * s, y},
                         color.withAlpha(color.a * 0.55f), 1.6f * s);
            const float knobX = c.x + (i == 0 ? -3.8f : (i == 1 ? 3.0f : -0.8f)) * s;
            ren.drawCircle({knobX, y}, 2.1f * s, color);
        }
        break;
    }
    case Glyph::Palette: {
        // Paint palette with three wells.
        ren.drawRoundedRectOutline({c.x - 9.f * s, c.y - 8.f * s, 18.f * s, 16.f * s},
                                   color, 8.f * s, t);
        ren.drawCircle({c.x - 4.6f * s, c.y - 3.0f * s}, 1.5f * s, color);
        ren.drawCircle({c.x + 0.2f * s, c.y - 4.6f * s}, 1.5f * s, color);
        ren.drawCircle({c.x + 4.6f * s, c.y - 2.4f * s}, 1.5f * s, color);
        ren.drawCircle({c.x - 1.2f * s, c.y + 3.2f * s}, 1.9f * s,
                       color.withAlpha(color.a * 0.7f));
        break;
    }
    case Glyph::Shortcut: {
        // Push pin: head, tapered body and needle.
        ren.drawCircle({c.x, c.y - 5.4f * s}, 3.4f * s, color);
        ren.drawTriangle({c.x - 4.8f * s, c.y - 3.2f * s},
                         {c.x + 4.8f * s, c.y - 3.2f * s},
                         {c.x, c.y + 1.6f * s},
                         color.withAlpha(color.a * 0.45f));
        ren.drawLine({c.x, c.y + 1.2f * s}, {c.x, c.y + 8.5f * s}, color, t);
        break;
    }
    case Glyph::Launch: {
        // Rounded screen with a play mark and a small motion arc, for Game
        // Launch. Kept distinct from the screen-treatment sliders.
        ren.drawRoundedRectOutline({c.x - 9.f * s, c.y - 8.f * s, 18.f * s, 16.f * s},
                                   color.withAlpha(color.a * 0.55f), 3.f * s, t);
        ren.drawTriangle({c.x - 3.8f * s, c.y - 5.2f * s},
                         {c.x + 5.0f * s, c.y},
                         {c.x - 3.8f * s, c.y + 5.2f * s}, color);
        ren.drawLine({c.x - 7.2f * s, c.y - 10.5f * s},
                     {c.x - 4.2f * s, c.y - 10.5f * s}, color, t);
        ren.drawLine({c.x - 7.2f * s, c.y - 10.5f * s},
                     {c.x - 7.2f * s, c.y - 7.5f * s}, color, t);
        break;
    }
    case Glyph::EyeOff: {
        // Eye with a slash, for Hidden Games.
        ren.drawLine({c.x - 8.5f * s, c.y}, {c.x - 4.0f * s, c.y - 4.2f * s}, color, t);
        ren.drawLine({c.x - 4.0f * s, c.y - 4.2f * s}, {c.x + 4.0f * s, c.y - 4.2f * s}, color, t);
        ren.drawLine({c.x + 4.0f * s, c.y - 4.2f * s}, {c.x + 8.5f * s, c.y}, color, t);
        ren.drawLine({c.x + 8.5f * s, c.y}, {c.x + 4.0f * s, c.y + 4.2f * s}, color, t);
        ren.drawLine({c.x + 4.0f * s, c.y + 4.2f * s}, {c.x - 4.0f * s, c.y + 4.2f * s}, color, t);
        ren.drawLine({c.x - 4.0f * s, c.y + 4.2f * s}, {c.x - 8.5f * s, c.y}, color, t);
        ren.drawCircle(c, 2.2f * s, color);
        ren.drawLine({c.x - 8.0f * s, c.y + 7.6f * s},
                     {c.x + 8.0f * s, c.y - 7.6f * s}, color, t);
        break;
    }
    case Glyph::Music: {
        // Record disc with a single note, for the YouTube Music page.
        ren.drawCircle(c, 8.6f * s, color.withAlpha(color.a * 0.22f));
        ren.drawRoundedRectOutline({c.x - 8.6f * s, c.y - 8.6f * s, 17.2f * s, 17.2f * s},
                                   color, 8.6f * s, t);
        ren.drawCircle({c.x - 2.4f * s, c.y + 3.2f * s}, 2.0f * s, color);
        ren.drawCircle({c.x + 3.6f * s, c.y + 1.8f * s}, 1.7f * s, color);
        ren.drawLine({c.x - 1.0f * s, c.y + 2.8f * s}, {c.x - 1.0f * s, c.y - 4.6f * s}, color, t);
        ren.drawLine({c.x + 4.6f * s, c.y + 1.4f * s}, {c.x + 4.6f * s, c.y - 5.8f * s}, color, t);
        ren.drawLine({c.x - 1.0f * s, c.y - 4.6f * s}, {c.x + 4.6f * s, c.y - 5.8f * s}, color, t);
        break;
    }
    case Glyph::None:
    default:
        break;
    }
}

class SettingsTabWidget final : public nxui::GlassBox {
public:
    explicit SettingsTabWidget(const std::string& text)
        : nxui::GlassBox(nxui::Axis::ROW) {
        setCornerRadius(chrome::kRadiusRow);
        setBorderWidth(1.f);
        setWireframeEnabled(false);

        m_label = std::make_shared<nxui::Label>(text);
        m_label->setHAlign(nxui::Label::HAlign::Left);
        m_label->setVAlign(nxui::Label::VAlign::Center);
        addChild(m_label);
    }

    void setTopRail(bool topRail) { m_topRail = topRail; }
    void setIconOnly(bool iconOnly) { m_iconOnly = iconOnly; }
    // A label-only slot keeps its text even when the rail asked for icons: the
    // tab simply has no glyph to show.
    void setLabelFallback(bool on) { m_labelFallback = on; }
    void setGlyph(TabbedOverlayScreen::TabGlyph glyph) { m_glyph = glyph; }
    // The app recolours Theme objects in place, so a new theme can carry the
    // same pointer. Drop the cached style so the label takes the new ink.
    void invalidateThemeCache() { m_cachedStyleTheme = nullptr; }

    void sync(const std::string& text,
              nxui::Font* font,
              const nxui::Theme* theme,
              bool selected,
              bool focused,
              float uiTime,
              float accentWidth,
              bool consoleStyle,
              bool disabled = false) {
        m_selected = selected;
        m_focused = focused;
        m_accentWidth = accentWidth;
        m_consoleStyle = consoleStyle;
        m_accentColor = theme ? theme->cursorNormal : nxui::Color::white();

        // Selection fades in and out instead of snapping, so moving through
        // the rail reads as one continuous surface.
        const float selTarget = selected ? 1.f : 0.f;
        if (m_lastUiTime < 0.f || uiTime < m_lastUiTime) {
            m_selT = selTarget;
        } else {
            const float dt = std::clamp(uiTime - m_lastUiTime, 0.f, 0.05f);
            if (dt > 0.f) {
                m_selT += (selTarget - m_selT) * (1.f - std::exp(-dt * 17.f));
                if (std::abs(selTarget - m_selT) < 0.002f)
                    m_selT = selTarget;
            }
        }
        m_selT = std::clamp(m_selT, 0.f, 1.f);
        m_lastUiTime = uiTime;
        const float selEase = m_selT * m_selT * (3.f - 2.f * m_selT);
        const nxui::Color secondary =
            theme ? theme->textSecondary : nxui::Color::white();
        const nxui::Color primary =
            theme ? theme->textPrimary : nxui::Color::white();
        m_iconColor = nxui::Color::lerp(secondary, primary, selEase);
        m_disabled = disabled;
        if (disabled) m_iconColor = m_iconColor.withAlpha(m_iconColor.a * 0.38f);

        if (font != m_cachedFont) {
            m_cachedFont = font;
            m_cachedWidth = -1.f;
            if (font) {
                m_label->setFont(font);
            }
        }
        if (m_cachedText != text) {
            m_cachedText = text;
            m_cachedDisplay.clear();
            m_cachedWidth = -1.f;
            if (text.empty())
                m_label->setText("");
        }

        // Every tab uses the same size (selected / normal) and long labels
        // ellipsize, instead of shrinking some rows to an unreadable 0.55.
        // Settings use a slightly smaller rail label than the Theme Shop.
        const float textScale = consoleStyle ? 0.82f : 0.90f;
        if (std::abs(m_cachedTextScale - textScale) > 0.001f) {
            m_cachedTextScale = textScale;
            m_label->setScale(textScale);
            m_cachedWidth = -1.f;
        }
        const bool hasGlyph = m_glyph != TabbedOverlayScreen::TabGlyph::None;
        const float labelX = (consoleStyle && hasGlyph && !m_iconOnly) ? 48.f : 22.f;
        if (!m_cachedText.empty()
            && (m_cachedDisplay.empty() || std::abs(m_cachedWidth - rect().width) > 0.25f)) {
            m_cachedWidth = rect().width;
            std::string shown = m_cachedText;
            if (font && rect().width > labelX + 18.f) {
                const float maxW = (rect().width - labelX - 16.f) / textScale;
                if (font->measure(shown).x > maxW) {
                    while (!shown.empty()
                           && font->measure(shown + "\xE2\x80\xA6").x > maxW)
                        shown.pop_back();
                    shown += "\xE2\x80\xA6";
                }
            }
            m_cachedDisplay = std::move(shown);
            m_label->setText(m_cachedDisplay);
        }
        // Portrait slots are glyph-only: a 44 px box leaves the label a zero
        // width, and a label that still paints would spill over the strip and
        // the page under it.
        m_label->setVisible(!m_iconOnly || m_labelFallback);
        m_label->setOpacity(opacity());
        m_label->setRect({rect().x + labelX, rect().y,
                          std::max(0.f, rect().width - labelX - 22.f), rect().height});

        setBorderWidth(0.f);
        setScale(1.f);
        // Restyling a plate recomputes theme colours and marks layout dirty.
        // The rail syncs every visible row each frame, so only touch those
        // properties when the selection, focus or theme really changed.
        if (theme && (theme != m_cachedStyleTheme
                      || selected != m_cachedSelectedStyle
                      || focused != m_cachedFocusedStyle
                      || disabled != m_cachedDisabledStyle
                      || std::abs(selEase - m_cachedSelBlend) > 0.001f)) {
            m_cachedStyleTheme = theme;
            m_cachedSelectedStyle = selected;
            m_cachedFocusedStyle = focused;
            m_cachedDisabledStyle = disabled;
            m_cachedSelBlend = selEase;
            nxui::Color textColor = nxui::Color::lerp(secondary, primary, selEase);
            if (disabled) textColor = textColor.withAlpha(textColor.a * 0.38f);
            // Console rail: a quiet neutral plate on the selected row, a thin
            // accent edge, and one solid focus outline. No stacked cards.
            nxui::Color selectedBase = consoleStyle
                ? theme->textPrimary.withAlpha(focused ? 0.16f : 0.10f)
                : theme->panelBase.withAlpha(focused ? 0.74f : 0.66f);
            nxui::Color baseColor = selectedBase.withAlpha(selectedBase.a * selEase);
            nxui::Color borderColor = nxui::Color(0.f, 0.f, 0.f, 0.f);
            nxui::Color hiColor = theme->panelHighlight.withAlpha(
                chrome::kSelectionWash * 0.6f * selEase);

            setBaseColor(baseColor);
            setBorderColor(borderColor);
            setHighlightColor(hiColor);

            m_label->setTextColor(textColor);
        }
    }

protected:
    void onRender(nxui::Renderer& ren) override {
        nxui::GlassBox::onRender(ren);

        nxui::Rect r = rect();
        if ((m_consoleStyle || m_iconOnly)
            && m_glyph != TabbedOverlayScreen::TabGlyph::None && opacity() > 0.01f) {
            const float iconScale = m_iconOnly
                ? std::clamp(std::min(r.width, r.height) / 42.f, 0.72f, 1.05f)
                : std::clamp(r.height / 52.f, 0.78f, 0.96f);
            drawTabGlyph(ren, m_glyph,
                         {m_iconOnly ? r.x + r.width * 0.5f : r.x + 27.f,
                          r.y + r.height * 0.48f},
                         m_iconColor.withAlpha(m_iconColor.a * opacity()),
                         iconScale);
        }

        const float accentK = std::clamp(m_selT, 0.f, 1.f);
        if ((!m_selected && accentK <= 0.01f) || opacity() <= 0.01f)
            return;

        float accentH = std::max(8.f,
            r.height * 0.34f * (0.40f + 0.60f * accentK));
        float accentY = r.y + (r.height - accentH) * 0.5f;
        float accentW = std::clamp(m_accentWidth, 2.f, std::max(2.f, r.width * 0.12f));
        nxui::Rect accent = {r.x + 8.f, accentY, accentW, accentH};
        ren.drawRoundedRect(accent,
                            m_accentColor.withAlpha(chrome::kSelectionBar * opacity() * accentK),
                            2.f);
    }

private:
    std::shared_ptr<nxui::Label> m_label;
    bool m_selected = false;
    bool m_focused = false;
    bool m_topRail = false;
    bool m_iconOnly = false;
    bool m_consoleStyle = false;
    bool m_labelFallback = false;
    TabbedOverlayScreen::TabGlyph m_glyph = TabbedOverlayScreen::TabGlyph::None;
    float m_accentWidth = 3.f;
    nxui::Color m_accentColor = nxui::Color::white();
    nxui::Color m_iconColor = nxui::Color::white();
    nxui::Font* m_cachedFont = nullptr;
    std::string m_cachedText;
    float m_cachedTextScale = -1.f;
    float m_cachedWidth = -1.f;
    float m_cachedMeasured = 0.f;
    std::string m_cachedDisplay;
    const nxui::Theme* m_cachedStyleTheme = nullptr;
    bool m_cachedSelectedStyle = false;
    bool m_cachedFocusedStyle = false;
    bool m_cachedDisabledStyle = false;
    bool m_disabled = false;
    float m_selT = 0.f;
    float m_lastUiTime = -1.f;
    float m_cachedSelBlend = -1.f;
};

class SettingsItemCard final : public nxui::GlassBox {
public:
    SettingsItemCard(TabbedOverlayScreen::SettingItem& item,
                     std::shared_ptr<nxui::Box> content,
                     bool flat)
        : nxui::GlassBox(nxui::Axis::ROW)
        , m_item(item)
        , m_content(std::move(content))
        , m_flat(flat) {
        setAlignItems(nxui::AlignItems::CENTER);
        setJustifyContent(nxui::JustifyContent::FLEX_START);
        setWireframeEnabled(false);
        addChild(m_content);
    }

    void sync(const nxui::Theme* theme, bool selected, float alpha, float uiTime) {
        const bool isSection = (m_item.type == TabbedOverlayScreen::ItemType::Section);
        m_theme = theme;
        m_selected = selected && !isSection;

        // Focus blend: ease the row wash, border and lift in and out instead of
        // snapping. Rows sync every visible frame, so the shared clock is free.
        const float focusTarget = m_selected ? 1.f : 0.f;
        if (m_lastUiTime < 0.f || uiTime < m_lastUiTime) {
            m_focusBlend = focusTarget;
        } else {
            const float dt = std::clamp(uiTime - m_lastUiTime, 0.f, 0.05f);
            if (dt > 0.f) {
                m_focusBlend += (focusTarget - m_focusBlend)
                              * (1.f - std::exp(-dt * 18.f));
                if (std::abs(focusTarget - m_focusBlend) < 0.002f)
                    m_focusBlend = focusTarget;
            }
        }
        m_focusBlend = std::clamp(m_focusBlend, 0.f, 1.f);
        m_lastUiTime = uiTime;
        const float sel = m_focusBlend * m_focusBlend * (3.f - 2.f * m_focusBlend);

        // Rows are re-synced every frame while scrolling. The visual state only
        // changes on focus, theme or reveal-animation steps, so skip the colour
        // and radius setters when none of those moved. Content rects still
        // update below because the row itself moves.
        const bool styleChanged = theme != m_cachedStyleTheme
            || m_selected != m_cachedStyleSelected
            || std::abs(sel - m_cachedFocusBlend) > 0.001f
            || std::abs(alpha - m_cachedStyleAlpha) > 0.001f;
        if (styleChanged) {
            m_cachedStyleTheme = theme;
            m_cachedStyleSelected = m_selected;
            m_cachedStyleAlpha = alpha;
            m_cachedFocusBlend = sel;

            if (m_flat) {
                // Flat list: rows are separated by a hairline instead of each being
                // boxed. Only the focused row gets a wash and an accent edge.
                setCornerRadius(isSection ? chrome::kRadiusControl : chrome::kRadiusRow);
                setBorderWidth(0.f);
                setScale(1.f);
                setBaseColor(theme && !isSection
                    ? theme->textPrimary.withAlpha(0.085f * sel * alpha)
                    : nxui::Color(0.f, 0.f, 0.f, 0.f));
                setBorderColor(nxui::Color(0.f, 0.f, 0.f, 0.f));
                setHighlightColor(nxui::Color(0.f, 0.f, 0.f, 0.f));
            } else {
                const bool isActionLike = m_item.type == TabbedOverlayScreen::ItemType::Action
                    || m_item.type == TabbedOverlayScreen::ItemType::Selector;

                setCornerRadius(isSection ? chrome::kRadiusRow : chrome::kRadiusCard);
                setBorderWidth(isSection ? 0.f : 1.f);
                setScale(1.f + 0.008f * sel);

                if (theme) {
                    const float restAlpha = isSection ? 0.0f
                        : isActionLike ? 0.91f
                        : m_item.focusable() ? 0.89f : 0.86f;
                    const float baseAlpha = restAlpha + (0.95f - restAlpha) * sel;
                    const float restBorder = isSection ? 0.0f
                        : isActionLike ? 0.30f : 0.24f;
                    const float borderAlpha = restBorder + (0.58f - restBorder) * sel;
                    const float restHi = isSection ? 0.0f : 0.06f;
                    const float hiAlpha = restHi + (0.12f - restHi) * sel;

                    setBaseColor(theme->panelBase.withAlpha(baseAlpha));
                    const nxui::Color borderTint = nxui::Color::lerp(
                        theme->panelBorder, theme->cursorNormal, sel);
                    setBorderColor(borderTint.withAlpha(borderAlpha));
                    setHighlightColor(theme->panelHighlight.withAlpha(hiAlpha));
                }
            }
        }

        float insetX = m_flat ? (isSection ? 2.f : 12.f) : (isSection ? 6.f : 14.f);
        float insetY = m_flat ? 0.f : (isSection ? 4.f : 6.f);
        m_content->setRect({
            rect().x + insetX,
            rect().y + insetY,
            std::max(0.f, rect().width - insetX * 2.f),
            std::max(0.f, rect().height - insetY * 2.f)
        });
        m_content->setOpacity(alpha);
    }

protected:
    void onRender(nxui::Renderer& ren) override {
        nxui::GlassBox::onRender(ren);
        if (!m_flat || !m_theme || opacity() <= 0.01f || m_focusBlend <= 0.01f)
            return;

        nxui::Rect r = rect();
        const float k = m_focusBlend;
        const float barH = std::max(0.f, r.height - 20.f) * (0.55f + 0.45f * k);
        ren.drawRoundedRect({r.x + 5.f, r.y + (r.height - barH) * 0.5f, 3.f, barH},
                            m_theme->cursorNormal.withAlpha(
                                chrome::kSelectionBar * k * opacity()),
                            1.5f);
    }

private:
    TabbedOverlayScreen::SettingItem& m_item;
    std::shared_ptr<nxui::Box> m_content;
    bool m_flat = false;
    bool m_selected = false;
    const nxui::Theme* m_theme = nullptr;
    const nxui::Theme* m_cachedStyleTheme = nullptr;
    bool m_cachedStyleSelected = false;
    float m_cachedStyleAlpha = -1.f;
    float m_focusBlend = 0.f;
    float m_lastUiTime = -1.f;
    float m_cachedFocusBlend = -1.f;
};

} // namespace


TabbedOverlayScreen::TabbedOverlayScreen(ScreenMode mode, bool fullscreen)
    : m_mode(mode), m_fullscreenPanel(fullscreen) {
    setFrameworkTouchEnabled(false);
    if (m_fullscreenPanel) {
        setRect({0.f, 0.f, 1280.f, 720.f});
    } else {
        setRect({kPanelMargin, kPanelMargin,
                 1280.f - 2.f * kPanelMargin, 720.f - 2.f * kPanelMargin});
    }
    setVisible(false);
    setOpacity(0.001f);
    setScale(0.92f);
    setCornerRadius(m_fullscreenPanel ? 0.f : kPanelRadius);
    setBlurEnabled(false);
    setBlurRadius(kSettingsBlurRadius);
    setBlurPasses(kSettingsBlurIter);
    setPanelOpacity(0.96f);

    // Defaults keep the shop/HOME highlight. Settings screens switch this to a
    // fixed console outline in onRender, once the virtual style hook is valid.
    m_focusCursor.setUseSharedGradient(true);
    m_focusCursor.setBorderWidth(chrome::kFocusRingWidth);
    m_focusCursor.setCornerRadius(chrome::kRadiusRow + chrome::kFocusExpansion);
    m_tabReveal.setImmediate(1.f);
    m_dropdownAnim.setImmediate(0.f);
    m_trackToastAnim.setImmediate(0.f);
    m_backgroundPeek.setImmediate(0.f);
    m_trackToastHold = 0.f;
    m_trackToastFading = false;
    m_toastQueue.clear();
    m_contentSlideAnim.setImmediate(1.f);
    m_tabAccentW.setImmediate(3.f);

    m_tabBar = std::make_shared<nxui::GlassBox>(nxui::Axis::COLUMN);
    m_tabBar->setTag("tabBar");
    m_tabBar->setWireframeEnabled(false);

    m_tabContent = std::make_shared<nxui::GlassBox>(nxui::Axis::COLUMN);
    m_tabContent->setTag("tabContent");
    m_tabContent->setWireframeEnabled(false);

    rebuildTabBar();
    rebuildContentItems();

    m_i18nListenerId = nxui::I18n::instance().addLanguageChangedListener([this]() {
        m_deferredRefresh = true;
    });
}
TabbedOverlayScreen::~TabbedOverlayScreen() {
    nxui::I18n::instance().removeLanguageChangedListener(m_i18nListenerId);
}

float TabbedOverlayScreen::rowBaseHeight() const {
    return showsRowDescriptions() ? 68.f : kRowHeight;
}

float TabbedOverlayScreen::itemHeight(const SettingItem& item, float contentWidth) const {
    if (item.hidden) return 0.f;
    if (item.type == ItemType::Section) return kSectionHeight;

    float height = rowBaseHeight();
    if (item.wrapLabel) {
        // Content card inset (36), card content inset (28), row inset (40).
        const float labelWidth = std::max(1.f, contentWidth - 104.f);

        std::string key = wrapHeightCacheKey(m_font, item.label, labelWidth);
        auto cached = g_wrapHeightCache.find(key);
        if (cached != g_wrapHeightCache.end()) {
            height = cached->second;
        } else {
            nxui::Label probe(item.label);
            if (m_font) probe.setFont(m_font);
            probe.setScale(0.90f);
            probe.setMultiline(true);
            height = std::max(rowBaseHeight(),
                              probe.measureWrappedText(labelWidth).y
                                  + (showsRowDescriptions() ? 34.f : 20.f));

            if (g_wrapHeightCache.size() >= kWrapHeightCacheLimit)
                g_wrapHeightCache.clear();
            g_wrapHeightCache.emplace(std::move(key), height);
        }
    }
    return height + std::max(0.f, item.extraHeight);
}

bool TabbedOverlayScreen::tabDisabledAt(int tabIndex) const {
    if (tabIndex < 0 || tabIndex >= static_cast<int>(m_tabs.size()))
        return true;
    const auto& tab = m_tabs[static_cast<std::size_t>(tabIndex)];
    if (tab.disabled)
        return true;
    if (m_switchSettingsStyle && tab.key == "icons")
        return true;
    return false;
}

void TabbedOverlayScreen::setSwitchSettingsStyle(bool enabled) {
    if (m_switchSettingsStyle == enabled)
        return;
    m_switchSettingsStyle = enabled;
    for (auto& tab : m_tabs)
        tab.disabled = enabled && tab.key == "icons";
    if (enabled && tabDisabledAt(m_tabIndex)) {
        for (int i = 0; i < static_cast<int>(m_tabs.size()); ++i) {
            if (tabDisabledAt(i))
                continue;
            m_tabIndex = i;
            m_contentIdx = 0;
            m_scrollY = 0.f;
            m_scrollTarget = 0.f;
            m_scrollVel = 0.f;
            m_scrollMomentum = 0.f;
            m_tabReveal.setImmediate(0.f);
            m_tabReveal.set(1.f, 0.24f, nxui::Easing::outCubic);
            m_contentSlideAnim.setImmediate(0.f);
            m_contentSlideAnim.set(1.f, 0.20f, nxui::Easing::outCubic);
            m_contentStaggerT = 0.f;
            closeDropdown(false);
            rebuildContentItems();
            break;
        }
    }
}

void TabbedOverlayScreen::setTheme(const nxui::Theme* t) {
    m_theme = t;
    if (!m_theme)
        return;

    setBaseColor(settingsSurface(m_theme,
        m_theme->mode == nxui::ThemeMode::Dark ? 0.95f : 0.96f));
    setBorderColor(m_theme->panelBorder.withAlpha(0.30f));
    setHighlightColor(m_theme->panelHighlight.withAlpha(0.07f));
    if (!m_active) invalidateBackdropCache();

    // Row widgets cache the colours they took from the theme (label/description
    // text, values), and they key that cache on the theme pointer. The menu
    // recolours one and the same Theme object in place, so those colours would
    // otherwise survive a theme switch: Theme Shop -> Sounds / Interface kept
    // black text over a black theme (or white on white). Drop the cache for
    // every tab, including the ones a custom layout renders itself, so the
    // settings-style tabs rebuild on next use.
    m_cachedTabContentWidgets.clear();
    m_cachedTabContentWidgets.resize(m_tabs.size());
    // Tab rail labels cache their colour on the theme pointer. The app edits
    // one Theme object in place (dark <-> light), so the pointer may not move
    // even though every colour did; force the rail to re-ink its labels.
    if (m_tabBar) {
        for (auto& child : m_tabBar->children()) {
            if (auto* tab = static_cast<SettingsTabWidget*>(child.get()))
                tab->invalidateThemeCache();
        }
    }

    if (!usesCustomContentLayout() && isActive())
        rebuildContentItems();
}

void TabbedOverlayScreen::show() {
    if (m_active) return;
    DebugLog::log("[settings] show()");
    if (m_tabs.empty())
        warmup();
    m_active    = true;
    m_animating = true;
    m_showing   = true;
    m_animT     = 0.f;
    m_focusArea  = FocusArea::Tabs;
    m_tabIndex   = std::clamp(initialTabIndex(), 0,
                              std::max(0, static_cast<int>(m_tabs.size()) - 1));
    m_contentIdx = 0;
    m_scrollY    = 0.f;
    m_scrollTarget = 0.f;
    m_scrollVel = 0.f;
    m_scrollMomentum = 0.f;
    m_tabScrollY = 0.f;
    m_tabScrollTarget = 0.f;
    m_tabScrollVel = 0.f;
    m_tabScrollMomentum = 0.f;
    m_touchScrollVel = 0.f;
    m_tabReveal.setImmediate(0.f);
    m_tabReveal.set(1.f, chrome::kDurPanel, nxui::Easing::outCubic);
    m_dropdownOpen = false;
    m_dropdownClosing = false;
    m_dropdownRawIdx = -1;
    m_dropdownHover = 0;
    m_dropdownAnim.setImmediate(0.f);
    m_touchDirectControl = false;
    m_ignoreInitialTouchRelease = true;
    m_trackToastAnim.setImmediate(0.f);
    m_trackToastHold = 0.f;
    m_trackToastFading = false;
    m_toastQueue.clear();
    m_contentSlideAnim.setImmediate(1.f);
    // Opening the panel already fades the content in via m_tabReveal; the
    // cascade is reserved for tab switches.
    m_contentStaggerT = kContentStaggerDone;
    m_tabAccentW.setImmediate(3.f);
    // The panel may have been resized while it was closed (a rotate on HOME),
    // so derive the panel, tab rail and page from the live canvas here instead
    // of trusting the geometry it was last hidden with.
    applyCanvasChrome();
    invalidateBackdropCache();

    setVisible(true);
    syncPanelState(0.f);
    setFocusable(true);
    setupActions();
    announceCurrentFocus();
}

void TabbedOverlayScreen::hide() {
    if (!m_active) return;
    DebugLog::log("[settings] hide()");
    if (m_closeSfxCb) m_closeSfxCb();
    closeDropdown(false);
    m_trackToastAnim.setImmediate(0.f);
    m_trackToastHold = 0.f;
    m_trackToastFading = false;
    m_toastQueue.clear();
    m_animating = true;
    m_showing   = false;
    m_animT     = 0.f;

    setFocusable(false);
    clearActions();
}

TabbedOverlayScreen::DropdownGeom TabbedOverlayScreen::layoutDropdown(const nxui::Rect& cr) const {
    DropdownGeom geom;
    if (m_tabIndex < 0 || m_tabIndex >= (int)m_tabs.size() || m_dropdownRawIdx < 0)
        return geom;

    auto& items = m_tabs[m_tabIndex].items;
    if (m_dropdownRawIdx >= (int)items.size())
        return geom;

    auto& item = items[m_dropdownRawIdx];
    if (item.type != ItemType::Selector || item.options.empty())
        return geom;

    constexpr float kContentTopPad = 16.f;
    constexpr float kGap = 6.f;
    constexpr float kListPad = 16.f;
    constexpr float kEdgePad = 4.f;
    constexpr int kMaxVisible = 6;

    float rowY = cr.y + kContentTopPad - m_scrollY;
    for (int i = 0; i < m_dropdownRawIdx; ++i)
        rowY += itemHeight(items[i], cr.width);
    float rowH = itemHeight(item, cr.width);

    geom.ctrlX = cr.x + cr.width * 0.40f;
    geom.ctrlW = cr.width * 0.60f;
    geom.optH = 46.f;

    int total = (int)item.options.size();
    float topLimit = cr.y + kEdgePad;
    float bottomLimit = cr.bottom() - kEdgePad;
    float spaceBelow = bottomLimit - (rowY + rowH + kGap);
    float spaceAbove = (rowY - kGap) - topLimit;
    float avail = std::max(0.f, bottomLimit - topLimit);

    auto heightFor = [&](int vis) {
        return (float)vis * geom.optH + kListPad;
    };

    int visible = std::min(total, kMaxVisible);
    float fitSpace = std::max(spaceBelow, spaceAbove);
    while (visible > 1 && heightFor(visible) > fitSpace + 0.5f)
        --visible;
    if (heightFor(visible) > avail + 0.5f)
        visible = std::max(1, (int)std::floor((avail - kListPad) / geom.optH));
    visible = std::clamp(visible, 1, std::min(total, kMaxVisible));

    geom.visible = visible;
    geom.listH = heightFor(visible);

    bool placeBelow = spaceBelow >= geom.listH || spaceBelow >= spaceAbove;
    geom.dy = placeBelow ? (rowY + rowH + kGap) : (rowY - geom.listH - kGap);
    if (geom.dy + geom.listH > bottomLimit)
        geom.dy = bottomLimit - geom.listH;
    if (geom.dy < topLimit)
        geom.dy = topLimit;

    geom.valid = true;
    return geom;
}

int TabbedOverlayScreen::dropdownVisibleCount(int optionCount) const {
    if (!m_dropdownOpen && !m_dropdownClosing)
        return std::min(optionCount, 6);
    if (m_dropdownVisible > 0)
        return std::min(optionCount, m_dropdownVisible);
    return std::min(optionCount, 6);
}

void TabbedOverlayScreen::openDropdown(int rawIdx) {
    if (m_tabIndex < 0 || m_tabIndex >= (int)m_tabs.size())
        return;

    auto& items = m_tabs[m_tabIndex].items;
    if (rawIdx < 0 || rawIdx >= (int)items.size())
        return;

    auto& item = items[rawIdx];
    if (item.type != ItemType::Selector || item.options.empty())
        return;

    m_dropdownOpen = true;
    m_dropdownClosing = false;
    m_dropdownRawIdx = rawIdx;
    int hover = std::clamp(item.intVal, 0, std::max(0, (int)item.options.size() - 1));
    if (!item.optionEnabled(hover)) {
        const int count = (int)item.options.size();
        int nextEnabled = -1;
        for (int step = 1; step < count; ++step) {
            const int cand = (hover + step) % count;
            if (item.optionEnabled(cand)) { nextEnabled = cand; break; }
        }
        if (nextEnabled >= 0)
            hover = nextEnabled;
    }
    m_dropdownHover = hover;

    DropdownGeom geom = layoutDropdown(contentRect());
    int visible = geom.valid ? geom.visible : std::min((int)item.options.size(), 6);
    m_dropdownVisible = visible;
    m_dropdownVisualStart = (item.options.size() > (size_t)visible)
        ? (float)std::clamp(m_dropdownHover - visible / 2, 0, (int)item.options.size() - visible)
        : 0.f;
    m_dropdownAnim.set(1.f, chrome::kDurBase, nxui::Easing::outBack);
}

void TabbedOverlayScreen::closeDropdown(bool animated) {
    m_dropdownOpen = false;
    m_dropdownClosing = animated && m_dropdownRawIdx >= 0;
    if (animated && m_dropdownRawIdx >= 0) {
        m_dropdownAnim.set(0.f, chrome::kDurBase, nxui::Easing::outCubic);
    } else {
        m_dropdownClosing = false;
        m_dropdownRawIdx = -1;
        m_dropdownAnim.setImmediate(0.f);
    }
}


float TabbedOverlayScreen::tabRailContentHeight() const {
    float height = kTabRailInset * 2.f + kTabRowHeight * (float)m_tabs.size();
    for (int i = 0; i < (int)m_tabs.size(); ++i)
        height += tabBranchExtraHeight(i) + tabGroupExtra(i);
    return height;
}

float TabbedOverlayScreen::tabGroupExtra(int tabIndex) const {
    if (tabIndex < 0 || tabIndex >= (int)m_tabs.size())
        return 0.f;
    const std::string& group = m_tabs[(size_t)tabIndex].group;
    if (group.empty())
        return 0.f;
    // Every tab carries its group so the page header can show a breadcrumb.
    // Only the first tab of a run gets the rail heading.
    if (tabIndex == 0)
        return kTabGroupHeight;
    return m_tabs[(size_t)tabIndex - 1].group == group ? 0.f : kTabGroupHeight;
}

void TabbedOverlayScreen::drawTabGroupHeader(nxui::Renderer& ren, const nxui::Rect& tr,
                                             const std::string& label,
                                             float y, float opacity) {
    if (!m_theme || !m_smallFont || label.empty())
        return;
    // Small category marker + rule. Console settings keep the rail quiet: a
    // group is a divider, not a second row of icons.
    const float x = tr.x + kTabRailInset + 4.f;
    const float cy = y + 9.f;
    const nxui::Color ink = m_theme->textSecondary.withAlpha(0.56f * opacity);
    const nxui::Color accent = m_theme->cursorNormal.withAlpha(0.82f * opacity);
    ren.drawRoundedRect({x, cy - 5.f, 3.f, 10.f}, accent, 1.5f);
    constexpr float kGroupScale = 0.54f;
    ren.drawText(label, {x + 11.f, y - 1.f}, m_smallFont, ink, kGroupScale);
    const float labelW = m_smallFont->measure(label).x * kGroupScale;
    const float lineX = x + 11.f + labelW + 12.f;
    if (lineX < tr.right() - 14.f) {
        ren.drawRect({lineX, cy, tr.right() - 14.f - lineX, 1.f},
                     m_theme->panelBorder.withAlpha(0.14f * opacity));
    }
}

const TabbedOverlayScreen::SettingItem* TabbedOverlayScreen::focusedSettingItem() const {
    if (m_focusArea != FocusArea::Content)
        return nullptr;
    if (m_tabIndex < 0 || m_tabIndex >= (int)m_tabs.size())
        return nullptr;
    const int raw = rawIndexFromFocusable(m_contentIdx);
    const auto& items = m_tabs[(size_t)m_tabIndex].items;
    if (raw < 0 || raw >= (int)items.size())
        return nullptr;
    return &items[(size_t)raw];
}

void TabbedOverlayScreen::rebuildTabBar() {
    m_tabBar->clearChildren();
    nxui::Rect tr = tabsRect();
    m_tabBar->setRect(tr);

    float tabX = tr.x + kTabRailInset;
    float tabY = tr.y + kTabRailInset - m_tabScrollY;
    float tabW = std::max(0.f, tr.width - kTabRailInset * 2.f);
    float tabH = kTabRowHeight - kTabCardGap;

    for (int i = 0; i < (int)m_tabs.size(); ++i) {
        tabY += tabGroupExtra(i);
        auto tabBox = std::make_shared<SettingsTabWidget>(m_tabs[i].name);
        tabBox->setTag(m_tabs[i].name);
        tabBox->setRect({tabX, tabY, tabW, tabH});
        m_tabBar->addChild(tabBox);
    }
    layoutTabChildren(tr);
}

void TabbedOverlayScreen::rebuildContentItems() {
    m_tabContent->clearChildren();
    nxui::Rect cr = contentRect();
    m_tabContent->setRect(cr);

    if (usesCustomContentLayout())
        return;

    if (m_tabIndex < 0 || m_tabIndex >= (int)m_tabs.size()) return;
    // Screens that build tabs after setTheme() can leave this cache at size 0
    // while m_tabs is already populated (Theme Shop Sounds/Interface path).
    if (m_cachedTabContentWidgets.size() != m_tabs.size())
        m_cachedTabContentWidgets.resize(m_tabs.size());
    ensureTabLoaded(m_tabIndex);
    auto& items = m_tabs[m_tabIndex].items;
    auto& cache = m_cachedTabContentWidgets[(size_t)m_tabIndex];
    if (m_cachedItemHeights.size() != m_tabs.size())
        m_cachedItemHeights.resize(m_tabs.size());
    auto& heights = m_cachedItemHeights[(size_t)m_tabIndex];
    // DebugLog::log("[settings] rebuildContent tab=%d items=%d cache=%s",
    //               m_tabIndex, (int)items.size(), cache.empty() ? "miss" : "hit");

    if (cache.empty()) {
        cache.reserve(items.size());
        heights.clear();
        heights.reserve(items.size());

        float y = 0.f;
        for (int i = 0; i < (int)items.size(); ++i) {
            float h = itemHeight(items[i], cr.width);
            heights.push_back(h);
            auto itemBox = makeItemWidget(items[i]);
            itemBox->setTag(items[i].label);
            itemBox->setRect({cr.x + kContentCardInsetX, cr.y + y,
                              std::max(0.f, cr.width - kContentCardInsetX * 2.f), h});
            cache.push_back(itemBox);
            y += h;
        }
    }

    for (auto& itemBox : cache) {
        m_tabContent->addChild(itemBox);
    }
}

std::shared_ptr<nxui::Box> TabbedOverlayScreen::makeItemWidget(SettingItem& item) {
    settings::widgets::SettingWidgetContext ctx;
    ctx.font = &m_font;
    ctx.smallFont = &m_smallFont;
    ctx.theme = &m_theme;
    ctx.showDescriptions = showsRowDescriptions();
    auto content = settings::widgets::createSettingItemWidget(item, ctx);
    return std::make_shared<SettingsItemCard>(item, content, !showsRowDescriptions());
}

void TabbedOverlayScreen::onRender(nxui::Renderer& ren) {
    perf::ScopedPass pass("settings");
    if (!m_active && !m_animating)
        return;

    float opacity = visibilityProgress();
    const float peek = backgroundPeekAmount();
    // Capture HOME once, at the point in the tree where it has finished drawing
    // and this overlay has not painted its panel yet. Offscreen target 2 stays
    // reserved for this snapshot; target 0/1 are the live glass pipeline.
    if (m_fullscreenPanel && !m_backdropCacheValid && m_showing &&
        ren.gpu().offscreenReady()) {
        ren.captureToOffscreen(false);
        // Frost the captured HOME once. A sharp grid behind the working-glass
        // sheet competed with row labels; the blur keeps the wallpaper colour
        // and depth but lets the page read as the front layer. One 2.5 px pass
        // stays inside the renderer's cheap clamp, so opening Settings does not
        // pay for a large full-screen blur.
        ren.applyBlur(2.5f, 1);
        ren.copyOffscreen(0, 2);
        m_backdropCacheValid = true;
    }
    if (m_backdropCacheValid) {
        // Fade the frosted copy in with the panel. While a row peeks at the
        // background, fade it back out so the live HOME and its hero-blur
        // preview are visible instead of a frozen frame.
        const float snapshotAlpha =
            (m_showing ? opacity : 1.f) * (1.f - peek);
        if (snapshotAlpha > 0.001f) {
            ren.drawOffscreen(2, {0.f, 0.f, m_canvasW, m_canvasH},
                              nxui::Color::white().withAlpha(snapshotAlpha));
        }
    }

    nxui::Rect p = panelRect(scale());
    const bool consoleStyle = usesConsoleSettingsStyle();

    if (m_theme) {
        m_focusCursor.setColor(consoleStyle && !m_switchSettingsStyle
                                   ? m_theme->textPrimary
                                   : m_theme->cursorNormal);
    }
    m_focusCursor.setUseSharedGradient(!consoleStyle);
    m_focusCursor.setBorderWidth(chrome::kFocusRingWidth);
    m_focusCursor.setOpacity(opacity);

    if (m_tabBar) m_tabBar->setRect(tabsRect(p));
    if (m_tabContent) m_tabContent->setRect(contentRect(p));

    const float chrome = 1.f - peek;
    drawBackground(ren, p, opacity * 0.72f * chrome);

    if (opacity > 0.01f && chrome > 0.01f) {
        const nxui::Color panel = m_theme
            ? (consoleStyle ? settingsSurface(m_theme, 1.f) : m_theme->panelBase)
            : m_base;
        const nxui::Color border = m_theme
            ? m_theme->panelBorder
            : nxui::Color::white().withAlpha(0.18f);
        const nxui::Color highlight = m_theme
            ? m_theme->panelHighlight
            : nxui::Color::white().withAlpha(0.08f);
        const float panelRadius = m_fullscreenPanel ? 0.f : kPanelRadius;
        if (!m_fullscreenPanel)
            chrome::drawPanelShadow(ren, p, panelRadius, opacity);
        // Settings and the Theme Shop are fullscreen, but they keep the working
        // glass tier so the wallpaper and shortcut chrome stay faintly visible
        // behind them. Floating dialogs use the lighter modal tier.
        const float panelAlpha = m_fullscreenPanel
            ? (consoleStyle ? 0.97f : chrome::kWorkingAlpha) * opacity
            : chrome::kModalAlpha * opacity;
        ren.drawRoundedRect(p, panel.withAlpha(panelAlpha), panelRadius);
        if (m_fullscreenPanel && consoleStyle) {
            // A faint rail well separates the category list from the page. It
            // is a shade, not a card, so the two panes still read as one sheet.
            const nxui::Rect tr = tabsRect(p);
            const nxui::Rect railWell{tr.x - 10.f, tr.y - 12.f,
                                      tr.width + 20.f,
                                      std::max(0.f, tr.height + 24.f)};
            ren.drawRoundedRect(railWell,
                                nxui::Color(0.f, 0.f, 0.f,
                                    (m_theme && m_theme->mode == nxui::ThemeMode::Light
                                         ? 0.035f : 0.11f) * opacity),
                                chrome::kRadiusCard);
            ren.drawRoundedRectOutline(railWell,
                highlight.withAlpha(0.045f * opacity),
                chrome::kRadiusCard, 1.f);
        }
        if (m_fullscreenPanel) {
            // A fullscreen page is one flat sheet of working glass. A low sheen
            // at the top and a floor shade give it the same quiet depth as the
            // floating dialogs without raising the panel's base opacity.
            const bool light = m_theme && m_theme->mode == nxui::ThemeMode::Light;
            ren.drawGradientRect(
                {p.x, p.y, p.width, 260.f},
                highlight.withAlpha((light ? 0.05f : 0.07f) * opacity),
                nxui::Color(0.f, 0.f, 0.f, 0.f));
            if (!light) {
                ren.drawGradientRect(
                    {p.x, p.bottom() - 180.f, p.width, 180.f},
                    nxui::Color(0.f, 0.f, 0.f, 0.f),
                    nxui::Color::black().withAlpha(0.08f * opacity));
            }
            ren.drawRect({p.x, p.y, p.width, 1.f},
                         highlight.withAlpha(0.20f * opacity));
        } else {
            ren.drawRoundedRectOutline(p.shrunk(1.f),
                                       highlight.withAlpha(0.28f * opacity),
                                       std::max(0.f, panelRadius - 1.f), 1.f);
            ren.drawRoundedRectOutline(p, border.withAlpha(chrome::kModalRim * opacity),
                                       panelRadius, 1.5f);
        }
    }

    onContentRender(ren);

    if (ren.boxWireframeEnabled()) {
        syncDebugWireframeRects(p);
        if (m_tabBar) m_tabBar->render(ren);
        if (m_tabContent) m_tabContent->render(ren);
    }

    m_focusCursor.render(ren);
}

void TabbedOverlayScreen::onContentRender(nxui::Renderer& ren) {
    float opacity = visibilityProgress();
    nxui::Rect p = panelRect(scale());
    float textOp = m_showing ? opacity : opacity * opacity;
    const float peek = backgroundPeekAmount();
    const float chrome = 1.f - peek;
    // Tabs stay faintly readable so you can still see which page you are on.
    const float tabOp = textOp * (0.18f + 0.82f * chrome);

    ren.pushClipRect(p);
    drawOverlayHeader(ren, p, textOp * chrome);
    drawTabs(ren, p, tabOp);
    drawContent(ren, p, textOp);
    drawOverlayFooter(ren, p, textOp);
    drawDropdown(ren, p, textOp);
    drawTrackChangedToast(ren, p, textOp);
    ren.popClipRect();
}

void TabbedOverlayScreen::syncDebugWireframeRects(const nxui::Rect& panel) {
    if (!m_tabBar || !m_tabContent) return;

    nxui::Rect tr = tabsRect(panel);
    nxui::Rect cr = contentRect(panel);

    m_tabBar->setRect(tr);
    auto& tabChildren = m_tabBar->children();
    float tabY = tr.y + kTabRailInset - m_tabScrollY;
    float tabW = std::max(0.f, tr.width - kTabRailInset * 2.f);
    float tabH = kTabRowHeight - kTabCardGap;
    for (int i = 0; i < (int)tabChildren.size(); ++i) {
        tabY += tabGroupExtra(i);
        tabChildren[i]->setRect({tr.x + kTabRailInset, tabY, tabW, tabH});
        tabY += tabH + kTabCardGap + tabBranchExtraHeight(i);
    }

    m_tabContent->setRect(cr);
    if (m_tabIndex < 0 || m_tabIndex >= (int)m_tabs.size()) return;

    auto& items = m_tabs[m_tabIndex].items;
    auto& itemChildren = m_tabContent->children();

    float slideT = std::clamp(m_contentSlideAnim.value(), 0.f, 1.f);
    float slideOffset = (1.f - slideT) * 24.f * (float)m_tabSwitchDir;

    float y = cr.y - m_scrollY + slideOffset;
    float x = cr.x;
    int n = std::min((int)itemChildren.size(), (int)items.size());
    for (int i = 0; i < n; ++i) {
        float h = itemHeight(items[i], cr.width);
        itemChildren[i]->setRect({x + kContentCardInsetX, y,
                                  std::max(0.f, cr.width - kContentCardInsetX * 2.f), h});
        y += h;
    }
}

void TabbedOverlayScreen::drawBackground(nxui::Renderer& ren, const nxui::Rect& panel, float opacity) {
    if (!m_theme || opacity <= 0.01f)
        return;

    nxui::Rect screen = {0.f, 0.f, (float)ren.width(), (float)ren.height()};
    nxui::Color scrim = nxui::Color::lerp(m_theme->background, nxui::Color::black(),
                                          m_theme->mode == nxui::ThemeMode::Dark ? 0.72f : 0.28f)
        .withAlpha((m_theme->mode == nxui::ThemeMode::Dark ? 0.14f : 0.10f) * opacity);

    ren.drawRect(screen, scrim);
}

// Portrait: one row of square slots under the header plus the selected tab's
// name in a pill. The page below takes the full panel width, so nothing is
// squeezed into a 260 px column on a 720 px canvas.
void TabbedOverlayScreen::drawTopTabRail(nxui::Renderer& ren, const nxui::Rect& panel,
                                         float opacity) {
    if (!m_font || !m_theme || !m_tabBar)
        return;
    const nxui::Rect tr = tabsRect(panel);
    auto* tabPanel = static_cast<nxui::GlassBox*>(m_tabBar.get());
    tabPanel->setRect(tr);
    tabPanel->setOpacity(opacity);
    tabPanel->setCornerRadius(chrome::kRadiusCard);
    tabPanel->setBorderWidth(0.f);
    tabPanel->setBaseColor(nxui::Color(0.f, 0.f, 0.f, 0.f));
    tabPanel->setBorderColor(nxui::Color(0.f, 0.f, 0.f, 0.f));
    tabPanel->setHighlightColor(nxui::Color(0.f, 0.f, 0.f, 0.f));
    tabPanel->setPanelOpacity(1.f);

    layoutTabChildren(tr);

    const float reveal = std::clamp(m_tabReveal.value(), 0.f, 1.f);
    const float rowOpacity = opacity * reveal;
    const int slots = std::max(1, topRailSlotCount());
    const int focusSlot = std::clamp(topRailFocusIndex(), 0, slots - 1);
    auto& kids = m_tabBar->children();
    const int count = std::min((int)kids.size(), slots);
    int visibleRank = 0;
    for (int i = 0; i < count; ++i) {
        auto* tab = static_cast<SettingsTabWidget*>(kids[(size_t)i].get());
        if (!tab)
            continue;
        const nxui::Rect slotRect = topRailSlotRect(i);
        const bool onScreen = slotRect.right() >= tr.x - 4.f
                           && slotRect.x <= tr.right() + 4.f;
        tab->setVisible(onScreen);
        if (!onScreen)
            continue;
        const float stagger = (float)std::min(visibleRank, 6) * 0.05f;
        tab->setOpacity(opacity * std::clamp((reveal - stagger) / 0.55f, 0.f, 1.f));
        ++visibleRank;
        // Only the focused slot shows the keyboard ring; tapping a visible
        // neighbour still activates it on release.
        tab->sync(topRailSlotTitle(i), m_font, m_theme,
                  i == focusSlot && m_focusArea != FocusArea::Content,
                  m_focusArea == FocusArea::Tabs && i == focusSlot,
                  m_uiTime, m_tabAccentW.value(),
                  usesConsoleSettingsStyle(), tabDisabledAt(i));
    }

    ren.pushClipRect(tr);
    m_tabBar->render(ren);
    ren.popClipRect();

    if (count > 0 && focusSlot < count && m_focusArea == FocusArea::Tabs) {
        nxui::Rect focusRect = kids[(size_t)focusSlot]->rect().expanded(2.f);
        (void)tabFocusCursorRect(focusRect);
        m_focusCursor.moveTo(focusRect, chrome::kRadiusRow, chrome::kDurFast);
    }

    // Hairline between the strip and the page.
    ren.drawRoundedRect({ tr.x + 6.f, tr.bottom() + 8.f,
                          std::max(0.f, tr.width - 12.f), 1.f },
                        m_theme->panelBorder.withAlpha(chrome::kRailDivider * opacity), 0.5f);

    // More tabs than fit: the row scrolls, so show which way. Without a cue an
    // edge slot reads as the last tab instead of the end of the visible run.
    const float railScroll = std::max(0.f, topRailTotalWidth() - tr.width);
    if (railScroll > 0.5f && opacity > 0.01f) {
        const float cy = tr.y + kTabRailInset + 26.f;
        const nxui::Color cue = m_theme->textSecondary.withAlpha(0.78f * opacity);
        auto chevron = [&](float x, float dir) {
            ren.drawTriangle({ x, cy - 7.f }, { x + dir * 6.f, cy },
                             { x, cy + 7.f }, cue);
        };
        if (m_tabScrollY > 1.f)
            chevron(tr.x + 3.f, 1.f);
        if (m_tabScrollY < railScroll - 1.f)
            chevron(tr.right() - 9.f, -1.f);
    }

    if (useIconOnlyTopTabs() && opacity > 0.01f) {
        const float titleH = selectedTabTitleHeight();
        const std::string title = selectedOverlayTabTitle();
        if (!title.empty()) {
            const float scale = 0.88f;
            const nxui::Vec2 ts = m_font->measure(title);
            const float tw = ts.x * scale;
            const float th = std::max(18.f, ts.y * scale);
            constexpr float kPillPadX = 28.f;
            constexpr float kPillH = 44.f;
            const float pillW = std::clamp(tw + kPillPadX * 2.f, 120.f,
                                           std::max(120.f, tr.width));
            const float pillX = tr.x + (tr.width - pillW) * 0.5f;
            const float pillY = tr.bottom() + std::max(6.f, (titleH - kPillH) * 0.42f);
            const nxui::Rect pill = { pillX, pillY, pillW, kPillH };

            ren.drawRoundedRect(pill, m_theme->panelBase.withAlpha(0.94f * opacity), 18.f);
            ren.drawRoundedRectOutline(pill,
                m_theme->cursorNormal.withAlpha(0.52f * opacity), 18.f, 1.2f);
            ren.drawRoundedRectOutline(pill.shrunk(1.f),
                m_theme->panelHighlight.withAlpha(0.22f * opacity), 17.f, 1.f);

            constexpr float kUnderlineReserve = 7.f;
            const float textBandH = std::max(th, pill.height - kUnderlineReserve);
            const float tx = pill.x + (pill.width - tw) * 0.5f;
            const float ty = pill.y + (textBandH - th) * 0.5f;
            ren.drawText(title, { tx, ty }, m_font,
                         m_theme->textPrimary.withAlpha(0.96f * opacity), scale);

            const float underlineW = std::max(28.f, pillW * 0.42f);
            ren.drawRoundedRect(
                { pill.x + (pill.width - underlineW) * 0.5f, pill.bottom() - 6.f,
                  underlineW, 3.f },
                m_theme->cursorNormal.withAlpha(0.90f * opacity), 1.5f);
        }
    }
}

void TabbedOverlayScreen::drawTabs(nxui::Renderer& ren, const nxui::Rect& panel, float opacity) {
    if (!m_font || !m_theme || !m_tabBar) return;
    if (useTopTabRail()) {
        drawTopTabRail(ren, panel, opacity);
        return;
    }
    nxui::Rect tr = tabsRect(panel);
    auto* tabPanel = static_cast<nxui::GlassBox*>(m_tabBar.get());

    tabPanel->setRect(tr);
    tabPanel->setOpacity(opacity);
    tabPanel->setCornerRadius(chrome::kRadiusCard);
    // Open rail: no nested glass card behind the tab list. A single hairline
    // separates it from the content and the selected row supplies the surface.
    tabPanel->setBorderWidth(0.f);
    tabPanel->setBaseColor(nxui::Color(0.f, 0.f, 0.f, 0.f));
    tabPanel->setBorderColor(nxui::Color(0.f, 0.f, 0.f, 0.f));
    tabPanel->setHighlightColor(nxui::Color(0.f, 0.f, 0.f, 0.f));
    tabPanel->setPanelOpacity(1.f);

    auto& tabChildren = m_tabBar->children();
    float reveal = std::clamp(m_tabReveal.value(), 0.f, 1.f);
    float tabH = kTabRowHeight - kTabCardGap;
    float rowOpacity = opacity * reveal;
    float rowYOffset = (1.f - reveal) * 6.f;
    float tabW = std::max(0.f, tr.width - kTabRailInset * 2.f);
    // Whole-pixel offsets: a fractional row y re-rasterizes label text every
    // frame, which reads as shimmer while the rail moves.
    float tabY = tr.y + kTabRailInset - std::round(m_tabScrollY) - rowYOffset;
    struct BranchDraw {
        int index = -1;
        nxui::Rect rect;
    };
    BranchDraw branchDraw;
    int visibleTabRank = 0;
    int activeGroupStart = 0;
    if (!m_tabs.empty()) {
        activeGroupStart = std::clamp(m_tabIndex, 0, (int)m_tabs.size() - 1);
        while (activeGroupStart > 0
               && m_tabs[(size_t)activeGroupStart - 1].group
                    == m_tabs[(size_t)activeGroupStart].group)
            --activeGroupStart;
    }

    for (int i = 0; i < (int)tabChildren.size() && i < (int)m_tabs.size(); ++i) {
        tabY += tabGroupExtra(i);
        auto* tab = static_cast<SettingsTabWidget*>(tabChildren[i].get());
        tab->setRect({tr.x + kTabRailInset, tabY + rowYOffset, tabW, tabH});
        // The rail holds more entries than fit and every tab draws a glass
        // plate, border, label and accent. Skip the ones outside
        // the clip instead of syncing and submitting all of them each frame.
        const bool onScreen = tab->rect().bottom() >= tr.y - 4.f
                           && tab->rect().y <= tr.bottom() + 4.f;
        tab->setVisible(onScreen);
        if (onScreen) {
            // Stagger only the visible rows. Keying this on the absolute tab
            // index left every row past the fold dimmed, and the last tab
            // never became opaque even after the rail scrolled to it.
            const float stagger = (float)std::min(visibleTabRank, 6) * 0.05f;
            tab->setOpacity(opacity * std::clamp(
                (reveal - stagger) / 0.55f, 0.f, 1.f));
            ++visibleTabRank;
            const bool branchFocus = (i == m_tabIndex) && tabBranchConsumesFocus();
            tab->sync(m_tabs[i].name,
                      m_font,
                      m_theme,
                      i == m_tabIndex,
                      m_focusArea == FocusArea::Tabs && i == m_tabIndex && !branchFocus,
                      m_uiTime,
                      m_tabAccentW.value(),
                      usesConsoleSettingsStyle(), tabDisabledAt(i));
        }
        tabY += tabH + kTabCardGap;
        const float extra = tabBranchExtraHeight(i);
        if (extra > 0.5f) {
            // Same card height as parent tabs (pitch minus gap), just indented.
            if (onScreen) {
                const float branchH = std::max(0.f, std::min(tabH, extra - kTabCardGap));
                branchDraw = {
                    i,
                    {
                        tr.x + kTabRailInset + 20.f,
                        tabY + rowYOffset,
                        std::max(0.f, tabW - 20.f),
                        branchH
                    }
                };
            }
            tabY += extra;
        }
    }

    if (m_focusArea == FocusArea::Tabs && m_tabIndex >= 0 && m_tabIndex < (int)tabChildren.size()) {
        nxui::Rect focusRect = tabChildren[m_tabIndex]->rect().expanded(1.f);
        (void)tabFocusCursorRect(focusRect);
        m_focusCursor.moveTo(focusRect, chrome::kRadiusRow + chrome::kFocusExpansion, chrome::kDurFast);
    }

    ren.drawRoundedRect({tr.right() + 12.f, tr.y + 6.f, 1.f,
                         std::max(0.f, tr.height - 12.f)},
                        m_theme->panelBorder.withAlpha(chrome::kRailDivider * opacity), 0.5f);
    ren.pushClipRect(tr);
    m_tabBar->render(ren);
    for (int i = 0; i < (int)tabChildren.size() && i < (int)m_tabs.size(); ++i) {
        if (m_tabs[i].group.empty()
            || (i > 0 && m_tabs[i - 1].group == m_tabs[i].group))
            continue;
        const nxui::Rect& tabRect = tabChildren[i]->rect();
        float capY = tabRect.y - kTabGroupHeight + 7.f;
        const bool activeGroup = (i == activeGroupStart);
        if (capY < tr.y + 8.f) {
            if (!activeGroup)
                continue;
            // Keep the active group heading available while its rows scroll
            // under it, instead of letting the label disappear above the rail.
            capY = tr.y + 8.f;
            ren.drawRoundedRect({tr.x + 4.f, tr.y + 2.f, std::max(0.f, tr.width - 8.f), 24.f},
                                settingsSurface(m_theme, 0.94f * opacity),
                                chrome::kRadiusControl);
            ren.drawRoundedRect({tr.x + 12.f, tr.y + 25.f,
                                 std::max(0.f, tr.width - 24.f), 1.f},
                                m_theme->panelBorder.withAlpha(0.16f * opacity), 0.5f);
        }
        if (capY > tr.bottom() + 4.f)
            continue;
        drawTabGroupHeader(ren, tr, m_tabs[i].group, capY, rowOpacity);
    }
    if (branchDraw.index >= 0)
        drawTabBranch(ren, branchDraw.index, branchDraw.rect, rowOpacity);
    ren.popClipRect();

    const float totalHeight = tabRailContentHeight();
    const float maxScroll = std::max(0.f, totalHeight - tr.height);
    if (maxScroll > 0.f) {
        const float trackH = std::max(34.f, tr.height * tr.height / totalHeight);
        const float travel = std::max(0.f, tr.height - trackH - 16.f);
        const float thumbY = tr.y + 8.f + travel * std::clamp(m_tabScrollY / maxScroll, 0.f, 1.f);
        ren.drawRoundedRect({tr.right() - 7.f, thumbY, 3.f, trackH},
                            m_theme->cursorNormal.withAlpha(0.42f * opacity), 1.5f);
    }
}

void TabbedOverlayScreen::drawContent(nxui::Renderer& ren, const nxui::Rect& panel, float opacity) {
    if (!m_font || !m_smallFont || !m_theme) return;
    if (m_tabIndex < 0 || m_tabIndex >= (int)m_tabs.size()) return;
    if (!m_tabContent) return;

    nxui::Rect cr = contentRect(panel);
    const float peek = backgroundPeekAmount();
    const float chrome = 1.f - peek;
    auto* contentPanel = static_cast<nxui::GlassBox*>(m_tabContent.get());
    contentPanel->setRect(cr);
    contentPanel->setOpacity(opacity);
    contentPanel->setBorderWidth(1.f);
    contentPanel->setPanelOpacity(1.f);
    if (usesConsoleSettingsStyle()) {
        // Shallow, mostly opaque page surface. Nested glass cards gave the list
        // a web-app look; a flatter pane lets the row type and accent work.
        contentPanel->setCornerRadius(chrome::kRadiusRow);
        contentPanel->setBaseColor(settingsSurface(m_theme,
            m_theme->mode == nxui::ThemeMode::Dark ? 0.34f : 0.58f));
        contentPanel->setBorderColor(m_theme->panelBorder.withAlpha(0.16f));
        contentPanel->setHighlightColor(nxui::Color(0.f, 0.f, 0.f, 0.f));
    } else {
        contentPanel->setCornerRadius(chrome::kRadiusCard);
        contentPanel->setBaseColor(m_theme->panelBase.withAlpha(chrome::kWorkingAlpha));
        contentPanel->setBorderColor(m_theme->panelBorder.withAlpha(0.30f));
        contentPanel->setHighlightColor(m_theme->panelHighlight.withAlpha(0.08f));
    }

    if (usesCustomContentLayout()) {
        contentPanel->render(ren);
        ren.pushClipRect(cr);
        drawCustomContent(ren, panel, cr, opacity);
        ren.popClipRect();
        return;
    }

    auto& items = m_tabs[m_tabIndex].items;
    auto& itemChildren = m_tabContent->children();
    // Measurements are cached when the rows are built; re-measuring all of them
    // (and building a string cache key per row) every frame made scrolling and
    // tab switches fight the frame budget.
    const std::vector<float>* heights = nullptr;
    if (m_tabIndex < (int)m_cachedItemHeights.size()
        && m_cachedItemHeights[(size_t)m_tabIndex].size() == items.size())
        heights = &m_cachedItemHeights[(size_t)m_tabIndex];
    auto rowHeight = [&](int i) {
        return heights ? (*heights)[(size_t)i]
                       : itemHeight(items[(size_t)i], cr.width);
    };
    int focusedRawIdx = (m_focusArea == FocusArea::Content && focusableCount() > 0)
        ? rawIndexFromFocusable(m_contentIdx) : -1;

    const     float reveal = opacity * std::clamp(m_tabReveal.value(), 0.f, 1.f);

    // Whole-pixel row offsets: fractional positions re-rasterize every label
    // each frame, which reads as shimmer while the list scrolls.
    float y = cr.y + ui::kSpace4 - std::round(m_scrollY);
    float x = cr.x;
    int visibleRank = 0;
    int n = std::min((int)itemChildren.size(), (int)items.size());
    for (int i = 0; i < n; ++i) {
        float h = rowHeight(i);
        if (items[i].hidden || h <= 0.f) {
            items[i].contentFocused = false;
            itemChildren[i]->setVisible(false);
            continue;
        }
        nxui::Rect itemRect = {
            x + kContentCardInsetX,
            y,
            std::max(0.f, cr.width - kContentCardInsetX * 2.f),
            h
        };
        bool visible = itemRect.bottom() >= cr.y - 8.f && itemRect.y <= cr.bottom() + 8.f;
        const bool selected = (i == focusedRawIdx);
        items[i].contentFocused = selected;

        itemChildren[i]->setVisible(visible);
        if (!visible) {
            y += h;
            continue;
        }

        // Rows cascade in one after another, top to bottom. Ranking by visible
        // position rather than item index keeps the first row on screen leading
        // the cascade even when the tab was left scrolled down.
        const float rowT = std::clamp(
            (m_contentStaggerT - (float)std::min(visibleRank, 6) * kRowStaggerDelay)
                / kRowRevealDur,
            0.f, 1.f);
        const float rowEase = nxui::Easing::outCubic(rowT);
        ++visibleRank;

        itemRect.y += (1.f - rowEase) * 18.f * (float)m_tabSwitchDir;
        float rowOpacity = reveal * rowEase;
        if (!selected)
            rowOpacity *= chrome;

        itemChildren[i]->setRect(itemRect);
        itemChildren[i]->setOpacity(rowOpacity);

        auto* card = static_cast<SettingsItemCard*>(itemChildren[i].get());
        // Dual-button action rows (Select + ×): suppress the full-row card
        // highlight so L/R focus on the buttons themselves stays readable.
        const bool multiButton = selected
            && items[i].type == ItemType::Action
            && items[i].hasSecondaryAction();
        card->sync(m_theme, multiButton ? false : selected, rowOpacity, m_uiTime);
        // Hairline between rows keeps the flat list legible without boxing
        // every entry; section headers stay open above their group.
        if (items[i].type != ItemType::Section) {
            ren.drawRoundedRect({itemRect.x + 12.f, itemRect.bottom() - 0.5f,
                                 std::max(0.f, itemRect.width - 24.f), 1.f},
                                m_theme->panelBorder.withAlpha(
                                    (m_theme->mode == nxui::ThemeMode::Dark
                                         ? chrome::kHairlineDark : chrome::kHairlineLight)
                                    * rowOpacity), 0.5f);
        }

        if (selected) {
            if (multiButton) {
                const nxui::Rect& hit = items[i].actionButtonFocus == 1
                    ? items[i].secondaryHit : items[i].primaryHit;
                if (hit.width > 1.f && hit.height > 1.f)
                    m_focusCursor.moveTo(hit.expanded(chrome::kFocusExpansion),
                                         chrome::kRadiusControl + chrome::kFocusExpansion,
                                         chrome::kDurFast);
                else
                    m_focusCursor.moveTo(itemChildren[i]->rect().expanded(chrome::kFocusExpansion),
                                         chrome::kRadiusRow + chrome::kFocusExpansion,
                                         chrome::kDurFast);
            } else {
                m_focusCursor.moveTo(itemChildren[i]->rect().expanded(chrome::kFocusExpansion),
                                     (items[i].type == ItemType::Section
                                          ? chrome::kRadiusControl : chrome::kRadiusRow)
                                         + chrome::kFocusExpansion,
                                     chrome::kDurFast);
            }
        }
        y += h;
    }

    ren.pushClipRect(cr);
    m_tabContent->render(ren);
    ren.popClipRect();

    float totalH = contentTotalHeight() + 16.f;
    if (totalH > cr.height + 1.f) {
        float maxScroll = std::max(1.f, totalH - cr.height + 20.f);
        float trackH = std::max(42.f, cr.height * std::clamp(cr.height / totalH, 0.12f, 1.f));
        float trackX = cr.right() - 8.f;
        float trackY = cr.y + 16.f;
        float trackAreaH = std::max(1.f, cr.height - 32.f);
        float thumbY = trackY + (trackAreaH - trackH) * std::clamp(m_scrollY / maxScroll, 0.f, 1.f);
        nxui::Rect rail = {trackX, trackY, 3.f, trackAreaH};
        nxui::Rect thumb = {trackX - 0.5f, thumbY, 4.f, trackH};
        ren.drawRoundedRect(rail, m_theme->panelBorder.withAlpha(0.16f * opacity * chrome), 1.5f);
        ren.drawRoundedRect(thumb, m_theme->cursorNormal.withAlpha(0.46f * opacity * chrome), 2.f);
    }

}

void TabbedOverlayScreen::drawDropdown(nxui::Renderer& ren, const nxui::Rect& panel, float opacity) {
    if (!m_theme || !m_smallFont || m_tabIndex < 0 || m_tabIndex >= (int)m_tabs.size()) return;

    const float openRaw = m_dropdownAnim.value();
    if (openRaw <= 0.01f) return;
    const float open = std::min(openRaw, 1.15f);

    auto& items = m_tabs[m_tabIndex].items;
    if (m_dropdownRawIdx < 0 || m_dropdownRawIdx >= (int)items.size()) return;
    auto& item = items[m_dropdownRawIdx];
    if (item.type != ItemType::Selector || item.options.empty()) return;

    nxui::Rect cr = contentRect(panel);

    float y = cr.y + ui::kSpace4 - std::round(m_scrollY);
    for (int i = 0; i < m_dropdownRawIdx; ++i)
        y += itemHeight(items[i], cr.width);
    float rowH = itemHeight(item, cr.width);

    const DropdownGeom geom = layoutDropdown(cr);
    if (!geom.valid)
        return;

    int total = (int)item.options.size();
    int visible = geom.visible;
    float optH = geom.optH;
    float listH = geom.listH;
    float ctrlX = geom.ctrlX;
    float ctrlW = geom.ctrlW;
    float dy = geom.dy;
    m_dropdownVisible = visible;

    float visualStart = 0.f;
    if (total > visible)
        visualStart = std::clamp(m_dropdownVisualStart, 0.f, (float)(total - visible));
    int start = std::clamp((int)std::floor(visualStart), 0, std::max(0, total - visible));
    float rowOffset = (float)start - visualStart;

    float scale = 0.965f + 0.035f * open;
    float w = ctrlW * scale;
    float h = listH * scale;
    float dx = ctrlX + (ctrlW - w) * 0.5f;
    float fy = dy + (listH - h) * 0.5f + (1.f - open) * 8.f;

    nxui::Rect pop = { dx, fy, w, h };

    float a = opacity * std::clamp(open, 0.f, 1.f);
    nxui::Color bg = m_theme->mode == nxui::ThemeMode::Dark
        ? nxui::Color::lerp(m_theme->panelBase, nxui::Color(0.055f, 0.060f, 0.075f, 1.f), 0.36f).withAlpha(chrome::kModalAlpha * a)
        : nxui::Color::lerp(m_theme->panelBase, nxui::Color(0.98f, 0.985f, 1.f, 1.f), 0.30f).withAlpha(chrome::kModalAlpha * a);
    const float radius = chrome::kRadiusCard;

    nxui::Rect contact = pop;
    contact.y += 6.f;
    ren.drawRoundedRect(contact.expanded(3.f), nxui::Color::black().withAlpha(0.12f * a), radius + 3.f);
    ren.drawRoundedRect(pop.expanded(1.f), m_theme->panelHighlight.withAlpha(0.08f * a), radius + 1.f);
    ren.drawRoundedRect(pop, bg, radius);
    ren.drawRoundedRectOutline(pop,
                               m_theme->panelBorder.withAlpha(chrome::kModalRim * a),
                               radius, 1.4f);
    ren.drawRoundedRectOutline(pop.shrunk(2.f),
                               m_theme->panelHighlight.withAlpha(0.10f * a),
                               std::max(0.f, radius - 2.f), 1.f);

    nxui::Rect listClip = pop.shrunk(6.f);
    ren.pushClipRect(listClip);

    for (int i = 0; i < visible + 1; ++i) {
        int idx = start + i;
        if (idx < 0 || idx >= total)
            continue;
        float rowReveal = std::clamp((open - i * 0.025f) / 0.25f, 0.f, 1.f);
        float ry = listClip.y + 3.f + (rowOffset + (float)i) * optH + (1.f - rowReveal) * 5.f;
        nxui::Rect rr = { listClip.x + 3.f, ry, listClip.width - 6.f, optH - 2.f };
        if (rr.bottom() < listClip.y || rr.y > listClip.bottom())
            continue;

        const bool optEnabled = item.optionEnabled(idx);
        const bool hovered = optEnabled && idx == m_dropdownHover;
        const bool active = optEnabled && idx == item.intVal;
        const float rowAlpha = a * rowReveal;
        const float contentAlpha = rowAlpha * (optEnabled ? 1.f : 0.38f);
        if (active) {
            ren.drawRoundedRect(rr,
                                m_theme->panelHighlight.withAlpha(0.065f * rowAlpha),
                                chrome::kRadiusControl);
            ren.drawRoundedRectOutline(rr.shrunk(1.f),
                                       m_theme->panelHighlight.withAlpha(0.075f * rowAlpha),
                                       chrome::nested(chrome::kRadiusControl, 1.f),
                                       1.f);
        }
        if (hovered) {
            float pulse = 0.9f + 0.1f * (std::sin(m_uiTime * 5.2f) * 0.5f + 0.5f);
            nxui::Color hi = m_theme->cursorNormal.withAlpha(0.20f * pulse * rowAlpha);
            ren.drawRoundedRect(rr, hi, chrome::kRadiusControl);
            ren.drawRoundedRectOutline(rr,
                                       m_theme->cursorNormal.withAlpha(0.42f * rowAlpha),
                                       chrome::kRadiusControl,
                                       1.2f);
            if (m_dropdownOpen)
                m_focusCursor.moveTo(rr.shrunk(0.5f), chrome::kRadiusControl,
                                     chrome::kDurFast);
        }

        nxui::Color tc = optEnabled
            ? (active ? m_theme->textPrimary : m_theme->textSecondary)
            : m_theme->textSecondary;
        std::string displayText = item.options[idx];
        float maxWidth = std::max(0.f, rr.width - 34.f);
        if (!displayText.empty()) {
            nxui::Vec2 tsz = m_smallFont->measure(displayText);
            if (tsz.x > maxWidth) {
                displayText = switchu::ui::text::ellipsize(
                    m_smallFont, displayText, maxWidth, chrome::kTypeRow);
            }
        }
        float tx = rr.x + 14.f;
        float ty = chrome::capCenteredY(*m_smallFont, rr, displayText, chrome::kTypeRow);
        ren.drawText(displayText, {tx, ty}, m_smallFont,
                     tc.withAlpha(contentAlpha), chrome::kTypeRow);
        if (active) {
            const nxui::Vec2 ck{rr.right() - 17.f, rr.center().y};
            const nxui::Color ink =
                m_theme->cursorNormal.withAlpha(0.90f * contentAlpha);
            ren.drawLine({ck.x - 5.f, ck.y}, {ck.x - 1.f, ck.y + 4.f}, ink, 1.8f);
            ren.drawLine({ck.x - 1.f, ck.y + 4.f}, {ck.x + 5.f, ck.y - 4.f}, ink, 1.8f);
        }
    }

    ren.popClipRect();

    if (total > visible) {
        float railH = std::max(1.f, pop.height - 24.f);
        float thumbH = std::max(24.f, railH * ((float)visible / (float)total));
        float maxStart = (float)std::max(1, total - visible);
        float thumbY = pop.y + 12.f + (railH - thumbH) * (visualStart / maxStart);
        nxui::Rect rail = {pop.right() - 10.f, pop.y + 12.f, 3.f, railH};
        nxui::Rect thumb = {pop.right() - 10.5f, thumbY, 4.f, thumbH};
        ren.drawRoundedRect(rail, m_theme->panelBorder.withAlpha(0.22f * a), 1.5f);
        ren.drawRoundedRect(thumb, m_theme->cursorNormal.withAlpha(0.56f * a), 2.f);
    }
}

void TabbedOverlayScreen::drawTrackChangedToast(nxui::Renderer& ren, const nxui::Rect& panel, float opacity) {
    if (!m_smallFont || !m_theme) return;
    float t = m_trackToastAnim.value();
    if (t <= 0.01f || m_toastText.empty()) return;

    // Wrap to at most two lines instead of truncating with "...". Status
    // messages here carry real information ("4:3 only - reloading..."), and a
    // silently cut sentence is worse than a slightly taller toast.
    constexpr float kToastScale = chrome::kTypeRow;
    const float maxTextWidth = 420.f - ui::kSpace5;
    std::string lines[2];
    {
        std::string rest = m_toastText;
        for (int line = 0; line < 2 && !rest.empty(); ++line) {
            std::size_t cut = rest.size();
            if (m_smallFont->measure(rest).x * kToastScale > maxTextWidth) {
                cut = 0;
                std::size_t search = 0;
                while (true) {
                    const std::size_t space = rest.find(' ', search);
                    if (space == std::string::npos)
                        break;
                    if (m_smallFont->measure(rest.substr(0, space)).x * kToastScale
                        > maxTextWidth)
                        break;
                    cut = space;
                    search = space + 1;
                }
                if (cut == 0)
                    cut = rest.size();
            }
            lines[line] = rest.substr(0, cut);
            rest = (cut < rest.size()) ? rest.substr(std::min(rest.size(), cut + 1))
                                       : std::string();
        }
        if (!rest.empty()) {
            lines[1] = switchu::ui::text::ellipsize(
                m_smallFont, lines[1], maxTextWidth, kToastScale);
        }
    }
    const bool twoLines = !lines[1].empty();
    nxui::Vec2 tsz = m_smallFont->measure(twoLines ? lines[0] : m_toastText);
    const float lineH = tsz.y * 0.72f;
    float textWidth = 0.f;
    for (int line = 0; line < (twoLines ? 2 : 1); ++line)
        textWidth = std::max(textWidth,
            m_smallFont->measure(lines[line]).x * kToastScale);
    textWidth = std::min(maxTextWidth, textWidth);
    float scale = 0.96f + 0.04f * t;
    float w = std::clamp(textWidth + ui::kSpace6, 220.f, 420.f) * scale;
    float h = (twoLines ? 58.f : 40.f) * scale;
    float x = panel.right() - 24.f - w;
    float y = panel.y + 18.f;
    nxui::Rect r = {x, y, w, h};

    nxui::Color bg = (m_theme->mode == nxui::ThemeMode::Dark)
        ? nxui::Color(0.10f, 0.14f, 0.20f, 0.92f * t * opacity)
        : nxui::Color(0.90f, 0.95f, 1.00f, 0.94f * t * opacity);
    nxui::Color bd = m_theme->cursorNormal.withAlpha(0.65f * t * opacity);

    ren.drawRoundedRect(r, bg, chrome::kRadiusControl);
    ren.drawRoundedRectOutline(r, bd, chrome::kRadiusControl, 1.5f);

    const int lineCount = twoLines ? 2 : 1;
    const float blockH = lineH * static_cast<float>(lineCount);
    const float firstY = r.y + (r.height - blockH) * 0.5f;
    for (int line = 0; line < lineCount; ++line) {
        const std::string& text = twoLines ? lines[line] : m_toastText;
        const float tx = r.x + ui::kSpace3;
        const float ty = firstY + lineH * static_cast<float>(line);
        ren.drawText(text, {tx, ty}, m_smallFont,
                     m_theme->textPrimary.withAlpha(t * opacity), kToastScale);
    }
}

// Portrait strip placement lives here because SettingsTabWidget and the rail
// card gap are file-local to this translation unit.
void TabbedOverlayScreen::layoutTabChildren(const nxui::Rect& tr) {
    if (!m_tabBar)
        return;
    if (!useTopTabRail()) {
        // Vertical rail rows are positioned by rebuildTabBar(); nothing to do.
        (void)tr;
        return;
    }
    const bool iconOnly = useIconOnlyTopTabs();
    auto& kids = m_tabBar->children();
    const int count = std::min((int)kids.size(), std::max(1, topRailSlotCount()));
    for (int i = 0; i < count; ++i) {
        auto* tab = static_cast<SettingsTabWidget*>(kids[(size_t)i].get());
        if (!tab)
            continue;
        tab->setTopRail(true);
        // A glyph-only slot draws nothing when the tab has no glyph, which is
        // why portrait Settings showed an empty strip: fall back to the label
        // for any tab that has no icon of its own.
        const bool slotIconOnly = iconOnly
            && topRailSlotGlyph(i) != TabbedOverlayScreen::TabGlyph::None;
        tab->setIconOnly(slotIconOnly);
        tab->setLabelFallback(!slotIconOnly);
        tab->setGlyph(topRailSlotGlyph(i));
        tab->setRect(topRailSlotRect(i));
    }
}
