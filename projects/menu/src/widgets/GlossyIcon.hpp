#pragma once
#include <nxui/widgets/GlassWidget.hpp>
#include <nxui/core/Texture.hpp>
#include <nxui/core/Animation.hpp>
#include <nxui/Theme.hpp>
#include "core/GridModel.hpp"
#include "widgets/FolderStyleDraw.hpp"
#include "sidebar/SidebarAnimation.hpp"
#include <array>
#include <string>
#include <memory>
#include <vector>
#include <algorithm>
#include <future>

namespace nxui { class Font; class ThreadPool; }
struct WidgetGifDecodeState;



class GlossyIcon : public nxui::GlassWidget {
public:
    GlossyIcon();
    ~GlossyIcon() override;

    void setTitle(const std::string& t) {
        if (t == m_title) return;
        m_title = t;
        m_titleOverlayValid = false;
    }
    const std::string& title() const    { return m_title; }

    void setTexture(nxui::Texture* tex) {
        const bool hadValid = m_tex && m_tex->valid();
        const bool hasValid = tex && tex->valid();
        m_tex = tex;
        // New artwork eases in over the clean placeholder instead of popping.
        if (!hadValid && hasValid) {
            m_hadArtTexture = true;
            m_artReveal = 0.f;
        } else if (!hasValid) {
            m_hadArtTexture = false;
            m_artReveal = 0.f;
        }
        // The texture object can keep its address while its image is replaced
        // (fresh-texture move-assign). Mark the cached frosted strip dirty so
        // the next Start prompt capture reads the new pixels.
        m_promptBlurDirty = true;
    }
    nxui::Texture* texture() const      { return m_tex; }

    // Single-row only: tall 2:3 frame (apps with poster art, or folders when
    // posters are enabled). Grid view ignores this.
    void setPosterFrame(bool enabled) { m_posterFrame = enabled; }
    bool usesPosterFrame() const { return m_posterFrame; }

    // HOME app tiles only: draw the tile as a Switch game cartridge. Ignored
    // for poster frames, list rows and non-app entries.
    void setCartridgeStyle(bool enabled) { m_cartridge = enabled; }
    bool usesCartridgeStyle() const { return m_cartridge; }
    // True when the tile face really draws as a cartridge (not poster/list).
    bool isCartridgeFace() const;
    // Carved-out cartridge rect inside a tile rect, and its shell radius.
    nxui::Rect cartridgeFaceRect(const nxui::Rect& r) const;
    float cartridgeFaceRadius(const nxui::Rect& r) const;

    // Shape of this tile's icon face. Width / height; 1 = square.
    void setAspectRatio(float ratio) {
        m_aspectRatio = std::clamp(ratio, 0.2f, 4.f);
    }
    float aspectRatio() const { return m_aspectRatio; }

    void setGameCardTexture(nxui::Texture* tex) { m_gameCardTex = tex; }
    nxui::Texture* gameCardTexture() const      { return m_gameCardTex; }

    void setTitleId(uint64_t id) {
        if (id == m_titleId) return;
        m_titleId = id;
        m_playtimeSourceValid = false;
    }
    uint64_t titleId() const      { return m_titleId; }

    void setSuspended(bool s)     { m_suspended = s; }
    bool isSuspended() const      { return m_suspended; }
    void setMotionPaused(bool paused) { m_motionPaused = paused; }
    // Motion-only LOD: while the carousel crosses tiles quickly they skip their
    // captions, rim detail and outer shadow layers. The focus glint still
    // sweeps across the focused tile, so a moving row keeps its light. The art
    // keeps its rounded silhouette; resting frames restore the rest.
    void setScrollLowDetail(bool low) { m_scrollLowDetail = low; }
    // Suppresses the Start prompt through its tween while the row is moving,
    // without dropping the tile to the full scroll detail tier (Flow/Fan).
    void setPromptSuppressed(bool suppressed) { m_promptSuppressed = suppressed; }
    // Grid renderers set this on the tile they are drawing as focused, so the
    // prompt still appears if the app focus and grid focus ever disagree.
    void setRenderFocusHint(bool focused) { m_renderFocusHint = focused; }
    // Slide-only LOD: the outgoing page keeps its artwork over a flat fill, so
    // a page change draws one page's worth of tile geometry. Cleared the frame
    // the slide settles. Distinct from setScrollLowDetail, which also applies
    // to the incoming page (and skips its captions/shine).
    void setSlideFlatFace(bool flat) { setFlatFaceOnly(flat); }
    // Drop shadow under the tile: offset in px, strength 0-1.
    void setShadow(float offsetY, float alpha) {
        m_shadowOffsetY = offsetY;
        m_shadowAlpha = alpha;
    }
    // Edge darkening drawn over the artwork, 0..1.
    void setVignette(float strength) {
        m_vignetteStrength = std::clamp(strength, 0.f, 1.f);
    }
    // Glass sheen + rim light drawn over the artwork, 0..1.
    void setHighlight(float strength) {
        m_highlightStrength = std::clamp(strength, 0.f, 1.f);
    }
    float m_shadowOffsetY = 6.f;
    float m_shadowAlpha = 0.20f;
    float m_vignetteStrength = 0.f;
    float m_highlightStrength = 0.f;
    bool motionPaused() const { return m_motionPaused; }

    void setIsGameCard(bool gc)     { m_isGameCard = gc; }
    bool isGameCard() const         { return m_isGameCard; }

    void setNotLaunchable(bool nl)  { m_notLaunchable = nl; }
    bool isNotLaunchable() const    { return m_notLaunchable; }
    void setLoadingColor(const nxui::Color& color) { m_loadingColor = color; }
    // Scales the bottom-right playtime badge for denser grids.
    void setPlaytimePillScale(float scale) {
        m_playtimePillScale = std::clamp(scale, 0.3f, 1.5f);
    }
    // All Apps shows playtime in the metadata strip instead of over the art.
    void setShowPlaytimeBadge(bool show) { m_showPlaytimeBadge = show; }
    // All Apps: draw the artwork edge-to-edge instead of inside an 8px glass rim.
    void setArtworkFullBleed(bool full) { m_artworkFullBleed = full; }
    // All Apps: caption the artwork with a small bottom-left title.
    void setTitleOverlay(bool show) { m_titleOverlay = show; }
    // HOME List: full-width row with square art and the title beside it.
    void setListRow(bool on) { m_listRow = on; }
    // Flow: the tile has been narrowed to show a cover turning away from the
    // focus; draw the face stretched into it instead of shrinking the art.
    void setArtworkSquash(bool on) { m_artworkSquash = on; }
    // Flow: true trapezoid turn. amount 0 is a flat cover, 1 shortens the
    // outer edge by the full turn depth. outerLeft picks which edge recedes.
    void setFlowTurn(float amount, bool outerLeft) {
        m_flowTurn = std::clamp(amount, 0.f, 1.f);
        m_flowTurnLeft = outerLeft;
    }
    // Fan: rotate this card around its centre. Games paint artwork across the
    // turn; folder and widget faces go through the renderer's scoped rotation
    // so their normal chrome, text and peeks turn with the card. The focused
    // card stays at 0 and keeps its full glass face and captions.
    void setFanTilt(float radians) { m_fanTilt = radians; }
    float fanTilt() const { return m_fanTilt; }
    bool artworkFullBleed() const { return m_artworkFullBleed; }
    // Flow already scales the focused cover through the row geometry; the
    // extra focus lift would double-scale it and pop over its neighbours.
    void setFocusLiftEnabled(bool on) {
        if (m_focusLiftEnabled == on) return;
        m_focusLiftEnabled = on;
        if (!on) m_focusScale.setImmediate(1.f);
    }
    // All Apps: thin inner edge so bright art does not merge with the backdrop.
    void setInnerHairline(bool show) { m_innerHairline = show; }
    // Switch HOME: square art-filled game tile with Switch-style corners.
    void setSwitchTile(bool on) { m_switchTile = on; }
    bool switchTile() const { return m_switchTile; }
    // Wii U HOME: glossy white rounded frame around inset art, flat Start strip.
    void setWiiUTile(bool on) { m_wiiuTile = on; }
    bool wiiUTile() const { return m_wiiuTile; }
    // Wii HOME: glossy white channel tile; wide SteamGridDB art fills the face.
    void setWiiChannel(bool on) { m_wiiChannel = on; }
    bool wiiChannel() const { return m_wiiChannel; }
    void setEntryKind(GridEntryKind kind) { m_entryKind = kind; }
    GridEntryKind entryKind() const { return m_entryKind; }
    void setFolderPreviewCount(int count) { m_folderPreviewCount = count; }
    void setFolderVisualSeed(std::uint32_t seed) { m_folderVisualSeed = seed; }
    void setFolderColorIndex(int index) { m_folderColorIndex = index; }
    void setFolderStyleIndex(int index) { m_folderStyleIndex = index; }
    void setFolderShowCover(bool show) { m_folderShowCover = show; }
    void setFolderCoverTexture(nxui::Texture* tex) { m_folderCover = tex; }
    nxui::Texture* folderCoverTexture() const { return m_folderCover; }
    void setFolderCoverTitleId(std::uint64_t id) { m_folderCoverTitleId = id; }
    void setFolderCoverIsPoster(bool isPoster) { m_folderCoverIsPoster = isPoster; }
    bool folderCoverIsPoster() const { return m_folderCoverIsPoster; }
    void setFolderPeekComposite(bool composite) { m_folderPeekComposite = composite; }
    bool folderPeekComposite() const { return m_folderPeekComposite; }
    void setFolderPeekTextures(const std::array<nxui::Texture*, switchu::folders::kFolderPeekMax>& peeks,
                               int count) {
        m_folderPeeks = peeks;
        m_folderPeekCount = std::clamp(count, 0, switchu::folders::kFolderPeekMax);
    }
    void setFolderPeekGrid(int columns, int rows) {
        m_folderPeekColumns = std::clamp(columns, 1, switchu::folders::kFolderPeekMaxColumns);
        m_folderPeekRows = std::clamp(rows, 1, switchu::folders::kFolderPeekMaxRows);
    }
    int folderPeekColumns() const { return m_folderPeekColumns; }
    int folderPeekRows() const { return m_folderPeekRows; }
    int folderPeekCount() const { return m_folderPeekCount; }
    void clearFolderPeeks() {
        m_folderPeeks.fill(nullptr);
        m_folderPeekCount = 0;
        m_folderPeekColumns = 2;
        m_folderPeekRows = 3;
    }
    void setThemeMode(nxui::ThemeMode mode) { m_themeMode = mode; }
    void setFont(nxui::Font* font) {
        if (font == m_font) return;
        m_font = font;
        m_playtimeMeasureValid = false;
        m_titleOverlayValid = false;
    }  // folder tiles carry their name
    // Focused game prompt: button glyph font and the button glyph to show.
    void setStartHint(nxui::Font* font, std::string glyph) {
        m_hintFont = font;
        m_startGlyph = std::move(glyph);
    }
    void setWidgetData(switchu::widgets::WidgetType type, int columns, int rows,
                       std::string primary, std::string secondary,
                       const std::string& assetPath,
                       nxui::GpuDevice* gpu, nxui::Renderer* renderer,
                       bool deferAssetLoad = false);
    bool hasWidgetImageAsset() const { return !m_widgetAssetPath.empty(); }
    const std::string& widgetImageAssetPath() const { return m_widgetAssetPath; }
    bool isWidgetImageAssetLoaded() const;
    bool widgetImageAssetLoadAttempted() const { return m_widgetAssetLoadAttempted; }
    bool loadWidgetImageAsset(nxui::GpuDevice& gpu, nxui::Renderer& renderer);
    bool startWidgetImageAssetLoad(nxui::ThreadPool& threadPool,
                                   nxui::GpuDevice& gpu,
                                   nxui::Renderer& renderer);
    bool pollWidgetImageAssetLoad(nxui::GpuDevice& gpu,
                                  nxui::Renderer& renderer);
    bool isWidgetImageAssetLoading() const;
    bool unloadWidgetImageAsset();
    void allowWidgetImageAssetRetry();
    void setWidgetHeader(std::string header) { m_widgetHeader = std::move(header); }
    void setWidgetGameAssets(std::uint64_t titleId,
                             const std::string& heroPath,
                             const std::string& logoPath,
                             const std::vector<std::uint8_t>& iconData,
                             nxui::GpuDevice* gpu, nxui::Renderer* renderer);
    void setWidgetGameTextures(std::uint64_t titleId,
                               nxui::Texture* hero,
                               nxui::Texture* logo,
                               nxui::Texture* gameIcon);
    switchu::widgets::WidgetType widgetType() const { return m_widgetType; }
    std::uint64_t widgetGameTitleId() const { return m_widgetGameTitleId; }
    void copyWidgetPresentationFrom(GlossyIcon& source);
    void setGridSpan(int columns, int rows) {
        m_widgetColumns = std::max(1, columns);
        m_widgetRows = std::max(1, rows);
    }
    void setConsoleBattery(int percentage, bool charging) {
        m_consoleBatteryPercent = std::clamp(percentage, 0, 100);
        m_consoleBatteryCharging = charging;
    }
    enum class BatteryDeviceKind { JoyLeft, JoyRight, Pro };
    struct ControllerBattery {
        int percent = 0;
        bool charging = false;
        std::string label;
        BatteryDeviceKind kind = BatteryDeviceKind::Pro;
        nxui::Color tint{1.f, 1.f, 1.f, 1.f};
        bool hasColor = false;
    };
    void setControllerBatteries(std::vector<ControllerBattery> batteries) {
        m_controllerBatteries = std::move(batteries);
    }
    void setConsoleRailColors(nxui::Color left, nxui::Color right) {
        m_batteryRailLeft = left;
        m_batteryRailRight = right;
    }
    void setBatteryIconTextures(nxui::Texture* console,
                                nxui::Texture* joyconLeft,
                                nxui::Texture* joyconRight,
                                nxui::Texture* pro = nullptr) {
        m_batteryConsoleIcon = console;
        m_batteryJoyconLeftIcon = joyconLeft;
        m_batteryJoyconRightIcon = joyconRight;
        m_batteryProIcon = pro;
    }
    void setWideGameTextures(nxui::Texture* hero, nxui::Texture* logo) {
        m_wideGameHero = hero;
        m_wideGameLogo = logo;
    }
    nxui::Texture* wideGameHero() const { return m_wideGameHero; }
    nxui::Texture* wideGameLogo() const { return m_wideGameLogo; }
    void setTallGamePoster(nxui::Texture* poster) { m_tallGamePoster = poster; }
    nxui::Texture* tallGamePoster() const { return m_tallGamePoster; }
    int gridSpanColumns() const { return m_widgetColumns; }
    int gridSpanRows() const { return m_widgetRows; }

    void startAppear(float delay);
    // Reverse of a tile appear: fly back into `target` while shrinking out.
    void startDisappear(const nxui::Rect& target, float delay, float dur);
    // Travel into the laid-out slot from `from` without scaling or fading.
    // Used when two tiles trade places and each one slides across the gap the
    // other left behind.
    void startGlideFrom(const nxui::Rect& from, float dur);
    void forceVisible();
    // Show loaded art now. Peek columns draw adjacent-page tiles that are not
    // in the widget tree, so they never receive update ticks to fade art in.
    void forceArtVisible();

    void setAppearOrigin(const nxui::Rect& origin) {
        m_appearOrigin = origin; m_hasAppearOrigin = true;
    }

    void setJiggle(bool on, float phaseSeed = 0.f);
    bool isJiggling() const { return m_jiggle; }

    void setFocusable(bool f) { m_focusable = f; }
    bool isFocusable() const override { return m_focusable; }
    void onFocusGained() override;
    void onFocusLost() override;
    /// Live focus pop applied at draw time (SelectionCursor must match this).
    float focusScaleValue() const { return m_focusScale.value(); }
    float focusScaleTarget() const { return m_focusScale.target(); }

protected:
    void onRender(nxui::Renderer& ren) override;
    void onContentUpdate(float dt) override;
    void onContentRender(nxui::Renderer& ren) override;
    // Vignette / highlight pass over a tile face, clamped to its rounded shape.
    void drawIconOverlays(nxui::Renderer& ren, const nxui::Rect& r, float radius);
    // Focused game prompt: a gently pulsing, frosted bottom bar with the
    // button glyph and "Start", attached to the bottom of the focused tile.
    // updateStartPrompt advances its tween and draws it on every render path.
    void updateStartPrompt(nxui::Renderer& ren, const nxui::Rect& r,
                           float alpha);
    void drawStartPrompt(nxui::Renderer& ren, const nxui::Rect& r, float alpha);
    // Bottom-left caption used by the full-bleed All Apps grid.
    void drawTitleOverlay(nxui::Renderer& ren, const nxui::Rect& r, float radius,
                          bool reservePill);
    // One-shot light sweep across the tile face, fired when the tile takes
    // focus. Empty/continuation tiles have no face to light up, so they skip it.
    void drawShine(nxui::Renderer& ren, const nxui::Rect& r, float radius);
    // Flow side cover: draw the whole face as a quad whose outer edge is
    // shorter than the edge facing the focus.
    void drawFlowTurnedTile(nxui::Renderer& ren, const nxui::Rect& r);
    void drawFanTiltedTile(nxui::Renderer& ren, const nxui::Rect& r);

private:
    std::string m_title;
    nxui::Texture*    m_tex = nullptr;
    nxui::Texture*    m_gameCardTex = nullptr;
    nxui::Texture*    m_wideGameHero = nullptr;
    nxui::Texture*    m_wideGameLogo = nullptr;
    nxui::Texture*    m_tallGamePoster = nullptr;
    uint64_t    m_titleId = 0;
    bool        m_focused = false;
    bool        m_focusable = true;
    bool        m_suspended = false;
    bool        m_motionPaused = false;
    bool        m_isGameCard = false;
    bool        m_notLaunchable = false;
    bool        m_posterFrame = false;
    bool        m_cartridge = false;
    float       m_aspectRatio = 1.f;
    nxui::Color m_loadingColor = nxui::Color::white();
    float       m_playtimePillScale = 1.f;
    bool        m_showPlaytimeBadge = true;
    bool        m_artworkFullBleed = false;
    bool        m_titleOverlay = false;
    bool        m_innerHairline = false;
    bool        m_switchTile = false;
    bool        m_wiiuTile = false;
    bool        m_wiiChannel = false;
    bool        m_listRow = false;
    bool        m_artworkSquash = false;
    float       m_flowTurn = 0.f;
    bool        m_flowTurnLeft = false;
    float       m_fanTilt = 0.f;
    bool        m_focusLiftEnabled = true;
    float       m_suspendPulse = 0.f;
    // Drives the animated highlight gradient on the tile's border/rim.
    float       m_gradientTime = 0.f;
    // Seconds spent without artwork; drives the short loading shimmer.
    float       m_skeletonT = 0.f;
    // Artwork cross-fade: 0 right after a texture arrives, 1 when settled.
    bool        m_hadArtTexture = false;
    float       m_artReveal = 0.f;
    int         m_consoleBatteryPercent = 0;
    bool        m_consoleBatteryCharging = false;
    std::vector<ControllerBattery> m_controllerBatteries;
    nxui::Texture* m_batteryConsoleIcon = nullptr;
    nxui::Texture* m_batteryJoyconLeftIcon = nullptr;
    nxui::Texture* m_batteryJoyconRightIcon = nullptr;
    nxui::Texture* m_batteryProIcon = nullptr;
    nxui::Color m_batteryRailLeft{0.043f, 0.725f, 0.902f, 1.f};
    nxui::Color m_batteryRailRight{0.902f, 0.f, 0.071f, 1.f};

    nxui::AnimatedFloat m_animScale;
    nxui::AnimatedFloat m_appearOpacity;
    nxui::AnimatedFloat m_focusScale;
    nxui::AnimatedFloat m_focusGlow;
    // One-shot focus arrival pop (0..1): a small scale kick, hop and ring burst.
    float         m_focusPopT = 1.f;
    // Focused Start prompt visibility: 1 shown, 0 hidden. Its tween makes the
    // prompt grow in from the bottom and slide away with the tile.
    nxui::AnimatedFloat m_startPrompt;
    // Own clock for the prompt entrance/exit, advanced in onContentUpdate from
    // the frame dt. It does not depend on AnimationManager or the leave-motion
    // freeze, so a focused tile always reveals its prompt.
    float         m_promptReveal = 0.f;
    bool          m_renderFocusHint = false;
    // Fades the cached frosted strip in once the prompt has settled.
    nxui::AnimatedFloat m_startPromptFrost;
    bool          m_startPromptWanted = false;
    const void*   m_promptBlurTex = nullptr;
    bool          m_promptBlurDirty = true;
    // Last tile rect the prompt was drawn in. The frosted strip is only used
    // when the tile is still, so scrolling never recaptures it each frame.
    nxui::Rect    m_promptBlurRect{};
    bool          m_promptBlurRectValid = false;
    // Cached Start label and glyph measurements to keep the frame path flat.
    std::string   m_startLabelCache;
    std::string   m_startLabelLang;
    nxui::Vec2    m_startLabelCacheSize{};
    nxui::Font*   m_startLabelCacheFont = nullptr;
    nxui::Font*   m_startGlyphCacheFont = nullptr;
    std::string   m_startGlyphCache;
    nxui::Vec2    m_startGlyphCacheSize{};
    // Progress of the focus shine, 0..1; negative means idle.
    float         m_shineT      = -1.f;
    nxui::AnimatedFloat m_jiggleAmount;
    bool          m_jiggle      = false;
    float         m_jigglePhase = 0.f;
    float         m_jiggleSeed  = 0.f;
    float         m_appearDelay = 0.f;
    float         m_appearTimer = 0.f;
    bool          m_appearing   = false;
    nxui::Rect    m_appearOrigin{};
    bool          m_hasAppearOrigin = false;
    bool          m_disappearing = false;
    GridEntryKind m_entryKind = GridEntryKind::Application;
    int           m_folderPreviewCount = 0;
    std::uint32_t m_folderVisualSeed = 0;
    int           m_folderColorIndex = 0;
    int           m_folderStyleIndex = 0;
    bool          m_folderShowCover = false;
    nxui::Texture* m_folderCover = nullptr;
    bool          m_folderCoverIsPoster = false;
    bool          m_folderPeekComposite = false;
    std::array<nxui::Texture*, switchu::folders::kFolderPeekMax> m_folderPeeks{};
    int           m_folderPeekCount = 0;
    int           m_folderPeekColumns = 2;
    int           m_folderPeekRows = 3;
    std::uint64_t m_folderCoverTitleId = 0;
    nxui::ThemeMode m_themeMode = nxui::ThemeMode::Dark;
    nxui::Font*   m_font = nullptr;
    nxui::Font*   m_hintFont = nullptr;
    std::string   m_startGlyph;
    // Playtime label is rebuilt only when the value changes: it was an
    // allocation and a text measure for every visible tile, every frame.
    std::string m_playtimeLabel;
    std::uint64_t m_playtimeSeconds = 0;
    std::uint64_t m_playtimeSourceSeconds = 0;
    float m_playtimeRefresh = 0.f;
    bool m_playtimeSourceValid = false;
    float m_playtimeTextWidth = 0.f;
    float m_playtimeTextHeight = 0.f;
    bool m_playtimeMeasureValid = false;
    // The All Apps caption is ellipsized against the tile width. Keep the
    // finished label so a wall of captions does not re-measure every frame.
    std::string m_titleOverlayLabel;
    // HOME List row caption: ellipsize is a font measurement loop, so keep the
    // result until the title, width or scale changes.
    std::string m_listRowLabel;
    std::string m_listRowLabelTitle;
    nxui::Font* m_listRowLabelFont = nullptr;
    float m_listRowLabelAvail = -1.f;
    float m_listRowLabelScale = -1.f;
    bool  m_listRowLabelValid = false;
    float m_titleOverlayMaxW = -1.f;
    float m_titleOverlayScale = -1.f;
    float m_titleOverlayTextH = 0.f;
    bool m_titleOverlayValid = false;
    // Set for small or faded tiles, which skip the soft shadow and the fine
    // edge detail. The silhouette is unchanged; only those extra passes are.
    bool m_lowDetail = false;
    bool m_scrollLowDetail = false;
    bool m_promptSuppressed = false;
    switchu::widgets::WidgetType m_widgetType = switchu::widgets::WidgetType::Clock;
    int m_widgetColumns = 1;
    int m_widgetRows = 1;
    std::string m_widgetPrimary;
    std::string m_widgetSecondary;
    // Clock widget labels only change at minute boundaries; formatting them
    // through localtime/strftime on every rendered frame was pure repetition.
    std::string m_clockPrimary;
    std::string m_clockSecondary;
    std::int64_t m_clockMinute = -1;
    // Canvas size captured from the last render: culling used to walk the whole
    // widget tree for every tile, every frame.
    float m_viewW = 1280.f;
    float m_viewH = 720.f;
    std::string m_widgetHeader;
    std::string m_widgetAssetPath;
    bool m_widgetAssetLoadAttempted = false;
    std::shared_ptr<WidgetGifDecodeState> m_widgetGifDecode;
    std::future<void> m_widgetGifDecodeFuture;
    std::size_t m_widgetGifUploadIndex = 0;
    std::unique_ptr<nxui::Texture> m_widgetTexture;
    nxui::Texture* m_widgetExternalTexture = nullptr;
    std::unique_ptr<nxui::Texture> m_widgetHeroTexture;
    std::unique_ptr<nxui::Texture> m_widgetLogoTexture;
    std::unique_ptr<nxui::Texture> m_widgetGameIconTexture;
    nxui::Texture* m_widgetHero = nullptr;
    nxui::Texture* m_widgetLogo = nullptr;
    nxui::Texture* m_widgetGameIcon = nullptr;
    std::uint64_t m_widgetGameTitleId = 0;
    SidebarAnimation m_widgetAnimation;
};
