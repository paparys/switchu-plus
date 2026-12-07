#pragma once

#include <nxui/core/Font.hpp>
#include <nxui/core/Input.hpp>
#include <nxui/Theme.hpp>
#include <nxui/core/Renderer.hpp>
#include <nxui/widgets/Widget.hpp>
#include <switube/ipc_protocol.h>

#include <cstdint>
#include <functional>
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
    };

    YouTubeMusicScreen();
    ~YouTubeMusicScreen() override;

    void setFont(nxui::Font* f) { m_font = f; }
    void setSmallFont(nxui::Font* f) { m_smallFont = f; }
    void setTheme(const nxui::Theme* t) { m_theme = t; }
    void setCallbacks(Callbacks cb) { m_cb = std::move(cb); }

    void show();
    void hide();
    bool isActive() const { return m_active; }
    bool isOnlineMode() const { return m_online && m_onlineAvailable; }

    // Called after the app's text-entry overlay accepts a query.
    void search(const std::string& query);

    void update(float dt) override;
    void render(nxui::Renderer& ren) override;

private:
    struct Row {
        std::string name;
        std::string subtitle;
        std::string detail;
        std::uint64_t generation = 0;
        std::uint32_t index = 0;
        std::uint32_t kind = SwitubeBrowseItemKind_Track;
        std::uint32_t durationMs = 0;
        // A synthetic row pinned above the page's items. Activating it opens
        // the same query prompt as X, so search is visible without relying on
        // the shortcut being discovered (or on a page having any rows).
        bool searchRow = false;
    };

    void bindActions();
    void connect();
    void poll();
    void refreshPage(bool force);
    void move(int dir);
    void activateRow();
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
    void drawPanel(nxui::Renderer& ren);
    void drawRows(nxui::Renderer& ren, const nxui::Rect& area);
    void drawNowPlaying(nxui::Renderer& ren, const nxui::Rect& panel);
    void drawHint(nxui::Renderer& ren, const nxui::Rect& panel);

    nxui::Font* m_font = nullptr;
    nxui::Font* m_smallFont = nullptr;
    const nxui::Theme* m_theme = nullptr;
    Callbacks m_cb;

    bool m_active = false;
    bool m_connected = false;
    // Y switches between the online YouTube Music catalog and the SD library.
    // Online is the default when the installed sysmodule advertises it.
    bool m_online = true;
    bool m_onlineAvailable = false;
    bool m_pageOnline = false;
    bool m_pageSearch = false;
    std::string m_error;
    std::string m_query;
    std::string m_restoreLanguageTag;
    bool m_languageSynced = false;
    int m_languageAttempts = 0;
    float m_languageRetryTimer = 0.f;

    SwitubeIpcStatus m_status{};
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
};
