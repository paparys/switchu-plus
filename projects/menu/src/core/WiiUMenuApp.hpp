#pragma once
#include <nxui/Activity.hpp>
#include <nxui/Application.hpp>
#include <nxui/core/Font.hpp>
#include <nxui/core/Texture.hpp>
#include <nxui/core/I18n.hpp>
#include <nxui/Theme.hpp>
#include "widgets/IconGrid.hpp"
#include "widgets/GlossyIcon.hpp"
#include "core/GridModel.hpp"
#include "core/HomeLayoutMetrics.hpp"
#include "widgets/SelectionCursor.hpp"
#include "widgets/WaraWaraBackground.hpp"
#include "widgets/DateTimeWidget.hpp"
#include "widgets/LayoutFlipButton.hpp"
#include "widgets/OrientationButton.hpp"
#include "widgets/BatteryWidget.hpp"
#include "widgets/TitlePillWidget.hpp"
#include "widgets/HomeInfoCard.hpp"
#include "core/AudioManager.hpp"
#include "core/AccessibilityManager.hpp"
#include "widgets/LaunchAnimation.hpp"
#include "widgets/OverlayDialog.hpp"
#include "widgets/QuickSettingsOverlay.hpp"
#include "widgets/ContextMenu.hpp"
#include "widgets/ProgressDialog.hpp"
#include "widgets/LockScreen.hpp"
#include "lockauth/LockAuthStore.hpp"
#include "lockauth/LockAuthOverlay.hpp"
#include "widgets/AppletButton.hpp"
#include "widgets/AllAppsScreen.hpp"
#include "widgets/ProfileCarouselScreen.hpp"
#include "widgets/ProfileLockButton.hpp"
#include "widgets/SwitchHomeChrome.hpp"
#include "widgets/FolderBackdrop.hpp"
#include "widgets/SteamGridDbBackdrop.hpp"
#include "widgets/FolderZoom.hpp"
#include "steamgriddb/SteamGridDbManager.hpp"
#include "steamgriddb/ArtworkCache.hpp"
#include "settings/SettingsScreen.hpp"
#include "settings/GameOptionsScreen.hpp"
#include "settings/SteamGridDbPickerScreen.hpp"
#include "settings/WallpaperPickerScreen.hpp"
#include "settings/LocalImagePickerScreen.hpp"
#include "settings/HeroCustomizeScreen.hpp"
#include "settings/FolderOptionsScreen.hpp"
#include "settings/AutoThemeScreen.hpp"
#include "settings/ControllerTestScreen.hpp"
#include "settings/TextEntryScreen.hpp"
#include "widgets/DiscordPanel.hpp"
#include "widgets/YouTubeMusicScreen.hpp"
#include "widgets/SongToast.hpp"
#include "social/DiscordService.hpp"
#include "themeshop/ThemeShopScreen.hpp"
#include "core/Config.hpp"
#include "core/HomeLayoutMetrics.hpp"
#include "core/FolderStore.hpp"
#include "core/FolderPeekComposite.hpp"
#include "core/WidgetStore.hpp"
#include "core/ThemePreset.hpp"
#include "widgets/LockClockFonts.hpp"
#include "core/LeaveFrameCache.hpp"
#include "sidebar/SidebarManager.hpp"
#include "launcher/AppletLauncher.hpp"
#include "launcher/AppListLoader.hpp"
#include "launcher/IconStreamer.hpp"
#include "core/SystemMessages.hpp"
#include "navigation/MenuNavigator.hpp"
#include "services/ClockService.hpp"
#include "services/AutoThemeService.hpp"
#include "services/FrameTapStatus.hpp"
#ifdef SWITCHU_DEBUG_UI
#include "debug/DebugImGuiOverlay.hpp"
#endif
#include <nxui/widgets/Background.hpp>
#include <nxui/widgets/Box.hpp>
#include <nxui/widgets/GlassPanel.hpp>
#include <nxui/widgets/Label.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
#include <mutex>
#include <atomic>
#include <future>
#include <utility>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <switch.h>
/* Common SMI types (ParentalAuthMode, …). Needed for Lock/PlayGuard decls in
 * homebrew builds too — those still compile requestParentalUnlock (stub body). */
#include <switchu/smi_protocol.hpp>


#ifdef SWITCHU_HOMEBREW
static constexpr const char* SD_ASSETS = "romfs:";
#else
static constexpr const char* SD_ASSETS = "sdmc:/switch/SwitchU";
#endif

class WiiUMenuApp : public nxui::Activity {
public:
    WiiUMenuApp();
    ~WiiUMenuApp();

    void setTutorialStartupFade(bool enabled);

    // Boot-picker choice for a replacement activity: load the chosen account's
    // per-user config in onCreate, then open Lock without another picker.
    void setBootProfileChosen(const AccountUid& uid, bool enterLock = true);

#ifdef SWITCHU_MENU
    void setStartupStatus(const switchu::smi::SystemStatus& status, bool fastReturn = false,
                          bool startLocked = false, bool startupBoot = false);
    void setRestartState(const switchu::smi::OperationOutcome& failure,
                         bool fastReturn, bool startLocked,
                         std::uint64_t suspendedTitleId, bool appRunning);
#endif

    bool onCreate() override;
    void onDestroy() override;
    void onUpdate(float dt) override;
    void onRender(nxui::Renderer& ren) override;
    bool presentInitialFrame(nxui::Renderer& ren) override;
    void onAfterPresent(nxui::Renderer& ren) override;

    nxui::Widget* focusRoot() override;
    /// True while YouTube Music or Discord owns the controller. Single source
    /// of truth for every gate; the two panels are mutually exclusive.
    bool panelsOwnInput() const;
    bool allowDpadFocusNavigation(nxui::Button button) override;

private:
    struct GridLayoutMetrics {
        float cellW = 150.f;
        float cellH = 150.f;
        float padX = 20.f;
        float padY = 16.f;
    };

    void loadResources();
    void loadStaticTextures();
    void pumpDeferredReturnAssets(float dt, bool scrollMotion);
    void beginDeferredSidebarReload();
    GridLayoutMetrics computeGridLayoutMetrics() const;
    GridLayoutMetrics computeGridLayoutMetrics(int columns, int rows) const;
    std::pair<int, int> folderGridDimensions(std::uint32_t folderId) const;
    /// Portrait display dims for an open folder (storage dims stay landscape).
    std::pair<int, int> folderViewDimensions(std::uint32_t folderId) const;
    void reflowHomeGrid();
    void reflowHomeShell();
    int activeGridColumns() const;
    int activeGridRows() const;
    int landscapeGridColumns() const;
    int landscapeGridRows() const;
    /// Portrait with separatePortraitLayout off — view-only dense projection.
    bool portraitLayoutDerived() const;
    const std::vector<std::uint64_t>& viewLayoutSlots() const;
    /// Landscape slots, or portrait slots (auto-enables separate on first edit).
    std::vector<std::uint64_t>& mutableLayoutSlots();
    void refreshDerivedPortraitLayout();
    void ensurePortraitLayoutEditable();
    void setSeparatePortraitLayout(bool enabled);
    std::vector<std::uint64_t> packDenseLayout(
        const std::vector<std::uint64_t>& source,
        int sourceCols, int sourceRows,
        int destCols, int destRows) const;
    nxui::Rect homeGridRect() const;
    void buildGrid();
    void loadProfiles(bool loadImmediately = true);
    void loadNextProfile();
    void finishProfileLoading();
    void refreshProfileLockButton();
    void refreshProfileLockProtection();
    void wireProfileLockNavigation();
    void focusHomeGridFallback();
    void ensureHomeTitleFocus(std::uint64_t preferredTitleId = 0);
    std::uint64_t mostRecentlyOpenedTitleId() const;
    void createProfileCarousel();
    void openProfileCarousel();
    void setLockedProfile(std::optional<AccountUid> uid, bool switchOwner = true);
    void restartForBootProfile(AccountUid uid, bool enterLock = true);
    void composeRootPending(std::vector<PendingApp>& apps);
    GridModel buildRootFolderModel();
    GridModel buildOpenFolderModel(std::uint32_t folderId) const;
    void applyDisplayModel(GridModel model, std::uint64_t focusId, bool animate,
                           const IconAppearOptions& appear = {},
                           bool instantFocus = false,
                           bool morphLayout = false);
    // Shared tail of applyDisplayModel (reconcile → setup → focus). Used by the
    // one-shot path and by the chunked single-row commit after icons are built.
    void completeDisplayModelApply(std::vector<std::shared_ptr<GlossyIcon>> icons,
                                   std::vector<std::uint64_t> titleIds,
                                   std::uint64_t focusId, bool animate,
                                   const IconAppearOptions& appear,
                                   bool instantFocus, bool morphLayout);
    void prepareRetainedImagePins(const GridModel& newModel);
    std::shared_ptr<GlossyIcon> makeDisplayIcon(const AppEntry& entry);
    nxui::Rect folderTileRect(std::uint32_t folderId) const;
    void snapCursorToFocus();
    void syncEditJiggle();
    void flipPageFromEdge(int dir);
    void requestOpenFolder(std::uint32_t folderId, std::uint64_t focusTitleId = 0);
    void openCapturedFolder();
    // Applies folderDefaultView without writing appLayoutMode to config.
    void applyFolderDefaultViewOnOpen();
    // Restores HOME layout from config if open forced a temporary mode.
    void restoreHomeLayoutAfterFolder();
    // `animated` plays the mirrored close (icons fly back into the tile, then
    // the root grid is rebuilt); otherwise the root grid is rebuilt right away.
    void closeFolder(bool preserveEditMode = false, bool animated = false);
    void finishCloseFolder(std::uint32_t oldId, bool preserveEditMode);
    nxui::Rect folderPanelRect() const;
    // Re-anchor open-folder glass + title after leave-splash / layout settles.
    void refreshOpenFolderChrome();
    void placeFolderHeader(const nxui::Rect& panel);
    void syncSteamGridDbLogoArea();
    void syncFolderHeader();
    void createFolder(int targetSlot = -1);
    /// Per-game Folders section: put this title in a folder, or take it out.
    void toggleGameFolder(std::uint64_t titleId, std::uint32_t folderId);
    /// Create a folder from the per-game sheet and add this title to it. The
    /// new folder is appended to the HOME layout so it shows in the carousel.
    void createFolderForGame(std::uint64_t titleId);
    std::vector<GameOptionsScreen::FolderEntry> gameFolderEntries(
        std::uint64_t titleId) const;
    void showAddContextMenu(int targetSlot, const nxui::Rect& anchor);
    void showWidgetTypeMenu(int targetSlot, const nxui::Rect& anchor);
    void showWidgetSizeMenu(int targetSlot, const nxui::Rect& anchor,
                            switchu::widgets::WidgetType type);
    void showWidgetAssetMenu(int targetSlot, const nxui::Rect& anchor,
                             switchu::widgets::WidgetType type,
                             switchu::widgets::WidgetSize size);
    void showWidgetOptionsMenu(std::uint32_t widgetId, int slot,
                               const nxui::Rect& anchor);
    void createWidget(int targetSlot, switchu::widgets::WidgetType type,
                      switchu::widgets::WidgetSize size,
                      const std::string& assetRef = {});
    bool saveWidgetsOrReport(const char* operation);
    bool canPlaceWidget(int targetSlot, switchu::widgets::WidgetSize size,
                        std::uint32_t ignoringWidgetId = 0) const;
    void normalizeWidgetPlacements();
    std::vector<std::pair<std::string, std::string>> listWidgetAssets(bool screenshotsOnly) const;
    std::string resolveWidgetAssetRef(const std::string& assetRef) const;
    void syncWidgetPageAssets();
    // HOME carousel/line motion only. Overlay scrolling is included in
    // scrollMotionActive but must not keep the background field animating.
    bool carouselMotionActive() const;
    bool scrollMotionActive() const;
    std::string randomScreenshotPath(std::uint32_t widgetId) const;
    std::string widgetTypeLabel(switchu::widgets::WidgetType type) const;
    std::string widgetDurationLabel(std::uint64_t seconds) const;
    void refreshRecentActivityDuration();
    void ensureRecentWidgetAssets(std::uint64_t titleId);
    void pollRecentWidgetAssets();
    void syncRecentWidgetTextures();
    void ensureGameArtwork(std::uint64_t titleId);
    void startNextGameArtworkDecode();
    void pollGameArtworkAssets();
    void syncGameArtworkTextures(std::uint64_t titleId);
    switchu::widgets::WidgetSize gameGridSize(std::uint64_t titleId,
                                               AppLayoutMode mode) const;
    // Canonical size indices (0=1x1, 1=2x1, 2=4x2, 3=2x2, 4=2x3) that the
    // active HOME preset can actually pack.
    std::vector<int> homeTileSizeIndices() const;
    bool homeLayoutSupportsLargeTiles() const;
    // Per-game icon shape: 0 = 3:4, 1 = 16:9, 2 = 1:1, 3 = 4:3.
    int gameAspectOptionFor(std::uint64_t titleId) const;
    float gameAspectRatioFor(std::uint64_t titleId) const;
    void applyGameAspect(std::uint64_t titleId);
    // Footprint a title occupies in the grid layout. Widgets carry their own
    // size; games may be configured as 2x1, 4x2, 2x2, or 2x3 tiles.
    switchu::widgets::WidgetSize layoutSlotSpan(std::uint64_t titleId) const;
    // Anchor cell of the tile covering `cell`, or -1 when the cell is free.
    int layoutSpanAnchorFor(int cell) const;
    int layoutSpanAnchorFor(const std::vector<std::uint64_t>& slots, int cell) const;
    // True when a tile of `size` can be anchored at `anchor` in `slots`
    // (page bounds respected, every covered cell empty).
    bool layoutFitsAt(const std::vector<std::uint64_t>& slots, int anchor,
                      switchu::widgets::WidgetSize size) const;
    // Best top-left for dropping `size` so the footprint covers `dropCell`
    // (or is nearest to it). -1 when nothing fits.
    int layoutDropAnchorFor(const std::vector<std::uint64_t>& slots, int dropCell,
                            switchu::widgets::WidgetSize size) const;
    bool canPlaceGridItem(int targetSlot, switchu::widgets::WidgetSize size,
                          std::uint64_t ignoringTitleId = 0,
                          std::uint64_t alsoIgnoringTitleId = 0) const;
#ifdef SWITCHU_MENU
    void activateApplication(GlossyIcon* source, AppEntry* entry,
                             std::uint64_t titleId,
                             const std::string& launchTitle);
    void activateApplicationFromShortcut(nxui::Widget* anchor,
                                         const nxui::Texture* icon,
                                         float cornerRadius,
                                         AppEntry* entry,
                                         std::uint64_t titleId,
                                         const std::string& launchTitle);
    void beginApplicationLaunch(const nxui::Rect& frame,
                                const nxui::Texture* texture,
                                float cornerRadius, bool posterFrame,
                                AppEntry* entry, std::uint64_t titleId,
                                const std::string& launchTitle);
    void hideHomeContentForLaunch();
    void restoreHomeContentAfterLaunch();
    bool showBlockedLaunchDialog(const AppEntry& entry,
                                 nxui::Widget* returnFocus);
    void resumeSuspendedApplication(std::uint64_t titleId,
                                    const std::string& launchTitle);
#endif
    void scheduleLeaveCapture(std::function<void()> afterCapture,
                              std::uint64_t previewSuspendedTitleId = 0);
    bool hasActiveLeaveCaptureOverlay() const;
    void pollDeferredLeaveCapture();
    /// Visual-only suspended outline for leave-frame capture (no focus move).
    void setSuspendedIconVisuals(std::uint64_t titleId);
    /// Align green pulse + blue cursor + leave-session focus to the launching
    /// title before the splash frame is captured (does not open folders).
    void previewLeaveCaptureTitle(std::uint64_t titleId);
    LeaveFrameSession captureLeaveSession() const;
    /// Hash of on-screen tile order / sizes / sort — resume misses when HOME moved.
    std::uint64_t leaveLayoutFingerprint() const;
    bool saveLeaveFrame(nxui::Renderer& ren);
    void restoreLeaveSession();
    void setLeaveMotionFrozen(bool frozen);
    void updateLeaveSplashHandoff(float dt);
    bool leaveSplashActive() const;
    void renameFolder(std::uint32_t folderId);
    void showFolderContextMenu(std::uint32_t folderId);
    bool saveFoldersOrReport(const char* operation);
    void createTextEntry();
    void requestTextEntry(const std::string& title, const std::string& guide,
                          const std::string& initial, int maxLength, bool password,
                          std::function<void(const std::string&)> onAccept);
    void editSteamGridDbApiKey();
    void startSteamGridDbScrape();
    void cancelSteamGridDbScrape();
    void confirmSteamGridDbClearDecodeCaches();
    void confirmSteamGridDbClearUnused();
    void confirmSteamGridDbClearAll();
    void openSteamGridDbPicker(GameOptionsScreen::ArtworkKind kind,
                               const std::string& query = std::string());
    void openSteamGridDbPickerForTitle(std::uint64_t titleId,
                                       const std::string& title,
                                       GameOptionsScreen::ArtworkKind kind,
                                       const std::string& query = std::string());
    void openLocalImagePickerForTitle(std::uint64_t titleId,
                                      const std::string& title);
    void applyLocalIconFile(std::uint64_t titleId, const std::string& path);
    void openHeroCustomize(std::uint64_t titleId = 0,
                           const std::string& titleName = {});
    void clearSteamGridDbArtwork(std::uint64_t titleId,
                                 GameOptionsScreen::ArtworkKind kind);
    void editSteamGridDbPickerQuery();
    void applySteamGridDbCandidate(const SteamGridDbManager::BrowseResult& browse,
                                   const SteamGridDbManager::Candidate& candidate);
    void syncSteamGridDb();
    // Pushes Settings → Backgrounds resolution onto the SGDB backdrop canvas.
    void applyHeroBackdropResolution();
    void applyHeroBackdropBlur();
    // Drops a saved Cartridge Flip/Insert launch style back to Zoom when
    // cartridge icons are off or blocked by poster artwork.
    void enforceCartridgeLaunchConstraints();
    void showFocusedSteamGridDbArtwork(bool forceReload = false);
    bool steamGridDbArtworkAllowedHere() const;
    void applySteamGridDbHeroPresentation();
    // Layout the user still sees (grid stays up during poster prefetch).
    AppLayoutMode presentationLayoutMode() const;
    void applyTheme();
    // Recolor HOME chrome (HUD / sidebars / hints) from m_homeChrome.
    void applyHomeChrome();
    // Folds the chosen accent into m_theme/m_homeChrome so every consumer of
    // cursorNormal (rings, carets, spinners, progress, focused borders) agrees.
    void applyAccentColor();
    void applyCursorHighlight();
    // When full-opacity heroes fight the active theme, temporarily flip chrome
    // contrast (light theme + dark hero → dark chrome, and vice versa).
    void updateHeroAwareChrome(bool force = false);
    void syncHeroBackdropPresentation();
    void applyThemeResources(const ThemePreset& preset);
    void retryPendingBackgroundImage();
    void applyUiLanguage();
    void rebuildThemeFromColors();
    ThemePreset buildEffectiveThemePreset();
    std::string resolveThemeAssetPath(const ThemePreset& preset, const std::string& rawPath) const;
    ThemePreset* findPresetPtr(const std::string& name);
    void deletePreset(const std::string& presetId);
    void startSoftwareDeletion(uint64_t titleId, const std::string& title,
                               bool closeGameOptionsOnSuccess);
    void syncSoftwareDeletion();
    void startUnnamedSoftwareDeletion();
    void syncUnnamedSoftwareDeletion();
    void updateCursor();
    struct ActionHint {
        std::string icon;
        std::string label;
    };
    // Reused across frames so the hint strip does not allocate a vector on
    // every update. Valid until the next call.
    const std::vector<ActionHint>& buildActionHints();
    std::vector<ActionHint> m_actionHintScratch;

    struct HintCapsule {
        std::string icon;
        std::string label;
        std::string outgoing;              // label fading out during a swap
        // Measured once when the capsule is built or its label changes. The
        // strip renders every frame, so re-querying the font here was steady
        // per-frame work for text that almost never moves.
        nxui::Vec2 iconSize{};
        nxui::Vec2 labelSize{};
        nxui::Vec2 outgoingSize{};
        // Custom fonts reload on theme changes; revisions invalidate the
        // metrics above without re-measuring every frame.
        std::uint64_t iconRev = 0;
        std::uint64_t labelRev = 0;
        float width = 0.f;
        float widthFrom = 0.f, widthTo = 0.f;
        float widthT = 1.f;                // 0..1
        float swapT  = 1.f;                // 0..1
    };
    std::vector<HintCapsule> m_hintCapsules;
    // Panel-style hints need their own row sizes because the panel uses a
    // different type scale. Re-measured only when the visible labels change.
    struct HintPanelRow {
        std::string icon;
        std::string label;
        nxui::Vec2  iconSize;
        nxui::Vec2  labelSize;
        float       width = 0.f;
    };
    std::vector<HintPanelRow> m_hintPanelRows;
    bool m_hintPanelRowsValid = false;
    std::uint64_t m_hintPanelIconRev = 0;
    std::uint64_t m_hintPanelLabelRev = 0;
    // Row packing only changes while a label width animates or the strip
    // switches between one-row/two-row layouts. Keep it across static frames
    // instead of running the split search (and allocating its candidates) every
    // frame.
    std::vector<std::pair<int, int>> m_hintRows;
    std::vector<float> m_hintRowWidths;
    bool m_hintRowsValid = false;
    bool m_hintRowsOneRow = false;
    float m_hintRowsMaxW = 0.f;
    // HOME game search. The query lives across keyboard edits; selecting a
    // result jumps to the matching tile instead of launching it.
    void beginGameSearch();
    void applyGameSearch(const std::string& query);
    void clearGameSearch();
    void focusGameFromSearch(std::uint64_t titleId);
    void syncGameSearchBar();
    std::string m_gameSearchQuery;
    int  m_gameSearchCount = -1;
    void  syncHintCapsules(float dt);
    float hintCapsuleWidth(const nxui::Vec2& iconSize, const nxui::Vec2& labelSize) const;
    void renderActionHintBar(nxui::Renderer& ren);
    void renderActionHintPanel(nxui::Renderer& ren);
    void renderDeletePageButton(nxui::Renderer& ren);
    bool m_touchBattery = false;
    bool m_touchLayoutFlip = false;
    bool m_touchOrientationBtn = false;

    nxui::Rect deletePageButtonRect() const;
    bool flipPage(int dir);
    // Single-row: jump by grid page size (same local cell when possible).
    bool flipDynamicLinePage(int dir);
    bool addPageAvailable();
    bool currentPageEmpty() const;
    bool deletePageAvailable() const;
    void createPage();
    void showDeletePageDialog();
    void deleteCurrentPage();
    void deleteAllUnusedPages();
    float m_addPageHold = 0.f;
    bool  m_addPageMode = false;
    float m_deletePageShow = 0.f;
    float m_deletePageHold = 0.f;
    bool  m_touchDeletePage = false;
    bool  m_deletePageMinusArmed = false; // Minus pressed while empty-page delete is available
    int findTitleIndex(uint64_t titleId) const;
    bool focusTitle(uint64_t titleId, bool instantFocus = false);
    void markSuspendedIcon(uint64_t titleId);
    void closeActiveOverlays(bool closeFolders = true);
    void handleTouch(float dt);
    std::shared_ptr<GlossyIcon> makeIcon(const AppEntry& entry);
    nxui::Texture* folderCoverTexture(std::uint64_t titleId, bool preferPoster = false,
                                      bool allowColdLoad = true);
    /// Small square icon for folder peek stacks (never loads posters).
    /// When allowBorrow is true, may return a live IconStreamer/grid texture
    /// (tracked in m_folderPeekBorrowed) to avoid sync decode on morph commit.
    nxui::Texture* folderPeekTexture(std::uint64_t titleId, bool allowBorrow = true);
    /// GPU texture already resident on an Application tile, if any.
    nxui::Texture* findResidentAppTexture(std::uint64_t titleId) const;
    /// Decode borrowed peeks into m_folderPeekCache (budgeted) so streamer
    /// poster swaps cannot overwrite folder stacks mid-display.
    int promoteBorrowedFolderPeeks(int maxPromotions);
    std::uint64_t resolveFolderCoverTitleId(const switchu::folders::Folder& folder,
                                            bool preferPoster) const;
    bool preferSingleRowPosters() const;
    // Fan follows the single-row poster setting and additionally honours its
    // own force-poster toggle.
    bool preferFanPosters() const;
    // Poster preference for the active HOME surface (Fan or the line presets).
    bool preferHomePosters() const;
    /// Single-row streamer posters. Grid 2x3 uses dedicated game-artwork instead.
    bool preferPosterIconData(std::uint64_t titleId) const;
    // SteamGridDB single-row poster artwork is the active HOME look. Cartridge
    // icons are forced off (and greyed in Settings) while this is true.
    bool posterIconsEnabled() const;
    bool cartridgeIconsActive() const;
    // centerIndex < 0 or radius < 0 → all folders; otherwise only nearby slots
    // (used by slim layout morph so commit stays cheap).
    // allowColdLoad == false keeps SD-card reads and GPU uploads off the frame:
    // tiles whose art is not cached already stay queued for the incremental
    // one-folder-per-frame fill instead of stalling the view toggle.
    void applyFolderCoversToIcons(int centerIndex = -1, int radius = -1,
                                  bool allowColdLoad = true);
    // Drop folder art for a one-shot Frame Tap reclaim; browse refills it.
    void clearFolderCoversForFrameTap();
    bool folderTileNeedsArt(int index) const;
    void markFolderCoverFilled(int index);
    void ensureFolderCoverFillDoneSize();
    /// Sync-fill the focused folder (and optional neighbours) when peeks are empty.
    void warmFolderPeeksAroundFocus(int radius = 0);
    /// At splash handoff: disk-attach nearby composites, queue-bake the rest.
    void warmFolderCompositesEarly();
    /// Cap peeks/composites/covers; drip-destroy far-from-focus entries.
    void trimFolderArtCachesDrip();
    int nextFolderCoverFillIndex(int focus) const;
    /// Grid: on first/last page, ZL/ZR snaps to start/end of the current row.
    bool snapGridRowEdge(int dir);
    nxui::Texture* folderPeekCompositeTexture(std::uint32_t folderId,
                                              bool allowColdLoad = true);
    void requestFolderPeekCompositeBake(std::uint32_t folderId);
    void pumpFolderPeekComposites();
    void invalidateFolderPeekComposite(std::uint32_t folderId);
    void invalidateFolderPeekCompositesForTitle(std::uint64_t titleId);
    /// Drop cache and re-queue bake/attach for one folder tile.
    void refreshFolderPeekComposite(std::uint32_t folderId);
    void attachFolderPeekComposite(GlossyIcon& icon, std::uint32_t folderId,
                                   nxui::Texture* composite);
    void wireFocusCallback();
    void wireGlobalActions();
    // HOME button shortcuts arm on press. Shoulder/face actions fire only as
    // clean taps (press+release under kHomeChordTapMaxSec) so holding L/R/A/…
    // for Sphaira / Ultrahand / HOS overlays does not open Quick Settings etc.
    // R+A is Atmosphere title override (hbmenu, full RAM) — Activate still
    // launches while R is held. D-pad settles after a short grace while held.
    enum class HomeChordShortcut : std::uint8_t {
        QuickSettings = 0, // L
        Sort,              // R
        EditMove,          // Y
        Activate,          // A
        PagePrev,          // ZL
        PageNext,          // ZR
        Properties,        // Plus
        AllApps,           // Minus
        NavLeft,           // D-pad Left
        NavRight,          // D-pad Right
        NavUp,             // D-pad Up
        NavDown,           // D-pad Down
        Orientation,       // Left stick click
        Count
    };
    void armHomeChordShortcut(HomeChordShortcut which);
    void cancelHomeChordShortcuts();
    void tickHomeChordShortcutGuards(float dt);
    void tryActivateFocusedHomeIcon();
    void openFocusedSelectionProperties();
    void toggleAccessibilitySpeech();
    bool handleAccessibilityToggleCombo();
    bool isCurrentFocusableWidget(nxui::Widget* w) const;
    std::string accessibilityPositionFor(nxui::Widget* w) const;
    void createSettings();
    void ensureDiscordPanel();
    void openDiscordPanel();
    void ensureYouTubeMusicScreen();
    void openYouTubeMusic();
    // Boot resume: saves each new YouTube Music song and starts the last one
    // from the Download library when the menu starts.
    void recordYouTubeMusicTrack(const std::string& title,
                                 const std::string& artist);
    void tickYouTubeMusicResume(float dt);
    void finishYouTubeMusicResume();
    // A small card at the top left reports each new YouTube Music song. The
    // watch starts when music first plays and stays on for the session.
    void armSongToastWatch(const std::string& baseline = std::string());
    void tickSongToast(float dt);
    // One card per song, drawn above whatever panel is on screen.
    void showSongToast(const std::string& title, const std::string& artist);
    void createQuickSettings();
    void openQuickSettings();
    void persistMusicPlaybackState(bool updateEnabledFlag = false);
    void resumeMenuMusicAfterReturn();
    // Console sleep: the daemon announces the sleep before the system goes
    // under, because an applet left running keeps presenting frames, playing
    // music and doing its frame work for the whole sleep.
    void enterSystemSleep();
    void leaveSystemSleep();
    /// Opens Lock directly. Cold start passes chooseProfile=true so the user
    /// picker runs before the selected user's Lock view.
    void requestLockEntry(bool instant = false, bool chooseProfile = false);
    void showLockProfileChooser();
    void refreshLockProfilesState();
    void lockCodeForUidHex(const std::string& uidHex, bool& enabled,
                           std::string& code) const;
    /// Sleep-only Lock view (not AppLayoutMode). Curtain unlock restores HOME.
    void enterLockView(bool instant = false);
    void finishExitLockView(bool resumeSuspended);
    /// PlayGuard / stock pctl: ask the daemon to run the parental PIN prompt.
    void requestParentalUnlock(switchu::smi::ParentalAuthMode mode,
                               std::uint64_t titleId = 0,
                               AccountUid uid = {});
    /// Lock settings guard: hold a code change until the current code is entered.
    void beginLockSettingsVerify(const std::string& uidHex);
    void applyPendingLockChange();
    bool lockViewActive() const { return m_lockViewActive; }
    void applyLockScreenClockFont();
    // Reload the app's normal/small faces from Config::uiFontId. Every widget
    // holds a pointer to these two Font objects, so one reload restyles the
    // whole menu, the clock included.
    void applyUiFont();
    /// Console battery percent/charging from libnx or the daemon, pushed to
    /// every widget that shows it.
    void applyConsoleBatteryStatus(int percent, bool charging);
    void refreshLockClockFontEntries();
    void restoreFocusAfterLock();
    void pollSleepNotifications();
    void onUpdateAwake(float dt);
    void tickFrameTap(float dt, bool scrolling);
    // Soft-land back to normal browse radius after a Frame Tap headroom reclaim.
    void restoreFrameTapBrowse(const char* reason);
    // Free GPU icon/poster memory before resume/launch so FT can remount.
    void reclaimForFrameTapLaunch(const char* reason);
    // Clamp GpuDevice refuse headroom to free − UI reserve (never brick chrome).
    void applyFrameTapHeadroom(bool preferHigherTarget);
    // Temporary soak inventory — gated by sdmc:/config/SwitchU/mem_inventory.
    void tickMemInventory(float dt);
    void logMemInventory(const char* tag);
    // One line that splits the image budget by consumer: icons vs posters in the
    // streamer pool, hero/logo sets, wallpaper, fonts, and the remainder.
    void logGpuBreakdown(const char* tag);
    void releaseLeaveSplashGpu(const char* reason);
    void closeQuickSettings();
    void createThemeShop();
    void createGameOptions();
    void createFolderOptions();
    void createAutoThemeScreen();
    void openAutoThemeSettings();
    void refreshAutoThemeSummary();
    void pushGeoDisplayToScreen();
    void createControllerTest();
    void reloadThemePresets();
    // rebuildTab=false: update selection/tints without rebuildCurrentTab (Apply path).
    void refreshThemeShopState(bool rebuildTab = true);
    std::vector<ThemeShopScreen::ThemeShopEntry> buildThemeShopEntries();
    std::vector<ThemeShopScreen::ThemeShopEntry> buildIconPackEntries();
    const std::string& resolvedIconPackId() const;
    // resolvedIconPackId() stats the active pack directory. HOME asks for it
    // every frame for the hero-contrast tint, so cache the answer until the
    // configured pack id changes.
    mutable std::string m_resolvedIconPackInput;
    mutable std::string m_resolvedIconPackCache;
    mutable bool m_resolvedIconPackValid = false;
    std::string iconsDirectoryForPack(const std::string& packId) const;
    void applyIconPack(const std::string& packId);
    void syncColourIconContrast();
    // Apply rematched Match-theme HSL to sidebar state before reloadAssets.
    void applyActivePackHslToSidebar();
    // Recompute HSL pivots for packs with Match theme when accent colours change.
    // syncSidebar=false: config/shop only (Activate rematches before one sidebar bake).
    void rematchIconPackTintsToTheme(bool syncSidebar = true);
    void reloadSidebarIcons();
    std::string resolveActiveIconGlyphPath(const char* fileName) const;
    void startThemePackageTransfer(const ThemeCatalogClient::Entry& entry, bool installMode);
    void syncThemePackageTransfer();
    // Icon shop: installs a catalog pack (reusing the theme transfer slot).
    void startIconPackTransfer(const ThemeCatalogClient::IconEntry& entry, bool applyAfter);
    const ThemeCatalogClient::IconEntry* findCatalogIconEntry(const std::string& packId) const;
    void removeIconPack(const std::string& packId);
    // Older theme packages ship assets/icons; move them into the shared icon
    // directory so they behave exactly like a downloaded pack.
    void extractThemeIconPack(const std::string& packId, const std::string& themeRoot);
    void activateThemePreset(ThemePreset* preset, bool applyBundledSound);
    void applyAutoThemeConfig();
    void evaluateAutoTheme(bool force);
    void maybeFetchGeoLocation();
    void pollGeoLocationFetch();
    std::string resolveSoundPresetId(const std::string& preset) const;
    void loadSoundPreset(const std::string& preset);
    void changeSoundPreset(const std::string& preset);
    std::vector<std::string> scanAvailablePresets();
    void loadMenuLayout();
    void saveMenuLayout();
    // Settings must never rearrange the personal HOME layout. The slots shown
    // when the panel opens are saved up front and held so a rebuild behind the
    // panel cannot move icons; on close the held arrangement is restored.
    void beginHomeLayoutHold();
    void endHomeLayoutHold();
    bool quiesceWritersForPowerAction();
    // Coalesce config writes off the UI thread. Settings sliders call this on
    // every step; the write starts after the drag settles or the future frees.
    void requestConfigSave(float delaySec = 0.12f);
    void tickConfigSave(float dt);
    void reapConfigSaveFuture();
    void startConfigSaveTask();
    void applyMenuLayoutToPending(std::vector<PendingApp>& apps);
    void startEditGhost(GlossyIcon* sourceIcon);
    nxui::Texture* adoptEditGhostTexture(GlossyIcon* sourceIcon);
    void detachEditSourceIcon();
    void reattachEditSourceIcon();
    void stopEditGhost();
    void updateEditGhost(float dt);
    // Re-anchor move-mode placement after the grid model changes (folder
    // open/close, rebuild). preferEmptySlot is used when dropping into a
    // folder so the cursor starts on a free cell instead of a stale root index.
    void syncEditPlacementAfterModelChange(bool preferEmptySlot);
    bool commitEditModePlacement();
    bool activateEditModeTarget();
    // Multi-cell folders only store Folder at the top-left; other cells are
    // WidgetContinuation. Resolve any cell inside the footprint to that anchor
    // so drop / hover-open / cursor highlight work across the whole folder.
    int resolveEditFolderDropAnchor(int cell) const;
    bool moveFocusedIcon(nxui::FocusDirection dir);
    void enterEditMode();
    void exitEditMode();
    void bindEditActions(GlossyIcon* icon);
    void unbindEditActions();
    bool isEditableIcon(nxui::Widget* w) const;
    void announceFocusedWidget(nxui::Widget* w);
    std::string accessibilityContextFor(nxui::Widget* w) const;
    std::string accessibilityActionsFor(nxui::Widget* w) const;

    void toggleAppLayoutMode();
    void setAppLayoutMode(AppLayoutMode mode);
    // User-facing HOME presets: Carousel, Shelf, Showcase, Poster Wall,
    // Deck, Cover and Metro.
    void setHomeLayoutPreset(HomeLayoutPreset preset);
    HomeLayoutPreset homeLayoutPreset() const { return m_homeLayout; }
    // Switch HOME look: true when the Switch preset owns the root HOME screen.
    bool switchHomeLayoutActive() const;
    // Wii U HOME look: true when the Wii U preset owns the root HOME screen.
    bool wiiuHomeLayoutActive() const;
    // Wii channel layout: true when the Wii preset owns the root HOME screen.
    bool wiiHomeLayoutActive() const;
    // Applies/removes the Switch/Wii U/Wii background, sidebar, HUD and theme.
    void syncSwitchPresentation();
    // Wii U page dots, page arrows, focused-name bubble and avatar badge.
    void renderWiiUHomeOverlay(nxui::Renderer& ren);
    // Wii curved bottom bar with Wii button, SD icon, clock/date and mail.
    void renderWiiHomeOverlay(nxui::Renderer& ren);
    nxui::Rect wiiuPageArrowRect(int dir) const;
    // Toggleable Wii-style hand pointers, one per connected controller.
    struct HomePointerState {
        nxui::Vec2 pos{0.f, 0.f};
        nxui::Vec2 vel{0.f, 0.f};
        float age = 99.f;
        float pulse = 0.f;
        bool initialized = false;
        // Gyro aiming state: gravity direction in sensor space and rest drift.
        float downX = 0.f, downY = 0.f, downZ = 1.f;
        float gyroBiasX = 0.f, gyroBiasY = 0.f, gyroBiasZ = 0.f;
        float gyroRestSec = 0.f;
        bool downReady = false;
        // Wii-style pointing: focus follows the icon under the hand when the
        // pointer moves onto a new icon. The initial resting position waits
        // for the first real pointer movement before it takes focus.
        int lastHoveredGlobal = -1;
        bool everMoved = false;
    };
    HomePointerState m_homePointers[4];
    float m_pointerEdgeHold = 0.f;
    float m_pointerEdgeCooldown = 0.f;
    float m_pointerLineStep = 0.f;
    int m_pointerEdgeDir = 0;
    bool homePointerAllowed() const;
    void updateHomePointers(float dt);
    void renderHomePointers(nxui::Renderer& ren);
    int pointerHoverGlobalIndex(int slot) const;
    AppletButton* pointerShortcutAt(int slot) const;
    bool pointerEngagedAt(int slot) const;
    bool activatePointerShortcut(int slot);
    bool activatePointerHoveredTile(int slot);
    void updatePointerEdgeScroll(float dt);
    void applyHomeLayoutTilePresentation();
    // Flip-Grip portrait: swap the logical canvas, projection and grid packing.
    void applyHomeOrientation(HomeOrientation orientation, bool persist = false);
    // Re-apply the saved orientation after a canvas/operation-mode change.
    void applyHomeOrientationState(bool persist = false);
    void cycleHomeOrientation();
    HomeOrientation homeOrientation() const { return m_layoutMetrics.orientation; }
    int effectiveGridColumns() const {
        if (m_homeLayout == HomeLayoutPreset::WiiU && m_openFolderId == 0
            && !m_layoutMetrics.isPortrait())
            return std::clamp(m_config.wiiuGridColumns, 3, 6);
        return m_layoutMetrics.gridColumns(m_config.gridColumns);
    }
    int effectiveGridRows() const {
        if (m_homeLayout == HomeLayoutPreset::WiiU && m_openFolderId == 0
            && !m_layoutMetrics.isPortrait())
            return std::clamp(m_config.wiiuGridRows, 2, 4);
        return m_layoutMetrics.gridRows(m_config.gridRows);
    }
    // Saved tile spans that cannot pack the active grid shrink (4x2 -> 2x2 on
    // portrait 3x5); the stored size is left alone.
    switchu::widgets::WidgetSize fitHomeTileSize(switchu::widgets::WidgetSize size) const;
    // HOME grid band in the active logical canvas.
    float homeGridRectW() const;
    float homeGridRectH() const;
    float homeTileAspectFor(std::uint64_t titleId) const;
    // Fan is a HOME-only single-row shape: never active in Grid view or inside
    // a folder. One predicate keeps every presentation path in agreement.
    bool fanHomeActive() const;
    // Apply Fan's card shape and poster frame to an app, folder or widget tile.
    void applyFanPresentation(GlossyIcon& icon) const;
    // Keeps the Change View button's single-row state in sync with the view.
    void syncLayoutFlipState();
    // Poster tiles + icon-loader preference for single-row and Poster Wall.
    void syncSingleRowPosterPresentation(bool forceReloadIcons = false);
    bool preferPosterForMode(AppLayoutMode mode) const;
    // Posters / heroes down: Battery Saver, or Frame Tap mapping its capture
    // memory. A viewer merely watching HOME keeps the art.
    bool frameTapArtSuppressed() const;
    // NeedHeadroom that free memory already covers (logs when true).
    bool frameTapHeadroomCoveredWithoutReclaim(std::uint32_t needMb) const;
    // Present at start: a connected viewer always gets the hard reclaim again.
    static constexpr const char* kFtViewerReclaimFlag =
        "sdmc:/config/SwitchU/ft_viewer_reclaim";
    bool m_ftViewerReclaimForced = false;
    void beginLayoutArtPrefetch();
    void beginVisibleArtWait();
    void commitPendingLayoutVisuals();
    // Grid→single-row slim morph: reuse icons, no completeDisplayModelApply /
    // neighbor art burst. False → full rebuild (edit / line→grid / mismatch).
    bool tryCommitInPlaceLayoutMorph(std::uint64_t focused);
    void updateLayoutTransition(float dt);
    void layoutPrefetchWindow(int& page, int& pageSize) const;
    void configureDynamicLineNavigation(bool animateSidebar = true);
    void cycleSortMode();
    std::string sortModeLabel() const;
    AppLayoutMode appLayoutMode() const { return m_appLayoutMode; }

#ifdef SWITCHU_MENU
    void refreshAppList();
    void finalizeRefresh();
    void handleSystemAction(SysAction a);
    void showGameContextMenu(GlossyIcon* icon);
#endif
    // Opens the same per-game screen from the HOME info card's "..." circle.
    void openInfoCardGameOptions();

    nxui::Font  m_fontNormal;
    nxui::Font  m_fontSmall;
    nxui::Font  m_fontIcons;

    GridModel    m_model;
    nxui::Theme  m_theme;
    // Dark Switch System Settings palette handed to overlays while the Switch
    // HOME preset is active. Kept apart so leaving the preset restores m_theme.
    nxui::Theme  m_switchSettingsTheme;
    // HUD / sidebar / hint colors — usually mirrors m_theme, but may swap to
    // Theme::dark()/light() while a full-opacity hero needs contrast.
    nxui::Theme  m_homeChrome;
    const nxui::Theme* uiChromeTheme() const {
        return switchHomeLayoutActive() ? &m_switchSettingsTheme : &m_theme;
    }
    enum class HeroChromeAdapt : std::uint8_t { Off, ForceDark, ForceLight };
    HeroChromeAdapt m_heroChromeAdapt = HeroChromeAdapt::Off;
    switchu::services::ClockService m_clockService;
    switchu::services::AutoThemeService m_autoTheme;
    switchu::services::FrameTapStatus m_frameTapStatus;
    // True while a Frame Tap headroom request has raised the GPU refuse floor.
    bool                     m_ftHeadroomRaised = false;
    // Time since the viewer disconnected, used to return headroom to default.
    float                    m_ftViewerGoneSec = 0.f;
    static constexpr float   kFtViewerGoneResetSec = 4.f;
    // After NeedHeadroom reclaim+ACK, skip another hard reclaim for the FT
    // anti-thrash interval (~30 s). Visuals refill after the donor grace; this
    // hold must not suppress heroes or folder covers.
    bool                     m_ftHeadroomHoldActive = false;
    float                    m_ftHeadroomHoldSec = 0.f;
    static constexpr float   kFtHeadroomHoldSec = 30.f;
    // Keep focus-only only long enough for FT donor map; full 30s hold stays
    // ACK-only (no re-reclaim). Soak: 30s at cap=0 → empty until visited then dump.
    static constexpr float   kFtRemountBrowseGraceSec = 2.5f;
    // After Applet-heap shrink, wait longer before ±3 refill so the donor map
    // isn't racing icon uploads (stuck-spinner soak).
    static constexpr float   kFtDonorMapBrowseGraceSec = 6.f;
    bool                     m_ftRemountBrowseRestored = false;
    // Boot only: window often opens before FT's vi mitm. Arm when FT is absent
    // at first probe; skip on HOME return (process restart with mitm already up).
    // See GpuDevice::remountDisplayForCaptureMitm.
    bool                     m_ftCaptureRemountProbed = false;
    bool                     m_ftCaptureRemountNeeded = false;
    // FT's need_capture_remount asked for a remount; polled, never opened per frame.
    bool                     m_ftAsksRemountFile = false;
    float                    m_ftRemountFilePollSec = 0.f;
    bool                     m_ftCaptureRemountDone = false;
    // Normal-path idle: drip-destroy unbound streamer MemBlocks.
    float                    m_streamerIdleSec = 0.f;
    int                      m_streamerIdleLastPage = -1;
    int                      m_streamerIdleLastFocus = -1;
    static constexpr float   kStreamerIdleReleaseSec = 8.f;
    // Settle time after the last page/focus change before freed icon art is
    // given back; keeps a couple of slots for one back-step, then drops them.
    static constexpr float   kStreamerSettleSec = 2.5f;
    static constexpr int     kStreamerIdleHoldSlots = 2;
    // Presence of this file enables periodic [mem] inventory lines (delete to stop).
    static constexpr const char* kMemInventoryFlag =
        "sdmc:/config/SwitchU/mem_inventory";
    float                    m_memInventoryAccumSec = 0.f;
    bool                     m_memInventoryEnabled = false;
    bool                     m_gpuBreakdownLogged = false;
    float                    m_gpuBreakdownWaitSec = 0.f;
    float                    m_memInventoryRecheckSec = 0.f;
    static constexpr float   kMemInventoryIntervalSec = 15.f;
    static constexpr float   kMemInventoryFlagRecheckSec = 5.f;
    float                    m_autoThemeCheckTimer = 0.f;

    struct GeoFetchResult {
        bool ok = false;
        double lat = 0.0;
        double lon = 0.0;
        std::string city;
    };
    std::future<void>        m_geoFetchFuture;
    std::shared_ptr<GeoFetchResult> m_geoFetchResult;
    bool                     m_geoFetchInFlight = false;

    std::string              m_activePresetName = "Default Light";
    ThemeColorSet            m_activeColors;
    nxui::ThemeMode          m_activeMode = nxui::ThemeMode::Light;
    std::vector<ThemePreset> m_allPresets;
    ThemePreset              m_effectivePreset;

    std::shared_ptr<WaraWaraBackground> m_background;
    std::shared_ptr<IconGrid>          m_grid;
    std::shared_ptr<SelectionCursor>   m_cursor;
    std::shared_ptr<DateTimeWidget>    m_clock;
    std::shared_ptr<LayoutFlipButton>  m_layoutFlip;
    std::shared_ptr<OrientationButton> m_orientationBtn;
    std::shared_ptr<BatteryWidget>     m_battery;
    std::shared_ptr<TitlePillWidget>   m_titlePill;
    std::shared_ptr<HomeInfoCard>      m_infoCard;
    std::shared_ptr<SwitchHomeChrome>  m_switchHomeChrome;
    std::shared_ptr<LaunchAnimation>   m_launchAnim;
    std::shared_ptr<OverlayDialog>     m_userSelect;
    std::shared_ptr<OverlayDialog>     m_dialog;
    std::shared_ptr<QuickSettingsOverlay> m_quickSettings;
    // Quick Settings mirrors the YouTube Music service while a track plays
    // there; the music transport callbacks route to that service in this state.
    bool          m_switubeMusicActive = false;
    bool          m_switubeMusicShuffle = false;
    unsigned      m_switubeMusicRepeat = 0; // SwitubeRepeatMode value
    // One boot attempt at most, so a failed match never loops.
    bool          m_ytResumeArmed = false;
    bool          m_ytResumeDone = false;
    bool          m_ytResumeBrowseSent = false;
    bool          m_ytResumeBusy = false;
    bool          m_ytResumePlaySent = false;
    float         m_ytResumeDelay = 0.f;
    float         m_ytResumeElapsed = 0.f;
    float         m_ytResumeTimer = 0.f;
    std::string   m_ytResumeTitle;
    std::string   m_ytResumeArtist;
    std::shared_ptr<ContextMenu>       m_contextMenu;
    std::shared_ptr<ProgressDialog>    m_progressDialog;
    std::shared_ptr<SettingsScreen>    m_settings;
    std::shared_ptr<ThemeShopScreen>   m_themeShop;
    std::shared_ptr<GameOptionsScreen> m_gameOptions;
    std::shared_ptr<AllAppsScreen> m_allAppsScreen;
    void createAllAppsScreen();
    void openAllApps();
    std::vector<std::uint8_t> loadAllAppsIconData(std::uint64_t titleId);
    std::vector<std::uint64_t> allAppsFavouriteIds() const;
    void setAllAppsFavourite(std::uint64_t titleId, bool favourite);
    std::vector<std::uint64_t> allAppsRecentIds() const;
    void rememberAllAppsFocus();
    void refreshAllAppsMovement();
    std::shared_ptr<SteamGridDbPickerScreen> m_steamGridDbPicker;
    std::shared_ptr<WallpaperPickerScreen> m_wallpaperPicker;
    std::shared_ptr<LocalImagePickerScreen> m_localImagePicker;
    std::shared_ptr<HeroCustomizeScreen> m_heroCustomize;
    std::shared_ptr<FolderOptionsScreen> m_folderOptions;
    std::shared_ptr<AutoThemeScreen>   m_autoThemeScreen;
    std::shared_ptr<ControllerTestScreen> m_controllerTest;
    std::shared_ptr<ProfileCarouselScreen> m_profileCarousel;
    std::shared_ptr<LockScreen> m_lockScreen;
    switchu::lockauth::LockAuthStore m_lockAuthStore;
    std::shared_ptr<switchu::lockauth::LockAuthOverlay> m_lockAuthOverlay;
    int m_lockAuthPendingMode = 0; // enroll target while verifying guard
    enum class LockAuthFlow : std::uint8_t {
        None,
        Unlock,
        Enroll,
        Disable,
        ChangeGuard,
    };
    LockAuthFlow m_lockAuthFlow = LockAuthFlow::None;
    std::function<void()> m_lockAuthPendingAfterVerify;
    bool m_lockAuthResumeIntent = false;
    bool m_lockAuthPasswordConfirm = false;
    std::string m_lockAuthPasswordFirst;
    int m_lockAuthPasswordFails = 0;
    float m_lockAuthPasswordLockout = 0.f;
    void syncLockAuthToThemeShop();
    void beginLockAuthEnroll(int mode);
    void beginLockAuthDisable();
    bool gateLockAuthSettingsChange(std::function<void()> afterVerify);
    void handleLockAuthDone(switchu::lockauth::LockAuthOverlay::PendingAction action);
    void promptLockAuthPassword();
    void handleLockAuthPasswordAccepted(const std::string& value);
    void handleLockAuthPasswordCancelled();
    bool beginLockAuthOverlayOrPassword(switchu::lockauth::Mode mode, bool resumeIntent);
    std::vector<switchu::lockfonts::Entry> m_lockClockFontEntries;
    std::vector<switchu::lockfonts::Entry> m_uiFontEntries;
    nxui::Widget* m_lockReturnFocus = nullptr;
    std::uint64_t m_lockReturnTitleId = 0;
    int m_lockExitCursorHoldFrames = 0;
    bool m_lockViewActive = false;
    bool m_parentalLockActive = false; // PlayGuard / stock pctl play-timer lockout
    // Settings guard state (Lock Sign-in's guarded settings, fork dialect).
    bool m_lockSettingsVerified = false;
    bool m_lockVerifySettings = false;
    bool m_pendingLockChange = false;
    bool m_pendingLockEnabled = false;
    std::string m_pendingLockUid;
    std::string m_pendingLockCode;
    bool m_lockGuardPending = false;
    std::optional<AccountUid> m_lockEntryUidRestore;
    bool m_lockEntryPending = false;
    bool m_lockProfileSelectActive = false;
    bool m_lockAfterProfilePick = false;
    bool m_lockEntryInstant = false;
    std::optional<AccountUid> m_lockEntryUid;
    bool m_bootProfileChosen = false;
    bool m_bootProfileEnterLock = true;
    std::optional<AccountUid> m_bootProfileUid;
    nxui::Widget* m_lockEntryReturnFocus = nullptr;
    // Daemon-forwarded Console/Handheld. Authoritative: a library applet's
    // appletGetOperationMode() cache can stay frozen on its launch mode.
    int m_lastOperationMode = -1;
    int m_lastAppletOperationMode = -1;
    bool m_dockedNow = false;   // resolved docked layout currently applied
    bool m_dockedReflowPending = false;
    int m_baseIconScale = 100;
    int m_baseShortcutScale = 100;
    bool m_sidebarBootNudge = true;      // pending one-shot startup resize nudge
    int m_sidebarBootNudgeFrames = 20;   // let the menu settle before nudging
    float m_sleepHoldSec = 0.f;
    std::shared_ptr<TextEntryScreen>      m_textEntry;

    nxui::Texture m_gameCardTex;
    nxui::Texture m_pointerTex;
    nxui::Texture m_pointerPlayerTex[3];
    nxui::Texture m_pointerShadowTex;
    bool m_pointerTexturesLoaded = false;
    void loadPointerTextures();
    nxui::Texture m_batteryConsoleTex;
    nxui::Texture m_batteryJoyconLeftTex;
    nxui::Texture m_batteryJoyconRightTex;
    nxui::Texture m_batteryProTex;
    // Joy-Con rail tint for the Batteries widget glyph (neon blue / red).
    nxui::Color m_batteryRailLeft{0.043f, 0.725f, 0.902f, 1.f};
    nxui::Color m_batteryRailRight{0.902f, 0.f, 0.071f, 1.f};

    std::shared_ptr<nxui::Box> m_bgLayer;
    std::shared_ptr<nxui::Box> m_contentLayer;
    std::shared_ptr<nxui::Box> m_overlayLayer;
    bool m_fullscreenHomeHidden = false;
    bool m_launchContentHidden = false;
    std::shared_ptr<nxui::Box> m_topHud;
    std::shared_ptr<nxui::Box> m_leftSidebar;
    std::shared_ptr<nxui::Box> m_rightSidebar;
    std::shared_ptr<ProfileLockButton> m_profileLock;
    std::shared_ptr<FolderBackdrop> m_folderBackdrop;
    std::shared_ptr<SteamGridDbBackdrop> m_steamGridDbBackdrop;
    std::shared_ptr<FolderZoom>     m_folderZoom;
    nxui::Rect                      m_folderZoomOriginRect{};
    std::shared_ptr<nxui::GlassPanel> m_folderHeader;
    std::shared_ptr<nxui::Label> m_folderHeaderLabel;
    std::vector<HomeProfile> m_profiles;
    bool m_profilesComplete = false;
    nxui::AnimatedFloat m_folderHeaderAnim{0.f};
    nxui::Rect m_folderHeaderRest{410.f, 78.f, 460.f, 58.f};

    AudioManager m_audio;
    AccessibilityManager m_accessibility;
    std::future<void>    m_audioFuture;
    std::future<void>    m_configSaveFuture;
    bool                 m_configSaveDeferred = false;
    bool                 m_configSaveScheduled = false;
    float                m_configSaveDelaySec = 0.f;
    std::future<void>    m_themeDeleteFuture;
    bool                 m_audioStarted = false;
    bool  m_audioPlaybackRestorePending = false;
    bool  m_audioSeekAfterHoldoff = false;
    int   m_audioPlaybackRestoreDelayFrames = 0;
    bool                 m_musicFadeActive = false;
    std::vector<std::string> m_availablePresets;
    bool                 m_presetChangePending = false;
    std::string          m_loadedSoundPreset;
    std::string          m_pendingSoundPreset;
    // After a theme sound swap / merge, delay Mix_PlayMusic off the Apply frame.
    bool                 m_themeMusicStartPending = false;
    int                  m_themeMusicStartDelayFrames = 0;
    int                  m_themeMusicStartTrackIndex = 0;
    bool                 m_themeMusicMergePending = false;
    bool                 m_themeMusicMergePlay = false;
    int                  m_themeMusicMergeFirstIndex = 0;

    struct ThemePackageTransferShared {
        std::mutex mutex;
        ThemeTransferState state;
        std::string themeId;
        bool installMode = false;
        bool isIconPack = false;
        std::string destinationPath;
        std::uint64_t revision = 0;
    };

    struct SteamGridDbApplyProgressShared {
        std::mutex mutex;
        std::atomic<bool> cancelRequested{false};
        std::string message;
        float progress01 = 0.f;
        std::uint64_t revision = 0;
    };

    struct UnnamedSoftwareDeleteProgress {
        std::mutex mutex;
        std::string message;
        float progress01 = -1.f;
        std::uint64_t revision = 0;
    };

    void raiseProgressDialogAboveOverlays();
    void cancelSteamGridDbApply();

    nxui::ThreadPool m_threadPool{2};
    SidebarManager  m_sidebar;
    AppletLauncher  m_launcher;
    AppListLoader   m_appLoader;
    IconStreamer    m_iconStreamer;
    SystemMessages  m_sysMsg;
    switchu::navigation::MenuNavigator m_navigator;

    bool m_showDebugOverlay  = false;
#ifdef SWITCHU_DEBUG_UI
    std::unique_ptr<DebugImGuiOverlay> m_debugOverlay;
#endif
    bool m_showWireframe     = false;
    // Console sleep: set by the daemon's sleep notification, cleared on wake.
    bool m_systemAsleep      = false;
    bool m_musicWasPlayingBeforeSleep = false;
    // After recreateSwapchain, underscan / music / cursor run over a few frames
    // so a hang in any of them still leaves "console awake" + step logs.
    int  m_wakePostSwapchainFrames = 0;
    // Mix_PlayMusic on the wake frame soft-locks the UI thread (Lock frozen).
    // Count down after unlock (or after wake when Lock is off), then restore.
    int  m_wakeMusicResumeFrames = 0;
    bool m_editMode          = false;
    // Same-frame A after edit place: icon action exits edit, then bubbled root
    // A would arm Activate and open/launch the tile — suppress that press.
    bool m_editPlacementConsumedA = false;
    int  m_editSourceIndex   = -1;
    int  m_editTargetIndex   = -1;
    int  m_editOriginRootSlot = -1;
    int  m_editOriginFolderIndex = -1;
    std::uint32_t m_editOriginFolderId = 0;
    std::uint64_t m_editHeldTitleId = 0;
    std::string m_editHeldTitle;
    GlossyIcon* m_editBoundIcon = nullptr;
    GlossyIcon* m_editSourceIcon = nullptr;
    std::shared_ptr<GlossyIcon> m_editGhostIcon;
    std::unique_ptr<nxui::Texture> m_editGhostTexture;
    nxui::Rect m_editGhostTargetRect {0.f, 0.f, 0.f, 0.f};
    nxui::AnimatedRect m_editGhostRect;
    bool m_editGhostRectInit = false;
    float m_editGhostPulse = 0.f;
    // Touch drag: the ghost follows the finger instead of snapping to slots.
    bool m_editGhostTouchFollow = false;
    nxui::Vec2 m_editGhostTouchPos {0.f, 0.f};
    // Dragging past the grid edge flips pages; holding keeps flipping.
    float m_editDragEdgeHold = 0.f;
    int   m_editDragEdgeDir = 0;
    // Dragging a game over a folder tile opens it after a short hover.
    float m_editDragFolderHold = 0.f;
    // Countdown while the hover-opened folder swaps in.
    float m_editDragFolderOpenWait = 0.f;
    std::vector<uint64_t> m_layoutSlots;          // canonical landscape
    std::vector<uint64_t> m_portraitLayoutSlots;  // when separatePortraitLayout
    std::vector<uint64_t> m_derivedPortraitSlots; // ephemeral dense projection
    // The A-Z / Recent grid as shown (empty when the personal layout is shown).
    std::vector<uint64_t> m_lastProjectedSlots;
    std::unordered_map<std::uint64_t, switchu::widgets::WidgetSize> m_gameSizes;
    std::unordered_map<std::uint64_t, int> m_gameAspects;
    bool m_layoutDirty = false;
    // Slots captured while Settings is open; see beginHomeLayoutHold().
    std::vector<uint64_t> m_homeLayoutHold;
    bool m_homeLayoutHoldActive = false;
    struct FolderCoverCacheEntry {
        std::unique_ptr<nxui::Texture> texture;
        bool preferPoster = false;
    };
    std::unordered_map<std::uint64_t, FolderCoverCacheEntry> m_folderCoverCache;
    std::unordered_map<std::uint64_t, std::unique_ptr<nxui::Texture>> m_folderPeekCache;
    // Baked 2×3 folder mosaics (GPU), keyed by folderId.
    std::unordered_map<std::uint32_t, std::unique_ptr<nxui::Texture>> m_folderPeekCompositeCache;
    struct FolderPeekCompositeBakeState {
        std::uint32_t folderId = 0;
        switchu::folders::Folder folderSnapshot{};
        switchu::folders::peek_composite::BakedImage image;
        std::atomic<bool> cancelled{false};
        bool failed = false;
        long elapsedMs = 0;
    };
    struct PendingFolderPeekCompositeBake {
        std::shared_ptr<FolderPeekCompositeBakeState> state;
        std::future<void> future;
    };
    std::vector<PendingFolderPeekCompositeBake> m_pendingFolderPeekComposites;
    std::unordered_set<std::uint32_t> m_folderPeekCompositeBakeQueued;
    // titleIds whose peek pointers currently alias a streamer/grid Texture
    // (not owned by m_folderPeekCache). Must be promoted before art swaps.
    std::unordered_set<std::uint64_t> m_folderPeekBorrowed;
    switchu::folders::FolderStore m_folderStore;
    switchu::widgets::WidgetStore m_widgetStore;
    std::uint64_t m_recentWidgetAssetTitleId = 0;
    std::uint64_t m_recentWidgetLoadedTitleId = 0;
    std::unique_ptr<nxui::Texture> m_recentWidgetHero;
    std::unique_ptr<nxui::Texture> m_recentWidgetLogo;
    std::unique_ptr<nxui::Texture> m_recentWidgetIcon;
    struct RecentWidgetAssetDecodeState {
        std::uint64_t titleId = 0;
        steamgriddb::artwork::DecodedImage hero;
        steamgriddb::artwork::DecodedImage logo;
        IconStreamer::DecodedIcon icon;
        std::atomic<bool> cancelled{false};
        std::int64_t elapsedMs = 0;
    };
    std::shared_ptr<RecentWidgetAssetDecodeState> m_recentWidgetAssetDecode;
    std::shared_ptr<RecentWidgetAssetDecodeState> m_recentWidgetAssetReady;
    std::future<void> m_recentWidgetAssetFuture;
    int m_recentWidgetAssetUploadStage = 0;
    struct GameArtworkTextures {
        std::unique_ptr<nxui::Texture> hero;
        std::unique_ptr<nxui::Texture> logo;
        std::unique_ptr<nxui::Texture> poster;
    };
    std::unordered_map<std::uint64_t, GameArtworkTextures> m_gameArtwork;
    struct GameArtworkDecodeState {
        std::uint64_t titleId = 0;
        bool wantWide = false;
        bool wantTall = false;
        steamgriddb::artwork::DecodedImage hero;
        steamgriddb::artwork::DecodedImage logo;
        steamgriddb::artwork::DecodedImage poster;
        std::atomic<bool> cancelled{false};
        std::int64_t elapsedMs = 0;
    };
    std::vector<std::uint64_t> m_gameArtworkDecodeQueue;
    std::shared_ptr<GameArtworkDecodeState> m_gameArtworkDecode;
    std::shared_ptr<GameArtworkDecodeState> m_gameArtworkReady;
    std::future<void> m_gameArtworkFuture;
    GameArtworkTextures m_gameArtworkUploadTextures;
    int m_gameArtworkUploadStage = 0;
    struct RetainedImagePin {
        std::string assetRef;
        std::string assetPath;
        std::shared_ptr<GlossyIcon> icon;
    };
    std::unordered_map<std::uint64_t, RetainedImagePin> m_retainedImagePins;
    int m_widgetAssetPage = -1;
    bool m_widgetAssetsWereSliding = false;
    std::uint32_t m_widgetAssetStreamTick = 0;
    std::vector<std::uint8_t> m_widgetAssetCurrentScratch;
    std::vector<std::uint8_t> m_widgetAssetKeepScratch;
    int m_consoleBatteryPercent = 0;
    bool m_consoleBatteryCharging = false;
    bool m_consoleBatteryKnown = false;
    std::vector<GlossyIcon::ControllerBattery> m_controllerBatteries;
    float m_controllerBatteryAge = 8.f;
    std::vector<AppEntry> m_allApps;
    // Parsed once per hiddenGames change instead of once per title lookup.
    mutable std::vector<std::uint64_t> m_hiddenTitleIdsCache;
    mutable std::string m_hiddenTitleIdsSource;
    mutable bool m_hiddenTitleIdsCacheValid = false;
    std::uint32_t m_openFolderId = 0;
    std::uint32_t m_requestedFolderId = 0;
    std::uint64_t m_folderOpenFocusTitleId = 0;
    /// Leave-splash folder restore deferred until HUD/layers exist (frosted capture).
    std::uint32_t m_leaveRestoreFolderId = 0;
    std::uint64_t m_leaveRestoreFolderFocus = 0;
    bool m_folderCaptureRequested = false;
    bool m_folderCaptureReady = false;
    bool m_folderClosing = false;
    bool m_folderOriginStale = false;
    bool m_gridSliding = false;

    // Prefetch correct icon/poster art, then morph (or reveal).
    enum class LayoutTransitionKind : std::uint8_t {
        Idle,
        PrefetchThenMorph,
        WaitForVisibleArt,
    };
    struct LayoutTransitionState {
        LayoutTransitionKind kind = LayoutTransitionKind::Idle;
        AppLayoutMode visualMode = AppLayoutMode::Grid;
        std::uint64_t focusId = 0;
        bool editing = false;
        float elapsed = 0.f;
        // Prefetch finished / fit-cache armed — ready to morph.
        bool commitNextFrame = false;
    };
    LayoutTransitionState m_layoutTransition{};
    // Focused title only — neighbours lazy-load after the morph.
    static constexpr float kLayoutArtPrefetchTimeout = 0.70f;
    bool m_pendingNeighborArtBurst = false;
    // Spread remaining folder peek/cover decodes across frames after morph.
    bool m_pendingFolderCoverFill = false;
    int m_pendingFolderCoverNext = 0; // legacy linear cursor (unused by outward fill)
    // Folders within this radius of focus were already warmed; fill skips them.
    // Negative = warm nothing yet (fill every folder, including focus).
    int m_pendingFolderCoverSkipRadius = 4;
    // Per-slot "already applied" so outward fill + focus-warm do not redo work
    // (including empty folders that legitimately have zero peeks).
    std::vector<std::uint8_t> m_folderCoverFillDone;
    int m_lastFolderPeekWarmFocus = -1;
    // Fast-return: arm folder peek fill after leave-splash handoff, not in buildGrid.
    bool m_armFolderCoverFillAfterSplash = false;
    // Extra frames after splash before peeks start (keeps first input frames free).
    int m_folderCoverFillDelayFrames = 0;
    // Keep D-pad/touch focus on the flip control across a view toggle.
    bool m_retainLayoutFlipFocus = false;
    void placeLayoutFlipButton();
    void wireLayoutFlipNavigation();
    void wireOrientationButtonNavigation();
    void syncOrientationButtonState();
    // True while a view toggle started from the Change View button must leave
    // focus on it: the grid rebuild must not hand focus to a tile and drag the
    // ring off the button and back.
    bool keepLayoutFlipFocus() const;
    void restoreLayoutFlipFocusIfNeeded();
    // Cursor snap when a layout morph just finished (index remap safety).
    bool m_wasLayoutMorphing = false;
    // Dynamic-line ring follows the row while it moves, then samples once at
    // rest instead of rebuilding the same rect every frame.
    bool m_lineCursorNeedsSample = false;
    // Grid-only: one page-empty scan per update, reused by arrows and hints.
    bool m_deletePageAvailableFrame = false;
    /// One-shot: next updateCursor places instantly (folder close / leave restore).
    bool m_snapHomeFocus = false;
    /// Hold instant cursor from leave preview until framebuffer capture finishes.
    bool m_leaveCaptureLockCursor = false;
    /// Temporarily force Teleport regardless of Theme Shop Cursor movement.
    bool m_forceCursorTeleport = false;
    bool m_savedCursorInstantMotion = false;

    void beginForcedCursorTeleport();
    void endForcedCursorTeleport();
    // Suppress neighbour hero/logo preload until morph + a beat of input settle.
    float m_deferBackdropPreloadSec = 0.f;
    // Focus/model the neighbour hero list was last built for. The HOME update
    // calls showFocusedSteamGridDbArtwork every frame, and rebuilding that list
    // when none of these changed is just allocator churn.
    int m_lastBackdropFocusIndex = -1;
    int m_lastBackdropModelCount = -1;
    std::uint64_t m_lastBackdropTitleId = 0;
    // After HOME return: keep paced hero prefetch for a few seconds past defer.
    float m_returnPreloadPaceSec = 0.f;

    int  m_touchHitIndex     = -1;
    bool m_touchInfoCard     = false;
    bool m_touchInfoCardMore = false;
    int  m_touchWiiUArrow    = 0;
    bool m_touchOnFocused    = false;
    bool m_touchEditDragActive = false;
    bool m_touchProfileLock = false;
    bool m_touchProfileLockWasFocused = false;
    int  m_deferredRefreshFrames = 0;
    bool m_refreshQueued         = false;
    int  m_refreshCooldownFrames = 0;
    bool m_asyncRefreshPending   = false;
    int  m_refreshPrevPage       = 0;
    std::uint64_t m_refreshPrevFocusTitleId = 0;

    AppConfig m_config;
    SteamGridDbManager m_steamGridDb;
    std::future<SteamGridDbManager::BrowseResult> m_steamGridDbBrowseFuture;
    std::vector<std::future<SteamGridDbManager::BrowseResult>> m_steamGridDbRetiredBrowses;
    std::uint64_t m_steamGridDbBrowseGeneration = 0;
    std::uint64_t m_steamGridDbBrowseFutureGeneration = 0;
    std::future<SteamGridDbManager::ApplyResult> m_steamGridDbApplyFuture;
    std::shared_ptr<SteamGridDbApplyProgressShared> m_steamGridDbApplyProgress;
    std::uint64_t m_steamGridDbApplyProgressUiRevision = 0;
    std::uint64_t m_steamGridDbUiRevision = 0;
    std::uint64_t m_steamGridDbLastCompletedTitleId = 0;
    bool m_steamGridDbWasRunning = false;
    HomeLayoutPreset m_homeLayout = HomeLayoutPreset::Carousel;
    HomeLayoutMetrics m_layoutMetrics;
    // separatePortraitLayout keeps the two arrangements apart; the one that is
    // not active rides along in its own vector.
    std::vector<uint64_t> m_landscapeLayoutSlots;
    AppLayoutMode m_appLayoutMode = AppLayoutMode::DynamicLine;
    bool m_settingsNeedRefresh        = false;
    std::string m_loadedRegularFontPath;
    std::string m_loadedSmallFontPath;
    std::string m_loadedGameCardPath;
    std::string m_loadedBackgroundImagePath;
    // Icon presentation + animated wallpaper plumbing (Settings -> Icons).
    void applyIconPresentation();
    // Pushes the Screen treatment tile-shadow sliders to HOME, Fan and All Apps.
    void applyIconShadows();
    // Shortcut buttons (sidebar + top strip): same radius scale as the
    // tiles, their own size setting.
    void applySidebarPresentation();
    void applyGameShortcuts();
    void launchPinnedTitle(std::uint64_t titleId);
    // Re-reads icon data for sockets that are still blank. The control cache is
    // written by the daemon, so a socket bound during boot can miss its icon.
    void refreshPinnedIcons();
    int m_pinIconRetryFrames = 0;
    int m_pinIconRetryAttempts = 0;
    void toggleGameShortcut(std::uint64_t titleId);
    void addGameShortcut(std::uint64_t titleId, int side);
    void removeGameShortcut(std::uint64_t titleId);
    bool isGameShortcutPinned(std::uint64_t titleId) const;
    bool isTitleHidden(std::uint64_t titleId) const;
    std::string customTitleFor(std::uint64_t titleId) const;
    std::pair<int, int> heroOffsetFor(std::uint64_t titleId) const;
    void setHeroOffset(std::uint64_t titleId, int xPercent, int yPercent);
    void setGameName(std::uint64_t titleId, const std::string& name);
    void applyDockedMode(bool docked);
    void hideGameFromHome(std::uint64_t titleId);
    void restoreGameToHome(std::uint64_t titleId);
    void refreshHiddenGamesState();
    void applyHudScale();
    void applyClockLayout();
    void applyHudTravel();
    // Push the strip reserve into the grid so tiles never sit under it.
    void syncGridShortcutInsets();
    // Bottom HOME card: position it on the live canvas and feed it the focused
    // game (cover, play time, version). Called every frame; it stays pinned to
    // the row's game while focus visits the surrounding HOME chrome.
    void layoutHomeInfoCard();
    void syncHomeInfoCard();
    float homeInfoCardTop() const;
    // Last value pushed into the grid band / play-time badges, so toggling the
    // Show game card setting rebuilds metrics once instead of every frame.
    bool m_infoCardApplied = true;
    std::uint64_t m_infoCardVersionTitleId = 0;
    std::string m_infoCardVersion;
    // Small version cache: readMeta opens a file, so revisiting the same tile
    // must not hit the SD card again while the row settles.
    std::unordered_map<std::uint64_t, std::string> m_infoCardVersionCache;
    // The card shows only square icon art. Icons and version metadata decode
    // off the frame path and stay in a small LRU cache, so scrolling back to a
    // game does not decode, read the SD card or upload it again. The card never
    // falls back to a tall poster.
    struct InfoCardIconLoad {
        IconStreamer::DecodedIcon icon;
        std::string version;
    };
    struct PendingInfoCardIcon {
        std::uint64_t titleId = 0;
        bool wantIcon = true;
        // ThreadPool::submit returns future<void>; the worker writes its result
        // into this shared slot before the future becomes ready.
        std::shared_ptr<InfoCardIconLoad> result;
        // Invalidating an icon cancels and drops the pending entry, so a late
        // worker result cannot put the old artwork back in the cache.
        std::shared_ptr<std::atomic<bool>> cancelled;
        std::future<void> future;
    };
    struct InfoCardIconEntry {
        std::unique_ptr<nxui::Texture> texture;
        std::string version;
    };
    nxui::Texture* homeInfoCardSquareIcon(std::uint64_t titleId);
    void ensureHomeInfoCardVersion(std::uint64_t titleId);
    void pollHomeInfoCardLoads();
    void startHomeInfoCardLoad(std::uint64_t titleId, bool wantIcon);
    void invalidateHomeInfoCardIcon(std::uint64_t titleId);
    std::unordered_map<std::uint64_t, InfoCardIconEntry> m_infoCardIconCache;
    std::vector<std::uint64_t> m_infoCardIconOrder;
    // Several loads may finish after a fast scroll. Keeping all of them avoids
    // waiting for a stale title before the new card icon can start.
    std::vector<PendingInfoCardIcon> m_infoCardIconLoads;
    std::vector<std::unique_ptr<nxui::Texture>> m_infoCardIconFree;
    // A missing icon retries after a short delay, not on every frame.
    std::unordered_map<std::uint64_t, double> m_infoCardIconRetryAt;
    // Last content pushed into the card. Rebuilding its strings/accessibility
    // text every frame caused hitching while the carousel moved.
    bool m_infoCardInfoValid = false;
    std::uint64_t m_infoCardInfoTitleId = 0;
    std::uint64_t m_infoCardInfoSeconds = 0;
    std::string m_infoCardInfoName;
    std::string m_infoCardInfoVersion;
    nxui::Texture* m_infoCardInfoCover = nullptr;
    bool m_infoCardInfoMore = false;
    // Applies the Show game name preference to the title capsule.
    void applyTitlePillVisibility();
    // Pushes both title nudges, the strip clearance and visibility at once.
    void applyTitlePillLayout();
    // Crisp / Smooth / Springy, pushed to the grid and the focus ring.
    void applyMotionStyle();
    // Style lab: applies the live chrome/focus/title/HUD/wallpaper values.
    void applyStyleSettings();
    void syncStyleSettingsToScreen();
    void saveLookPreset(int slot);
    void loadLookPreset(int slot);
    // Square tiles are a user override on the theme radius. Every icon creation
    // path has to go through this: a rebuild (wake from sleep, opening a folder,
    // a reflow) used to hand the tiles the rounded theme radius back.
    // Every UI radius is scaled by one setting so tiles, cursor, panels
    // and folders never disagree about how round the menu looks.
    float uiRadiusScale() const {
        return static_cast<float>(std::clamp(m_config.uiRadiusPct, 50, 200)) / 100.f;
    }
    float effectiveIconCornerRadius() const {
        if (m_config.iconCorners == 1)
            return 0.f;
        const float pct = static_cast<float>(std::clamp(m_config.iconCornerPct, 0, 100)) / 100.f;
        return m_theme.iconCornerRadius * pct * uiRadiusScale();
    }
    bool wallpaperReturnReloadExpected() const;
    void attemptWallpaperReturnReload();
    bool reloadAnimatedWallpaper(bool force = false);
    void rememberLoadedWallpaper(const std::string& path);
    void cycleWallpaper();
    void openWallpaperPicker();
    std::string m_loadedWallpaperPath;
    bool m_backgroundImageLoaded      = false;
    std::string m_pendingBackgroundImagePath;
    int m_backgroundImageRetryFrames = 0;
    int m_backgroundImageRetryAttempts = 0;
    bool m_forceThemeResourceReload   = false;
    // Accent override bookkeeping: the theme's own accent is the baseline, the
    // applied tint is remembered so it can be undone without reloading.
    nxui::Color m_accentBase {};
    nxui::Color m_accentBaseGlow {};
    nxui::Color m_appliedAccent {};
    bool        m_accentBaseValid = false;
    std::uint64_t m_gameOptionsTitleId = 0;
    std::uint32_t m_folderOptionsId = 0;
    nxui::Widget* m_contextMenuReturnFocus = nullptr;
    nxui::Widget* m_dialogReturnFocus = nullptr;
    DiscordService m_discord;
    std::shared_ptr<DiscordPanel> m_discordPanel;
    std::shared_ptr<YouTubeMusicScreen> m_youtubeMusic;
    std::shared_ptr<SongToast> m_songToast;
    bool m_songToastWatch = false;
    float m_songToastPoll = 0.f;
    std::string m_songToastTrack;
    bool m_discordTokenEntryPending = false;
    bool m_dialogWasActive            = false;
    bool m_suppressNextNavigateSfx    = false;
    bool m_pendingNetConnect          = false;
    int  m_deferredInitialAssetFrames = 0;
    bool m_webClockBootSyncStarted = false;
    int  m_webClockBootSyncDelayFrames = 0;
    int  m_webClockBootSyncFailures = 0;
    bool m_deferredStaticTextures = false;
    int  m_deferredReturnStaticStep = 0;
    bool m_sidebarDeferredLoad = false;
    int  m_sidebarChromeReloadStep = 0;
    float m_launchAssetWarmDelaySec = 0.f;
    bool m_launchAssetWarmPending = false;
    bool m_launchAssetsWarmed = false;
    int  m_deferredProfileFrames = 0;
    struct DeferredProfileList {
        std::vector<AccountUid> uids;
        Result result = 0;
    };
    std::shared_ptr<DeferredProfileList> m_deferredProfileList;
    std::future<void> m_deferredProfileListFuture;
    std::vector<AccountUid> m_pendingProfileUids;
    std::size_t m_pendingProfileIndex = 0;
    std::future<void> m_accessibilityFuture;
    bool m_accessibilityReady = false;
    std::uint64_t m_fastReturnStartupTick = 0;

    bool m_leaveCapturePending = false;
    std::function<void()> m_leaveCaptureAfter;
    bool m_leaveCaptureDeferred = false;
    std::function<void()> m_leaveCaptureDeferredAfter;
    std::uint64_t m_leaveCaptureDeferredSuspendedTitleId = 0;
    std::uint64_t m_leaveCaptureFocusTitleId = 0;
    LeaveFrameSession m_leaveSession;
    nxui::Texture m_leaveSplashTex;
    /// Poster uploaded for launch zoom when the grid tile shows icon/wide art.
    nxui::Texture m_launchPosterTex;
    enum class LeaveSplashPhase { None, Hold, Fade };
    LeaveSplashPhase m_leaveSplashPhase = LeaveSplashPhase::None;
    float m_leaveSplashHoldRemaining = 0.f;
    float m_leaveSplashFade = 0.f;
    bool m_leaveSplashDrawn = false;
    bool m_leaveMotionFrozen = false;
    bool m_leaveMotionFreezePending = false;
    bool m_wallpaperReturnRefreshPending = false;
    bool m_wallpaperReturnRetryPending = false;
    int m_wallpaperReturnReloadAttempts = 0;
    float m_wallpaperReturnRetryDelay = 0.f;
    static constexpr int kWallpaperReturnMaxReloadAttempts = 3;
    static constexpr float kWallpaperReturnRetryDelaySec = 0.25f;
    static constexpr float kLeaveSplashHoldDur = 0.06f;
    static constexpr float kLeaveSplashFadeDur = 0.25f;

    bool  m_audioInitPending = false;
    bool  m_audioHeldLogged  = false;
    bool m_fastReturnRequested = false;
    bool m_startLocked = false; // MenuStartMode::LockScreen with suspended game
    std::future<void> m_themePackageTransferFuture;
    std::future<void> m_softwareDeleteFuture;
    Result m_softwareDeleteResult = 0;
    std::uint64_t m_softwareDeleteTitleId = 0;
    std::string m_softwareDeleteTitle;
    bool m_softwareDeleteClosesGameOptions = false;
    std::future<void> m_unnamedSoftwareDeleteFuture;
    std::shared_ptr<UnnamedSoftwareDeleteProgress> m_unnamedSoftwareDeleteProgress;
    std::uint64_t m_unnamedSoftwareDeleteUiRevision = 0;
    bool m_unnamedSoftwareDeleteScanFailed = false;
    Result m_unnamedSoftwareDeleteScanRc = 0;
    int m_unnamedSoftwareDeleteFound = 0;
    int m_unnamedSoftwareDeleteRemoved = 0;
    int m_unnamedSoftwareDeleteFailed = 0;
    int m_unnamedSoftwareDeleteUnreadable = 0;
    std::vector<std::uint64_t> m_unnamedSoftwareDeletedIds;
    std::shared_ptr<ThemePackageTransferShared> m_themePackageTransfer;
    std::uint64_t m_themePackageTransferUiRevision = 0;
    std::uint64_t m_themePackageTransferHandledRevision = 0;
#ifdef SWITCHU_MENU
    switchu::smi::OperationOutcome m_startupFailure{};
#endif

    float m_returnFadeTimer = 0.f;
    // Ambient clock for Wii U / Wii HOME overlay motion (arrows, dots).
    float m_homeUiTime = 0.f;
    float m_tutorialStartupFadeTimer = 0.f;
    std::uint64_t m_tutorialStartupFadeDeadlineTick = 0;
    bool  m_tutorialStartupFade = false;
    // Profile / battery currently parked on the bottom strip row.
    bool m_hudTravelled = false;
    bool m_hintPanelInitialized = false;
    bool m_hintCapsulesInitialized = false;
    // Points at the widget that held focus when the hint row was last
    // refreshed. Any change means the user is still moving around, so the
    // idle fade restarts.
    const void* m_hintIdleFocus = nullptr;
    float m_hintIdleSeconds = 0.f;
    bool m_accessibilityToggleComboHeld = false;
    bool m_plusExitPending = false;
    float m_plusExitPendingTimer = 0.f;
    // >=0 while an armed HOME shortcut is pending; <0 idle.
    float m_pendingHomeChordSec[static_cast<std::size_t>(HomeChordShortcut::Count)] = {
        -1.f, -1.f, -1.f, -1.f, -1.f, -1.f, -1.f, -1.f,
        -1.f, -1.f, -1.f, -1.f, -1.f
    };
    // D-pad: fire once after this grace while held, then Application repeats.
    static constexpr float kHomeChordGraceSec = 0.08f;
    // L/R/Y/A/Plus/Minus: release under this = tap; hold longer = modifier.
    static constexpr float kHomeChordTapMaxSec = 0.35f;
    // ZL/ZR page on a clean tap and repeat while held. At the last page ZR's
    // existing add-page hold takes over instead.
    static constexpr float kPageHoldDelaySec = 0.50f;
    static constexpr float kPageHoldRepeatSec = 0.48f;
    static constexpr float kPageHoldRetrySec = 0.12f;
    int   m_pageHoldDir = 0;
    float m_pageHoldSec = 0.f;
    float m_pageHoldNextSec = 0.f;
    bool  m_pageHoldAddLock = false;
    nxui::AnimatedFloat m_hintPanelW{0.f};
    nxui::AnimatedFloat m_hintPanelH{0.f};
    nxui::AnimatedFloat m_hintContentReveal{1.f};
    static constexpr float kReturnFadeInDur = 0.22f;
    static constexpr float kTutorialStartupFadeDur = 0.34f;
};

