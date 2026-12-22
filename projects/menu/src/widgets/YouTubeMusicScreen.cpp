#include "widgets/YouTubeMusicScreen.hpp"

#include <nxui/Theme.hpp>
#include <nxui/core/GpuDevice.hpp>
#include <nxui/core/I18n.hpp>
#include <nxui/core/Texture.hpp>
#include <switube/ipc_client.h>
#include <switube/ipc_worker.hpp>
#include <switube/status_cache.hpp>

#include "core/DebugLog.hpp"
#include "ui/ChromeTokens.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sys/stat.h>

namespace {

// Local playlist edits: the user's own names and song orders for the YouTube
// Music playlists that the menu can open. The sysmodule cannot rename an
// account playlist, so the menu keeps this small overlay on the SD card.
constexpr const char* kPlaylistEditPath =
    "sdmc:/config/Switube/menu_playlists.json";

using PlaylistNames = std::map<std::string, std::string>;
using PlaylistOrders = std::map<std::string, std::vector<std::string>>;
// One song saved in a playlist. The YouTube ID is kept when the song came from
// Downloads, so the playlist can be played.
using PlaylistSong = YouTubeMusicScreen::PlaylistSong;
using PlaylistSongs = std::map<std::string, std::vector<PlaylistSong>>;
using PlaylistLoops = std::map<std::string, bool>;

// A song saved on the SD card: the source of the download picker.
using DownloadedSong = YouTubeMusicScreen::DownloadEntry;

// The playlist the player was last asked to run. The menu and the overlay
// share this file, so both can show the running playlist and its loop flag.
constexpr const char* kRunningPlaylistPath =
    "sdmc:/config/Switube/running_playlist.json";
constexpr const char* kDownloadsIndexPath =
    "sdmc:/config/Switube/downloads/downloads.json";

// The four modal panels (playlists, picker, tools, download picker) share one
// frame, so one row grid and one visible-row count drive all of them.
constexpr int kModalRows = 7;
constexpr float kModalRowStep = 42.f;
constexpr float kModalRowHeight = 36.f;

// One reader and one writer for the whole file, shared by the screen and the
// Settings page. loops is optional: a caller that does not touch loop flags
// keeps the values that are on the SD card.
bool readPlaylistFile(PlaylistNames& names, PlaylistOrders& orders,
                      PlaylistSongs& songs, PlaylistLoops* loops = nullptr) {
    names.clear();
    orders.clear();
    songs.clear();
    if (loops) loops->clear();
    std::ifstream file(kPlaylistEditPath);
    if (!file.is_open()) return false;
    nlohmann::json json;
    try {
        file >> json;
    } catch (...) {
        return false;
    }
    const auto playlists = json.find("playlists");
    if (playlists == json.end() || !playlists->is_object()) return false;
    for (auto entry = playlists->begin(); entry != playlists->end(); ++entry) {
        if (!entry.value().is_object()) continue;
        const auto& value = entry.value();
        const auto name = value.find("name");
        if (name != value.end() && name->is_string())
            names[entry.key()] = name->get<std::string>();
        const auto loop = value.find("loop");
        if (loops && loop != value.end() && loop->is_boolean() &&
            loop->get<bool>())
            (*loops)[entry.key()] = true;
        const auto order = value.find("order");
        if (order != value.end() && order->is_array()) {
            std::vector<std::string> keys;
            for (const auto& item : *order) {
                if (!item.is_string() || keys.size() >= 64) continue;
                keys.push_back(item.get<std::string>());
            }
            if (!keys.empty()) orders[entry.key()] = std::move(keys);
        }
        const auto picked = value.find("songs");
        if (picked != value.end() && picked->is_array()) {
            std::vector<PlaylistSong> list;
            for (const auto& item : *picked) {
                if (list.size() >= 128) break;
                if (item.is_object()) {
                    const auto title = item.find("title");
                    const auto artist = item.find("artist");
                    if (title == item.end() || !title->is_string()) continue;
                    PlaylistSong song;
                    song.title = title->get<std::string>();
                    song.artist = artist != item.end() && artist->is_string()
                                      ? artist->get<std::string>()
                                      : std::string();
                    const auto id = item.find("id");
                    if (id != item.end() && id->is_string())
                        song.id = id->get<std::string>();
                    list.push_back(std::move(song));
                } else if (item.is_string()) {
                    // Older builds saved "title<unit separator>artist".
                    const std::string flat = item.get<std::string>();
                    const auto cut = flat.find('\x1f');
                    PlaylistSong song;
                    if (cut == std::string::npos)
                        song.title = flat;
                    else {
                        song.title = flat.substr(0, cut);
                        song.artist = flat.substr(cut + 1);
                    }
                    list.push_back(std::move(song));
                }
            }
            if (!list.empty()) songs[entry.key()] = std::move(list);
        }
    }
    return true;
}

// Loop flags already on the SD card. A writer that does not own the flags
// reads them first so a rename or a new song never clears them.
PlaylistLoops readPlaylistLoopsFromCard() {
    PlaylistLoops loops;
    std::ifstream file(kPlaylistEditPath);
    if (!file.is_open()) return loops;
    nlohmann::json json;
    try {
        file >> json;
    } catch (...) {
        return loops;
    }
    const auto playlists = json.find("playlists");
    if (playlists == json.end() || !playlists->is_object()) return loops;
    for (auto entry = playlists->begin(); entry != playlists->end(); ++entry) {
        if (!entry.value().is_object()) continue;
        const auto loop = entry.value().find("loop");
        if (loop != entry.value().end() && loop->is_boolean() && loop->get<bool>())
            loops[entry.key()] = true;
    }
    return loops;
}

bool writePlaylistFile(const PlaylistNames& names, const PlaylistOrders& orders,
                       const PlaylistSongs& songs,
                       const PlaylistLoops* loops = nullptr) {
    const PlaylistLoops effective = loops ? *loops : readPlaylistLoopsFromCard();
    // Start from the file that is on the card and change only the keys this
    // writer owns. A caller that loaded a part of the file can then never drop
    // another playlist or the songs it already holds.
    nlohmann::json playlists = nlohmann::json::object();
    {
        std::ifstream in(kPlaylistEditPath);
        if (in.is_open()) {
            nlohmann::json old;
            try {
                in >> old;
            } catch (...) {
            }
            if (old.is_object()) {
                const auto found = old.find("playlists");
                if (found != old.end() && found->is_object()) playlists = *found;
            }
        }
    }
    for (const auto& entry : names)
        playlists[entry.first]["name"] = entry.second;
    for (const auto& entry : orders)
        playlists[entry.first]["order"] = entry.second;
    for (const auto& entry : effective) {
        if (entry.second) playlists[entry.first]["loop"] = true;
    }
    for (const auto& entry : songs) {
        nlohmann::json list = nlohmann::json::array();
        for (const auto& song : entry.second) {
            nlohmann::json item = nlohmann::json::object();
            item["title"] = song.title;
            item["artist"] = song.artist;
            if (!song.id.empty()) item["id"] = song.id;
            list.push_back(std::move(item));
        }
        playlists[entry.first]["songs"] = std::move(list);
    }
    nlohmann::json json;
    json["playlists"] = std::move(playlists);
    // The folder exists once the sysmodule saved a download; create it for a
    // fresh card so a rename is not lost.
    ::mkdir("sdmc:/config/Switube", 0777);
    std::ofstream file(kPlaylistEditPath, std::ios::trunc);
    if (!file.is_open()) return false;
    file << json.dump(2);
    return true;
}

// The songs saved on the SD card, in the order the sysmodule saved them.
std::vector<DownloadedSong> readDownloadedSongs() {
    std::vector<DownloadedSong> out;
    std::ifstream file(kDownloadsIndexPath);
    if (!file.is_open()) return out;
    nlohmann::json json;
    try {
        file >> json;
    } catch (...) {
        return out;
    }
    if (!json.is_array()) return out;
    for (const auto& item : json) {
        if (!item.is_object() || out.size() >= 512) continue;
        DownloadedSong song;
        if (item.contains("id") && item["id"].is_string())
            song.id = item["id"].get<std::string>();
        if (song.id.size() != 11) continue;
        if (item.contains("title") && item["title"].is_string())
            song.title = item["title"].get<std::string>();
        if (item.contains("artist") && item["artist"].is_string())
            song.artist = item["artist"].get<std::string>();
        if (song.title.empty()) song.title = song.id;
        out.push_back(std::move(song));
    }
    return out;
}

// The YouTube ID of a saved song, found in the downloads index. A song saved
// from an online page has no ID when it was added, so the ID is taken from the
// library by title and artist, then by title alone. This is what makes a
// playlist find the files that are already on the card.
std::string downloadedIdFor(const std::string& title, const std::string& artist) {
    if (title.empty()) return std::string();
    std::ifstream file(kDownloadsIndexPath);
    if (!file.is_open()) return std::string();
    nlohmann::json index;
    try {
        file >> index;
    } catch (...) {
        return std::string();
    }
    if (!index.is_array()) return std::string();
    std::string byTitle;
    for (const auto& item : index) {
        if (!item.is_object()) continue;
        if (item.value("title", std::string()) != title) continue;
        const std::string id = item.value("id", std::string());
        if (id.size() != 11) continue;
        if (!artist.empty() && item.value("artist", std::string()) == artist)
            return id;
        if (byTitle.empty()) byTitle = id;
    }
    return byTitle;
}

// Hands the playlist to the sysmodule. The service reads this file on the
// next PlayPlaylist command, so the menu keeps full control of the order.
bool writeRunningPlaylist(const std::string& name, bool loop,
                          const std::vector<std::string>& ids) {
    ::mkdir("sdmc:/config/Switube", 0777);
    nlohmann::json json = nlohmann::json::object();
    json["name"] = name;
    json["loop"] = loop;
    json["ids"] = ids;
    std::ofstream file(kRunningPlaylistPath, std::ios::trunc);
    if (!file.is_open()) return false;
    file << json.dump(2);
    return true;
}

bool readRunningPlaylist(std::string& name, bool& loop) {
    std::ifstream file(kRunningPlaylistPath);
    if (!file.is_open()) return false;
    nlohmann::json json;
    try {
        file >> json;
    } catch (...) {
        return false;
    }
    if (!json.is_object()) return false;
    if (json.contains("name") && json["name"].is_string())
        name = json["name"].get<std::string>();
    loop = json.value("loop", false);
    return !name.empty();
}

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
    else if (value == "Pulsa ZL en una canción para descargarla")
        value = "Press ZL on a song to download it";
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
    if (value == "Download music with the Switube app" ||
        value == "Press ZL on a song to download it")
        return tr("youtube.sys.download_prompt",
                  "Press ZL on a song to download it");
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

// Same math the rest of HOME uses to put a panel over a theme.
nxui::Color mixColor(const nxui::Color& a, const nxui::Color& b, float t) {
    return nxui::Color(a.r + (b.r - a.r) * t,
                       a.g + (b.g - a.g) * t,
                       a.b + (b.b - a.b) * t,
                       1.f);
}

nxui::Color withAlpha(const nxui::Color& c, float a) {
    return nxui::Color(c.r, c.g, c.b, c.a * a);
}

// Drop whole UTF-8 characters until the text (plus "...") fits.
std::string fitText(nxui::Font* font, std::string text, float maxW, float scale) {
    if (!font || font->measure(text).x * scale <= maxW) return text;
    while (!text.empty()) {
        while (!text.empty()) {
            const unsigned char c = static_cast<unsigned char>(text.back());
            text.pop_back();
            if ((c & 0xC0) != 0x80) break;
        }
        if (font->measure(text + "...").x * scale <= maxW) return text + "...";
    }
    return "...";
}

// Keeps a moving cursor inside the visible window of a scrolling list.
void keepCursorVisible(int& index, int& scroll, int count, int page) {
    if (count <= 0 || page <= 0) return;
    if (index < scroll) scroll = index;
    if (index >= scroll + page) scroll = index - page + 1;
    scroll = std::clamp(scroll, 0, std::max(0, count - page));
}

// One page of Left/Right: the cursor jumps a whole window and stays visible.
void jumpCursor(int& index, int& scroll, int count, int dir, int page) {
    if (count <= 0 || page <= 0) return;
    index = std::clamp(index + dir * page, 0, count - 1);
    keepCursorVisible(index, scroll, count, page);
}

// A small music note: two heads, two stems and the beam between them.
void drawNote(nxui::Renderer& ren, const nxui::Rect& r, const nxui::Color& c) {
    const float head = std::max(3.f, r.width * 0.115f);
    ren.drawCircle({r.x + r.width * 0.34f, r.y + r.height * 0.72f}, head, c, 20);
    ren.drawCircle({r.x + r.width * 0.68f, r.y + r.height * 0.64f}, head, c, 20);
    ren.drawRect({r.x + r.width * 0.42f, r.y + r.height * 0.24f,
                  std::max(2.f, r.width * 0.035f), r.height * 0.48f}, c);
    ren.drawRect({r.x + r.width * 0.76f, r.y + r.height * 0.16f,
                  std::max(2.f, r.width * 0.035f), r.height * 0.48f}, c);
    ren.drawRect({r.x + r.width * 0.42f, r.y + r.height * 0.16f,
                  r.width * 0.34f, std::max(3.f, r.height * 0.06f)}, c);
}

// A download arrow over a tray, drawn so the button reads without a glyph in
// the font.
void drawDownloadGlyph(nxui::Renderer& ren, const nxui::Rect& r, const nxui::Color& c) {
    const float cx = r.x + r.width * 0.5f;
    const float thickness = std::max(2.f, r.width * 0.12f);
    ren.drawRect({cx - thickness * 0.5f, r.y + r.height * 0.06f, thickness,
                  r.height * 0.42f}, c);
    ren.drawLine({cx - r.width * 0.22f, r.y + r.height * 0.34f},
                 {cx, r.y + r.height * 0.60f}, c, thickness);
    ren.drawLine({cx + r.width * 0.22f, r.y + r.height * 0.34f},
                 {cx, r.y + r.height * 0.60f}, c, thickness);
    ren.drawRect({r.x + r.width * 0.14f, r.y + r.height * 0.80f,
                  r.width * 0.72f, thickness}, c);
    ren.drawRect({r.x + r.width * 0.14f, r.y + r.height * 0.66f,
                  thickness, r.height * 0.16f}, c);
    ren.drawRect({r.x + r.width * 0.86f - thickness, r.y + r.height * 0.66f,
                  thickness, r.height * 0.16f}, c);
}

// Two arrows in a ring: the loop mark, drawn with lines because the font has
// no reliable repeat glyph.
void drawLoopGlyph(nxui::Renderer& ren, const nxui::Rect& r, const nxui::Color& c) {
    const float t = std::max(1.6f, r.width * 0.11f);
    const float y0 = r.y + r.height * 0.30f;
    const float y1 = r.y + r.height * 0.70f;
    ren.drawLine({r.x + r.width * 0.14f, y0}, {r.x + r.width * 0.80f, y0}, c, t);
    ren.drawLine({r.x + r.width * 0.80f, y0},
                 {r.x + r.width * 0.64f, y0 - r.height * 0.20f}, c, t);
    ren.drawLine({r.x + r.width * 0.10f, y1}, {r.x + r.width * 0.86f, y1}, c, t);
    ren.drawLine({r.x + r.width * 0.20f, y1},
                 {r.x + r.width * 0.36f, y1 + r.height * 0.20f}, c, t);
}

// Shared list geometry: drawRows and the touch handler read the same numbers.
constexpr float kRowStep = 46.f;
constexpr float kRowHeight = 42.f;

// Shuffle mark: two crossing arrows, drawn with lines because the font has no
// shuffle glyph.
void drawShuffleGlyph(nxui::Renderer& ren, const nxui::Rect& r, const nxui::Color& c) {
    const float t = std::max(1.6f, r.width * 0.11f);
    const float y0 = r.y + r.height * 0.28f;
    const float y1 = r.y + r.height * 0.72f;
    const float head = r.width * 0.19f;
    ren.drawLine({r.x + r.width * 0.10f, y0}, {r.x + r.width * 0.86f, y1}, c, t);
    ren.drawLine({r.x + r.width * 0.10f, y1}, {r.x + r.width * 0.86f, y0}, c, t);
    ren.drawLine({r.x + r.width * 0.86f, y0},
                 {r.x + r.width * 0.86f - head, y0 - head * 0.55f}, c, t);
    ren.drawLine({r.x + r.width * 0.86f, y0},
                 {r.x + r.width * 0.86f - head, y0 + head * 0.55f}, c, t);
    ren.drawLine({r.x + r.width * 0.86f, y1},
                 {r.x + r.width * 0.86f - head, y1 - head * 0.55f}, c, t);
    ren.drawLine({r.x + r.width * 0.86f, y1},
                 {r.x + r.width * 0.86f - head, y1 + head * 0.55f}, c, t);
}

// Three bars that bounce while the song plays: the now-playing mark in the
// list. On pause the bars rest at one height.
void drawEqualizerGlyph(nxui::Renderer& ren, const nxui::Rect& r,
                        const nxui::Color& c, float phase, bool moving) {
    const float barW = std::max(2.f, r.width * 0.20f);
    const float gap = (r.width - barW * 3.f) * 0.5f;
    const float bottom = r.bottom();
    for (int i = 0; i < 3; ++i) {
        float level = 0.55f;
        if (moving) {
            const float wave =
                std::sin(phase * 1.15f + static_cast<float>(i) * 1.9f);
            level = 0.30f + 0.70f * (0.5f + 0.5f * wave);
        } else if (i == 1) {
            level = 0.90f;
        }
        const float h = std::max(3.f, r.height * level);
        ren.drawRoundedRect({r.x + static_cast<float>(i) * (barW + gap),
                             bottom - h, barW, h},
                            c, barW * 0.5f);
    }
}

// Dark ink on a bright accent fill, white ink on a dark one, so something drawn
// on the accent always reads.
nxui::Color inkOn(const nxui::Color& fill) {
    const float lum = 0.299f * fill.r + 0.587f * fill.g + 0.114f * fill.b;
    return lum > 0.62f ? nxui::Color(0.07f, 0.08f, 0.11f, 1.f)
                       : nxui::Color(1.f, 1.f, 1.f, 1.f);
}

// True for the Downloads page row that starts a shuffled queue.
bool isShuffleAllRow(const std::string& name, std::uint32_t kind) {
    return kind == SwitubeBrowseItemKind_Track && name == "Shuffle all";
}

bool fileHasBytes(const std::string& path) {
    if (path.empty()) return false;
    struct stat st{};
    return stat(path.c_str(), &st) == 0 && st.st_size > 0;
}

// The cover file of one song. The downloads index is the only place that pairs
// a title with a saved artwork path, so it is read once per song: an entry with
// the same title and artist wins, a title-only entry is the fallback, and the
// <id>.jpg file next to the audio is the last chance.
std::string findCoverPath(const std::string& title, const std::string& artist) {
    if (title.empty()) return std::string();
    std::ifstream file(kDownloadsIndexPath);
    if (!file.is_open()) return std::string();
    nlohmann::json index;
    try {
        file >> index;
    } catch (...) {
        return std::string();
    }
    if (!index.is_array()) return std::string();

    std::string titleOnly;
    for (const auto& item : index) {
        if (!item.is_object()) continue;
        if (item.value("title", std::string()) != title) continue;
        const std::string id = item.value("id", std::string());
        std::string path = item.value("imagePath", std::string());
        if (path.empty() && id.size() == 11) {
            const std::string sdmcPath =
                std::string("sdmc:/config/Switube/downloads/") + id + ".jpg";
            const std::string rootPath =
                std::string("/config/Switube/downloads/") + id + ".jpg";
            if (fileHasBytes(sdmcPath))
                path = sdmcPath;
            else if (fileHasBytes(rootPath))
                path = rootPath;
        } else if (path.rfind("sdmc:", 0) != 0) {
            path = "sdmc:" + path;
        }
        if (path.empty() || !fileHasBytes(path)) continue;
        if (item.value("artist", std::string()) == artist) return path;
        if (titleOnly.empty()) titleOnly = path;
    }
    return titleOnly;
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
    switube_status::setDownloadWatching(false);
    switube_ipc::closeSession();
}

void YouTubeMusicScreen::show() {
    if (m_active) return;
    m_active = true;
    m_lastSeenTitle.clear();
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
    m_scrollAnim = 0.f;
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
    m_downloadAvailable = false;
    m_downloadPolled = false;
    m_lastPlaybackState = 0;
    m_downloadWatching = true;
    m_downloadRequestPending = false;
    m_download = {};
    m_notice.clear();
    m_noticeTimer = 0.f;
    m_toolsOpen = false;
    m_toolIndex = 0;
    m_toolScroll = 0;
    m_cardFocus = -1;
    m_chooserOpen = false;
    m_chooserIndex = 0;
    m_chooserScroll = 0;
    m_chooserKeys.clear();
    m_pageIsPlaylist = false;
    m_pageKey.clear();
    m_pageTitle.clear();
    m_pageOpenValid = false;
    loadPlaylistEdits();
    m_languageSynced = false;
    m_languageAttempts = 0;
    m_languageRetryTimer = 0.f;
    m_languagePushPending = false;
    m_connectPending = false;
    m_connectTimer = 0.f;
    m_connectStalled = false;
    ++m_connectGeneration;
    m_spinner = 0.f;
    connect();
    bindActions();
}

void YouTubeMusicScreen::hide() {
    if (!m_active) return;
    m_active = false;
    clearActions();
    setFocusable(false);
    setVisible(false);
    // Leave the sysmodule playing: its whole point is background audio.
    // The session close runs on the Switube worker after the queued commands,
    // so a busy service cannot stall the menu on close.
    ++m_connectGeneration;
    m_connectPending = false;
    m_languagePushPending = false;
    m_downloadRequestPending = false;
    switube_status::setDownloadWatching(false);
    switube_ipc::closeSession();
    m_connected = false;
    auto& i18n = nxui::I18n::instance();
    if (!m_restoreLanguageTag.empty() &&
        m_restoreLanguageTag != i18n.activeLanguageTag()) {
        i18n.setLanguage(m_restoreLanguageTag);
    }
    m_restoreLanguageTag.clear();
    // No touch state survives a close, so a reopen starts clean.
    m_touchRow = -1;
    m_touchTransport = -1;
    m_touchButtonDown = false;
    m_touchPlaylistsDown = false;
    m_listTouchRow = -1;
    m_cardFocus = -1;
    if (m_cb.onClosed) m_cb.onClosed();
}

void YouTubeMusicScreen::bindActions() {
    clearActions();
    addDirectionAction(nxui::FocusDirection::UP, [this]() { move(-1); });
    addDirectionAction(nxui::FocusDirection::DOWN, [this]() { move(+1); });
    addDirectionAction(nxui::FocusDirection::LEFT, [this]() { pageJump(-1); });
    addDirectionAction(nxui::FocusDirection::RIGHT, [this]() { pageJump(+1); });
    addAction(static_cast<std::uint64_t>(nxui::Button::A), [this]() { activateRow(); });
    addAction(static_cast<std::uint64_t>(nxui::Button::B), [this]() { goBack(); });
    addAction(static_cast<std::uint64_t>(nxui::Button::X), [this]() {
        if (m_playlistsOpen) {
            if (m_playlistsIndex >= 0 &&
                m_playlistsIndex < static_cast<int>(m_playlistsKeys.size()))
                togglePlaylistLoopFor(
                    m_playlistsKeys[static_cast<std::size_t>(m_playlistsIndex)]);
            return;
        }
        if (m_cb.onSearchRequested) m_cb.onSearchRequested();
    });
    addAction(static_cast<std::uint64_t>(nxui::Button::Y), [this]() {
        toggleSource();
    });
    addAction(static_cast<std::uint64_t>(nxui::Button::Plus), [this]() {
        if (!m_connected) return;
        switube_ipc::submitVoid([]() { switubeIpcPlayPause(); });
        if (m_cb.onActivate) m_cb.onActivate();
    });
    addAction(static_cast<std::uint64_t>(nxui::Button::L), [this]() {
        if (!m_connected) return;
        switube_ipc::submitVoid([]() { switubeIpcPrevious(); });
        if (m_cb.onActivate) m_cb.onActivate();
    });
    addAction(static_cast<std::uint64_t>(nxui::Button::R), [this]() {
        if (!m_connected) return;
        switube_ipc::submitVoid([]() { switubeIpcNext(); });
        if (m_cb.onActivate) m_cb.onActivate();
    });
    addAction(static_cast<std::uint64_t>(nxui::Button::ZL), [this]() {
        downloadSelected();
        if (m_cb.onActivate) m_cb.onActivate();
    });
    addAction(static_cast<std::uint64_t>(nxui::Button::ZR), [this]() {
        loadPage(SwitubeIpcCommand_BrowseQueue);
        if (m_cb.onNavigate) m_cb.onNavigate();
    });
    addAction(static_cast<std::uint64_t>(nxui::Button::Minus), [this]() { hide(); });
    addAction(static_cast<std::uint64_t>(nxui::Button::LStick), [this]() {
        cycleRepeat();
        if (m_cb.onActivate) m_cb.onActivate();
    });
    addAction(static_cast<std::uint64_t>(nxui::Button::RStick), [this]() {
        togglePlaylistTools();
        if (m_cb.onActivate) m_cb.onActivate();
    });
}

void YouTubeMusicScreen::connect() {
    // The service check, session open and version read run on the low-priority
    // Switube worker. GetService can wait while the sysmodule is busy, so it
    // must never run on the menu's render thread.
    if (m_connectPending) return;
    m_connectPending = true;
    m_connectTimer = 0.f;
    m_connectStalled = false;
    m_connected = false;
    m_statusSeen = false;
    m_onlineAvailable = false;
    m_error.clear();
    m_capabilityMisses = 0;
    m_loadingTimer = 0.f;
    m_loadingTimedOut = false;
    const std::uint32_t gen = m_connectGeneration;
    switube_ipc::submit([]() -> Result {
        std::uint32_t version = 0;
        const Result rc = switubeIpcGetApiVersion(&version);
        if (R_FAILED(rc)) return rc;
        if (version != SWITUBE_IPC_API_VERSION) return switube_ipc::kVersionMismatch;
        return 0;
    }, [this, gen](Result rc) {
        if (!m_active || gen != m_connectGeneration) return;
        m_connectPending = false;
        auto fail = [this, rc](std::string message) {
            DebugLog::log("[yt] connect failed rc=0x%08X", static_cast<unsigned>(rc));
            m_error = std::move(message);
            switube_ipc::submitVoid([]() { switubeIpcExit(); }, false);
        };
        if (rc == switube_ipc::kServiceMissing) {
            fail(nxui::I18n::instance().tr(
                "youtube.service_missing",
                "The Switube background music service is not running. Install the Switube sysmodule from the SD package and reboot the console."));
            return;
        }
        if (rc == switube_ipc::kVersionMismatch) {
            fail(nxui::I18n::instance().tr(
                "youtube.version_mismatch",
                "Switube and SwitchU use different YouTube Music versions. Update the Switube sysmodule."));
            return;
        }
        if (R_FAILED(rc)) {
            fail(serviceError(rc));
            return;
        }
        m_connected = true;
        DebugLog::log("[yt] connected");
        pushHighQuality();
        syncContentLanguage();
        m_retryTimer = 0.f;
        uint64_t caps = 0;
        const bool capsKnown = switube_status::capabilities(caps);
        if (capsKnown) {
            const bool online = refreshOnlineCapability();
            DebugLog::log("[yt] caps online=%d download=%d", online ? 1 : 0,
                          m_downloadAvailable ? 1 : 0);
            if (!online) m_online = false;
            m_capabilityTimer = 0.f;
            if (m_rows.empty()) loadHomeForSource();
        } else {
            // The poller has not published capabilities yet: wait briefly for it
            // instead of loading the local page and switching a moment later.
            m_capabilityTimer = 1.4f;
        }
    });
}

void YouTubeMusicScreen::pushHighQuality() {
    if (!m_connected) return;
    // Command 19 is part of the 1.0 API, so an older sysmodule accepts it too.
    const bool high = m_highQuality;
    switube_ipc::submitVoid([high]() { switubeIpcSetAudioQuality(high); });
}

bool YouTubeMusicScreen::clearSavedPlaylistEdits() {
    std::remove(kPlaylistEditPath);
    return true;
}

std::string YouTubeMusicScreen::coverPathFor(const std::string& title,
                                            const std::string& artist) {
    return findCoverPath(title, artist);
}

void YouTubeMusicScreen::setGameMuteEnabled(bool on) {
    // The background service cannot read the menu's config file, so the
    // setting is a marker file: present means "do not mute".
    constexpr const char* kMuteOffPath = "sdmc:/config/Switube/game_mute_off";
    if (on) {
        std::remove(kMuteOffPath);
        return;
    }
    ::mkdir("sdmc:/config/Switube", 0777);
    std::ofstream file(kMuteOffPath, std::ios::trunc);
    if (file.is_open()) file << "off\n";
}

void YouTubeMusicScreen::syncContentLanguage() {
    if (!m_connected || m_languageSynced || m_languageAttempts >= 6 ||
        m_languagePushPending)
        return;
    ++m_languageAttempts;
    pushContentLanguage();
}

void YouTubeMusicScreen::pushContentLanguage() {
    if (!m_connected || m_languagePushPending) return;
    const std::string tag = nxui::I18n::instance().activeLanguageTag();
    // The sysmodule registers its service before the backend accepts
    // commands, so a startup attempt can fail; update() retries it briefly.
    // The call runs on the Switube worker so a busy service cannot stall a frame.
    m_languagePushPending = true;
    const std::uint32_t gen = m_connectGeneration;
    switube_ipc::submit([tag]() {
        return switubeIpcSetLanguage(tag.empty() ? "en-US" : tag.c_str());
    }, [this, gen](Result rc) {
        m_languagePushPending = false;
        if (!m_active || gen != m_connectGeneration) return;
        if (R_SUCCEEDED(rc)) m_languageSynced = true;
    });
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
    switch (command) {
        case SwitubeIpcCommand_BrowseHome:
            m_online = false;
            m_pageOnline = false;
            m_pageSearch = false;
            break;
        case SwitubeIpcCommand_BrowseSearch:
            m_online = false;
            m_pageOnline = false;
            m_pageSearch = true;
            break;
        case SwitubeIpcCommand_BrowseOnlineHome:
            if (!m_onlineAvailable) {
                failOnlineUnavailable();
                return;
            }
            m_online = true;
            m_pageOnline = true;
            m_pageSearch = false;
            break;
        case SwitubeIpcCommand_BrowseOnlineSearch:
            if (!m_onlineAvailable) {
                failOnlineUnavailable();
                return;
            }
            m_online = true;
            m_pageOnline = true;
            m_pageSearch = true;
            break;
        default: break;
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
    // Browse commands run in order on the low-priority Switube worker. The
    // poller thread then reports the page, so drawing never waits on the service.
    const std::uint32_t gen = m_connectGeneration;
    switube_ipc::submit([command, generation, index, query]() -> Result {
        switch (command) {
            case SwitubeIpcCommand_BrowseHome: return switubeIpcBrowseHome();
            case SwitubeIpcCommand_BrowseLibrary: return switubeIpcBrowseLibrary();
            case SwitubeIpcCommand_BrowseSearch: return switubeIpcBrowseSearch(query.c_str());
            case SwitubeIpcCommand_BrowseOnlineHome: return switubeIpcBrowseOnlineHome();
            case SwitubeIpcCommand_BrowseOnlineSearch: return switubeIpcBrowseOnlineSearch(query.c_str());
            case SwitubeIpcCommand_BrowseOpen: return switubeIpcBrowseOpen(generation, index);
            case SwitubeIpcCommand_BrowseBack: return switubeIpcBrowseBack(generation);
            case SwitubeIpcCommand_BrowsePlay: return switubeIpcBrowsePlay(generation, index);
            case SwitubeIpcCommand_BrowseCurrentPlaylist: return switubeIpcBrowseCurrentPlaylist();
            case SwitubeIpcCommand_BrowseQueue: return switubeIpcBrowseQueue();
            default: return 0;
        }
    }, [this, gen, command](Result rc) {
        DebugLog::log("[yt] browse cmd=%u rc=0x%08X", static_cast<unsigned>(command),
                      static_cast<unsigned>(rc));
        if (!m_active || gen != m_connectGeneration) return;
        if (R_SUCCEEDED(rc)) return;
        m_error = serviceError(rc);
        m_loadingTimer = 0.f;
        // Keep this failure on screen: the loading timer must not replace it
        // with the timeout text while the page state is still unset.
        m_loadingTimedOut = true;
    });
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
    uint64_t capabilities = 0;
    if (!switube_status::capabilities(capabilities)) return false;
    m_onlineAvailable = (capabilities & SwitubeIpcCapability_OnlineBrowse) != 0;
    m_downloadAvailable = (capabilities & SwitubeIpcCapability_Downloads) != 0;
    return m_onlineAvailable;
}

void YouTubeMusicScreen::move(int dir) {
    if (m_dlPickerOpen) {
        downloadPickerMove(dir);
        return;
    }
    if (m_playlistsOpen) {
        playlistsMove(dir);
        return;
    }
    if (m_chooserOpen) {
        chooserMove(dir);
        return;
    }
    if (m_toolsOpen) {
        m_toolIndex = std::clamp(m_toolIndex + dir, 0, toolRowCount() - 1);
        keepCursorVisible(m_toolIndex, m_toolScroll, toolRowCount(), kModalRows);
        if (m_cb.onNavigate) m_cb.onNavigate();
        return;
    }
    // Down past the last song walks the focus stops: 0 Add to playlist,
    // 1 Playlists, 2 the footer loop pill, 3 the header pill. Up reverses and
    // leaves to the list, so every point on the screen is reachable.
    constexpr int kLastFocus = 3;
    // An error page draws neither the player card nor the header chip, so the
    // chain stays off there and Down keeps the list selection.
    if (!m_error.empty()) {
        m_cardFocus = -1;
        if (m_rows.empty()) return;
        const int only = std::clamp(m_selected + dir, 0,
                                    static_cast<int>(m_rows.size()) - 1);
        if (only != m_selected) {
            m_selected = only;
            if (m_cb.onNavigate) m_cb.onNavigate();
        }
        return;
    }
    if (dir > 0) {
        if (m_cardFocus >= kLastFocus) return;
        if (m_cardFocus >= 0) {
            m_cardFocus = m_cardFocus + 1;
            if (m_cb.onNavigate) m_cb.onNavigate();
            return;
        }
        const int last = static_cast<int>(m_rows.size()) - 1;
        if (m_rows.empty() || m_selected >= last) {
            m_cardFocus = 0;
            if (m_cb.onNavigate) m_cb.onNavigate();
            return;
        }
    } else {
        if (m_cardFocus > 0) {
            m_cardFocus = m_cardFocus - 1;
            if (m_cb.onNavigate) m_cb.onNavigate();
            return;
        }
        if (m_cardFocus == 0) {
            m_cardFocus = -1;
            if (!m_rows.empty())
                m_selected = static_cast<int>(m_rows.size()) - 1;
            if (m_cb.onNavigate) m_cb.onNavigate();
            return;
        }
    }
    if (m_rows.empty()) return;
    const int next = m_selected + dir;
    if (next < 0 || next >= static_cast<int>(m_rows.size())) return;
    m_selected = next;
    if (m_cb.onNavigate) m_cb.onNavigate();
}

void YouTubeMusicScreen::pageJump(int dir) {
    // Every list, including the four panels, answers Left/Right with a whole
    // window of movement, so a long list is quick to cross everywhere.
    if (m_dlPickerOpen) {
        jumpCursor(m_dlIndex, m_dlScroll, static_cast<int>(m_downloads.size()),
                   dir, kModalRows);
        if (m_cb.onNavigate) m_cb.onNavigate();
        return;
    }
    if (m_playlistsOpen) {
        jumpCursor(m_playlistsIndex, m_playlistsScroll,
                   static_cast<int>(m_playlistsKeys.size()), dir, kModalRows);
        if (m_cb.onNavigate) m_cb.onNavigate();
        return;
    }
    if (m_chooserOpen) {
        jumpCursor(m_chooserIndex, m_chooserScroll,
                   static_cast<int>(m_chooserKeys.size()), dir, kModalRows);
        if (m_cb.onNavigate) m_cb.onNavigate();
        return;
    }
    if (m_toolsOpen) {
        jumpCursor(m_toolIndex, m_toolScroll, toolRowCount(), dir, kModalRows);
        if (m_cb.onNavigate) m_cb.onNavigate();
        return;
    }
    // Side to side walks the button pair: Right from the song list enters
    // "Add to playlist", Right again reaches "Playlists", Left comes back.
    if (m_cardFocus == 0) {
        m_cardFocus = dir > 0 ? 1 : -1;
        if (m_cb.onNavigate) m_cb.onNavigate();
        return;
    }
    if (m_cardFocus == 1) {
        if (dir < 0) m_cardFocus = 0;
        if (m_cb.onNavigate) m_cb.onNavigate();
        return;
    }
    if (m_cardFocus >= 2) {
        // The footer and header pills have no left or right neighbour.
        m_cardFocus = -1;
        if (m_cb.onNavigate) m_cb.onNavigate();
        return;
    }
    if (dir > 0) {
        m_cardFocus = 0;
        if (m_cb.onNavigate) m_cb.onNavigate();
        return;
    }
    if (m_rows.empty()) return;
    constexpr int kPage = 8;
    const int count = static_cast<int>(m_rows.size());
    m_selected = std::clamp(m_selected + dir * kPage, 0, count - 1);
    if (m_cb.onNavigate) m_cb.onNavigate();
}

void YouTubeMusicScreen::activateRow() {
    if (m_dlPickerOpen) {
        downloadPickerConfirm();
        return;
    }
    if (m_playlistsOpen) {
        playlistsConfirm();
        return;
    }
    if (m_chooserOpen) {
        chooserConfirm();
        return;
    }
    if (m_toolsOpen) {
        runPlaylistTool();
        if (m_cb.onActivate) m_cb.onActivate();
        return;
    }
    if (m_cardFocus == 0) {
        openPlaylistChooser();
        if (m_cb.onActivate) m_cb.onActivate();
        return;
    }
    if (m_cardFocus == 1) {
        openPlaylistsPanel();
        if (m_cb.onActivate) m_cb.onActivate();
        return;
    }
    if (m_cardFocus == 2) {
        // The footer loop pill, the same action as L3.
        cycleRepeat();
        if (m_cb.onActivate) m_cb.onActivate();
        return;
    }
    if (m_cardFocus == 3) {
        // The header chip, the same action as ZL.
        downloadSelected();
        if (m_cb.onActivate) m_cb.onActivate();
        return;
    }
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

void YouTubeMusicScreen::downloadSelected() {
    if (!m_active) return;
    auto& i18n = nxui::I18n::instance();
    auto notice = [this](std::string text, float seconds) {
        m_notice = std::move(text);
        m_noticeTimer = seconds;
    };
    if (!m_downloadAvailable) {
        notice(i18n.tr("youtube.download_update",
                       "Update the Switube sysmodule from the SD package to download music."),
               7.f);
        return;
    }
    if (!m_connected) {
        notice(i18n.tr("youtube.service_offline",
                       "The music service is not running. Reinstall the Switube sysmodule."),
               6.f);
        return;
    }
    if (m_selected < 0 || m_selected >= static_cast<int>(m_rows.size())) {
        notice(i18n.tr("youtube.download_pick", "Select a song to download."), 5.f);
        return;
    }
    const Row& row = m_rows[static_cast<std::size_t>(m_selected)];
    if (row.searchRow || row.kind != SwitubeBrowseItemKind_Track) {
        notice(i18n.tr("youtube.download_pick", "Select a song to download."), 5.f);
        return;
    }
    if (row.downloaded) {
        notice(i18n.tr("youtube.download_saved", "Saved to Downloads: ") + row.name, 5.f);
        return;
    }
    // One save at a time: the sysmodule refuses the second request, so stop it
    // here with a clear line instead of a failed-state notice.
    const std::string activeTitle = boundedString(m_download.title,
                                                  sizeof(m_download.title));
    const bool busy = m_download.state == SwitubeIpcDownloadState_Queued ||
                      m_download.state == SwitubeIpcDownloadState_Downloading;
    if (busy && !activeTitle.empty() && row.name != activeTitle) {
        notice(i18n.tr("youtube.download_busy",
                       "A download is already running. Wait for it to finish."),
               5.f);
        return;
    }
    const std::uint64_t generation = row.generation;
    const std::uint32_t index = row.index;
    const std::uint32_t gen = m_connectGeneration;
    m_downloadRequestPending = true;
    switube_ipc::submit([generation, index]() {
        return switubeIpcDownloadTrack(generation, index);
    }, [this, gen](Result rc) {
        if (!m_active || gen != m_connectGeneration) return;
        m_downloadRequestPending = false;
        if (R_FAILED(rc)) {
            m_notice = serviceError(rc);
            m_noticeTimer = 6.f;
            m_downloadWatching = false;
            switube_status::setDownloadWatching(false);
            return;
        }
        // The request has reached the service: drop any older cached download
        // state so the next poll reports this save only.
        switube_status::invalidateDownload();
    });
    m_notice.clear();
    m_noticeTimer = 0.f;
    // Show the button in its busy state right away; the poller cache reports
    // the real progress from the sysmodule.
    m_download = {};
    m_download.struct_size = sizeof(m_download);
    m_download.abi_version = SWITUBE_IPC_DOWNLOAD_ABI_VERSION;
    m_download.state = SwitubeIpcDownloadState_Queued;
    m_downloadWatching = true;
    switube_status::setDownloadWatching(true);
}

void YouTubeMusicScreen::pollDownload() {
    // Only a running save needs live progress. The status poller reads the
    // download state together with its other calls, so the screen never adds
    // an IPC call on the render thread.
    const bool want = m_downloadAvailable && m_connected && m_downloadWatching;
    switube_status::setDownloadWatching(want);
    if (!want || m_downloadRequestPending) return;
    SwitubeIpcDownload status{};
    if (!switube_status::download(status)) return;
    if (status.struct_size != sizeof(status) ||
        status.abi_version != SWITUBE_IPC_DOWNLOAD_ABI_VERSION)
        return;
    const std::uint32_t previous = m_download.state;
    m_download = status;
    m_downloadWatching = status.state == SwitubeIpcDownloadState_Queued ||
                         status.state == SwitubeIpcDownloadState_Downloading;
    // The first poll only takes the current state: a download that finished
    // before the screen opened must not pop a notice.
    if (!m_downloadPolled) {
        m_downloadPolled = true;
        return;
    }
    if (status.state == previous) return;
    const std::string title = boundedString(status.title, sizeof(status.title));
    if (status.state == SwitubeIpcDownloadState_Error &&
        (previous == SwitubeIpcDownloadState_Downloading ||
         previous == SwitubeIpcDownloadState_Queued)) {
        // The error can be a refused second request while another song still
        // saves. Keep the Error state so the download button is free again,
        // and read once more: a real save reports Downloading on that poll.
        m_downloadWatching = true;
    }
    if (status.state == SwitubeIpcDownloadState_Ready) {
        m_notice = nxui::I18n::instance().tr("youtube.download_saved",
                                            "Saved to Downloads: ") + title;
        m_noticeTimer = 6.f;
        markDownloaded(title);
    } else if (status.state == SwitubeIpcDownloadState_Error) {
        const std::string message = boundedString(status.message, sizeof(status.message));
        m_notice = message.empty()
            ? nxui::I18n::instance().tr("youtube.download_failed",
                                        "Download failed. Check the connection.")
            : message;
        m_noticeTimer = 8.f;
    }
}

void YouTubeMusicScreen::markDownloaded(const std::string& title) {
    if (title.empty()) return;
    // The Downloads library is read again on the next visit (Y), so the saved
    // song shows up there as well. The IPC title holds 63 bytes, so a long
    // title is compared as a prefix of the row.
    for (auto& row : m_rows) {
        if (row.kind != SwitubeBrowseItemKind_Track) continue;
        if (row.name == title ||
            (title.size() >= 60 && row.name.rfind(title, 0) == 0))
            row.downloaded = true;
    }
}

void YouTubeMusicScreen::cycleRepeat() {
    if (!m_active) return;
    auto& i18n = nxui::I18n::instance();
    if (!m_connected) {
        m_notice = i18n.tr("youtube.service_offline",
                           "The music service is not running. Reinstall the Switube sysmodule.");
        m_noticeTimer = 6.f;
        return;
    }
    // Off -> all -> one -> off, the same order as the Switube overlay.
    const SwitubeRepeatMode next =
        (m_status.flags & SwitubeStatusFlag_RepeatAll) != 0 ? SwitubeRepeatMode_One
        : (m_status.flags & SwitubeStatusFlag_RepeatOne) != 0 ? SwitubeRepeatMode_Off
                                                             : SwitubeRepeatMode_All;
    const std::uint32_t gen = m_connectGeneration;
    switube_ipc::submit([next]() { return switubeIpcSetRepeatMode(next); },
        [this, gen](Result rc) {
            if (!m_active || gen != m_connectGeneration) return;
            if (R_FAILED(rc)) {
                m_notice = serviceError(rc);
                m_noticeTimer = 6.f;
            }
        });
    m_status.flags &= ~(SwitubeStatusFlag_RepeatAll | SwitubeStatusFlag_RepeatOne);
    if (next == SwitubeRepeatMode_All)
        m_status.flags |= SwitubeStatusFlag_RepeatAll;
    else if (next == SwitubeRepeatMode_One)
        m_status.flags |= SwitubeStatusFlag_RepeatOne;
    m_notice = i18n.tr(next == SwitubeRepeatMode_One ? "youtube.loop_one"
                          : next == SwitubeRepeatMode_All ? "youtube.loop_all"
                                                          : "youtube.loop_off",
                       next == SwitubeRepeatMode_One ? "Loop one"
                          : next == SwitubeRepeatMode_All ? "Loop all"
                                                          : "Loop off");
    m_noticeTimer = 3.f;
}

bool YouTubeMusicScreen::pageIsPlaylist() const {
    return m_pageIsPlaylist && !m_pageKey.empty();
}

std::string YouTubeMusicScreen::trackKey(const Row& row) const {
    return row.name + '\x1f' + row.subtitle;
}

void YouTubeMusicScreen::loadPlaylistEdits() {
    readPlaylistFile(m_playlistNames, m_playlistOrders, m_playlistSongs,
                     &m_playlistLoops);
}

void YouTubeMusicScreen::savePlaylistEdits() const {
    writePlaylistFile(m_playlistNames, m_playlistOrders, m_playlistSongs,
                      &m_playlistLoops);
}

std::vector<YouTubeMusicScreen::PlaylistEditInfo>
YouTubeMusicScreen::savedPlaylistEdits() {
    PlaylistNames names;
    PlaylistOrders orders;
    PlaylistSongs songs;
    readPlaylistFile(names, orders, songs);
    std::vector<PlaylistEditInfo> out;
    for (const auto& entry : orders) {
        PlaylistEditInfo info;
        info.key = entry.first;
        const auto name = names.find(entry.first);
        if (name != names.end()) info.name = name->second;
        info.trackCount = static_cast<int>(entry.second.size());
        const auto picked = songs.find(entry.first);
        if (picked != songs.end())
            info.songCount = static_cast<int>(picked->second.size());
        out.push_back(std::move(info));
    }
    // A saved name without a saved order is still worth showing.
    for (const auto& entry : names) {
        if (orders.count(entry.first)) continue;
        PlaylistEditInfo info;
        info.key = entry.first;
        info.name = entry.second;
        const auto picked = songs.find(entry.first);
        if (picked != songs.end())
            info.songCount = static_cast<int>(picked->second.size());
        out.push_back(std::move(info));
    }
    // A playlist that only holds songs (no rename, no order) still exists.
    for (const auto& entry : songs) {
        if (orders.count(entry.first) || names.count(entry.first)) continue;
        PlaylistEditInfo info;
        info.key = entry.first;
        info.songCount = static_cast<int>(entry.second.size());
        out.push_back(std::move(info));
    }
    std::sort(out.begin(), out.end(), [](const PlaylistEditInfo& a,
                                         const PlaylistEditInfo& b) {
        return a.key < b.key;
    });
    return out;
}

bool YouTubeMusicScreen::renameSavedPlaylist(const std::string& key,
                                             const std::string& name) {
    if (key.empty()) return false;
    PlaylistNames names;
    PlaylistOrders orders;
    PlaylistSongs songs;
    readPlaylistFile(names, orders, songs);
    if (name.empty())
        names.erase(key);
    else
        names[key] = name;
    return writePlaylistFile(names, orders, songs);
}

bool YouTubeMusicScreen::createSavedPlaylist(const std::string& name) {
    std::string clean = name;
    while (!clean.empty() && (clean.front() == ' ' || clean.front() == '\t'))
        clean.erase(clean.begin());
    while (!clean.empty() && (clean.back() == ' ' || clean.back() == '\t'))
        clean.pop_back();
    if (clean.empty()) return false;
    PlaylistNames names;
    PlaylistOrders orders;
    PlaylistSongs songs;
    readPlaylistFile(names, orders, songs);
    // A picker-created playlist has no YouTube page, so its key is local and
    // can never collide with a page title from the service.
    std::string key;
    for (int n = 1; n < 1000; ++n) {
        key = "local-" + std::to_string(n);
        if (!names.count(key) && !orders.count(key) && !songs.count(key)) break;
        key.clear();
    }
    if (key.empty()) return false;
    const auto same = std::find_if(names.begin(), names.end(),
                                   [&clean](const auto& entry) {
                                       return entry.second == clean;
                                   });
    if (same != names.end()) return false;
    names[key] = clean;
    return writePlaylistFile(names, orders, songs);
}

bool YouTubeMusicScreen::resetSavedPlaylist(const std::string& key) {
    if (key.empty()) return false;
    PlaylistNames names;
    PlaylistOrders orders;
    PlaylistSongs songs;
    readPlaylistFile(names, orders, songs);
    names.erase(key);
    orders.erase(key);
    songs.erase(key);
    return writePlaylistFile(names, orders, songs);
}

void YouTubeMusicScreen::applySavedLayout(std::vector<Row>& rows) {
    const auto order = m_playlistOrders.find(m_pageKey);
    if (order == m_playlistOrders.end() || order->second.empty()) return;
    // Keep the page's own slots: only track rows move, and sections and the
    // search row keep their places.
    std::vector<std::size_t> slots;
    std::vector<Row> pool;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].kind != SwitubeBrowseItemKind_Track || rows[i].searchRow) continue;
        slots.push_back(i);
        pool.push_back(rows[i]);
    }
    if (pool.empty()) return;
    std::vector<Row> ordered;
    ordered.reserve(pool.size());
    std::vector<bool> used(pool.size(), false);
    for (const auto& key : order->second) {
        for (std::size_t i = 0; i < pool.size(); ++i) {
            if (used[i] || trackKey(pool[i]) != key) continue;
            used[i] = true;
            ordered.push_back(pool[i]);
            break;
        }
    }
    for (std::size_t i = 0; i < pool.size(); ++i) {
        if (!used[i]) ordered.push_back(pool[i]);
    }
    for (std::size_t i = 0; i < slots.size() && i < ordered.size(); ++i)
        rows[slots[i]] = ordered[i];
}

void YouTubeMusicScreen::togglePlaylistTools() {
    auto& i18n = nxui::I18n::instance();
    if (!m_playlistToolsEnabled) {
        m_notice = i18n.tr("youtube.playlist_tools_off",
                           "Playlist tools are off in Settings");
        m_noticeTimer = 4.f;
        return;
    }
    if (!pageIsPlaylist()) {
        // R3 must never do nothing: away from a playlist page it opens the
        // playlist list, which is the same job from the other side.
        openPlaylistsPanel();
        return;
    }
    m_toolsOpen = !m_toolsOpen;
    m_toolIndex = 0;
    m_toolScroll = 0;
    if (m_toolsOpen && m_cb.onNavigate) m_cb.onNavigate();
}

void YouTubeMusicScreen::runPlaylistTool() {
    switch (m_toolIndex) {
        case 0:
            m_toolsOpen = false;
            renamePlaylist();
            break;
        case 1:
            moveSelectedTrack(-1);
            break;
        case 2:
            moveSelectedTrack(+1);
            break;
        case 3:
            // Keep the panel open: the picker returns to the same playlist.
            openDownloadPicker();
            break;
        case 4:
            // The picker opens over the page, so the tools panel steps aside.
            m_toolsOpen = false;
            openPlaylistChooser();
            break;
        case 5:
            playOpenPlaylist();
            break;
        case 6:
            togglePlaylistLoop();
            break;
        default:
            resetPlaylistEdits();
            break;
    }
}

void YouTubeMusicScreen::renamePlaylist() {
    auto& i18n = nxui::I18n::instance();
    if (!pageIsPlaylist()) {
        m_notice = i18n.tr("youtube.need_playlist", "Open a playlist first.");
        m_noticeTimer = 4.f;
        return;
    }
    if (!m_cb.onRenameRequested) {
        m_notice = i18n.tr("youtube.rename_unavailable",
                           "The menu cannot rename a playlist right now.");
        m_noticeTimer = 4.f;
        return;
    }
    const std::string key = m_pageKey;
    const std::string current = m_pageTitle.empty() ? key : m_pageTitle;
    m_cb.onRenameRequested(current, [this, key](const std::string& value) {
        if (!m_active) return;
        std::string name = value;
        while (!name.empty() && (name.front() == ' ' || name.front() == '\t'))
            name.erase(name.begin());
        while (!name.empty() && (name.back() == ' ' || name.back() == '\t'))
            name.pop_back();
        auto& text = nxui::I18n::instance();
        if (name.empty()) {
            m_playlistNames.erase(key);
            m_notice = text.tr("youtube.rename_cleared", "Playlist name cleared.");
        } else {
            m_playlistNames[key] = name;
            m_notice = text.tr("youtube.renamed", "Playlist renamed.");
        }
        savePlaylistEdits();
        if (key == m_pageKey) m_pageTitle = name.empty() ? key : name;
        m_noticeTimer = 4.f;
    });
}

void YouTubeMusicScreen::moveSelectedTrack(int dir) {
    auto& i18n = nxui::I18n::instance();
    if (!pageIsPlaylist()) {
        m_notice = i18n.tr("youtube.need_playlist", "Open a playlist first.");
        m_noticeTimer = 4.f;
        return;
    }
    if (m_selected < 0 || m_selected >= static_cast<int>(m_rows.size())) return;
    if (m_rows[static_cast<std::size_t>(m_selected)].searchRow ||
        m_rows[static_cast<std::size_t>(m_selected)].kind != SwitubeBrowseItemKind_Track) {
        m_notice = i18n.tr("youtube.move_pick", "Select a song to move.");
        m_noticeTimer = 4.f;
        return;
    }
    int target = m_selected + dir;
    while (target >= 0 && target < static_cast<int>(m_rows.size()) &&
           (m_rows[static_cast<std::size_t>(target)].searchRow ||
            m_rows[static_cast<std::size_t>(target)].kind != SwitubeBrowseItemKind_Track)) {
        target += dir;
    }
    if (target < 0 || target >= static_cast<int>(m_rows.size())) {
        m_notice = i18n.tr("youtube.move_edge",
                           "No song to move past in that direction.");
        m_noticeTimer = 4.f;
        return;
    }
    std::swap(m_rows[static_cast<std::size_t>(m_selected)],
              m_rows[static_cast<std::size_t>(target)]);
    m_selected = target;
    std::vector<std::string> order;
    for (const auto& row : m_rows) {
        if (row.searchRow || row.kind != SwitubeBrowseItemKind_Track) continue;
        order.push_back(trackKey(row));
    }
    m_playlistOrders[m_pageKey] = std::move(order);
    savePlaylistEdits();
    m_notice = i18n.tr("youtube.moved", "Song moved.");
    m_noticeTimer = 3.f;
}

void YouTubeMusicScreen::resetPlaylistEdits() {
    if (!pageIsPlaylist()) return;
    const std::string key = m_pageKey;
    m_playlistNames.erase(key);
    m_playlistOrders.erase(key);
    savePlaylistEdits();
    m_toolsOpen = false;
    m_notice = nxui::I18n::instance().tr(
        "youtube.playlist_reset", "Playlist changes cleared.");
    m_noticeTimer = 4.f;
    // Read the page again so the original YouTube order and name return now.
    if (m_connected && m_pageOpenValid)
        loadPage(SwitubeIpcCommand_BrowseOpen, m_pageOpenGeneration,
                 m_pageOpenIndex);
}

int YouTubeMusicScreen::toolRowCount() { return 8; }

nxui::Rect YouTubeMusicScreen::toolsCardRect(const nxui::Rect& panel) const {
    return modalCardRect(panel);
}

nxui::Rect YouTubeMusicScreen::toolsRowRect(const nxui::Rect& panel,
                                            int index) const {
    return modalRowRect(panel, index);
}

nxui::Rect YouTubeMusicScreen::downloadPickerRowRect(const nxui::Rect& panel,
                                                     int visible) const {
    return modalRowRect(panel, visible);
}

void YouTubeMusicScreen::openDownloadPicker() {
    auto& i18n = nxui::I18n::instance();
    if (!pageIsPlaylist()) {
        m_notice = i18n.tr("youtube.need_playlist", "Open a playlist first.");
        m_noticeTimer = 4.f;
        return;
    }
    // Settings can add a playlist while this screen is open, so take the file
    // again before the picker writes into it.
    loadPlaylistEdits();
    m_downloads = readDownloadedSongs();
    if (m_downloads.empty()) {
        m_notice = i18n.tr("youtube.downloads_empty",
                           "No downloaded songs yet. Press ZL on a song to download it.");
        m_noticeTimer = 6.f;
        return;
    }
    m_dlPickerOpen = true;
    m_dlIndex = 0;
    m_dlScroll = 0;
    if (m_cb.onNavigate) m_cb.onNavigate();
}

void YouTubeMusicScreen::closeDownloadPicker() {
    if (!m_dlPickerOpen) return;
    m_dlPickerOpen = false;
    if (m_cb.onNavigate) m_cb.onNavigate();
}

void YouTubeMusicScreen::downloadPickerMove(int dir) {
    if (m_downloads.empty()) return;
    constexpr int kVisible = kModalRows;
    const int count = static_cast<int>(m_downloads.size());
    m_dlIndex = std::clamp(m_dlIndex + dir, 0, count - 1);
    if (m_dlIndex < m_dlScroll) m_dlScroll = m_dlIndex;
    if (m_dlIndex >= m_dlScroll + kVisible)
        m_dlScroll = m_dlIndex - kVisible + 1;
    m_dlScroll = std::clamp(m_dlScroll, 0, std::max(0, count - kVisible));
    if (m_cb.onNavigate) m_cb.onNavigate();
}

void YouTubeMusicScreen::downloadPickerConfirm() {
    if (m_downloads.empty()) {
        closeDownloadPicker();
        return;
    }
    const int index = std::clamp(m_dlIndex, 0,
                                 static_cast<int>(m_downloads.size()) - 1);
    addDownloadedToPlaylist(m_downloads[static_cast<std::size_t>(index)]);
    if (m_cb.onActivate) m_cb.onActivate();
}

bool YouTubeMusicScreen::addDownloadedToPlaylist(const DownloadEntry& song) {
    auto& i18n = nxui::I18n::instance();
    if (!pageIsPlaylist()) {
        m_notice = i18n.tr("youtube.need_playlist", "Open a playlist first.");
        m_noticeTimer = 4.f;
        return false;
    }
    if (song.id.size() != 11) {
        m_notice = i18n.tr("youtube.add_bad_song",
                           "This song has no YouTube ID, so it cannot be added.");
        m_noticeTimer = 5.f;
        return false;
    }
    // Take the songs that are on the card first, so this add joins them.
    loadPlaylistEdits();
    auto& list = m_playlistSongs[m_pageKey];
    PlaylistSong entry;
    entry.title = song.title;
    entry.artist = song.artist;
    entry.id = song.id;
    const bool known = std::any_of(
        list.begin(), list.end(), [&entry](const PlaylistSong& saved) {
            return saved.id == entry.id ||
                   (saved.title == entry.title && saved.artist == entry.artist);
        });
    if (known) {
        std::string text = i18n.tr("youtube.added_already", "Already in %1");
        const auto marker = text.find("%1");
        if (marker != std::string::npos)
            text.replace(marker, 2, playlistLabel(m_pageKey));
        m_notice = text;
        m_noticeTimer = 4.f;
        return false;
    }
    if (list.size() >= 128) {
        m_notice = i18n.tr("youtube.add_full", "This playlist is full.");
        m_noticeTimer = 4.f;
        return false;
    }
    // Position: right after the song under the cursor, otherwise at the end.
    // The user picks the place by putting the cursor on a playlist row before
    // opening the picker.
    std::size_t insertAt = list.size();
    if (m_selected >= 0 && m_selected < static_cast<int>(m_rows.size())) {
        const Row& row = m_rows[static_cast<std::size_t>(m_selected)];
        if (!row.searchRow && row.kind == SwitubeBrowseItemKind_Track) {
            for (std::size_t i = 0; i < list.size(); ++i) {
                if (list[i].title == row.name && list[i].artist == row.subtitle) {
                    insertAt = i + 1;
                    break;
                }
            }
        }
    }
    list.insert(list.begin() + static_cast<std::ptrdiff_t>(insertAt), entry);
    savePlaylistEdits();
    m_notice = i18n.tr("youtube.added_download",
                       "Song added to the playlist.");
    m_noticeTimer = 4.f;
    m_dlPickerOpen = false;
    return true;
}

void YouTubeMusicScreen::playOpenPlaylist() {
    auto& i18n = nxui::I18n::instance();
    if (!pageIsPlaylist()) {
        m_notice = i18n.tr("youtube.need_playlist", "Open a playlist first.");
        m_noticeTimer = 4.f;
        return;
    }
    playSavedPlaylist(m_pageKey);
}

void YouTubeMusicScreen::playSavedPlaylist(const std::string& key) {
    auto& i18n = nxui::I18n::instance();
    if (!m_connected) {
        m_notice = i18n.tr(
            "youtube.service_offline",
            "The music service is not running. Reinstall the Switube sysmodule.");
        m_noticeTimer = 5.f;
        return;
    }
    loadPlaylistEdits();
    const std::string name = playlistLabel(key);
    std::vector<std::string> ids;
    const auto saved = m_playlistSongs.find(key);
    if (saved != m_playlistSongs.end()) {
        for (const auto& song : saved->second) {
            const std::string id = song.id.size() == 11
                ? song.id
                : downloadedIdFor(song.title, song.artist);
            if (id.size() == 11) ids.push_back(id);
        }
    }
    if (ids.empty()) {
        m_notice = i18n.tr(
            "youtube.playlist_no_downloads",
            "This playlist has no downloaded songs. Add songs from Downloads first.");
        m_noticeTimer = 7.f;
        return;
    }
    const auto loopIt = m_playlistLoops.find(key);
    const bool loop = loopIt != m_playlistLoops.end() && loopIt->second;
    if (!writeRunningPlaylist(name, loop, ids)) {
        m_notice = i18n.tr("youtube.playlist_write_failed",
                           "Could not save the playlist for playback.");
        m_noticeTimer = 6.f;
        return;
    }
    const std::uint32_t gen = m_connectGeneration;
    switube_ipc::submit([loop]() -> Result {
        const Result rc = switubeIpcPlayPlaylist();
        if (R_SUCCEEDED(rc))
            (void)switubeIpcSetRepeatMode(loop ? SwitubeRepeatMode_All
                                               : SwitubeRepeatMode_Off);
        return rc;
    }, [this, gen](Result rc) {
        if (!m_active || gen != m_connectGeneration) return;
        if (R_FAILED(rc)) {
            m_notice = nxui::I18n::instance().tr(
                "youtube.playlist_needs_update",
                "Playlist playback needs the updated Switube sysmodule from the SD package.");
            m_noticeTimer = 7.f;
        }
    });
    m_status.flags &= ~(SwitubeStatusFlag_RepeatAll | SwitubeStatusFlag_RepeatOne);
    if (loop) m_status.flags |= SwitubeStatusFlag_RepeatAll;
    m_runningName = name;
    m_runningLoop = loop;
    m_runningTimer = 0.f;
    m_notice = i18n.tr("youtube.playlist_started", "Playlist started");
    m_noticeTimer = 3.f;
}

void YouTubeMusicScreen::togglePlaylistLoop() {
    auto& i18n = nxui::I18n::instance();
    if (!pageIsPlaylist()) {
        m_notice = i18n.tr("youtube.need_playlist", "Open a playlist first.");
        m_noticeTimer = 4.f;
        return;
    }
    loadPlaylistEdits();
    const auto current = m_playlistLoops.find(m_pageKey);
    const bool loop = !(current != m_playlistLoops.end() && current->second);
    if (loop)
        m_playlistLoops[m_pageKey] = true;
    else
        m_playlistLoops.erase(m_pageKey);
    savePlaylistEdits();

    // Only a running playlist needs the live player to change with it.
    const std::string name = playlistLabel(m_pageKey);
    if (m_runningName == name) {
        std::vector<std::string> ids;
        const auto saved = m_playlistSongs.find(m_pageKey);
        if (saved != m_playlistSongs.end()) {
            for (const auto& song : saved->second) {
                if (song.id.size() == 11) ids.push_back(song.id);
            }
        }
        if (!ids.empty() && writeRunningPlaylist(name, loop, ids)) {
            const SwitubeRepeatMode mode = loop ? SwitubeRepeatMode_All
                                                : SwitubeRepeatMode_Off;
            if (m_connected)
                switube_ipc::submitVoid([mode]() { switubeIpcSetRepeatMode(mode); });
            m_runningLoop = loop;
            m_status.flags &=
                ~(SwitubeStatusFlag_RepeatAll | SwitubeStatusFlag_RepeatOne);
            if (loop) m_status.flags |= SwitubeStatusFlag_RepeatAll;
        }
    }
    m_notice = i18n.tr(loop ? "youtube.playlist_loop_on"
                            : "youtube.playlist_loop_off",
                       loop ? "Playlist loops" : "Playlist does not loop");
    m_noticeTimer = 3.f;
}

void YouTubeMusicScreen::refreshRunningPlaylist(float dt) {
    m_runningTimer += dt;
    if (m_runningTimer < 1.f) return;
    m_runningTimer = 0.f;
    std::string name;
    bool loop = false;
    if (!readRunningPlaylist(name, loop)) {
        m_runningName.clear();
        m_runningLoop = false;
        return;
    }
    m_runningName = std::move(name);
    m_runningLoop = loop;
}

YouTubeMusicScreen::Palette YouTubeMusicScreen::palette() const {
    Palette p;
    p.ink = m_theme ? m_theme->textPrimary : nxui::Color(1.f, 1.f, 1.f, 1.f);
    p.muted = m_theme ? m_theme->textSecondary
                      : nxui::Color(0.70f, 0.73f, 0.79f, 1.f);
    p.accent = m_theme ? m_theme->cursorNormal
                       : nxui::Color(0.95f, 0.32f, 0.36f, 1.f);
    p.surface = m_theme ? mixColor(m_theme->panelBase, m_theme->background, 0.24f)
                        : nxui::Color(0.055f, 0.060f, 0.075f, 1.f);
    p.line = m_theme ? withAlpha(m_theme->panelBorder, 0.55f)
                     : nxui::Color(1.f, 1.f, 1.f, 0.10f);
    p.card = withAlpha(m_theme ? m_theme->panelHighlight
                               : nxui::Color::white(), 0.055f);
    return p;
}

nxui::Rect YouTubeMusicScreen::headerBarRect(const nxui::Rect& panel) const {
    return {panel.x + 24.f, panel.y + 18.f, panel.width - 48.f, 54.f};
}

nxui::Rect YouTubeMusicScreen::searchStripRect(const nxui::Rect& panel) const {
    return {panel.x + 24.f, panel.y + 80.f, panel.width - 48.f, 38.f};
}

nxui::Rect YouTubeMusicScreen::footerBarRect(const nxui::Rect& panel) const {
    return {panel.x + 24.f, panel.y + panel.height - 48.f, panel.width - 48.f, 34.f};
}

nxui::Rect YouTubeMusicScreen::listAreaRect(const nxui::Rect& panel) const {
    // Eight rows: the gap under the list holds the notice pill, so a notice
    // never covers a song row.
    return {panel.x + 24.f, panel.y + 162.f, 664.f, kRowStep * 8.f};
}

nxui::Rect YouTubeMusicScreen::nowPlayingCardRect(const nxui::Rect& panel) const {
    const nxui::Rect list = listAreaRect(panel);
    const float x = list.right() + 20.f;
    const float top = panel.y + 126.f;
    const float bottom = footerBarRect(panel).y - 14.f;
    return {x, top, panel.right() - 24.f - x, bottom - top};
}

nxui::Rect YouTubeMusicScreen::modalCardRect(const nxui::Rect& panel) const {
    return {panel.x + (panel.width - 560.f) * 0.5f, panel.y + 118.f, 560.f, 420.f};
}

nxui::Rect YouTubeMusicScreen::modalRowRect(const nxui::Rect& panel,
                                            int visible) const {
    const nxui::Rect card = modalCardRect(panel);
    return {card.x + 16.f, card.y + 92.f + static_cast<float>(visible) * kModalRowStep,
            card.width - 32.f, kModalRowHeight};
}

void YouTubeMusicScreen::drawScrollTrack(nxui::Renderer& ren,
                                         const nxui::Rect& area, int total,
                                         int visible, int first) const {
    if (visible <= 0 || total <= visible) return;
    const Palette p = palette();
    const nxui::Rect rail{area.right() - 3.f, area.y + 6.f, 3.f, area.height - 12.f};
    ren.drawRoundedRect(rail, withAlpha(p.muted, 0.16f), 1.5f);
    const float frac = static_cast<float>(visible) / static_cast<float>(total);
    const float h = std::max(26.f, rail.height * frac);
    const int span = std::max(1, total - visible);
    const float t = static_cast<float>(std::clamp(first, 0, span)) /
                    static_cast<float>(span);
    ren.drawRoundedRect({rail.x, rail.y + (rail.height - h) * t, rail.width, h},
                        withAlpha(p.accent, 0.78f), 1.5f);
}

void YouTubeMusicScreen::drawStateBlock(nxui::Renderer& ren,
                                        const nxui::Rect& area,
                                        const std::string& title,
                                        const std::string& hint,
                                        const std::string& keyCap,
                                        const std::string& action,
                                        const nxui::Color& tint) const {
    const Palette p = palette();
    const float radius = switchu::ui::chrome::kRadiusCard;
    ren.drawRoundedRect(area, withAlpha(p.card, 0.75f), radius);
    ren.drawRoundedRectOutline(area, withAlpha(tint, 0.30f), radius, 1.f);

    const float cx = area.x + area.width * 0.5f;
    // A ring mark, one title, one hint line and the key cap with its action.
    const nxui::Vec2 mark{cx, area.y + 62.f};
    ren.drawCircle(mark, 22.f, withAlpha(tint, 0.28f), 40);
    ren.drawCircle(mark, 19.f, withAlpha(p.surface, 1.f), 40);
    ren.drawCircle(mark, 5.f, withAlpha(tint, 0.85f), 20);

    const std::string shownTitle = fitText(m_font, title, area.width - 48.f, 0.84f);
    const float titleW = m_font ? m_font->measure(shownTitle).x * 0.84f : 0.f;
    ren.drawText(shownTitle, {cx - titleW * 0.5f, area.y + 100.f}, m_font, p.ink,
                 0.84f);

    const std::string shownHint = fitText(m_smallFont, hint, area.width - 64.f, 0.66f);
    const float hintW = m_smallFont ? m_smallFont->measure(shownHint).x * 0.66f : 0.f;
    ren.drawText(shownHint, {cx - hintW * 0.5f, area.y + 132.f}, m_smallFont,
                 p.muted, 0.66f);

    if (!keyCap.empty() && !action.empty() && m_smallFont) {
        const float keyW = m_smallFont->measure(keyCap).x * 0.62f;
        const float actionW = m_smallFont->measure(action).x * 0.62f;
        const float total = keyW + 16.f + 8.f + actionW;
        const float x = cx - total * 0.5f;
        const float y = area.y + 162.f;
        ren.drawRoundedRect({x, y, keyW + 16.f, 20.f}, withAlpha(tint, 0.18f), 10.f);
        ren.drawText(keyCap, {x + 8.f, y + 3.f}, m_smallFont, tint, 0.62f);
        ren.drawText(action, {x + keyW + 24.f, y + 4.f}, m_smallFont, p.muted, 0.62f);
    }
}

void YouTubeMusicScreen::drawModalFrame(nxui::Renderer& ren,
                                        const nxui::Rect& card,
                                        const std::string& title,
                                        const std::string& subtitle,
                                        const std::string& hint) const {
    const Palette p = palette();
    const float radius = switchu::ui::chrome::kRadiusCard;
    ren.drawRect({0.f, 0.f, 1280.f, 720.f}, nxui::Color(0.f, 0.f, 0.f, 0.55f));
    ren.drawRoundedRect({card.x - 8.f, card.y + 10.f, card.width + 16.f, card.height},
                        nxui::Color(0.f, 0.f, 0.f, 0.32f), radius + 8.f);
    ren.drawRoundedRect(card, withAlpha(p.surface, 0.985f), radius);
    ren.drawRoundedRectOutline(card, withAlpha(p.accent, 0.34f), radius, 1.f);
    ren.drawText(fitText(m_font, title, card.width - 40.f, 0.86f),
                 {card.x + 20.f, card.y + 16.f}, m_font, p.ink, 0.86f);
    if (!subtitle.empty()) {
        ren.drawText(fitText(m_smallFont, subtitle, card.width - 40.f, 0.70f),
                     {card.x + 20.f, card.y + 50.f}, m_smallFont, p.muted, 0.70f);
    }
    ren.drawRect({card.x + 16.f, card.y + 80.f, card.width - 32.f, 1.f}, p.line);
    if (!hint.empty()) {
        ren.drawText(fitText(m_smallFont, hint, card.width - 40.f, 0.66f),
                     {card.x + 20.f, card.y + card.height - 30.f}, m_smallFont,
                     p.muted, 0.66f);
    }
}

void YouTubeMusicScreen::drawModalRow(nxui::Renderer& ren, const nxui::Rect& row,
                                      bool selected, const std::string& title,
                                      const std::string& subtitle,
                                      const std::string& trailing) const {
    const Palette p = palette();
    ren.drawRoundedRect(row, p.card, switchu::ui::chrome::kRadiusRow);
    if (selected) {
        // Identical selection language to the song list: tint, outline and the
        // 3 px accent bar on the left.
        ren.drawRoundedRect(row, withAlpha(p.accent, 0.16f),
                            switchu::ui::chrome::kRadiusRow);
        ren.drawRoundedRectOutline(row, withAlpha(p.accent, 0.58f),
                                   switchu::ui::chrome::kRadiusRow, 1.5f);
        ren.drawRoundedRect({row.x + 3.f, row.y + 8.f, 3.f, row.height - 16.f},
                            withAlpha(p.accent, 0.95f), 1.5f);
    }
    float trailingW = 0.f;
    if (!trailing.empty() && m_smallFont) {
        trailingW = m_smallFont->measure(trailing).x * 0.66f;
        ren.drawText(trailing, {row.right() - 10.f - trailingW, row.y + 9.f},
                     m_smallFont, selected ? p.ink : p.muted, 0.66f);
    }
    // The same two-line text rhythm and scales as a song row in the list, so a
    // panel row and a list row read as the same control.
    const float textW = std::max(40.f, row.width - 26.f - trailingW);
    const float titleY = subtitle.empty() ? row.y + 9.f : row.y + 3.f;
    ren.drawText(fitText(m_smallFont, title, textW, 0.78f),
                 {row.x + 14.f, titleY}, m_smallFont,
                 selected ? p.ink : withAlpha(p.ink, 0.92f), 0.78f);
    if (!subtitle.empty()) {
        ren.drawText(fitText(m_smallFont, subtitle, textW, 0.66f),
                     {row.x + 14.f, row.y + 21.f}, m_smallFont, p.muted, 0.66f);
    }
}

void YouTubeMusicScreen::drawNoticeLine(nxui::Renderer& ren,
                                        const nxui::Rect& panel) const {
    if (m_notice.empty() || m_noticeTimer <= 0.f) return;
    const Palette p = palette();
    const nxui::Rect footer = footerBarRect(panel);
    const nxui::Rect list = listAreaRect(panel);
    const float alpha = std::clamp(m_noticeTimer, 0.f, 1.f);
    const std::string text =
        fitText(m_smallFont, m_notice, list.width - 52.f, 0.70f);
    const float w = m_smallFont ? m_smallFont->measure(text).x * 0.70f : 0.f;
    // Centred under the song list, in the gap above the footer rail, so a
    // notice never covers a row or the player card.
    const nxui::Rect pill{list.x + (list.width - 12.f) * 0.5f - (w + 32.f) * 0.5f,
                          footer.y - 32.f, w + 32.f, 24.f};
    ren.drawRoundedRect(pill, withAlpha(p.surface, 0.92f * alpha),
                        pill.height * 0.5f);
    ren.drawRoundedRectOutline(pill, withAlpha(p.accent, 0.40f * alpha),
                               pill.height * 0.5f, 1.f);
    ren.drawText(text, {pill.x + 16.f, pill.y + 4.f}, m_smallFont,
                 withAlpha(p.accent, alpha), 0.70f);
}

void YouTubeMusicScreen::drawDownloadPicker(nxui::Renderer& ren,
                                           const nxui::Rect& panel) {
    auto& i18n = nxui::I18n::instance();
    const nxui::Rect card = chooserCardRect(panel);
    const std::string listName = m_pageTitle.empty() ? m_pageKey : m_pageTitle;
    drawModalFrame(ren, card,
                   i18n.tr("youtube.dl_picker_title", "Add downloaded song"),
                   listName,
                   i18n.tr("youtube.dl_picker_hint",
                           "A Add after the selected song   B Close   Tap a song"));

    const int total = static_cast<int>(m_downloads.size());
    m_dlScroll = std::clamp(m_dlScroll, 0, std::max(0, total - kModalRows));
    if (total == 0) {
        ren.drawText(i18n.tr("youtube.downloads_empty", "No downloaded songs yet."),
                     {card.x + 20.f, card.y + 110.f}, m_smallFont,
                     palette().muted, 0.76f);
        return;
    }
    for (int i = 0; i < kModalRows; ++i) {
        const int index = m_dlScroll + i;
        if (index < 0 || index >= total) break;
        const DownloadedSong& song = m_downloads[static_cast<std::size_t>(index)];
        drawModalRow(ren, modalRowRect(panel, i), index == m_dlIndex, song.title,
                     song.artist, std::string());
    }
    drawScrollTrack(ren,
                    {card.x + 16.f, card.y + 92.f, card.width - 32.f,
                     kModalRows * kModalRowStep},
                    total, kModalRows, m_dlScroll);
}

nxui::Rect YouTubeMusicScreen::playlistButtonRect(const nxui::Rect& panel) const {
    // One row of two equal touch buttons at the bottom of the player card.
    const nxui::Rect card = nowPlayingCardRect(panel);
    const float gap = 10.f;
    const float width = (card.width - 40.f - gap) * 0.5f;
    return {card.x + 20.f, card.y + card.height - 50.f, width, 34.f};
}

nxui::Rect YouTubeMusicScreen::loopPillRect(const nxui::Rect& panel) const {
    const nxui::Rect bar = footerBarRect(panel);
    const bool one = (m_status.flags & SwitubeStatusFlag_RepeatOne) != 0;
    const bool all = (m_status.flags & SwitubeStatusFlag_RepeatAll) != 0;
    const std::string label = nxui::I18n::instance().tr(
        one ? "youtube.loop_one" : all ? "youtube.loop_all" : "youtube.loop_off",
        one ? "Loop one" : all ? "Loop all" : "Loop off");
    const float w = m_smallFont ? m_smallFont->measure(label).x * 0.66f : 0.f;
    return {bar.x + 6.f, bar.y + 4.f, w + 64.f, bar.height - 8.f};
}

nxui::Rect YouTubeMusicScreen::headerPillRect(const nxui::Rect& panel) const {
    const nxui::Rect bar = headerBarRect(panel);
    // One width for every state, so the chip never jumps while a song saves.
    auto& i18n = nxui::I18n::instance();
    float w = 0.f;
    if (m_smallFont) {
        const std::string widest =
            i18n.tr("youtube.download", "Downloading") + " 100%";
        w = std::max(m_smallFont->measure(widest).x,
                     m_smallFont->measure(i18n.tr("youtube.downloaded",
                                                  "Downloaded")).x);
        w *= 0.66f;
    }
    // The width is the parts that are drawn: 32 px for the glyph and its gap,
    // the label, an 8 px gap, the "ZL" key cap and a 14 px right pad.
    const float keyW = m_smallFont ? m_smallFont->measure("ZL").x * 0.58f : 0.f;
    const float width = 32.f + w + 8.f + keyW + 14.f;
    return {bar.right() - 16.f - width, bar.y + 13.f, width, 28.f};
}

nxui::Rect YouTubeMusicScreen::chooserCardRect(const nxui::Rect& panel) const {
    return modalCardRect(panel);
}

nxui::Rect YouTubeMusicScreen::chooserRowRect(const nxui::Rect& panel,
                                              int visible) const {
    return modalRowRect(panel, visible);
}

std::string YouTubeMusicScreen::playlistLabel(const std::string& key) const {
    if (key == "__create__")
        return nxui::I18n::instance().tr("youtube.chooser_create",
                                        "New playlist...");
    const auto it = m_playlistNames.find(key);
    if (it != m_playlistNames.end() && !it->second.empty()) return it->second;
    return key;
}

void YouTubeMusicScreen::refreshChooserKeys() {
    m_chooserKeys.clear();
    auto add = [this](const std::string& key) {
        if (key.empty()) return;
        if (std::find(m_chooserKeys.begin(), m_chooserKeys.end(), key) !=
            m_chooserKeys.end())
            return;
        m_chooserKeys.push_back(key);
    };
    for (const auto& entry : m_playlistNames) add(entry.first);
    for (const auto& entry : m_playlistSongs) add(entry.first);
    for (const auto& entry : m_playlistOrders) add(entry.first);
    // Playlists the player listed this session, so the picker finds a playlist
    // the user opened or saw, even before any name was saved for it.
    for (const auto& key : m_seenPagePlaylists) add(key);
    if (m_pageIsPlaylist) add(m_pageKey);
    std::sort(m_chooserKeys.begin(), m_chooserKeys.end(),
              [this](const std::string& a, const std::string& b) {
                  return playlistLabel(a) < playlistLabel(b);
              });
}

bool YouTubeMusicScreen::currentSong(std::string& title,
                                     std::string& artist) const {
    title.clear();
    artist.clear();
    if ((m_status.flags & SwitubeStatusFlag_HasTrack) != 0) {
        title = boundedString(m_status.title, sizeof(m_status.title));
        artist = boundedString(m_status.artist, sizeof(m_status.artist));
    }
    if (!title.empty()) return true;
    // With nothing playing, the selected song row is the song to save.
    if (m_selected >= 0 && m_selected < static_cast<int>(m_rows.size())) {
        const Row& row = m_rows[static_cast<std::size_t>(m_selected)];
        if (!row.searchRow && row.kind == SwitubeBrowseItemKind_Track &&
            !row.name.empty()) {
            title = row.name;
            artist = row.subtitle;
            return true;
        }
    }
    return false;
}

void YouTubeMusicScreen::openPlaylistChooser() {
    // No service check here: a song row can be saved to a playlist even when
    // the player is stopped, which is the common first use.
    loadPlaylistEdits();
    refreshChooserKeys();
    // With no saved playlist the picker still opens and offers to create one,
    // so a song can always reach a playlist from this screen.
    if (m_chooserKeys.empty()) m_chooserKeys.push_back("__create__");
    m_chooserOpen = true;
    m_chooserIndex = 0;
    m_chooserScroll = 0;
    if (m_cb.onNavigate) m_cb.onNavigate();
}

void YouTubeMusicScreen::closePlaylistChooser() {
    if (!m_chooserOpen) return;
    m_chooserOpen = false;
    if (m_cb.onNavigate) m_cb.onNavigate();
}

void YouTubeMusicScreen::chooserMove(int dir) {
    if (m_chooserKeys.empty()) return;
    constexpr int kVisible = kModalRows;
    const int count = static_cast<int>(m_chooserKeys.size());
    m_chooserIndex = std::clamp(m_chooserIndex + dir, 0, count - 1);
    if (m_chooserIndex < m_chooserScroll) m_chooserScroll = m_chooserIndex;
    if (m_chooserIndex >= m_chooserScroll + kVisible)
        m_chooserScroll = m_chooserIndex - kVisible + 1;
    m_chooserScroll = std::clamp(m_chooserScroll, 0, std::max(0, count - kVisible));
    if (m_cb.onNavigate) m_cb.onNavigate();
}

void YouTubeMusicScreen::chooserConfirm() {
    if (m_chooserKeys.empty()) {
        closePlaylistChooser();
        return;
    }
    const int index = std::clamp(m_chooserIndex, 0,
                                 static_cast<int>(m_chooserKeys.size()) - 1);
    const std::string key = m_chooserKeys[static_cast<std::size_t>(index)];
    if (key == "__create__") {
        m_chooserOpen = false;
        if (m_cb.onRenameRequested) {
            m_cb.onRenameRequested(
                std::string(),
                [this](const std::string& name) {
                    if (!createSavedPlaylist(name)) {
                        m_notice = nxui::I18n::instance().tr(
                            "settings.youtube.create_failed",
                            "Type a name that is not used yet.");
                        m_noticeTimer = 5.f;
                        return;
                    }
                    loadPlaylistEdits();
                    // createSavedPlaylist picks a key; find it by its name.
                    for (const auto& entry : m_playlistNames) {
                        if (entry.second != name) continue;
                        addSongToPlaylist(entry.first);
                        break;
                    }
                });
        }
        if (m_cb.onActivate) m_cb.onActivate();
        return;
    }
    addSongToPlaylist(key);
    m_chooserOpen = false;
    if (m_cb.onActivate) m_cb.onActivate();
}

void YouTubeMusicScreen::addSongToPlaylist(const std::string& key) {
    auto& i18n = nxui::I18n::instance();
    std::string title;
    std::string artist;
    if (!currentSong(title, artist)) {
        m_notice = i18n.tr("youtube.add_no_song",
                           "Nothing playing. Pick a song first.");
        m_noticeTimer = 5.f;
        return;
    }
    // Take the songs that are on the card first, so this add joins them.
    loadPlaylistEdits();
    auto& list = m_playlistSongs[key];
    PlaylistSong song;
    song.title = title;
    song.artist = artist;
    // Take the YouTube ID from the downloads index, so a song saved while it
    // played can still be found and played from the playlist later.
    song.id = downloadedIdFor(title, artist);
    if (std::find(list.begin(), list.end(), song) != list.end()) {
        std::string text = i18n.tr("youtube.added_already", "Already in %1");
        const auto marker = text.find("%1");
        if (marker != std::string::npos)
            text.replace(marker, 2, playlistLabel(key));
        m_notice = text;
        m_noticeTimer = 4.f;
        return;
    }
    if (list.size() >= 128) {
        m_notice = i18n.tr("youtube.add_full", "This playlist is full.");
        m_noticeTimer = 4.f;
        return;
    }
    list.push_back(song);
    savePlaylistEdits();
    std::string text = i18n.tr("youtube.added", "Added to %1");
    const auto marker = text.find("%1");
    if (marker != std::string::npos)
        text.replace(marker, 2, playlistLabel(key));
    m_notice = text;
    m_noticeTimer = 4.f;
}

void YouTubeMusicScreen::drawPlaylistChooser(nxui::Renderer& ren,
                                             const nxui::Rect& panel) {
    auto& i18n = nxui::I18n::instance();
    const nxui::Rect card = chooserCardRect(panel);
    std::string songTitle;
    std::string songArtist;
    std::string subtitle;
    if (currentSong(songTitle, songArtist)) {
        subtitle = songTitle;
        if (!songArtist.empty()) subtitle += " \u00b7 " + songArtist;
    } else {
        subtitle = i18n.tr("youtube.add_no_song",
                           "Nothing playing. Pick a song first.");
    }
    drawModalFrame(ren, card, i18n.tr("youtube.chooser_title", "Add song to playlist"),
                   subtitle,
                   i18n.tr("youtube.chooser_hint",
                           "A Add   B Close   Tap a playlist"));

    const int total = static_cast<int>(m_chooserKeys.size());
    m_chooserScroll = std::clamp(m_chooserScroll, 0, std::max(0, total - kModalRows));
    for (int i = 0; i < kModalRows; ++i) {
        const int index = m_chooserScroll + i;
        if (index < 0 || index >= total) break;
        const std::string& key = m_chooserKeys[static_cast<std::size_t>(index)];
        int count = 0;
        const auto picked = m_playlistSongs.find(key);
        if (picked != m_playlistSongs.end())
            count = static_cast<int>(picked->second.size());
        std::string trailing = std::to_string(count);
        if (key != "__create__") {
            const auto loopIt = m_playlistLoops.find(key);
            if (loopIt != m_playlistLoops.end() && loopIt->second)
                trailing += i18n.tr("youtube.running_loop", " (loop)");
        }
        drawModalRow(ren, chooserRowRect(panel, i), index == m_chooserIndex,
                     playlistLabel(key), std::string(), trailing);
    }
    drawScrollTrack(ren,
                    {card.x + 16.f, card.y + 92.f, card.width - 32.f,
                     kModalRows * kModalRowStep},
                    total, kModalRows, m_chooserScroll);
}

nxui::Rect YouTubeMusicScreen::playlistsRowRect(const nxui::Rect& panel,
                                                int visible) const {
    return modalRowRect(panel, visible);
}

nxui::Rect YouTubeMusicScreen::playlistsButtonRect(const nxui::Rect& panel) const {
    const nxui::Rect add = playlistButtonRect(panel);
    return {add.right() + 10.f, add.y, add.width, add.height};
}

nxui::Rect YouTubeMusicScreen::transportButtonRect(const nxui::Rect& panel,
                                                   int index) const {
    // Three buttons on the same centre line: previous and next are small
    // circles, play/pause is the larger one in the middle.
    const nxui::Rect card = nowPlayingCardRect(panel);
    const float cx = card.x + card.width * 0.5f;
    const float cy = card.y + 326.f;
    if (index == 1) return {cx - 26.f, cy - 26.f, 52.f, 52.f};
    const float offset = index == 0 ? -62.f : 62.f;
    return {cx + offset - 19.f, cy - 19.f, 38.f, 38.f};
}

void YouTubeMusicScreen::openPlaylistsPanel() {
    auto& i18n = nxui::I18n::instance();
    loadPlaylistEdits();
    refreshChooserKeys();
    m_playlistsKeys.clear();
    for (const auto& key : m_chooserKeys)
        if (key != "__create__") m_playlistsKeys.push_back(key);
    if (m_playlistsKeys.empty()) {
        m_notice = i18n.tr(
            "youtube.playlists_empty",
            "No playlists yet. Use Add to playlist on a song first.");
        m_noticeTimer = 6.f;
        return;
    }
    m_playlistsOpen = true;
    m_playlistsIndex = 0;
    m_playlistsScroll = 0;
    if (m_cb.onNavigate) m_cb.onNavigate();
}

void YouTubeMusicScreen::closePlaylistsPanel() {
    if (!m_playlistsOpen) return;
    m_playlistsOpen = false;
    if (m_cb.onNavigate) m_cb.onNavigate();
}

void YouTubeMusicScreen::playlistsMove(int dir) {
    if (m_playlistsKeys.empty()) return;
    constexpr int kVisible = kModalRows;
    const int count = static_cast<int>(m_playlistsKeys.size());
    m_playlistsIndex = std::clamp(m_playlistsIndex + dir, 0, count - 1);
    if (m_playlistsIndex < m_playlistsScroll) m_playlistsScroll = m_playlistsIndex;
    if (m_playlistsIndex >= m_playlistsScroll + kVisible)
        m_playlistsScroll = m_playlistsIndex - kVisible + 1;
    m_playlistsScroll =
        std::clamp(m_playlistsScroll, 0, std::max(0, count - kVisible));
    if (m_cb.onNavigate) m_cb.onNavigate();
}

void YouTubeMusicScreen::playlistsConfirm() {
    if (m_playlistsKeys.empty()) {
        closePlaylistsPanel();
        return;
    }
    const int index = std::clamp(m_playlistsIndex, 0,
                                 static_cast<int>(m_playlistsKeys.size()) - 1);
    playSavedPlaylist(m_playlistsKeys[static_cast<std::size_t>(index)]);
    if (m_cb.onActivate) m_cb.onActivate();
}

void YouTubeMusicScreen::togglePlaylistLoopFor(const std::string& key) {
    if (key.empty()) return;
    auto& i18n = nxui::I18n::instance();
    loadPlaylistEdits();
    const auto current = m_playlistLoops.find(key);
    const bool loop = !(current != m_playlistLoops.end() && current->second);
    if (loop)
        m_playlistLoops[key] = true;
    else
        m_playlistLoops.erase(key);
    savePlaylistEdits();
    // Only the running playlist needs a new repeat mode in the service.
    if (m_runningName == playlistLabel(key)) {
        std::vector<std::string> ids;
        const auto saved = m_playlistSongs.find(key);
        if (saved != m_playlistSongs.end()) {
            for (const auto& song : saved->second) {
                const std::string id = song.id.size() == 11
                    ? song.id
                    : downloadedIdFor(song.title, song.artist);
                if (id.size() == 11) ids.push_back(id);
            }
        }
        if (!ids.empty()) writeRunningPlaylist(playlistLabel(key), loop, ids);
        if (m_connected) {
            const SwitubeRepeatMode mode = loop ? SwitubeRepeatMode_All
                                                : SwitubeRepeatMode_Off;
            switube_ipc::submitVoid([mode]() { switubeIpcSetRepeatMode(mode); });
        }
        m_status.flags &= ~(SwitubeStatusFlag_RepeatAll | SwitubeStatusFlag_RepeatOne);
        if (loop) m_status.flags |= SwitubeStatusFlag_RepeatAll;
        m_runningLoop = loop;
    }
    m_notice = loop ? i18n.tr("youtube.playlist_loop_on", "Playlist loop on")
                    : i18n.tr("youtube.playlist_loop_off", "Playlist loop off");
    m_noticeTimer = 3.f;
}

void YouTubeMusicScreen::drawPlaylistsPanel(nxui::Renderer& ren,
                                            const nxui::Rect& panel) {
    auto& i18n = nxui::I18n::instance();
    const nxui::Rect card = chooserCardRect(panel);
    std::string subtitle;
    if (!m_runningName.empty()) {
        subtitle = i18n.tr("youtube.playlists_running", "Running: %1");
        const auto marker = subtitle.find("%1");
        if (marker != std::string::npos) subtitle.replace(marker, 2, m_runningName);
        if (m_runningLoop) subtitle += i18n.tr("youtube.running_loop", " (loop)");
    } else {
        subtitle = i18n.tr("youtube.playlists_running_none", "No playlist running");
    }
    drawModalFrame(ren, card, i18n.tr("youtube.playlists_title", "Playlists"),
                   subtitle,
                   i18n.tr("youtube.playlists_hint",
                           "A Play   X Loop on/off   B Close   Tap a playlist"));

    const int total = static_cast<int>(m_playlistsKeys.size());
    m_playlistsScroll = std::clamp(m_playlistsScroll, 0,
                                   std::max(0, total - kModalRows));
    for (int i = 0; i < kModalRows; ++i) {
        const int index = m_playlistsScroll + i;
        if (index < 0 || index >= total) break;
        const std::string& key = m_playlistsKeys[static_cast<std::size_t>(index)];
        const auto loopIt = m_playlistLoops.find(key);
        const bool loopOn = loopIt != m_playlistLoops.end() && loopIt->second;
        int count = 0;
        const auto picked = m_playlistSongs.find(key);
        if (picked != m_playlistSongs.end())
            count = static_cast<int>(picked->second.size());
        std::string trailing = std::to_string(count);
        if (loopOn) trailing += i18n.tr("youtube.running_loop", " (loop)");
        const std::string name = playlistLabel(key);
        drawModalRow(ren, playlistsRowRect(panel, i), index == m_playlistsIndex,
                     name, m_runningName == name
                               ? i18n.tr("youtube.playlists_row_running", "Running now")
                               : std::string(),
                     trailing);
    }
    drawScrollTrack(ren,
                    {card.x + 16.f, card.y + 92.f, card.width - 32.f,
                     kModalRows * kModalRowStep},
                    total, kModalRows, m_playlistsScroll);
}

void YouTubeMusicScreen::handleTouch(nxui::Input& input) {
    if (!m_active) return;
    const nxui::Rect panel{64.f, 40.f, 1152.f, 640.f};
    if (input.touchDown()) {
        m_touchButtonDown = false;
        m_touchPlaylistsDown = false;
        m_touchRow = -1;
        m_touchTransport = -1;
        m_touchStartX = input.touchX();
        m_touchStartY = input.touchY();
        if (m_dlPickerOpen) {
            for (int i = 0; i < kModalRows; ++i) {
                const int index = m_dlScroll + i;
                if (index >= static_cast<int>(m_downloads.size())) break;
                if (downloadPickerRowRect(panel, i)
                        .expanded(3.f)
                        .contains(input.touchX(), input.touchY())) {
                    m_touchRow = index;
                    break;
                }
            }
        } else if (m_chooserOpen) {
            for (int i = 0; i < kModalRows; ++i) {
                const int index = m_chooserScroll + i;
                if (index >= static_cast<int>(m_chooserKeys.size())) break;
                if (chooserRowRect(panel, i)
                        .expanded(3.f)
                        .contains(input.touchX(), input.touchY())) {
                    m_touchRow = index;
                    break;
                }
            }
        } else if (m_playlistsOpen) {
            for (int i = 0; i < kModalRows; ++i) {
                const int index = m_playlistsScroll + i;
                if (index >= static_cast<int>(m_playlistsKeys.size())) break;
                if (playlistsRowRect(panel, i)
                        .expanded(3.f)
                        .contains(input.touchX(), input.touchY())) {
                    m_touchRow = index;
                    break;
                }
            }
        } else if (m_toolsOpen) {
            for (int i = 0; i < kModalRows; ++i) {
                const int index = m_toolScroll + i;
                if (index >= toolRowCount()) break;
                if (toolsRowRect(panel, i)
                        .expanded(3.f)
                        .contains(input.touchX(), input.touchY())) {
                    m_touchRow = index;
                    break;
                }
            }
        } else if (playlistsButtonRect(panel)
                       .expanded(6.f)
                       .contains(input.touchX(), input.touchY())) {
            m_touchPlaylistsDown = true;
        } else if (playlistButtonRect(panel)
                       .expanded(6.f)
                       .contains(input.touchX(), input.touchY())) {
            m_touchButtonDown = true;
        } else if (transportButtonRect(panel, 0)
                       .expanded(4.f)
                       .contains(input.touchX(), input.touchY())) {
            m_touchTransport = 0;
        } else if (transportButtonRect(panel, 1)
                       .expanded(4.f)
                       .contains(input.touchX(), input.touchY())) {
            m_touchTransport = 1;
        } else if (transportButtonRect(panel, 2)
                       .expanded(4.f)
                       .contains(input.touchX(), input.touchY())) {
            m_touchTransport = 2;
        } else {
            // Song rows: remember the row under the finger. A tap selects it,
            // a vertical drag scrolls, and nothing opens on one tap.
            const nxui::Rect list = listAreaRect(panel);
            if (list.contains(input.touchX(), input.touchY())) {
                constexpr float rowStep = kRowStep;
                const int line = static_cast<int>((input.touchY() - list.y) / rowStep);
                const int index = m_scroll + line;
                if (index >= 0 && index < static_cast<int>(m_rows.size()))
                    m_listTouchRow = index;
            }
        }
    }
    if (!input.touchUp()) return;
    const float dx = input.touchX() - m_touchStartX;
    const float dy = input.touchY() - m_touchStartY;
    const bool tap = dx * dx + dy * dy <= 400.f;
    // A tap only moves the cursor to the row under the finger. A tap on the row
    // that already has the cursor confirms it, so no timer is needed and touch
    // never jumps a step by itself.
    if (m_dlPickerOpen) {
        if (tap && m_touchRow >= 0) {
            const bool again = m_touchRow == m_dlIndex;
            m_dlIndex = m_touchRow;
            if (again) {
                downloadPickerConfirm();
            } else if (m_cb.onNavigate) {
                m_cb.onNavigate();
            }
        } else if (tap && !chooserCardRect(panel).contains(input.touchX(),
                                                           input.touchY())) {
            closeDownloadPicker();
        }
    } else if (m_chooserOpen) {
        if (tap && m_touchRow >= 0) {
            const bool again = m_touchRow == m_chooserIndex;
            m_chooserIndex = m_touchRow;
            if (again) {
                chooserConfirm();
            } else if (m_cb.onNavigate) {
                m_cb.onNavigate();
            }
        } else if (tap && !chooserCardRect(panel).contains(input.touchX(),
                                                           input.touchY())) {
            closePlaylistChooser();
        }
    } else if (m_playlistsOpen) {
        if (tap && m_touchRow >= 0) {
            const bool again = m_touchRow == m_playlistsIndex;
            m_playlistsIndex = m_touchRow;
            if (again) {
                playlistsConfirm();
            } else if (m_cb.onNavigate) {
                m_cb.onNavigate();
            }
        } else if (tap && !chooserCardRect(panel).contains(input.touchX(),
                                                           input.touchY())) {
            closePlaylistsPanel();
        }
    } else if (m_toolsOpen) {
        if (tap && m_touchRow >= 0) {
            const bool again = m_touchRow == m_toolIndex;
            m_toolIndex = m_touchRow;
            if (again) {
                runPlaylistTool();
            } else if (m_cb.onNavigate) {
                m_cb.onNavigate();
            }
        } else if (tap && !chooserCardRect(panel).contains(input.touchX(),
                                                           input.touchY())) {
            // Every panel closes on a tap outside its card.
            m_toolsOpen = false;
        }
    } else if (tap && m_touchTransport >= 0) {
        // Transport buttons on the player card: the same commands as L, + and R.
        if (m_connected) {
            if (m_touchTransport == 0) {
                switube_ipc::submitVoid([]() { switubeIpcPrevious(); });
            } else if (m_touchTransport == 1) {
                switube_ipc::submitVoid([]() { switubeIpcPlayPause(); });
            } else {
                switube_ipc::submitVoid([]() { switubeIpcNext(); });
            }
            if (m_cb.onActivate) m_cb.onActivate();
        }
    } else if (m_listTouchRow >= 0 && std::fabs(dy) > 18.f) {
        // A vertical drag scrolls the list instead of selecting.
        constexpr float rowStep = kRowStep;
        const int count = static_cast<int>(m_rows.size());
        if (count > 0) {
            const int delta = static_cast<int>(std::lround(dy / rowStep));
            if (delta != 0) {
                m_selected = std::clamp(m_listTouchRow + delta, 0, count - 1);
                m_cardFocus = -1;
                if (m_cb.onNavigate) m_cb.onNavigate();
            }
        }
    } else if (tap && m_listTouchRow >= 0) {
        // One tap selects the row. A tap on the row that is already selected
        // opens it, so no second-tap timer is needed.
        m_cardFocus = -1;
        const bool again = m_listTouchRow == m_selected;
        m_selected = m_listTouchRow;
        if (again)
            activateRow();
        else if (m_cb.onNavigate)
            m_cb.onNavigate();
    } else if (tap &&
               (m_touchPlaylistsDown ||
                playlistsButtonRect(panel)
                    .expanded(6.f)
                    .contains(input.touchX(), input.touchY()))) {
        openPlaylistsPanel();
    } else if (tap &&
               (m_touchButtonDown ||
                playlistButtonRect(panel)
                    .expanded(6.f)
                    .contains(input.touchX(), input.touchY()))) {
        openPlaylistChooser();
    }
    m_touchButtonDown = false;
    m_touchPlaylistsDown = false;
    m_touchRow = -1;
    m_touchTransport = -1;
    m_listTouchRow = -1;
}

void YouTubeMusicScreen::drawPlaylistTools(nxui::Renderer& ren,
                                           const nxui::Rect& panel) {
    auto& i18n = nxui::I18n::instance();
    const nxui::Rect card = toolsCardRect(panel);
    const std::string name = m_pageTitle.empty() ? m_pageKey : m_pageTitle;
    drawModalFrame(ren, card, i18n.tr("youtube.playlist_tools", "Playlist"),
                   name,
                   i18n.tr("youtube.tool_hint",
                           "A Apply   B Close   L/R Page   Tap a row"));

    const auto loopIt = m_playlistLoops.find(m_pageKey);
    const bool loopOn = loopIt != m_playlistLoops.end() && loopIt->second;
    const std::string labels[8] = {
        i18n.tr("youtube.tool_rename", "Rename playlist"),
        i18n.tr("youtube.tool_up", "Move song up"),
        i18n.tr("youtube.tool_down", "Move song down"),
        i18n.tr("youtube.tool_add_download", "Add downloaded song"),
        i18n.tr("youtube.tool_add_current", "Add current song to playlist"),
        i18n.tr("youtube.tool_play", "Play playlist"),
        i18n.tr("youtube.tool_loop", "Loop playlist") + (loopOn ? ": On" : ": Off"),
        i18n.tr("youtube.tool_reset", "Reset order and name"),
    };
    // Eight rows in the same seven-row window as the other panels: the list
    // scrolls instead of growing the card.
    const int total = toolRowCount();
    keepCursorVisible(m_toolIndex, m_toolScroll, total, kModalRows);
    for (int i = 0; i < kModalRows; ++i) {
        const int index = m_toolScroll + i;
        if (index < 0 || index >= total) break;
        drawModalRow(ren, toolsRowRect(panel, i), index == m_toolIndex,
                     labels[index], std::string(), std::string());
    }
    drawScrollTrack(ren,
                    {card.x + 16.f, card.y + 92.f, card.width - 32.f,
                     kModalRows * kModalRowStep},
                    total, kModalRows, m_toolScroll);
}

void YouTubeMusicScreen::goBack() {
    if (!m_active) return;
    if (m_dlPickerOpen) {
        closeDownloadPicker();
        return;
    }
    if (m_chooserOpen) {
        closePlaylistChooser();
        return;
    }
    if (m_playlistsOpen) {
        closePlaylistsPanel();
        return;
    }
    if (m_toolsOpen) {
        m_toolsOpen = false;
        return;
    }
    // B is the overlay's back-out control: it closes YouTube Music from any
    // page and any loading/error state. Internal page back navigation is not
    // exposed separately, so a failed child request can never trap the user.
    hide();
}

void YouTubeMusicScreen::refreshPage() {
    if (!m_connected) return;
    // The poller thread reads the page and its rows, so drawing never waits on
    // the service.
    SwitubeIpcBrowseHeader header{};
    std::vector<SwitubeIpcBrowseItem> items;
    if (!switube_status::page(header, items)) return;
    m_header = header;
    if (m_header.struct_size != sizeof(SwitubeIpcBrowseHeader) ||
        m_header.abi_version != SWITUBE_IPC_BROWSE_ABI_VERSION) {
        m_error = nxui::I18n::instance().tr(
            "youtube.bad_page", "Switube returned an incompatible library page.");
        return;
    }
    if (m_header.state == SwitubeBrowseState_Error) {
        const std::string message = boundedString(m_header.message,
                                                  sizeof(m_header.message));
        DebugLog::log("[yt] page error gen=%llu msg=%s",
                      static_cast<unsigned long long>(m_header.generation),
                      message.c_str());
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
    const bool changed = m_header.generation != m_pageGeneration ||
                         m_header.state != m_pageState;
    if (!changed || m_header.state != SwitubeBrowseState_Ready) {
        if (changed) {
            DebugLog::log("[yt] page state=%u gen=%llu",
                          static_cast<unsigned>(m_header.state),
                          static_cast<unsigned long long>(m_header.generation));
        }
        m_pageGeneration = m_header.generation;
        m_pageState = m_header.state;
        return;
    }

    m_pageOnline = (m_header.flags & SWITUBE_IPC_BROWSE_FLAG_ONLINE) != 0;
    m_pageSearch = (m_header.flags & SWITUBE_IPC_BROWSE_FLAG_SEARCH) != 0;
    m_online = m_pageOnline;

    std::vector<Row> rows;
    const std::uint32_t count = std::min<std::uint32_t>(m_header.item_count, 32u);
    if (items.size() < count) return;  // the cached page is one poll behind
    rows.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const SwitubeIpcBrowseItem& item = items[i];
        if (item.struct_size != sizeof(item) ||
            item.abi_version != SWITUBE_IPC_BROWSE_ABI_VERSION ||
            item.generation != m_header.generation) {
            m_error = nxui::I18n::instance().tr(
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
        row.downloaded = (item.flags & SWITUBE_IPC_BROWSE_FLAG_ITEM_DOWNLOADED) != 0;
        rows.push_back(std::move(row));
    }
    // Remember every playlist the player lists, so the picker finds it even
    // when the user never renamed it.
    for (const auto& row : rows) {
        if (row.kind != SwitubeBrowseItemKind_Playlist || row.name.empty()) continue;
        if (std::find(m_seenPagePlaylists.begin(), m_seenPagePlaylists.end(),
                      row.name) == m_seenPagePlaylists.end())
            m_seenPagePlaylists.push_back(row.name);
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
    // A page opened from a row is a playlist, an album or a group of songs.
    // Those pages can carry the user's own name and song order.
    const std::string rawTitle = boundedString(m_header.title,
                                               sizeof(m_header.title));
    m_pageIsPlaylist = m_lastCommand == SwitubeIpcCommand_BrowseOpen &&
                       !m_pageSearch && !rawTitle.empty();
    m_pageKey = m_pageIsPlaylist ? rawTitle : std::string();
    if (m_pageIsPlaylist) {
        const auto nameIt = m_playlistNames.find(m_pageKey);
        m_pageTitle = nameIt != m_playlistNames.end() ? nameIt->second : m_pageKey;
        m_pageOpenValid = true;
        m_pageOpenGeneration = m_lastGeneration;
        m_pageOpenIndex = m_lastIndex;
        // An open playlist becomes a saved playlist by name, so the picker can
        // offer it on every screen and the settings page can list it.
        if (m_playlistNames.find(m_pageKey) == m_playlistNames.end()) {
            m_playlistNames[m_pageKey] = m_pageTitle;
            savePlaylistEdits();
        }
        if (std::find(m_seenPagePlaylists.begin(), m_seenPagePlaylists.end(),
                      m_pageKey) == m_seenPagePlaylists.end())
            m_seenPagePlaylists.push_back(m_pageKey);
        applySavedLayout(rows);
    } else {
        m_pageTitle.clear();
        m_toolsOpen = false;
        m_pageOpenValid = false;
    }
    m_rows = std::move(rows);
    // A new page means a new song list; the pickers belong to the old one.
    m_chooserOpen = false;
    m_playlistsOpen = false;
    m_dlPickerOpen = false;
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
    // On the Downloads page the first item is "Shuffle all". Start on the first
    // real song instead, so A plays the song under the cursor and not a
    // shuffled library.
    if (m_selected == 1 && m_rows.size() > 2 &&
        isShuffleAllRow(m_rows[1].name, m_rows[1].kind))
        m_selected = 2;
    m_scroll = std::clamp(m_scroll, 0, std::max(0, static_cast<int>(m_rows.size()) - 11));
    // A new page starts where it belongs; only in-page moves animate.
    m_scrollAnim = static_cast<float>(m_scroll);
    m_error.clear();
    m_loadingTimer = 0.f;
    m_loadingTimedOut = false;
    DebugLog::log("[yt] page ready rows=%u online=%d",
                  static_cast<unsigned>(m_rows.size()), m_pageOnline ? 1 : 0);
}

void YouTubeMusicScreen::poll() {
    if (!m_connected) return;
    // The poller thread owns the periodic reads. Asking the service here would
    // stall the menu whenever the service is slow, busy or stopped.
    SwitubeIpcStatus fresh{};
    if (!switube_status::status(fresh)) {
        // The service stopped answering. Drop the session so update() can
        // reconnect instead of showing the last song forever.
        if (m_statusSeen) {
            m_statusSeen = false;
            ++m_connectGeneration;
            m_connectPending = false;
            switube_ipc::closeSession();
            m_connected = false;
        }
        return;
    }
    m_statusSeen = true;
    m_status = fresh;
    // Report each new song once. The menu keeps it for the boot resume.
    if ((m_status.flags & SwitubeStatusFlag_HasTrack) != 0) {
        const std::string seen = boundedString(m_status.title, sizeof(m_status.title));
        if (!seen.empty() && seen != m_lastSeenTitle) {
            const bool firstRead = m_lastSeenTitle.empty();
            m_lastSeenTitle = seen;
            if (m_cb.onTrackSeen)
                m_cb.onTrackSeen(seen, boundedString(m_status.artist,
                                                     sizeof(m_status.artist)));
            // The first read of an open is the song that already played. Only a
            // later change is a new song, so the card never repeats on open.
            if (!firstRead && m_cb.onTrackChanged)
                m_cb.onTrackChanged(seen, boundedString(m_status.artist,
                                                        sizeof(m_status.artist)));
        }
    }
    if (m_status.struct_size != sizeof(SwitubeIpcStatus) ||
        m_status.abi_version != SWITUBE_IPC_STATUS_ABI_VERSION) {
        m_error = nxui::I18n::instance().tr(
            "youtube.bad_status", "Switube returned an incompatible player status.");
        return;
    }
    if (m_status.playback_state == SwitubePlaybackState_Error &&
        m_lastPlaybackState != SwitubePlaybackState_Error) {
        m_notice = nxui::I18n::instance().tr(
            "youtube.play_error_hint",
            "This song could not play. Press + to try it again.");
        m_noticeTimer = 8.f;
    }
    m_lastPlaybackState = m_status.playback_state;
    refreshPage();
    pollDownload();
}

void YouTubeMusicScreen::update(float dt) {
    if (!m_active) return;
    if (m_noticeTimer > 0.f) m_noticeTimer = std::max(0.f, m_noticeTimer - dt);
    // The running playlist label reads the shared file about once a second, so
    // no frame ever waits on the SD card.
    refreshRunningPlaylist(dt);
    m_spinner += dt * 5.f;
    // Eased list scroll: the highlight glides to its row instead of jumping.
    m_scrollAnim += (static_cast<float>(m_scroll) - m_scrollAnim) *
                    std::min(1.f, dt * 9.f);
    m_pollTimer += dt;
    if (m_pollTimer >= 0.30f) {
        m_pollTimer = 0.f;
        poll();
    }
    if (!m_connected) {
        if (m_connectPending) {
            // A reply that never comes must not leave the screen on
            // "Loading..." forever. Drop this attempt after 5 seconds, show
            // the error, and wait for A to retry.
            m_connectTimer += dt;
            if (m_connectTimer >= 5.f) {
                m_connectTimer = 0.f;
                m_connectPending = false;
                m_connectStalled = true;
                ++m_connectGeneration;
                switube_ipc::closeSession();
                m_error = nxui::I18n::instance().tr(
                    "youtube.timeout",
                    "YouTube Music is taking too long to respond. Check the connection.");
                DebugLog::log("[yt] connect timed out");
            }
        }
        // A sysmodule can take a moment to register at boot. Check again
        // without ever blocking the menu's frame.
        m_retryTimer += dt;
        if (m_retryTimer >= 2.f && !m_connectStalled) {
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
        // A slow or unreachable YouTube must not hold the whole screen on
        // "Loading...". The sysmodule gives the online home fetch 15 s
        // (music_client.rs home_feed_quick), but the synchronous DNS lookup
        // in libcurl is not covered by that limit, so wait 20 s before
        // falling back to the local Downloads page; Y switches back online.
        if (!m_loadingTimedOut && m_online &&
            m_lastCommand == SwitubeIpcCommand_BrowseOnlineHome &&
            m_loadingTimer >= 20.f) {
            m_online = false;
            m_pageOnline = false;
            m_pageSearch = false;
            m_notice = nxui::I18n::instance().tr(
                "youtube.online_slow_fallback",
                "YouTube Music did not answer. Showing Downloads; press Y to try online again.");
            m_noticeTimer = 8.f;
            loadHomeForSource();
            DebugLog::log("[yt] online home slow: falling back to Downloads");
        }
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

// The download control lives in the header: one button, the key that presses
// it, a progress bar and the last result.
void YouTubeMusicScreen::drawDownloadButton(nxui::Renderer& ren,
                                            const nxui::Rect& panel) {
    const nxui::Color muted = m_theme ? m_theme->textSecondary
                                      : nxui::Color(0.7f, 0.72f, 0.78f, 1.f);
    const nxui::Color accent = m_theme ? m_theme->cursorNormal
                                       : nxui::Color(0.95f, 0.32f, 0.36f, 1.f);
    auto& i18n = nxui::I18n::instance();
    const std::string activeTitle = boundedString(m_download.title,
                                                  sizeof(m_download.title));
    const bool busy = m_download.state == SwitubeIpcDownloadState_Queued ||
                      m_download.state == SwitubeIpcDownloadState_Downloading;
    // The pill must describe the song under the cursor, not the last song that
    // finished saving.
    const Row* selected =
        (m_selected >= 0 && m_selected < static_cast<int>(m_rows.size()))
            ? &m_rows[static_cast<std::size_t>(m_selected)]
            : nullptr;
    const bool songSelected = selected && !selected->searchRow &&
                              selected->kind == SwitubeBrowseItemKind_Track;
    const bool rowDownloading = songSelected && busy && !selected->downloaded &&
                                !activeTitle.empty() && selected->name == activeTitle;
    const bool rowSaved = songSelected &&
                          (selected->downloaded ||
                           (!busy && m_download.state == SwitubeIpcDownloadState_Ready &&
                            !activeTitle.empty() && selected->name == activeTitle));

    std::string label;
    if (rowDownloading) {
        char text[64];
        std::snprintf(text, sizeof(text), "%s %u%%",
                      i18n.tr("youtube.downloading", "Downloading").c_str(),
                      static_cast<unsigned>(m_download.progress_permille / 10u));
        label = text;
    } else if (rowSaved) {
        label = i18n.tr("youtube.downloaded", "Downloaded");
    } else {
        label = i18n.tr("youtube.download", "Download");
    }

    const float scale = 0.66f;
    // The chip lives in the header bar, so the download state sits next to the
    // song list it talks about instead of floating over the rows. The rect is
    // shared with touch and the focus ring.
    const nxui::Rect button = headerPillRect(panel);
    const bool tinted = rowDownloading || rowSaved;
    const nxui::Color fill = !m_downloadAvailable
        ? withAlpha(muted, 0.12f)
        : (tinted ? withAlpha(accent, 0.18f) : withAlpha(accent, 0.94f));
    ren.drawRoundedRect(button, fill, button.height * 0.5f);
    ren.drawRoundedRectOutline(button,
                               withAlpha(m_downloadAvailable ? accent : muted,
                                         tinted ? 0.55f : 0.30f),
                               button.height * 0.5f, 1.f);
    if (m_cardFocus == 3)
        ren.drawRoundedRectOutline({button.x - 2.f, button.y - 2.f,
                                    button.width + 4.f, button.height + 4.f},
                                   accent, (button.height + 4.f) * 0.5f, 2.2f);
    const nxui::Color content = !m_downloadAvailable
        ? withAlpha(muted, 0.85f)
        : (tinted ? accent : inkOn(accent));
    drawDownloadGlyph(ren, {button.x + 12.f, button.y + 7.f, 14.f, 14.f}, content);
    ren.drawText(label, {button.x + 32.f, button.y + 6.f}, m_smallFont, content, scale);

    const std::string key = "ZL";
    const float keyW = m_smallFont ? m_smallFont->measure(key).x * 0.58f : 0.f;
    const nxui::Rect cap{button.right() - keyW - 14.f, button.y + 6.f,
                         keyW + 10.f, 16.f};
    ren.drawRoundedRect(cap, withAlpha(content, 0.16f), 5.f);
    ren.drawText(key, {cap.x + 5.f, cap.y + 1.f}, m_smallFont, content, 0.58f);

    if (rowDownloading) {
        const float progress = std::clamp(
            static_cast<float>(m_download.progress_permille) / 1000.f, 0.f, 1.f);
        ren.drawRoundedRect({button.x + 10.f, button.bottom() - 4.f,
                             (button.width - 20.f) * progress, 2.5f},
                            withAlpha(accent, 0.95f), 1.25f);
    }
}

void YouTubeMusicScreen::drawHeaderBar(nxui::Renderer& ren, const nxui::Rect& panel) {
    const Palette p = palette();
    auto& i18n = nxui::I18n::instance();
    const nxui::Rect bar = headerBarRect(panel);

    // Brand tile: a rounded accent square with the note mark, like an app icon.
    const nxui::Rect tile{bar.x, bar.y + 7.f, 40.f, 40.f};
    ren.drawRoundedRect({tile.x, tile.y + 3.f, tile.width, tile.height},
                        nxui::Color(0.f, 0.f, 0.f, 0.26f), 13.f);
    ren.drawRoundedRect(tile, p.accent, 13.f);
    ren.drawRoundedRect({tile.x + 2.f, tile.y + 2.f, tile.width - 4.f,
                         tile.height * 0.46f},
                        nxui::Color(1.f, 1.f, 1.f, 0.16f), 11.f);
    drawNote(ren, {tile.x + 10.f, tile.y + 9.f, 20.f, 22.f}, inkOn(p.accent));

    std::string state = i18n.tr("youtube.ready", "Ready");
    nxui::Color stateColor = p.accent;
    if (!m_connected) {
        state = i18n.tr("youtube.offline", "Service unavailable");
        stateColor = nxui::Color(1.f, 0.62f, 0.40f, 1.f);
    } else if (!m_error.empty()) {
        state = i18n.tr("youtube.error", "Error");
        stateColor = nxui::Color(1.f, 0.50f, 0.50f, 1.f);
    } else if (m_header.state == SwitubeBrowseState_Loading) {
        state = i18n.tr("youtube.loading", "Loading...");
        stateColor = p.muted;
    } else if (!m_pageOnline) {
        state = i18n.tr("youtube.downloads", "Downloads");
        stateColor = p.muted;
    }
    const std::string source = i18n.tr(
        m_pageOnline ? "youtube.online_subtitle" : "youtube.subtitle",
        m_pageOnline ? "YouTube Music online" : "Saved on this SD card");

    // The download chip keeps its width on the right; the title and the status
    // line stop short of it.
    const float textMax = bar.width - 54.f - 214.f;
    ren.drawText(fitText(m_font, "YouTube Music", textMax, 0.94f),
                 {bar.x + 54.f, bar.y + 4.f}, m_font, p.ink, 0.94f);
    ren.drawCircle({bar.x + 59.f, bar.y + 40.f}, 3.2f, stateColor, 16);
    ren.drawText(fitText(m_smallFont, source + "  \u00b7  " + state, textMax, 0.66f),
                 {bar.x + 69.f, bar.y + 32.f}, m_smallFont, p.muted, 0.66f);

    drawDownloadButton(ren, panel);
}

void YouTubeMusicScreen::drawSearchStrip(nxui::Renderer& ren,
                                         const nxui::Rect& panel) {
    const Palette p = palette();
    auto& i18n = nxui::I18n::instance();
    const nxui::Rect strip = searchStripRect(panel);
    // A quiet input well: it reads as a search field and never competes with
    // the song list below it.
    ren.drawRoundedRect(strip, withAlpha(p.ink, 0.045f), strip.height * 0.5f);
    ren.drawRoundedRectOutline(strip, withAlpha(p.muted, 0.22f),
                               strip.height * 0.5f, 1.f);

    // A magnifier drawn from shapes: the font carries no icon glyphs.
    const nxui::Vec2 c{strip.x + 22.f, strip.y + strip.height * 0.5f};
    ren.drawCircle(c, 6.6f, withAlpha(p.muted, 0.90f), 28);
    ren.drawCircle(c, 4.3f, withAlpha(p.surface, 1.f), 28);
    ren.drawLine({c.x + 4.4f, c.y + 4.4f}, {c.x + 9.2f, c.y + 9.2f},
                 withAlpha(p.muted, 0.90f), 2.f);

    const std::string text = m_query.empty()
        ? i18n.tr(m_pageOnline ? "youtube.online_search" : "youtube.search",
                  m_pageOnline ? "Search YouTube Music" : "Search saved music")
        : m_query;
    ren.drawText(fitText(m_smallFont, text, strip.width - 132.f, 0.70f),
                 {strip.x + 42.f, strip.y + 9.f}, m_smallFont,
                 m_query.empty() ? p.muted : p.ink, 0.70f);

    const std::string key = "X";
    const float kw = m_smallFont ? m_smallFont->measure(key).x * 0.62f : 0.f;
    const nxui::Rect cap{strip.right() - kw - 30.f, strip.y + 8.f, kw + 18.f, 22.f};
    ren.drawRoundedRect(cap, withAlpha(p.ink, 0.09f), 7.f);
    ren.drawRoundedRectOutline(cap, withAlpha(p.ink, 0.16f), 7.f, 1.f);
    ren.drawText(key, {cap.x + 9.f, cap.y + 3.f}, m_smallFont,
                 withAlpha(p.ink, 0.90f), 0.62f);
}

void YouTubeMusicScreen::drawPanel(nxui::Renderer& ren) {
    const nxui::Color ink = m_theme ? m_theme->textPrimary : nxui::Color(1.f, 1.f, 1.f, 1.f);
    const nxui::Color muted = m_theme ? m_theme->textSecondary : nxui::Color(0.7f, 0.72f, 0.78f, 1.f);
    const nxui::Color accent = m_theme ? m_theme->cursorNormal : nxui::Color(0.95f, 0.32f, 0.36f, 1.f);
    const nxui::Color surface = m_theme
        ? mixColor(m_theme->panelBase, m_theme->background, 0.24f)
        : nxui::Color(0.055f, 0.06f, 0.075f, 1.f);
    const nxui::Color panelLine = m_theme
        ? withAlpha(m_theme->panelBorder, 0.55f)
        : nxui::Color(1.f, 1.f, 1.f, 0.10f);
    const float radius = m_theme
        ? std::clamp(m_theme->panelCornerRadius, 16.f, 30.f)
        : switchu::ui::chrome::kRadiusPanel;

    ren.drawRect({0.f, 0.f, 1280.f, 720.f}, nxui::Color(0.f, 0.f, 0.f, 0.62f));
    // The menu's glass elevation: soft shadow, one body, a top sheen and the
    // theme rim. YouTube Music then reads as a HOME panel, not a second app.
    const nxui::Rect panel{64.f, 40.f, 1152.f, 640.f};
    ren.drawRoundedRect({panel.x - 8.f, panel.y + 12.f, panel.width + 16.f, panel.height},
                        nxui::Color(0.f, 0.f, 0.f, 0.24f), radius + 8.f);
    ren.drawRoundedRect(panel, withAlpha(surface, 0.96f), radius);
    if (m_theme) {
        ren.drawGradientRect({panel.x + 2.f, panel.y + 2.f, panel.width - 4.f, 130.f},
                             withAlpha(m_theme->panelHighlight, 0.08f),
                             nxui::Color(m_theme->panelHighlight.r,
                                         m_theme->panelHighlight.g,
                                         m_theme->panelHighlight.b, 0.f));
    }
    ren.drawRoundedRectOutline(panel, panelLine, radius, 1.f);

    // Header band, search field and the two content columns. All positions
    // come from the rect helpers, so touch targets match what is drawn.
    auto& i18n = nxui::I18n::instance();
    drawHeaderBar(ren, panel);
    drawSearchStrip(ren, panel);

    const nxui::Rect list = listAreaRect(panel);
    // Column heading: the page the player loaded, with its count on the right.
    const std::string pageTitle = !m_pageTitle.empty()
        ? m_pageTitle
        : (m_header.title[0]
               ? localizedSysText(boundedString(m_header.title, sizeof(m_header.title)))
               : i18n.tr("youtube.home", "Browse"));
    int itemCount = static_cast<int>(m_rows.size());
    if (itemCount > 0 && m_rows.front().searchRow) --itemCount;
    std::string countText;
    if (itemCount > 0) {
        countText = i18n.tr("youtube.item_count", "%1 songs");
        const auto marker = countText.find("%1");
        if (marker != std::string::npos)
            countText.replace(marker, 2, std::to_string(itemCount));
    }
    const float countW = m_smallFont ? m_smallFont->measure(countText).x * 0.66f : 0.f;
    ren.drawText(fitText(m_font, pageTitle, list.width - countW - 24.f, 0.86f),
                 {list.x + 2.f, panel.y + 124.f}, m_font, ink, 0.86f);
    if (!countText.empty()) {
        ren.drawText(countText, {list.right() - 14.f - countW, panel.y + 133.f},
                     m_smallFont, muted, 0.66f);
    }
    ren.drawRect({list.x, panel.y + 158.f, list.width - 12.f, 1.f},
                 withAlpha(panelLine, 0.55f));

    if (!m_error.empty()) {
        // The error uses the same centred block as an empty page, so both
        // states read the same way instead of two different cards.
        drawStateBlock(ren, {list.x, list.y, list.width, 246.f},
                       localizedSysText(m_error),
                       nxui::I18n::instance().tr(
                           (m_connected || m_connectStalled)
                               ? "youtube.online_error_hint"
                               : "youtube.error_hint",
                           (m_connected || m_connectStalled)
                               ? "Check the connection, or press Y for Downloads. Press A to retry."
                               : "Install the Switube sysmodule from the SD package. Press A to retry."),
                       "A", nxui::I18n::instance().tr("youtube.retry", "Retry"),
                       nxui::Color(0.95f, 0.42f, 0.42f, 1.f));
        drawHint(ren, panel);
        return;
    }

    if (m_header.state == SwitubeBrowseState_Loading || !m_connected) {
        // Three breathing dots, centred on the list band, like the loading
        // states elsewhere in the menu.
        const float cy = list.y + list.height * 0.42f;
        const int phase = static_cast<int>(m_spinner * 2.f) % 3;
        for (int i = 0; i < 3; ++i) {
            const float alpha = 0.25f + (i == phase ? 0.65f : 0.f);
            ren.drawCircle({list.x + list.width * 0.5f + (i - 1) * 26.f, cy},
                           6.f, withAlpha(accent, alpha), 24);
        }
        const std::string loadingLabel =
            nxui::I18n::instance().tr("youtube.loading", "Loading...");
        const float loadingW = m_smallFont
            ? m_smallFont->measure(loadingLabel).x * 0.80f : 0.f;
        ren.drawText(loadingLabel,
                     {list.x + list.width * 0.5f - loadingW * 0.5f, cy + 26.f},
                     m_smallFont, muted, 0.80f);
        drawHint(ren, panel);
        return;
    }

    drawRows(ren, list);
    drawNowPlaying(ren, panel);
    drawNoticeLine(ren, panel);
    drawHint(ren, panel);
    if (m_toolsOpen) drawPlaylistTools(ren, panel);
    if (m_playlistsOpen) drawPlaylistsPanel(ren, panel);
    if (m_chooserOpen) drawPlaylistChooser(ren, panel);
    if (m_dlPickerOpen) drawDownloadPicker(ren, panel);
}

void YouTubeMusicScreen::drawRows(nxui::Renderer& ren, const nxui::Rect& area) {
    const Palette p = palette();
    auto& i18n = nxui::I18n::instance();
    constexpr float rowStep = kRowStep;
    constexpr float cardH = kRowHeight;
    const int visible = std::max(1, static_cast<int>(area.height / rowStep));
    if (m_selected < m_scroll) m_scroll = m_selected;
    if (m_selected >= m_scroll + visible) m_scroll = m_selected - visible + 1;
    m_scroll = std::clamp(m_scroll, 0, std::max(0, static_cast<int>(m_rows.size()) - visible));

    if (m_rows.empty()) {
        drawStateBlock(ren, {area.x, area.y, area.width - 12.f, 246.f},
                       i18n.tr("youtube.empty_page", "No songs on this page"),
                       i18n.tr("youtube.empty_page_hint",
                               "Press X to search, or Y to switch between YouTube Music and Downloads."),
                       "X", i18n.tr("youtube.search_action", "Search"), p.accent);
        return;
    }

    // Song numbers follow the displayed order, so a reordered playlist reads
    // 1, 2, 3 from the top. The search row and the "Shuffle all" row carry no
    // number.
    std::vector<int> numbers(m_rows.size(), 0);
    int songNo = 0;
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        const Row& r = m_rows[i];
        if (r.searchRow || r.kind != SwitubeBrowseItemKind_Track) continue;
        if (isShuffleAllRow(r.name, r.kind)) continue;
        numbers[i] = ++songNo;
    }

    const bool hasTrack = (m_status.flags & SwitubeStatusFlag_HasTrack) != 0;
    const std::string playingTitle =
        hasTrack ? boundedString(m_status.title, sizeof(m_status.title)) : std::string();
    const bool moving = hasTrack &&
        m_status.playback_state == SwitubePlaybackState_Playing;
    const std::string downloadTitle =
        boundedString(m_download.title, sizeof(m_download.title));

    // The eased scroll offset: rows move by the distance the highlight still
    // has to travel, so a scroll reads as a slide instead of a cut.
    const float glide = (static_cast<float>(m_scroll) - m_scrollAnim) * rowStep;
    ren.pushClipRect(area);
    for (int i = 0; i < visible; ++i) {
        const int index = m_scroll + i;
        if (index < 0 || index >= static_cast<int>(m_rows.size())) break;
        const Row& row = m_rows[static_cast<std::size_t>(index)];
        const nxui::Rect line{area.x, area.y + static_cast<float>(i) * rowStep + glide,
                              area.width - 12.f, cardH};
        const bool selected = index == m_selected;

        if (row.kind == SwitubeBrowseItemKind_Section) {
            // A section heading, not a song: an accent dot and a quiet label.
            ren.drawCircle({line.x + 5.f, line.y + 16.f}, 2.6f,
                           withAlpha(p.accent, 0.90f), 12);
            ren.drawText(fitText(m_smallFont, localizedSysText(row.name),
                                 line.width - 20.f, 0.72f),
                         {line.x + 15.f, line.y + 4.f}, m_smallFont, p.accent, 0.72f);
            if (!row.subtitle.empty())
                ren.drawText(fitText(m_smallFont, localizedSysText(row.subtitle),
                                     line.width - 20.f, 0.64f),
                             {line.x + 15.f, line.y + 22.f}, m_smallFont, p.muted, 0.64f);
            continue;
        }

        if (row.searchRow) {
            // Search is a tool, not a song: it reads as a quiet chip above the
            // list.
            const nxui::Rect chip{line.x, line.y + 2.f, line.width, line.height - 4.f};
            ren.drawRoundedRect(chip, withAlpha(p.accent, 0.09f),
                                switchu::ui::chrome::kRadiusRow);
            ren.drawRoundedRectOutline(chip, withAlpha(p.accent, 0.28f),
                                       switchu::ui::chrome::kRadiusRow, 1.f);
            const nxui::Vec2 c{chip.x + 20.f, chip.y + chip.height * 0.5f};
            ren.drawCircle(c, 7.f, withAlpha(p.accent, 0.90f), 24);
            ren.drawCircle(c, 4.5f, withAlpha(p.surface, 1.f), 24);
            ren.drawLine({c.x + 4.f, c.y + 4.f}, {c.x + 9.f, c.y + 9.f},
                         withAlpha(p.accent, 0.90f), 2.f);
            ren.drawText(fitText(m_smallFont, row.name, chip.width - 120.f, 0.72f),
                         {chip.x + 38.f, chip.y + 10.f}, m_smallFont, p.accent, 0.72f);
            const std::string key = "X";
            const float kw = m_smallFont ? m_smallFont->measure(key).x * 0.62f : 0.f;
            const nxui::Rect cap{chip.right() - kw - 26.f, chip.y + 8.f, kw + 16.f, 18.f};
            ren.drawRoundedRect(cap, withAlpha(p.accent, 0.16f), 6.f);
            ren.drawText(key, {cap.x + 8.f, cap.y + 2.f}, m_smallFont, p.accent, 0.62f);
            continue;
        }

        const bool shuffleRow = isShuffleAllRow(row.name, row.kind);
        const bool playingRow = !playingTitle.empty() &&
            row.kind == SwitubeBrowseItemKind_Track &&
            (row.name == playingTitle ||
             (playingTitle.size() >= 60 && row.name.rfind(playingTitle, 0) == 0));

        // Rows sit directly on the panel; only the selected row and the row
        // that is playing carry a fill, so the list stays light and calm.
        if (playingRow && !selected)
            ren.drawRoundedRect(line, withAlpha(p.accent, 0.07f),
                                switchu::ui::chrome::kRadiusRow);
        if (selected) {
            ren.drawRoundedRect(line, withAlpha(p.accent, 0.15f),
                                switchu::ui::chrome::kRadiusRow);
            ren.drawRoundedRectOutline(line, withAlpha(p.accent, 0.55f),
                                       switchu::ui::chrome::kRadiusRow, 1.5f);
            ren.drawRoundedRect({line.x, line.y + 9.f, 3.f, line.height - 18.f},
                                withAlpha(p.accent, 0.95f), 1.5f);
        }

        // Leading mark: an equalizer for the playing song, a shuffle mark for
        // "Shuffle all", the song number otherwise.
        const nxui::Rect lead{line.x + 14.f, line.y + 9.f, 24.f, 24.f};
        if (playingRow) {
            drawEqualizerGlyph(ren, {lead.x + 6.f, lead.y + 5.f, 12.f, 14.f},
                               p.accent, m_spinner, moving);
        } else if (shuffleRow) {
            drawShuffleGlyph(ren, {lead.x + 4.f, lead.y + 5.f, 16.f, 14.f},
                             p.accent);
        } else if (numbers[static_cast<std::size_t>(index)] > 0) {
            const std::string no =
                std::to_string(numbers[static_cast<std::size_t>(index)]);
            const float noW = m_smallFont ? m_smallFont->measure(no).x * 0.66f : 0.f;
            ren.drawText(no, {lead.x + (24.f - noW) * 0.5f, line.y + 12.f},
                         m_smallFont, selected ? p.ink : p.muted, 0.66f);
        } else {
            drawNote(ren, {lead.x + 5.f, lead.y + 4.f, 15.f, 16.f},
                     withAlpha(p.muted, 0.85f));
        }

        const bool downloadingRow =
            (m_download.state == SwitubeIpcDownloadState_Queued ||
             m_download.state == SwitubeIpcDownloadState_Downloading) &&
            !row.downloaded && !downloadTitle.empty() && downloadTitle == row.name;
        std::string trailing = row.durationMs ? clockText(row.durationMs)
                                              : kindLabel(row.kind);
        if (shuffleRow) trailing.clear();
        if (downloadingRow) {
            char percent[16];
            std::snprintf(percent, sizeof(percent), "%u%%",
                          static_cast<unsigned>(m_download.progress_permille / 10u));
            trailing = percent;
        }
        const float trailingW = (!trailing.empty() && m_smallFont)
            ? m_smallFont->measure(trailing).x * 0.68f : 0.f;
        const std::string name = row.name.empty()
            ? nxui::I18n::instance().tr("youtube.untitled", "Untitled")
            : localizedSysText(row.name);
        const float nameMax = std::max(
            60.f, line.width - 52.f - 16.f - trailingW - 12.f -
                      (row.downloaded ? 24.f : 0.f));
        ren.drawText(fitText(m_font, name, nameMax, 0.78f),
                     {line.x + 52.f, line.y + 4.f}, m_font,
                     selected ? p.ink : (playingRow ? p.accent : withAlpha(p.ink, 0.92f)),
                     0.78f);
        if (!row.subtitle.empty())
            ren.drawText(fitText(m_smallFont, localizedSysText(row.subtitle), nameMax, 0.66f),
                         {line.x + 52.f, line.y + 24.f}, m_smallFont, p.muted, 0.66f);
        if (!trailing.empty()) {
            ren.drawText(trailing,
                         {line.x + line.width - 16.f - trailingW, line.y + 13.f},
                         m_smallFont,
                         (downloadingRow || playingRow) ? p.accent : p.muted, 0.68f);
        }
        if (row.downloaded) {
            // A small chip: this song is already on the SD card.
            const nxui::Rect chip{line.x + line.width - 16.f - trailingW - 30.f,
                                  line.y + 13.f, 24.f, 16.f};
            ren.drawRoundedRect(chip, withAlpha(p.accent, 0.18f), 5.f);
            ren.drawText("SD", {chip.x + 5.f, chip.y + 2.f}, m_smallFont,
                         withAlpha(p.accent, 0.95f), 0.56f);
        }
        if (downloadingRow) {
            const float progress = std::clamp(
                static_cast<float>(m_download.progress_permille) / 1000.f, 0.f, 1.f);
            ren.drawRoundedRect({line.x + 52.f, line.y + line.height - 4.f,
                                 (line.width - 68.f) * progress, 2.5f},
                                withAlpha(p.accent, 0.95f), 1.25f);
        }
    }
    ren.popClipRect();
    drawScrollTrack(ren, area, static_cast<int>(m_rows.size()), visible, m_scroll);
}

void YouTubeMusicScreen::drawNowPlaying(nxui::Renderer& ren, const nxui::Rect& panel) {
    const Palette p = palette();
    auto& i18n = nxui::I18n::instance();
    const nxui::Rect card = nowPlayingCardRect(panel);
    const float radius = switchu::ui::chrome::kRadiusCard;

    // The card is opaque so the cover art sits in a solid frame, and two soft
    // layers under it lift it off the page.
    const nxui::Color base = m_theme
        ? mixColor(m_theme->panelBase, m_theme->background, 0.30f)
        : nxui::Color(0.075f, 0.082f, 0.105f, 1.f);
    const nxui::Color highlight = m_theme ? m_theme->panelHighlight
                                          : nxui::Color(1.f, 1.f, 1.f, 1.f);
    const nxui::Color cardFill = mixColor(base, highlight, 0.045f);
    for (int i = 2; i >= 1; --i) {
        const float grow = 4.f * static_cast<float>(i);
        ren.drawRoundedRect({card.x - grow * 0.5f, card.y - grow * 0.5f + 3.f * i,
                             card.width + grow, card.height + grow},
                            nxui::Color(0.f, 0.f, 0.f, 0.07f * static_cast<float>(i)),
                            radius + grow * 0.5f);
    }
    ren.drawRoundedRect(card, cardFill, radius);
    ren.drawRoundedRectOutline(card, withAlpha(highlight, 0.16f), radius, 1.f);

    const bool active = (m_status.flags & SwitubeStatusFlag_HasTrack) != 0;
    const std::string title = active
        ? boundedString(m_status.title, sizeof(m_status.title))
        : i18n.tr("youtube.nothing", "Nothing playing");
    const std::string artist = active
        ? boundedString(m_status.artist, sizeof(m_status.artist))
        : i18n.tr("youtube.choose", "Pick a song or playlist to start listening.");
    const float cx = card.x + card.width * 0.5f;
    const float innerW = card.width - 44.f;

    // Card header: a quiet "Now playing" label on the left, the playback state
    // on the right.
    std::string state = i18n.tr("youtube.stopped", "Stopped");
    if (!m_connected) {
        state = i18n.tr("youtube.offline", "Service unavailable");
    } else {
        switch (m_status.playback_state) {
            case SwitubePlaybackState_Playing:
                state = i18n.tr("youtube.playing", "Playing");
                break;
            case SwitubePlaybackState_Paused:
                state = i18n.tr("youtube.paused", "Paused");
                break;
            case SwitubePlaybackState_Buffering:
                state = i18n.tr("youtube.buffering", "Buffering...");
                break;
            case SwitubePlaybackState_Error:
                state = i18n.tr("youtube.play_error", "Could not play");
                break;
            default:
                break;
        }
    }
    const bool playing = active &&
        m_status.playback_state == SwitubePlaybackState_Playing;
    ren.drawText(i18n.tr("youtube.now_playing", "Now playing"),
                 {card.x + 22.f, card.y + 14.f}, m_smallFont,
                 withAlpha(p.accent, 0.95f), 0.62f);
    const float stateW = m_smallFont ? m_smallFont->measure(state).x * 0.62f : 0.f;
    ren.drawText(state, {card.right() - 22.f - stateW, card.y + 14.f}, m_smallFont,
                 active ? p.muted : withAlpha(p.muted, 0.75f), 0.62f);
    // The status dot breathes while sound plays, so the card never looks frozen.
    const float dotR = playing
        ? 2.6f + 0.7f * (0.5f + 0.5f * std::sin(m_spinner * 0.9f))
        : 2.6f;
    ren.drawCircle({card.right() - 22.f - stateW - 10.f, card.y + 22.f}, dotR,
                   playing ? p.accent : (active ? p.muted : withAlpha(p.muted, 0.6f)), 16);

    // Cover art: a rounded square with a soft shadow. A saved cover image is
    // drawn in full; without one a tinted note tile keeps the card complete.
    const float artSize = 154.f;
    const nxui::Rect art{card.x + (card.width - artSize) * 0.5f, card.y + 40.f,
                         artSize, artSize};
    ren.drawRoundedRect({art.x, art.y + 6.f, art.width, art.height},
                        nxui::Color(0.f, 0.f, 0.f, 0.30f), 18.f);
    bool hasCover = false;
    if (active) {
        hasCover = loadDiscCover(ren, title, artist);
    } else if (!m_discTexKey.empty()) {
        // Nothing plays: drop the old cover so a later song starts clean.
        m_discTexKey.clear();
        m_discTex = nxui::Texture{};
    }
    if (hasCover) {
        ren.drawTextureRounded(&m_discTex, art, 16.f);
        ren.drawRoundedRectOutline(art, withAlpha(highlight, 0.14f), 16.f, 1.f);
    } else {
        const nxui::Color tint = active ? p.accent : p.muted;
        ren.drawRoundedRect(art, mixColor(cardFill, tint, active ? 0.26f : 0.10f), 16.f);
        ren.drawRoundedRect({art.x + 2.f, art.y + 2.f, art.width - 4.f,
                             art.height * 0.52f},
                            withAlpha(highlight, 0.07f), 14.f);
        ren.drawRoundedRectOutline(art, withAlpha(tint, 0.32f), 16.f, 1.f);
        const float note = artSize * 0.36f;
        drawNote(ren, {art.x + (artSize - note) * 0.5f,
                       art.y + (artSize - note * 1.08f) * 0.5f, note, note * 1.08f},
                 withAlpha(tint, active ? 0.92f : 0.62f));
    }

    // Title and artist, centred under the cover.
    const std::string shownTitle = fitText(m_font, title, innerW, 0.92f);
    const float titleW = m_font ? m_font->measure(shownTitle).x * 0.92f : 0.f;
    ren.drawText(shownTitle, {cx - titleW * 0.5f, card.y + 204.f}, m_font,
                 active ? p.ink : withAlpha(p.ink, 0.88f), 0.92f);
    const std::string shownArtist = fitText(m_smallFont, artist, innerW, 0.68f);
    const float artistW = m_smallFont ? m_smallFont->measure(shownArtist).x * 0.68f : 0.f;
    ren.drawText(shownArtist, {cx - artistW * 0.5f, card.y + 236.f}, m_smallFont,
                 p.muted, 0.68f);

    if (active) {
        const std::uint32_t duration = m_status.duration_ms;
        const std::uint32_t position =
            std::min(m_status.position_ms, duration ? duration : m_status.position_ms);
        const float progress =
            duration ? static_cast<float>(position) / static_cast<float>(duration) : 0.f;
        const nxui::Rect track{card.x + 24.f, card.y + 266.f, card.width - 48.f, 6.f};
        ren.drawRoundedRect(track, withAlpha(p.muted, 0.22f), 3.f);
        const float filled = track.width * std::clamp(progress, 0.f, 1.f);
        if (filled > 0.5f)
            ren.drawRoundedRect({track.x, track.y, filled, track.height}, p.accent, 3.f);
        // A round knob marks the exact position.
        ren.drawCircle({track.x + filled, track.y + track.height * 0.5f}, 5.5f,
                       p.ink, 20);
        ren.drawText(clockText(position), {track.x, card.y + 280.f}, m_smallFont,
                     p.muted, 0.62f);
        const std::string total = clockText(duration);
        const float totalW = m_smallFont ? m_smallFont->measure(total).x * 0.62f : 0.f;
        ren.drawText(total, {track.right() - totalW, card.y + 280.f}, m_smallFont,
                     p.muted, 0.62f);
    } else {
        const std::string hint = fitText(
            m_smallFont, i18n.tr("youtube.hint_play",
                                 "Press A on a song to start listening."),
            innerW, 0.66f);
        const float hintW = m_smallFont ? m_smallFont->measure(hint).x * 0.66f : 0.f;
        ren.drawText(hint, {cx - hintW * 0.5f, card.y + 274.f}, m_smallFont, p.muted,
                     0.66f);
    }

    // The playlist the menu and the overlay share, hidden when stopped.
    if (active && m_status.playback_state != SwitubePlaybackState_Stopped &&
        !m_runningName.empty()) {
        std::string line = i18n.tr("youtube.running_playlist", "Playlist: ") +
                           m_runningName;
        if (m_runningLoop)
            line += "  " + i18n.tr("youtube.running_loop", "(loop)");
        const std::string shown = fitText(m_smallFont, line, innerW - 24.f, 0.62f);
        const float lineW = m_smallFont ? m_smallFont->measure(shown).x * 0.62f : 0.f;
        const nxui::Rect chip{cx - (lineW + 28.f) * 0.5f, card.y + 362.f,
                              lineW + 28.f, 22.f};
        ren.drawRoundedRect(chip, withAlpha(p.accent, 0.13f), 11.f);
        ren.drawRoundedRectOutline(chip, withAlpha(p.accent, 0.34f), 11.f, 1.f);
        ren.drawText(shown, {chip.x + 14.f, chip.y + 4.f}, m_smallFont,
                     withAlpha(p.accent, 0.95f), 0.62f);
    }

    // Transport row: previous, a filled play/pause disc, next. The buttons are
    // also touch targets through transportButtonRect().
    for (int b = 0; b < 3; ++b) {
        const nxui::Rect rect = transportButtonRect(panel, b);
        const nxui::Vec2 c = rect.center();
        const bool hot = m_touchTransport == b;
        if (b == 1) {
            const nxui::Color fill = active
                ? withAlpha(p.accent, m_connected ? 0.96f : 0.45f)
                : withAlpha(p.muted, 0.22f);
            ren.drawCircle({c.x, c.y + 3.f}, 26.f, nxui::Color(0.f, 0.f, 0.f, 0.28f), 48);
            if (hot)
                ren.drawCircle(c, 30.f, withAlpha(p.accent, 0.90f), 48);
            ren.drawCircle(c, 26.f, fill, 48);
            const nxui::Color discInk = active ? inkOn(p.accent)
                                               : withAlpha(p.muted, 0.85f);
            if (active &&
                m_status.playback_state == SwitubePlaybackState_Playing) {
                // Pause: two rounded bars.
                ren.drawRoundedRect({c.x - 8.f, c.y - 9.f, 5.5f, 18.f}, discInk, 2.f);
                ren.drawRoundedRect({c.x + 2.5f, c.y - 9.f, 5.5f, 18.f}, discInk, 2.f);
            } else {
                // Play: a triangle nudged right so it looks centred.
                ren.drawTriangle({c.x - 5.f, c.y - 10.f}, {c.x - 5.f, c.y + 10.f},
                                 {c.x + 11.f, c.y}, discInk);
            }
            continue;
        }
        const float dir = b == 0 ? -1.f : 1.f;
        const nxui::Color ink = active ? p.ink : withAlpha(p.muted, 0.72f);
        ren.drawCircle({c.x, c.y + 2.f}, 19.f, nxui::Color(0.f, 0.f, 0.f, 0.22f), 40);
        if (hot)
            ren.drawCircle(c, 23.f, withAlpha(p.accent, 0.90f), 40);
        ren.drawCircle(c, 19.f, withAlpha(p.ink, active ? 0.10f : 0.05f), 40);
        // Skip glyph: a bar on the outer side and a triangle that points at it.
        ren.drawRoundedRect({c.x + dir * 8.f - 1.6f, c.y - 8.f, 3.2f, 16.f}, ink, 1.6f);
        ren.drawTriangle({c.x - dir * 6.f, c.y - 8.f}, {c.x - dir * 6.f, c.y + 8.f},
                         {c.x + dir * 5.f, c.y}, ink);
    }

    // Two equal touch buttons at the bottom of the card. Their rects are the
    // same functions the touch handler uses.
    const nxui::Rect buttons[2] = {playlistButtonRect(panel), playlistsButtonRect(panel)};
    const bool focuses[2] = {m_cardFocus == 0, m_cardFocus == 1};
    const bool hots[2] = {m_chooserOpen, m_playlistsOpen};
    const std::string labels[2] = {
        i18n.tr("youtube.add_playlist", "Add to playlist"),
        i18n.tr("youtube.playlists_button", "Playlists")};
    for (int i = 0; i < 2; ++i) {
        const nxui::Rect& b = buttons[i];
        const bool focus = focuses[i];
        const bool isHot = hots[i];
        const float rad = switchu::ui::chrome::kRadiusControl;
        ren.drawRoundedRect(b,
                            withAlpha(p.accent, focus ? 0.30f : (isHot ? 0.20f : 0.10f)),
                            rad);
        ren.drawRoundedRectOutline(
            b, withAlpha(p.accent, focus ? 1.f : (isHot ? 0.75f : 0.45f)), rad,
            focus ? 2.2f : 1.2f);
        const float keyPad = focus ? 24.f : 0.f;
        const std::string shown =
            fitText(m_smallFont, labels[i], b.width - 20.f - keyPad, 0.66f);
        const float w = m_smallFont ? m_smallFont->measure(shown).x * 0.66f : 0.f;
        const float textX = b.x + (b.width - w - keyPad) * 0.5f + keyPad;
        ren.drawText(shown, {textX, b.y + 9.f}, m_smallFont,
                     focus ? p.ink : withAlpha(p.accent, 0.95f), 0.66f);
        if (focus) {
            const nxui::Rect cap{textX - 24.f, b.y + (b.height - 18.f) * 0.5f,
                                 18.f, 18.f};
            ren.drawRoundedRect(cap, p.accent, 9.f);
            const std::string key = "A";
            const float kw = m_smallFont ? m_smallFont->measure(key).x * 0.58f : 0.f;
            ren.drawText(key, {cap.x + (cap.width - kw) * 0.5f, cap.y + 2.f},
                         m_smallFont, inkOn(p.accent), 0.58f);
        }
    }
}

bool YouTubeMusicScreen::loadDiscCover(nxui::Renderer& ren,
                                       const std::string& title,
                                       const std::string& artist) {
    // One lookup and one file read per song: the render thread must not touch
    // the SD card again while the same song plays.
    const std::string key = title + "\x1f" + artist;
    if (key == m_discTexKey) return m_discTex.valid();
    m_discTexKey = key;
    m_discTex = nxui::Texture{};
    if (title.empty()) return false;
    const std::string path = findCoverPath(title, artist);
    if (path.empty()) return false;
    return m_discTex.loadFromFile(ren.gpu(), ren, path.c_str(), 256);
}

void YouTubeMusicScreen::drawHint(nxui::Renderer& ren, const nxui::Rect& panel) {
    const Palette p = palette();
    auto& i18n = nxui::I18n::instance();

    // Bottom rail: the loop control sits on the left, the key hints on the
    // right.
    const nxui::Rect bar = footerBarRect(panel);
    ren.drawRoundedRect(bar, withAlpha(p.ink, 0.045f), bar.height * 0.5f);
    ren.drawRoundedRectOutline(bar, withAlpha(p.muted, 0.20f), bar.height * 0.5f, 1.f);

    const bool loopOne = (m_status.flags & SwitubeStatusFlag_RepeatOne) != 0;
    const bool loopAll = (m_status.flags & SwitubeStatusFlag_RepeatAll) != 0;
    const bool loopOn = loopOne || loopAll;
    const std::string loopLabel = i18n.tr(
        loopOne ? "youtube.loop_one" : loopAll ? "youtube.loop_all" : "youtube.loop_off",
        loopOne ? "Loop one" : loopAll ? "Loop all" : "Loop off");
    const float loopScale = 0.66f;
    const nxui::Rect loopPill = loopPillRect(panel);
    const bool loopFocus = m_cardFocus == 2;
    ren.drawRoundedRect(loopPill,
                        withAlpha(loopOn ? p.accent : p.muted, loopOn ? 0.20f : 0.10f),
                        loopPill.height * 0.5f);
    ren.drawRoundedRectOutline(loopPill, withAlpha(loopOn ? p.accent : p.muted, 0.45f),
                               loopPill.height * 0.5f, 1.f);
    if (loopFocus)
        ren.drawRoundedRectOutline({loopPill.x - 2.f, loopPill.y - 2.f,
                                    loopPill.width + 4.f, loopPill.height + 4.f},
                                   p.accent, (loopPill.height + 4.f) * 0.5f, 2.2f);
    drawLoopGlyph(ren, {loopPill.x + 9.f, loopPill.y + 8.f, 14.f, 14.f},
                  loopOn ? p.accent : p.muted);
    ren.drawText(loopLabel, {loopPill.x + 29.f, loopPill.y + 5.f}, m_smallFont,
                 loopOn ? p.accent : p.ink, loopScale);
    const std::string loopKey = loopFocus ? "A" : "L3";
    const float keyW = m_smallFont ? m_smallFont->measure(loopKey).x * 0.60f : 0.f;
    const nxui::Rect keyCap{loopPill.right() - keyW - 14.f, loopPill.y + 5.f,
                            keyW + 10.f, loopPill.height - 10.f};
    ren.drawRoundedRect(keyCap, withAlpha(p.ink, 0.10f), 5.f);
    ren.drawText(loopKey, {keyCap.x + 5.f, keyCap.y + 1.f}, m_smallFont,
                 withAlpha(p.ink, 0.85f), 0.60f);

    // The hints name the real keys, including the pad moves that reach the
    // list, the card buttons and the page jumps.
    const std::string hint = m_onlineAvailable
        ? (m_online
               ? i18n.tr("youtube.hint.online",
                         "A Play/Open   B Close   D-Pad Move   L/R Buttons   X Search   Y Downloads   ZL Save   ZR Queue   R3 Playlist   + Pause")
               : i18n.tr("youtube.hint.downloads",
                         "A Play/Open   B Close   D-Pad Move   L/R Buttons   X Search   Y Online   ZL Save   ZR Queue   R3 Playlist   + Pause"))
        : i18n.tr("youtube.hint.unavailable",
                  "A Play/Open   B Close   D-Pad Move   L/R Buttons   X Search   Y Home   ZL Save   ZR Queue   R3 Playlist   + Pause");
    const float hintScale = 0.64f;
    const float hintMax = std::max(80.f, bar.width - loopPill.width - 34.f);
    const std::string shown = fitText(m_smallFont, hint, hintMax, hintScale);
    const float hintW = m_smallFont ? m_smallFont->measure(shown).x * hintScale : 0.f;
    ren.drawText(shown, {bar.right() - 14.f - hintW, bar.y + 10.f},
                 m_smallFont, p.muted, hintScale);
}

void YouTubeMusicScreen::render(nxui::Renderer& ren) {
    if (!m_active) return;
    drawPanel(ren);
}
