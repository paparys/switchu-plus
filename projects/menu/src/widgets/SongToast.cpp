#include "widgets/SongToast.hpp"

#include <nxui/core/I18n.hpp>

#include <algorithm>
#include <cmath>
#include <string>

namespace {

// The card slides in, holds its text for three seconds, then slides out.
constexpr float kHoldSeconds = 3.0f;
constexpr float kSlideInSeconds = 0.30f;
constexpr float kSlideOutSeconds = 0.34f;

constexpr float kAnchorX = 24.f;
constexpr float kAnchorY = 22.f;
constexpr float kCardW = 396.f;
constexpr float kCardH = 96.f;
constexpr float kCardRadius = 20.f;
constexpr float kDiscR = 31.f;

const nxui::Color kWiiUBlue(0.10f, 0.58f, 0.95f, 1.f);
const nxui::Color kWiiUBlueDeep(0.04f, 0.38f, 0.78f, 1.f);

nxui::Color withAlpha(const nxui::Color& c, float a) {
    return nxui::Color(c.r, c.g, c.b, c.a * a);
}

// Drop whole UTF-8 characters until the text (plus "...") fits.
std::string fitText(nxui::Font* font, std::string text, float maxW, float scale) {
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

// A small music note for a song with no cover art.
void drawNote(nxui::Renderer& ren, const nxui::Rect& r, const nxui::Color& c) {
    const float head = std::max(2.5f, r.width * 0.115f);
    ren.drawCircle({r.x + r.width * 0.34f, r.y + r.height * 0.72f}, head, c, 20);
    ren.drawCircle({r.x + r.width * 0.68f, r.y + r.height * 0.64f}, head, c, 20);
    ren.drawRect({r.x + r.width * 0.42f, r.y + r.height * 0.24f,
                  std::max(2.f, r.width * 0.035f), r.height * 0.48f}, c);
    ren.drawRect({r.x + r.width * 0.76f, r.y + r.height * 0.16f,
                  std::max(2.f, r.width * 0.035f), r.height * 0.48f}, c);
    ren.drawRect({r.x + r.width * 0.42f, r.y + r.height * 0.16f,
                  r.width * 0.34f, std::max(2.5f, r.height * 0.06f)}, c);
}

}  // namespace

SongToast::SongToast() {
    setRect({kAnchorX, kAnchorY, kCardW, kCardH});
    setFocusable(false);
    // The card manages its own visible state in render(), so the widget can
    // keep its place in the tree and still receive update() while it is idle.
    setVisible(true);
}

void SongToast::show(const std::string& title, const std::string& artist,
                     const std::string& coverPath) {
    m_title = title;
    m_artist = artist;
    m_coverPath = coverPath;
    m_coverKey.clear();
    m_cover = nxui::Texture{};
    m_time = 0.f;
    m_angle = 0.f;
    m_active = true;
}

void SongToast::dismiss() {
    m_active = false;
    m_time = 0.f;
    // The cover is the only GPU memory the toast holds; give it back.
    m_cover = nxui::Texture{};
    m_coverKey.clear();
    m_coverPath.clear();
}

void SongToast::update(float dt) {
    if (!m_active) return;
    m_time += dt;
    // The cover turns while the card is on screen.
    m_angle += dt * 2.0f;
    while (m_angle > 6.2831853f) m_angle -= 6.2831853f;
    const float total = kSlideInSeconds + kHoldSeconds + kSlideOutSeconds;
    if (m_time >= total) {
        dismiss();
        return;
    }
}

void SongToast::render(nxui::Renderer& ren) {
    if (!m_active) return;

    // Slide in from the left edge, hold, then slide back out. Both slides use
    // a cubic curve, so the card never jumps.
    float alpha = 1.f;
    float offset = 0.f;
    const float travelled = kCardW + kAnchorX + 8.f;
    if (m_time < kSlideInSeconds) {
        const float p = std::clamp(m_time / kSlideInSeconds, 0.f, 1.f);
        const float ease = 1.f - std::pow(1.f - p, 3.f);
        offset = -travelled * (1.f - ease);
        alpha = ease;
    } else if (m_time > kSlideInSeconds + kHoldSeconds) {
        const float p = std::clamp(
            (m_time - kSlideInSeconds - kHoldSeconds) / kSlideOutSeconds, 0.f, 1.f);
        const float ease = p * p * p;
        offset = -travelled * ease;
        alpha = 1.f - ease;
    }
    if (alpha <= 0.001f) return;

    const float x = kAnchorX + offset;
    const float y = kAnchorY;
    const nxui::Rect card{x, y, kCardW, kCardH};

    // Soft neutral drop shadow, so the white card reads above any wallpaper.
    for (int i = 3; i >= 1; --i) {
        const float grow = 3.f * static_cast<float>(i);
        ren.drawRoundedRect({card.x - grow * 0.5f, card.y - grow * 0.5f + 5.f,
                             card.width + grow, card.height + grow},
                            nxui::Color(0.02f, 0.05f, 0.10f,
                                        0.045f * alpha *
                                            static_cast<float>(i)),
                            kCardRadius + grow * 0.5f);
    }

    // White Wii U glass card: a cool-white body under a bright white upper
    // face, a fine cool rim and a single Wii U blue accent rail.
    ren.drawRoundedRect(card, nxui::Color(0.86f, 0.91f, 0.97f, 0.98f * alpha),
                        kCardRadius);
    ren.drawRoundedRect({card.x + 1.2f, card.y + 1.2f,
                         card.width - 2.4f, card.height * 0.58f},
                        nxui::Color(1.f, 1.f, 1.f, 0.985f * alpha),
                        kCardRadius - 1.2f);
    ren.drawRoundedRectOutline(card,
                               nxui::Color(0.55f, 0.68f, 0.84f, 0.45f * alpha),
                               kCardRadius, 1.3f);
    ren.drawRoundedRectOutline(card.shrunk(1.3f),
                               nxui::Color(1.f, 1.f, 1.f, 0.72f * alpha),
                               std::max(1.f, kCardRadius - 1.3f), 1.f);
    ren.drawRoundedRect({card.x + 1.4f, card.y + 18.f, 4.5f,
                         card.height - 36.f},
                        withAlpha(kWiiUBlue, 0.96f * alpha), 2.25f);

    const nxui::Vec2 disc{card.x + card.width - 52.f,
                          card.y + card.height * 0.5f};
    ren.drawCircle({disc.x, disc.y + 2.5f}, kDiscR + 4.f,
                   nxui::Color(0.12f, 0.22f, 0.36f, 0.14f * alpha), 48);
    ren.drawCircle(disc, kDiscR + 3.f,
                   nxui::Color(1.f, 1.f, 1.f, 0.99f * alpha), 48);
    ren.drawCircle(disc, kDiscR + 1.f, withAlpha(kWiiUBlue, 0.62f * alpha), 48);
    drawCover(ren, disc, kDiscR, alpha, kWiiUBlue);

    const float textX = card.x + 20.f;
    const float textRight = disc.x - kDiscR - 16.f;
    const float maxW = std::max(40.f, textRight - textX);
    nxui::Font* small = m_smallFont ? m_smallFont : m_font;
    if (m_font) {
        const std::string label = nxui::I18n::instance().tr(
            "youtube.toast.now_playing", "Now playing");
        ren.drawText(label, {textX, y + 13.f}, small,
                     withAlpha(kWiiUBlueDeep, 0.95f * alpha), 0.54f);
        const std::string title = fitText(m_font, m_title, maxW, 0.86f);
        ren.drawText(title, {textX, y + 31.f}, m_font,
                     nxui::Color(0.07f, 0.10f, 0.16f, 0.96f * alpha), 0.86f);
        if (!m_artist.empty()) {
            const std::string artist = fitText(small, m_artist, maxW, 0.62f);
            ren.drawText(artist, {textX, y + 64.f}, small,
                         nxui::Color(0.33f, 0.38f, 0.46f, 0.88f * alpha), 0.62f);
        }
    }
}

void SongToast::drawCover(nxui::Renderer& ren, const nxui::Vec2& centre,
                          float radius, float alpha, const nxui::Color& accent) {
    // One file read per song: the render thread does not touch the SD card
    // again while the same card shows.
    if (!m_coverPath.empty()) {
        const std::string key = m_coverPath + "\x1f" + m_title;
        if (key != m_coverKey) {
            m_coverKey = key;
            m_cover = nxui::Texture{};
            m_cover.loadFromFile(ren.gpu(), ren, m_coverPath.c_str(), 128);
        }
    }

    bool drewCover = false;
    if (m_cover.valid()) {
        drewCover = true;
        // A triangle fan maps the square cover onto the disc; the rim points
        // carry the angle, so the artwork itself turns.
        constexpr int kSegments = 48;
        nxui::Vec2 points[kSegments * 3];
        nxui::Vec2 uvs[kSegments * 3];
        for (int i = 0; i < kSegments; ++i) {
            const float a0 = m_angle + 6.2831853f * static_cast<float>(i) / kSegments;
            const float a1 =
                m_angle + 6.2831853f * static_cast<float>(i + 1) / kSegments;
            const int base = i * 3;
            points[base + 0] = centre;
            points[base + 1] = {centre.x + std::cos(a0) * radius,
                                centre.y + std::sin(a0) * radius};
            points[base + 2] = {centre.x + std::cos(a1) * radius,
                                centre.y + std::sin(a1) * radius};
            uvs[base + 0] = {0.5f, 0.5f};
            uvs[base + 1] = {0.5f + std::cos(a0) * 0.5f,
                             0.5f + std::sin(a0) * 0.5f};
            uvs[base + 2] = {0.5f + std::cos(a1) * 0.5f,
                             0.5f + std::sin(a1) * 0.5f};
        }
        ren.drawTextureTriangles(&m_cover, points, uvs, kSegments * 3,
                                 nxui::Color(1.f, 1.f, 1.f, alpha));
    } else {
        // No cover file: a clean blue-white record with a blue note keeps the
        // white card bright and still shows that it is a disc.
        ren.drawCircle(centre, radius, withAlpha(accent, 0.30f * alpha), 48);
        ren.drawCircle(centre, radius - 2.2f,
                       nxui::Color(0.94f, 0.97f, 1.f, alpha), 48);
        ren.drawCircle(centre, radius - 6.5f,
                       withAlpha(accent, 0.20f * alpha), 48);
        ren.drawCircle(centre, radius * 0.56f,
                       nxui::Color(0.96f, 0.98f, 1.f, alpha), 48);
        ren.drawCircle(centre, radius * 0.50f,
                       withAlpha(accent, 0.12f * alpha), 48);
        ren.pushRotation(m_angle, centre);
        drawNote(ren, {centre.x - 8.f, centre.y - 10.f, 16.f, 20.f},
                 withAlpha(accent, 0.90f * alpha));
        ren.popRotation();
    }

    // Rim ticks and a fixed sheen: the disc reads as a record from any angle.
    {
        constexpr int kTicks = 40;
        const float inner = radius * 0.90f;
        const float outer = radius * 0.98f;
        const nxui::Color tick = drewCover
            ? nxui::Color(1.f, 1.f, 1.f, 0.12f * alpha)
            : withAlpha(accent, 0.30f * alpha);
        for (int i = 0; i < kTicks; ++i) {
            const float a = m_angle + 6.2831853f * static_cast<float>(i) / kTicks;
            ren.drawLine({centre.x + std::cos(a) * inner,
                          centre.y + std::sin(a) * inner},
                         {centre.x + std::cos(a) * outer,
                          centre.y + std::sin(a) * outer},
                         tick, 1.f);
        }
    }
    ren.drawCircle({centre.x - radius * 0.34f, centre.y - radius * 0.40f},
                   radius * 0.28f,
                   nxui::Color(1.f, 1.f, 1.f,
                               (drewCover ? 0.06f : 0.30f) * alpha),
                   32);

    // Punched centre hole, drawn last so it sits over the artwork.
    const float holeR = radius * 0.17f;
    ren.drawCircle(centre, holeR + 1.4f,
                   nxui::Color(1.f, 1.f, 1.f, 0.92f * alpha), 28);
    ren.drawCircle(centre, holeR,
                   nxui::Color(0.16f, 0.25f, 0.40f, alpha), 28);
}
