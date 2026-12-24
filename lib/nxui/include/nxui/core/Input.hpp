#pragma once
#include <nxui/core/DisplayOrientation.hpp>
#include <switch.h>
#include <nxui/core/DisplayOrientation.hpp>
#include <cstdint>

namespace nxui {

enum class Button : uint64_t {
    A      = HidNpadButton_A,
    B      = HidNpadButton_B,
    X      = HidNpadButton_X,
    Y      = HidNpadButton_Y,
    Plus   = HidNpadButton_Plus,
    Minus  = HidNpadButton_Minus,
    DLeft  = HidNpadButton_Left,
    DRight = HidNpadButton_Right,
    DUp    = HidNpadButton_Up,
    DDown  = HidNpadButton_Down,
    L      = HidNpadButton_L,
    R      = HidNpadButton_R,
    ZL     = HidNpadButton_ZL,
    ZR     = HidNpadButton_ZR,
    LStick = HidNpadButton_StickL,
    RStick = HidNpadButton_StickR,
    LStickL = HidNpadButton_StickLLeft,
    LStickR = HidNpadButton_StickLRight,
    LStickU = HidNpadButton_StickLUp,
    LStickD = HidNpadButton_StickLDown,
    RStickL = HidNpadButton_StickRLeft,
    RStickR = HidNpadButton_StickRRight,
    RStickU = HidNpadButton_StickRUp,
    RStickD = HidNpadButton_StickRDown,
};

class Input {
public:
    void initialize();
    void shutdown();
    void update();

    // Flip-Grip / TATE: unrotate panel touch and stick axes into the logical
    // canvas the renderer projects, so hit-tests match the visible UI. The
    // sizes are informational (0 keeps the previous logical canvas).
    void setDisplayOrientation(DisplayOrientation orientation,
                               float logicalW = 0.f, float logicalH = 0.f);
    DisplayOrientation displayOrientation() const { return m_displayOrientation; }
    void setLogicalLayoutSize(float width, float height) {
        m_logicalW = width;
        m_logicalH = height;
    }
    float logicalLayoutWidth() const { return m_logicalW; }
    float logicalLayoutHeight() const { return m_logicalH; }

    bool isDown(Button b)     const;   // Pressed this frame
    bool isUp(Button b)       const;   // Released this frame
    bool isHeld(Button b)     const;   // Currently held

    // Analog sticks (normalized −1..+1)
    float leftStickX()  const { return m_lx; }
    float leftStickY()  const { return m_ly; }
    float rightStickX() const { return m_rx; }
    float rightStickY() const { return m_ry; }

    // Per-controller state for up to four players. Slot 0 is player 1.
    static constexpr int kMaxControllerSlots = 4;
    int controllerCount() const { return m_controllerCount; }
    bool controllerConnected(int slot) const;
    // Combined left/right stick; the axis with the larger deflection wins.
    void controllerStick(int slot, float& x, float& y) const;
    // Right stick only. Sideways single Joy-Cons mirror their stick here too.
    void controllerRightStick(int slot, float& x, float& y) const;
    // Latest six-axis sample. Angular velocity is in turns/second, acceleration
    // in g units. False when the controller has no active motion sensor.
    bool controllerGyro(int slot, float& gx, float& gy, float& gz,
                        float& ax, float& ay, float& az) const;
    bool controllerButtonDown(int slot, Button b) const;
    bool controllerButtonHeld(int slot, Button b) const;
    // HOME hand pointer owns the right stick: stop its pseudo-buttons from
    // stepping focus while the pointer is moving.
    void setPointerOwnsRightStick(bool owns) { m_pointerOwnsRightStick = owns; }

    // Touch screen (primary = first contact; up to two points for pinch)
    static constexpr int kMaxTouchPoints = 2;
    bool  isTouching()   const { return m_touching; }
    bool  touchDown()    const { return m_touchDown; }   // Just started touching
    bool  touchUp()      const { return m_touchUp; }     // Just released
    int   touchCount()   const { return m_touchCount; }
    float touchX()       const { return m_touchX; }
    float touchY()       const { return m_touchY; }
    float touchPointX(int index) const;
    float touchPointY(int index) const;
    float touchStartX()  const { return m_touchStartX; } // Where the touch began
    float touchStartY()  const { return m_touchStartY; }
    float touchDeltaX()  const { return m_touchX - m_touchStartX; }
    float touchDeltaY()  const { return m_touchY - m_touchStartY; }
    float touchDuration() const;  // seconds since touch began (valid on touchUp)

    bool  hasUserActivity() const;

private:
    uint64_t m_kDown = 0;
    uint64_t m_kUp   = 0;
    uint64_t m_kHeld = 0;
    uint32_t m_loggedSingleJoyCons = 0;  // bit per npad id, logged once
    float m_logicalW = 1280.f;
    float m_logicalH = 720.f;
    float m_lx = 0, m_ly = 0;
    float m_rx = 0, m_ry = 0;
    bool  m_padConnected[kMaxControllerSlots]{};
    uint64_t m_padHeld[kMaxControllerSlots]{};
    uint64_t m_padPrevHeld[kMaxControllerSlots]{};
    uint64_t m_padDown[kMaxControllerSlots]{};
    float m_padLX[kMaxControllerSlots]{};
    float m_padLY[kMaxControllerSlots]{};
    float m_padRX[kMaxControllerSlots]{};
    float m_padRY[kMaxControllerSlots]{};
    int   m_controllerCount = 0;
    bool  m_pointerOwnsRightStick = false;
    HidSixAxisSensorHandle m_sensorHandles[kMaxControllerSlots][2]{};
    bool  m_sensorStarted[kMaxControllerSlots][2]{};
    int   m_sensorCount[kMaxControllerSlots]{};
    uint32_t m_sensorStyle[kMaxControllerSlots]{};
    HidNpadIdType m_sensorId[kMaxControllerSlots]{};
    bool  m_gyroValid[kMaxControllerSlots]{};
    float m_gyroX[kMaxControllerSlots]{};
    float m_gyroY[kMaxControllerSlots]{};
    float m_gyroZ[kMaxControllerSlots]{};
    float m_accelX[kMaxControllerSlots]{};
    float m_accelY[kMaxControllerSlots]{};
    float m_accelZ[kMaxControllerSlots]{};
    bool  m_touching    = false;
    bool  m_wasTouching = false;
    bool  m_touchDown   = false;
    bool  m_touchUp     = false;
    int   m_touchCount  = 0;
    float m_touchX = 0, m_touchY = 0;
    float m_touchPointsX[kMaxTouchPoints]{};
    float m_touchPointsY[kMaxTouchPoints]{};
    float m_touchStartX = 0, m_touchStartY = 0;
    uint64_t m_touchStartTick = 0;
    DisplayOrientation m_displayOrientation = DisplayOrientation::Landscape0;
};

} // namespace nxui
