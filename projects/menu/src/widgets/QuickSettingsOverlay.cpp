#include "QuickSettingsOverlay.hpp"
#include "../ui/ChromeTokens.hpp"
#include "../ui/DrawChrome.hpp"
#include "../ui/FocusHighlight.hpp"
#include "../ui/TextFit.hpp"
#include "core/DebugLog.hpp"

#include <nxui/core/Renderer.hpp>
#include <nxui/core/I18n.hpp>
#include <nxui/core/Animation.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#ifdef __SWITCH__
#include <switch.h>
#include <switch/services/ts.h>
#include <switch/services/tc.h>
#endif

namespace {

#ifdef __SWITCH__
class SettingsNifmSystemSession {
public:
    ~SettingsNifmSystemSession() {
        serviceClose(&m_general);
        serviceClose(&m_static);
    }

    Result open() {
        Result rc = smGetService(&m_static, "nifm:s");
        if (R_SUCCEEDED(rc))
            rc = serviceConvertToDomain(&m_static);
        if (R_SUCCEEDED(rc)) {
            const u64 reserved = 0;
            serviceAssumeDomain(&m_static);
            rc = serviceDispatchIn(&m_static, 5, reserved,
                .in_send_pid = true,
                .out_num_objects = 1,
                .out_objects = &m_general,
            );
        }
        return rc;
    }

    Result getWirelessCommunicationEnabled(bool* out) {
        u8 value = 0;
        serviceAssumeDomain(&m_general);
        Result rc = serviceDispatchOut(&m_general, 17, value);
        if (R_SUCCEEDED(rc) && out)
            *out = (value & 1) != 0;
        return rc;
    }

    Result setWirelessCommunicationEnabled(bool enabled) {
        const u8 value = enabled ? 1 : 0;
        serviceAssumeDomain(&m_general);
        return serviceDispatchIn(&m_general, 16, value);
    }

private:
    Service m_static{};
    Service m_general{};
};

static Result queryAirplaneMode(bool* outAirplaneMode) {
    SettingsNifmSystemSession session;
    Result rc = session.open();
    if (R_SUCCEEDED(rc)) {
        bool wirelessEnabled = true;
        rc = session.getWirelessCommunicationEnabled(&wirelessEnabled);
        if (R_SUCCEEDED(rc) && outAirplaneMode) {
            *outAirplaneMode = !wirelessEnabled;
        }
    }
    return rc;
}

static Result setAirplaneModeSetting(bool enableAirplaneMode) {
    SettingsNifmSystemSession session;
    Result rc = session.open();
    if (R_SUCCEEDED(rc)) {
        rc = session.setWirelessCommunicationEnabled(!enableAirplaneMode);
    }
    return rc;
}
#endif

static constexpr float kPanelWidth  = 440.f;
static constexpr float kPanelHeight = 598.f;
static constexpr float kPanelTop    = 16.f;
static constexpr float kPanelMarginRight = 20.f;
static constexpr float kPlaylistWidth = 300.f;
static constexpr float kAnimDuration = switchu::ui::chrome::kDurPanel;

// Uniform vertical rhythm: title breath, then the same gap between every widget.
static constexpr float kTitleY = 14.f;
static constexpr float kTitleLineH = 26.f;
static constexpr float kTitleBreath = 14.f;
static constexpr float kWidgetGap = 10.f;
static constexpr float kStatusH = 58.f;
static constexpr float kSliderItemH = 54.f;
static constexpr float kToggleH = 44.f;
static constexpr float kPowerBtnH = 52.f;
static constexpr float kPowerBtnGap = 8.f;
static constexpr float kPowerTextScale = switchu::ui::chrome::kTypeTitle;
static constexpr float kPowerIconScale = 0.96f;
static constexpr float kPowerMoonScale = 1.18f;
static constexpr float kPowerIconGap = 7.f;

static constexpr float kPlaylistRowH = 40.f;
static constexpr float kPlaylistRowVisualH = kPlaylistRowH - 4.f;

// Visible row window for the playlist list. Drawing used to walk every track
// in the library each frame just to skip the off-screen ones; a long playlist
// paid O(N) work per frame while scrolling.
static void playlistVisibleRowRange(int count, const nxui::Rect& list,
                                    float scrollY, int& first, int& last) {
    if (count <= 0) {
        first = 0;
        last = -1;
        return;
    }
    first = std::max(0, static_cast<int>(std::floor(
        (scrollY - kPlaylistRowVisualH) / kPlaylistRowH)) - 1);
    last = std::min(count - 1, static_cast<int>(std::ceil(
        (list.height + scrollY) / kPlaylistRowH)) + 1);
}
static constexpr float kPlaylistThumbSize = 28.f;
static constexpr float kPlaylistThumbGap = 8.f;
static constexpr float kSliderTrackH = 14.f;
static constexpr float kSliderLabelScale = switchu::ui::chrome::kTypeRow;
// Player now-playing strip: a step up from playlist thumbs (28). Card height is
// tuned so padding under the power row equals kWidgetGap.
static constexpr float kMusicNowPlayingThumbSize = 36.f;
static constexpr float kMusicNowPlayingThumbGap = 10.f;

static constexpr float kStatusY = kTitleY + kTitleLineH + kTitleBreath;
// Status sits above the player; Airplane + Wi-Fi share one row.
static constexpr float kMusicY = kStatusY + kStatusH + kWidgetGap;
static constexpr float kMusicNowPlayingPadY = 5.f;
static constexpr float kMusicNowPlayingH = 44.f;
static constexpr float kMusicControlsY = kMusicNowPlayingPadY + kMusicNowPlayingH + 5.f;
static constexpr float kMusicControlsH = 44.f;
static constexpr float kMusicProgressLabelY = kMusicControlsY + kMusicControlsH + 10.f;
static constexpr float kMusicProgressTrackY = kMusicProgressLabelY + 22.f;
// +14 bottom inset → power-row slack == kWidgetGap (10).
static constexpr float kMusicH = kMusicProgressTrackY + kSliderTrackH + 14.f;
static constexpr float kBgmY = kMusicY + kMusicH + kWidgetGap;
static constexpr float kSfxY = kBgmY + kSliderItemH + kWidgetGap;
static constexpr float kBrightnessY = kSfxY + kSliderItemH + kWidgetGap;
static constexpr float kNetRowY = kBrightnessY + kSliderItemH + kWidgetGap;
static constexpr float kAirplaneY = kNetRowY;
static constexpr float kWifiY = kNetRowY;
static constexpr float kNetRowGap = kWidgetGap;
// Power row sits where the old section title was — same gap as every other widget.
static constexpr float kPowerBtnY = kNetRowY + kToggleH + kWidgetGap;
// Fullscreen cover overlay player.
static constexpr float kCoverFsCardW = 560.f;
static constexpr float kCoverFsCardH = 168.f;
static constexpr float kCoverFsCardBottomPad = 36.f;
static constexpr float kCoverFsTitleScale = switchu::ui::chrome::kTypeHeader;
static constexpr float kCoverFsControlsY = 46.f;
static constexpr float kCoverFsControlsH = 48.f;
static constexpr float kCoverFsProgressLabelY = 108.f;
static constexpr float kCoverFsProgressTrackY = 130.f;
static constexpr int kCoverFsControlCount = 6; // Prev..Playlist
static constexpr float kCoverFsPlaylistHeaderH = 40.f;
static constexpr float kCoverFsPlaylistListPad = 10.f;
static constexpr float kPlaylistHeaderBaseH = 42.f;
static constexpr float kPlaylistArtPad = 12.f;
// Match playlist entry gutter (list inset); a touch wider than the old full-bleed.
static constexpr float kPlaylistArtSidePad = 16.f;
static constexpr float kMusicCardLabelSidePad = 12.f;
static constexpr float kPlaylistEyeSize = 28.f;
static constexpr float kPlaylistHandleW = 28.f;
static constexpr float kPlaylistTreeIndent = 20.f;
static constexpr int kPlaylistThumbCacheMax = 20;
static constexpr float kPlaylistListBottomPad = 12.f;

// Bandcamp-style title marquee (see title_marquee.py).
static constexpr float kMarqueeStartDelay = 0.40f;
static constexpr float kMarqueeSpeedPx = 50.f;
static constexpr float kMarqueeGapPx = 24.f;

static std::string utf8Codepoint(uint32_t cp) {
    std::string out;
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    return out;
}

static void drawWifiIcon(nxui::Renderer& ren, nxui::Vec2 center, const nxui::Color& color, float scale = 1.0f) {
    ren.drawCircle(center, 1.8f * scale, color);

    const float radii[] = { 5.5f * scale, 10.0f * scale, 14.5f * scale };
    for (float r : radii) {
        constexpr int steps = 8;
        constexpr float degStart = 225.0f;
        constexpr float degEnd = 315.0f;
        constexpr float degStep = (degEnd - degStart) / steps;
        nxui::Vec2 prev;
        for (int i = 0; i <= steps; ++i) {
            float deg = degStart + i * degStep;
            float rad = deg * (3.14159265358979323846f / 180.0f);
            nxui::Vec2 pt = { center.x + r * std::cos(rad), center.y + r * std::sin(rad) };
            if (i > 0) {
                ren.drawLine(prev, pt, color, 1.8f * scale);
            }
            prev = pt;
        }
    }
}

// Compact airplane mark — same visual weight as drawWifiIcon at equal scale.
static void drawAirplaneIcon(nxui::Renderer& ren, nxui::Vec2 center, const nxui::Color& color, float scale = 1.0f) {
    const float s = scale;
    const float thick = 1.9f * s;
    // Nose → tail fuselage (slight climb).
    const nxui::Vec2 nose = {center.x + 11.0f * s, center.y - 1.5f * s};
    const nxui::Vec2 tail = {center.x - 10.5f * s, center.y + 1.0f * s};
    ren.drawLine(tail, nose, color, thick);
    // Main wings.
    ren.drawLine({center.x - 1.5f * s, center.y - 0.2f * s},
                 {center.x - 5.5f * s, center.y - 8.5f * s}, color, thick);
    ren.drawLine({center.x - 1.5f * s, center.y - 0.2f * s},
                 {center.x - 5.5f * s, center.y + 8.5f * s}, color, thick);
    // Tailplane.
    ren.drawLine({center.x - 8.0f * s, center.y + 0.6f * s},
                 {center.x - 11.0f * s, center.y - 4.5f * s}, color, 1.6f * s);
    ren.drawLine({center.x - 8.0f * s, center.y + 0.6f * s},
                 {center.x - 11.0f * s, center.y + 4.5f * s}, color, 1.6f * s);
    // Nose tip accent.
    ren.drawCircle(nose, 1.6f * s, color);
}

static void drawMoonIcon(nxui::Renderer& ren, nxui::Vec2 center, const nxui::Color& color, float scale = 1.0f) {
    const int R = static_cast<int>(std::round(7.0f * scale));
    const float r = 6.0f * scale;
    const float dx = 2.5f * scale;

    for (int y_off = -R; y_off <= R; ++y_off) {
        float val_out = static_cast<float>(R * R - y_off * y_off);
        if (val_out < 0.0f) continue;
        float x_out_left = -std::sqrt(val_out);
        float x_out_right = std::sqrt(val_out);

        float val_in = r * r - static_cast<float>(y_off * y_off);
        float x_in_left = (val_in >= 0.0f) ? (dx - std::sqrt(val_in)) : x_out_right;

        float x1 = center.x + x_out_left;
        float x2 = center.x + std::min(x_out_right, x_in_left);
        if (x2 > x1) {
            ren.drawLine({x1, center.y + static_cast<float>(y_off)},
                         {x2, center.y + static_cast<float>(y_off)}, color, 1.0f);
        }
    }
}

static std::string ellipsize(nxui::Font* font, const std::string& text, float maxWidth, float scale) {
    return switchu::ui::text::ellipsize(font, text, maxWidth, scale);
}

static void drawFilledTriangle(nxui::Renderer& ren,
                               const nxui::Vec2& a, const nxui::Vec2& b, const nxui::Vec2& c,
                               const nxui::Color& color) {
    ren.drawTriangle(a, b, c, color);
}

static void drawRoundedBar(nxui::Renderer& ren, float x, float y, float w, float h,
                           const nxui::Color& color) {
    const float r = std::min(w, h) * 0.5f;
    ren.drawRoundedRect({x, y, w, h}, color, r);
}

static void drawArcStroke(nxui::Renderer& ren, nxui::Vec2 center, float radius,
                          float degStart, float degEnd, const nxui::Color& color,
                          float thickness, int steps = 16) {
    nxui::Vec2 prev;
    for (int i = 0; i <= steps; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(steps);
        float deg = degStart + (degEnd - degStart) * t;
        float rad = deg * (3.14159265358979323846f / 180.f);
        nxui::Vec2 pt = {center.x + radius * std::cos(rad), center.y + radius * std::sin(rad)};
        if (i > 0)
            ren.drawLine(prev, pt, color, thickness);
        prev = pt;
    }
}

static void drawIconPlate(nxui::Renderer& ren, const nxui::Rect& r,
                          const nxui::Color& tint, float alpha) {
    ren.drawRoundedRect(r, tint.withAlpha(0.13f * alpha),
                        switchu::ui::chrome::kRadiusKeycap);
    ren.drawRoundedRectOutline(r, tint.withAlpha(0.22f * alpha),
                               switchu::ui::chrome::kRadiusKeycap, 1.f);
}

static void drawSpeakerGlyph(nxui::Renderer& ren, nxui::Vec2 center,
                             const nxui::Color& color, float scale) {
    const float s = scale;
    const float x = center.x - 8.f * s;
    ren.drawRoundedRect({x, center.y - 3.4f * s, 4.6f * s, 6.8f * s}, color, 1.2f * s);
    drawFilledTriangle(ren,
        {x + 4.2f * s, center.y - 3.4f * s},
        {x + 8.4f * s, center.y - 8.f * s},
        {x + 8.4f * s, center.y + 8.f * s}, color);
    drawArcStroke(ren, {x + 8.2f * s, center.y}, 3.6f * s, -52.f, 52.f,
                  color, 1.5f * s, 9);
    drawArcStroke(ren, {x + 8.2f * s, center.y}, 6.2f * s, -52.f, 52.f,
                  color, 1.5f * s, 11);
}

static void drawNoteGlyph(nxui::Renderer& ren, nxui::Vec2 center,
                          const nxui::Color& color, float scale) {
    const float s = scale;
    const nxui::Vec2 stemA = {center.x - 1.5f * s, center.y + 3.5f * s};
    const nxui::Vec2 stemB = {center.x + 5.5f * s, center.y + 2.0f * s};
    ren.drawLine({stemA.x, center.y - 7.5f * s}, stemA, color, 1.8f * s);
    ren.drawLine({stemB.x, center.y - 9.0f * s}, stemB, color, 1.8f * s);
    ren.drawLine({stemA.x, center.y - 7.5f * s},
                 {stemB.x, center.y - 9.0f * s}, color, 2.2f * s);
    ren.drawCircle({stemA.x - 2.6f * s, stemA.y + 1.2f * s}, 3.1f * s, color);
    ren.drawCircle({stemB.x - 2.6f * s, stemB.y + 1.2f * s}, 3.1f * s, color);
}

static void drawSunGlyph(nxui::Renderer& ren, nxui::Vec2 center,
                         const nxui::Color& color, float scale) {
    const float s = scale;
    ren.drawCircle(center, 3.4f * s, color);
    for (int i = 0; i < 8; ++i) {
        const float a = static_cast<float>(i) * 0.78539816339f;
        const nxui::Vec2 inner = {center.x + std::cos(a) * 6.2f * s,
                                  center.y + std::sin(a) * 6.2f * s};
        const nxui::Vec2 outer = {center.x + std::cos(a) * 9.2f * s,
                                  center.y + std::sin(a) * 9.2f * s};
        ren.drawLine(inner, outer, color, 1.6f * s);
    }
}

static void drawBatteryGlyph(nxui::Renderer& ren, nxui::Vec2 center,
                             const nxui::Color& color, float percent, float scale) {
    const float s = scale;
    const nxui::Rect body = {center.x - 9.f * s, center.y - 5.f * s, 17.f * s, 10.f * s};
    ren.drawRoundedRectOutline(body, color, 2.5f * s, 1.4f * s);
    ren.drawRoundedRect({body.right() + 0.8f * s, center.y - 2.4f * s,
                         2.2f * s, 4.8f * s}, color, 1.1f * s);
    const float fillW = std::max(0.f, (body.width - 4.f * s) *
        std::clamp(percent, 0.f, 1.f));
    if (fillW > 0.5f)
        ren.drawRoundedRect({body.x + 2.f * s, body.y + 2.f * s,
                             fillW, body.height - 4.f * s}, color, 1.2f * s);
}

static void drawThermoGlyph(nxui::Renderer& ren, nxui::Vec2 center,
                            const nxui::Color& color, float scale) {
    const float s = scale;
    ren.drawRoundedRect({center.x - 1.6f * s, center.y - 8.f * s,
                         3.2f * s, 11.f * s}, color.withAlpha(0.45f * color.a), 1.6f * s);
    ren.drawCircle({center.x, center.y + 4.3f * s}, 3.2f * s, color);
    ren.drawRoundedRect({center.x - 1.1f * s, center.y - 1.5f * s,
                         2.2f * s, 6.2f * s}, color, 1.1f * s);
}

static void drawEqualizer(nxui::Renderer& ren, nxui::Vec2 anchor,
                          const nxui::Color& color, float time) {
    for (int i = 0; i < 3; ++i) {
        const float h = 4.f + 5.f * (0.5f + 0.5f *
            std::sin(time * 5.5f + static_cast<float>(i) * 1.4f));
        ren.drawRoundedRect({anchor.x + static_cast<float>(i) * 4.f,
                             anchor.y - h * 0.5f, 2.4f, h}, color, 1.2f);
    }
}

static void drawChevronHead(nxui::Renderer& ren, nxui::Vec2 tip, float dirX, float size,
                            const nxui::Color& color) {
    // Filled arrowhead pointing along +dirX (1 = right, -1 = left).
    const float dx = dirX;
    drawFilledTriangle(ren,
        tip,
        {tip.x - dx * size, tip.y - size * 0.72f},
        {tip.x - dx * size, tip.y + size * 0.72f},
        color);
}

static void drawMusicControlIconFallback(nxui::Renderer& ren,
                                         QuickSettingsOverlay::MusicControl control,
                                         const QuickSettingsOverlay::MusicUiState& music,
                                         const nxui::Rect& btn,
                                         const nxui::Color& color) {
    // Vector fallback if PNG assets are missing.
    const float cx = btn.x + btn.width * 0.5f;
    const float cy = btn.y + btn.height * 0.5f;
    const float s = std::min(btn.width, btn.height) * 0.24f;

    switch (control) {
        case QuickSettingsOverlay::MusicControl::Prev: {
            drawRoundedBar(ren, cx - s * 1.45f, cy - s * 1.15f, s * 0.42f, s * 2.3f, color);
            drawFilledTriangle(ren,
                {cx - s * 0.85f, cy},
                {cx + s * 1.25f, cy - s * 1.2f},
                {cx + s * 1.25f, cy + s * 1.2f},
                color);
            break;
        }
        case QuickSettingsOverlay::MusicControl::PlayPause: {
            if (music.playing) {
                const float barW = s * 0.58f;
                const float gap = s * 0.42f;
                drawRoundedBar(ren, cx - gap - barW, cy - s * 1.25f, barW, s * 2.5f, color);
                drawRoundedBar(ren, cx + gap, cy - s * 1.25f, barW, s * 2.5f, color);
            } else {
                drawFilledTriangle(ren,
                    {cx - s * 0.85f, cy - s * 1.3f},
                    {cx - s * 0.85f, cy + s * 1.3f},
                    {cx + s * 1.4f, cy},
                    color);
            }
            break;
        }
        case QuickSettingsOverlay::MusicControl::Next: {
            drawFilledTriangle(ren,
                {cx - s * 1.25f, cy - s * 1.2f},
                {cx - s * 1.25f, cy + s * 1.2f},
                {cx + s * 0.85f, cy},
                color);
            drawRoundedBar(ren, cx + s * 1.0f, cy - s * 1.15f, s * 0.42f, s * 2.3f, color);
            break;
        }
        case QuickSettingsOverlay::MusicControl::Repeat: {
            const float r = s * 1.2f;
            drawArcStroke(ren, {cx, cy}, r, 205.f, 355.f, color, 2.6f, 16);
            drawArcStroke(ren, {cx, cy}, r, 25.f, 175.f, color, 2.6f, 16);
            drawChevronHead(ren, {cx + r * 0.98f, cy - r * 0.52f}, 1.f, s * 0.58f, color);
            drawChevronHead(ren, {cx - r * 0.98f, cy + r * 0.52f}, -1.f, s * 0.58f, color);
            if (music.repeat == MusicRepeatMode::One) {
                drawRoundedBar(ren, cx - s * 0.1f, cy - s * 0.55f, s * 0.3f, s * 1.15f, color);
                drawRoundedBar(ren, cx - s * 0.4f, cy - s * 0.55f, s * 0.3f, s * 0.3f, color);
            }
            break;
        }
        case QuickSettingsOverlay::MusicControl::Shuffle: {
            const float x0 = cx - s * 1.4f;
            const float x1 = cx - s * 0.1f;
            const float x2 = cx + s * 1.4f;
            const float yTop = cy - s * 0.9f;
            const float yBot = cy + s * 0.9f;
            ren.drawLine({x0, yTop}, {x1, yTop}, color, 2.5f);
            ren.drawLine({x1, yTop}, {x2 - s * 0.4f, yBot}, color, 2.5f);
            ren.drawLine({x0, yBot}, {x1, yBot}, color, 2.5f);
            ren.drawLine({x1, yBot}, {x2 - s * 0.4f, yTop}, color, 2.5f);
            drawChevronHead(ren, {x2, yBot}, 1.f, s * 0.52f, color);
            drawChevronHead(ren, {x2, yTop}, 1.f, s * 0.52f, color);
            break;
        }
        case QuickSettingsOverlay::MusicControl::Playlist: {
            const float boxW = s * 2.4f;
            const float boxH = s * 2.2f;
            const nxui::Rect box{cx - boxW * 0.5f, cy - boxH * 0.5f, boxW, boxH};
            ren.drawRoundedRectOutline(box, color, s * 0.35f, 2.0f);
            const float lineL = box.x + s * 0.45f;
            const float lineW = boxW - s * 0.9f;
            for (int i = -1; i <= 1; ++i) {
                float y = cy + static_cast<float>(i) * s * 0.55f;
                drawRoundedBar(ren, lineL, y - 1.1f, lineW, 2.2f, color);
            }
            break;
        }
        default:
            break;
    }
}

static void drawPlaylistHandle(nxui::Renderer& ren, const nxui::Rect& handle,
                               const nxui::Color& color) {
    const float cx = handle.x + handle.width * 0.5f;
    const float cy = handle.y + handle.height * 0.5f;
    const float lineW = 12.f;
    const float gap = 4.f;
    for (int i = -1; i <= 1; ++i) {
        float y = cy + static_cast<float>(i) * gap;
        ren.drawLine({cx - lineW * 0.5f, y}, {cx + lineW * 0.5f, y}, color, 2.0f);
    }
}

} // namespace

void QuickSettingsOverlay::invalidateMusicControlIcons() {
    m_musicIconsLoadAttempted = false;
    m_toggleIconsLoadAttempted = false;
    m_iconPrev = nxui::Texture();
    m_iconNext = nxui::Texture();
    m_iconPlay = nxui::Texture();
    m_iconPause = nxui::Texture();
    m_iconRepeat = nxui::Texture();
    m_iconShuffle = nxui::Texture();
    m_iconPlaylist = nxui::Texture();
    m_iconAirplane = nxui::Texture();
}

void QuickSettingsOverlay::ensureMusicControlIcons(nxui::Renderer& ren) {
    if (m_musicIconsLoadAttempted)
        return;
    m_musicIconsLoadAttempted = true;

    auto load = [&](nxui::Texture& tex, const char* file) {
        std::string path;
        if (m_iconGlyphResolve)
            path = m_iconGlyphResolve(file);
        if (!path.empty() && tex.loadFromFile(ren.gpu(), ren, path, 128))
            return;
        // Homebrew embeds icons in romfs; sysmodule serves them from SD.
        if (tex.loadFromFile(ren.gpu(), ren, std::string("romfs:/icons/default/") + file, 128))
            return;
        tex.loadFromFile(ren.gpu(), ren,
                         std::string("sdmc:/switch/SwitchU/icons/default/") + file, 128);
    };
    load(m_iconPrev, "prev.png");
    load(m_iconNext, "next.png");
    load(m_iconPlay, "play.png");
    load(m_iconPause, "pause.png");
    load(m_iconRepeat, "repeat.png");
    load(m_iconShuffle, "shuffle.png");
    load(m_iconPlaylist, "playlist.png");
}

void QuickSettingsOverlay::ensureToggleIcons(nxui::Renderer& ren) {
    if (m_toggleIconsLoadAttempted)
        return;
    m_toggleIconsLoadAttempted = true;

    auto load = [&](nxui::Texture& tex, const char* file) {
        std::string path;
        if (m_iconGlyphResolve)
            path = m_iconGlyphResolve(file);
        if (!path.empty() && tex.loadFromFile(ren.gpu(), ren, path, 128))
            return;
        if (tex.loadFromFile(ren.gpu(), ren, std::string("romfs:/icons/default/") + file, 128))
            return;
        tex.loadFromFile(ren.gpu(), ren,
                         std::string("sdmc:/switch/SwitchU/icons/default/") + file, 128);
    };
    load(m_iconAirplane, "airplane.png");
}

bool QuickSettingsOverlay::drawToggleGlyph(nxui::Renderer& ren, ItemIndex idx,
                                           nxui::Vec2 center, const nxui::Color& color,
                                           float edge) const {
    const nxui::Texture* tex = idx == ItemIndex::AirplaneMode && m_iconAirplane.valid()
        ? &m_iconAirplane : nullptr;
    if (!tex)
        return false;
    ren.drawTexture(tex,
                    {center.x - edge * 0.5f, center.y - edge * 0.5f, edge, edge},
                    color);
    return true;
}

const nxui::Texture* QuickSettingsOverlay::musicControlIcon(MusicControl control,
                                                            bool playing) const {
    switch (control) {
        case MusicControl::Prev: return m_iconPrev.valid() ? &m_iconPrev : nullptr;
        case MusicControl::Next: return m_iconNext.valid() ? &m_iconNext : nullptr;
        case MusicControl::PlayPause:
            if (playing)
                return m_iconPause.valid() ? &m_iconPause : nullptr;
            return m_iconPlay.valid() ? &m_iconPlay : nullptr;
        case MusicControl::Repeat: return m_iconRepeat.valid() ? &m_iconRepeat : nullptr;
        case MusicControl::Shuffle: return m_iconShuffle.valid() ? &m_iconShuffle : nullptr;
        case MusicControl::Playlist: return m_iconPlaylist.valid() ? &m_iconPlaylist : nullptr;
        default: return nullptr;
    }
}

void QuickSettingsOverlay::drawMusicControlIcon(nxui::Renderer& ren,
                                                MusicControl control,
                                                const MusicUiState& music,
                                                const nxui::Rect& btn,
                                                const nxui::Color& color) {
    ensureMusicControlIcons(ren);
    const nxui::Texture* tex = musicControlIcon(control, music.playing);
    if (!tex) {
        drawMusicControlIconFallback(ren, control, music, btn, color);
        return;
    }

    // White+alpha masks tint cleanly: dark themes → light icons, light → dark.
    const float edge = std::min(btn.width, btn.height) * 0.52f;
    const float cx = btn.x + btn.width * 0.5f;
    const float cy = btn.y + btn.height * 0.5f;
    // Play triangles read optically left-heavy; nudge a hair to the right.
    const float biasX = (control == MusicControl::PlayPause && !music.playing) ? edge * 0.04f : 0.f;
    ren.drawTexture(tex, {cx - edge * 0.5f + biasX, cy - edge * 0.5f, edge, edge}, color);

    // Repeat-one: clean white "1" over the glyph (no badge/shadow).
    if (control == MusicControl::Repeat && music.repeat == MusicRepeatMode::One && m_smallFont) {
        const char* one = "1";
        const float scale = 0.78f;
        nxui::Vec2 sz = cachedTextSize(m_smallFont, one);
        const float tw = sz.x * scale;
        const float th = sz.y * scale;
        ren.drawText(one,
                     {cx - tw * 0.5f, cy - th * 0.55f},
                     m_smallFont,
                     nxui::Color(1.f, 1.f, 1.f, color.a),
                     scale);
    }
}

QuickSettingsOverlay::QuickSettingsOverlay() {
    setRect({0.f, 0.f, m_canvasW, m_canvasH});
    setVisible(false);
    setFocusable(true);
    setFrameworkTouchEnabled(false);

    m_cursor.setBorderWidth(switchu::ui::chrome::kFocusRingWidth);
    m_cursor.setColor(nxui::Color(0.12f, 0.76f, 0.98f, 1.f));

    setupNavigationActions();
}

QuickSettingsOverlay::~QuickSettingsOverlay() = default;

void QuickSettingsOverlay::setCanvasSize(float width, float height) {
    m_canvasW = width > 1.f ? width : 1280.f;
    m_canvasH = height > 1.f ? height : 720.f;
    // Keep the widget's hit/clip rect covering the full logical canvas so the
    // slide-in panel and scrim stay on-screen in portrait.
    if (!m_active)
        setRect({0.f, 0.f, m_canvasW, m_canvasH});
}

void QuickSettingsOverlay::setTheme(const nxui::Theme* t) {
    m_theme = t;
    if (m_theme) {
        m_cursor.setColor(m_theme->cursorNormal);
    }
}

void QuickSettingsOverlay::syncMusicFromCallbacks() {
    if (!m_callbacks.onMusicQueryState)
        return;

    MusicUiState next = m_callbacks.onMusicQueryState();
    const bool listChanged =
        next.playlistRevision != m_music.playlistRevision;

    // Always refresh live playback fields; only swap heavy list data when needed.
    m_music.nowPlaying = std::move(next.nowPlaying);
    m_music.source = std::move(next.source);
    m_music.playing = next.playing;
    m_music.shuffle = next.shuffle;
    m_music.repeat = next.repeat;
    m_music.volume = next.volume;
    m_music.positionSeconds = next.positionSeconds;
    m_music.durationSeconds = next.durationSeconds;
    m_music.currentIndex = next.currentIndex;
    m_music.hasAlbumFolders = next.hasAlbumFolders;
    if (listChanged) {
        m_music.playlistRevision = next.playlistRevision;
        m_music.playlistTitles = std::move(next.playlistTitles);
        m_music.playlistAlbumFolders = std::move(next.playlistAlbumFolders);
        if (m_music.hasAlbumFolders && m_playlistReorderMode)
            cancelPlaylistReorder();
        rebuildPlaylistRows();
    }

    m_bgmVolume = std::clamp(m_music.volume, 0.0f, 1.0f);
    if (m_music.currentIndex != m_coverTrackIndex) {
        m_coverTrackIndex = m_music.currentIndex;
        m_coverLoadAttempted = false;
        m_coverFsBlurCached = false;
        m_coverTex = nxui::Texture{};
        m_coverBytes.clear();
        // An external source (YouTube Music) has no local art: asking for the
        // local player's cover here would show the wrong album.
        if (m_callbacks.onMusicQueryCoverArt && m_music.source.empty())
            m_coverBytes = m_callbacks.onMusicQueryCoverArt();
    }

    syncFolderExpandToPlaying();
}

bool QuickSettingsOverlay::playlistReorderAllowed() const {
    return !m_music.hasAlbumFolders;
}

int QuickSettingsOverlay::playlistVisibleCount() const {
    return static_cast<int>(m_playlistRows.size());
}

int QuickSettingsOverlay::playlistRowForTrack(int trackIndex) const {
    for (int i = 0; i < static_cast<int>(m_playlistRows.size()); ++i) {
        const auto& row = m_playlistRows[static_cast<size_t>(i)];
        if (row.kind == PlaylistRowKind::Track && row.trackIndex == trackIndex)
            return i;
    }
    return -1;
}

void QuickSettingsOverlay::rebuildPlaylistRows() {
    std::string focusFolder;
    int focusTrack = -1;
    if (m_playlistFocus >= 0 && m_playlistFocus < static_cast<int>(m_playlistRows.size())) {
        const auto& fr = m_playlistRows[static_cast<size_t>(m_playlistFocus)];
        if (fr.kind == PlaylistRowKind::Folder)
            focusFolder = fr.folder;
        else
            focusTrack = fr.trackIndex;
    }

    m_playlistRows.clear();
    const int count = static_cast<int>(m_music.playlistTitles.size());
    if (count <= 0) {
        m_playlistFocus = 0;
        return;
    }
    m_playlistRows.reserve(static_cast<size_t>(count));

    std::unordered_set<std::string> emittedFolders;
    for (int i = 0; i < count; ++i) {
        const std::string& folder =
            (i < static_cast<int>(m_music.playlistAlbumFolders.size()))
                ? m_music.playlistAlbumFolders[static_cast<size_t>(i)]
                : std::string();
        if (folder.empty()) {
            PlaylistRow row;
            row.kind = PlaylistRowKind::Track;
            row.trackIndex = i;
            row.displayLabel = m_music.playlistTitles[static_cast<size_t>(i)];
            row.artKey = "track:" + std::to_string(i);
            row.indented = false;
            m_playlistRows.push_back(std::move(row));
            continue;
        }
        if (!emittedFolders.insert(folder).second)
            continue;

        int first = i;
        int n = 0;
        for (int j = 0; j < count; ++j) {
            if (j < static_cast<int>(m_music.playlistAlbumFolders.size())
                && m_music.playlistAlbumFolders[static_cast<size_t>(j)] == folder) {
                if (n == 0) first = j;
                ++n;
            }
        }
        PlaylistRow header;
        header.kind = PlaylistRowKind::Folder;
        header.folder = folder;
        header.trackIndex = first;
        const bool open = m_playlistExpanded.count(folder) > 0;
        header.displayLabel = std::string(open ? "▼ " : "▶ ") + folder +
                              "  (" + std::to_string(n) + ")";
        header.artKey = "folder:" + folder;
        header.indented = false;
        m_playlistRows.push_back(std::move(header));

        if (m_playlistExpanded.count(folder) == 0)
            continue;
        for (int j = 0; j < count; ++j) {
            if (j >= static_cast<int>(m_music.playlistAlbumFolders.size())
                || m_music.playlistAlbumFolders[static_cast<size_t>(j)] != folder)
                continue;
            PlaylistRow row;
            row.kind = PlaylistRowKind::Track;
            row.trackIndex = j;
            row.folder = folder;
            row.displayLabel = m_music.playlistTitles[static_cast<size_t>(j)];
            row.artKey = "track:" + std::to_string(j);
            row.indented = true;
            m_playlistRows.push_back(std::move(row));
        }
    }

    // Restore focus to the same folder/track when possible.
    int restored = -1;
    if (focusTrack >= 0)
        restored = playlistRowForTrack(focusTrack);
    if (restored < 0 && !focusFolder.empty()) {
        for (int i = 0; i < static_cast<int>(m_playlistRows.size()); ++i) {
            const auto& row = m_playlistRows[static_cast<size_t>(i)];
            if (row.kind == PlaylistRowKind::Folder && row.folder == focusFolder) {
                restored = i;
                break;
            }
        }
    }
    if (restored < 0)
        restored = playlistRowForTrack(m_music.currentIndex);
    if (restored < 0)
        restored = 0;
    m_playlistFocus = std::clamp(restored, 0, std::max(0, playlistVisibleCount() - 1));
}

void QuickSettingsOverlay::syncFolderExpandToPlaying() {
    if (!m_music.hasAlbumFolders) {
        if (!m_playlistExpanded.empty() || !m_playlistUserExpanded.empty()) {
            m_playlistExpanded.clear();
            m_playlistUserExpanded.clear();
            m_playlistExpandPlayingIndex = -2;
            rebuildPlaylistRows();
        }
        return;
    }

    const int cur = m_music.currentIndex;
    if (cur == m_playlistExpandPlayingIndex)
        return;
    m_playlistExpandPlayingIndex = cur;

    std::string playingFolder;
    if (cur >= 0 && cur < static_cast<int>(m_music.playlistAlbumFolders.size()))
        playingFolder = m_music.playlistAlbumFolders[static_cast<size_t>(cur)];

    // On play change (prev/next/shuffle/select): only the playing album stays open.
    // Manually opened folders can be browsed freely until playback leaves them.
    std::unordered_set<std::string> nextExpanded;
    if (!playingFolder.empty())
        nextExpanded.insert(playingFolder);

    const bool changed = (nextExpanded != m_playlistExpanded);
    m_playlistExpanded = std::move(nextExpanded);
    // Drop pins for folders that are no longer relevant to playback.
    for (auto it = m_playlistUserExpanded.begin(); it != m_playlistUserExpanded.end(); ) {
        if (m_playlistExpanded.count(*it) == 0)
            it = m_playlistUserExpanded.erase(it);
        else
            ++it;
    }

    if (changed || m_playlistRows.empty())
        rebuildPlaylistRows();
}

void QuickSettingsOverlay::togglePlaylistFolder(const std::string& folder) {
    if (folder.empty())
        return;
    if (m_playlistExpanded.count(folder)) {
        m_playlistExpanded.erase(folder);
        m_playlistUserExpanded.erase(folder);
    } else {
        m_playlistExpanded.insert(folder);
        m_playlistUserExpanded.insert(folder);
    }
    rebuildPlaylistRows();
    ensurePlaylistFocusVisible();
    resetPlaylistMarquee();
    if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
    updateCursorTarget(true);
}

void QuickSettingsOverlay::activatePlaylistRow() {
    if (m_playlistFocus < 0 || m_playlistFocus >= playlistVisibleCount())
        return;
    const auto& row = m_playlistRows[static_cast<size_t>(m_playlistFocus)];
    if (row.kind == PlaylistRowKind::Folder) {
        togglePlaylistFolder(row.folder);
        return;
    }
    if (m_callbacks.onMusicSelectTrack)
        m_callbacks.onMusicSelectTrack(row.trackIndex);
    syncMusicFromCallbacks();
    // Prefer focusing the playing track row after expand sync.
    const int rowIdx = playlistRowForTrack(m_music.currentIndex);
    if (rowIdx >= 0)
        m_playlistFocus = rowIdx;
    centerPlaylistFocus();
    if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
    updateCursorTarget(true);
}

const nxui::Texture* QuickSettingsOverlay::playlistThumbTexture(
    nxui::Renderer& ren, const std::string& key, const std::vector<uint8_t>* bytes) {
    if (key.empty() || !bytes || bytes->empty())
        return nullptr;

    ++m_playlistThumbClock;
    for (auto& entry : m_playlistThumbs) {
        if (entry.key == key) {
            entry.lastUse = m_playlistThumbClock;
            return entry.tex.valid() ? &entry.tex : nullptr;
        }
    }

    PlaylistThumb entry;
    entry.key = key;
    entry.lastUse = m_playlistThumbClock;
    const float decodePx = (key.rfind("np", 0) == 0)
        ? kMusicNowPlayingThumbSize * 2.f
        : kPlaylistThumbSize * 2.f;
    if (!entry.tex.loadFromMemory(ren.gpu(), ren, bytes->data(), bytes->size(),
                                  static_cast<int>(decodePx)))
        return nullptr;

    if (static_cast<int>(m_playlistThumbs.size()) >= kPlaylistThumbCacheMax) {
        auto victim = std::min_element(m_playlistThumbs.begin(), m_playlistThumbs.end(),
            [](const PlaylistThumb& a, const PlaylistThumb& b) {
                return a.lastUse < b.lastUse;
            });
        if (victim != m_playlistThumbs.end()) {
            *victim = std::move(entry);
            return victim->tex.valid() ? &victim->tex : nullptr;
        }
    }
    m_playlistThumbs.push_back(std::move(entry));
    return m_playlistThumbs.back().tex.valid() ? &m_playlistThumbs.back().tex : nullptr;
}

void QuickSettingsOverlay::refreshCoverTexture(nxui::Renderer& ren) {
    if (m_coverLoadAttempted)
        return;
    m_coverLoadAttempted = true;
    if (m_music.source.empty() && m_music.currentIndex < 0) {
        m_coverTex = nxui::Texture{};
        m_coverBytes.clear();
        return;
    }
    m_coverTex = nxui::Texture{};
    m_coverFsBlurCached = false;
    if (m_coverBytes.empty()) {
        // Track has no art — drop fullscreen rather than leaving a black void.
        if (m_coverFullscreen) {
            m_coverFullscreen = false;
            m_draggingProgress = false;
            m_playlistArtFocused = false;
        }
        return;
    }
    // Decode at roughly 2x panel art width so full-bleed covers stay sharp.
    const int decodeEdge = static_cast<int>((kPlaylistWidth - kPlaylistArtSidePad * 2.f) * 2.f);
    m_coverTex.loadFromMemory(ren.gpu(), ren,
                              m_coverBytes.data(),
                              m_coverBytes.size(),
                              std::max(192, decodeEdge));
    // Cover changes header height — keep the current track centered and
    // re-snap the cursor (scroll Y shifted when art appears/disappears).
    if (m_playlistOpen && m_coverTex.valid()) {
        centerPlaylistFocus();
        if (!m_coverFullscreen)
            updateCursorTarget(true);
    }
}

void QuickSettingsOverlay::seekFromProgressX(float x) {
    seekFromProgressX(x, computeProgressTrackRect());
}

void QuickSettingsOverlay::seekFromProgressX(float x, const nxui::Rect& track) {
    if (track.width <= 1.f || m_music.durationSeconds <= 0.05f)
        return;
    float t = std::clamp((x - track.x) / track.width, 0.f, 1.f);
    float seconds = t * m_music.durationSeconds;
    m_music.positionSeconds = seconds;
    if (m_callbacks.onMusicSeek)
        m_callbacks.onMusicSeek(seconds);
}

void QuickSettingsOverlay::togglePlaylistArtVisible() {
    m_playlistArtVisible = !m_playlistArtVisible;
    if (!m_playlistArtVisible)
        m_playlistArtFocused = false;
    if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
    if (!m_playlistOpen)
        return;
    // Header height changed — keep the list sensible and snap the cursor so it
    // doesn't linger at the old row Y (especially after touch-toggling the eye).
    m_playlistScrollY = std::clamp(m_playlistScrollY, 0.f, playlistMaxScroll());
    if (!m_playlistEyeFocused && !m_playlistArtFocused)
        centerPlaylistFocus();
    updateCursorTarget(true);
}

bool QuickSettingsOverlay::hasPlaylistCover() const {
    return m_coverTex.valid() || !m_coverBytes.empty();
}

bool QuickSettingsOverlay::playlistArtFocusable() const {
    return m_playlistArtVisible && m_coverTex.valid();
}

void QuickSettingsOverlay::openCoverFullscreen() {
    if (!m_coverTex.valid())
        return;
    m_coverFullscreen = true;
    m_coverFsPlaylistOpen = false;
    m_coverFsPlaylistFocused = false;
    m_coverFsPlaylistAnim = 0.f;
    m_draggingProgress = false;
    m_selectedItem = ItemIndex::MusicTransport;
    m_selectedMusicControl = MusicControl::PlayPause;
    m_cursor.setVisible(false);
    if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
}

void QuickSettingsOverlay::closeCoverFullscreen() {
    if (!m_coverFullscreen)
        return;
    m_coverFullscreen = false;
    m_coverFullscreenPending = false;
    m_coverFsPlaylistOpen = false;
    m_coverFsPlaylistFocused = false;
    m_coverFsPlaylistAnim = 0.f;
    m_draggingProgress = false;
    updateCursorTarget(true);
    if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
}

void QuickSettingsOverlay::cycleCoverFsControl(int delta) {
    int c = static_cast<int>(m_selectedMusicControl) + delta;
    // Fullscreen transport omits Playlist — wrap within Prev..Shuffle.
    if (c < 0)
        c = kCoverFsControlCount - 1;
    else if (c >= kCoverFsControlCount)
        c = 0;
    m_selectedMusicControl = static_cast<MusicControl>(c);
}

void QuickSettingsOverlay::activateCoverFsControl() {
    if (m_selectedMusicControl == MusicControl::Playlist) {
        toggleCoverFsPlaylist();
        return;
    }
    activateMusicControl();
}

void QuickSettingsOverlay::toggleCoverFsPlaylist() {
    if (!m_coverFullscreen)
        return;
    m_coverFsPlaylistOpen = !m_coverFsPlaylistOpen;
    if (m_coverFsPlaylistOpen) {
        m_coverFsPlaylistFocused = true;
        syncFolderExpandToPlaying();
        if (m_playlistRows.empty())
            rebuildPlaylistRows();
        const int row = playlistRowForTrack(m_music.currentIndex);
        m_playlistFocus = row >= 0 ? row : 0;
        centerPlaylistFocus();
        resetPlaylistMarquee();
    } else {
        m_coverFsPlaylistFocused = false;
        m_selectedItem = ItemIndex::MusicTransport;
        m_selectedMusicControl = MusicControl::Playlist;
    }
    if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
}

void QuickSettingsOverlay::syncPlaylistToPlayingTrack(bool center) {
    if ((!m_playlistOpen && m_coverFsPlaylistAnim <= 0.001f) || m_music.playlistTitles.empty())
        return;
    syncFolderExpandToPlaying();
    const int row = playlistRowForTrack(m_music.currentIndex);
    if (row >= 0)
        m_playlistFocus = row;
    else
        m_playlistFocus = std::clamp(m_playlistFocus, 0, std::max(0, playlistVisibleCount() - 1));
    // Keep art focus while fullscreen so B returns to the cover selection.
    if (!m_coverFullscreen) {
        m_playlistEyeFocused = false;
        m_playlistArtFocused = false;
        m_playlistFocusParked = false;
    }
    if (center)
        centerPlaylistFocus();
    else
        ensurePlaylistFocusVisible();
    resetPlaylistMarquee();
    if (!m_coverFullscreen)
        updateCursorTarget(true);
}

static std::string formatTrackTime(float seconds) {
    if (seconds < 0.f) seconds = 0.f;
    int total = static_cast<int>(seconds + 0.5f);
    int m = total / 60;
    int s = total % 60;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d:%02d", m, s);
    return buf;
}

void QuickSettingsOverlay::refreshMusicState() {
    syncMusicFromCallbacks();
}

void QuickSettingsOverlay::openPlaylist() {
    // YouTube Music shows one song only. The local playlist would list
    // unrelated tracks under it, so the card never opens it from there.
    if (!m_music.source.empty()) return;
    syncMusicFromCallbacks();
    m_playlistOpen = true;
    m_playlistFocusParked = false;
    m_playlistEyeFocused = false;
    m_playlistArtFocused = false;
    m_nowPlayingFocused = false;
    m_coverFullscreen = false;
    if (m_playlistRows.empty())
        rebuildPlaylistRows();
    syncFolderExpandToPlaying();
    const int row = playlistRowForTrack(m_music.currentIndex);
    m_playlistFocus = row >= 0 ? row : 0;
    m_playlistScrollY = 0.f;
    m_playlistDragging = false;
    m_playlistScrolling = false;
    m_playlistDragIndex = -1;
    m_playlistTouchIndex = -1;
    m_playlistDragOffsetY = 0.f;
    m_playlistTouchOnHandle = false;
    m_playlistReorderMode = false;
    m_playlistReorderOrigin = -1;
    m_playlistReorderCurrent = -1;
    m_playlistCenterPending = true;
    centerPlaylistFocus();
    resetPlaylistMarquee();
}

void QuickSettingsOverlay::closePlaylist() {
    if (m_playlistReorderMode)
        cancelPlaylistReorder();
    closeCoverFullscreen();
    m_playlistOpen = false;
    m_playlistFocusParked = false;
    m_playlistEyeFocused = false;
    m_playlistArtFocused = false;
    m_playlistDragging = false;
    m_playlistScrolling = false;
    m_playlistDragIndex = -1;
    m_playlistTouchIndex = -1;
    m_playlistDragOffsetY = 0.f;
    m_playlistTouchOnHandle = false;
    updateCursorTarget();
}

void QuickSettingsOverlay::ensurePlaylistFocusVisible() {
    const int count = playlistVisibleCount();
    if (count <= 0) {
        m_playlistScrollY = 0.f;
        return;
    }
    m_playlistFocus = std::clamp(m_playlistFocus, 0, count - 1);
    const float listH = activePlaylistListRect().height;
    const float focusTop = static_cast<float>(m_playlistFocus) * kPlaylistRowH;
    const float focusBottom = focusTop + kPlaylistRowH;
    if (focusTop < m_playlistScrollY)
        m_playlistScrollY = focusTop;
    else if (focusBottom - m_playlistScrollY > listH)
        m_playlistScrollY = std::min(playlistMaxScroll(), focusBottom - listH);
    m_playlistScrollY = std::clamp(m_playlistScrollY, 0.f, playlistMaxScroll());
}

void QuickSettingsOverlay::centerPlaylistFocus() {
    const int count = playlistVisibleCount();
    if (count <= 0) {
        m_playlistScrollY = 0.f;
        return;
    }
    m_playlistFocus = std::clamp(m_playlistFocus, 0, count - 1);
    const float listH = activePlaylistListRect().height;
    if (listH <= 1.f) {
        m_playlistScrollY = 0.f;
        return;
    }
    // Vertically center the focused row in the visible list viewport.
    const float focusMid = (static_cast<float>(m_playlistFocus) + 0.5f) * kPlaylistRowH;
    m_playlistScrollY = std::clamp(focusMid - listH * 0.5f, 0.f, playlistMaxScroll());
}

void QuickSettingsOverlay::beginPlaylistReorder() {
    if (!m_playlistOpen || m_playlistReorderMode)
        return;
    if (!playlistReorderAllowed())
        return;
    if (m_music.playlistTitles.size() < 2)
        return;
    // Reorder still uses flat track indices — only when no album folders.
    if (m_playlistFocus < 0 || m_playlistFocus >= playlistVisibleCount())
        return;
    const auto& row = m_playlistRows[static_cast<size_t>(m_playlistFocus)];
    if (row.kind != PlaylistRowKind::Track)
        return;
    m_playlistReorderMode = true;
    m_playlistReorderOrigin = row.trackIndex;
    m_playlistReorderCurrent = row.trackIndex;
    if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
    updateCursorTarget();
}

void QuickSettingsOverlay::confirmPlaylistReorder() {
    if (!m_playlistReorderMode)
        return;
    m_playlistReorderMode = false;
    m_playlistReorderOrigin = -1;
    m_playlistReorderCurrent = -1;
    if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
    updateCursorTarget();
}

void QuickSettingsOverlay::cancelPlaylistReorder() {
    if (!m_playlistReorderMode)
        return;
    if (m_playlistReorderCurrent != m_playlistReorderOrigin
        && m_playlistReorderCurrent >= 0 && m_playlistReorderOrigin >= 0
        && m_callbacks.onMusicMoveTrack) {
        m_callbacks.onMusicMoveTrack(m_playlistReorderCurrent, m_playlistReorderOrigin);
        syncMusicFromCallbacks();
    }
    m_playlistFocus = m_playlistReorderOrigin;
    m_playlistReorderMode = false;
    m_playlistReorderOrigin = -1;
    m_playlistReorderCurrent = -1;
    ensurePlaylistFocusVisible();
    if (m_callbacks.onToggleOffSfx) m_callbacks.onToggleOffSfx();
    updateCursorTarget();
}

void QuickSettingsOverlay::movePlaylistReorder(int delta) {
    if (!m_playlistReorderMode || delta == 0)
        return;
    const int count = static_cast<int>(m_music.playlistTitles.size());
    if (count < 2) return;
    const int from = m_playlistReorderCurrent;
    const int to = std::clamp(from + delta, 0, count - 1);
    if (to == from) return;
    if (m_callbacks.onMusicMoveTrack)
        m_callbacks.onMusicMoveTrack(from, to);
    syncMusicFromCallbacks();
    m_playlistReorderCurrent = to;
    const int row = playlistRowForTrack(to);
    m_playlistFocus = row >= 0 ? row : to;
    ensurePlaylistFocusVisible();
    resetPlaylistMarquee();
    if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
    updateCursorTarget();
}

void QuickSettingsOverlay::resetPlaylistMarquee() {
    m_playlistMarqueeIndex = m_playlistFocus;
    m_playlistMarqueeOffset = 0.f;
    m_playlistMarqueeHold = kMarqueeStartDelay;
}

void QuickSettingsOverlay::updatePlaylistMarquee(float dt) {
    if ((!m_playlistOpen && m_coverFsPlaylistAnim <= 0.001f)
        || playlistVisibleCount() <= 0 || !m_smallFont) {
        m_playlistMarqueeOffset = 0.f;
        return;
    }

    if (m_playlistMarqueeIndex != m_playlistFocus)
        resetPlaylistMarquee();

    if (m_playlistFocus < 0 || m_playlistFocus >= playlistVisibleCount())
        return;

    const auto& row = m_playlistRows[static_cast<size_t>(m_playlistFocus)];
    const float textScale = 0.78f;
    const bool showHandle = playlistReorderAllowed();
    const float gutter = (showHandle ? kPlaylistHandleW : 0.f)
        + kPlaylistThumbSize + kPlaylistThumbGap
        + (row.indented ? kPlaylistTreeIndent : 0.f) + 10.f;
    const float maxW = activePlaylistListRect().width - gutter;
    const float textW = cachedTextSize(m_smallFont, row.displayLabel).x * textScale;
    if (textW <= maxW + 1.f) {
        m_playlistMarqueeOffset = 0.f;
        m_playlistMarqueeHold = kMarqueeStartDelay;
        return;
    }

    if (m_playlistMarqueeHold > 0.f) {
        m_playlistMarqueeHold -= dt;
        return;
    }

    m_playlistMarqueeOffset += kMarqueeSpeedPx * dt;
    const float cycle = textW + kMarqueeGapPx;
    if (cycle > 1.f && m_playlistMarqueeOffset >= cycle)
        m_playlistMarqueeOffset = std::fmod(m_playlistMarqueeOffset, cycle);
}

void QuickSettingsOverlay::cycleMusicControl(int delta) {
    if (m_nowPlayingFocused) {
        m_nowPlayingFocused = false;
        m_selectedMusicControl = (delta < 0) ? MusicControl::Prev : MusicControl::Playlist;
        updateCursorTarget();
        if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
        return;
    }
    int c = static_cast<int>(m_selectedMusicControl) + delta;
    const int count = static_cast<int>(MusicControl::Count);
    while (c < 0) c += count;
    while (c >= count) c -= count;
    m_selectedMusicControl = static_cast<MusicControl>(c);
    if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
}

void QuickSettingsOverlay::resetNowPlayingMarquee() {
    m_nowPlayingMarqueeOffset = 0.f;
    m_nowPlayingMarqueeHold = kMarqueeStartDelay;
}

void QuickSettingsOverlay::updateNowPlayingMarquee(float dt) {
    if (!m_nowPlayingFocused || !m_smallFont
        || m_selectedItem != ItemIndex::MusicTransport
        || (m_playlistOpen && !m_playlistFocusParked)) {
        m_nowPlayingMarqueeOffset = 0.f;
        return;
    }

    const std::string& np = m_music.nowPlaying.empty()
        ? std::string()
        : m_music.nowPlaying;
    if (np.empty()) {
        m_nowPlayingMarqueeOffset = 0.f;
        return;
    }

    const float textScale = 0.78f;
    nxui::Rect npRow = computeNowPlayingRect();
    const float textX = npRow.x + 2.f + kMusicNowPlayingThumbSize + kMusicNowPlayingThumbGap;
    float reserve = 6.f;
    if (!m_music.source.empty() && m_smallFont)
        reserve += cachedTextSize(m_smallFont, m_music.source).x * 0.62f + 16.f;
    const float textMaxW = npRow.x + npRow.width - textX - reserve;
    const float textW = cachedTextSize(m_smallFont, np).x * textScale;
    if (textW <= textMaxW + 1.f) {
        m_nowPlayingMarqueeOffset = 0.f;
        m_nowPlayingMarqueeHold = kMarqueeStartDelay;
        return;
    }

    if (m_nowPlayingMarqueeHold > 0.f) {
        m_nowPlayingMarqueeHold -= dt;
        return;
    }

    m_nowPlayingMarqueeOffset += kMarqueeSpeedPx * dt;
    const float cycle = textW + kMarqueeGapPx;
    if (cycle > 1.f && m_nowPlayingMarqueeOffset >= cycle)
        m_nowPlayingMarqueeOffset = std::fmod(m_nowPlayingMarqueeOffset, cycle);
}

void QuickSettingsOverlay::activateNowPlaying() {
    if (m_coverFullscreen) {
        toggleCoverFsPlaylist();
    } else if (m_playlistOpen) {
        closePlaylist();
    } else {
        openPlaylist();
    }
    if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
    updateCursorTarget();
}

void QuickSettingsOverlay::activateMusicControl() {
    if (m_nowPlayingFocused) {
        activateNowPlaying();
        return;
    }
    const bool trackStep = m_selectedMusicControl == MusicControl::Prev
        || m_selectedMusicControl == MusicControl::Next;
    switch (m_selectedMusicControl) {
        case MusicControl::Prev:
            if (m_callbacks.onMusicPrev) m_callbacks.onMusicPrev();
            break;
        case MusicControl::PlayPause:
            if (m_callbacks.onMusicPlayPause) m_callbacks.onMusicPlayPause();
            break;
        case MusicControl::Next:
            if (m_callbacks.onMusicNext) m_callbacks.onMusicNext();
            break;
        case MusicControl::Repeat:
            if (m_callbacks.onMusicCycleRepeat) m_callbacks.onMusicCycleRepeat();
            break;
        case MusicControl::Shuffle:
            if (m_callbacks.onMusicToggleShuffle) m_callbacks.onMusicToggleShuffle();
            break;
        case MusicControl::Playlist:
            if (!m_music.source.empty()) {
                // YouTube Music has no local playlist to show, but an open one
                // must still close.
                if (m_playlistOpen) closePlaylist();
                break;
            }
            if (m_coverFullscreen) {
                toggleCoverFsPlaylist();
            } else if (m_playlistOpen) {
                closePlaylist();
            } else {
                openPlaylist();
            }
            break;
        default:
            break;
    }
    syncMusicFromCallbacks();
    if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
    if (trackStep && m_playlistOpen)
        syncPlaylistToPlayingTrack(true);
    else
        updateCursorTarget();
}

void QuickSettingsOverlay::setupNavigationActions() {
    addDirectionAction(nxui::FocusDirection::UP, [this]() {
        if (!m_active) return;
        if (m_coverFullscreen) {
            if (m_coverFsPlaylistOpen && m_coverFsPlaylistFocused) {
                if (playlistVisibleCount() <= 0) return;
                if (m_playlistFocus > 0) {
                    m_playlistFocus -= 1;
                    ensurePlaylistFocusVisible();
                    resetPlaylistMarquee();
                    if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                } else {
                    // Top of list → back to player controls.
                    m_coverFsPlaylistFocused = false;
                    m_selectedItem = ItemIndex::MusicTransport;
                    m_selectedMusicControl = MusicControl::Playlist;
                    if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                }
                return;
            }
            if (m_selectedItem == ItemIndex::MusicProgress) {
                m_selectedItem = ItemIndex::MusicTransport;
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
            } else if (m_coverFsPlaylistOpen) {
                m_coverFsPlaylistFocused = true;
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
            }
            return;
        }
        if (m_playlistOpen && !m_playlistFocusParked) {
            if (m_playlistReorderMode) {
                movePlaylistReorder(-1);
                return;
            }
            if (m_playlistEyeFocused)
                return; // already on the eye
            if (m_playlistArtFocused) {
                m_playlistArtFocused = false;
                m_playlistEyeFocused = true;
                updateCursorTarget();
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                return;
            }
            if (m_music.playlistTitles.empty()) {
                if (playlistArtFocusable())
                    m_playlistArtFocused = true;
                else
                    m_playlistEyeFocused = true;
                updateCursorTarget();
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                return;
            }
            if (m_playlistFocus <= 0) {
                // Top of list → art (if shown) else eye.
                if (playlistArtFocusable())
                    m_playlistArtFocused = true;
                else
                    m_playlistEyeFocused = true;
                updateCursorTarget();
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                return;
            }
            m_playlistFocus -= 1;
            ensurePlaylistFocusVisible();
            resetPlaylistMarquee();
            updateCursorTarget();
            if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
            return;
        }
        // Music card: transport buttons → now-playing strip → previous QS item.
        if (m_selectedItem == ItemIndex::MusicTransport
            && (!m_playlistOpen || m_playlistFocusParked)) {
            if (!m_nowPlayingFocused) {
                m_nowPlayingFocused = true;
                resetNowPlayingMarquee();
                updateCursorTarget();
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                return;
            }
            m_nowPlayingFocused = false;
        } else {
            m_nowPlayingFocused = false;
        }
        int next = static_cast<int>(m_selectedItem) - 1;
        if (next < 0)
            next = static_cast<int>(ItemIndex::Count) - 1;
        // Airplane + Wi-Fi share a row — skip Wi-Fi on vertical nav.
        if (static_cast<ItemIndex>(next) == ItemIndex::Wifi)
            next = static_cast<int>(ItemIndex::AirplaneMode);
        m_selectedItem = static_cast<ItemIndex>(next);
        updateCursorTarget();
        if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
    });

    addDirectionAction(nxui::FocusDirection::DOWN, [this]() {
        if (!m_active) return;
        if (m_coverFullscreen) {
            if (m_coverFsPlaylistOpen && m_coverFsPlaylistFocused) {
                if (playlistVisibleCount() <= 0) return;
                const int last = playlistVisibleCount() - 1;
                if (m_playlistFocus < last) {
                    m_playlistFocus += 1;
                    ensurePlaylistFocusVisible();
                    resetPlaylistMarquee();
                    if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                }
                return;
            }
            if (m_selectedItem == ItemIndex::MusicTransport) {
                m_selectedItem = ItemIndex::MusicProgress;
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
            }
            return;
        }
        if (m_playlistOpen && !m_playlistFocusParked) {
            if (m_playlistReorderMode) {
                movePlaylistReorder(1);
                return;
            }
            if (m_playlistEyeFocused) {
                m_playlistEyeFocused = false;
                if (playlistArtFocusable()) {
                    m_playlistArtFocused = true;
                } else {
                    m_playlistFocus = 0;
                    ensurePlaylistFocusVisible();
                    resetPlaylistMarquee();
                }
                updateCursorTarget();
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                return;
            }
            if (m_playlistArtFocused) {
                m_playlistArtFocused = false;
                m_playlistFocus = 0;
                ensurePlaylistFocusVisible();
                resetPlaylistMarquee();
                updateCursorTarget();
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                return;
            }
            if (playlistVisibleCount() <= 0) return;
            m_playlistFocus += 1;
            if (m_playlistFocus >= playlistVisibleCount())
                m_playlistFocus = playlistVisibleCount() - 1;
            ensurePlaylistFocusVisible();
            resetPlaylistMarquee();
            updateCursorTarget();
            if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
            return;
        }
        // Music card: now-playing strip → transport buttons → progress.
        if (m_selectedItem == ItemIndex::MusicTransport
            && m_nowPlayingFocused
            && (!m_playlistOpen || m_playlistFocusParked)) {
            m_nowPlayingFocused = false;
            updateCursorTarget();
            if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
            return;
        }
        m_nowPlayingFocused = false;
        int next = static_cast<int>(m_selectedItem) + 1;
        if (next >= static_cast<int>(ItemIndex::Count))
            next = 0;
        // Airplane + Wi-Fi share a row — skip Wi-Fi on vertical nav.
        if (static_cast<ItemIndex>(next) == ItemIndex::Wifi)
            next = static_cast<int>(ItemIndex::PowerActions);
        m_selectedItem = static_cast<ItemIndex>(next);
        updateCursorTarget();
        if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
    });

    addDirectionAction(nxui::FocusDirection::LEFT, [this]() {
        if (!m_active) return;
        if (m_coverFullscreen) {
            if (m_coverFsPlaylistFocused) {
                m_coverFsPlaylistFocused = false;
                m_selectedItem = ItemIndex::MusicTransport;
                m_selectedMusicControl = MusicControl::Playlist;
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                return;
            }
            if (m_selectedItem == ItemIndex::MusicProgress) {
                if (m_music.durationSeconds > 0.f) {
                    float next = std::max(0.f, m_music.positionSeconds - 5.f);
                    m_music.positionSeconds = next;
                    if (m_callbacks.onMusicSeek) m_callbacks.onMusicSeek(next);
                    if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                }
            } else {
                cycleCoverFsControl(-1);
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
            }
            return;
        }
        // Playlist open + focus in QS: hop back from left-edge controls.
        if (m_playlistOpen && m_playlistFocusParked) {
            if (m_playlistReorderMode) return;
            const bool hopFromPrev = m_selectedItem == ItemIndex::MusicTransport
                && (m_nowPlayingFocused || m_selectedMusicControl == MusicControl::Prev);
            const bool hopFromToggle = m_selectedItem == ItemIndex::AirplaneMode
                || m_selectedItem == ItemIndex::Wifi;
            const bool hopFromSleep = m_selectedItem == ItemIndex::PowerActions
                && powerButtonSlotIndex(m_selectedPower) == 0;
            if (hopFromPrev || hopFromToggle || hopFromSleep) {
                m_playlistFocusParked = false;
                m_playlistEyeFocused = false;
                updateCursorTarget();
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                return;
            }
            // Fall through to normal QS Left handling below.
        } else if (m_playlistOpen && !m_playlistFocusParked) {
            return;
        }
        switch (m_selectedItem) {
            case ItemIndex::Brightness:
                adjustSlider(ItemIndex::Brightness, -0.05f);
                break;
            case ItemIndex::MusicTransport:
                cycleMusicControl(-1);
                break;
            case ItemIndex::MusicProgress: {
                if (m_music.durationSeconds <= 0.f) break;
                float next = std::max(0.f, m_music.positionSeconds - 5.f);
                m_music.positionSeconds = next;
                if (m_callbacks.onMusicSeek) m_callbacks.onMusicSeek(next);
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                break;
            }
            case ItemIndex::BgmVolume:
                adjustSlider(ItemIndex::BgmVolume, -0.05f);
                break;
            case ItemIndex::SfxVolume:
                adjustSlider(ItemIndex::SfxVolume, -0.05f);
                break;
            case ItemIndex::Wifi:
                m_selectedItem = ItemIndex::AirplaneMode;
                updateCursorTarget();
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                break;
            case ItemIndex::AirplaneMode:
                // A / tap toggles; Left stays (or hops to playlist above).
                break;
            case ItemIndex::PowerActions: {
                int slot = powerButtonSlotIndex(m_selectedPower);
                const int count = powerButtonSlotCount();
                if (slot < 0) slot = 0;
                slot = (slot - 1 + count) % count;
                m_selectedPower = powerButtonAtSlot(slot);
                updateCursorTarget();
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                break;
            }
            default:
                break;
        }
    });

    addDirectionAction(nxui::FocusDirection::RIGHT, [this]() {
        if (!m_active) return;
        if (m_coverFullscreen) {
            if (m_coverFsPlaylistFocused) {
                m_coverFsPlaylistFocused = false;
                m_selectedItem = ItemIndex::MusicTransport;
                m_selectedMusicControl = MusicControl::Playlist;
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                return;
            }
            if (m_selectedItem == ItemIndex::MusicProgress) {
                if (m_music.durationSeconds > 0.f) {
                    float next = m_music.positionSeconds + 5.f;
                    next = std::min(next, m_music.durationSeconds);
                    m_music.positionSeconds = next;
                    if (m_callbacks.onMusicSeek) m_callbacks.onMusicSeek(next);
                    if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                }
            } else {
                cycleCoverFsControl(1);
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
            }
            return;
        }
        // Playlist open: RIGHT hops focus into Quick Settings without closing.
        if (m_playlistOpen && !m_playlistFocusParked) {
            if (m_playlistReorderMode) return;
            m_playlistFocusParked = true;
            m_playlistEyeFocused = false;
            updateCursorTarget();
            if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
            return;
        }
        switch (m_selectedItem) {
            case ItemIndex::Brightness:
                adjustSlider(ItemIndex::Brightness, 0.05f);
                break;
            case ItemIndex::MusicTransport:
                cycleMusicControl(1);
                break;
            case ItemIndex::MusicProgress: {
                if (m_music.durationSeconds <= 0.f) break;
                float next = m_music.positionSeconds + 5.f;
                if (m_music.durationSeconds > 0.f)
                    next = std::min(next, m_music.durationSeconds);
                m_music.positionSeconds = next;
                if (m_callbacks.onMusicSeek) m_callbacks.onMusicSeek(next);
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                break;
            }
            case ItemIndex::BgmVolume:
                adjustSlider(ItemIndex::BgmVolume, 0.05f);
                break;
            case ItemIndex::SfxVolume:
                adjustSlider(ItemIndex::SfxVolume, 0.05f);
                break;
            case ItemIndex::AirplaneMode:
                m_selectedItem = ItemIndex::Wifi;
                updateCursorTarget();
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                break;
            case ItemIndex::Wifi:
                // A / tap toggles; Right stays on Wi-Fi.
                break;
            case ItemIndex::PowerActions: {
                int slot = powerButtonSlotIndex(m_selectedPower);
                const int count = powerButtonSlotCount();
                if (slot < 0) slot = 0;
                slot = (slot + 1) % count;
                m_selectedPower = powerButtonAtSlot(slot);
                updateCursorTarget();
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                break;
            }
            default:
                break;
        }
    });

    addAction(static_cast<uint64_t>(nxui::Button::A), [this]() {
        if (!m_active) return;
        if (m_coverFullscreen) {
            if (m_coverFsPlaylistOpen && m_coverFsPlaylistFocused) {
                activatePlaylistRow();
                return;
            }
            if (m_selectedItem == ItemIndex::MusicProgress)
                return;
            activateCoverFsControl();
            return;
        }
        if (m_playlistOpen && !m_playlistFocusParked) {
            if (m_playlistEyeFocused) {
                if (!hasPlaylistCover()) return;
                togglePlaylistArtVisible();
                return;
            }
            if (m_playlistArtFocused) {
                openCoverFullscreen();
                return;
            }
            if (m_playlistReorderMode) {
                confirmPlaylistReorder();
                return;
            }
            activatePlaylistRow();
            return;
        }
        switch (m_selectedItem) {
            case ItemIndex::MusicTransport:
                activateMusicControl();
                break;
            case ItemIndex::AirplaneMode:
                toggleItem(ItemIndex::AirplaneMode);
                break;
            case ItemIndex::Wifi:
                toggleItem(ItemIndex::Wifi);
                break;
            case ItemIndex::PowerActions:
                triggerPowerAction(m_selectedPower);
                break;
            default:
                break;
        }
    });

    addAction(static_cast<uint64_t>(nxui::Button::B), [this]() {
        if (!m_active) return;
        if (m_coverFullscreen) {
            if (m_coverFsPlaylistOpen) {
                toggleCoverFsPlaylist();
                return;
            }
            closeCoverFullscreen();
            return;
        }
        if (m_playlistReorderMode) {
            cancelPlaylistReorder();
            return;
        }
        if (m_playlistOpen && m_playlistFocusParked) {
            // From QS side with playlist still open: first B returns to playlist.
            m_playlistFocusParked = false;
            updateCursorTarget();
            if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
            return;
        }
        if (m_playlistOpen) {
            closePlaylist();
            return;
        }
        if (m_callbacks.onClose) {
            m_callbacks.onClose();
        } else {
            hide();
        }
    });

    addAction(static_cast<uint64_t>(nxui::Button::Y), [this]() {
        if (!m_active || m_coverFullscreen) return;
        if (!m_playlistOpen || m_playlistFocusParked || m_playlistReorderMode) return;
        beginPlaylistReorder();
    });

    addAction(static_cast<uint64_t>(nxui::Button::X), [this]() {
        if (!m_active || m_coverFullscreen) return;
        if (!m_playlistOpen || m_playlistFocusParked || m_playlistReorderMode) return;
        if (!hasPlaylistCover()) return;
        togglePlaylistArtVisible();
    });

    addAction(static_cast<uint64_t>(nxui::Button::L), [this]() {
        if (!m_active) return;
        if (m_coverFullscreen) {
            closeCoverFullscreen();
            return;
        }
        if (m_playlistReorderMode) {
            cancelPlaylistReorder();
            return;
        }
        if (m_playlistOpen) {
            closePlaylist();
            return;
        }
        if (m_callbacks.onClose) {
            m_callbacks.onClose();
        } else {
            hide();
        }
    });

    // Media shortcuts while Quick Settings is open (home ZL/ZR/R stay page/sort).
    addAction(static_cast<uint64_t>(nxui::Button::ZL), [this]() {
        if (!m_active || m_playlistReorderMode) return;
        if (m_callbacks.onMusicPrev) m_callbacks.onMusicPrev();
        if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
        syncMusicFromCallbacks();
        if (m_playlistOpen)
            syncPlaylistToPlayingTrack(true);
        else
            updateCursorTarget();
    });
    addAction(static_cast<uint64_t>(nxui::Button::ZR), [this]() {
        if (!m_active || m_playlistReorderMode) return;
        if (m_callbacks.onMusicNext) m_callbacks.onMusicNext();
        if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
        syncMusicFromCallbacks();
        if (m_playlistOpen)
            syncPlaylistToPlayingTrack(true);
        else
            updateCursorTarget();
    });
    addAction(static_cast<uint64_t>(nxui::Button::R), [this]() {
        if (!m_active || m_playlistReorderMode) return;
        if (m_callbacks.onMusicPlayPause) m_callbacks.onMusicPlayPause();
        if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
        syncMusicFromCallbacks();
        updateCursorTarget();
    });

    // + / Start toggles playlist (side sheet, or fullscreen sheet when in cover FS).
    addAction(static_cast<uint64_t>(nxui::Button::Plus), [this]() {
        if (!m_active) return;
        if (m_coverFullscreen) {
            toggleCoverFsPlaylist();
            return;
        }
        if (m_playlistReorderMode) {
            cancelPlaylistReorder();
            return;
        }
        if (m_playlistOpen) {
            if (m_playlistFocusParked) {
                m_playlistFocusParked = false;
                m_playlistEyeFocused = false;
                m_playlistArtFocused = false;
                updateCursorTarget();
                if (m_callbacks.onNavigateSfx) m_callbacks.onNavigateSfx();
                return;
            }
            closePlaylist();
            return;
        }
        openPlaylist();
        if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
    });

    // Select (−): open cover fullscreen from QS; while fullscreen, close it
    // (Plus still toggles the playlist sheet). Home layout toggle is blocked
    // while QS is active.
    addAction(static_cast<uint64_t>(nxui::Button::Minus), [this]() {
        if (!m_active) return;
        if (m_coverFullscreen) {
            closeCoverFullscreen();
            return;
        }
        if (m_playlistReorderMode) return;
        if (!m_playlistArtVisible)
            m_playlistArtVisible = true;
        if (!m_playlistOpen)
            openPlaylist();
        m_playlistFocusParked = false;
        m_playlistEyeFocused = false;
        m_playlistArtFocused = true;
        if (m_coverTex.valid()) {
            openCoverFullscreen();
        } else if (hasPlaylistCover()) {
            // Texture uploads on next paint — open as soon as it lands.
            m_coverFullscreenPending = true;
            if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
        }
    });

    // L3 cycles repeat mode; R3 toggles shuffle.
    addAction(static_cast<uint64_t>(nxui::Button::LStick), [this]() {
        if (!m_active || m_playlistReorderMode) return;
        if (m_callbacks.onMusicCycleRepeat) m_callbacks.onMusicCycleRepeat();
        if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
        syncMusicFromCallbacks();
        if (!m_coverFullscreen)
            updateCursorTarget();
    });
    addAction(static_cast<uint64_t>(nxui::Button::RStick), [this]() {
        if (!m_active || m_playlistReorderMode) return;
        if (m_callbacks.onMusicToggleShuffle) m_callbacks.onMusicToggleShuffle();
        if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
        syncMusicFromCallbacks();
        if (!m_coverFullscreen)
            updateCursorTarget();
    });
}

void QuickSettingsOverlay::setInitialValues(float brightness, float bgmVolume, float sfxVolume,
                                            bool airplaneMode, bool wifiEnabled) {
    m_brightness = std::clamp(brightness, 0.05f, 1.0f);
    m_bgmVolume = std::clamp(bgmVolume, 0.0f, 1.0f);
    m_sfxVolume = std::clamp(sfxVolume, 0.0f, 1.0f);
    m_airplaneMode = airplaneMode;
    m_wifiEnabled = wifiEnabled;
}

void QuickSettingsOverlay::setBatteryStatus(int percent, bool charging) {
    m_batteryPercent = percent;
    m_batteryCharging = charging;
}

void QuickSettingsOverlay::show() {
    m_active = true;
    m_animating = true;
    m_animProgress = 0.f;
    setVisible(true);
    setFocusable(true);
    m_selectedItem = ItemIndex::MusicTransport;
    m_selectedMusicControl = MusicControl::PlayPause;
    m_nowPlayingFocused = false;
    resetNowPlayingMarquee();
    m_selectedPower = PowerAction::Sleep;
    m_statusPollTimer = 0.f;
    closePlaylist();
    m_playlistAnim = 0.f;

    // L3/R3 are music shortcuts here.
    refreshHardwareStatus();
    refreshMusicState();
    updateCursorTarget();
    DebugLog::log("[quicksettings] shown");
}

void QuickSettingsOverlay::hide() {
    if (!m_active) return;
    m_cursor.setVisible(false);
    m_active = false;
    m_animating = true;
    m_playlistOpen = false;
    m_coverFullscreen = false;
    m_coverFullscreenPending = false;
    m_coverFsPlaylistOpen = false;
    m_coverFsPlaylistFocused = false;
    m_coverFsPlaylistAnim = 0.f;
    m_playlistEyeFocused = false;
    m_playlistArtFocused = false;
    setFocusable(false);
    DebugLog::log("[quicksettings] hiding");
}

void QuickSettingsOverlay::refreshHardwareStatus() {
#ifdef __SWITCH__
    float b = 0.5f;
    if (R_SUCCEEDED(lblGetCurrentBrightnessSetting(&b))) {
        m_brightness = std::clamp(b, 0.05f, 1.0f);
    }

    bool ap = false;
    if (R_SUCCEEDED(queryAirplaneMode(&ap))) {
        m_airplaneMode = ap;
    }

    bool wf = true;
    if (R_SUCCEEDED(setsysGetWirelessLanEnableFlag(&wf))) {
        m_wifiEnabled = wf;
    }

    u32 pct = 0;
    if (R_SUCCEEDED(psmGetBatteryChargePercentage(&pct))) {
        m_batteryPercent = static_cast<int>(std::min(pct, 100u));
        PsmChargerType ct = PsmChargerType_Unconnected;
        if (R_SUCCEEDED(psmGetChargerType(&ct)))
            m_batteryCharging = (ct != PsmChargerType_Unconnected);
        if (m_batterySampledCb)
            m_batterySampledCb(m_batteryPercent, m_batteryCharging);
    }

    s32 soc = 0;
    s32 pcb = 0;
    m_hasSocTemp = false;
    m_hasPcbTemp = false;

    if (R_SUCCEEDED(tsInitialize())) {
        if (R_SUCCEEDED(tsGetTemperature(TsLocation_External, &soc))) {
            m_socTemp = static_cast<float>(soc);
            m_hasSocTemp = true;
        }
        if (R_SUCCEEDED(tsGetTemperature(TsLocation_Internal, &pcb))) {
            m_pcbTemp = static_cast<float>(pcb);
            m_hasPcbTemp = true;
        }
        tsExit();
    }

    if (!m_hasPcbTemp && R_SUCCEEDED(tcInitialize())) {
        s32 skin = 0;
        if (R_SUCCEEDED(tcGetSkinTemperatureMilliC(&skin))) {
            m_pcbTemp = static_cast<float>(skin) / 1000.f;
            m_hasPcbTemp = true;
        }
        tcExit();
    }
#else
    if (m_batteryPercent < 0) {
        m_batteryPercent = 85;
        m_batteryCharging = true;
    }
    m_socTemp = 42.0f;
    m_pcbTemp = 36.5f;
    m_hasSocTemp = true;
    m_hasPcbTemp = true;
#endif
}

void QuickSettingsOverlay::adjustSlider(ItemIndex item, float delta, bool playSfx) {
    float* target = nullptr;
    std::function<void(float)> cb;

    switch (item) {
        case ItemIndex::Brightness:
            target = &m_brightness;
            cb = m_callbacks.onBrightnessChanged;
            break;
        case ItemIndex::BgmVolume:
            target = &m_bgmVolume;
            cb = m_callbacks.onBgmVolumeChanged;
            break;
        case ItemIndex::SfxVolume:
            target = &m_sfxVolume;
            cb = m_callbacks.onSfxVolumeChanged;
            break;
        default:
            return;
    }

    if (!target) return;
    float minVal = (item == ItemIndex::Brightness) ? 0.05f : 0.0f;
    *target = std::clamp(*target + delta, minVal, 1.0f);

#ifdef __SWITCH__
    if (item == ItemIndex::Brightness) {
        lblSetCurrentBrightnessSetting(*target);
    }
#endif

    if (item == ItemIndex::BgmVolume)
        m_music.volume = m_bgmVolume;

    if (cb) cb(*target);
    if (playSfx && m_callbacks.onNavigateSfx)
        m_callbacks.onNavigateSfx();
}

void QuickSettingsOverlay::toggleItem(ItemIndex item) {
    if (item == ItemIndex::AirplaneMode) {
        const bool requested = !m_airplaneMode;
#ifdef __SWITCH__
        const Result rc = setAirplaneModeSetting(requested);
        if (R_FAILED(rc)) {
            DebugLog::log("[quicksettings] airplane toggle failed: 0x%08X", rc);
            if (m_callbacks.onToggleOffSfx) m_callbacks.onToggleOffSfx();
            return;
        }
#endif
        m_airplaneMode = requested;
#ifdef __SWITCH__
        if (m_airplaneMode) {
            m_wifiEnabled = false;
        }
#endif
        if (m_callbacks.onAirplaneModeToggled)
            m_callbacks.onAirplaneModeToggled(m_airplaneMode);

        if (m_airplaneMode) {
            if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
        } else {
            if (m_callbacks.onToggleOffSfx) m_callbacks.onToggleOffSfx();
        }
    } else if (item == ItemIndex::Wifi) {
        const bool requested = !m_wifiEnabled;
#ifdef __SWITCH__
        if (requested && m_airplaneMode) {
            const Result airplaneRc = setAirplaneModeSetting(false);
            if (R_FAILED(airplaneRc)) {
                DebugLog::log("[quicksettings] airplane disable failed: 0x%08X", airplaneRc);
                if (m_callbacks.onToggleOffSfx) m_callbacks.onToggleOffSfx();
                return;
            }
            m_airplaneMode = false;
            if (m_callbacks.onAirplaneModeToggled)
                m_callbacks.onAirplaneModeToggled(false);
        }
        const Result wifiRc = setsysSetWirelessLanEnableFlag(requested);
        if (R_FAILED(wifiRc)) {
            DebugLog::log("[quicksettings] Wi-Fi toggle failed: 0x%08X", wifiRc);
            if (m_callbacks.onToggleOffSfx) m_callbacks.onToggleOffSfx();
            return;
        }
#endif
        m_wifiEnabled = requested;
        if (m_callbacks.onWifiToggled)
            m_callbacks.onWifiToggled(m_wifiEnabled);

        if (m_wifiEnabled) {
            if (m_callbacks.onActivateSfx) m_callbacks.onActivateSfx();
        } else {
            if (m_callbacks.onToggleOffSfx) m_callbacks.onToggleOffSfx();
        }
    }
}

void QuickSettingsOverlay::triggerPowerAction(PowerAction action) {
    switch (action) {
        case PowerAction::Sleep:
            if (m_callbacks.onSleepRequested) m_callbacks.onSleepRequested();
            break;
        case PowerAction::Lock:
            if (m_callbacks.onLockRequested) m_callbacks.onLockRequested();
            break;
        case PowerAction::Reboot:
            if (m_callbacks.onRebootRequested) m_callbacks.onRebootRequested();
            break;
        case PowerAction::Shutdown:
            if (m_callbacks.onShutdownRequested) m_callbacks.onShutdownRequested();
            break;
        default:
            break;
    }
}

nxui::Rect QuickSettingsOverlay::computePanelRect() const {
    // Portrait: right-align like landscape, but leave a left gutter wide enough
    // for the playlist flyout on the 720-wide canvas.
    const bool portrait = m_canvasH > m_canvasW + 0.5f;
    const float panelW = portrait
        ? std::min(kPanelWidth,
                   std::max(300.f, m_canvasW - kPlaylistWidth - kPanelMarginRight))
        : kPanelWidth;
    const float openX = m_canvasW - panelW - kPanelMarginRight;
    const float closedX = m_canvasW;
    const float eased = nxui::Easing::outCubic(m_animProgress);
    const float curX = closedX + (openX - closedX) * eased;
    const float top = portrait
        ? std::max(12.f, (m_canvasH - kPanelHeight) * 0.5f)
        : kPanelTop;
    return {curX, top, panelW, kPanelHeight};
}

nxui::Rect QuickSettingsOverlay::computePlaylistRect() const {
    nxui::Rect panel = computePanelRect();
    float eased = nxui::Easing::outCubic(m_playlistAnim);
    float x = panel.x - kPlaylistWidth * eased;
    return {x, panel.y, kPlaylistWidth, kPanelHeight};
}

nxui::Rect QuickSettingsOverlay::computeItemRect(ItemIndex item) const {
    nxui::Rect panel = computePanelRect();
    float cx = panel.x + 22.f;
    float cw = panel.width - 44.f;
    const float rowLeft = cx - 4.f;
    const float rowW = cw + 8.f;
    const float halfW = (rowW - kNetRowGap) * 0.5f;

    switch (item) {
        case ItemIndex::Brightness:
            return {rowLeft, panel.y + kBrightnessY, rowW, kSliderItemH};
        case ItemIndex::MusicTransport:
            return {rowLeft, panel.y + kMusicY, rowW, kMusicH};
        case ItemIndex::MusicProgress:
            return {rowLeft, panel.y + kMusicY + kMusicProgressLabelY - 4.f, rowW,
                    (kMusicProgressTrackY - kMusicProgressLabelY) + kSliderTrackH + 8.f};
        case ItemIndex::BgmVolume:
            return {rowLeft, panel.y + kBgmY, rowW, kSliderItemH};
        case ItemIndex::SfxVolume:
            return {rowLeft, panel.y + kSfxY, rowW, kSliderItemH};
        case ItemIndex::AirplaneMode:
            return {rowLeft, panel.y + kAirplaneY, halfW, kToggleH};
        case ItemIndex::Wifi:
            return {rowLeft + halfW + kNetRowGap, panel.y + kWifiY, halfW, kToggleH};
        case ItemIndex::PowerActions:
            return computePowerButtonRect(m_selectedPower);
        default:
            return {cx, panel.y, cw, 40.f};
    }
}

nxui::Rect QuickSettingsOverlay::computeMusicCardRect() const {
    return computeItemRect(ItemIndex::MusicTransport);
}

nxui::Rect QuickSettingsOverlay::computeNowPlayingRect() const {
    nxui::Rect musicCard = computeMusicCardRect();
    return {
        musicCard.x + 6.f,
        musicCard.y + kMusicNowPlayingPadY,
        musicCard.width - 12.f,
        kMusicNowPlayingH
    };
}

int QuickSettingsOverlay::powerButtonSlotCount() const {
    return m_lockScreenEnabled ? 4 : 3;
}

int QuickSettingsOverlay::powerButtonSlotIndex(PowerAction action) const {
    if (!m_lockScreenEnabled) {
        switch (action) {
            case PowerAction::Sleep: return 0;
            case PowerAction::Reboot: return 1;
            case PowerAction::Shutdown: return 2;
            default: return -1;
        }
    }
    return static_cast<int>(action);
}

QuickSettingsOverlay::PowerAction QuickSettingsOverlay::powerButtonAtSlot(int slot) const {
    if (!m_lockScreenEnabled) {
        switch (slot) {
            case 0: return PowerAction::Sleep;
            case 1: return PowerAction::Reboot;
            default: return PowerAction::Shutdown;
        }
    }
    return static_cast<PowerAction>(std::clamp(slot, 0, static_cast<int>(PowerAction::Count) - 1));
}

nxui::Rect QuickSettingsOverlay::computePowerButtonRect(PowerAction action) const {
    // Match the outer width of every other QS card (cx - 4, cw + 8).
    const int idx = powerButtonSlotIndex(action);
    if (idx < 0)
        return {};
    nxui::Rect panel = computePanelRect();
    float left = panel.x + 18.f;
    float rowW = panel.width - 36.f;
    const int count = powerButtonSlotCount();
    float btnW = (rowW - (count - 1) * kPowerBtnGap) / static_cast<float>(count);
    float bx = left + idx * (btnW + kPowerBtnGap);
    return {bx, panel.y + kPowerBtnY, btnW, kPowerBtnH};
}

void QuickSettingsOverlay::setLockScreenEnabled(bool enabled) {
    m_lockScreenEnabled = enabled;
    if (!enabled && m_selectedPower == PowerAction::Lock)
        m_selectedPower = PowerAction::Sleep;
}

void QuickSettingsOverlay::hideCursorInstant() {
    m_cursor.setVisible(false);
    m_cursor.setInstantMotion(true);
}

nxui::Rect QuickSettingsOverlay::computeSliderTrackRect(ItemIndex item) const {
    nxui::Rect panel = computePanelRect();
    float cx = panel.x + 26.f;
    float cw = panel.width - 52.f;
    const float sliderTrackY = 30.f;

    switch (item) {
        case ItemIndex::Brightness:
            return {cx, panel.y + kBrightnessY + sliderTrackY, cw, kSliderTrackH};
        case ItemIndex::BgmVolume:
            return {cx, panel.y + kBgmY + sliderTrackY, cw, kSliderTrackH};
        case ItemIndex::SfxVolume:
            return {cx, panel.y + kSfxY + sliderTrackY, cw, kSliderTrackH};
        default:
            return {};
    }
}

nxui::Rect QuickSettingsOverlay::computeMusicControlRect(MusicControl control) const {
    nxui::Rect card = computeMusicCardRect();
    const int count = static_cast<int>(MusicControl::Count);
    const int idx = static_cast<int>(control);
    float padX = 8.f;
    float rowY = card.y + kMusicControlsY;
    float rowH = kMusicControlsH;
    float gap = 6.f;
    float totalGap = gap * static_cast<float>(count - 1);
    float btnW = (card.width - padX * 2.f - totalGap) / static_cast<float>(count);
    float x = card.x + padX + idx * (btnW + gap);
    return {x, rowY, btnW, rowH};
}

nxui::Rect QuickSettingsOverlay::computeProgressTrackRect() const {
    nxui::Rect panel = computePanelRect();
    float cx = panel.x + 26.f;
    float cw = panel.width - 52.f;
    return {cx, panel.y + kMusicY + kMusicProgressTrackY, cw, kSliderTrackH};
}

nxui::Rect QuickSettingsOverlay::computeCoverFsCardRect() const {
    // Bottom-centered floating player over the fullscreen cover.
    const bool portrait = m_canvasH > m_canvasW + 0.5f;
    const float cardW = std::min(kCoverFsCardW, m_canvasW - (portrait ? 24.f : 32.f));
    const float bottomPad = portrait ? 48.f : kCoverFsCardBottomPad;
    return {
        (m_canvasW - cardW) * 0.5f,
        m_canvasH - bottomPad - kCoverFsCardH,
        cardW,
        kCoverFsCardH
    };
}

nxui::Rect QuickSettingsOverlay::computeCoverFsControlRect(MusicControl control) const {
    nxui::Rect card = computeCoverFsCardRect();
    const int idx = static_cast<int>(control);
    if (idx < 0 || idx >= kCoverFsControlCount)
        return {};
    float padX = 14.f;
    float rowY = card.y + kCoverFsControlsY;
    float rowH = kCoverFsControlsH;
    float gap = 8.f;
    float totalGap = gap * static_cast<float>(kCoverFsControlCount - 1);
    float btnW = (card.width - padX * 2.f - totalGap) / static_cast<float>(kCoverFsControlCount);
    float x = card.x + padX + idx * (btnW + gap);
    return {x, rowY, btnW, rowH};
}

nxui::Rect QuickSettingsOverlay::computeCoverFsProgressTrackRect() const {
    nxui::Rect card = computeCoverFsCardRect();
    float padX = 18.f;
    return {card.x + padX, card.y + kCoverFsProgressTrackY,
            card.width - padX * 2.f, kSliderTrackH};
}

nxui::Rect QuickSettingsOverlay::computeCoverFsPlaylistRect() const {
    nxui::Rect card = computeCoverFsCardRect();
    // Sheet slides up from under the player card (like the QS side sheet).
    const float topPad = kCoverFsCardBottomPad;
    float maxH = std::max(80.f, card.y - topPad);
    // Portrait has a very tall gap above the card — cap the sheet so we don't
    // drive a ~1000px clip/list every frame (was a multi-hundred-ms render spike).
    if (m_canvasH > m_canvasW + 0.5f)
        maxH = std::min(maxH, m_canvasH * 0.55f);
    const float eased = nxui::Easing::outCubic(m_coverFsPlaylistAnim);
    const float overlap = 18.f; // tuck under card so bottom rounding is hidden
    const float y = card.y - maxH * eased;
    const float h = maxH + overlap * eased;
    return {card.x, y, card.width, h};
}

nxui::Rect QuickSettingsOverlay::computeCoverFsPlaylistListRect() const {
    nxui::Rect panel = computeCoverFsPlaylistRect();
    const float overlap = 18.f * nxui::Easing::outCubic(m_coverFsPlaylistAnim);
    return {
        panel.x + kCoverFsPlaylistListPad,
        panel.y + kCoverFsPlaylistHeaderH,
        panel.width - kCoverFsPlaylistListPad * 2.f,
        std::max(40.f, panel.height - overlap - kCoverFsPlaylistHeaderH - kCoverFsPlaylistListPad)
    };
}

nxui::Rect QuickSettingsOverlay::activePlaylistListRect() const {
    if (m_coverFullscreen && m_coverFsPlaylistAnim > 0.001f)
        return computeCoverFsPlaylistListRect();
    return computePlaylistListRect();
}

float QuickSettingsOverlay::playlistArtHeight() const {
    if (!m_coverTex.valid() || !m_playlistArtVisible)
        return 0.f;
    nxui::Rect pl = computePlaylistRect();
    return std::max(0.f, pl.width - kPlaylistArtSidePad * 2.f);
}

nxui::Rect QuickSettingsOverlay::computePlaylistArtRect() const {
    nxui::Rect pl = computePlaylistRect();
    const float artW = pl.width - kPlaylistArtSidePad * 2.f;
    const float artH = playlistArtHeight();
    return {pl.x + kPlaylistArtSidePad, pl.y + kPlaylistHeaderBaseH, artW, artH};
}

nxui::Rect QuickSettingsOverlay::computePlaylistEyeRect() const {
    nxui::Rect pl = computePlaylistRect();
    return {
        pl.x + pl.width - 12.f - kPlaylistEyeSize,
        pl.y + (kPlaylistHeaderBaseH - kPlaylistEyeSize) * 0.5f,
        kPlaylistEyeSize,
        kPlaylistEyeSize
    };
}

float QuickSettingsOverlay::playlistHeaderHeight() const {
    const float artH = playlistArtHeight();
    if (artH > 0.f)
        return kPlaylistHeaderBaseH + kPlaylistArtPad + artH + 8.f;
    return kPlaylistHeaderBaseH;
}

nxui::Rect QuickSettingsOverlay::computePlaylistListRect() const {
    nxui::Rect pl = computePlaylistRect();
    const float headerH = playlistHeaderHeight();
    return {pl.x + 8.f, pl.y + headerH, pl.width - 16.f,
            pl.height - headerH - kPlaylistListBottomPad};
}

float QuickSettingsOverlay::playlistMaxScroll() const {
    const int count = playlistVisibleCount();
    if (count <= 0) return 0.f;
    const float contentH = static_cast<float>(count) * kPlaylistRowH;
    const float viewH = activePlaylistListRect().height;
    return std::max(0.f, contentH - viewH);
}

nxui::Rect QuickSettingsOverlay::computePlaylistRowRect(int index) const {
    nxui::Rect list = activePlaylistListRect();
    float y = list.y + static_cast<float>(index) * kPlaylistRowH - m_playlistScrollY;
    if (m_playlistDragging && index == m_playlistDragIndex)
        y += m_playlistDragOffsetY;
    return {list.x, y, list.width, kPlaylistRowVisualH};
}

nxui::Rect QuickSettingsOverlay::computePlaylistHandleRect(int index) const {
    nxui::Rect row = computePlaylistRowRect(index);
    return {row.x, row.y, kPlaylistHandleW, row.height};
}

int QuickSettingsOverlay::playlistIndexAtPoint(float x, float y) const {
    const int count = playlistVisibleCount();
    if (count <= 0) return -1;
    nxui::Rect list = activePlaylistListRect();
    if (!list.contains(x, y)) return -1;
    int idx = static_cast<int>((y - list.y + m_playlistScrollY) / kPlaylistRowH);
    if (idx < 0 || idx >= count) return -1;
    return idx;
}

void QuickSettingsOverlay::updateCursorTarget(bool instant) {
    if (m_coverFullscreen) {
        m_cursor.setVisible(false);
        return;
    }
    const float dur = instant ? 0.f : switchu::ui::chrome::kDurFast;
    if (m_playlistOpen && !m_playlistFocusParked && m_playlistAnim > 0.01f) {
        if (m_playlistEyeFocused) {
            m_cursor.setVisible(true);
            m_cursor.moveTo(computePlaylistEyeRect(), 8.f, dur);
            return;
        }
        if (m_playlistArtFocused && playlistArtFocusable()) {
            m_cursor.setVisible(true);
            m_cursor.moveTo(computePlaylistArtRect(), 14.f, dur);
            return;
        }
        if (!m_music.playlistTitles.empty()) {
            nxui::Rect list = computePlaylistListRect();
            nxui::Rect r = computePlaylistRowRect(m_playlistFocus);
            // Touch scroll/reorder can park the focused row outside the list
            // viewport (over cover art / below the panel). Hide the cursor then;
            // the clipped row fill still shows when partially visible.
            if (r.y + r.height < list.y || r.y > list.bottom()) {
                m_cursor.setVisible(false);
                return;
            }
            m_cursor.setVisible(true);
            // Instant snap while finger-scrolling — animated chase desyncs badly.
            const float rowDur = (instant || m_playlistScrolling || m_playlistDragging)
                ? 0.f : switchu::ui::chrome::kDurFast;
            m_cursor.moveTo(r, 10.f, rowDur);
            return;
        }
    }

    m_cursor.setVisible(true);
    if (m_selectedItem == ItemIndex::MusicTransport) {
        if (m_nowPlayingFocused) {
            m_cursor.moveTo(computeNowPlayingRect(), 10.f, dur);
            return;
        }
        nxui::Rect r = computeMusicControlRect(m_selectedMusicControl);
        m_cursor.moveTo(r, 10.f, dur);
        return;
    }

    nxui::Rect r = computeItemRect(m_selectedItem);
    m_cursor.moveTo(r, 14.f, dur);
}

void QuickSettingsOverlay::update(float dt) {
    if (!isVisible()) return;

    m_uiTime += dt;
    setRect(computePanelRect());

    if (m_animating) {
        if (m_active) {
            m_animProgress += dt / kAnimDuration;
            if (m_animProgress >= 1.f) {
                m_animProgress = 1.f;
                m_animating = false;
            }
        } else {
            m_animProgress -= dt / kAnimDuration;
            if (m_animProgress <= 0.f) {
                m_animProgress = 0.f;
                m_animating = false;
                setVisible(false);
            }
        }
        updateCursorTarget();
    }

    const float playlistTarget = m_playlistOpen ? 1.f : 0.f;
    if (std::fabs(m_playlistAnim - playlistTarget) > 0.001f) {
        const float step = dt / kAnimDuration;
        if (m_playlistAnim < playlistTarget)
            m_playlistAnim = std::min(playlistTarget, m_playlistAnim + step);
        else
            m_playlistAnim = std::max(playlistTarget, m_playlistAnim - step);
        updateCursorTarget();
    }
    if (m_playlistCenterPending && m_playlistOpen && m_playlistAnim >= 0.999f) {
        centerPlaylistFocus();
        m_playlistCenterPending = false;
        updateCursorTarget();
    }

    const float fsPlTarget = m_coverFsPlaylistOpen ? 1.f : 0.f;
    if (std::fabs(m_coverFsPlaylistAnim - fsPlTarget) > 0.001f) {
        const float step = dt / kAnimDuration;
        if (m_coverFsPlaylistAnim < fsPlTarget)
            m_coverFsPlaylistAnim = std::min(fsPlTarget, m_coverFsPlaylistAnim + step);
        else
            m_coverFsPlaylistAnim = std::max(fsPlTarget, m_coverFsPlaylistAnim - step);
    }

    if (isFullyVisible()) {
        m_statusPollTimer += dt;
        if (m_statusPollTimer >= 1.0f) {
            m_statusPollTimer = 0.f;
            refreshHardwareStatus();
        }
        syncMusicFromCallbacks();

        if (m_input) {
            handleTouch(*m_input);
        }
        updatePlaylistMarquee(dt);
        updateNowPlayingMarquee(dt);
    }

    m_cursor.update(dt);
}

void QuickSettingsOverlay::handleTouch(nxui::Input& input) {
    nxui::Rect panel = computePanelRect();
    nxui::Rect playlist = computePlaylistRect();

    if (input.touchDown()) {
        float tx = input.touchX();
        float ty = input.touchY();

        if (m_coverFullscreen) {
            nxui::Rect fsCard = computeCoverFsCardRect();
            nxui::Rect progressHit = computeCoverFsProgressTrackRect();
            progressHit = {progressHit.x - 8.f, progressHit.y - 14.f,
                           progressHit.width + 16.f, progressHit.height + 28.f};
            if (progressHit.contains(tx, ty) && m_music.durationSeconds > 0.05f) {
                m_coverFsPlaylistFocused = false;
                m_selectedItem = ItemIndex::MusicProgress;
                m_draggingProgress = true;
                seekFromProgressX(tx, computeCoverFsProgressTrackRect());
                return;
            }
            for (int i = 0; i < kCoverFsControlCount; ++i) {
                auto ctrl = static_cast<MusicControl>(i);
                if (computeCoverFsControlRect(ctrl).contains(tx, ty)) {
                    m_coverFsPlaylistFocused = false;
                    m_selectedItem = ItemIndex::MusicTransport;
                    m_selectedMusicControl = ctrl;
                    activateCoverFsControl();
                    return;
                }
            }
            if (m_coverFsPlaylistAnim > 0.05f) {
                nxui::Rect fsPl = computeCoverFsPlaylistRect();
                if (fsPl.contains(tx, ty)) {
                    if (!m_coverFsPlaylistOpen)
                        return;
                    const int count = playlistVisibleCount();
                    int hit = playlistIndexAtPoint(tx, ty);
                    if (hit >= 0 && count > 0) {
                        m_coverFsPlaylistFocused = true;
                        m_playlistFocus = hit;
                        m_playlistTouchIndex = hit;
                        m_playlistTouchStartY = ty;
                        m_playlistTouchStartScroll = m_playlistScrollY;
                        m_playlistDragging = false;
                        m_playlistScrolling = false;
                        m_playlistTouchOnHandle = false;
                        m_playlistDragIndex = -1;
                        resetPlaylistMarquee();
                    }
                    return;
                }
            }
            // Tap outside chrome closes fullscreen playlist first, then cover.
            if (!fsCard.contains(tx, ty)) {
                if (m_coverFsPlaylistOpen)
                    toggleCoverFsPlaylist();
                else
                    closeCoverFullscreen();
            }
            return;
        }

        const bool inPlaylist = m_playlistAnim > 0.05f && playlist.contains(tx, ty);
        const bool inPanel = panel.contains(tx, ty);

        if (!inPlaylist && !inPanel) {
            if (m_playlistOpen) {
                closePlaylist();
            } else if (m_callbacks.onClose) {
                m_callbacks.onClose();
            } else {
                hide();
            }
            return;
        }

        if (inPlaylist) {
            if (hasPlaylistCover() && computePlaylistEyeRect().contains(tx, ty)) {
                // Touching the eye must claim playlist focus the same way
                // controller navigation does — otherwise parked QS focus leaves
                // the selection cursor stranded while the eye outline lights up.
                m_playlistFocusParked = false;
                m_playlistEyeFocused = true;
                m_playlistArtFocused = false;
                togglePlaylistArtVisible();
                updateCursorTarget(true);
                return;
            }
            if (playlistArtFocusable() && computePlaylistArtRect().contains(tx, ty)) {
                m_playlistFocusParked = false;
                m_playlistArtFocused = true;
                m_playlistEyeFocused = false;
                openCoverFullscreen();
                return;
            }
            if (m_playlistReorderMode)
                cancelPlaylistReorder();
            const int count = playlistVisibleCount();
            if (count > 0) {
                int hit = playlistIndexAtPoint(tx, ty);
                if (hit >= 0) {
                    const bool focusChanged = (hit != m_playlistFocus);
                    m_playlistFocusParked = false;
                    m_playlistFocus = hit;
                    m_playlistEyeFocused = false;
                    m_playlistArtFocused = false;
                    m_playlistTouchIndex = hit;
                    m_playlistTouchStartY = ty;
                    m_playlistTouchStartScroll = m_playlistScrollY;
                    m_playlistDragging = false;
                    m_playlistScrolling = false;
                    m_playlistTouchOnHandle = playlistReorderAllowed()
                        && computePlaylistHandleRect(hit).contains(tx, ty);
                    m_playlistDragIndex = m_playlistTouchOnHandle ? hit : -1;
                    m_playlistDragOffsetY = 0.f;
                    if (focusChanged)
                        resetPlaylistMarquee();
                    updateCursorTarget(true);
                }
            }
            return;
        }

        if (m_playlistOpen && inPanel) {
            // Touching the sidebar while playlist is open keeps QS usable;
            // fall through to normal panel controls.
        }

        if (computeMusicCardRect().contains(tx, ty)) {
            nxui::Rect progressHit = computeProgressTrackRect();
            progressHit = {progressHit.x - 8.f, progressHit.y - 12.f,
                           progressHit.width + 16.f, progressHit.height + 24.f};
            if (progressHit.contains(tx, ty) && m_music.durationSeconds > 0.05f) {
                m_nowPlayingFocused = false;
                m_selectedItem = ItemIndex::MusicProgress;
                m_draggingProgress = true;
                seekFromProgressX(tx);
                updateCursorTarget();
                return;
            }
            m_selectedItem = ItemIndex::MusicTransport;
            if (computeNowPlayingRect().contains(tx, ty)) {
                m_nowPlayingFocused = true;
                resetNowPlayingMarquee();
                activateNowPlaying();
                updateCursorTarget();
                return;
            }
            m_nowPlayingFocused = false;
            for (int i = 0; i < static_cast<int>(MusicControl::Count); ++i) {
                auto ctrl = static_cast<MusicControl>(i);
                if (computeMusicControlRect(ctrl).contains(tx, ty)) {
                    m_selectedMusicControl = ctrl;
                    activateMusicControl();
                    updateCursorTarget();
                    return;
                }
            }
        }

        for (auto item : {ItemIndex::Brightness, ItemIndex::BgmVolume, ItemIndex::SfxVolume}) {
            nxui::Rect track = computeSliderTrackRect(item);
            nxui::Rect hitArea = {track.x - 10.f, track.y - 14.f, track.width + 20.f, track.height + 28.f};
            if (hitArea.contains(tx, ty)) {
                m_selectedItem = item;
                m_draggingSlider = true;
                m_draggedSlider = item;
                float val = std::clamp((tx - track.x) / track.width, 0.0f, 1.0f);
                if (item == ItemIndex::Brightness) val = std::max(0.05f, val);
                adjustSlider(item, val - ((item == ItemIndex::Brightness) ? m_brightness
                    : (item == ItemIndex::BgmVolume ? m_bgmVolume : m_sfxVolume)),
                    false);
                updateCursorTarget();
                return;
            }
        }

        nxui::Rect apRect = computeItemRect(ItemIndex::AirplaneMode);
        if (apRect.contains(tx, ty)) {
            m_selectedItem = ItemIndex::AirplaneMode;
            toggleItem(ItemIndex::AirplaneMode);
            updateCursorTarget();
            return;
        }

        nxui::Rect wfRect = computeItemRect(ItemIndex::Wifi);
        if (wfRect.contains(tx, ty)) {
            m_selectedItem = ItemIndex::Wifi;
            toggleItem(ItemIndex::Wifi);
            updateCursorTarget();
            return;
        }

        for (int slot = 0; slot < powerButtonSlotCount(); ++slot) {
            const PowerAction pa = powerButtonAtSlot(slot);
            nxui::Rect btnRect = computePowerButtonRect(pa);
            if (btnRect.contains(tx, ty)) {
                m_selectedItem = ItemIndex::PowerActions;
                m_selectedPower = pa;
                updateCursorTarget();
                triggerPowerAction(pa);
                return;
            }
        }
    }

    if (input.isTouching() && m_playlistTouchIndex >= 0
        && (m_playlistAnim > 0.05f || m_coverFsPlaylistAnim > 0.05f)) {
        const int count = playlistVisibleCount();
        if (count > 0) {
            const float dy = input.touchY() - m_playlistTouchStartY;
            if (playlistReorderAllowed() && m_playlistTouchOnHandle) {
                if (!m_playlistDragging && std::fabs(dy) > 8.f)
                    m_playlistDragging = true;
                if (m_playlistDragging) {
                    m_playlistDragOffsetY = dy;
                    int hover = playlistIndexAtPoint(input.touchX(), input.touchY());
                    if (hover < 0) {
                        nxui::Rect list = computePlaylistListRect();
                        hover = static_cast<int>((input.touchY() - list.y + m_playlistScrollY) / kPlaylistRowH);
                        hover = std::clamp(hover, 0, count - 1);
                    }
                    m_playlistFocus = hover;
                    updateCursorTarget();
                }
            } else {
                if (!m_playlistScrolling && std::fabs(dy) > 8.f)
                    m_playlistScrolling = true;
                if (m_playlistScrolling) {
                    m_playlistScrollY = std::clamp(m_playlistTouchStartScroll - dy, 0.f, playlistMaxScroll());
                    // Keep highlight under the finger so it stays in the list.
                    int under = playlistIndexAtPoint(input.touchX(), input.touchY());
                    if (under >= 0)
                        m_playlistFocus = under;
                    updateCursorTarget();
                }
            }
        }
    }

    if (input.isTouching() && m_draggingProgress) {
        if (m_coverFullscreen)
            seekFromProgressX(input.touchX(), computeCoverFsProgressTrackRect());
        else
            seekFromProgressX(input.touchX());
    }

    if (input.isTouching() && m_draggingSlider) {
        nxui::Rect track = computeSliderTrackRect(m_draggedSlider);
        float tx = input.touchX();
        float val = std::clamp((tx - track.x) / track.width, 0.0f, 1.0f);
        if (m_draggedSlider == ItemIndex::Brightness) val = std::max(0.05f, val);
        adjustSlider(m_draggedSlider, val - ((m_draggedSlider == ItemIndex::Brightness) ? m_brightness
            : (m_draggedSlider == ItemIndex::BgmVolume ? m_bgmVolume : m_sfxVolume)),
            false);
    }

    if (input.touchUp()) {
        if (m_playlistTouchIndex >= 0) {
            const int count = playlistVisibleCount();
            if (count > 0) {
                if (playlistReorderAllowed()
                    && m_playlistTouchOnHandle && m_playlistDragging
                    && m_callbacks.onMusicMoveTrack) {
                    int toIndex = m_playlistFocus;
                    if (toIndex != m_playlistDragIndex && m_playlistDragIndex >= 0)
                        m_callbacks.onMusicMoveTrack(m_playlistDragIndex, toIndex);
                    syncMusicFromCallbacks();
                } else if (!m_playlistDragging && !m_playlistScrolling) {
                    m_playlistFocus = m_playlistTouchIndex;
                    activatePlaylistRow();
                }
            }
        }
        m_playlistDragging = false;
        m_playlistScrolling = false;
        m_playlistDragIndex = -1;
        m_playlistTouchIndex = -1;
        m_playlistDragOffsetY = 0.f;
        m_playlistTouchOnHandle = false;
        m_draggingSlider = false;
        m_draggingProgress = false;
    }
}

nxui::Vec2 QuickSettingsOverlay::cachedTextSize(nxui::Font* font, const std::string& text) {
    if (!font)
        return {0.f, 0.f};
    auto& cache = m_measureCache[font];
    const auto it = cache.find(text);
    if (it != cache.end())
        return it->second;

    if (m_measureCacheEntries >= 1024) {
        m_measureCache.clear();
        m_measureCacheEntries = 0;
    }
    auto& fresh = m_measureCache[font];
    const auto inserted = fresh.emplace(text, font->measure(text));
    if (inserted.second)
        ++m_measureCacheEntries;
    return inserted.first->second;
}

std::string QuickSettingsOverlay::fittedText(nxui::Font* font, const std::string& text,
                                              float maxWidth, float scale) {
    if (!font || text.empty())
        return text;
    const int widthKey = (int)std::lround(maxWidth * 4.f);
    const int scaleKey = (int)std::lround(scale * 1000.f);
    auto& byText = m_fitCache[font];
    const auto it = byText.find(text);
    if (it != byText.end()) {
        for (const auto& entry : it->second) {
            if (entry.widthKey == widthKey && entry.scaleKey == scaleKey)
                return entry.text;
        }
    }

    std::string fitted = ellipsize(font, text, maxWidth, scale);
    if (m_fitCacheEntries >= 512) {
        m_fitCache.clear();
        m_fitCacheEntries = 0;
    }
    auto& fresh = m_fitCache[font];
    auto& variants = fresh[text];
    if (variants.size() >= 4)
        variants.clear();
    variants.push_back({widthKey, scaleKey, fitted});
    ++m_fitCacheEntries;
    return fitted;
}

void QuickSettingsOverlay::render(nxui::Renderer& ren) {
    if (!isVisible() || m_animProgress <= 0.001f) return;

    auto& i18n = nxui::I18n::instance();
    float alpha = m_animProgress;

    // Prefer logical layout size so portrait scrim covers 720×1280, not FB.
    const float scrimW = ren.layoutWidth() > 1.f ? ren.layoutWidth() : m_canvasW;
    const float scrimH = ren.layoutHeight() > 1.f ? ren.layoutHeight() : m_canvasH;
    nxui::Rect screen = {0.f, 0.f, scrimW, scrimH};
    nxui::Color scrim = m_theme
        ? nxui::Color::lerp(m_theme->background, nxui::Color::black(),
                            m_theme->mode == nxui::ThemeMode::Dark ? 0.65f : 0.20f)
              .withAlpha((m_theme->mode == nxui::ThemeMode::Dark ? 0.25f : 0.14f) * alpha)
        : nxui::Color(0.f, 0.f, 0.f, 0.20f * alpha);
    const bool darkScrim = !m_theme || m_theme->mode == nxui::ThemeMode::Dark;
    // Keep the HOME art readable on the left while the panel side gets enough
    // contrast for small status text and controls.
    ren.drawGradientRectH(screen,
        scrim.withAlpha((darkScrim ? 0.04f : 0.02f) * alpha),
        scrim.withAlpha(switchu::ui::chrome::kScrimModal * alpha));

    nxui::Rect panel = computePanelRect();
    const bool lightMode = m_theme && m_theme->mode == nxui::ThemeMode::Light;
    const float panelAlpha = switchu::ui::chrome::kModalAlpha * alpha;
    nxui::Color panelFill = lightMode
        ? nxui::Color(0.96f, 0.97f, 0.99f, panelAlpha)
        : (m_theme
            ? m_theme->panelBase.withAlpha(panelAlpha)
            : nxui::Color(0.10f, 0.13f, 0.18f, panelAlpha));

    const nxui::Color primaryText = lightMode
        ? nxui::Color(0.06f, 0.07f, 0.09f, alpha)
        : nxui::Color(1.f, 1.f, 1.f, alpha);
    const nxui::Color secondaryText = lightMode
        ? nxui::Color(0.18f, 0.20f, 0.24f, 0.90f * alpha)
        : nxui::Color(0.92f, 0.94f, 0.98f, 0.90f * alpha);
    const nxui::Color mutedText = lightMode
        ? nxui::Color(0.31f, 0.34f, 0.40f, alpha)
        : nxui::Color(0.65f, 0.72f, 0.82f, alpha);
    const nxui::Color neutralBorder = lightMode
        ? nxui::Color(0.08f, 0.10f, 0.14f, 0.14f * alpha)
        : nxui::Color(1.f, 1.f, 1.f, 0.14f * alpha);
    nxui::Color cursorColor = m_theme
        ? m_theme->cursorNormal.withAlpha(alpha)
        : nxui::Color(0.12f, 0.76f, 0.98f, alpha);
    const bool panelFocused = !m_playlistOpen || m_playlistFocusParked;
    const nxui::Color accentA =
        (switchu::ui::highlight::gradientEnabled()
            ? switchu::ui::highlight::style().a : cursorColor).withAlpha(alpha);
    const nxui::Color accentB =
        (switchu::ui::highlight::gradientEnabled()
            ? switchu::ui::highlight::style().b : cursorColor).withAlpha(alpha);
    const nxui::Color accentMid =
        nxui::Color::lerp(accentA, accentB, 0.5f).withAlpha(alpha);
    const nxui::Color dangerColor(0.98f, 0.42f, 0.39f, alpha);

    nxui::Color cardFill = lightMode
        ? nxui::Color(1.f, 1.f, 1.f, 0.86f * alpha)
        : (m_theme
            ? m_theme->panelHighlight.withAlpha(0.08f * alpha)
            : nxui::Color(1.f, 1.f, 1.f, 0.07f * alpha));

    if (m_playlistAnim > 0.001f) {
        nxui::Rect pl = computePlaylistRect();
        ren.drawRoundedRect(pl, panelFill, switchu::ui::chrome::kRadiusPanel);
        ren.drawRoundedRectOutline(pl, neutralBorder,
                                   switchu::ui::chrome::kRadiusPanel, 1.2f);

        refreshCoverTexture(ren);
        if (m_coverFullscreenPending && m_coverTex.valid()) {
            m_coverFullscreenPending = false;
            m_playlistArtFocused = true;
            openCoverFullscreen();
        }

        float plx = pl.x + 16.f;
        if (m_smallFont) {
            ren.drawText(i18n.tr("quicksettings.playlist", "Playlist"),
                         {plx, pl.y + 14.f}, m_smallFont, primaryText,
                         switchu::ui::chrome::kTypeSection);
        }

        // Eye toggle stays visible even when cover art is hidden.
        if (m_coverTex.valid() || !m_coverBytes.empty()) {
            nxui::Rect eye = computePlaylistEyeRect();
            ren.drawRoundedRect(eye, cardFill,
                                switchu::ui::chrome::kRadiusControl);
            ren.drawRoundedRectOutline(eye,
                m_playlistEyeFocused ? cursorColor.withAlpha(0.95f * alpha) : neutralBorder,
                switchu::ui::chrome::kRadiusControl,
                m_playlistEyeFocused ? 1.6f : 1.f);
            const float ecx = eye.x + eye.width * 0.5f;
            const float ecy = eye.y + eye.height * 0.5f;
            const float er = 5.2f;
            drawArcStroke(ren, {ecx, ecy + 0.5f}, er + 1.4f, 200.f, 340.f, mutedText, 1.8f, 10);
            drawArcStroke(ren, {ecx, ecy - 0.5f}, er + 1.4f, 20.f, 160.f, mutedText, 1.8f, 10);
            ren.drawCircle({ecx, ecy}, 3.2f, mutedText);
            ren.drawCircle({ecx, ecy}, 1.35f, primaryText);
            if (!m_playlistArtVisible) {
                // Slash when art is hidden.
                ren.drawLine({eye.x + 6.f, eye.y + eye.height - 7.f},
                             {eye.x + eye.width - 6.f, eye.y + 7.f},
                             primaryText.withAlpha(0.9f * alpha), 2.f);
            }
        }

        if (m_coverTex.valid() && m_playlistArtVisible) {
            nxui::Rect art = computePlaylistArtRect();
            ren.drawRoundedRect(
                {art.x + 2.f, art.y + 3.f, art.width, art.height},
                nxui::Color(0.f, 0.f, 0.f, 0.28f * alpha),
                switchu::ui::chrome::kRadiusRow);
            ren.drawTextureRounded(&m_coverTex, art,
                                   switchu::ui::chrome::kRadiusRow,
                                   nxui::Color(1.f, 1.f, 1.f, alpha));
            const bool artFocused = m_playlistOpen && !m_playlistFocusParked
                && m_playlistArtFocused;
            ren.drawRoundedRectOutline(art,
                artFocused ? cursorColor.withAlpha(0.95f * alpha) : neutralBorder,
                switchu::ui::chrome::kRadiusRow,
                artFocused ? 1.6f : 1.f);
        }

        const int count = playlistVisibleCount();
        if (m_smallFont) {
            if (count == 0) {
                ren.drawText(i18n.tr("quicksettings.playlist_empty", "No tracks"),
                             {plx, pl.y + playlistHeaderHeight() + 8.f},
                             m_smallFont, mutedText,
                             switchu::ui::chrome::kTypeRow);
            } else {
                nxui::Rect list = computePlaylistListRect();
                const bool showHandle = playlistReorderAllowed();
                int firstRow = 0, lastRow = -1;
                playlistVisibleRowRange(count, list, m_playlistScrollY,
                                        firstRow, lastRow);
                ren.pushClipRect(list);
                for (int i = firstRow; i <= lastRow; ++i) {
                    nxui::Rect rowRect = computePlaylistRowRect(i);
                    if (rowRect.y + rowRect.height < list.y || rowRect.y > list.y + list.height)
                        continue;

                    const auto& prow = m_playlistRows[static_cast<size_t>(i)];
                    const bool focused = m_playlistOpen && !m_playlistFocusParked
                        && !m_playlistEyeFocused && !m_playlistArtFocused
                        && i == m_playlistFocus;
                    const bool reordering = showHandle && m_playlistReorderMode
                        && prow.kind == PlaylistRowKind::Track
                        && prow.trackIndex == m_playlistReorderCurrent;
                    const bool current = prow.kind == PlaylistRowKind::Track
                        && prow.trackIndex == m_music.currentIndex;
                    const bool folderHasCurrent = prow.kind == PlaylistRowKind::Folder
                        && m_music.currentIndex >= 0
                        && m_music.currentIndex < static_cast<int>(m_music.playlistAlbumFolders.size())
                        && m_music.playlistAlbumFolders[static_cast<size_t>(m_music.currentIndex)] == prow.folder;

                    if (reordering) {
                        rowRect.y -= 2.f;
                        ren.drawRoundedRect(
                            {rowRect.x + 2.f, rowRect.y + 3.f, rowRect.width, rowRect.height},
                            nxui::Color(0.f, 0.f, 0.f, 0.22f * alpha),
                            switchu::ui::chrome::kRadiusControl);
                        ren.drawRoundedRect(rowRect,
                                            cursorColor.withAlpha(0.32f * alpha),
                                            switchu::ui::chrome::kRadiusControl);
                        ren.drawRoundedRectOutline(rowRect,
                                                   cursorColor.withAlpha(0.85f * alpha),
                                                   switchu::ui::chrome::kRadiusControl,
                                                   1.4f);
                    } else if (focused || current || folderHasCurrent) {
                        nxui::Color rowFill = focused
                            ? cursorColor.withAlpha(0.22f * alpha)
                            : cardFill;
                        ren.drawRoundedRect(rowRect, rowFill,
                                            switchu::ui::chrome::kRadiusControl);
                    }

                    float contentX = rowRect.x + (prow.indented ? kPlaylistTreeIndent : 0.f);
                    if (showHandle) {
                        nxui::Rect handle = computePlaylistHandleRect(i);
                        if (reordering)
                            handle.y -= 2.f;
                        drawPlaylistHandle(ren, handle, (focused || reordering) ? primaryText : mutedText);
                        contentX = handle.x + handle.width;
                    }

                    // Thumbnail
                    nxui::Rect thumb = {
                        contentX + 2.f,
                        rowRect.y + (rowRect.height - kPlaylistThumbSize) * 0.5f,
                        kPlaylistThumbSize,
                        kPlaylistThumbSize
                    };
                    const std::vector<uint8_t>* artBytes = nullptr;
                    if (prow.kind == PlaylistRowKind::Folder) {
                        if (m_callbacks.onMusicQueryFolderCover)
                            artBytes = m_callbacks.onMusicQueryFolderCover(prow.folder);
                    } else {
                        if (m_callbacks.onMusicQueryTrackCover)
                            artBytes = m_callbacks.onMusicQueryTrackCover(prow.trackIndex);
                        if ((!artBytes || artBytes->empty()) && !prow.folder.empty()
                            && m_callbacks.onMusicQueryFolderCover)
                            artBytes = m_callbacks.onMusicQueryFolderCover(prow.folder);
                    }
                    const nxui::Texture* thumbTex =
                        playlistThumbTexture(ren, prow.artKey, artBytes);
                    ren.drawRoundedRect(thumb, cardFill,
                                        switchu::ui::chrome::kRadiusKeycap);
                    if (thumbTex)
                        ren.drawTextureRounded(thumbTex, thumb,
                                               switchu::ui::chrome::kRadiusKeycap,
                                               nxui::Color(1.f, 1.f, 1.f, alpha));
                    else if (prow.kind == PlaylistRowKind::Folder) {
                        // Simple folder glyph fallback.
                        ren.drawRoundedRect(
                            {thumb.x + 5.f, thumb.y + 8.f, thumb.width - 10.f, thumb.height - 12.f},
                            mutedText.withAlpha(0.35f * alpha), 3.f);
                    }

                    const std::string& label = prow.displayLabel;

                    nxui::Color textCol = (current || reordering || folderHasCurrent)
                        ? primaryText : secondaryText;
                    const float textScale = switchu::ui::chrome::kTypeRow;
                    const float textX = thumb.x + thumb.width + kPlaylistThumbGap;
                    const float textMaxW = rowRect.x + rowRect.width - textX - 6.f;
                    nxui::Vec2 fullSz = cachedTextSize(m_smallFont, label);
                    float ty = rowRect.y + (rowRect.height - fullSz.y * textScale) * 0.5f;
                    nxui::Rect textClip = {textX, rowRect.y, textMaxW, rowRect.height};

                    const bool marquee = (focused || reordering)
                        && fullSz.x * textScale > textMaxW + 1.f
                        && m_playlistMarqueeHold <= 0.f;

                    if (marquee) {
                        ren.pushClipRect(textClip);
                        const float cycle = fullSz.x * textScale + kMarqueeGapPx;
                        const float scroll = std::fmod(m_playlistMarqueeOffset, cycle);
                        ren.drawText(label, {textX - scroll, ty},
                                     m_smallFont, textCol, textScale);
                        ren.drawText(label, {textX - scroll + cycle, ty},
                                     m_smallFont, textCol, textScale);
                        ren.popClipRect();
                    } else {
                        std::string title = fittedText(m_smallFont, label, textMaxW, textScale);
                        ren.drawText(title, {textX, ty}, m_smallFont, textCol, textScale);
                    }
                }
                ren.popClipRect();
            }
        }
    }

    switchu::ui::chrome::drawPanelShadow(
        ren, panel, switchu::ui::chrome::kRadiusPanel, alpha);
    ren.drawRoundedRect(panel, panelFill,
                        switchu::ui::chrome::kRadiusPanel);
    ren.drawRoundedRect(panel, cursorColor.withAlpha((lightMode ? 0.018f : 0.035f) * alpha),
                        switchu::ui::chrome::kRadiusPanel);

    // Match the top sheen used by Settings and the other glass panels. It is
    // inset past the rounded corners so the wash never squares them off.
    const float sheenInset = switchu::ui::chrome::kRadiusPanel;
    const nxui::Color sheen = m_theme ? m_theme->panelHighlight
                                      : nxui::Color(1.f, 1.f, 1.f, 1.f);
    ren.drawGradientRect(
        {panel.x + sheenInset, panel.y + 1.f,
         std::max(0.f, panel.width - sheenInset * 2.f), 190.f},
        sheen.withAlpha((lightMode ? 0.045f : 0.060f) * alpha),
        nxui::Color(0.f, 0.f, 0.f, 0.f));

    nxui::Color borderColor = m_theme
        ? m_theme->panelBorder.withAlpha((lightMode ? 0.52f : 0.34f) * alpha)
        : nxui::Color(1.f, 1.f, 1.f, 0.24f * alpha);
    ren.drawRoundedRectOutline(panel, borderColor,
                               switchu::ui::chrome::kRadiusPanel, 1.3f);

    nxui::Color highlightColor = m_theme
        ? m_theme->panelHighlight.withAlpha((lightMode ? 0.34f : 0.10f) * alpha)
        : nxui::Color(1.f, 1.f, 1.f, 0.10f * alpha);
    ren.drawRoundedRectOutline(
        panel.shrunk(1.f), highlightColor,
        switchu::ui::chrome::nested(switchu::ui::chrome::kRadiusPanel, 1.f),
        1.0f);

    float cx = panel.x + 28.f;
    // Match slider / toggle / music card outer width (cx - 4, cw + 8).
    const float cardX = panel.x + 18.f;
    const float cardW = panel.width - 36.f;

    // Current-track cover for the now-playing strip (and playlist art).
    refreshCoverTexture(ren);

    ren.drawRoundedRect({panel.x + 18.f, panel.y + kTitleY + 3.f, 3.f, 20.f},
                        cursorColor.withAlpha(0.92f * alpha), 1.5f);
    if (m_font || m_smallFont) {
        std::string title = i18n.tr("quicksettings.title", "Quick Settings");
        nxui::Font* titleFont = m_font ? m_font : m_smallFont;
        ren.drawText(title, {cx, panel.y + kTitleY}, titleFont, primaryText,
                     switchu::ui::chrome::kTypeTitle);
    }
    ren.drawLine({panel.x + 18.f, panel.y + kTitleY + 30.f},
                 {panel.right() - 18.f, panel.y + kTitleY + 30.f},
                 neutralBorder.withAlpha(neutralBorder.a * 0.55f), 1.f);

    nxui::Rect statusCard = {cardX, panel.y + kStatusY, cardW, kStatusH};
    ren.drawRoundedRect(statusCard, cardFill,
                        switchu::ui::chrome::kRadiusCard);
    ren.drawRoundedRect(statusCard, cursorColor.withAlpha(0.03f * alpha),
                        switchu::ui::chrome::kRadiusCard);
    ren.drawRoundedRectOutline(statusCard, neutralBorder,
                               switchu::ui::chrome::kRadiusCard, 1.f);

    ren.drawLine({statusCard.x + cardW * 0.5f, statusCard.y + 10.f},
                 {statusCard.x + cardW * 0.5f, statusCard.y + kStatusH - 9.f},
                 neutralBorder.withAlpha(neutralBorder.a * 0.75f), 1.f);

    if (m_smallFont) {
        const float labelY = statusCard.y + 8.f;
        const float valueY = statusCard.y + 23.f;
        const float barY = statusCard.y + 47.f;
        const float barH = 4.f;
        const float halfW = cardW * 0.5f;
        const float leftX = statusCard.x + 12.f;
        const float leftRight = statusCard.x + halfW - 12.f;
        const float rightX = statusCard.x + halfW + 12.f;
        const float rightRight = statusCard.right() - 12.f;
        const float labelScale = switchu::ui::chrome::kTypeSection;
        const float valueScale = switchu::ui::chrome::kTypeTitle;
        const float pillScale = switchu::ui::chrome::kTypeSection;

        const auto drawPill = [&](float right, float y, const std::string& text,
                                  const nxui::Color& tint) {
            const nxui::Vec2 sz = cachedTextSize(m_smallFont, text);
            const float w = sz.x * pillScale + 12.f;
            const nxui::Rect pill = {right - w, y, w, 16.f};
            ren.drawRoundedRect(pill, tint.withAlpha(0.14f * alpha),
                                switchu::ui::chrome::kRadiusControl);
            ren.drawRoundedRectOutline(pill, tint.withAlpha(0.20f * alpha),
                                       switchu::ui::chrome::kRadiusControl, 1.f);
            ren.drawText(text, {pill.x + 6.f, pill.y + (pill.height - sz.y * pillScale) * 0.5f},
                         m_smallFont, tint.withAlpha(0.95f * alpha), pillScale);
        };
        const auto drawGauge = [&](float x, float width, float ratio, const nxui::Color& tint) {
            const nxui::Rect track = {x, barY, width, barH};
            ren.drawRoundedRect(track, lightMode
                ? nxui::Color(0.12f, 0.14f, 0.18f, 0.12f * alpha)
                : nxui::Color(0.f, 0.f, 0.f, 0.38f * alpha), barH * 0.5f);
            const float fillW = width * std::clamp(ratio, 0.f, 1.f);
            if (fillW > 0.5f)
                ren.drawRoundedRect({x, barY, fillW, barH}, tint.withAlpha(0.92f * alpha),
                                    barH * 0.5f);
        };

        const float batteryRatio = m_batteryPercent >= 0
            ? static_cast<float>(m_batteryPercent) / 100.f : 0.f;
        const nxui::Color batteryCol = m_batteryCharging
            ? nxui::Color(0.25f, 0.90f, 0.45f, alpha)
            : (batteryRatio <= 0.15f
                ? nxui::Color(0.98f, 0.42f, 0.39f, alpha)
                : (batteryRatio <= 0.30f
                    ? nxui::Color(0.95f, 0.75f, 0.20f, alpha)
                    : accentA));

        drawBatteryGlyph(ren, {leftX + 7.f, labelY + 5.f}, mutedText,
                         batteryRatio, 0.72f);
        ren.drawText(i18n.tr("quicksettings.battery", "BATTERY"),
                     {leftX + 19.f, labelY}, m_smallFont, mutedText, labelScale);

        char bBuf[32];
        if (m_batteryPercent >= 0)
            std::snprintf(bBuf, sizeof(bBuf), "%d%%", m_batteryPercent);
        else
            std::snprintf(bBuf, sizeof(bBuf), "--%%");
        ren.drawText(bBuf, {leftX, valueY}, m_smallFont, primaryText, valueScale);

        const std::string chgText = m_batteryCharging
            ? i18n.tr("quicksettings.charging", "Charging")
            : i18n.tr("quicksettings.discharging", "Discharging");
        drawPill(leftRight, labelY - 1.f, chgText,
                 m_batteryCharging ? nxui::Color(0.25f, 0.90f, 0.45f, alpha) : mutedText);
        drawGauge(leftX, halfW - 24.f, batteryRatio, batteryCol);

        float maxT = -1.f;
        if (m_hasSocTemp) maxT = std::max(maxT, m_socTemp);
        if (m_hasPcbTemp) maxT = std::max(maxT, m_pcbTemp);
        const bool warm = maxT >= 0.f && maxT > 65.f;
        const nxui::Color tempCol = warm
            ? nxui::Color(0.95f, 0.75f, 0.20f, alpha)
            : nxui::Color(0.20f, 0.85f, 0.50f, alpha);

        drawThermoGlyph(ren, {rightX + 5.f, labelY + 5.f}, mutedText, 0.72f);
        ren.drawText(i18n.tr("quicksettings.hardware_temp", "THERMALS"),
                     {rightX + 17.f, labelY}, m_smallFont, mutedText, labelScale);

        char tBuf[64];
        if (m_hasSocTemp || m_hasPcbTemp) {
            if (m_hasSocTemp && m_hasPcbTemp)
                std::snprintf(tBuf, sizeof(tBuf), "SoC: %.0f\u00B0C  PCB: %.0f\u00B0C", m_socTemp, m_pcbTemp);
            else if (m_hasSocTemp)
                std::snprintf(tBuf, sizeof(tBuf), "SoC: %.0f\u00B0C", m_socTemp);
            else
                std::snprintf(tBuf, sizeof(tBuf), "PCB: %.0f\u00B0C", m_pcbTemp);
        } else {
            std::snprintf(tBuf, sizeof(tBuf), "-- \u00B0C");
        }
        ren.drawText(tBuf, {rightX, valueY}, m_smallFont, primaryText, valueScale);

        const std::string badgeText = warm
            ? i18n.tr("quicksettings.temp_warm", "Warm")
            : i18n.tr("quicksettings.temp_optimal", "Optimal");
        drawPill(rightRight, labelY - 1.f, badgeText, tempCol);
        drawGauge(rightX, halfW - 24.f,
                  maxT >= 0.f ? (maxT - 30.f) / 50.f : 0.f, tempCol);
    }

    auto drawSlider = [&](ItemIndex idx, const std::string& label, float value,
                          const nxui::Color& fillColor) {
        nxui::Rect card = computeItemRect(idx);
        const bool focused = panelFocused && m_selectedItem == idx;
        ren.drawRoundedRect(card, cardFill,
                            switchu::ui::chrome::kRadiusCard);
        if (focused)
            ren.drawRoundedRect(card, cursorColor.withAlpha(0.05f * alpha),
                                switchu::ui::chrome::kRadiusCard);
        ren.drawRoundedRectOutline(card,
            focused ? cursorColor.withAlpha(0.55f * alpha) : neutralBorder,
            switchu::ui::chrome::kRadiusCard, focused ? 1.2f : 1.f);

        if (m_smallFont) {
            const nxui::Rect badge = {card.x + 10.f, card.y + 6.f, 22.f, 22.f};
            drawIconPlate(ren, badge, fillColor, alpha);
            const nxui::Vec2 iconCenter = {badge.x + badge.width * 0.5f,
                                           badge.y + badge.height * 0.5f};
            if (idx == ItemIndex::BgmVolume)
                drawNoteGlyph(ren, iconCenter, fillColor.withAlpha(alpha), 0.72f);
            else if (idx == ItemIndex::SfxVolume)
                drawSpeakerGlyph(ren, iconCenter, fillColor.withAlpha(alpha), 0.66f);
            else
                drawSunGlyph(ren, iconCenter, fillColor.withAlpha(alpha), 0.66f);

            char pBuf[16];
            std::snprintf(pBuf, sizeof(pBuf), "%d%%",
                          static_cast<int>(std::round(value * 100.f)));
            const float valueScale = switchu::ui::chrome::kTypeSection;
            const nxui::Vec2 psz = cachedTextSize(m_smallFont, pBuf);
            const float pillW = psz.x * valueScale + 14.f;
            const nxui::Rect pill = {card.right() - 10.f - pillW, card.y + 5.f,
                                     pillW, 20.f};
            ren.drawRoundedRect(pill, fillColor.withAlpha(0.16f * alpha),
                                switchu::ui::chrome::kRadiusControl);
            ren.drawRoundedRectOutline(pill, fillColor.withAlpha(0.24f * alpha),
                                       10.f, 1.f);
            ren.drawText(pBuf,
                         {pill.x + 7.f, pill.y + (pill.height - psz.y * valueScale) * 0.5f},
                         m_smallFont, primaryText, valueScale);

            const float labelX = badge.right() + 8.f;
            const float textMaxW = std::max(8.f, pill.x - labelX - 6.f);
            const std::string shown = fittedText(m_smallFont, label, textMaxW, 0.80f);
            ren.drawText(shown, {labelX, card.y + 8.f}, m_smallFont,
                         primaryText, 0.80f);
        }

        nxui::Rect track = computeSliderTrackRect(idx);
        ren.drawRoundedRect(track, lightMode
            ? nxui::Color(0.12f, 0.14f, 0.18f, 0.18f * alpha)
            : nxui::Color(0.04f, 0.06f, 0.09f, 0.78f * alpha), 7.f);
        ren.drawRoundedRectOutline(track,
            lightMode ? nxui::Color(0.f, 0.f, 0.f, 0.06f * alpha)
                      : nxui::Color(1.f, 1.f, 1.f, 0.05f * alpha), 7.f, 1.f);

        float fillW = std::clamp(track.width * value, 10.f, track.width);
        nxui::Rect fillRect = {track.x, track.y, fillW, track.height};
        ren.drawRoundedRect(fillRect, fillColor.withAlpha(0.95f * alpha),
                            switchu::ui::chrome::kRadiusPill);

        const float knobX = track.x + fillW;
        const float knobY = track.y + track.height * 0.5f;
        ren.drawCircle({knobX, knobY + 1.f}, 10.5f,
                       nxui::Color(0.f, 0.f, 0.f, (lightMode ? 0.12f : 0.24f) * alpha));
        ren.drawCircle({knobX, knobY}, 13.5f, fillColor.withAlpha(0.14f * alpha));
        ren.drawCircle({knobX, knobY}, 9.5f, nxui::Color(1.f, 1.f, 1.f, alpha));
    };

    {
        nxui::Rect musicCard = computeMusicCardRect();
        ren.drawRoundedRect(musicCard, cardFill,
                            switchu::ui::chrome::kRadiusCard);
        ren.drawRoundedRect(musicCard, cursorColor.withAlpha(0.035f * alpha),
                            switchu::ui::chrome::kRadiusCard);
        ren.drawRoundedRectOutline(musicCard, neutralBorder,
                                   switchu::ui::chrome::kRadiusCard, 1.f);

        const nxui::Rect transportRail = {
            musicCard.x + 8.f, musicCard.y + kMusicControlsY,
            musicCard.width - 16.f, kMusicControlsH
        };
        ren.drawRoundedRect(transportRail, lightMode
            ? nxui::Color(0.08f, 0.10f, 0.14f, 0.05f * alpha)
            : nxui::Color(0.f, 0.f, 0.f, 0.18f * alpha),
            switchu::ui::chrome::kRadiusRow);
        ren.drawRoundedRectOutline(transportRail,
            neutralBorder.withAlpha(neutralBorder.a * 0.70f),
            switchu::ui::chrome::kRadiusRow, 1.f);

        // Now-playing strip: playlist-row layout; highlight only when focused.
        {
            nxui::Rect npRow = computeNowPlayingRect();
            const bool npFocused = m_selectedItem == ItemIndex::MusicTransport
                && m_nowPlayingFocused
                && (!m_playlistOpen || m_playlistFocusParked);
            // YouTube Music can own playback while no local track is loaded,
            // so a named source counts as a track too.
            const bool hasTrack = (m_music.currentIndex >= 0 || !m_music.source.empty())
                && !m_music.nowPlaying.empty();
            const float srcScale = 0.62f;
            const float srcW = (!m_music.source.empty() && m_smallFont)
                ? cachedTextSize(m_smallFont, m_music.source).x * srcScale + 16.f
                : 0.f;
            if (npFocused) {
                ren.drawRoundedRect(npRow, cursorColor.withAlpha(0.18f * alpha),
                                    switchu::ui::chrome::kRadiusControl);
                ren.drawRoundedRectOutline(npRow,
                    cursorColor.withAlpha(0.48f * alpha), 10.f, 1.f);
            }

            nxui::Rect thumb = {
                npRow.x + 2.f,
                npRow.y + (npRow.height - kMusicNowPlayingThumbSize) * 0.5f,
                kMusicNowPlayingThumbSize,
                kMusicNowPlayingThumbSize
            };
            const std::vector<uint8_t>* artBytes = nullptr;
            std::string artKey;
            if (hasTrack && m_music.source.empty()) {
                artKey = "np:" + std::to_string(m_music.currentIndex);
                if (m_callbacks.onMusicQueryTrackCover)
                    artBytes = m_callbacks.onMusicQueryTrackCover(m_music.currentIndex);
                if ((!artBytes || artBytes->empty())
                    && m_music.currentIndex < static_cast<int>(m_music.playlistAlbumFolders.size())
                    && m_callbacks.onMusicQueryFolderCover) {
                    const std::string& folder =
                        m_music.playlistAlbumFolders[static_cast<size_t>(m_music.currentIndex)];
                    if (!folder.empty()) {
                        artKey = "npfolder:" + folder;
                        artBytes = m_callbacks.onMusicQueryFolderCover(folder);
                    }
                }
            }
            // Decode at player thumb size (cache key differs from playlist 28px thumbs).
            const nxui::Texture* thumbTex = nullptr;
            if (artBytes && !artBytes->empty()) {
                thumbTex = playlistThumbTexture(ren, artKey, artBytes);
            }
            if (!thumbTex && m_music.source.empty() && m_coverTex.valid())
                thumbTex = &m_coverTex;
            ren.drawRoundedRect({thumb.x + 1.f, thumb.y + 2.f, thumb.width, thumb.height},
                                nxui::Color(0.f, 0.f, 0.f, 0.18f * alpha), 10.f);
            ren.drawRoundedRect(thumb, cardFill, 10.f);
            if (thumbTex)
                ren.drawTextureRounded(thumbTex, thumb, 10.f,
                                       nxui::Color(1.f, 1.f, 1.f, alpha));
            ren.drawRoundedRectOutline(thumb,
                npFocused ? cursorColor.withAlpha(0.55f * alpha) : neutralBorder,
                10.f, 1.f);

            if (m_smallFont) {
                std::string np = m_music.nowPlaying.empty()
                    ? i18n.tr("quicksettings.music_idle", "Not playing")
                    : m_music.nowPlaying;
                const float textScale = 0.78f;
                const float textX = thumb.x + thumb.width + kMusicNowPlayingThumbGap;
                const float textMaxW = npRow.x + npRow.width - textX
                    - (srcW > 0.f ? srcW + 8.f
                                  : (m_music.playing && hasTrack ? 26.f : 6.f));
                nxui::Vec2 fullSz = cachedTextSize(m_smallFont, np);
                float ty = npRow.y + (npRow.height - fullSz.y * textScale) * 0.5f;
                nxui::Rect textClip = {textX, npRow.y, textMaxW, npRow.height};
                const bool marquee = npFocused
                    && fullSz.x * textScale > textMaxW + 1.f
                    && m_nowPlayingMarqueeHold <= 0.f;
                if (marquee) {
                    ren.pushClipRect(textClip);
                    const float cycle = fullSz.x * textScale + kMarqueeGapPx;
                    const float scroll = std::fmod(m_nowPlayingMarqueeOffset, cycle);
                    ren.drawText(np, {textX - scroll, ty},
                                 m_smallFont, primaryText, textScale);
                    ren.drawText(np, {textX - scroll + cycle, ty},
                                 m_smallFont, primaryText, textScale);
                    ren.popClipRect();
                } else {
                    std::string title = fittedText(m_smallFont, np, textMaxW, textScale);
                    ren.drawText(title, {textX, ty}, m_smallFont, primaryText, textScale);
                }
            }
            if (srcW > 0.f) {
                const nxui::Rect chip = {npRow.x + npRow.width - srcW - 4.f,
                                         npRow.y + (npRow.height - 20.f) * 0.5f,
                                         srcW, 20.f};
                ren.drawRoundedRect(chip, accentA.withAlpha(0.16f * alpha),
                                    chip.height * 0.5f);
                const nxui::Vec2 ssz = cachedTextSize(m_smallFont, m_music.source);
                ren.drawText(m_music.source,
                             {chip.x + 8.f,
                              chip.y + (chip.height - ssz.y * srcScale) * 0.5f},
                             m_smallFont, accentA, srcScale);
            } else if (m_music.playing && hasTrack) {
                drawEqualizer(ren, {npRow.x + npRow.width - 20.f,
                                    npRow.y + npRow.height * 0.5f},
                              accentA, m_uiTime);
            }
        }

        for (int i = 0; i < static_cast<int>(MusicControl::Count); ++i) {
            auto ctrl = static_cast<MusicControl>(i);
            nxui::Rect btn = computeMusicControlRect(ctrl);
            const bool focused = (m_selectedItem == ItemIndex::MusicTransport
                && !m_nowPlayingFocused
                && m_selectedMusicControl == ctrl
                && (!m_playlistOpen || m_playlistFocusParked));
            const bool activeMode =
                (ctrl == MusicControl::Shuffle && m_music.shuffle)
                || (ctrl == MusicControl::Repeat && m_music.repeat != MusicRepeatMode::Off)
                || (ctrl == MusicControl::Playlist && m_playlistOpen)
                || (ctrl == MusicControl::PlayPause && m_music.playing);

            const nxui::Rect shape = btn.shrunk(3.f);
            const nxui::Color buttonFill = focused
                ? cursorColor.withAlpha(0.18f * alpha)
                : (activeMode ? accentA.withAlpha(0.10f * alpha)
                              : nxui::Color(0.f, 0.f, 0.f, 0.f));
            if (buttonFill.a > 0.001f)
                ren.drawRoundedRect(shape, buttonFill, 11.f);
            if (focused)
                ren.drawRoundedRectOutline(shape,
                    cursorColor.withAlpha(0.80f * alpha), 11.f, 1.4f);

            nxui::Color iconCol = activeMode ? accentA.withAlpha(alpha)
                : (focused ? primaryText : mutedText);
            drawMusicControlIcon(ren, ctrl, m_music, btn, iconCol);
        }

        // Progress / scrub bar between transport and volume.
        {
            nxui::Rect track = computeProgressTrackRect();
            const bool focused = (m_selectedItem == ItemIndex::MusicProgress
                && (!m_playlistOpen || m_playlistFocusParked));
            const float radius = track.height * 0.5f;

            if (m_smallFont) {
                std::string left = formatTrackTime(m_music.positionSeconds);
                std::string right = m_music.durationSeconds > 0.05f
                    ? formatTrackTime(m_music.durationSeconds)
                    : "--:--";
                // Same side inset + dim as Music (BGM) title / percent.
                const float labelY = musicCard.y + kMusicProgressLabelY;
                const float leftX = musicCard.x + kMusicCardLabelSidePad;
                ren.drawText(left, {leftX, labelY}, m_smallFont, secondaryText, kSliderLabelScale);
                nxui::Vec2 rsz = cachedTextSize(m_smallFont, right);
                ren.drawText(right,
                             {musicCard.x + musicCard.width - kMusicCardLabelSidePad
                                  - rsz.x * kSliderLabelScale,
                              labelY},
                             m_smallFont, secondaryText, kSliderLabelScale);
            }

            ren.drawRoundedRect(track, lightMode
                ? nxui::Color(0.12f, 0.14f, 0.18f, 0.18f * alpha)
                : nxui::Color(0.05f, 0.08f, 0.12f, 0.75f * alpha), radius);
            float progress = 0.f;
            if (m_music.durationSeconds > 0.05f)
                progress = std::clamp(m_music.positionSeconds / m_music.durationSeconds, 0.f, 1.f);
            float fillW = std::max(progress > 0.f ? 8.f : 0.f, track.width * progress);
            if (fillW > 0.f) {
                ren.drawRoundedRect({track.x, track.y, fillW, track.height},
                                   accentA.withAlpha(0.92f * alpha), radius);
            }
            if (m_music.durationSeconds > 0.05f) {
                const float knobX = track.x + fillW;
                const float knobY = track.y + track.height * 0.5f;
                ren.drawCircle({knobX, knobY + 1.f}, focused ? 10.5f : 9.5f,
                               nxui::Color(0.f, 0.f, 0.f,
                                           (lightMode ? 0.12f : 0.24f) * alpha));
                ren.drawCircle({knobX, knobY}, focused ? 14.f : 13.f,
                               accentA.withAlpha(0.14f * alpha));
                ren.drawCircle({knobX, knobY}, focused ? 10.5f : 9.5f,
                               nxui::Color(1.f, 1.f, 1.f, alpha));
            }
            if (focused)
                ren.drawRoundedRectOutline(
                    {track.x - 4.f, track.y - 6.f, track.width + 8.f, track.height + 12.f},
                    cursorColor.withAlpha(0.7f * alpha), 8.f, 1.4f);
        }
    }

    drawSlider(ItemIndex::BgmVolume, i18n.tr("quicksettings.bgm_volume", "Music (BGM)"),
               m_bgmVolume, accentA);

    drawSlider(ItemIndex::SfxVolume, i18n.tr("quicksettings.sfx_volume", "Sound Effects"),
               m_sfxVolume, accentB);

    drawSlider(ItemIndex::Brightness, i18n.tr("quicksettings.brightness", "Brightness"),
               m_brightness, accentMid);

    auto drawToggle = [&](ItemIndex idx, const std::string& label, bool enabled,
                          bool compact = false, bool locked = false) {
        nxui::Rect card = computeItemRect(idx);
        const bool focused = panelFocused && m_selectedItem == idx;
        const float cardAlpha = locked ? 0.72f : 1.f;
        ren.drawRoundedRect(card, cardFill.withAlpha(cardFill.a * cardAlpha), 16.f);
        if (enabled)
            ren.drawRoundedRect(card, accentA.withAlpha(0.04f * alpha), 16.f);
        if (focused)
            ren.drawRoundedRect(card, cursorColor.withAlpha(0.05f * alpha), 16.f);
        ren.drawRoundedRectOutline(card,
            focused ? cursorColor.withAlpha(0.55f * alpha)
                    : neutralBorder.withAlpha(neutralBorder.a * cardAlpha),
            16.f, focused ? 1.2f : 1.f);

        // Compact pills need room for "OFF" + knob (48 clipped the label).
        const float pillW = compact ? 58.f : 56.f;
        const float pillH = 28.f;
        const float pillPad = compact ? 6.f : 12.f;
        nxui::Rect pill = {card.x + card.width - pillW - pillPad,
                           card.y + (card.height - pillH) * 0.5f, pillW, pillH};

        const nxui::Color labelCol = locked ? mutedText : primaryText;
        const nxui::Color tint = enabled ? accentA.withAlpha(alpha) : mutedText;
        const nxui::Rect badge = {card.x + 10.f,
                                  card.y + (card.height - 24.f) * 0.5f, 24.f, 24.f};
        drawIconPlate(ren, badge, tint, alpha);

        float textX = badge.right() + 8.f;
        if (idx == ItemIndex::Wifi || idx == ItemIndex::AirplaneMode) {
            ensureToggleIcons(ren);
            const nxui::Vec2 iconCenter = {badge.x + badge.width * 0.5f,
                                           badge.y + badge.height * 0.5f};
            bool drew = false;
            if (idx == ItemIndex::AirplaneMode)
                drew = drawToggleGlyph(ren, idx, iconCenter, tint, 17.f);
            if (!drew) {
                if (idx == ItemIndex::Wifi) {
                    drawWifiIcon(ren, iconCenter, tint, 0.64f);
                } else {
                    drawAirplaneIcon(ren, iconCenter, tint, 0.64f);
                }
            }
        }
        if (m_smallFont) {
            const float textScale = switchu::ui::chrome::kTypeRow;
            const float textMaxW = std::max(8.f, pill.x - textX - 6.f);
            std::string shown = fittedText(m_smallFont, label, textMaxW, textScale);
            float ty = card.y + (card.height
                - cachedTextSize(m_smallFont, shown).y * textScale) * 0.5f;
            ren.drawText(shown, {textX, ty}, m_smallFont, labelCol, textScale);
        }

        if (enabled)
            ren.drawRoundedRect(pill.expanded(2.f),
                                cursorColor.withAlpha(0.10f * alpha), pillH * 0.5f + 2.f);
        const nxui::Color pillBg = enabled
            ? cursorColor.withAlpha((locked ? 0.70f : 0.90f) * alpha)
            : (lightMode
                ? nxui::Color(0.32f, 0.35f, 0.41f, 0.18f * alpha)
                : nxui::Color(1.f, 1.f, 1.f, 0.16f * alpha));
        ren.drawRoundedRect(pill, pillBg, pillH * 0.5f);

        const float knobX = enabled
            ? (pill.x + pill.width - pillH * 0.5f) : (pill.x + pillH * 0.5f);
        ren.drawCircle({knobX, pill.y + pillH * 0.5f + 1.f}, pillH * 0.40f,
                       nxui::Color(0.f, 0.f, 0.f, 0.16f * alpha));
        ren.drawCircle({knobX, pill.y + pillH * 0.5f}, pillH * 0.40f,
                       nxui::Color(1.f, 1.f, 1.f, alpha));

        if (m_smallFont) {
            std::string stateStr = enabled
                ? i18n.tr("quicksettings.on", "ON")
                : i18n.tr("quicksettings.off", "OFF");
            nxui::Vec2 ssz = cachedTextSize(m_smallFont, stateStr);
            const float stateScale = switchu::ui::chrome::kTypeSection;
            float stx = enabled ? (pill.x + 7.f)
                                : (pill.x + pill.width - ssz.x * stateScale - 7.f);
            ren.drawText(stateStr,
                         {stx, pill.y + (pillH - ssz.y * stateScale) * 0.5f},
                         m_smallFont,
                         enabled
                            ? nxui::Color(1.f, 1.f, 1.f, 0.95f * alpha)
                            : (lightMode
                                ? nxui::Color(0.06f, 0.07f, 0.09f, 0.82f * alpha)
                                : nxui::Color(0.92f, 0.94f, 0.98f, 0.82f * alpha)),
                         stateScale);
        }
    };

    drawToggle(ItemIndex::AirplaneMode,
               i18n.tr("quicksettings.airplane_mode_short", "Airplane"),
               m_airplaneMode, true);

    drawToggle(ItemIndex::Wifi, i18n.tr("quicksettings.wifi", "Wi-Fi"),
               m_wifiEnabled, true);

    const int powerCount = powerButtonSlotCount();
    if (powerCount > 0) {
        const nxui::Rect group = {panel.x + 18.f, panel.y + kPowerBtnY,
                                 panel.width - 36.f, kPowerBtnH};
        ren.drawRoundedRect(group, cardFill.withAlpha(cardFill.a * 0.62f),
                            switchu::ui::chrome::kRadiusCard);
        ren.drawRoundedRectOutline(group,
            neutralBorder.withAlpha(neutralBorder.a * 0.80f),
            switchu::ui::chrome::kRadiusCard, 1.f);
        ren.drawLine({group.x + 12.f, group.y + 1.f},
                     {group.right() - 12.f, group.y + 1.f},
                     lightMode
                        ? nxui::Color(1.f, 1.f, 1.f, 0.52f * alpha)
                        : nxui::Color(1.f, 1.f, 1.f, 0.16f * alpha), 1.f);
        for (int i = 1; i < powerCount; ++i) {
            const nxui::Rect next = computePowerButtonRect(powerButtonAtSlot(i));
            ren.drawLine({next.x - kPowerBtnGap * 0.5f, group.y + 10.f},
                         {next.x - kPowerBtnGap * 0.5f, group.bottom() - 10.f},
                         neutralBorder.withAlpha(neutralBorder.a * 0.55f), 1.f);
        }
    }

    auto drawPowerBtn = [&](PowerAction pa, const std::string& label) {
        nxui::Rect btn = computePowerButtonRect(pa);
        const bool focused = panelFocused
            && m_selectedItem == ItemIndex::PowerActions && m_selectedPower == pa;
        const bool danger = pa == PowerAction::Shutdown;
        const nxui::Color actionColor = danger ? dangerColor : cursorColor;
        const nxui::Rect shape = btn.shrunk(2.f);

        if (focused) {
            ren.drawRoundedRect(shape, actionColor.withAlpha((danger ? 0.10f : 0.12f) * alpha),
                                12.f);
            ren.drawRoundedRectOutline(shape,
                actionColor.withAlpha(0.90f * alpha), 12.f, 1.4f);
        }

        if (m_smallFont) {
            nxui::Vec2 lsz = cachedTextSize(m_smallFont, label);
            nxui::Color textColor = focused
                ? primaryText
                : (danger ? dangerColor.withAlpha(0.95f * alpha) : secondaryText);
            // Shared metrics so Sleep / Reboot / Power Off read as one family.
            const float textScale = kPowerTextScale;
            const float iconGap = kPowerIconGap;

            if (pa == PowerAction::Sleep) {
                const float iconSlot = 18.f;
                float totalW = iconSlot + iconGap + lsz.x * textScale;
                float curXBtn = btn.x + (btn.width - totalW) * 0.5f;
                drawMoonIcon(ren, {curXBtn + iconSlot * 0.5f, btn.y + btn.height * 0.5f},
                              textColor, kPowerMoonScale);
                float ty = btn.y + (btn.height - lsz.y * textScale) * 0.5f;
                ren.drawText(label, {curXBtn + iconSlot + iconGap, ty}, m_smallFont,
                             textColor, textScale);
            } else if (pa == PowerAction::Lock) {
                // Compact padlock so the 4-wide power row stays readable.
                const float iconSlot = 16.f;
                float totalW = iconSlot + iconGap + lsz.x * textScale;
                float curXBtn = btn.x + (btn.width - totalW) * 0.5f;
                const float cx = curXBtn + iconSlot * 0.5f;
                const float cy = btn.y + btn.height * 0.5f;
                ren.drawRoundedRect({cx - 5.5f, cy - 1.5f, 11.f, 9.f}, textColor, 2.2f);
                ren.drawRoundedRectOutline({cx - 4.f, cy - 8.f, 8.f, 8.f}, textColor, 3.5f, 1.6f);
                float ty = btn.y + (btn.height - lsz.y * textScale) * 0.5f;
                ren.drawText(label, {curXBtn + iconSlot + iconGap, ty}, m_smallFont,
                             textColor, textScale);
            } else {
                std::string iconGlyph = (pa == PowerAction::Reboot)
                    ? utf8Codepoint(0xE08F) : utf8Codepoint(0xE0B8);
                nxui::Font* fIcon = m_iconFont ? m_iconFont : m_smallFont;
                nxui::Vec2 isz = fIcon
                    ? cachedTextSize(fIcon, iconGlyph) : nxui::Vec2{18.f, 18.f};
                float actualIconW = isz.x * kPowerIconScale;
                float totalW = actualIconW + iconGap + lsz.x * textScale;
                float curXBtn = btn.x + (btn.width - totalW) * 0.5f;

                if (fIcon) {
                    float iy = btn.y + (btn.height - isz.y * kPowerIconScale) * 0.5f;
                    ren.drawText(iconGlyph, {curXBtn, iy}, fIcon, textColor, kPowerIconScale);
                }
                float ty = btn.y + (btn.height - lsz.y * textScale) * 0.5f;
                ren.drawText(label, {curXBtn + actualIconW + iconGap, ty}, m_smallFont,
                             textColor, textScale);
            }
        }
    };

    if (m_lockScreenEnabled)
        drawPowerBtn(PowerAction::Lock, i18n.tr("quicksettings.lock", "Lock"));
    drawPowerBtn(PowerAction::Sleep, i18n.tr("quicksettings.sleep", "Sleep"));
    drawPowerBtn(PowerAction::Reboot, i18n.tr("quicksettings.reboot", "Reboot"));
    drawPowerBtn(PowerAction::Shutdown, i18n.tr("quicksettings.off", "Off"));

    // Clip playlist-row cursor to the list viewport so it cannot paint over
    // cover art or below the playlist panel during touch scroll/reorder.
    const bool clipPlaylistCursor = m_playlistOpen && !m_playlistFocusParked
        && !m_playlistEyeFocused && !m_playlistArtFocused
        && !m_coverFullscreen && m_playlistAnim > 0.01f
        && !m_music.playlistTitles.empty();
    if (clipPlaylistCursor)
        ren.pushClipRect(computePlaylistListRect());
    if (!m_coverFullscreen)
        m_cursor.render(ren);
    if (clipPlaylistCursor)
        ren.popClipRect();

    if (m_coverFullscreen && m_coverTex.valid()) {
        // Logical canvas (720×1280 portrait / 1280×720 landscape) — not FB size.
        const float sw = ren.layoutWidth() > 1.f ? ren.layoutWidth() : m_canvasW;
        const float sh = ren.layoutHeight() > 1.f ? ren.layoutHeight() : m_canvasH;
        const float tw = static_cast<float>(std::max(1, m_coverTex.width()));
        const float th = static_cast<float>(std::max(1, m_coverTex.height()));
        const bool canBlur = ren.gpu().offscreenReady();
        constexpr int kCoverFsBlurTarget = 2; // shared leave-frame slot; unused while cover FS is up
        const bool portraitFs = sh > sw + 0.5f;

        // Bandcamp-style: blur cover once into offscreen cache, then reuse every frame.
        if (canBlur) {
            if (!m_coverFsBlurCached) {
                const float fillScale = std::max(sw / tw, sh / th);
                const float fw = tw * fillScale;
                const float fh = th * fillScale;
                ren.drawTexture(&m_coverTex,
                                {(sw - fw) * 0.5f, (sh - fh) * 0.5f, fw, fh},
                                nxui::Color(1.f, 1.f, 1.f, 1.f));
                ren.captureToOffscreen(false);
                ren.applyBlur(2.2f, 2);
                ren.copyOffscreen(0, kCoverFsBlurTarget);
                m_coverFsBlurCached = true;
            }
            // Portrait: map the FB-sized blur capture through the projection
            // (same helper leave-splash / folder frost use). Landscape can
            // stretch the half-res capture across the logical screen directly.
            if (portraitFs)
                ren.drawOffscreenFramebufferCover(
                    kCoverFsBlurTarget, nxui::Color(1.f, 1.f, 1.f, alpha));
            else
                ren.drawOffscreen(kCoverFsBlurTarget, {0.f, 0.f, sw, sh},
                                  nxui::Color(1.f, 1.f, 1.f, alpha));
            ren.drawRect({0.f, 0.f, sw, sh},
                         nxui::Color(0.f, 0.f, 0.f, 0.22f * alpha));
        } else {
            ren.drawRect({0.f, 0.f, sw, sh},
                         nxui::Color(0.f, 0.f, 0.f, 0.72f * alpha));
        }

        // Theme HOME background over the letterbox (blur shows through the
        // bars; the sharp cover below covers the center).
        if (m_callbacks.onRenderMenuBackground)
            m_callbacks.onRenderMenuBackground(ren, alpha);

        // Sharp cover: landscape fits (letterbox); portrait covers the tall
        // canvas so album art fills the Flip-Grip view.
        {
            const float fitScale = portraitFs
                ? std::max(sw / tw, sh / th)
                : std::min(sw / tw, sh / th);
            const float dw = tw * fitScale;
            const float dh = th * fitScale;
            ren.pushClipRect({0.f, 0.f, sw, sh});
            ren.drawTexture(&m_coverTex,
                            {(sw - dw) * 0.5f, (sh - dh) * 0.5f, dw, dh},
                            nxui::Color(1.f, 1.f, 1.f, alpha));
            ren.popClipRect();
        }

        // Fullscreen playlist sheet — solid slide (no per-frame blur; that was the hitch).
        if (m_coverFsPlaylistAnim > 0.001f) {
            constexpr float kFsPlRadius = 18.f;
            nxui::Rect fsPl = computeCoverFsPlaylistRect();
            nxui::Rect fsCard = computeCoverFsCardRect();
            // Only paint the portion emerging above the player card.
            const float visibleH = std::max(0.f, fsCard.y + 18.f - fsPl.y);
            if (visibleH > 2.f) {
            ren.pushClipRect({fsPl.x, fsPl.y, fsPl.width, visibleH});

            nxui::Color plFill = lightMode
                ? nxui::Color(0.94f, 0.95f, 0.98f, 0.94f * alpha)
                : (m_theme
                    ? m_theme->panelBase.withAlpha(0.90f * alpha)
                    : nxui::Color(0.07f, 0.09f, 0.13f, 0.92f * alpha));
            ren.drawRoundedRect(fsPl, plFill, kFsPlRadius);
            ren.drawRoundedRectOutline(fsPl,
                lightMode
                    ? nxui::Color(1.f, 1.f, 1.f, 0.50f * alpha)
                    : nxui::Color(1.f, 1.f, 1.f, 0.30f * alpha),
                kFsPlRadius, 1.2f);

            if (m_smallFont) {
                std::string plTitle = i18n.tr("quicksettings.playlist", "Playlist");
                ren.drawText(plTitle, {fsPl.x + 16.f, fsPl.y + 12.f},
                             m_smallFont, primaryText, 0.78f);
            }

            const int count = playlistVisibleCount();
            nxui::Rect list = computeCoverFsPlaylistListRect();
            if (count == 0) {
                if (m_smallFont) {
                    ren.drawText(i18n.tr("quicksettings.playlist_empty", "No tracks"),
                                 {list.x + 4.f, list.y + 8.f}, m_smallFont, mutedText, 0.78f);
                }
            } else {
                int firstRow = 0, lastRow = -1;
                playlistVisibleRowRange(count, list, m_playlistScrollY,
                                        firstRow, lastRow);
                ren.pushClipRect(list);
                for (int i = firstRow; i <= lastRow; ++i) {
                    nxui::Rect rowRect = computePlaylistRowRect(i);
                    if (rowRect.y + rowRect.height < list.y || rowRect.y > list.y + list.height)
                        continue;
                    if (rowRect.y > fsCard.y)
                        continue;
                    if (i >= static_cast<int>(m_playlistRows.size()))
                        continue;
                    const auto& prow = m_playlistRows[static_cast<size_t>(i)];
                    const bool focused = m_coverFsPlaylistFocused && i == m_playlistFocus;
                    const bool current = prow.kind == PlaylistRowKind::Track
                        && prow.trackIndex == m_music.currentIndex;
                    const bool folderHasCurrent = prow.kind == PlaylistRowKind::Folder
                        && m_music.currentIndex >= 0
                        && m_music.currentIndex < static_cast<int>(m_music.playlistAlbumFolders.size())
                        && m_music.playlistAlbumFolders[static_cast<size_t>(m_music.currentIndex)] == prow.folder;
                    if (focused || current || folderHasCurrent) {
                        ren.drawRoundedRect(rowRect,
                            focused ? cursorColor.withAlpha(0.22f * alpha) : cardFill, 10.f);
                    }
                    if (focused)
                        ren.drawRoundedRectOutline(rowRect, cursorColor.withAlpha(0.85f * alpha), 10.f, 1.4f);

                    float contentX = rowRect.x + (prow.indented ? kPlaylistTreeIndent : 0.f) + 4.f;
                    nxui::Rect thumb = {
                        contentX,
                        rowRect.y + (rowRect.height - kPlaylistThumbSize) * 0.5f,
                        kPlaylistThumbSize,
                        kPlaylistThumbSize
                    };
                    const std::vector<uint8_t>* artBytes = nullptr;
                    if (prow.kind == PlaylistRowKind::Folder) {
                        if (m_callbacks.onMusicQueryFolderCover)
                            artBytes = m_callbacks.onMusicQueryFolderCover(prow.folder);
                    } else {
                        if (m_callbacks.onMusicQueryTrackCover)
                            artBytes = m_callbacks.onMusicQueryTrackCover(prow.trackIndex);
                        if ((!artBytes || artBytes->empty()) && !prow.folder.empty()
                            && m_callbacks.onMusicQueryFolderCover)
                            artBytes = m_callbacks.onMusicQueryFolderCover(prow.folder);
                    }
                    const nxui::Texture* thumbTex =
                        playlistThumbTexture(ren, prow.artKey, artBytes);
                    ren.drawRoundedRect(thumb, cardFill,
                                        switchu::ui::chrome::kRadiusKeycap);
                    if (thumbTex)
                        ren.drawTextureRounded(thumbTex, thumb,
                                               switchu::ui::chrome::kRadiusKeycap,
                                               nxui::Color(1.f, 1.f, 1.f, alpha));

                    const std::string& label = prow.displayLabel;

                    nxui::Color textCol = (current || focused || folderHasCurrent)
                        ? primaryText : secondaryText;
                    const float textScale = switchu::ui::chrome::kTypeRow;
                    const float textX = thumb.x + thumb.width + kPlaylistThumbGap;
                    const float textMaxW = rowRect.x + rowRect.width - textX - 8.f;
                    if (m_smallFont) {
                        nxui::Vec2 fullSz = cachedTextSize(m_smallFont, label);
                        float ty = rowRect.y + (rowRect.height - fullSz.y * textScale) * 0.5f;
                        std::string shown = fittedText(m_smallFont, label, textMaxW, textScale);
                        if (focused && fullSz.x * textScale > textMaxW + 1.f
                            && m_playlistMarqueeHold <= 0.f) {
                            ren.pushClipRect({textX, rowRect.y, textMaxW, rowRect.height});
                            ren.drawText(label, {textX - m_playlistMarqueeOffset, ty},
                                         m_smallFont, textCol, textScale);
                            ren.drawText(label,
                                         {textX - m_playlistMarqueeOffset + fullSz.x * textScale
                                              + kMarqueeGapPx, ty},
                                         m_smallFont, textCol, textScale);
                            ren.popClipRect();
                        } else {
                            ren.drawText(shown, {textX, ty}, m_smallFont, textCol, textScale);
                        }
                    }
                }
                ren.popClipRect();
            }
            ren.popClipRect();
            } // visibleH
        }

        // Player card is a flat tinted plate. The frosted cover sample it used
        // to composite was the last liquid-glass surface in the menu.
        constexpr float kFsCardRadius = 18.f;
        nxui::Rect fsCard = computeCoverFsCardRect();
        nxui::Color fsFill = lightMode
            ? nxui::Color(0.97f, 0.98f, 1.f, 0.52f * alpha)
            : (m_theme
                ? m_theme->panelBase.withAlpha(0.50f * alpha)
                : nxui::Color(0.08f, 0.10f, 0.14f, 0.52f * alpha));
        ren.drawRoundedRect(fsCard, fsFill, kFsCardRadius);
        ren.drawRoundedRectOutline(fsCard,
            lightMode
                ? nxui::Color(1.f, 1.f, 1.f, 0.42f * alpha)
                : nxui::Color(1.f, 1.f, 1.f, 0.28f * alpha),
            kFsCardRadius, 1.2f);
        ren.drawRoundedRectOutline(fsCard.shrunk(1.f),
            nxui::Color(1.f, 1.f, 1.f, 0.12f * alpha),
            std::max(0.f, kFsCardRadius - 1.f), 1.f);

        if (m_font || m_smallFont) {
            nxui::Font* titleFont = m_font ? m_font : m_smallFont;
            const float titleScale = m_font ? 0.78f : kCoverFsTitleScale;
            std::string np = m_music.nowPlaying.empty()
                ? i18n.tr("quicksettings.music_idle", "Not playing")
                : m_music.nowPlaying;
            np = fittedText(titleFont, np, fsCard.width - 36.f, titleScale);
            nxui::Vec2 tsz = cachedTextSize(titleFont, np);
            ren.drawText(np,
                         {fsCard.x + (fsCard.width - tsz.x * titleScale) * 0.5f,
                          fsCard.y + 11.f},
                         titleFont, primaryText, titleScale);
        }

        for (int i = 0; i < kCoverFsControlCount; ++i) {
            auto ctrl = static_cast<MusicControl>(i);
            nxui::Rect btn = computeCoverFsControlRect(ctrl);
            const bool focused = (m_selectedItem == ItemIndex::MusicTransport
                && m_selectedMusicControl == ctrl
                && !m_coverFsPlaylistFocused);
            const bool activeMode =
                (ctrl == MusicControl::Shuffle && m_music.shuffle)
                || (ctrl == MusicControl::Repeat && m_music.repeat != MusicRepeatMode::Off)
                || (ctrl == MusicControl::Playlist && m_coverFsPlaylistOpen)
                || (ctrl == MusicControl::PlayPause && m_music.playing);

            nxui::Color glassBase = lightMode
                ? nxui::Color(1.f, 1.f, 1.f, 0.42f)
                : nxui::Color(1.f, 1.f, 1.f, 0.16f);
            if (activeMode && !focused)
                glassBase = cursorColor.withAlpha(lightMode ? 0.28f : 0.32f);
            nxui::Color glassBorder = focused
                ? cursorColor.withAlpha(0.95f * alpha)
                : nxui::Color(1.f, 1.f, 1.f, (lightMode ? 0.32f : 0.24f) * alpha);
            nxui::Color glassHighlight = nxui::Color(1.f, 1.f, 1.f, 0.32f * alpha);

            ren.drawFrostedInset(btn, glassBase.withAlpha(glassBase.a * alpha),
                                 glassBorder, glassHighlight, 12.f, 1.f);
            if (focused)
                ren.drawRoundedRectOutline(btn, cursorColor.withAlpha(0.9f * alpha), 12.f, 1.6f);

            nxui::Color iconCol = focused ? primaryText
                : (activeMode ? primaryText : mutedText);
            if (ctrl == MusicControl::Shuffle && m_music.shuffle)
                iconCol = cursorColor;
            if (ctrl == MusicControl::Repeat && m_music.repeat != MusicRepeatMode::Off)
                iconCol = cursorColor;
            drawMusicControlIcon(ren, ctrl, m_music, btn, iconCol.withAlpha(alpha));
        }

        {
            nxui::Rect track = computeCoverFsProgressTrackRect();
            const bool focused = (m_selectedItem == ItemIndex::MusicProgress
                && !m_coverFsPlaylistFocused);
            const float radius = track.height * 0.5f;

            if (m_smallFont) {
                std::string left = formatTrackTime(m_music.positionSeconds);
                std::string right = m_music.durationSeconds > 0.05f
                    ? formatTrackTime(m_music.durationSeconds)
                    : "--:--";
                const float labelY = fsCard.y + kCoverFsProgressLabelY;
                ren.drawText(left, {fsCard.x + 18.f, labelY},
                             m_smallFont, secondaryText, kSliderLabelScale);
                nxui::Vec2 rsz = cachedTextSize(m_smallFont, right);
                ren.drawText(right,
                             {fsCard.x + fsCard.width - 18.f - rsz.x * kSliderLabelScale, labelY},
                             m_smallFont, secondaryText, kSliderLabelScale);
            }

            ren.drawRoundedRect(track,
                nxui::Color(0.f, 0.f, 0.f, (lightMode ? 0.28f : 0.50f) * alpha), radius);
            float progress = 0.f;
            if (m_music.durationSeconds > 0.05f)
                progress = std::clamp(m_music.positionSeconds / m_music.durationSeconds, 0.f, 1.f);
            float fillW = std::max(progress > 0.f ? 8.f : 0.f, track.width * progress);
            if (fillW > 0.f) {
                ren.drawRoundedRect({track.x, track.y, fillW, track.height},
                                   cursorColor.withAlpha(0.90f * alpha), radius);
            }
            if (m_music.durationSeconds > 0.05f) {
                ren.drawCircle({track.x + fillW, track.y + track.height * 0.5f},
                               focused ? 10.5f : 9.5f,
                               nxui::Color(1.f, 1.f, 1.f, alpha));
            }
            if (focused) {
                ren.drawRoundedRectOutline(
                    {track.x - 4.f, track.y - 6.f, track.width + 8.f, track.height + 12.f},
                    cursorColor.withAlpha(0.7f * alpha), 8.f, 1.4f);
            }
        }
    }
}
