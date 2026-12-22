#pragma once

#include <nxui/core/Font.hpp>
#include <nxui/core/Renderer.hpp>
#include <nxui/core/Texture.hpp>
#include <nxui/widgets/Widget.hpp>

#include <string>

// A small card at the top left of the screen. It slides in when a new song
// starts, holds the song name for three seconds, then slides back out. The
// card draws nothing while it is idle, so it stays in the widget tree.
class SongToast final : public nxui::Widget {
public:
    SongToast();

    void setFont(nxui::Font* font) { m_font = font; }
    void setSmallFont(nxui::Font* font) { m_smallFont = font; }

    // Starts the animation. coverPath may be empty when the song has no art.
    void show(const std::string& title, const std::string& artist,
              const std::string& coverPath);
    void dismiss();
    bool isPlaying() const { return m_active; }

    void update(float dt) override;
    void render(nxui::Renderer& ren) override;

private:
    void drawCover(nxui::Renderer& ren, const nxui::Vec2& centre, float radius,
                   float alpha, const nxui::Color& accent);

    nxui::Font* m_font = nullptr;
    nxui::Font* m_smallFont = nullptr;

    bool m_active = false;
    float m_time = 0.f;
    float m_angle = 0.f;
    std::string m_title;
    std::string m_artist;
    std::string m_coverPath;
    std::string m_coverKey;
    nxui::Texture m_cover;
};
