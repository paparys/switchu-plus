#include "SwitchHomeChrome.hpp"
#include <nxui/core/Renderer.hpp>
#include <nxui/core/Font.hpp>
#include <algorithm>
#include <cmath>

void SwitchHomeChrome::onRender(nxui::Renderer& ren) {
    const float w = ren.layoutWidth();
    const float h = ren.layoutHeight();
    const nxui::Color ink = m_ink;
    const nxui::Color muted = m_muted;
    // Light ink sits on a dark backdrop (dark scrim); dark ink on a light one
    // (white scrim). The soft bands keep the clock and hints readable over any
    // wallpaper or gradient colour.
    const float inkLuma = ink.r * 0.2126f + ink.g * 0.7152f + ink.b * 0.0722f;
    const nxui::Color scrim = inkLuma >= 0.5f
        ? nxui::Color(0.f, 0.f, 0.f, 1.f)
        : nxui::Color(1.f, 1.f, 1.f, 1.f);
    const float scrimK = inkLuma >= 0.5f ? 0.34f : 0.42f;
    ren.drawGradientRect({0.f, 0.f, w, 92.f},
                         scrim.withAlpha(scrimK), scrim.withAlpha(0.f));
    ren.drawGradientRect({0.f, h - 78.f, w, 78.f},
                         scrim.withAlpha(0.f), scrim.withAlpha(scrimK * 0.9f));

    // ---- Top-right status: time, Wi-Fi arcs, battery ----
    nxui::Font* tf = m_font ? m_font : m_smallFont;
    const float timeScale = 0.52f;
    const float battW = 26.f, battH = 13.f;
    const float rightEdge = w - 30.f;
    const float topY = 22.f;
    const float battX = rightEdge - battW - 4.f;

    // Battery shell and terminal.
    ren.drawRoundedRectOutline({battX, topY, battW, battH}, ink, 3.5f, 1.8f);
    ren.drawRoundedRect({battX + battW + 2.f, topY + 3.5f, 2.5f, battH - 7.f}, ink, 1.f);
    const float level = m_battery < 0 ? 0.75f
        : std::clamp(static_cast<float>(m_battery) / 100.f, 0.f, 1.f);
    if (level > 0.01f) {
        ren.drawRoundedRect({battX + 2.5f, topY + 2.5f,
                             (battW - 5.f) * level, battH - 5.f}, ink, 1.8f);
    }
    if (m_charging) {
        ren.drawLine({battX + battW * 0.58f, topY + 2.f},
                     {battX + battW * 0.40f, topY + battH * 0.52f},
                     ink, 1.8f);
        ren.drawLine({battX + battW * 0.40f, topY + battH * 0.52f},
                     {battX + battW * 0.58f, topY + battH * 0.52f},
                     ink, 1.8f);
        ren.drawLine({battX + battW * 0.58f, topY + battH * 0.52f},
                     {battX + battW * 0.45f, topY + battH - 2.f},
                     ink, 1.8f);
    }

    // Wi-Fi arcs to the left of the battery.
    const nxui::Vec2 wc{battX - 22.f, topY + battH - 2.f};
    ren.drawCircle(wc, 1.6f, ink);
    for (int ring = 1; ring <= 3; ++ring) {
        const float r = 3.8f + 3.4f * static_cast<float>(ring);
        constexpr int kSegs = 6;
        nxui::Vec2 prev{};
        for (int s = 0; s <= kSegs; ++s) {
            const float t = -0.5f + static_cast<float>(s) / static_cast<float>(kSegs);
            const float a = (-2.55f) + t * 1.20f; // upper arc, radians
            const nxui::Vec2 p{wc.x + std::cos(a) * r, wc.y + std::sin(a) * r};
            if (s > 0)
                ren.drawLine(prev, p, ink, 1.6f);
            prev = p;
        }
    }

    if (tf && !m_time.empty()) {
        const nxui::Vec2 ts = tf->measure(m_time);
        const float tx = wc.x - 20.f - ts.x * timeScale;
        const float ty = topY - 3.f;
        ren.drawText(m_time, {tx, ty}, tf, ink, timeScale);
    }

    // ---- Bottom bar ----
    const float barY = h - 54.f;
    ren.drawRect({18.f, barY, std::max(0.f, w - 36.f), 1.f},
                 ink.withAlpha(0.18f));

    // Joy-Con pair glyph, bottom-left.
    const float jy = barY + 15.f;
    for (int pad = 0; pad < 2; ++pad) {
        const float jx = 30.f + static_cast<float>(pad) * 15.f;
        ren.drawRoundedRectOutline({jx, jy, 12.f, 24.f}, muted, 6.f, 1.6f);
        ren.drawCircle({jx + 6.f, jy + (pad == 0 ? 7.f : 17.f)}, 1.5f, muted);
    }

    // A OK hint, bottom-right.
    nxui::Font* sf = m_smallFont ? m_smallFont : tf;
    const float hintScale = 0.56f;
    const std::string okText = "OK";
    const float okW = sf ? sf->measure(okText).x * hintScale : 24.f;
    const float okX = w - 30.f - okW;
    const nxui::Vec2 ac{okX - 20.f, barY + 26.f};
    ren.drawRoundedRectOutline({ac.x - 10.f, ac.y - 10.f, 20.f, 20.f}, ink, 10.f, 1.8f);
    if (sf) {
        const float aW = sf->measure("A").x * 0.52f;
        ren.drawText("A", {ac.x - aW * 0.5f, ac.y - 11.f}, sf, ink, 0.52f);
        ren.drawText(okText, {okX, barY + 15.f}, sf, ink, hintScale);
    }
}
