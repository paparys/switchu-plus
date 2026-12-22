
#include "TabBuilders.hpp"

#include <nxui/core/I18n.hpp>

#include <ui/AccentPalette.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

int nudgeFromSlider(float value01) {
    return static_cast<int>(std::lround(std::clamp(value01, 0.f, 1.f) * 50.f)) - 25;
}

float sliderFromNudge(int nudge) {
    return (std::clamp(nudge, -25, 25) + 25) / 50.f;
}

} // namespace

SettingsScreen::Tab settings::tabs::ShortcutsTab::build(SettingsScreen& screen) {
    using ItemType = SettingsScreen::ItemType;
    using SettingItem = SettingsScreen::SettingItem;
    auto& i18n = nxui::I18n::instance();

    std::vector<std::string> gradientNames;
    std::vector<nxui::Color> gradientSwatches;
    for (const auto& entry : switchu::ui::accent::palette()) {
        gradientNames.push_back(i18n.tr(entry.key, entry.fallback));
        gradientSwatches.push_back(entry.color);
    }

    SettingsScreen::Tab tab;
    tab.name = i18n.tr("settings.tabs.shortcuts", "Shortcut Bar");

    SettingItem section;
    section.type = ItemType::Section;
    section.label = i18n.tr("settings.shortcuts.section", "Applet shortcuts");
    tab.items.push_back(std::move(section));

    SettingItem size;
    size.type = ItemType::Slider;
    size.label = i18n.tr("settings.shortcuts.size", "Shortcut size");
    size.description = i18n.tr("settings.shortcuts.size_desc",
        "Scales the six shortcuts together with the profile tile, clock and "
        "battery, so the whole top bar grows or shrinks as one system. "
        "Independent of the game tile size.");
    size.sliderSteps = 80;
    size.valueBase = 70;
    size.valueSpan = 80;
    size.hasReset = true;
    size.resetValue = 0.375f;
    size.floatVal = (std::clamp(screen.m_sidebarScale, 70, 150) - 70) / 80.f;
    size.anim01 = size.floatVal;
    size.onChange = [&screen](SettingItem& self) {
        const int pct = 70 + static_cast<int>(
            std::lround(std::clamp(self.floatVal, 0.f, 1.f) * 80.f));
        screen.m_sidebarScale = pct;
        if (screen.m_sidebarScaleCb)
            screen.m_sidebarScaleCb(pct);
    };
    tab.items.push_back(std::move(size));

    SettingItem layout;
    layout.type = ItemType::Selector;
    layout.label = i18n.tr("settings.shortcuts.layout", "Shortcut layout");
    layout.description = i18n.tr("settings.shortcuts.layout_desc",
        "Row keeps the bare icons. Cards puts each shortcut on a card with its "
        "name, like CardsNX. Halo also rings and lifts the focused shortcut.");
    layout.options = {
        i18n.tr("settings.shortcuts.layout_row", "Row"),
        i18n.tr("settings.shortcuts.layout_cards", "Cards"),
        i18n.tr("settings.shortcuts.layout_halo", "Halo"),
    };
    layout.intVal = std::clamp(screen.m_shortcutLayoutMode, 0, 2);
    layout.onChange = [&screen](SettingItem& self) {
        screen.m_shortcutLayoutMode = std::clamp(self.intVal, 0, 2);
        if (screen.m_shortcutLayoutCb)
            screen.m_shortcutLayoutCb(screen.m_shortcutLayoutMode);
    };
    tab.items.push_back(std::move(layout));

    SettingItem edge;
    edge.type = ItemType::Selector;
    edge.label = i18n.tr("settings.shortcuts.edge", "Shortcut position");
    edge.description = i18n.tr("settings.shortcuts.edge_desc",
        "Top puts the shortcuts above the games, bottom puts them underneath. "
        "The games shift clear so nothing overlaps.");
    edge.options = {
        i18n.tr("settings.shortcuts.edge_top", "Top"),
        i18n.tr("settings.shortcuts.edge_bottom", "Bottom"),
    };
    edge.intVal = std::clamp(screen.m_shortcutEdge, 0, 1);
    edge.onChange = [&screen](SettingItem& self) {
        screen.m_shortcutEdge = std::clamp(self.intVal, 0, 1);
        if (screen.m_shortcutEdgeCb)
            screen.m_shortcutEdgeCb(screen.m_shortcutEdge);
    };
    tab.items.push_back(std::move(edge));

    SettingItem strip;
    strip.type = ItemType::Toggle;
    strip.label = i18n.tr("settings.shortcuts.strip", "Single strip background");
    strip.description = i18n.tr("settings.shortcuts.strip_desc",
        "Draws one continuous plate behind all six shortcuts instead of a "
        "pill around each one. Only the Top / Bottom strip layout uses it.");
    strip.boolVal = screen.m_shortcutStrip;
    strip.anim01 = strip.boolVal ? 1.f : 0.f;
    strip.onChange = [&screen](SettingItem& self) {
        screen.m_shortcutStrip = self.boolVal;
        if (screen.m_shortcutStripCb)
            screen.m_shortcutStripCb(screen.m_shortcutStrip);
    };
    tab.items.push_back(std::move(strip));

    SettingItem gradient;
    gradient.type = ItemType::Toggle;
    gradient.label = i18n.tr("settings.shortcuts.gradient", "Moving gradient");
    gradient.description = i18n.tr("settings.shortcuts.gradient_desc",
        "Animates a two-color gradient across the single strip background. "
        "Turn it off for a flat plate.");
    gradient.boolVal = screen.m_shortcutGradient;
    gradient.anim01 = gradient.boolVal ? 1.f : 0.f;
    gradient.onChange = [&screen](SettingItem& self) {
        screen.m_shortcutGradient = self.boolVal;
        if (screen.m_shortcutGradientCb)
            screen.m_shortcutGradientCb(screen.m_shortcutGradient);
    };
    tab.items.push_back(std::move(gradient));

    SettingItem gradientA;
    gradientA.type = ItemType::Selector;
    gradientA.label = i18n.tr("settings.shortcuts.gradient_a", "Gradient color 1");
    gradientA.description = i18n.tr("settings.shortcuts.gradient_a_desc",
        "First color of the moving gradient on the shortcut strip.");
    gradientA.options = gradientNames;
    gradientA.swatches = gradientSwatches;
    gradientA.intVal = std::clamp(screen.m_shortcutGradientA, 1,
                                  switchu::ui::accent::count()) - 1;
    gradientA.onChange = [&screen](SettingItem& self) {
        const int value = std::clamp(self.intVal, 0,
                                     switchu::ui::accent::count() - 1) + 1;
        screen.m_shortcutGradientA = value;
        if (screen.m_shortcutGradientACb)
            screen.m_shortcutGradientACb(value);
    };
    tab.items.push_back(std::move(gradientA));

    SettingItem gradientB;
    gradientB.type = ItemType::Selector;
    gradientB.label = i18n.tr("settings.shortcuts.gradient_b", "Gradient color 2");
    gradientB.description = i18n.tr("settings.shortcuts.gradient_b_desc",
        "Second color of the moving gradient. Pick a different color for the "
        "full sweep.");
    gradientB.options = gradientNames;
    gradientB.swatches = gradientSwatches;
    gradientB.intVal = std::clamp(screen.m_shortcutGradientB, 1,
                                  switchu::ui::accent::count()) - 1;
    gradientB.onChange = [&screen](SettingItem& self) {
        const int value = std::clamp(self.intVal, 0,
                                     switchu::ui::accent::count() - 1) + 1;
        screen.m_shortcutGradientB = value;
        if (screen.m_shortcutGradientBCb)
            screen.m_shortcutGradientBCb(value);
    };
    tab.items.push_back(std::move(gradientB));

    SettingItem flushEdge;
    flushEdge.type = ItemType::Toggle;
    flushEdge.label = i18n.tr("settings.shortcuts.flush_edge",
                              "Connect to top/bottom edge");
    flushEdge.description = i18n.tr("settings.shortcuts.flush_edge_desc",
        "Stretches the bar to the screen edge it sits on and squares off that "
        "edge, while the opposite edge keeps its rounded corners.");
    flushEdge.boolVal = screen.m_shortcutFlushTop;
    flushEdge.anim01 = flushEdge.boolVal ? 1.f : 0.f;
    flushEdge.onChange = [&screen](SettingItem& self) {
        screen.m_shortcutFlushTop = self.boolVal;
        if (screen.m_shortcutFlushTopCb)
            screen.m_shortcutFlushTopCb(screen.m_shortcutFlushTop);
    };
    tab.items.push_back(std::move(flushEdge));

    SettingItem vertical;
    vertical.type = ItemType::Slider;
    vertical.label = i18n.tr("settings.shortcuts.nudge_y",
                             "Move shortcuts up / down");
    vertical.description = i18n.tr("settings.shortcuts.nudge_y_desc",
        "Slides the shortcut row up or down in 2-pixel steps. It works at "
        "either edge and stops before the row leaves the screen.");
    vertical.sliderSteps = 24;
    vertical.valueBase = -24;
    vertical.valueSpan = 48;
    vertical.valueSigned = true;
    vertical.valueSuffix = " px";
    vertical.hasReset = true;
    vertical.resetValue = 0.5f;
    const int nudgeSteps = std::clamp(
        (std::clamp(screen.m_shortcutNudgeY, -24, 24) + 24) / 2, 0, 24);
    vertical.floatVal = static_cast<float>(nudgeSteps) / 24.f;
    vertical.anim01 = vertical.floatVal;
    vertical.onChange = [&screen](SettingItem& self) {
        const int step = static_cast<int>(
            std::lround(std::clamp(self.floatVal, 0.f, 1.f) * 24.f));
        screen.m_shortcutNudgeY = -24 + step * 2;
        if (screen.m_shortcutNudgeYCb)
            screen.m_shortcutNudgeYCb(screen.m_shortcutNudgeY);
    };
    tab.items.push_back(std::move(vertical));

    SettingItem optionalSection;
    optionalSection.type = ItemType::Section;
    optionalSection.label = i18n.tr("settings.shortcuts.optional_section",
                                    "YouTube Music and Discord");
    tab.items.push_back(std::move(optionalSection));

    SettingItem youtube;
    youtube.type = ItemType::Toggle;
    youtube.tag = "enable_youtube";
    youtube.label = i18n.tr("settings.shortcuts.enable_youtube",
                            "Enable YouTube Music");
    youtube.description = i18n.tr(
        "settings.shortcuts.enable_youtube_desc",
        "Shows the YouTube Music shortcut in the shortcut bar. Turn it off to "
        "hide the shortcut and stop YouTube Music: no music screen, no "
        "background service polling and less memory use.");
    youtube.boolVal = screen.m_ytMusicEnabled;
    youtube.anim01 = youtube.boolVal ? 1.f : 0.f;
    youtube.onChange = [&screen](SettingItem& self) {
        screen.m_ytMusicEnabled = self.boolVal;
        if (screen.m_ytMusicEnabledCb)
            screen.m_ytMusicEnabledCb(screen.m_ytMusicEnabled);
        screen.scheduleCurrentTabRefresh();
    };
    tab.items.push_back(std::move(youtube));

    SettingItem discord;
    discord.type = ItemType::Toggle;
    discord.tag = "enable_discord";
    discord.label = i18n.tr("settings.shortcuts.enable_discord",
                            "Enable Discord");
    discord.description = i18n.tr(
        "settings.shortcuts.enable_discord_desc",
        "Shows the Discord shortcut in the shortcut bar. Turn it off to hide "
        "the shortcut and stop Discord: the menu disconnects and stops all "
        "Discord network and image work.");
    discord.boolVal = screen.m_discordEnabled;
    discord.anim01 = discord.boolVal ? 1.f : 0.f;
    discord.onChange = [&screen](SettingItem& self) {
        screen.m_discordEnabled = self.boolVal;
        if (screen.m_discordEnabledCb)
            screen.m_discordEnabledCb(screen.m_discordEnabled);
        screen.scheduleCurrentTabRefresh();
    };
    tab.items.push_back(std::move(discord));

    {
        // Always built, shown only while both are on. The warning text is the
        // wrapped label so the whole warning is readable, and the row updates
        // in place on a toggle, so the tab does not reload and the cursor stays.
        SettingItem warning;
        warning.type = ItemType::Info;
        warning.tag = "yt_discord_both_warning";
        warning.label = i18n.tr(
            "settings.shortcuts.both_warning_text",
            "Warning: YouTube Music and Discord are both on. Together they use a "
            "lot of memory and network, which may cause instability and freezes. "
            "Turn one of them off if the menu becomes slow or unstable.");
        warning.infoText = "";
        warning.wrapLabel = true;
        warning.hidden = !(screen.m_ytMusicEnabled && screen.m_discordEnabled);
        tab.items.push_back(std::move(warning));
    }

    tab.onUpdate = [](SettingsScreen::Tab& current, TabbedOverlayScreen& base) {
        const bool sw = base.switchSettingsStyle();
        current.disabled = false;
        for (auto& item : current.items) {
            if (item.type == SettingsScreen::ItemType::Section)
                continue;
            // The shortcut bar look is fixed in the Switch HOME layout, so
            // only the optional client switches stay live there.
            const bool optional = item.tag == "enable_youtube"
                || item.tag == "enable_discord";
            item.enabled = !sw || optional;
        }
    };
    return tab;
}
