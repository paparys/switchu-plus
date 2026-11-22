#include "TabbedOverlayScreen.hpp"
#include "core/DebugLog.hpp"

#include <algorithm>

namespace {

// Gap between rail cards (matches TabbedOverlayScreen.cpp's rail metrics).
constexpr float kCardGap = 10.f;
// Portrait top rail: one square slot per tab at a legible size. The row scrolls
// once it is wider than the strip instead of shrinking the slots (19 Settings
// tabs at a squeezed ~30 px read as an empty strip).
constexpr float kTopRailSlotPitch = 44.f;
constexpr float kTopRailSlotGap = 10.f;

float easeOutCubic(float t) {
    float f = 1.f - t;
    return 1.f - f * f * f;
}

float easeInCubic(float t) {
    return t * t * t;
}

} // namespace

void TabbedOverlayScreen::stashFocusForLanguageRestore() {
    m_stashFocusRestore = true;
    m_stashTabIndex = m_tabIndex;
    m_stashContentIdx = m_contentIdx;
    m_stashScrollY = m_scrollTarget;
    m_stashFocusArea = m_focusArea;
}

bool TabbedOverlayScreen::applyStashedFocusRestore() {
    if (!m_stashFocusRestore || !canApplyStashedFocusRestore())
        return false;

    // User left the tab that triggered the language refresh — drop the stash
    // instead of restoring content/scroll onto a different tab.
    if (m_tabIndex != m_stashTabIndex) {
        m_stashFocusRestore = false;
        return false;
    }

    m_stashFocusRestore = false;
    m_focusArea = m_stashFocusArea;
    clampContentIdx();
    if (focusableCount() > 0)
        m_contentIdx = std::clamp(m_stashContentIdx, 0, focusableCount() - 1);
    else
        m_contentIdx = 0;

    float maxScroll = std::max(0.f, contentTotalHeight() + 16.f - contentRect().height + 20.f);
    m_scrollTarget = std::clamp(m_stashScrollY, 0.f, maxScroll);
    scrollToFocused();
    m_scrollY = m_scrollTarget;
    return true;
}

void TabbedOverlayScreen::refreshTranslations() {
    DebugLog::log("[settings] refreshTranslations()");
    int oldTab = m_tabIndex;
    stashFocusForLanguageRestore();

    buildTabs();

    if (!m_tabs.empty()) {
        m_tabIndex = std::clamp(oldTab, 0, (int)m_tabs.size() - 1);
    } else {
        m_tabIndex = 0;
    }

    m_focusArea = m_stashFocusArea;
    m_contentIdx = m_stashContentIdx;
    m_scrollTarget = m_stashScrollY;
    m_scrollY = m_stashScrollY;

    rebuildTabBar();
    rebuildContentItems();

    // Sync overlays apply immediately; lazy Settings waits for pollTabLoaders.
    applyStashedFocusRestore();
}

void TabbedOverlayScreen::rebuildCurrentTab() {
    int oldTab = m_tabIndex;
    int oldFocus = m_contentIdx;
    float oldScroll = m_scrollTarget;

    const bool needsStructuralRebuild = !usesCustomContentLayout() || m_tabs.empty();
    if (needsStructuralRebuild)
        buildTabs();

    if (!m_tabs.empty()) {
        m_tabIndex = std::clamp(oldTab, 0, (int)m_tabs.size() - 1);
    } else {
        m_tabIndex = 0;
    }

    clampContentIdx();
    if (focusableCount() > 0)
        m_contentIdx = std::clamp(oldFocus, 0, focusableCount() - 1);
    else
        m_contentIdx = 0;
    m_scrollTarget = oldScroll;
    m_scrollY = oldScroll;
    m_scrollVel = 0.f;
    m_scrollMomentum = 0.f;
    m_touchScrollVel = 0.f;

    if (needsStructuralRebuild || !usesCustomContentLayout())
        rebuildTabBar();
    rebuildContentItems();
}

void TabbedOverlayScreen::refreshCurrentTabWidgets() {
    if (usesCustomContentLayout()) {
        rebuildContentItems();
        return;
    }

    if (m_tabIndex >= 0 && m_tabIndex < (int)m_cachedTabContentWidgets.size())
        m_cachedTabContentWidgets[(size_t)m_tabIndex].clear();

    clampContentIdx();
    m_contentIdx = std::clamp(m_contentIdx, 0, std::max(0, focusableCount() - 1));
    rebuildContentItems();
}

void TabbedOverlayScreen::requestDialog(const std::string& title, const std::string& msg,
                                   std::vector<DialogButtonDef> buttons) {
    if (m_dialogRequestCb) m_dialogRequestCb(title, msg, std::move(buttons));
}

void TabbedOverlayScreen::requestDateTimeEditor(
    const DateTimeEditorValue& initial, DateTimeCommitCb onCommit) {
    if (m_dateTimeEditorRequestCb)
        m_dateTimeEditorRequestCb(initial, std::move(onCommit));
}

void TabbedOverlayScreen::requestTimezonePicker(
    const std::vector<std::string>& zones,
    int selectedIndex,
    TimezoneSelectCb onSelect,
    TimezoneSearchCb onSearch) {
    if (m_timezonePickerRequestCb)
        m_timezonePickerRequestCb(zones, selectedIndex, std::move(onSelect),
                                  std::move(onSearch));
}

void TabbedOverlayScreen::requestTextEntry(
    const std::string& title, const std::string& guide,
    const std::string& initial, int maxLength,
    TextEntryAcceptCb onAccept) {
    if (m_textEntryRequestCb)
        m_textEntryRequestCb(title, guide, initial, maxLength, std::move(onAccept));
}

void TabbedOverlayScreen::requestToast(const std::string& msg, float holdSeconds) {
    if (msg.empty()) return;
    // A toast already on screen (or waiting) means this one has to wait its
    // turn. Overwriting was why a burst of messages - SteamGridDB filters, save
    // confirmations - left only the last one visible, sometimes for one frame.
    const bool busy = m_trackToastAnim.value() > 0.01f
                   || !m_toastText.empty() || !m_toastQueue.empty();
    if (!busy) {
        showToastNow(msg, holdSeconds);
        return;
    }
    if (!m_toastQueue.empty() && m_toastQueue.back().first == msg)
        return; // identical repeat: coalesce rather than queue twice
    if (m_toastQueue.size() >= 4)
        m_toastQueue.pop_front(); // bounded, oldest waiting message loses
    m_toastQueue.emplace_back(msg, std::max(0.f, holdSeconds));
}

void TabbedOverlayScreen::showToastNow(const std::string& msg, float holdSeconds) {
    m_toastText = msg;
    m_trackToastHold = std::max(0.05f, holdSeconds);
    m_trackToastFading = false;
    m_trackToastAnim.setImmediate(1.f);
}

void TabbedOverlayScreen::warmup() {
    int oldTab = m_tabIndex;
    int oldContent = m_contentIdx;
    float oldScrollTarget = m_scrollTarget;
    float oldScrollY = m_scrollY;

    buildTabs();

    if (m_tabs.empty()) {
        m_tabIndex = 0;
        m_contentIdx = 0;
        m_scrollTarget = 0.f;
        m_scrollY = 0.f;
        m_cachedTabContentWidgets.clear();
        return;
    }

    // setTheme() may have resized the cache while m_tabs was still empty.
    if (m_cachedTabContentWidgets.size() != m_tabs.size()) {
        m_cachedTabContentWidgets.clear();
        m_cachedTabContentWidgets.resize(m_tabs.size());
    }

    m_tabIndex = std::clamp(oldTab, 0, (int)m_tabs.size() - 1);
    clampContentIdx();
    if (focusableCount() > 0)
        m_contentIdx = std::clamp(oldContent, 0, focusableCount() - 1);
    else
        m_contentIdx = 0;
    m_scrollTarget = oldScrollTarget;
    m_scrollY = oldScrollY;
    m_scrollVel = 0.f;
    m_scrollMomentum = 0.f;
    m_touchScrollVel = 0.f;

    rebuildTabBar();

    // Deliberately instantiate only the selected tab. Building every tab used
    // to synchronously enumerate storage, profiles, network and Bluetooth on
    // the menu-opening frame.
    rebuildContentItems();
}

bool TabbedOverlayScreen::itemFocusable(const SettingItem& item) const {
    if (item.hidden || !item.enabled)
        return false;
    if (item.focusable())
        return true;
    const bool isSection = item.type == ItemType::Section;
    if (item.type != ItemType::Info && !isSection)
        return false;
    if (m_accessibilityVoiceEnabled)
        return true;
    return !isSection && tabIsTextOnly();
}

bool TabbedOverlayScreen::tabIsTextOnly() const {
    if (m_tabIndex < 0 || m_tabIndex >= static_cast<int>(m_tabs.size()))
        return false;
    for (const auto& item : m_tabs[m_tabIndex].items) {
        if (item.focusable())
            return false;
    }
    return true;
}

int TabbedOverlayScreen::focusableCount() const {
    if (m_tabIndex < 0 || m_tabIndex >= (int)m_tabs.size()) return 0;
    int count = 0;
    for (auto& item : m_tabs[m_tabIndex].items)
        if (itemFocusable(item)) ++count;
    return count;
}

int TabbedOverlayScreen::rawIndexFromFocusable(int focIdx) const {
    if (m_tabIndex < 0 || m_tabIndex >= (int)m_tabs.size()) return 0;
    auto& items = m_tabs[m_tabIndex].items;
    int count = 0;
    for (int i = 0; i < (int)items.size(); ++i) {
        if (itemFocusable(items[i])) {
            if (count == focIdx) return i;
            ++count;
        }
    }
    return 0;
}

void TabbedOverlayScreen::clampContentIdx() {
    int count = focusableCount();
    if (count <= 0) m_contentIdx = 0;
    else m_contentIdx = std::clamp(m_contentIdx, 0, count - 1);
}

bool TabbedOverlayScreen::focusedItemPeeksBackground() const {
    if (!m_active || !m_showing || m_dropdownOpen)
        return false;
    if (m_focusArea != FocusArea::Content || focusableCount() <= 0)
        return false;
    if (m_tabIndex < 0 || m_tabIndex >= (int)m_tabs.size())
        return false;
    const auto& items = m_tabs[m_tabIndex].items;
    const int raw = rawIndexFromFocusable(m_contentIdx);
    if (raw < 0 || raw >= (int)items.size())
        return false;
    return items[raw].peekBackground && items[raw].enabled;
}

float TabbedOverlayScreen::backgroundPeekAmount() const {
    return std::clamp(m_backgroundPeek.value(), 0.f, 1.f);
}

float TabbedOverlayScreen::visibilityProgress() const {
    float t = std::clamp(m_animT, 0.f, 1.f);
    return m_showing ? easeOutCubic(t) : 1.f - easeInCubic(t);
}

void TabbedOverlayScreen::syncPanelState(float eased) {
    setOpacity(std::max(eased, 0.001f));
    setScale(0.92f + 0.08f * eased);
}

void TabbedOverlayScreen::invalidateBackdropCache() {
    m_backdropCacheValid = false;
    m_cachedPreBlurRadius = -1.f;
    m_cachedBlurIterations = -1;
}

nxui::Rect TabbedOverlayScreen::panelRect() const {
    return rect();
}

nxui::Rect TabbedOverlayScreen::panelRect(float scale) const {
    nxui::Rect panel = panelRect();
    if (scale < 1.f) {
        float width = panel.width * scale;
        float height = panel.height * scale;
        panel.x += (panel.width - width) * 0.5f;
        panel.y += (panel.height - height) * 0.5f;
        panel.width = width;
        panel.height = height;
    }
    return panel;
}

nxui::Rect TabbedOverlayScreen::tabsRect() const {
    nxui::Rect panel = panelRect();
    return tabsRect(panel);
}

nxui::Rect TabbedOverlayScreen::tabsRect(const nxui::Rect& panel) const {
    const float headerH = overlayHeaderHeight();
    if (useTopTabRail()) {
        // Horizontal strip under the title/folder header (or panel top).
        const float rowH = useIconOnlyTopTabs() ? 52.f : kTabRowHeight;
        const float stripH = rowH + kTabRailInset * 2.f + topTabRailBranchStripHeight();
        return { panel.x + kInnerPad, panel.y + kInnerPad + headerH,
                 std::max(0.f, panel.width - 2.f * kInnerPad), stripH };
    }
    return { panel.x + kInnerPad, panel.y + kInnerPad + headerH,
             overlayTabWidth(),
             panel.height - 2 * kInnerPad - headerH - overlayFooterHeight() };
}

nxui::Rect TabbedOverlayScreen::contentRect() const {
    nxui::Rect panel = panelRect();
    return contentRect(panel);
}

nxui::Rect TabbedOverlayScreen::contentRect(const nxui::Rect& panel) const {
    const float headerH = overlayHeaderHeight();
    if (useTopTabRail()) {
        const nxui::Rect tr = tabsRect(panel);
        const float titleH = selectedTabTitleHeight();
        // Extra air after the title chip so the page doesn't crowd it.
        const float top = tr.bottom() + (titleH > 0.f ? titleH + 12.f : 12.f);
        return { panel.x + kInnerPad, top,
                 std::max(0.f, panel.width - 2.f * kInnerPad),
                 std::max(0.f, panel.bottom() - kInnerPad - top) };
    }
    float left = panel.x + kInnerPad + overlayTabWidth() + kInnerPad;
    return { left, panel.y + kInnerPad + headerH,
             panel.right() - kInnerPad - left,
             panel.height - 2 * kInnerPad - headerH - overlayFooterHeight() };
}

float TabbedOverlayScreen::contentTotalHeight() const {
    if (m_tabIndex < 0 || m_tabIndex >= (int)m_tabs.size()) return 0;
    const auto& items = m_tabs[m_tabIndex].items;
    float height = 0;
    if (m_tabIndex < (int)m_cachedItemHeights.size()
        && m_cachedItemHeights[(size_t)m_tabIndex].size() == items.size()) {
        for (float h : m_cachedItemHeights[(size_t)m_tabIndex])
            height += h;
        return height;
    }
    const float width = contentRect().width;
    for (auto& item : items)
        height += itemHeight(item, width);
    return height;
}

// ── Portrait top rail ────────────────────────────────────────────────────────
// Flip-Grip portrait has no room for a 260 px column beside the page, so the
// tabs become one row of square slots under the header and the page takes the
// full width. Landscape keeps m_tabScrollY as the vertical rail offset; in the
// strip it is the horizontal offset of that row.

// A 720-wide canvas cannot hold 19 Settings tabs at a readable size, so the row
// keeps a fixed pitch and scrolls horizontally (m_tabScrollY is its offset).
// Every tab therefore stays the same, fully drawn size and the focused slot is
// scrolled into view; nothing is ever squeezed to an unreadable sliver.
float TabbedOverlayScreen::topRailSlotGap() const {
    return kTopRailSlotGap;
}

float TabbedOverlayScreen::topRailSlotSize() const {
    const nxui::Rect tr = tabsRect();
    const float available = std::max(1.f, tr.width - kTabRailInset * 2.f);
    return std::min(kTopRailSlotPitch, available);
}

float TabbedOverlayScreen::topRailTotalWidth() const {
    const int n = std::max(1, topRailSlotCount());
    const float size = topRailSlotSize();
    const float gap = topRailSlotGap();
    return (float)n * size + (float)(n - 1) * gap + kTabRailInset * 2.f;
}

nxui::Rect TabbedOverlayScreen::topRailSlotRect(int slot) const {
    const nxui::Rect tr = tabsRect();
    const int n = std::max(1, topRailSlotCount());
    const float gap = topRailSlotGap();
    const float size = topRailSlotSize();
    const float rowW = std::max(0.f, (float)n * size + (float)(n - 1) * gap);
    float x0 = tr.x + kTabRailInset;
    if (rowW <= tr.width)
        x0 = tr.x + (tr.width - rowW) * 0.5f;
    else
        x0 -= m_tabScrollY;
    const int i = std::clamp(slot, 0, n - 1);
    // Centre the slots in their row band; a strip with a branch row (Theme
    // Shop) keeps its children on the parent row.
    const float rowH = useIconOnlyTopTabs() ? 52.f : kTabRowHeight;
    const float ty = tr.y + kTabRailInset + std::max(0.f, (rowH - size) * 0.5f);
    return { x0 + (float)i * (size + gap), ty, size, size };
}

int TabbedOverlayScreen::topRailSlotAt(float x, float y) const {
    const int n = std::max(1, topRailSlotCount());
    for (int i = 0; i < n; ++i) {
        if (topRailSlotRect(i).expanded(8.f).contains(x, y))
            return i;
    }
    return -1;
}


void TabbedOverlayScreen::activateTopRailSlot(int slot) {
    if (m_tabs.empty())
        return;
    const int idx = std::clamp(slot, 0, (int)m_tabs.size() - 1);
    if (idx == m_tabIndex)
        return;
    m_focusArea = FocusArea::Tabs;
    m_tabSwitchDir = idx > m_tabIndex ? 1 : -1;
    m_tabIndex = idx;
    m_contentIdx = 0;
    m_scrollY = 0.f;
    m_scrollTarget = 0.f;
    m_scrollVel = 0.f;
    m_scrollMomentum = 0.f;
    m_tabReveal.setImmediate(0.f);
    m_tabReveal.set(1.f, 0.24f, nxui::Easing::outCubic);
    m_contentSlideAnim.setImmediate(0.f);
    m_contentSlideAnim.set(1.f, 0.20f, nxui::Easing::outCubic);
    m_contentStaggerT = 0.f;
    closeDropdown(false);
    rebuildContentItems();
}

void TabbedOverlayScreen::setCanvasSize(float width, float height) {
    if (width < 2.f || height < 2.f)
        return;
    if (std::abs(width - m_canvasW) < 0.5f && std::abs(height - m_canvasH) < 0.5f)
        return;
    m_canvasW = width;
    m_canvasH = height;
    // Row widgets and row heights are measured for the canvas they were built
    // on. A rotate changes the page width by half, so reusing a landscape cache
    // on the portrait canvas kept landscape-width rows (clipped text, rows past
    // the edge) and a landscape scroll range (the last items unreachable).
    m_cachedTabContentWidgets.clear();
    m_cachedItemHeights.clear();
    invalidateBackdropCache();
    // Rail offsets are axis-specific; a canvas change invalidates both.
    m_tabScrollY = 0.f;
    m_tabScrollTarget = 0.f;
    m_tabScrollVel = 0.f;
    m_tabScrollMomentum = 0.f;
    applyCanvasChrome();
}

void TabbedOverlayScreen::applyCanvasChrome() {
    if (m_fullscreenPanel) {
        setRect({ 0.f, 0.f, m_canvasW, m_canvasH });
        setCornerRadius(0.f);
    } else {
        // Keep the stock margin on landscape and a slimmer one in portrait, so
        // the page is not squeezed by 32 px on four sides of a 720 px canvas.
        const float shortSide = std::min(m_canvasW, m_canvasH);
        const float margin = std::min(kPanelMargin, std::max(16.f, shortSide * 0.03f));
        setRect({ margin, margin,
                  std::max(0.f, m_canvasW - margin * 2.f),
                  std::max(0.f, m_canvasH - margin * 2.f) });
        setCornerRadius(kPanelRadius);
    }
    // One line per canvas change: the panel, rail and page rects all follow
    // these numbers, so a wrong orientation report is diagnosable from the log.
    DebugLog::log("[settings-layout] canvas=%.0fx%.0f panel=%.0f,%.0f,%.0fx%.0f rail=%d",
                  m_canvasW, m_canvasH, rect().x, rect().y, rect().width,
                  rect().height, useTopTabRail() ? 1 : 0);
    if (!m_active)
        return;
    rebuildTabBar();
    rebuildContentItems();
}
