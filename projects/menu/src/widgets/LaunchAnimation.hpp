#pragma once
#include <nxui/widgets/Widget.hpp>
#include <nxui/widgets/GlassPanel.hpp>
#include <nxui/core/Animation.hpp>
#include <nxui/core/Texture.hpp>
#include <switch/services/acc.h>
#include <algorithm>
#include <functional>


namespace nxui { class Font; }

using LaunchCallback = std::function<void(uint64_t titleId, AccountUid uid)>;

// Warm the cached console image at startup so the first cartridge animation
// frame does not decode it on the render path.
void preloadSwitchConsoleTexture(nxui::Renderer& ren);

class LaunchAnimation : public nxui::Widget {
public:
    enum class Style : int {
        Zoom = 0,
        Fade = 1,
        Slide = 2,
        Pulse = 3,
        CartridgeFlip = 4,
        CartridgeInsert = 5,
        Count = 6,
    };
    static constexpr int kStyleCount = static_cast<int>(Style::Count);

    LaunchAnimation() = default;

    // Persisted launch appearance. Speed is a percentage: 50 is half speed,
    // 150 is one and a half times faster. Intensity scales the amount of
    // movement, shadow depth and glow, and fadeMs sets the hold-to-black
    // dissolve length.
    void setStyle(int style) {
        m_style = std::clamp(style, 0, kStyleCount - 1);
    }
    void setSpeedPct(int speed) { m_speedPct = std::clamp(speed, 50, 150); }
    void setIntensityPct(int intensity) {
        m_intensityPct = std::clamp(intensity, 0, 100);
    }
    void setFadeMs(int fadeMs) { m_fadeMs = std::clamp(fadeMs, 80, 800); }

    // Optional font for the cartridge-flip label text.
    void setFont(nxui::Font* font) { m_font = font; }

    // Called once when the cartridge seats in the cartridge-insert style.
    void setOnCartridgeClick(nxui::VoidCallback cb) {
        m_onCartridgeClick = std::move(cb);
    }

    void setCanvasSize(float width, float height) {
        m_canvasW = width > 1.f ? width : 1280.f;
        m_canvasH = height > 1.f ? height : 720.f;
    }

    // Cold launch: zoom to center, hold, fade, then black, then launch.
    // When preservePosterAspect is set, remap `from` to a 2:3 frame (same as
    // single-row posters) so grid 2x3 cells that are not exactly 2:3 don't
    // squash the art during the zoom.
    void start(const nxui::Rect& from, const nxui::Texture* tex, float cornerRadius,
               const nxui::Color& panelColor, const nxui::Color& borderColor,
               uint64_t titleId, AccountUid uid,
               LaunchCallback onLaunch = {}, nxui::VoidCallback onDone = {},
               bool preservePosterAspect = false);

    // Resume an already-open title: brief fade to black, then onDone.
    void startResume(nxui::VoidCallback onDone);

    bool isPlaying() const { return m_playing; }
    void stop() { m_playing = false; m_tex = nullptr; m_resume = false; }

    float musicFadeProgress() const { // between 0 and 1, where 0 is the initial state
        if (!m_playing) return 1.f;
        const float duration = m_resume ? kResumeTotalDur : musicFadeDur();
        return std::min(m_timer / duration, 1.f);
    }

protected:
    void onUpdate(float dt) override;
    void onRender(nxui::Renderer& ren) override;

private:
    void renderCartridgeInsert(nxui::Renderer& ren, float t);

    bool  m_playing  = false;
    bool  m_resume   = false;
    float m_timer    = 0.f;
    int   m_style    = static_cast<int>(Style::Zoom);
    int   m_speedPct = 100;
    int   m_intensityPct = 100;
    int   m_fadeMs   = 250;

    static constexpr float kZoomDur   = 0.45f;
    static constexpr float kHoldDur   = 0.35f;
    static constexpr float kBlackDur  = 0.30f;
    static constexpr float kBlackHold = 0.10f;
    static constexpr float kPostLaunchBlackHold = 0.15f;
    static constexpr float kPostBlackFade = 0.20f;
    static constexpr float kResumePostHold = 0.08f;
    static constexpr float kResumeFadeOut = 0.16f;

    // At 100% these reproduce the original 0.45 / 0.35 / 0.25 timing.
    float durationScale() const {
        return 100.f / static_cast<float>(std::clamp(m_speedPct, 50, 150));
    }
    // The cartridge-insert scene gets a slower, more readable pace: the card
    // flies in, hovers, seats, then the screen wakes.
    float paceScale() const {
        return m_style == static_cast<int>(Style::CartridgeInsert) ? 1.60f : 1.f;
    }
    float zoomDur() const { return kZoomDur * durationScale() * paceScale(); }
    float holdDur() const { return kHoldDur * durationScale() * paceScale(); }
    float fadeDur() const { return static_cast<float>(m_fadeMs) / 1000.f; }
    float cartridgeClickTime() const {
        return zoomDur() + std::max(0.12f, holdDur() * 0.50f);
    }
    float iconEnd() const { return zoomDur() + holdDur() + fadeDur(); }
    float totalDur() const { return iconEnd() + kBlackDur + kBlackHold; }
    float musicFadeDur() const { return iconEnd() + kBlackDur; }
    float intensity() const {
        return static_cast<float>(std::clamp(m_intensityPct, 0, 100)) / 100.f;
    }

    // Resume: soft blackout only — no zoom or icon flare.
    static constexpr float kResumeFadeDur = 0.16f;
    static constexpr float kResumeHoldDur = 0.06f;
    static constexpr float kResumeTotalDur = kResumeFadeDur + kResumeHoldDur;

    nxui::Rect     m_from;
    nxui::Rect     m_target;
    float    m_cornerRadius = 24.f;
    const nxui::Texture* m_tex = nullptr;
    nxui::Font*    m_font = nullptr;
    nxui::Color   m_panelColor;
    nxui::Color   m_borderColor;
    uint64_t m_titleId = 0;
    AccountUid m_uid = {};
    LaunchCallback m_onLaunch;
    nxui::VoidCallback m_onDone;
    nxui::VoidCallback m_onCartridgeClick;
    bool    m_launched = false;
    bool    m_clickFired = false;
    bool    m_doneCalled = false;
    bool    m_postLaunchHold = false;
    float   m_canvasW = 1280.f;
    float   m_canvasH = 720.f;
};
