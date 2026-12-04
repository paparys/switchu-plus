#include "TabBuilders.hpp"
#include "screen_fit.hpp"
#include <nxui/core/I18n.hpp>
#include <switch.h>
#include <algorithm>
#include <cmath>

SettingsScreen::Tab settings::tabs::DisplayTab::build(SettingsScreen& screen) {
    using Tab = SettingsScreen::Tab;
    using SettingItem = SettingsScreen::SettingItem;
    using ItemType = SettingsScreen::ItemType;
    auto& i18n = nxui::I18n::instance();
    Tab t;
    t.name = i18n.tr("settings.tabs.display", "Display");

    {
        SettingItem it;
        it.label = i18n.tr("settings.display.section_screen", "Screen");
        it.type = ItemType::Section;
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it; it.label = i18n.tr("settings.display.brightness", "Brightness"); it.type = ItemType::Slider;
        float val = 0.5f;
        lblGetCurrentBrightnessSetting(&val);
        it.floatVal = val;
        it.anim01 = std::clamp(val, 0.f, 1.f);
        it.onChange = [](SettingItem& self) {
            lblSetCurrentBrightnessSetting(self.floatVal);
        };
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it; it.label = i18n.tr("settings.display.auto_brightness", "Auto-Brightness"); it.type = ItemType::Toggle;
        it.description = i18n.tr("settings.display.auto_brightness_desc", "Adjust brightness automatically based on ambient light.");
        bool val = false;
        lblIsAutoBrightnessControlEnabled(&val);
        it.boolVal = val;
        it.anim01 = val ? 1.f : 0.f;
        it.onChange = [](SettingItem& self) {
            if (self.boolVal)
                lblEnableAutoBrightnessControl();
            else
                lblDisableAutoBrightnessControl();
        };
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it; it.label = i18n.tr("settings.display.burn_in", "Screen Burn-In Reduction"); it.type = ItemType::Toggle;
        it.description = i18n.tr("settings.display.burn_in_desc", "Reduce screen burn-in during long usage.");
        bool val = false;
        SetSysBacklightSettings bl{};
        if (R_SUCCEEDED(setsysGetBacklightSettings(&bl)))
            val = (bl.auto_brightness_flags & 1) != 0;
        it.boolVal = val;
        it.anim01 = val ? 1.f : 0.f;
        it.onChange = [](SettingItem& self) {
            SetSysBacklightSettings bl{};
            if (R_SUCCEEDED(setsysGetBacklightSettings(&bl))) {
                if (self.boolVal)
                    bl.auto_brightness_flags |= 1;
                else
                    bl.auto_brightness_flags &= ~1u;
                setsysSetBacklightSettings(&bl);
            }
        };
        t.items.push_back(std::move(it));
    }

    {
        // The menu's own pacing target. Auto follows the display vsync; a fixed
        // rate matches a 70 Hz / 120 Hz output explicitly, or caps the loop when
        // the panel runs faster than the menu needs.
        SettingItem it;
        it.label = i18n.tr("settings.display.refresh_rate", "Refresh Rate");
        it.type = ItemType::Slider;
        it.description = i18n.tr("settings.display.refresh_rate_desc",
            "Frame pacing target for the menu. Auto follows the display; pick a rate to match a 70 Hz or 120 Hz output.");
        it.valueLabels = {
            i18n.tr("common.auto", "Auto"),
            "60 Hz", "70 Hz", "72 Hz", "75 Hz", "90 Hz", "100 Hz", "120 Hz"
        };
        it.sliderSteps = SettingsScreen::kRefreshRateCount - 1;
        const int idx = std::clamp(screen.m_refreshRate, 0,
                                   SettingsScreen::kRefreshRateCount - 1);
        it.floatVal = static_cast<float>(idx)
                    / static_cast<float>(SettingsScreen::kRefreshRateCount - 1);
        it.anim01 = it.floatVal;
        it.onChange = [&screen](SettingItem& self) {
            const int last = SettingsScreen::kRefreshRateCount - 1;
            const int picked = std::clamp(
                static_cast<int>(std::lround(self.floatVal * static_cast<float>(last))),
                0, last);
            screen.m_refreshRate = picked;
            if (screen.m_refreshRateCb) screen.m_refreshRateCb(picked);
        };
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it;
        it.label = i18n.tr("settings.display.section_tv", "TV output");
        it.type = ItemType::Section;
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it; it.label = i18n.tr("settings.audio.tv_resolution", "TV Resolution"); it.type = ItemType::Selector;
        it.description = i18n.tr("settings.audio.tv_resolution_desc", "Adjust HDMI resolution. Auto uses recommended value.");
        it.options = {
            i18n.tr("common.auto", "Auto"),
            i18n.tr("settings.audio.res_720p", "720p"),
            i18n.tr("settings.audio.res_1080p", "1080p")
        };
        SetSysTvSettings tv{};
        if (R_SUCCEEDED(setsysGetTvSettings(&tv)))
            it.intVal = std::clamp((int)tv.tv_resolution, 0, 2);
        it.onChange = [](SettingItem& self) {
            SetSysTvSettings tv{};
            if (R_SUCCEEDED(setsysGetTvSettings(&tv))) {
                tv.tv_resolution = (s32)self.intVal;
                setsysSetTvSettings(&tv);
            }
            // TV settings only apply docked — pass Console so a stale handheld
            // appletGetOperationMode() cache cannot no-op the resize (#214).
            switchu::menu::applyScreenUnderscan(
                static_cast<int>(AppletOperationMode_Console));
        };
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it; it.label = i18n.tr("settings.audio.hdmi_rgb_range", "HDMI RGB Range"); it.type = ItemType::Selector;
        it.description = i18n.tr("settings.audio.hdmi_rgb_range_desc", "Full for PC monitors, Limited for most TVs.");
        it.options = {
            i18n.tr("common.auto", "Auto"),
            i18n.tr("settings.audio.full", "Full"),
            i18n.tr("settings.audio.limited", "Limited")
        };
        SetSysTvSettings tv{};
        if (R_SUCCEEDED(setsysGetTvSettings(&tv)))
            it.intVal = std::clamp((int)tv.rgb_range, 0, 2);
        it.onChange = [](SettingItem& self) {
            SetSysTvSettings tv{};
            if (R_SUCCEEDED(setsysGetTvSettings(&tv))) {
                tv.rgb_range = (s32)self.intVal;
                setsysSetTvSettings(&tv);
            }
        };
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it; it.label = i18n.tr("settings.display.tv_screen_size", "TV Screen Size"); it.type = ItemType::Slider;
        it.description = i18n.tr("settings.display.tv_screen_size_desc", "Adjust overscan so the full image is visible.");
        // The slider spans 80%..100% in 1% steps: 21 positions, 20 steps.
        constexpr u32 kMinUnderscan = 80;
        constexpr u32 kMaxUnderscan = 100;
        constexpr u32 kUnderscanRange = kMaxUnderscan - kMinUnderscan;
        u32 underscan = kMaxUnderscan;
        SetSysTvSettings tv{};
        if (R_SUCCEEDED(setsysGetTvSettings(&tv)))
            underscan = std::clamp(tv.underscan, kMinUnderscan, kMaxUnderscan);
        it.floatVal = static_cast<float>(underscan - kMinUnderscan) / static_cast<float>(kUnderscanRange);
        it.anim01 = std::clamp(it.floatVal, 0.f, 1.f);
        it.sliderSteps = static_cast<int>(kUnderscanRange);
        it.onChange = [=](SettingItem& self) {
            const u32 percent = kMinUnderscan
                + std::clamp(static_cast<u32>(self.floatVal * static_cast<float>(kUnderscanRange) + 0.5f),
                             0u, kUnderscanRange);
            SetSysTvSettings tv{};
            if (R_SUCCEEDED(setsysGetTvSettings(&tv))) {
                tv.underscan = percent;
                setsysSetTvSettings(&tv);
            }
            // Resize layer + display magnification live (stock Adjust Screen
            // Size). Force Console — TV Screen Size is meaningless handheld,
            // and the library-applet mode cache is often stuck there (#214).
            switchu::menu::applyScreenUnderscan(
                static_cast<int>(AppletOperationMode_Console));
        };
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it;
        it.label = i18n.tr("settings.display.section_album", "Screenshots");
        it.type = ItemType::Section;
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it; it.label = i18n.tr("settings.display.album_storage", "Primary Album Storage"); it.type = ItemType::Selector;
        it.description = i18n.tr("settings.display.album_storage_desc", "Where screenshots and videos are saved.");
        it.options = {
            i18n.tr("settings.display.album_sd", "SD Card"),
            i18n.tr("settings.display.album_nand", "NAND")
        };
        SetSysPrimaryAlbumStorage storage = SetSysPrimaryAlbumStorage_SdCard;
        setsysGetPrimaryAlbumStorage(&storage);
        it.intVal = (storage == SetSysPrimaryAlbumStorage_SdCard) ? 0 : 1;
        it.onChange = [](SettingItem& self) {
            SetSysPrimaryAlbumStorage s = (self.intVal == 0)
                ? SetSysPrimaryAlbumStorage_SdCard
                : SetSysPrimaryAlbumStorage_Nand;
            setsysSetPrimaryAlbumStorage(s);
        };
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it;
        it.label = i18n.tr("settings.display.section_advanced", "Advanced");
        it.type = ItemType::Section;
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it; it.label = i18n.tr("settings.display.ui_wireframe", "UI Wireframe"); it.type = ItemType::Toggle;
        it.description = i18n.tr("settings.display.ui_wireframe_desc", "Show outlines of all Box widgets for layout debugging.");
        it.boolVal = screen.m_wireframeEnabled;
        it.anim01 = it.boolVal ? 1.f : 0.f;
        it.onChange = [&screen](SettingItem& self) {
            screen.m_wireframeEnabled = self.boolVal;
            if (screen.m_wireframeCb) screen.m_wireframeCb(self.boolVal);
        };
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it;
        it.label = i18n.tr("settings.display.section_portrait", "Flip-Grip / Portrait");
        it.type = ItemType::Section;
        t.items.push_back(std::move(it));
    }

    {
        // HOME can be held sideways: the canvas becomes 720x1280 and every
        // overlay lays itself out for the tall panel.
        SettingItem it;
        it.type = ItemType::Selector;
        it.label = i18n.tr("settings.display.home_orientation", "Home orientation");
        it.description = i18n.tr("settings.display.home_orientation_desc",
            "Rotate the whole menu for Flip-Grip. Portrait uses a top tab strip in "
            "settings and a taller grid.");
        it.options = {
            i18n.tr("settings.display.orientation_landscape", "Landscape"),
            i18n.tr("settings.display.orientation_rot90", "Rotate 90\u00B0"),
            i18n.tr("settings.display.orientation_rot180", "Rotate 180\u00B0"),
            i18n.tr("settings.display.orientation_rot270", "Rotate 270\u00B0"),
        };
        it.intVal = std::clamp(static_cast<int>(screen.m_homeOrientation), 0, 3);
        it.onChange = [&screen](SettingItem& self) {
            const int idx = std::clamp(self.intVal, 0, 3);
            screen.m_homeOrientation = static_cast<HomeOrientation>(idx);
            if (screen.m_homeOrientationCb)
                screen.m_homeOrientationCb(screen.m_homeOrientation);
        };
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it;
        it.type = ItemType::Toggle;
        it.label = i18n.tr("settings.display.orientation_button", "Left stick button rotates");
        it.description = i18n.tr("settings.display.orientation_button_desc",
            "Click the left stick on HOME to cycle through the enabled orientations.");
        it.boolVal = screen.m_homeOrientationButton;
        it.anim01 = it.boolVal ? 1.f : 0.f;
        it.onChange = [&screen](SettingItem& self) {
            screen.m_homeOrientationButton = self.boolVal;
            if (screen.m_homeOrientationButtonCb)
                screen.m_homeOrientationButtonCb(self.boolVal);
        };
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it;
        it.type = ItemType::Toggle;
        it.label = i18n.tr("settings.display.separate_portrait", "Separate portrait layout");
        it.description = i18n.tr("settings.display.separate_portrait_desc",
            "Keep a portrait arrangement of the grid apart from the landscape one.");
        it.boolVal = screen.m_separatePortraitLayout;
        it.anim01 = it.boolVal ? 1.f : 0.f;
        it.onChange = [&screen](SettingItem& self) {
            screen.m_separatePortraitLayout = self.boolVal;
            if (screen.m_separatePortraitLayoutCb)
                screen.m_separatePortraitLayoutCb(self.boolVal);
        };
        t.items.push_back(std::move(it));
    }

    // Dock detection changes the same output path this tab configures, so the
    // docked size and carousel rows belong here instead of a separate tab.
    DockedTab::appendTo(screen, t);

    return t;
}
