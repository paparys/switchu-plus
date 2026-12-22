#include "TabBuilders.hpp"

#include "widgets/YouTubeMusicScreen.hpp"
#include <nxui/core/I18n.hpp>
#include <switube/ipc_protocol.h>
#include <switube/status_cache.hpp>

// YouTube Music controls for the menu: the player quality, a shortcut to the
// full screen and the saved playlist edits. The rows only report a request; the
// app owns Config and the Switube service.
SettingsScreen::Tab settings::tabs::MusicTab::build(SettingsScreen& screen) {
    using ItemType = SettingsScreen::ItemType;
    using SettingItem = SettingsScreen::SettingItem;
    auto& i18n = nxui::I18n::instance();

    SettingsScreen::Tab tab;
    tab.name = i18n.tr("settings.tabs.youtube", "YouTube Music");

    {
        SettingItem section;
        section.type = ItemType::Section;
        section.label = i18n.tr("settings.youtube.section_player", "Player");
        tab.items.push_back(std::move(section));
    }

    {
        SettingItem enabled;
        enabled.type = ItemType::Toggle;
        enabled.label = i18n.tr("settings.youtube.enable", "Enable YouTube Music");
        enabled.description = i18n.tr(
            "settings.youtube.enable_desc",
            "Shows the YouTube Music shortcut and starts the music screen and "
            "background music. Turn it off to save memory and CPU.");
        enabled.boolVal = screen.youtubeMusicEnabled();
        enabled.anim01 = enabled.boolVal ? 1.f : 0.f;
        enabled.onChange = [&screen](SettingItem& self) {
            screen.m_ytMusicEnabled = self.boolVal;
            if (screen.m_ytMusicEnabledCb)
                screen.m_ytMusicEnabledCb(screen.m_ytMusicEnabled);
            screen.scheduleCurrentTabRefresh();
        };
        tab.items.push_back(std::move(enabled));
    }

    {
        // Always built, shown only while both are on. The warning text is the
        // wrapped label so the whole warning is readable; the row updates in
        // place on a toggle without reloading the tab.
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
        warning.hidden = !(screen.youtubeMusicEnabled() && screen.discordEnabled());
        tab.items.push_back(std::move(warning));
    }

    {
        // The poller cache answers at once, so this row never waits on the
        // sysmodule while the tab loads in the background. It is not read at
        // all while YouTube Music is disabled, so the poller stays asleep.
        const bool featureOn = screen.youtubeMusicEnabled();
        SwitubeIpcStatus status{};
        const bool online = featureOn && switube_status::status(status) &&
                            status.abi_version == SWITUBE_IPC_STATUS_ABI_VERSION;
        SettingItem info;
        info.type = ItemType::Info;
        info.label = i18n.tr("settings.youtube.service", "Music service");
        info.infoText = !featureOn
            ? i18n.tr("settings.youtube.service_disabled", "Disabled")
            : (online ? i18n.tr("settings.youtube.running", "Running")
                      : i18n.tr("settings.youtube.stopped", "Not running"));
        tab.items.push_back(std::move(info));
    }

    {
        SettingItem quality;
        quality.type = ItemType::Toggle;
        quality.label = i18n.tr("settings.youtube.high_quality", "High quality audio");
        quality.description = i18n.tr(
            "settings.youtube.high_quality_desc",
            "Ask YouTube Music for the best audio. It uses more memory while a song plays.");
        quality.boolVal = screen.youtubeMusicHighQuality();
        quality.anim01 = quality.boolVal ? 1.f : 0.f;
        quality.onChange = [&screen](SettingItem& self) {
            screen.notifyYouTubeMusicHighQuality(self.boolVal);
        };
        tab.items.push_back(std::move(quality));
    }

    {
        SettingItem resume;
        resume.type = ItemType::Toggle;
        resume.label = i18n.tr("settings.youtube.auto_resume",
                               "Resume last song at start");
        resume.description = i18n.tr(
            "settings.youtube.auto_resume_desc",
            "Plays your last YouTube Music song from Downloads when the menu starts. The song must be downloaded.");
        resume.boolVal = screen.youtubeMusicAutoResume();
        resume.anim01 = resume.boolVal ? 1.f : 0.f;
        resume.onChange = [&screen](SettingItem& self) {
            screen.notifyYouTubeMusicAutoResume(self.boolVal);
        };
        tab.items.push_back(std::move(resume));
    }

    {
        SettingItem mute;
        mute.type = ItemType::Toggle;
        mute.label = i18n.tr("settings.youtube.game_mute", "Mute game audio");
        mute.description = i18n.tr(
            "settings.youtube.game_mute_desc",
            "Game and homebrew sound goes quiet while music plays. The menu keeps its sound. Turn this off if a game stays silent.");
        mute.boolVal = screen.youtubeGameMute();
        mute.anim01 = mute.boolVal ? 1.f : 0.f;
        mute.onChange = [&screen](SettingItem& self) {
            screen.notifyYouTubeGameMute(self.boolVal);
        };
        tab.items.push_back(std::move(mute));
    }

    {
        SettingItem open;
        open.type = ItemType::Action;
        open.label = i18n.tr("settings.youtube.open", "Open YouTube Music");
        open.buttonLabel = i18n.tr("settings.youtube.open_button", "Open");
        open.description = i18n.tr("settings.youtube.open_desc",
                                   "Opens the YouTube Music screen.");
        open.hidden = !screen.youtubeMusicEnabled();
        open.onChange = [&screen](SettingItem&) {
            screen.notifyOpenYouTubeMusic();
        };
        tab.items.push_back(std::move(open));
    }

    {
        SettingItem section;
        section.type = ItemType::Section;
        section.label = i18n.tr("settings.youtube.section_playlists", "Playlists");
        tab.items.push_back(std::move(section));
    }

    {
        SettingItem tools;
        tools.type = ItemType::Toggle;
        tools.label = i18n.tr("settings.youtube.playlist_tools",
                              "Playlist tools in the player");
        tools.description = i18n.tr(
            "settings.youtube.playlist_tools_desc",
            "Shows the playlist panel on R3. It renames a playlist and moves its songs.");
        tools.boolVal = screen.youtubePlaylistTools();
        tools.anim01 = tools.boolVal ? 1.f : 0.f;
        tools.onChange = [&screen](SettingItem& self) {
            screen.notifyYouTubePlaylistTools(self.boolVal);
        };
        tab.items.push_back(std::move(tools));
    }

    {
        SettingItem create;
        create.type = ItemType::Action;
        create.label = i18n.tr("settings.youtube.create", "Create playlist");
        create.buttonLabel = i18n.tr("settings.youtube.create_button", "Create");
        create.description = i18n.tr(
            "settings.youtube.create_desc",
            "Type a name. The new playlist appears in the player's playlist picker.");
        create.onChange = [&screen](SettingItem&) {
            auto& tr = nxui::I18n::instance();
            const std::string title =
                tr.tr("settings.youtube.create_title", "New playlist");
            const std::string guide =
                tr.tr("settings.youtube.create_guide", "Playlist name");
            screen.requestTextEntry(
                title, guide, std::string(), 64,
                [&screen](const std::string& name) {
                    auto& text = nxui::I18n::instance();
                    if (YouTubeMusicScreen::createSavedPlaylist(name)) {
                        screen.requestToast(text.tr("settings.youtube.created",
                                                    "Playlist created."));
                    } else {
                        screen.requestToast(text.tr(
                            "settings.youtube.create_failed",
                            "Type a name that is not used yet."));
                    }
                    screen.scheduleYouTubePlaylistRefresh();
                });
        };
        tab.items.push_back(std::move(create));
    }

    const auto edits = YouTubeMusicScreen::savedPlaylistEdits();
    if (edits.empty()) {
        SettingItem none;
        none.type = ItemType::Info;
        none.label = i18n.tr("settings.youtube.playlists_none",
                             "No saved playlists");
        none.infoText = i18n.tr(
            "settings.youtube.playlists_none_text",
            "Create a playlist here, or open one in YouTube Music and press R3 to rename it or move its songs.");
        tab.items.push_back(std::move(none));
    } else {
        SettingItem header;
        header.type = ItemType::Info;
        header.label = i18n.tr("settings.youtube.saved_playlists", "Saved playlists");
        header.infoText = i18n.tr("settings.youtube.saved_count", "%1 saved");
        const auto marker = header.infoText.find("%1");
        if (marker != std::string::npos)
            header.infoText.replace(marker, 2, std::to_string(edits.size()));
        tab.items.push_back(std::move(header));

        const std::string renameTitle =
            i18n.tr("youtube.rename_title", "Rename playlist");
        const std::string renameGuide =
            i18n.tr("youtube.rename_guide", "Playlist name");
        const std::string savedToast =
            i18n.tr("settings.youtube.rename_saved", "Playlist name saved.");
        const std::string resetToast =
            i18n.tr("settings.youtube.reset_saved", "Playlist changes removed.");
        const std::string resetLabel =
            i18n.tr("settings.youtube.row_reset", "Reset");
        for (const auto& edit : edits) {
            SettingItem row;
            row.type = ItemType::Action;
            row.label = edit.name.empty() ? edit.key : edit.name;
            row.buttonLabel = i18n.tr("settings.youtube.row_rename", "Rename");
            row.secondaryButtonLabel = resetLabel;
            std::string description;
            if (edit.trackCount > 0) {
                description = i18n.tr("settings.youtube.saved_order",
                                      "Saved order of %1 songs");
                const auto marker = description.find("%1");
                if (marker != std::string::npos)
                    description.replace(marker, 2, std::to_string(edit.trackCount));
            } else {
                description = i18n.tr("settings.youtube.saved_name_only",
                                      "Saved playlist name");
            }
            if (edit.songCount > 0) {
                std::string songs = i18n.tr("settings.youtube.saved_songs",
                                            "%1 songs added");
                const auto marker = songs.find("%1");
                if (marker != std::string::npos)
                    songs.replace(marker, 2, std::to_string(edit.songCount));
                description += "  |  " + songs;
            }
            if (!edit.name.empty() && edit.name != edit.key)
                description += "  |  " + edit.key;
            row.description = description;
            const std::string key = edit.key;
            const std::string current = row.label;
            row.onChange = [&screen, key, current, renameTitle, renameGuide, savedToast](
                               SettingItem&) {
                screen.requestTextEntry(
                    renameTitle, renameGuide, current, 64,
                    [&screen, key, savedToast](const std::string& name) {
                        YouTubeMusicScreen::renameSavedPlaylist(key, name);
                        screen.requestToast(savedToast);
                        screen.scheduleYouTubePlaylistRefresh();
                    });
            };
            row.onSecondary = [&screen, key, resetToast](SettingItem&) {
                YouTubeMusicScreen::resetSavedPlaylist(key);
                screen.requestToast(resetToast);
                screen.scheduleYouTubePlaylistRefresh();
            };
            tab.items.push_back(std::move(row));
        }
    }

    {
        SettingItem reset;
        reset.type = ItemType::Action;
        reset.label = i18n.tr("settings.youtube.reset_playlists",
                              "Clear playlist changes");
        reset.buttonLabel = i18n.tr("settings.youtube.reset_button", "Clear");
        reset.description = i18n.tr(
            "settings.youtube.reset_playlists_desc",
            "Removes every saved playlist name and song order.");
        reset.onChange = [&screen](SettingItem&) {
            screen.notifyResetYouTubePlaylists();
        };
        tab.items.push_back(std::move(reset));
    }

    return tab;
}
