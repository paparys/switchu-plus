#include "GlossyIcon.hpp"
#include "core/PlaytimeStore.hpp"
#include "FolderPalette.hpp"
#include "FolderStyleDraw.hpp"
#include "core/FolderStore.hpp"
#include "core/WidgetStore.hpp"
#include "BatteryDrawing.hpp"
#include "CartridgeDraw.hpp"
#include "core/DebugLog.hpp"
#include "ui/UiStyle.hpp"
#include "ui/FocusHighlight.hpp"
#include "ui/TextFit.hpp"
#include <nxui/core/Renderer.hpp>
#include <nxui/core/Font.hpp>
#include <nxui/core/I18n.hpp>
#include <nxui/core/ThreadPool.hpp>
#include <nxui/third_party/stb/stb_image.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <ctime>
#include <cmath>
#include <unordered_map>
#include <filesystem>
#include <fstream>

struct WidgetGifDecodeState {
    std::vector<std::vector<std::uint8_t>> frames;
    std::vector<int> durationsMs;
    int width = 0;
    int height = 0;
    long decodeMilliseconds = 0;
    std::atomic<bool> cancelled{false};
};

namespace {

constexpr int kWidgetAnimationMaximumSide = 192;
constexpr std::size_t kWidgetAnimationGpuBytes = 1u * 1024u * 1024u;

bool hasGifExtension(std::string path) {
    std::transform(path.begin(), path.end(), path.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return path.ends_with(".gif");
}

nxui::Rect centeredCoverSource(const nxui::Texture& texture,
                               const nxui::Rect& destination) {
    const float sourceWidth = static_cast<float>(texture.width());
    const float sourceHeight = static_cast<float>(texture.height());
    if (sourceWidth <= 0.f || sourceHeight <= 0.f ||
        destination.width <= 0.f || destination.height <= 0.f)
        return {0.f, 0.f, sourceWidth, sourceHeight};

    const float sourceAspect = sourceWidth / sourceHeight;
    const float targetAspect = destination.width / destination.height;
    if (sourceAspect > targetAspect) {
        const float croppedWidth = sourceHeight * targetAspect;
        return {(sourceWidth - croppedWidth) * 0.5f, 0.f,
                croppedWidth, sourceHeight};
    }
    const float croppedHeight = sourceWidth / targetAspect;
    return {0.f, (sourceHeight - croppedHeight) * 0.5f,
            sourceWidth, croppedHeight};
}

void decodeWidgetGif(const std::string& path,
                     const std::shared_ptr<WidgetGifDecodeState>& state) {
    if (!state || state->cancelled.load()) return;
    const auto started = std::chrono::steady_clock::now();
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input.is_open()) return;
    const std::streamoff size = input.tellg();
    if (size <= 0 || size > static_cast<std::streamoff>(64u * 1024u * 1024u)) return;
    input.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!input.read(reinterpret_cast<char*>(bytes.data()),
                    static_cast<std::streamsize>(bytes.size())) ||
        state->cancelled.load())
        return;

    int* delays = nullptr;
    int width = 0;
    int height = 0;
    int frameCount = 0;
    int channels = 0;
    stbi_uc* decoded = stbi_load_gif_from_memory(
        bytes.data(), static_cast<int>(bytes.size()), &delays,
        &width, &height, &frameCount, &channels, 4);
    if (!decoded || width <= 0 || height <= 0 || frameCount <= 0) {
        if (decoded) stbi_image_free(decoded);
        if (delays) stbi_image_free(delays);
        return;
    }
    // stb has already produced every frame; the compressed GIF copy is no
    // longer needed while the scaled frames are built.
    bytes.clear();
    bytes.shrink_to_fit();

    int outputWidth = width;
    int outputHeight = height;
    if (outputWidth > kWidgetAnimationMaximumSide ||
        outputHeight > kWidgetAnimationMaximumSide) {
        const float scale = std::min(
            static_cast<float>(kWidgetAnimationMaximumSide) / outputWidth,
            static_cast<float>(kWidgetAnimationMaximumSide) / outputHeight);
        outputWidth = std::max(1, static_cast<int>(std::round(outputWidth * scale)));
        outputHeight = std::max(1, static_cast<int>(std::round(outputHeight * scale)));
    }
    const std::size_t bytesPerFrame = static_cast<std::size_t>(outputWidth) *
        outputHeight * 4u;
    const int selectedFrameCount = std::min(frameCount, static_cast<int>(
        std::max<std::size_t>(1u, kWidgetAnimationGpuBytes /
            std::max<std::size_t>(1u, bytesPerFrame))));

    state->width = outputWidth;
    state->height = outputHeight;
    state->frames.reserve(static_cast<std::size_t>(selectedFrameCount));
    state->durationsMs.reserve(static_cast<std::size_t>(selectedFrameCount));
    for (int frame = 0; frame < selectedFrameCount && !state->cancelled.load(); ++frame) {
        const int sourceFrame = frame * frameCount / selectedFrameCount;
        const int nextSourceFrame = (frame + 1) * frameCount / selectedFrameCount;
        const auto* source = decoded +
            static_cast<std::size_t>(sourceFrame) * width * height * 4u;
        std::vector<std::uint8_t> pixels(bytesPerFrame);
        if (outputWidth == width && outputHeight == height) {
            std::copy_n(source, bytesPerFrame, pixels.data());
        } else {
            for (int y = 0; y < outputHeight; ++y) {
                const int sourceY = y * height / outputHeight;
                for (int x = 0; x < outputWidth; ++x) {
                    const int sourceX = x * width / outputWidth;
                    const auto* pixel = source +
                        (static_cast<std::size_t>(sourceY) * width + sourceX) * 4u;
                    auto* target = pixels.data() +
                        (static_cast<std::size_t>(y) * outputWidth + x) * 4u;
                    std::copy_n(pixel, 4, target);
                }
            }
        }
        int duration = 0;
        for (int sourceIndex = sourceFrame;
             sourceIndex < nextSourceFrame; ++sourceIndex)
            duration += delays ? delays[sourceIndex] : 100;
        state->frames.push_back(std::move(pixels));
        state->durationsMs.push_back(std::max(20, duration));
    }
    stbi_image_free(decoded);
    if (delays) stbi_image_free(delays);
    if (state->cancelled.load()) {
        state->frames.clear();
        state->durationsMs.clear();
    }
    state->decodeMilliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started).count();
}

nxui::Vec2 cachedFontMeasure(nxui::Font* font, const std::string& text) {
    if (!font)
        return {0.f, 0.f};
    static std::unordered_map<const nxui::Font*,
                              std::unordered_map<std::string, nxui::Vec2>> cache;
    static std::size_t entries = 0;
    auto& byText = cache[font];
    const auto it = byText.find(text);
    if (it != byText.end())
        return it->second;

    if (entries >= 1024) {
        cache.clear();
        entries = 0;
    }
    auto& fresh = cache[font];
    const auto inserted = fresh.emplace(text, font->measure(text));
    if (inserted.second)
        ++entries;
    return inserted.first->second;
}

enum class BatteryGlyphKind { Console, JoyLeft, JoyRight, Pro };

float textureAspect(nxui::Texture* tex, float fallback) {
    if (!tex || !tex->valid())
        return fallback;
    return static_cast<float>(tex->width()) /
        std::max(1.f, static_cast<float>(tex->height()));
}

nxui::Rect containIcon(const nxui::Vec2& center, float maxWidth, float maxHeight,
                       float aspect) {
    nxui::Rect iconRect{center.x - maxWidth * 0.5f,
                        center.y - maxHeight * 0.50f,
                        maxWidth, maxHeight};
    if (aspect > maxWidth / maxHeight) {
        iconRect.height = maxWidth / aspect;
        iconRect.y += (maxHeight - iconRect.height) * 0.5f;
    } else {
        iconRect.width = maxHeight * aspect;
        iconRect.x += (maxWidth - iconRect.width) * 0.5f;
    }
    return iconRect;
}

void drawSwitchAssembly(nxui::Renderer& ren, const nxui::Rect& bounds,
                        nxui::Texture* body, nxui::Texture* left,
                        nxui::Texture* right, const nxui::Color& bodyTint,
                        const nxui::Color& leftTint, const nxui::Color& rightTint) {
    // Tablet-only Console_Screen between independently tinted Joy-Cons.
    // Console.png draws the rails ~95% of the tablet height and centered;
    // standalone Joy-Con glyphs are taller, so match that composite ratio.
    constexpr float kJoyHeightFrac = 238.6f / 250.f;
    const float joyAspect = textureAspect(left, 194.f / 600.f);
    const float rightAspect = textureAspect(right, joyAspect);
    const float bodyAspect = textureAspect(body, 431.f / 250.f);
    float bodyH = bounds.height;
    float joyH = bodyH * kJoyHeightFrac;
    float joyW = joyH * joyAspect;
    float rightW = joyH * rightAspect;
    float bodyW = bodyH * bodyAspect;
    float gap = std::max(1.6f, bodyH * 0.028f);
    float width = joyW + rightW + bodyW + 2.f * gap;
    if (width > bounds.width && width > 1.f) {
        const float scale = bounds.width / width;
        bodyH *= scale;
        joyH *= scale;
        joyW *= scale;
        rightW *= scale;
        bodyW *= scale;
        gap *= scale;
        width = bounds.width;
    }
    const float x0 = bounds.x + (bounds.width - width) * 0.5f;
    const float bodyY = bounds.y + (bounds.height - bodyH) * 0.5f;
    const float joyY = bodyY + (bodyH - joyH) * 0.5f;
    if (left && left->valid())
        ren.drawTexture(left, {x0, joyY, joyW, joyH}, leftTint);
    if (body && body->valid())
        ren.drawTexture(body, {x0 + joyW + gap, bodyY, bodyW, bodyH}, bodyTint);
    if (right && right->valid())
        ren.drawTexture(right,
                        {x0 + joyW + gap + bodyW + gap, joyY, rightW, joyH},
                        rightTint);
}

void drawBatteryRing(nxui::Renderer& ren, const nxui::Vec2& center,
                     float radius, int percent, bool charging,
                     BatteryGlyphKind kind, nxui::Texture* deviceIcon,
                     const nxui::Color& deviceTint,
                     nxui::Texture* consoleBody, nxui::Texture* joyLeft,
                     nxui::Texture* joyRight, const nxui::Color& bodyTint,
                     const nxui::Color& railLeft, const nxui::Color& railRight,
                     nxui::Font* font, float opacity,
                     float percentY, float percentScale,
                     bool lightTheme) {
    constexpr int segments = 64;
    constexpr float tau = 6.28318530718f;
    constexpr float startAngle = -1.57079632679f;
    const float thickness = std::max(3.2f, radius * 0.075f);
    const float progress = std::clamp(percent / 100.f, 0.f, 1.f);
    const nxui::Color track = lightTheme
        ? nxui::Color(0.f, 0.f, 0.f, 0.16f * opacity)
        : nxui::Color::white().withAlpha(0.22f * opacity);
    const nxui::Color activeColor = percent <= 20
        ? nxui::Color(1.f, 0.32f, 0.28f, opacity)
        : nxui::Color(0.18f, 0.86f, 0.48f, opacity);
    const nxui::Color stage = lightTheme
        ? nxui::Color(0.f, 0.f, 0.f, 0.05f * opacity)
        : nxui::Color::white().withAlpha(0.08f * opacity);
    ren.drawCircle(center, std::max(1.f, radius - thickness), stage, 40);
    for (int i = 0; i < segments; ++i) {
        const float a0 = startAngle + tau * static_cast<float>(i) / segments;
        const float a1 = startAngle + tau * static_cast<float>(i + 1) / segments;
        ren.drawLine({center.x + std::cos(a0) * radius,
                      center.y + std::sin(a0) * radius},
                     {center.x + std::cos(a1) * radius,
                      center.y + std::sin(a1) * radius},
                     track, thickness);
    }
    if (progress > 0.f) {
        const int activeSegments = std::max(1,
            static_cast<int>(std::ceil(progress * segments)));
        for (int i = 0; i < activeSegments; ++i) {
            const float t0 = std::min(progress, static_cast<float>(i) / segments);
            const float t1 = std::min(progress, static_cast<float>(i + 1) / segments);
            const float a0 = startAngle + tau * t0;
            const float a1 = startAngle + tau * t1;
            ren.drawLine({center.x + std::cos(a0) * radius,
                          center.y + std::sin(a0) * radius},
                         {center.x + std::cos(a1) * radius,
                          center.y + std::sin(a1) * radius},
                         activeColor, thickness);
        }
        const float endAngle = startAngle + tau * progress;
        const float cap = thickness * 0.5f;
        ren.drawCircle({center.x, center.y - radius}, cap, activeColor, 16);
        ren.drawCircle({center.x + std::cos(endAngle) * radius,
                        center.y + std::sin(endAngle) * radius},
                       cap, activeColor, 16);
    }

    const nxui::Color tint = deviceTint.withAlpha(opacity);
    if (kind == BatteryGlyphKind::Console) {
        // Keep a clear air gap vs the ring (same breathing room as Joy-Cons).
        const nxui::Rect assembly{center.x - radius * 0.82f,
                                  center.y - radius * 0.34f,
                                  radius * 1.64f, radius * 0.68f};
        drawSwitchAssembly(ren, assembly, consoleBody, joyLeft, joyRight,
                           bodyTint.withAlpha(opacity),
                           railLeft.withAlpha(opacity),
                           railRight.withAlpha(opacity));
    } else if (deviceIcon && deviceIcon->valid()) {
        const bool landscape = kind == BatteryGlyphKind::Pro;
        const float maxWidth = radius * (landscape ? 1.58f : 0.58f);
        const float maxHeight = radius * (landscape ? 1.08f : 1.52f);
        const float aspect = textureAspect(deviceIcon, landscape ? 1.44f : 0.33f);
        ren.drawTexture(deviceIcon,
                        containIcon(center, maxWidth, maxHeight, aspect), tint);
    } else if (kind == BatteryGlyphKind::Pro) {
        const nxui::Rect hull{center.x - radius * 0.64f,
                              center.y - radius * 0.24f,
                              radius * 1.28f, radius * 0.48f};
        ren.drawRoundedRect(hull, tint, hull.height * 0.42f);
    } else {
        const float jw = radius * 0.42f;
        const float jh = radius * 1.28f;
        const nxui::Rect joy{center.x - jw * 0.5f, center.y - jh * 0.5f, jw, jh};
        ren.drawRoundedRect(joy, tint, jw * 0.46f);
    }
    // Console charging is already shown in the top HUD; keep the bolt for
    // controller rings only so the handheld glyph stays uncluttered.
    if (charging && kind != BatteryGlyphKind::Console) {
        const nxui::Rect bolt{center.x + radius * 0.42f,
                              center.y - radius * 0.62f,
                              radius * 0.22f, radius * 0.30f};
        switchu::battery_drawing::drawLightningBolt(
            ren, bolt, nxui::Color(1.f, 0.86f, 0.18f, opacity),
            nxui::Color(1.f, 0.64f, 0.08f, opacity * 0.72f),
            std::max(0.8f, radius * 0.018f));
    }
    if (font) {
        const std::string text = std::to_string(percent) + "%";
        const float scale = std::max(0.34f, radius / 72.f * 0.50f);
        const auto measured = cachedFontMeasure(font, text);
        const nxui::Color textColor = lightTheme
            ? nxui::Color(0.12f, 0.14f, 0.18f, 0.92f * opacity)
            : nxui::Color::white().withAlpha(0.94f * opacity);
        ren.drawText(text,
                     {center.x - measured.x * percentScale * 0.5f, percentY}, font,
                     textColor, percentScale);
    }
}

} // namespace


GlossyIcon::GlossyIcon() {
    m_animScale.setImmediate(0.f);
    m_appearOpacity.setImmediate(0.f);
    m_focusScale.setImmediate(1.f);
    m_focusGlow.setImmediate(0.f);
    m_startPrompt.setImmediate(0.f);
    m_promptReveal = 0.f;
    m_startPromptFrost.setImmediate(0.f);
    m_jiggleAmount.setImmediate(0.f);
    setCornerRadius(16.f);
    setPadding(8.f);
    // Icons are artwork plus their own rim highlight. The liquid-glass surface
    // only shaded the 8px border around the art, and it cost a backdrop sample
    // and shader pass per tile every frame.
    setPanelHighlightEnabled(false);
    setBlurEnabled(false);
    setPanelShadowEnabled(false);
    setPanelGrainEnabled(false);
}

GlossyIcon::~GlossyIcon() {
    if (m_widgetGifDecode)
        m_widgetGifDecode->cancelled.store(true);
}

void GlossyIcon::setWidgetData(switchu::widgets::WidgetType type,
                               int columns, int rows,
                               std::string primary, std::string secondary,
                               const std::string& assetPath,
                               nxui::GpuDevice* gpu, nxui::Renderer* renderer,
                               bool deferAssetLoad) {
    m_widgetType = type;
    m_widgetColumns = std::max(1, columns);
    m_widgetRows = std::max(1, rows);
    m_widgetPrimary = std::move(primary);
    m_widgetSecondary = std::move(secondary);
    if (m_widgetGifDecode)
        m_widgetGifDecode->cancelled.store(true);
    m_widgetGifDecode.reset();
    m_widgetGifDecodeFuture = {};
    m_widgetGifUploadIndex = 0;
    m_widgetAssetPath = assetPath;
    m_widgetAssetLoadAttempted = false;
    m_widgetTexture.reset();
    m_widgetAnimation.clear();
    m_widgetExternalTexture = nullptr;
    if (assetPath.empty() || !gpu || !renderer || deferAssetLoad) return;

    loadWidgetImageAsset(*gpu, *renderer);
}

bool GlossyIcon::isWidgetImageAssetLoaded() const {
    return m_widgetAnimation.hasFrames() ||
           (m_widgetTexture && m_widgetTexture->valid());
}

bool GlossyIcon::loadWidgetImageAsset(nxui::GpuDevice& gpu,
                                      nxui::Renderer& renderer) {
    if (m_widgetAssetPath.empty()) return false;
    if (isWidgetImageAssetLoaded()) return true;

    m_widgetAssetLoadAttempted = true;

    std::string extension = m_widgetAssetPath;
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if ((extension.ends_with(".webp") || extension.ends_with(".gif")) &&
        m_widgetAnimation.load(gpu, renderer, m_widgetAssetPath,
                               kWidgetAnimationMaximumSide,
                               kWidgetAnimationGpuBytes)) {
        if (m_widgetAnimation.frameCount() > 0) return true;
    }

    auto texture = std::make_unique<nxui::Texture>();
    if (texture->loadFromFile(gpu, renderer, m_widgetAssetPath, 512)) {
        m_widgetTexture = std::move(texture);
        return true;
    }
    return false;
}

bool GlossyIcon::startWidgetImageAssetLoad(nxui::ThreadPool& threadPool,
                                           nxui::GpuDevice& gpu,
                                           nxui::Renderer& renderer) {
    if (m_widgetAssetPath.empty() || isWidgetImageAssetLoaded() ||
        isWidgetImageAssetLoading())
        return false;
    if (!hasGifExtension(m_widgetAssetPath))
        return loadWidgetImageAsset(gpu, renderer);

    m_widgetAssetLoadAttempted = true;
    m_widgetGifUploadIndex = 0;
    auto state = std::make_shared<WidgetGifDecodeState>();
    m_widgetGifDecode = state;
    const std::string path = m_widgetAssetPath;
    m_widgetGifDecodeFuture = threadPool.submit(
        [state, path]() { decodeWidgetGif(path, state); });
    return true;
}

bool GlossyIcon::pollWidgetImageAssetLoad(nxui::GpuDevice& gpu,
                                          nxui::Renderer& renderer) {
    if (!m_widgetGifDecode) return false;
    if (m_widgetGifDecodeFuture.valid()) {
        if (m_widgetGifDecodeFuture.wait_for(std::chrono::seconds(0)) !=
            std::future_status::ready)
            return false;
        try {
            m_widgetGifDecodeFuture.get();
            DebugLog::log("[widget-gif] decoded frames=%d size=%dx%d in %ldms path=%s",
                          static_cast<int>(m_widgetGifDecode->frames.size()),
                          m_widgetGifDecode->width, m_widgetGifDecode->height,
                          m_widgetGifDecode->decodeMilliseconds,
                          m_widgetAssetPath.c_str());
        } catch (...) {
            m_widgetGifDecode->cancelled.store(true);
        }
    }

    auto state = m_widgetGifDecode;
    if (state->cancelled.load() || state->frames.empty() ||
        state->width <= 0 || state->height <= 0) {
        m_widgetGifDecode.reset();
        m_widgetGifUploadIndex = 0;
        return false;
    }
    if (m_widgetGifUploadIndex >= state->frames.size()) {
        m_widgetGifDecode.reset();
        m_widgetGifUploadIndex = 0;
        return false;
    }

    const std::size_t index = m_widgetGifUploadIndex;
    const bool uploaded = m_widgetAnimation.appendFrame(
        gpu, renderer, state->frames[index].data(),
        state->width, state->height, state->durationsMs[index]);
    if (!uploaded) {
        state->cancelled.store(true);
        m_widgetGifDecode.reset();
        m_widgetGifUploadIndex = 0;
        return false;
    }
    ++m_widgetGifUploadIndex;
    if (m_widgetGifUploadIndex >= state->frames.size()) {
        DebugLog::log("[widget-gif] upload complete frames=%d path=%s",
                      static_cast<int>(state->frames.size()),
                      m_widgetAssetPath.c_str());
        m_widgetGifDecode.reset();
        m_widgetGifUploadIndex = 0;
    }
    return true;
}

bool GlossyIcon::isWidgetImageAssetLoading() const {
    return static_cast<bool>(m_widgetGifDecode);
}

void GlossyIcon::allowWidgetImageAssetRetry() {
    if (!isWidgetImageAssetLoading())
        m_widgetAssetLoadAttempted = false;
}

bool GlossyIcon::unloadWidgetImageAsset() {
    const bool hadGpuAsset = isWidgetImageAssetLoaded();
    if (m_widgetGifDecode)
        m_widgetGifDecode->cancelled.store(true);
    m_widgetGifDecode.reset();
    m_widgetGifDecodeFuture = {};
    m_widgetGifUploadIndex = 0;
    m_widgetAnimation.clear();
    m_widgetTexture.reset();
    m_widgetExternalTexture = nullptr;
    m_widgetAssetLoadAttempted = false;
    return hadGpuAsset;
}

void GlossyIcon::setWidgetGameAssets(std::uint64_t titleId,
                                     const std::string& heroPath,
                                     const std::string& logoPath,
                                     const std::vector<std::uint8_t>& iconData,
                                     nxui::GpuDevice* gpu,
                                     nxui::Renderer* renderer) {
    m_widgetGameTitleId = titleId;
    m_widgetHeroTexture.reset();
    m_widgetLogoTexture.reset();
    m_widgetGameIconTexture.reset();
    m_widgetHero = nullptr;
    m_widgetLogo = nullptr;
    m_widgetGameIcon = nullptr;
    if (titleId == 0 || !gpu || !renderer) return;

    std::error_code error;
    if (!heroPath.empty() && std::filesystem::is_regular_file(heroPath, error)) {
        auto hero = std::make_unique<nxui::Texture>();
        if (hero->loadFromFile(*gpu, *renderer, heroPath, 640)) {
            m_widgetHeroTexture = std::move(hero);
            m_widgetHero = m_widgetHeroTexture.get();
        }
    }
    error.clear();
    if (!logoPath.empty() && std::filesystem::is_regular_file(logoPath, error)) {
        auto logo = std::make_unique<nxui::Texture>();
        if (logo->loadFromFile(*gpu, *renderer, logoPath, 384)) {
            m_widgetLogoTexture = std::move(logo);
            m_widgetLogo = m_widgetLogoTexture.get();
        }
    }
    if (!iconData.empty()) {
        auto gameIcon = std::make_unique<nxui::Texture>();
        if (gameIcon->loadFromMemory(*gpu, *renderer,
                                     iconData.data(), iconData.size(), 192)) {
            m_widgetGameIconTexture = std::move(gameIcon);
            m_widgetGameIcon = m_widgetGameIconTexture.get();
            m_tex = m_widgetGameIcon;
        }
    }
}

void GlossyIcon::setWidgetGameTextures(std::uint64_t titleId,
                                       nxui::Texture* hero,
                                       nxui::Texture* logo,
                                       nxui::Texture* gameIcon) {
    m_widgetGameTitleId = titleId;
    m_widgetHero = hero;
    m_widgetLogo = logo;
    m_widgetGameIcon = gameIcon;
    if (gameIcon) m_tex = gameIcon;
}

void GlossyIcon::copyWidgetPresentationFrom(GlossyIcon& source) {
    m_entryKind = source.m_entryKind;
    m_folderPreviewCount = source.m_folderPreviewCount;
    m_folderVisualSeed = source.m_folderVisualSeed;
    m_folderColorIndex = source.m_folderColorIndex;
    m_folderStyleIndex = source.m_folderStyleIndex;
    m_folderShowCover = source.m_folderShowCover;
    m_folderCover = source.m_folderCover;
    m_folderCoverIsPoster = source.m_folderCoverIsPoster;
    m_folderPeekComposite = source.m_folderPeekComposite;
    m_folderPeeks = source.m_folderPeeks;
    m_folderPeekCount = source.m_folderPeekCount;
    m_folderPeekColumns = source.m_folderPeekColumns;
    m_folderPeekRows = source.m_folderPeekRows;
    m_folderCoverTitleId = source.m_folderCoverTitleId;
    m_themeMode = source.m_themeMode;
    m_widgetType = source.m_widgetType;
    m_widgetColumns = source.m_widgetColumns;
    m_widgetRows = source.m_widgetRows;
    m_widgetPrimary = source.m_widgetPrimary;
    m_widgetSecondary = source.m_widgetSecondary;
    m_widgetHeader = source.m_widgetHeader;
    m_consoleBatteryPercent = source.m_consoleBatteryPercent;
    m_consoleBatteryCharging = source.m_consoleBatteryCharging;
    m_controllerBatteries = source.m_controllerBatteries;
    m_batteryConsoleIcon = source.m_batteryConsoleIcon;
    m_batteryJoyconLeftIcon = source.m_batteryJoyconLeftIcon;
    m_batteryJoyconRightIcon = source.m_batteryJoyconRightIcon;
    m_batteryProIcon = source.m_batteryProIcon;
    m_batteryRailLeft = source.m_batteryRailLeft;
    m_batteryRailRight = source.m_batteryRailRight;
    m_widgetGameTitleId = source.m_widgetGameTitleId;
    m_widgetHero = source.m_widgetHero;
    m_widgetLogo = source.m_widgetLogo;
    m_widgetGameIcon = source.m_widgetGameIcon;
    m_wideGameHero = source.m_wideGameHero;
    m_wideGameLogo = source.m_wideGameLogo;
    m_wiiChannel = source.m_wiiChannel;
    m_tallGamePoster = source.m_tallGamePoster;
    m_widgetExternalTexture = source.    m_widgetAnimation.hasFrames()
        ? source.m_widgetAnimation.currentFrame()
        : source.m_widgetTexture.get();
    m_font = source.m_font;
    m_loadingColor = source.m_loadingColor;
    m_tex = source.m_tex;
    m_hadArtTexture = m_tex && m_tex->valid();
    m_artReveal = m_hadArtTexture ? 1.f : 0.f;
    m_posterFrame = source.m_posterFrame;
    m_cartridge = source.m_cartridge;
    m_artworkFullBleed = source.m_artworkFullBleed;
    m_titleOverlay = source.m_titleOverlay;
    m_listRow = source.m_listRow;
    m_aspectRatio = source.m_aspectRatio;
    setCornerRadius(source.cornerRadius());
    setBaseColor(source.baseColor());
}

void GlossyIcon::onFocusGained() {
    m_focused = true;
    // The lift is the resting focus size; overshoot controls the spring in the
    // arrival animation. Defaults reproduce the shipped 1.075 out-cubic pop.
    if (!m_focusLiftEnabled) {
        m_focusScale.setImmediate(1.f);
        m_focusGlow.set(1.f, 0.16f, nxui::Easing::outCubic);
        if (!m_motionPaused)
            m_shineT = 0.f;
        return;
    }
    float lift = 0.075f * std::clamp(switchu::ui::style::focusLiftPct, 0, 150) / 100.f;
    const int overshoot = std::clamp(switchu::ui::style::focusOvershootPct, 0, 100);
    const bool wiiTile = m_wiiuTile || m_wiiChannel;
    // Wii U and Wii tiles grow cleanly and a little faster; the generic
    // overshoot spring reads as a bounce on the flat icon wall.
    if (!wiiTile)
        lift *= 1.f + 0.08f * static_cast<float>(overshoot) / 100.f;
    const float focusDur = wiiTile ? 0.17f : 0.20f;
    m_focusScale.set(1.f + lift, focusDur,
                     (overshoot > 0 && !wiiTile)
                         ? nxui::Easing::outBack : nxui::Easing::outCubic);
    m_focusGlow.set(1.f, wiiTile ? 0.14f : 0.16f, nxui::Easing::outCubic);
    if (!m_motionPaused) {
        m_shineT = 0.f;
        m_focusPopT = 0.f;
    }
}

void GlossyIcon::onFocusLost() {
    m_focused = false;
    m_focusPopT = 1.f;
    const bool wiiTile = m_wiiuTile || m_wiiChannel;
    m_focusScale.set(1.f, wiiTile ? 0.15f : 0.20f, nxui::Easing::outCubic);
    m_focusGlow.set(0.f, wiiTile ? 0.14f : 0.16f, nxui::Easing::outCubic);
    m_startPromptFrost.setImmediate(0.f);
    m_promptBlurRectValid = false;
    m_renderFocusHint = false;
    m_startPromptWanted = false;
    m_startPrompt.setImmediate(m_promptReveal);
    // Drop an in-flight sweep too: scrolling fast can hand focus to a new tile
    // every few frames, and letting each old tile finish would pile many
    // stepped bands (and their vertices) on screen at once.
    m_shineT = -1.f;
}

void GlossyIcon::startAppear(float delay) {
    m_appearDelay = delay;
    m_appearTimer = 0.f;
    m_appearing   = true;
    m_disappearing = false;
    m_animScale.setImmediate(0.f);
    m_appearOpacity.setImmediate(0.f);
}

void GlossyIcon::startDisappear(const nxui::Rect& target, float delay, float dur) {
    m_appearing = false;
    m_disappearing = true;
    m_appearOrigin = target;
    m_hasAppearOrigin = true;
    m_animScale.set(0.f, dur, nxui::Easing::inCubic, delay);
    m_appearOpacity.set(0.f, dur, nxui::Easing::inCubic, delay);
}

void GlossyIcon::startGlideFrom(const nxui::Rect& from, float dur) {
    // Reuse the appear-origin plumbing: while an origin is armed the tile keeps
    // its full scale and simply lerps from that rect to its slot, so forcing the
    // opacity to 1 makes it a pure translation.
    m_appearing = false;
    m_disappearing = false;
    m_appearDelay = 0.f;
    m_appearTimer = 0.f;
    m_appearOrigin = from;
    m_hasAppearOrigin = true;
    m_appearOpacity.setImmediate(1.f);
    m_animScale.setImmediate(0.f);
    m_animScale.set(1.f, dur, nxui::Easing::outCubic);
}

void GlossyIcon::forceVisible() {
    m_appearing = false;
    m_disappearing = false;
    m_hasAppearOrigin = false;
    m_appearDelay = 0.f;
    m_appearTimer = 0.f;
    m_animScale.setImmediate(1.f);
    m_appearOpacity.setImmediate(1.f);
}

void GlossyIcon::forceArtVisible() {
    m_hadArtTexture = m_tex && m_tex->valid();
    m_artReveal = m_hadArtTexture ? 1.f : 0.f;
}

void GlossyIcon::setJiggle(bool on, float phaseSeed) {
    if (on && !m_jiggle)
        m_jigglePhase = 0.f;
    m_jiggle = on;
    m_jiggleSeed = phaseSeed;
    m_jiggleAmount.set(on ? 1.f : 0.f, 0.18f, nxui::Easing::outCubic);
}

void GlossyIcon::onContentUpdate(float dt) {
    // The Start prompt has its own clock so it does not stop when the global
    // animation manager is frozen or a shared tween is dropped.
    const float promptTarget = m_startPromptWanted ? 1.f : 0.f;
    if (m_promptReveal != promptTarget) {
        const float step = dt * (m_startPromptWanted ? 5.5f : 8.0f);
        if (m_promptReveal < promptTarget)
            m_promptReveal = std::min(promptTarget, m_promptReveal + step);
        else
            m_promptReveal = std::max(promptTarget, m_promptReveal - step);
    }
    if (!m_motionPaused && m_focusPopT < 1.f)
        m_focusPopT = std::min(1.f, m_focusPopT + dt / (m_wiiuTile ? 0.24f : 0.30f));
    if (m_appearing) {
        m_appearTimer += dt;
        if (m_appearTimer >= m_appearDelay) {
            m_appearing = false;
            m_animScale.set(1.f, 0.4f, nxui::Easing::outExpo);
            m_appearOpacity.set(1.f, 0.3f, nxui::Easing::outExpo);
        }
    }
    // Off-screen pages still receive update ticks through the widget tree, but
    // nothing they advance can be seen. The appear timer above still runs so a
    // tile is fully arrived when it scrolls in; the shimmer, widget frames,
    // jiggle phase and shine sweep can wait until the rect is near the screen.
    const nxui::Rect& bounds = m_rect;
    // Visible area is the live canvas (720x1280 in Flip-Grip), captured from
    // the renderer in the previous frame. Walking the widget tree for every
    // tile on every frame was the same answer read repeatedly.
    const bool onScreen = bounds.right() > -64.f && bounds.x < m_viewW + 64.f
                       && bounds.bottom() > -64.f && bounds.y < m_viewH + 64.f;
    if (!onScreen) {
        // A tile that leaves the screen may come back after a session ends;
        // re-read playtime on its next visible frame instead of trusting the
        // cached value indefinitely.
        m_playtimeSourceValid = false;
        return;
    }
    m_playtimeRefresh += dt;
    if (m_playtimeRefresh >= 1.f) {
        m_playtimeRefresh = 0.f;
        m_playtimeSourceValid = false;
    }
    if (!m_motionPaused)
        m_suspendPulse += dt * 2.8f;
    // Only the gradient highlight animates; a solid accent costs nothing.
    if (!m_motionPaused && switchu::ui::highlight::gradientEnabled())
        m_gradientTime += dt;
    // Skeletons: while a tile has no artwork, run a brief shimmer so a cold
    // start reads as loading instead of as a row of blank cards. It stops on
    // its own, so a title that genuinely has no icon does not shimmer forever.
    const bool hasValidArt = m_tex && m_tex->valid();
    if (hasValidArt) {
        if (!m_hadArtTexture) {
            m_hadArtTexture = true;
            m_artReveal = 0.f;
        } else if (m_artReveal < 1.f) {
            m_artReveal = std::min(1.f, m_artReveal + dt / 0.22f);
        }
    } else {
        m_hadArtTexture = false;
        m_artReveal = 0.f;
    }
    if (!hasValidArt && m_skeletonT < 1.6f)
        m_skeletonT = std::min(1.6f, m_skeletonT + dt);
    if (!m_motionPaused && m_entryKind == GridEntryKind::Widget && m_widgetAnimation.hasFrames())
        m_widgetAnimation.update(dt, true);
    if (!m_motionPaused && (m_jiggle || m_jiggleAmount.value() > 0.001f))
        m_jigglePhase += dt;
    if (m_shineT >= 0.f) {
        // Short and one-shot: the sweep should read as a reflection catching the
        // tile as the cursor lands, not as a looping marquee.
        const float kShineSeconds = m_wiiuTile ? 0.72f : 0.55f;
        m_shineT += dt / kShineSeconds;
        if (m_shineT >= 1.f)
            m_shineT = -1.f;
    }
}

void GlossyIcon::drawFanTiltedTile(nxui::Renderer& ren, const nxui::Rect& r) {
    // Fan side card: rotate the card around its centre. Games paint their
    // artwork across the rigid turn; folder, widget and still-loading faces
    // use the renderer's scoped rotation so their normal content turns with
    // the card. The focused card (tilt 0) keeps the normal rounded glass card.
    if (isCartridgeFace()) {
        const nxui::Rect card = switchu::cart::fitRect(r);
        const nxui::Vec2 centre{r.center().x, r.center().y};
        const bool low = m_scrollLowDetail || m_lowDetail;
        ren.pushRotation(m_fanTilt, centre);
        if (!m_scrollLowDetail && m_shadowOffsetY > 0.01f
            && m_shadowAlpha > 0.001f) {
            ren.drawRoundedRect(
                {card.x + 1.5f, card.y + m_shadowOffsetY,
                 card.width, card.height},
                nxui::Color(0.02f, 0.04f, 0.06f,
                            m_shadowAlpha * 0.8f * m_opacity),
                switchu::cart::shellRadiusFor(card));
        }
        switchu::cart::drawFront(ren, card, m_tex,
                                 low ? nullptr : m_font,
                                 m_titleId, m_opacity, false, 1.f);
        ren.popRotation();
        return;
    }
    const float cs = std::cos(m_fanTilt);
    const float sn = std::sin(m_fanTilt);
    const nxui::Vec2 centre{r.center().x, r.center().y};
    const float hw = std::max(0.5f, r.width * 0.5f);
    const float hh = std::max(0.5f, r.height * 0.5f);
    const auto toScreen = [&](float x, float y) {
        return nxui::Vec2{centre.x + x * cs - y * sn,
                          centre.y + x * sn + y * cs};
    };
    nxui::Vec2 q[4] = {
        toScreen(-hw, -hh),
        toScreen( hw, -hh),
        toScreen( hw,  hh),
        toScreen(-hw,  hh),
    };

    float texW = 1.f;
    float texH = 1.f;
    nxui::Rect src{0.f, 0.f, 1.f, 1.f};
    if (m_tex && m_tex->valid()) {
        texW = std::max(1.f, static_cast<float>(m_tex->width()));
        texH = std::max(1.f, static_cast<float>(m_tex->height()));
        src = m_artworkFullBleed
            ? centeredCoverSource(*m_tex, r)
            : nxui::Rect{0.f, 0.f, texW, texH};
    }

    // A poster frame without poster art keeps its square icon. Contain it in
    // the turned card instead of cover-cropping it, exactly like the normal
    // card path: the body shows through as a letterbox.
    float artHW = hw;
    float artHH = hh;
    if (!m_artworkFullBleed && texW > 0.f && texH > 0.f) {
        const float texAspect = texW / texH;
        // Keep the art rectangle inside the rounded silhouette as well as the
        // straight edges: a square corner needs roughly 0.3 * radius of inset.
        const float pad = std::max(std::min(hw, hh) * 0.08f,
                                   cornerRadius() * 0.33f);
        const float availW = std::max(1.f, hw - pad);
        const float availH = std::max(1.f, hh - pad);
        if (texAspect >= availW / availH) {
            artHW = availW;
            artHH = availW / texAspect;
        } else {
            artHH = availH;
            artHW = availH * texAspect;
        }
    }

    // Inverse-rotate a screen point back into the card's local rectangle to
    // get the exact texture coordinate for the tilted face.
    const auto finalUv = [&](const nxui::Vec2& p) {
        const float dx = p.x - centre.x;
        const float dy = p.y - centre.y;
        const float lx = dx * cs + dy * sn;
        const float ly = -dx * sn + dy * cs;
        const float u = std::clamp(lx / (2.f * hw) + 0.5f, 0.f, 1.f);
        const float v = std::clamp(ly / (2.f * hh) + 0.5f, 0.f, 1.f);
        return nxui::Vec2{
            src.x / texW + u * src.width / texW,
            src.y / texH + v * src.height / texH,
        };
    };

    // Motion tier: a turned card keeps its rotated silhouette and artwork but
    // drops the rounded outline, shadow and border lines. The full mesh below
    // is ~500 triangles per tile; at scroll speed a two-triangle quad is not
    // distinguishable and keeps the whole fan inside the frame budget.
    if (m_scrollLowDetail) {
        nxui::Color body = baseColor();
        body.a = std::max(0.42f, body.a) * m_opacity;
        ren.drawPolygon(q, 4, body);
        const bool missingGameArt = m_entryKind == GridEntryKind::Application
            && (!m_tex || !m_tex->valid());
        if (m_entryKind == GridEntryKind::Folder
            || m_entryKind == GridEntryKind::Widget || missingGameArt) {
            const nxui::Rect savedContentRect = m_rect;
            m_rect = r;
            ren.pushRotation(m_fanTilt, centre);
            onContentRender(ren);
            ren.popRotation();
            m_rect = savedContentRect;
            return;
        }
        if (m_tex && m_tex->valid() && !m_artworkFullBleed) {
            const nxui::Vec2 a = toScreen(-artHW, -artHH);
            const nxui::Vec2 b = toScreen( artHW, -artHH);
            const nxui::Vec2 c = toScreen( artHW,  artHH);
            const nxui::Vec2 d = toScreen(-artHW,  artHH);
            const nxui::Vec2 meshPts[6] = {a, b, c, a, c, d};
            const nxui::Vec2 meshUvs[6] = {
                {0.f, 0.f}, {1.f, 0.f}, {1.f, 1.f},
                {0.f, 0.f}, {1.f, 1.f}, {0.f, 1.f}};
            ren.drawTextureTriangles(m_tex, meshPts, meshUvs, 6,
                                     nxui::Color::white().withAlpha(m_opacity));
        } else if (m_tex && m_tex->valid()) {
            const nxui::Vec2 meshPts[6] = {q[0], q[1], q[2], q[0], q[2], q[3]};
            const nxui::Vec2 meshUvs[6] = {
                finalUv(q[0]), finalUv(q[1]), finalUv(q[2]),
                finalUv(q[0]), finalUv(q[2]), finalUv(q[3])};
            ren.drawTextureTriangles(m_tex, meshPts, meshUvs, 6,
                                     nxui::Color::white().withAlpha(m_opacity));
        }
        return;
    }

    const float radius = std::min(cornerRadius(), std::min(hw, hh) * 0.45f);
    nxui::Vec2 pts[29];
    nxui::Vec2 uvs[29];
    pts[0] = centre;
    uvs[0] = finalUv(centre);
    int count = 1;
    if (radius > 0.5f) {
        constexpr int kArcSegments = 5;
        for (int i = 0; i < 4; ++i) {
            const nxui::Vec2 p = q[i];
            const nxui::Vec2 prev = q[(i + 3) & 3];
            const nxui::Vec2 next = q[(i + 1) & 3];
            const nxui::Vec2 a = prev - p;
            const nxui::Vec2 b = next - p;
            const float la = std::sqrt(a.x * a.x + a.y * a.y);
            const float lb = std::sqrt(b.x * b.x + b.y * b.y);
            if (la < 0.01f || lb < 0.01f) {
                pts[count] = p;
                uvs[count] = finalUv(p);
                ++count;
                continue;
            }
            const float rr = std::min(radius, std::min(la, lb) * 0.45f);
            const nxui::Vec2 a0{p.x + a.x / la * rr, p.y + a.y / la * rr};
            const nxui::Vec2 b0{p.x + b.x / lb * rr, p.y + b.y / lb * rr};
            for (int s = 0; s <= kArcSegments; ++s) {
                const float t = static_cast<float>(s) /
                                static_cast<float>(kArcSegments);
                const float it = 1.f - t;
                pts[count] = nxui::Vec2{
                    it * it * a0.x + 2.f * it * t * p.x + t * t * b0.x,
                    it * it * a0.y + 2.f * it * t * p.y + t * t * b0.y,
                };
                uvs[count] = finalUv(pts[count]);
                ++count;
            }
        }
    } else {
        for (int i = 0; i < 4; ++i) {
            pts[count] = q[i];
            uvs[count] = finalUv(q[i]);
            ++count;
        }
    }

    // The shadow turns with the card so the fan reads as one lifted surface.
    // It follows the same depth/strength sliders as an upright tile, so a
    // zero depth removes it instead of leaving a fixed polygon.
    if (m_shadowOffsetY > 0.01f && m_shadowAlpha > 0.001f) {
        nxui::Vec2 shadow[29];
        for (int i = 0; i < count; ++i) {
            shadow[i] = nxui::Vec2{pts[i].x + 1.5f,
                                   pts[i].y + m_shadowOffsetY};
        }
        ren.drawPolygon(shadow, count,
                        nxui::Color(0.02f, 0.04f, 0.06f,
                                    m_shadowAlpha * 0.8f * m_opacity));
    }

    nxui::Color body = baseColor();
    body.a = std::max(0.42f, body.a) * m_opacity;
    ren.drawPolygon(pts, count, body);

    const bool missingGameArt = m_entryKind == GridEntryKind::Application
        && (!m_tex || !m_tex->valid());
    if (m_entryKind == GridEntryKind::Folder
        || m_entryKind == GridEntryKind::Widget || missingGameArt) {
        // Folder, widget and loading faces are procedural, not a single cover.
        // Draw them through the renderer's scoped rotation so their chrome,
        // peeks, text and loading spinner turn with the same rigid angle as a
        // game cover, instead of sitting upright inside the card.
        const nxui::Rect savedContentRect = m_rect;
        m_rect = r;
        ren.pushRotation(m_fanTilt, centre);
        onContentRender(ren);
        ren.popRotation();
        m_rect = savedContentRect;

        const nxui::Color border(1.f, 1.f, 1.f, 0.10f * m_opacity);
        for (int i = 1; i < count; ++i) {
            const int next = (i + 1 < count) ? i + 1 : 1;
            ren.drawLine(pts[i], pts[next], border, 1.f);
        }
        return;
    }

    if (m_tex && m_tex->valid() && !m_artworkFullBleed) {
        // Contained art is a single turned rectangle inside the card. The
        // square icon (or a differently shaped grid cover) stays uncropped;
        // the rounded body behind it supplies the card silhouette.
        const nxui::Vec2 a = toScreen(-artHW, -artHH);
        const nxui::Vec2 b = toScreen( artHW, -artHH);
        const nxui::Vec2 c = toScreen( artHW,  artHH);
        const nxui::Vec2 d = toScreen(-artHW,  artHH);
        const nxui::Vec2 meshPts[6] = {a, b, c, a, c, d};
        const nxui::Vec2 meshUvs[6] = {
            {0.f, 0.f}, {1.f, 0.f}, {1.f, 1.f},
            {0.f, 0.f}, {1.f, 1.f}, {0.f, 1.f}};
        ren.drawTextureTriangles(m_tex, meshPts, meshUvs, 6,
                                 nxui::Color::white().withAlpha(m_opacity));
    } else if (m_tex && m_tex->valid()) {
        constexpr int kRings = 10;
        constexpr int kMaxBoundary = 28;
        nxui::Vec2 ringPts[kRings][kMaxBoundary];
        nxui::Vec2 ringUvs[kRings][kMaxBoundary];
        const int boundary = std::min(count - 1, kMaxBoundary);
        for (int i = 0; i < boundary; ++i) {
            ringPts[0][i] = pts[i + 1];
            ringUvs[0][i] = uvs[i + 1];
        }
        for (int ring = 1; ring < kRings; ++ring) {
            const float scale = 1.f - static_cast<float>(ring) /
                                      static_cast<float>(kRings);
            for (int i = 0; i < boundary; ++i) {
                const nxui::Vec2& b = pts[i + 1];
                const nxui::Vec2 p{
                    centre.x + (b.x - centre.x) * scale,
                    centre.y + (b.y - centre.y) * scale};
                ringPts[ring][i] = p;
                ringUvs[ring][i] = finalUv(p);
            }
        }

        nxui::Vec2 meshPts[1600];
        nxui::Vec2 meshUvs[1600];
        int meshCount = 0;
        const auto tri = [&](const nxui::Vec2& a, const nxui::Vec2& ua,
                             const nxui::Vec2& b, const nxui::Vec2& ub,
                             const nxui::Vec2& c, const nxui::Vec2& uc) {
            if (meshCount + 3 > 1600) return;
            meshPts[meshCount] = a; meshUvs[meshCount] = ua; ++meshCount;
            meshPts[meshCount] = b; meshUvs[meshCount] = ub; ++meshCount;
            meshPts[meshCount] = c; meshUvs[meshCount] = uc; ++meshCount;
        };
        for (int i = 0; i < boundary; ++i) {
            const int j = (i + 1) % boundary;
            tri(centre, uvs[0],
                ringPts[kRings - 1][i], ringUvs[kRings - 1][i],
                ringPts[kRings - 1][j], ringUvs[kRings - 1][j]);
        }
        for (int ring = kRings - 1; ring >= 1; --ring) {
            for (int i = 0; i < boundary; ++i) {
                const int j = (i + 1) % boundary;
                tri(ringPts[ring][i], ringUvs[ring][i],
                    ringPts[ring][j], ringUvs[ring][j],
                    ringPts[ring - 1][j], ringUvs[ring - 1][j]);
                tri(ringPts[ring][i], ringUvs[ring][i],
                    ringPts[ring - 1][j], ringUvs[ring - 1][j],
                    ringPts[ring - 1][i], ringUvs[ring - 1][i]);
            }
        }
        ren.drawTextureTriangles(m_tex, meshPts, meshUvs, meshCount,
                                 nxui::Color::white().withAlpha(m_opacity));
    }

    const nxui::Color border(1.f, 1.f, 1.f, 0.10f * m_opacity);
    for (int i = 1; i < count; ++i) {
        const int next = (i + 1 < count) ? i + 1 : 1;
        ren.drawLine(pts[i], pts[next], border, 1.f);
    }
}

void GlossyIcon::drawFlowTurnedTile(nxui::Renderer& ren, const nxui::Rect& r) {
    // A turned cover is a trapezoid: the edge facing away from the focus is
    // shorter, the edge facing the focus keeps its full height. Shrinking
    // symmetrically keeps the tile's centreline on the shelf while the top and
    // bottom edges converge towards the outer side.
    if (isCartridgeFace()) {
        if (const nxui::Texture* chrome =
                switchu::cart::detail::frontTemplate(ren)) {
            const nxui::Rect card = switchu::cart::fitRect(r);
            const float shrink = card.height * 0.20f * m_flowTurn;
            nxui::Vec2 q[4] = {
                {card.x, card.y},
                {card.right(), card.y},
                {card.right(), card.bottom()},
                {card.x, card.bottom()},
            };
            if (m_flowTurnLeft) {
                q[0].y += shrink * 0.5f;
                q[3].y -= shrink * 0.5f;
            } else {
                q[1].y += shrink * 0.5f;
                q[2].y -= shrink * 0.5f;
            }
            const auto pointAt = [&](float u, float v) {
                const nxui::Vec2 top{q[0].x + (q[1].x - q[0].x) * u,
                                     q[0].y + (q[1].y - q[0].y) * u};
                const nxui::Vec2 bottom{q[3].x + (q[2].x - q[3].x) * u,
                                        q[3].y + (q[2].y - q[3].y) * u};
                return nxui::Vec2{top.x + (bottom.x - top.x) * v,
                                  top.y + (bottom.y - top.y) * v};
            };
            // Card shell/template mapped onto the turned trapezoid.
            const nxui::Vec2 meshPts[6] = {
                q[0], q[1], q[2], q[0], q[2], q[3]};
            const nxui::Vec2 meshUvs[6] = {
                {0.f, 0.f}, {1.f, 0.f}, {1.f, 1.f},
                {0.f, 0.f}, {1.f, 1.f}, {0.f, 1.f}};
            ren.drawTextureTriangles(chrome, meshPts, meshUvs, 6,
                                     nxui::Color::white().withAlpha(m_opacity));
            // Game art printed over the label window, following the same
            // keystone so the cover bends with the turned card.
            if (m_tex && m_tex->valid()) {
                const auto lay = switchu::cart::detail::frontLayout(card);
                const nxui::Rect src =
                    switchu::cart::detail::coverSource(*m_tex, lay.art);
                const float texW = std::max(
                    1.f, static_cast<float>(m_tex->width()));
                const float texH = std::max(
                    1.f, static_cast<float>(m_tex->height()));
                const float u0 = (lay.art.x - card.x) / card.width;
                const float u1 = (lay.art.right() - card.x) / card.width;
                const float v0 = (lay.art.y - card.y) / card.height;
                const float v1 = (lay.art.bottom() - card.y) / card.height;
                const nxui::Vec2 artPts[6] = {
                    pointAt(u0, v0), pointAt(u1, v0), pointAt(u1, v1),
                    pointAt(u0, v0), pointAt(u1, v1), pointAt(u0, v1)};
                const nxui::Vec2 artUvs[6] = {
                    {src.x / texW, src.y / texH},
                    {(src.x + src.width) / texW, src.y / texH},
                    {(src.x + src.width) / texW,
                     (src.y + src.height) / texH},
                    {src.x / texW, src.y / texH},
                    {(src.x + src.width) / texW,
                     (src.y + src.height) / texH},
                    {src.x / texW, (src.y + src.height) / texH},
                };
                ren.drawTextureTriangles(m_tex, artPts, artUvs, 6,
                                         nxui::Color::white().withAlpha(m_opacity));
            }
            return;
        }
    }
    const float shrink = r.height * 0.20f * m_flowTurn;
    nxui::Vec2 q[4] = {
        {r.x, r.y},
        {r.right(), r.y},
        {r.right(), r.bottom()},
        {r.x, r.bottom()},
    };
    if (m_flowTurnLeft) {
        q[0].y += shrink * 0.5f;
        q[3].y -= shrink * 0.5f;
    } else {
        q[1].y += shrink * 0.5f;
        q[2].y -= shrink * 0.5f;
    }

    // Map each point through the trapezoid's own top/bottom edges. This is the
    // exact UV for a point inside the slanted face, so the texture no longer
    // shears from interpolating between boundary-only UVs.
    const auto baseUv = [&](const nxui::Vec2& p) {
        const float u = std::clamp((p.x - r.x) /
                                   std::max(1.f, r.width), 0.f, 1.f);
        const float top = q[0].y + (q[1].y - q[0].y) * u;
        const float bottom = q[3].y + (q[2].y - q[3].y) * u;
        const float v = std::clamp((p.y - top) /
                                   std::max(0.001f, bottom - top), 0.f, 1.f);
        return nxui::Vec2{u, v};
    };

    // Cover-crop the source to the card aspect before mapping it. Mapping the
    // full source into the turned face stretched any non-2:3 art; the crop
    // keeps the image proportions and only trims the outer edges.
    float texW = 1.f;
    float texH = 1.f;
    nxui::Rect src{0.f, 0.f, 1.f, 1.f};
    if (m_tex && m_tex->valid()) {
        texW = std::max(1.f, static_cast<float>(m_tex->width()));
        texH = std::max(1.f, static_cast<float>(m_tex->height()));
        // Crop against the fixed poster frame, not the live squashed tile.
        // Using the narrowed width here changed the crop on every step, which
        // made the artwork pan/zoom into view as the tile approached focus.
        nxui::Rect cropTarget = r;
        cropTarget.width = r.height * (2.f / 3.f);
        src = centeredCoverSource(*m_tex, cropTarget);
    }
    const auto finalUv = [&](const nxui::Vec2& p) {
        const nxui::Vec2 uv = baseUv(p);
        return nxui::Vec2{
            src.x / texW + uv.x * src.width / texW,
            src.y / texH + uv.y * src.height / texH,
        };
    };

    // Motion tier: keep the trapezoid silhouette and its artwork, skip the
    // rounded boundary mesh and border lines while the row is moving.
    if (m_scrollLowDetail) {
        nxui::Color body = baseColor();
        body.a = std::max(0.42f, body.a) * m_opacity;
        ren.drawPolygon(q, 4, body);
        if (m_entryKind == GridEntryKind::Application && m_tex && m_tex->valid()) {
            const nxui::Vec2 meshPts[6] = {q[0], q[1], q[2], q[0], q[2], q[3]};
            const nxui::Vec2 meshUvs[6] = {
                finalUv(q[0]), finalUv(q[1]), finalUv(q[2]),
                finalUv(q[0]), finalUv(q[2]), finalUv(q[3])};
            ren.drawTextureTriangles(m_tex, meshPts, meshUvs, 6,
                                     nxui::Color::white().withAlpha(m_opacity));
        } else if (m_entryKind == GridEntryKind::Folder
                   || m_entryKind == GridEntryKind::Widget) {
            const float pad = std::min(cornerRadius() * 0.40f + 2.f,
                                       std::min(r.width, r.height) * 0.16f);
            const nxui::Rect savedRect = m_rect;
            const nxui::Rect face{r.x + pad,
                                  r.y + shrink * 0.5f + pad,
                                  std::max(1.f, r.width - pad * 2.f),
                                  std::max(1.f, r.height - shrink - pad * 2.f)};
            m_rect = face;
            onContentRender(ren);
            m_rect = savedRect;
        }
        return;
    }

    // Round the turned face to the same radius as the focused card. Each
    // corner becomes a short quadratic arc; the straight runs between corners
    // stay exact.
    const float radius = cornerRadius();
    nxui::Vec2 pts[29];
    nxui::Vec2 uvs[29];
    const nxui::Vec2 centre{r.center().x,
                            (q[0].y + q[1].y + q[2].y + q[3].y) * 0.25f};
    pts[0] = centre;
    uvs[0] = finalUv(centre);
    int count = 1;
    if (radius > 0.5f) {
        constexpr int kArcSegments = 5;
        for (int i = 0; i < 4; ++i) {
            const nxui::Vec2 p = q[i];
            const nxui::Vec2 prev = q[(i + 3) & 3];
            const nxui::Vec2 next = q[(i + 1) & 3];
            const nxui::Vec2 a = prev - p;
            const nxui::Vec2 b = next - p;
            const float la = std::sqrt(a.x * a.x + a.y * a.y);
            const float lb = std::sqrt(b.x * b.x + b.y * b.y);
            if (la < 0.01f || lb < 0.01f) {
                pts[count] = p;
                uvs[count] = finalUv(p);
                ++count;
                continue;
            }
            const float rr = std::min(radius, std::min(la, lb) * 0.45f);
            const nxui::Vec2 a0{p.x + a.x / la * rr, p.y + a.y / la * rr};
            const nxui::Vec2 b0{p.x + b.x / lb * rr, p.y + b.y / lb * rr};
            for (int s = 0; s <= kArcSegments; ++s) {
                const float t = static_cast<float>(s) /
                                static_cast<float>(kArcSegments);
                const float it = 1.f - t;
                const nxui::Vec2 v{
                    it * it * a0.x + 2.f * it * t * p.x + t * t * b0.x,
                    it * it * a0.y + 2.f * it * t * p.y + t * t * b0.y,
                };
                pts[count] = v;
                uvs[count] = finalUv(v);
                ++count;
            }
        }
    } else {
        for (int i = 0; i < 4; ++i) {
            pts[count] = q[i];
            uvs[count] = finalUv(q[i]);
            ++count;
        }
    }

    nxui::Color body = baseColor();
    body.a = std::max(0.42f, body.a) * m_opacity;
    ren.drawPolygon(pts, count, body);
    if (m_entryKind == GridEntryKind::Application && m_tex && m_tex->valid()) {
        // Fill the turned face with a tessellated perspective mesh. Every
        // vertex carries the exact trapezoid UV, so the image follows the
        // keystone instead of shearing across one large triangle fan. The
        // rounded boundary is the clip.
        constexpr int kRings = 10;
        constexpr int kMaxBoundary = 28;
        nxui::Vec2 ringPts[kRings][kMaxBoundary];
        nxui::Vec2 ringUvs[kRings][kMaxBoundary];
        const int boundary = std::min(count - 1, kMaxBoundary);
        for (int i = 0; i < boundary; ++i) {
            ringPts[0][i] = pts[i + 1];
            ringUvs[0][i] = uvs[i + 1];
        }
        for (int r = 1; r < kRings; ++r) {
            const float scale = 1.f - static_cast<float>(r) /
                                      static_cast<float>(kRings);
            for (int i = 0; i < boundary; ++i) {
                const nxui::Vec2& b = pts[i + 1];
                const nxui::Vec2 p{
                    centre.x + (b.x - centre.x) * scale,
                    centre.y + (b.y - centre.y) * scale};
                ringPts[r][i] = p;
                ringUvs[r][i] = finalUv(p);
            }
        }

        nxui::Vec2 meshPts[1600];
        nxui::Vec2 meshUvs[1600];
        int meshCount = 0;
        const auto tri = [&](const nxui::Vec2& a, const nxui::Vec2& ua,
                             const nxui::Vec2& b, const nxui::Vec2& ub,
                             const nxui::Vec2& c, const nxui::Vec2& uc) {
            if (meshCount + 3 > 1600) return;
            meshPts[meshCount] = a; meshUvs[meshCount] = ua; ++meshCount;
            meshPts[meshCount] = b; meshUvs[meshCount] = ub; ++meshCount;
            meshPts[meshCount] = c; meshUvs[meshCount] = uc; ++meshCount;
        };
        for (int i = 0; i < boundary; ++i) {
            const int j = (i + 1) % boundary;
            tri(centre, uvs[0],
                ringPts[kRings - 1][i], ringUvs[kRings - 1][i],
                ringPts[kRings - 1][j], ringUvs[kRings - 1][j]);
        }
        for (int r = kRings - 1; r >= 1; --r) {
            for (int i = 0; i < boundary; ++i) {
                const int j = (i + 1) % boundary;
                tri(ringPts[r][i], ringUvs[r][i],
                    ringPts[r][j], ringUvs[r][j],
                    ringPts[r - 1][j], ringUvs[r - 1][j]);
                tri(ringPts[r][i], ringUvs[r][i],
                    ringPts[r - 1][j], ringUvs[r - 1][j],
                    ringPts[r - 1][i], ringUvs[r - 1][i]);
            }
        }
        ren.drawTextureTriangles(m_tex, meshPts, meshUvs, meshCount,
                                 nxui::Color::white().withAlpha(m_opacity));
    } else if (m_entryKind == GridEntryKind::Folder
               || m_entryKind == GridEntryKind::Widget) {
        // Folders and widgets are procedural faces, not one texture. Keep the
        // same turned card silhouette, but inset their face so its rectangle
        // stays inside the rounded, slanted outer edge.
        const float pad = radius > 0.5f
            ? std::min(radius * 0.40f + 2.f,
                       std::min(r.width, r.height) * 0.16f)
            : 2.f;
        const nxui::Rect savedRect = m_rect;
        const nxui::Rect face{r.x + pad,
                              r.y + shrink * 0.5f + pad,
                              std::max(1.f, r.width - pad * 2.f),
                              std::max(1.f, r.height - shrink - pad * 2.f)};
        m_rect = face;
        onContentRender(ren);
        m_rect = savedRect;
    }

    // A hairline keeps the turned card from melting into a dark backdrop.
    const nxui::Color border(1.f, 1.f, 1.f, 0.09f * m_opacity);
    for (int i = 1; i < count; ++i) {
        const int next = (i + 1 < count) ? i + 1 : 1;
        ren.drawLine(pts[i], pts[next], border, 1.f);
    }
}

bool GlossyIcon::isCartridgeFace() const {
    // Flow and Fan keep a poster-shaped cell but still draw the cartridge face
    // inside it, so only list rows and non-apps are excluded.
    return m_cartridge && m_entryKind == GridEntryKind::Application
        && !m_listRow;
}

nxui::Rect GlossyIcon::cartridgeFaceRect(const nxui::Rect& r) const {
    return switchu::cart::fitRect(r);
}

float GlossyIcon::cartridgeFaceRadius(const nxui::Rect& r) const {
    return switchu::cart::shellRadiusFor(r);
}

void GlossyIcon::onRender(nxui::Renderer& ren) {
    // One getter for every tile is cheaper than a tree walk in onContentUpdate.
    m_viewW = ren.layoutWidth();
    m_viewH = ren.layoutHeight();
    float externalScale = scale();
    float focusS = m_focusScale.value();
    if (m_wiiuTile && m_focusLiftEnabled) {
        // Real Wii U selected tiles grow about 20% over their neighbours.
        const float lift = std::clamp((m_focusScale.value() - 1.f) / 0.075f,
                                      0.f, 1.f);
        focusS *= 1.f + 0.115f * lift;
    }
    if (m_wiiChannel && m_focusLiftEnabled) {
        // Wii Menu selected channel grows clearly over its neighbours.
        const float lift = std::clamp((m_focusScale.value() - 1.f) / 0.075f,
                                      0.f, 1.f);
        focusS *= 1.f + 0.18f * lift;
    }
    // Focus arrival pop: a short extra scale kick and hop layered over the
    // resting focus lift, independent of the user's overshoot setting.
    float focusPopKick = 0.f;
    if (m_focusPopT < 1.f && m_focusLiftEnabled) {
        const float p = std::clamp(m_focusPopT, 0.f, 1.f);
        focusPopKick = std::sin(p * 3.14159265f) * (1.f - p);
        // Wii U selection grows smoothly like the real tile. Keep only a
        // small settling kick instead of the larger generic hop.
        focusS += focusPopKick * ((m_wiiuTile || m_wiiChannel) ? 0.012f : 0.028f);
    }
    float appear = m_animScale.value();
    float a = m_appearOpacity.value();

    nxui::Rect savedRect = m_rect;
    nxui::Rect base = savedRect;
    float s;
    if (m_hasAppearOrigin) {
        if (appear >= 0.999f && !m_disappearing)
            m_hasAppearOrigin = false;
        base = nxui::Rect::lerp(m_appearOrigin, savedRect, appear);
        s = externalScale * focusS;
    } else {
        s = appear * externalScale * focusS;
    }
    if (s < 0.01f || a < 0.01f) return;

    nxui::Rect drawRect = base;
    if (std::abs(s - 1.f) > 0.001f) {
        float w = base.width * s;
        float h = base.height * s;
        drawRect.x = base.x + (base.width - w) * 0.5f;
        drawRect.y = base.y + (base.height - h) * 0.5f;
        drawRect.width = w;
        drawRect.height = h;
    }

    if (focusPopKick > 0.001f)
        drawRect.y -= focusPopKick * ((m_wiiuTile || m_wiiChannel) ? 1.8f : 5.f);

    const float jig = m_jiggleAmount.value();
    if (jig > 0.001f) {
        const float p = m_jigglePhase;
        const float sq = std::sin(p * 10.2f + m_jiggleSeed * 2.3f);
        const float jw = drawRect.width  * (1.f + 0.012f * jig * sq);
        const float jh = drawRect.height * (1.f - 0.012f * jig * sq);
        drawRect.x += (drawRect.width  - jw) * 0.5f
                    + 2.2f * jig * std::sin(p * 9.0f  + m_jiggleSeed);
        drawRect.y += (drawRect.height - jh) * 0.5f
                    + 1.8f * jig * std::sin(p * 11.3f + m_jiggleSeed * 1.7f);
        drawRect.width  = jw;
        drawRect.height = jh;
    }

    // Switch HOME tiles use their own corner curve, close to a Switch game
    // icon: about a tenth of the tile side, on every tile size.
    if (m_switchTile && m_entryKind == GridEntryKind::Application
        && !m_cartridge) {
        const float side = std::min(drawRect.width, drawRect.height);
        const float switchRad = std::clamp(side * 0.095f, 6.f, 28.f);
        if (std::abs(cornerRadius() - switchRad) > 0.05f)
            setCornerRadius(switchRad);
    }
    if (m_wiiuTile && m_entryKind != GridEntryKind::Empty
        && m_entryKind != GridEntryKind::WidgetContinuation) {
        const float side = std::min(drawRect.width, drawRect.height);
        const float wiiuRad = std::clamp(side * 0.205f, 12.f, 38.f);
        if (std::abs(cornerRadius() - wiiuRad) > 0.05f)
            setCornerRadius(wiiuRad);
    }
    if (m_wiiChannel && m_entryKind != GridEntryKind::WidgetContinuation) {
        // Real Wii channel tiles have a tight corner, about 8% of the height.
        const float side = std::min(drawRect.width, drawRect.height);
        const float wiiRad = std::clamp(side * 0.085f, 9.f, 16.f);
        if (std::abs(cornerRadius() - wiiRad) > 0.05f)
            setCornerRadius(wiiRad);
    }

    // Nothing off-screen can contribute a pixel. The grid lays out far pages
    // and carousel neighbours anyway; skipping them here avoids the shadow,
    // glass face and shine passes for tiles nobody can see. The margin covers
    // the shadow spread and the focus pop, which draw outside the tile rect.
    // Bounds come from the active logical canvas, not a fixed 1280x720: in
    // Flip-Grip portrait the canvas is 720x1280, and the old constants culled
    // every tile below y=752 (i.e. most of the page).
    constexpr float kCullMargin = 32.f;
    const float viewW = ren.layoutWidth();
    const float viewH = ren.layoutHeight();
    if (!m_wiiChannel
        && (drawRect.right() < -kCullMargin || drawRect.x > viewW + kCullMargin
            || drawRect.bottom() < -kCullMargin || drawRect.y > viewH + kCullMargin))
        return;

    if (drawRect.x != savedRect.x || drawRect.y != savedRect.y ||
        drawRect.width != savedRect.width || drawRect.height != savedRect.height) {
        m_rect = drawRect;
    }
    setScale(1.f);

    float savedOp = m_opacity;
    m_opacity = a * savedOp;
    // Tiles at the fading ends of the row, and tiles drawn small, keep their
    // silhouette but skip the soft shadow and the fine edge detail. Those
    // passes are most of the per-tile geometry, and at this size the
    // difference is a pixel of edge shading that the fade already hides.
    m_lowDetail = m_scrollLowDetail || (m_opacity < 0.35f) || (drawRect.width < 132.f);

    // Fan side card: rotate the whole card. Games paint their artwork across
    // the turned face; folder and widget faces are transformed by the
    // renderer's scoped rotation so their chrome, text and art turn with the
    // same angle. Empty/continuation cells have no face to turn.
    if (std::abs(m_fanTilt) > 0.001f
        && m_entryKind != GridEntryKind::Empty
        && m_entryKind != GridEntryKind::WidgetContinuation) {
        drawFanTiltedTile(ren, drawRect);
        // Keep an exiting prompt attached to the turned card instead of
        // drawing it upright over the rotated face.
        ren.pushRotation(m_fanTilt, {drawRect.center().x, drawRect.center().y});
        updateStartPrompt(ren, drawRect, a * savedOp);
        ren.popRotation();
        m_rect = savedRect;
        m_opacity = savedOp;
        return;
    }

    // Flow side cover: replace the rounded plate and contained artwork with a
    // single turned trapezoid. The focused tile has no turn and keeps the
    // normal rounded card.
    if (m_flowTurn > 0.001f
        && m_entryKind != GridEntryKind::Empty
        && m_entryKind != GridEntryKind::WidgetContinuation) {
        drawFlowTurnedTile(ren, drawRect);
        updateStartPrompt(ren, drawRect, a * savedOp);
        m_rect = savedRect;
        m_opacity = savedOp;
        return;
    }

    // Cartridge faces use the cartridge silhouette for every piece of tile
    // chrome: glass/opacity panel, shadow, shine, focus glow, badge and prompt.
    const bool cartridgeFace = isCartridgeFace();
    const nxui::Rect faceRect = cartridgeFace
        ? cartridgeFaceRect(drawRect) : drawRect;
    const float faceRadius = cartridgeFace
        ? switchu::cart::shellRadiusFor(faceRect) : cornerRadius();

    // Focus lift: the tile already scales up, so also deepen and spread the
    // shadow a touch. Without it the tile inflates but does not rise.
    const float focusLift = std::clamp((m_focusScale.value() - 1.f) / 0.075f, 0.f, 1.f);
    const float shadowStrength = (m_entryKind == GridEntryKind::Empty ? 0.6f : 1.f)
                               * m_shadowAlpha * m_opacity * (1.f + 0.45f * focusLift);
    // Moving tiles skip the soft shadow: it is a translucent fill behind
    // every neighbour, and at speed it is not readable. The focused tile
    // keeps the innermost layer, one quad, because that is the tile the
    // eye follows while the row moves.
    const bool focusedTile = m_focusScale.value() > 1.0005f;
    // Depth 0 means no tile shadow, as the slider promises. Strength alone used
    // to leave a centred halo under every tile at 0 px.
    const bool shadowEnabled = m_shadowOffsetY > 0.01f;
    if (shadowEnabled && shadowStrength > 0.001f
        && (!m_scrollLowDetail || focusedTile)) {
        // Two concentric layers: the tile covers their cores, so all that
        // shows around it is a soft falloff instead of a hard offset copy.
        constexpr float kSpread[2] = {5.f, 0.f};
        constexpr float kWeight[2] = {0.45f, 1.f};
        const nxui::Color shadowColor(0.02f, 0.04f, 0.06f, 1.f);
        const float offsetY = m_shadowOffsetY + 2.f * focusLift;
        // Only the focused tile draws the outer falloff. Unfocused neighbours
        // keep the contact layer, which is enough at rest and much cheaper.
        const int firstShadowLayer = focusedTile && !m_lowDetail ? 0 : 1;
        for (int layer = firstShadowLayer; layer < 2; ++layer) {
            const float s = kSpread[layer] * (1.f + 0.22f * focusLift);
            ren.drawRoundedRect({faceRect.x - s * 0.55f,
                                 faceRect.y + offsetY - s * 0.30f,
                                 faceRect.width + s * 1.10f,
                                 faceRect.height + s * 1.30f},
                                shadowColor.withAlpha(shadowStrength * kWeight[layer]),
                                faceRadius + 1.f + s);
        }
    }
    if (m_wiiChannel && m_entryKind != GridEntryKind::WidgetContinuation) {
        if (m_entryKind == GridEntryKind::Empty) {
            // Blank Wii Menu channel space: pale grey glossy rounded plate
            // with a faint embossed Wii mark in the centre.
            ren.drawRoundedRect(faceRect,
                                nxui::Color(0.61f, 0.63f, 0.66f, 0.92f * m_opacity),
                                faceRadius);
            const nxui::Rect inner = faceRect.shrunk(2.0f);
            const float ir = std::max(4.f, faceRadius - 2.0f);
            ren.drawRoundedRect(inner,
                                nxui::Color(0.855f, 0.862f, 0.878f, m_opacity), ir);
            ren.drawRoundedRect({inner.x + 3.f, inner.y + 2.5f,
                                 std::max(0.f, inner.width - 6.f),
                                 inner.height * 0.40f},
                                nxui::Color(0.965f, 0.968f, 0.975f, 0.80f * m_opacity),
                                std::max(4.f, ir - 3.f));
            ren.drawRoundedRect({inner.x + 4.f,
                                 inner.bottom() - inner.height * 0.26f - 3.f,
                                 std::max(0.f, inner.width - 8.f),
                                 inner.height * 0.26f},
                                nxui::Color(0.70f, 0.72f, 0.76f, 0.45f * m_opacity),
                                std::max(3.f, ir - 4.f));
            ren.drawRoundedRectOutline(inner.shrunk(0.6f),
                                nxui::Color(1.f, 1.f, 1.f, 0.55f * m_opacity),
                                std::max(0.f, ir - 0.6f), 1.2f);
            if (m_font) {
                const nxui::Vec2 wm = m_font->measure("Wii");
                const float sc = std::clamp(inner.height * 0.0095f, 0.62f, 1.05f);
                const float tx = inner.x + (inner.width - wm.x * sc) * 0.5f;
                const float ty = inner.y + (inner.height - wm.y * sc) * 0.5f;
                ren.drawText("Wii", {tx + 1.f, ty + 1.f}, m_font,
                             nxui::Color(0.58f, 0.60f, 0.63f, 0.22f * m_opacity), sc);
                ren.drawText("Wii", {tx, ty}, m_font,
                             nxui::Color(0.50f, 0.52f, 0.55f, 0.24f * m_opacity), sc);
            }
        } else {
            // Filled Wii channel: thin silver/white rounded rim, then the
            // wide banner art fills the face like a real channel banner.
            ren.drawRoundedRect(faceRect,
                                nxui::Color(0.60f, 0.63f, 0.67f, 0.95f * m_opacity),
                                faceRadius);
            const nxui::Rect rim = faceRect.shrunk(1.5f);
            ren.drawRoundedRect(rim,
                                nxui::Color(0.992f, 0.994f, 1.f, m_opacity),
                                std::max(0.f, faceRadius - 1.5f));
            onContentRender(ren);
        }
    } else if (m_wiiuTile && m_entryKind == GridEntryKind::Empty) {
        // Blank Wii U HOME slot: the same white glossy rounded tile with a
        // pale frosted inset, so empty spaces keep the Wii U wall silhouette.
        const bool fast = m_scrollLowDetail || m_lowDetail;
        const float side = std::min(faceRect.width, faceRect.height);
        ren.drawRoundedRect(faceRect,
                            nxui::Color(0.94f, 0.955f, 0.965f, 0.82f * m_opacity),
                            faceRadius);
        ren.drawRoundedRectOutline(faceRect.shrunk(0.7f),
                            nxui::Color(0.62f, 0.68f, 0.74f, 0.55f * m_opacity),
                            std::max(0.f, faceRadius - 0.7f), 1.3f);
        if (!fast) {
            const nxui::Rect inner = faceRect.shrunk(
                std::clamp(side * 0.050f, 5.f, 12.f));
            const float ir = std::max(0.f, faceRadius - side * 0.050f);
            ren.drawRoundedRect(inner,
                                nxui::Color(0.84f, 0.875f, 0.895f, 0.62f * m_opacity), ir);
            ren.drawRoundedRect({inner.x + 3.f, inner.y + 2.5f,
                                 std::max(0.f, inner.width - 6.f),
                                 inner.height * 0.36f},
                                nxui::Color(1.f, 1.f, 1.f, 0.36f * m_opacity),
                                std::max(0.f, ir - 3.f));
            ren.drawRoundedRectOutline(inner.shrunk(0.6f),
                                nxui::Color(0.f, 0.f, 0.f, 0.16f * m_opacity),
                                std::max(0.f, ir - 0.6f), 1.1f);
        }
    } else if (m_wiiuTile && m_entryKind != GridEntryKind::WidgetContinuation) {
        // Wii U HOME icon: a clean pearly-white rounded tile with no drawn
        // border. Only the focused tile shows the aqua Wii U selection body,
        // so at rest every icon reads as a plain white tile with its art.
        ren.drawRoundedRect(faceRect,
                            nxui::Color(0.972f, 0.980f, 0.988f, 0.985f * m_opacity),
                            faceRadius);
        // Focused Wii U tile: the whole tile becomes one glossy aqua body. No
        // rim outline is drawn while focused, so only the aqua body and the
        // Start prompt read as the selection.
        const bool wiiuFocusable = m_entryKind == GridEntryKind::Application
            || m_entryKind == GridEntryKind::Folder;
        const float wiiuFocusAmt = wiiuFocusable
            ? std::clamp(m_focusGlow.value(), 0.f, 1.f) : 0.f;
        if (wiiuFocusAmt < 0.01f && !m_scrollLowDetail) {
            // Soft white gloss on resting tiles, like the glossy rounded tiles
            // in the Wii U HOME wall. Light tones only: no dark border line.
            ren.drawRoundedRect({faceRect.x + 1.6f, faceRect.y + 1.3f,
                                 std::max(0.f, faceRect.width - 3.2f),
                                 faceRect.height * 0.34f},
                                nxui::Color(1.f, 1.f, 1.f, 0.42f * m_opacity),
                                std::max(2.f, faceRadius - 1.6f));
            ren.drawRoundedRectOutline(faceRect.shrunk(0.6f),
                                nxui::Color(1.f, 1.f, 1.f, 0.78f * m_opacity),
                                std::max(0.f, faceRadius - 0.6f), 1.2f);
        }
        if (wiiuFocusAmt > 0.01f) {
            const float focusF = wiiuFocusAmt * m_opacity;
            const nxui::Rect body = faceRect.expanded(0.8f);
            const float bodyRad = faceRadius + 0.8f;
            // One flat, smooth rounded-rect aqua body, like the real Wii U
            // selection tile. No gloss bands or rim highlights sit on the
            // focus border, so the edge stays clean.
            ren.drawRoundedRect(body,
                nxui::Color(0.24f, 0.77f, 0.87f, focusF), bodyRad);
        }
        onContentRender(ren);
    } else if (cartridgeFace) {
        // The cached card image is opaque, so the glass panel would only be
        // painted over. Skip it and draw the cartridge content directly.
        onContentRender(ren);
    } else {
        nxui::GlassWidget::onRender(ren);
    }

    if (m_innerHairline && m_opacity > 0.01f && !m_scrollLowDetail
        && !cartridgeFace) {
        ren.drawRoundedRectOutline(drawRect.shrunk(0.5f),
            nxui::Color(1.f, 1.f, 1.f, 0.075f * m_opacity),
            std::max(0.f, cornerRadius() - 0.5f), 1.f);
    }

    // The focus glint stays in the motion tier. It is one band pass on the
    // tile that holds focus (focus loss drops the sweep, so neighbours cannot
    // pile bands up), and it is the detail that reads as motion: the row
    // should still catch the light as it travels. Captions, rim steps and the
    // outer shadow layers are what scrolling actually skips. The focused tile
    // keeps its glint during scroll low-detail and page slides, which used to
    // hide the sweep whenever the row moved.
    // Wii U and Wii selection are flat: no generic sweep crosses the tile.
    const bool shineTile = (m_focused || m_renderFocusHint) && m_shineT >= 0.f
                        && !m_wiiuTile && !m_wiiChannel;
    if (m_entryKind != GridEntryKind::Empty
        && m_entryKind != GridEntryKind::WidgetContinuation
        && !m_wiiuTile && !m_wiiChannel
        && (!m_scrollLowDetail || shineTile)
        && (!m_lowDetail || shineTile))
        drawShine(ren, faceRect, faceRadius);

    std::uint64_t playtimeSeconds = 0;
    if (m_showPlaytimeBadge && m_entryKind == GridEntryKind::Application &&
        m_titleId != 0) {
        if (!m_playtimeSourceValid) {
            m_playtimeSourceSeconds = switchu::playtime::secondsFor(m_titleId);
            m_playtimeSourceValid = true;
        }
        playtimeSeconds = m_playtimeSourceSeconds;
    }
    if (m_titleOverlay && m_entryKind == GridEntryKind::Application
        && !m_scrollLowDetail)
        drawTitleOverlay(ren, drawRect, cornerRadius(),
                         m_showPlaytimeBadge && playtimeSeconds >= 60ULL);

    // Time played, top-right text only: "12h 30m" / "45m" / "3d". Hidden
    // below a minute so titles that were never played stay clean. Text only
    // avoids the rounded pill pass, and it still draws during scrolling so the
    // readout never blinks out of the row.
    if (m_showPlaytimeBadge && m_entryKind == GridEntryKind::Application &&
        m_titleId != 0 && m_font && !m_scrollLowDetail) {
        const std::uint64_t seconds = playtimeSeconds;
        if (seconds >= 60ULL) {
            if (seconds != m_playtimeSeconds || m_playtimeLabel.empty()) {
                m_playtimeSeconds = seconds;
                m_playtimeMeasureValid = false;
                m_playtimeLabel.clear();
                if (seconds >= 86400ULL) {
                    m_playtimeLabel = std::to_string(seconds / 86400ULL) + "d";
                } else if (seconds >= 3600ULL) {
                    const std::uint64_t hours = seconds / 3600ULL;
                    const std::uint64_t mins = (seconds % 3600ULL) / 60ULL;
                    m_playtimeLabel = std::to_string(hours) + "h";
                    if (mins != 0)
                        m_playtimeLabel += " " + std::to_string(mins) + "m";
                } else {
                    m_playtimeLabel = std::to_string(seconds / 60ULL) + "m";
                }
            }
            const std::string& label = m_playtimeLabel;
            const float kTextScale = 1.00f * m_playtimePillScale;
            if (!m_playtimeMeasureValid) {
                const nxui::Vec2 measured = m_font->measure(label);
                m_playtimeTextWidth = measured.x;
                m_playtimeTextHeight = measured.y;
                m_playtimeMeasureValid = true;
            }
            const float inset = std::max(8.f, 8.f * m_playtimePillScale);
            const float sideInset =
                std::max(inset, faceRadius * 0.55f);
            const float textX = faceRect.x + faceRect.width -
                                m_playtimeTextWidth * kTextScale - sideInset;
            const float textY = faceRect.y + inset;
            ren.drawText(label, {textX + 1.f, textY + 1.f}, m_font,
                         nxui::Color(0.f, 0.f, 0.f, 0.60f * m_opacity),
                         kTextScale);
            ren.drawText(label, {textX, textY}, m_font,
                         nxui::Color(1.f, 1.f, 1.f, 0.96f * m_opacity),
                         kTextScale);
        }
    }

    if (m_skeletonT < 1.6f && m_entryKind == GridEntryKind::Application
        && !m_wiiuTile && (!m_tex || !m_tex->valid())) {
        // Drawn under the artwork, so a tile that streams in simply covers it.
        const nxui::Rect sk = faceRect;
        const float skRad = faceRadius;
        ren.drawRoundedRect(sk, nxui::Color(1.f, 1.f, 1.f, 0.055f * m_opacity), skRad);
        const float bandW = sk.width * 0.34f;
        const float sweep = std::clamp(std::fmod(m_skeletonT / 1.1f, 1.f), 0.f, 1.f);
        const float bx = sk.x + (sk.width - bandW) * sweep;
        ren.drawRoundedRect({bx, sk.y, bandW, sk.height},
                            nxui::Color(1.f, 1.f, 1.f, 0.065f * m_opacity), skRad);
    }

    m_opacity = savedOp;
    m_rect = savedRect;
    setScale(externalScale);

    nxui::Rect r = faceRect;
    float rad = faceRadius;

    if (focusPopKick > 0.01f && s > 0.5f && !m_scrollLowDetail && !m_wiiuTile
        && !m_wiiChannel) {
        const float p = std::clamp(m_focusPopT, 0.f, 1.f);
        const float ease = 1.f - (1.f - p) * (1.f - p);
        const float spread = 3.f + 15.f * ease;
        const float burstAlpha = (1.f - p) * (1.f - p) * 0.32f * m_opacity * a;
        const nxui::Color burst = switchu::ui::highlight::gradientEnabled()
            ? switchu::ui::highlight::colorAt(0.f, burstAlpha)
            : nxui::Color(1.f, 1.f, 1.f, burstAlpha);
        ren.drawRoundedRectOutline(
            r.expanded(spread), burst, rad + spread,
            std::max(1.4f, 2.f * switchu::ui::style::focusRingPx / 3.f));
    }

    float focusGlow = m_focusGlow.value();
    const float glowScale = std::clamp(switchu::ui::style::focusGlowPct, 0, 100) / 100.f;
    if (focusGlow > 0.01f && s > 0.5f && glowScale > 0.001f && !m_wiiuTile
        && !m_wiiChannel) {
        float breathe = 0.5f + 0.5f * std::sin(m_suspendPulse * 1.8f + 0.4f);
        const float ringPx = static_cast<float>(
            std::clamp(switchu::ui::style::focusRingPx, 1, 6));
        // 3 px and 100% reproduce the old 5 px spread / 2 px line exactly.
        const float spread = 5.f + (ringPx - 3.f);
        const float ringWidth = 2.f * ringPx / 3.f;
        const float focusAlpha =
            (0.08f + 0.04f * breathe) * focusGlow * a * glowScale;
        const bool gradientGlow = switchu::ui::highlight::gradientEnabled();
        nxui::Color focusColor = nxui::Color(0.65f, 0.90f, 1.f, focusAlpha);
        if (gradientGlow)
            focusColor = switchu::ui::highlight::colorAt(0.f, focusAlpha);
        const nxui::Rect glowRect = r.expanded(spread * focusGlow);
        const float glowRadius = rad + spread * focusGlow;
        ren.drawRoundedRectOutline(glowRect, focusColor, glowRadius, ringWidth);
        if (gradientGlow && !m_scrollLowDetail) {
            // The halo above is a single colour; the border itself has to follow
            // the two-colour highlight, otherwise selecting the animated accent
            // only ever showed the first colour around the tile. Skipped in the
            // motion tier: a ring of gradient triangles on the focused tile is
            // the most expensive thing on screen while the row is moving.
            switchu::ui::highlight::drawGradientRing(
                ren, r.expanded(2.f * s), rad + 2.f * s,
                std::clamp(focusAlpha * 3.5f, 0.f, 1.f),
                std::max(2.f, ringWidth * 1.4f),
                switchu::ui::highlight::style().a,
                switchu::ui::highlight::style().b, m_gradientTime);
        }
    }

    if (m_isGameCard && !m_notLaunchable && s > 0.5f) {
        float badgeW = std::min(66.f * s, r.width * 0.42f);
        float badgeH = badgeW * (48.f / 66.f);
        float badgeX = r.x + 1.f * s;
        float badgeY = r.y + 6.f * s;

        if (m_gameCardTex && m_gameCardTex->valid()) {
            float cardInset = 1.f * s;
            float maxW = badgeW - cardInset * 2;
            float maxH = badgeH - cardInset * 2;
            float aspect = (float)m_gameCardTex->width() / (float)m_gameCardTex->height();
            float texW = maxW;
            float texH = maxH;
            if (aspect > maxW / maxH) {
                texH = maxW / aspect;
            } else {
                texW = maxH * aspect;
            }
            float texX = badgeX + (badgeW - texW) * 0.5f;
            float texY = badgeY + (badgeH - texH) * 0.5f;
            ren.drawTextureRounded(m_gameCardTex, {texX, texY, texW, texH}, 2.f * s,
                                   nxui::Color::white().withAlpha(0.98f * a));
        } else {
            float cardInset = 4.f * s;
            ren.drawRoundedRect({badgeX + cardInset, badgeY + cardInset,
                                 badgeW - cardInset*2, badgeH - cardInset*2},
                                nxui::Color(0.95f, 0.75f, 0.2f, 0.9f * a), 2.f * s);
        }
    }

    if (m_suspended && s > 0.5f) {
        // Soft breathe so an open title reads clearly without looking like focus.
        const float pulse = 0.5f + 0.5f * std::sin(m_suspendPulse);
        const float outerAlpha = (0.28f + 0.42f * pulse) * a;
        const float innerAlpha = (0.55f + 0.35f * pulse) * a;
        const nxui::Color glow(0.20f, 0.92f, 0.50f, 1.f);

        ren.drawRoundedRectOutline(r.expanded(5.f * s),
                                   glow.withAlpha(outerAlpha * 0.55f),
                                   rad + 5.f * s, 4.5f * s);
        ren.drawRoundedRectOutline(r.expanded(2.f * s),
                                   glow.withAlpha(innerAlpha),
                                   rad + 2.f * s, 3.2f * s);

        float badgeSize = std::min(28.f * s, r.width * 0.24f);
        float badgeX = r.x + 4.f * s;
        float badgeY = r.y + r.height - badgeSize - 4.f * s;

        nxui::Vec2 badgeCenter = { badgeX + badgeSize * 0.5f, badgeY + badgeSize * 0.5f };
        ren.drawCircle(badgeCenter, badgeSize * 0.58f,
                       glow.withAlpha((0.20f + 0.25f * pulse) * a), 20);
        ren.drawCircle(badgeCenter, badgeSize * 0.5f,
                       nxui::Color(0.06f, 0.10f, 0.08f, 0.90f * a), 16);

        float triH = badgeSize * 0.45f;
        float triW = triH * 0.85f;
        nxui::Vec2 p1 = { badgeCenter.x - triW * 0.35f, badgeCenter.y - triH * 0.5f };
        nxui::Vec2 p2 = { badgeCenter.x - triW * 0.35f, badgeCenter.y + triH * 0.5f };
        nxui::Vec2 p3 = { badgeCenter.x + triW * 0.65f, badgeCenter.y };
        ren.drawTriangle(p1, p2, p3, glow.withAlpha(0.98f * a));
    }

    {
        const float savedRadius = cornerRadius();
        if (cartridgeFace)
            setCornerRadius(faceRadius);
        updateStartPrompt(ren, r, a * m_opacity);
        if (cartridgeFace)
            setCornerRadius(savedRadius);
    }
}

void GlossyIcon::updateStartPrompt(nxui::Renderer& ren, const nxui::Rect& r,
                                   float alpha) {
    // Focused game tile: a small pulsing Start prompt with the button hint.
    // It follows the focused tile at every scroll speed, and eases out with the
    // tile when focus leaves instead of vanishing on a single frame.
    const bool focusedNow = m_focused || m_renderFocusHint;
    if (!focusedNow && !m_startPromptWanted && m_promptReveal <= 0.005f)
        return;
    // The prompt is launch chrome, not artwork: a focused launchable app keeps
    // it while its icon is still loading (spinner/skeleton), when its icon
    // failed to decode, and when the visible art comes from the tall-poster or
    // wide-hero texture instead of the streamed m_tex. Only non-app tiles and
    // tiles that cannot start are excluded.
    const bool promptEligible = m_entryKind == GridEntryKind::Application
        && !m_listRow && !m_titleOverlay && !m_wiiChannel;
    if (!promptEligible) {
        m_startPromptWanted = false;
        m_promptReveal = 0.f;
        return;
    }
    // Scrolling suppresses the prompt while the row moves; the reveal eases
    // back in as soon as the focused tile is at rest again.
    const bool wantPrompt = focusedNow && !m_scrollLowDetail && !m_promptSuppressed;
    if (wantPrompt != m_startPromptWanted) {
        m_startPromptWanted = wantPrompt;
        m_startPromptFrost.setImmediate(0.f);
        m_promptBlurRectValid = false;
        if (wantPrompt) {
            ren.invalidateSharedBackdrop();
            m_promptBlurTex = nullptr;
            // Always ease from the current value. Jumping to a partial value
            // here made the Wii U Start strip pop for one frame.
        }
    }
    if (!wantPrompt && m_promptReveal <= 0.005f)
        m_promptReveal = 0.f;
    // Keep drawing while it slides out; only the eligibility gate can stop it.
    if (m_promptReveal > 0.005f)
        drawStartPrompt(ren, r, alpha);
}

void GlossyIcon::drawTitleOverlay(nxui::Renderer& ren, const nxui::Rect& r,
                                  float radius, bool reservePill) {
    if (!m_titleOverlay || !m_font || m_title.empty() || m_opacity <= 0.01f)
        return;
    const float side = std::min(r.width, r.height);
    if (side <= 48.f)
        return;

    // Soft bottom scrim: rows follow the tile's rounded bottom edge so nothing
    // paints outside the artwork. The ramp starts at near-zero alpha.
    const float scrimH = std::min(side * 0.36f, 52.f);
    const float rad = std::clamp(radius, 0.f, side * 0.5f);
    const int rows = std::max(4, static_cast<int>(std::lround(scrimH / 8.f)));
    const float rowH = scrimH / static_cast<float>(rows);
    for (int i = 0; i < rows; ++i) {
        const float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(rows);
        const float y = r.bottom() - scrimH + rowH * static_cast<float>(i);
        const float yc = y + rowH * 0.5f;
        float inset = 0.f;
        if (rad > 0.f && yc > r.bottom() - rad) {
            const float dy = yc - (r.bottom() - rad);
            inset = rad - std::sqrt(std::max(0.f, rad * rad - dy * dy));
        }
        ren.drawRect({r.x + inset, y, r.width - inset * 2.f, rowH + 0.6f},
                     nxui::Color(0.f, 0.f, 0.f, 0.42f * t * t * m_opacity));
    }

    const float pad = std::max(7.f, side * 0.055f);
    const float scale = std::clamp(side / 270.f, 0.42f, 0.56f);
    const float maxW = std::max(0.f, r.width - pad * 2.f
        - (reservePill ? r.width * 0.46f : 0.f));
    if (maxW <= 0.f)
        return;

    if (!m_titleOverlayValid
        || std::abs(m_titleOverlayMaxW - maxW) > 0.25f
        || std::abs(m_titleOverlayScale - scale) > 0.001f) {
        // Whole-codepoint ellipsis: accented and CJK titles used to end in a
        // broken byte when the old loop popped half a UTF-8 sequence.
        m_titleOverlayLabel =
            switchu::ui::text::ellipsize(m_font, m_title, maxW, scale);
        m_titleOverlayMaxW = maxW;
        m_titleOverlayScale = scale;
        m_titleOverlayTextH = m_titleOverlayLabel.empty()
            ? 0.f : m_font->measure(m_titleOverlayLabel).y * scale;
        m_titleOverlayValid = true;
    }
    if (m_titleOverlayLabel.empty())
        return;
    const std::string& label = m_titleOverlayLabel;
    const float textH = m_titleOverlayTextH;
    const nxui::Vec2 pos{r.x + pad, r.bottom() - pad - textH};
    ren.drawText(label, {pos.x + 1.f, pos.y + 1.f}, m_font,
                 nxui::Color(0.f, 0.f, 0.f, 0.62f * m_opacity), scale);
    nxui::Color titleColor(1.f, 1.f, 1.f, 0.96f * m_opacity);
    if (ren.opacityTintEnabled()) {
        // Tile captions follow the opacity colour too. Blending toward the
        // tint instead of replacing white keeps the text readable on the
        // dark scrim under every palette entry.
        const nxui::Color& tint = ren.opacityTint();
        constexpr float mix = 0.72f;
        titleColor = nxui::Color(1.f + (tint.r - 1.f) * mix,
                                 1.f + (tint.g - 1.f) * mix,
                                 1.f + (tint.b - 1.f) * mix,
                                 titleColor.a);
    }
    ren.drawText(label, pos, m_font, titleColor, scale);
}

void GlossyIcon::drawIconOverlays(nxui::Renderer& ren, const nxui::Rect& r,
                                   float radius) {
    // Wii U focused tile: the art meets the aqua selection border cleanly, so
    // no rim, vignette or sheen lines are drawn over that border.
    if (m_wiiuTile && m_focusGlow.value() > 0.02f)
        return;
    // The tile used to be liquid glass, whose rim light sat on the glass edge.
    // That surface is gone, so the same rim is drawn on the icon face itself.
    // Full-bleed art already meets the tile edge and keeps the panel's rim.
    const bool wantsRim = !m_artworkFullBleed && m_opacity > 0.01f
        && highlightColor().a > 0.001f;
    if (m_opacity <= 0.01f
        || (!wantsRim && m_vignetteStrength <= 0.001f && m_highlightStrength <= 0.001f))
        return;
    const float side = std::min(r.width, r.height);
    if (side <= 2.f)
        return;
    const float rad = std::clamp(radius, 0.f, side * 0.5f);
    const bool lowDetail = m_lowDetail;

    // A moving tile only needs its silhouette. The stepped vignette, highlight
    // rings and sheen below build dozens of blended quads per tile; at carousel
    // speed they are not readable and are the largest per-tile cost. Draw the
    // single rim and restore the full treatment on the first resting frame.
    if (m_scrollLowDetail) {
        // Focused tile only. The plate's rounded face already draws every
        // tile's silhouette, and this rim is eight quads plus a batch break
        // per tile that nobody can resolve while the row is moving.
        if (wantsRim && m_focused) {
            ren.drawRoundedRectOutline(
                r.shrunk(0.5f),
                highlightColor().withAlpha(highlightColor().a * 0.65f * m_opacity),
                std::max(0.f, radius - 0.5f), 1.f);
        }
        return;
    }

    // Vignette: a rim that darkens the edge and dissolves inward. The band is
    // cut into rings roughly one pixel wide and each ring's alpha is the
    // *average* of the falloff across its own width, so the ramp is the integral
    // of the gradient instead of a point sample of it. Rings are exactly one
    // step wide: the old version overlapped them by ~35%, which made every seam
    // double-cover and read as concentric lines on the artwork. Every ring
    // follows the tile's own radius, so nothing paints past a rounded corner.
    if (m_vignetteStrength > 0.001f) {
        const float band = std::clamp(side * 0.16f, 6.f, 26.f);
        const int steps = std::clamp(static_cast<int>(std::lround(band * 0.5f)),
                                     3, lowDetail ? 4 : 6);
        const float step = band / static_cast<float>(steps);
        const float peak = 0.34f * m_vignetteStrength * m_opacity;
        for (int i = 0; i < steps; ++i) {
            const float d0 = step * static_cast<float>(i);
            const float d1 = d0 + step;
            if (d1 > band + 0.001f)
                break;
            const float a0 = 1.f - d0 / band;
            const float a1 = 1.f - d1 / band;
            // Mean of the squared falloff over [d0, d1].
            const float avg = (a0 * a0 + a0 * a1 + a1 * a1) / 3.f;
            const float mid = d0 + step * 0.5f;
            const nxui::Rect ring = r.shrunk(mid);
            if (ring.width <= 2.f || ring.height <= 2.f)
                break;
            ren.drawRoundedRectOutline(
                ring, nxui::Color(0.f, 0.f, 0.f, peak * avg),
                std::max(0.f, rad - mid), step + 0.3f);
        }
    }

    // Highlight: a soft rim light that hugs the tile edge plus a specular catch
    // along the top. The rim is stepped the same way as the vignette so it fades
    // smoothly, and the catch light is inset past the corners so it can never
    // paint a square patch onto a rounded tile.
    if (m_highlightStrength > 0.001f) {
        const float band = std::clamp(side * 0.07f, 3.f, 12.f);
        const int steps = std::clamp(static_cast<int>(std::lround(band * 0.5f)),
                                     2, lowDetail ? 3 : 4);
        const float step = band / static_cast<float>(steps);
        const float peakAlpha = 0.30f * m_highlightStrength * m_opacity;
        for (int i = 0; i < steps; ++i) {
            const float d0 = step * static_cast<float>(i);
            const float d1 = d0 + step;
            if (d1 > band + 0.001f)
                break;
            const float a0 = 1.f - d0 / band;
            const float a1 = 1.f - d1 / band;
            const float avg = (a0 * a0 + a0 * a1 + a1 * a1) / 3.f;
            const float mid = d0 + step * 0.5f;
            const nxui::Rect ring = r.shrunk(mid);
            if (ring.width <= 2.f || ring.height <= 2.f)
                break;
            ren.drawRoundedRectOutline(
                ring, nxui::Color(1.f, 1.f, 1.f, peakAlpha * avg),
                std::max(0.f, rad - mid), step + 0.3f);
        }

        // Sheen: a pool of light just under the top rim. Draw it in rows that
        // follow the rounded silhouette. A single inset rectangle used to leave
        // its vertical sides cutting through the tile face below the corner arc.
        const float peakH = std::max(3.f, r.height * 0.08f);
        const float tailH = std::max(4.f, r.height * 0.42f);
        const float veilH = tailH * 1.6f;
        const float sheenH = peakH + std::max(tailH, veilH);
        const float sheenPeakAlpha = 0.16f * m_highlightStrength * m_opacity;
        const float sheenVeilAlpha = 0.05f * m_highlightStrength * m_opacity;
        const int rows = std::clamp(
            static_cast<int>(std::lround(sheenH / (lowDetail ? 8.f : 6.f))),
            lowDetail ? 4 : 5, lowDetail ? 6 : 8);
        const float rowH = sheenH / static_cast<float>(rows);
        const float sheenTop = r.y + 0.5f;
        const auto sheenAlpha = [&](float y) {
            const float yRel = std::max(0.f, y - sheenTop);
            float a = 0.f;
            if (yRel < peakH) {
                const float t = yRel / peakH;
                a = sheenPeakAlpha * t * t * (3.f - 2.f * t);
            } else if (yRel < peakH + tailH) {
                const float t = (yRel - peakH) / tailH;
                a = sheenPeakAlpha * (1.f - t) * (1.f - t);
            }
            const float veil = sheenVeilAlpha * std::max(0.f, 1.f - yRel / sheenH);
            return a + veil * (1.f - a);
        };
        for (int row = 0; row < rows; ++row) {
            const float y0 = sheenTop + rowH * static_cast<float>(row);
            const float y1 = std::min(r.bottom(), y0 + rowH);
            if (y1 <= y0)
                break;
            const float yc = (y0 + y1) * 0.5f;
            const float dy = std::max(0.f, std::max((r.y + rad) - yc,
                                                    yc - (r.bottom() - rad)));
            const float inset = rad - std::sqrt(std::max(0.f, rad * rad - dy * dy));
            const float x0 = r.x + inset;
            const float x1 = r.right() - inset;
            if (x1 <= x0)
                continue;
            const float a0 = sheenAlpha(y0);
            const float a1 = sheenAlpha(y1);
            if (a0 <= 0.002f && a1 <= 0.002f)
                continue;
            ren.drawGradientRect({x0, y0, x1 - x0, y1 - y0},
                                 nxui::Color(1.f, 1.f, 1.f, a0),
                                 nxui::Color(1.f, 1.f, 1.f, a1));
        }
    }

    if (wantsRim) {
        const float rimAlpha = highlightColor().a * 0.65f * m_opacity;
        const nxui::Rect rimRect = r.shrunk(0.5f);
        const float rimRadius = std::max(0.f, radius - 0.5f);
        if (m_focused && switchu::ui::highlight::gradientEnabled()) {
            // Gradient highlight: only the focused tile pays for the animated
            // two-colour ribbon. Unfocused tiles keep a flat outline.
            switchu::ui::highlight::drawGradientRing(
                ren, rimRect, rimRadius,
                std::clamp(rimAlpha * 1.6f, 0.f, 1.f), 1.8f,
                switchu::ui::highlight::style().a,
                switchu::ui::highlight::style().b, m_gradientTime);
        } else {
            ren.drawRoundedRectOutline(
                rimRect, highlightColor().withAlpha(rimAlpha), rimRadius, 1.f);
        }
    }
}

void GlossyIcon::drawShine(nxui::Renderer& ren, const nxui::Rect& r, float radius) {
    if (m_shineT < 0.f || m_opacity <= 0.01f)
        return;
    const float side = std::min(r.width, r.height);
    if (side <= 6.f)
        return;
    const float rad = std::clamp(radius, 0.f, side * 0.5f);

    const float t = std::clamp(m_shineT, 0.f, 1.f);
    // Smoothstep travel plus a fade at both ends so the band never pops in or
    // out mid-tile, which would read as a white seam appearing from nowhere.
    const float travel = t * t * (3.f - 2.f * t);
    const float fade = std::clamp(std::min(t, 1.f - t) * 5.f, 0.f, 1.f);
    const float peak = (m_wiiuTile ? 0.27f : 0.20f) * fade * m_opacity;
    if (peak <= 0.002f)
        return;

    // The band leans to the right at the top (skew), the way a reflection does
    // when the light sits above the screen. The margin keeps the leading edge
    // fully outside the tile before the sweep starts and after it ends.
    const float halfBand = std::max(6.f, side * (m_wiiuTile ? 0.15f : 0.09f));
    const float skew = r.height * (m_wiiuTile ? 0.48f : 0.35f);
    const float margin = halfBand + skew * 0.5f;
    const float centerX = r.x - margin + (r.width + margin * 2.f) * travel;

    // Rows are thin enough that the rounded silhouette is followed closely, and
    // the band is cut into a handful of alpha steps across its width so the
    // streak has soft edges instead of a hard-edged bar.
    // The sweep is a soft, skewed band: it does not need one row per 4 px and
    // eight alpha slices per row. The old density built ~1,400 quads for a
    // single tile every focus change, a quarter of the vertex buffer.
    const int rows = std::max(5, static_cast<int>(std::lround(r.height / 9.f)));
    const float rowH = r.height / static_cast<float>(rows);
    const int steps = m_wiiuTile ? 8 : 5;
    for (int row = 0; row < rows; ++row) {
        const float y0 = r.y + rowH * static_cast<float>(row);
        const float yc = y0 + rowH * 0.5f;
        // Horizontal reach of the rounded rect on this row, so no light paints
        // the transparent pixels outside a corner arc.
        const float dy = std::max(0.f, std::max((r.y + rad) - yc, yc - (r.bottom() - rad)));
        const float inset = rad - std::sqrt(std::max(0.f, rad * rad - dy * dy));
        const float xs0 = r.x + inset;
        const float xs1 = r.right() - inset;
        if (xs1 <= xs0)
            continue;
        const float yFrac = (yc - r.y) / std::max(1.f, r.height);
        const float cx = centerX + skew * (0.5f - yFrac);
        for (int i = 0; i < steps; ++i) {
            const float u0 = -1.f + 2.f * static_cast<float>(i) / steps;
            const float u1 = -1.f + 2.f * static_cast<float>(i + 1) / steps;
            const float mid = (u0 + u1) * 0.5f;
            const float w = 1.f - std::abs(mid);
            const float a = peak * w * w * (m_wiiuTile ? (0.45f + 0.55f * w) : w);
            if (a <= 0.002f)
                continue;
            const float x0 = std::max(xs0, cx + u0 * halfBand);
            const float x1 = std::min(xs1, cx + u1 * halfBand);
            if (x1 <= x0)
                continue;
            ren.drawRect({x0, y0, x1 - x0, rowH + 0.5f},
                         m_wiiuTile ? nxui::Color(0.93f, 0.98f, 1.f, a)
                                    : nxui::Color(1.f, 1.f, 1.f, a));
        }
    }
}

void GlossyIcon::drawStartPrompt(nxui::Renderer& ren, const nxui::Rect& r,
                                 float alpha) {
    if (!m_font || alpha <= 0.01f ||
        r.width <= 12.f || r.height <= 12.f)
        return;
    const float tRaw = m_promptReveal;
    const float fade = std::clamp(tRaw, 0.f, 1.f) * alpha;
    if (fade <= 0.005f)
        return;
    const float side = std::min(r.width, r.height);
    const float rad = std::clamp(cornerRadius(), 0.f, side * 0.5f);
    if (m_wiiuTile) {
        // Wii U selected tile: the tile body is already aqua and the rounded
        // icon window above stops cleanly. "Start" sits directly on the aqua
        // bottom strip in bold white with a dark outline. No bar, seam or
        // border line crosses the tile, and nothing is clipped away.
        const float rawT = std::clamp(tRaw, 0.f, 1.f);
        const float geomT = rawT * rawT * (3.f - 2.f * rawT);
        if (geomT <= 0.01f)
            return;
        // Nintendo's Wii U icon guide clips the bottom 22 of 128 icon pixels
        // (about 17%) while Start shows.
        const float barH = std::clamp(side * 0.172f, 18.f, 40.f);
        const float fy = r.bottom() - barH;
        auto& i18nLabel = nxui::I18n::instance();
        if (m_startLabelCacheFont != m_font || m_startLabelCache.empty() ||
            m_startLabelLang != i18nLabel.activeLanguageTag()) {
            m_startLabelLang = i18nLabel.activeLanguageTag();
            m_startLabelCache = i18nLabel.tr("hint.start", "Start");
            m_startLabelCacheSize = m_font->measure(m_startLabelCache);
            m_startLabelCacheFont = m_font;
        }
        const std::string& label = m_startLabelCache;
        const nxui::Vec2 labelSize = m_startLabelCacheSize;
        float scale = labelSize.y > 0.01f
            ? (barH * 0.74f) / labelSize.y : 0.76f;
        scale = std::clamp(scale, 0.26f, 1.0f);
        if (labelSize.x > 0.01f && labelSize.x * scale > r.width * 0.64f)
            scale = (r.width * 0.64f) / labelSize.x;
        const float labelW = labelSize.x * scale;
        const float labelH = labelSize.y * scale;
        const float tx = r.x + (r.width - labelW) * 0.5f;
        const float ty = r.bottom() - barH * 0.62f - labelH * 0.5f;
        const float textFade = fade * std::clamp((geomT - 0.18f) / 0.58f,
                                                 0.f, 1.f);
        if (textFade > 0.005f) {
            // Clean label: one dark outline ring, then one white face with a
            // slight horizontal thicken. No drop shadow and no stacked copies
            // that blur the glyph edges.
            const nxui::Color ink(0.03f, 0.14f, 0.26f, textFade);
            const float outline = std::clamp(labelH * 0.085f, 1.2f, 2.4f);
            constexpr int kOutlineDirs = 8;
            for (int i = 0; i < kOutlineDirs; ++i) {
                const float ang = 6.2831853f * static_cast<float>(i)
                                / static_cast<float>(kOutlineDirs);
                ren.drawText(label,
                    {std::round(tx + std::cos(ang) * outline),
                     std::round(ty + std::sin(ang) * outline)},
                    m_font, ink, scale);
            }
            const nxui::Color white(1.f, 1.f, 1.f, textFade);
            ren.drawText(label, {std::round(tx - 0.5f), std::round(ty)},
                         m_font, white, scale);
            ren.drawText(label, {std::round(tx + 0.5f), std::round(ty)},
                         m_font, white, scale);
            ren.drawText(label, {std::round(tx), std::round(ty)},
                         m_font, nxui::Color(1.f, 1.f, 1.f, textFade), scale);
        }
        return;
    }
    const float barH = std::clamp(side * 0.185f, 24.f, 46.f);
    // A turned card (Fan rotation or Flow trapezoid) cannot use the bottom-edge
    // slide clip, so its exiting prompt fades in place on the card shape.
    const bool rotated = ren.rotationActive();
    const bool flowTurned = m_flowTurn > 0.001f;
    const bool fadeOnly = rotated || flowTurned;
    const float geomT = fadeOnly ? 1.f : std::clamp(tRaw, 0.f, 1.f);
    // The bar keeps its full height and slides up from below the tile edge. The
    // clip reveals whatever part has crossed the bottom edge, so the text moves
    // with the bar instead of being squeezed as the strip grows.
    const float visibleH = barH * geomT;
    if (visibleH <= 0.5f)
        return;
    const float bandY = r.bottom() - visibleH;
    const nxui::Rect band{r.x, bandY, r.width, visibleH};
    const float gap = barH * 0.18f;
    auto& i18nLabel = nxui::I18n::instance();
    if (m_startLabelCacheFont != m_font || m_startLabelCache.empty() ||
        m_startLabelLang != i18nLabel.activeLanguageTag()) {
        m_startLabelLang = i18nLabel.activeLanguageTag();
        m_startLabelCache = i18nLabel.tr("hint.start", "Start");
        m_startLabelCacheSize = m_font->measure(m_startLabelCache);
        m_startLabelCacheFont = m_font;
    }
    const std::string& label = m_startLabelCache;
    const nxui::Vec2 labelSize = m_startLabelCacheSize;
    nxui::Vec2 glyphSize{};
    const bool hasGlyph = m_hintFont && !m_startGlyph.empty();
    if (hasGlyph) {
        if (m_startGlyphCacheFont != m_hintFont
            || m_startGlyphCache != m_startGlyph) {
            m_startGlyphCache = m_startGlyph;
            m_startGlyphCacheSize = m_hintFont->measure(m_startGlyph);
            m_startGlyphCacheFont = m_hintFont;
        }
        glyphSize = m_startGlyphCacheSize;
    }

    // Keep the content near final size and let the rise and fade carry the
    // entrance. No continuous scale or alpha pulse, so the text never shimmers
    // while the row scrolls underneath it.
    float scale = std::clamp(side / 280.f, 0.44f, 0.68f) *
                  (0.94f + 0.06f * geomT);
    const float fallbackD = hasGlyph ? 0.f : barH * 0.56f;
    auto contentWidth = [&]() {
        return (hasGlyph ? glyphSize.x * scale : fallbackD) + gap +
               labelSize.x * scale;
    };
    const float flowShrink = flowTurned ? r.height * 0.20f * m_flowTurn : 0.f;
    const float maxContent = std::max(16.f, r.width - 20.f - flowShrink * 0.5f);
    if (contentWidth() > maxContent)
        scale *= maxContent / contentWidth();

    const float glyphW = hasGlyph ? glyphSize.x * scale : fallbackD;
    const float glyphH = hasGlyph ? glyphSize.y * scale : fallbackD;
    const float labelW = labelSize.x * scale;
    const float labelH = labelSize.y * scale;
    const float contentW = glyphW + gap + labelW;
    const float cx = r.x + r.width * 0.5f;
    const float cy = bandY + barH * 0.5f - flowShrink * 0.25f;
    const float contentX = cx - contentW * 0.5f;
    // Text fades in smoothly with the rising bar instead of waiting for a
    // hard threshold.
    const float textFade =
        fade * std::clamp(geomT * 1.5f, 0.f, 1.f);

    const nxui::Color white(1.f, 1.f, 1.f, 1.f);
    const nxui::Color clear(1.f, 1.f, 1.f, 0.f);
    const nxui::Color dark(0.02f, 0.03f, 0.06f, 1.f);
    auto drawPromptText = [&](float textCy) {
        if (textFade <= 0.005f)
            return;
        if (hasGlyph) {
            ren.drawText(m_startGlyph, {contentX, textCy - glyphH * 0.5f},
                         m_hintFont, white.withAlpha(0.97f * textFade), scale);
        } else {
            ren.drawCircle({contentX + fallbackD * 0.5f, textCy}, fallbackD * 0.5f,
                           white.withAlpha(0.95f * textFade), 24);
            const nxui::Vec2 aSize = m_font->measure("A");
            const float aScale = scale * 0.82f;
            ren.drawText("A",
                         {contentX + fallbackD * 0.5f - aSize.x * aScale * 0.5f,
                          textCy - aSize.y * aScale * 0.5f},
                         m_font, dark.withAlpha(0.95f * textFade), aScale);
        }
        const float textX = contentX + glyphW + gap;
        ren.drawText(label, {textX + 1.f, textCy - labelH * 0.5f + 1.f}, m_font,
                     nxui::Color(0.f, 0.f, 0.f, 0.55f * textFade), scale);
        ren.drawText(label, {textX, textCy - labelH * 0.5f}, m_font,
                     white.withAlpha(0.98f * textFade), scale);
    };

    // The frosted strip is only captured when the tile is still between
    // frames and the prompt has fully settled. With a moving icon we keep the
    // cheap tint only: recapturing the moving strip caused shimmer and extra
    // GPU passes, and sampling an old strip at a new rect looked wrong.
    const bool rectStill = m_promptBlurRectValid
        && std::abs(m_promptBlurRect.x - r.x) < 0.01f
        && std::abs(m_promptBlurRect.y - r.y) < 0.01f
        && std::abs(m_promptBlurRect.width - r.width) < 0.01f
        && std::abs(m_promptBlurRect.height - r.height) < 0.01f;
    m_promptBlurRect = r;
    m_promptBlurRectValid = true;
    const bool blurAllowed = rectStill
        && m_tex && m_tex->valid()
        && m_focused && !m_scrollLowDetail && !m_lowDetail && !fadeOnly
        && geomT >= 0.999f && m_shineT < 0.f
        && std::abs(m_focusScale.value() - m_focusScale.target()) < 0.001f
        && ren.gpu().offscreenReady()
        && ren.layoutOrientation() == nxui::DisplayOrientation::Landscape0;
    if (m_promptBlurDirty) {
        ren.invalidateSharedBackdrop();
        m_promptBlurDirty = false;
    }
    float frost = 0.f;
    if (blurAllowed) {
        const void* texKey = static_cast<const void*>(m_tex);
        if (texKey != m_promptBlurTex) {
            ren.invalidateSharedBackdrop();
            m_promptBlurTex = texKey;
        }
        ren.captureSharedBackdrop(band, 1.4f, 1);
        m_startPromptFrost.setImmediate(1.f);
        frost = 1.f;
    } else if (m_startPromptFrost.value() > 0.001f
               || m_startPromptFrost.target() > 0.001f) {
        // The strip moved or the tile is animating: drop the cached capture
        // so the next settled frame reads fresh pixels.
        ren.invalidateSharedBackdrop();
        m_startPromptFrost.setImmediate(0.f);
    }
    const float blurAlpha = 0.66f * frost * fade;

    if (flowTurned) {
        // Match the Flow trapezoid's bottom strip so the fading prompt stays
        // inside the turned card instead of sticking out past its slanted edge.
        const float leftDrop = m_flowTurnLeft ? flowShrink * 0.5f : 0.f;
        const float rightDrop = m_flowTurnLeft ? 0.f : flowShrink * 0.5f;
        const float blY = r.bottom() - leftDrop;
        const float brY = r.bottom() - rightDrop;
        const float tlY = blY - barH;
        const float trY = brY - barH;
        nxui::Vec2 quad[4] = {
            {r.x, tlY}, {r.right(), trY}, {r.right(), brY}, {r.x, blY}};
        ren.drawPolygon(quad, 4, dark.withAlpha(0.40f * fade));
        ren.drawLine({r.x, tlY}, {r.right(), trY},
                     white.withAlpha(0.46f * fade), 1.4f);
        drawPromptText(cy);
        return;
    }

    if (!rotated)
        ren.pushClipRect(band);
    // Blur strip first, then the dark tint on top of it in both modes. The
    // tint is always visible, so the bar stays a tinted glass instead of
    // washing out to the blurred icon when the frost finishes fading in.
    if (blurAlpha > 0.004f)
        ren.drawOffscreenRounded(0, r, rad, white.withAlpha(blurAlpha));
    ren.drawRoundedRect(r, dark.withAlpha(0.40f * fade), rad);
    // Static white sheen and rim. No per-frame sway means no shimmer.
    ren.drawGradientRect({r.x, bandY, r.width,
                          std::min(14.f, barH * 0.55f)},
                         white.withAlpha(0.22f * fade), clear);
    ren.drawRect({r.x, bandY, r.width, 1.4f},
                 white.withAlpha(0.46f * fade));
    ren.drawRoundedRectOutline(r.shrunk(0.6f),
                               white.withAlpha(0.22f * fade),
                               std::max(0.f, rad - 0.6f), 1.2f);
    drawPromptText(cy);
    if (!rotated)
        ren.popClipRect();
}

void GlossyIcon::onContentRender(nxui::Renderer& ren) {
    float s = scale();
    float rad = cornerRadius();

    nxui::Rect r = m_rect;
    if (s < 1.f) {
        float w = r.width  * s;
        float h = r.height * s;
        r.x += (r.width  - w) * 0.5f;
        r.y += (r.height - h) * 0.5f;
        r.width  = w;
        r.height = h;
    }

    if (m_entryKind == GridEntryKind::Empty) {
        ren.drawRoundedRectOutline(r.shrunk(2.f * s),
                                   nxui::Color::white().withAlpha(0.42f * m_opacity),
                                   std::max(8.f, rad - 2.f * s), 1.5f * s);
        return;
    }

    if (m_entryKind == GridEntryKind::WidgetContinuation)
        return;

    // Wii channel face: wide banner art fills the glossy white channel frame;
    // without art, draw a Wii-blue channel banner with the square app icon on
    // the left and the channel title on the right, like a real Wii banner.
    if (m_wiiChannel && m_entryKind == GridEntryKind::Application) {
        const float side = std::min(r.width, r.height);
        const float artInset = std::clamp(side * 0.028f, 3.2f, 6.f);
        const nxui::Rect inner = r.shrunk(artInset);
        const float artRad = std::max(3.f, rad - artInset);
        const nxui::Color white(1.f, 1.f, 1.f, 1.f);
        const bool hasWide = m_wideGameHero && m_wideGameHero->valid();
        auto drawChannelGlass = [&]() {
            if (m_scrollLowDetail || m_opacity <= 0.01f) return;
            // Very light gloss only: the channel art stays crisp and clean.
            ren.drawRoundedRect({inner.x + 1.5f, inner.y + 1.5f,
                                 std::max(0.f, inner.width - 3.f),
                                 std::max(0.f, inner.height * 0.38f)},
                nxui::Color(1.f, 1.f, 1.f, 0.09f * m_opacity),
                std::max(2.f, artRad - 1.5f));
            ren.drawRoundedRectOutline(inner.shrunk(0.6f),
                nxui::Color(1.f, 1.f, 1.f, 0.26f * m_opacity),
                std::max(0.f, artRad - 0.6f), 1.0f);
        };
        if (hasWide) {
            ren.drawTextureSubRounded(
                m_wideGameHero, centeredCoverSource(*m_wideGameHero, inner),
                inner, artRad, white.withAlpha(m_opacity));
            drawChannelGlass();
            return;
        }
        // Wii-blue glossy channel banner.
        ren.drawRoundedRect(inner,
            nxui::Color(0.030f, 0.20f, 0.58f, 0.995f * m_opacity), artRad);
        ren.drawRoundedRect(inner.shrunk(1.2f),
            nxui::Color(0.055f, 0.33f, 0.78f, 0.99f * m_opacity),
            std::max(2.f, artRad - 1.2f));
        // Soft Wii-style bubbles behind the content.
        ren.drawCircle({inner.right() - inner.width * 0.22f,
                        inner.y + inner.height * 0.30f},
                       inner.height * 0.26f,
                       nxui::Color(1.f, 1.f, 1.f, 0.10f * m_opacity), 24);
        ren.drawCircle({inner.right() - inner.width * 0.34f,
                        inner.bottom() - inner.height * 0.12f},
                       inner.height * 0.16f,
                       nxui::Color(1.f, 1.f, 1.f, 0.08f * m_opacity), 18);
        float textLeft = inner.x + inner.width * 0.08f;
        float textRight = inner.right() - inner.width * 0.07f;
        if (m_tex && m_tex->valid()) {
            const float plateSide = std::min(inner.height * 0.68f,
                                             inner.width * 0.34f);
            if (plateSide > 8.f) {
                const nxui::Rect plate{
                    inner.x + inner.width * 0.065f,
                    inner.y + (inner.height - plateSide) * 0.5f,
                    plateSide, plateSide};
                const float plateRad = std::max(4.f, plateSide * 0.17f);
                ren.drawRoundedRect({plate.x + 1.f, plate.y + 2.f * s,
                                     plate.width, plate.height},
                    nxui::Color(0.01f, 0.08f, 0.26f, 0.35f * m_opacity),
                    plateRad);
                ren.drawRoundedRect(plate,
                    nxui::Color(0.99f, 0.995f, 1.f, 0.97f * m_opacity),
                    plateRad);
                const nxui::Rect art = plate.shrunk(
                    std::max(2.f, plateSide * 0.075f));
                ren.drawTextureSubRounded(
                    m_tex, centeredCoverSource(*m_tex, art), art,
                    std::max(3.f, plateRad - plateSide * 0.06f),
                    white.withAlpha(m_opacity));
                ren.drawRoundedRectOutline(plate.shrunk(0.6f),
                    nxui::Color(0.f, 0.f, 0.10f, 0.28f * m_opacity),
                    plateRad, 1.0f);
                textLeft = plate.right() + inner.width * 0.055f;
            }
        }
        if (m_font && !m_title.empty()) {
            float textScale = std::clamp(inner.height * 0.0023f, 0.50f, 0.88f) * s;
            const float maxW = std::max(8.f, textRight - textLeft);
            std::vector<std::string> lines;
            std::string line;
            std::size_t pos = 0;
            while (pos <= m_title.size()) {
                const std::size_t next = m_title.find(' ', pos);
                const std::string word = m_title.substr(
                    pos, next == std::string::npos ? std::string::npos : next - pos);
                const std::string candidate = line.empty() ? word : line + " " + word;
                if (line.empty() || cachedFontMeasure(m_font, candidate).x * textScale <= maxW) {
                    line = candidate;
                } else {
                    lines.push_back(line);
                    line = word;
                }
                if (next == std::string::npos) break;
                pos = next + 1;
            }
            if (!line.empty()) lines.push_back(line);
            if (lines.size() > 2) {
                lines.resize(2);
                lines[1] += "...";
            }
            float widest = 0.f;
            for (const auto& l : lines)
                widest = std::max(widest, cachedFontMeasure(m_font, l).x);
            if (widest > 0.f)
                textScale = std::min(textScale, maxW / widest);
            const float lineH = std::max(1.f, cachedFontMeasure(m_font, "Ag").y)
                                * textScale * 1.14f;
            const float textH = lineH * static_cast<float>(lines.size());
            float ty = inner.y + (inner.height - textH) * 0.5f;
            for (const auto& l : lines) {
                const float lw = cachedFontMeasure(m_font, l).x * textScale;
                const float tx = textLeft + (maxW - lw) * 0.5f;
                ren.drawText(l, {tx + 1.f, ty + 1.5f}, m_font,
                    nxui::Color(0.01f, 0.07f, 0.24f, 0.55f * m_opacity), textScale);
                ren.drawText(l, {tx, ty}, m_font,
                    nxui::Color(1.f, 1.f, 1.f, 0.98f * m_opacity), textScale);
                ty += lineH;
            }
        }
        drawChannelGlass();
        return;
    }

    if (m_entryKind == GridEntryKind::Widget) {
        const nxui::Rect inner = r.shrunk(std::max(8.f, 10.f * s));
        if (m_widgetType == switchu::widgets::WidgetType::RecentlyPlayed) {
            const nxui::Rect card = inner;
            const float contentRadius = std::max(8.f, rad - 5.f);
            if (m_widgetHero && m_widgetHero->valid()) {
                ren.drawTextureSubRounded(
                    m_widgetHero, centeredCoverSource(*m_widgetHero, card), card,
                    contentRadius, nxui::Color::white().withAlpha(m_opacity));
            } else {
                ren.drawRoundedRect(card, m_loadingColor.withAlpha(0.20f * m_opacity),
                                    contentRadius);
            }
            if (m_font && !m_widgetHeader.empty()) {
                const float headerScale = 0.44f * s;
                ren.drawText(m_widgetHeader,
                    {card.x + 12.f * s, card.y + 9.f * s}, m_font,
                    nxui::Color::white().withAlpha(0.92f * m_opacity),
                    headerScale);
            }
            const nxui::Rect logoArea{card.x + 12.f * s,
                                      card.y + card.height * 0.58f,
                                      card.width * 0.58f,
                                      card.height * 0.32f};
            if (m_widgetLogo && m_widgetLogo->valid()) {
                const float aspect = static_cast<float>(m_widgetLogo->width()) /
                    std::max(1.f, static_cast<float>(m_widgetLogo->height()));
                nxui::Rect logoRect = logoArea;
                if (aspect > logoArea.width / logoArea.height) {
                    logoRect.height = logoArea.width / aspect;
                    logoRect.y += (logoArea.height - logoRect.height) * 0.5f;
                } else {
                    logoRect.width = logoArea.height * aspect;
                    logoRect.y += 0.f;
                }
                ren.drawTexture(m_widgetLogo, logoRect,
                    nxui::Color::white().withAlpha(0.98f * m_opacity));
            } else if (m_widgetGameIcon && m_widgetGameIcon->valid()) {
                const float iconSide = std::min(logoArea.height, 54.f * s);
                ren.drawTextureRounded(m_widgetGameIcon,
                    {logoArea.x, logoArea.y + logoArea.height - iconSide,
                     iconSide, iconSide}, 10.f * s,
                    nxui::Color::white().withAlpha(m_opacity));
            } else if (m_font && !m_widgetPrimary.empty()) {
                const nxui::Vec2 measured = cachedFontMeasure(m_font, m_widgetPrimary);
                float scale = 0.70f * s;
                if (measured.x > 0.f)
                    scale = std::min(scale, logoArea.width / measured.x);
                ren.drawText(m_widgetPrimary,
                    {logoArea.x, logoArea.y + (logoArea.height - measured.y * scale) * 0.5f},
                    m_font, nxui::Color::white().withAlpha(0.96f * m_opacity), scale);
            }
            return;
        }

        if (m_widgetType == switchu::widgets::WidgetType::RecentPlaytime) {
            ren.drawRoundedRect(inner, m_loadingColor.withAlpha(0.13f * m_opacity),
                                std::max(9.f, rad - 5.f));
            if (!m_font) return;

            const float headerScale = 0.48f * s;
            ren.drawText(m_widgetHeader, {inner.x + 10.f * s, inner.y + 8.f * s},
                         m_font, nxui::Color::white().withAlpha(0.68f * m_opacity),
                         headerScale);
            const float headerHeight = cachedFontMeasure(m_font, m_widgetHeader).y * headerScale;
            const float bodyTop = inner.y + 12.f * s + headerHeight;
            const float bodyHeight = std::max(28.f, inner.bottom() - bodyTop - 8.f * s);
            const float iconSide = std::min(bodyHeight, inner.width * 0.30f);
            const nxui::Rect iconRect{inner.x + 10.f * s,
                                      bodyTop + (bodyHeight - iconSide) * 0.5f,
                                      iconSide, iconSide};
            if (m_widgetGameIcon && m_widgetGameIcon->valid()) {
                ren.drawTextureRounded(m_widgetGameIcon, iconRect,
                    std::max(8.f, 12.f * s),
                    nxui::Color::white().withAlpha(m_opacity));
            } else {
                ren.drawRoundedRect(iconRect,
                    nxui::Color::white().withAlpha(0.10f * m_opacity),
                    std::max(8.f, 12.f * s));
            }

            const float textX = iconRect.right() + 12.f * s;
            const float textWidth = std::max(20.f, inner.right() - textX - 10.f * s);
            const nxui::Vec2 nameMeasure = cachedFontMeasure(m_font, m_widgetPrimary);
            float nameScale = 0.62f * s;
            if (nameMeasure.x > 0.f)
                nameScale = std::min(nameScale, textWidth / nameMeasure.x);
            nameScale = std::max(0.38f * s, nameScale);
            const nxui::Vec2 timeMeasure = cachedFontMeasure(m_font, m_widgetSecondary);
            float timeScale = 0.52f * s;
            if (timeMeasure.x > 0.f)
                timeScale = std::min(timeScale, textWidth / timeMeasure.x);
            const float nameHeight = nameMeasure.y * nameScale;
            const float timeHeight = timeMeasure.y * timeScale;
            const float textTop = bodyTop +
                (bodyHeight - nameHeight - timeHeight - 4.f * s) * 0.5f;
            ren.drawText(m_widgetPrimary, {textX, textTop}, m_font,
                         nxui::Color::white().withAlpha(0.96f * m_opacity), nameScale);
            ren.drawText(m_widgetSecondary,
                         {textX, textTop + nameHeight + 4.f * s}, m_font,
                         nxui::Color::white().withAlpha(0.72f * m_opacity), timeScale);
            return;
        }

        if (m_widgetType == switchu::widgets::WidgetType::Batteries) {
            ren.drawRoundedRect(inner,
                m_loadingColor.withAlpha(0.13f * m_opacity),
                std::max(12.f, rad - 5.f));
            const int capacity = m_widgetRows >= 2 ? 4 : 3;
            const int count = std::min(capacity,
                1 + static_cast<int>(m_controllerBatteries.size()));
            const int columns = capacity == 4 ? 2 : 3;
            const int rows = capacity == 4 ? 2 : 1;
            const float cellW = inner.width / columns;
            const float cellH = inner.height / rows;
            const bool lightTheme = m_themeMode == nxui::ThemeMode::Light;
            const nxui::Vec2 sample = m_font
                ? m_font->measure("100%") : nxui::Vec2{48.f, 28.f};
            const float pad = std::max(8.f, std::min(cellW, cellH) * 0.08f);
            const float gap = std::max(10.f, cellH * 0.08f);
            const float usableW = std::max(28.f, cellW - pad * 2.f);
            const float usableH = std::max(28.f, cellH - pad * 2.f);
            float percentScale = 0.56f;
            if (sample.x > 0.f)
                percentScale = std::min(percentScale, usableW * 0.70f / sample.x);
            percentScale = std::clamp(percentScale, 0.46f, 0.64f);
            const float percentH = sample.y * percentScale;
            const float radius = std::max(18.f, std::min(usableW * 0.48f,
                (usableH - gap - percentH) * 0.5f));
            const float contentH = radius * 2.f + gap + percentH;
            const nxui::Color bodyTint{0.06f, 0.06f, 0.07f, 1.f};
            for (int i = 0; i < count; ++i) {
                const int column = i % columns;
                const int row = i / columns;
                const float cellX = inner.x + cellW * column;
                const float cellY = inner.y + cellH * row;
                const float stackTop = cellY + (cellH - contentH) * 0.5f;
                const nxui::Vec2 center{cellX + cellW * 0.5f, stackTop + radius};
                const float percentY = stackTop + radius * 2.f + gap;
                if (i == 0) {
                    drawBatteryRing(ren, center, radius,
                        m_consoleBatteryPercent, m_consoleBatteryCharging,
                        BatteryGlyphKind::Console, nullptr, bodyTint,
                        m_batteryConsoleIcon, m_batteryJoyconLeftIcon,
                        m_batteryJoyconRightIcon, bodyTint,
                        m_batteryRailLeft, m_batteryRailRight,
                        m_font, m_opacity, percentY, percentScale, lightTheme);
                } else {
                    const auto& controller =
                        m_controllerBatteries[static_cast<std::size_t>(i - 1)];
                    BatteryGlyphKind kind = BatteryGlyphKind::Pro;
                    nxui::Texture* controllerIcon = m_batteryProIcon;
                    nxui::Color tint = controller.hasColor
                        ? controller.tint
                        : (lightTheme
                            ? nxui::Color(0.16f, 0.18f, 0.22f, 1.f)
                            : nxui::Color(0.90f, 0.92f, 0.95f, 1.f));
                    if (controller.kind == GlossyIcon::BatteryDeviceKind::JoyLeft) {
                        kind = BatteryGlyphKind::JoyLeft;
                        controllerIcon = m_batteryJoyconLeftIcon;
                        if (!controller.hasColor)
                            tint = m_batteryRailLeft;
                    } else if (controller.kind == GlossyIcon::BatteryDeviceKind::JoyRight) {
                        kind = BatteryGlyphKind::JoyRight;
                        controllerIcon = m_batteryJoyconRightIcon;
                        if (!controller.hasColor)
                            tint = m_batteryRailRight;
                    }
                    drawBatteryRing(ren, center, radius, controller.percent,
                        controller.charging, kind, controllerIcon, tint,
                        m_batteryConsoleIcon, m_batteryJoyconLeftIcon,
                        m_batteryJoyconRightIcon, bodyTint,
                        m_batteryRailLeft, m_batteryRailRight,
                        m_font, m_opacity, percentY, percentScale, lightTheme);
                }
            }
            return;
        }

        const bool imageWidget = m_widgetType == switchu::widgets::WidgetType::ImagePin
            || m_widgetType == switchu::widgets::WidgetType::RandomScreenshot;
        nxui::Texture* image = m_widgetExternalTexture
            ? m_widgetExternalTexture
            : (m_widgetAnimation.hasFrames()
                ? m_widgetAnimation.currentFrame() : m_widgetTexture.get());
        if (imageWidget && image && image->valid()) {
            const float sourceAspect = static_cast<float>(image->width()) /
                std::max(1.f, static_cast<float>(image->height()));
            const float targetAspect = inner.width / std::max(1.f, inner.height);
            nxui::Rect imageRect = inner;
            if (sourceAspect > targetAspect) {
                imageRect.height = inner.width / sourceAspect;
                imageRect.y += (inner.height - imageRect.height) * 0.5f;
            } else {
                imageRect.width = inner.height * sourceAspect;
                imageRect.x += (inner.width - imageRect.width) * 0.5f;
            }
            ren.drawTextureRounded(image, imageRect,
                                   std::max(8.f, rad - 6.f),
                                   nxui::Color::white().withAlpha(m_opacity));
            if (m_focused)
                ren.drawRoundedRectOutline(inner.expanded(2.f),
                    nxui::Color::white().withAlpha(0.42f * m_opacity),
                    std::max(8.f, rad - 4.f), 2.f);
            return;
        }

        nxui::Color accent = m_loadingColor;
        ren.drawRoundedRect(inner, accent.withAlpha(0.13f * m_opacity),
                            std::max(9.f, rad - 5.f));
        if (!m_font) return;

        std::string primary = m_widgetPrimary;
        std::string secondary = m_widgetSecondary;
        if (m_widgetType == switchu::widgets::WidgetType::Clock) {
            const std::int64_t minute =
                static_cast<std::int64_t>(std::time(nullptr)) / 60;
            if (minute != m_clockMinute || m_clockPrimary.empty()) {
                std::time_t now = std::time(nullptr);
                std::tm local{};
                localtime_r(&now, &local);
                char timeBuffer[16]{};
                char dateBuffer[48]{};
                std::strftime(timeBuffer, sizeof(timeBuffer), "%H:%M", &local);
                std::strftime(dateBuffer, sizeof(dateBuffer), "%a %d %b", &local);
                m_clockPrimary = timeBuffer;
                m_clockSecondary = dateBuffer;
                m_clockMinute = minute;
            }
            primary = m_clockPrimary;
            // Wide grid clocks and tall single-row posters both get the date.
            if (m_widgetColumns > 1 || m_posterFrame) secondary = m_clockSecondary;
        }

        const nxui::Vec2 primaryMeasure = cachedFontMeasure(m_font, primary);
        float primaryScale = 0.78f;
        if (m_widgetType == switchu::widgets::WidgetType::Clock) {
            if (m_posterFrame)
                primaryScale = 1.92f;
            else if (m_widgetColumns > 1)
                primaryScale = 1.55f;
            else
                primaryScale = 1.18f;
        }
        if (primaryMeasure.x > 0.f)
            primaryScale = std::min(primaryScale,
                (inner.width - 18.f) / primaryMeasure.x);
        primaryScale = std::max(0.48f, primaryScale);
        const float primaryHeight = primaryMeasure.y * primaryScale;
        float totalHeight = primaryHeight;
        float secondaryScale = m_posterFrame ? 0.78f : 0.62f;
        nxui::Vec2 secondaryMeasure{};
        if (!secondary.empty()) {
            secondaryMeasure = cachedFontMeasure(m_font, secondary);
            if (secondaryMeasure.x > 0.f)
                secondaryScale = std::min(secondaryScale,
                    (inner.width - 18.f) / secondaryMeasure.x);
            secondaryScale = std::max(0.42f, secondaryScale);
            totalHeight += (m_posterFrame ? 12.f : 7.f)
                + secondaryMeasure.y * secondaryScale;
        }
        float textY = inner.y + (inner.height - totalHeight) * 0.5f;
        ren.drawText(primary,
            {inner.x + (inner.width - primaryMeasure.x * primaryScale) * 0.5f, textY},
            m_font, nxui::Color::white().withAlpha(0.98f * m_opacity), primaryScale);
        if (!secondary.empty()) {
            textY += primaryHeight + (m_posterFrame ? 12.f : 7.f);
            ren.drawText(secondary,
                {inner.x + (inner.width - secondaryMeasure.x * secondaryScale) * 0.5f,
                 textY},
                m_font, nxui::Color::white().withAlpha(0.72f * m_opacity),
                secondaryScale);
        }
        return;
    }

    // Landscape wide face: 2x1 / 4x2 (same 2:1 aspect). 3x2 removed — aspect misfit.
    const bool landscapeWideTile =
        switchu::widgets::isLandscapeWideGameTile(m_widgetColumns, m_widgetRows);
    // Tall poster face: 2x3 (and legacy 1x2). 2x2 / 1x1 always use the icon path.
    const bool tallPosterTile =
        switchu::widgets::isTallPosterGameTile(m_widgetColumns, m_widgetRows);

    // Wii U HOME folders: white translucent glass tile with a 3x3 grid of
    // tinted rounded mini squares and a white folder name across the centre,
    // like the Apps / eShop / Games / Retro folders on the real Wii U Menu.
    if (m_wiiuTile && m_entryKind == GridEntryKind::Folder) {
        const float folderSide = std::min(r.width, r.height);
        const float folderFocus = std::clamp(m_focusGlow.value(), 0.f, 1.f);
        const float folderBase = std::clamp(folderSide * 0.050f, 5.f, 12.f);
        const float folderActive = std::clamp(folderSide * 0.090f, 6.f, 22.f);
        const float artInset = folderBase
            + (folderActive - folderBase) * folderFocus;
        const nxui::Rect art = r.shrunk(artInset);
        const float artRad = std::min(
            std::max(4.f, rad - artInset * 0.85f), folderSide * 0.15f);
        const nxui::Color accent =
            switchu::folders::colorForIndex(m_folderColorIndex);
        auto scaled = [&](float k) {
            return nxui::Color(std::clamp(accent.r * k, 0.f, 1.f),
                               std::clamp(accent.g * k, 0.f, 1.f),
                               std::clamp(accent.b * k, 0.f, 1.f),
                               accent.a * m_opacity);
        };
        // Pale glass wash inside the white tile frame.
        ren.drawRoundedRect(art,
            nxui::Color(0.84f, 0.89f, 0.91f, 0.58f * m_opacity), artRad);
        ren.drawRoundedRect({art.x + 2.f, art.y + 2.f,
                             std::max(0.f, art.width - 4.f),
                             std::max(0.f, art.height * 0.44f)},
            nxui::Color(1.f, 1.f, 1.f, 0.44f * m_opacity),
            std::max(2.f, artRad - 2.f));
        const float pad = art.width * 0.115f;
        const float gap = art.width * 0.050f;
        const float cell = std::max(2.f,
            (art.width - pad * 2.f - gap * 2.f) / 3.f);
        static constexpr float kTone[9] = {
            1.02f, 0.90f, 0.97f,
            0.93f, 1.06f, 0.86f,
            0.95f, 0.99f, 0.88f};
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) {
                const nxui::Rect mini{
                    art.x + pad + static_cast<float>(col) * (cell + gap),
                    art.y + pad + static_cast<float>(row) * (cell + gap),
                    cell, cell};
                const float mr = cell * 0.27f;
                const float tone = kTone[row * 3 + col];
                ren.drawRoundedRect({mini.x + 1.f, mini.y + 1.6f * s,
                                     cell, cell},
                    nxui::Color(0.f, 0.f, 0.f, 0.16f * m_opacity), mr);
                ren.drawRoundedRect(mini, scaled(tone), mr);
                ren.drawRoundedRect({mini.x + cell * 0.10f,
                                     mini.y + cell * 0.08f,
                                     cell * 0.80f, cell * 0.38f},
                    nxui::Color(1.f, 1.f, 1.f, 0.22f * m_opacity),
                    std::max(1.f, mr - cell * 0.12f));
            }
        }
        if (m_font && !m_title.empty()) {
            const nxui::Vec2 tm = m_font->measure(m_title);
            const float maxW = std::max(8.f, art.width * 0.84f);
            float tScale = std::clamp(r.width * 0.150f
                                      / std::max(1.f, tm.y), 0.32f, 0.96f);
            if (tm.x > 0.01f && tm.x * tScale > maxW)
                tScale = maxW / tm.x;
            const float tw = tm.x * tScale;
            const float th = tm.y * tScale;
            const float tx = art.x + (art.width - tw) * 0.5f;
            const float ty = art.y + (art.height - th) * 0.5f;
            ren.drawText(m_title, {tx + 1.5f, ty + 1.9f}, m_font,
                         nxui::Color(0.10f, 0.16f, 0.20f, 0.46f * m_opacity),
                         tScale);
            ren.drawText(m_title, {tx, ty}, m_font,
                         nxui::Color(1.f, 1.f, 1.f, 0.99f * m_opacity),
                         tScale);
        }
        if (folderFocus < 0.02f) {
            ren.drawRoundedRectOutline(art.shrunk(0.6f),
                nxui::Color(1.f, 1.f, 1.f, 0.62f * m_opacity), artRad,
                1.3f * s);
        }
        return;
    }

    // Folders always keep style chrome. Peeks, custom poster, and poster-wide
    // are drawn inside drawFolderStyle — never as a bare game-tile face.
    if (m_entryKind == GridEntryKind::Folder) {
        (void)landscapeWideTile;
        const int style = m_folderStyleIndex;
        const bool mosaic = style == switchu::folders::kFolderStyleClassic;
        const bool tallFolderPoster = tallPosterTile && m_folderCoverIsPoster
            && m_folderCover && m_folderCover->valid();
        const bool posterChrome = m_posterFrame || tallFolderPoster;
        const float inset = (m_wiiChannel ? 3.f : (m_wiiuTile ? 7.f
            : (posterChrome ? 6.f : (mosaic ? 10.f : 8.f)))) * s;
        switchu::folders::FolderStyleDrawArgs args;
        args.renderer = &ren;
        args.bounds = r.shrunk(inset);
        args.radius = (m_wiiuTile || m_wiiChannel)
            ? std::max(6.f, rad - 3.f * s)
            : std::max(12.f, rad - 2.f);
        args.scale = s;
        args.opacity = m_opacity;
        args.styleIndex = style;
        args.accent = switchu::folders::colorForIndex(m_folderColorIndex);
        args.themeMode = m_themeMode;
        args.font = m_font;
        args.title = &m_title;
        args.cover = m_folderCover;
        args.peekCovers = m_folderPeeks;
        args.peekCoverCount = m_folderPeekCount;
        args.peekColumns = m_folderPeekColumns;
        args.peekRows = m_folderPeekRows;
        args.showCover = m_folderShowCover;
        args.focused = m_focused;
        // Grid: always keep the in-tile name (art reserved above). Single-row
        // poster tiles stay title-pill-only when art is present; empty ones
        // still get a centered name.
        const bool hasFolderArt =
            (m_folderCover && m_folderCover->valid())
            || m_folderPeekCount > 0
            || m_folderPeekComposite;
        args.drawName = !m_posterFrame || !hasFolderArt;
        args.posterAspect = posterChrome;
        args.coverIsFolderPoster = m_folderCoverIsPoster;
        args.coverIsPeekComposite = m_folderPeekComposite;
        args.tileColumns = m_widgetColumns;
        args.tileRows = m_widgetRows;
        switchu::folders::drawFolderStyle(args);
        return;
    }

    // HOME List: one wide row per title, square art on the left, name beside
    // it. The aspect guard keeps reused square/folder tiles on their normal
    // path if the flag is still set while a folder opens.
    if (m_listRow && m_entryKind == GridEntryKind::Application
        && r.width > r.height * 2.4f) {
        const nxui::Rect card = r.shrunk(std::max(4.f, 6.f * s));
        const float artSide = std::max(8.f,
            std::min(card.height, card.width * 0.25f));
        const nxui::Rect art{card.x, card.y + (card.height - artSide) * 0.5f,
                             artSide, artSide};
        const float contentRadius = std::max(4.f, rad - 5.f);
        if (m_tex && m_tex->valid()) {
            ren.drawTextureSubRounded(
                m_tex, centeredCoverSource(*m_tex, art), art,
                contentRadius, nxui::Color::white().withAlpha(m_opacity));
        } else {
            ren.drawRoundedRect(art,
                m_loadingColor.withAlpha(0.20f * m_opacity), contentRadius);
        }
        if (m_font && !m_title.empty()) {
            const nxui::Vec2 measured = cachedFontMeasure(m_font, m_title);
            const float textX = art.right() + 14.f * s;
            const float trail = (m_showPlaytimeBadge ? 86.f : 8.f) * s;
            const float avail = std::max(24.f, card.right() - textX - trail);
            // Keep one type size across the row and clip the title instead of
            // shrinking long names by a few percent next to short ones.
            const float textScale = 0.78f * s;
            if (!m_listRowLabelValid || m_listRowLabelFont != m_font
                || m_listRowLabelTitle != m_title
                || std::abs(m_listRowLabelAvail - avail) > 0.25f
                || std::abs(m_listRowLabelScale - textScale) > 0.001f) {
                m_listRowLabelTitle = m_title;
                m_listRowLabelFont = m_font;
                m_listRowLabelAvail = avail;
                m_listRowLabelScale = textScale;
                m_listRowLabel =
                    switchu::ui::text::ellipsize(m_font, m_title, avail, textScale);
                m_listRowLabelValid = true;
            }
            const std::string& shown = m_listRowLabel;
            const nxui::Color titleColor =
                m_themeMode == nxui::ThemeMode::Light
                ? nxui::Color(0.06f, 0.08f, 0.12f, 0.92f * m_opacity)
                : nxui::Color(1.f, 1.f, 1.f, 0.96f * m_opacity);
            ren.drawText(shown,
                {textX, card.y + (card.height - measured.y * textScale) * 0.5f},
                m_font, titleColor, textScale);
        }
        drawIconOverlays(ren, art, contentRadius);
        return;
    }

    // HOME cartridge icons: a Switch game card with the game art printed on
    // its label. Only the tile face changes; focus, prompt and shadow chrome
    // stay on the normal path.
    if (isCartridgeFace()) {
        const nxui::Rect card = switchu::cart::fitRect(r);
        const bool low = m_scrollLowDetail || m_lowDetail;
        // One cached card image plus the game art; the bottom strip carries
        // no printed game code, so nothing extra is drawn on the card face.
        switchu::cart::drawFront(ren, card, m_tex, low ? nullptr : m_font,
                                 m_titleId, m_opacity, false, 1.f);
        // A single rim on the focused card only: the full vignette, stepped
        // highlight and sheen rows are invisible on the printed card shell and
        // were the largest per-tile cost in the grid.
        if (!low && m_focused && m_opacity > 0.01f
            && highlightColor().a > 0.001f) {
            const float shellRadius = switchu::cart::shellRadiusFor(card);
            const nxui::Rect rimRect = card.shrunk(0.5f);
            const float rimRadius = std::max(0.f, shellRadius - 0.5f);
            const float rimAlpha = highlightColor().a * 0.65f * m_opacity;
            if (switchu::ui::highlight::gradientEnabled()) {
                switchu::ui::highlight::drawGradientRing(
                    ren, rimRect, rimRadius,
                    std::clamp(rimAlpha * 1.6f, 0.f, 1.f), 1.8f,
                    switchu::ui::highlight::style().a,
                    switchu::ui::highlight::style().b, m_gradientTime);
            } else {
                ren.drawRoundedRectOutline(
                    rimRect, highlightColor().withAlpha(rimAlpha),
                    rimRadius, 1.f);
            }
        }
        return;
    }

    if (m_entryKind == GridEntryKind::Application && tallPosterTile) {
        const nxui::Rect card = r.shrunk(std::max(8.f, 10.f * s));
        const float contentRadius = std::max(8.f, rad - 5.f);
        // Prefer dedicated high-res game-artwork poster (same treatment as
        // 4x2 hero); fall back to streamer icon/poster while it loads.
        nxui::Texture* face = (m_tallGamePoster && m_tallGamePoster->valid())
            ? m_tallGamePoster
            : m_tex;
        if (face && face->valid()) {
            // Cover-fit so poster/icon aspect is never stretched into the cell.
            ren.drawTextureSubRounded(
                face, centeredCoverSource(*face, card), card,
                contentRadius, nxui::Color::white().withAlpha(m_opacity));
        } else {
            ren.drawRoundedRect(card,
                m_loadingColor.withAlpha(0.18f * m_opacity), contentRadius);
        }
        drawIconOverlays(ren, card, contentRadius);
        return;
    }

    // Single-row posters use m_tex; never draw landscape wide faces there.
    if (m_entryKind == GridEntryKind::Application && landscapeWideTile
        && !m_posterFrame) {
        const nxui::Rect card = r.shrunk(std::max(8.f, 10.f * s));
        const float contentRadius = std::max(8.f, rad - 5.f);
        if (m_wideGameHero && m_wideGameHero->valid()) {
            ren.drawTextureSubRounded(
                m_wideGameHero, centeredCoverSource(*m_wideGameHero, card), card,
                contentRadius, nxui::Color::white().withAlpha(m_opacity));
        } else if (m_tex && m_tex->valid()) {
            ren.drawTextureSubRounded(
                m_tex, centeredCoverSource(*m_tex, card), card,
                contentRadius, nxui::Color::white().withAlpha(m_opacity));
        } else {
            ren.drawRoundedRect(card,
                m_loadingColor.withAlpha(0.18f * m_opacity), contentRadius);
        }
        drawIconOverlays(ren, card, contentRadius);
        const nxui::Rect logoArea{card.x + 12.f * s,
                                  card.y + card.height * 0.58f,
                                  card.width * 0.58f,
                                  card.height * 0.32f};
        if (m_wideGameLogo && m_wideGameLogo->valid()) {
            const float aspect = static_cast<float>(m_wideGameLogo->width()) /
                std::max(1.f, static_cast<float>(m_wideGameLogo->height()));
            nxui::Rect logoRect = logoArea;
            if (aspect > logoArea.width / logoArea.height) {
                logoRect.height = logoArea.width / aspect;
                logoRect.y += (logoArea.height - logoRect.height) * 0.5f;
            } else {
                logoRect.width = logoArea.height * aspect;
            }
            ren.drawTexture(m_wideGameLogo, logoRect,
                            nxui::Color::white().withAlpha(0.98f * m_opacity));
        } else if (m_font && !m_title.empty()
                   && !(m_wideGameHero && m_wideGameHero->valid())
                   && !(m_tex && m_tex->valid())) {
            // Title fallback only on empty wide cards — never overlay hero/icon.
            const auto measured = cachedFontMeasure(m_font, m_title);
            float textScale = 0.68f * s;
            if (measured.x > 0.f)
                textScale = std::min(textScale, logoArea.width / measured.x);
            ren.drawText(m_title,
                {logoArea.x, logoArea.y + (logoArea.height - measured.y * textScale) * 0.5f},
                m_font, nxui::Color::white().withAlpha(0.96f * m_opacity),
                textScale);
        }
        return;
    }

    if ((!m_tex || !m_tex->valid()) && m_wiiuTile
        && m_entryKind == GridEntryKind::Application) {
        // Wii U loading / missing icon. While loading, a clean pearl-blue
        // recess with a calm spinner replaces the old shimmer band; only after
        // the timeout falls back to the blue GamePad placeholder.
        const float side = std::min(r.width, r.height);
        const float focusF = std::clamp(m_focusGlow.value(), 0.f, 1.f);
        const float baseInset = std::clamp(side * 0.052f, 6.f, 12.f);
        const float activeInset = std::clamp(side * 0.090f, 6.f, 22.f);
        const float insetX = baseInset + (activeInset - baseInset) * focusF;
        // Nintendo's Wii U icon guide clips the bottom 22 of 128 icon pixels
        // (about 17%) while Start shows.
        const float barH = std::clamp(side * 0.172f, 18.f, 40.f);
        const float pRaw = std::clamp(m_promptReveal, 0.f, 1.f);
        const float pSmooth = pRaw * pRaw * (3.f - 2.f * pRaw);
        const float gap = std::clamp(side * 0.022f, 2.f, 5.f);
        const float fullBottom = std::max(activeInset, barH + gap);
        const float bottomInset = insetX
            + (fullBottom - insetX) * focusF * pSmooth;
        const nxui::Rect artRect{r.x + insetX, r.y + insetX,
                                 std::max(1.f, r.width - 2.f * insetX),
                                 std::max(1.f, r.height - insetX - bottomInset)};
        // Nintendo's Wii U icon mask uses 5-20 px corners on a 128 px icon
        // (about 4-15.6%); keep the art corner inside that range.
        const float artRad = std::min(
            std::max(4.f, rad - insetX * 0.85f), side * 0.15f);
        if (m_skeletonT < 1.6f) {
            const float pulse = 0.5f + 0.5f * std::sin(m_suspendPulse * 1.7f);
            if (!m_scrollLowDetail) {
                ren.drawRoundedRect(artRect,
                    nxui::Color(0.80f, 0.87f, 0.95f, 0.94f * m_opacity), artRad);
                ren.drawGradientRect({artRect.x + 1.2f, artRect.y + 1.2f,
                    std::max(0.f, artRect.width - 2.4f),
                    std::max(0.f, artRect.height * 0.46f)},
                    nxui::Color(0.95f, 0.98f, 1.f,
                                (0.46f + 0.10f * pulse) * m_opacity),
                    nxui::Color(0.84f, 0.90f, 0.97f,
                                (0.08f + 0.04f * pulse) * m_opacity));
                const nxui::Vec2 c{artRect.center().x, artRect.center().y};
                const float radius = std::max(5.f, side * 0.10f);
                const float base = m_suspendPulse * 2.4f;
                constexpr int kSeg = 12;
                for (int k = 0; k < kSeg; ++k) {
                    const float a0 = base + static_cast<float>(k) *
                        6.2831853f / static_cast<float>(kSeg);
                    const float a1 = a0 + 6.2831853f /
                        static_cast<float>(kSeg) * 0.66f;
                    const float w = static_cast<float>(k + 1) /
                        static_cast<float>(kSeg);
                    ren.drawLine(
                        {c.x + std::cos(a0) * radius,
                         c.y + std::sin(a0) * radius},
                        {c.x + std::cos(a1) * radius,
                         c.y + std::sin(a1) * radius},
                        nxui::Color(1.f, 1.f, 1.f,
                                    (0.16f + 0.74f * w) * m_opacity),
                        std::max(1.4f, side * 0.026f));
                }
                if (focusF < 0.02f) {
                    ren.drawRoundedRectOutline(artRect.shrunk(0.55f),
                        nxui::Color(0.f, 0.f, 0.f, 0.16f * m_opacity),
                        std::max(0.f, artRad - 0.55f), 1.0f);
                }
            } else {
                ren.drawRoundedRect(artRect,
                    nxui::Color(0.80f, 0.87f, 0.95f, 0.92f * m_opacity), artRad);
            }
            return;
        }
        // Default Wii U app icon for titles with no icon texture: a glossy
        // blue tile with the white GamePad mark, sitting in the white frame.
        ren.drawRoundedRect(artRect,
            nxui::Color(0.05f, 0.39f, 0.76f, 0.98f * m_opacity), artRad);
        ren.drawGradientRect({artRect.x + 1.5f, artRect.y + 1.5f,
                              std::max(0.f, artRect.width - 3.f),
                              std::max(0.f, artRect.height * 0.46f)},
            nxui::Color(0.30f, 0.71f, 0.96f, 0.88f * m_opacity),
            nxui::Color(0.06f, 0.43f, 0.80f, 0.10f * m_opacity));
        const float gw = artRect.width * 0.58f;
        const float gh = gw * 0.48f;
        const nxui::Rect pad{artRect.x + (artRect.width - gw) * 0.5f,
                             artRect.y + artRect.height * 0.28f, gw, gh};
        ren.drawRoundedRect(pad,
            nxui::Color(1.f, 1.f, 1.f, 0.96f * m_opacity),
            std::max(3.f, gh * 0.30f));
        const nxui::Rect screen{pad.x + gw * 0.12f, pad.y + gh * 0.14f,
                                gw * 0.76f, gh * 0.54f};
        ren.drawRoundedRect(screen,
            nxui::Color(0.05f, 0.39f, 0.76f, 0.96f * m_opacity),
            std::max(2.f, gh * 0.12f));
        if (m_font && !m_title.empty()) {
            char initial = m_title[0];
            if (initial >= 'a' && initial <= 'z') initial -= 'a' - 'A';
            const std::string letter(1, initial);
            const nxui::Vec2 lm = m_font->measure(letter);
            const float sc = gh * 0.40f / std::max(1.f, lm.y);
            ren.drawText(letter,
                {screen.x + (screen.width - lm.x * sc) * 0.5f,
                 screen.y + (screen.height - lm.y * sc) * 0.5f},
                m_font, nxui::Color(1.f, 1.f, 1.f, 0.97f * m_opacity), sc);
        }
        if (focusF < 0.02f) {
            ren.drawRoundedRectOutline(artRect.shrunk(0.6f),
                nxui::Color(0.f, 0.f, 0.f, 0.18f * m_opacity),
                std::max(0.f, artRad - 0.6f), 1.0f);
        }
        return;
    }

    if (!m_tex || !m_tex->valid()) {
        if (m_titleId == 0)
            return;

        const nxui::Vec2 center{r.x + r.width * 0.5f, r.y + r.height * 0.5f};
        const float outerRadius = std::clamp(std::min(r.width, r.height) * 0.105f,
                                             8.f, 16.f) * s;
        const float innerRadius = outerRadius * 0.48f;
        constexpr int kSpokes = 10;
        constexpr float kStep = 6.28318530718f / (float)kSpokes;
        const float angleBase = m_suspendPulse * 2.8f;
        for (int i = 0; i < kSpokes; ++i) {
            const float angle = angleBase + kStep * (float)i;
            const float weight = 1.f - (float)i / (float)kSpokes;
            const nxui::Color color = m_loadingColor.withAlpha(
                (0.14f + 0.72f * weight) * m_opacity);
            ren.drawLine(
                {center.x + std::cos(angle) * innerRadius,
                 center.y + std::sin(angle) * innerRadius},
                {center.x + std::cos(angle) * outerRadius,
                 center.y + std::sin(angle) * outerRadius},
                color,
                std::max(1.f, (2.4f - 0.9f * ((float)i / (float)kSpokes)) * s));
        }
        return;
    }

    float inset = (m_artworkFullBleed || m_artworkSquash) ? 0.f : 8.f * s;
    nxui::Rect texRect = r.shrunk(inset);
    // Contain-fit: square icons stay square inside tall Poster tiles instead
    // of stretching to fill the 2:3 cell. Full-bleed All Apps tiles skip this
    // and cover-crop below, so no glass rim can show around the artwork.
    if (!m_artworkFullBleed && !m_artworkSquash
        && m_tex->width() > 0 && m_tex->height() > 0
        && texRect.width > 0.f && texRect.height > 0.f) {
        const float texAspect = (float)m_tex->width() / (float)m_tex->height();
        const float boxAspect = texRect.width / texRect.height;
        if (texAspect > boxAspect) {
            const float h = texRect.width / texAspect;
            texRect.y += (texRect.height - h) * 0.5f;
            texRect.height = h;
        } else if (texAspect < boxAspect) {
            const float w = texRect.height * texAspect;
            texRect.x += (texRect.width - w) * 0.5f;
            texRect.width = w;
        }
    }
    nxui::Color iconTint = nxui::Color::white().withAlpha(m_opacity);
    if (m_wiiuTile) {
        // Wii U HOME app icon: art fills a clean recessed window inside the
        // white tile. Corners are concentric with the outer tile so the border
        // stays an even width on every side.
        const float side = std::min(r.width, r.height);
        const float focusF = std::clamp(m_focusGlow.value(), 0.f, 1.f);
        const float baseInset = std::clamp(side * 0.052f, 6.f, 12.f);
        const float activeInset = std::clamp(side * 0.090f, 6.f, 22.f);
        const float insetX = baseInset + (activeInset - baseInset) * focusF;
        // Nintendo's Wii U icon guide clips the bottom 22 of 128 icon pixels
        // (about 17%) while Start shows.
        const float barH = std::clamp(side * 0.172f, 18.f, 40.f);
        const float pRaw = std::clamp(m_promptReveal, 0.f, 1.f);
        const float pSmooth = pRaw * pRaw * (3.f - 2.f * pRaw);
        const float gap = std::clamp(side * 0.022f, 2.f, 5.f);
        const float fullBottom = std::max(activeInset, barH + gap);
        const float bottomInset = insetX
            + (fullBottom - insetX) * focusF * pSmooth;
        const nxui::Rect artRect{r.x + insetX, r.y + insetX,
                                 std::max(1.f, r.width - 2.f * insetX),
                                 std::max(1.f, r.height - insetX - bottomInset)};
        // Nintendo's Wii U icon mask uses 5-20 px corners on a 128 px icon
        // (about 4-15.6%); keep the art corner inside that range.
        const float artRad = std::min(
            std::max(4.f, rad - insetX * 0.85f), side * 0.15f);
        const float reveal = m_hadArtTexture
            ? std::clamp(m_artReveal, 0.f, 1.f) : 0.f;
        const float easedReveal = reveal * reveal * (3.f - 2.f * reveal);
        const nxui::Color artTint = nxui::Color::white().withAlpha(
            m_opacity * (m_scrollLowDetail ? 1.f : easedReveal));
        // Soft contact line under the art edge, then crisp art. Hidden while
        // selected so no dark line crosses the aqua border.
        if (!m_scrollLowDetail && focusF < 0.02f) {
            ren.drawRoundedRectOutline(artRect.expanded(0.7f),
                nxui::Color(0.16f, 0.21f, 0.27f, 0.24f * m_opacity),
                artRad + 0.7f, 1.2f);
        }
        if (easedReveal > 0.001f || m_scrollLowDetail) {
            ren.drawTextureSubRounded(m_tex,
                centeredCoverSource(*m_tex, artRect), artRect, artRad, artTint);
        }
        if (!m_scrollLowDetail && m_opacity > 0.01f) {
            drawIconOverlays(ren, artRect, artRad);
            if (focusF < 0.02f) {
                ren.drawRoundedRect({artRect.x + 1.5f, artRect.y + 1.2f,
                                     std::max(0.f, artRect.width - 3.f),
                                     std::max(0.f, artRect.height * 0.30f)},
                    nxui::Color(1.f, 1.f, 1.f, 0.10f * m_opacity),
                    std::max(2.f, artRad - 1.5f));
                ren.drawRoundedRectOutline(artRect.shrunk(0.55f),
                    nxui::Color(0.f, 0.f, 0.f, 0.16f * m_opacity),
                    std::max(0.f, artRad - 0.55f), 1.0f);
            }
        }
        return;
    }
    if (m_wiiChannel) {
        // Wii channel: wide art sits in the clean white rounded frame with a
        // small even inset and no extra outline or heavy gloss over it.
        const float side = std::min(r.width, r.height);
        const float artInset = std::clamp(side * 0.028f, 3.2f, 6.f);
        const nxui::Rect artRect = r.shrunk(artInset);
        const float artRad = std::max(3.f, rad - artInset);
        ren.drawTextureSubRounded(m_tex, centeredCoverSource(*m_tex, artRect),
                                  artRect, artRad, iconTint);
        if (!m_scrollLowDetail && m_opacity > 0.01f) {
            ren.drawRoundedRect({artRect.x + 1.5f, artRect.y + 1.5f,
                                 std::max(0.f, artRect.width - 3.f),
                                 std::max(0.f, artRect.height * 0.32f)},
                nxui::Color(1.f, 1.f, 1.f, 0.07f * m_opacity),
                std::max(2.f, artRad - 1.5f));
        }
        return;
    }
    // The rounded edge is a fragment-shader mask on the same single quad the
    // square fallback used: one distance test per pixel, no extra geometry,
    // no extra draw. So the motion tier keeps the tile's real silhouette
    // instead of turning the row into a sheet of square film-strip cards.
    if (m_artworkSquash) {
        // Full source into the narrowed card: vertical size is kept and the
        // width is compressed, exactly the projection of a turned cover.
        ren.drawTextureRounded(m_tex, texRect, rad, iconTint);
        drawIconOverlays(ren, texRect, rad);
    } else if (m_artworkFullBleed) {
        ren.drawTextureSubRounded(m_tex, centeredCoverSource(*m_tex, texRect),
                                  texRect, rad, iconTint);
        drawIconOverlays(ren, texRect, rad);
        if (m_switchTile && m_opacity > 0.01f
            && !m_lowDetail && !m_scrollLowDetail) {
            // Thin edge light so the icon reads as one clean Switch tile even
            // when its art is dark.
            ren.drawRoundedRectOutline(texRect.shrunk(0.75f),
                nxui::Color(1.f, 1.f, 1.f, 0.14f * m_opacity),
                std::max(0.f, rad - 0.75f), 1.2f);
        }
    } else {
        ren.drawTextureRounded(m_tex, texRect, rad - 3.f, iconTint);
        drawIconOverlays(ren, texRect, std::max(0.f, rad - 3.f));
    }
}
