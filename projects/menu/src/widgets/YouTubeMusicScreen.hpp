#pragma once

#include <nxui/core/Font.hpp>
#include <nxui/core/Input.hpp>
#include <nxui/Theme.hpp>
#include <nxui/core/Renderer.hpp>
#include <nxui/core/Texture.hpp>
#include <nxui/widgets/Widget.hpp>
#include <switube/ipc_protocol.h>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

// Full-screen YouTube Music browser for Switube's background sysmodule. Browse
// and playback run inside the sysmodule; this screen only displays the IPC
// snapshots and sends commands, so menu audio is never decoded here.
class YouTubeMusicScreen final : public nxui::Widget {
public:
    struct Callbacks {
        std::function<void()> onClosed;
        std::function<void()> onSearchRequested;
        std::function<void()> onNavigate;
        std::function<void()> onActivate;
        // Opens the menu's text prompt for a playlist name. The screen saves
        // the new name when the user accepts it.
        std::function<void(const std::string& current,
                           std::function<void(const std::string&)> accept)>
            onRenameRequested;
        // A new song started playing. The menu saves it for auto resume.
        std::function<void(const std::string& title, const std::string& artist)>
            onTrackSeen;
        // The song changed after the first status read of this open. The menu
        // shows its toast card here.
        std::function<void(const std::string& title, const std::string& artist)>
            onTrackChanged;
    };

    YouTubeMusicScreen();
    ~YouTubeMusicScreen() override;

    void setFont(nxui::Font* f) { m_font = f; }
    void setSmallFont(nxui::Font* f) { m_smallFont = f; }
    void setTheme(const nxui::Theme* t) { m_theme = t; }
    void setCallbacks(Callbacks cb) { m_cb = std::move(cb); }
    // The menu's YouTube Music setting. The screen sends it to the sysmodule
    // every time it connects, so a fresh boot uses the saved value.
    void setHighQuality(bool on) { m_highQuality = on; }
    void pushHighQuality();
    // Settings can hide the R3 playlist panel.
    void setPlaylistToolsEnabled(bool on) { m_playlistToolsEnabled = on; }
    // One song saved in a playlist. id is the YouTube ID when the song came
    // from Downloads, so the playlist can be played.
    struct PlaylistSong {
        std::string title;
        std::string artist;
        std::string id;
        bool operator==(const PlaylistSong& other) const {
            return title == other.title && artist == other.artist;
        }
    };
    // A song on the SD card, listed by the download picker.
    struct DownloadEntry {
        std::string id;
        std::string title;
        std::string artist;
    };
    // Saved playlist edits, shown and changed from the Settings page.
    struct PlaylistEditInfo {
        // The playlist page title from Switube, used as the file key.
        std::string key;
        // The user's name; empty when only a song order is saved.
        std::string name;
        int trackCount = 0;
        // Songs the player added to this playlist (title + artist).
        int songCount = 0;
    };
    static std::vector<PlaylistEditInfo> savedPlaylistEdits();
    static bool renameSavedPlaylist(const std::string& key, const std::string& name);
    // Adds a playlist with no account page yet. The picker and the Settings
    // page show it, and the player fills it with songs.
    static bool createSavedPlaylist(const std::string& name);
    static bool resetSavedPlaylist(const std::string& key);
    // Deletes the saved playlist names and track orders. Used by Settings.
    static bool clearSavedPlaylistEdits();
    // Tells the background service whether it may mute a game or homebrew
    // while music plays. Writes or removes a small marker file on the SD card.
    static void setGameMuteEnabled(bool on);
    // The cover image path of one song, or an empty string when it has none.
    static std::string coverPathFor(const std::string& title,
                                    const std::string& artist);

    void show();
    void hide();
    bool isActive() const { return m_active; }
    bool isOnlineMode() const { return m_online && m_onlineAvailable; }

    // Called after the app's text-entry overlay accepts a query.
    void search(const std::string& query);

    void update(float dt) override;
    void render(nxui::Renderer& ren) override;
    // Touch: the playlist button on the now-playing card and the picker rows.
    void handleTouch(nxui::Input& input);

private:
    struct Row {
        std::string name;
        std::string subtitle;
        std::string detail;
        std::uint64_t generation = 0;
        std::uint32_t index = 0;
        std::uint32_t kind = SwitubeBrowseItemKind_Track;
        std::uint32_t durationMs = 0;
        // Switube reports that the SD card already holds this track.
        bool downloaded = false;
        // A synthetic row pinned above the page's items. Activating it opens
        // the same query prompt as X, so search is visible without relying on
        // the shortcut being discovered (or on a page having any rows).
        bool searchRow = false;
    };

    void bindActions();
    void connect();
    void poll();
    void refreshPage();
    void move(int dir);
    // Left/Right: jump one page of songs, so a long library is quick to cross.
    void pageJump(int dir);
    void activateRow();
    void openDownloadPicker();
    void closeDownloadPicker();
    void downloadPickerMove(int dir);
    void downloadPickerConfirm();
    void drawDownloadPicker(nxui::Renderer& ren, const nxui::Rect& panel);
    nxui::Rect downloadPickerRowRect(const nxui::Rect& panel, int visible) const;
    nxui::Rect toolsCardRect(const nxui::Rect& panel) const;
    nxui::Rect toolsRowRect(const nxui::Rect& panel, int index) const;
    bool addDownloadedToPlaylist(const DownloadEntry& song);
    void playOpenPlaylist();
    void togglePlaylistLoop();
    void refreshRunningPlaylist(float dt);
    static int toolRowCount();
    void openPlaylistChooser();
    void closePlaylistChooser();
    // A list of the saved playlists: A plays one, X switches its loop on or
    // off. Opened by the "Playlists" button on the now-playing card.
    void openPlaylistsPanel();
    void closePlaylistsPanel();
    void playlistsMove(int dir);
    void playlistsConfirm();
    void playSavedPlaylist(const std::string& key);
    void togglePlaylistLoopFor(const std::string& key);
    void drawPlaylistsPanel(nxui::Renderer& ren, const nxui::Rect& panel);
    nxui::Rect playlistsButtonRect(const nxui::Rect& panel) const;
    nxui::Rect playlistsRowRect(const nxui::Rect& panel, int visible) const;
    void chooserMove(int dir);
    void chooserConfirm();
    void addSongToPlaylist(const std::string& key);
    bool currentSong(std::string& title, std::string& artist) const;
    std::string playlistLabel(const std::string& key) const;
    void refreshChooserKeys();
    void drawPlaylistChooser(nxui::Renderer& ren, const nxui::Rect& panel);
    nxui::Rect playlistButtonRect(const nxui::Rect& panel) const;
    // Shared rect helpers: the drawing, the touch hit test and the d-pad focus
    // ring all read these, so they can never drift apart.
    nxui::Rect loopPillRect(const nxui::Rect& panel) const;
    nxui::Rect headerPillRect(const nxui::Rect& panel) const;
    // The three transport buttons on the player card: 0 previous, 1 play or
    // pause, 2 next. Drawn on the card and tapped by touch.
    nxui::Rect transportButtonRect(const nxui::Rect& panel, int index) const;
    nxui::Rect chooserCardRect(const nxui::Rect& panel) const;
    nxui::Rect chooserRowRect(const nxui::Rect& panel, int visible) const;
    void downloadSelected();
    void cycleRepeat();
    void togglePlaylistTools();
    void runPlaylistTool();
    void renamePlaylist();
    void moveSelectedTrack(int dir);
    void resetPlaylistEdits();
    bool pageIsPlaylist() const;
    std::string trackKey(const Row& row) const;
    void loadPlaylistEdits();
    void savePlaylistEdits() const;
    void applySavedLayout(std::vector<Row>& rows);
    void drawPlaylistTools(nxui::Renderer& ren, const nxui::Rect& panel);
    void pollDownload();
    void markDownloaded(const std::string& title);
    void drawDownloadButton(nxui::Renderer& ren, const nxui::Rect& panel);
    void goBack();
    void toggleSource();
    void loadHomeForSource();
    void failOnlineUnavailable();
    bool refreshOnlineCapability();
    void pushContentLanguage();
    void syncContentLanguage();
    void loadPage(SwitubeIpcCommand command, std::uint64_t generation = 0,
                  std::uint32_t index = 0, const std::string& query = std::string());
    std::string serviceError(Result rc) const;
    // Shared drawing helpers. Every hit rect comes from the same function as
    // the drawing, so a control and its touch target can never drift apart.
    struct Palette {
        nxui::Color ink;
        nxui::Color muted;
        nxui::Color accent;
        nxui::Color surface;
        nxui::Color line;
        nxui::Color card;
    };
    Palette palette() const;
    nxui::Rect headerBarRect(const nxui::Rect& panel) const;
    nxui::Rect searchStripRect(const nxui::Rect& panel) const;
    nxui::Rect listAreaRect(const nxui::Rect& panel) const;
    nxui::Rect nowPlayingCardRect(const nxui::Rect& panel) const;
    nxui::Rect footerBarRect(const nxui::Rect& panel) const;
    nxui::Rect modalCardRect(const nxui::Rect& panel) const;
    nxui::Rect modalRowRect(const nxui::Rect& panel, int visible) const;
    void drawHeaderBar(nxui::Renderer& ren, const nxui::Rect& panel);
    void drawSearchStrip(nxui::Renderer& ren, const nxui::Rect& panel);
    void drawModalFrame(nxui::Renderer& ren, const nxui::Rect& card,
                        const std::string& title, const std::string& subtitle,
                        const std::string& hint) const;
    void drawModalRow(nxui::Renderer& ren, const nxui::Rect& row, bool selected,
                      const std::string& title, const std::string& subtitle,
                      const std::string& trailing) const;
    void drawScrollTrack(nxui::Renderer& ren, const nxui::Rect& area, int total,
                         int visible, int first) const;
    // One empty/error block for both states: a ring mark, a title, one hint
    // line and a key cap with its action word.
    void drawStateBlock(nxui::Renderer& ren, const nxui::Rect& area,
                        const std::string& title, const std::string& hint,
                        const std::string& keyCap, const std::string& action,
                        const nxui::Color& tint) const;
    void drawNoticeLine(nxui::Renderer& ren, const nxui::Rect& panel) const;
    void drawPanel(nxui::Renderer& ren);
    void drawRows(nxui::Renderer& ren, const nxui::Rect& area);
    void drawNowPlaying(nxui::Renderer& ren, const nxui::Rect& panel);
    // Loads the cover of the current song once, then draws it as the player
    // artwork. Returns false when no cover file exists, so the caller keeps the
    // drawn note tile.
    bool loadDiscCover(nxui::Renderer& ren, const std::string& title,
                       const std::string& artist);
    void drawHint(nxui::Renderer& ren, const nxui::Rect& panel);

    nxui::Font* m_font = nullptr;
    nxui::Font* m_smallFont = nullptr;
    const nxui::Theme* m_theme = nullptr;
    Callbacks m_cb;

    bool m_active = false;
    bool m_connected = false;
    // True after the poller cache delivered one player status.
    bool m_statusSeen = false;
    // Y switches between the online YouTube Music catalog and the SD library.
    // Online is the default when the installed sysmodule advertises it.
    bool m_online = true;
    bool m_onlineAvailable = false;
    // The installed sysmodule can save tracks to the SD card (ZL button).
    bool m_downloadAvailable = false;
    bool m_downloadPolled = false;
    // Poll the download state only while a save is running, plus one check
    // when the screen opens.
    bool m_downloadWatching = false;
    // True between a download request and its worker completion, so an older
    // cached download state cannot be taken for the new save.
    bool m_downloadRequestPending = false;
    bool m_highQuality = false;
    bool m_playlistToolsEnabled = true;
    bool m_pageOnline = false;
    bool m_pageSearch = false;
    std::string m_error;
    std::string m_query;
    std::string m_restoreLanguageTag;
    bool m_languageSynced = false;
    bool m_languagePushPending = false;
    int m_languageAttempts = 0;
    float m_languageRetryTimer = 0.f;
    // True while the connect command runs on the Switube worker. The generation
    // is bumped on open and close so a late reply from an older open is ignored.
    bool m_connectPending = false;
    std::uint32_t m_connectGeneration = 0;
    // Set when a connect attempt gets no reply in time. The screen then shows
    // the timeout error and waits for A, instead of staying on "Loading...".
    float m_connectTimer = 0.f;
    bool m_connectStalled = false;

    SwitubeIpcStatus m_status{};
    // Last playback state seen, so a failure notice shows once per stop.
    std::uint32_t m_lastPlaybackState = 0;
    SwitubeIpcDownload m_download{};
    std::string m_notice;
    float m_noticeTimer = 0.f;
    // Local playlist edits. The key is the playlist page title from Switube;
    // names and song orders live in one small SD file.
    bool m_toolsOpen = false;
    int m_toolIndex = 0;
    int m_toolScroll = 0;
    bool m_pageIsPlaylist = false;
    std::string m_pageKey;
    std::string m_pageTitle;
    // Last song reported to the menu, so a status poll reports one change only.
    std::string m_lastSeenTitle;
    // The open request that produced the playlist page, so a reset can read it
    // again after playback has replaced m_lastCommand.
    bool m_pageOpenValid = false;
    std::uint64_t m_pageOpenGeneration = 0;
    std::uint32_t m_pageOpenIndex = 0;
    // Playlist pages the player listed this session, so the picker can find a
    // playlist the user has seen. Keys are the playlist page titles.
    std::vector<std::string> m_seenPagePlaylists;
    std::map<std::string, std::string> m_playlistNames;
    std::map<std::string, std::vector<std::string>> m_playlistOrders;
    // Songs the player put into a playlist, kept by title and artist.
    std::map<std::string, std::vector<PlaylistSong>> m_playlistSongs;
    // Loop flag per playlist, saved in the same SD file.
    std::map<std::string, bool> m_playlistLoops;
    // The download picker: songs on the SD card, added to the open playlist.
    bool m_dlPickerOpen = false;
    int m_dlIndex = 0;
    int m_dlScroll = 0;
    std::vector<DownloadEntry> m_downloads;
    // The playlist the player was last asked to run, read from the shared file.
    std::string m_runningName;
    bool m_runningLoop = false;
    float m_runningTimer = 0.f;
    // The touch picker for "add this song to a playlist".
    // D-pad focus for the two player-card buttons: -1 is the song list, 0 is
    // "Add to playlist" and 1 is "Playlists". Down past the last row reaches
    // them, so a controller alone can use both.
    int m_cardFocus = -1;
    bool m_playlistsOpen = false;
    int m_playlistsIndex = 0;
    int m_playlistsScroll = 0;
    std::vector<std::string> m_playlistsKeys;
    bool m_touchPlaylistsDown = false;
    bool m_chooserOpen = false;
    int m_chooserIndex = 0;
    int m_chooserScroll = 0;
    std::vector<std::string> m_chooserKeys;
    bool m_touchButtonDown = false;
    int m_touchRow = -1;
    // Transport button under the finger at touch down: 0 previous, 1 play/pause,
    // 2 next. A tap on the same button on touch up runs it.
    int m_touchTransport = -1;
    // Song-list touch: a tap selects, a vertical drag scrolls the list, and a
    // tap on the row that already has the cursor opens it.
    int m_listTouchRow = -1;
    float m_touchStartX = 0.f;
    float m_touchStartY = 0.f;
    SwitubeIpcBrowseHeader m_header{};
    std::vector<Row> m_rows;
    int m_selected = 0;
    int m_scroll = 0;
    std::uint64_t m_pageGeneration = 0;
    std::uint32_t m_pageState = 0xFFFFFFFFu;

    // The exact command behind the current page, so A can retry a timed-out
    // search/open instead of silently jumping back to the home page.
    SwitubeIpcCommand m_lastCommand = SwitubeIpcCommand_BrowseOnlineHome;
    std::uint64_t m_lastGeneration = 0;
    std::uint32_t m_lastIndex = 0;
    std::string m_lastQuery;
    bool m_hasLastRequest = false;

    float m_pollTimer = 0.f;
    float m_retryTimer = 0.f;
    float m_capabilityTimer = 0.f;
    int m_capabilityMisses = 0;
    float m_loadingTimer = 0.f;
    bool m_loadingTimedOut = false;
    float m_spinner = 0.f;
    // Cover art of the current song, drawn on the player card. The key is the
    // song title plus artist, so one file read happens per song at most.
    nxui::Texture m_discTex;
    std::string m_discTexKey;
    // Eased list scroll position, in rows, so the highlight glides.
    float m_scrollAnim = 0.f;
};
