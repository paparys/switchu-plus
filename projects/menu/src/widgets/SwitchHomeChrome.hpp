#pragma once
#include <nxui/widgets/Widget.hpp>
#include <nxui/core/Types.hpp>
#include <nxui/core/Font.hpp>
#include <string>

class SwitchHomeOverlay;

// Switch HOME top status bar (time / Wi-Fi / battery) and bottom controller
// bar (Joy-Con glyph left, A OK right). Drawn as a plain overlay widget on top
// of the HOME content so it never blocks game-tile or shortcut input.
class SwitchHomeChrome : public nxui::Widget {
public:
    SwitchHomeChrome() = default;

    void setFont(nxui::Font* f) { m_font = f; }
    void setSmallFont(nxui::Font* sf) { m_smallFont = sf; }
    void setTimeText(const std::string& text) { m_time = text; }
    void setInk(const nxui::Color& ink, const nxui::Color& muted) {
        m_ink = ink;
        m_muted = muted;
    }
    void setBattery(int percent, bool charging) {
        m_battery = percent;
        m_charging = charging;
    }

protected:
    void onRender(nxui::Renderer& ren) override;

private:
    nxui::Font* m_font = nullptr;
    nxui::Font* m_smallFont = nullptr;
    std::string m_time;
    int m_battery = -1;
    bool m_charging = false;
    nxui::Color m_ink{0.16f, 0.16f, 0.17f, 1.f};
    nxui::Color m_muted{0.36f, 0.36f, 0.38f, 1.f};
};
