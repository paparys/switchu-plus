#include <nxui/Application.hpp>
#include <nxui/Activity.hpp>
#include <nxui/core/Animation.hpp>
#include <nxui/core/GpuDevice.hpp>
#include <nxui/core/Renderer.hpp>
#include <nxui/core/Input.hpp>
#include <nxui/focus/FocusManager.hpp>
#include <switch.h>
#include <algorithm>
#include <cmath>

namespace nxui {

Application::~Application() {
    shutdown();
}

void Application::setActivity(std::unique_ptr<Activity> activity) {
    m_activity = std::move(activity);
    if (m_activity) m_activity->m_app = this;
}

void Application::requestActivity(std::unique_ptr<Activity> activity) {
    m_pendingActivity = std::move(activity);
    if (m_pendingActivity)
        m_pendingActivity->m_app = this;
}

bool Application::applyPendingActivity() {
    if (!m_pendingActivity)
        return true;

    AnimationManager::instance().clear();
    if (m_activity)
        m_activity->onDestroy();

    m_activity = std::move(m_pendingActivity);
    m_navHeldMask = 0;
    m_navHeldSec = 0.f;
    m_navRepeatSec = 0.f;

    if (m_activity) {
        m_activity->m_rootBox->setRect({0, 0, (float)m_gpu.width(), (float)m_gpu.height()});
        return m_activity->onCreate();
    }
    return true;
}

bool Application::initialize() {
    if (!m_gpu.initialize()) return false;

    m_renderer = std::make_unique<Renderer>(m_gpu);
    if (!m_renderer->initialize()) return false;

    m_input.initialize();

    // Present one clean frame immediately so that stale framebuffer
    // content from a previous process is never visible on screen.
    // Activities may replace the default black with a leave-frame splash.
    m_gpu.beginFrame();
    m_renderer->beginFrame();
    if (m_activity)
        m_activity->presentInitialFrame(*m_renderer);
    m_renderer->endFrame();
    m_gpu.endFrame();

    if (m_activity) {
        // Set the root box to cover the entire screen
        m_activity->m_rootBox->setRect({0, 0, (float)m_gpu.width(), (float)m_gpu.height()});
        if (!m_activity->onCreate()) return false;
    }
    return true;
}

// ══════════════════════════════════════════════════════════════════════════════
// Automatic input dispatch
// ══════════════════════════════════════════════════════════════════════════════

void Application::dispatchInput(float dt) {
    if (!m_activity) return;

    Widget* root = m_activity->focusRoot();
    if (!root) return;      // nullptr = all input blocked this frame

    auto& fm = m_activity->focusManager();

    // Keep focus constrained to the currently active input root.
    // Without this, stale focus from another UI layer (e.g. home grid while
    // settings/dialog is active) can still receive A/button dispatches.
    auto isUnderRoot = [root](Widget* w) {
        for (Widget* it = w; it != nullptr; it = it->parent()) {
            if (it == root) return true;
        }
        return false;
    };
    Widget* curFocus = fm.current();
    if (!curFocus || !isUnderRoot(curFocus)) {
        if (root->isFocusable()) {
            fm.setFocus(root);
        } else {
            std::vector<Widget*> focusables;
            root->collectFocusable(focusables);
            if (!focusables.empty())
                fm.setFocus(focusables[0]);
        }
    }

    // Debounced D-pad and stick navigation.
    // For each direction: if the focused widget has an action for that
    // D-pad/stick button, fire it (consumed). Otherwise navigate spatially.
    constexpr uint64_t kNavMask =
        static_cast<uint64_t>(Button::DLeft)   | static_cast<uint64_t>(Button::DRight)  |
        static_cast<uint64_t>(Button::DUp)     | static_cast<uint64_t>(Button::DDown)   |
        static_cast<uint64_t>(Button::LStickL) | static_cast<uint64_t>(Button::LStickR) |
        static_cast<uint64_t>(Button::LStickU) | static_cast<uint64_t>(Button::LStickD) |
        static_cast<uint64_t>(Button::RStickL) | static_cast<uint64_t>(Button::RStickR) |
        static_cast<uint64_t>(Button::RStickU) | static_cast<uint64_t>(Button::RStickD);
    uint64_t heldMask = 0;
    uint64_t pressedMask = 0;
    for (Button button : {Button::DLeft, Button::DRight, Button::DUp, Button::DDown,
                          Button::LStickL, Button::LStickR, Button::LStickU, Button::LStickD,
                          Button::RStickL, Button::RStickR, Button::RStickU, Button::RStickD}) {
        const uint64_t bit = static_cast<uint64_t>(button);
        if (m_input.isHeld(button)) heldMask |= bit;
        if (m_input.isDown(button)) pressedMask |= bit;
    }

    constexpr uint64_t kStickMask =
        static_cast<uint64_t>(Button::LStickL) | static_cast<uint64_t>(Button::LStickR) |
        static_cast<uint64_t>(Button::LStickU) | static_cast<uint64_t>(Button::LStickD) |
        static_cast<uint64_t>(Button::RStickL) | static_cast<uint64_t>(Button::RStickR) |
        static_cast<uint64_t>(Button::RStickU) | static_cast<uint64_t>(Button::RStickD);
    // Circling the stick changes the held direction every few frames and each
    // change used to be an immediate step. For the stick alone, a direction
    // change only moves again after a short gap since the last step. The gap
    // is in seconds so a 120 Hz loop keeps the same feel as 60 Hz.
    constexpr float kStickMinStepSec = 10.f / 60.f;
    constexpr float kNavInitialRepeatSec = 20.f / 60.f;
    if (m_navSinceStepSec < 1000.f)
        m_navSinceStepSec = std::min(m_navSinceStepSec + dt, 1000.f);
    const bool stickOnly = heldMask != 0 && (heldMask & ~kStickMask) == 0;

    bool dispatchNavigation = false;
    if (heldMask == 0) {
        m_navHeldMask = 0;
        m_navHeldSec = 0.f;
        m_navRepeatSec = 0.f;
    } else if ((pressedMask != 0 || heldMask != m_navHeldMask) && stickOnly &&
               m_navSinceStepSec < kStickMinStepSec) {
        m_navHeldMask = heldMask;
    } else if (pressedMask != 0 || heldMask != m_navHeldMask) {
        // The first step is immediate, followed by a deliberate pause. This
        // keeps a normal press precise and makes the start of a hold calmer.
        m_navHeldMask = heldMask;
        m_navHeldSec = 0.f;
        m_navRepeatSec = kNavInitialRepeatSec;
        dispatchNavigation = true;
    } else {
        m_navHeldSec += dt;
        if (m_navRepeatSec > 0.f)
            m_navRepeatSec -= dt;
        if (m_navRepeatSec <= 0.f) {
            dispatchNavigation = true;
            // Ease the repeat interval down smoothly while the direction stays
            // held: ~6 moves/s at first, ~10 moves/s after about two seconds.
            // The cap leaves enough time for artwork streaming to catch up.
            // A held analog stick is much easier to overshoot with than the
            // D-pad, so it repeats slower (~4 to ~6 moves/s).
            const float holdSec = std::max(0.f, m_navHeldSec);
            if (stickOnly) {
                const float fast = 10.f / 60.f;
                const float slow = 16.f / 60.f;
                m_navRepeatSec = fast + (slow - fast) * std::exp(-holdSec / 1.1f);
            } else {
                const float fast = 6.f / 60.f;
                const float slow = 10.f / 60.f;
                m_navRepeatSec = fast + (slow - fast) * std::exp(-holdSec / 0.9f);
            }
        }
    }

    if (dispatchNavigation) {
        m_navSinceStepSec = 0.f;

        Widget* cur = fm.current();

        // Hardware stick "buttons" light up on mild diagonals. Prefer the
        // dominant axis from the analog sample so a mostly-horizontal flick
        // with a little upward drift does not also step into top chrome.
        // D-pad is unaffected (always deliberate).
        // Ratio > 1 means vertical must clearly beat horizontal to count as UP.
        constexpr float kStickAxisDominance = 1.55f;
        const float lx = m_input.leftStickX();
        const float ly = m_input.leftStickY();
        const float rx = m_input.rightStickX();
        const float ry = m_input.rightStickY();
        const float ax = (std::abs(lx) >= std::abs(rx)) ? lx : rx;
        const float ay = (std::abs(ly) >= std::abs(ry)) ? ly : ry;
        const float absX = std::abs(ax);
        const float absY = std::abs(ay);
        const bool stickHorizOk = absX >= absY / kStickAxisDominance;
        const bool stickVertOk  = absY >= absX * kStickAxisDominance;

        auto tryDir = [&](Button dpad, Button leftStick, Button rightStick, FocusDirection dir) {
            bool dpadDown  = m_input.isHeld(dpad);
            bool leftStickDown = m_input.isHeld(leftStick);
            bool rightStickDown = m_input.isHeld(rightStick);

            const bool vertical = (dir == FocusDirection::UP || dir == FocusDirection::DOWN);
            if (vertical) {
                if (!stickVertOk) {
                    leftStickDown = false;
                    rightStickDown = false;
                }
            } else if (!stickHorizOk) {
                leftStickDown = false;
                rightStickDown = false;
            }

            if (!dpadDown && !leftStickDown && !rightStickDown) return;

            // Focused widget's action takes priority (no bubbling for D-pad)
            if (cur) {
                if (dpadDown && cur->fireAction(static_cast<uint64_t>(dpad))) return;
                if (leftStickDown && cur->fireAction(static_cast<uint64_t>(leftStick))) return;
                if (rightStickDown && cur->fireAction(static_cast<uint64_t>(rightStick))) return;
            }
            // Activity may swallow spatial D-pad steps during HOME overlay chords
            // (Ultrahand L+R+Y+D-pad) without delaying solo stick browsing.
            if (dpadDown && m_activity && !m_activity->allowDpadFocusNavigation(dpad))
                dpadDown = false;
            if (!dpadDown && !leftStickDown && !rightStickDown) return;
            fm.navigate(dir, root);
        };

        tryDir(Button::DLeft,  Button::LStickL, Button::RStickL, FocusDirection::LEFT);
        tryDir(Button::DRight, Button::LStickR, Button::RStickR, FocusDirection::RIGHT);
        tryDir(Button::DUp,    Button::LStickU, Button::RStickU, FocusDirection::UP);
        tryDir(Button::DDown,  Button::LStickD, Button::RStickD, FocusDirection::DOWN);
    }

    // Dispatch non-D-pad actions with parent bubbling.
    // Exclude D-pad buttons so they aren't fired a second time.
    constexpr uint64_t kA = static_cast<uint64_t>(Button::A);
    uint64_t actionExcludeMask = kNavMask;

    uint64_t consumed = fm.dispatchActions(m_input, actionExcludeMask);

    // Auto-activate with A.
    // If the focused widget didn't register an explicit addAction(A, ...),
    // fall through to the legacy activate() / setOnActivate() mechanism.
    if (!(consumed & kA) && m_input.isDown(Button::A)) {
        if (auto* w = fm.current())
            w->activate();
    }

    // Touch-based focus navigation.
    // Some screens own richer touch handling locally (drag/scroll/menus) and
    // should not also receive the generic focus-manager tap model.
    if (root->frameworkTouchEnabled())
        fm.handleTouch(m_input, root);
}

// ══════════════════════════════════════════════════════════════════════════════
// Main loop
// ══════════════════════════════════════════════════════════════════════════════

void Application::pumpAppletMessages() {
    // libnx caches applet state and dispatches it only when applet messages
    // are processed. This custom loop never called appletMainLoop(), so drain
    // what is pending here; appletGetMessage() waits with a zero timeout, so
    // this returns instead of blocking the frame.
    constexpr u32 kExitRequest = 4;   // AppletMessage_ExitRequest
    for (int i = 0; i < 32; ++i) {
        u32 msg = 0;
        if (R_FAILED(appletGetMessage(&msg)))
            break;
        appletProcessMessage(msg);
        if (msg == kExitRequest) {
            m_running = false;
            break;
        }
    }
}

void Application::invalidateDisplayPacing() {
    // The panel period and the lock decision describe one display handle. A new
    // one (wake, dock, capture remount) must be measured again.
    m_panelPeriodSec = 0.f;
    m_panelSampleCount = 0;
    m_panelRejects = 0;
    m_vsyncLocked = false;
    m_lastVsyncEndTick = 0;
    m_nextFrameTick = armGetSystemTick();
}

void Application::setTargetRefreshRate(int hz) {
    // A new rate retires the measured panel and the vblank-lock decision, so a
    // 60 -> 70 -> 60 change measures the output again instead of reusing it.
    invalidateDisplayPacing();
    if (hz <= 0) {
        // Auto: hand pacing back to the display vsync event and re-measure the
        // fallback period if the host has no usable event.
        m_manualPacing = false;
        m_displayPeriodSec = 0.f;
        m_periodSampleCount = 0;
        m_lastAcquireTick = 0;
        m_probeStartTick = 0;
        m_frameTicks = 0;
        m_nextFrameTick = armGetSystemTick();
        GpuDevice::logGpu("[pacing] refresh rate auto");
        return;
    }
    hz = std::clamp(hz, 30, 240);
    m_manualPacing = true;
    m_displayPeriodSec = 1.f / static_cast<float>(hz);
    m_periodSampleCount = 0;
    m_lastAcquireTick = 0;
    m_probeStartTick = 0;
    m_frameTicks = 0;
    m_nextFrameTick = armGetSystemTick();
    GpuDevice::logGpu("[pacing] refresh rate %d Hz (%.2f ms)",
                      hz, m_displayPeriodSec * 1000.f);
}

bool Application::paceManualOnVsync() {
    if (!m_frameWait)
        return false;

    const float target = m_displayPeriodSec;
    if (target <= 0.f)
        return false;
    const uint64_t tickFreq = armGetSystemTickFreq();

    // Once the panel is known, either wait whole refreshes or stay out of the
    // way and let the timer hit a rate the panel cannot divide.
    if (m_panelPeriodSec > 0.f) {
        if (!m_vsyncLocked)
            return false;
        int steps = static_cast<int>(std::lround(target / m_panelPeriodSec));
        if (steps < 1)
            steps = 1;
        for (int i = 0; i < steps; ++i) {
            const uint64_t before = armGetSystemTick();
            if (!m_frameWait())
                return false;
            // The callback reports its own timeout as success, so a wait much
            // longer than one refresh means the event is gone. Distrust it and
            // hand pacing back to the timer instead of spinning on it.
            if (tickFreq > 0
                && static_cast<float>(armGetSystemTick() - before)
                       / static_cast<float>(tickFreq)
                       > m_panelPeriodSec * 2.f + 0.002f) {
                m_vsyncLocked = false;
                m_lastVsyncEndTick = 0;
                return false;
            }
        }
        return true;
    }
    // The panel period was measured but no refresh fit the target (a rate above
    // the panel, or no usable clock): the timer owns every frame from here.
    if (m_panelSampleCount >= kPanelSamples)
        return false;

    if (!m_frameWait())
        return false;
    const uint64_t ended = armGetSystemTick();
    if (tickFreq == 0)
        return true;

    // Time vblank to vblank. The frame work sits between two waits, so timing
    // one wait alone would report (period - work) and could never match the
    // panel; the gap between two wait ends is the panel period itself.
    if (m_lastVsyncEndTick != 0) {
        const float interval = static_cast<float>(ended - m_lastVsyncEndTick)
                             / static_cast<float>(tickFreq);
        // One refresh of a 48..166 Hz output. A longer gap means a vblank was
        // missed (a hitch) or the wait timed out: skip that sample and retry
        // rather than throwing away the good ones.
        if (interval >= 0.006f && interval <= 0.021f) {
            m_panelSamples[m_panelSampleCount++] = interval;
            if (m_panelSampleCount >= kPanelSamples) {
                // Median: a single hitched sample must not set the period.
                std::sort(m_panelSamples, m_panelSamples + kPanelSamples);
                m_panelPeriodSec = m_panelSamples[kPanelSamples / 2];
                const int steps = std::max(1, static_cast<int>(
                    std::lround(target / m_panelPeriodSec)));
                const float locked = static_cast<float>(steps) * m_panelPeriodSec;
                m_vsyncLocked = std::abs(target - locked) <= 0.02f * target;
                GpuDevice::logGpu(
                    "[pacing] panel %.2f ms (%.1f Hz); %d Hz %s vblank",
                    m_panelPeriodSec * 1000.f, 1.f / m_panelPeriodSec,
                    static_cast<int>(std::lround(1.f / target)),
                    m_vsyncLocked ? "locked to" : "not a multiple of");
            }
        } else if (++m_panelRejects > 30) {
            // No usable vblank clock at all: let the timer pace.
            m_panelSampleCount = kPanelSamples;
            m_panelPeriodSec = 0.f;
            m_vsyncLocked = false;
            m_lastVsyncEndTick = 0;
            return true;
        }
    }
    m_lastVsyncEndTick = ended;
    return true;
}

void Application::paceFrame() {
    // Prefer the display's own vsync: one wake per refresh, so a 60 Hz panel
    // stays at 60 and a higher-refresh output really runs faster. Waiting here
    // also stops the CPU queueing frames ahead of the panel, which is what made
    // the old unpaced loop alternate between fast and doubled ticks.
    if (m_frameWait) {
        if (!m_manualPacing) {
            if (m_frameWait())
                return;
        } else if (paceManualOnVsync()) {
            return;
        }
    }

    // Fallback (no vi event, PC preview, or a failed display handle). On
    // deko3d, let the swapchain reveal the panel period before pinning the
    // loop: five blocked acquires are enough, so this follows 70 Hz (or any
    // other rate) instead of assuming 60. The two-second cap covers a host
    // where acquire never blocks because rendering itself is the bottleneck.
    const uint64_t tickFreq = armGetSystemTickFreq();
    if (tickFreq == 0)
        return;

    if (m_displayPeriodSec <= 0.f) {
#ifdef NXUI_BACKEND_DEKO3D
        const uint64_t probeNow = armGetSystemTick();
        if (m_probeStartTick == 0)
            m_probeStartTick = probeNow;
        if (m_periodSampleCount < 5 && probeNow - m_probeStartTick < tickFreq * 2)
            return;
        if (m_periodSampleCount >= 5) {
            std::sort(m_periodSamples, m_periodSamples + 5);
            // A slow startup must not pin the fallback below the panel rate.
            // Anything slower than 50 Hz is render-bound, so keep 60 there.
            const float measured = m_periodSamples[2];
            m_displayPeriodSec = (measured > 0.f && measured <= 0.020f)
                                     ? measured
                                     : (1.f / 60.f);
        } else {
            m_displayPeriodSec = 1.f / 60.f;
        }
        GpuDevice::logGpu("[pacing] fallback display period %.2f ms (%.1f Hz)",
                          m_displayPeriodSec * 1000.f,
                          m_displayPeriodSec > 0.f ? 1.f / m_displayPeriodSec : 0.f);
        m_frameTicks = 0;
        m_nextFrameTick = armGetSystemTick();
#else
        m_displayPeriodSec = 1.f / 60.f;
#endif
    }

    uint64_t periodTicks = static_cast<uint64_t>(tickFreq * m_displayPeriodSec);
    if (periodTicks == 0)
        periodTicks = 1;
    // Re-arm only when the period moves by more than 5% (dock/undock or a
    // different output), so the timer is not reset on every frame.
    if (m_frameTicks == 0 ||
        periodTicks + periodTicks / 20 < m_frameTicks ||
        periodTicks > m_frameTicks + m_frameTicks / 20) {
        m_frameTicks = periodTicks;
        m_nextFrameTick = armGetSystemTick();
    }

    const uint64_t now = armGetSystemTick();
    if (m_nextFrameTick > now) {
        const uint64_t ahead = m_nextFrameTick - now;
        if (ahead > m_frameTicks / 4) {
            // Leave a sliver so the sleep never overshoots into the next vsync.
            const uint64_t sleepTicks = ahead - m_frameTicks / 16;
            svcSleepThread(sleepTicks * 1000000000ull / tickFreq);
        }
    } else if (now - m_nextFrameTick > m_frameTicks * 2) {
        m_nextFrameTick = now;   // fell behind: drop the backlog
    }
    m_nextFrameTick += m_frameTicks;
}

void Application::run() {
    uint64_t prevTick = armGetSystemTick();
    // Rolling frame cost, logged once per ~2 s. Keeping update and present
    // separate distinguishes a CPU-bound activity from a GPU-bound frame
    // without the ImGui overlay, which stalls the queue with waitIdle().
    const double tickFreq = static_cast<double>(armGetSystemTickFreq());
    double perfFrameMs = 0.0;
    double perfUpdateMs = 0.0;
    float perfWorstMs = 0.f;
    std::uint32_t perfFrames = 0;

    while (m_running) {
        pumpAppletMessages();

        uint64_t nowTick = armGetSystemTick();
        float dt = static_cast<float>(nowTick - prevTick)
                 / static_cast<float>(armGetSystemTickFreq());
        prevTick = nowTick;
        if (dt > 0.1f) dt = 0.016f;

        if (m_sleeping) {
            // The console is asleep: nothing is on screen, so stop submitting
            // frames and stop touching input. The activity still gets a slow
            // tick because that is where the sleep/wake notification from the
            // daemon is read; anything else it does is skipped on its side.
            if (m_activity)
                m_activity->onUpdate(dt);
            // If onUpdate cleared sleeping (wake), fall through and present
            // immediately — don't burn another 50ms before the first frame.
            if (m_sleeping) {
                svcSleepThread(50'000'000ULL);
                prevTick = armGetSystemTick();
                continue;
            }
            prevTick = armGetSystemTick();
        }

        m_input.update();
        dispatchInput(dt);

        if (m_activity) {
            const uint64_t updateStart = armGetSystemTick();
            m_activity->onUpdate(dt);
            perfUpdateMs += static_cast<double>(armGetSystemTick() - updateStart)
                          * 1000.0 / tickFreq;
            if (!applyPendingActivity()) {
                m_running = false;
                break;
            }
            m_activity->m_rootBox->update(dt);

            if (m_renderEnabled) {
                // Present every frame. The old idle throttle skipped every other
                // frame and slept 16 ms after two seconds without input, putting
                // a stationary menu on a 30 Hz cadence that also drifted against
                // vsync. Input latency matters more than the idle submission.
                const uint64_t frameStart = armGetSystemTick();
                m_gpu.beginFrame();
                const uint64_t acquireEnd = armGetSystemTick();
#ifdef NXUI_BACKEND_DEKO3D
                // With three swapchain images, acquireImage blocks until the
                // compositor releases one, i.e. one display refresh. Only
                // blocked acquires measure the period; the first frames and
                // free-buffer frames would otherwise skew it short.
                if (m_displayPeriodSec <= 0.f && m_periodSampleCount < 5 &&
                    static_cast<double>(acquireEnd - frameStart) * 1000.0 / tickFreq >= 0.5) {
                    if (m_lastAcquireTick != 0) {
                        const double intervalMs =
                            static_cast<double>(acquireEnd - m_lastAcquireTick) * 1000.0 / tickFreq;
                        if (intervalMs >= 4.0 && intervalMs <= 50.0)
                            m_periodSamples[m_periodSampleCount++] =
                                static_cast<float>(intervalMs / 1000.0);
                    }
                    m_lastAcquireTick = acquireEnd;
                } else if (m_displayPeriodSec <= 0.f) {
                    m_lastAcquireTick = 0;
                }
#endif
                const uint64_t renderStart = armGetSystemTick();
                m_renderer->beginFrame();
                m_activity->m_rootBox->render(*m_renderer);
                m_activity->onRender(*m_renderer);
                m_renderer->endFrame();
                m_gpu.endFrame();
                m_activity->onAfterPresent(*m_renderer);

                const double frameMs =
                    static_cast<double>(armGetSystemTick() - frameStart) * 1000.0 / tickFreq;
                perfFrameMs += frameMs;
                if (frameMs > perfWorstMs) perfWorstMs = static_cast<float>(frameMs);
                if (++perfFrames >= 120) {
                    GpuDevice::logGpu(
                        "[perf] 120f avg=%.2fms update=%.2fms worst=%.2fms draws=%u verts=%u",
                        perfFrameMs / perfFrames, perfUpdateMs / perfFrames,
                        perfWorstMs, m_renderer->drawCallCount(),
                        m_renderer->vertexCount());
                    perfFrameMs = 0.0;
                    perfUpdateMs = 0.0;
                    perfWorstMs = 0.f;
                    perfFrames = 0;
                }
            } else {
                // Yield CPU while another app owns the foreground.
                svcSleepThread(100000000LL); // 100 ms
            }
        }

        paceFrame();
    }
}

void Application::shutdown() {
    // Clear all pending animations before destroying the activity so that
    // tween callbacks don't fire on already-destroyed widgets.
    AnimationManager::instance().clear();

    m_input.shutdown();

    if (m_activity) {
        m_activity->onDestroy();
        m_activity.reset();
    }
    m_pendingActivity.reset();
    m_renderer.reset();
    m_gpu.shutdown();
}

} // namespace nxui
