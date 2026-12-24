#include <nxui/core/Input.hpp>
#include <nxui/core/GpuDevice.hpp>
#include <algorithm>
#include <cmath>

namespace nxui {

namespace {
// Panel touch coordinates arrive in framebuffer space (the 1280x720 buffer),
// while widgets live in the projected logical canvas.
constexpr float kTouchFbW = 1280.f;
constexpr float kTouchFbH = 720.f;

// Standard Joy/Pro set plus GameCube adapters and generic external pads so
// Player 2+ / USB GC can drive HOME. NpadStandard alone drops Gc.
constexpr uint32_t kSupportedNpadStyles =
    HidNpadStyleSet_NpadStandard
    | HidNpadStyleTag_NpadGc
    | HidNpadStyleTag_NpadSystemExt;

constexpr HidNpadIdType kNpadIds[] = {
    HidNpadIdType_Handheld,
    HidNpadIdType_No1, HidNpadIdType_No2, HidNpadIdType_No3, HidNpadIdType_No4,
    HidNpadIdType_No5, HidNpadIdType_No6, HidNpadIdType_No7, HidNpadIdType_No8,
};

// A single Joy-Con arrives as an upright controller (libnx's pad merges it raw,
// whatever the hold type). Held sideways - the only way HOME is used with one -
// its four buttons act as A/B/X/Y by where they sit, SL/SR as L/R, and its
// stick is turned a quarter: counter-clockwise for the left Joy-Con, clockwise
// for the right one.
struct ButtonMap { uint64_t from, to; };

constexpr ButtonMap kLeftJoyConSideways[] = {
    {HidNpadButton_Down,  HidNpadButton_A},
    {HidNpadButton_Left,  HidNpadButton_B},
    {HidNpadButton_Right, HidNpadButton_X},
    {HidNpadButton_Up,    HidNpadButton_Y},
    {HidNpadButton_LeftSL, HidNpadButton_L},
    {HidNpadButton_LeftSR, HidNpadButton_R},
};

constexpr ButtonMap kRightJoyConSideways[] = {
    {HidNpadButton_X, HidNpadButton_A},
    {HidNpadButton_A, HidNpadButton_B},
    {HidNpadButton_Y, HidNpadButton_X},
    {HidNpadButton_B, HidNpadButton_Y},
    {HidNpadButton_RightSL, HidNpadButton_L},
    {HidNpadButton_RightSR, HidNpadButton_R},
};

constexpr uint64_t kStickDirectionBits =
    HidNpadButton_StickLLeft | HidNpadButton_StickLUp
    | HidNpadButton_StickLRight | HidNpadButton_StickLDown
    | HidNpadButton_StickRLeft | HidNpadButton_StickRUp
    | HidNpadButton_StickRRight | HidNpadButton_StickRDown;

// Half deflection, like the pseudo-buttons HID derives from an upright stick.
constexpr int32_t kStickDirectionThreshold = 16384;

uint64_t leftStickDirections(const HidAnalogStickState& stick) {
    uint64_t bits = 0;
    if (stick.x <= -kStickDirectionThreshold) bits |= HidNpadButton_StickLLeft;
    if (stick.x >=  kStickDirectionThreshold) bits |= HidNpadButton_StickLRight;
    if (stick.y >=  kStickDirectionThreshold) bits |= HidNpadButton_StickLUp;
    if (stick.y <= -kStickDirectionThreshold) bits |= HidNpadButton_StickLDown;
    return bits;
}

// Buttons of a sideways Joy-Con; its stick becomes the left stick.
uint64_t mapSidewaysJoyCon(const HidNpadCommonState& state, bool left,
                           HidAnalogStickState& stick) {
    uint64_t buttons = state.buttons & ~kStickDirectionBits;
    for (const auto& map : left ? kLeftJoyConSideways : kRightJoyConSideways)
        buttons &= ~map.from;
    for (const auto& map : left ? kLeftJoyConSideways : kRightJoyConSideways)
        if (state.buttons & map.from)
            buttons |= map.to;

    const HidAnalogStickState& raw = left ? state.analog_stick_l : state.analog_stick_r;
    stick.x = left ? -raw.y : raw.y;
    stick.y = left ? raw.x : -raw.x;
    return buttons | leftStickDirections(stick);
}

size_t readNpadState(HidNpadIdType id, uint32_t style, HidNpadCommonState& state) {
    // GameCube uses a sibling state (same button/stick lifo as FullKey plus
    // analog triggers). Prefer it when the pad is in Gc style so we do not
    // miss adapters that only advertise NpadGc.
    if (style & HidNpadStyleTag_NpadGc) {
        HidNpadGcState gc{};
        const size_t n = hidGetNpadStatesGc(id, &gc, 1);
        if (n == 0)
            return 0;
        state.sampling_number = gc.sampling_number;
        state.buttons = gc.buttons;
        state.analog_stick_l = gc.analog_stick_l;
        state.analog_stick_r = gc.analog_stick_r;
        state.attributes = gc.attributes;
        state.reserved = 0;
        return n;
    }
    if (style & HidNpadStyleTag_NpadFullKey)  return hidGetNpadStatesFullKey(id, &state, 1);
    if (style & HidNpadStyleTag_NpadHandheld) return hidGetNpadStatesHandheld(id, &state, 1);
    if (style & HidNpadStyleTag_NpadJoyDual)  return hidGetNpadStatesJoyDual(id, &state, 1);
    if (style & HidNpadStyleTag_NpadJoyLeft)  return hidGetNpadStatesJoyLeft(id, &state, 1);
    if (style & HidNpadStyleTag_NpadJoyRight) return hidGetNpadStatesJoyRight(id, &state, 1);
    if (style & HidNpadStyleTag_NpadSystemExt) return hidGetNpadStatesSystemExt(id, &state, 1);
    return 0;
}

} // namespace

void Input::initialize() {
    padConfigureInput(8, kSupportedNpadStyles);
    // Fresh LibraryApplet ARUIDs default to Dual + Vertical. Stock HOME applies
    // system Npad policy and Horizontal hold so Change Grip/Order single Joy-Cons
    // show up as JoyLeft/JoyRight (#218); the sideways remap only runs for a
    // lone half so a Joy-Con pair in a grip stays upright while docked.
    hidSetNpadJoyHoldType(HidNpadJoyHoldType_Horizontal);
    hidsysApplyNpadSystemCommonPolicy();
    // Policy can narrow styles; keep Gc / SystemExt for HOME.
    hidSetSupportedNpadStyleSet(kSupportedNpadStyles);
    hidSetNpadJoyHoldType(HidNpadJoyHoldType_Horizontal);
    hidInitializeTouchScreen();
}

void Input::shutdown() {
    for (int slot = 0; slot < kMaxControllerSlots; ++slot) {
        for (int j = 0; j < 2; ++j) {
            if (m_sensorStarted[slot][j]) {
                hidStopSixAxisSensor(m_sensorHandles[slot][j]);
                m_sensorStarted[slot][j] = false;
            }
        }
        m_sensorCount[slot] = 0;
        m_sensorStyle[slot] = 0;
    }
}

void Input::setDisplayOrientation(DisplayOrientation orientation,
                                  float logicalW, float logicalH) {
    m_displayOrientation = orientation;
    m_logicalW = logicalW;
    m_logicalH = logicalH;
}

void Input::update() {
    // Every controller is read on its own (padUpdate merged them raw, which
    // left a sideways Joy-Con with turned-around buttons and stick).
    uint64_t held = 0;
    HidAnalogStickState ls{}, rs{};
    auto takeMoving = [](HidAnalogStickState& out, const HidAnalogStickState& stick) {
        if (stick.x != 0 || stick.y != 0)
            out = stick;
    };
    // Horizontal hold splits a Joy-Con grip into a JoyLeft and a JoyRight
    // pad. A connected pair is still one upright controller: remapping both
    // halves turns the grip's stick a quarter and swaps its face buttons,
    // which is the "controls break while docked" case. Only a lone half is
    // actually held sideways, so only that one gets the #218 remap below.
    bool leftJoyPad = false;
    bool rightJoyPad = false;
    bool handheldConnected = false;
    bool bluetoothNo[kMaxControllerSlots]{};
    for (int slot = 0; slot < kMaxControllerSlots; ++slot) {
        m_padConnected[slot] = false;
        m_padHeld[slot] = 0;
        m_padLX[slot] = m_padLY[slot] = 0.f;
        m_padRX[slot] = m_padRY[slot] = 0.f;
        m_gyroValid[slot] = false;
        m_gyroX[slot] = m_gyroY[slot] = m_gyroZ[slot] = 0.f;
        m_accelX[slot] = m_accelY[slot] = m_accelZ[slot] = 0.f;
    }
    for (const HidNpadIdType id : kNpadIds) {
        const uint32_t style = hidGetNpadStyleSet(id);
        if (style == 0)
            continue;
        HidNpadCommonState state{};
        if (readNpadState(id, style, state) == 0
            || !(state.attributes & HidNpadAttribute_IsConnected))
            continue;
        if (id == HidNpadIdType_Handheld)
            handheldConnected = true;
        const int noSlot = static_cast<int>(id)
            - static_cast<int>(HidNpadIdType_No1);
        if (noSlot >= 0 && noSlot < kMaxControllerSlots) {
            // Remember which player controllers are connected through
            // Bluetooth. They own hand pointers, including while handheld.
            u8 interfaceType = 0;
            if (R_SUCCEEDED(hidGetNpadInterfaceType(id, &interfaceType)))
                bluetoothNo[noSlot] =
                    interfaceType == HidNpadInterfaceType_Bluetooth;
            else
                bluetoothNo[noSlot] =
                    (state.attributes & HidNpadAttribute_IsWired) == 0;
        }
        if (style & HidNpadStyleTag_NpadJoyDual) {
            if ((state.attributes & HidNpadAttribute_IsLeftConnected)
                && (state.attributes & HidNpadAttribute_IsRightConnected))
                leftJoyPad = rightJoyPad = true;
        } else if (!(style & (HidNpadStyleTag_NpadFullKey
                              | HidNpadStyleTag_NpadHandheld
                              | HidNpadStyleTag_NpadGc
                              | HidNpadStyleTag_NpadSystemExt))) {
            if (style & HidNpadStyleTag_NpadJoyLeft)
                leftJoyPad = true;
            if (style & HidNpadStyleTag_NpadJoyRight)
                rightJoyPad = true;
        }
    }
    const bool uprightJoyPair = leftJoyPad && rightJoyPad;
    auto stopSlotSensors = [this](int slot) {
        for (int j = 0; j < 2; ++j) {
            if (m_sensorStarted[slot][j]) {
                hidStopSixAxisSensor(m_sensorHandles[slot][j]);
                m_sensorStarted[slot][j] = false;
            }
        }
        m_sensorCount[slot] = 0;
    };
    auto configureSlotSensors = [&](int slot, HidNpadIdType id, uint32_t style) {
        uint32_t picked = 0;
        if (style & HidNpadStyleTag_NpadFullKey)
            picked = HidNpadStyleTag_NpadFullKey;
        else if (style & HidNpadStyleTag_NpadHandheld)
            picked = HidNpadStyleTag_NpadHandheld;
        else if (style & HidNpadStyleTag_NpadJoyDual)
            picked = HidNpadStyleTag_NpadJoyDual;
        else if (style & HidNpadStyleTag_NpadJoyLeft)
            picked = HidNpadStyleTag_NpadJoyLeft;
        else if (style & HidNpadStyleTag_NpadJoyRight)
            picked = HidNpadStyleTag_NpadJoyRight;
        else
            return;
        if (m_sensorStyle[slot] == picked && m_sensorId[slot] == id
            && m_sensorCount[slot] > 0)
            return;
        stopSlotSensors(slot);
        const int want = picked == HidNpadStyleTag_NpadJoyDual ? 2 : 1;
        HidSixAxisSensorHandle handles[2]{};
        if (R_SUCCEEDED(hidGetSixAxisSensorHandles(
                handles, want, id, static_cast<HidNpadStyleTag>(picked)))) {
            m_sensorCount[slot] = want;
            for (int j = 0; j < want; ++j) {
                m_sensorHandles[slot][j] = handles[j];
                m_sensorStarted[slot][j] =
                    R_SUCCEEDED(hidStartSixAxisSensor(handles[j]));
            }
        }
        m_sensorId[slot] = id;
        m_sensorStyle[slot] = picked;
    };
    auto recordPad = [this](int slot, uint64_t buttons,
                            float lx, float ly, float rx, float ry) {
        if (slot < 0 || slot >= kMaxControllerSlots)
            return;
        m_padConnected[slot] = true;
        m_padHeld[slot] |= buttons;
        lx = std::clamp(lx, -1.f, 1.f);
        ly = std::clamp(ly, -1.f, 1.f);
        rx = std::clamp(rx, -1.f, 1.f);
        ry = std::clamp(ry, -1.f, 1.f);
        if (std::abs(lx) + std::abs(ly) >= std::abs(m_padLX[slot]) + std::abs(m_padLY[slot])) {
            m_padLX[slot] = lx;
            m_padLY[slot] = ly;
        }
        if (std::abs(rx) + std::abs(ry) >= std::abs(m_padRX[slot]) + std::abs(m_padRY[slot])) {
            m_padRX[slot] = rx;
            m_padRY[slot] = ry;
        }
    };
    for (const HidNpadIdType id : kNpadIds) {
        const uint32_t style = hidGetNpadStyleSet(id);
        if (style == 0)
            continue;
        HidNpadCommonState state{};
        if (readNpadState(id, style, state) == 0
            || !(state.attributes & HidNpadAttribute_IsConnected))
            continue;

        int slot = -1;
        if (id == HidNpadIdType_Handheld) {
            // A Bluetooth Player 1 controller takes the pointer slot from the
            // handheld controls.
            if (!bluetoothNo[0])
                slot = 0;
        } else if (static_cast<int>(id) >= static_cast<int>(HidNpadIdType_No1)
                   && static_cast<int>(id) <= static_cast<int>(HidNpadIdType_No4)) {
            const int noSlot = static_cast<int>(id)
                - static_cast<int>(HidNpadIdType_No1);
            // In handheld mode the console itself is player 1; ignore the
            // duplicate No1 snapshot so the pointer count stays at one. Every
            // Bluetooth player controller still gets its own pointer slot.
            if (!handheldConnected || bluetoothNo[noSlot])
                slot = noSlot;
        }
        if (slot >= 0)
            configureSlotSensors(slot, id, style);
        const bool single = !(style & (HidNpadStyleTag_NpadFullKey
                                       | HidNpadStyleTag_NpadHandheld
                                       | HidNpadStyleTag_NpadJoyDual
                                       | HidNpadStyleTag_NpadGc
                                       | HidNpadStyleTag_NpadSystemExt));
        bool leftJoyCon = single && (style & HidNpadStyleTag_NpadJoyLeft);
        bool rightJoyCon = single && (style & HidNpadStyleTag_NpadJoyRight);
        // If this ARUID still reports JoyDual after Change Grip (policy missed /
        // race), a lone half is still sideways HOME input (#218).
        if (!leftJoyCon && !rightJoyCon && (style & HidNpadStyleTag_NpadJoyDual)) {
            const bool leftOn = (state.attributes & HidNpadAttribute_IsLeftConnected) != 0;
            const bool rightOn = (state.attributes & HidNpadAttribute_IsRightConnected) != 0;
            if (leftOn && !rightOn)
                leftJoyCon = true;
            else if (rightOn && !leftOn)
                rightJoyCon = true;
        }
        if ((leftJoyCon || rightJoyCon) && !uprightJoyPair) {
            const uint32_t bit = id == HidNpadIdType_Handheld
                ? (1u << 9) : (1u << static_cast<uint32_t>(id));
            if (!(m_loggedSingleJoyCons & bit)) {
                m_loggedSingleJoyCons |= bit;
                GpuDevice::logGpu("[input] single %s Joy-Con on npad %u: sideways mapping",
                                  leftJoyCon ? "left" : "right", static_cast<unsigned>(id));
            }
            HidAnalogStickState stick{};
            const uint64_t mapped = mapSidewaysJoyCon(state, leftJoyCon, stick);
            held |= mapped;
            takeMoving(ls, stick);
            recordPad(slot, mapped, stick.x / 32767.f, stick.y / 32767.f,
                      stick.x / 32767.f, stick.y / 32767.f);
            continue;
        }
        held |= state.buttons;
        takeMoving(ls, state.analog_stick_l);
        takeMoving(rs, state.analog_stick_r);
        recordPad(slot, state.buttons,
                  state.analog_stick_l.x / 32767.f,
                  state.analog_stick_l.y / 32767.f,
                  state.analog_stick_r.x / 32767.f,
                  state.analog_stick_r.y / 32767.f);
    }
    if (m_pointerOwnsRightStick) {
        // The hand pointer uses the right stick as an analog cursor, so its
        // digital pseudo-buttons must not move focus at the same time.
        held &= ~(HidNpadButton_StickRLeft | HidNpadButton_StickRUp
                  | HidNpadButton_StickRRight | HidNpadButton_StickRDown);
    }
    // Read the newest six-axis sample for every connected controller. Joy-Con
    // pairs expose two handles; prefer the right Joy-Con, then fall back to the
    // left one when only that half is connected.
    for (int slot = 0; slot < kMaxControllerSlots; ++slot) {
        if (m_sensorCount[slot] <= 0)
            continue;
        int order[2] = {0, -1};
        if (m_sensorCount[slot] >= 2)
            order[0] = 1, order[1] = 0;
        for (int t = 0; t < 2; ++t) {
            const int idx = order[t];
            if (idx < 0 || !m_sensorStarted[slot][idx])
                continue;
            HidSixAxisSensorState st{};
            if (hidGetSixAxisSensorStates(m_sensorHandles[slot][idx], &st, 1) == 0)
                continue;
            if (!(st.attributes & HidSixAxisSensorAttribute_IsConnected))
                continue;
            m_gyroValid[slot] = true;
            m_gyroX[slot] = st.angular_velocity.x;
            m_gyroY[slot] = st.angular_velocity.y;
            m_gyroZ[slot] = st.angular_velocity.z;
            m_accelX[slot] = st.acceleration.x;
            m_accelY[slot] = st.acceleration.y;
            m_accelZ[slot] = st.acceleration.z;
            break;
        }
    }
    m_kDown = held & ~m_kHeld;
    m_kUp   = m_kHeld & ~held;
    m_kHeld = held;

    m_lx = ls.x / 32767.f;
    m_ly = ls.y / 32767.f;
    m_rx = rs.x / 32767.f;
    m_ry = rs.y / 32767.f;

    // Flip-Grip: portrait/180 sticks stay in the mapping the fork shipped -
    // buttons are not remapped at all, and the stick is turned with the UI
    // instead of being transposed (a transpose mirrors the axes).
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
    for (int slot = 0; slot < kMaxControllerSlots; ++slot) {
        if (m_displayOrientation != DisplayOrientation::Landscape0) {
            const float slx = m_padLX[slot], sly = m_padLY[slot];
            const float srx = m_padRX[slot], sry = m_padRY[slot];
            switch (m_displayOrientation) {
                case DisplayOrientation::Rot90:
                    m_padLX[slot] = -sly; m_padLY[slot] = slx;
                    m_padRX[slot] = -sry; m_padRY[slot] = srx; break;
                case DisplayOrientation::Rot180:
                    m_padLX[slot] = -slx; m_padLY[slot] = -sly;
                    m_padRX[slot] = -srx; m_padRY[slot] = -sry; break;
                case DisplayOrientation::Rot270:
                    m_padLX[slot] = sly; m_padLY[slot] = -slx;
                    m_padRX[slot] = sry; m_padRY[slot] = -srx; break;
                case DisplayOrientation::Landscape0:
                default:
                    break;
            }
        }
        m_padDown[slot] = m_padHeld[slot] & ~m_padPrevHeld[slot];
        m_padPrevHeld[slot] = m_padHeld[slot];
    }
    m_controllerCount = 0;
    for (int slot = 0; slot < kMaxControllerSlots; ++slot) {
        if (m_padConnected[slot])
            m_controllerCount = slot + 1;
    }

    HidTouchScreenState tState = {};
    const bool gotTouch = hidGetTouchScreenStates(&tState, 1) > 0;
    const int rawCount = gotTouch ? static_cast<int>(tState.count) : 0;
    const int mappedCount = std::clamp(rawCount, 0, kMaxTouchPoints);
    // Panel coords arrive in framebuffer space (1280x720). Unrotate every point
    // into the logical canvas the renderer projects, so hit-tests match the UI
    // in Flip-Grip portrait as well as landscape.
    for (int i = 0; i < mappedCount; ++i) {
        const float fx = static_cast<float>(tState.touches[i].x);
        const float fy = static_cast<float>(tState.touches[i].y);
        float x = fx;
        float y = fy;
        switch (m_displayOrientation) {
            case DisplayOrientation::Rot90:  x = kTouchFbH - fy; y = fx; break;
            case DisplayOrientation::Rot180: x = kTouchFbW - fx; y = kTouchFbH - fy; break;
            case DisplayOrientation::Rot270: x = fy; y = kTouchFbW - fx; break;
            case DisplayOrientation::Landscape0:
            default: break;
        }
        m_touchPointsX[i] = x;
        m_touchPointsY[i] = y;
    }
    for (int i = mappedCount; i < kMaxTouchPoints; ++i) {
        m_touchPointsX[i] = 0.f;
        m_touchPointsY[i] = 0.f;
    }

    m_wasTouching = m_touching;
    m_touchCount = mappedCount;
    m_touching = mappedCount > 0;
    if (m_touching) {
        m_touchX = m_touchPointsX[0];
        m_touchY = m_touchPointsY[0];
    }

    m_touchDown = (m_touching && !m_wasTouching);
    m_touchUp   = (!m_touching && m_wasTouching);

    if (m_touchDown) {
        m_touchStartX = m_touchX;
        m_touchStartY = m_touchY;
        m_touchStartTick = armGetSystemTick();
    }
}

float Input::touchPointX(int index) const {
    if (index < 0 || index >= m_touchCount)
        return m_touchX;
    return m_touchPointsX[index];
}

float Input::touchPointY(int index) const {
    if (index < 0 || index >= m_touchCount)
        return m_touchY;
    return m_touchPointsY[index];
}

float Input::touchDuration() const {
    uint64_t now = armGetSystemTick();
    return static_cast<float>(now - m_touchStartTick) / static_cast<float>(armGetSystemTickFreq());
}

bool Input::isDown(Button b) const { return m_kDown & static_cast<uint64_t>(b); }
bool Input::isUp(Button b)   const { return m_kUp   & static_cast<uint64_t>(b); }
bool Input::isHeld(Button b) const { return m_kHeld & static_cast<uint64_t>(b); }

bool Input::controllerConnected(int slot) const {
    return slot >= 0 && slot < kMaxControllerSlots && m_padConnected[slot];
}

void Input::controllerStick(int slot, float& x, float& y) const {
    x = 0.f;
    y = 0.f;
    if (slot < 0 || slot >= kMaxControllerSlots)
        return;
    const float lm = std::max(std::abs(m_padLX[slot]), std::abs(m_padLY[slot]));
    const float rm = std::max(std::abs(m_padRX[slot]), std::abs(m_padRY[slot]));
    if (rm > lm) {
        x = m_padRX[slot];
        y = m_padRY[slot];
    } else {
        x = m_padLX[slot];
        y = m_padLY[slot];
    }
}

void Input::controllerRightStick(int slot, float& x, float& y) const {
    x = 0.f;
    y = 0.f;
    if (slot < 0 || slot >= kMaxControllerSlots)
        return;
    x = m_padRX[slot];
    y = m_padRY[slot];
}

bool Input::controllerGyro(int slot, float& gx, float& gy, float& gz,
                           float& ax, float& ay, float& az) const {
    gx = gy = gz = ax = ay = az = 0.f;
    if (slot < 0 || slot >= kMaxControllerSlots || !m_gyroValid[slot])
        return false;
    gx = m_gyroX[slot];
    gy = m_gyroY[slot];
    gz = m_gyroZ[slot];
    ax = m_accelX[slot];
    ay = m_accelY[slot];
    az = m_accelZ[slot];
    return true;
}

bool Input::controllerButtonDown(int slot, Button b) const {
    return slot >= 0 && slot < kMaxControllerSlots
        && (m_padDown[slot] & static_cast<uint64_t>(b));
}

bool Input::controllerButtonHeld(int slot, Button b) const {
    return slot >= 0 && slot < kMaxControllerSlots
        && (m_padHeld[slot] & static_cast<uint64_t>(b));
}

bool Input::hasUserActivity() const {
    constexpr float kActivityStickThreshold = 0.08f;
    return m_kDown != 0 || m_kUp != 0 || m_touching || m_touchDown || m_touchUp
        || std::abs(m_lx) >= kActivityStickThreshold
        || std::abs(m_ly) >= kActivityStickThreshold
        || std::abs(m_rx) >= kActivityStickThreshold
        || std::abs(m_ry) >= kActivityStickThreshold;
}

} // namespace nxui
