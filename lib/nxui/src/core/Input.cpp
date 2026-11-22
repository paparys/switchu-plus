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

// Flip-Grip: D-pad and stick-direction bits follow the same unrotation as the
// analog axes and touches in update(). Leaving them in panel space made the
// same physical press move the focus sideways once the canvas was rotated.
uint64_t rotateDirectionBits(uint64_t held, DisplayOrientation orientation) {
    if (orientation == DisplayOrientation::Landscape0)
        return held;
    struct DirectionSet { uint64_t up, down, left, right; };
    constexpr DirectionSet kSets[] = {
        {HidNpadButton_Up, HidNpadButton_Down,
         HidNpadButton_Left, HidNpadButton_Right},
        {HidNpadButton_StickLUp, HidNpadButton_StickLDown,
         HidNpadButton_StickLLeft, HidNpadButton_StickLRight},
        {HidNpadButton_StickRUp, HidNpadButton_StickRDown,
         HidNpadButton_StickRLeft, HidNpadButton_StickRRight},
    };
    uint64_t rotated = 0;
    uint64_t directionBits = 0;
    auto move = [&](uint64_t from, uint64_t to) {
        if (held & from)
            rotated |= to;
        directionBits |= from;
    };
    for (const auto& set : kSets) {
        switch (orientation) {
            case DisplayOrientation::Rot90:
                move(set.up, set.right);
                move(set.right, set.down);
                move(set.down, set.left);
                move(set.left, set.up);
                break;
            case DisplayOrientation::Rot270:
                move(set.up, set.left);
                move(set.left, set.down);
                move(set.down, set.right);
                move(set.right, set.up);
                break;
            case DisplayOrientation::Rot180:
                move(set.up, set.down);
                move(set.down, set.up);
                move(set.left, set.right);
                move(set.right, set.left);
                break;
            case DisplayOrientation::Landscape0:
            default:
                break;
        }
    }
    return rotated | (held & ~directionBits);
}
} // namespace

void Input::initialize() {
    padConfigureInput(8, kSupportedNpadStyles);
    // Fresh LibraryApplet ARUIDs default to Dual + Vertical. Stock HOME applies
    // system Npad policy and Horizontal hold so Change Grip/Order single Joy-Cons
    // show up as JoyLeft/JoyRight (#218); the sideways remap only runs then.
    hidSetNpadJoyHoldType(HidNpadJoyHoldType_Horizontal);
    hidsysApplyNpadSystemCommonPolicy();
    // Policy can narrow styles; keep Gc / SystemExt for HOME.
    hidSetSupportedNpadStyleSet(kSupportedNpadStyles);
    hidSetNpadJoyHoldType(HidNpadJoyHoldType_Horizontal);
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
    // Every controller is read on its own (padUpdate merged them raw, which
    // left a sideways Joy-Con with turned-around buttons and stick).
    uint64_t held = 0;
    HidAnalogStickState ls{}, rs{};
    auto takeMoving = [](HidAnalogStickState& out, const HidAnalogStickState& stick) {
        if (stick.x != 0 || stick.y != 0)
            out = stick;
    };
    for (const HidNpadIdType id : kNpadIds) {
        const uint32_t style = hidGetNpadStyleSet(id);
        if (style == 0)
            continue;
        HidNpadCommonState state{};
        if (readNpadState(id, style, state) == 0
            || !(state.attributes & HidNpadAttribute_IsConnected))
            continue;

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
        if (leftJoyCon || rightJoyCon) {
            const uint32_t bit = id == HidNpadIdType_Handheld
                ? (1u << 9) : (1u << static_cast<uint32_t>(id));
            if (!(m_loggedSingleJoyCons & bit)) {
                m_loggedSingleJoyCons |= bit;
                GpuDevice::logGpu("[input] single %s Joy-Con on npad %u: sideways mapping",
                                  leftJoyCon ? "left" : "right", static_cast<unsigned>(id));
            }
            HidAnalogStickState stick{};
            held |= mapSidewaysJoyCon(state, leftJoyCon, stick);
            takeMoving(ls, stick);
            continue;
        }
        held |= state.buttons;
        takeMoving(ls, state.analog_stick_l);
        takeMoving(rs, state.analog_stick_r);
    }
    held = rotateDirectionBits(held, m_displayOrientation);
    m_kDown = held & ~m_kHeld;
    m_kUp   = m_kHeld & ~held;
    m_kHeld = held;

    m_lx = ls.x / 32767.f;
    m_ly = ls.y / 32767.f;
    m_rx = rs.x / 32767.f;
    m_ry = rs.y / 32767.f;

    // Flip-Grip: sticks are expressed in logical-canvas axes too. These are the
    // exact inverse of the renderer projection (and of the touch unrotation
    // below); one negated axis on any case turned the stick into a mirror, so
    // pushing toward the top of the rotated UI moved the focus the wrong way.
    if (m_displayOrientation != DisplayOrientation::Landscape0) {
        const float slx = m_lx, sly = m_ly, srx = m_rx, sry = m_ry;
        switch (m_displayOrientation) {
            case DisplayOrientation::Rot90:
                m_lx = sly; m_ly = slx; m_rx = sry; m_ry = srx; break;
            case DisplayOrientation::Rot180:
                m_lx = -slx; m_ly = sly; m_rx = -srx; m_ry = sry; break;
            case DisplayOrientation::Rot270:
                m_lx = -sly; m_ly = -slx; m_rx = -sry; m_ry = -srx; break;
            case DisplayOrientation::Landscape0:
            default:
                break;
        }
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

bool Input::hasUserActivity() const {
    constexpr float kActivityStickThreshold = 0.08f;
    return m_kDown != 0 || m_kUp != 0 || m_touching || m_touchDown || m_touchUp
        || std::abs(m_lx) >= kActivityStickThreshold
        || std::abs(m_ly) >= kActivityStickThreshold
        || std::abs(m_rx) >= kActivityStickThreshold
        || std::abs(m_ry) >= kActivityStickThreshold;
}

} // namespace nxui
