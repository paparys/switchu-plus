#include "SteamGridDbBackdrop.hpp"

#include <utility>

#include "steamgriddb/ArtworkCache.hpp"
#include "steamgriddb/SteamGridDbManager.hpp"
#include "core/DebugLog.hpp"

#include <nxui/core/Renderer.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>

namespace {

// True when both orientation slots resolve to the same crop, so a rotate can
// retag the uploaded set instead of decoding it again.
bool presentationEqual(const SteamGridDbManager::HeroPresentation& a,
                       const SteamGridDbManager::HeroPresentation& b) {
    constexpr float kEps = 0.0005f;
    return a.fill == b.fill
        && std::abs(a.focusX - b.focusX) <= kEps
        && std::abs(a.focusY - b.focusY) <= kEps
        && std::abs(a.activeZoom() - b.activeZoom()) <= kEps;
}

// Cheap existence probe for the decoded hero at the backdrop's canvas. When it
// is already on the card the worker only has to read it back, so the focus
// debounce can be skipped and the hero shows a couple of frames sooner.
// Canvas a fast-scroll preview is decoded at. Decoding straight from the
// source at this size beats reading the full cache off the SD card, and the
// result is replaced by the configured canvas once the selection settles.
constexpr int kPreviewCanvasW = 960;
constexpr int kPreviewCanvasH = 540;

// A settings slider fires on every step, and applying a step costs a full hero
// decode plus a multi-megabyte upload. Waiting for the value to be still this
// long turns a drag into one rework instead of one per tick.
constexpr float kSettingsReworkDelaySec = 0.22f;

// Per-game hero fade curve. outCubic delivered most of the brightness in
// the first fifth of the configured time, so a 3 s fade read as a 0.5 s pop
// and moving the slider past ~2 s changed almost nothing. Smoothing both
// ends makes the fade spend the time it was given.
float heroFadeEase(float t) {
    t = std::clamp(t, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

// Hero blur runs on the decode worker, so a slider change never costs the
// render thread a frame. The image is box-averaged down to a quarter, blurred
// there with three sliding-window passes and scaled back up: a quarter canvas
// is 1/16th of the pixels per pass, and the result is indistinguishable from a
// full-size blur because it is soft to begin with.
void blurRgba(std::vector<std::uint8_t>& rgba, int width, int height, float strength) {
    if (strength <= 0.001f || width < 8 || height < 8)
        return;
    if (rgba.size() != static_cast<std::size_t>(width) * height * 4u)
        return;

    const int sw = std::max(4, width / 4);
    const int sh = std::max(4, height / 4);
    // Reused across decodes. A slider change re-blurs the focused hero, and two
    // fresh ~324 KB buffers per pass was allocator traffic on the same worker
    // that carries the decode. Every pixel is written below, so no stale data.
    static thread_local std::vector<std::uint8_t> small;
    static thread_local std::vector<std::uint8_t> scratch;
    small.resize(static_cast<std::size_t>(sw) * sh * 4u);
    for (int y = 0; y < sh; ++y) {
        const int y0 = y * height / sh;
        const int y1 = std::max(y0 + 1, (y + 1) * height / sh);
        for (int x = 0; x < sw; ++x) {
            const int x0 = x * width / sw;
            const int x1 = std::max(x0 + 1, (x + 1) * width / sw);
            std::uint32_t acc[4] = {0, 0, 0, 0};
            for (int sy = y0; sy < y1; ++sy) {
                const std::uint8_t* row = rgba.data()
                    + static_cast<std::size_t>(sy) * width * 4u;
                for (int sx = x0; sx < x1; ++sx)
                    for (int c = 0; c < 4; ++c)
                        acc[c] += row[sx * 4 + c];
            }
            const std::uint32_t n = static_cast<std::uint32_t>((y1 - y0) * (x1 - x0));
            std::uint8_t* dst = small.data()
                + (static_cast<std::size_t>(y) * sw + x) * 4u;
            for (int c = 0; c < 4; ++c)
                dst[c] = static_cast<std::uint8_t>(acc[c] / n);
        }
    }

    // A single quarter-res box pass is already visible on its own, so the bottom
    // of the slider must not jump straight to it: the first fifth fades the
    // blurred result in against the sharp original, and only past that does the
    // radius grow. That keeps 1-15% reading as a gentle softening instead of
    // "blur switched on".
    const float t = std::clamp(strength, 0.f, 1.f);
    const float fade = std::clamp(t / 0.20f, 0.f, 1.f);
    const float growth = std::clamp((t - 0.15f) / 0.85f, 0.f, 1.f);
    const int radius = 1 + static_cast<int>(std::lround(growth * 8.f));
    const std::uint32_t count = static_cast<std::uint32_t>(radius * 2 + 1);
    scratch.resize(small.size());
    for (int pass = 0; pass < 3; ++pass) {
        for (int y = 0; y < sh; ++y) {
            const std::uint8_t* src = small.data()
                + static_cast<std::size_t>(y) * sw * 4u;
            std::uint8_t* dst = scratch.data()
                + static_cast<std::size_t>(y) * sw * 4u;
            std::uint32_t sum[4] = {0, 0, 0, 0};
            for (int i = -radius; i <= radius; ++i) {
                const int x = std::clamp(i, 0, sw - 1);
                for (int c = 0; c < 4; ++c) sum[c] += src[x * 4 + c];
            }
            for (int x = 0; x < sw; ++x) {
                for (int c = 0; c < 4; ++c)
                    dst[x * 4 + c] = static_cast<std::uint8_t>(sum[c] / count);
                const int addX = std::min(x + radius + 1, sw - 1);
                const int subX = std::max(x - radius, 0);
                for (int c = 0; c < 4; ++c) {
                    sum[c] += src[addX * 4 + c];
                    sum[c] -= src[subX * 4 + c];
                }
            }
        }
        for (int x = 0; x < sw; ++x) {
            std::uint32_t sum[4] = {0, 0, 0, 0};
            for (int i = -radius; i <= radius; ++i) {
                const int y = std::clamp(i, 0, sh - 1);
                const std::uint8_t* px = scratch.data()
                    + (static_cast<std::size_t>(y) * sw + x) * 4u;
                for (int c = 0; c < 4; ++c) sum[c] += px[c];
            }
            for (int y = 0; y < sh; ++y) {
                std::uint8_t* dst = small.data()
                    + (static_cast<std::size_t>(y) * sw + x) * 4u;
                for (int c = 0; c < 4; ++c)
                    dst[c] = static_cast<std::uint8_t>(sum[c] / count);
                const int addY = std::min(y + radius + 1, sh - 1);
                const int subY = std::max(y - radius, 0);
                const std::uint8_t* addPx = scratch.data()
                    + (static_cast<std::size_t>(addY) * sw + x) * 4u;
                const std::uint8_t* subPx = scratch.data()
                    + (static_cast<std::size_t>(subY) * sw + x) * 4u;
                for (int c = 0; c < 4; ++c) {
                    sum[c] += addPx[c];
                    sum[c] -= subPx[c];
                }
            }
        }
    }

    for (int y = 0; y < height; ++y) {
        const float sy = (static_cast<float>(y) + 0.5f) * sh / height - 0.5f;
        const int y0 = std::clamp(static_cast<int>(std::floor(sy)), 0, sh - 1);
        const int y1 = std::min(y0 + 1, sh - 1);
        const float fy = std::clamp(sy - static_cast<float>(y0), 0.f, 1.f);
        std::uint8_t* dst = rgba.data() + static_cast<std::size_t>(y) * width * 4u;
        for (int x = 0; x < width; ++x) {
            const float sx = (static_cast<float>(x) + 0.5f) * sw / width - 0.5f;
            const int x0 = std::clamp(static_cast<int>(std::floor(sx)), 0, sw - 1);
            const int x1 = std::min(x0 + 1, sw - 1);
            const float fx = std::clamp(sx - static_cast<float>(x0), 0.f, 1.f);
            const std::uint8_t* p00 = small.data()
                + (static_cast<std::size_t>(y0) * sw + x0) * 4u;
            const std::uint8_t* p10 = small.data()
                + (static_cast<std::size_t>(y0) * sw + x1) * 4u;
            const std::uint8_t* p01 = small.data()
                + (static_cast<std::size_t>(y1) * sw + x0) * 4u;
            const std::uint8_t* p11 = small.data()
                + (static_cast<std::size_t>(y1) * sw + x1) * 4u;
            for (int c = 0; c < 4; ++c) {
                const float top = p00[c] + (p10[c] - p00[c]) * fx;
                const float bottom = p01[c] + (p11[c] - p01[c]) * fx;
                const float blurred = std::clamp(top + (bottom - top) * fy, 0.f, 255.f);
                // Read the untouched pixel before overwriting it, so the fade-in
                // always blends against the sharp hero, not against an earlier
                // channel's result.
                const float original = static_cast<float>(dst[x * 4 + c]);
                dst[x * 4 + c] = static_cast<std::uint8_t>(
                    original + (blurred - original) * fade + 0.5f);
            }
        }
    }
}

} // namespace

SteamGridDbBackdrop::SteamGridDbBackdrop(nxui::GpuDevice& gpu,
                                         nxui::Renderer& renderer,
                                         nxui::ThreadPool* threadPool)
    : m_gpu(gpu), m_renderer(renderer), m_threadPool(threadPool) {
    setRect({0.f, 0.f, 1280.f, 720.f});
    setFocusable(false);
    setFrameworkTouchEnabled(false);
    snapFade(1.f);
}

void SteamGridDbBackdrop::setEnabled(bool enabled) {
    m_enabled = enabled;
    if (!enabled)
        cancelPendingDecode();
    setVisible(enabled);
}

void SteamGridDbBackdrop::setShowHero(bool show) {
    if (m_showHero == show)
        return;
    m_showHero = show;
    // Drop any hero decode or upload in flight, and hide the hero already in
    // the front buffer immediately. Logo-only sets stay usable until the next
    // showTitle() replaces them.
    cancelPendingDecode();
    m_readyArtwork.reset();
    m_showPreviousDuringCrossfade = false;
    m_pendingNoArtworkClear = false;
    m_holdDisplayedHero = false;
    m_decodedCache.clear();
    m_missingArtworkTitleIds.clear();
    for (auto& set : m_sets) {
        set.hasHero = false;
        set.heroLuminance = -1.f;
    }
    DebugLog::log("[steamgriddb-ui] hero artwork enabled=%d", show ? 1 : 0);
}

void SteamGridDbBackdrop::setHeroCanvas(int width, int height) {
    // Portrait canvases are the landscape size with the axes swapped, so the
    // tall side must be allowed above 720 and the short side below 320.
    const int shortSide = std::clamp(std::min(width, height), 180, 720);
    const int longSide = std::clamp(std::max(width, height), 320, 1280);
    const int w = (width >= height) ? longSide : shortSide;
    const int h = (width >= height) ? shortSide : longSide;
    if (w == m_heroCanvasW && h == m_heroCanvasH)
        return;
    m_heroCanvasW = w;
    m_heroCanvasH = h;
    // The uploaded sets are the old size and the pending decode has the old
    // canvas baked in, so both are dropped — once the slider stops moving.
    m_settingsReworkDelay = kSettingsReworkDelaySec;
    DebugLog::log("[steamgriddb-ui] hero canvas %dx%d", m_heroCanvasW, m_heroCanvasH);
}

void SteamGridDbBackdrop::setBlur(float strength) {
    const float value = std::clamp(strength, 0.f, 1.f);
    if (std::abs(value - m_heroBlur) < 0.001f)
        return;
    m_heroBlur = value;
    // The disk cache holds unblurred pixels, so the uploaded art has to be
    // decoded again. Applied after the drag settles, not per step.
    m_settingsReworkDelay = kSettingsReworkDelaySec;
    DebugLog::log("[steamgriddb-ui] hero blur %.2f", m_heroBlur);
}

void SteamGridDbBackdrop::setDrift(bool enabled, int speedPercent) {
    m_driftSpeed = std::clamp(speedPercent, 1, 100);
    if (enabled && !m_driftEnabled)
        m_driftPhase = 0.f;
    const bool changed = m_driftEnabled != enabled || m_driftSpeed != speedPercent;
    m_driftEnabled = enabled;
    if (changed)
        DebugLog::log("[steamgriddb-ui] drift enabled=%d speed=%d", enabled ? 1 : 0,
                      m_driftSpeed);
}

void SteamGridDbBackdrop::invalidateArtworkCaches() {
    // Forget which title each uploaded set belongs to. No texture is released
    // here: a settings change can land mid-frame while the GPU still reads these
    // images, and clearing the title id is enough to miss the gpu-cache test so
    // the next decode swaps in a fresh texture and retires the old one later.
    // The decoded and "missing artwork" lists go too: a
    // SteamGridDB download is exactly what turns one of the latter into art.
    for (auto& set : m_sets) {
        set.titleId = 0;
        set.logoTitleId = 0;
    }
    m_decodedCache.clear();
    m_missingArtworkTitleIds.clear();
}

void SteamGridDbBackdrop::releaseGpuArtwork() {
    cancelPendingDecode();
    m_pendingDecode.reset();
    m_readyArtwork.reset();
    m_decodedCache.clear();
    m_missingArtworkTitleIds.clear();
    m_preloadTitleIds.clear();
    for (auto& set : m_sets) {
        set.hero = nxui::Texture{};
        set.logo = nxui::Texture{};
        set.titleId = 0;
        set.hasHero = false;
        set.hasLogo = false;
        set.heroLuminance = -1.f;
    }
    m_holdDisplayedHero = false;
    m_showPreviousDuringCrossfade = false;
    m_pendingNoArtworkClear = false;
}

bool SteamGridDbBackdrop::hasGpuArtwork(std::uint64_t titleId) const {
    return hasGpuArtwork(titleId, m_portraitBackdrop);
}

bool SteamGridDbBackdrop::hasGpuArtwork(std::uint64_t titleId, bool portrait) const {
    return std::any_of(m_sets.begin(), m_sets.end(),
                       [titleId, portrait](const ArtworkSet& set) {
        return set.titleId == titleId && set.portrait == portrait
            && (set.hasHero || set.hasLogo);
    });
}

bool SteamGridDbBackdrop::hasDecodedArtwork(std::uint64_t titleId, bool portrait) const {
    return std::any_of(m_decodedCache.begin(), m_decodedCache.end(),
                       [titleId, portrait](const DecodedArtwork& artwork) {
        return artwork.titleId == titleId && artwork.portrait == portrait;
    });
}

bool SteamGridDbBackdrop::tryApplyOrientationCaches(std::uint64_t titleId) {
    if (titleId == 0)
        return false;

    for (int i = 0; i < static_cast<int>(m_sets.size()); ++i) {
        const auto& cached = m_sets[static_cast<std::size_t>(i)];
        if (cached.titleId != titleId || cached.portrait != m_portraitBackdrop
            || (!cached.hasHero && !cached.hasLogo))
            continue;
        m_requestedTitleId = titleId;
        ++m_requestGeneration;
        m_appliedGeneration = m_requestGeneration;
        m_holdDisplayedHero = false;
        if (i != m_current) {
            m_showPreviousDuringCrossfade = true;
            beginCrossfade(i, titleId);
        } else {
            snapFade(1.f);
            m_artworkOpacity.setImmediate(1.f);
        }
        DebugLog::log("[steamgriddb-ui] orientation gpu hit title=%016llX portrait=%d",
                      static_cast<unsigned long long>(titleId),
                      m_portraitBackdrop ? 1 : 0);
        return true;
    }

    auto decoded = std::find_if(m_decodedCache.begin(), m_decodedCache.end(),
        [titleId, portrait = m_portraitBackdrop](const DecodedArtwork& artwork) {
            return artwork.titleId == titleId && artwork.portrait == portrait;
        });
    if (decoded == m_decodedCache.end())
        return false;

    m_requestedTitleId = titleId;
    ++m_requestGeneration;
    decoded->generation = m_requestGeneration;
    m_showPreviousDuringCrossfade =
        hasDisplayedHero() || m_sets[m_current].hasLogo;
    m_holdDisplayedHero = false;
    m_readyArtwork = std::move(*decoded);
    m_decodedCache.erase(decoded);
    DebugLog::log("[steamgriddb-ui] orientation decoded hit title=%016llX portrait=%d",
                  static_cast<unsigned long long>(titleId),
                  m_portraitBackdrop ? 1 : 0);
    return true;
}

void SteamGridDbBackdrop::setPreloadTitles(std::vector<std::uint64_t> titleIds) {
    m_preloadTitleIds.clear();
    for (std::uint64_t titleId : titleIds) {
        if (titleId == 0 || titleId == m_requestedTitleId
            || std::find(m_preloadTitleIds.begin(), m_preloadTitleIds.end(), titleId)
                != m_preloadTitleIds.end())
            continue;
        m_preloadTitleIds.push_back(titleId);
        // Keep this in lockstep with the decoded-cache capacity. Queuing more
        // titles than can be retained makes the oldest entry get evicted and
        // immediately decoded again forever.
        if (m_preloadTitleIds.size() >= kDecodedCacheLimit)
            break;
    }
}

void SteamGridDbBackdrop::setPreloadMinInterval(float seconds) {
    m_preloadMinInterval = std::max(0.f, seconds);
}

void SteamGridDbBackdrop::setPreloadPaused(bool paused) {
    m_preloadPaused = paused;
}

std::size_t SteamGridDbBackdrop::gpuArtworkBytes() const {
    std::size_t bytes = 0;
    for (const auto& set : m_sets) {
        if (set.hero.valid())
            bytes += set.hero.allocationSize();
        if (set.logo.valid())
            bytes += set.logo.allocationSize();
    }
    return bytes;
}

bool SteamGridDbBackdrop::isArtworkBusy() const {
    return m_pendingDecode.has_value()
        || m_readyArtwork.has_value();
}

void SteamGridDbBackdrop::showTitle(std::uint64_t titleId, bool forceReload) {
    showArtwork(titleId, titleId, forceReload);
}

void SteamGridDbBackdrop::showArtwork(std::uint64_t heroTitleId,
                                      std::uint64_t logoTitleId,
                                      bool forceReload) {
    // Clearing (heroTitleId == 0) must run even when disabled so folder close /
    // view toggles never leave a stale hero on screen.
    if (!m_enabled && heroTitleId != 0) return;
    if (!forceReload && m_requestedTitleId == heroTitleId
        && m_requestedLogoTitleId == logoTitleId)
        return;
    // The selection moved: this request already uses the current settings, so a
    // queued rework would only throw away work that just started.
    m_settingsReworkDelay = 0.f;

    // Dwell of the title we are leaving. Short means the user is scrolling, and
    // the next hero is worth decoding small: the SD cache read is what makes a
    // 720p backdrop lag behind the selection.
    const float dwell = m_sinceFocusChange;
    m_sinceFocusChange = 0.f;

    // This path never touches the SD card. The worker verifies the files; a
    // probe here made every settled selection pay a filesystem stat on the
    // render thread, which showed up as a small hitch between games.
    const bool scrolling = !forceReload && dwell < 0.22f;

    // A direct artwork-to-artwork change may crossfade from the current set.
    // Once focus has visited a title without artwork, the old set is stale and
    // must never be exposed again while the next image is decoded/uploaded.
    // Orientation hold: title ids were cleared but textures are still valid —
    // keep drawing them until the new-aspect upload crossfades in.
    if (heroTitleId != 0) {
        // Keep an already running crossfade alive; a missing-art step must not
        // cut its outgoing half away on the frame it arrives.
        m_showPreviousDuringCrossfade = m_showPreviousDuringCrossfade
            || ((m_sets[m_current].hasHero || m_sets[m_current].hasLogo)
                && m_artworkOpacity.value() > 0.002f
                && (m_holdDisplayedHero
                    || m_sets[m_current].titleId == m_requestedTitleId));
    }

    if (heroTitleId == 0) {
        cancelPendingDecode();
        m_readyArtwork.reset();
            m_requestedTitleId = 0;
        m_requestedLogoTitleId = 0;
        ++m_requestGeneration;
        m_appliedGeneration = m_requestGeneration;
        m_pendingNoArtworkClear = false;
        m_holdDisplayedHero = false;
        if (forceReload) {
            // Instant wipe (folder close) — no fade of the previous hero.
            m_showPreviousDuringCrossfade = false;
            for (auto& set : m_sets) {
                set.titleId = 0;
                set.logoTitleId = 0;
                set.hasHero = false;
                set.hasLogo = false;
                set.heroLuminance = -1.f;
            }
            m_artworkOpacity.setImmediate(0.f);
            snapFade(1.f);
        } else {
            // Fade the whole current blend out. Keeping an active crossfade
            // here avoids dropping its outgoing half on the first frame.
            m_artworkOpacity.set(0.f, 0.22f, nxui::Easing::outCubic);
        }
        DebugLog::log("[steamgriddb-ui] artwork cleared: selection has no title");
        return;
    }

    // A new title was requested; discard a pending settle-time clear.
    m_pendingNoArtworkClear = false;

    if (forceReload) {
        // Evict only transient UI state. The disk cache fingerprints its source,
        // so a replaced asset invalidates itself while a freshly prepared cache
        // remains available for this reload.
        m_decodedCache.erase(
            std::remove_if(m_decodedCache.begin(), m_decodedCache.end(),
                           [heroTitleId](const auto& artwork) {
                               return artwork.titleId == heroTitleId;
                           }),
            m_decodedCache.end());
        m_missingArtworkTitleIds.erase(
            std::remove(m_missingArtworkTitleIds.begin(), m_missingArtworkTitleIds.end(),
                        heroTitleId),
            m_missingArtworkTitleIds.end());
    }

    // Force reloads clear the negative cache, so a downloaded hero appears
    // without re-probing every other missing title as focus moves past it.
    const auto missingArtwork = std::find(m_missingArtworkTitleIds.begin(),
                                          m_missingArtworkTitleIds.end(), heroTitleId);
    if (!forceReload && missingArtwork != m_missingArtworkTitleIds.end()) {
        cancelPendingDecode();
        m_readyArtwork.reset();
            m_requestedTitleId = heroTitleId;
        m_requestedLogoTitleId = logoTitleId;
        ++m_requestGeneration;
        m_appliedGeneration = m_requestGeneration;
        // Sweeping past titles without art used to fade the backdrop out and
        // back in on every step, which read as a flicker. Hold the last hero
        // while scrolling; fade it out only after the selection settles.
        if (scrolling && (m_sets[m_current].hasHero || m_sets[m_current].hasLogo)
            && m_artworkOpacity.value() > 0.002f) {
            m_holdDisplayedHero = true;
            m_pendingNoArtworkClear = true;
        } else {
            // Let any running crossfade finish under the fade-out instead of
            // cutting its outgoing half away on this frame.
            m_artworkOpacity.set(0.f, 0.22f, nxui::Easing::outCubic);
        }
        if (!scrolling)
            DebugLog::log("[steamgriddb-ui] artwork cleared: title=%016llX has no assets",
                          static_cast<unsigned long long>(heroTitleId));
        return;
    }

    if (!forceReload && heroTitleId != 0) {
        for (int i = 0; i < static_cast<int>(m_sets.size()); ++i) {
            const auto& cached = m_sets[i];
            if (cached.titleId != heroTitleId
                || cached.logoTitleId != logoTitleId
                || cached.portrait != m_portraitBackdrop
                || (!cached.hasHero && !cached.hasLogo))
                continue;

            cancelPendingDecode();
            m_readyArtwork.reset();
                    m_requestedTitleId = heroTitleId;
            m_requestedLogoTitleId = logoTitleId;
            ++m_requestGeneration;
            m_appliedGeneration = m_requestGeneration;
            // Always go through the crossfade path. When the previous title had
            // no artwork, this slot can still be the active set from before the
            // fade-out; the old branch snapped m_fade back to 1 and skipped the
            // configured fade-in. While scrolling, use a short crossfade instead
            // of restarting a long fade on every step.
            beginCrossfade(i, heroTitleId, scrolling);
            if (!scrolling)
                DebugLog::log("[steamgriddb-ui] gpu cache hit title=%016llX",
                              static_cast<unsigned long long>(heroTitleId));
            return;
        }

        auto decoded = std::find_if(m_decodedCache.begin(), m_decodedCache.end(),
            [heroTitleId, logoTitleId, portrait = m_portraitBackdrop](const auto& artwork) {
                return artwork.titleId == heroTitleId
                    && artwork.logoTitleId == logoTitleId
                    && artwork.portrait == portrait
                    && !artwork.logoOnly;
            });
        if (decoded != m_decodedCache.end()) {
            cancelPendingDecode();
            m_requestedTitleId = heroTitleId;
            m_requestedLogoTitleId = logoTitleId;
            ++m_requestGeneration;
            decoded->generation = m_requestGeneration;
            m_readyArtwork = std::move(*decoded);
            m_decodedCache.erase(decoded);
                    m_holdDisplayedHero = false;
            DebugLog::log("[steamgriddb-ui] decoded cache hit title=%016llX logo=%016llX portrait=%d",
                          static_cast<unsigned long long>(heroTitleId),
                          static_cast<unsigned long long>(logoTitleId),
                          m_portraitBackdrop ? 1 : 0);
            return;
        }
    }

    m_requestedTitleId = heroTitleId;
    m_requestedLogoTitleId = logoTitleId;
    ++m_requestGeneration;
    // Coalesce very rapid focus changes. GPU/decoded cache hits above remain
    // immediate, while disk decoding waits until the selection has been stable
    // briefly instead of repeatedly decoding artwork the user has passed.
    int previewW = m_heroCanvasW;
    int previewH = m_heroCanvasH;
    previewCanvas(m_heroCanvasW, m_heroCanvasH, previewW, previewH);
    const bool preview = scrolling
        && (previewW != m_heroCanvasW || previewH != m_heroCanvasH);
    m_nextCanvasW = preview ? previewW : m_heroCanvasW;
    m_nextCanvasH = preview ? previewH : m_heroCanvasH;
    m_nextUseCache = !preview;
    // A preview decodes from the source instead of the cache, but that is still
    // an SD read plus a PNG decode on the same workers the focused tile needs.
    // Starting one per D-pad step cancelled the previous decode only after it
    // had read its file, so a held direction kept the pool busy with artwork
    // the user had already passed. Preview decodes now wait behind a short
    // coalescing window too: nothing starts mid-sweep, and the title the user
    // stops on is decoded 120 ms later.
    // Let the worker verify the cache file. Probing it here runs on the render
    // thread for every selection and is exactly the tiny per-game hitch this
    // path is meant to avoid.
    m_decodeDebounce = forceReload ? 0.f : (preview ? 0.12f : 0.06f);
    m_readyArtwork.reset();
    cancelPendingDecode();
    // Per-step logs wake the file writer on every D-pad repeat; the SD
    // writes contend with the very decodes the row is waiting for.
    if (!scrolling)
        DebugLog::log("[steamgriddb-ui] cache miss title=%016llX",
                      static_cast<unsigned long long>(heroTitleId));
}

SteamGridDbBackdrop::DecodedImage SteamGridDbBackdrop::decodeImage(
    const std::string& path, int outputWidth, int outputHeight, bool fill,
    const std::atomic<bool>* cancel, bool useCache, float focusX,
    float focusY, float zoom) {
    auto decoded = steamgriddb::artwork::decode(path, outputWidth, outputHeight,
                                                fill, cancel, useCache,
                                                focusX, focusY, zoom);
    DecodedImage out;
    out.rgba = std::move(decoded.rgba);
    out.width = decoded.width;
    out.height = decoded.height;
    return out;
}

// Single-row heroes sit under a full-screen black scrim (0.04 alpha at the
// top, 0.46 at the bottom). Baking it into the decoded pixels removes that
// gradient from every frame; dividing by the 0.94 hero alpha keeps the
// delivered strength the same, since the draw multiplies the texture by it.
void bakeBottomScrim(std::vector<std::uint8_t>& rgba, int width, int height) {
    if (rgba.empty() || width <= 0 || height <= 0)
        return;
    constexpr float kTopAlpha = 0.04f;
    constexpr float kBottomAlpha = 0.46f;
    constexpr float kHeroAlpha = 0.94f;
    const float invRows = 1.f / static_cast<float>(std::max(1, height - 1));
    for (int y = 0; y < height; ++y) {
        const float t = static_cast<float>(y) * invRows;
        const float alpha = std::clamp(
            (kTopAlpha + (kBottomAlpha - kTopAlpha) * t) / kHeroAlpha, 0.f, 1.f);
        const float keep = 1.f - alpha;
        std::uint8_t* row = rgba.data() +
            static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4u;
        for (int x = 0; x < width; ++x) {
            std::uint8_t* p = row + static_cast<std::size_t>(x) * 4u;
            p[0] = static_cast<std::uint8_t>(p[0] * keep + 0.5f);
            p[1] = static_cast<std::uint8_t>(p[1] * keep + 0.5f);
            p[2] = static_cast<std::uint8_t>(p[2] * keep + 0.5f);
        }
    }
}

float SteamGridDbBackdrop::sampleLuminance(const DecodedImage& image) {
    if (image.rgba.empty() || image.width <= 0 || image.height <= 0)
        return -1.f;
    // Sparse grid (~32×18) — cheap enough for the decode worker thread.
    const int stepX = std::max(1, image.width / 32);
    const int stepY = std::max(1, image.height / 18);
    double sum = 0.0;
    int count = 0;
    for (int y = 0; y < image.height; y += stepY) {
        for (int x = 0; x < image.width; x += stepX) {
            const std::size_t i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width)
                                   + static_cast<std::size_t>(x)) * 4u;
            if (i + 2 >= image.rgba.size())
                continue;
            const float r = image.rgba[i] / 255.f;
            const float g = image.rgba[i + 1] / 255.f;
            const float b = image.rgba[i + 2] / 255.f;
            sum += 0.2126 * r + 0.7152 * g + 0.0722 * b;
            ++count;
        }
    }
    return count > 0 ? static_cast<float>(sum / count) : -1.f;
}

bool SteamGridDbBackdrop::useFullHeroOpacity() const {
    // Full-opacity heroes are single-row only; folder grid stays dimmed.
    return m_layoutMode == AppLayoutMode::DynamicLine;
}

bool SteamGridDbBackdrop::hasDisplayedHero() const {
    if (!m_showHero || !m_enabled || !isVisible())
        return false;
    if (m_artworkOpacity.value() <= 0.05f)
        return false;
    const auto& set = m_sets[m_current];
    return set.hasHero && set.hero.valid();
}

bool SteamGridDbBackdrop::coversWallpaper() const {
    // Grid and folder heroes are a dim wash over the wallpaper, so their
    // shapes still show through. Only the full-opacity single-row hero hides
    // that animated layer. A crossfade keeps the outgoing hero opaque under
    // the incoming one, so the wallpaper stays hidden for the whole blend.
    if (!useFullHeroOpacity() || !hasDisplayedHero())
        return false;
    if (m_artworkOpacity.value() < 0.999f)
        return false;
    if (m_fadeValue >= 0.999f)
        return true;
    return m_showPreviousDuringCrossfade
        && m_fadeDuration > 0.f
        && m_sets[1 - m_current].hasHero;
}

float SteamGridDbBackdrop::displayedHeroLuminance() const {
    if (!hasDisplayedHero())
        return -1.f;
    return m_sets[m_current].heroLuminance;
}

void SteamGridDbBackdrop::startPendingDecode(std::uint64_t titleId, int canvasW,
                                             int canvasH, bool useCache) {
    auto state = std::make_shared<DecodeState>();
    state->artwork.titleId = titleId;
    // This path decodes the hero and logo of one title; folder overrides are
    // resolved by the caller passing the id that owns both files.
    state->artwork.logoTitleId = titleId;
    // Tag the shape the decode started at: cached artwork is only reused for a
    // matching canvas orientation.
    state->artwork.portrait = m_portraitBackdrop;
    state->artwork.logoOnly = false;
    // Focused current-orientation jobs carry the request generation; opposite
    // warm / neighbour prefetch stay generation 0 so they land in the cache.
    state->artwork.generation =
        titleId == m_requestedTitleId ? m_requestGeneration : 0;

    const float blur = m_heroBlur;
    // Bake the scrim only when this hero is drawn at full strength; a dimmed
    // grid hero keeps the separate gradient it already had.
    const bool bakeScrim = useFullHeroOpacity();
    const bool showHero = m_showHero;
    const bool portrait = m_portraitBackdrop;
    auto heroWork = [state, titleId, canvasW, canvasH, useCache, blur, bakeScrim,
                     showHero, portrait]() {
        const auto started = std::chrono::steady_clock::now();
        if (showHero && titleId != 0 && SteamGridDbManager::hasArtwork(titleId)) {
            // Apply the per-game Customize Hero crop/framing for this
            // orientation. Read metadata on the worker, not the render thread.
            const auto presentation =
                SteamGridDbManager::heroPresentation(titleId, portrait);
            // Fixed canvases let both double-buffer slots reuse their existing
            // MemBlocks. Variable source dimensions previously triggered a
            // free + waitIdle on the render thread during focus changes.
            //
            // Canvas comes from Settings → Backgrounds (default 1280×720,
            // i.e. 1:1 with the display). Lower sizes cut the RGBA per slot
            // and the SD cache file, at the cost of stretching the hero back
            // up on screen.
            state->artwork.hero = decodeImage(
                SteamGridDbManager::heroPath(titleId), canvasW, canvasH,
                presentation.fill, &state->cancelled, useCache,
                presentation.focusX, presentation.focusY,
                presentation.activeZoom());
            if (!state->cancelled.load() && blur > 0.001f)
                blurRgba(state->artwork.hero.rgba, state->artwork.hero.width,
                         state->artwork.hero.height, blur);
            if (!state->cancelled.load())
                state->artwork.heroLuminance = sampleLuminance(state->artwork.hero);
            // Luminance is sampled above from the un-scrimmed art, so chrome
            // contrast decisions stay exactly as before.
            if (bakeScrim && !state->cancelled.load()) {
                bakeBottomScrim(state->artwork.hero.rgba,
                                state->artwork.hero.width,
                                state->artwork.hero.height);
                state->artwork.scrimBaked = true;
            }
        }
        state->artwork.decodeMilliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started).count();
    };
    // The logo is independent of the hero pixels. Submitting it separately lets
    // an idle second worker decode it while the hero is still scaling; with no
    // idle worker it simply queues behind the hero, exactly as before.
    auto logoWork = [state, titleId]() {
        if (state->cancelled.load()
            || titleId == 0
            || !SteamGridDbManager::hasArtwork(titleId))
            return;
        state->artwork.logo = decodeImage(
            SteamGridDbManager::logoPath(titleId), 384, 192, false,
            &state->cancelled);
    };

    PendingDecode pending;
    pending.state = state;
    if (m_threadPool) {
        pending.heroFuture = m_threadPool->submit(std::move(heroWork));
        pending.logoFuture = m_threadPool->submit(std::move(logoWork));
    } else {
        pending.heroFuture = std::async(std::launch::async, std::move(heroWork));
        pending.logoFuture = std::async(std::launch::async, std::move(logoWork));
    }
    m_pendingDecode = std::move(pending);
}

void SteamGridDbBackdrop::setNavigationBusy(bool busy) {
    // A decode started for the title the row is leaving is pure worker load
    // once the user starts scrolling. Cancel it on the transition instead of
    // letting it finish and race the focused tile's artwork for the pool.
    if (busy && !m_navigationBusy)
        cancelPendingDecode();
    m_navigationBusy = busy;
}

void SteamGridDbBackdrop::cancelPendingDecode() {
    // Mark first so a worker that is mid-scale bails at its next row check,
    // then release the slot: waiting for a stale 720p decode to finish is what
    // made fast scrolling feel like the background was chasing the selection.
    if (m_pendingDecode && m_pendingDecode->state)
        m_pendingDecode->state->cancelled.store(true);
    m_pendingDecode.reset();
}

void SteamGridDbBackdrop::applyPendingSettingsRework() {
    // Pixels decoded at the old canvas/blur must never be reused.
    cancelPendingDecode();
    m_readyArtwork.reset();
    invalidateArtworkCaches();
    m_nextCanvasW = m_heroCanvasW;
    m_nextCanvasH = m_heroCanvasH;
    m_nextUseCache = true;
    // A settings change never calls showTitle(), so bumping the generation is
    // what makes onUpdate decode the focused hero again. Without it the old
    // hero stayed on screen and the new setting only took effect after the
    // selection moved, which read as the slider doing nothing.
    if (m_enabled && m_requestedTitleId != 0)
        ++m_requestGeneration;
    DebugLog::log("[steamgriddb-ui] hero settings applied for title=%016llX",
                  static_cast<unsigned long long>(m_requestedTitleId));
}

void SteamGridDbBackdrop::setHeroFadeIn(float seconds) {
    const float value = std::clamp(seconds, 0.f, 10.f);
    if (value == m_heroFadeInSec)
        return;
    m_heroFadeInSec = value;
    // Retime a fade that is still on screen. Dragging the slider is the
    // only moment it has something visible to change, and leaving the old
    // rate running made 1 s and 10 s finish exactly alike.
    if (m_fadeDuration > 0.f && m_fadeValue < 0.999f) {
        m_fadeFrom = m_fadeValue;
        m_fadeElapsed = 0.f;
        m_fadeDuration = value * (1.f - m_fadeValue);
        if (m_fadeDuration <= 0.0001f) {
            m_fadeValue = m_fadeFrom = 1.f;
            m_fadeDuration = 0.f;
        }
    }
    DebugLog::log("[steamgriddb-ui] hero fade-in %.2fs", m_heroFadeInSec);
}

void SteamGridDbBackdrop::setHeroOffset(int xPercent, int yPercent) {
    const int x = std::clamp(xPercent, -100, 100);
    const int y = std::clamp(yPercent, -100, 100);
    if (x == m_heroOffsetX && y == m_heroOffsetY)
        return;
    m_heroOffsetX = x;
    m_heroOffsetY = y;
    // The slider is edited while this title is on screen, so move its uploaded
    // set immediately instead of waiting for another focus change.
    if (m_sets[m_current].titleId == m_requestedTitleId) {
        m_sets[m_current].offsetX = x;
        m_sets[m_current].offsetY = y;
    }
}

void SteamGridDbBackdrop::snapFade(float value) {
    m_fadeFrom = m_fadeValue = std::clamp(value, 0.f, 1.f);
    m_fadeElapsed = 0.f;
    m_fadeDuration = 0.f;
}

void SteamGridDbBackdrop::startFade(float from, float maxDuration) {
    m_fadeFrom = std::clamp(from, 0.f, 1.f);
    m_fadeValue = m_fadeFrom;
    m_fadeElapsed = 0.f;
    // Only the remaining alpha is animated, at the configured rate, so a
    // fade resumed part-way (preview canvas -> full canvas) still ends when
    // the setting says it should. A rapid sweep can cap the blend so passing
    // cached icons dissolves briefly instead of restarting a long fade.
    m_fadeDuration = m_heroFadeInSec * (1.f - m_fadeFrom);
    if (maxDuration > 0.f && m_fadeDuration > maxDuration)
        m_fadeDuration = maxDuration;
    // 0 s really is instant. The old path floored the tween at 50 ms, so the
    // bottom of the slider still animated.
    if (m_fadeDuration <= 0.0001f) {
        m_fadeValue = m_fadeFrom = 1.f;
        m_fadeDuration = 0.f;
    }
}

bool SteamGridDbBackdrop::crossfadeActive() const {
    return m_showPreviousDuringCrossfade
        && m_fadeDuration > 0.f
        && m_fadeValue < 0.999f;
}

void SteamGridDbBackdrop::previewCanvas(int canvasW, int canvasH,
                                        int& outW, int& outH) const {
    outW = canvasW;
    outH = canvasH;
    const bool portrait = canvasH > canvasW;
    // Match the landscape 960x540 budget with the axes swapped for portrait.
    const int maxW = portrait ? kPreviewCanvasH : kPreviewCanvasW;
    const int maxH = portrait ? kPreviewCanvasW : kPreviewCanvasH;
    if (canvasW <= maxW && canvasH <= maxH)
        return;
    const float scale = std::min(static_cast<float>(maxW) / canvasW,
                                 static_cast<float>(maxH) / canvasH);
    outW = std::max(2, static_cast<int>(std::lround(canvasW * scale)) & ~1);
    outH = std::max(2, static_cast<int>(std::lround(canvasH * scale)) & ~1);
}

void SteamGridDbBackdrop::beginCrossfade(int nextSet, std::uint64_t titleId,
                                         bool quick) {
    // Returning to the hero that is still fading out: reverse the blend from
    // its current weight instead of cutting or restarting from black.
    const bool reverse = crossfadeActive()
        && nextSet == 1 - m_current
        && m_sets[nextSet].titleId == titleId
        && m_sets[nextSet].portrait == m_portraitBackdrop
        && (m_sets[nextSet].hasHero || m_sets[nextSet].hasLogo)
        && m_artworkOpacity.value() > 0.002f;
    if (reverse) {
        const float prevT = std::clamp(m_fadeValue, 0.f, 1.f);
        m_sets[nextSet].offsetX = m_heroOffsetX;
        m_sets[nextSet].offsetY = m_heroOffsetY;
        m_current = nextSet;
        m_showPreviousDuringCrossfade = true;
        m_holdDisplayedHero = false;
        m_pendingNoArtworkClear = false;
        startFade(1.f - prevT, quick ? 0.16f : -1.f);
        if (m_artworkOpacity.value() < 0.999f)
            m_artworkOpacity.set(1.f, 0.14f, nxui::Easing::outCubic);
        return;
    }

    // A same-title change is the preview canvas being replaced by the full-size
    // decode: keep the alpha already reached instead of restarting the fade.
    // Preserve the fade only while the same title's art is actually visible.
    // After focus visits a title without artwork, m_artworkOpacity has faded to
    // zero, so the cached set must start the next fade from the beginning.
    const bool sameTitle = (m_sets[m_current].titleId == titleId)
        && m_artworkOpacity.value() > 0.002f;
    const float from = sameTitle ? std::clamp(m_fadeValue, 0.f, 1.f) : 0.f;

    m_sets[nextSet].titleId = titleId;
    m_sets[nextSet].offsetX = m_heroOffsetX;
    m_sets[nextSet].offsetY = m_heroOffsetY;
    m_current = nextSet;
    if (quick) {
        // Rapid focus steps: a 3 s dissolve restarted at every game leaves the
        // backdrop dim and restless. Cached art uses a short true crossfade
        // instead of an instant cut, so passing icons does not pop.
        m_showPreviousDuringCrossfade = !sameTitle
            && (m_sets[1 - m_current].hasHero || m_sets[1 - m_current].hasLogo)
            && m_artworkOpacity.value() > 0.002f;
        m_holdDisplayedHero = false;
        m_pendingNoArtworkClear = false;
        startFade(sameTitle ? from : 0.f, 0.16f);
        if (m_heroFadeInSec <= 0.0001f)
            m_artworkOpacity.setImmediate(1.f);
        else if (m_artworkOpacity.value() < 0.999f)
            m_artworkOpacity.set(1.f, 0.14f, nxui::Easing::outCubic);
        return;
    }
    // Only keep the old set under the new one while it is actually on screen.
    // An invalidated cache or a settled no-art title has faded to zero and
    // must not leak back as a stale previous hero.
    if (sameTitle) {
        m_showPreviousDuringCrossfade = false;
    } else {
        m_showPreviousDuringCrossfade =
            (m_sets[1 - m_current].hasHero || m_sets[1 - m_current].hasLogo)
            && m_artworkOpacity.value() > 0.002f;
    }
    m_holdDisplayedHero = false;
    m_pendingNoArtworkClear = false;
    // The backdrop is the largest surface on screen; cutting to a new hero on
    // the frame it finishes uploading reads as a pop even when the frame time
    // is fine, so it dissolves in over the configured fade.
    startFade(from);
    if (m_heroFadeInSec <= 0.0001f)
        m_artworkOpacity.setImmediate(1.f);
    else if (m_artworkOpacity.value() < 0.999f)
        m_artworkOpacity.set(1.f, 0.14f, nxui::Easing::outCubic);
}

nxui::Rect SteamGridDbBackdrop::fillRect(const nxui::Texture& texture,
                                         const nxui::Rect& area,
                                         float focusX, float focusY) {
    if (!texture.valid()) return area;
    focusX = std::clamp(focusX, 0.f, 1.f);
    focusY = std::clamp(focusY, 0.f, 1.f);
    const float scale = std::max(area.width / texture.width(), area.height / texture.height());
    const float w = texture.width() * scale;
    const float h = texture.height() * scale;
    return {area.x + (area.width - w) * focusX, area.y + (area.height - h) * focusY, w, h};
}

nxui::Rect SteamGridDbBackdrop::containRect(const nxui::Texture& texture,
                                            const nxui::Rect& area) {
    if (!texture.valid()) return area;
    const float scale = std::min(area.width / texture.width(), area.height / texture.height());
    const float w = texture.width() * scale;
    const float h = texture.height() * scale;
    return {area.x + (area.width - w) * 0.5f, area.y + (area.height - h) * 0.5f, w, h};
}

nxui::Rect SteamGridDbBackdrop::heroRectFor(const ArtworkSet& set,
                                           const nxui::Texture& texture) const {
    const nxui::Rect screen = rect();
    const float offsetX = static_cast<float>(set.offsetX) / 100.f
                        * screen.width * 0.18f;
    const float offsetY = static_cast<float>(set.offsetY) / 100.f
                        * screen.height * 0.18f;
    // Grow the fill area by the travel on each axis before shifting, so a
    // moved hero never exposes a screen edge.
    nxui::Rect cover = screen;
    cover.x -= std::abs(offsetX);
    cover.y -= std::abs(offsetY);
    cover.width += std::abs(offsetX) * 2.f;
    cover.height += std::abs(offsetY) * 2.f;
    nxui::Rect heroRect = fillRect(texture, cover);
    if (m_driftEnabled) {
        // Same 8% overscan the wallpaper uses, so the pan has slack on
        // both sides and the full-bleed hero keeps covering the screen.
        constexpr float kDriftOverscan = 0.08f;
        const float w = heroRect.width * (1.f + kDriftOverscan);
        const float h = heroRect.height * (1.f + kDriftOverscan);
        heroRect = {cover.x + (cover.width - w) * 0.5f,
                    cover.y + (cover.height - h) * 0.5f, w, h};
        heroRect.x += std::sin(m_driftPhase) * (w - screen.width) * 0.5f;
    }
    heroRect.x += offsetX;
    heroRect.y += offsetY;
    return heroRect;
}

void SteamGridDbBackdrop::drawSetLogo(nxui::Renderer& renderer,
                                      const ArtworkSet& set,
                                      float alpha) const {
    if (m_layoutMode != AppLayoutMode::DynamicLine) return;
    if (m_showLogo && set.hasLogo && set.logo.valid()) {
        // containRect centres and constrains the logo inside the gutter band.
        renderer.drawTexture(&set.logo, containRect(set.logo, m_logoArea),
                             nxui::Color::white().withAlpha(0.96f * alpha));
    }
}

void SteamGridDbBackdrop::drawSet(nxui::Renderer& renderer,
                                  const ArtworkSet& set,
                                  float alpha,
                                  bool drawLogo) const {
    if (alpha <= 0.002f) return;
    if (m_showHero && set.hasHero && set.hero.valid()) {
        const bool fullHero = useFullHeroOpacity();
        const float heroAlpha = fullHero ? 0.94f : 0.24f;
        const nxui::Rect screen = rect();
        const nxui::Rect heroRect = heroRectFor(set, set.hero);
        // fillRect already covers the full-screen backdrop, including the
        // drift overscan. The old full-screen clip pair forced two renderer
        // flushes for every hero draw without changing a pixel.
        renderer.drawTexture(&set.hero, heroRect,
                             nxui::Color::white().withAlpha(alpha * heroAlpha));
        // Soft bottom scrim so chrome stays legible over bright/dark heroes.
        // Single-row heroes carry it baked into their pixels, so this gradient
        // only runs for sets decoded without it (dimmed grid art).
        if (fullHero && !set.scrimBaked) {
            renderer.drawGradientRect(
                screen,
                nxui::Color(0.f, 0.f, 0.f, 0.04f * alpha),
                nxui::Color(0.f, 0.f, 0.f, 0.46f * alpha));
        }
    }
    if (drawLogo)
        drawSetLogo(renderer, set, alpha);
}

void SteamGridDbBackdrop::onUpdate(float dt) {
    m_sinceFocusChange += dt;
    // Runs before the navigation-busy guard: a settings change must still land
    // while the row is moving, it just decodes once things settle.
    if (m_settingsReworkDelay > 0.f) {
        m_settingsReworkDelay = std::max(0.f, m_settingsReworkDelay - dt);
        if (m_settingsReworkDelay <= 0.f)
            applyPendingSettingsRework();
    }
    if (m_driftEnabled) {
        const float period = std::max(6.f, 75.f - 0.63f * static_cast<float>(m_driftSpeed));
        m_driftPhase += dt * (6.2831853f / period);
        if (m_driftPhase > 6.2831853f)
            m_driftPhase -= 6.2831853f;
    }
    // Hero fade is timed in real seconds here. An AnimatedFloat tween would
    // be stepped twice per frame (once by its owner, once by AnimationManager),
    // which halved every configured duration and made the setting look inert.
    if (m_fadeDuration > 0.f && m_fadeValue < 1.f) {
        m_fadeElapsed = std::min(m_fadeElapsed + std::min(dt, 0.04f),
                                 m_fadeDuration);
        const float u = std::clamp(m_fadeElapsed / m_fadeDuration, 0.f, 1.f);
        m_fadeValue = m_fadeFrom + (1.f - m_fadeFrom) * heroFadeEase(u);
        if (u >= 1.f) {
            m_fadeValue = 1.f;
            m_fadeDuration = 0.f;
            m_showPreviousDuringCrossfade = false;
        }
    }
    // m_artworkOpacity is an AnimatedFloat: AnimationManager already steps its
    // tween once per frame. Stepping it here too ran every fade at double
    // speed and made the fade-in finish early.
    // A missing-art title held the last hero for the duration of the sweep.
    // Once the selection is still, fade it out so a settled title never shows
    // another game's artwork.
    if (m_pendingNoArtworkClear && !m_navigationBusy && m_sinceFocusChange > 0.24f) {
        m_pendingNoArtworkClear = false;
        m_holdDisplayedHero = false;
        // Fade the current blend out as a whole; clearing the outgoing half
        // here made a still-running crossfade dim on the first frame.
        m_artworkOpacity.set(0.f, 0.22f, nxui::Easing::outCubic);
    }
    if (m_preloadGapSec > 0.f)
        m_preloadGapSec = std::max(0.f, m_preloadGapSec - dt);

    if (m_pendingDecode
        && m_pendingDecode->heroFuture.wait_for(std::chrono::seconds(0))
               == std::future_status::ready
        && (!m_pendingDecode->logoFuture.valid()
            || m_pendingDecode->logoFuture.wait_for(std::chrono::seconds(0))
                   == std::future_status::ready)) {
        try {
            m_pendingDecode->heroFuture.get();
        } catch (...) {
        }
        try {
            if (m_pendingDecode->logoFuture.valid())
                m_pendingDecode->logoFuture.get();
        } catch (...) {
        }
        auto state = std::move(m_pendingDecode->state);
        m_pendingDecode.reset();
        if (state && !state->cancelled.load()
            && state->artwork.titleId == m_requestedTitleId
            && state->artwork.logoTitleId == m_requestedLogoTitleId
            && state->artwork.portrait == m_portraitBackdrop
            && state->artwork.generation == m_requestGeneration) {
            DebugLog::log("[steamgriddb-ui] decoded title=%016llX logo=%016llX in %ldms hero=%d %dx%d blur=%d logo=%d portrait=%d",
                          static_cast<unsigned long long>(state->artwork.titleId),
                          static_cast<unsigned long long>(state->artwork.logoTitleId),
                          state->artwork.decodeMilliseconds,
                          state->artwork.hero.rgba.empty() ? 0 : 1,
                          state->artwork.hero.width, state->artwork.hero.height,
                          m_heroBlur,
                          state->artwork.logo.rgba.empty() ? 0 : 1,
                          state->artwork.portrait ? 1 : 0);
            const bool hasArtwork = state->artwork.logoOnly
                                 || !state->artwork.hero.rgba.empty()
                                 || !state->artwork.logo.rgba.empty();
            if (hasArtwork) {
                m_readyArtwork = std::move(state->artwork);
                        } else {
                m_missingArtworkTitleIds.push_back(state->artwork.titleId);
                if (m_missingArtworkTitleIds.size() > kMissingCacheLimit)
                    m_missingArtworkTitleIds.erase(m_missingArtworkTitleIds.begin());
                m_appliedGeneration = m_requestGeneration;
                m_artworkOpacity.set(0.f, 0.22f, nxui::Easing::outCubic);
            }
        } else if (state && !state->cancelled.load()
                   && !state->artwork.logoOnly
                   && (!state->artwork.hero.rgba.empty()
                       || !state->artwork.logo.rgba.empty())
                   && (std::find(m_preloadTitleIds.begin(), m_preloadTitleIds.end(),
                                 state->artwork.titleId) != m_preloadTitleIds.end()
                       // Opposite-orientation warm for the focused title.
                       || (state->artwork.titleId == m_requestedTitleId
                           && state->artwork.portrait != m_portraitBackdrop))) {
            DebugLog::log("[steamgriddb-ui] prefetched title=%016llX in %ldms hero=%d %dx%d blur=%d logo=%d portrait=%d",
                          static_cast<unsigned long long>(state->artwork.titleId),
                          state->artwork.decodeMilliseconds,
                          state->artwork.hero.rgba.empty() ? 0 : 1,
                          state->artwork.hero.width, state->artwork.hero.height,
                          m_heroBlur,
                          state->artwork.logo.rgba.empty() ? 0 : 1,
                          state->artwork.portrait ? 1 : 0);
            m_decodedCache.erase(
                std::remove_if(m_decodedCache.begin(), m_decodedCache.end(),
                    [&state](const auto& artwork) {
                        return artwork.titleId == state->artwork.titleId
                            && artwork.logoTitleId == state->artwork.logoTitleId
                            && artwork.portrait == state->artwork.portrait;
                    }),
                m_decodedCache.end());
            m_decodedCache.push_back(std::move(state->artwork));
            if (m_decodedCache.size() > kDecodedCacheLimit)
                m_decodedCache.erase(m_decodedCache.begin());
        } else if (state && !state->cancelled.load()
                   && std::find(m_preloadTitleIds.begin(), m_preloadTitleIds.end(),
                                state->artwork.titleId) != m_preloadTitleIds.end()
                   && state->artwork.hero.rgba.empty()
                   && state->artwork.logo.rgba.empty()) {
            if (std::find(m_missingArtworkTitleIds.begin(),
                          m_missingArtworkTitleIds.end(), state->artwork.titleId)
                == m_missingArtworkTitleIds.end()) {
                m_missingArtworkTitleIds.push_back(state->artwork.titleId);
                if (m_missingArtworkTitleIds.size() > kMissingCacheLimit)
                    m_missingArtworkTitleIds.erase(m_missingArtworkTitleIds.begin());
            }
        }
    }

    if (m_readyArtwork && m_readyArtwork->generation != m_requestGeneration) {
        m_readyArtwork.reset();
        }

    // No hero decode or upload while the row is moving. The next focus step
    // would supersede the image anyway, and the upload is the largest synchro-
    // nous cost on this path. Resume from the last requested title once the
    // carousel settles.
    if (m_navigationBusy)
        return;

    // Never upload into the inactive slot while it is still on screen as the
    // outgoing crossfade image. Replacing that texture mid-fade was the small
    // pop: the old hero turned into the new upload for a frame or two. Finish
    // the current fade quickly, then hand the slot over.
    if (m_readyArtwork && !m_readyArtwork->logoOnly && crossfadeActive()) {
        const float remaining = m_fadeDuration - m_fadeElapsed;
        if (remaining > 0.15f) {
            m_fadeFrom = m_fadeValue;
            m_fadeElapsed = 0.f;
            m_fadeDuration = 0.15f;
        }
        return;
    }

    if (m_readyArtwork) {
        // The upload copies up to a few megabytes into a staging lane and
        // submits a GPU copy. Hold it until the selection has been still for a
        // moment. Hero and logo share one upload batch, and upload lanes
        // alternate, so the render thread does not wait on the upload just
        // submitted before the crossfade starts.
        constexpr float kUploadSettleSec = 0.12f;
        if (m_sinceFocusChange < kUploadSettleSec)
            return;

        auto& decoded = *m_readyArtwork;
        if (decoded.logoOnly) {
            // Keep the on-screen hero; swap logo on the current set only.
            // Never touch m_fade / m_artworkOpacity — that is what made override
            // scrubbing flash the shared folder hero.
            auto& target = m_sets[m_current];
            if (!decoded.logo.rgba.empty()) {
                nxui::Texture freshLogo;
                if (freshLogo.loadFromPixels(
                        m_gpu, m_renderer, decoded.logo.rgba.data(),
                        decoded.logo.width, decoded.logo.height)) {
                    target.logo = std::move(freshLogo);
                    target.hasLogo = true;
                } else {
                    target.hasLogo = false;
                }
            } else {
                target.hasLogo = false;
            }
            target.logoTitleId = decoded.logoTitleId;
            target.titleId = decoded.titleId;
            decoded.logo.rgba.clear();
            m_appliedGeneration = decoded.generation;
            m_readyArtwork.reset();
            m_showPreviousDuringCrossfade = false;
            m_holdDisplayedHero = false;
            snapFade(1.f);
            m_artworkOpacity.setImmediate(1.f);
            return;
        }

        auto& target = m_sets[1 - m_current];
        target.portrait = decoded.portrait;
        target.logoTitleId = decoded.logoTitleId;
        // Hero (1280x720 max) and logo (384x192) fit together in a 4 MiB
        // staging lane. Upload both in one batch so one queued GPU copy
        // carries the whole incoming slide and no fence wait sits between the
        // two textures at the moment the crossfade begins.
#ifdef NXUI_BACKEND_DEKO3D
        m_gpu.beginTextureUploadBatch();
#endif
        if (!decoded.hero.rgba.empty()) {
            // Load into a fresh texture and swap it in. Reloading a large hero
            // in place drains the GPU queue; the old texture retires on the
            // renderer's deferred queue instead.
            nxui::Texture freshHero;
            if (freshHero.loadFromPixels(m_gpu, m_renderer,
                                         decoded.hero.rgba.data(),
                                         decoded.hero.width,
                                         decoded.hero.height)) {
                target.hero = std::move(freshHero);
                target.hasHero = true;
            } else {
                target.hasHero = false;
            }
        } else {
            target.hasHero = false;
        }
        if (!decoded.logo.rgba.empty()) {
            // Swap the logo in a fresh texture too: reloading a 384x192 logo
            // in place is above the deferred-reload limit and would drain the
            // GPU queue before the crossfade starts.
            nxui::Texture freshLogo;
            if (freshLogo.loadFromPixels(m_gpu, m_renderer,
                                         decoded.logo.rgba.data(),
                                         decoded.logo.width,
                                         decoded.logo.height)) {
                target.logo = std::move(freshLogo);
                target.hasLogo = true;
            } else {
                target.hasLogo = false;
            }
        } else {
            target.hasLogo = false;
        }
#ifdef NXUI_BACKEND_DEKO3D
        m_gpu.endTextureUploadBatch();
#endif
        // If a batched upload failed (for example its staging lane was too
        // small), retry it on the normal upload path instead of showing a
        // missing hero or logo.
        if (!decoded.hero.rgba.empty() && !target.hasHero) {
            nxui::Texture freshHero;
            if (freshHero.loadFromPixels(m_gpu, m_renderer,
                                         decoded.hero.rgba.data(),
                                         decoded.hero.width,
                                         decoded.hero.height)) {
                target.hero = std::move(freshHero);
                target.hasHero = true;
            }
        }
        if (!decoded.logo.rgba.empty() && !target.hasLogo) {
            nxui::Texture freshLogo;
            if (freshLogo.loadFromPixels(m_gpu, m_renderer,
                                         decoded.logo.rgba.data(),
                                         decoded.logo.width,
                                         decoded.logo.height)) {
                target.logo = std::move(freshLogo);
                target.hasLogo = true;
            }
        }
        target.heroLuminance = target.hasHero ? decoded.heroLuminance : -1.f;
        // Recorded even when the upload fails: the upgrade check treats the
        // stored canvas as "already attempted" and must not retry forever.
        target.canvasW = decoded.hero.width;
        target.canvasH = decoded.hero.height;
        target.scrimBaked = decoded.scrimBaked;
        decoded.hero.rgba.clear();
        decoded.logo.rgba.clear();
        const int next = 1 - m_current;
        const std::uint64_t titleId = decoded.titleId;
        m_appliedGeneration = decoded.generation;
        m_readyArtwork.reset();
        beginCrossfade(next, titleId);
        return; // Strictly cap artwork uploads to one per frame.
    }

    if (!m_pendingDecode && m_appliedGeneration != m_requestGeneration) {
        m_decodeDebounce = std::max(0.f, m_decodeDebounce - dt);
        if (m_decodeDebounce <= 0.f)
            startPendingDecode(m_requestedTitleId, m_nextCanvasW, m_nextCanvasH,
                               m_nextUseCache);
    } else if (!m_pendingDecode && !m_readyArtwork && !m_preloadPaused
               && m_sets[m_current].hasHero
               && m_sets[m_current].titleId == m_requestedTitleId
               && (m_sets[m_current].canvasW < m_heroCanvasW
                   || m_sets[m_current].canvasH < m_heroCanvasH)
               && m_sinceFocusChange > 0.35f) {
        // Fast scrolling decoded this hero at the preview canvas. The selection
        // has been still for a moment, so redo it at the configured size and
        // crossfade — the preview only has to cover the settle, not stay.
        DebugLog::log("[steamgriddb-ui] upgrading hero title=%016llX to %dx%d",
                      static_cast<unsigned long long>(m_requestedTitleId),
                      m_heroCanvasW, m_heroCanvasH);
        m_showPreviousDuringCrossfade = true;
        startPendingDecode(m_requestedTitleId, m_heroCanvasW, m_heroCanvasH, true);
    } else if (!m_pendingDecode && !m_readyArtwork
               && !m_preloadPaused && m_preloadGapSec <= 0.f
               && m_sinceFocusChange > 0.4f) {
        // Prefetch exists to warm the neighbours of a settled selection. While
        // the user is still moving it only occupies the two shared decode
        // workers, which is exactly what the focused tile needs to appear.
        for (std::uint64_t titleId : m_preloadTitleIds) {
            const bool decoded = hasDecodedArtwork(titleId, m_portraitBackdrop);
            const bool missing = std::find(m_missingArtworkTitleIds.begin(),
                                           m_missingArtworkTitleIds.end(), titleId)
                != m_missingArtworkTitleIds.end();
            if (!decoded && !missing && !hasGpuArtwork(titleId, m_portraitBackdrop)) {
                DebugLog::log("[steamgriddb-ui] prefetch scheduled title=%016llX",
                              static_cast<unsigned long long>(titleId));
                startPendingDecode(titleId, m_heroCanvasW, m_heroCanvasH, true);
                m_preloadGapSec = m_preloadMinInterval;
                break;
            }
        }
    }
}

void SteamGridDbBackdrop::onRender(nxui::Renderer& renderer) {
    if (!m_enabled || opacity() <= 0.002f) return;
    const float t = std::clamp(m_fadeValue, 0.f, 1.f);
    const float artworkOpacity = std::clamp(m_artworkOpacity.value(), 0.f, 1.f)
                               * opacity();
    // True crossfade: the outgoing hero stays fully opaque under the incoming
    // one for the whole fade, so straight-alpha blending leaves
    // old*(1-t) + new*t on screen and the backdrop never dips to the wallpaper
    // between two games. Cut the previous set early instead and a long fade
    // reads as a hole; this only costs the second quad while a fade runs,
    // and a held hero (orientation change) never leaks a stale slot because
    // it needs m_fadeDuration to be non-zero.
    const bool crossfading = m_showPreviousDuringCrossfade
                          && m_fadeDuration > 0.f
                          && t < 0.999f;
    if (crossfading && artworkOpacity > 0.002f) {
        const ArtworkSet& fromSet = m_sets[1 - m_current];
        const ArtworkSet& toSet = m_sets[m_current];
        // A full single-row hero crossfade can blend both textures in one
        // fragment pass when both sets have the same screen rect and scrim.
        // This removes the second full-screen fade write during the dissolve.
        if (t > 0.002f && m_showHero && useFullHeroOpacity()
            && fromSet.hasHero && toSet.hasHero
            && fromSet.hero.valid() && toSet.hero.valid()
            && fromSet.scrimBaked && toSet.scrimBaked) {
            const nxui::Rect fromRect = heroRectFor(fromSet, fromSet.hero);
            const nxui::Rect toRect = heroRectFor(toSet, toSet.hero);
            if (std::abs(fromRect.x - toRect.x) <= 0.01f
                && std::abs(fromRect.y - toRect.y) <= 0.01f
                && std::abs(fromRect.width - toRect.width) <= 0.01f
                && std::abs(fromRect.height - toRect.height) <= 0.01f) {
                renderer.drawTextureCrossfade(
                    &fromSet.hero, &toSet.hero, fromRect, t,
                    nxui::Color::white().withAlpha(artworkOpacity * 0.94f));
                // The outgoing logo stays hidden; the incoming logo fades in.
                drawSetLogo(renderer, toSet, t * artworkOpacity);
                return;
            }
        }
        // The outgoing hero may belong to another game. Never carry its
        // logo across the fade: a title without a logo would otherwise
        // briefly wear the previous title's mark.
        drawSet(renderer, fromSet, artworkOpacity, false);
    }
    if (t * artworkOpacity > 0.002f)
        drawSet(renderer, m_sets[m_current], t * artworkOpacity);
}

void SteamGridDbBackdrop::setPortraitBackdrop(bool portrait) {
    if (m_portraitBackdrop == portrait)
        return;
    const std::uint64_t titleId = m_requestedTitleId;
    const bool prevPortrait = m_portraitBackdrop;
    m_portraitBackdrop = portrait;
    // The pending no-art fade belongs to the old orientation; the new slot
    // either has a held hero or is about to be requested.
    m_pendingNoArtworkClear = false;

    // Cancel work baked for the previous slot; keep GPU/CPU warms so a
    // prefetched opposite crop can swap in on the same frame as the rotate.
    if (m_pendingDecode && m_pendingDecode->state)
        m_pendingDecode->state->cancelled.store(true);
    m_pendingDecode.reset();
    m_readyArtwork.reset();

    if (titleId != 0
        && presentationEqual(SteamGridDbManager::heroPresentation(titleId, prevPortrait),
                             SteamGridDbManager::heroPresentation(titleId, portrait))) {
        // Same crop in both Customize Hero slots — retag and keep drawing.
        for (auto& set : m_sets) {
            if (set.titleId == titleId)
                set.portrait = portrait;
        }
        m_holdDisplayedHero = false;
        return;
    }

    if (titleId != 0 && tryApplyOrientationCaches(titleId))
        return;

    // Miss: hold the previous hero until showTitle reloads the new slot.
    m_holdDisplayedHero = hasDisplayedHero() || m_sets[m_current].hasLogo;
    m_requestedTitleId = 0;
    m_requestedLogoTitleId = 0;
}
