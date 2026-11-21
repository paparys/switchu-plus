#include <nxui/core/Input.hpp>
#include <algorithm>
#include <cmath>

namespace nxui {

namespace {
// Panel touch coordinates arrive in framebuffer space (the 1280x720 buffer),
// while widgets live in the projected logical canvas.
constexpr float kTouchFbW = 1280.f;
constexpr float kTouchFbH = 720.f;
} // namespace

void Input::initialize() {
    padConfigureInput(8, HidNpadStyleSet_NpadStandard);
    padInitializeAny(&m_pad);
    hidInitializeTouchScreen();
}

void Input::shutdown() {
}

void Input::setDisplayOrientation(DisplayOrientation orientation,
                                  float logicalW, float logicalH) {
    m_displayOrientation = orientation;
    m_logicalW = logicalW;
    m_logicalH = logicalH;
}

void Input::update() {
    padUpdate(&m_pad);
    m_kDown = padGetButtonsDown(&m_pad);
    m_kUp   = padGetButtonsUp(&m_pad);
    m_kHeld = padGetButtons(&m_pad);

    // Analog sticks
    HidAnalogStickState ls = padGetStickPos(&m_pad, 0);
    HidAnalogStickState rs = padGetStickPos(&m_pad, 1);
    m_lx = ls.x / 32767.f;
    m_ly = ls.y / 32767.f;
    m_rx = rs.x / 32767.f;
    m_ry = rs.y / 32767.f;

    // Flip-Grip: a physically right push must still move the focus right on the
    // rotated UI, so sticks are expressed in logical-canvas axes too.
    if (m_displayOrientation != DisplayOrientation::Landscape0) {
        const float slx = m_lx, sly = m_ly, srx = m_rx, sry = m_ry;
        switch (m_displayOrientation) {
            case DisplayOrientation::Rot90:
                m_lx = -sly; m_ly = slx; m_rx = -sry; m_ry = srx; break;
            case DisplayOrientation::Rot180:
                m_lx = -slx; m_ly = -sly; m_rx = -srx; m_ry = -sry; break;
            case DisplayOrientation::Rot270:
                m_lx = sly; m_ly = -slx; m_rx = sry; m_ry = -srx; break;
            case DisplayOrientation::Landscape0:
            default:
                break;
        }
    }

    HidTouchScreenState tState = {};
    bool hardwareTouching = hidGetTouchScreenStates(&tState, 1) && tState.count > 0;
    float hardwareTouchX = hardwareTouching ? tState.touches[0].x : m_touchX;
    float hardwareTouchY = hardwareTouching ? tState.touches[0].y : m_touchY;
    if (hardwareTouching) {
        const float fx = hardwareTouchX;
        const float fy = hardwareTouchY;
        switch (m_displayOrientation) {
            case DisplayOrientation::Rot90:
                hardwareTouchX = kTouchFbH - fy;
                hardwareTouchY = fx;
                break;
            case DisplayOrientation::Rot180:
                hardwareTouchX = kTouchFbW - fx;
                hardwareTouchY = kTouchFbH - fy;
                break;
            case DisplayOrientation::Rot270:
                hardwareTouchX = fy;
                hardwareTouchY = kTouchFbW - fx;
                break;
            case DisplayOrientation::Landscape0:
            default:
                break;
        }
    }

    m_wasTouching = m_touching;
    if (hardwareTouching) {
        m_touchX = hardwareTouchX;
        m_touchY = hardwareTouchY;
    }

    m_touching = hardwareTouching;

    m_touchDown = (m_touching && !m_wasTouching);
    m_touchUp   = (!m_touching && m_wasTouching);

    if (m_touchDown) {
        m_touchStartX = m_touchX;
        m_touchStartY = m_touchY;
        m_touchStartTick = armGetSystemTick();
    }
}

float Input::touchDuration() const {
    uint64_t now = armGetSystemTick();
    return static_cast<float>(now - m_touchStartTick) / static_cast<float>(armGetSystemTickFreq());
}

bool Input::isDown(Button b) const { return m_kDown & static_cast<uint64_t>(b); }
bool Input::isUp(Button b)   const { return m_kUp   & static_cast<uint64_t>(b); }
bool Input::isHeld(Button b) const { return m_kHeld & static_cast<uint64_t>(b); }

bool Input::hasUserActivity() const {
    constexpr float kActivityStickThreshold = 0.08f;
    return m_kDown != 0 || m_kUp != 0 || m_touching || m_touchDown || m_touchUp
        || std::abs(m_lx) >= kActivityStickThreshold
        || std::abs(m_ly) >= kActivityStickThreshold
        || std::abs(m_rx) >= kActivityStickThreshold
        || std::abs(m_ry) >= kActivityStickThreshold;
}

} // namespace nxui
