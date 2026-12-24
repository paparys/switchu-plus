#include "TabBuilders.hpp"

#include <nxui/core/I18n.hpp>

#include <algorithm>
#include <cmath>

SettingsScreen::Tab settings::tabs::LaunchTab::build(SettingsScreen& screen) {
    using ItemType = SettingsScreen::ItemType;
    using SettingItem = SettingsScreen::SettingItem;
    auto& i18n = nxui::I18n::instance();

    SettingsScreen::Tab tab;
    tab.name = i18n.tr("settings.tabs.launch", "Launch Animation");

    SettingItem styleSection;
    styleSection.type = ItemType::Section;
    styleSection.label = i18n.tr("settings.launch.style_section", "Transition");
    tab.items.push_back(std::move(styleSection));

    SettingItem style;
    style.type = ItemType::Selector;
    style.tag = "launch_style";
    style.label = i18n.tr("settings.launch.style", "Launch animation");
    style.description = i18n.tr("settings.launch.style_desc",
        "How a game tile hands off to the title. Zoom pushes the tile toward "
        "you, Fade dissolves it in place, Slide brings it to the centre, "
        "Pulse breathes with soft rings before the screen goes black, "
        "Cartridge Flip turns a Switch game card over to show its back, and "
        "Cartridge Insert pops in a Switch console and slides the game card "
        "into its real slot on the top-right edge until it clicks.");
    style.options = {
        i18n.tr("settings.launch.style_zoom", "Zoom"),
        i18n.tr("settings.launch.style_fade", "Fade"),
        i18n.tr("settings.launch.style_slide", "Slide"),
        i18n.tr("settings.launch.style_pulse", "Pulse"),
        i18n.tr("settings.launch.style_cartridge_flip", "Cartridge Flip"),
        i18n.tr("settings.launch.style_cartridge_insert", "Cartridge Insert"),
    };
    style.intVal = std::clamp(screen.m_launchAnimationStyle, 0, 5);
    style.onChange = [&screen](SettingItem& self) {
        screen.m_launchAnimationStyle = std::clamp(self.intVal, 0, 5);
        screen.notifyLaunchAnimationStyle(screen.m_launchAnimationStyle);
    };
    tab.items.push_back(std::move(style));

    SettingItem timingSection;
    timingSection.type = ItemType::Section;
    timingSection.label = i18n.tr("settings.launch.timing_section", "Timing & feel");
    tab.items.push_back(std::move(timingSection));

    SettingItem speed;
    speed.type = ItemType::Slider;
    speed.label = i18n.tr("settings.launch.speed", "Animation speed");
    speed.description = i18n.tr("settings.launch.speed_desc",
        "Scales the tile movement and hold before the black hand-off. 100% is "
        "the original pace; lower is slower and more cinematic, higher is "
        "snappier.");
    speed.sliderSteps = 100;
    speed.valueBase = 50;
    speed.valueSpan = 100;
    speed.valueSuffix = "%";
    speed.hasReset = true;
    speed.resetValue = 0.5f;
    speed.floatVal = (std::clamp(screen.m_launchAnimationSpeed, 50, 150) - 50) / 100.f;
    speed.anim01 = speed.floatVal;
    speed.onChange = [&screen](SettingItem& self) {
        const int value = 50 + static_cast<int>(std::lround(
            std::clamp(self.floatVal, 0.f, 1.f) * 100.f));
        self.floatVal = (value - 50) / 100.f;
        screen.m_launchAnimationSpeed = value;
        screen.notifyLaunchAnimationSpeed(value);
    };
    tab.items.push_back(std::move(speed));

    SettingItem intensity;
    intensity.type = ItemType::Slider;
    intensity.label = i18n.tr("settings.launch.intensity", "Motion amount");
    intensity.description = i18n.tr("settings.launch.intensity_desc",
        "How far the tile travels, how far it scales, and how strong the glow "
        "and dimming are. 0% keeps the hand-off almost still.");
    intensity.sliderSteps = 100;
    intensity.valueSpan = 100;
    intensity.valueSuffix = "%";
    intensity.hasReset = true;
    intensity.resetValue = 1.f;
    intensity.floatVal = std::clamp(screen.m_launchAnimationIntensity, 0, 100) / 100.f;
    intensity.anim01 = intensity.floatVal;
    intensity.onChange = [&screen](SettingItem& self) {
        const int value = static_cast<int>(std::lround(
            std::clamp(self.floatVal, 0.f, 1.f) * 100.f));
        screen.m_launchAnimationIntensity = value;
        screen.notifyLaunchAnimationIntensity(value);
    };
    tab.items.push_back(std::move(intensity));

    SettingItem fade;
    fade.type = ItemType::Slider;
    fade.label = i18n.tr("settings.launch.fade", "Fade to black");
    fade.description = i18n.tr("settings.launch.fade_desc",
        "How long the tile takes to dissolve after it settles. Short feels "
        "arcade-quick; long feels like a console boot sequence.");
    fade.sliderSteps = 72;
    fade.valueBase = 80;
    fade.valueSpan = 720;
    fade.valueSuffix = " ms";
    fade.hasReset = true;
    fade.resetValue = (250.f - 80.f) / 720.f;
    fade.floatVal = (std::clamp(screen.m_launchAnimationFadeMs, 80, 800) - 80) / 720.f;
    fade.anim01 = fade.floatVal;
    fade.onChange = [&screen](SettingItem& self) {
        const int value = 80 + static_cast<int>(std::lround(
            std::clamp(self.floatVal, 0.f, 1.f) * 720.f));
        self.floatVal = (value - 80) / 720.f;
        screen.m_launchAnimationFadeMs = value;
        screen.notifyLaunchAnimationFade(value);
    };
    tab.items.push_back(std::move(fade));

    SettingItem preview;
    preview.type = ItemType::Info;
    preview.label = i18n.tr("settings.launch.preview", "Preview");
    preview.infoText = i18n.tr("settings.launch.preview_value",
        "Open any game to preview the current transition.");
    tab.items.push_back(std::move(preview));

    SettingItem hint;
    hint.type = ItemType::Info;
    hint.label = i18n.tr("settings.launch.hint", "Good to know");
    hint.infoText = i18n.tr("settings.launch.hint_value",
        "Resuming a suspended game keeps its short black fade; this transition "
        "plays on a cold launch.");
    tab.items.push_back(std::move(hint));

    // The two cartridge transitions only fit the cartridge icon look. When
    // cartridge icons are off (or blocked by poster artwork), grey those two
    // choices out and do not let them be picked.
    tab.onUpdate = [](SettingsScreen::Tab& current, TabbedOverlayScreen& base) {
        auto& owner = static_cast<SettingsScreen&>(base);
        const bool cartridgeOn =
            owner.cartridgeIcons() && !owner.posterIconsEnabled();
        const auto& i18n = nxui::I18n::instance();
        const std::string baseDesc = i18n.tr("settings.launch.style_desc",
            "How a game tile hands off to the title. Zoom pushes the tile toward "
            "you, Fade dissolves it in place, Slide brings it to the centre, "
            "Pulse breathes with soft rings before the screen goes black, "
            "Cartridge Flip turns a Switch game card over to show its back, and "
            "Cartridge Insert pops in a Switch console and slides the game card "
            "into its real slot on the top-right edge until it clicks.");
        const std::string disabledDesc = i18n.tr("settings.launch.style_desc_cartridge_off",
            "How a game tile hands off to the title. Zoom pushes the tile toward "
            "you, Fade dissolves it in place, Slide brings it to the centre and "
            "Pulse breathes with soft rings. Cartridge Flip and Cartridge Insert "
            "are disabled while Cartridge icons are off in Appearance.");
        for (auto& item : current.items) {
            if (item.tag != "launch_style")
                continue;
            if (item.optionDisabled.size() != item.options.size())
                item.optionDisabled.assign(item.options.size(), false);
            if (item.options.size() > 4)
                item.optionDisabled[4] = !cartridgeOn;
            if (item.options.size() > 5)
                item.optionDisabled[5] = !cartridgeOn;
            if (!cartridgeOn && item.intVal >= 4)
                item.intVal = 0;
            const std::string& desc = cartridgeOn ? baseDesc : disabledDesc;
            if (item.description != desc)
                item.description = desc;
        }
    };

    return tab;
}
