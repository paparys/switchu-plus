#pragma once
#include <nxui/core/GpuDevice.hpp>
#include <nxui/core/Renderer.hpp>
#include <nxui/core/Input.hpp>
#include <functional>
#include <memory>

namespace nxui {

class Activity;

/// Main-loop timing, reported every kFrameStatsWindowSec and for single slow frames.
struct FrameStats {
    bool     slowFrame   = false; // one frame over budget, not a window summary
    uint32_t frames      = 0;     // presented frames in the window
    float    seconds     = 0.f;   // window length
    float    avgMs       = 0.f;   // average frame interval
    float    maxMs       = 0.f;   // worst frame interval
    uint32_t missed      = 0;     // intervals that missed their vblank
    float    maxUpdateMs = 0.f;   // input + activity/widget update
    float    maxRenderMs = 0.f;   // record + submit + present (vblank wait excluded)
    uint32_t idleFrames  = 0;     // frames presented at the idle half rate
};

/// Top-level application object.
/// Owns the GPU device, Renderer, and Input, runs the main loop,
/// and delegates lifecycle events to the attached Activity.
///
/// Usage:
///   nxui::Application app;
///   app.setActivity(std::make_unique<MyActivity>());
///   if (app.initialize()) app.run();
///   app.shutdown();
class Application {
public:
    Application() = default;
    ~Application();

    /// Attach the main activity. Must be called before initialize().
    void setActivity(std::unique_ptr<Activity> activity);

    /// Queue an activity change from inside the main loop.
    void requestActivity(std::unique_ptr<Activity> activity);

    /// Initialise GPU, Renderer, Input, then call activity->onCreate().
    bool initialize();

    /// Enter the main loop (blocks until requestExit() is called).
    void run();

    /// Shutdown: activity->onDestroy(), then GPU/Renderer cleanup.
    void shutdown();

    // Accessors used by Activity
    GpuDevice& gpu()       { return m_gpu; }
    Renderer&  renderer()  { return *m_renderer; }
    Input&     input()     { return m_input; }

    void requestExit()       { m_running = false; }
    bool isRunning() const   { return m_running; }

    /// Disable/enable GPU rendering.  When disabled the main loop still
    /// runs input + update, but skips beginFrame/endFrame so the GPU is
    /// free for whichever app currently owns the foreground.
    void setRenderEnabled(bool e) { m_renderEnabled = e; }
    bool renderEnabled() const    { return m_renderEnabled; }

    /// Low-power console sleep.  No frame is presented, no input is dispatched
    /// and the loop parks on a 50 ms tick; the activity is still updated slowly
    /// so it can read the wake notification and resume.
    void setSleeping(bool s) { m_sleeping = s; }
    bool sleeping() const    { return m_sleeping; }

    /// Receives frame timing (called on the main thread).
    void setFrameStatsSink(std::function<void(const FrameStats&)> sink) {
        m_frameStatsSink = std::move(sink);
    }

    /// Blocks until the display's next vblank. Return false when the host has
    /// no vsync source and the built-in timer should pace instead.
    void setFrameWaitCallback(std::function<bool()> callback) {
        m_frameWait = std::move(callback);
    }

    /// Fixed frame-pacing target in Hz. 0 follows the display's vsync event;
    /// a non-zero rate ticks the software timer at that rate instead, so the
    /// menu can hold e.g. 70 Hz without depending on the vi clock.
    void setTargetRefreshRate(int hz);

private:
    std::function<void(const FrameStats&)> m_frameStatsSink;
    std::function<bool()> m_frameWait;
    void dispatchInput(float dt);
    bool applyPendingActivity();
    void pumpAppletMessages();
    void paceFrame();

    GpuDevice  m_gpu;
    std::unique_ptr<Renderer> m_renderer;
    Input      m_input;

    std::unique_ptr<Activity> m_activity;
    std::unique_ptr<Activity> m_pendingActivity;
    bool m_running = true;
    bool m_renderEnabled = true;
    bool m_sleeping = false;
    // Loop pacing. The display vsync callback, when present, paces at the
    // panel's real refresh; this timer is only the fallback.
    uint64_t m_nextFrameTick = 0;
    uint64_t m_frameTicks = 0;
    // Fallback pacing: five blocked swapchain acquires reveal the real display
    // period, so a 70 Hz output is not clamped to 60 when the vi event is
    // unavailable.
    float m_periodSamples[5] = {};
    int m_periodSampleCount = 0;
    float m_displayPeriodSec = 0.f;
    // True when the user pinned a rate: the vsync wait and the probe are
    // skipped and the timer holds m_displayPeriodSec.
    bool  m_manualPacing = false;
    uint64_t m_lastAcquireTick = 0;
    uint64_t m_probeStartTick = 0;
    // Navigation repeat is time-based so 120 Hz does not double its speed.
    uint64_t m_navHeldMask = 0;
    float m_navHeldSec = 0.f;
    float m_navRepeatSec = 0.f;
    float m_navSinceStepSec = 1000.f;
};

} // namespace nxui
