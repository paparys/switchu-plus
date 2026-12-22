#include "SettingsScreen.hpp"
#include <cctype>
#include <nxui/core/Renderer.hpp>
#include "tabs/TabBuilders.hpp"
#include "core/DebugLog.hpp"
#include "bluetooth/BluetoothManager.hpp"
#include "smi_commands.hpp"
#include "services/ClockService.hpp"
#include "services/SystemTime.hpp"
#include "themeshop/ThemeHttp.hpp"
#include "ui/ChromeTokens.hpp"
#include "ui/ScreenShell.hpp"
#include <nxui/core/I18n.hpp>
#include <switch.h>
#include <chrono>
#include <cstdio>

namespace chrome = switchu::ui::chrome;
namespace shell = switchu::ui::shell;

namespace {

bool isRetriableClockSyncError(const std::string& error) {
    return error.find("nifmGetInternetConnectionStatus") != std::string::npos
        || error.find("Internet connection is not ready") != std::string::npos
        || error.find("nifmInitialize") != std::string::npos;
}

std::string normalizeLockCode(const std::string& code) {
    std::string clean;
    for (char c : code) {
        if ((c == 'U' || c == 'D' || c == 'L' || c == 'R') && clean.size() < 4)
            clean.push_back(c);
    }
    while (clean.size() < 4)
        clean.push_back('U');
    return clean;
}

} // namespace

void SettingsScreen::setLockProfilesState(std::vector<LockProfileState> profiles) {
    std::string selectedUid;
    if (const auto* current = selectedLockProfile())
        selectedUid = current->uid;

    m_lockProfiles = std::move(profiles);
    for (auto& profile : m_lockProfiles)
        profile.code = normalizeLockCode(profile.code);

    if (m_lockProfiles.empty()) {
        m_lockPadProfileIndex = 0;
        refreshLockProfilesTab();
        return;
    }

    int index = -1;
    if (!selectedUid.empty()) {
        for (int i = 0; i < static_cast<int>(m_lockProfiles.size()); ++i) {
            if (m_lockProfiles[static_cast<std::size_t>(i)].uid == selectedUid) {
                index = i;
                break;
            }
        }
    } else if (!m_lockPadUserChoseProfile && !m_lockPadPreferredUid.empty()) {
        // Until the User row is touched, the editor follows the account that
        // owns this session instead of the first console user.
        for (int i = 0; i < static_cast<int>(m_lockProfiles.size()); ++i) {
            if (m_lockProfiles[static_cast<std::size_t>(i)].uid == m_lockPadPreferredUid) {
                index = i;
                break;
            }
        }
    }
    m_lockPadProfileIndex = index >= 0
        ? index
        : std::clamp(m_lockPadProfileIndex, 0,
                     static_cast<int>(m_lockProfiles.size()) - 1);
    refreshLockProfilesTab();
}

void SettingsScreen::refreshLockProfilesTab() {
    // Resolve by stable key rather than by rail position; inserting another
    // HOME tab must not silently point this refresh at the wrong section.
    int lockTab = -1;
    for (int i = 0; i < static_cast<int>(m_tabs.size()); ++i) {
        if (m_tabs[static_cast<std::size_t>(i)].key == "lockscreen") {
            lockTab = i;
            break;
        }
    }
    if (lockTab < 0)
        return;
    if (lockTab < static_cast<int>(m_loadingTabs.size()) &&
        m_loadingTabs[lockTab]) {
        m_lockProfilesTabDirty = true;
        return;
    }
    // If the section is already cached, rebuild its rows so the toggle and
    // four step selectors describe the newly selected profile. A tab that has
    // not been opened yet will read the current state when it is built.
    const bool loaded = lockTab < static_cast<int>(m_loadedTabs.size()) &&
                        m_loadedTabs[lockTab];
    if (!loaded && m_tabIndex != lockTab)
        return;

    Tab refreshed = buildTabNow(lockTab);
    // A builder owns rows and name, never rail identity. Keep the group and
    // icon attached to the slot when the rows are rebuilt.
    refreshed.key = m_tabs[lockTab].key;
    refreshed.glyph = m_tabs[lockTab].glyph;
    refreshed.group = m_tabs[lockTab].group;
    m_tabs[lockTab] = std::move(refreshed);
    if (lockTab < static_cast<int>(m_loadedTabs.size()))
        m_loadedTabs[lockTab] = true;
    if (lockTab < static_cast<int>(m_cachedTabContentWidgets.size()))
        m_cachedTabContentWidgets[lockTab].clear();
    if (m_tabIndex == lockTab) {
        clampContentIdx();
        rebuildContentItems();
    }
}

void SettingsScreen::setLockPadProfileIndex(int index) {
    if (m_lockProfiles.empty()) {
        m_lockPadProfileIndex = 0;
        return;
    }
    m_lockPadProfileIndex = std::clamp(index, 0,
                                       static_cast<int>(m_lockProfiles.size()) - 1);
    m_lockPadUserChoseProfile = true;
}

SettingsScreen::LockProfileState* SettingsScreen::selectedLockProfile() {
    if (m_lockProfiles.empty() || m_lockPadProfileIndex < 0 ||
        m_lockPadProfileIndex >= static_cast<int>(m_lockProfiles.size()))
        return nullptr;
    return &m_lockProfiles[static_cast<std::size_t>(m_lockPadProfileIndex)];
}

const SettingsScreen::LockProfileState* SettingsScreen::selectedLockProfile() const {
    if (m_lockProfiles.empty() || m_lockPadProfileIndex < 0 ||
        m_lockPadProfileIndex >= static_cast<int>(m_lockProfiles.size()))
        return nullptr;
    return &m_lockProfiles[static_cast<std::size_t>(m_lockPadProfileIndex)];
}

void SettingsScreen::buildTabs() {
    auto& i18n = nxui::I18n::instance();
    // A language switch lands here; the shell text and its measurements are
    // rebuilt on the next frame rather than re-measured on every frame.
    m_headerTitleText.clear();
    m_footerHintsText.clear();
    m_footerHintsKey = -1;
    m_footerAutoSaveText.clear();
    // Console layout: four top-level groups, then the screens that belong to
    // each one. The rail reads like a console settings menu instead of a flat
    // list of twenty items. Stable keys keep saved focus and dispatch intact.
    const std::string consoleGroup =
        i18n.tr("settings.groups.console", "Console");
    const std::string connectionsGroup =
        i18n.tr("settings.groups.connections", "Connections");
    const std::string appearanceGroup =
        i18n.tr("settings.groups.appearance", "Appearance");
    const std::string personalGroup =
        i18n.tr("settings.groups.personal", "Personal");
    m_tabs = {
        // --- Console ---
        {.name = i18n.tr("settings.tabs.system", "System"),
         .glyph = TabGlyph::System,
         .group = consoleGroup, .key = "system"},
        {.name = i18n.tr("settings.tabs.display", "Display"),
         .glyph = TabGlyph::Display, .group = consoleGroup, .key = "display"},
        {.name = i18n.tr("settings.tabs.audio", "Audio"),
         .glyph = TabGlyph::Audio, .group = consoleGroup, .key = "audio"},
        {.name = i18n.tr("settings.tabs.sleep", "Sleep"),
         .glyph = TabGlyph::Sleep, .group = consoleGroup, .key = "sleep"},
        {.name = i18n.tr("settings.tabs.storage", "Storage"),
         .glyph = TabGlyph::Storage, .group = consoleGroup, .key = "storage"},
        {.name = i18n.tr("settings.tabs.about", "About"),
         .glyph = TabGlyph::About, .group = consoleGroup, .key = "about"},
        // --- Connections ---
        {.name = i18n.tr("settings.tabs.internet", "Internet"),
         .glyph = TabGlyph::Internet, .group = connectionsGroup,
         .key = "internet"},
        {.name = i18n.tr("settings.tabs.controllers", "Controllers"),
         .glyph = TabGlyph::Controllers, .group = connectionsGroup,
         .key = "controllers"},
        {.name = i18n.tr("settings.tabs.bluetooth", "Bluetooth"),
         .glyph = TabGlyph::Bluetooth, .group = connectionsGroup,
         .key = "bluetooth"},
        // --- Appearance ---
        {.name = i18n.tr("settings.tabs.backgrounds", "Backgrounds"),
         .glyph = TabGlyph::Themes, .group = appearanceGroup,
         .key = "backgrounds"},
        {.name = i18n.tr("settings.tabs.appearance", "Home Screen"),
         .glyph = TabGlyph::Image, .group = appearanceGroup,
         .key = "appearance"},
        {.name = i18n.tr("settings.tabs.carousel", "Carousel & Motion"),
         .glyph = TabGlyph::Carousel, .group = appearanceGroup,
         .key = "carousel"},
        {.name = i18n.tr("settings.tabs.style", "Theme & Style"),
         .glyph = TabGlyph::Palette, .group = appearanceGroup,
         .key = "style"},
        {.name = i18n.tr("settings.tabs.treatment", "Screen Effects"),
         .glyph = TabGlyph::Treatment, .group = appearanceGroup,
         .key = "treatment"},
        {.name = i18n.tr("settings.tabs.launch", "Launch Animation"),
         .glyph = TabGlyph::Launch, .group = appearanceGroup,
         .key = "launch"},
        {.name = i18n.tr("settings.tabs.shortcuts", "Shortcut Bar"),
         .glyph = TabGlyph::Shortcut, .group = appearanceGroup,
         .key = "shortcuts"},
        {.name = i18n.tr("settings.tabs.steamgriddb", "Game Artwork"),
         .glyph = TabGlyph::SteamGridDb, .group = appearanceGroup,
         .key = "steamgriddb"},
        // --- Personal ---
        {.name = i18n.tr("settings.tabs.lockscreen", "Lock Screen"),
         .glyph = TabGlyph::LockScreen, .group = personalGroup,
         .key = "lockscreen"},
        {.name = i18n.tr("settings.tabs.accessibility", "Accessibility"),
         .glyph = TabGlyph::Accessibility, .group = personalGroup,
         .key = "accessibility"},
        {.name = i18n.tr("settings.tabs.hidden", "Hidden Games"),
         .glyph = TabGlyph::EyeOff, .group = personalGroup,
         .key = "hidden"},
        {.name = i18n.tr("settings.tabs.youtube", "YouTube Music"),
         .glyph = TabGlyph::Music, .group = personalGroup,
         .key = "youtube"},
    };
    m_loadedTabs.assign(m_tabs.size(), false);
    m_loadingTabs.assign(m_tabs.size(), false);
    // A language switch or a rebuild can run while a neighbour tab is still
    // building. Destroying a std::async future blocks until its worker ends,
    // so hand the old futures to the retired list and collect them later.
    for (auto& task : m_tabTasks) {
        if (task.valid())
            m_retiredTabTasks.push_back(std::move(task));
    }
    m_tabTasks.clear();
    m_tabTasks.resize(m_tabs.size());
    m_nextPrefetchTab = 1;

    m_cachedTabContentWidgets.clear();
    m_cachedTabContentWidgets.resize(m_tabs.size());

    DebugLog::log("[settings] registered %d lazy tabs", (int)m_tabs.size());
}

void SettingsScreen::drawOverlayHeader(nxui::Renderer& ren, const nxui::Rect& panel,
                                       float opacity) {
    if (!m_theme || !m_font || !m_smallFont)
        return;
    auto& i18n = nxui::I18n::instance();
    if (switchSettingsStyle()) {
        // Nintendo Switch System Settings: gear mark + title, thin divider
        // under the header and no breadcrumb or description band.
        const nxui::Color ink = m_theme->textPrimary.withAlpha(opacity);
        const float gx = panel.x + 34.f;
        const float gy = panel.y + 32.f;
        for (int i = 0; i < 8; ++i) {
            const float a = static_cast<float>(i) * 3.14159265f / 4.f;
            const float ca = std::cos(a);
            const float sa = std::sin(a);
            ren.drawLine({gx + ca * 9.f, gy + sa * 9.f},
                         {gx + ca * 13.5f, gy + sa * 13.5f}, ink, 3.4f);
        }
        ren.drawRoundedRectOutline({gx - 9.f, gy - 9.f, 18.f, 18.f},
                                   ink, 9.f, 3.2f);
        ren.drawRoundedRect({gx - 3.2f, gy - 3.2f, 6.4f, 6.4f}, ink, 3.2f);
        ren.drawText(i18n.tr("settings.switch.title", "System Settings"),
                     {panel.x + 58.f, panel.y + 16.f}, m_font,
                     ink, chrome::kTypeHeader);
        const float dividerY = panel.y + overlayHeaderHeight() - 8.f;
        ren.drawRect({panel.x + 24.f, dividerY,
                      std::max(0.f, panel.width - 48.f), 1.f},
                     m_theme->panelBorder.withAlpha(0.55f * opacity));
        return;
    }
    if (m_headerTitleText.empty())
        m_headerTitleText = i18n.tr("settings.title", "Settings");

    // Console hierarchy: Settings / group on one quiet line, the active page
    // as the headline, then the focused row's description. No nested shelf or
    // side tab; typography and one accent rule do the framing.
    const SettingItem* focused = focusedSettingItem();
    std::string description;
    if (focused && !focused->description.empty()) {
        description = focused->description;
    } else if (m_tabIndex >= 0 && m_tabIndex < (int)m_tabs.size()) {
        for (const auto& item : m_tabs[(std::size_t)m_tabIndex].items) {
            if (!item.description.empty()) {
                description = item.description;
                break;
            }
        }
    }

    const std::string group =
        (m_tabIndex >= 0 && m_tabIndex < (int)m_tabs.size())
            ? m_tabs[(std::size_t)m_tabIndex].group : std::string();
    const std::string headline =
        (m_tabIndex >= 0 && m_tabIndex < (int)m_tabs.size())
            ? m_tabs[(std::size_t)m_tabIndex].name : std::string();
    const float x = panel.x + 30.f;
    const nxui::Color accent = m_theme->cursorNormal;

    // Breadcrumb. Draw the pieces separately so walking focus never allocates
    // a concatenated title string.
    float crumbX = x;
    const float crumbY = panel.y + 17.f;
    constexpr float kCrumbScale = 0.56f;
    ren.drawText(m_headerTitleText, {crumbX, crumbY}, m_smallFont,
                 m_theme->textSecondary.withAlpha(0.64f * opacity), kCrumbScale);
    crumbX += m_smallFont->measure(m_headerTitleText).x * kCrumbScale;
    if (!group.empty()) {
        ren.drawText("  /  ", {crumbX, crumbY}, m_smallFont,
                     accent.withAlpha(0.72f * opacity), kCrumbScale);
        crumbX += m_smallFont->measure("  /  ").x * kCrumbScale;
        ren.drawText(group, {crumbX, crumbY}, m_smallFont,
                     m_theme->textSecondary.withAlpha(0.82f * opacity), kCrumbScale);
    }

    if (m_tabs.size() > 1 && m_tabIndex >= 0
        && m_tabIndex < static_cast<int>(m_tabs.size())) {
        const std::string counter = std::to_string(m_tabIndex + 1) + " / "
                                  + std::to_string(static_cast<int>(m_tabs.size()));
        const float counterW = m_smallFont->measure(counter).x * kCrumbScale;
        ren.drawText(counter,
                     {panel.right() - 30.f - counterW, crumbY},
                     m_smallFont,
                     m_theme->textSecondary.withAlpha(0.62f * opacity),
                     kCrumbScale);
    }

    ren.drawText(headline, {x, panel.y + 32.f}, m_font,
                 m_theme->textPrimary.withAlpha(opacity), chrome::kTypeHeader);

    if (!description.empty()) {
        const float descY = panel.y + 78.f;
        ren.drawRoundedRect({x, descY + 3.f, 2.f, 15.f},
                            accent.withAlpha(0.78f * opacity), 1.f);
        ren.pushClipRect({x + 12.f, descY,
                          std::max(0.f, panel.width - 60.f), 24.f});
        ren.drawText(description, {x + 12.f, descY}, m_smallFont,
                     m_theme->textSecondary.withAlpha(0.88f * opacity),
                     chrome::kTypeRow);
        ren.popClipRect();
    }

    const float dividerY = panel.y + overlayHeaderHeight() - 10.f;
    ren.drawRect({x, dividerY,
                  std::max(0.f, panel.width - 60.f), 1.f},
                 m_theme->panelBorder.withAlpha(0.18f * opacity));
    ren.drawRoundedRect({x, dividerY - 1.f, 48.f, 3.f},
                        accent.withAlpha(0.55f * opacity), 1.5f);
}

void SettingsScreen::drawOverlayFooter(nxui::Renderer& ren, const nxui::Rect& panel,
                                       float opacity) {
    if (!m_theme || !m_smallFont)
        return;
    auto& i18n = nxui::I18n::instance();
    if (switchSettingsStyle()) {
        shell::drawOverlayFooter(ren, {
            .panel = panel,
            .theme = m_theme,
            .font = m_smallFont,
            .hints = i18n.tr("settings.switch.footer",
                             "B  Back          A  OK"),
            .note = std::string(),
            .height = overlayFooterHeight(),
            .opacity = opacity,
        });
        return;
    }

    int hintsKey = 0;
    if (m_dropdownOpen) {
        hintsKey = 1;
    } else if (m_focusArea == FocusArea::Content) {
        const SettingItem* item = focusedSettingItem();
        if (item) {
            hintsKey = 10 + (int)item->type * 4
                + (item->hasSecondaryAction() ? 1 : 0)
                + (item->hasReset ? 2 : 0);
        }
    }
    if (m_footerHintsKey != hintsKey || m_footerHintsText.empty()) {
        m_footerHintsKey = hintsKey;
        switch (hintsKey) {
            case 0:
                m_footerHintsText = i18n.tr("settings.footer_tabs",
                    "A  Open     D-pad  Navigate     B  Close");
                break;
            case 1:
                m_footerHintsText = i18n.tr("settings.footer_list",
                    "A  Choose     B  Close list");
                break;
            default: {
                const SettingItem* item = focusedSettingItem();
                if (!item) {
                    m_footerHintsText = i18n.tr("settings.footer_tabs",
                        "A  Open     D-pad  Navigate     B  Close");
                } else if (item->type == ItemType::Toggle) {
                    m_footerHintsText = i18n.tr("settings.footer_toggle",
                        "A  Toggle     B  Tabs");
                } else if (item->type == ItemType::Slider) {
                    m_footerHintsText = item->hasReset
                        ? i18n.tr("settings.footer_slider_reset",
                            "Left/Right  Adjust     X  Reset     B  Tabs")
                        : i18n.tr("settings.footer_slider",
                            "Left/Right  Adjust     B  Tabs");
                } else if (item->type == ItemType::Selector) {
                    m_footerHintsText = i18n.tr("settings.footer_selector",
                        "A  Choose     Left/Right  Change     B  Tabs");
                } else if (item->type == ItemType::Action) {
                    m_footerHintsText = item->hasSecondaryAction()
                        ? i18n.tr("settings.footer_action_secondary",
                            "A  Select     X  Clear     B  Tabs")
                        : i18n.tr("settings.footer_action",
                            "A  Activate     B  Tabs");
                } else {
                    m_footerHintsText = i18n.tr("settings.footer_info", "B  Tabs");
                }
                break;
            }
        }
    }
    if (m_footerAutoSaveText.empty())
        m_footerAutoSaveText = i18n.tr("settings.footer_autosave",
            "Changes save automatically");

    shell::drawOverlayFooter(ren, {
        .panel = panel,
        .theme = m_theme,
        .font = m_smallFont,
        .hints = m_footerHintsText,
        .note = m_footerAutoSaveText,
        .height = overlayFooterHeight(),
        .opacity = opacity,
    });
}

void SettingsScreen::ensureTabLoaded(int tabIndex) {
    if (tabIndex < 0 || tabIndex >= static_cast<int>(m_tabs.size()))
        return;
    if (m_loadedTabs.size() != m_tabs.size())
        m_loadedTabs.assign(m_tabs.size(), false);
    if (m_loadingTabs.size() != m_tabs.size())
        m_loadingTabs.assign(m_tabs.size(), false);
    if (m_tabTasks.size() != m_tabs.size())
        m_tabTasks.resize(m_tabs.size());
    if (m_loadedTabs[static_cast<std::size_t>(tabIndex)])
        return;
    if (m_loadingTabs[static_cast<std::size_t>(tabIndex)])
        return;

    if (m_tabs[static_cast<std::size_t>(tabIndex)].key == "bluetooth" &&
        !bluetooth::IsAvailable()) {
        bluetooth::Initialize();
        DebugLog::log("[settings] Bluetooth audio manager initialized on demand");
    }

    m_tabs[static_cast<std::size_t>(tabIndex)] = makeLoadingTab(tabIndex);
    startAsyncTabLoad(tabIndex);
}

SettingsScreen::Tab SettingsScreen::buildTabNow(int tabIndex) {
    Tab tab;
    // Dispatch on the stable key instead of the rail position: tabs can be
    // regrouped or folded together without renumbering every case below.
    const std::string key =
        (tabIndex >= 0 && tabIndex < static_cast<int>(m_tabs.size()))
            ? m_tabs[static_cast<std::size_t>(tabIndex)].key
            : std::string();
    if (key == "system") tab = settings::tabs::SystemTab::build(*this);
    else if (key == "display") tab = settings::tabs::DisplayTab::build(*this);
    else if (key == "audio") tab = settings::tabs::AudioTab::build(*this);
    else if (key == "internet") tab = settings::tabs::InternetTab::build(*this);
    else if (key == "controllers") tab = settings::tabs::ControllersTab::build(*this);
    else if (key == "bluetooth") tab = settings::tabs::BluetoothTab::build(*this);
    else if (key == "sleep") tab = settings::tabs::SleepTab::build(*this);
    else if (key == "storage") tab = settings::tabs::StorageTab::build(*this);
    else if (key == "steamgriddb") tab = settings::tabs::SteamGridDbTab::build(*this);
    else if (key == "about") tab = settings::tabs::AboutTab::build(*this);
    else if (key == "backgrounds") tab = settings::tabs::BackgroundsTab::build(*this);
    else if (key == "launch") tab = settings::tabs::LaunchTab::build(*this);
    else if (key == "appearance") tab = settings::tabs::AppearanceTab::build(*this);
    else if (key == "carousel") tab = settings::tabs::CarouselMovementTab::build(*this);
    else if (key == "treatment") tab = settings::tabs::TreatmentTab::build(*this);
    else if (key == "style") tab = settings::tabs::StyleTab::build(*this);
    else if (key == "shortcuts") tab = settings::tabs::ShortcutsTab::build(*this);
    else if (key == "hidden") tab = settings::tabs::HiddenGamesTab::build(*this);
    else if (key == "lockscreen") tab = settings::tabs::LockScreenTab::build(*this);
    else if (key == "accessibility") tab = settings::tabs::AccessibilityTab::build(*this);
    else if (key == "youtube") tab = settings::tabs::MusicTab::build(*this);
    else tab = makeLoadingTab(tabIndex);

    if (tab.key.empty() && tabIndex >= 0 && tabIndex < static_cast<int>(m_tabs.size()))
        tab.key = m_tabs[static_cast<std::size_t>(tabIndex)].key;
    return tab;
}

SettingsScreen::Tab SettingsScreen::makeLoadingTab(int tabIndex) const {
    Tab tab;
    if (tabIndex >= 0 && tabIndex < static_cast<int>(m_tabs.size())) {
        const auto& source = m_tabs[static_cast<std::size_t>(tabIndex)];
        tab.name = source.name;
        tab.key = source.key;
        // Rail identity stays with the slot while its contents load. Replacing
        // it with a builder result must not drop the icon or the group heading.
        tab.glyph = source.glyph;
        tab.group = source.group;
    } else {
        tab.name = nxui::I18n::instance().tr("common.loading", "Loading");
    }

    SettingItem item;
    item.label = nxui::I18n::instance().tr("common.loading", "Loading...");
    item.type = ItemType::Info;
    item.infoText = nxui::I18n::instance().tr("settings.loading_tab", "Loading this section in the background.");
    tab.items.push_back(std::move(item));
    return tab;
}

void SettingsScreen::startAsyncTabLoad(int tabIndex) {
    const std::size_t idx = static_cast<std::size_t>(tabIndex);
    if (idx >= m_tabs.size())
        return;

    // DebugLog::log("[settings] starting async tab load %d", tabIndex);
    m_loadingTabs[idx] = true;
    m_tabTasks[idx] = std::async(std::launch::async, [this, tabIndex]() {
        return buildTabNow(tabIndex);
    });
}

bool SettingsScreen::canApplyStashedFocusRestore() const {
    if (m_tabIndex < 0 || m_tabIndex >= static_cast<int>(m_loadedTabs.size()))
        return false;
    return m_loadedTabs[static_cast<std::size_t>(m_tabIndex)];
}

void SettingsScreen::pollTabLoaders() {
    bool rebuiltCurrent = false;
    for (std::size_t i = 0; i < m_tabTasks.size(); ++i) {
        if (i >= m_loadingTabs.size() || !m_loadingTabs[i] || !m_tabTasks[i].valid())
            continue;

        if (m_tabTasks[i].wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            continue;

        Tab loaded = m_tabTasks[i].get();
        // The lock profile list can arrive after this worker starts. Rebuild
        // that lightweight section once with the settled profile state.
        if (m_tabs[i].key == "lockscreen" && m_lockProfilesTabDirty) {
            m_lockProfilesTabDirty = false;
            loaded = buildTabNow(static_cast<int>(i));
        }
        if (loaded.key.empty())
            loaded.key = m_tabs[i].key;
        // Tab builders only produce rows and a localized name. The slot keeps
        // its rail mark and group so the heading and icon never move or vanish
        // when the async content arrives.
        loaded.glyph = m_tabs[i].glyph;
        loaded.group = m_tabs[i].group;
        m_tabs[i] = std::move(loaded);
        if (i < m_loadedTabs.size())
            m_loadedTabs[i] = true;
        m_loadingTabs[i] = false;
        if (i < m_cachedTabContentWidgets.size())
            m_cachedTabContentWidgets[i].clear();

        DebugLog::log("[settings] async tab loaded %d items=%d",
                      (int)i, (int)m_tabs[i].items.size());

        if ((int)i == m_tabIndex && !rebuiltCurrent) {
            clampContentIdx();
            m_contentIdx = 0;
            m_scrollY = 0.f;
            m_scrollTarget = 0.f;
            m_scrollVel = 0.f;
            m_scrollMomentum = 0.f;
            m_touchScrollVel = 0.f;
            rebuildContentItems();
            if (!applyStashedFocusRestore()) {
                clampContentIdx();
                m_contentIdx = 0;
                m_scrollY = 0.f;
                m_scrollTarget = 0.f;
            }
            rebuiltCurrent = true;
        }
    }
}

void SettingsScreen::prefetchOneTab() {
    if (m_tabs.empty() || m_tabIndex < 0 || m_tabIndex >= static_cast<int>(m_tabs.size()))
        return;

    // Never build more than one section at a time: each starts a worker thread
    // and touches storage or network, and overlapping builds are what made the
    // panel stutter while tabs were being visited.
    for (bool loading : m_loadingTabs)
        if (loading) return;

    // Only the neighbours of the current tab are worth warming: that is where
    // a D-pad step lands, and it keeps a twenty-section screen from building
    // itself in the background the moment it opens.
    const int count = static_cast<int>(m_tabs.size());
    const int candidates[2] = { (m_tabIndex + 1) % count,
                                (m_tabIndex + count - 1) % count };
    for (int idx : candidates) {
        if (idx == m_tabIndex || idx < 0 || idx >= count)
            continue;
        if (idx >= static_cast<int>(m_loadedTabs.size())
            || idx >= static_cast<int>(m_loadingTabs.size()))
            continue;
        if (m_loadedTabs[static_cast<std::size_t>(idx)]
            || m_loadingTabs[static_cast<std::size_t>(idx)])
            continue;

        // Bluetooth brings up a hardware client and About keeps the optional
        // btmsys client out of the handoff. Neither is warmed behind the
        // user's back.
        const std::string& key = m_tabs[static_cast<std::size_t>(idx)].key;
        if (key == "bluetooth" || key == "about")
            continue;

        m_tabs[static_cast<std::size_t>(idx)] = makeLoadingTab(idx);
        startAsyncTabLoad(idx);
        return;
    }
}

void SettingsScreen::requestLookPresetRename(int slot) {
    if (slot < 0 || slot > 2)
        return;
    auto& i18n = nxui::I18n::instance();
    requestTextEntry(i18n.tr("settings.style.rename_title", "Rename look"),
                     i18n.tr("settings.style.rename_guide", "Enter a name for this look"),
                     m_lookPresetNames[slot], 24,
                     [this, slot](const std::string& value) {
                         std::string name = value;
                         while (!name.empty() &&
                                std::isspace(static_cast<unsigned char>(name.front())))
                             name.erase(name.begin());
                         while (!name.empty() &&
                                std::isspace(static_cast<unsigned char>(name.back())))
                             name.pop_back();
                         if (name.empty())
                             return;
                         applyLookPresetName(slot, name);
                     });
}

void SettingsScreen::applyLookPresetName(int slot, const std::string& name) {
    if (slot < 0 || slot > 2 || name.empty())
        return;
    m_lookPresetNames[slot] = name;

    // The row widgets read their label from SettingItem every frame, so the
    // rename is visible immediately without rebuilding the tab (which would
    // invalidate the text-entry focus target).
    for (auto& tab : m_tabs) {
        if (tab.key != "style")
            continue;
        const int presetRow = m_lookPresetRow[slot];
        if (presetRow >= 0 && presetRow < static_cast<int>(tab.items.size()))
            tab.items[static_cast<std::size_t>(presetRow)].label = name;
        const int renameRow = m_lookRenameRow[slot];
        if (renameRow >= 0 && renameRow < static_cast<int>(tab.items.size())) {
            tab.items[static_cast<std::size_t>(renameRow)].description =
                nxui::I18n::instance().tr("settings.style.current_name",
                                          "Current name: ") + name;
        }
        break;
    }

    if (m_renameLookPresetCb)
        m_renameLookPresetCb(slot, name);
}

void SettingsScreen::onContentUpdate(float dt) {
    for (auto it = m_retiredTabTasks.begin(); it != m_retiredTabTasks.end();) {
        if (!it->valid() ||
            it->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            if (it->valid()) {
                try { it->get(); } catch (...) {}
            }
            it = m_retiredTabTasks.erase(it);
        } else {
            ++it;
        }
    }
    pollTabLoaders();
    if (m_ytPlaylistRefreshPending) {
        m_ytPlaylistRefreshPending = false;
        rebuildCurrentTab();
    }
    if (m_tabRefreshPending) {
        m_tabRefreshPending = false;
        // Only the optional warning row appeared or went away: update the
        // cached tab items in place and rebuild the rows, keeping the cursor
        // and the scroll where they were instead of reloading the tab.
        const bool bothOn = m_ytMusicEnabled && m_discordEnabled;
        bool changed = false;
        for (auto& tab : m_tabs) {
            for (auto& item : tab.items) {
                if (item.tag != "yt_discord_both_warning") continue;
                if (item.hidden != !bothOn) {
                    item.hidden = !bothOn;
                    changed = true;
                }
            }
        }
        if (changed) {
            for (auto& widgets : m_cachedTabContentWidgets)
                widgets.clear();
            refreshCurrentTabWidgets();
        }
    }
    if (m_uiFontRebuildPending) {
        m_uiFontRebuildPending = false;
        // New face: row heights and pill widths were measured with the old one.
        rebuildCurrentTab();
    }
    if (m_lockProfileRefreshPending) {
        m_lockProfileRefreshPending = false;
        // Selecting another user changes every value below the selector, so
        // rebuild the section instead of only recreating its row widgets.
        refreshLockProfilesTab();
    }
    pollClockSync();
    if (isActive()) {
        // A tab build is a worker thread plus a full section build (storage,
        // profiles, network). Starting one per frame while the user moved
        // through the rail spawned a dozen threads at once and starved the
        // frame the panel was animating. Wait for the switch to settle, then
        // build at most one neighbour at a time.
        if (m_tabIndex != m_prefetchAnchor) {
            m_prefetchAnchor = m_tabIndex;
            m_tabPrefetchDelay = 0.35f;
        }
        if (m_tabPrefetchDelay > 0.f)
            m_tabPrefetchDelay = m_tabPrefetchDelay > dt
                ? m_tabPrefetchDelay - dt : 0.f;
        else
            prefetchOneTab();
    }
    TabbedOverlayScreen::onContentUpdate(dt);
}

void SettingsScreen::emitClockSyncToast(const std::string& msg, float holdSeconds) {
    if (msg.empty())
        return;
    if (isFullyVisible()) {
        requestToast(msg, holdSeconds);
        return;
    }
    if (m_externalToastCb) {
        m_externalToastCb(msg, holdSeconds);
        return;
    }
    requestToast(msg, holdSeconds);
}

void SettingsScreen::startWebClockSync(bool toastFailureOnly) {
    auto& i18n = nxui::I18n::instance();
    if (m_clockSyncFuture.valid()) {
        if (!toastFailureOnly) {
            emitClockSyncToast(i18n.tr(
                "settings.system.web_time_busy",
                "Clock sync is already running."));
        }
        return;
    }

    m_clockSyncToastFailureOnly = toastFailureOnly;
    if (!toastFailureOnly) {
        emitClockSyncToast(i18n.tr(
            "settings.system.web_time_working",
            "Syncing clock from the web..."), 1.8f);
    }

    m_clockSyncFuture = std::async(std::launch::async, []() -> ClockSyncFetch {
        ClockSyncFetch out;
        try {
            out.posixUtc = themeshop::http::fetchUtcUnixTime();
            out.ok = true;
        } catch (const std::exception& ex) {
            out.ok = false;
            out.error = ex.what();
        } catch (...) {
            out.ok = false;
            out.error = "Unknown clock sync error";
        }
        // Don't keep nifm/sockets pinned after a one-shot clock fetch — other
        // sysmodules (Discord Activity, etc.) also need those services.
        themeshop::http::shutdown();
        return out;
    });
}

void SettingsScreen::pollClockSync() {
    if (!m_clockSyncFuture.valid())
        return;
    if (m_clockSyncFuture.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;

    const ClockSyncFetch fetched = m_clockSyncFuture.get();
    const bool failureOnly = m_clockSyncToastFailureOnly;
    m_clockSyncToastFailureOnly = false;
    auto& i18n = nxui::I18n::instance();
    if (!fetched.ok) {
        DebugLog::log("[settings-time] web clock sync fetch failed: %s",
                      fetched.error.c_str());
        if (failureOnly && m_clockSyncBootRetryCb
            && isRetriableClockSyncError(fetched.error)) {
            m_clockSyncBootRetryCb(fetched.error);
            return;
        }
        const std::string prefix = i18n.tr(
            "settings.system.web_time_failed",
            "Could not sync clock from the web.");
        if (fetched.error.empty())
            emitClockSyncToast(prefix);
        else
            emitClockSyncToast(prefix + " " + fetched.error);
        return;
    }

    // Prefer setsys over time:a — Discord can own the admin time session.
    bool automatic = false;
    if (R_SUCCEEDED(setsysIsUserSystemClockAutomaticCorrectionEnabled(&automatic))
        && automatic) {
        const Result disableRc =
            setsysSetUserSystemClockAutomaticCorrectionEnabled(false);
        DebugLog::log("[settings-time] web sync disabled nintendo auto rc=0x%X",
                      disableRc);
    }

    const std::string nintendoLabel = i18n.tr(
        "settings.system.internet_time",
        "Synchronize Clock via Nintendo Servers");
    const std::string publicLabel = i18n.tr(
        "settings.system.web_time",
        "Synchronize Clock via Public Servers");
    for (auto& tab : m_tabs) {
        for (auto& item : tab.items) {
            if (item.type != ItemType::Toggle)
                continue;
            if (item.label == nintendoLabel) {
                item.boolVal = false;
                item.anim01 = 0.f;
            } else if (item.label == publicLabel) {
                item.boolVal = m_webClockSyncEnabled;
                item.anim01 = m_webClockSyncEnabled ? 1.f : 0.f;
            }
        }
    }

    const Result applyRc =
        switchu::services::ClockService::applyPosix(fetched.posixUtc);
    DebugLog::log(
        "[settings-time] web sync menu apply posix=%llu rc=0x%X quiet=%d",
        static_cast<unsigned long long>(fetched.posixUtc), applyRc,
        failureOnly ? 1 : 0);

    if (R_SUCCEEDED(applyRc)) {
        switchu::services::system_time::reseedWallClock("web clock sync");
        m_clockVerifyPosix = fetched.posixUtc;
        m_clockVerifyFrames = 60 * 3;
        m_clockVerifyQuiet = failureOnly;
        m_clockVerifyAnnounced = false;
        return;
    }

    // Last resort: daemon time:s cannot write, but keep the queue for logs.
    const Result daemonRc = switchu::menu::smi_cmd::setPosixNetworkTime(
        fetched.posixUtc, false);
    DebugLog::log(
        "[settings-time] web sync daemon fallback posix=%llu rc=0x%X",
        static_cast<unsigned long long>(fetched.posixUtc), daemonRc);
    if (failureOnly)
        return;

    char buf[128];
    std::snprintf(
        buf, sizeof(buf), "%s (0x%X)",
        i18n.tr("settings.system.time_change_failed",
                "The date and time setting could not be changed.").c_str(),
        applyRc);
    emitClockSyncToast(buf);
}

void SettingsScreen::pollClockVerify() {
    if (m_clockVerifyPosix == 0)
        return;

    u64 now = 0;
    Result rc = timeGetCurrentTime(TimeType_UserSystemClock, &now);
    if (R_FAILED(rc))
        rc = timeGetCurrentTime(TimeType_LocalSystemClock, &now);
    if (R_SUCCEEDED(rc)) {
        const u64 delta = now > m_clockVerifyPosix ? now - m_clockVerifyPosix
                                                   : m_clockVerifyPosix - now;
        if (delta <= 15) {
            DebugLog::log(
                "[settings-time] web sync verified posix=%llu delta=%llu quiet=%d",
                static_cast<unsigned long long>(m_clockVerifyPosix),
                static_cast<unsigned long long>(delta),
                m_clockVerifyQuiet ? 1 : 0);
            if (!m_clockVerifyQuiet) {
                auto& i18n = nxui::I18n::instance();
                TimeCalendarTime calendar{};
                TimeCalendarAdditionalInfo additional{};
                char buf[96];
                if (R_SUCCEEDED(timeToCalendarTimeWithMyRule(
                        now, &calendar, &additional))) {
                    std::snprintf(buf, sizeof(buf),
                                  "%s (%04u-%02u-%02u %02u:%02u)",
                                  i18n.tr("settings.system.web_time_saved",
                                          "Clock synced from the web.").c_str(),
                                  static_cast<unsigned>(calendar.year),
                                  static_cast<unsigned>(calendar.month),
                                  static_cast<unsigned>(calendar.day),
                                  static_cast<unsigned>(calendar.hour),
                                  static_cast<unsigned>(calendar.minute));
                } else {
                    std::snprintf(buf, sizeof(buf), "%s",
                                  i18n.tr("settings.system.web_time_saved",
                                          "Clock synced from the web.").c_str());
                }
                emitClockSyncToast(buf, 3.2f);
            }
            m_clockVerifyPosix = 0;
            m_clockVerifyFrames = 0;
            return;
        }
    }

    if (m_clockVerifyFrames <= 0)
        return;
    --m_clockVerifyFrames;
    if (m_clockVerifyFrames > 0)
        return;

    DebugLog::log("[settings-time] web sync still pending posix=%llu",
                  static_cast<unsigned long long>(m_clockVerifyPosix));
    if (!m_clockVerifyQuiet && !m_clockVerifyAnnounced) {
        m_clockVerifyAnnounced = true;
        emitClockSyncToast(nxui::I18n::instance().tr(
            "settings.system.web_time_waiting",
            "Waiting for time services to free, then applying."));
    }
}
