#include "TabBuilders.hpp"
#include <nxui/core/I18n.hpp>

#ifndef SWITCHU_VERSION
#define SWITCHU_VERSION "unknown"
#endif

SettingsScreen::Tab settings::tabs::AboutTab::build(SettingsScreen& /* screen */) {
    using Tab = SettingsScreen::Tab;
    using SettingItem = SettingsScreen::SettingItem;
    using ItemType = SettingsScreen::ItemType;
    auto& i18n = nxui::I18n::instance();
    Tab t;
    t.name = i18n.tr("settings.tabs.about", "About");

    {
        SettingItem it;
        it.label = i18n.tr("settings.about.section_application", "Application");
        it.type  = ItemType::Section;
        t.items.push_back(std::move(it));
    }

    // Application info
    {
        SettingItem it;
        it.label = i18n.tr("settings.about.version", "Version");
        it.type  = ItemType::Info;
        it.infoText = "SwitchU Plus " SWITCHU_VERSION;
        t.items.push_back(std::move(it));
    }

    // Fork identity and the orientation caveat are shown here so a build on the
    // SD card is self-describing: users can tell which fork they run without
    // digging through the release page.
    {
        SettingItem it;
        it.label = i18n.tr("settings.about.fork_build", "Build");
        it.type  = ItemType::Info;
        it.infoText = i18n.tr("settings.about.fork_build_value",
                              "SwitchU Plus (switchu-plus)");
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it;
        it.label = i18n.tr(
            "settings.about.fork_warning",
            "This build is for landscape mode. Portrait (Flip-Grip) and other "
            "orientations are experimental and may look broken.");
        it.type  = ItemType::Info;
        it.infoText = "";
        it.wrapLabel = true;
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it;
        it.label = i18n.tr("settings.about.fork_source", "Fork source");
        it.type  = ItemType::Info;
        it.infoText = i18n.tr("settings.about.fork_source_value",
                              "github.com/paparys/switchu-plus");
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it;
        it.label = i18n.tr("settings.about.author", "Author");
        it.type  = ItemType::Info;
        it.infoText = "PoloNX";
        t.items.push_back(std::move(it));
    }

    // License
    {
        SettingItem it;
        it.label = i18n.tr("settings.about.license", "License");
        it.type  = ItemType::Info;
        it.infoText = i18n.tr("settings.about.license_value", "GPL-3.0");
        t.items.push_back(std::move(it));
    }

    // Source code
    {
        SettingItem it;
        it.label = i18n.tr("settings.about.source_code", "Source Code");
        it.type  = ItemType::Info;
        it.infoText = i18n.tr("settings.about.source_code_value", "github.com/PoloNX/SwitchU");
        t.items.push_back(std::move(it));
    }

    // Acknowledgements
    {
        SettingItem it;
        it.label = i18n.tr("settings.about.acknowledgements", "Acknowledgements");
        it.type  = ItemType::Section;
        t.items.push_back(std::move(it));
    }

    {
        SettingItem it;
        it.label = i18n.tr("settings.about.acknowledgements_desc",
                           "Special thanks to everyone who contributed to this project.");
        it.type  = ItemType::Info;
        it.infoText = "";
        it.wrapLabel = true;
        t.items.push_back(std::move(it));
    }

    {
        // The bottom HOME card follows the box-art card language of CardsNX.
        SettingItem it;
        it.label = i18n.tr("settings.about.card_design", "Home card design");
        it.type  = ItemType::Info;
        it.infoText = "CardsNX by ad3333m";
        t.items.push_back(std::move(it));
    }

    return t;
}
