#include "widgets/YouTubeMusicScreen.hpp"

#include <nxui/Theme.hpp>
#include <nxui/core/I18n.hpp>
#include <switube/ipc_client.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

std::string boundedString(const char* text, std::size_t size) {
    const auto* end = static_cast<const char*>(std::memchr(text, '\0', size));
    return std::string(text, end ? static_cast<std::size_t>(end - text) : size);
}

std::string clockText(std::uint32_t ms) {
    const std::uint32_t seconds = ms / 1000u;
    char out[16];
    std::snprintf(out, sizeof(out), "%u:%02u", seconds / 60u, seconds % 60u);
    return out;
}

// The sysmodule sends stable English browse labels. Translate the fixed page
// words through the selected menu language; user track and artist names pass
// through untouched.
std::string localizedSysText(const std::string& text) {
    auto& i18n = nxui::I18n::instance();
    auto tr = [&](const char* key, const char* fallback) {
        return i18n.tr(key, fallback);
    };
    // Older sysmodules send Spanish labels. Normalize them first so the same
    // English/selected-language mapping covers both protocol generations.
    std::string value = text;
    if (value == "Descargas") value = "Downloads";
    else if (value == "Música guardada en SD") value = "Music saved on SD";
    else if (value == "Búsqueda en descargas") value = "Search downloads";
    else if (value == "Resultados") value = "Results";
    else if (value == "Sin descargas") value = "No downloads";
    else if (value == "Descarga música desde la app Switube")
        value = "Download music with the Switube app";
    else if (value == "Reproducir aleatorio") value = "Shuffle all";
    else if (value == "Cola actual" || value == "Cola de reproducción")
        value = "Queue";
    else if (value == "En reproducción") value = "Now playing";
    else if (value == "Error al leer descargas") value = "Could not read downloads";
    else if (value == "Error en la búsqueda") value = "Search failed";
    constexpr const char* kCanciones = " canciones";
    if (value.size() > std::strlen(kCanciones) && value.ends_with(kCanciones))
        value.replace(value.size() - std::strlen(kCanciones),
                      std::strlen(kCanciones), " tracks");
    constexpr const char* kSinResultados = "Sin resultados para: ";
    if (value.starts_with(kSinResultados))
        value = "No results for: " + value.substr(std::strlen(kSinResultados));

    if (value == "Downloads") return tr("youtube.sys.downloads", "Downloads");
    if (value == "Discover") return tr("youtube.home", "Browse");
    if (value == "Search results") return tr("youtube.sys.results", "Results");
    if (value == "Top Hits") return tr("youtube.sys.top_hits", "Top Hits");
    if (value == "Music saved on SD")
        return tr("youtube.sys.music_saved", "Music saved on SD");
    if (value == "Search downloads")
        return tr("youtube.sys.search_downloads", "Search downloads");
    if (value == "Results") return tr("youtube.sys.results", "Results");
    if (value == "No downloads")
        return tr("youtube.sys.no_downloads", "No downloads");
    if (value == "Download music with the Switube app")
        return tr("youtube.sys.download_prompt",
                  "Download music with the Switube app");
    if (value == "Shuffle all")
        return tr("youtube.sys.shuffle_all", "Shuffle all");
    if (value == "Queue" || value == "Now playing")
        return value == "Queue" ? tr("youtube.sys.queue", "Queue")
                               : tr("youtube.sys.now_playing", "Now playing");
    if (value == "Could not read downloads")
        return tr("youtube.sys.read_error", "Could not read downloads");
    if (value == "Search failed")
        return tr("youtube.sys.search_failed", "Search failed");
    if (value == "No songs found")
        return tr("youtube.sys.no_songs", "No songs found");
    if (value == "Could not load YouTube Music. Check the connection.")
        return tr("youtube.sys.load_error",
                  "Could not load YouTube Music. Check the connection.");
    if (value == "YouTube Music search failed. Check the connection.")
        return tr("youtube.sys.search_connection_error",
                  "YouTube Music search failed. Check the connection.");
    if (value == "YouTube Music returned no recommendations.")
        return tr("youtube.sys.no_recommendations",
                  "YouTube Music returned no recommendations.");
    if (value == "Could not load YouTube Music. Try again.")
        return tr("youtube.sys.try_again",
                  "Could not load YouTube Music. Try again.");
    if (value == "YouTube Music search failed. Try again.")
        return tr("youtube.sys.search_try_again",
                  "YouTube Music search failed. Try again.");
    if (value == "Online discovery is unavailable.")
        return tr("youtube.sys.online_unavailable",
                  "Online discovery is unavailable.");

    constexpr const char* kTracks = " tracks";
    if (value.size() > std::strlen(kTracks) && value.ends_with(kTracks)) {
        std::string count = value.substr(0, value.size() - std::strlen(kTracks));
        std::string out = tr("youtube.sys.track_count", "%1 tracks");
        const auto marker = out.find("%1");
        if (marker != std::string::npos) out.replace(marker, 2, count);
        return out;
    }
    constexpr const char* kNoResults = "No results for: ";
    if (value.starts_with(kNoResults))
        return tr("youtube.sys.no_results", "No results for: ") +
               value.substr(std::strlen(kNoResults));
    constexpr const char* kResultsFor = "Results for ";
    if (value.starts_with(kResultsFor))
        return tr("youtube.sys.results_for", "Results for ") +
               value.substr(std::strlen(kResultsFor));
    return value;
}

std::string kindLabel(std::uint32_t kind) {
    auto& i18n = nxui::I18n::instance();
    switch (kind) {
        case SwitubeBrowseItemKind_Section: return std::string();
        case SwitubeBrowseItemKind_Playlist:
            return i18n.tr("youtube.kind.playlist", "Playlist");
        case SwitubeBrowseItemKind_Album:
            return i18n.tr("youtube.kind.album", "Album");
        case SwitubeBrowseItemKind_Artist:
            return i18n.tr("youtube.kind.artist", "Artist");
        default: return i18n.tr("youtube.kind.song", "Song");
    }
}

} // namespace

YouTubeMusicScreen::YouTubeMusicScreen() {
    setRect({0.f, 0.f, 1280.f, 720.f});
    setVisible(false);
    setBlocksActionBubbling(true);
}

YouTubeMusicScreen::~YouTubeMusicScreen() {
    switubeIpcExit();
}

void YouTubeMusicScreen::show() {
    if (m_active) return;
    m_active = true;
    setVisible(true);
    setFocusable(true);
    // The YouTube Music overlay is always English: its labels and the content
    // language it pushes to the sysmodule do not follow the menu's UI
    // language. hide() restores whatever language the menu was using.
    auto& i18n = nxui::I18n::instance();
    m_restoreLanguageTag = i18n.activeLanguageTag();
    constexpr const char* kOverlayLanguage = "en-US";
    if (i18n.activeLanguageTag() != kOverlayLanguage)
        i18n.setLanguage(kOverlayLanguage);
    m_selected = 0;
    m_scroll = 0;
    m_rows.clear();
    m_header = {};
    m_online = true;
    m_onlineAvailable = false;
    m_pageOnline = false;
    m_pageSearch = false;
    m_query.clear();
    m_pageGeneration = 0;
    m_pageState = 0xFFFFFFFFu;
    m_error.clear();
    m_pollTimer = 0.f;
    m_retryTimer = 0.f;
    m_capabilityTimer = 0.f;
    m_capabilityMisses = 0;
    m_loadingTimer = 0.f;
    m_loadingTimedOut = false;
    m_hasLastRequest = false;
    m_languageSynced = false;
    m_languageAttempts = 0;
    m_languageRetryTimer = 0.f;
    m_spinner = 0.f;
    connect();
    m_pageOnline = m_connected && m_online;
    if (m_connected)
        loadHomeForSource();
    bindActions();
}

void YouTubeMusicScreen::hide() {
    if (!m_active) return;
    m_active = false;
    clearActions();
    setFocusable(false);
    setVisible(false);
    // Leave the sysmodule playing: its whole point is background audio.
    switubeIpcExit();
    m_connected = false;
    auto& i18n = nxui::I18n::instance();
    if (!m_restoreLanguageTag.empty() &&
        m_restoreLanguageTag != i18n.activeLanguageTag()) {
        i18n.setLanguage(m_restoreLanguageTag);
    }
    m_restoreLanguageTag.clear();
    if (m_cb.onClosed) m_cb.onClosed();
}

void YouTubeMusicScreen::bindActions() {
    clearActions();
    addDirectionAction(nxui::FocusDirection::UP, [this]() { move(-1); });
    addDirectionAction(nxui::FocusDirection::DOWN, [this]() { move(+1); });
    addAction(static_cast<std::uint64_t>(nxui::Button::A), [this]() { activateRow(); });
    addAction(static_cast<std::uint64_t>(nxui::Button::B), [this]() { goBack(); });
    addAction(static_cast<std::uint64_t>(nxui::Button::X), [this]() {
        if (m_cb.onSearchRequested) m_cb.onSearchRequested();
    });
    addAction(static_cast<std::uint64_t>(nxui::Button::Y), [this]() {
        toggleSource();
    });
    addAction(static_cast<std::uint64_t>(nxui::Button::Plus), [this]() {
        if (!m_connected) return;
        switubeIpcPlayPause();
        if (m_cb.onActivate) m_cb.onActivate();
    });
    addAction(static_cast<std::uint64_t>(nxui::Button::L), [this]() {
        if (!m_connected) return;
        switubeIpcPrevious();
        if (m_cb.onActivate) m_cb.onActivate();
    });
    addAction(static_cast<std::uint64_t>(nxui::Button::R), [this]() {
        if (!m_connected) return;
        switubeIpcNext();
        if (m_cb.onActivate) m_cb.onActivate();
    });
    addAction(static_cast<std::uint64_t>(nxui::Button::ZL), [this]() {
        loadPage(SwitubeIpcCommand_BrowseQueue);
        if (m_cb.onNavigate) m_cb.onNavigate();
    });
    addAction(static_cast<std::uint64_t>(nxui::Button::ZR), [this]() {
        loadPage(SwitubeIpcCommand_BrowseCurrentPlaylist);
        if (m_cb.onNavigate) m_cb.onNavigate();
    });
    addAction(static_cast<std::uint64_t>(nxui::Button::Minus), [this]() { hide(); });
}

void YouTubeMusicScreen::connect() {
    m_connected = false;
    m_onlineAvailable = false;
    m_error.clear();
    m_capabilityMisses = 0;
    m_loadingTimer = 0.f;
    m_loadingTimedOut = false;
    // Check registration first. GetService waits on SM when the sysmodule has
    // not registered, which would freeze the menu on a first run where the
    // boot flag is missing or the sysmodule is disabled.
    if (!switubeIpcIsRegistered()) {
        m_error = nxui::I18n::instance().tr(
            "youtube.service_missing",
            "The Switube background music service is not running. Install the Switube sysmodule from the SD package and reboot the console.");
        return;
    }
    const Result rc = switubeIpcInitialize();
    if (R_FAILED(rc)) {
        m_error = serviceError(rc);
        return;
    }
    std::uint32_t version = 0;
    const Result versionRc = switubeIpcGetApiVersion(&version);
    if (R_FAILED(versionRc)) {
        switubeIpcExit();
        m_error = serviceError(versionRc);
        return;
    }
    if (version != SWITUBE_IPC_API_VERSION) {
        switubeIpcExit();
        m_error = nxui::I18n::instance().tr(
            "youtube.version_mismatch",
            "Switube and SwitchU use different YouTube Music versions. Update the Switube sysmodule.");
        return;
    }
    std::uint64_t capabilities = 0;
    if (R_SUCCEEDED(switubeIpcGetCapabilities(&capabilities)))
        m_onlineAvailable = (capabilities & SwitubeIpcCapability_OnlineBrowse) != 0;
    if (!m_onlineAvailable)
        m_online = false;
    m_connected = true;
    syncContentLanguage();
    m_retryTimer = 0.f;
}

void YouTubeMusicScreen::syncContentLanguage() {
    if (!m_connected || m_languageSynced || m_languageAttempts >= 6) return;
    ++m_languageAttempts;
    pushContentLanguage();
}

void YouTubeMusicScreen::pushContentLanguage() {
    if (!m_connected) return;
    const std::string tag = nxui::I18n::instance().activeLanguageTag();
    // The sysmodule registers its service before the backend accepts
    // commands, so a startup attempt can fail; update() retries it briefly.
    const Result rc = switubeIpcSetLanguage(tag.empty() ? "en-US" : tag.c_str());
    if (R_SUCCEEDED(rc)) m_languageSynced = true;
}

std::string YouTubeMusicScreen::serviceError(Result rc) const {
    char detail[160];
    std::snprintf(detail, sizeof(detail), " (0x%08X)", static_cast<unsigned>(rc));
    return nxui::I18n::instance().tr(
               "youtube.ipc_error",
               "Switube could not complete that request. Try again.") +
           detail;
}

void YouTubeMusicScreen::loadPage(SwitubeIpcCommand command, std::uint64_t generation,
                                  std::uint32_t index, const std::string& query) {
    if (!m_connected) {
        connect();
        if (!m_connected) return;
    }
    // Opening a different page should start at the top. Playback commands keep
    // the row the user selected so the list does not jump under the cursor.
    if (command != SwitubeIpcCommand_BrowsePlay) {
        m_selected = 0;
        m_scroll = 0;
    }
    // Keep the locale command immediately ahead of every online page request.
    // This makes the hl/gl setting reliable even if the first startup attempt
    // landed before the backend was accepting commands.
    if (command == SwitubeIpcCommand_BrowseOnlineHome ||
        command == SwitubeIpcCommand_BrowseOnlineSearch) {
        pushContentLanguage();
    }
    Result rc = 0;
    switch (command) {
        case SwitubeIpcCommand_BrowseHome:
            m_online = false;
            m_pageOnline = false;
            m_pageSearch = false;
            rc = switubeIpcBrowseHome();
            break;
        case SwitubeIpcCommand_BrowseLibrary: rc = switubeIpcBrowseLibrary(); break;
        case SwitubeIpcCommand_BrowseSearch:
            m_online = false;
            m_pageOnline = false;
            m_pageSearch = true;
            rc = switubeIpcBrowseSearch(query.c_str());
            break;
        case SwitubeIpcCommand_BrowseOnlineHome:
            if (!m_onlineAvailable) {
                failOnlineUnavailable();
                return;
            }
            m_online = true;
            m_pageOnline = true;
            m_pageSearch = false;
            rc = switubeIpcBrowseOnlineHome();
            break;
        case SwitubeIpcCommand_BrowseOnlineSearch:
            if (!m_onlineAvailable) {
                failOnlineUnavailable();
                return;
            }
            m_online = true;
            m_pageOnline = true;
            m_pageSearch = true;
            rc = switubeIpcBrowseOnlineSearch(query.c_str());
            break;
        case SwitubeIpcCommand_BrowseOpen: rc = switubeIpcBrowseOpen(generation, index); break;
        case SwitubeIpcCommand_BrowseBack: rc = switubeIpcBrowseBack(generation); break;
        case SwitubeIpcCommand_BrowsePlay: rc = switubeIpcBrowsePlay(generation, index); break;
        case SwitubeIpcCommand_BrowseCurrentPlaylist: rc = switubeIpcBrowseCurrentPlaylist(); break;
        case SwitubeIpcCommand_BrowseQueue: rc = switubeIpcBrowseQueue(); break;
        default: break;
    }
    if (R_FAILED(rc)) {
        m_error = serviceError(rc);
        return;
    }
    m_lastCommand = command;
    m_lastGeneration = generation;
    m_lastIndex = index;
    m_lastQuery = query;
    m_hasLastRequest = true;
    m_error.clear();
    m_pageState = 0xFFFFFFFFu;
    m_pollTimer = 0.f;
    m_loadingTimer = 0.f;
    m_loadingTimedOut = false;
}

void YouTubeMusicScreen::search(const std::string& query) {
    if (!m_active) return;
    m_query = query;
    if (query.empty()) {
        loadHomeForSource();
        return;
    }
    // If the capability poll has not caught up yet, check once now so the
    // first search after opening does not go to the online command while it
    // is still unavailable, or stay local after it has become available.
    const bool hadCapability = m_onlineAvailable;
    if (!m_onlineAvailable) refreshOnlineCapability();
    if (m_onlineAvailable && !hadCapability) m_online = true;
    if (!m_onlineAvailable) m_online = false;
    loadPage(m_online ? SwitubeIpcCommand_BrowseOnlineSearch
                      : SwitubeIpcCommand_BrowseSearch,
             0, 0, query);
}

void YouTubeMusicScreen::loadHomeForSource() {
    if (m_online && m_onlineAvailable)
        loadPage(SwitubeIpcCommand_BrowseOnlineHome);
    else
        loadPage(SwitubeIpcCommand_BrowseHome);
}

void YouTubeMusicScreen::toggleSource() {
    if (!m_onlineAvailable && !refreshOnlineCapability()) {
        failOnlineUnavailable();
        return;
    }
    m_online = !m_online;
    m_pageOnline = m_online;
    m_pageSearch = false;
    m_query.clear();
    m_selected = 0;
    m_scroll = 0;
    loadHomeForSource();
    if (m_cb.onNavigate) m_cb.onNavigate();
}

void YouTubeMusicScreen::failOnlineUnavailable() {
    m_error = nxui::I18n::instance().tr(
        "youtube.online_requires_update",
        "Online discovery needs the updated Switube sysmodule from the SD package. Use Downloads in the meantime.");
}

bool YouTubeMusicScreen::refreshOnlineCapability() {
    if (!m_connected) return false;
    std::uint64_t capabilities = 0;
    if (R_FAILED(switubeIpcGetCapabilities(&capabilities))) return false;
    m_onlineAvailable = (capabilities & SwitubeIpcCapability_OnlineBrowse) != 0;
    return m_onlineAvailable;
}

void YouTubeMusicScreen::move(int dir) {
    if (m_rows.empty()) return;
    const int next = m_selected + dir;
    if (next < 0 || next >= static_cast<int>(m_rows.size())) return;
    m_selected = next;
    if (m_cb.onNavigate) m_cb.onNavigate();
}

void YouTubeMusicScreen::activateRow() {
    if (!m_error.empty()) {
        // Any error page can be retried without closing and reopening the
        // screen. Reissue the exact command that failed so a timed-out search
        // keeps its query and a timed-out section keeps its page.
        m_error.clear();
        m_loadingTimer = 0.f;
        m_loadingTimedOut = false;
        // An open that already produced a child page has a new generation; the
        // old parent generation can no longer be replayed. Reload the current
        // home instead of timing out forever on a stale command.
        const bool staleOpen = m_lastCommand == SwitubeIpcCommand_BrowseOpen &&
                               m_header.generation != m_lastGeneration;
        if (m_hasLastRequest && !staleOpen)
            loadPage(m_lastCommand, m_lastGeneration, m_lastIndex, m_lastQuery);
        else
            loadHomeForSource();
        if (m_cb.onActivate) m_cb.onActivate();
        return;
    }
    if (m_selected < 0 || m_selected >= static_cast<int>(m_rows.size())) return;
    const Row& row = m_rows[static_cast<std::size_t>(m_selected)];
    if (row.searchRow) {
        if (m_cb.onSearchRequested) m_cb.onSearchRequested();
        if (m_cb.onActivate) m_cb.onActivate();
        return;
    }
    if (row.kind == SwitubeBrowseItemKind_Track) {
        loadPage(SwitubeIpcCommand_BrowsePlay, row.generation, row.index);
    } else {
        loadPage(SwitubeIpcCommand_BrowseOpen, row.generation, row.index);
    }
    if (m_cb.onActivate) m_cb.onActivate();
}

void YouTubeMusicScreen::goBack() {
    if (!m_active) return;
    // B is the overlay's back-out control: it closes YouTube Music from any
    // page and any loading/error state. Internal page back navigation is not
    // exposed separately, so a failed child request can never trap the user.
    hide();
}

void YouTubeMusicScreen::refreshPage(bool force) {
    if (!m_connected) return;
    const Result headerRc = switubeIpcGetBrowseHeader(&m_header);
    if (R_FAILED(headerRc)) {
        m_error = serviceError(headerRc);
        return;
    }
    if (m_header.struct_size != sizeof(SwitubeIpcBrowseHeader) ||
        m_header.abi_version != SWITUBE_IPC_BROWSE_ABI_VERSION) {
        m_error = nxui::I18n::instance().tr(
            "youtube.bad_page", "Switube returned an incompatible library page.");
        return;
    }
    if (m_header.state == SwitubeBrowseState_Error) {
        const std::string message = boundedString(m_header.message,
                                                  sizeof(m_header.message));
        m_error = message.empty()
            ? nxui::I18n::instance().tr("youtube.page_error",
                                        "Switube could not read this page.")
            : message;
        m_pageGeneration = m_header.generation;
        m_pageState = m_header.state;
        m_loadingTimer = 0.f;
        m_loadingTimedOut = false;
        return;
    }
    const bool changed = force || m_header.generation != m_pageGeneration ||
                         m_header.state != m_pageState;
    if (!changed || m_header.state != SwitubeBrowseState_Ready) {
        m_pageGeneration = m_header.generation;
        m_pageState = m_header.state;
        return;
    }

    m_pageOnline = (m_header.flags & SWITUBE_IPC_BROWSE_FLAG_ONLINE) != 0;
    m_pageSearch = (m_header.flags & SWITUBE_IPC_BROWSE_FLAG_SEARCH) != 0;
    m_online = m_pageOnline;

    std::vector<Row> rows;
    const std::uint32_t count = std::min<std::uint32_t>(m_header.item_count, 32u);
    rows.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        SwitubeIpcBrowseItem item{};
        const Result rc = switubeIpcGetBrowseItem(i, &item);
        if (R_FAILED(rc) || item.struct_size != sizeof(item) ||
            item.abi_version != SWITUBE_IPC_BROWSE_ABI_VERSION ||
            item.generation != m_header.generation) {
            m_error = R_FAILED(rc) ? serviceError(rc)
                                   : nxui::I18n::instance().tr(
                                         "youtube.bad_item",
                                         "Switube changed its library while it was being read. Try again.");
            return;
        }
        Row row;
        row.name = boundedString(item.name, sizeof(item.name));
        row.subtitle = boundedString(item.subtitle, sizeof(item.subtitle));
        row.detail = boundedString(item.detail, sizeof(item.detail));
        row.generation = item.generation;
        row.index = item.index;
        row.kind = item.kind;
        row.durationMs = item.duration_ms;
        rows.push_back(std::move(row));
    }
    Row search;
    search.searchRow = true;
    search.name = nxui::I18n::instance().tr(
        m_pageOnline ? "youtube.online_search" : "youtube.search",
        m_pageOnline ? "Search YouTube Music" : "Search saved music");
    search.subtitle = nxui::I18n::instance().tr(
        m_pageOnline ? "youtube.online_search_guide" : "youtube.search_guide",
        m_pageOnline ? "Song, artist, or album name"
                     : "Title or artist in Downloads");
    rows.insert(rows.begin(), std::move(search));
    m_rows = std::move(rows);
    m_pageGeneration = m_header.generation;
    m_pageState = m_header.state;
    // Once the page is ready, a later player/status error is not a retry of
    // this browse request; A must reconnect/reload instead of replaying an old
    // play or section command.
    m_hasLastRequest = false;
    m_lastQuery.clear();
    m_selected = m_rows.empty() ? 0 : std::clamp(m_selected, 0, static_cast<int>(m_rows.size()) - 1);
    // Start on the first result, not on the synthetic search row: opening the
    // screen or a result page should not immediately reopen the keyboard. Up
    // still reaches the search row.
    if (m_selected == 0 && m_rows.size() > 1 && m_rows.front().searchRow)
        m_selected = 1;
    m_scroll = std::clamp(m_scroll, 0, std::max(0, static_cast<int>(m_rows.size()) - 11));
    m_error.clear();
    m_loadingTimer = 0.f;
    m_loadingTimedOut = false;
}

void YouTubeMusicScreen::poll() {
    if (!m_connected) return;
    const Result statusRc = switubeIpcGetStatus(&m_status);
    if (R_FAILED(statusRc) ||
        m_status.struct_size != sizeof(SwitubeIpcStatus) ||
        m_status.abi_version != SWITUBE_IPC_STATUS_ABI_VERSION) {
        m_error = R_FAILED(statusRc)
            ? serviceError(statusRc)
            : nxui::I18n::instance().tr(
                  "youtube.bad_status", "Switube returned an incompatible player status.");
        // The service may have been restarted or unloaded. Drop the session so
        // update() can reconnect instead of hammering a dead handle forever.
        if (R_FAILED(statusRc)) {
            switubeIpcExit();
            m_connected = false;
        }
        return;
    }
    refreshPage(false);
}

void YouTubeMusicScreen::update(float dt) {
    if (!m_active) return;
    m_spinner += dt * 5.f;
    m_pollTimer += dt;
    if (m_pollTimer >= 0.30f) {
        m_pollTimer = 0.f;
        poll();
    }
    if (!m_connected) {
        // A sysmodule can take a moment to register at boot. Check again
        // without ever blocking the menu's frame.
        m_retryTimer += dt;
        if (m_retryTimer >= 2.f) {
            m_retryTimer = 0.f;
            connect();
            if (m_connected && m_rows.empty())
                loadHomeForSource();
        }
    }
    if (m_connected) {
        // The sysmodule registers its IPC service before the backend finishes
        // advertising online browse, and it can lose the socket again if the
        // service restarts. Track both directions so the screen never stays on
        // a stale online page after the capability disappears.
        m_capabilityTimer += dt;
        if (m_capabilityTimer >= 2.f) {
            m_capabilityTimer = 0.f;
            const bool wasAvailable = m_onlineAvailable;
            const bool nowAvailable = refreshOnlineCapability();
            if (nowAvailable) {
                m_capabilityMisses = 0;
            }
            if (nowAvailable && !wasAvailable) {
                // The service was opened while bsd was still coming up. Move
                // straight to the online home the moment the capability
                // appears; leaving the player on the local fallback is the
                // exact state where search only looks at Downloads.
                m_online = true;
                m_pageOnline = true;
                m_pageSearch = false;
                m_query.clear();
                m_selected = 0;
                m_scroll = 0;
                loadHomeForSource();
            } else if (!nowAvailable && (wasAvailable || m_online)) {
                // One failed IPC capability call can be a transient service
                // hiccup; require two polls before dropping the online page.
                if (++m_capabilityMisses >= 2) {
                    m_capabilityMisses = 0;
                    // Drop back to the local library rather than leaving a page
                    // that can only answer every action with a network error.
                    m_online = false;
                    m_onlineAvailable = false;
                    m_pageOnline = false;
                    m_pageSearch = false;
                    m_query.clear();
                    m_selected = 0;
                    m_scroll = 0;
                    loadHomeForSource();
                }
            }
        }
    }
    if (m_connected && !m_languageSynced && m_languageAttempts < 6) {
        m_languageRetryTimer += dt;
        if (m_languageRetryTimer >= 2.f) {
            m_languageRetryTimer = 0.f;
            syncContentLanguage();
        }
    }
    const bool loading = m_connected &&
        (m_pageState == 0xFFFFFFFFu || m_header.state == SwitubeBrowseState_Loading);
    if (loading) {
        if (!m_loadingTimedOut) {
            m_loadingTimer += dt;
            const float timeout = m_pageSearch ? 35.f : 25.f;
            if (m_loadingTimer >= timeout) {
                m_loadingTimedOut = true;
                m_error = nxui::I18n::instance().tr(
                    "youtube.timeout",
                    "YouTube Music is taking too long to respond. Check the connection.");
            }
        }
    } else {
        m_loadingTimer = 0.f;
        m_loadingTimedOut = false;
    }
}

void YouTubeMusicScreen::drawPanel(nxui::Renderer& ren) {
    const nxui::Color ink = m_theme ? m_theme->textPrimary : nxui::Color(1.f, 1.f, 1.f, 1.f);
    const nxui::Color muted = m_theme ? m_theme->textSecondary : nxui::Color(0.7f, 0.72f, 0.78f, 1.f);
    const nxui::Color accent = m_theme ? m_theme->cursorNormal : nxui::Color(0.95f, 0.32f, 0.36f, 1.f);
    const nxui::Color panelColor(0.055f, 0.06f, 0.075f, 0.97f);
    const nxui::Color panelLine(1.f, 1.f, 1.f, 0.10f);

    ren.drawRect({0.f, 0.f, 1280.f, 720.f}, nxui::Color(0.f, 0.f, 0.f, 0.60f));
    const nxui::Rect panel{64.f, 40.f, 1152.f, 640.f};
    ren.drawRoundedRect(panel, panelColor, 28.f);
    ren.drawRoundedRectOutline(panel, panelLine, 28.f, 1.f);

    // Title.
    ren.drawText("YouTube Music", {panel.x + 34.f, panel.y + 24.f}, m_font, ink, 0.92f);
    if (!m_query.empty())
        ren.drawText("\"" + m_query + "\"", {panel.x + 34.f, panel.y + 62.f}, m_smallFont, muted, 0.86f);
    else
        ren.drawText(nxui::I18n::instance().tr(
                         m_pageOnline ? "youtube.online_subtitle" : "youtube.subtitle",
                         m_pageOnline ? "Online discovery" : "Downloads library"),
                     {panel.x + 34.f, panel.y + 62.f}, m_smallFont, muted, 0.82f);

    // Connection / page status, right aligned.
    std::string state = nxui::I18n::instance().tr("youtube.ready", "Ready");
    nxui::Color stateColor = accent;
    if (!m_connected) {
        state = nxui::I18n::instance().tr("youtube.offline", "Service unavailable");
        stateColor = nxui::Color(1.f, 0.55f, 0.35f, 1.f);
    } else if (!m_error.empty()) {
        state = nxui::I18n::instance().tr("youtube.error", "Error");
        stateColor = nxui::Color(1.f, 0.45f, 0.45f, 1.f);
    } else if (m_header.state == SwitubeBrowseState_Loading) {
        state = nxui::I18n::instance().tr("youtube.loading", "Loading...");
        stateColor = muted;
    }
    const float stateW = m_smallFont ? m_smallFont->measure(state).x * 0.82f : 0.f;
    ren.drawText(state, {panel.x + panel.width - 34.f - stateW, panel.y + 30.f},
                 m_smallFont, stateColor, 0.82f);

    // Page header from the sysmodule.
    const std::string pageTitle = m_header.title[0]
        ? localizedSysText(boundedString(m_header.title, sizeof(m_header.title)))
        : nxui::I18n::instance().tr("youtube.home", "Browse");
    ren.drawText(pageTitle, {panel.x + 34.f, panel.y + 92.f}, m_font, ink, 0.74f);
    if (m_header.subtitle[0]) {
        const std::string subtitle = localizedSysText(
            boundedString(m_header.subtitle, sizeof(m_header.subtitle)));
        ren.drawText(subtitle, {panel.x + 34.f, panel.y + 126.f}, m_smallFont, muted, 0.80f);
    }

    if (!m_error.empty()) {
        // Wrap the install/error guidance by hand: the panel is wide enough for
        // three short lines and the message is the most important thing here.
        const std::string text = localizedSysText(m_error);
        std::size_t start = 0;
        float y = panel.y + 210.f;
        while (start < text.size() && y < panel.y + 360.f) {
            std::size_t take = std::min<std::size_t>(text.size() - start, 78);
            while (take > 0 && start + take < text.size() && text[start + take] != ' ') --take;
            if (take == 0) take = std::min<std::size_t>(text.size() - start, 78);
            ren.drawText(text.substr(start, take), {panel.x + 34.f, y}, m_smallFont,
                         nxui::Color(1.f, 0.62f, 0.55f, 1.f), 0.88f);
            start += take;
            while (start < text.size() && text[start] == ' ') ++start;
            y += 30.f;
        }
        ren.drawText(nxui::I18n::instance().tr(
                         m_connected ? "youtube.online_error_hint" : "youtube.error_hint",
                         m_connected
                             ? "Check the connection, or press Y for Downloads. Press A to retry."
                             : "Install the Switube sysmodule from the SD package. Press A to retry."),
                     {panel.x + 34.f, panel.y + 400.f}, m_smallFont, muted, 0.80f);
        return;
    }

    if (m_header.state == SwitubeBrowseState_Loading || !m_connected) {
        const int dots = static_cast<int>(m_spinner) % 4;
        ren.drawText(nxui::I18n::instance().tr("youtube.loading", "Loading...") +
                         std::string(static_cast<std::size_t>(dots), '.'),
                     {panel.x + 34.f, panel.y + 230.f}, m_font, muted, 0.80f);
        return;
    }

    const nxui::Rect list{panel.x + 22.f, panel.y + 164.f, panel.width - 44.f, 360.f};
    drawRows(ren, list);
    drawNowPlaying(ren, panel);
    drawHint(ren, panel);
}

void YouTubeMusicScreen::drawRows(nxui::Renderer& ren, const nxui::Rect& area) {
    const nxui::Color ink = m_theme ? m_theme->textPrimary : nxui::Color(1.f, 1.f, 1.f, 1.f);
    const nxui::Color muted = m_theme ? m_theme->textSecondary : nxui::Color(0.7f, 0.72f, 0.78f, 1.f);
    const nxui::Color accent = m_theme ? m_theme->cursorNormal : nxui::Color(0.95f, 0.32f, 0.36f, 1.f);
    constexpr float rowHeight = 46.f;
    const int visible = static_cast<int>(area.height / rowHeight);
    if (m_selected < m_scroll) m_scroll = m_selected;
    if (m_selected >= m_scroll + visible) m_scroll = m_selected - visible + 1;
    m_scroll = std::clamp(m_scroll, 0, std::max(0, static_cast<int>(m_rows.size()) - visible));

    if (m_rows.empty()) {
        ren.drawText(nxui::I18n::instance().tr("youtube.empty", "Nothing here yet."),
                     {area.x + 14.f, area.y + 22.f}, m_font, muted, 0.82f);
        return;
    }

    ren.pushClipRect(area);
    for (int i = 0; i < visible; ++i) {
        const int index = m_scroll + i;
        if (index < 0 || index >= static_cast<int>(m_rows.size())) break;
        const Row& row = m_rows[static_cast<std::size_t>(index)];
        const nxui::Rect line{area.x, area.y + static_cast<float>(i) * rowHeight,
                              area.width, rowHeight - 4.f};
        const bool selected = index == m_selected;
        if (selected)
            ren.drawRoundedRect(line, nxui::Color(accent.r, accent.g, accent.b, 0.22f), 12.f);
        if (row.searchRow) {
            if (!selected)
                ren.drawRoundedRect(line, nxui::Color(accent.r, accent.g, accent.b, 0.10f), 12.f);
            ren.drawText(row.name, {line.x + 16.f, line.y + 5.f}, m_font, accent, 0.80f);
            if (!row.subtitle.empty())
                ren.drawText(row.subtitle, {line.x + 16.f, line.y + 26.f}, m_smallFont,
                             muted, 0.74f);
            const std::string key = "X";
            const float kw = m_smallFont ? m_smallFont->measure(key).x * 0.76f : 0.f;
            ren.drawRoundedRect({line.x + line.width - 22.f - kw - 18.f, line.y + 10.f,
                                 kw + 18.f, 24.f},
                                nxui::Color(1.f, 1.f, 1.f, 0.10f), 12.f);
            ren.drawText(key, {line.x + line.width - 22.f - kw - 9.f, line.y + 12.f},
                         m_smallFont, ink, 0.76f);
            continue;
        }
        if (row.kind == SwitubeBrowseItemKind_Section) {
            ren.drawText(localizedSysText(row.name),
                         {line.x + 16.f, line.y + 5.f}, m_font, accent, 0.78f);
            if (!row.subtitle.empty())
                ren.drawText(localizedSysText(row.subtitle),
                             {line.x + 16.f, line.y + 26.f}, m_smallFont, muted, 0.74f);
            continue;
        }
        const std::string trailing = row.durationMs ? clockText(row.durationMs)
                                                    : kindLabel(row.kind);
        const float trailingW = m_smallFont ? m_smallFont->measure(trailing).x * 0.78f : 0.f;
        const std::string name = row.name.empty()
            ? nxui::I18n::instance().tr("youtube.untitled", "Untitled")
            : localizedSysText(row.name);
        ren.drawText(name, {line.x + 16.f, line.y + 5.f}, m_font,
                     selected ? ink : nxui::Color(ink.r, ink.g, ink.b, 0.92f), 0.78f);
        if (!row.subtitle.empty())
            ren.drawText(localizedSysText(row.subtitle),
                         {line.x + 16.f, line.y + 26.f}, m_smallFont, muted, 0.74f);
        ren.drawText(trailing, {line.x + line.width - 20.f - trailingW, line.y + 13.f},
                     m_smallFont, muted, 0.78f);
    }
    ren.popClipRect();
}

void YouTubeMusicScreen::drawNowPlaying(nxui::Renderer& ren, const nxui::Rect& panel) {
    const nxui::Color ink = m_theme ? m_theme->textPrimary : nxui::Color(1.f, 1.f, 1.f, 1.f);
    const nxui::Color muted = m_theme ? m_theme->textSecondary : nxui::Color(0.7f, 0.72f, 0.78f, 1.f);
    const nxui::Color accent = m_theme ? m_theme->cursorNormal : nxui::Color(0.95f, 0.32f, 0.36f, 1.f);
    const nxui::Rect bar{panel.x + 28.f, panel.y + panel.height - 152.f,
                         panel.width - 56.f, 1.f};
    ren.drawRect(bar, nxui::Color(1.f, 1.f, 1.f, 0.10f));

    const bool active = (m_status.flags & SwitubeStatusFlag_HasTrack) != 0;
    const std::string title = active ? boundedString(m_status.title, sizeof(m_status.title))
                                     : nxui::I18n::instance().tr("youtube.nothing", "Nothing playing");
    const std::string artist = active ? boundedString(m_status.artist, sizeof(m_status.artist))
                                      : nxui::I18n::instance().tr(
                                            "youtube.choose", "Pick a song or playlist to start listening.");
    ren.drawText(title, {panel.x + 30.f, panel.y + panel.height - 136.f}, m_font, ink, 0.80f);
    ren.drawText(artist, {panel.x + 30.f, panel.y + panel.height - 108.f}, m_smallFont, muted, 0.76f);

    if (active) {
        const std::uint32_t duration = m_status.duration_ms;
        const std::uint32_t position = std::min(m_status.position_ms, duration ? duration : m_status.position_ms);
        const float progress = duration ? static_cast<float>(position) / static_cast<float>(duration) : 0.f;
        const nxui::Rect track{panel.x + 30.f, panel.y + panel.height - 74.f,
                               panel.width - 60.f, 5.f};
        ren.drawRoundedRect(track, nxui::Color(1.f, 1.f, 1.f, 0.12f), 2.5f);
        ren.drawRoundedRect({track.x, track.y, track.width * std::clamp(progress, 0.f, 1.f), track.height},
                            accent, 2.5f);
        ren.drawText(clockText(position), {track.x, track.y + 10.f}, m_smallFont, muted, 0.72f);
        const std::string total = clockText(duration);
        const float totalW = m_smallFont ? m_smallFont->measure(total).x * 0.72f : 0.f;
        ren.drawText(total, {track.x + track.width - totalW, track.y + 10.f},
                     m_smallFont, muted, 0.72f);
        std::string label;
        switch (m_status.playback_state) {
            case SwitubePlaybackState_Playing:
                label = nxui::I18n::instance().tr("youtube.playing", "Playing");
                break;
            case SwitubePlaybackState_Paused:
                label = nxui::I18n::instance().tr("youtube.paused", "Paused");
                break;
            case SwitubePlaybackState_Buffering:
                label = nxui::I18n::instance().tr("youtube.buffering", "Buffering...");
                break;
            default:
                label = nxui::I18n::instance().tr("youtube.stopped", "Stopped");
                break;
        }
        const float labelW = m_smallFont ? m_smallFont->measure(label).x * 0.72f : 0.f;
        ren.drawText(label, {panel.x + panel.width - 30.f - labelW, panel.y + panel.height - 136.f},
                     m_smallFont, accent, 0.72f);
    }
}

void YouTubeMusicScreen::drawHint(nxui::Renderer& ren, const nxui::Rect& panel) {
    const nxui::Color muted = m_theme ? m_theme->textSecondary : nxui::Color(0.7f, 0.72f, 0.78f, 1.f);
    auto& i18n = nxui::I18n::instance();
    const std::string hint = m_onlineAvailable
        ? (m_online
               ? i18n.tr("youtube.hint.online",
                         "A Play/Open   B Close   X Search   Y Downloads   L/R Track   ZL Queue   ZR Playlist   + Pause")
               : i18n.tr("youtube.hint.downloads",
                         "A Play/Open   B Close   X Search   Y Online   L/R Track   ZL Queue   ZR Playlist   + Pause"))
        : i18n.tr("youtube.hint.unavailable",
                  "A Play/Open   B Close   X Search   Y Home   L/R Track   ZL Queue   ZR Playlist   + Pause");
    ren.drawText(hint, {panel.x + 30.f, panel.y + panel.height - 32.f}, m_smallFont, muted, 0.70f);
}

void YouTubeMusicScreen::render(nxui::Renderer& ren) {
    if (!m_active) return;
    drawPanel(ren);
}
