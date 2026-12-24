#pragma once
#include <nxui/widgets/Background.hpp>
#include "BackgroundPatternPass.hpp"
#include "BackgroundSpriteAtlas.hpp"
#include <nxui/core/GpuDevice.hpp>
#include <nxui/core/Renderer.hpp>
#include <nxui/core/Texture.hpp>
#include <nxui/core/Types.hpp>
#include <ui/GradientStyle.hpp>
#include <array>
#include <chrono>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <utility>
#include <vector>


class WaraWaraBackground : public nxui::Background {
public:
    enum class Layout {
        Floating,
        Grid,
    };

    enum class ShapeSet {
        Mixed,
        Circle,
        Triangle,
        Square,
        Diamond,
        Hexagon,
    };

    enum class Symmetry {
        None,
        MirrorHorizontal,
        MirrorVertical,
        Quad,
    };

    struct Config {
        Layout layout = Layout::Floating;
        ShapeSet shapeSet = ShapeSet::Mixed;
        Symmetry symmetry = Symmetry::None;
        int shapeCount = 30;
        int gridColumns = 14;
        int gridRows = 8;
        float spacingX = 88.f;
        float spacingY = 88.f;
        float sizeMin = 14.f;
        float sizeMax = 54.f;
        float speedMin = 6.f;
        float speedMax = 28.f;
        float wobble = 16.f;
        float opacity = 1.f;
        float rotationSpeed = 0.5f;
        bool fixedOrientation = false;
        float orientationDegrees = 0.f;
        float cornerRoundness = 0.f;
        float imageOpacity = 0.f;
        bool imageCover = true;
        float imageFocusX = 0.5f;
        float imageFocusY = 0.5f;
    };

    WaraWaraBackground();
    ~WaraWaraBackground();

    void setConfig(const Config& config);
    const Config& config() const { return m_config; }

    bool loadImage(nxui::GpuDevice& gpu, nxui::Renderer& ren, const std::string& path);
    void clearImage();
    // Re-read the theme still image after a wallpaper released its GPU slot.
    bool restoreImage(nxui::GpuDevice& gpu, nxui::Renderer& ren);

    // Animated / video wallpaper. Plays over the theme image and falls back to
    // it when cleared or when the file cannot be decoded.
    bool loadAnimatedWallpaper(nxui::GpuDevice& gpu, nxui::Renderer& ren,
                               const std::string& path, int fps);
    void clearAnimatedWallpaper();
    bool hasAnimatedWallpaper() const;
    /// GPU bytes held by the theme image and every uploaded wallpaper frame.
    std::size_t gpuBytes() const;

    void setMotionPaused(bool paused) { m_motionPaused = paused; }
    bool motionPaused() const { return m_motionPaused; }

    // Slow horizontal pan of the wallpaper/hero art. speedPercent 1..100 maps to
    // one left-right pass every ~75s down to ~12s.
    void setDrift(bool enabled, int speedPercent);
    bool driftEnabled() const { return m_driftEnabled; }

    // User setting: false drops the drifting shapes while keeping the gradient
    // and the wallpaper.
    void setShapesEnabled(bool enabled);
    bool shapesEnabled() const { return m_shapesEnabled; }

    // Animated background gradient. The field and key light keep updating. The
    // pattern and specks keep moving during carousel/page motion, with the
    // low-res pattern target refreshing at 10 Hz instead of the idle 15 Hz;
    // overlay scrolling holds both clocks and the matching target. Sweep is the
    // XMB-style silk wave over a deep graded field; the other styles are hoops,
    // dots, curves, beams, splotches and a spiral. colorCount picks how many
    // leading colours are used (1 = solid). Disabled returns to the theme's
    // static gradient.
    void setGradientAnimation(
        bool enabled,
        const std::array<nxui::Color, switchu::ui::kGradientColorSlots>& colors,
        int colorCount,
        switchu::ui::GradientStyle style);
    // Tuning for the selected style only. Speed scales the geometry clock
    // (25..200%), intensity scales the pattern light above the graded field
    // (0..150%), scale changes the feature size (50..200%), detail changes
    // how much fine structure the mode draws (25..175%), closeness packs
    // features closer together (25..200%) and variation controls how irregular
    // the mode looks (0..200%). 100 keeps each style's tuned defaults; every
    // value is clamped here.
    void setGradientStyleTuning(const switchu::ui::GradientStyleTuning& tuning);
    // Main backdrop colour for the background. Auto (disabled) uses Gradient
    // color 1. When active it is drawn above the accent field and below the
    // moving pattern, so it stays static. `mixPct` is 0..100; 100 leaves it as
    // the whole background, lower blends the accent field over it.
    void setGradientBase(bool enabled, const nxui::Color& color, int mixPct);
    // Soft-focus motes with layered halos, a near-white core, gentle parallax
    // and the occasional four-point sparkle. Amount is a density percentage,
    // speed is a travel-rate percentage, sizePct globally scales every mote
    // (25..200%) and direction is 0 Up, 1 Down, 2 Left, 3 Right, 4 Random
    // (sideways-biased, never straight vertical). The two random flags control
    // size and glow variation independently; sizePct still applies when the
    // size randomizer is off.
    void setGradientSpecks(bool enabled, int amount = 35, int speed = 35,
                           int direction = 0, bool randomSize = true,
                           bool randomGlow = true, int sizePct = 100);
    bool gradientAnimationEnabled() const { return m_gradientAnimated; }
    // A full-screen per-game hero is about to cover the wallpaper. Pause the
    // shape animation and skip drawing the shapes; the wallpaper and gradient
    // stay for the 6% of the hero's translucent blend. This is presentation
    // state, not a user preference.
    void setHeroCover(bool covered) { m_heroCover = covered; }
    bool heroCover() const { return m_heroCover; }
    // Estimated relative luminance (0..1) of what the background stack paints,
    // or -1 when no estimate exists. Chrome text goes white over a dark one.
    float backdropLuminance() const;
    // Switch HOME layout: flat light-grey walls with faint pinstripes, no
    // wallpaper, gradient, shapes or specks.
    void setSwitchHomeMode(bool enabled) { m_switchHomeMode = enabled; }
    bool switchHomeMode() const { return m_switchHomeMode; }
    // Wii U HOME: pale patterned backdrop with no wallpaper or shapes.
    void setWiiUHomeMode(bool enabled) { m_wiiuHomeMode = enabled; }
    bool wiiUHomeMode() const { return m_wiiuHomeMode; }
    // Wii HOME: pale blue-white glossy wave backdrop, no wallpaper or shapes.
    void setWiiHomeMode(bool enabled) { m_wiiHomeMode = enabled; }
    bool wiiHomeMode() const { return m_wiiHomeMode; }
    // Motion LOD for any scrolling surface: keep the shape bodies (rounded
    // squares drop to a quad after sustained motion), skip the translucent
    // highlight and edge passes, skip wallpaper blur taps after sustained
    // motion, and draw every speck with its exact resting atlas look. The blur
    // returns at rest. The pattern/speck clocks are governed by
    // setCarouselActive so overlay scrolls can hold them.
    void setScrollActive(bool active) { m_scrollActive = active; }
    bool scrollActive() const { return m_scrollActive; }
    // True only for the HOME carousel/line itself. Its motion keeps the
    // gradient and dust animating (the pattern target refreshes at 10 Hz), so
    // the field never freezes under a moving row. Overlay scrolling leaves
    // this false and holds the field behind the panel.
    void setCarouselActive(bool active) { m_carouselActive = active; }
    // True once motion has lasted long enough to be a real scroll rather than a
    // single edge-bump frame. Blur/corner LOD uses this latch so a brief bump
    // cannot visibly snap the still background and snap it back.
    bool scrollLodActive() const { return m_scrollLodLatched; }
    // Wallpaper grading. Blur is a cheap multi-tap soften, saturation is a
    // neutral veil below 100%, and tint lays a theme colour over the artwork.
    // Sharpness, vibrance and noise are baked into the still image on the CPU
    // (the flat renderer has no colour matrix), so they need no per-frame draw.
    void setTreatment(int blurPx, int saturationPct, int tintPct,
                      int sharpnessPct, int vibrancePct, int noisePct,
                      const nxui::Color& tint);

    /// Shapes (+ optional theme image) without the opaque gradient fill —
    /// for compositing over blurred letterbox regions.
    void renderLetterboxOverlay(nxui::Renderer& ren, float opacityMul = 1.f);

    /// Full wallpaper stack (gradient + image + shapes) shifted by dy —
    /// used as the Lock curtain plane so Theme Shop art slides with unlock.
    /// Optional uniform scale around screen center (Lock Zoom transition).
    void renderShifted(nxui::Renderer& ren, float dy, float opacityMul = 1.f,
                       float scale = 1.f);

    void regenerate(int count = 50) override;

protected:
    void onUpdate(float dt) override;
    void onRender(nxui::Renderer& ren) override;

private:
    enum ShapeType { Circle, Triangle, Square, Diamond, Hexagon, ShapeCount };

    struct Shape {
        ShapeType type;
        nxui::Vec2  pos;
        float size;
        float speed;
        float phase;
        float wobble;
        float rotation;
        float rotSpeed;
        nxui::Color color;
        float glassAlpha;
    };

    ShapeType pickShapeType() const;
    const nxui::Texture* activeWallpaperTexture() const;
    // True when a full-bleed wallpaper/cover image hides the gradient fill.
    bool backgroundCoversGradient() const;
    // Mean brightness of the still wallpaper image, -1 when unknown.
    float m_wallpaperLuma = -1.f;
    // True when drawWallpaper will actually put pixels on screen. A theme still
    // image can exist while imageOpacity keeps it invisible; that must not force
    // the animated gradient into its 55% wallpaper-tint mode.
    bool wallpaperVisible() const;
    // True when the user or theme supplied a background that must replace the
    // default Wii U / Wii HOME wall: a loaded wallpaper (GIF, video or image),
    // a theme background image path, or the animated gradient shader.
    bool hasCustomBackground() const;
    // Cycles the harmonised palette. `offset` lets the moving pattern skip a
    // colour the main backdrop owns (Auto) so it does not travel with it.
    nxui::Color gradientColorAt(float t, int offset = 0) const;
    // Rebuilds the accent palette after either the palette or the main-backdrop
    // setting changes. An explicit main colour copies the accents unchanged;
    // Auto harmonises them around Gradient color 1.
    void rebuildGradientPalette();
    void drawGradientVignette(nxui::Renderer& ren, float alpha) const;
    void drawGradientSpecks(nxui::Renderer& ren, float alpha,
                            float width, float height) const;
    void drawBackgroundGradient(nxui::Renderer& ren, float alpha) const;
    void drawWallpaper(nxui::Renderer& ren, float opacityScale) const;
    void drawHeroCoverBase(nxui::Renderer& ren) const;
    nxui::Rect backgroundImageRect() const;
    void drawShapeWithSymmetry(nxui::Renderer& ren, const Shape& s) const;
    void drawGlassShape(nxui::Renderer& ren, const Shape& s) const;
    // cs/sn are the shape's rotation, hoisted because the body, highlight and
    // edge layers all share it.
    void drawRoundedShape(nxui::Renderer& ren, const Shape& s, const nxui::Color& c,
                          float cs, float sn) const;
    // Rounded-square outline in unit space. The arc centres/radii scale
    // linearly with shape size, so this only needs rebuilding when the theme's
    // corner roundness changes.
    static constexpr int kRoundedUnitCapacity = 16;
    mutable BackgroundSpriteAtlas m_spriteAtlas;
    mutable std::array<nxui::Vec2, kRoundedUnitCapacity> m_roundedUnitPoints{};
    mutable int m_roundedUnitCount = 0;
    mutable float m_roundedUnitRoundness = -1.f;

    Config m_config;
    std::vector<Shape> m_shapes;
    // Scratch buffers for renderShifted: the lock transition runs every frame
    // and should not allocate two vectors each time.
    std::vector<nxui::Vec2> m_savedShapePos;
    std::vector<float> m_savedShapeSize;
    nxui::Texture m_backgroundImage;
    // Path kept while a wallpaper owns the slot so the image can be restored.
    std::string m_imagePath;
    std::unique_ptr<class AnimatedWallpaper> m_animWallpaper;
    float m_time = 0.f;
    // Ambient clock for the Wii and Wii U HOME walls. Runs even when the
    // drifting shape field is off, so those backdrops stay alive on their own.
    float m_wiiAmbientTime = 0.f;
    bool m_driftEnabled = false;
    int  m_driftSpeed = 35;
    bool m_gradientAnimated = false;
    float m_gradientPhase = 0.f;
    // The specks each advance at their own rate, so wrapping one shared phase
    // teleported every mote by a different fraction. Keep this clock unwrapped
    // in double precision instead. It advances during carousel motion and holds
    // while an overlay scrolls, resuming from the same value so nothing snaps.
    double m_gradientSpeckPhase = 0.0;
    bool m_gradientSpecks = false;
    int m_gradientSpeckAmount = 35;
    int m_gradientSpeckSpeed = 35;
    int m_gradientSpeckSize = 100;
    int m_gradientSpeckDirection = 0;
    bool m_gradientSpeckRandomSize = true;
    bool m_gradientSpeckRandomGlow = true;
    int m_gradientColorCount = 2;
    bool m_gradientBaseEnabled = false;
    nxui::Color m_gradientBaseColor {0.32f, 0.55f, 0.95f, 1.f};
    int m_gradientBaseMix = 45;
    switchu::ui::GradientStyle m_gradientStyle = switchu::ui::GradientStyle::Sweep;
    int m_gradientStyleSpeed = 100;
    int m_gradientStyleIntensity = 100;
    int m_gradientStyleScale = 100;
    int m_gradientStyleDetail = 100;
    int m_gradientStyleCloseness = 100;
    int m_gradientStyleVariation = 100;
    std::array<nxui::Color, switchu::ui::kGradientColorSlots> m_gradientColors {{
        {0.32f, 0.55f, 0.95f, 1.f},
        {0.62f, 0.45f, 0.92f, 1.f},
        {0.93f, 0.45f, 0.72f, 1.f},
        {0.95f, 0.52f, 0.24f, 1.f},
        {0.65f, 0.85f, 0.30f, 1.f},
    }};
    // Auto only: palette colours pulled toward Gradient color 1 and a deep
    // console-blue veil, so five unrelated picks read as one family. An
    // explicit main colour leaves these accents untouched; the main colour is
    // painted above the field and below the moving pattern.
    std::array<nxui::Color, switchu::ui::kGradientColorSlots> m_gradientHarmonizedColors
        = m_gradientColors;
    // Radians; one full sine cycle is one left-right pass.
    float m_driftPhase = 0.f;
    bool m_motionPaused = false;
    bool m_heroCover = false;
    bool m_switchHomeMode = false;
    bool m_wiiuHomeMode = false;
    bool m_wiiHomeMode = false;
    // Overlay scrolling holds the animated field; HOME carousel motion keeps
    // it live. LOD (blur/shapes) still uses scrollActive for both.
    bool fieldHoldActive() const { return m_scrollActive && !m_carouselActive; }
    bool m_scrollActive = false;
    bool m_carouselActive = false;
    bool m_scrollLodLatched = false;
    float m_scrollMotionSec = 0.f;
    float m_scrollLodHoldSec = 0.f;
    // Owns the low-resolution pattern target, freshness window and cache.
    mutable BackgroundPatternPass m_patternPass;
    // One vertical grade for the static, single-colour and animated fields:
    // top lighter than bottom, so every mode shares the same light direction.
    void drawDepthField(nxui::Renderer& ren, const nxui::Color& topColor,
                        const nxui::Color& bottomColor, float depth,
                        float alpha) const;
    int  m_treatmentBlur = 0;
    int  m_treatmentSaturation = 100;
    int  m_treatmentTint = 0;
    int  m_treatmentSharpness = 0;
    int  m_treatmentVibrance = 0;
    int  m_treatmentNoise = 0;
    nxui::Color m_treatmentTintColor {0.f, 0.f, 0.f, 1.f};

    bool treatmentActive() const {
        return m_treatmentSharpness > 0 || m_treatmentVibrance > 0 ||
               m_treatmentNoise > 0;
    }
    bool loadSourcePixels(const std::string& path);
    bool bakeTreatment();
    struct TreatResult {
        std::vector<std::uint8_t> rgba;
        int w = 0;
        int h = 0;
        std::uint64_t generation = 0;
    };
    // Source pixels are kept while a bake treatment is active so slider drags
    // do not re-read and re-decode the wallpaper on the render thread. They are
    // released after a quiet spell and reloaded when a slider changes again.
    std::vector<std::uint8_t> m_sourceRgba;
    int m_sourceW = 0;
    int m_sourceH = 0;
    float m_sourceIdleSec = 0.f;
    bool m_treatDirty = false;
    std::future<TreatResult> m_treatFuture;
    bool m_treatInFlight = false;
    std::uint64_t m_treatGeneration = 0;
    nxui::GpuDevice* m_gpu = nullptr;
    nxui::Renderer* m_ren = nullptr;
    std::chrono::steady_clock::time_point m_lastTreat{};
    bool m_shapesEnabled = true;
};

