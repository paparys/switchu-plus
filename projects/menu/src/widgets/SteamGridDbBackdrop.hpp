#pragma once

#include "core/AppLayoutMode.hpp"

#include <nxui/core/Animation.hpp>
#include <nxui/core/ThreadPool.hpp>
#include <nxui/core/Texture.hpp>
#include <nxui/widgets/Widget.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <future>
#include <memory>
#include <optional>
#include <vector>

class SteamGridDbBackdrop final : public nxui::Widget {
public:
    SteamGridDbBackdrop(nxui::GpuDevice& gpu, nxui::Renderer& renderer,
                        nxui::ThreadPool* threadPool);

    void setEnabled(bool enabled);
    // False skips decoding and drawing the full-screen hero while keeping the
    // logo overlay. The next showTitle() re-decodes the current title.
    void setShowHero(bool show);
    // Canvas the per-game hero is decoded at: 1280x720 (Full), 960x540
    // (Balanced) or 640x360 (Fast), swapped for Flip-Grip portrait. Changing
    // it drops the uploaded sets so the next focus decodes at the new size.
    void setHeroCanvas(int width, int height);
    // Softens the per-game hero, 0..1. Applied on the decode worker, so the
    // uploaded pixels are already blurred and the render thread never pays for
    // it; changing it drops the sets so the next decode re-applies the amount.
    void setBlur(float strength);
    // Slow horizontal pan of the hero. The art is overscanned while drifting
    // so the pan never exposes an edge.
    void setDrift(bool enabled, int speedPercent);
    // Opacity of the dimmed grid hero. Grid layouts draw it as a wash over the
    // wallpaper; the pale Wii U and Wii walls need a little more so the
    // focused game's hero still reads.
    void setGridHeroAlpha(float alpha) {
        m_gridHeroAlpha = alpha < 0.f ? 0.f : (alpha > 1.f ? 1.f : alpha);
    }
    // Per-game hero fade-in, seconds. 0 makes the art appear on the frame its
    // upload completes.
    void setHeroFadeIn(float seconds);
    // Per-game hero alignment, each axis -100..100. 0 keeps the art centred;
    // positive X moves right, positive Y moves down.
    void setHeroOffset(int xPercent, int yPercent);
    // Drops every artwork cache (uploaded sets, decoded images and the list of
    // titles known to have none) so the next showTitle() re-reads the card.
    // Needed whenever SteamGridDB settings change what is available.
    void invalidateArtworkCaches();
    // Destroy hero/logo MemBlocks (FT NeedHeadroom). invalidateArtworkCaches
    // alone keeps GPU textures alive for crossfade reuse.
    void releaseGpuArtwork();
    void setLayoutMode(AppLayoutMode mode) { m_layoutMode = mode; }
    // Flip-Grip / Rot90/270: decode heroes onto a tall canvas.
    void setPortraitBackdrop(bool portrait);
    bool portraitBackdrop() const { return m_portraitBackdrop; }
    // True when a hero texture is on-screen at meaningful opacity.
    bool hasDisplayedHero() const;
    // True when the single-row hero has faded in far enough to hide the
    // wallpaper's animated shapes underneath it.
    bool coversWallpaper() const;
    // Average relative luminance of the current hero [0..1], or <0 if none.
    float displayedHeroLuminance() const;
    // Screen-space band the logo is centred in (single-row mode only).
    void setLogoArea(const nxui::Rect& area) { m_logoArea = area; }
    void setShowLogo(bool show) { m_showLogo = show; }
    void setPreloadTitles(std::vector<std::uint64_t> titleIds);
    // Pace neighbour hero/logo warm so return soft-land does not dump a burst
    // of 3.6MB SD reads the moment defer expires. 0 = as soon as free.
    void setPreloadMinInterval(float seconds);
    void setPreloadPaused(bool paused);
    // True while the carousel is moving. Hero decode and GPU upload wait until
    // the row settles so SD/GPU work cannot steal a frame from the scroll.
    // Entering the moving state also cancels a stale in-flight decode.
    void setNavigationBusy(bool busy);
    bool isArtworkBusy() const;
    // GPU bytes the uploaded hero/logo sets hold (both double-buffer slots).
    std::size_t gpuArtworkBytes() const;
    void showTitle(std::uint64_t titleId, bool forceReload = false);
    // Folder override/fallback: hero from one id, logo from another (0 = none).
    void showArtwork(std::uint64_t heroTitleId, std::uint64_t logoTitleId,
                     bool forceReload = false);

protected:
    void onUpdate(float dt) override;
    void onRender(nxui::Renderer& renderer) override;

private:
    struct ArtworkSet {
        nxui::Texture hero;
        nxui::Texture logo;
        std::uint64_t titleId = 0;
        // Logo source id; differs from titleId when a folder overrides one of
        // the two images.
        std::uint64_t logoTitleId = 0;
        // Orientation this set was decoded for (true = tall portrait canvas).
        bool portrait = false;
        // Canvas this set's hero was decoded at. A reduced one is upgraded to
        // the configured canvas once the selection stops moving.
        int canvasW = 0;
        int canvasH = 0;
        bool hasHero = false;
        bool hasLogo = false;
        // True when the hero's pixels already carry the bottom scrim, so the
        // per-frame full-screen gradient is skipped for this set.
        bool scrimBaked = false;
        float heroLuminance = -1.f;
        // Alignment this set was drawn with, so an outgoing crossfade keeps
        // its own position while the next title is aligned differently.
        int offsetX = 0;
        int offsetY = 0;
    };

    struct DecodedImage {
        std::vector<std::uint8_t> rgba;
        int width = 0;
        int height = 0;
    };

    struct DecodedArtwork {
        DecodedImage hero;
        DecodedImage logo;
        std::uint64_t titleId = 0; // hero source id
        std::uint64_t logoTitleId = 0;
        std::uint64_t generation = 0;
        long decodeMilliseconds = 0;
        bool scrimBaked = false;
        float heroLuminance = -1.f;
        bool portrait = false;
        bool logoOnly = false; // keep on-screen hero; replace logo only
    };

    struct DecodeState {
        DecodedArtwork artwork;
        std::atomic<bool> cancelled{false};
    };

    struct PendingDecode {
        std::shared_ptr<DecodeState> state;
        // Hero and logo decode independently. The logo is small and can overlap
        // the hero on another pool worker without changing either image.
        std::future<void> heroFuture;
        std::future<void> logoFuture;
    };

    static DecodedImage decodeImage(const std::string& path, int outputWidth,
                                    int outputHeight, bool fill,
                                    const std::atomic<bool>* cancel = nullptr,
                                    bool useCache = true, float focusX = 0.5f,
                                    float focusY = 0.5f, float zoom = 1.f);
    static float sampleLuminance(const DecodedImage& image);
    static nxui::Rect fillRect(const nxui::Texture& texture, const nxui::Rect& area,
                               float focusX = 0.5f, float focusY = 0.5f);
    static nxui::Rect containRect(const nxui::Texture& texture, const nxui::Rect& area);
    bool useFullHeroOpacity() const;
    nxui::Rect heroRectFor(const ArtworkSet& set,
                           const nxui::Texture& texture) const;
    void drawSetLogo(nxui::Renderer& renderer, const ArtworkSet& set,
                     float alpha) const;
    void drawSet(nxui::Renderer& renderer, const ArtworkSet& set, float alpha,
                 bool drawLogo = true) const;
    void startPendingDecode(std::uint64_t titleId, int canvasW, int canvasH,
                            bool useCache);
    void cancelPendingDecode();
    // Canvas / blur changes need the focused hero decoded and uploaded again.
    // Sliders fire on every step, so the work waits for the value to settle.
    void applyPendingSettingsRework();
    void beginCrossfade(int nextSet, std::uint64_t titleId, bool quick = false);
    // True while both the outgoing and incoming sets are drawn.
    bool crossfadeActive() const;
    // Shrink a large canvas for fast-scroll preview, keeping its aspect.
    void previewCanvas(int canvasW, int canvasH, int& outW, int& outH) const;
    // Hero fade, advanced from real elapsed seconds instead of an
    // AnimatedFloat: an AnimatedFloat tween is also stepped by
    // AnimationManager every frame, which ran the fade at twice the
    // configured speed and made the fade-in slider look inert.
    void startFade(float from, float maxDuration = -1.f);
    void snapFade(float value);
    bool hasGpuArtwork(std::uint64_t titleId) const;
    bool hasGpuArtwork(std::uint64_t titleId, bool portrait) const;
    bool hasDecodedArtwork(std::uint64_t titleId, bool portrait) const;
    // Try to apply the new orientation from warm GPU/CPU caches. Returns true
    // when the visible hero already matches (or is uploading) so the caller
    // does not need a forced showTitle reload.
    bool tryApplyOrientationCaches(std::uint64_t titleId);

    nxui::GpuDevice& m_gpu;
    nxui::Renderer& m_renderer;
    nxui::ThreadPool* m_threadPool = nullptr;
    std::array<ArtworkSet, 2> m_sets;
    int m_current = 0;
    bool m_enabled = true;
    bool m_showHero = true;
    std::uint64_t m_requestedTitleId = 0;
    std::uint64_t m_requestedLogoTitleId = 0;
    std::uint64_t m_requestGeneration = 0;
    std::uint64_t m_appliedGeneration = 0;
    float m_decodeDebounce = 0.f;
    std::optional<PendingDecode> m_pendingDecode;
    std::optional<DecodedArtwork> m_readyArtwork;
    std::vector<std::uint64_t> m_preloadTitleIds;
    std::vector<std::uint64_t> m_missingArtworkTitleIds;
    std::vector<DecodedArtwork> m_decodedCache;
    // Cruise neighbour warm (~3.5 MiB hero reads). 0 = as soon as free (too
    // aggressive on SD while browsing single-row with heroes).
    float m_preloadMinInterval = 0.35f;
    float m_preloadGapSec = 0.f;
    bool m_preloadPaused = false;
    bool m_navigationBusy = false;
    // Seconds left before a canvas/blur change is applied; coalesces a slider
    // drag into one decode instead of one per step.
    float m_settingsReworkDelay = 0.f;
    int m_heroCanvasW = 1280;
    int m_heroCanvasH = 720;
    float m_heroBlur = 0.f;
    float m_gridHeroAlpha = 0.24f;
    float m_heroFadeInSec = 3.0f;
    int m_heroOffsetX = 0;
    int m_heroOffsetY = 0;
    bool m_driftEnabled = false;
    int m_driftSpeed = 35;
    float m_driftPhase = 0.f;
    // Seconds the current selection has been on screen. Short means the user is
    // scrolling, so the next hero is decoded at the preview canvas.
    float m_sinceFocusChange = 10.f;
    int m_nextCanvasW = 1280;
    int m_nextCanvasH = 720;
    bool m_nextUseCache = true;
    AppLayoutMode m_layoutMode = AppLayoutMode::Grid;
    bool m_portraitBackdrop = false;
    // Band the logo is centred in while single-row mode is active. The app
    // raises it above the folder title bubble when a folder is open.
    nxui::Rect m_logoArea{370.f, 149.f, 540.f, 150.f};
    bool m_showLogo = true;
    bool m_showPreviousDuringCrossfade = false;
    // While the row is scrolling past titles without hero art, keep the last
    // hero instead of fading to the wallpaper at every step. The fade waits
    // until the selection settles.
    bool m_pendingNoArtworkClear = false;
    // After Flip-Grip / canvas aspect change: keep the last hero on screen
    // until the new-size decode uploads (avoids a theme-background hole).
    bool m_holdDisplayedHero = false;
    int m_heroW = 640;
    int m_heroH = 360;
    float m_fadeValue = 1.f;
    float m_fadeFrom = 1.f;
    float m_fadeElapsed = 0.f;
    float m_fadeDuration = 0.f;
    nxui::AnimatedFloat m_artworkOpacity{1.f};
    // One prefetched neighbour at 1280x720 (~3.5 MiB) instead of two at
    // 640x360. The two uploaded slots plus this entry are the whole budget.
    static constexpr std::size_t kDecodedCacheLimit = 1;
    static constexpr std::size_t kMissingCacheLimit = 64;
};
