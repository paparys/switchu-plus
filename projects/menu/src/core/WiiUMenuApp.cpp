#include "WiiUMenuApp.hpp"
#include "screen_fit.hpp"
#include "ui/ChromeTokens.hpp"
#include "icons/IconPackManager.hpp"
#include <switchu/sd_commit.hpp>
#include "widgets/GlossyIcon.hpp"
#include "widgets/CartridgeDraw.hpp"
#include "widgets/BatteryDrawing.hpp"
#include "widgets/HomeInfoCard.hpp"
#include "widgets/FolderPalette.hpp"
#include "PlaytimeStore.hpp"
#include <switchu/control_cache.hpp>
#include "widgets/LockClockFonts.hpp"
#include "themeshop/ThemeHttp.hpp"
#include <nxui/core/Animation.hpp>
#include <nxui/core/I18n.hpp>
#include <nxui/core/SharedFonts.hpp>
#include <nxui/core/Font.hpp>
#include "DebugLog.hpp"
#include "core/FrameProfiler.hpp"
#include "HeapControl.hpp"
#include "bluetooth/BluetoothManager.hpp"
#include "LeaveFrameCache.hpp"
#include <switube/ipc_client.h>
#include <switube/ipc_protocol.h>
#include <switube/ipc_worker.hpp>
#include <switube/status_cache.hpp>
#include <switch.h>
#ifdef SWITCHU_MENU
#include "smi_commands.hpp"
#include <switchu/pctl_honor.hpp>
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <chrono>
#include <vector>
#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <unordered_set>
#include <fstream>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <system_error>
#include <functional>
#include <tuple>
#include <ctime>
#include <random>
#include <optional>
#include <limits>

#ifndef SWITCHU_HOMEBREW
#endif

namespace {

// First empty slot not covered by a multi-cell tile anchored earlier (those
// cells also hold 0). Returns slots.size() when none is free.
template <typename SpanOf>
std::size_t firstFreeSlot(const std::vector<std::uint64_t>& slots, int columns,
                          int perPage, bool grid, SpanOf spanOf) {
    const int rows = std::max(1, perPage / std::max(1, columns));
    std::vector<bool> covered(slots.size(), false);
    if (grid) {
        for (std::size_t index = 0; index < slots.size(); ++index) {
            if (slots[index] == 0) continue;
            const auto [spanColumns, spanRows] = spanOf(slots[index]);
            if (spanColumns <= 1 && spanRows <= 1) continue;
            const int local = static_cast<int>(index) % perPage;
            if (local % columns + spanColumns > columns) continue;
            if (local / columns + spanRows > rows) continue;
            for (int dy = 0; dy < spanRows; ++dy)
                for (int dx = 0; dx < spanColumns; ++dx) {
                    const std::size_t cell = index + static_cast<std::size_t>(dy * columns + dx);
                    if (cell < covered.size()) covered[cell] = true;
                }
        }
    }
    for (std::size_t index = 0; index < slots.size(); ++index)
        if (slots[index] == 0 && !covered[index]) return index;
    return slots.size();
}

#ifdef SWITCHU_MENU
std::optional<std::uint64_t> queryApplicationPlaytimeSeconds(std::uint64_t titleId) {
    if (titleId == 0) return std::nullopt;
    PdmApplicationPlayStatistics statistics{};
    s32 total = 0;
    const u64 applicationId = titleId;
    const Result result = appletQueryApplicationPlayStatistics(
        &statistics, &applicationId, 1, &total);
    if (R_FAILED(result) || total <= 0 || statistics.application_id != titleId)
        return std::nullopt;
    constexpr std::uint64_t kNanosecondsPerSecond = 1000000000ULL;
    return statistics.playtime / kNanosecondsPerSecond;
}
#endif

static constexpr const char* kLayoutPath = "sdmc:/config/SwitchU/layout.json";
static constexpr int kMinHomePages = 1;
static constexpr int kMaxHomePages = switchu::folders::kMaxFolderPages;
static constexpr const char* kBuiltInSoundPreset = "wiiu";

static constexpr float kGridRectX = 0.f;
static constexpr float kGridRectY = 90.f;
static constexpr float kGridRectW = 1280.f;
static constexpr float kGridRectH = 540.f;
// Bottom HOME game card. Its height and gap also drive the grid band shrink
// and the Flow icon-size cap, so the tiles never sit under it.
static constexpr float kInfoCardW = 920.f;
static constexpr float kInfoCardH = 148.f;
static constexpr float kInfoCardBottom = 12.f;
static constexpr float kInfoCardGap = 10.f;
// The profile tile keeps the clock / battery height but stays square, so the
// HUD row reads as one set of chips while the avatar is not stretched.
static constexpr float kProfileLockWidth = 62.f;
static constexpr float kProfileLockHeight = 62.f;

static const nxui::Rect kFolderGridRect{kGridRectX, 148.f, kGridRectW, 470.f};
static constexpr float kFolderPanelPadX = 22.f;
static constexpr float kFolderPanelPadY = 16.f;
// The title pill sits at y=630 below the folder grid.
static constexpr float kFolderPanelMaxBottom = 622.f;
// The folder title floats just above the panel; the top HUD is hidden then.
static constexpr float kFolderHeaderGap  = 10.f;
static constexpr float kFolderHeaderMinY = 14.f;
static constexpr float kFolderHeaderSlide = 14.f;

// Icons start once the panel has taken shape, and on close they are all back
// inside the tile by the time the panel has shrunk into it.
static constexpr float kFolderZoomCascadeDelay   = 0.12f;
static constexpr float kFolderZoomCascadeStagger = 0.20f;
static constexpr float kFolderCloseStagger       = 0.10f;

static constexpr float kGridBaseCellW = 150.f;
static constexpr float kGridBaseCellH = 150.f;
static constexpr float kGridBasePadX  = 20.f;
static constexpr float kGridBasePadY  = 16.f;

// Pin pass shared by Grid and single-row HOME. Walk the cells in reading order
// and swap each recently opened game into the earliest free or game cell. Gaps
// stay gaps, folders and widgets keep their spans, and an icon in the way only
// trades cells with the game. With no history the layout is unchanged.
std::vector<std::uint64_t> pinRecentGames(
    const std::vector<std::uint64_t>& slots,
    const std::unordered_map<std::uint64_t, AppEntry>& entries,
    const AppConfig& config, int columns) {
    std::vector<std::uint64_t> projected = slots;
    if (projected.empty())
        return projected;
    columns = std::max(1, columns);

    std::vector<bool> blocked(projected.size(), false);
    for (std::size_t index = 0; index < projected.size(); ++index) {
        const auto found = entries.find(projected[index]);
        if (found == entries.end())
            continue;
        const int spanColumns = std::max(1, found->second.widgetColumns);
        const int spanRows = std::max(1, found->second.widgetRows);
        if (spanColumns == 1 && spanRows == 1) {
            // Only a single-cell game may trade cells with a recent game.
            if (!found->second.isApplication())
                blocked[index] = true;
            continue;
        }
        for (int dy = 0; dy < spanRows; ++dy)
            for (int dx = 0; dx < spanColumns; ++dx) {
                const std::size_t cell = index +
                    static_cast<std::size_t>(dy * columns + dx);
                if (cell < blocked.size())
                    blocked[cell] = true;
            }
    }

    std::vector<std::uint64_t> recents;
    for (std::size_t index = 0; index < projected.size(); ++index) {
        const auto found = entries.find(projected[index]);
        if (found == entries.end() || !found->second.isApplication()
            || found->second.widgetColumns != 1
            || found->second.widgetRows != 1
            || blocked[index])
            continue;
        if (config.lastOpenedAt(projected[index]) > 0)
            recents.push_back(projected[index]);
    }
    if (recents.empty())
        return projected;

    std::stable_sort(recents.begin(), recents.end(),
                     [&](std::uint64_t left, std::uint64_t right) {
        return config.lastOpenedAt(left) > config.lastOpenedAt(right);
    });
    std::unordered_map<std::uint64_t, std::size_t> positions;
    for (std::size_t index = 0; index < projected.size(); ++index) {
        if (projected[index] != 0)
            positions[projected[index]] = index;
    }
    std::vector<bool> placed(recents.size(), false);
    std::size_t nextRecent = 0;
    for (std::size_t target = 0; target < projected.size(); ++target) {
        if (blocked[target])
            continue;
        while (nextRecent < recents.size() && placed[nextRecent])
            ++nextRecent;
        if (nextRecent >= recents.size())
            break;
        const std::uint64_t wanted = recents[nextRecent];
        const auto position = positions.find(wanted);
        if (position == positions.end()) {
            placed[nextRecent] = true;
            continue;
        }
        const std::size_t current = position->second;
        if (projected[target] == wanted) {
            placed[nextRecent] = true;
            continue;
        }
        const std::uint64_t displaced = projected[target];
        projected[target] = wanted;
        projected[current] = displaced;
        positions[wanted] = target;
        if (displaced != 0)
            positions[displaced] = current;
        placed[nextRecent] = true;
    }
    return projected;
}

GridModel compactDynamicLineEntries(const GridModel& source) {
    GridModel compacted;
    for (const auto& entry : source.entries()) {
        if (entry.kind == GridEntryKind::Empty ||
            entry.kind == GridEntryKind::WidgetContinuation)
            continue;
        compacted.addEntry(entry);
    }
    // Single-row view: omit trailing empty pads (they stay useful in grid).
    return compacted;
}

bool isPackageSoundPreset(const std::string& preset) {
    return preset.rfind("package:", 0) == 0;
}

bool pathExists(const std::string& path) {
    std::error_code ec;
    return std::filesystem::exists(path, ec);
}

bool directoryExists(const std::string& path) {
    std::error_code ec;
    return std::filesystem::is_directory(path, ec);
}


bool isMp3Filename(const std::string& name) {
    if (name.size() < 4)
        return false;
    const auto ext = name.substr(name.size() - 4);
    return ext == ".mp3" || ext == ".MP3";
}

std::vector<uint8_t> readBinaryFileLimited(const std::string& path, size_t maxBytes = 2 * 1024 * 1024) {
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return {};
    f.seekg(0, std::ios::end);
    const auto sz = static_cast<size_t>(f.tellg());
    if (sz == 0 || sz > maxBytes)
        return {};
    f.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(sz);
    f.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(sz));
    if (!f)
        return {};
    return bytes;
}

std::vector<uint8_t> loadAlbumFolderCover(const std::string& albumDir) {
    static const char* kNames[] = {
        "cover.jpg", "cover.png", "folder.jpg", "folder.png",
        "AlbumArt.jpg", "AlbumArt.png", "albumart.jpg", "albumart.png"
    };
    for (const char* name : kNames) {
        auto bytes = readBinaryFileLimited(albumDir + "/" + name);
        if (!bytes.empty())
            return bytes;
    }
    return {};
}

void sortMusicTrackNames(std::vector<std::string>& names) {
    std::sort(names.begin(), names.end(), [](const std::string& left, const std::string& right) {
        const bool leftIsHome = (left == "home.mp3" || left == "home.MP3");
        const bool rightIsHome = (right == "home.mp3" || right == "home.MP3");
        if (leftIsHome != rightIsHome)
            return leftIsHome;
        return left < right;
    });
}

std::string resolveAudioOverridePath(const std::string& preferredBase,
                                    const std::string& fallbackBase,
                                    const char* relativePath) {
    if (!preferredBase.empty()) {
        const std::string preferredPath = preferredBase + "/" + relativePath;
        if (pathExists(preferredPath))
            return preferredPath;
    }
    return fallbackBase + "/" + relativePath;
}

std::string installedThemePathFromPackagePreset(const std::string& preset) {
    if (!isPackageSoundPreset(preset))
        return {};

    return ThemePreset::resolveInstalledThemePath(preset);
}

// Keep enough side/top clearance so large grids do not overlap HUD/side buttons.
static constexpr float kGridSafeSideMargin = 220.f;

// Contextual action capsules, bottom-right.
static constexpr float kHintIconScale = 0.67f;
static constexpr float kHintTextScale = 0.57f;
static constexpr float kHintCapH      = 25.f;
static constexpr float kHintCapPadX   = 10.f;
static constexpr float kHintIconGap   = 5.f;
static constexpr float kHintCapGap    = 7.f;
static constexpr float kHintRowGap    = 6.f;
static constexpr float kHintEdgeX     = 18.f;
static constexpr float kHintEdgeY     = 16.f;
// Stop short of the page dots, centred and reaching x = 721 at eight pages.
static constexpr float kHintRowMaxW   = 522.f;
static constexpr int   kHintMaxItems  = 8;
static constexpr float kHintWidthDur  = 0.22f;
static constexpr float kHintSwapDur   = 0.18f;

// Page-delete control fade.
static constexpr float kPageDeleteFade = 0.20f;
static constexpr float kAddPageHoldDur = 1.0f;

static constexpr float kGridSafeTopBottomMargin = 20.f;

std::string titleIdToHex(uint64_t v) {
    char buf[17] = {};
    std::snprintf(buf, sizeof(buf), "%016llX", (unsigned long long)v);
    return std::string(buf);
}

bool hexToTitleId(const std::string& s, uint64_t& out) {
    if (s.empty()) {
        out = 0;
        return false;
    }
    char* end = nullptr;
    unsigned long long v = std::strtoull(s.c_str(), &end, 16);
    if (end == s.c_str() || *end != '\0') {
        out = 0;
        return false;
    }
    out = (uint64_t)v;
    return true;
}

int hexNibble(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

bool hexToAccountUid(const std::string& s, AccountUid& out) {
    if (s.size() != 32)
        return false;

    AccountUid uid{};
    for (int part = 0; part < 2; ++part) {
        uint64_t value = 0;
        for (int i = 0; i < 16; ++i) {
            int nibble = hexNibble(s[(size_t)(part * 16 + i)]);
            if (nibble < 0)
                return false;
            value = (value << 4) | (uint64_t)nibble;
        }
        uid.uid[part] = value;
    }

    if (!accountUidIsValid(&uid))
        return false;
    out = uid;
    return true;
}

std::string accountUidToHex(const AccountUid& uid) {
    char buf[33] = {};
    std::snprintf(buf, sizeof(buf), "%016llX%016llX",
                  (unsigned long long)uid.uid[0],
                  (unsigned long long)uid.uid[1]);
    return std::string(buf);
}

std::string utf8Codepoint(uint32_t cp) {
    std::string out;
    if (cp <= 0x7F) {
        out.push_back((char)cp);
    } else if (cp <= 0x7FF) {
        out.push_back((char)(0xC0 | (cp >> 6)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back((char)(0xE0 | (cp >> 12)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else {
        out.push_back((char)(0xF0 | (cp >> 18)));
        out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    }
    return out;
}

std::string buttonGlyph(nxui::Button button) {
    switch (button) {
        case nxui::Button::A: return utf8Codepoint(0xE0E0);
        case nxui::Button::B: return utf8Codepoint(0xE0E1);
        case nxui::Button::X: return utf8Codepoint(0xE0E2);
        case nxui::Button::Y: return utf8Codepoint(0xE0E3);
        case nxui::Button::L: return utf8Codepoint(0xE0E4);
        case nxui::Button::R: return utf8Codepoint(0xE0E5);
        case nxui::Button::ZL: return utf8Codepoint(0xE0E6);
        case nxui::Button::ZR: return utf8Codepoint(0xE0E7);
        case nxui::Button::Plus: return utf8Codepoint(0xE0F1);
        case nxui::Button::Minus: return utf8Codepoint(0xE0F2);
        default: return {};
    }
}

std::string dpadGlyph() {
    return utf8Codepoint(0xE0EA);
}

bool appEntriesRefreshEquivalent(const AppEntry& a, const AppEntry& b) {
    return a.id == b.id &&
           a.title == b.title &&
           a.titleId == b.titleId &&
           a.viewFlags == b.viewFlags &&
           a.userRequired == b.userRequired &&
           a.startupUserKnown == b.startupUserKnown &&
           a.startupUserAccount == b.startupUserAccount &&
           a.startupUserAccountOption == b.startupUserAccountOption &&
           a.kind == b.kind &&
           a.folderId == b.folderId &&
           a.folderPreviewCount == b.folderPreviewCount &&
           a.folderColorIndex == b.folderColorIndex &&
           a.folderCoverTitleId == b.folderCoverTitleId &&
           a.widgetId == b.widgetId &&
           a.widgetType == b.widgetType &&
           a.widgetColumns == b.widgetColumns &&
           a.widgetRows == b.widgetRows &&
           a.widgetAssetRef == b.widgetAssetRef;
}

bool gridModelsRefreshEquivalent(const GridModel& a, const GridModel& b) {
    if (a.count() != b.count())
        return false;
    for (int i = 0; i < a.count(); ++i) {
        if (!appEntriesRefreshEquivalent(a.at(i), b.at(i)))
            return false;
    }
    return true;
}

} // namespace

// Official user drop folder (not the bundled wiiu sound preset).
static constexpr const char* kUserMusicDir = "sdmc:/switch/SwitchU/music";

void ensureUserMusicDirectory() {
    std::error_code ec;
    std::filesystem::create_directories(kUserMusicDir, ec);
    if (ec)
        DebugLog::log("[audio] create user music dir failed: %s (%s)",
                      kUserMusicDir, ec.message().c_str());
}

// Shared with WiiUMenuAppSettings.cpp (theme Apply music merge). Kept outside
// the anonymous namespace so the Settings TU can link them.
size_t appendMp3TracksFromDir(AudioManager& audio,
                              const std::string& musicDir,
                              const std::string& albumFolder) {
    std::error_code ec;
    if (!std::filesystem::is_directory(musicDir, ec))
        return 0;
    std::vector<std::string> rootTracks;
    ec.clear();
    for (const auto& entry : std::filesystem::directory_iterator(musicDir, ec)) {
        if (ec)
            break;
        std::error_code entryEc;
        if (!entry.is_regular_file(entryEc))
            continue;
        const auto name = entry.path().filename().string();
        if (name.empty() || name[0] == '.' || !isMp3Filename(name))
            continue;
        rootTracks.push_back(name);
    }
    sortMusicTrackNames(rootTracks);
    size_t loaded = 0;
    for (const auto& t : rootTracks) {
        if (audio.loadTrack(musicDir + "/" + t, albumFolder))
            ++loaded;
    }
    return loaded;
}

// Root .mp3s + album subfolders (folder.jpg / embedded art). Used for the
// active sound-preset library and the user drop folder.
struct MusicLibraryLoadResult {
    size_t tracks = 0;
    size_t albums = 0;
};

MusicLibraryLoadResult loadMusicLibraryFromDir(AudioManager& audio,
                                               const std::string& musicDir) {
    MusicLibraryLoadResult result;
    std::error_code ec;
    if (!std::filesystem::is_directory(musicDir, ec))
        return result;

    std::vector<std::string> rootTracks;
    std::vector<std::string> albumFolders;
    ec.clear();
    for (const auto& entry : std::filesystem::directory_iterator(musicDir, ec)) {
        if (ec)
            break;
        const auto name = entry.path().filename().string();
        if (name.empty() || name[0] == '.')
            continue;
        std::error_code entryEc;
        if (entry.is_directory(entryEc)) {
            albumFolders.push_back(name);
        } else if (entry.is_regular_file(entryEc) && isMp3Filename(name)) {
            rootTracks.push_back(name);
        }
    }
    sortMusicTrackNames(rootTracks);
    std::sort(albumFolders.begin(), albumFolders.end());

    for (const auto& t : rootTracks) {
        if (audio.loadTrack(musicDir + "/" + t))
            ++result.tracks;
    }
    for (const auto& folder : albumFolders) {
        const std::string albumDir = musicDir + "/" + folder;
        std::vector<std::string> albumTracks;
        ec.clear();
        for (const auto& entry : std::filesystem::directory_iterator(albumDir, ec)) {
            if (ec)
                break;
            std::error_code entryEc;
            if (!entry.is_regular_file(entryEc))
                continue;
            const auto name = entry.path().filename().string();
            if (isMp3Filename(name))
                albumTracks.push_back(name);
        }
        if (albumTracks.empty())
            continue;
        sortMusicTrackNames(albumTracks);
        auto cover = loadAlbumFolderCover(albumDir);
        if (!cover.empty())
            audio.setFolderCover(folder, std::move(cover));
        size_t albumLoaded = 0;
        for (const auto& t : albumTracks) {
            if (audio.loadTrack(albumDir + "/" + t, folder))
                ++albumLoaded;
        }
        if (albumLoaded == 0)
            continue;
        result.tracks += albumLoaded;
        ++result.albums;
        // If no folder.jpg, reuse the first track APIC as the album thumb.
        // The APIC is read on demand; the other tracks keep no cover in RAM.
        if (!audio.folderCoverArt(folder)) {
            const auto& tracks = audio.tracks();
            for (int i = 0; i < static_cast<int>(tracks.size()); ++i) {
                if (tracks[static_cast<size_t>(i)].albumFolder != folder)
                    continue;
                const auto* art = audio.trackCoverArt(i);
                if (art && !art->empty()) {
                    audio.setFolderCover(folder, *art);
                    break;
                }
            }
        }
    }
    return result;
}

std::string resolveThemeSoundBase(const std::string& installPath) {
    if (installPath.empty())
        return {};

    const std::string directSfx = installPath + "/sfx";
    const std::string directMusic = installPath + "/music";
    const std::string soundsRoot = installPath + "/sounds";

    const bool hasDirect = directoryExists(directSfx) || directoryExists(directMusic);
    if (hasDirect)
        return installPath;
    if (directoryExists(soundsRoot))
        return soundsRoot;
    return {};
}


WiiUMenuApp::WiiUMenuApp() {}
WiiUMenuApp::~WiiUMenuApp() {
    m_discord.shutdown();
    rootBox().clearChildren();
}

void WiiUMenuApp::setTutorialStartupFade(bool enabled) {
    m_tutorialStartupFade = enabled;
}

void WiiUMenuApp::setBootProfileChosen(const AccountUid& uid, bool enterLock) {
    m_bootProfileChosen = true;
    m_bootProfileUid = uid;
    m_bootProfileEnterLock = enterLock;
}

#ifdef SWITCHU_MENU
void WiiUMenuApp::setStartupStatus(const switchu::smi::SystemStatus& status, bool fastReturn,
                                   bool startLocked, bool startupBoot) {
    m_launcher.setStartupStatus(status.suspended_app_id, status.app_running);
    m_startupFailure = status.last_failure;
    m_fastReturnRequested = fastReturn || status.suspended_app_id != 0;
    m_startLocked = startLocked && status.suspended_app_id != 0;
    m_wallpaperReturnRefreshPending = m_fastReturnRequested;
}

void WiiUMenuApp::setRestartState(const switchu::smi::OperationOutcome& failure,
                                  bool fastReturn, bool startLocked,
                                  std::uint64_t suspendedTitleId, bool appRunning) {
    m_launcher.setStartupStatus(suspendedTitleId, appRunning);
    m_startupFailure = failure;
    m_fastReturnRequested = fastReturn || suspendedTitleId != 0;
    m_startLocked = startLocked && suspendedTitleId != 0;
    // HOME is coming back from a suspended title: rebuild the wallpaper after
    // the return splash clears. The menu can keep its last frozen GIF frame
    // otherwise, so merely unpausing the old animation is not enough.
    m_wallpaperReturnRefreshPending = m_fastReturnRequested;
}
#endif

bool WiiUMenuApp::presentInitialFrame(nxui::Renderer& ren) {
#ifdef SWITCHU_MENU
    // Lock launch: solid plate only — no Lock leave splash (clock/hero always
    // drift from any capture). Live Lock paints as soon as init finishes.
    if (m_startLocked) {
        ren.drawRect({0.f, 0.f, ren.layoutWidth(), ren.layoutHeight()},
                     nxui::Color(0.04f, 0.06f, 0.09f, 1.f));
        m_leaveSplashDrawn = true;
        m_leaveSplashPhase = LeaveSplashPhase::None;
        m_leaveSplashFade = 0.f;
        DebugLog::log("[leave] LockScreen — solid plate (no lock splash)");
        return true;
    }

    if (!m_fastReturnRequested)
        return false;

    LeaveFrameImage image;
    if (LeaveFrameCache::load(m_leaveSession, image) && image.valid()
        && m_leaveSplashTex.loadFromPixels(app().gpu(), ren,
                                           image.rgba.data(), image.width, image.height)) {
        // Micro scale punch starts at 1.02× (eases to 1.0 over hold+fade).
        // The capture is framebuffer-shaped, so cover the panel under the live
        // projection instead of assuming a landscape 1280x720 canvas.
        constexpr float kPunch = 1.02f;
        ren.drawTextureFramebufferCover(&m_leaveSplashTex,
                                        nxui::Color::white(), kPunch);
        m_leaveSplashDrawn = true;
        m_leaveSplashPhase = LeaveSplashPhase::Hold;
        m_leaveSplashHoldRemaining = kLeaveSplashHoldDur;
        m_leaveSplashFade = 1.f;
        m_leaveMotionFreezePending = true;
        DebugLog::log("[leave] splash %dx%d page=%d folder=%u focus=%016lX",
                      image.width, image.height, m_leaveSession.page,
                      m_leaveSession.openFolderId,
                      static_cast<unsigned long>(m_leaveSession.focusTitleId));
        return true;
    }

    // No cached frame — still avoid pure black while onCreate runs.
    ren.drawRect({0.f, 0.f, ren.layoutWidth(), ren.layoutHeight()},
                 nxui::Color(0.07f, 0.12f, 0.18f, 1.f));
    m_leaveSplashDrawn = true;
    m_leaveSplashPhase = LeaveSplashPhase::None;
    m_leaveSplashFade = 0.f;
    releaseLeaveSplashGpu("fallback");
    DebugLog::log("[leave] splash fallback solid");
    return true;
#else
    (void)ren;
    return false;
#endif
}

void WiiUMenuApp::scheduleLeaveCapture(std::function<void()> afterCapture,
                                       std::uint64_t previewSuspendedTitleId) {
    // Title launch (not resume): lock green pulse, blue cursor, and session focus to
    // the launching title before this frame renders. Without that, a fast
    // Spharia↔MPO hop can capture the previous tile's focus while the green
    // outline already moved.
    if (previewSuspendedTitleId != 0)
        previewLeaveCaptureTitle(previewSuspendedTitleId);
    else
        m_leaveCaptureFocusTitleId = 0;

    // User/profile/settings overlays animate out. Capturing the next frame
    // immediately would persist the fading overlay instead of the HOME scene.
    if (hasActiveLeaveCaptureOverlay()) {
        m_leaveCaptureDeferred = true;
        if (previewSuspendedTitleId != 0)
            m_leaveCaptureDeferredSuspendedTitleId = previewSuspendedTitleId;
        if (afterCapture) {
            if (m_leaveCaptureDeferredAfter) {
                auto previous = std::move(m_leaveCaptureDeferredAfter);
                m_leaveCaptureDeferredAfter = [previous = std::move(previous),
                                               next = std::move(afterCapture)]() mutable {
                    if (previous) previous();
                    if (next) next();
                };
            } else {
                m_leaveCaptureDeferredAfter = std::move(afterCapture);
            }
        }
        return;
    }

    if (m_leaveCapturePending) {
        if (!afterCapture)
            return;
        if (m_leaveCaptureAfter) {
            auto prev = std::move(m_leaveCaptureAfter);
            m_leaveCaptureAfter = [prev = std::move(prev),
                                   next = std::move(afterCapture)]() mutable {
                if (prev) prev();
                if (next) next();
            };
        } else {
            m_leaveCaptureAfter = std::move(afterCapture);
        }
        return;
    }
    m_leaveCapturePending = true;
    m_leaveCaptureAfter = std::move(afterCapture);
}

bool WiiUMenuApp::hasActiveLeaveCaptureOverlay() const {
    return (m_userSelect && m_userSelect->isActive())
        || (m_contextMenu && m_contextMenu->isActive())
        || (m_dialog && m_dialog->isActive())
        || (m_quickSettings && m_quickSettings->isActive())
        || (m_textEntry && m_textEntry->isActive())
        || (m_progressDialog && m_progressDialog->isActive())
        || m_lockViewActive
        || (m_settings && m_settings->isActive())
        || (m_themeShop && m_themeShop->isActive())
        || (m_gameOptions && m_gameOptions->isActive())
        || (m_folderOptions && m_folderOptions->isActive())
        || (m_controllerTest && m_controllerTest->isActive())
        || (m_profileCarousel && m_profileCarousel->isActive())
        || (m_steamGridDbPicker && m_steamGridDbPicker->isActive())
        || (m_wallpaperPicker && m_wallpaperPicker->isActive())
        || (m_localImagePicker && m_localImagePicker->isActive());
}

void WiiUMenuApp::pollDeferredLeaveCapture() {
    if (!m_leaveCaptureDeferred || hasActiveLeaveCaptureOverlay())
        return;

    auto afterCapture = std::move(m_leaveCaptureDeferredAfter);
    const std::uint64_t previewTitleId = m_leaveCaptureDeferredSuspendedTitleId;
    m_leaveCaptureDeferred = false;
    m_leaveCaptureDeferredAfter = {};
    m_leaveCaptureDeferredSuspendedTitleId = 0;
    scheduleLeaveCapture(std::move(afterCapture), previewTitleId);
}

void WiiUMenuApp::setSuspendedIconVisuals(std::uint64_t titleId) {
    if (!m_grid)
        return;
    for (auto& icon : m_grid->allIcons())
        icon->setSuspended(titleId != 0 && icon->titleId() == titleId);
}

void WiiUMenuApp::previewLeaveCaptureTitle(std::uint64_t titleId) {
    m_leaveCaptureFocusTitleId = titleId;
    setSuspendedIconVisuals(titleId);
    if (titleId == 0 || !m_grid)
        return;

    // Only retarget focus when the launching title is already on the current
    // grid (root page or open folder). Never open a folder here — that would
    // fight the splash composition.
    const int idx = findTitleIndex(titleId);
    if (idx < 0 || !m_grid->focusGlobalIndex(idx, /*instant=*/true))
        return;

    if (auto* cur = m_grid->focusManager().current()) {
        focusManager().setFocus(cur);
        // Always Teleport for leave-capture — Translate would bake a mid-journey
        // blue ring into the splash even when Cursor movement is Translate.
        beginForcedCursorTeleport();
        m_leaveCaptureLockCursor = true;
        m_snapHomeFocus = true;
        updateCursor();
    }
}

std::uint64_t WiiUMenuApp::leaveLayoutFingerprint() const {
    // FNV-1a 64 — cheap, order-sensitive. Covers rearrange, sort projection,
    // tile sizes, and open-folder interiors (m_model is what's on screen).
    auto mix = [](std::uint64_t hash, std::uint64_t value) {
        hash ^= value;
        hash *= 1099511628211ull;
        return hash;
    };

    std::uint64_t hash = 14695981039346656037ull;
    hash = mix(hash, static_cast<std::uint64_t>(m_config.sortMode));
    hash = mix(hash, m_config.sortLargeTiles ? 1ull : 0ull);
    hash = mix(hash, static_cast<std::uint64_t>(m_config.gridColumns));
    hash = mix(hash, static_cast<std::uint64_t>(m_config.gridRows));
    hash = mix(hash, static_cast<std::uint64_t>(m_config.wiiuGridColumns));
    hash = mix(hash, static_cast<std::uint64_t>(m_config.wiiuGridRows));
    hash = mix(hash, m_config.separatePortraitLayout ? 1ull : 0ull);
    hash = mix(hash, static_cast<std::uint64_t>(m_openFolderId));
    hash = mix(hash, static_cast<std::uint64_t>(m_model.count()));
    for (int i = 0; i < m_model.count(); ++i) {
        const auto& entry = m_model.at(i);
        hash = mix(hash, entry.titleId);
        hash = mix(hash, static_cast<std::uint64_t>(entry.kind));
        hash = mix(hash, static_cast<std::uint64_t>(std::max(1, entry.widgetColumns)));
        hash = mix(hash, static_cast<std::uint64_t>(std::max(1, entry.widgetRows)));
        hash = mix(hash, static_cast<std::uint64_t>(entry.folderId));
    }
    return hash;
}

LeaveFrameSession WiiUMenuApp::captureLeaveSession() const {
    LeaveFrameSession session;
    session.valid = true;
    session.openFolderId = m_openFolderId;
    session.page = m_grid ? m_grid->currentPage() : 0;
    session.focusTitleId = 0;
    session.appLayoutMode = static_cast<std::uint32_t>(m_appLayoutMode);
    session.homeOrientation = static_cast<std::uint32_t>(
        homeOrientationFromString(m_config.homeOrientation));
    session.layoutFingerprint = leaveLayoutFingerprint();

    // Prefer the launching title stamped by scheduleLeaveCapture — focusManager
    // can still briefly report the previous icon after a fast hop.
    if (m_leaveCaptureFocusTitleId != 0) {
        session.focusTitleId = m_leaveCaptureFocusTitleId;
        return session;
    }

    if (auto* cur = focusManager().current()) {
        if (cur->tag() == "glossy_icon")
            session.focusTitleId = static_cast<const GlossyIcon*>(cur)->titleId();
    }
    if (session.focusTitleId == 0 && m_grid) {
        const int idx = m_grid->focusedGlobalIndex();
        const auto& icons = m_grid->allIcons();
        if (idx >= 0 && idx < static_cast<int>(icons.size()) && icons[idx])
            session.focusTitleId = icons[idx]->titleId();
    }
    return session;
}

bool WiiUMenuApp::saveLeaveFrame(nxui::Renderer& ren) {
    std::vector<std::uint8_t> rgba;
    int width = 0;
    int height = 0;
    // Half-res (~640×360): ~4× smaller GPU/disk splash; stretch-draw is fine
    // for the brief leave crossfade (MEMORY_OPTIMIZATION_PLAN).
    if (!ren.downloadFramebufferRgba(rgba, width, height, true)) {
        DebugLog::log("[leave] framebuffer download failed");
        m_leaveCaptureFocusTitleId = 0;
        m_leaveCaptureLockCursor = false;
        endForcedCursorTeleport();
        return false;
    }

    const LeaveFrameSession session = captureLeaveSession();
    m_leaveCaptureFocusTitleId = 0;
    m_leaveCaptureLockCursor = false;
    // Keep forced teleport through leave-splash folder restore; splash handoff
    // clears it when HOME is interactive again.
    if (!leaveSplashActive())
        endForcedCursorTeleport();
    if (!LeaveFrameCache::save(session, rgba.data(), width, height)) {
        DebugLog::log("[leave] cache write failed");
        return false;
    }

    DebugLog::log("[leave] saved %dx%d page=%d folder=%u focus=%016lX",
                  width, height, session.page, session.openFolderId,
                  static_cast<unsigned long>(session.focusTitleId));
    return true;
}

void WiiUMenuApp::onAfterPresent(nxui::Renderer& ren) {
    // Upload layout-prefetch textures after HOME has painted so GPU work
    // doesn't stall the first post-toggle frames.
    if (m_layoutTransition.kind == LayoutTransitionKind::PrefetchThenMorph) {
        m_iconStreamer.pumpShadowPrefetch(app().gpu(), ren);
    }

    if (!m_leaveCapturePending)
        return;

    m_leaveCapturePending = false;
    saveLeaveFrame(ren);
    if (m_leaveCaptureAfter) {
        auto after = std::move(m_leaveCaptureAfter);
        m_leaveCaptureAfter = {};
        after();
    }
}

void WiiUMenuApp::restoreLeaveSession() {
    if (!m_leaveSession.valid || !m_grid)
        return;

    const LeaveFrameSession session = m_leaveSession;
    m_leaveSession.valid = false;

    if (session.openFolderId != 0 && m_folderStore.find(session.openFolderId)) {
        // Do NOT openCapturedFolder here — HUD/header/sidebars/offscreen blur
        // are not built yet. Defer through requestOpenFolder after layers exist
        // so the frosted root capture runs under the leave splash.
        // Do NOT focus the folder tile on root either — that plants the blue
        // ring on the HOME slot and forces a Translate into the open folder.
        m_leaveRestoreFolderId = session.openFolderId;
        m_leaveRestoreFolderFocus = session.focusTitleId;
        beginForcedCursorTeleport();
        DebugLog::log("[leave] deferred folder restore id=%u focus=%016lX",
                      session.openFolderId,
                      static_cast<unsigned long>(session.focusTitleId));
        return;
    }

    if (m_appLayoutMode == AppLayoutMode::Grid && session.page > 0)
        m_grid->setPage(session.page);

    // Ensure single-row is snapped (no leftover boot morph) before focus restore.
    m_grid->setLayoutMode(m_appLayoutMode, false);

    if (session.focusTitleId != 0) {
        const int idx = findTitleIndex(session.focusTitleId);
        const bool instant = m_appLayoutMode == AppLayoutMode::DynamicLine;
        if (idx >= 0 && m_grid->focusGlobalIndex(idx, instant)) {
            if (auto* focused = m_grid->focusManager().current())
                focusManager().setFocus(focused);
        }
    }

    DebugLog::log("[leave] restored page=%d focus=%016lX layout=%d",
                  session.page, static_cast<unsigned long>(session.focusTitleId),
                  static_cast<int>(m_appLayoutMode));
}

bool WiiUMenuApp::leaveSplashActive() const {
    return m_leaveSplashPhase != LeaveSplashPhase::None;
}

void WiiUMenuApp::setLeaveMotionFrozen(bool frozen) {
    if (m_leaveMotionFrozen == frozen)
        return;
    m_leaveMotionFrozen = frozen;

    if (m_background)
        m_background->setMotionPaused(frozen);
    if (m_cursor)
        m_cursor->setMotionPaused(frozen);
    if (m_grid) {
        for (auto& icon : m_grid->allIcons()) {
            if (icon)
                icon->setMotionPaused(frozen);
        }
    }
}

bool WiiUMenuApp::wallpaperReturnReloadExpected() const {
    return m_background && m_config.wallpaperAnimated
        && !m_config.wallpaperPath.empty();
}

void WiiUMenuApp::attemptWallpaperReturnReload() {
    if (!m_background || !wallpaperReturnReloadExpected()) {
        m_wallpaperReturnRetryPending = false;
        m_wallpaperReturnReloadAttempts = 0;
        return;
    }

    ++m_wallpaperReturnReloadAttempts;
    // Do not force a second full decode at splash end: buildGrid already
    // loaded the wallpaper for this process. A non-forced reload returns at
    // once when it is present and only reloads when the background is missing.
    const bool reloaded = reloadAnimatedWallpaper(false);

    if (reloaded) {
        m_wallpaperReturnRetryPending = false;
        DebugLog::log("[wallpaper] re-applied on HOME return (attempt %d)",
                      m_wallpaperReturnReloadAttempts);
        m_wallpaperReturnReloadAttempts = 0;
        return;
    }

    if (m_wallpaperReturnReloadAttempts < kWallpaperReturnMaxReloadAttempts) {
        m_wallpaperReturnRetryPending = true;
        m_wallpaperReturnRetryDelay = kWallpaperReturnRetryDelaySec;
        DebugLog::log("[wallpaper] HOME return attempt %d/%d failed; retry in %.2fs",
                      m_wallpaperReturnReloadAttempts,
                      kWallpaperReturnMaxReloadAttempts,
                      kWallpaperReturnRetryDelaySec);
        return;
    }

    m_wallpaperReturnRetryPending = false;
    const bool reusedLast = m_background->hasAnimatedWallpaper();
    if (!reusedLast) {
        // No previous animation survived the failed loads; restore the theme.
        m_loadedWallpaperPath.clear();
        m_background->restoreImage(app().gpu(), app().renderer());
    }
    DebugLog::log("[wallpaper] HOME return fallback to %s after %d attempts",
                  reusedLast ? "last used wallpaper" : "theme",
                  m_wallpaperReturnReloadAttempts);
    m_wallpaperReturnReloadAttempts = 0;
}

void WiiUMenuApp::pumpDeferredReturnAssets(float dt, bool scrollMotion) {
    // Warm the launch console image only after the HOME return has settled so
    // its PNG decode never lands on the frames the user starts navigating.
    if (m_launchAssetWarmDelaySec > 0.f && !scrollMotion
        && m_deferredInitialAssetFrames == 0 && !leaveSplashActive()
        && m_layoutTransition.kind == LayoutTransitionKind::Idle
        && !(m_grid && (m_grid->isTransitioning() || m_grid->isLayoutMorphing()))) {
        m_launchAssetWarmDelaySec = std::max(0.f, m_launchAssetWarmDelaySec - dt);
        if (m_launchAssetWarmDelaySec <= 0.f && !m_launchAssetsWarmed)
            m_launchAssetWarmPending = true;
    }
    if (scrollMotion || m_deferredInitialAssetFrames > 0 || leaveSplashActive())
        return;
    if (m_layoutTransition.kind != LayoutTransitionKind::Idle)
        return;
    if (m_grid && (m_grid->isTransitioning() || m_grid->isLayoutMorphing()))
        return;
    if (m_sidebarDeferredLoad) {
        if (!m_sidebar.pumpDeferredAssetsReload(app().gpu(), app().renderer())) {
            m_sidebarDeferredLoad = false;
            m_sidebarChromeReloadStep = 1;
            if (m_grid)
                configureDynamicLineNavigation();
        }
        return;
    }
    if (m_sidebarChromeReloadStep > 0) {
        if (m_sidebarChromeReloadStep == 1) {
            if (m_layoutFlip) {
                m_layoutFlip->setIconHslAdjust(m_sidebar.iconHslAdjust());
                m_layoutFlip->setColourIconContrast(m_sidebar.colourIconContrast());
                m_layoutFlip->reloadIcon(app().gpu(), app().renderer(),
                                         resolveActiveIconGlyphPath(switchu::icons::kChangeViewFile));
            }
            m_sidebarChromeReloadStep = m_orientationBtn ? 2 : 0;
        } else {
            if (m_orientationBtn) {
                m_orientationBtn->setIconHslAdjust(m_sidebar.iconHslAdjust());
                m_orientationBtn->setColourIconContrast(m_sidebar.colourIconContrast());
                m_orientationBtn->reloadIcon(app().gpu(), app().renderer(),
                                             resolveActiveIconGlyphPath(switchu::icons::kScreenRotateFile));
            }
            m_sidebarChromeReloadStep = 0;
        }
        return;
    }
    if (m_launchAssetWarmPending && !m_launchAssetsWarmed) {
        m_launchAssetWarmPending = false;
        m_launchAssetsWarmed = true;
        preloadSwitchConsoleTexture(app().renderer());
        DebugLog::log("[init] deferred launch console texture ready");
    }
}

void WiiUMenuApp::updateLeaveSplashHandoff(float dt) {
    if (m_wallpaperReturnRefreshPending && m_background
        && m_leaveSplashPhase == LeaveSplashPhase::None) {
        m_wallpaperReturnRefreshPending = false;
        setLeaveMotionFrozen(false);
        m_background->setMotionPaused(false);
        m_wallpaperReturnRetryPending = false;
        m_wallpaperReturnReloadAttempts = 0;
        if (wallpaperReturnReloadExpected())
            attemptWallpaperReturnReload();
    }
    if (m_wallpaperReturnRetryPending && m_background
        && m_leaveSplashPhase == LeaveSplashPhase::None) {
        m_wallpaperReturnRetryDelay -= dt;
        if (m_wallpaperReturnRetryDelay <= 0.f) {
            m_wallpaperReturnRetryPending = false;
            attemptWallpaperReturnReload();
        }
    }
    if (m_leaveMotionFreezePending && m_background) {
        setLeaveMotionFrozen(true);
        m_leaveMotionFreezePending = false;
        // Snap the cursor so the live frame under the splash matches focus.
        // Skip when Lock is up — the ring would show through a settled Lock.
        if (m_cursor && focusManager().current() && !m_lockViewActive) {
            m_cursor->moveTo(focusManager().current()->focusRect().expanded(4.f), 0.f);
            m_cursor->setVisible(true);
        }
    }

    if (m_leaveSplashPhase == LeaveSplashPhase::Hold) {
        m_leaveSplashHoldRemaining -= dt;
        if (m_leaveSplashHoldRemaining <= 0.f) {
            m_leaveSplashHoldRemaining = 0.f;
            m_leaveSplashPhase = LeaveSplashPhase::Fade;
            DebugLog::log("[leave] splash crossfade begin");
        }
        return;
    }

    if (m_leaveSplashPhase == LeaveSplashPhase::Fade) {
        m_leaveSplashFade = std::max(0.f, m_leaveSplashFade - dt / kLeaveSplashFadeDur);
        if (m_leaveSplashFade <= 0.f) {
            m_leaveSplashFade = 0.f;
            m_leaveSplashPhase = LeaveSplashPhase::None;
            releaseLeaveSplashGpu("fade-done");
            setLeaveMotionFrozen(false);
            if (m_lockViewActive || m_startLocked) {
                DebugLog::log("[leave] splash handoff skipped (lock view)");
                return;
            }
            // Leave-restore can open the folder before the grid has its final
            // content rect; re-anchor glass + title once HOME is interactive.
            refreshOpenFolderChrome();
            if (m_grid) {
                m_grid->setLayoutMode(m_appLayoutMode, false);
                // Snap sidebars — gliding on splash handoff reads as a fly-in.
                configureDynamicLineNavigation(false);
            }
            // Splash blocks focusRoot() the whole hold/fade. Re-pin a title
            // when input returns so D-pad isn't stranded on chrome/spatial.
            {
                std::uint64_t pin = 0;
                if (auto* cur = focusManager().current();
                    cur && cur->tag() == "glossy_icon")
                    pin = static_cast<GlossyIcon*>(cur)->titleId();
                if (pin == 0 && m_grid) {
                    const int idx = m_grid->focusedGlobalIndex();
                    if (idx >= 0 && idx < m_model.count())
                        pin = m_model.at(idx).titleId;
                }
                ensureHomeTitleFocus(pin);
                if (m_appLayoutMode == AppLayoutMode::DynamicLine && m_grid) {
                    for (auto& icon : m_grid->allIcons()) {
                        if (icon)
                            icon->forceVisible();
                    }
                }
                beginForcedCursorTeleport();
                snapCursorToFocus();
                endForcedCursorTeleport();
                DebugLog::log("[focus] splash handoff pin=%016lX cur=%s gridIdx=%d",
                              static_cast<unsigned long>(pin),
                              focusManager().current()
                                  ? focusManager().current()->tag().c_str()
                                  : "<none>",
                              m_grid ? m_grid->focusedGlobalIndex() : -1);
            }
            // Soft-land then pace the deferred burst: tight streamer → widen →
            // paced hero preload → peeks last (logs showed all three dumping
            // together when the old 2s gate opened).
            if (preferHomePosters()) {
                m_deferBackdropPreloadSec = 2.0f;
                m_returnPreloadPaceSec = 4.0f; // paced heroes past defer
                // Keep the normal browse radius so posters warm under splash.
                m_iconStreamer.startSoftLanding(2.0f, 2, 1.75f, 3);
                if (m_steamGridDbBackdrop)
                    m_steamGridDbBackdrop->setPreloadMinInterval(0.45f);
            }
            if (m_armFolderCoverFillAfterSplash) {
                m_armFolderCoverFillAfterSplash = false;
                m_pendingFolderCoverFill = false;
                m_folderCoverFillDelayFrames = 0;
                m_pendingFolderCoverNext = 0;
                m_pendingFolderCoverSkipRadius = -1;
                warmFolderCompositesEarly();
            }
            // Splash is gone — stop treating later rebuilds as soft-return.
            m_fastReturnRequested = false;
            const auto handoffArt = std::chrono::steady_clock::now();
            // Reload the focused hero even during a Frame Tap reclaim window.
            showFocusedSteamGridDbArtwork();
            DebugLog::log("[leave] splash handoff complete art=%ldms fillDelay=%d softLand=2.00+1.75 pace=%.2f",
                          static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now() - handoffArt).count()),
                          m_folderCoverFillDelayFrames,
                          m_returnPreloadPaceSec);
        }
    }
}

bool WiiUMenuApp::onCreate() {
    const std::uint64_t initStartTick = armGetSystemTick();
    auto initElapsedMs = [initStartTick]() -> unsigned long {
        return static_cast<unsigned long>(
            armTicksToNs(armGetSystemTick() - initStartTick) / 1'000'000ULL);
    };
    DebugLog::log("[init] onCreate enter");
    // FT's NeedHeadroom 2s window starts as soon as 100D is up — handshake
    // here before catalog/streamer fill so cold boot / first HOME can ACK.
    m_frameTapStatus.probe(0.f, 0.f);
    // Arm capture remount here (window already open via __nx_win_init):
    // cold boot → FT not up yet → need remount when viewer connects.
    // HOME return → FT already up → first window already through mitm → skip.
    // (Must NOT decide later in tickFrameTap — by then FT is always up.)
    // Opt-out for keeping art while a viewer streams (see
    // frameTapHeadroomCoveredWithoutReclaim): an empty file restores the reclaim.
    if (FILE* f = std::fopen(kFtViewerReclaimFlag, "rb")) {
        std::fclose(f);
        m_ftViewerReclaimForced = true;
    }
    DebugLog::log("[ft-light] viewer reclaim %s (%s)",
                  m_ftViewerReclaimForced ? "forced" : "only when memory is short",
                  kFtViewerReclaimFlag);
    m_ftCaptureRemountProbed = true;
    m_ftCaptureRemountNeeded = !m_frameTapStatus.available();
    DebugLog::log("[ft-headroom] capture remount %s (FT up at onCreate=%d)",
                  m_ftCaptureRemountNeeded ? "armed (boot-before-mitm)" : "not needed",
                  m_frameTapStatus.available() ? 1 : 0);
    {
        if (FILE* f = std::fopen("sdmc:/config/SwitchU/ft_capture_remount.txt", "w")) {
            std::fputs(m_ftCaptureRemountNeeded ? "armed\n" : "skip\n", f);
            std::fclose(f);
        }
    }
    if (m_frameTapStatus.needsHeadroom()) {
        const bool covered = frameTapHeadroomCoveredWithoutReclaim(
            m_frameTapStatus.headroomNeedMb());
        if (!covered)
            reclaimForFrameTapLaunch("need-headroom");
        // Return unused Applet-heap to the pool so FT's donor (~42 MB) can map.
        // No-op when FT is absent; normal SwitchU never takes this path.
        switchu::menu::tryShrinkHeapForFrameTapAggressive(m_frameTapStatus.headroomNeedMb());
        u32 freeKb = 0;
#ifdef NXUI_BACKEND_DEKO3D
        u64 total = 0, used = 0;
        if (R_SUCCEEDED(svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0)) &&
            R_SUCCEEDED(svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0)) &&
            total > used)
            freeKb = static_cast<u32>((total - used) / 1024ull);
#endif
        m_frameTapStatus.ackHeadroom(freeKb);
        m_ftHeadroomHoldActive = true;
        m_ftHeadroomHoldSec = 0.f;
        m_ftRemountBrowseRestored = false;
        DebugLog::log("[ft-headroom] early-ACK free=%uKB (pre-fill) heapShrunk=%d",
                      freeKb, switchu::menu::heapShrunkForFrameTap() ? 1 : 0);
    }
    m_iconStreamer.setThreadPool(&m_threadPool);
    // Per-title poster (2x3 grid tiles) even when the global single-row flag
    // is off.
    m_iconStreamer.setPreferPosterQuery([this](uint64_t titleId) {
        return preferPosterIconData(titleId);
    });
    m_config.load();
    m_homeLayout = m_config.homeLayout;
    m_appLayoutMode = m_config.appLayoutMode;
    // Saved pacing target: 0 follows the display; a fixed rate replaces the
    // vsync wait with the software timer before the first frame.
    app().setTargetRefreshRate(m_config.refreshRate);
    loadMenuLayout();
    if (!m_folderStore.load())
        DebugLog::log("[folders] store unavailable; continuing with an empty folder list");
    if (!m_widgetStore.load())
        DebugLog::log("[widgets] store unavailable; continuing with an empty widget list");
    normalizeWidgetPlacements();
    if (m_widgetStore.recentActivity().titleId != 0) {
        refreshRecentActivityDuration();
        if (!m_widgetStore.save())
            DebugLog::log("[widgets] recent activity duration could not be saved");
    }
    m_appLoader.setPendingTransform([this](std::vector<PendingApp>& apps) {
        applyMenuLayoutToPending(apps);
    });

    nxui::I18n::instance().initialize(std::string(SD_ASSETS) + "/i18n", "en-US");
    applyUiLanguage();
    // Lean boot when a title is suspended — but do NOT re-arm HOME leave-splash
    // restore on LockScreen wake (that forced the grid leave_frame over Lock).
    const bool leanBoot = m_fastReturnRequested || m_launcher.suspendedTitleId() != 0;
    if (!m_startLocked)
        m_fastReturnRequested = leanBoot;
    const bool fastReturn = leanBoot;
    m_fastReturnStartupTick = fastReturn ? initStartTick : 0;
    // Icons are no longer read before the first presented frame. The daemon
    // catalog still carries names/flags, but the old cold-boot prefetch pulled
    // every icon off the SD card inside this call, so HOME could not paint until
    // the whole grid had been read. IconStreamer streams the visible page on the
    // frame path instead (burst is armed after buildGrid below).
    m_appLoader.setPrefetchIcons(false);

    const std::string accessibilityVoice = nxui::I18n::instance().activeLanguageTag();
    const int accessibilityRate = m_config.accessibilitySpeechRate;
    m_accessibility.configure(m_config.accessibilityEnabled, accessibilityVoice);
    m_accessibility.setSpeakHints(m_config.accessibilitySpeakHints);
    m_accessibility.setSpeakContextEveryFocus(m_config.accessibilitySpeakContextEveryFocus);
    m_accessibility.setSpeechRate(m_config.accessibilitySpeechRate);
    if (fastReturn) {
        m_accessibilityFuture = m_threadPool.submit([this, accessibilityVoice, accessibilityRate]() {
            m_accessibility.initializeConfigured(SD_ASSETS, accessibilityVoice,
                                                  accessibilityRate);
        });
        DebugLog::log("[init] accessibility deferred for fast return at %lums",
                      initElapsedMs());
    } else {
        m_accessibilityReady = m_accessibility.initializeConfigured(
            SD_ASSETS, accessibilityVoice, accessibilityRate);
    }

    // Opening the audio session here froze the console when a game was still
    // suspended. Hold it back until the menu has rendered and settled.
    m_audioInitPending = true;
    DebugLog::log("[init] Audio initialisation deferred past the first frames");

    DebugLog::log("[init] Bluetooth audio manager deferred until its Settings tab is opened");
    DebugLog::log("[init] Theme Shop HTTP runtime deferred until first request");

    DebugLog::log("[init] Config loaded (theme=%s, musicVol=%.2f, sfxVol=%.2f)",
                  m_config.themePreset.c_str(), m_config.musicVolume, m_config.sfxVolume);

    m_launcher.init({
        .playSfxModalHide = [this]() { m_audio.playSfx(Sfx::ModalHide); },
        .requestExit = [this]() { app().requestExit(); },
        .beforePowerAction = [this]() { return quiesceWritersForPowerAction(); },
    });


    DebugLog::log("[init] loadResources...");
    loadResources();
    DebugLog::log("[init] loadResources done at %lums", initElapsedMs());
    // Flip-Grip: choose the logical canvas before the grid is composed so the
    // portrait packing applies from the first frame.
    applyHomeOrientation(homeOrientationFromString(m_config.homeOrientation), false);
    DebugLog::log("[init] buildGrid...");
    buildGrid();
    DebugLog::log("[init] buildGrid done at %lums", initElapsedMs());
    // Chrome and tiles exist now, so let the first frames fill the visible page
    // rather than holding the boot behind a pre-paint icon read. Fast HOME
    // return keeps its longer window so a suspended title's art returns at once.
    m_iconStreamer.startBurst(fastReturn ? 1.5f : 1.2f);

#ifdef SWITCHU_MENU
    // ParentalAuthenticate cancel / soft failures must never alarm on boot.
    if (m_startupFailure.result != 0
        && m_startupFailure.command
            == static_cast<uint32_t>(switchu::smi::SystemMessage::ParentalAuthenticate)) {
        DebugLog::log("[pctl] suppressing ParentalAuthenticate startup failure 0x%X",
                      m_startupFailure.result);
        m_startupFailure = {};
    }
    if (m_startupFailure.result != 0 && m_dialog) {
        auto commandName = [](uint32_t command) -> const char* {
            using Message = switchu::smi::SystemMessage;
            switch (static_cast<Message>(command)) {
                case Message::LaunchAlbum: return "Album";
                case Message::LaunchMiiEditor: return "MiiEditor";
                case Message::LaunchControllers: return "Controllers";
                case Message::LaunchNetConnect: return "NetConnect";
                case Message::LaunchUserPage: return "UserPage";
                case Message::LaunchControllerRemapping: return "ControllerRemapping";
                case Message::LaunchUserCreator: return "UserCreator";
                case Message::ParentalAuthenticate: return "ParentalAuth";
                default: return "SystemAction";
            }
        };
        char details[240]{};
        std::snprintf(details, sizeof(details),
                      "%s failed.\nCommand: %u ┬╖ Request: %lu\nResult: 0x%X ┬╖ Module: %u ┬╖ Description: %u",
                      commandName(m_startupFailure.command),
                      m_startupFailure.command,
                      static_cast<unsigned long>(m_startupFailure.request_id),
                      m_startupFailure.result,
                      R_MODULE(m_startupFailure.result),
                      R_DESCRIPTION(m_startupFailure.result));
        m_dialog->show(nxui::I18n::instance().tr("error.operation_failed", "Operation failed"),
                       details,
                       {{nxui::I18n::instance().tr("button.ok", "OK"), {}, true}});
        focusManager().setFocus(m_dialog.get());
    }
#endif

#ifdef SWITCHU_DEBUG_UI
    m_debugOverlay = std::make_unique<DebugImGuiOverlay>();
    if (!m_debugOverlay->initialize(app().gpu(), app().renderer())) {
        DebugLog::log("[debug] ImGui overlay init failed");
        m_debugOverlay.reset();
    } else {
        DebugLog::log("[debug] ImGui overlay ready");
    }
#endif

#ifdef SWITCHU_MENU
    m_sysMsg.setCallback([this](SysAction a) { handleSystemAction(a); });
    DebugLog::log("[init] async notifications via AppletStorage only");
    switchu::menu::smi_cmd::menuReady();
#endif

    DebugLog::log("[init] DONE total=%lums fastReturn=%d",
                  initElapsedMs(), fastReturn ? 1 : 0);

    // Frame timing in the log: what a stutter cost and which phase it was in.
    app().setFrameStatsSink([](const nxui::FrameStats& s) {
        if (s.slowFrame) {
            DebugLog::log("[perf] slow frame: update=%.1fms render=%.1fms interval=%.1fms",
                          s.maxUpdateMs, s.maxRenderMs, s.maxMs);
            return;
        }
        DebugLog::log("[perf] %u frames in %.1fs (%u idle 30 Hz): avg=%.1fms max=%.1fms "
                      "missed=%u maxUpdate=%.1fms maxRender=%.1fms",
                      s.frames, s.seconds, s.idleFrames, s.avgMs, s.maxMs,
                      s.missed, s.maxUpdateMs, s.maxRenderMs);
    });

#ifdef SWITCHU_MENU
    switchu::menu::smi_cmd::setLockScreen(m_config.lockScreenEnabled,
                                          m_config.powerButtonAction);
    if (m_bootProfileChosen && m_bootProfileUid) {
        // The boot picker (or a launch-profile change made on HOME) already
        // chose this account, and its settings are loaded now. A boot choice
        // opens Lock directly; an in-session switch stays on HOME.
        m_lockEntryUid = m_bootProfileUid;
        m_bootProfileChosen = false;
        if (m_bootProfileEnterLock) {
            enterLockView(true);
        } else {
            DebugLog::log("[profiles] account switched on HOME; staying unlocked");
        }
    } else if (m_startLocked) {
        requestLockEntry(true, true);
        if (!m_lockViewActive && !m_lockProfileSelectActive && !m_lockEntryPending) {
            m_startLocked = false;
            m_launcher.resumeApplication();
        }
    } else if (m_config.lockScreenEnabled && !m_fastReturnRequested) {
        // Cold boot / StartupBoot with Lock enabled: pick the user, then Lock.
        requestLockEntry(true, true);
    }
#endif
    return true;
}

void WiiUMenuApp::reapConfigSaveFuture() {
    if (!m_configSaveFuture.valid())
        return;
    if (m_configSaveFuture.wait_for(std::chrono::seconds(0))
        != std::future_status::ready)
        return;
    try { m_configSaveFuture.get(); } catch (...) {}
    m_configSaveFuture = {};
}

void WiiUMenuApp::startConfigSaveTask() {
    reapConfigSaveFuture();
    if (m_configSaveFuture.valid()) {
        m_configSaveDeferred = true;
        return;
    }
    m_configSaveDeferred = false;
    m_configSaveFuture = m_threadPool.submit([config = m_config]() {
        config.save();
    });
}

void WiiUMenuApp::requestConfigSave(float delaySec) {
    if (delaySec <= 0.f) {
        m_configSaveScheduled = false;
        startConfigSaveTask();
        return;
    }
    m_configSaveDelaySec = std::max(0.f, delaySec);
    m_configSaveScheduled = true;
}

void WiiUMenuApp::tickConfigSave(float dt) {
    reapConfigSaveFuture();
    if (m_configSaveScheduled) {
        m_configSaveDelaySec -= dt;
        if (m_configSaveDelaySec > 0.f)
            return;
        m_configSaveScheduled = false;
        startConfigSaveTask();
        return;
    }
    if (m_configSaveDeferred)
        startConfigSaveTask();
}

bool WiiUMenuApp::quiesceWritersForPowerAction() {
    // Power actions do not destroy the activity first, so explicitly wait for
    // every SD writer owned by the menu. Keep the futures valid where normal
    // UI completion code still consumes their results.
    if (m_configSaveScheduled) {
        m_configSaveScheduled = false;
        m_configSaveDeferred = true;
    }
    if (m_configSaveFuture.valid()) {
        m_configSaveFuture.wait();
        try { m_configSaveFuture.get(); } catch (...) {}
        m_configSaveFuture = {};
    }
    if (m_configSaveDeferred) {
        startConfigSaveTask();
        if (m_configSaveFuture.valid()) {
            m_configSaveFuture.wait();
            try { m_configSaveFuture.get(); } catch (...) {}
            m_configSaveFuture = {};
        }
    }
    if (m_themeDeleteFuture.valid())
        m_themeDeleteFuture.wait();
    if (m_themePackageTransferFuture.valid())
        m_themePackageTransferFuture.wait();
    if (m_softwareDeleteFuture.valid())
        m_softwareDeleteFuture.wait();
    if (m_unnamedSoftwareDeleteFuture.valid())
        m_unnamedSoftwareDeleteFuture.wait();
    if (m_layoutDirty)
        saveMenuLayout();

    const bool committed = switchu::commitSdCard("power action");
    DebugLog::log("[power] writers quiesced; SD commit=%s",
                  committed ? "ok" : "failed");
    return committed;
}

void WiiUMenuApp::onDestroy() {
    // All background jobs may reference services or members owned by this
    // activity. Drain them while the entire object graph is still alive, and
    // only then shut down HTTP, Bluetooth, accessibility and audio.
    m_iconStreamer.cancelPending();
    if (m_recentWidgetAssetDecode)
        m_recentWidgetAssetDecode->cancelled.store(true);
    if (m_gameArtworkDecode)
        m_gameArtworkDecode->cancelled.store(true);
    // Flush a coalesced settings write while the worker pool is still alive.
    if (m_configSaveScheduled) {
        m_configSaveScheduled = false;
        m_configSaveDeferred = true;
    }
    if (m_configSaveFuture.valid()) {
        m_configSaveFuture.wait();
        try { m_configSaveFuture.get(); } catch (...) {}
        m_configSaveFuture = {};
    }
    if (m_configSaveDeferred) {
        startConfigSaveTask();
        if (m_configSaveFuture.valid()) {
            m_configSaveFuture.wait();
            try { m_configSaveFuture.get(); } catch (...) {}
            m_configSaveFuture = {};
        }
    }
    m_threadPool.shutdown();

    if (m_accessibilityFuture.valid()) {
        try {
            m_accessibilityFuture.get();
        } catch (const std::exception& ex) {
            DebugLog::log("[shutdown] accessibility task failed: %s", ex.what());
        } catch (...) {
            DebugLog::log("[shutdown] accessibility task failed: unknown exception");
        }
    }

    if (m_audioFuture.valid()) {
        try {
            m_audioFuture.get();
        } catch (const std::exception& ex) {
            DebugLog::log("[shutdown] audio task failed: %s", ex.what());
        } catch (...) {
            DebugLog::log("[shutdown] audio task failed: unknown exception");
        }
    }
    if (m_themePackageTransferFuture.valid()) {
        try {
            m_themePackageTransferFuture.get();
        } catch (const std::exception& ex) {
            DebugLog::log("[shutdown] theme transfer failed: %s", ex.what());
        } catch (...) {
            DebugLog::log("[shutdown] theme transfer failed: unknown exception");
        }
    }

#ifdef SWITCHU_DEBUG_UI
    if (m_debugOverlay) {
        m_debugOverlay->shutdown(app().gpu());
        m_debugOverlay.reset();
    }
#endif

    stopEditGhost();

    m_steamGridDb.cancelAndWait();
    if (m_steamGridDbBrowseFuture.valid()) m_steamGridDbBrowseFuture.wait();
    if (m_steamGridDbApplyFuture.valid()) m_steamGridDbApplyFuture.wait();
    if (m_steamGridDbPicker) m_steamGridDbPicker->wait();
    if (m_wallpaperPicker) m_wallpaperPicker->wait();
    if (m_localImagePicker) m_localImagePicker->wait();
    themeshop::http::shutdown();

    bluetooth::Finalize();

#ifdef SWITCHU_MENU
    switchu::menu::smi_cmd::menuClosing();
#endif
    if (m_layoutDirty)
        saveMenuLayout();
    m_accessibility.shutdown();
    m_audio.shutdown();
}

void WiiUMenuApp::loadResources() {
    DebugLog::log("[init] loadResources: regular font");
    // The system font setting applies before the first frame: "theme" resolves
    // to the active theme face, anything else to a built-in or package font.
    m_uiFontEntries = switchu::lockfonts::buildEntries(m_allPresets);
    const ThemePreset bootPreset = buildEffectiveThemePreset();
    const std::string bootThemeFontPath =
        resolveThemeAssetPath(bootPreset, bootPreset.fonts.regularPath);
    std::string fontPath = switchu::lockfonts::resolvePath(
        m_config.uiFontId, m_uiFontEntries, SD_ASSETS, bootThemeFontPath);
    if (fontPath.empty())
        fontPath = std::string(SD_ASSETS) + "/fonts/DejaVuSans.ttf";
    if (m_fontNormal.load(app().gpu(), app().renderer(), fontPath, 24)) {
        m_loadedRegularFontPath = fontPath;
        nxui::shared_fonts::attachFallbacks(m_fontNormal);
    }
    DebugLog::log("[init] loadResources: small font");
    if (m_fontSmall.load(app().gpu(), app().renderer(), fontPath, 18)) {
        m_loadedSmallFontPath = fontPath;
        nxui::shared_fonts::attachFallbacks(m_fontSmall);
    }
    DebugLog::log("[init] loadResources: icon font");
    m_fontIcons.load(app().gpu(), app().renderer(),
                     std::string(SD_ASSETS) + "/fonts/switch_icons.ttf", 24);

    if (m_fastReturnRequested) {
        m_deferredStaticTextures = true;
        m_launchAssetsWarmed = false;
        m_launchAssetWarmPending = false;
        m_launchAssetWarmDelaySec = 1.25f;
        DebugLog::log("[init] loadResources: static textures deferred past first frame");
    } else {
        loadStaticTextures();
        m_launchAssetsWarmed = true;
    }

    DebugLog::log("[init] loadResources: application catalog");
    m_appLoader.load(m_model, m_iconStreamer);
    DebugLog::log("[init] loadResources: done");
}

void WiiUMenuApp::loadStaticTextures() {
    DebugLog::log("[init] loadResources: static textures");
    loadPointerTextures();
    std::string gameCardPath = std::string(SD_ASSETS) + "/icons/default/gamecard.png";
    if (m_gameCardTex.loadFromFile(app().gpu(), app().renderer(), gameCardPath))
        m_loadedGameCardPath = gameCardPath;
    switchu::cart::preloadFrontTemplate(app().renderer());
    preloadSwitchConsoleTexture(app().renderer());

    m_batteryConsoleTex.loadFromFile(app().gpu(), app().renderer(),
                                     std::string(SD_ASSETS) + "/icons/default/widget_battery_switch.png", 256);
    m_batteryJoyconLeftTex.loadFromFile(app().gpu(), app().renderer(),
                                        std::string(SD_ASSETS) + "/icons/default/widget_battery_joycon_left.png", 256);
    m_batteryJoyconRightTex.loadFromFile(app().gpu(), app().renderer(),
                                         std::string(SD_ASSETS) + "/icons/default/widget_battery_joycon_right.png", 256);
    m_batteryProTex.loadFromFile(app().gpu(), app().renderer(),
                                 std::string(SD_ASSETS) + "/icons/default/widget_battery_pro.png", 256);
}

void WiiUMenuApp::loadPointerTextures() {
    if (m_pointerTexturesLoaded)
        return;
    const std::string base = std::string(SD_ASSETS) + "/icons/default/";
    auto loadPtr = [&](nxui::Texture& tex, const char* name) {
        const std::string file = std::string("icons/default/") + name;
        if (!tex.loadFromFile(app().gpu(), app().renderer(), base + name, 96)) {
            tex.loadFromFile(app().gpu(), app().renderer(),
                             std::string("romfs:/") + file, 96);
        }
    };
    loadPtr(m_pointerTex, "pointer.png");
    loadPtr(m_pointerPlayerTex[0], "pointer2.png");
    loadPtr(m_pointerPlayerTex[1], "pointer3.png");
    loadPtr(m_pointerPlayerTex[2], "pointer4.png");
    loadPtr(m_pointerShadowTex, "pointer_shadow.png");
    m_pointerTexturesLoaded = m_pointerTex.valid();
    DebugLog::log("[init] pointer textures loaded=%d shadow=%d",
                  m_pointerTex.valid() ? 1 : 0,
                  m_pointerShadowTex.valid() ? 1 : 0);
}

void WiiUMenuApp::loadProfiles(bool loadImmediately) {
    m_profiles.clear();
    m_profilesComplete = false;
    m_pendingProfileUids.clear();
    m_pendingProfileIndex = 0;
    if (!loadImmediately && m_fastReturnRequested) {
        auto state = std::make_shared<DeferredProfileList>();
        m_deferredProfileList = state;
        m_deferredProfileListFuture = m_threadPool.submit([state]() {
            AccountUid uids[8] = {};
            s32 count = 0;
            state->result = accountListAllUsers(uids, 8, &count);
            if (R_SUCCEEDED(state->result) && count > 0)
                state->uids.assign(uids, uids + count);
        });
        DebugLog::log("[profiles] account enumeration deferred off fast-return path");
        return;
    }

    AccountUid uids[8] = {};
    s32 count = 0;
    Result rc = accountListAllUsers(uids, 8, &count);
    DebugLog::log("[profiles] accountListAllUsers rc=0x%X count=%d", rc, count);
    if (R_SUCCEEDED(rc) && count > 0)
        m_pendingProfileUids.assign(uids, uids + count);

    if (loadImmediately) {
        while (m_pendingProfileIndex < m_pendingProfileUids.size())
            loadNextProfile();
        finishProfileLoading();
    } else if (!m_pendingProfileUids.empty()) {
        m_deferredProfileFrames = 1;
        DebugLog::log("[profiles] %d avatars deferred until after first frame", count);
    } else {
        finishProfileLoading();
    }
}

void WiiUMenuApp::finishProfileLoading() {
    m_profilesComplete = true;
    refreshProfileLockButton();
    refreshLockProfilesState();
    DebugLog::log("[profiles] loaded count=%d", static_cast<int>(m_profiles.size()));

    // The loading picker had no users to show. Close it and fall back to the
    // legacy global code rather than leaving an unusable gate on screen.
    if (m_lockProfileSelectActive && m_profiles.empty()) {
        m_lockProfileSelectActive = false;
        m_lockEntryPending = true;
        if (m_profileCarousel)
            m_profileCarousel->hide();
    }

    // A lock requested during the deferred fast-return profile load waits here
    // so HOME is never an unlockable fallback while the picker is pending.
    if (m_lockEntryPending &&
        (!m_profileCarousel || !m_profileCarousel->isActive())) {
        m_lockEntryPending = false;
        m_lockEntryUid.reset();
        if (!m_profiles.empty())
            showLockProfileChooser();
        else
            enterLockView(m_lockEntryInstant);
    }
}

void WiiUMenuApp::refreshLockProfilesState() {
    if (!m_settings)
        return;

    std::vector<SettingsScreen::LockProfileState> states;
    states.reserve(m_profiles.size());
    for (const auto& profile : m_profiles) {
        SettingsScreen::LockProfileState state;
        state.uid = accountUidToHex(profile.uid);
        state.nickname = profile.nickname;
        lockCodeForUidHex(state.uid, state.enabled, state.code);
        states.push_back(std::move(state));
    }
    if (states.empty()) {
        SettingsScreen::LockProfileState state;
        state.nickname = nxui::I18n::instance().tr(
            "settings.lockscreen.all_users", "All users");
        lockCodeForUidHex(std::string(), state.enabled, state.code);
        states.push_back(std::move(state));
    }
    m_settings->setLockPadPreferredProfile(m_config.activeProfileUid);
    m_settings->setLockProfilesState(std::move(states));
}

void WiiUMenuApp::refreshProfileLockButton() {
    std::optional<AccountUid> locked;
    AccountUid lockedUid{};
    if (m_config.defaultProfileEnabled &&
        hexToAccountUid(m_config.defaultProfileUid, lockedUid))
        locked = lockedUid;

    if (m_profileLock) {
        const HomeProfile* match = nullptr;
        if (locked) {
            for (const auto& profile : m_profiles) {
                if (profile.uid.uid[0] == locked->uid[0] &&
                    profile.uid.uid[1] == locked->uid[1]) {
                    match = &profile;
                    break;
                }
            }
        }
        // A locked profile that was deleted from System Settings falls back
        // to the "ask" state without rewriting the user's config.
        if (match)
            m_profileLock->setLockedProfile(match->avatar, match->nickname);
        else
            m_profileLock->clearLockedProfile();
    }

    if (m_profileCarousel) {
        m_profileCarousel->setProfiles(
            m_profiles,
            m_profileCarousel->mode() == ProfileCarouselScreen::Mode::DefaultProfile &&
                m_profilesComplete && m_profiles.size() < 8);
        m_profileCarousel->setLockedUid(locked);
    }
    refreshProfileLockProtection();
}

void WiiUMenuApp::refreshProfileLockProtection() {
    if (!m_profileCarousel)
        return;
    std::vector<AccountUid> protectedProfiles;
    protectedProfiles.reserve(m_profiles.size());
    for (const auto& profile : m_profiles) {
        bool enabled = false;
        std::string code;
        lockCodeForUidHex(accountUidToHex(profile.uid), enabled, code);
        if (enabled)
            protectedProfiles.push_back(profile.uid);
    }
    m_profileCarousel->setLockProtectedProfiles(protectedProfiles);
}

void WiiUMenuApp::setLockedProfile(std::optional<AccountUid> uid, bool switchOwner) {
    m_config.defaultProfileEnabled = uid.has_value();
    m_config.defaultProfileUid = uid ? accountUidToHex(*uid) : std::string();
    // Lock reads the session profile's code at every entry. Changing the user
    // on HOME has to move the code too, or a manual Lock keeps asking for the
    // previous user's sequence until the next boot.
    if (uid)
        m_lockEntryUid = uid;
    // HOME, the launch account and the per-user settings owner are one choice.
    // Picking a different launch profile has to load that account's settings
    // too; selectActiveUser commits both ids in a single write so the next
    // session cannot disagree with itself.
    if (switchOwner && uid && m_config.activeProfileUid != m_config.defaultProfileUid) {
        if (m_configSaveFuture.valid()) {
            m_configSaveFuture.wait();
            try { m_configSaveFuture.get(); } catch (...) {}
        }
        if (m_config.selectActiveUser(m_config.defaultProfileUid)) {
            // Settings are read before the UI is built, so swap the activity.
            // The session is already unlocked: land on HOME, not Lock.
            restartForBootProfile(*uid, false);
            return;
        }
        DebugLog::log("[profiles] per-user settings switch failed; keeping current session");
    }
    m_config.save();
    refreshProfileLockButton();
    DebugLog::log("[profiles] launch profile %s", uid ? "locked" : "cleared");
}

void WiiUMenuApp::restartForBootProfile(AccountUid uid, bool enterLock) {
    auto next = std::make_unique<WiiUMenuApp>();
    next->setBootProfileChosen(uid, enterLock);
    next->setTutorialStartupFade(m_tutorialStartupFade);
#ifdef SWITCHU_MENU
    next->setRestartState(m_startupFailure, m_fastReturnRequested, m_startLocked,
                          m_launcher.suspendedTitleId(), m_launcher.isAppRunning());
#endif
    DebugLog::log("[profiles] reloading menu for newly selected account (lock=%d)",
                  enterLock ? 1 : 0);
    app().requestActivity(std::move(next));
}

void WiiUMenuApp::placeLayoutFlipButton() {
    // Removed from the top bar by request. The widget is hidden rather than
    // destroyed so every existing focus target stays a valid pointer.
    if (m_layoutFlip)
        m_layoutFlip->setVisible(false);
}

bool WiiUMenuApp::keepLayoutFlipFocus() const {
    return m_retainLayoutFlipFocus && m_layoutFlip && m_layoutFlip->isVisible();
}

void WiiUMenuApp::restoreLayoutFlipFocusIfNeeded() {
    if (!m_retainLayoutFlipFocus || !m_layoutFlip)
        return;
    // Wait out the layout morph so focus isn't stolen by icon rebuilds.
    if (m_grid && m_grid->isLayoutMorphing())
        return;
    if (m_layoutTransition.kind != LayoutTransitionKind::Idle)
        return;
    placeLayoutFlipButton();
    // Rebuild strip neighbors (flip LEFT/RIGHT) after the morph settles.
    wireProfileLockNavigation();
    if (m_layoutFlip->isVisible()) {
        focusManager().setFocus(m_layoutFlip.get());
        updateCursor();
    }
    m_retainLayoutFlipFocus = false;
}

void WiiUMenuApp::focusHomeGridFallback() {
    if (!m_grid || m_navigator.route() != switchu::navigation::Route::Home)
        return;
    if (auto* target = m_grid->focusManager().current();
        target && target->isFocusable() && target->isVisible()) {
        focusManager().setFocus(target);
        return;
    }
    for (int i = 0; i < static_cast<int>(m_grid->allIcons().size()); ++i) {
        if (!m_grid->focusGlobalIndex(i, true))
            continue;
        if (auto* cur = m_grid->focusManager().current()) {
            focusManager().setFocus(cur);
            return;
        }
    }
}

std::uint64_t WiiUMenuApp::mostRecentlyOpenedTitleId() const {
    std::uint64_t bestId = 0;
    std::uint64_t bestSeq = 0;
    for (const auto& entry : m_config.lastOpened) {
        if (entry.second >= bestSeq && entry.first != 0) {
            bestSeq = entry.second;
            bestId = entry.first;
        }
    }
    return bestId;
}

void WiiUMenuApp::ensureHomeTitleFocus(std::uint64_t preferredTitleId) {
    if (!m_grid)
        return;

    auto focusOk = [this]() {
        auto* cur = focusManager().current();
        return cur && cur->isFocusable() && cur->isVisible()
            && isCurrentFocusableWidget(cur);
    };

    if (preferredTitleId != 0 && focusTitle(preferredTitleId, true) && focusOk())
        return;

#ifdef SWITCHU_MENU
    const std::uint64_t suspended = m_launcher.suspendedTitleId();
    if (suspended != 0 && focusTitle(suspended, true) && focusOk())
        return;
#endif

    const std::uint64_t recent = mostRecentlyOpenedTitleId();
    if (recent != 0 && focusTitle(recent, true) && focusOk())
        return;

    if (auto* gridCur = m_grid->focusManager().current();
        gridCur && gridCur->isFocusable()) {
        focusManager().setFocus(gridCur);
        if (focusOk())
            return;
    }

    for (int i = 0; i < static_cast<int>(m_grid->allIcons().size()); ++i) {
        if (m_grid->focusGlobalIndex(i, true)) {
            if (auto* cur = m_grid->focusManager().current()) {
                focusManager().setFocus(cur);
                if (focusOk())
                    return;
            }
        }
    }
    DebugLog::log("[focus] ensureHomeTitleFocus failed layout=%d",
                  static_cast<int>(m_appLayoutMode));
}

void WiiUMenuApp::wireLayoutFlipNavigation() {
    if (!m_layoutFlip)
        return;
    auto* flip = m_layoutFlip.get();
    // UP/DOWN only — LEFT/RIGHT neighbors are owned by wireProfileLockNavigation
    // so this helper cannot clobber the chrome strip.
    flip->setCustomNavigation(nxui::FocusDirection::UP, flip);
    flip->removeAction(static_cast<uint64_t>(nxui::Button::DDown));
    flip->removeAction(static_cast<uint64_t>(nxui::Button::LStickD));
    flip->removeAction(static_cast<uint64_t>(nxui::Button::RStickD));
    flip->addDirectionAction(nxui::FocusDirection::DOWN, [this]() {
        focusHomeGridFallback();
    });
}

void WiiUMenuApp::applyConsoleBatteryStatus(int percent, bool charging) {
    percent = std::clamp(percent, 0, 100);
    const bool changed = percent != m_consoleBatteryPercent
        || charging != m_consoleBatteryCharging;
    m_consoleBatteryPercent = percent;
    m_consoleBatteryCharging = charging;
    m_consoleBatteryKnown = true;
    if (m_battery)
        m_battery->setBatteryStatus(static_cast<uint32_t>(percent), charging);
    if (m_switchHomeChrome)
        m_switchHomeChrome->setBattery(percent, charging);
    if (m_quickSettings)
        m_quickSettings->setBatteryStatus(percent, charging);
    if (m_lockScreen && m_lockViewActive)
        m_lockScreen->setBatteryStatus(percent, charging);
    if (!changed || !m_grid)
        return;
    for (const auto& icon : m_grid->allIcons()) {
        if (icon && icon->widgetType() == switchu::widgets::WidgetType::Batteries)
            icon->setConsoleBattery(percent, charging);
    }
}

void WiiUMenuApp::syncOrientationButtonState() {
    if (!m_orientationBtn)
        return;
    m_orientationBtn->setOrientation(
        homeOrientationFromString(m_config.homeOrientation));
}

void WiiUMenuApp::wireOrientationButtonNavigation() {
    if (!m_orientationBtn || !m_orientationBtn->isVisible())
        return;
    auto* orient = m_orientationBtn.get();
    orient->setCustomNavigation(nxui::FocusDirection::UP, orient);
    orient->removeAction(static_cast<uint64_t>(nxui::Button::DDown));
    orient->removeAction(static_cast<uint64_t>(nxui::Button::LStickD));
    orient->removeAction(static_cast<uint64_t>(nxui::Button::RStickD));
    orient->addDirectionAction(nxui::FocusDirection::DOWN, [this]() {
        focusHomeGridFallback();
    });
}

void WiiUMenuApp::wireProfileLockNavigation() {
    if (!m_profileLock)
        return;
    auto* lock = m_profileLock.get();
    // Portrait single-row uses side columns — treat nav like grid chrome.
    const bool lineStrip = m_appLayoutMode == AppLayoutMode::DynamicLine
        && !m_layoutMetrics.isPortrait();
    const auto& leftButtons = m_sidebar.leftButtons();
    const auto& rightButtons = m_sidebar.rightButtons();
    auto* flip = (m_layoutFlip && m_layoutFlip->isVisible()) ? m_layoutFlip.get() : nullptr;
    auto* orient = (m_orientationBtn && m_orientationBtn->isVisible())
        ? m_orientationBtn.get() : nullptr;
    auto* battery = (m_battery && m_battery->isVisible()) ? m_battery.get() : nullptr;
    nxui::Widget* firstLeft = leftButtons.empty() ? nullptr : leftButtons.front().get();
    nxui::Widget* lastLeft = leftButtons.empty() ? nullptr : leftButtons.back().get();
    nxui::Widget* firstRight = rightButtons.empty() ? nullptr : rightButtons.front().get();
    nxui::Widget* lastRight = rightButtons.empty() ? nullptr : rightButtons.back().get();

    // UP from tiles: Orientation first when enabled, else Change View, else profile.
    nxui::Widget* chromeUp = orient
        ? static_cast<nxui::Widget*>(orient)
        : (flip ? static_cast<nxui::Widget*>(flip)
                : static_cast<nxui::Widget*>(lock));

    lock->setCustomNavigation(nxui::FocusDirection::LEFT, lock);
    lock->setCustomNavigation(nxui::FocusDirection::UP, lock);
    lock->setCustomNavigation(nxui::FocusDirection::DOWN, nullptr);
    lock->removeAction(static_cast<uint64_t>(nxui::Button::DDown));
    lock->removeAction(static_cast<uint64_t>(nxui::Button::LStickD));
    lock->removeAction(static_cast<uint64_t>(nxui::Button::RStickD));

    if (battery) {
        battery->setCustomNavigation(nxui::FocusDirection::UP, battery);
        battery->setCustomNavigation(nxui::FocusDirection::RIGHT, battery);
        battery->removeAction(static_cast<uint64_t>(nxui::Button::DDown));
        battery->removeAction(static_cast<uint64_t>(nxui::Button::LStickD));
        battery->removeAction(static_cast<uint64_t>(nxui::Button::RStickD));
    }

    wireLayoutFlipNavigation();
    wireOrientationButtonNavigation();

    if (lineStrip) {
        // Strip: [profile] → [left…] → [orient?] → [flip] → [right…] → [battery]
        nxui::Widget* lockRight = firstLeft
            ? firstLeft
            : (orient ? static_cast<nxui::Widget*>(orient)
                      : (flip ? static_cast<nxui::Widget*>(flip)
                              : (battery ? static_cast<nxui::Widget*>(battery)
                                         : static_cast<nxui::Widget*>(lock))));
        lock->setCustomNavigation(nxui::FocusDirection::RIGHT, lockRight);
        m_sidebar.setDynamicLineProfileTarget(lock);
        m_sidebar.setDynamicLineBatteryTarget(battery);

        nxui::Widget* afterLeft = orient
            ? static_cast<nxui::Widget*>(orient)
            : (flip ? static_cast<nxui::Widget*>(flip)
                    : (firstRight ? firstRight
                                  : (battery ? static_cast<nxui::Widget*>(battery)
                                             : lastLeft)));
        if (lastLeft && afterLeft)
            lastLeft->setCustomNavigation(nxui::FocusDirection::RIGHT, afterLeft);

        if (orient) {
            orient->setCustomNavigation(nxui::FocusDirection::LEFT,
                lastLeft ? lastLeft : static_cast<nxui::Widget*>(lock));
            nxui::Widget* orientRight = flip
                ? static_cast<nxui::Widget*>(flip)
                : (firstRight ? firstRight
                              : (battery ? static_cast<nxui::Widget*>(battery)
                                         : static_cast<nxui::Widget*>(orient)));
            orient->setCustomNavigation(nxui::FocusDirection::RIGHT, orientRight);
            if (!flip && firstRight)
                firstRight->setCustomNavigation(nxui::FocusDirection::LEFT, orient);
        }

        if (flip) {
            flip->setCustomNavigation(nxui::FocusDirection::LEFT,
                orient ? static_cast<nxui::Widget*>(orient)
                       : (lastLeft ? lastLeft : static_cast<nxui::Widget*>(lock)));
            nxui::Widget* flipRight = firstRight
                ? firstRight
                : (battery ? static_cast<nxui::Widget*>(battery)
                           : static_cast<nxui::Widget*>(flip));
            flip->setCustomNavigation(nxui::FocusDirection::RIGHT, flipRight);
            if (firstRight)
                firstRight->setCustomNavigation(nxui::FocusDirection::LEFT, flip);
        }

        if (battery) {
            nxui::Widget* batteryLeft = lastRight
                ? lastRight
                : (flip ? static_cast<nxui::Widget*>(flip)
                        : (orient ? static_cast<nxui::Widget*>(orient)
                                  : static_cast<nxui::Widget*>(lock)));
            battery->setCustomNavigation(nxui::FocusDirection::LEFT, batteryLeft);
            if (lastRight)
                lastRight->setCustomNavigation(nxui::FocusDirection::RIGHT, battery);
            battery->addDirectionAction(nxui::FocusDirection::DOWN, [this]() {
                focusHomeGridFallback();
            });
        }

        lock->addDirectionAction(nxui::FocusDirection::DOWN, [this]() {
            focusHomeGridFallback();
        });
        if (m_grid)
            m_grid->setDynamicLineUpTarget(chromeUp);
        m_sidebar.setDynamicLineUpTarget(nullptr);
    } else {
        // Grid chrome: [profile] ↔ [orient?] ↔ [flip] ↔ [battery]
        // (orient sits left of clock; flip stays right of clock.)
        // DOWN from profile → left column; DOWN from battery → right column.
        m_sidebar.setDynamicLineProfileTarget(nullptr);
        m_sidebar.setDynamicLineBatteryTarget(nullptr);
        lock->setCustomNavigation(nxui::FocusDirection::RIGHT,
                                  orient ? static_cast<nxui::Widget*>(orient)
                                         : (flip ? static_cast<nxui::Widget*>(flip)
                                                 : (battery ? static_cast<nxui::Widget*>(battery)
                                                            : nullptr)));
        if (orient) {
            orient->setCustomNavigation(nxui::FocusDirection::LEFT,
                                        static_cast<nxui::Widget*>(lock));
            orient->setCustomNavigation(nxui::FocusDirection::RIGHT,
                flip ? static_cast<nxui::Widget*>(flip)
                     : (battery ? static_cast<nxui::Widget*>(battery)
                                : static_cast<nxui::Widget*>(orient)));
        }
        if (flip) {
            flip->setCustomNavigation(nxui::FocusDirection::LEFT,
                orient ? static_cast<nxui::Widget*>(orient)
                       : static_cast<nxui::Widget*>(lock));
            flip->setCustomNavigation(nxui::FocusDirection::RIGHT,
                battery ? static_cast<nxui::Widget*>(battery)
                        : static_cast<nxui::Widget*>(flip));
        }
        if (battery) {
            battery->setCustomNavigation(nxui::FocusDirection::LEFT,
                                         flip ? static_cast<nxui::Widget*>(flip)
                                              : (orient ? static_cast<nxui::Widget*>(orient)
                                                        : static_cast<nxui::Widget*>(lock)));
            if (firstRight) {
                battery->setCustomNavigation(nxui::FocusDirection::DOWN, firstRight);
                firstRight->setCustomNavigation(nxui::FocusDirection::UP, battery);
            } else {
                battery->setCustomNavigation(nxui::FocusDirection::DOWN, nullptr);
                battery->addDirectionAction(nxui::FocusDirection::DOWN, [this]() {
                    focusHomeGridFallback();
                });
            }
        }
        if (firstLeft) {
            lock->setCustomNavigation(nxui::FocusDirection::DOWN, firstLeft);
            firstLeft->setCustomNavigation(nxui::FocusDirection::UP, lock);
        }
        if (m_grid)
            m_grid->setDynamicLineUpTarget(chromeUp);
    }
}

void WiiUMenuApp::loadNextProfile() {
    if (m_pendingProfileIndex >= m_pendingProfileUids.size())
        return;

    const AccountUid uid = m_pendingProfileUids[m_pendingProfileIndex++];
    AccountProfile profile{};
    if (R_SUCCEEDED(accountGetProfile(&profile, uid))) {
        HomeProfile entry;
        entry.uid = uid;

        AccountProfileBase base{};
        AccountUserData userData{};
        if (R_SUCCEEDED(accountProfileGet(&profile, &userData, &base)))
            entry.nickname = base.nickname;

        u32 imgSize = 0;
        if (R_SUCCEEDED(accountProfileGetImageSize(&profile, &imgSize)) && imgSize > 0) {
            std::vector<uint8_t> imgBuf(imgSize);
            u32 realSize = 0;
            if (R_SUCCEEDED(accountProfileLoadImage(&profile, imgBuf.data(), imgSize, &realSize))
                    && realSize > 0) {
                auto avatar = std::make_shared<nxui::Texture>();
                if (avatar->loadFromMemory(app().gpu(), app().renderer(),
                                           imgBuf.data(), realSize, 256))
                    entry.avatar = std::move(avatar);
            }
        }

        accountProfileClose(&profile);
        m_profiles.push_back(std::move(entry));
        refreshProfileLockButton();
    }

    if (m_pendingProfileIndex >= m_pendingProfileUids.size())
        finishProfileLoading();
}

float WiiUMenuApp::homeGridRectW() const {
    return m_layoutMetrics.logicalW();
}

float WiiUMenuApp::homeGridRectH() const {
    float height = m_layoutMetrics.isPortrait()
        ? std::max(1.f, m_layoutMetrics.logicalH() - kGridRectY - 60.f)
        : kGridRectH;
    // Grid presets fill their band edge to edge, so lift the bottom above the
    // info card. Single-row presets keep the band and cap the tile scale in
    // applyIconPresentation instead, which keeps the coverflow centred.
    if (m_config.showInfoCard && m_openFolderId == 0
        && m_appLayoutMode == AppLayoutMode::Grid) {
        const float limit = homeInfoCardTop() - kInfoCardGap;
        height = std::min(height, std::max(1.f, limit - kGridRectY));
    }
    return height;
}

WiiUMenuApp::GridLayoutMetrics WiiUMenuApp::computeGridLayoutMetrics() const {
    const int cols = effectiveGridColumns();
    const int rows = effectiveGridRows();
    return computeGridLayoutMetrics(cols, rows);
}

WiiUMenuApp::GridLayoutMetrics WiiUMenuApp::computeGridLayoutMetrics(int cols,
                                                                      int rows) const {
    cols = std::clamp(cols, 1, 8);
    // Folders in portrait can be 4×6 (Large); HOME stays ≤5 via activeGridRows.
    rows = std::clamp(rows, 1, 8);

    const float baseGridW = cols * kGridBaseCellW + (cols - 1) * kGridBasePadX;
    const float baseGridH = rows * kGridBaseCellH + (rows - 1) * kGridBasePadY;

    // The fixed grid presets keep their applet and pinned shortcuts in side
    // columns. Reserve that gutter here as well, so enlarging tiles can never
    // push a column into a shortcut or shrink a shortcut into the tiles.
    const float gridRectW = homeGridRectW();
    const float gridRectH = homeGridRectH();
    // Portrait keeps a narrower shortcut gutter: the tall canvas has no side
    // columns to defend, only the touch margin the side buttons need.
    float sideMargin = m_layoutMetrics.isPortrait() ? 100.f : kGridSafeSideMargin;
    if (m_appLayoutMode == AppLayoutMode::Grid && m_openFolderId == 0
        && !m_layoutMetrics.isPortrait())
        sideMargin = std::max(sideMargin,
            SidebarManager::sideGutterWidth(m_config.sidebarScale,
                                            m_config.shortcutLayout));
    const float safeW = std::max(1.f, gridRectW - (sideMargin * 2.f));
    const float safeH = std::max(1.f, gridRectH - (kGridSafeTopBottomMargin * 2.f));

    // List spends the whole band on five wide rows instead of square cells.
    // IconGrid::setRowLayout makes each 1x1 tile fill its slot; this only has
    // to divide the safe area into bands.
    if (m_appLayoutMode == AppLayoutMode::Grid && m_openFolderId == 0
        && m_homeLayout == HomeLayoutPreset::WiiU) {
        // Wii U HOME: square glossy tiles with a narrow white gutter. The
        // user can change the icon count (3..6 columns, 2..4 rows); the tiles
        // scale to fit the same band so the wall always fills the screen.
        GridLayoutMetrics wiiu;
        const float gap = 20.f;
        const nxui::Rect band = homeGridRect();
        const float availW = std::max(120.f, band.width - 120.f);
        const float availH = std::max(80.f, band.height - 12.f);
        const float tileW = (availW - static_cast<float>(cols - 1) * gap)
            / static_cast<float>(cols);
        const float tileH = (availH - static_cast<float>(rows - 1) * gap)
            / static_cast<float>(rows);
        float tile = std::floor(std::min({tileW, tileH, 176.f}));
        tile = std::clamp(tile, 72.f, 176.f);
        wiiu.cellW = tile;
        wiiu.cellH = tile;
        wiiu.padX = gap;
        wiiu.padY = gap;
        return wiiu;
    }
    if (m_appLayoutMode == AppLayoutMode::Grid && m_openFolderId == 0
        && m_homeLayout == HomeLayoutPreset::Wii) {
        // Wii Menu: 4 x 3 wide channels, ~16:9 aspect, matching the real
        // Wii channel wall (242 x 132 at 1280 x 720).
        GridLayoutMetrics wii;
        wii.cellW = 242.f;
        wii.cellH = 132.f;
        wii.padX = 20.f;
        wii.padY = 16.f;
        return wii;
    }
    if (m_appLayoutMode == AppLayoutMode::Grid && m_openFolderId == 0
        && m_homeLayout == HomeLayoutPreset::List
        && !m_layoutMetrics.isPortrait()) {
        GridLayoutMetrics list;
        list.padX = std::max(6.f, kGridBasePadX * 0.7f);
        list.padY = std::max(6.f, kGridBasePadY * 0.7f);
        list.cellW = std::max(88.f, (safeW - (cols - 1) * list.padX) / cols);
        list.cellH = std::max(56.f, (safeH - (rows - 1) * list.padY) / rows);
        return list;
    }

    const float scaleW = safeW / baseGridW;
    const float scaleH = safeH / baseGridH;
    // The newer sparse presets have far fewer cells than the 5x3 baseline;
    // let them grow past 1.0 so their tiles fill the band instead of sitting
    // small in the middle of it. Clamping below still keeps them inside it.
    float maxScale = 1.f;
    switch (m_homeLayout) {
        case HomeLayoutPreset::Deck:
        case HomeLayoutPreset::Cover: maxScale = 1.35f; break;
        case HomeLayoutPreset::Metro: maxScale = 1.15f; break;
        default: break;
    }
    const float scale = std::min(maxScale, std::min(scaleW, scaleH));

    GridLayoutMetrics m;
    // User tile size. 100% keeps the density-fitted cells; above 100% grows
    // into the safe margins but never past the grid rect.
    const float userScale = std::clamp(m_config.iconScale, 70, 130) / 100.f;
    // Icon spacing scales the fitted gap; negative tightens it, positive opens it.
    const float spacingScale = std::max(0.2f, 1.f + m_config.iconSpacing / 100.f);
    m.padX = std::max(4.f, kGridBasePadX * scale * spacingScale);
    m.padY = std::max(4.f, kGridBasePadY * scale * spacingScale);
    m.cellW = std::max(88.f, kGridBaseCellW * scale * userScale);
    m.cellH = std::max(88.f, kGridBaseCellH * scale * userScale);
    const float maxCellW = (gridRectW - sideMargin * 2.f
                            - (cols - 1) * m.padX) / cols;
    const float maxCellH = (gridRectH - (rows - 1) * m.padY) / rows;
    m.cellW = std::min(m.cellW, std::max(88.f, maxCellW));
    m.cellH = std::min(m.cellH, std::max(88.f, maxCellH));
    return m;
}

std::pair<int, int> WiiUMenuApp::folderGridDimensions(std::uint32_t folderId) const {
    const auto* folder = m_folderStore.find(folderId);
    const int size = folder ? std::clamp(folder->sizeIndex, 0, 2) : 1;
    switch (size) {
        case 0: return {4, 2};
        case 2: return {6, 4};
        default: return {5, 3};
    }
}

std::pair<int, int> WiiUMenuApp::folderViewDimensions(std::uint32_t folderId) const {
    const auto stored = folderGridDimensions(folderId);
    if (!m_layoutMetrics.isPortrait())
        return stored;
    // Landscape 4×2 / 5×3 / 6×4. Large (24 tiles) was 3×8 — too chunky in
    // portrait; use 4×6. Small/Medium stay 3×N.
    if (stored.first == 6 && stored.second == 4)
        return {4, 6};
    const int tiles = std::max(1, stored.first * stored.second);
    constexpr int kPortraitCols = 3;
    const int rows = std::max(2, (tiles + kPortraitCols - 1) / kPortraitCols);
    return {kPortraitCols, rows};
}

static std::vector<std::uint64_t> compactGridSlots(
    const std::vector<std::uint64_t>& slots, int cols, int rows, int perPage,
    const std::function<std::pair<int, int>(std::uint64_t)>& spanOf,
    const std::function<bool(std::uint64_t)>& keep);

void WiiUMenuApp::reflowHomeGrid() {
    if (!m_grid)
        return;

    // Folder-aware models include synthetic entries which must never be sent
    // to the icon loader as application title IDs. Rebuild them through the
    // same composition path used at startup when grid dimensions change.
    if (m_openFolderId != 0) {
        std::uint64_t focused = 0;
        if (auto* current = m_grid->focusManager().current();
            current && current->tag() == "glossy_icon")
            focused = static_cast<GlossyIcon*>(current)->titleId();
        if (focused == 0) {
            const int index = m_grid->focusedGlobalIndex();
            if (index >= 0 && index < m_model.count())
                focused = m_model.at(index).titleId;
        }
        applyDisplayModel(buildOpenFolderModel(m_openFolderId), focused, false);
        return;
    }
    if (!m_allApps.empty()) {
        std::uint64_t focused = 0;
        if (auto* current = m_grid->focusManager().current();
            current && current->tag() == "glossy_icon")
            focused = static_cast<GlossyIcon*>(current)->titleId();
        // Changing an order from Settings moves focus off the grid. Without
        // this the rebuilt grid parked on the first icon, so returning to HOME
        // felt like the selected game had been reset. Keep the grid's last
        // cursor instead.
        if (focused == 0) {
            const int index = m_grid->focusedGlobalIndex();
            if (index >= 0 && index < m_model.count())
                focused = m_model.at(index).titleId;
        }
        applyDisplayModel(buildRootFolderModel(), focused, false);
        if (m_layoutDirty) saveMenuLayout();
        return;
    }

    const int oldFocusedIndex = m_grid->focusedGlobalIndex();
    const int oldPage = m_grid->currentPage();
    uint64_t focusedTitleId = 0;
    if (oldFocusedIndex >= 0 && oldFocusedIndex < m_model.count())
        focusedTitleId = m_model.at(oldFocusedIndex).titleId;

    std::unordered_map<uint64_t, AppEntry> byId;
    std::vector<uint64_t> appOrder;
    byId.reserve((size_t)std::max(0, m_model.count()));
    appOrder.reserve((size_t)std::max(0, m_model.count()));
    for (const auto& entry : m_model.entries()) {
        if (entry.titleId == 0 || byId.count(entry.titleId))
            continue;
        appOrder.push_back(entry.titleId);
        byId.emplace(entry.titleId, entry);
    }

    if (portraitLayoutDerived())
        refreshDerivedPortraitLayout();
    std::vector<uint64_t> slots = viewLayoutSlots();
    if (slots.empty())
        slots = appOrder;

    std::unordered_set<uint64_t> placed;
    placed.reserve(byId.size());
    for (auto& slotTid : slots) {
        if (slotTid == 0)
            continue;
        if (!byId.count(slotTid) || placed.count(slotTid)) {
            slotTid = 0;
            continue;
        }
        placed.insert(slotTid);
    }

    for (uint64_t tid : appOrder) {
        if (placed.count(tid))
            continue;

        auto emptyIt = std::find(slots.begin(), slots.end(), 0);
        if (emptyIt != slots.end())
            *emptyIt = tid;
        else
            slots.push_back(tid);
        placed.insert(tid);
    }

    const int cols = effectiveGridColumns();
    const int rows = effectiveGridRows();
    const int perPage = std::max(1, cols * rows);
    slots = compactGridSlots(slots, cols, rows, perPage,
        [&](std::uint64_t id) {
            auto it = byId.find(id);
            if (it == byId.end())
                return std::pair<int, int>{1, 1};
            return std::pair<int, int>{std::max(1, it->second.widgetColumns),
                                       std::max(1, it->second.widgetRows)};
        },
        [&](std::uint64_t id) { return byId.count(id) > 0; });

    if (portraitLayoutDerived()) {
        m_derivedPortraitSlots = slots;
    } else if (m_layoutMetrics.isPortrait() && m_config.separatePortraitLayout) {
        if (slots != m_portraitLayoutSlots) {
            m_portraitLayoutSlots = std::move(slots);
            slots = m_portraitLayoutSlots;
            m_layoutDirty = true;
        }
    } else if (slots != m_layoutSlots) {
        m_layoutSlots = slots;
        m_layoutDirty = true;
    }

    std::vector<int> covered(slots.size(), -1);
    for (int index = 0; index < static_cast<int>(slots.size()); ++index) {
        auto found = byId.find(slots[static_cast<std::size_t>(index)]);
        if (found == byId.end() || slots[static_cast<std::size_t>(index)] == 0)
            continue;
        const int spanColumns = std::clamp(
            std::max(1, found->second.widgetColumns), 1, cols);
        const int spanRows = std::clamp(
            std::max(1, found->second.widgetRows), 1, rows);
        if (spanColumns == 1 && spanRows == 1)
            continue;
        const int local = index % perPage;
        if (local % cols + spanColumns > cols || local / cols + spanRows > rows)
            continue;
        covered[static_cast<std::size_t>(index)] = index;
        for (int dy = 0; dy < spanRows; ++dy)
            for (int dx = 0; dx < spanColumns; ++dx) {
                const int cell = index + dy * cols + dx;
                if (cell != index && cell < static_cast<int>(slots.size()) &&
                    covered[static_cast<std::size_t>(cell)] < 0)
                    covered[static_cast<std::size_t>(cell)] = index;
            }
    }

    GridModel rebuiltModel;
    for (int index = 0; index < static_cast<int>(slots.size()); ++index) {
        if (covered[static_cast<std::size_t>(index)] >= 0 &&
            covered[static_cast<std::size_t>(index)] != index) {
            AppEntry continuation;
            continuation.kind = GridEntryKind::WidgetContinuation;
            rebuiltModel.addEntry(std::move(continuation));
            continue;
        }
        const uint64_t tid = slots[static_cast<std::size_t>(index)];
        if (tid == 0) {
            rebuiltModel.addEntry(AppEntry{});
            continue;
        }

        auto it = byId.find(tid);
        if (it != byId.end())
            rebuiltModel.addEntry(it->second);
        else
            rebuiltModel.addEntry(AppEntry{});
    }

    std::vector<std::shared_ptr<GlossyIcon>> icons;
    icons.reserve((size_t)std::max(0, rebuiltModel.count()));
    const auto& oldIcons = m_grid->allIcons();
    for (int i = 0; i < rebuiltModel.count(); ++i) {
        if (i < (int)oldIcons.size() && oldIcons[i] &&
            i < m_model.count() &&
            m_model.at(i).titleId == rebuiltModel.at(i).titleId) {
            icons.push_back(oldIcons[i]);
            if (rebuiltModel.at(i).isFolder()) {
                const auto& entry = rebuiltModel.at(i);
                oldIcons[i]->setFolderPreviewCount(entry.folderPreviewCount);
                oldIcons[i]->setFolderColorIndex(entry.folderColorIndex);
                oldIcons[i]->setFolderCoverTitleId(entry.folderCoverTitleId);
                oldIcons[i]->setFolderStyleIndex(m_config.folderStyle);
                oldIcons[i]->setFolderShowCover(m_config.folderShowCover);
                oldIcons[i]->setGridSpan(entry.widgetColumns, entry.widgetRows);
                const bool tallPosterTile = switchu::widgets::isTallPosterGameTile(
                    entry.widgetColumns, entry.widgetRows);
                oldIcons[i]->setPosterFrame(
                    (preferHomePosters() || tallPosterTile)
                    && SteamGridDbManager::hasPoster(entry.titleId));
                const bool landscapeTile = switchu::widgets::isLandscapeWideGameTile(
                    entry.widgetColumns, entry.widgetRows);
                if (m_appLayoutMode == AppLayoutMode::Grid
                    && (landscapeTile || tallPosterTile)
                    && (SteamGridDbManager::hasPoster(entry.titleId)
                        || SteamGridDbManager::hasGridWide(entry.titleId)
                        || SteamGridDbManager::hasHeroPresentation(entry.titleId))) {
                    ensureGameArtwork(entry.titleId);
                }
                oldIcons[i]->setWideGameTextures(nullptr, nullptr);
                oldIcons[i]->setTallGamePoster(nullptr);
            }
        } else {
            auto icon = makeIcon(rebuiltModel.at(i));
            icon->setBaseColor(m_theme.iconDefault);
            icons.push_back(std::move(icon));
        }
    }

    m_model = std::move(rebuiltModel);
    syncSingleRowPosterPresentation(false);
    std::vector<uint64_t> reflowedTitleIds;
    reflowedTitleIds.reserve((size_t)std::max(0, m_model.count()));
    for (int i = 0; i < m_model.count(); ++i)
        reflowedTitleIds.push_back(m_model.at(i).titleId);
    m_iconStreamer.reconcileTitleIds(reflowedTitleIds);

    // Pack + view share activeGrid* (portrait transpose / demote-to-fit).
    const int viewCols = activeGridColumns();
    const int viewRows = activeGridRows();
    GridLayoutMetrics gridMetrics = computeGridLayoutMetrics(viewCols, viewRows);
    m_grid->setSlideTransition(m_config.pageTransitionMode == 0);
    m_grid->setup(std::move(icons), viewCols, viewRows,
                  gridMetrics.cellW, gridMetrics.cellH,
                  gridMetrics.padX, gridMetrics.padY);

    int targetIndex = -1;
    if (focusedTitleId != 0)
        targetIndex = findTitleIndex(focusedTitleId);
    if (targetIndex < 0 && oldFocusedIndex >= 0 && m_model.count() > 0)
        targetIndex = std::clamp(oldFocusedIndex, 0, m_model.count() - 1);

    if (targetIndex >= 0)
        m_grid->focusGlobalIndex(targetIndex);
    else
        m_grid->setPage(oldPage);

    for (auto* icon : m_grid->pageIcons()) {
        if (icon)
            icon->forceVisible();
    }

    m_iconStreamer.onPageChanged(m_grid->currentPage(), m_grid->iconsPerPage(),
                                 app().gpu(), app().renderer(),
                                 m_grid->allIcons());

    const bool overlayActive =
        (m_dialog && m_dialog->isActive()) ||
        (m_themeShop && m_themeShop->isActive()) ||
        (m_settings && m_settings->isActive()) ||
        (m_userSelect && m_userSelect->isActive());
    if (!overlayActive) {
        if (auto* cur = m_grid->focusManager().current())
            focusManager().setFocus(cur);
        updateCursor();
    }

    DebugLog::log("[grid] reflowed layout cols=%d rows=%d apps=%d page=%d",
                  cols, rows, m_model.count(), m_grid->currentPage());
}

switchu::widgets::WidgetSize WiiUMenuApp::fitHomeTileSize(switchu::widgets::WidgetSize size) const {
    if (!m_layoutMetrics.isPortrait())
        return size;
    const auto fitted = m_layoutMetrics.fitSpan(size.columns, size.rows);
    return switchu::widgets::WidgetSize{fitted.first, fitted.second};
}

void WiiUMenuApp::applyHomeOrientationState(bool persist) {
    applyHomeOrientation(homeOrientationFromString(m_config.homeOrientation), persist);
}

void WiiUMenuApp::applyHomeOrientation(HomeOrientation orientation, bool persist) {
    const bool wasPortrait = m_layoutMetrics.isPortrait();
    const bool nowPortrait = homeOrientationIsPortrait(orientation);

    if (wasPortrait != nowPortrait && m_config.separatePortraitLayout
        && !m_layoutSlots.empty()) {
        if (nowPortrait) {
            m_landscapeLayoutSlots = m_layoutSlots;
            if (!m_portraitLayoutSlots.empty())
                m_layoutSlots = m_portraitLayoutSlots;
        } else {
            m_portraitLayoutSlots = m_layoutSlots;
            if (!m_landscapeLayoutSlots.empty())
                m_layoutSlots = m_landscapeLayoutSlots;
        }
        m_layoutDirty = true;
    }

    m_layoutMetrics.orientation = orientation;
    const auto display = static_cast<nxui::DisplayOrientation>(orientation);
    app().renderer().setLayoutOrientation(display, m_layoutMetrics.logicalW(),
                                          m_layoutMetrics.logicalH());
    app().input().setDisplayOrientation(display, m_layoutMetrics.logicalW(),
                                        m_layoutMetrics.logicalH());

    // Chrome, layers, HUD and every overlay size themselves from the logical
    // canvas. Without this reflow the rotate kept 1280x720 rects: the shortcut
    // strip still used its landscape anchors (the right group landed off the
    // panel), and the wallpaper / overlay layers clipped the tall canvas.
    reflowHomeShell();
    syncOrientationButtonState();

    if (persist) {
        m_config.homeOrientation = homeOrientationToString(orientation);
        m_config.save();
    }

    if (m_grid)
        reflowHomeGrid();
    applyTitlePillLayout();
    syncGridShortcutInsets();
    wireOrientationButtonNavigation();

    DebugLog::log("[home] orientation %s canvas %.0fx%.0f grid %dx%d",
                  homeOrientationToString(orientation),
                  m_layoutMetrics.logicalW(), m_layoutMetrics.logicalH(),
                  effectiveGridColumns(), effectiveGridRows());
}

void WiiUMenuApp::cycleHomeOrientation() {
    const std::uint8_t mask = sanitizeHomeOrientationCycle(
        static_cast<std::uint8_t>(m_config.homeOrientationCycle),
        m_layoutMetrics.orientation, true);
    const HomeOrientation next = nextHomeOrientation(m_layoutMetrics.orientation, mask);
    if (next == m_layoutMetrics.orientation)
        return;
    applyHomeOrientation(next, true);
}

void WiiUMenuApp::loadMenuLayout() {
    m_layoutSlots.clear();
    m_portraitLayoutSlots.clear();
    m_gameSizes.clear();
    m_gameAspects.clear();

    std::ifstream f(kLayoutPath);
    if (!f.is_open())
        return;

    nlohmann::json j;
    try {
        f >> j;
    } catch (...) {
        return;
    }

    if (const auto sizes = j.find("gameSizes");
        sizes != j.end() && sizes->is_array()) {
        for (const auto& item : *sizes) {
            if (!item.is_object()) continue;
            std::uint64_t titleId = 0;
            const std::string encoded = item.value("titleId", std::string());
            if (!hexToTitleId(encoded, titleId) || titleId == 0) continue;
            const int columns = item.value("columns", 1);
            const int rows = item.value("rows", 1);
            // 3x2 retired (wide SGDB grid cropped poorly) — fold into 2x2.
            if (columns == 3 && rows == 2) {
                m_gameSizes[titleId] = {2, 2};
                continue;
            }
            if ((columns == 1 && rows == 1) ||
                (columns == 2 && (rows == 1 || rows == 2 || rows == 3)) ||
                (columns == 4 && rows == 2))
                m_gameSizes[titleId] = {columns, rows};
        }
    }

    if (const auto aspects = j.find("gameAspects");
        aspects != j.end() && aspects->is_array()) {
        for (const auto& item : *aspects) {
            if (!item.is_object()) continue;
            std::uint64_t titleId = 0;
            const std::string encoded = item.value("titleId", std::string());
            if (!hexToTitleId(encoded, titleId) || titleId == 0) continue;
            m_gameAspects[titleId] = std::clamp(item.value("aspect", 2), 0, 3);
        }
    }

    auto it = j.find("slots");
    if (it == j.end() || !it->is_array())
        return;

    for (const auto& v : *it) {
        uint64_t tid = 0;
        if (v.is_string()) {
            std::string s = v.get<std::string>();
            if (!hexToTitleId(s, tid))
                tid = 0;
        } else if (v.is_number_unsigned()) {
            tid = v.get<uint64_t>();
        } else if (v.is_number_integer()) {
            auto raw = v.get<int64_t>();
            tid = raw > 0 ? (uint64_t)raw : 0;
        }
        m_layoutSlots.push_back(tid);
    }

    // Separate portrait arrangement written beside the landscape one.
    if (const auto portrait = j.find("portraitSlots");
        portrait != j.end() && portrait->is_array()) {
        for (const auto& v : *portrait) {
            uint64_t tid = 0;
            if (v.is_string()) {
                std::string s = v.get<std::string>();
                if (!hexToTitleId(s, tid))
                    tid = 0;
            } else if (v.is_number_unsigned()) {
                tid = v.get<uint64_t>();
            } else if (v.is_number_integer()) {
                auto raw = v.get<int64_t>();
                tid = raw > 0 ? (uint64_t)raw : 0;
            }
            m_portraitLayoutSlots.push_back(tid);
        }
    }

    // Booting straight into a folded HOME shows the portrait arrangement right
    // away instead of waiting for the first orientation change.
    if (m_layoutMetrics.isPortrait() && m_config.separatePortraitLayout
        && !m_portraitLayoutSlots.empty()) {
        m_landscapeLayoutSlots = m_layoutSlots;
        m_layoutSlots = m_portraitLayoutSlots;
    }
}

void WiiUMenuApp::saveMenuLayout() {
    std::error_code ec;
    std::filesystem::create_directory("sdmc:/config", ec);
    ec.clear();
    std::filesystem::create_directory("sdmc:/config/SwitchU", ec);

    auto writeSlots = [&](const char* key, const std::vector<std::uint64_t>& slots,
                          nlohmann::json& j) {
        j[key] = nlohmann::json::array();
        for (uint64_t tid : slots) {
            if (tid == 0)
                j[key].push_back("0");
            else
                j[key].push_back(titleIdToHex(tid));
        }
    };

    nlohmann::json j;
    j["version"] = 1;
    // The active vector depends on which way HOME is folded; keep both so the
    // landscape arrangement survives a session spent in portrait.
    std::vector<uint64_t> landscapeSlots = m_layoutSlots;
    std::vector<uint64_t> portraitSlots;
    if (m_config.separatePortraitLayout) {
        if (m_layoutMetrics.isPortrait())
            portraitSlots = m_layoutSlots;
        else
            portraitSlots = m_portraitLayoutSlots;
        if (m_layoutMetrics.isPortrait() && !m_landscapeLayoutSlots.empty())
            landscapeSlots = m_landscapeLayoutSlots;
    }
    j["slots"] = nlohmann::json::array();
    for (uint64_t tid : landscapeSlots) {
        if (tid == 0)
            j["slots"].push_back("0");
        else
            j["slots"].push_back(titleIdToHex(tid));
    }
    j["portraitSlots"] = nlohmann::json::array();
    for (uint64_t tid : portraitSlots) {
        if (tid == 0)
            j["portraitSlots"].push_back("0");
        else
            j["portraitSlots"].push_back(titleIdToHex(tid));
    }
    j["gameSizes"] = nlohmann::json::array();
    for (const auto& [titleId, size] : m_gameSizes) {
        if (size == switchu::widgets::WidgetSize{1, 1}) continue;
        j["gameSizes"].push_back({
            {"titleId", titleIdToHex(titleId)},
            {"columns", size.columns},
            {"rows", size.rows},
        });
    }
    j["gameAspects"] = nlohmann::json::array();
    for (const auto& [titleId, aspect] : m_gameAspects) {
        if (titleId == 0 || aspect < 0 || aspect > 3) continue;
        j["gameAspects"].push_back({
            {"titleId", titleIdToHex(titleId)},
            {"aspect", aspect},
        });
    }

    std::ofstream f(kLayoutPath, std::ios::trunc);
    if (!f.is_open())
        return;
    f << j.dump(2);
    m_layoutDirty = false;
}

void WiiUMenuApp::beginHomeLayoutHold() {
    if (m_homeLayoutHoldActive || m_layoutSlots.empty())
        return;
    // Persist what is on screen before any settings row can trigger a reflow
    // (grid dimensions, icon presentation, docked overrides) behind the panel.
    saveMenuLayout();
    m_homeLayoutHold = m_layoutSlots;
    m_homeLayoutHoldActive = true;
    DebugLog::log("[layout] hold begin slots=%d",
                  static_cast<int>(m_homeLayoutHold.size()));
}

void WiiUMenuApp::endHomeLayoutHold() {
    if (!m_homeLayoutHoldActive)
        return;
    m_homeLayoutHoldActive = false;
    std::vector<uint64_t> held = std::move(m_homeLayoutHold);
    m_homeLayoutHold.clear();
    if (held.empty() || held == m_layoutSlots)
        return;

    // Keep the cells the arrangement had; only drop titles that no longer
    // exist (a Software-tab delete must not be undone). Newly restored games
    // are seated by buildRootFolderModel() into free cells afterwards.
    auto exists = [this](uint64_t titleId) {
        for (const auto& app : m_allApps)
            if (app.titleId == titleId) return true;
        for (const auto& folder : m_folderStore.all())
            if (folderTitleId(folder.id) == titleId) return true;
        for (const auto& widget : m_widgetStore.all())
            if (switchu::widgets::widgetTitleId(widget.id) == titleId) return true;
        return false;
    };
    for (uint64_t& titleId : held) {
        if (titleId != 0 && !exists(titleId))
            titleId = 0;
    }

    if (held != m_layoutSlots) {
        m_layoutSlots = std::move(held);
        m_layoutDirty = true;
        applyDisplayModel(buildRootFolderModel(), 0, false);
        saveMenuLayout();
        DebugLog::log("[layout] hold restore slots=%d",
                      static_cast<int>(m_layoutSlots.size()));
    }
}

std::vector<int> WiiUMenuApp::homeTileSizeIndices() const {
    // Canonical order matches GameOptionsScreen: 1x1, 2x1, 4x2, 2x2, 2x3.
    switch (m_homeLayout) {
        case HomeLayoutPreset::Shelf:
        case HomeLayoutPreset::Grid:
            return {0, 1, 2, 3};
        case HomeLayoutPreset::Showcase:
        case HomeLayoutPreset::Deck:
            return {0, 1, 3};
        case HomeLayoutPreset::Metro:
            return {0, 1, 2, 3};
        case HomeLayoutPreset::PosterWall:
        case HomeLayoutPreset::Cover:
        case HomeLayoutPreset::Carousel:
        default:
            return {0};
    }
}

bool WiiUMenuApp::homeLayoutSupportsLargeTiles() const {
    return m_homeLayout == HomeLayoutPreset::Shelf
        || m_homeLayout == HomeLayoutPreset::Grid
        || m_homeLayout == HomeLayoutPreset::Showcase
        || m_homeLayout == HomeLayoutPreset::Deck
        || m_homeLayout == HomeLayoutPreset::Metro;
}

switchu::widgets::WidgetSize WiiUMenuApp::gameGridSize(
    std::uint64_t titleId, AppLayoutMode mode) const {
    if (mode == AppLayoutMode::DynamicLine) return {1, 1};
    // A list reads as rows, so per-game large spans would break the column.
    if (m_openFolderId == 0 && m_homeLayout == HomeLayoutPreset::List)
        return {1, 1};
    // Wii U HOME is a uniform 5x3 grid of square tiles.
    if (m_openFolderId == 0
        && (m_homeLayout == HomeLayoutPreset::WiiU
            || m_homeLayout == HomeLayoutPreset::Wii))
        return {1, 1};

    const auto found = m_gameSizes.find(titleId);
    auto size = found == m_gameSizes.end() ? switchu::widgets::WidgetSize{1, 1}
                                           : found->second;
    // Legacy 3x2 → 2x2 so saved layouts keep a multi-cell tile without wide art.
    if (size.columns == 3 && size.rows == 2)
        size = {2, 2};
    const bool valid = (size.columns == 1 && size.rows == 1)
        || (size.columns == 2 && (size.rows == 1 || size.rows == 2 || size.rows == 3))
        || (size.columns == 4 && size.rows == 2);
    if (!valid)
        return {1, 1};

    // Fixed grid presets only accept tiles their rows/columns can pack. Poster
    // Wall stays uniform 1x1 so its portrait rhythm is never broken.
    if (m_appLayoutMode == AppLayoutMode::Grid
        && m_homeLayout != HomeLayoutPreset::Carousel) {
        if (m_homeLayout == HomeLayoutPreset::PosterWall
            || m_homeLayout == HomeLayoutPreset::Cover)
            return {1, 1};
        const HomeLayoutGeometry geometry = homeLayoutGeometry(m_homeLayout);
        if (size.columns > geometry.columns || size.rows > geometry.rows)
            return {1, 1};
    }
    return size;
}

int WiiUMenuApp::gameAspectOptionFor(std::uint64_t titleId) const {
    const auto found = m_gameAspects.find(titleId);
    if (found != m_gameAspects.end())
        return std::clamp(found->second, 0, 3);
    // Older builds stored one global ratio. Keep it as the default for games
    // that have never been given their own shape.
    switch (m_config.iconAspect) {
        case 1:  return 1; // 16:9
        case 2:  return 3; // 4:3
        default: return 2; // 1:1
    }
}

float WiiUMenuApp::gameAspectRatioFor(std::uint64_t titleId) const {
    switch (gameAspectOptionFor(titleId)) {
        case 0:  return 3.f / 4.f;
        case 1:  return 16.f / 9.f;
        case 3:  return 4.f / 3.f;
        default: return 1.f;
    }
}

bool WiiUMenuApp::fanHomeActive() const {
    return m_openFolderId == 0
        && m_appLayoutMode == AppLayoutMode::DynamicLine
        && m_homeLayout == HomeLayoutPreset::Fan;
}

void WiiUMenuApp::applyFanPresentation(GlossyIcon& icon) const {
    const bool poster = preferFanPosters();
    if (icon.entryKind() == GridEntryKind::Application) {
        icon.setPosterFrame(poster);
        icon.setAspectRatio(poster ? 2.f / 3.f : 1.f);
        icon.setArtworkFullBleed(poster
            && SteamGridDbManager::hasPoster(icon.titleId()));
    } else if (icon.entryKind() == GridEntryKind::Folder
               || icon.entryKind() == GridEntryKind::Widget) {
        // Folders and widgets have no streamer texture; their frames still need
        // to match the neighbouring poster cards so the fan stays one shape.
        icon.setPosterFrame(poster);
        icon.setAspectRatio(poster ? 2.f / 3.f : 1.f);
        icon.setArtworkFullBleed(false);
    }
}

float WiiUMenuApp::homeTileAspectFor(std::uint64_t titleId) const {
    if (m_openFolderId != 0)
        return 1.f;
    switch (m_homeLayout) {
        case HomeLayoutPreset::Shelf:      return 1.f;
        case HomeLayoutPreset::Showcase:   return 1.f;
        case HomeLayoutPreset::PosterWall: return 2.f / 3.f;
        case HomeLayoutPreset::Cover:      return 2.f / 3.f;
        case HomeLayoutPreset::Deck:
        case HomeLayoutPreset::Metro:
        case HomeLayoutPreset::List:       return 16.f / 9.f;
        case HomeLayoutPreset::Flow:       return 2.f / 3.f;
        case HomeLayoutPreset::Fan:        return fanHomeActive()
                                                   && preferFanPosters()
                                                   ? 2.f / 3.f : 1.f;
        case HomeLayoutPreset::Switch:     return 1.f;
        case HomeLayoutPreset::Wii:        return 254.f / 144.f;
        case HomeLayoutPreset::Grid:       return 1.f;
        case HomeLayoutPreset::Carousel:
        default:                           return gameAspectRatioFor(titleId);
    }
}

void WiiUMenuApp::applyGameAspect(std::uint64_t titleId) {
    if (!m_grid)
        return;
    const float ratio = homeTileAspectFor(titleId);
    for (const auto& icon : m_grid->allIcons()) {
        if (icon && icon->titleId() == titleId)
            icon->setAspectRatio(ratio);
    }
    m_grid->invalidateLineLayout();
    m_grid->refreshLayout();
    updateCursor();
}

void WiiUMenuApp::applyMenuLayoutToPending(std::vector<PendingApp>& apps) {
    composeRootPending(apps);
}

// Pack non-empty HOME slots into reading order, keeping multi-cell spans and
// page rows intact. Trailing empty pages are trimmed so no blank page exists;
// the result always holds at least one page.
static std::vector<std::uint64_t> compactGridSlots(
    const std::vector<std::uint64_t>& slots, int cols, int rows, int perPage,
    const std::function<std::pair<int, int>(std::uint64_t)>& spanOf,
    const std::function<bool(std::uint64_t)>& keep) {
    cols = std::max(1, cols);
    rows = std::max(1, rows);
    perPage = std::max(1, cols * rows);
    std::vector<std::uint64_t> result(static_cast<std::size_t>(perPage), 0);
    std::vector<unsigned char> used(static_cast<std::size_t>(perPage), 0);
    auto fitsAt = [&](std::size_t index, int spanColumns, int spanRows) {
        const int local = static_cast<int>(index % static_cast<std::size_t>(perPage));
        const int column = local % cols;
        const int row = local / cols;
        if (column + spanColumns > cols || row + spanRows > rows)
            return false;
        for (int dy = 0; dy < spanRows; ++dy) {
            for (int dx = 0; dx < spanColumns; ++dx) {
                const std::size_t cell = index +
                    static_cast<std::size_t>(dy * cols + dx);
                if (cell >= used.size() || used[cell])
                    return false;
            }
        }
        return true;
    };
    std::size_t lastUsed = 0;
    bool any = false;
    for (const std::uint64_t id : slots) {
        if (id == 0 || !keep(id))
            continue;
        auto span = spanOf(id);
        const int spanColumns = std::clamp(span.first, 1, cols);
        const int spanRows = std::clamp(span.second, 1, rows);
        bool placed = false;
        for (std::size_t page = 0; !placed; ++page) {
            const std::size_t pageStart = page * static_cast<std::size_t>(perPage);
            if (pageStart + static_cast<std::size_t>(perPage) > result.size()) {
                result.resize(pageStart + static_cast<std::size_t>(perPage), 0);
                used.resize(result.size(), 0);
            }
            for (int local = 0; local < perPage; ++local) {
                const std::size_t index = pageStart + static_cast<std::size_t>(local);
                if (!fitsAt(index, spanColumns, spanRows))
                    continue;
                result[index] = id;
                for (int dy = 0; dy < spanRows; ++dy)
                    for (int dx = 0; dx < spanColumns; ++dx) {
                        const std::size_t cell = index +
                            static_cast<std::size_t>(dy * cols + dx);
                        used[cell] = 1;
                        lastUsed = std::max(lastUsed, cell);
                    }
                any = true;
                placed = true;
                break;
            }
        }
    }
    const int pages = any
        ? static_cast<int>(lastUsed / static_cast<std::size_t>(perPage)) + 1 : 1;
    result.resize(static_cast<std::size_t>(pages * perPage), 0);
    return result;
}

void WiiUMenuApp::composeRootPending(std::vector<PendingApp>& apps) {
    const int cols = effectiveGridColumns();
    const int rows = effectiveGridRows();
    const int perPage = std::max(1, cols * rows);
    const int landCols = landscapeGridColumns();
    const int landRows = landscapeGridRows();
    const int landPerPage = std::max(1, landCols * landRows);
    const bool derivedPortrait = portraitLayoutDerived();

    m_allApps.clear();
    m_allApps.reserve(apps.size());
    for (const auto& pending : apps) {
        if (pending.titleId == 0)
            continue;
        AppEntry entry;
        entry.id = pending.id;
        entry.title = pending.title;
        entry.englishTitle = pending.englishTitle;
        entry.titleId = pending.titleId;
        entry.viewFlags = pending.viewFlags;
        entry.userRequired = pending.userRequired;
        entry.startupUserKnown = pending.startupUserKnown;
        entry.startupUserAccount = pending.startupUserAccount;
        entry.startupUserAccountOption = pending.startupUserAccountOption;
        entry.kind = GridEntryKind::Application;
        // Preferred sizes live on AppEntry; view demotion happens below.
        const auto gameSize = gameGridSize(entry.titleId, m_appLayoutMode);
        entry.widgetColumns = gameSize.columns;
        entry.widgetRows = gameSize.rows;
        m_allApps.push_back(std::move(entry));
    }
    normalizeWidgetPlacements();

    std::unordered_map<uint64_t, PendingApp> byId;
    byId.reserve(apps.size() + m_folderStore.all().size() + m_widgetStore.all().size());
    std::vector<uint64_t> itemOrder;
    itemOrder.reserve(apps.size() + m_folderStore.all().size() + m_widgetStore.all().size());
    for (auto& app : apps) {
        if (app.titleId != 0 && m_folderStore.folderForTitle(app.titleId) == 0) {
            const auto gameSize = switchu::widgets::demoteGameTileToFit(
                gameGridSize(app.titleId, m_appLayoutMode), cols, rows);
            app.widgetColumns = gameSize.columns;
            app.widgetRows = gameSize.rows;
            itemOrder.push_back(app.titleId);
            byId.emplace(app.titleId, std::move(app));
        }
    }
    for (const auto& folder : m_folderStore.all()) {
        PendingApp item;
        item.id = "folder:" + std::to_string(folder.id);
        item.title = folder.name;
        item.titleId = folderTitleId(folder.id);
        item.kind = GridEntryKind::Folder;
        item.folderId = folder.id;
        item.folderPreviewCount = static_cast<int>(folder.titleCount());
        item.folderColorIndex = folder.colorIndex;
        item.folderCoverTitleId = resolveFolderCoverTitleId(
            folder, preferHomePosters());
        {
            const auto folderSize = switchu::widgets::demoteGameTileToFit(
                gameGridSize(item.titleId, m_appLayoutMode), cols, rows);
            item.widgetColumns = folderSize.columns;
            item.widgetRows = folderSize.rows;
        }
        itemOrder.push_back(item.titleId);
        byId.emplace(item.titleId, std::move(item));
    }
    for (const auto& widget : m_widgetStore.all()) {
        const auto supported = switchu::widgets::supportedSizes(
            widget.type, m_appLayoutMode);
        if (supported.empty())
            continue;
        PendingApp item;
        item.id = "widget:" + std::to_string(widget.id);
        item.title = widgetTypeLabel(widget.type);
        item.titleId = switchu::widgets::widgetTitleId(widget.id);
        item.kind = GridEntryKind::Widget;
        item.widgetId = widget.id;
        item.widgetType = widget.type;
        auto effectiveSize = switchu::widgets::validatedSize(
            widget.type, widget.size, m_appLayoutMode);
        effectiveSize = fitHomeTileSize(effectiveSize);
        // Narrow presets clamp widgets instead of letting a 4x2 card spill out
        // of a three-column Showcase or a two-row wall.
        effectiveSize.columns = std::max(1, std::min(
            effectiveSize.columns, effectiveGridColumns()));
        effectiveSize.rows = std::max(1, std::min(
            effectiveSize.rows, effectiveGridRows()));
        item.widgetColumns = effectiveSize.columns;
        item.widgetRows = effectiveSize.rows;
        item.widgetAssetRef = widget.assetRef;
        itemOrder.push_back(item.titleId);
        byId.emplace(item.titleId, std::move(item));
    }

    // Keep canonical landscape slots complete (Interface dims). Portrait view
    // either dense-packs from that or uses a separate portrait slot list.
    {
        std::vector<uint64_t>& land = m_layoutSlots;
        if (land.empty())
            land = itemOrder;
        std::unordered_set<uint64_t> landPlaced;
        landPlaced.reserve(byId.size());
        for (auto& slotTid : land) {
            if (slotTid == 0) continue;
            if (!byId.count(slotTid) || landPlaced.count(slotTid)) {
                slotTid = 0;
                continue;
            }
            landPlaced.insert(slotTid);
        }
        for (uint64_t itemId : itemOrder) {
            if (itemId == 0 || landPlaced.count(itemId)) continue;
            const std::size_t free = firstFreeSlot(
                land, landCols, landPerPage, m_appLayoutMode == AppLayoutMode::Grid,
                [&](std::uint64_t id) {
                    // Landscape pack uses preferred (pre-demote) footprint.
                    if (const auto* widget = m_widgetStore.find(
                            switchu::widgets::widgetIdFromTitleId(id))) {
                        const auto size = switchu::widgets::validatedSize(
                            widget->type, widget->size, m_appLayoutMode);
                        return std::pair<int, int>{std::max(1, size.columns),
                                                   std::max(1, size.rows)};
                    }
                    const auto size = gameGridSize(id, m_appLayoutMode);
                    return std::pair<int, int>{std::max(1, size.columns),
                                               std::max(1, size.rows)};
                });
            if (free < land.size()) land[free] = itemId;
            else land.push_back(itemId);
            landPlaced.insert(itemId);
            m_layoutDirty = true;
        }
        const int landMin = std::max(landPerPage * kMinHomePages, (int)land.size());
        const int landRounded = ((landMin + landPerPage - 1) / landPerPage) * landPerPage;
        if ((int)land.size() < landRounded) {
            land.resize(landRounded, 0);
            m_layoutDirty = true;
        }
    }

    if (derivedPortrait)
        refreshDerivedPortraitLayout();
    else if (m_layoutMetrics.isPortrait() && m_config.separatePortraitLayout
             && m_portraitLayoutSlots.empty()) {
        refreshDerivedPortraitLayout();
        m_portraitLayoutSlots = m_derivedPortraitSlots;
        m_layoutDirty = true;
    }

    std::vector<uint64_t> slots = viewLayoutSlots();
    if (slots.empty())
        slots = itemOrder;

    std::unordered_set<uint64_t> placed;
    placed.reserve(byId.size());
    std::unordered_set<std::uint64_t> hiddenWidgetIds;
    for (const auto& widget : m_widgetStore.all()) {
        if (switchu::widgets::supportedSizes(widget.type, m_appLayoutMode).empty())
            hiddenWidgetIds.insert(switchu::widgets::widgetTitleId(widget.id));
    }
    for (auto& slotTid : slots) {
        if (slotTid == 0)
            continue;
        if (hiddenWidgetIds.count(slotTid)) {
            placed.insert(slotTid);
            continue;
        }
        auto it = byId.find(slotTid);
        if (it == byId.end() || placed.count(slotTid)) {
            slotTid = 0;
            continue;
        }
        placed.insert(slotTid);
    }

    for (uint64_t itemId : itemOrder) {
        if (itemId == 0 || placed.count(itemId))
            continue;

        const std::size_t free = firstFreeSlot(
            slots, cols, perPage, m_appLayoutMode == AppLayoutMode::Grid,
            [&](std::uint64_t id) {
                auto it = byId.find(id);
                return it == byId.end()
                    ? std::pair<int, int>{1, 1}
                    : std::pair<int, int>{std::max(1, it->second.widgetColumns),
                                          std::max(1, it->second.widgetRows)};
            });
        if (free < slots.size())
            slots[free] = itemId;
        else
            slots.push_back(itemId);

        placed.insert(itemId);
    }

    slots = compactGridSlots(slots, cols, rows, perPage,
        [&](std::uint64_t id) {
            auto it = byId.find(id);
            if (it == byId.end())
                return std::pair<int, int>{1, 1};
            return std::pair<int, int>{std::max(1, it->second.widgetColumns),
                                       std::max(1, it->second.widgetRows)};
        },
        [&](std::uint64_t id) {
            return byId.count(id) > 0 && hiddenWidgetIds.count(id) == 0;
        });

    std::vector<int> coveredBy(slots.size(), -1);
    if (m_appLayoutMode == AppLayoutMode::Grid) {
        for (int index = 0; index < static_cast<int>(slots.size()); ++index) {
            auto found = byId.find(slots[static_cast<std::size_t>(index)]);
            if (found == byId.end() ||
                (found->second.kind != GridEntryKind::Widget &&
                 found->second.kind != GridEntryKind::Application &&
                 found->second.kind != GridEntryKind::Folder))
                continue;
            auto& item = found->second;
            const switchu::widgets::WidgetSize preferred{
                std::max(1, item.widgetColumns), std::max(1, item.widgetRows)};
            if (preferred.columns == 1 && preferred.rows == 1) {
                coveredBy[static_cast<std::size_t>(index)] = index;
                continue;
            }

            auto cellFree = [&](int spanColumns, int spanRows) {
                const int pageOffset = index % perPage;
                const int column = pageOffset % cols;
                const int row = pageOffset / cols;
                if (column + spanColumns > cols || row + spanRows > rows)
                    return false;
                for (int dy = 0; dy < spanRows; ++dy) {
                    for (int dx = 0; dx < spanColumns; ++dx) {
                        const int cell = index + dy * cols + dx;
                        if (cell >= static_cast<int>(slots.size()) ||
                            (cell != index &&
                             slots[static_cast<std::size_t>(cell)] != 0) ||
                            coveredBy[static_cast<std::size_t>(cell)] >= 0)
                            return false;
                    }
                }
                return true;
            };

            switchu::widgets::WidgetSize span = preferred;
            bool placed = false;
            // Prefer gradual demotion over a blunt 1×1 when the anchor can't
            // host the preferred footprint (session-only; m_gameSizes untouched).
            const auto chain = (item.kind == GridEntryKind::Widget)
                ? std::vector<switchu::widgets::WidgetSize>{preferred,
                      switchu::widgets::demoteWidgetTileToFit(
                          item.widgetType, preferred, m_appLayoutMode, cols, rows),
                      {1, 1}}
                : switchu::widgets::gameTileDemotionChain(preferred);
            for (const auto candidate : chain) {
                if (!cellFree(candidate.columns, candidate.rows))
                    continue;
                span = candidate;
                placed = true;
                break;
            }
            if (!placed)
                span = {1, 1};
            item.widgetColumns = span.columns;
            item.widgetRows = span.rows;
            for (int dy = 0; dy < span.rows; ++dy)
                for (int dx = 0; dx < span.columns; ++dx)
                    coveredBy[static_cast<std::size_t>(index + dy * cols + dx)] =
                        index;
        }
    }

    std::vector<PendingApp> ordered;
    ordered.reserve(slots.size());
    for (int index = 0; index < static_cast<int>(slots.size()); ++index) {
        if (coveredBy[static_cast<std::size_t>(index)] >= 0 &&
            coveredBy[static_cast<std::size_t>(index)] != index) {
            PendingApp continuation;
            continuation.kind = GridEntryKind::WidgetContinuation;
            ordered.push_back(std::move(continuation));
            continue;
        }
        const std::uint64_t tid = slots[static_cast<std::size_t>(index)];
        if (hiddenWidgetIds.count(tid))
            continue;
        if (tid == 0) {
            PendingApp empty;
            empty.kind = GridEntryKind::Empty;
            ordered.push_back(std::move(empty));
            continue;
        }
        auto it = byId.find(tid);
        if (it != byId.end()) {
            ordered.push_back(std::move(it->second));
        } else {
            PendingApp empty;
            empty.kind = GridEntryKind::Empty;
            ordered.push_back(std::move(empty));
        }
    }

    if (derivedPortrait) {
        m_derivedPortraitSlots = std::move(slots);
    } else if (m_layoutMetrics.isPortrait() && m_config.separatePortraitLayout) {
        if (slots != m_portraitLayoutSlots) {
            m_portraitLayoutSlots = std::move(slots);
            m_layoutDirty = true;
        }
    } else if (slots != m_layoutSlots) {
        m_layoutSlots = std::move(slots);
        m_layoutDirty = true;
    }

    apps = std::move(ordered);
}

GridModel WiiUMenuApp::buildRootFolderModel() {
    normalizeWidgetPlacements();
    GridModel model;
    const int columns = activeGridColumns();
    const int rows = activeGridRows();
    const int landCols = landscapeGridColumns();
    const int landRows = landscapeGridRows();
    const int landPerPage = std::max(1, landCols * landRows);
    const bool derivedPortrait = portraitLayoutDerived();
    std::unordered_map<std::uint64_t, AppEntry> entries;
    // Renamed titles: the store keeps one "id<TAB>name" line per title.
    std::unordered_map<std::uint64_t, std::string> customNames;
    {
        const std::string& store = m_config.gameNames;
        std::size_t start = 0;
        while (start < store.size()) {
            const std::size_t nl = store.find('\n', start);
            const std::string line = store.substr(
                start, nl == std::string::npos ? std::string::npos : nl - start);
            const std::size_t tab = line.find('\t');
            if (tab != std::string::npos) {
                try {
                    customNames.emplace(std::stoull(line.substr(0, tab)),
                                        line.substr(tab + 1));
                } catch (...) {
                }
            }
            if (nl == std::string::npos)
                break;
            start = nl + 1;
        }
    }
    for (const auto& app : m_allApps) {
        if (isTitleHidden(app.titleId))
            continue;
        if (m_folderStore.folderForTitle(app.titleId) == 0) {
            AppEntry effective = app;
            const auto renamed = customNames.find(app.titleId);
            if (renamed != customNames.end() && !renamed->second.empty())
                effective.title = renamed->second;
            const auto size = gameGridSize(app.titleId, m_appLayoutMode);
            effective.widgetColumns = size.columns;
            effective.widgetRows = size.rows;
            entries.emplace(effective.titleId, std::move(effective));
        }
    }
    for (const auto& folder : m_folderStore.all()) {
        AppEntry entry;
        entry.id = "folder:" + std::to_string(folder.id);
        entry.title = folder.name;
        entry.titleId = folderTitleId(folder.id);
        entry.kind = GridEntryKind::Folder;
        entry.folderId = folder.id;
        entry.folderPreviewCount = static_cast<int>(folder.titleCount());
        entry.folderColorIndex = folder.colorIndex;
        entry.folderCoverTitleId = resolveFolderCoverTitleId(
            folder, preferHomePosters());
        {
            const auto size = switchu::widgets::demoteGameTileToFit(
                gameGridSize(entry.titleId, m_appLayoutMode), columns, rows);
            entry.widgetColumns = size.columns;
            entry.widgetRows = size.rows;
        }
        entries.emplace(entry.titleId, std::move(entry));
    }
    for (const auto& widget : m_widgetStore.all()) {
        if (switchu::widgets::supportedSizes(widget.type, m_appLayoutMode).empty())
            continue;
        AppEntry entry;
        entry.id = "widget:" + std::to_string(widget.id);
        entry.title = widgetTypeLabel(widget.type);
        entry.titleId = switchu::widgets::widgetTitleId(widget.id);
        entry.kind = GridEntryKind::Widget;
        entry.widgetId = widget.id;
        entry.widgetType = widget.type;
        auto size = switchu::widgets::validatedSize(
            widget.type, widget.size, m_appLayoutMode);
        size = fitHomeTileSize(size);
        size.columns = std::max(1, std::min(
            size.columns, effectiveGridColumns()));
        size.rows = std::max(1, std::min(
            size.rows, effectiveGridRows()));
        entry.widgetColumns = size.columns;
        entry.widgetRows = size.rows;
        entry.widgetAssetRef = widget.assetRef;
        entries.emplace(entry.titleId, std::move(entry));
    }

    const int perPage = std::max(1, effectiveGridColumns() *
                                     effectiveGridRows());
    if (m_layoutSlots.empty()) {
        for (const auto& app : m_allApps)
            if (entries.count(app.titleId)) m_layoutSlots.push_back(app.titleId);
        for (const auto& folder : m_folderStore.all())
            m_layoutSlots.push_back(folderTitleId(folder.id));
        for (const auto& widget : m_widgetStore.all())
            m_layoutSlots.push_back(switchu::widgets::widgetTitleId(widget.id));
    }
    for (const auto& pair : entries) {
        if (std::find(m_layoutSlots.begin(), m_layoutSlots.end(), pair.first) == m_layoutSlots.end()) {
            const std::size_t free = firstFreeSlot(
                m_layoutSlots, effectiveGridColumns(), perPage,
                m_appLayoutMode == AppLayoutMode::Grid,
                [&](std::uint64_t id) {
                    auto it = entries.find(id);
                    return it == entries.end()
                        ? std::pair<int, int>{1, 1}
                        : std::pair<int, int>{std::max(1, it->second.widgetColumns),
                                              std::max(1, it->second.widgetRows)};
                });
            if (free >= m_portraitLayoutSlots.size())
                m_portraitLayoutSlots.push_back(pair.first);
            else
                m_portraitLayoutSlots[free] = pair.first;
            m_layoutDirty = true;
        }
        const int minimum = perPage * kMinHomePages;
        const int rounded =
            ((std::max(minimum, static_cast<int>(m_portraitLayoutSlots.size())) + perPage - 1)
             / perPage) * perPage;
        if (static_cast<int>(m_portraitLayoutSlots.size()) < rounded) {
            m_portraitLayoutSlots.resize(rounded, 0);
            m_layoutDirty = true;
        }
    }

    const std::vector<std::uint64_t>& layoutForView = viewLayoutSlots();

    // Automatic views are only a projection of the personal layout. Folders
    // and widgets remain anchored (including every cell of a wide tile), while
    // applications fill the remaining cells in the requested order.
    // "Recent first" is the one projection that runs on My order: it moves
    // recently opened applications to the front and leaves everything else
    // exactly where the user arranged it.
    const bool pinRecent = m_config.recentFirst && m_config.sortMode == 0;
    std::vector<std::uint64_t> projected;
    if (pinRecent && m_appLayoutMode == AppLayoutMode::Grid) {
        // Pin pass, not a sort: walk the cells in reading order and swap each
        // recently opened game into the earliest free or non-recent cell. Gaps
        // stay gaps, tiles and widgets keep their spans, and an icon in the way
        // only trades cells with the game. With no history the layout is
        // returned untouched.
        const int columns = effectiveGridColumns();
        std::vector<bool> blocked(layoutForView.size(), false);
        for (std::size_t index = 0; index < layoutForView.size(); ++index) {
            const auto found = entries.find(layoutForView[index]);
            if (found == entries.end())
                continue;
            const int spanColumns = std::max(1, found->second.widgetColumns);
            const int spanRows = std::max(1, found->second.widgetRows);
            if (spanColumns == 1 && spanRows == 1) {
                // Only a single-cell game may trade cells with a recent game.
                // Folders, widgets and multi-cell tiles stay exactly as placed.
                if (!found->second.isApplication())
                    blocked[index] = true;
                continue;
            }
            for (int dy = 0; dy < spanRows; ++dy)
                for (int dx = 0; dx < spanColumns; ++dx) {
                    const std::size_t cell = index +
                        static_cast<std::size_t>(dy * columns + dx);
                    if (cell < blocked.size()) blocked[cell] = true;
                }
        }

        std::vector<std::uint64_t> recents;
        for (std::size_t index = 0; index < layoutForView.size(); ++index) {
            const auto found = entries.find(layoutForView[index]);
            if (found == entries.end() || !found->second.isApplication()
                || found->second.widgetColumns != 1
                || found->second.widgetRows != 1
                || blocked[index])
                continue;
            if (m_config.lastOpenedAt(layoutForView[index]) > 0)
                recents.push_back(layoutForView[index]);
        }
        if (!recents.empty()) {
            std::stable_sort(recents.begin(), recents.end(),
                             [&](std::uint64_t left, std::uint64_t right) {
                return m_config.lastOpenedAt(left) > m_config.lastOpenedAt(right);
            });
            projected = layoutForView;
            std::unordered_map<std::uint64_t, std::size_t> positions;
            for (std::size_t index = 0; index < projected.size(); ++index) {
                if (projected[index] != 0)
                    positions[projected[index]] = index;
            }
            std::vector<bool> placed(recents.size(), false);
            std::size_t nextRecent = 0;
            for (std::size_t target = 0; target < projected.size(); ++target) {
                if (blocked[target])
                    continue;
                while (nextRecent < recents.size() && placed[nextRecent])
                    ++nextRecent;
                if (nextRecent >= recents.size())
                    break;
                const std::uint64_t wanted = recents[nextRecent];
                const std::size_t current = positions[wanted];
                if (projected[target] == wanted) {
                    placed[nextRecent] = true;
                    continue;
                }
                const std::uint64_t displaced = projected[target];
                projected[target] = wanted;
                projected[current] = displaced;
                positions[wanted] = target;
                if (displaced != 0)
                    positions[displaced] = current;
                placed[nextRecent] = true;
            }
        }
    } else if (m_config.sortMode != 0 &&
               m_appLayoutMode == AppLayoutMode::Grid) {
        const int columns = effectiveGridColumns();
        const int gridRows = effectiveGridRows();
        // Automatic order sorts every game and folder icon, whatever its tile
        // size. Widgets stay anchored and apps/folders fill around them.
        projected.assign(layoutForView.size(), 0);
        std::vector<bool> reserved(layoutForView.size(), false);

        for (std::size_t index = 0; index < layoutForView.size(); ++index) {
            const auto stored = layoutForView[index];
            const auto found = entries.find(stored);
            const bool movableIcon = found != entries.end() &&
                (found->second.isApplication() || found->second.isFolder());
            if (stored == 0 || found == entries.end() || movableIcon)
                continue;
            projected[index] = stored;
            const int spanColumns = std::max(1, found->second.widgetColumns);
            const int spanRows = std::max(1, found->second.widgetRows);
            for (int dy = 0; dy < spanRows; ++dy) {
                for (int dx = 0; dx < spanColumns; ++dx) {
                    const std::size_t cell = index +
                        static_cast<std::size_t>(dy * columns + dx);
                    if (cell < reserved.size()) reserved[cell] = true;
                }
            }
        }

        std::unordered_map<std::uint64_t, int> personalRank;
        int rank = 0;
        for (const auto stored : layoutForView) {
            if (stored != 0 && !personalRank.count(stored))
                personalRank.emplace(stored, rank++);
        }
        std::vector<std::uint64_t> applications;
        applications.reserve(entries.size());
        for (const auto& pair : entries) {
            if (pair.second.isApplication() || pair.second.isFolder())
                applications.push_back(pair.first);
        }
        std::sort(applications.begin(), applications.end(),
                  [&](const auto left, const auto right) {
            const auto leftIt = personalRank.find(left);
            const auto rightIt = personalRank.find(right);
            const int leftRank = leftIt == personalRank.end()
                ? std::numeric_limits<int>::max() : leftIt->second;
            const int rightRank = rightIt == personalRank.end()
                ? std::numeric_limits<int>::max() : rightIt->second;
            return leftRank != rightRank ? leftRank < rightRank : left < right;
        });

        const int mode = m_config.sortMode == 0 ? 2 : m_config.sortMode;
        std::stable_sort(applications.begin(), applications.end(),
                         [&](const auto left, const auto right) {
            if (mode == 2) {
                const auto leftOpened = m_config.lastOpenedAt(left);
                const auto rightOpened = m_config.lastOpenedAt(right);
                return leftOpened != rightOpened && leftOpened > rightOpened;
            }
            const auto& leftTitle = entries.at(left).title;
            const auto& rightTitle = entries.at(right).title;
            const std::size_t shared = std::min(leftTitle.size(), rightTitle.size());
            for (std::size_t i = 0; i < shared; ++i) {
                const auto leftChar = static_cast<unsigned char>(
                    std::tolower(static_cast<unsigned char>(leftTitle[i])));
                const auto rightChar = static_cast<unsigned char>(
                    std::tolower(static_cast<unsigned char>(rightTitle[i])));
                if (leftChar != rightChar) return leftChar < rightChar;
            }
            return leftTitle.size() < rightTitle.size();
        });

        {
            // First fit: each icon takes the first spot where its whole
            // tile fits inside one page; new pages are appended when needed.
            auto fitsAt = [&](std::size_t index, int spanColumns, int spanRows) {
                const int local = static_cast<int>(index % static_cast<std::size_t>(perPage));
                if (local % columns + spanColumns > columns ||
                    local / columns + spanRows > rows)
                    return false;
                for (int dy = 0; dy < spanRows; ++dy) {
                    for (int dx = 0; dx < spanColumns; ++dx) {
                        const std::size_t cell = index +
                            static_cast<std::size_t>(dy * columns + dx);
                        if (cell >= reserved.size() || reserved[cell]) return false;
                    }
                }
                return true;
            };
            for (const auto id : applications) {
                const auto& entry = entries.at(id);
                const int spanColumns = std::clamp(entry.widgetColumns, 1, columns);
                const int spanRows = std::clamp(entry.widgetRows, 1, rows);
                for (std::size_t index = 0;; ++index) {
                    if (index >= projected.size()) {
                        projected.resize(projected.size() + static_cast<std::size_t>(perPage), 0);
                        reserved.resize(projected.size(), false);
                    }
                    if (!fitsAt(index, spanColumns, spanRows)) continue;
                    projected[index] = id;
                    for (int dy = 0; dy < spanRows; ++dy)
                        for (int dx = 0; dx < spanColumns; ++dx)
                            reserved[index + static_cast<std::size_t>(dy * columns + dx)] = true;
                    break;
                }
            }
        }
    }
    // Recent-first on a single row uses the same swap pass as Grid, so the
    // games keep their cells. This runs before the A-Z/Recent sort, which only
    // applies when automatic order is asked for.
    if (pinRecent && m_appLayoutMode == AppLayoutMode::DynamicLine)
        projected = pinRecentGames(layoutForView, entries, m_config,
                                   effectiveGridColumns());

    // Single-row HOME (Carousel, Flow, Fan) sorts its game cells in place so
    // folders and widgets stay anchored. A-Z and Recent both reach this path;
    // before this only the global A-Z toggle did, so the Game order selector
    // did nothing in the carousel.
    const bool lineSort = m_appLayoutMode == AppLayoutMode::DynamicLine
        && m_config.sortMode != 0;
    if (lineSort) {
        projected = layoutForView;
        std::vector<std::size_t> appCells;
        std::vector<std::uint64_t> apps;
        for (std::size_t i = 0; i < projected.size(); ++i) {
            const auto found = entries.find(projected[i]);
            if (found != entries.end() &&
                (found->second.isApplication() || found->second.isFolder())) {
                appCells.push_back(i);
                apps.push_back(projected[i]);
            }
        }
        const bool alphabetical = m_config.sortMode == 1;
        if (alphabetical) {
            std::sort(apps.begin(), apps.end(),
                      [&](std::uint64_t left, std::uint64_t right) {
                const std::string& leftTitle = entries.at(left).title;
                const std::string& rightTitle = entries.at(right).title;
                const std::size_t shared = std::min(leftTitle.size(),
                                                    rightTitle.size());
                for (std::size_t i = 0; i < shared; ++i) {
                    const auto leftChar = static_cast<unsigned char>(
                        std::tolower(static_cast<unsigned char>(leftTitle[i])));
                    const auto rightChar = static_cast<unsigned char>(
                        std::tolower(static_cast<unsigned char>(rightTitle[i])));
                    if (leftChar != rightChar) return leftChar < rightChar;
                }
                return leftTitle.size() < rightTitle.size();
            });
        } else {
            // Recent order and Recent-first share one stable comparator: opened
            // games first by last-opened time, unopened games keep their manual
            // order behind them.
            std::stable_sort(apps.begin(), apps.end(),
                             [&](std::uint64_t left, std::uint64_t right) {
                const auto leftOpened = m_config.lastOpenedAt(left);
                const auto rightOpened = m_config.lastOpenedAt(right);
                return leftOpened != rightOpened && leftOpened > rightOpened;
            });
        }
        for (std::size_t i = 0; i < appCells.size() && i < apps.size(); ++i)
            projected[appCells[i]] = apps[i];
    }
    std::vector<std::uint64_t> displaySlots =
        projected.empty() ? layoutForView : projected;
    displaySlots = compactGridSlots(displaySlots, columns, rows, perPage,
        [&](std::uint64_t id) {
            auto it = entries.find(id);
            if (it == entries.end())
                return std::pair<int, int>{1, 1};
            return std::pair<int, int>{std::max(1, it->second.widgetColumns),
                                       std::max(1, it->second.widgetRows)};
        },
        [&](std::uint64_t id) {
            if (entries.find(id) == entries.end())
                return false;
            if (switchu::widgets::isWidgetTitleId(id)) {
                const auto* widget = m_widgetStore.find(
                    switchu::widgets::widgetIdFromTitleId(id));
                if (widget && switchu::widgets::supportedSizes(
                        widget->type, m_appLayoutMode).empty())
                    return false;
            }
            return true;
        });

    std::vector<int> coveredBy(displaySlots.size(), -1);
    if (m_appLayoutMode == AppLayoutMode::Grid) {
        for (int index = 0; index < static_cast<int>(displaySlots.size()); ++index) {
            auto found = entries.find(displaySlots[static_cast<std::size_t>(index)]);
            // Folders can span HOME tiles the same way as apps/widgets.
            if (found == entries.end() ||
                (!found->second.isWidget() && !found->second.isApplication()
                 && !found->second.isFolder()))
                continue;
            auto& entry = found->second;
            const switchu::widgets::WidgetSize preferred{
                std::max(1, entry.widgetColumns), std::max(1, entry.widgetRows)};
            if (preferred.columns == 1 && preferred.rows == 1) {
                coveredBy[static_cast<std::size_t>(index)] = index;
                continue;
            }

            auto cellFree = [&](int spanColumns, int spanRows) {
                const int local = index % perPage;
                const int column = local % columns;
                const int row = local / columns;
                if (column + spanColumns > columns || row + spanRows > rows)
                    return false;
                for (int dy = 0; dy < spanRows; ++dy) {
                    for (int dx = 0; dx < spanColumns; ++dx) {
                        const int cell = index + dy * columns + dx;
                        if (cell >= static_cast<int>(displaySlots.size()) ||
                            (cell != index &&
                             displaySlots[static_cast<std::size_t>(cell)] != 0) ||
                            coveredBy[static_cast<std::size_t>(cell)] >= 0)
                            return false;
                    }
                }
                return true;
            };

            switchu::widgets::WidgetSize span = preferred;
            bool placed = false;
            const auto chain = entry.isWidget()
                ? std::vector<switchu::widgets::WidgetSize>{preferred,
                      switchu::widgets::demoteWidgetTileToFit(
                          entry.widgetType, preferred, m_appLayoutMode,
                          columns, rows),
                      {1, 1}}
                : switchu::widgets::gameTileDemotionChain(preferred);
            for (const auto candidate : chain) {
                if (!cellFree(candidate.columns, candidate.rows))
                    continue;
                span = candidate;
                placed = true;
                break;
            }
            if (!placed)
                span = {1, 1};
            entry.widgetColumns = span.columns;
            entry.widgetRows = span.rows;
            for (int dy = 0; dy < span.rows; ++dy)
                for (int dx = 0; dx < span.columns; ++dx)
                    coveredBy[static_cast<std::size_t>(
                        index + dy * columns + dx)] = index;
        }
    }

    for (int index = 0; index < static_cast<int>(displaySlots.size()); ++index) {
        const auto storedTitleId = displaySlots[static_cast<std::size_t>(index)];
        if (switchu::widgets::isWidgetTitleId(storedTitleId)) {
            const auto* widget = m_widgetStore.find(
                switchu::widgets::widgetIdFromTitleId(storedTitleId));
            if (widget && switchu::widgets::supportedSizes(
                    widget->type, m_appLayoutMode).empty())
                continue;
        }
        if (coveredBy[static_cast<std::size_t>(index)] >= 0 &&
            coveredBy[static_cast<std::size_t>(index)] != index) {
            AppEntry continuation;
            continuation.kind = GridEntryKind::WidgetContinuation;
            model.addEntry(std::move(continuation));
            continue;
        }
        const auto titleId = displaySlots[static_cast<std::size_t>(index)];
        auto found = entries.find(titleId);
        if (found != entries.end()) {
            model.addEntry(found->second);
        } else {
            model.addEntry({});
        }
    }
    if (m_appLayoutMode == AppLayoutMode::DynamicLine)
        return compactDynamicLineEntries(model);
    return model;
}

GridModel WiiUMenuApp::buildOpenFolderModel(std::uint32_t folderId) const {
    GridModel model;
    const auto* folder = m_folderStore.find(folderId);
    if (!folder)
        return model;
    const auto [folderCols, folderRows] = folderGridDimensions(folderId);
    const int perPage = std::max(1, folderCols * folderRows);
    std::vector<std::uint64_t> slots = folder->titleIds;
    slots.erase(std::remove(slots.begin(), slots.end(), std::uint64_t{0}),
                slots.end());
    if (m_config.alphaOrder || m_config.sortMode == 1) {
        auto titleOf = [this](std::uint64_t id) -> const std::string& {
            static const std::string empty;
            for (const auto& candidate : m_allApps)
                if (candidate.titleId == id) return candidate.title;
            return empty;
        };
        std::sort(slots.begin(), slots.end(),
                  [&](std::uint64_t left, std::uint64_t right) {
            const std::string& leftTitle = titleOf(left);
            const std::string& rightTitle = titleOf(right);
            const std::size_t shared = std::min(leftTitle.size(), rightTitle.size());
            for (std::size_t i = 0; i < shared; ++i) {
                const auto leftChar = static_cast<unsigned char>(
                    std::tolower(static_cast<unsigned char>(leftTitle[i])));
                const auto rightChar = static_cast<unsigned char>(
                    std::tolower(static_cast<unsigned char>(rightTitle[i])));
                if (leftChar != rightChar) return leftChar < rightChar;
            }
            return leftTitle.size() < rightTitle.size();
        });
    }
    slots.erase(std::remove_if(slots.begin(), slots.end(),
        [&](std::uint64_t id) {
            return std::find_if(m_allApps.begin(), m_allApps.end(),
                [id](const AppEntry& app) { return app.titleId == id; })
                == m_allApps.end();
        }), slots.end());
    const int pages = std::clamp(
        (static_cast<int>(slots.size()) + perPage - 1) / perPage,
        1, switchu::folders::kMaxFolderPages);
    slots.resize(static_cast<std::size_t>(pages) * perPage, 0);
    std::vector<int> coveredBy(slots.size(), -1);
    std::unordered_map<int, AppEntry> anchors;

    for (int index = 0; index < static_cast<int>(slots.size()); ++index) {
        const std::uint64_t titleId = slots[static_cast<std::size_t>(index)];
        if (titleId == 0) continue;
        auto found = std::find_if(m_allApps.begin(), m_allApps.end(),
            [titleId](const AppEntry& app) { return app.titleId == titleId; });
        if (found == m_allApps.end()) {
            DebugLog::log("[folders] missing title ignored folder=%u tid=%016lX",
                          folderId, static_cast<unsigned long>(titleId));
            continue;
        }

        AppEntry entry = *found;
        // Folder members are always square, regardless of the HOME layout or
        // the title's grid footprint. A folder is its own fixed 1:1 grid.
        entry.widgetColumns = 1;
        entry.widgetRows = 1;
        const int local = index % perPage;
        const int column = local % folderCols;
        const int row = local / folderCols;
        bool fits = column + entry.widgetColumns <= folderCols &&
                    row + entry.widgetRows <= folderRows;
        for (int dy = 0; fits && dy < entry.widgetRows; ++dy) {
            for (int dx = 0; dx < entry.widgetColumns; ++dx) {
                const int cell = index + dy * folderCols + dx;
                if (cell >= static_cast<int>(slots.size()) ||
                    (cell != index && slots[static_cast<std::size_t>(cell)] != 0) ||
                    coveredBy[static_cast<std::size_t>(cell)] >= 0) {
                    fits = false;
                    break;
                }
            }
        }
        if (!fits) {
            entry.widgetColumns = 1;
            entry.widgetRows = 1;
        }
        anchors.emplace(index, entry);
        for (int dy = 0; dy < entry.widgetRows; ++dy)
            for (int dx = 0; dx < entry.widgetColumns; ++dx)
                coveredBy[static_cast<std::size_t>(index + dy * folderCols + dx)] = index;
    }

    for (int index = 0; index < static_cast<int>(slots.size()); ++index) {
        if (coveredBy[static_cast<std::size_t>(index)] >= 0 &&
            coveredBy[static_cast<std::size_t>(index)] != index) {
            AppEntry continuation;
            continuation.kind = GridEntryKind::WidgetContinuation;
            model.addEntry(std::move(continuation));
            continue;
        }
        const auto anchor = anchors.find(index);
        if (anchor != anchors.end())
            model.addEntry(anchor->second);
        else
            model.addEntry({});
    }
    if (m_appLayoutMode == AppLayoutMode::DynamicLine)
        return compactDynamicLineEntries(model);
    return model;
}

void WiiUMenuApp::prepareRetainedImagePins(const GridModel& newModel) {
    if (!m_grid)
        return;
    const auto isImageAssetWidget = [](switchu::widgets::WidgetType type) {
        return type == switchu::widgets::WidgetType::ImagePin ||
               type == switchu::widgets::WidgetType::RandomScreenshot;
    };
    // Image widgets own GPU textures, sometimes several animation frames.
    // Preserve their icon object across a reflow/move: destroying it directly
    // after the previous frame was submitted can release image memory still in
    // use by Deko3D and crash the menu.
    const auto previousIcons = m_grid->allIcons();
    for (int i = 0; i < m_model.count() && i < static_cast<int>(previousIcons.size()); ++i) {
        const auto& entry = m_model.at(i);
        if (entry.isWidget() && isImageAssetWidget(entry.widgetType) &&
            entry.titleId != 0 && previousIcons[static_cast<std::size_t>(i)])
            m_retainedImagePins[entry.titleId] = {
                entry.widgetAssetRef,
                previousIcons[static_cast<std::size_t>(i)]->widgetImageAssetPath(),
                previousIcons[static_cast<std::size_t>(i)]};
    }
    // Retention only bridges a reflow/move of the current model. Keeping pins
    // from a closed folder or another page tree would keep every GIF frame
    // alive indefinitely.
    for (auto it = m_retainedImagePins.begin(); it != m_retainedImagePins.end();) {
        bool stillPresent = false;
        for (int i = 0; i < newModel.count(); ++i) {
            const auto& entry = newModel.at(i);
            if (entry.titleId == it->first && entry.isWidget() &&
                isImageAssetWidget(entry.widgetType)) {
                stillPresent = true;
                break;
            }
        }
        if (!stillPresent)
            it = m_retainedImagePins.erase(it);
        else
            ++it;
    }
}

std::shared_ptr<GlossyIcon> WiiUMenuApp::makeDisplayIcon(const AppEntry& entry) {
    const auto isImageAssetWidget = [](switchu::widgets::WidgetType type) {
        return type == switchu::widgets::WidgetType::ImagePin ||
               type == switchu::widgets::WidgetType::RandomScreenshot;
    };
    std::shared_ptr<GlossyIcon> icon;
    if (entry.isWidget() && isImageAssetWidget(entry.widgetType)) {
        const auto found = m_retainedImagePins.find(entry.titleId);
        const std::string resolvedPath =
            entry.widgetType == switchu::widgets::WidgetType::RandomScreenshot
                ? randomScreenshotPath(entry.widgetId)
                : resolveWidgetAssetRef(entry.widgetAssetRef);
        if (found != m_retainedImagePins.end() &&
            found->second.assetRef == entry.widgetAssetRef &&
            found->second.assetPath == resolvedPath) {
            icon = found->second.icon;
            if (icon)
                icon->setGridSpan(entry.widgetColumns, entry.widgetRows);
        }
    }
    if (!icon)
        icon = makeIcon(entry);
    icon->setBaseColor(m_theme.iconDefault);
    icon->setBorderColor(m_theme.panelBorder);
    icon->setHighlightColor(m_theme.panelHighlight);
    icon->setCornerRadius(effectiveIconCornerRadius());
    icon->setLoadingColor(m_theme.cursorNormal);
    icon->setStartHint(&m_fontIcons, buttonGlyph(nxui::Button::A));
    return icon;
}

void WiiUMenuApp::completeDisplayModelApply(
    std::vector<std::shared_ptr<GlossyIcon>> icons,
    std::vector<std::uint64_t> titleIds,
    std::uint64_t focusId, bool animate,
    const IconAppearOptions& appear, bool instantFocus, bool morphLayout) {
    if (!m_grid)
        return;

    const bool fanHome = fanHomeActive();
    m_grid->setFlowPreset(m_openFolderId == 0
        && m_homeLayout == HomeLayoutPreset::Flow);
    m_grid->setFanPreset(fanHome);
    m_grid->setSwitchPreset(m_openFolderId == 0
        && m_homeLayout == HomeLayoutPreset::Switch);
    m_grid->setWiiPreset(m_appLayoutMode == AppLayoutMode::Grid
        && m_openFolderId == 0
        && m_homeLayout == HomeLayoutPreset::Wii);
    m_grid->setRowLayout(m_openFolderId == 0
        && m_appLayoutMode == AppLayoutMode::Grid
        && m_homeLayout == HomeLayoutPreset::List
        && !m_layoutMetrics.isPortrait());

    const bool preferPoster = fanHome ? preferFanPosters()
                                      : preferSingleRowPosters();
    m_iconStreamer.setIconDataLoaderInto(
        [this](uint64_t titleId, std::vector<uint8_t>& out) {
            return AppListLoader::loadIconDataInto(
                titleId, preferPosterIconData(titleId), out);
        });
    m_grid->setLinePosterAspect(preferPoster);

    m_iconStreamer.reconcileTitleIds(titleIds);
    // After reconcile (which may keep prior compressed bytes / GPU slots): if
    // poster vs icon preference flipped, mark art stale so tiles keep showing
    // the old kind during the morph and swap in the correct kind as it loads.
    const bool artKindChanged = m_iconStreamer.setPreferPosterArt(preferPoster);
    if (artKindChanged) {
        // Covers can be poster vs icon; peeks are always square icons — keep
        // them so grid↔line does not re-decode every folder stack.
        m_folderCoverCache.clear();
        m_folderPeekBorrowed.clear();
    }
    int columns = effectiveGridColumns();
    int rows = effectiveGridRows();
    if (m_openFolderId != 0)
        std::tie(columns, rows) = folderViewDimensions(m_openFolderId);
    auto metrics = computeGridLayoutMetrics(columns, rows);
    if (m_openFolderId != 0) {
        // Reserve a real title band above and a title-pill band below. Scaling
        // the cells, rather than merely shrinking the grid rect, prevents the
        // centered first/last rows from escaping those bands.
        metrics.cellW *= 0.92f;
        metrics.cellH *= 0.92f;
        metrics.padX *= 0.92f;
        metrics.padY *= 0.92f;
    }
    // Inside a folder there is no sidebar to the left or right of the grid, so
    // the edge columns are free to flip the page instead. Single-row never
    // pages — leave edge actions off or Grid→line morph keeps stale DRight.
    const bool inFolder = (m_openFolderId != 0);
    m_grid->setEdgePaging((inFolder || wiiuHomeLayoutActive()
                           || wiiHomeLayoutActive())
                          && m_appLayoutMode == AppLayoutMode::Grid);
    m_grid->setSlideTransition(m_config.pageTransitionMode == 0);
    m_grid->setLayoutMode(m_appLayoutMode, morphLayout);
    m_grid->setRect(homeGridRect());
    m_grid->setup(std::move(icons), columns, rows, metrics.cellW, metrics.cellH,
                  metrics.padX, metrics.padY);
    applyIconPresentation();
    // setup() rebuilds line/page geometry but does not touch morph state —
    // if we snapped layout on boot, keep it snapped after the icon rebuild.
    if (!morphLayout)
        m_grid->setLayoutMode(m_appLayoutMode, false);
    wireFocusCallback();
    m_grid->onEdgePage([this](int dir) { flipPageFromEdge(dir); });
    m_grid->onPageSwitched([this]() {
        if (m_editMode && m_editTargetIndex >= 0) {
            const int perPage = std::max(1, m_grid->iconsPerPage());
            const int local = m_editTargetIndex % perPage;
            m_editTargetIndex = m_grid->currentPage() * perPage + local;
            if (m_editTargetIndex >= m_model.count())
                m_editTargetIndex = std::max(0, m_model.count() - 1);
            if (m_editGhostIcon)
                m_editGhostTargetRect = m_grid->gridSpanRect(
                    m_editTargetIndex,
                    m_editGhostIcon->gridSpanColumns(),
                    m_editGhostIcon->gridSpanRows());
        }
        int page = 0, pageSize = 1;
        if (m_appLayoutMode == AppLayoutMode::DynamicLine) {
            page = std::max(0, m_grid->focusedGlobalIndex());
            pageSize = 1;
        } else {
            page = m_grid->currentPage();
            pageSize = std::max(1, m_grid->iconsPerPage());
        }
        m_iconStreamer.onPageChanged(page, pageSize, app().gpu(), app().renderer(),
                                     m_grid->allIcons());
        // A view toggle started from Change View keeps the ring on that button;
        // handing focus to a tile here is what made the cursor tour the grid
        // before snapping back.
        if (!keepLayoutFlipFocus()) {
            if (auto* target = m_grid->focusManager().current())
                focusManager().setFocus(target);
        }
        updateCursor();
    });
    if (!keepLayoutFlipFocus()) {
        if (!focusTitle(focusId, instantFocus)) {
            if (auto* first = m_grid->focusManager().current()) {
                // A rebuilt model can leave the single-row carousel at the offset
                // of the previous tree; snapping avoids scrolling the whole row.
                if (instantFocus && m_appLayoutMode == AppLayoutMode::DynamicLine)
                    m_grid->focusGlobalIndex(m_grid->focusedGlobalIndex(), true);
                focusManager().setFocus(first);
            }
        }
    }
    {
        // Last-resort parking. An empty folder (or an empty model) has no
        // focusable tile, which used to leave HOME focused on the icon the swap
        // had just destroyed: dispatchActions() then had no chain, so B could
        // not close the folder and the D-pad was dead. Park the focus on the
        // live grid so input keeps bubbling to the root actions.
        auto* cur = focusManager().current();
        if (!isCurrentFocusableWidget(cur)) {
            if (cur != m_grid.get()) {
                DebugLog::log("[focus] grid fallback: no focusable tile (entries=%d folder=%u)",
                              m_model.count(), m_openFolderId);
            }
            focusManager().setFocus(m_grid.get());
            if (m_cursor) m_cursor->setVisible(false);
        }
    }
    // Compact line ↔ padded grid remaps indices; setLayoutMode ran on the old
    // list and could pin morphPage to the wrong grid page (cursor flies right).
    if (morphLayout)
        m_grid->rebindLayoutMorphAnchor();
    if (artKindChanged)
        m_iconStreamer.startBurst(0.85f);
    {
        int page = 0, pageSize = 1;
        if (m_appLayoutMode == AppLayoutMode::DynamicLine) {
            page = std::max(0, m_grid->focusedGlobalIndex());
            pageSize = 1;
        } else {
            page = m_grid->currentPage();
            pageSize = std::max(1, m_grid->iconsPerPage());
        }
        m_iconStreamer.onPageChanged(page, pageSize, app().gpu(), app().renderer(),
                                     m_grid->allIcons());
    }
    m_widgetAssetPage = -1;
    if (animate) m_grid->startAppearAnimation(appear);
    else for (auto& icon : m_grid->allIcons()) icon->forceVisible();
    if (m_openFolderId != 0) {
        const nxui::Rect panel = folderPanelRect();
        if (m_folderZoom) m_folderZoom->retarget(panel);
        placeFolderHeader(panel);
    }
    // Safety net for any rebuild while moving: never leave an out-of-range
    // placement index (that pins the ghost at the origin).
    if (m_editMode && (m_editTargetIndex < 0 || m_editTargetIndex >= m_model.count()))
        syncEditPlacementAfterModelChange(m_openFolderId != 0);
    syncEditJiggle();
    syncSingleRowPosterPresentation(false);
    // Navigation wiring waits until sidebars/profile exist (buildGrid calls
    // configureDynamicLineNavigation after those are ready).
    updateCursor();
}

void WiiUMenuApp::applyDisplayModel(GridModel model, std::uint64_t focusId, bool animate,
                                    const IconAppearOptions& appear, bool instantFocus,
                                    bool morphLayout) {
    if (!m_grid)
        return;
    prepareRetainedImagePins(model);
    m_model = std::move(model);
    std::vector<std::shared_ptr<GlossyIcon>> icons;
    std::vector<std::uint64_t> titleIds;
    icons.reserve(static_cast<std::size_t>(m_model.count()));
    titleIds.reserve(static_cast<std::size_t>(m_model.count()));
    for (int i = 0; i < m_model.count(); ++i) {
        const auto& entry = m_model.at(i);
        icons.push_back(makeDisplayIcon(entry));
        titleIds.push_back(entry.isApplication() ? entry.titleId : 0);
    }
    completeDisplayModelApply(std::move(icons), std::move(titleIds), focusId,
                              animate, appear, instantFocus, morphLayout);
}

void WiiUMenuApp::createTextEntry() {
    if (m_textEntry) return;
    m_textEntry = std::make_shared<TextEntryScreen>();
    m_textEntry->setFont(&m_fontNormal);
    m_textEntry->setSmallFont(&m_fontSmall);
    m_textEntry->setTheme(uiChromeTheme());
    m_textEntry->setCanvasSize(m_layoutMetrics.logicalW(), m_layoutMetrics.logicalH());
    m_textEntry->onKeySfx([this]() { m_audio.playSfx(Sfx::Activate); });
    m_textEntry->onNavigateSfx([this]() { m_audio.playSfx(Sfx::Navigate); });
    m_textEntry->onCloseSfx([this]() { m_audio.playSfx(Sfx::ModalHide); });
    m_textEntry->onAccessibilityAnnouncement([this](const std::string& text) {
        m_accessibility.announce(text);
    });
    if (m_overlayLayer) m_overlayLayer->addChild(m_textEntry);
}

void WiiUMenuApp::requestTextEntry(
    const std::string& title, const std::string& guide,
    const std::string& initial, int maxLength, bool password,
    std::function<void(const std::string&)> onAccept) {
    createTextEntry();
    if (!m_textEntry || m_textEntry->isActive()) return;
    if (m_overlayLayer) {
        m_overlayLayer->removeChild(m_textEntry.get());
        m_overlayLayer->addChild(m_textEntry);
    }
    nxui::Widget* returnFocus = focusManager().current();
    auto restoreFocus = [this, returnFocus]() {
        nxui::Widget* target = isCurrentFocusableWidget(returnFocus)
            ? returnFocus : (m_grid ? m_grid->focusManager().current() : nullptr);
        if (target) {
            m_suppressNextNavigateSfx = true;
            focusManager().setFocus(target);
            if (m_cursor) m_cursor->moveTo(target->focusRect().expanded(4.f), 0.f);
        }
    };
    m_textEntry->onAccept([restoreFocus, onAccept = std::move(onAccept)](
                              const std::string& value) {
        restoreFocus();
        if (onAccept) onAccept(value);
    });
    m_textEntry->onCancel(restoreFocus);
    m_audio.playSfx(Sfx::ModalShow);
    m_textEntry->setCanvasSize(m_layoutMetrics.logicalW(), m_layoutMetrics.logicalH());
    m_textEntry->show({title, guide, initial, std::max(1, maxLength), password});
    focusManager().setFocus(m_textEntry.get());
    if (m_cursor) m_cursor->setVisible(false);
}

bool WiiUMenuApp::saveFoldersOrReport(const char* operation) {
    if (m_folderStore.save())
        return true;
    DebugLog::log("[folders] operation failed op=%s", operation ? operation : "unknown");
    m_folderStore.load();
    auto& i18n = nxui::I18n::instance();
    m_dialog->show(i18n.tr("folder.error_title", "Folder error"),
                   i18n.tr("folder.save_error", "The folder change could not be saved."),
                   {{i18n.tr("button.ok", "OK"), {}, true}});
    focusManager().setFocus(m_dialog.get());
    return false;
}

void WiiUMenuApp::createFolder(int targetSlot) {
    auto& i18n = nxui::I18n::instance();
    requestTextEntry(i18n.tr("folder.create", "Create folder"),
        i18n.tr("folder.name_guide", "Enter a folder name"), "", 48, false,
        [this, targetSlot](const std::string& typed) {
            if (typed.empty()) return;
            DebugLog::log("[folders] create requested slot=%d name=%s",
                          targetSlot, typed.c_str());
            const std::uint32_t id = m_folderStore.create(typed);
            if (id == 0 || !saveFoldersOrReport("create")) return;
            auto& slots = mutableLayoutSlots();
            if (targetSlot >= 0 && targetSlot < static_cast<int>(slots.size()) &&
                slots[static_cast<std::size_t>(targetSlot)] == 0) {
                slots[static_cast<std::size_t>(targetSlot)] = folderTitleId(id);
                m_layoutDirty = true;
                saveMenuLayout();
            }
            m_audio.playSfx(Sfx::ConfirmPositive);
            applyDisplayModel(buildRootFolderModel(), folderTitleId(id), true);
        });
}

std::string WiiUMenuApp::widgetTypeLabel(switchu::widgets::WidgetType type) const {
    auto& i18n = nxui::I18n::instance();
    switch (type) {
        case switchu::widgets::WidgetType::Clock:
            return i18n.tr("widget.clock", "Clock");
        case switchu::widgets::WidgetType::RecentlyPlayed:
            return i18n.tr("widget.recently_played", "Recently played");
        case switchu::widgets::WidgetType::RecentPlaytime:
            return i18n.tr("widget.recent_playtime", "Recent playtime");
        case switchu::widgets::WidgetType::RandomScreenshot:
            return i18n.tr("widget.random_screenshot", "Random screenshot");
        case switchu::widgets::WidgetType::ImagePin:
            return i18n.tr("widget.image_pin", "Image pin");
        case switchu::widgets::WidgetType::Batteries:
            return i18n.tr("widget.batteries", "Batteries");
    }
    return i18n.tr("widget.title", "Widget");
}

std::string WiiUMenuApp::widgetDurationLabel(std::uint64_t seconds) const {
    auto& i18n = nxui::I18n::instance();
    if (seconds == 0)
        return i18n.tr("widget.no_playtime", "No recent playtime");
    const std::uint64_t hours = seconds / 3600;
    const std::uint64_t minutes = (seconds % 3600) / 60;
    if (hours > 0)
        return std::to_string(hours) + " h " + std::to_string(minutes) + " min";
    return std::to_string(std::max<std::uint64_t>(1, minutes)) + " min";
}

void WiiUMenuApp::refreshRecentActivityDuration() {
    m_widgetStore.updateRecentDuration(
        static_cast<std::int64_t>(std::time(nullptr)));
#ifdef SWITCHU_MENU
    if (const auto total = queryApplicationPlaytimeSeconds(
            m_widgetStore.recentActivity().titleId))
        m_widgetStore.setTotalSeconds(*total);
#endif
}

void WiiUMenuApp::ensureRecentWidgetAssets(std::uint64_t titleId) {
    if (titleId == 0 || m_recentWidgetAssetTitleId == titleId) return;
    if (m_recentWidgetAssetDecode)
        m_recentWidgetAssetDecode->cancelled.store(true);
    m_recentWidgetAssetTitleId = titleId;
    const std::string heroPath = SteamGridDbManager::heroPath(titleId);
    const std::string logoPath = SteamGridDbManager::logoPath(titleId);
    m_recentWidgetAssetReady.reset();
    m_recentWidgetAssetUploadStage = 0;

    auto state = std::make_shared<RecentWidgetAssetDecodeState>();
    state->titleId = titleId;
    m_recentWidgetAssetDecode = state;
    m_recentWidgetAssetFuture = m_threadPool.submit(
        [state, heroPath, logoPath, titleId]() {
            const auto started = std::chrono::steady_clock::now();
            std::error_code error;
            if (std::filesystem::is_regular_file(heroPath, error) &&
                !state->cancelled.load()) {
                state->hero = steamgriddb::artwork::decode(heroPath, 640, 360, true);
            }
            error.clear();
            if (std::filesystem::is_regular_file(logoPath, error) &&
                !state->cancelled.load()) {
                state->logo = steamgriddb::artwork::decode(logoPath, 384, 192, false);
            }
            if (!state->cancelled.load()) {
                const auto iconData = AppListLoader::loadIconData(titleId);
                if (!state->cancelled.load())
                    state->icon = IconStreamer::decodeIconData(iconData);
            }
            state->elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - started).count();
        });
    DebugLog::log("[widget-recent-assets] queued title=0x%016lX",
                  static_cast<unsigned long>(titleId));
}

void WiiUMenuApp::syncRecentWidgetTextures() {
    if (!m_grid) return;
    const bool matches = m_recentWidgetLoadedTitleId != 0 &&
                         m_recentWidgetLoadedTitleId == m_recentWidgetAssetTitleId;
    for (const auto& icon : m_grid->allIcons()) {
        if (!icon || icon->entryKind() != GridEntryKind::Widget)
            continue;
        if (icon->widgetType() != switchu::widgets::WidgetType::RecentlyPlayed &&
            icon->widgetType() != switchu::widgets::WidgetType::RecentPlaytime)
            continue;
        if (icon->widgetGameTitleId() != m_recentWidgetAssetTitleId)
            continue;
        icon->setWidgetGameTextures(
            m_recentWidgetAssetTitleId,
            matches ? m_recentWidgetHero.get() : nullptr,
            matches ? m_recentWidgetLogo.get() : nullptr,
            matches ? m_recentWidgetIcon.get() : nullptr);
    }
}

void WiiUMenuApp::pollRecentWidgetAssets() {
    if (!m_recentWidgetAssetReady && m_recentWidgetAssetFuture.valid() &&
        m_recentWidgetAssetFuture.wait_for(std::chrono::seconds(0)) ==
            std::future_status::ready) {
        try {
            m_recentWidgetAssetFuture.get();
            auto decoded = std::move(m_recentWidgetAssetDecode);
            if (decoded && !decoded->cancelled.load() &&
                decoded->titleId == m_recentWidgetAssetTitleId) {
                DebugLog::log(
                    "[widget-recent-assets] decoded title=0x%016lX hero=%zu logo=%zu icon=%zu in %ldms",
                    static_cast<unsigned long>(decoded->titleId),
                    decoded->hero.rgba.size(), decoded->logo.rgba.size(),
                    decoded->icon.rgba.size(), static_cast<long>(decoded->elapsedMs));
                m_recentWidgetAssetReady = std::move(decoded);
                m_recentWidgetAssetUploadStage = 0;
            }
        } catch (const std::exception& ex) {
            DebugLog::log("[widget-recent-assets] decode failed: %s", ex.what());
            m_recentWidgetAssetDecode.reset();
        } catch (...) {
            DebugLog::log("[widget-recent-assets] decode failed: unknown exception");
            m_recentWidgetAssetDecode.reset();
        }
    }

    if (!m_recentWidgetAssetReady)
        return;

    auto& decoded = *m_recentWidgetAssetReady;
    if (m_recentWidgetAssetUploadStage == 0) {
        auto texture = std::make_unique<nxui::Texture>();
        if (!decoded.hero.rgba.empty() && texture->loadFromPixels(
                app().gpu(), app().renderer(), decoded.hero.rgba.data(),
                decoded.hero.width, decoded.hero.height))
            m_recentWidgetHero = std::move(texture);
        else
            m_recentWidgetHero.reset();
        decoded.hero.rgba.clear();
    } else if (m_recentWidgetAssetUploadStage == 1) {
        auto texture = std::make_unique<nxui::Texture>();
        if (!decoded.logo.rgba.empty() && texture->loadFromPixels(
                app().gpu(), app().renderer(), decoded.logo.rgba.data(),
                decoded.logo.width, decoded.logo.height))
            m_recentWidgetLogo = std::move(texture);
        else
            m_recentWidgetLogo.reset();
        decoded.logo.rgba.clear();
    } else if (m_recentWidgetAssetUploadStage == 2) {
        auto texture = std::make_unique<nxui::Texture>();
        if (!decoded.icon.rgba.empty() && texture->loadFromPixels(
                app().gpu(), app().renderer(), decoded.icon.rgba.data(),
                decoded.icon.w, decoded.icon.h))
            m_recentWidgetIcon = std::move(texture);
        else
            m_recentWidgetIcon.reset();
        decoded.icon.rgba.clear();
    }

    m_recentWidgetLoadedTitleId = decoded.titleId;
    ++m_recentWidgetAssetUploadStage;
    syncRecentWidgetTextures();
    if (m_recentWidgetAssetUploadStage >= 3) {
        DebugLog::log("[widget-recent-assets] upload complete title=0x%016lX",
                      static_cast<unsigned long>(decoded.titleId));
        m_recentWidgetAssetReady.reset();
        m_recentWidgetAssetUploadStage = 0;
    }
}

void WiiUMenuApp::ensureGameArtwork(std::uint64_t titleId) {
    if (titleId == 0 || m_gameArtwork.count(titleId)) return;
    if ((m_gameArtworkDecode && m_gameArtworkDecode->titleId == titleId) ||
        (m_gameArtworkReady && m_gameArtworkReady->titleId == titleId) ||
        std::find(m_gameArtworkDecodeQueue.begin(), m_gameArtworkDecodeQueue.end(),
                  titleId) != m_gameArtworkDecodeQueue.end())
        return;
    m_gameArtworkDecodeQueue.push_back(titleId);
    startNextGameArtworkDecode();
}

void WiiUMenuApp::startNextGameArtworkDecode() {
    if (m_gameArtworkFuture.valid() || m_gameArtworkDecode || m_gameArtworkReady ||
        m_gameArtworkDecodeQueue.empty())
        return;
    const std::uint64_t titleId = m_gameArtworkDecodeQueue.front();
    m_gameArtworkDecodeQueue.erase(m_gameArtworkDecodeQueue.begin());
    auto state = std::make_shared<GameArtworkDecodeState>();
    state->titleId = titleId;
    const auto size = gameGridSize(titleId, AppLayoutMode::Grid);
    const bool wiiChannelFace = m_appLayoutMode == AppLayoutMode::Grid
        && m_openFolderId == 0 && m_homeLayout == HomeLayoutPreset::Wii;
    state->wantWide = switchu::widgets::isLandscapeWideGameTile(size)
        || wiiChannelFace;
    state->wantTall = switchu::widgets::isTallPosterGameTile(size);
    m_gameArtworkDecode = state;
    const std::string heroPath = SteamGridDbManager::heroPath(titleId);
    const std::string logoPath = SteamGridDbManager::logoPath(titleId);
    const std::string gridWidePath = SteamGridDbManager::gridWidePath(titleId);
    const std::string posterPath = SteamGridDbManager::posterPath(titleId);
    const bool wantWide = state->wantWide;
    const bool wantTall = state->wantTall;
    m_gameArtworkFuture = m_threadPool.submit(
        [state, heroPath, logoPath, gridWidePath, posterPath, wantWide, wantTall]() {
        const auto started = std::chrono::steady_clock::now();
        std::error_code error;
        if (wantWide) {
            bool usedGridWide = false;
            // Prefer landscape SGDB grid for 2x1 / 4x2 tiles when present.
            if (std::filesystem::is_regular_file(gridWidePath, error) &&
                !state->cancelled.load()) {
                state->hero = steamgriddb::artwork::decode(gridWidePath, 460, 215, true);
                usedGridWide = !state->hero.rgba.empty();
            }
            error.clear();
            if (!usedGridWide &&
                std::filesystem::is_regular_file(heroPath, error) &&
                !state->cancelled.load()) {
                state->hero = steamgriddb::artwork::decode(heroPath, 640, 360, true);
            }
            error.clear();
            // Grid-wide art is a complete card face — skip logo overlay.
            if (!usedGridWide &&
                std::filesystem::is_regular_file(logoPath, error) &&
                !state->cancelled.load()) {
                state->logo = steamgriddb::artwork::decode(logoPath, 384, 192, false);
            }
        }
        error.clear();
        // 2x3 tall face: dedicated 400x600 poster (not the 320x480 streamer fit).
        if (wantTall &&
            std::filesystem::is_regular_file(posterPath, error) &&
            !state->cancelled.load()) {
            state->poster = steamgriddb::artwork::decode(posterPath, 400, 600, true);
        }
        state->elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started).count();
    });
    DebugLog::log("[game-artwork] queued title=0x%016lX wide=%d tall=%d remaining=%zu",
                  static_cast<unsigned long>(titleId),
                  wantWide ? 1 : 0, wantTall ? 1 : 0,
                  m_gameArtworkDecodeQueue.size());
}

void WiiUMenuApp::syncGameArtworkTextures(std::uint64_t titleId) {
    if (!m_grid) return;
    // Wide / tall faces are grid-only; single-row uses poster/icon via streamer.
    if (m_appLayoutMode != AppLayoutMode::Grid) return;
    const auto artwork = m_gameArtwork.find(titleId);
    if (artwork == m_gameArtwork.end()) return;
    for (const auto& icon : m_grid->allIcons()) {
        if (!icon || icon->titleId() != titleId)
            continue;
        if (icon->entryKind() != GridEntryKind::Application
            && icon->entryKind() != GridEntryKind::Folder)
            continue;
        const int cols = icon->gridSpanColumns();
        const int rows = icon->gridSpanRows();
        const bool wiiChannelFace = m_appLayoutMode == AppLayoutMode::Grid
            && m_openFolderId == 0 && m_homeLayout == HomeLayoutPreset::Wii;
        const bool wide = switchu::widgets::isLandscapeWideGameTile(cols, rows)
            || wiiChannelFace;
        const bool tall = switchu::widgets::isTallPosterGameTile(cols, rows);
        if (icon->entryKind() == GridEntryKind::Folder) {
            // Folder faces keep style chrome — attach as inset cover, not a
            // bare game tile. Peeks win until custom art is present.
            if (icon->folderPeekCount() > 0)
                continue;
            icon->setWideGameTextures(nullptr, nullptr);
            icon->setTallGamePoster(nullptr);
            nxui::Texture* face = nullptr;
            if (tall && artwork->second.poster && artwork->second.poster->valid())
                face = artwork->second.poster.get();
            else if (wide && artwork->second.hero && artwork->second.hero->valid())
                face = artwork->second.hero.get();
            if (face) {
                icon->setFolderCoverTexture(face);
                icon->setFolderCoverIsPoster(true);
                if (tall)
                    icon->setPosterFrame(true);
            }
            continue;
        }
        if (wide)
            icon->setWideGameTextures(artwork->second.hero.get(),
                                      artwork->second.logo.get());
        if (tall)
            icon->setTallGamePoster(artwork->second.poster.get());
    }
}

void WiiUMenuApp::pollGameArtworkAssets() {
    if (!m_gameArtworkReady && m_gameArtworkFuture.valid() &&
        m_gameArtworkFuture.wait_for(std::chrono::seconds(0)) ==
            std::future_status::ready) {
        try {
            m_gameArtworkFuture.get();
            auto decoded = std::move(m_gameArtworkDecode);
            if (decoded && !decoded->cancelled.load()) {
                DebugLog::log(
                    "[game-artwork] decoded title=0x%016lX hero=%zu logo=%zu poster=%zu in %ldms",
                    static_cast<unsigned long>(decoded->titleId),
                    decoded->hero.rgba.size(), decoded->logo.rgba.size(),
                    decoded->poster.rgba.size(),
                    static_cast<long>(decoded->elapsedMs));
                m_gameArtworkReady = std::move(decoded);
                m_gameArtworkUploadTextures = {};
                m_gameArtworkUploadStage = 0;
            }
        } catch (const std::exception& ex) {
            DebugLog::log("[game-artwork] decode failed: %s", ex.what());
            m_gameArtworkDecode.reset();
        } catch (...) {
            DebugLog::log("[game-artwork] decode failed: unknown exception");
            m_gameArtworkDecode.reset();
        }
    }

    // Let recent-widget artwork finish first. This keeps the combined handoff
    // capped to one large texture upload on these frames.
    if (!m_gameArtworkReady) {
        startNextGameArtworkDecode();
        return;
    }
    if (m_recentWidgetAssetReady)
        return;

    auto& decoded = *m_gameArtworkReady;
    constexpr std::uint64_t kTextImageReserve = 4u * 1024u * 1024u;
    if (m_gameArtworkUploadStage == 0) {
        auto texture = std::make_unique<nxui::Texture>();
        if (!decoded.hero.rgba.empty() &&
            app().gpu().imageMemoryAvailable() >
                kTextImageReserve + decoded.hero.rgba.size() &&
            texture->loadFromPixels(
                app().gpu(), app().renderer(), decoded.hero.rgba.data(),
                decoded.hero.width, decoded.hero.height))
            m_gameArtworkUploadTextures.hero = std::move(texture);
        decoded.hero.rgba.clear();
    } else if (m_gameArtworkUploadStage == 1) {
        auto texture = std::make_unique<nxui::Texture>();
        if (!decoded.logo.rgba.empty() &&
            app().gpu().imageMemoryAvailable() >
                kTextImageReserve + decoded.logo.rgba.size() &&
            texture->loadFromPixels(
                app().gpu(), app().renderer(), decoded.logo.rgba.data(),
                decoded.logo.width, decoded.logo.height))
            m_gameArtworkUploadTextures.logo = std::move(texture);
        decoded.logo.rgba.clear();
    } else {
        auto texture = std::make_unique<nxui::Texture>();
        if (!decoded.poster.rgba.empty() &&
            app().gpu().imageMemoryAvailable() >
                kTextImageReserve + decoded.poster.rgba.size() &&
            texture->loadFromPixels(
                app().gpu(), app().renderer(), decoded.poster.rgba.data(),
                decoded.poster.width, decoded.poster.height))
            m_gameArtworkUploadTextures.poster = std::move(texture);
        decoded.poster.rgba.clear();
    }
    ++m_gameArtworkUploadStage;
    if (m_gameArtworkUploadStage >= 3) {
        const std::uint64_t titleId = decoded.titleId;
        m_gameArtwork[titleId] = std::move(m_gameArtworkUploadTextures);
        m_gameArtworkReady.reset();
        m_gameArtworkUploadStage = 0;
        syncGameArtworkTextures(titleId);
        DebugLog::log("[game-artwork] upload complete title=0x%016lX",
                      static_cast<unsigned long>(titleId));
        startNextGameArtworkDecode();
    }
}

bool WiiUMenuApp::saveWidgetsOrReport(const char* operation) {
    if (m_widgetStore.save()) return true;
    DebugLog::log("[widgets] operation failed op=%s",
                  operation ? operation : "unknown");
    m_widgetStore.load();
    auto& i18n = nxui::I18n::instance();
    m_dialogReturnFocus = m_contextMenuReturnFocus;
    m_dialog->show(i18n.tr("widget.error_title", "Widget error"),
                   i18n.tr("widget.save_error", "The widget change could not be saved."),
                   {{i18n.tr("button.ok", "OK"), {}, true}});
    focusManager().setFocus(m_dialog.get());
    return false;
}

bool WiiUMenuApp::canPlaceWidget(int targetSlot,
                                 switchu::widgets::WidgetSize size,
                                 std::uint32_t ignoringWidgetId) const {
    return canPlaceGridItem(targetSlot, size,
        ignoringWidgetId == 0 ? 0 :
            switchu::widgets::widgetTitleId(ignoringWidgetId));
}

switchu::widgets::WidgetSize WiiUMenuApp::layoutSlotSpan(
    std::uint64_t titleId) const {
    if (titleId == 0)
        return {1, 1};
    if (m_appLayoutMode == AppLayoutMode::DynamicLine)
        return {1, 1};
    const int cols = activeGridColumns();
    const int rows = activeGridRows();
    const std::uint32_t widgetId = switchu::widgets::widgetIdFromTitleId(titleId);
    if (const auto* widget = widgetId != 0 ? m_widgetStore.find(widgetId) : nullptr) {
        auto size = switchu::widgets::validatedSize(
            widget->type, widget->size, AppLayoutMode::Grid);
        size.columns = std::max(1, std::min(
            size.columns, effectiveGridColumns()));
        size.rows = std::max(1, std::min(
            size.rows, effectiveGridRows()));
        return size;
    }
    return gameGridSize(titleId, AppLayoutMode::Grid);
}

int WiiUMenuApp::layoutSpanAnchorFor(int cell) const {
    return layoutSpanAnchorFor(viewLayoutSlots(), cell);
}

int WiiUMenuApp::layoutSpanAnchorFor(const std::vector<std::uint64_t>& slots,
                                     int cell) const {
    if (cell < 0 || cell >= static_cast<int>(slots.size()))
        return -1;
    const int columns = effectiveGridColumns();
    const int rows = effectiveGridRows();
    const int perPage = std::max(1, columns * rows);
    const int pageStart = (cell / perPage) * perPage;
    for (int anchor = pageStart; anchor <= cell; ++anchor) {
        const std::uint64_t value = slots[static_cast<std::size_t>(anchor)];
        if (value == 0)
            continue;
        const auto span = layoutSlotSpan(value);
        const int anchorLocal = anchor % perPage;
        if (anchorLocal % columns + span.columns > columns ||
            anchorLocal / columns + span.rows > rows)
            continue;
        for (int dy = 0; dy < span.rows; ++dy)
            for (int dx = 0; dx < span.columns; ++dx)
                if (anchor + dy * columns + dx == cell)
                    return anchor;
    }
    return -1;
}

bool WiiUMenuApp::layoutFitsAt(const std::vector<std::uint64_t>& slots,
                               int anchor,
                               switchu::widgets::WidgetSize size) const {
    if (anchor < 0 || anchor >= static_cast<int>(slots.size()))
        return false;
    if (m_appLayoutMode == AppLayoutMode::DynamicLine)
        return true;
    const int columns = effectiveGridColumns();
    const int rows = effectiveGridRows();
    const int perPage = std::max(1, columns * rows);
    const int local = anchor % perPage;
    size.columns = std::max(1, size.columns);
    size.rows = std::max(1, size.rows);
    if (local % columns + size.columns > columns ||
        local / columns + size.rows > rows)
        return false;

    // Ids live only on the anchor cell — resolve the real owner of each cell
    // (no heap alloc; layoutFitsAt is called in tight edit-mode loops).
    for (int dy = 0; dy < size.rows; ++dy) {
        for (int dx = 0; dx < size.columns; ++dx) {
            const int cell = anchor + dy * columns + dx;
            if (cell >= static_cast<int>(slots.size()))
                return false;
            if (layoutSpanAnchorFor(slots, cell) >= 0)
                return false;
        }
    }
    return true;
}

int WiiUMenuApp::layoutDropAnchorFor(const std::vector<std::uint64_t>& slots,
                                     int dropCell,
                                     switchu::widgets::WidgetSize size) const {
    if (dropCell < 0 || dropCell >= static_cast<int>(slots.size()))
        return -1;
    size.columns = std::max(1, size.columns);
    size.rows = std::max(1, size.rows);
    if (layoutFitsAt(slots, dropCell, size))
        return dropCell;

    const int columns = effectiveGridColumns();
    const int rows = effectiveGridRows();
    const int perPage = std::max(1, columns * rows);
    const int pageStart = (dropCell / perPage) * perPage;
    const int dropLocal = dropCell % perPage;
    const int dropCol = dropLocal % columns;
    const int dropRow = dropLocal / columns;

    int best = -1;
    int bestScore = std::numeric_limits<int>::max();
    // Only top-lefts whose footprint covers dropCell. A previous "nearest
    // empty 4x2 anywhere" fallback snapped a held 4x2 back onto its old
    // hole when dropping onto a 2x1 — swap looked broken one direction.
    for (int dy = 0; dy < size.rows; ++dy) {
        for (int dx = 0; dx < size.columns; ++dx) {
            const int anchorCol = dropCol - dx;
            const int anchorRow = dropRow - dy;
            if (anchorCol < 0 || anchorRow < 0)
                continue;
            if (anchorCol + size.columns > columns ||
                anchorRow + size.rows > rows)
                continue;
            const int anchor = pageStart + anchorRow * columns + anchorCol;
            if (!layoutFitsAt(slots, anchor, size))
                continue;
            const int score = std::abs(dx) + std::abs(dy) * 8
                + std::abs(anchor - dropCell);
            if (score < bestScore) {
                bestScore = score;
                best = anchor;
            }
        }
    }
    return best;
}

bool WiiUMenuApp::canPlaceGridItem(int targetSlot,
                                   switchu::widgets::WidgetSize size,
                                   std::uint64_t ignoringTitleId,
                                   std::uint64_t alsoIgnoringTitleId) const {
    const auto& slots = viewLayoutSlots();
    if (targetSlot < 0 || targetSlot >= static_cast<int>(slots.size()))
        return false;
    size = m_appLayoutMode == AppLayoutMode::DynamicLine
        ? switchu::widgets::WidgetSize{1, 1} : size;
    const int columns = effectiveGridColumns();
    const int rows = effectiveGridRows();
    const int perPage = columns * rows;
    const int local = targetSlot % perPage;
    const int targetColumn = local % columns;
    const int targetRow = local / columns;
    if (targetColumn + size.columns > columns || targetRow + size.rows > rows)
        return false;

    std::vector<bool> occupied(slots.size(), false);
    for (int index = 0; index < static_cast<int>(slots.size()); ++index) {
        const std::uint64_t value = slots[static_cast<std::size_t>(index)];
        if (value == 0) continue;
        if (value == ignoringTitleId || value == alsoIgnoringTitleId) continue;
        if (m_appLayoutMode == AppLayoutMode::DynamicLine) {
            occupied[static_cast<std::size_t>(index)] = true;
            continue;
        }
        const auto widgetSize = layoutSlotSpan(value);
        const int widgetLocal = index % perPage;
        const int widgetColumn = widgetLocal % columns;
        const int widgetRow = widgetLocal / columns;
        if (widgetColumn + widgetSize.columns > columns ||
            widgetRow + widgetSize.rows > rows) {
            occupied[static_cast<std::size_t>(index)] = true;
            continue;
        }
        for (int dy = 0; dy < widgetSize.rows; ++dy) {
            for (int dx = 0; dx < widgetSize.columns; ++dx) {
                const int cell = index + dy * columns + dx;
                if (cell < static_cast<int>(occupied.size()))
                    occupied[static_cast<std::size_t>(cell)] = true;
            }
        }
    }

    for (int dy = 0; dy < size.rows; ++dy) {
        for (int dx = 0; dx < size.columns; ++dx) {
            const int cell = targetSlot + dy * columns + dx;
            if (cell >= static_cast<int>(occupied.size()) ||
                occupied[static_cast<std::size_t>(cell)])
                return false;
        }
    }
    return true;
}

void WiiUMenuApp::normalizeWidgetPlacements() {
    if (m_layoutSlots.empty()) return;
    const int columns = effectiveGridColumns();
    const int rows = effectiveGridRows();
    const int perPage = std::max(1, columns * rows);

    struct Placement {
        std::uint64_t titleId = 0;
        int anchor = -1;
        switchu::widgets::WidgetSize size;
    };
    std::vector<Placement> placements;
    for (int index = 0; index < static_cast<int>(m_layoutSlots.size()); ++index) {
        const std::uint64_t titleId = m_layoutSlots[static_cast<std::size_t>(index)];
        const auto* widget = m_widgetStore.find(
            switchu::widgets::widgetIdFromTitleId(titleId));
        switchu::widgets::WidgetSize size{1, 1};
        if (widget) {
            const auto sizes = switchu::widgets::supportedSizes(
                widget->type, AppLayoutMode::Grid);
            if (sizes.empty()) continue;
            size = switchu::widgets::demoteWidgetTileToFit(
                widget->type, widget->size, AppLayoutMode::Grid, columns, rows);
        } else {
            const bool isGame = std::any_of(m_allApps.begin(), m_allApps.end(),
                [titleId](const AppEntry& app) { return app.titleId == titleId; });
            const bool isFolder = isFolderTitleId(titleId);
            if (!isGame && !isFolder) continue;
            size = switchu::widgets::demoteGameTileToFit(
                gameGridSize(titleId, AppLayoutMode::Grid), columns, rows);
        }
        if (size.columns > 1 || size.rows > 1)
            placements.push_back({titleId, index, size});
    }
    if (placements.empty()) return;

    std::vector<bool> reserved(m_layoutSlots.size(), false);
    for (int index = 0; index < static_cast<int>(m_layoutSlots.size()); ++index) {
        const std::uint64_t titleId = m_layoutSlots[static_cast<std::size_t>(index)];
        reserved[static_cast<std::size_t>(index)] = titleId != 0;
        if (const auto* widget = m_widgetStore.find(
                switchu::widgets::widgetIdFromTitleId(titleId));
            widget && switchu::widgets::supportedSizes(
                widget->type, AppLayoutMode::Grid).empty())
            reserved[static_cast<std::size_t>(index)] = false;
    }
    std::vector<bool> occupied(m_layoutSlots.size(), false);

    auto fits = [&](int anchor, switchu::widgets::WidgetSize size) {
        if (anchor < 0 || anchor >= static_cast<int>(m_layoutSlots.size()))
            return false;
        const int local = anchor % perPage;
        const int column = local % columns;
        const int row = local / columns;
        if (column + size.columns > columns || row + size.rows > rows)
            return false;
        for (int dy = 0; dy < size.rows; ++dy) {
            for (int dx = 0; dx < size.columns; ++dx) {
                const int cell = anchor + dy * columns + dx;
                if (cell >= static_cast<int>(reserved.size()) ||
                    reserved[static_cast<std::size_t>(cell)] ||
                    occupied[static_cast<std::size_t>(cell)])
                    return false;
            }
        }
        return true;
    };
    auto occupy = [&](int anchor, switchu::widgets::WidgetSize size) {
        for (int dy = 0; dy < size.rows; ++dy)
            for (int dx = 0; dx < size.columns; ++dx)
                occupied[static_cast<std::size_t>(anchor + dy * columns + dx)] = true;
    };

    for (const auto& placement : placements) {
        reserved[static_cast<std::size_t>(placement.anchor)] = false;
        int target = fits(placement.anchor, placement.size) ? placement.anchor : -1;
        if (target < 0) {
            for (int candidate = 0;
                 candidate < static_cast<int>(m_layoutSlots.size()); ++candidate) {
                if (fits(candidate, placement.size)) {
                    target = candidate;
                    break;
                }
            }
        }
        if (target < 0) {
            const std::size_t oldSize = m_layoutSlots.size();
            m_layoutSlots.resize(oldSize + static_cast<std::size_t>(perPage), 0);
            reserved.resize(m_layoutSlots.size(), false);
            occupied.resize(m_layoutSlots.size(), false);
            for (int candidate = static_cast<int>(oldSize);
                 candidate < static_cast<int>(m_layoutSlots.size()); ++candidate) {
                if (fits(candidate, placement.size)) {
                    target = candidate;
                    break;
                }
            }
        }
        if (target < 0) {
            reserved[static_cast<std::size_t>(placement.anchor)] = true;
            continue;
        }
        if (target != placement.anchor) {
            m_layoutSlots[static_cast<std::size_t>(placement.anchor)] = 0;
            m_layoutSlots[static_cast<std::size_t>(target)] = placement.titleId;
            m_layoutDirty = true;
        }
        reserved[static_cast<std::size_t>(target)] = true;
        occupy(target, placement.size);
    }
}

std::string WiiUMenuApp::resolveWidgetAssetRef(const std::string& assetRef) const {
    if (assetRef.empty() || assetRef.find("..") != std::string::npos ||
        assetRef.find('\\') != std::string::npos)
        return {};
    if (assetRef.rfind("widget:", 0) == 0) {
        const std::string relative = assetRef.substr(7);
        return relative.empty() ? std::string()
            : std::string(switchu::widgets::WidgetStore::kAssetRoot) + "/" + relative;
    }
    if (assetRef.rfind("theme:", 0) == 0) {
        const std::string relative = assetRef.substr(6);
        if (relative.empty() || m_effectivePreset.installPath.empty()) return {};
        return m_effectivePreset.installPath + "/" + relative;
    }
    return {};
}

bool WiiUMenuApp::carouselMotionActive() const {
    if (!m_grid)
        return false;
    return m_grid->isTransitioning() || m_grid->isEdgeBumping() ||
           m_grid->isDynamicLineScrolling() ||
           m_grid->isLineDragActive() || m_grid->isLayoutMorphing();
}

bool WiiUMenuApp::scrollMotionActive() const {
    if (!m_grid)
        return false;
    if (carouselMotionActive())
        return true;
    // Every tabbed overlay shares the same rail/content scroll model. Checking
    // them together keeps the HOME background LOD off when Game Options,
    // Folder Options or Theme Shop scrolls, not just Settings; the carousel is
    // split out above so its field can keep animating.
    auto tabbedScrolling = [](const auto& screen) {
        return screen && screen->isActive() && screen->isScrollMotionActive();
    };
    return tabbedScrolling(m_settings) ||
           tabbedScrolling(m_themeShop) ||
           tabbedScrolling(m_gameOptions) ||
           tabbedScrolling(m_folderOptions) ||
           tabbedScrolling(m_autoThemeScreen) ||
           (m_quickSettings && m_quickSettings->isActive() &&
            m_quickSettings->isPlaylistScrollActive());
}

void WiiUMenuApp::syncWidgetPageAssets() {
    if (!m_grid || m_grid->allIcons().empty()) return;

    const auto& icons = m_grid->allIcons();
    const bool dynamicLine = m_appLayoutMode == AppLayoutMode::DynamicLine;
    const bool wiiChannelFace = m_appLayoutMode == AppLayoutMode::Grid
        && m_openFolderId == 0 && m_homeLayout == HomeLayoutPreset::Wii;
    const int page = dynamicLine
        ? std::max(0, m_grid->focusedGlobalIndex())
        : m_grid->currentPage();
    const bool sliding = m_grid->isTransitioning();
    // Only HOME motion drives the icon streamer. Scrolling inside Settings or
    // another overlay used to cancel HOME poster decodes and reset the streamer
    // page, leaving cleanup work for the first scroll after the overlay closed.
    const bool scrollMotion = carouselMotionActive();
    m_iconStreamer.setScrollActive(scrollMotion);
    // A hard fling crosses more tiles than the normal ±4 warm window can
    // cover. The streamer widens to six while the row is quick and lingers
    // briefly through the settle instead of snapping back to four mid-glide. A
    // moving row asks for cheap proxy art rather than full posters.
    m_iconStreamer.updateFastCarouselDrag(dynamicLine, m_grid->lineMotionSpeed());
    // Keep the streamer pumped when a visible tile actually needs art. The
    // idle every-other-frame pump is for rest, not for every crossed tile: a
    // moving row lands one cheap proxy per frame, then upgrades the window to
    // full posters once it settles.
    const int streamPageSize = dynamicLine ? 1
                                          : std::max(1, m_grid->iconsPerPage());
    const bool needsVisible = m_iconStreamer.needsVisibleLoads(page, streamPageSize);
    const bool layoutMorphing = m_grid->isLayoutMorphing();
    if (!layoutMorphing &&
        (needsVisible ||
         (!scrollMotion && (m_widgetAssetStreamTick++ & 1u) == 0u)))
        m_iconStreamer.onPageChanged(page, streamPageSize, app().gpu(),
                                     app().renderer(), icons);
    // The streamer above already reprioritized the visible tile for this focus.
    // During any carousel motion the selection crosses tiles faster than
    // widget/game artwork can settle, so rescanning the whole library on every
    // crossed tile is pure frame cost. Defer that pass until the row stops; the
    // stale page marker makes the next normal sync rebuild exactly once.
    if (dynamicLine && scrollMotion)
        return;
    // A slide switches m_page immediately, but the pre-slide window already
    // kept the outgoing page and warmed both neighbours. Hold the keep/current
    // rebuild for every frame of the animation, not just its first frame:
    // m_widgetAssetPage stays stale on purpose, so pageChanged would otherwise
    // trigger the full scan again on the second slide frame. Rebuild exactly
    // once when the slide ends.
    if (sliding) {
        if (!m_widgetAssetsWereSliding) {
            // Attach art that is already resident to the incoming page without
            // rebuilding the keep/current maps. Without this, a wide or poster
            // tile that already has a loaded texture could spend the slide on
            // its icon fallback merely because the full rebuild is deferred.
            if (m_appLayoutMode == AppLayoutMode::Grid) {
                const int perPage = std::max(1, m_grid->iconsPerPage());
                const int begin = page * perPage;
                const int end = std::min(begin + perPage,
                                         static_cast<int>(icons.size()));
                for (int i = begin; i < end; ++i) {
                    auto* icon = icons[static_cast<std::size_t>(i)].get();
                    if (!icon || icon->entryKind() != GridEntryKind::Application)
                        continue;
                    const int cols = icon->gridSpanColumns();
                    const int rows = icon->gridSpanRows();
                    const bool wide = switchu::widgets::isLandscapeWideGameTile(cols, rows)
                        || wiiChannelFace;
                    const bool tall = switchu::widgets::isTallPosterGameTile(cols, rows);
                    if (!wide && !tall)
                        continue;
                    const auto artwork = m_gameArtwork.find(icon->titleId());
                    if (artwork != m_gameArtwork.end()) {
                        if (wide) {
                            icon->setWideGameTextures(artwork->second.hero.get(),
                                                      artwork->second.logo.get());
                        }
                        if (tall)
                            icon->setTallGamePoster(artwork->second.poster.get());
                    } else {
                        // Never leave the previous title's face on a recycled tile.
                        if (wide)
                            icon->setWideGameTextures(nullptr, nullptr);
                        if (tall)
                            icon->setTallGamePoster(nullptr);
                        // Leave the decode request to the slide-end rebuild so
                        // a worker never starts competing with the slide itself.
                    }
                }
            }
            m_widgetAssetsWereSliding = true;
        }
        return;
    }
    const bool pageChanged = page != m_widgetAssetPage;
    const bool transitionEnded = m_widgetAssetsWereSliding && !sliding;
    const bool iconsChanged = m_widgetAssetKeepScratch.size() != icons.size();
    // Fast scrolling only moves the scroll offset. If the page, transition
    // state and icon count are unchanged this pass would rebuild the same
    // keep/current maps, so skip two full-library clears and scans per frame.
    if (!pageChanged && !transitionEnded && !iconsChanged
        && sliding == m_widgetAssetsWereSliding)
        return;

    // The page is stationary again and its visible uploads may still be
    // landing. A short burst doubles the cheap-icon upload budget so the
    // arriving page fills immediately instead of trickling in at two per frame.
    if (transitionEnded)
        m_iconStreamer.startBurst(0.45f);

    m_widgetAssetCurrentScratch.assign(icons.size(), 0);
    m_widgetAssetKeepScratch.assign(icons.size(), 0);
    auto& current = m_widgetAssetCurrentScratch;
    auto& keep = m_widgetAssetKeepScratch;
    m_widgetAssetPage = page;
    m_widgetAssetsWereSliding = sliding;

    if (dynamicLine) {
        // The carousel renderer keeps roughly four neighbours on each side in
        // view. One extra item avoids a decode exactly as it enters the clip.
        const int begin = std::max(0, page - 5);
        const int end = std::min(static_cast<int>(icons.size()), page + 6);
        for (int i = begin; i < end; ++i) {
            keep[static_cast<std::size_t>(i)] = true;
            current[static_cast<std::size_t>(i)] = true;
        }
    } else {
        const int perPage = std::max(1, m_grid->iconsPerPage());
        const int totalPages = std::max(1, m_grid->totalPages());
        const auto markPage = [&](int wantedPage, bool visibleNow) {
            if (wantedPage < 0 || wantedPage >= totalPages) return;
            const int begin = wantedPage * perPage;
            const int end = std::min(begin + perPage,
                                     static_cast<int>(icons.size()));
            for (int i = begin; i < end; ++i) {
                keep[static_cast<std::size_t>(i)] = true;
                if (visibleNow)
                    current[static_cast<std::size_t>(i)] = true;
            }
        };
        markPage(page, true);
        // Adjacent pages are warmed progressively while idle. Normal page
        // changes therefore never decode a GIF in the middle of the slide.
        markPage(page - 1, false);
        markPage(page + 1, false);
        if (wiiChannelFace) {
            // The Wii channel wall shows one clipped column from each
            // neighbouring page, so those tiles count as visible and fetch
            // their channel artwork together with the current page.
            const int cols = std::max(1, m_grid->columns());
            const int rows = std::max(1, m_grid->rowsPerPage());
            const auto markPeekColumn = [&](int wantedPage, int col) {
                if (wantedPage < 0 || wantedPage >= totalPages)
                    return;
                const int pageStart = wantedPage * perPage;
                for (int row = 0; row < rows; ++row) {
                    const int index = pageStart + row * cols + col;
                    if (index < 0 || index >= static_cast<int>(icons.size()))
                        continue;
                    keep[static_cast<std::size_t>(index)] = true;
                    current[static_cast<std::size_t>(index)] = true;
                }
            };
            markPeekColumn(page - 1, cols - 1);
            markPeekColumn(page + 1, 0);
        }
        // A page jump can be wider than one page. Keep the page that is still
        // sliding out so eviction cannot blank the outgoing half of the
        // transition.
        if (sliding)
            markPage(m_grid->slidePrevPage(), false);
    }

    // Each wide card owns a 640x360 hero (+ logo); each tall 2x3 owns a
    // 400x600 poster. Loading those for the whole grid exhausted the 32 MiB
    // Deko image budget — keep only the page being rendered (plus the
    // outgoing page during a slide) resident.
    std::unordered_set<std::uint64_t> currentGameArtwork;
    std::unordered_set<std::uint64_t> retainedGameArtwork;
    for (std::size_t i = 0; i < icons.size(); ++i) {
        const auto* icon = icons[i].get();
        if (!icon
            || (icon->entryKind() != GridEntryKind::Application
                && icon->entryKind() != GridEntryKind::Folder))
            continue;
        const int cols = icon->gridSpanColumns();
        const int rows = icon->gridSpanRows();
        // 2x1 / 4x2 landscape + 2x3 tall tiles own dedicated GPU art
        // (applications and multi-cell folder faces). Wii channel tiles also
        // use the landscape gridWide/hero face even at 1x1.
        if (!switchu::widgets::isLandscapeWideGameTile(cols, rows)
            && !switchu::widgets::isTallPosterGameTile(cols, rows)
            && !wiiChannelFace)
            continue;
        if (current[i]) {
            currentGameArtwork.insert(icon->titleId());
            retainedGameArtwork.insert(icon->titleId());
        } else if (sliding && keep[i]) {
            retainedGameArtwork.insert(icon->titleId());
        }
        if (icon == m_editSourceIcon)
            retainedGameArtwork.insert(icon->titleId());
    }

    m_gameArtworkDecodeQueue.erase(
        std::remove_if(m_gameArtworkDecodeQueue.begin(), m_gameArtworkDecodeQueue.end(),
            [&currentGameArtwork](std::uint64_t titleId) {
                return !currentGameArtwork.count(titleId);
            }),
        m_gameArtworkDecodeQueue.end());
    if (m_gameArtworkDecode &&
        !currentGameArtwork.count(m_gameArtworkDecode->titleId))
        m_gameArtworkDecode->cancelled.store(true);
    if (m_gameArtworkReady &&
        !currentGameArtwork.count(m_gameArtworkReady->titleId)) {
        m_gameArtworkReady.reset();
        m_gameArtworkUploadTextures = {};
        m_gameArtworkUploadStage = 0;
    }

    std::vector<std::uint64_t> releaseGameArtwork;
    for (const auto& entry : m_gameArtwork) {
        if (!retainedGameArtwork.count(entry.first))
            releaseGameArtwork.push_back(entry.first);
    }
    if (!releaseGameArtwork.empty()) {
        for (const auto& icon : icons) {
            if (icon && std::find(releaseGameArtwork.begin(),
                                  releaseGameArtwork.end(), icon->titleId()) !=
                            releaseGameArtwork.end()) {
                icon->setWideGameTextures(nullptr, nullptr);
                icon->setTallGamePoster(nullptr);
            }
        }
        // Texture destruction hands its descriptor and image memory to the
        // renderer/device retire queues, so erasing must not wait for the GPU:
        // a page change during fast scrolling would otherwise stall a frame.
        for (const std::uint64_t titleId : releaseGameArtwork)
            m_gameArtwork.erase(titleId);
#ifdef NXUI_BACKEND_DEKO3D
        app().renderer().reclaimReleasedTextureSlotsAfterIdle();
#endif
        DebugLog::log("[game-artwork] released=%zu page=%d gpu=%llu/%llu",
                      releaseGameArtwork.size(), page,
                      static_cast<unsigned long long>(app().gpu().imageMemoryUsed()),
                      static_cast<unsigned long long>(app().gpu().imageMemoryBudget()));
    }
    if (m_appLayoutMode == AppLayoutMode::Grid) {
        for (std::size_t i = 0; i < icons.size(); ++i) {
            auto* icon = icons[i].get();
            if (!icon || !current[i]
                || (icon->entryKind() != GridEntryKind::Application
                    && icon->entryKind() != GridEntryKind::Folder))
                continue;
            const int cols = icon->gridSpanColumns();
            const int rows = icon->gridSpanRows();
            if (!switchu::widgets::isLandscapeWideGameTile(cols, rows)
                && !wiiChannelFace) {
                // A span change (2x1 -> portrait) must drop the wide face too.
                icon->setWideGameTextures(nullptr, nullptr);
                continue;
            }
            const auto artwork = m_gameArtwork.find(icon->titleId());
            if (artwork != m_gameArtwork.end()) {
                icon->setWideGameTextures(artwork->second.hero.get(),
                                          artwork->second.logo.get());
            } else {
                // A recycled tile can still point at the previous title's
                // hero/logo while this title decodes. Clear both first so one
                // game's logo never sits on another game's card.
                icon->setWideGameTextures(nullptr, nullptr);
                ensureGameArtwork(icon->titleId());
            }
        }
    } else {
        for (std::size_t i = 0; i < icons.size(); ++i) {
            auto* icon = icons[i].get();
            if (icon
                && (icon->entryKind() == GridEntryKind::Application
                    || icon->entryKind() == GridEntryKind::Folder)) {
                icon->setWideGameTextures(nullptr, nullptr);
                icon->setTallGamePoster(nullptr);
            }
        }
    }

    if (pageChanged || transitionEnded) {
        for (std::size_t i = 0; i < icons.size(); ++i) {
            if (current[i] && icons[i])
                icons[i]->allowWidgetImageAssetRetry();
        }
    }

    // Decoding is performed by the worker pool. Keep the Deko side deliberately
    // small: at most two finished frames are uploaded per UI frame.
    int animationUploads = 0;
    for (const auto& icon : icons) {
        if (!icon || !icon->isWidgetImageAssetLoading()) continue;
        if (animationUploads >= 2) break;
        if (icon->pollWidgetImageAssetLoad(app().gpu(), app().renderer()))
            ++animationUploads;
    }

    bool currentNeedsMemory = false;
    for (std::size_t i = 0; i < icons.size(); ++i) {
        const auto* icon = icons[i].get();
        if (current[i] && icon && icon->hasWidgetImageAsset() &&
            !icon->isWidgetImageAssetLoaded() &&
            !icon->widgetImageAssetLoadAttempted()) {
            currentNeedsMemory = true;
            break;
        }
    }

    // The keep window retains the incoming and outgoing pages while a slide
    // is running. Everything outside it is safe to unload immediately, even
    // mid-slide: waiting for the transition to end let a fast scroll keep every
    // visited page's widget assets resident until it stopped.
    std::vector<GlossyIcon*> release;
    constexpr std::uint64_t kCurrentPageReserve = 12u * 1024u * 1024u;
    const bool reclaimPrefetchForCurrent = !sliding && currentNeedsMemory &&
        app().gpu().imageMemoryAvailable() < kCurrentPageReserve;
    for (std::size_t i = 0; i < icons.size(); ++i) {
        auto* icon = icons[i].get();
        const bool retainedForSmoothPaging = keep[i] &&
            !(reclaimPrefetchForCurrent && !current[i]);
        if (!icon || retainedForSmoothPaging || icon == m_editSourceIcon ||
            !icon->hasWidgetImageAsset() ||
            (!icon->isWidgetImageAssetLoaded() &&
             !icon->isWidgetImageAssetLoading()))
            continue;
        release.push_back(icon);
    }
    if (!release.empty()) {
        // Texture destruction retires GPU resources lazily, so a full idle
        // wait here only stalls the first frame after a page change. Release
        // the slots immediately and let retirement catch up with the GPU.
        bool released = false;
        for (auto* icon : release)
            released = icon->unloadWidgetImageAsset() || released;
#ifdef NXUI_BACKEND_DEKO3D
        if (released)
            app().renderer().reclaimReleasedTextureSlotsAfterIdle();
#endif
        DebugLog::log("[widget-assets] released=%zu page=%d gpu=%llu/%llu",
                      release.size(), page,
                      static_cast<unsigned long long>(app().gpu().imageMemoryUsed()),
                      static_cast<unsigned long long>(app().gpu().imageMemoryBudget()));
    }

    // Visible assets have priority and are all attempted before rendering.
    // A failure is remembered until the page changes, preventing an expensive
    // GIF decode loop when the fixed GPU budget is genuinely exhausted.
    for (std::size_t i = 0; i < icons.size(); ++i) {
        auto* icon = icons[i].get();
        if (!current[i] || !icon || !icon->hasWidgetImageAsset() ||
            icon->isWidgetImageAssetLoaded() ||
            icon->widgetImageAssetLoadAttempted())
            continue;
        icon->startWidgetImageAssetLoad(
            m_threadPool, app().gpu(), app().renderer());
    }

    if (sliding) return;

    // Decode at most one off-screen asset per frame. Keep enough space for
    // text and for a reasonably-sized current-page animation; prefetching is
    // opportunistic and must never starve the UI itself.
    constexpr std::uint64_t kPrefetchReserve = 8u * 1024u * 1024u;
    if (app().gpu().imageMemoryAvailable() <= kPrefetchReserve) return;
    for (std::size_t i = 0; i < icons.size(); ++i) {
        auto* icon = icons[i].get();
        if (!keep[i] || current[i] || !icon ||
            !icon->hasWidgetImageAsset() || icon->isWidgetImageAssetLoaded() ||
            icon->widgetImageAssetLoadAttempted())
            continue;
        icon->startWidgetImageAssetLoad(
            m_threadPool, app().gpu(), app().renderer());
        break;
    }
}

std::vector<std::pair<std::string, std::string>>
WiiUMenuApp::listWidgetAssets(bool screenshotsOnly) const {
    std::vector<std::pair<std::string, std::string>> result;
    std::unordered_set<std::string> seen;
    auto supported = [](std::string extension) {
        std::transform(extension.begin(), extension.end(), extension.begin(),
            [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        return extension == ".png" || extension == ".jpg" || extension == ".jpeg"
            || extension == ".webp" || extension == ".gif";
    };
    auto scan = [&](const std::string& root, const std::string& referencePrefix,
                    const std::string& relativeBase) {
        std::error_code ec;
        if (root.empty() || !std::filesystem::is_directory(root, ec)) return;
        std::filesystem::recursive_directory_iterator iterator(
            root, std::filesystem::directory_options::skip_permission_denied, ec);
        const std::filesystem::recursive_directory_iterator end;
        for (; !ec && iterator != end && result.size() < 64; iterator.increment(ec)) {
            if (!iterator->is_regular_file(ec) || !supported(iterator->path().extension().string()))
                continue;
            std::string relative = iterator->path().string().substr(root.size());
            while (!relative.empty() && relative.front() == '/') relative.erase(relative.begin());
            if (relative.empty()) continue;
            std::string stored = referencePrefix + relativeBase + relative;
            if (!seen.insert(stored).second) continue;
            result.emplace_back(iterator->path().filename().string(), std::move(stored));
        }
    };

    const std::string widgetRoot = switchu::widgets::WidgetStore::kAssetRoot;
    if (screenshotsOnly) {
        scan(widgetRoot + "/screenshots", "widget:", "screenshots/");
    } else {
        scan(widgetRoot, "widget:", "");
    }
    if (!m_effectivePreset.installPath.empty()) {
        const std::string& themeRoot = m_effectivePreset.installPath;
        if (screenshotsOnly) {
            scan(themeRoot + "/widgets/screenshots", "theme:", "widgets/screenshots/");
            scan(themeRoot + "/screenshots", "theme:", "screenshots/");
        } else {
            scan(themeRoot + "/widgets", "theme:", "widgets/");
            scan(themeRoot + "/assets/widgets", "theme:", "assets/widgets/");
        }
    }
    std::sort(result.begin(), result.end(), [](const auto& left, const auto& right) {
        return left.first < right.first;
    });
    return result;
}

std::string WiiUMenuApp::randomScreenshotPath(std::uint32_t widgetId) const {
    const auto assets = listWidgetAssets(true);
    if (assets.empty()) return {};
    const std::uint64_t bucket = static_cast<std::uint64_t>(std::time(nullptr)) / 60u;
    const std::size_t index = static_cast<std::size_t>(
        (bucket * 11400714819323198485ull + widgetId) % assets.size());
    return resolveWidgetAssetRef(assets[index].second);
}

void WiiUMenuApp::showAddContextMenu(int targetSlot, const nxui::Rect& anchor) {
    if (!m_contextMenu || m_openFolderId != 0) return;
    auto& i18n = nxui::I18n::instance();
    if (!m_contextMenu->isActive())
        m_contextMenuReturnFocus = focusManager().current();
    m_contextMenu->show(anchor, i18n.tr("add.title", "Add"), {
        {i18n.tr("folder.create", "Create new folder"),
         [this, targetSlot]() {
             m_contextMenu->hide();
             createFolder(targetSlot);
         }},
        {i18n.tr("widget.create", "Create new widget"),
         [this, targetSlot, anchor]() { showWidgetTypeMenu(targetSlot, anchor); }},
    });
    m_audio.playSfx(Sfx::ModalShow);
    focusManager().setFocus(m_contextMenu.get());
}

void WiiUMenuApp::showWidgetTypeMenu(int targetSlot, const nxui::Rect& anchor) {
    auto& i18n = nxui::I18n::instance();
    std::vector<ContextMenu::Item> items;
    for (auto type : {switchu::widgets::WidgetType::Clock,
                      switchu::widgets::WidgetType::RecentlyPlayed,
                      switchu::widgets::WidgetType::RecentPlaytime,
                      switchu::widgets::WidgetType::ImagePin,
                      switchu::widgets::WidgetType::Batteries}) {
        if (switchu::widgets::supportedSizes(type, m_appLayoutMode).empty())
            continue;
        items.push_back({widgetTypeLabel(type),
            [this, targetSlot, anchor, type]() {
                showWidgetSizeMenu(targetSlot, anchor, type);
            }});
    }
    m_contextMenu->show(anchor, i18n.tr("widget.choose_type", "Choose widget"),
                        std::move(items), 0,
                        [this, targetSlot, anchor]() {
                            showAddContextMenu(targetSlot, anchor);
                        });
    focusManager().setFocus(m_contextMenu.get());
}

void WiiUMenuApp::showWidgetSizeMenu(int targetSlot, const nxui::Rect& anchor,
                                     switchu::widgets::WidgetType type) {
    auto& i18n = nxui::I18n::instance();
    std::vector<ContextMenu::Item> items;
    for (const auto size : switchu::widgets::supportedSizes(type, m_appLayoutMode)) {
        const bool available = canPlaceWidget(targetSlot, size);
        // ASCII "x" — UTF-8 × was mojibaked in source and showed as ├ù.
        const std::string label = std::to_string(size.columns) + "x"
            + std::to_string(size.rows)
            + (available ? std::string()
                         : " - " + i18n.tr("widget.no_space", "No space"));
        items.push_back({label, [this, targetSlot, anchor, type, size]() {
            if (type == switchu::widgets::WidgetType::ImagePin)
                showWidgetAssetMenu(targetSlot, anchor, type, size);
            else
                createWidget(targetSlot, type, size);
        }, available});
    }
    m_contextMenu->show(anchor, i18n.tr("widget.choose_size", "Choose size"),
                        std::move(items), 0,
                        [this, targetSlot, anchor]() {
                            showWidgetTypeMenu(targetSlot, anchor);
                        });
    focusManager().setFocus(m_contextMenu.get());
}

void WiiUMenuApp::showWidgetAssetMenu(int targetSlot, const nxui::Rect& anchor,
                                      switchu::widgets::WidgetType type,
                                      switchu::widgets::WidgetSize size) {
    auto assets = listWidgetAssets(false);
    auto& i18n = nxui::I18n::instance();
    if (assets.empty()) {
        nxui::Widget* returnFocus = m_contextMenuReturnFocus;
        m_contextMenu->hide();
        m_dialogReturnFocus = returnFocus;
        m_dialog->show(i18n.tr("widget.no_assets_title", "No widget images"),
            i18n.tr("widget.no_assets_desc",
                "Add PNG, JPG, WebP or GIF files to sdmc:/config/SwitchU/widgets/assets/ or to the active theme's widgets folder."),
            {{i18n.tr("button.ok", "OK"), {}, true}});
        focusManager().setFocus(m_dialog.get());
        return;
    }
    std::vector<ContextMenu::Item> items;
    items.reserve(assets.size());
    for (auto& [label, reference] : assets) {
        items.push_back({label, [this, targetSlot, type, size, reference]() {
            createWidget(targetSlot, type, size, reference);
        }});
    }
    m_contextMenu->show(anchor, i18n.tr("widget.choose_image", "Choose image"),
                        std::move(items), 0,
                        [this, targetSlot, anchor, type]() {
                            showWidgetSizeMenu(targetSlot, anchor, type);
                        });
    focusManager().setFocus(m_contextMenu.get());
}

void WiiUMenuApp::createWidget(int targetSlot, switchu::widgets::WidgetType type,
                               switchu::widgets::WidgetSize size,
                               const std::string& assetRef) {
    size = switchu::widgets::validatedSize(type, size, m_appLayoutMode);
    if (size.columns <= 0 || size.rows <= 0) return;
    if (!canPlaceWidget(targetSlot, size)) return;
    const std::uint32_t id = m_widgetStore.create(type, size, assetRef);
    if (id == 0 || !saveWidgetsOrReport("create")) return;
    m_layoutSlots[static_cast<std::size_t>(targetSlot)] =
        switchu::widgets::widgetTitleId(id);
    m_layoutDirty = true;
    saveMenuLayout();
    if (m_contextMenu) m_contextMenu->hide();
    m_audio.playSfx(Sfx::ConfirmPositive);
    applyDisplayModel(buildRootFolderModel(), switchu::widgets::widgetTitleId(id), true);
}

void WiiUMenuApp::showWidgetOptionsMenu(std::uint32_t widgetId, int slot,
                                        const nxui::Rect& anchor) {
    const auto* widget = m_widgetStore.find(widgetId);
    if (!widget || !m_contextMenu) return;
    m_contextMenuReturnFocus = focusManager().current();
    auto& i18n = nxui::I18n::instance();
    std::vector<ContextMenu::Item> items;
    for (const auto size : switchu::widgets::supportedSizes(widget->type, m_appLayoutMode)) {
        const bool available = canPlaceWidget(slot, size, widgetId);
        const std::string label = i18n.tr("widget.resize", "Resize") + " "
            + std::to_string(size.columns) + "x" + std::to_string(size.rows);
        items.push_back({label, [this, widgetId, size]() {
            if (!m_widgetStore.setSize(widgetId, size)) {
                m_contextMenu->hide();
                return;
            }
            if (!saveWidgetsOrReport("resize")) return;
            m_contextMenu->hide();
            applyDisplayModel(buildRootFolderModel(),
                              switchu::widgets::widgetTitleId(widgetId), false);
        }, available});
    }
    items.push_back({i18n.tr("widget.delete", "Delete widget"),
        [this, widgetId]() {
            if (!m_widgetStore.remove(widgetId) || !saveWidgetsOrReport("delete")) return;
            const auto pseudoId = switchu::widgets::widgetTitleId(widgetId);
            m_retainedImagePins.erase(pseudoId);
            std::replace(m_layoutSlots.begin(), m_layoutSlots.end(), pseudoId,
                         std::uint64_t{0});
            m_layoutDirty = true;
            saveMenuLayout();
            m_contextMenu->hide();
            applyDisplayModel(buildRootFolderModel(), 0, false);
            m_audio.playSfx(Sfx::ConfirmPositive);
        }});
    m_contextMenu->show(anchor, widgetTypeLabel(widget->type), std::move(items));
    m_audio.playSfx(Sfx::ModalShow);
    focusManager().setFocus(m_contextMenu.get());
}

void WiiUMenuApp::renameFolder(std::uint32_t folderId) {
    const auto* folder = m_folderStore.find(folderId);
    if (!folder) return;
    const std::string oldName = folder->name;
    auto& i18n = nxui::I18n::instance();
    requestTextEntry(i18n.tr("folder.rename", "Rename"),
        i18n.tr("folder.rename_guide", "Rename folder"), oldName, 48, false,
        [this, folderId, oldName](const std::string& name) {
            if (name.empty() || name == oldName) return;
            m_folderStore.rename(folderId, name);
            if (!saveFoldersOrReport("rename")) return;
            if (m_openFolderId == folderId && m_folderHeaderLabel)
                m_folderHeaderLabel->setText(name);
            else
                applyDisplayModel(buildRootFolderModel(), folderTitleId(folderId), false);
            // Keep the per-game Folders list showing the new name when the
            // rename was started from that sheet.
            if (m_gameOptions && m_gameOptions->isActive() && m_gameOptionsTitleId != 0)
                m_gameOptions->setFolders(gameFolderEntries(m_gameOptionsTitleId));
        });
}

void WiiUMenuApp::requestOpenFolder(std::uint32_t folderId, std::uint64_t focusTitleId) {
    if (!m_folderStore.find(folderId) || m_folderCaptureRequested) return;
    m_requestedFolderId = folderId;
    m_folderOpenFocusTitleId = focusTitleId;
    m_folderCaptureRequested = true;
    m_folderCaptureReady = false;
    m_folderZoomOriginRect = folderTileRect(folderId);
    if (m_cursor) m_cursor->setVisible(false);
}

void WiiUMenuApp::flipPageFromEdge(int dir) {
    if (!m_grid || m_grid->isTransitioning())
        return;
    // Single-row scrolls by focus index; grid edge-paging must not run.
    if (m_appLayoutMode == AppLayoutMode::DynamicLine)
        return;
    const int target = m_grid->currentPage() + dir;
    if (target < 0 || target >= m_grid->totalPages()) {
        m_grid->bumpEdge(dir);
        return;
    }

    const int cols = std::max(1, m_grid->columns());
    const int perPage = std::max(1, m_grid->iconsPerPage());
    const int global = m_grid->focusedGlobalIndex();
    const int row = global >= 0 ? (global % perPage) / cols : 0;

    m_grid->startPageTransition(target);

    // Carry on along the same row, entering from the opposite edge.
    const int col = (dir > 0) ? 0 : cols - 1;
    if (m_grid->focusGlobalIndex(target * perPage + row * cols + col)) {
        if (auto* focused = m_grid->focusManager().current())
            focusManager().setFocus(focused);
    }
    m_audio.playSfx(Sfx::PageChange);
}

void WiiUMenuApp::beginForcedCursorTeleport() {
    if (!m_cursor)
        return;
    if (!m_forceCursorTeleport)
        m_savedCursorInstantMotion = m_cursor->instantMotion();
    m_forceCursorTeleport = true;
    m_cursor->setInstantMotion(true);
}

void WiiUMenuApp::endForcedCursorTeleport() {
    if (!m_forceCursorTeleport)
        return;
    m_forceCursorTeleport = false;
    if (m_cursor)
        m_cursor->setInstantMotion(m_savedCursorInstantMotion
            || m_config.cursorMotionMode == 1);
}

void WiiUMenuApp::snapCursorToFocus() {
    // Instant place (Theme Shop m_snapGridFocus pattern). updateCursor used to
    // follow with 0.2s ease and reintroduce the blue jump on folder close /
    // leave-restore.
    m_snapHomeFocus = true;
    updateCursor();
}

nxui::Rect WiiUMenuApp::folderTileRect(std::uint32_t folderId) const {
    if (!m_grid)
        return {};
    const std::uint64_t tid = folderTitleId(folderId);
    const auto& icons = m_grid->allIcons();
    // Single-row mode keeps every icon as a child regardless of the page index,
    // so the page window below would miss a folder outside the first page and
    // the open animation would be skipped. Scan the whole row there.
    if (m_appLayoutMode == AppLayoutMode::DynamicLine) {
        for (const auto& icon : icons) {
            if (icon && icon->titleId() == tid)
                return icon->focusRect();
        }
        return {};
    }
    const int perPage = m_grid->iconsPerPage();
    const int start   = m_grid->currentPage() * perPage;
    const int end     = std::min(start + perPage,
                                 static_cast<int>(icons.size()));
    for (int i = start; i < end; ++i) {
        const auto& icon = icons[static_cast<std::size_t>(i)];
        if (icon && icon->titleId() == tid)
            return icon->focusRect();
    }
    return {};
}

void WiiUMenuApp::toggleAppLayoutMode() {
    if (m_layoutTransition.kind != LayoutTransitionKind::Idle)
        return;
    // Empty-page Minus hold opens the delete dialog; a further Minus press
    // must not flip layout under that modal (selector ends up orphaned).
    if (m_lockViewActive
        || (m_dialog && m_dialog->isActive())
        || (m_contextMenu && m_contextMenu->isActive())
        || (m_quickSettings && m_quickSettings->isActive())
        || (m_textEntry && m_textEntry->isActive())
        || (m_settings && m_settings->isActive())
        || (m_themeShop && m_themeShop->isActive())
        || (m_gameOptions && m_gameOptions->isActive())
        || (m_folderOptions && m_folderOptions->isActive())
        || (m_controllerTest && m_controllerTest->isActive())
        || (m_profileCarousel && m_profileCarousel->isActive())
        || (m_userSelect && m_userSelect->isActive()))
        return;
    if (m_openFolderId != 0) {
        // Folder layouts are session-only; cycle the two renderer modes.
        setAppLayoutMode(m_appLayoutMode == AppLayoutMode::Grid
                             ? AppLayoutMode::DynamicLine
                             : AppLayoutMode::Grid);
        return;
    }

    const int next = (static_cast<int>(m_homeLayout) + 1)
                   % kHomeLayoutPresetCount;
    setHomeLayoutPreset(static_cast<HomeLayoutPreset>(next));
}

void WiiUMenuApp::syncLayoutFlipState() {
    if (!m_layoutFlip)
        return;
    m_layoutFlip->setSingleRowActive(m_appLayoutMode == AppLayoutMode::DynamicLine);
}

std::string WiiUMenuApp::sortModeLabel() const {
    auto& i18n = nxui::I18n::instance();
    switch (m_config.sortMode) {
        case 1: return i18n.tr("hint.sort_alpha", "A-Z");
        case 2: return i18n.tr("hint.sort_recent", "Recent");
        default: return i18n.tr("hint.sort_custom", "My order");
    }
}

void WiiUMenuApp::cycleSortMode() {
    if (m_editMode || m_openFolderId != 0)
        return;
    m_config.sortMode = (m_config.sortMode + 1) % 3;
    m_config.save();
    m_audio.playSfx(Sfx::Navigate);
    reflowHomeGrid();
}

void WiiUMenuApp::configureDynamicLineNavigation(bool animateSidebar) {
    const bool dynamicLine = m_appLayoutMode == AppLayoutMode::DynamicLine;
    const bool inFolder = (m_openFolderId != 0);
    m_sidebar.setDynamicLineLayout(dynamicLine);
    syncGridShortcutInsets();
    placeLayoutFlipButton();

    if (m_grid) {
        // Sidebars stay hidden in folders — never wire titles into them.
        std::vector<nxui::Widget*> leftTargets;
        std::vector<nxui::Widget*> rightTargets;
        if (!inFolder) {
            leftTargets.reserve(m_sidebar.leftButtons().size() + 1);
            rightTargets.reserve(m_sidebar.rightButtons().size());
            if (auto search = m_sidebar.searchBar())
                leftTargets.push_back(search.get());
            for (const auto& button : m_sidebar.leftButtons())
                leftTargets.push_back(button.get());
            for (const auto& button : m_sidebar.rightButtons())
                rightTargets.push_back(button.get());
            // Each pinned socket belongs to whichever cluster it was added
            // to, so the grid reaches both ends of the split row.
            const auto& pins = m_sidebar.pinButtons();
            for (int slot = 0; slot < static_cast<int>(pins.size()); ++slot) {
                const auto& button = pins[static_cast<std::size_t>(slot)];
                if (!button || !button->isVisible())
                    continue;
                if (m_sidebar.gameShortcutSide(slot) == 0)
                    leftTargets.push_back(button.get());
                else
                    rightTargets.push_back(button.get());
            }
        }
        m_grid->setGridSideTargets(std::move(leftTargets), std::move(rightTargets));
        // Titles UP → Change View (folders keep clock + flip; no sidebars).
        nxui::Widget* chromeUp = nullptr;
        if (m_layoutFlip && m_layoutFlip->isVisible())
            chromeUp = m_layoutFlip.get();
        else if (!inFolder && m_profileLock)
            chromeUp = m_profileLock.get();
        m_grid->setDynamicLineUpTarget(chromeUp);
        // DOWN from the row lands on the info card when it is available. If the
        // focused tile is a folder/widget the card hides itself and FocusManager
        // falls back to spatial navigation.
        const bool switchHome = switchHomeLayoutActive();
        nxui::Widget* shortcutDown = nullptr;
        if (switchHome) {
            if (!m_sidebar.leftButtons().empty())
                shortcutDown = m_sidebar.leftButtons().front().get();
            else if (!m_sidebar.rightButtons().empty())
                shortcutDown = m_sidebar.rightButtons().front().get();
        }
        const bool cardDown = !switchHome && m_config.showInfoCard
            && m_infoCard && !inFolder;
        m_grid->setDynamicLineDownTarget(cardDown ? m_infoCard.get() : shortcutDown);
        if (switchHome) {
            m_grid->setDynamicLineUpTarget(nullptr);
            m_grid->setGridSideTargets({}, {});
        }
    }

    if (inFolder) {
        // Compact top chrome: clock + Change View (+ profile/battery). No
        // applet sidebars — DOWN from chrome always returns to folder titles.
        m_sidebar.setDynamicLineDownAction({});
        auto* flip = (m_layoutFlip && m_layoutFlip->isVisible())
            ? m_layoutFlip.get() : nullptr;
        auto* orient = (m_orientationBtn && m_orientationBtn->isVisible())
            ? m_orientationBtn.get() : nullptr;
        auto* lock = (m_profileLock && m_profileLock->isVisible())
            ? m_profileLock.get() : nullptr;
        auto* battery = (m_battery && m_battery->isVisible())
            ? m_battery.get() : nullptr;
        if (flip) {
            wireLayoutFlipNavigation();
            flip->setCustomNavigation(nxui::FocusDirection::LEFT,
                                      lock ? static_cast<nxui::Widget*>(lock)
                                           : static_cast<nxui::Widget*>(flip));
            flip->setCustomNavigation(nxui::FocusDirection::RIGHT,
                                      orient ? static_cast<nxui::Widget*>(orient)
                                             : (battery ? static_cast<nxui::Widget*>(battery)
                                                        : static_cast<nxui::Widget*>(flip)));
        }
        if (orient) {
            wireOrientationButtonNavigation();
            orient->setCustomNavigation(nxui::FocusDirection::LEFT,
                flip ? static_cast<nxui::Widget*>(flip)
                     : (lock ? static_cast<nxui::Widget*>(lock)
                             : static_cast<nxui::Widget*>(orient)));
            orient->setCustomNavigation(nxui::FocusDirection::RIGHT,
                battery ? static_cast<nxui::Widget*>(battery)
                        : static_cast<nxui::Widget*>(orient));
        }
        if (lock) {
            lock->setCustomNavigation(nxui::FocusDirection::LEFT, lock);
            lock->setCustomNavigation(nxui::FocusDirection::UP, lock);
            lock->setCustomNavigation(nxui::FocusDirection::RIGHT,
                                      flip ? static_cast<nxui::Widget*>(flip)
                                           : (orient ? static_cast<nxui::Widget*>(orient)
                                                     : (battery ? static_cast<nxui::Widget*>(battery)
                                                                : static_cast<nxui::Widget*>(lock))));
            lock->removeAction(static_cast<uint64_t>(nxui::Button::DDown));
            lock->removeAction(static_cast<uint64_t>(nxui::Button::LStickD));
            lock->removeAction(static_cast<uint64_t>(nxui::Button::RStickD));
            lock->addDirectionAction(nxui::FocusDirection::DOWN, [this]() {
                focusHomeGridFallback();
            });
        }
        if (battery) {
            battery->setCustomNavigation(nxui::FocusDirection::UP, battery);
            battery->setCustomNavigation(nxui::FocusDirection::RIGHT, battery);
            battery->setCustomNavigation(nxui::FocusDirection::LEFT,
                                         orient ? static_cast<nxui::Widget*>(orient)
                                                : (flip ? static_cast<nxui::Widget*>(flip)
                                                        : (lock ? static_cast<nxui::Widget*>(lock)
                                                                : static_cast<nxui::Widget*>(battery))));
            battery->removeAction(static_cast<uint64_t>(nxui::Button::DDown));
            battery->removeAction(static_cast<uint64_t>(nxui::Button::LStickD));
            battery->removeAction(static_cast<uint64_t>(nxui::Button::RStickD));
            battery->addDirectionAction(nxui::FocusDirection::DOWN, [this]() {
                focusHomeGridFallback();
            });
        }
        return;
    }

    if (!dynamicLine) {
        if (wiiuHomeLayoutActive() || wiiHomeLayoutActive()) {
            m_sidebar.setDynamicLineDownAction({});
            m_sidebar.setDynamicLineUpAction([this]() {
                if (!m_grid || m_navigator.route() != switchu::navigation::Route::Home)
                    return;
                // Return to the grid tile that had focus before the shortcut
                // row, not to the shortcut button that still owns focus.
                nxui::Widget* target = nullptr;
                auto* appCur = focusManager().current();
                if (appCur && appCur->tag() == "glossy_icon"
                    && isCurrentFocusableWidget(appCur))
                    target = appCur;
                if (!target) {
                    auto* gridCur = m_grid->focusManager().current();
                    if (gridCur && gridCur->tag() == "glossy_icon"
                        && isCurrentFocusableWidget(gridCur))
                        target = gridCur;
                }
                if (target)
                    focusManager().setFocus(target);
                else
                    focusHomeGridFallback();
            });
            m_grid->setGridSideTargets({}, {});
            if (wiiuHomeLayoutActive()) {
                // Wii U shortcuts are the bottom row: DOWN from the last grid
                // row lands on the first visible shortcut, then LEFT/RIGHT
                // moves along the row and UP returns to the grid.
                auto firstVisible = [](auto& list) -> nxui::Widget* {
                    for (auto& button : list) {
                        if (button && button->isVisible())
                            return button.get();
                    }
                    return nullptr;
                };
                nxui::Widget* shortcutFirst =
                    firstVisible(m_sidebar.leftButtons());
                if (!shortcutFirst)
                    shortcutFirst = firstVisible(m_sidebar.rightButtons());
                if (!shortcutFirst)
                    shortcutFirst = firstVisible(m_sidebar.pinButtons());
                m_grid->setDynamicLineDownTarget(shortcutFirst);
            }
        } else {
            m_sidebar.setDynamicLineDownAction({});
        }
        wireProfileLockNavigation();
        return;
    }

    wireProfileLockNavigation();

    // Resolve the app when DOWN is pressed. A persistent raw pointer here can
    // outlive icons rebuilt by a move or catalogue refresh.
    m_sidebar.setDynamicLineDownAction([this]() {
        if (!m_grid || m_appLayoutMode != AppLayoutMode::DynamicLine ||
            m_navigator.route() != switchu::navigation::Route::Home)
            return;
        auto* target = m_grid->focusManager().current();
        if (target && isCurrentFocusableWidget(target))
            focusManager().setFocus(target);
    });
    if (switchHomeLayoutActive()) {
        m_sidebar.setDynamicLineUpAction([this]() {
            if (!m_grid || m_appLayoutMode != AppLayoutMode::DynamicLine ||
                m_navigator.route() != switchu::navigation::Route::Home)
                return;
            auto* target = m_grid->focusManager().current();
            if (target && isCurrentFocusableWidget(target))
                focusManager().setFocus(target);
        });
    } else {
        m_sidebar.setDynamicLineUpAction({});
    }
    syncSwitchPresentation();
}

bool WiiUMenuApp::preferPosterForMode(AppLayoutMode mode) const {
    if (mode == AppLayoutMode::DynamicLine) {
        if (m_openFolderId == 0 && m_homeLayout == HomeLayoutPreset::Flow)
            return true;
        return m_config.steamGridDbEnabled
            && m_config.steamGridDbShowPosterInDynamicLine;
    }
    return m_openFolderId == 0
        && (m_homeLayout == HomeLayoutPreset::PosterWall
            || m_homeLayout == HomeLayoutPreset::Cover)
        && m_config.steamGridDbEnabled
        && m_config.steamGridDbShowInGrid;
}

bool WiiUMenuApp::frameTapHeadroomCoveredWithoutReclaim(std::uint32_t needMb) const {
    // FT asks on every HOME return, viewer or not. When free memory already
    // covers the request, dropping every card and the hero only blanked HOME
    // for ~2.5 s (108 MB free vs 42 MB asked): keep them and let the heap
    // shrink + ACK serve FT. A streaming viewer gets a wider margin, and the
    // kFtViewerReclaimFlag file brings its unconditional reclaim back.
    const bool viewer = m_frameTapStatus.viewerConnected();
    if (viewer && m_ftViewerReclaimForced)
        return false;
    std::uint64_t freeBytes = 0;
#ifdef NXUI_BACKEND_DEKO3D
    u64 total = 0, used = 0;
    if (R_SUCCEEDED(svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0)) &&
        R_SUCCEEDED(svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0)) &&
        total > used) {
        freeBytes = total - used;
    }
#endif
    const std::uint64_t marginBytes = (viewer ? 48ull : 32ull) * 1024ull * 1024ull;
    const std::uint64_t needBytes = static_cast<std::uint64_t>(needMb ? needMb : 42u)
                                  * 1024ull * 1024ull;
    if (freeBytes < needBytes + marginBytes)
        return false;
    DebugLog::log("[ft-light] NeedHeadroom %uMB covered by %lluKB free (viewer=%d): "
                  "keeping cards and art", needMb,
                  static_cast<unsigned long long>(freeBytes / 1024ull), viewer ? 1 : 0);
    return true;
}

bool WiiUMenuApp::frameTapArtSuppressed() const {
    // Frame Tap is mapping its capture memory after a hard reclaim: keep art
    // down until the browse radius comes back (remount grace or hold expiry).
    // A request served from free memory keeps the art (restored is set then).
    if (m_ftHeadroomHoldActive && !m_ftRemountBrowseRestored)
        return true;
    // Launch/resume reclaim holds focus-only until browse is restored.
    if (m_iconStreamer.pageCacheRadiusCap() == 0)
        return true;
    return false;
}

void WiiUMenuApp::layoutPrefetchWindow(int& page, int& pageSize) const {
    page = 0;
    pageSize = 1;
    if (!m_grid)
        return;

    if (m_layoutTransition.kind == LayoutTransitionKind::PrefetchThenMorph) {
        // Still displaying the previous arrangement: prefetch the tiles that
        // will be visible after the morph lands.
        if (m_appLayoutMode == AppLayoutMode::DynamicLine) {
            // Going to single-row while still showing the grid page.
            pageSize = std::max(1, m_grid->iconsPerPage());
            page = m_grid->currentPage();
        } else {
            int cols = effectiveGridColumns();
            int rows = effectiveGridRows();
            if (m_openFolderId != 0)
                std::tie(cols, rows) = folderViewDimensions(m_openFolderId);
            pageSize = std::max(1, cols * rows);
            const int focus = std::max(0, m_grid->focusedGlobalIndex());
            page = focus / pageSize;
        }
        return;
    }

    if (m_appLayoutMode == AppLayoutMode::DynamicLine) {
        pageSize = 1;
        page = std::max(0, m_grid->focusedGlobalIndex());
    } else {
        pageSize = std::max(1, m_grid->iconsPerPage());
        page = m_grid->currentPage();
    }
}

void WiiUMenuApp::beginLayoutArtPrefetch() {
    if (!m_grid)
        return;

    // Only the focused title must be ready before the morph — neighbours can
    // lazy-load afterward. That keeps the wait to a single decode/upload.
    std::uint64_t focusId = m_layoutTransition.focusId;
    if (focusId == 0) {
        const int focus = m_grid->focusedGlobalIndex();
        const auto& icons = m_grid->allIcons();
        if (focus >= 0 && focus < static_cast<int>(icons.size())
            && icons[static_cast<std::size_t>(focus)])
            focusId = icons[static_cast<std::size_t>(focus)]->titleId();
        m_layoutTransition.focusId = focusId;
    }

    const bool preferPoster = fanHomeActive() ? preferFanPosters()
                                              : preferSingleRowPosters();
    const bool hasPoster = focusId != 0 && SteamGridDbManager::hasPoster(focusId);
    std::error_code fitEc;
    const std::string fitCache = (focusId != 0)
        ? (SteamGridDbManager::posterPath(focusId) + ".fit320x480.rgba-cache")
        : std::string();
    const bool hasFitCache = !fitCache.empty()
        && std::filesystem::is_regular_file(fitCache, fitEc);
    auto morphSoon = [this]() { m_layoutTransition.commitNextFrame = true; };

    DebugLog::log("[layout-prefetch] begin focus=%016lX preferPoster=%d hasPoster=%d "
                  "fitCache=%d path=%s",
                  static_cast<unsigned long>(focusId), preferPoster ? 1 : 0,
                  hasPoster ? 1 : 0, hasFitCache ? 1 : 0,
                  fitCache.empty() ? "(none)" : fitCache.c_str());

    // No poster on disk for this title: nothing to wait for — morph now.
    if (preferPoster && focusId != 0 && !hasPoster) {
        DebugLog::log("[layout-prefetch] branch=morphSoon (no poster file)");
        morphSoon();
        return;
    }
    if (focusId == 0) {
        DebugLog::log("[layout-prefetch] branch=morphSoon (no focus)");
        morphSoon();
        return;
    }

    // Fit cache already on SD: kick a background warm but don't stall the morph.
    if (preferPoster && hasFitCache) {
        DebugLog::log("[layout-prefetch] branch=morphSoon (fit cache hit) + shadow warm");
        m_iconStreamer.startShadowPrefetch(
            preferPoster, {focusId},
            [this](uint64_t titleId) {
                return AppListLoader::loadIconData(titleId,
                                                    preferPosterIconData(titleId));
            });
        morphSoon();
        return;
    }

    DebugLog::log("[layout-prefetch] branch=waitShadow (decode/upload before morph)");
    m_iconStreamer.startShadowPrefetch(
        preferPoster, {focusId},
        [this](uint64_t titleId) {
            return AppListLoader::loadIconData(titleId,
                                                preferPosterIconData(titleId));
        });
}

void WiiUMenuApp::beginVisibleArtWait() {
    if (!m_grid)
        return;
    m_layoutTransition = {};
    m_layoutTransition.kind = LayoutTransitionKind::WaitForVisibleArt;
    m_layoutTransition.visualMode = m_grid->layoutMode();
    m_layoutTransition.focusId = 0;
    m_layoutTransition.editing = false;
    m_layoutTransition.elapsed = 0.f;
    m_iconStreamer.startBurst(kLayoutArtPrefetchTimeout);
    int page = 0, pageSize = 1;
    layoutPrefetchWindow(page, pageSize);
    m_iconStreamer.onPageChanged(page, pageSize, app().gpu(), app().renderer(),
                                 m_grid->allIcons());
}

bool WiiUMenuApp::tryCommitInPlaceLayoutMorph(std::uint64_t focused) {
    if (!m_grid || m_editMode)
        return false;
    // Entering single-row: drop empties/continuations and morph. Returning to
    // grid needs those slots recreated — fall through to a full rebuild.
    if (m_appLayoutMode != AppLayoutMode::DynamicLine)
        return false;

    const auto morphStepStarted = std::chrono::steady_clock::now();
    const auto morphStepMs = [&morphStepStarted]() {
        return static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - morphStepStarted).count());
    };

    // Compact the live grid model — avoid buildRootFolderModel / open-folder
    // rebuild (normalizeWidgetPlacements, covers, etc.) on the morph frame.
    GridModel model = compactDynamicLineEntries(m_model);

    const auto& prev = m_grid->allIcons();
    std::vector<std::shared_ptr<GlossyIcon>> icons;
    std::vector<std::uint64_t> titleIds;
    icons.reserve(static_cast<std::size_t>(model.count()));
    titleIds.reserve(static_cast<std::size_t>(model.count()));

    std::size_t pi = 0;
    for (int i = 0; i < model.count(); ++i) {
        const auto& entry = model.at(i);
        std::shared_ptr<GlossyIcon> match;
        while (pi < prev.size()) {
            const auto& cand = prev[pi++];
            if (!cand)
                continue;
            const auto kind = cand->entryKind();
            if (kind == GridEntryKind::Empty
                || kind == GridEntryKind::WidgetContinuation)
                continue;
            if (kind != entry.kind)
                return false;
            if ((entry.kind == GridEntryKind::Application
                 || entry.kind == GridEntryKind::Folder
                 || entry.kind == GridEntryKind::Widget)
                && cand->titleId() != entry.titleId)
                return false;
            match = cand;
            break;
        }
        if (!match)
            return false;
        icons.push_back(std::move(match));
        titleIds.push_back(entry.isApplication() ? entry.titleId : 0);
    }
    while (pi < prev.size()) {
        const auto& leftover = prev[pi++];
        if (leftover
            && leftover->entryKind() != GridEntryKind::Empty
            && leftover->entryKind() != GridEntryKind::WidgetContinuation)
            return false;
    }

    // Cover morph (~0.4s) + settle so hero/logo neighbour prefetch stays off
    // the first interactive beat after the transition.
    m_deferBackdropPreloadSec = 0.90f;

    if (m_steamGridDbBackdrop) {
        m_steamGridDbBackdrop->setLayoutMode(m_appLayoutMode);
        showFocusedSteamGridDbArtwork(false);
    }
    const long backdropMs = morphStepMs();

    m_model = std::move(model);

    const bool fanHome = fanHomeActive();
    const bool preferPoster = fanHome ? preferFanPosters()
                                      : preferSingleRowPosters();
    m_iconStreamer.setIconDataLoaderInto(
        [this](uint64_t titleId, std::vector<uint8_t>& out) {
            return AppListLoader::loadIconDataInto(
                titleId, preferPosterIconData(titleId), out);
        });
    m_iconStreamer.reconcileTitleIds(titleIds);
    // Soft art-kind flip; focused poster lands via installShadowPrefetch.
    // Do NOT startBurst / onPageChanged here — neighbours wait for morph end.
    m_iconStreamer.setPreferPosterArt(preferPoster);

    m_grid->setLinePosterAspect(preferPoster);
    for (const auto& icon : icons) {
        if (!icon)
            continue;
        // In-place morph reuses grid tiles — drop wide/tall spans / dedicated
        // faces so single-row shows poster (or icon), never grid card art.
        if (icon->entryKind() == GridEntryKind::Application
            || icon->entryKind() == GridEntryKind::Widget) {
            icon->setGridSpan(1, 1);
            icon->setWideGameTextures(nullptr, nullptr);
            icon->setTallGamePoster(nullptr);
        }
        // The in-place path skips applyHomeLayoutTilePresentation, so Fan must
        // apply its shape/bleed here too; folders keep the Fan gate.
        if (fanHome
            && (icon->entryKind() == GridEntryKind::Application
                || icon->entryKind() == GridEntryKind::Folder
                || icon->entryKind() == GridEntryKind::Widget)) {
            applyFanPresentation(*icon);
            continue;
        }
        bool posterTile = false;
        if (preferPoster && icon->titleId() != 0) {
            if (icon->entryKind() == GridEntryKind::Folder
                || icon->entryKind() == GridEntryKind::Widget)
                posterTile = true;
            else if (icon->entryKind() == GridEntryKind::Application)
                posterTile = SteamGridDbManager::hasPoster(icon->titleId());
        }
        icon->setPosterFrame(posterTile);
    }

    int columns = effectiveGridColumns();
    int rows = effectiveGridRows();
    if (m_openFolderId != 0)
        std::tie(columns, rows) = folderViewDimensions(m_openFolderId);
    auto metrics = computeGridLayoutMetrics(columns, rows);
    if (m_openFolderId != 0) {
        metrics.cellW *= 0.92f;
        metrics.cellH *= 0.92f;
        metrics.padX *= 0.92f;
        metrics.padY *= 0.92f;
    }

    m_grid->setEdgePaging(false);
    m_grid->setLayoutMode(AppLayoutMode::DynamicLine, true);
    m_grid->setFanPreset(fanHome);
    m_grid->setRect(homeGridRect());
    m_grid->setup(std::move(icons), columns, rows, metrics.cellW, metrics.cellH,
                  metrics.padX, metrics.padY);
    const long setupMs = morphStepMs();

    // Focus first so nearby folder covers match the visible carousel window.
    // While the Change View button holds focus, stay on it instead.
    if (!keepLayoutFlipFocus()) {
        if (focused != 0) {
            focusTitle(focused, m_openFolderId != 0);
        } else if (auto* first = m_grid->focusManager().current()) {
            focusManager().setFocus(first);
        }
    }

    // Nearby folder peeks/covers on the morph frame (full 2×3, not a single
    // cover placeholder). Far folders catch up after morph. Prefer GPU-resident
    // member icons (borrowed); promote to owned peeks during the morph.
    // Cold art is deliberately not loaded here: a neighbourhood sweep meant up
    // to nine folder reads/decodes/uploads inside the commit frame (150-300 ms
    // freezes at the start of the morph in the field logs). The post-morph
    // outward fill attaches them one folder per frame instead.
    constexpr int kFolderCoverWarmRadius = 4;
    // The art kind flips on this path, so every tile is up for re-evaluation.
    m_folderCoverFillDone.clear();
    applyFolderCoversToIcons(m_grid->focusedGlobalIndex(), kFolderCoverWarmRadius,
                             /*allowColdLoad=*/false);
    m_pendingFolderCoverSkipRadius = 0;
    const long coversMs = morphStepMs();
    DebugLog::log("[layout-prefetch] folder peeks borrowed=%u owned=%u",
                  static_cast<unsigned>(m_folderPeekBorrowed.size()),
                  static_cast<unsigned>(m_folderPeekCache.size()));

    m_iconStreamer.installShadowPrefetch(m_grid->allIcons());
    // Keep neighbour poster decodes running through the morph (fit RAM hits are
    // cheap). Cancelling here only forced a cold re-schedule when the morph ended.
    m_pendingNeighborArtBurst = true;
    const long shadowMs = morphStepMs();

    // In-place morph skips completeDisplayModelApply, which normally retargets
    // the folder glass + title to the single-row band. Without this the large
    // multi-row plate from grid mode sticks around.
    if (m_openFolderId != 0) {
        const nxui::Rect panel = folderPanelRect();
        if (m_folderZoom) m_folderZoom->retarget(panel);
        placeFolderHeader(panel);
    }

    syncSteamGridDbLogoArea();
    configureDynamicLineNavigation();
    updateCursor();
    updateHeroAwareChrome(true);
    // Step timings so a remaining stall on this frame is attributable instead
    // of guessed at.
    DebugLog::log("[layout-prefetch] morph steps backdrop=%ldms build=%ldms "
                  "covers=%ldms art=%ldms chrome=%ldms",
                  backdropMs, setupMs - backdropMs, coversMs - setupMs,
                  shadowMs - coversMs, morphStepMs() - shadowMs);
    return true;
}

void WiiUMenuApp::commitPendingLayoutVisuals() {
    if (!m_grid)
        return;

    const std::uint64_t focused = m_layoutTransition.focusId;
    const bool editing = m_layoutTransition.editing;
    const float waitedSec = m_layoutTransition.elapsed;
    const bool armed = m_layoutTransition.commitNextFrame;
    const bool shadowReady = m_iconStreamer.shadowPrefetchReady();
    m_layoutTransition = {};

    DebugLog::log("[layout-prefetch] commit start focus=%016lX waited=%.0fms "
                  "armed=%d shadowReady=%d",
                  static_cast<unsigned long>(focused), waitedSec * 1000.f,
                  armed ? 1 : 0, shadowReady ? 1 : 0);

    const auto commitStarted = std::chrono::steady_clock::now();

    if (!editing && tryCommitInPlaceLayoutMorph(focused)) {
        const auto commitMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - commitStarted).count();
        DebugLog::log("[layout-prefetch] commit done inplace=%ldms",
                      static_cast<long>(commitMs));
        // Focus restore waits until morph settles (see update loop).
        return;
    }

    // Brighten hero/logo before the rebuild hitch so the first post-freeze
    // frame already has single-row backdrop (reuse cached GPU art — no reload).
    m_deferBackdropPreloadSec = 0.90f;
    const auto preStarted = std::chrono::steady_clock::now();
    if (m_steamGridDbBackdrop) {
        m_steamGridDbBackdrop->setLayoutMode(m_appLayoutMode);
        showFocusedSteamGridDbArtwork(false);
    }
    const auto backdropMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - preStarted).count();

    if (editing)
        detachEditSourceIcon();
    const auto rebuildStarted = std::chrono::steady_clock::now();
    const auto preRebuildMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        rebuildStarted - commitStarted).count();
    if (m_openFolderId == 0) {
        applyDisplayModel(buildRootFolderModel(), focused, false, {}, false, true);
    } else {
        applyDisplayModel(buildOpenFolderModel(m_openFolderId), focused,
                          false, {}, true, true);
    }
    const auto rebuildMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - rebuildStarted).count();
    // Attach the focused title's prefetched art; everything else streams in.
    m_iconStreamer.installShadowPrefetch(m_grid->allIcons());
    // applyDisplayModel may have already queued neighbour poster decodes —
    // drop those so they pop in after the morph instead of mid-transition.
    m_iconStreamer.cancelPendingExcept(focused);
    if (editing)
        reattachEditSourceIcon();

    // Neighbours stream in after the morph finishes so the focused tile is
    // the only art swap that lands with the transition.
    m_pendingNeighborArtBurst = true;

    syncSteamGridDbLogoArea();
    configureDynamicLineNavigation();
    updateCursor();

    const auto commitMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - commitStarted).count();
    DebugLog::log("[layout-prefetch] commit done rebuild=%ldms pre=%ldms(backdrop=%ldms) total=%ldms",
                  static_cast<long>(rebuildMs), static_cast<long>(preRebuildMs),
                  static_cast<long>(backdropMs), static_cast<long>(commitMs));
    // Rebuild morph still in flight — restore after it settles.
}

void WiiUMenuApp::updateLayoutTransition(float dt) {
    if (m_layoutTransition.kind == LayoutTransitionKind::Idle)
        return;
    if (!m_grid) {
        m_iconStreamer.cancelShadowPrefetch();
        m_layoutTransition = {};
        return;
    }

    m_layoutTransition.elapsed += dt;

    if (m_layoutTransition.kind == LayoutTransitionKind::PrefetchThenMorph) {
        // Prefetch GPU work runs in onAfterPresent so HOME can paint first.
        const bool armed = m_layoutTransition.commitNextFrame;
        const bool shadowReady = m_iconStreamer.shadowPrefetchReady();
        const bool ready = armed || shadowReady;
        const bool timedOut = m_layoutTransition.elapsed >= kLayoutArtPrefetchTimeout;
        if (!ready && !timedOut)
            return;

        DebugLog::log("[layout-prefetch] releasing wait=%.0fms reason=%s "
                      "armed=%d shadowReady=%d",
                      m_layoutTransition.elapsed * 1000.f,
                      timedOut && !ready ? "timeout"
                          : (armed ? "armed" : "shadowReady"),
                      armed ? 1 : 0, shadowReady ? 1 : 0);

        commitPendingLayoutVisuals();
        return;
    }

    int page = 0, pageSize = 1;
    layoutPrefetchWindow(page, pageSize);
    m_iconStreamer.onPageChanged(page, pageSize, app().gpu(), app().renderer(),
                                 m_grid->allIcons());
    const bool ready = !m_iconStreamer.needsVisibleLoads(page, pageSize);
    const bool timedOut = m_layoutTransition.elapsed >= kLayoutArtPrefetchTimeout;
    if (!ready && !timedOut)
        return;
    m_layoutTransition = {};
}

void WiiUMenuApp::setAppLayoutMode(AppLayoutMode mode) {
    if (m_layoutTransition.kind != LayoutTransitionKind::Idle)
        return;
    if (m_appLayoutMode == mode && m_grid && m_grid->layoutMode() == mode)
        return;

    // Fan has its own square/poster preference, so the destination art kind
    // cannot be read from the old layout or from preferPosterForMode(mode).
    const bool destFan = m_openFolderId == 0
        && mode == AppLayoutMode::DynamicLine
        && m_homeLayout == HomeLayoutPreset::Fan;
    const bool destPoster = destFan ? preferFanPosters()
                                    : preferPosterForMode(mode);
    const bool artWillChange = destPoster != m_iconStreamer.preferPosterArt();
    std::uint64_t focused = 0;
    if (m_grid) {
        if (auto* current = m_grid->focusManager().current();
            current && current->tag() == "glossy_icon")
            focused = static_cast<GlossyIcon*>(current)->titleId();
    }
    const bool editing = m_editMode;

    DebugLog::log("[layout-prefetch] toggle from=%d to=%d artWillChange=%d "
                  "streamerPoster=%d destPoster=%d focus=%016lX",
                  static_cast<int>(m_appLayoutMode), static_cast<int>(mode),
                  artWillChange ? 1 : 0,
                  m_iconStreamer.preferPosterArt() ? 1 : 0,
                  destPoster ? 1 : 0,
                  static_cast<unsigned long>(focused));

    m_appLayoutMode = mode;
    syncLayoutFlipState();
    // Inside a folder, layout flips are session-only — HOME stays locked to
    // whatever view was active when the folder opened (config.appLayoutMode).
    if (m_openFolderId == 0) {
        m_config.appLayoutMode = mode;
        // Never stall the layout morph on a config write. The shared tick
        // coalesces this with any other settings change still being saved.
        requestConfigSave();
    }

    m_audio.playSfx(Sfx::ThemeToggle);
    auto& i18n = nxui::I18n::instance();
    const std::string announcement = (m_appLayoutMode == AppLayoutMode::DynamicLine)
        ? i18n.tr("accessibility.layout.dynamic_line", "Dynamic line mode")
        : i18n.tr("accessibility.layout.grid", "Grid mode");
    m_accessibility.announce(announcement, true, true);

    // Prefetch destination art while the CURRENT grid (and its hero) stay
    // on-screen. Backdrop/hero flip happens in commit; enter-single-row tries
    // an in-place morph (reuse icons) before falling back to a rebuild.
    if (m_grid && artWillChange) {
        DebugLog::log("[layout-prefetch] path=PrefetchThenMorph");
        m_layoutTransition.kind = LayoutTransitionKind::PrefetchThenMorph;
        m_layoutTransition.visualMode = m_grid->layoutMode();
        m_layoutTransition.focusId = focused;
        m_layoutTransition.editing = editing;
        m_layoutTransition.elapsed = 0.f;
        m_layoutTransition.commitNextFrame = false;
        beginLayoutArtPrefetch();
        return;
    }

    DebugLog::log("[layout-prefetch] path=immediate (no art-kind change)");
    if (m_steamGridDbBackdrop) {
        m_steamGridDbBackdrop->setLayoutMode(m_appLayoutMode);
        showFocusedSteamGridDbArtwork(true);
    }

    if (m_grid) {
        if (editing)
            detachEditSourceIcon();
        if (m_openFolderId == 0) {
            applyDisplayModel(buildRootFolderModel(), focused, false, {}, false, true);
        } else {
            applyDisplayModel(buildOpenFolderModel(m_openFolderId), focused,
                              false, {}, true, true);
        }
        if (editing)
            reattachEditSourceIcon();
        syncSteamGridDbLogoArea();
    }
    configureDynamicLineNavigation();
    updateCursor();
    restoreLayoutFlipFocusIfNeeded();
}

void WiiUMenuApp::applyHomeLayoutTilePresentation() {
    if (!m_grid)
        return;

    const bool inFolder = m_openFolderId != 0;
    const bool line = m_appLayoutMode == AppLayoutMode::DynamicLine;
    const bool posterWall = !inFolder
        && m_appLayoutMode == AppLayoutMode::Grid
        && m_homeLayout == HomeLayoutPreset::PosterWall;
    const bool posterCover = !inFolder
        && m_appLayoutMode == AppLayoutMode::Grid
        && m_homeLayout == HomeLayoutPreset::Cover;
    const bool listRows = !inFolder
        && m_appLayoutMode == AppLayoutMode::Grid
        && m_homeLayout == HomeLayoutPreset::List
        && !m_layoutMetrics.isPortrait();
    const bool fanHome = fanHomeActive();
    const bool switchHome = !inFolder && m_homeLayout == HomeLayoutPreset::Switch;
    const bool wiiuHome = !inFolder && m_homeLayout == HomeLayoutPreset::WiiU;
    const bool wiiHome = !inFolder && m_homeLayout == HomeLayoutPreset::Wii;

    const auto& icons = m_grid->allIcons();
    const auto& entries = m_model.entries();
    for (std::size_t index = 0; index < icons.size(); ++index) {
        const auto& icon = icons[index];
        if (!icon)
            continue;
        // HOME tiles are reused across presets; reset row chrome before the
        // preset-specific presentation below.
        icon->setListRow(listRows);
        icon->setInnerHairline(listRows);
        icon->setArtworkFullBleed(false);
        icon->setTitleOverlay(false);
        icon->setSwitchTile(false);
        icon->setWiiUTile(false);
        icon->setWiiChannel(false);
        icon->setCartridgeStyle(false);
        // List rows are full-width: the focus pop widened them far past the
        // selection ring. The ring alone is the focus cue for these rows.
        icon->setFocusLiftEnabled(!listRows
            && !(line && !inFolder
                && m_homeLayout == HomeLayoutPreset::Flow));
        // Reused widgets can still carry a span from the previous preset.
        if (wiiuHome || wiiHome) {
            icon->setGridSpan(1, 1);
        } else if (index < entries.size()) {
            const auto& entry = entries[index];
            if (entry.kind == GridEntryKind::Widget) {
                icon->setGridSpan(std::max(1, entry.widgetColumns),
                                  std::max(1, entry.widgetRows));
            } else {
                icon->setGridSpan(1, 1);
            }
        }
        if (icon->entryKind() == GridEntryKind::Application) {
            if (fanHome) {
                // One owner for Fan's frame, card shape and poster bleed, so
                // rebuilds, view flips and settings refreshes cannot disagree.
                applyFanPresentation(*icon);
            } else {
                const std::uint64_t titleId = icon->titleId();
                const bool hasPoster = !inFolder
                    && SteamGridDbManager::hasPoster(titleId);
                const bool tallPosterTile =
                    (icon->gridSpanColumns() == 2 && icon->gridSpanRows() == 3)
                    || (icon->gridSpanColumns() == 1 && icon->gridSpanRows() == 2);
                // Flow is a uniform 2:3 cover row: every app gets the tall
                // frame, poster art where available and its square icon
                // otherwise.
                const bool flowTile = line && m_homeLayout == HomeLayoutPreset::Flow;
                icon->setPosterFrame(flowTile
                    || (hasPoster
                        && (posterWall || posterCover
                            || (line && preferSingleRowPosters())
                            || tallPosterTile)));
                // Fill a real poster edge-to-edge. Icon fallbacks stay contained:
                // cover-cropping a square icon into 2:3 would cut a third of it.
                icon->setArtworkFullBleed(flowTile && hasPoster);
                icon->setAspectRatio(homeTileAspectFor(titleId));
                // Cartridge look on app tiles; Flow and Fan show the card too
                // (their poster frame only sets the tall/sliding cell shape).
                const bool flowOrFan = line
                    && (m_homeLayout == HomeLayoutPreset::Flow || fanHome);
                const bool switchCartridge = cartridgeIconsActive() && !listRows
                    && (flowOrFan || !icon->usesPosterFrame());
                icon->setCartridgeStyle(switchCartridge);
                // Switch HOME draws each game name over its tile artwork and
                // fills the square tile edge to edge like a Switch game icon.
                if (switchHome) {
                    if (!m_config.hideGameTitle)
                        icon->setTitleOverlay(true);
                    if (!switchCartridge && !icon->usesPosterFrame()) {
                        icon->setArtworkFullBleed(true);
                        icon->setSwitchTile(true);
                    }
                } else if (wiiuHome) {
                    icon->setPosterFrame(false);
                    icon->setAspectRatio(1.f);
                    icon->setArtworkFullBleed(true);
                    icon->setWiiUTile(true);
                } else if (wiiHome) {
                    icon->setPosterFrame(false);
                    icon->setAspectRatio(254.f / 144.f);
                    icon->setArtworkFullBleed(true);
                    icon->setWiiChannel(true);
                    icon->setShowPlaytimeBadge(false);
                }
            }
        } else if (icon->entryKind() == GridEntryKind::Folder) {
            if (fanHome) {
                applyFanPresentation(*icon);
            } else if (wiiuHome) {
                icon->setPosterFrame(false);
                icon->setAspectRatio(1.f);
                icon->setWiiUTile(true);
            } else if (wiiHome) {
                icon->setPosterFrame(false);
                icon->setAspectRatio(254.f / 144.f);
                icon->setArtworkFullBleed(false);
                icon->setWiiChannel(true);
            } else {
                icon->setPosterFrame(posterWall || posterCover
                                     || (line && preferSingleRowPosters()));
                icon->setAspectRatio((posterWall || posterCover)
                                         ? 2.f / 3.f : 1.f);
            }
        } else if (icon->entryKind() == GridEntryKind::Widget) {
            if (fanHome) {
                applyFanPresentation(*icon);
            } else if (wiiuHome) {
                icon->setPosterFrame(false);
                icon->setAspectRatio(1.f);
                icon->setWiiUTile(true);
            } else if (wiiHome) {
                icon->setPosterFrame(false);
                icon->setAspectRatio(254.f / 144.f);
                icon->setArtworkFullBleed(false);
                icon->setWiiChannel(true);
            } else {
                const bool poster = line && preferSingleRowPosters();
                icon->setPosterFrame(poster);
                icon->setAspectRatio(poster ? 2.f / 3.f : 1.f);
            }
        } else if (wiiuHome && icon->entryKind() == GridEntryKind::Empty) {
            icon->setPosterFrame(false);
            icon->setAspectRatio(1.f);
            icon->setWiiUTile(true);
        } else if (wiiHome && icon->entryKind() == GridEntryKind::Empty) {
            icon->setAspectRatio(254.f / 144.f);
            icon->setWiiChannel(true);
        }
    }

    m_grid->setLinePosterAspect(fanHome ? preferFanPosters()
                                        : preferSingleRowPosters());
    m_grid->setCartridgeScalePct(m_config.iconScale);
    m_grid->invalidateLineLayout();
    // Spans drive packing and D-pad navigation, so rebuild the grid rather
    // than only nudging the existing rectangles.
    if (m_appLayoutMode == AppLayoutMode::Grid)
        m_grid->reflowGridLayout();
}

void WiiUMenuApp::setHomeLayoutPreset(HomeLayoutPreset preset) {
    if (m_openFolderId != 0)
        return;
    if (m_layoutTransition.kind != LayoutTransitionKind::Idle)
        return;

    // Wii U keeps its own saved page size so changing the icon count survives
    // layout switches and restarts. Other presets keep their fixed geometry.
    const HomeLayoutGeometry geometry = (preset == HomeLayoutPreset::WiiU)
        ? HomeLayoutGeometry{std::clamp(m_config.wiiuGridColumns, 3, 6),
                             std::clamp(m_config.wiiuGridRows, 2, 4)}
        : homeLayoutGeometry(preset);
    const AppLayoutMode mode = homeLayoutIsGrid(preset)
        ? AppLayoutMode::Grid : AppLayoutMode::DynamicLine;
    const bool geometryChanged = preset == HomeLayoutPreset::WiiU
        ? (m_config.wiiuGridColumns != geometry.columns
           || m_config.wiiuGridRows != geometry.rows)
        : (m_config.gridColumns != geometry.columns
           || m_config.gridRows != geometry.rows);
    const bool modeChanged = m_appLayoutMode != mode
        || (m_grid && m_grid->layoutMode() != mode);
    if (m_homeLayout == preset && m_config.homeLayout == preset
        && !geometryChanged && !modeChanged) {
        return;
    }

    m_homeLayout = preset;
    m_appLayoutMode = mode;
    m_config.homeLayout = preset;
    m_config.appLayoutMode = mode;
    if (preset != HomeLayoutPreset::WiiU) {
        m_config.gridColumns = geometry.columns;
        m_config.gridRows = geometry.rows;
    }
    syncLayoutFlipState();

    // Force the widget/game-artwork pass to reload for the new tile faces,
    // including the wide channel art used by the Wii preset.
    m_widgetAssetPage = -1;
    m_widgetAssetKeepScratch.clear();
    m_widgetAssetsWereSliding = false;
    if (m_grid) {
        m_grid->setLayoutMode(mode, false);
        m_grid->setFlowPreset(preset == HomeLayoutPreset::Flow);
        m_grid->setFanPreset(preset == HomeLayoutPreset::Fan);
        m_grid->setSwitchPreset(preset == HomeLayoutPreset::Switch);
        m_grid->setWiiPreset(preset == HomeLayoutPreset::Wii);
        m_grid->setRowLayout(preset == HomeLayoutPreset::List
                             && !m_layoutMetrics.isPortrait());
        // Reuse the existing tiles: only geometry, aspect and poster selection
        // change here, never a new render path or extra per-frame effect.
        reflowHomeGrid();
        applyHomeLayoutTilePresentation();
    }
    if (m_steamGridDbBackdrop) {
        m_steamGridDbBackdrop->setLayoutMode(mode);
        showFocusedSteamGridDbArtwork(true);
    }
    configureDynamicLineNavigation();
    updateCursor();
    if (m_settings) {
        m_settings->setHomeLayoutState(preset);
        m_settings->setGridLayoutState(geometry.columns, geometry.rows);
        m_settings->setWiiUGridState(m_config.wiiuGridColumns, m_config.wiiuGridRows);
    }
    if (m_themeShop)
        m_themeShop->setSortLargeTilesAvailable(homeLayoutSupportsLargeTiles());

    // Switch HOME is fixed geometry: adopt/leave the Switch background, chrome,
    // shortcut row and settings/overlay palette together.
    applyTheme();
    syncSwitchPresentation();
    // Re-assert the animated/GIF wallpaper after the layout change. A non-forced
    // reload is a no-op while it is playing and restores it if the new layout's
    // tile artwork left the background slot without one.
    reloadAnimatedWallpaper(false);

    // Keep the same non-blocking config-write path as the old layout toggle.
    requestConfigSave();

    m_audio.playSfx(Sfx::ThemeToggle);
    auto& i18n = nxui::I18n::instance();
    const char* key = "accessibility.layout.carousel";
    const char* fallback = "Carousel layout";
    switch (preset) {
        case HomeLayoutPreset::Shelf:
            key = "accessibility.layout.shelf";
            fallback = "Shelf layout";
            break;
        case HomeLayoutPreset::Showcase:
            key = "accessibility.layout.showcase";
            fallback = "Showcase layout";
            break;
        case HomeLayoutPreset::PosterWall:
            key = "accessibility.layout.poster_wall";
            fallback = "Poster wall layout";
            break;
        case HomeLayoutPreset::Deck:
            key = "accessibility.layout.deck";
            fallback = "Deck layout";
            break;
        case HomeLayoutPreset::Cover:
            key = "accessibility.layout.cover";
            fallback = "Cover layout";
            break;
        case HomeLayoutPreset::Metro:
            key = "accessibility.layout.metro";
            fallback = "Metro layout";
            break;
        case HomeLayoutPreset::Grid:
            key = "accessibility.layout.grid";
            fallback = "Grid layout";
            break;
        case HomeLayoutPreset::Flow:
            key = "accessibility.layout.flow";
            fallback = "Flow layout";
            break;
        case HomeLayoutPreset::Fan:
            key = "accessibility.layout.fan";
            fallback = "Fan layout";
            break;
        case HomeLayoutPreset::List:
            key = "accessibility.layout.list";
            fallback = "List layout";
            break;
        case HomeLayoutPreset::Switch:
            key = "accessibility.layout.switch";
            fallback = "Switch layout";
            break;
        case HomeLayoutPreset::WiiU:
            key = "accessibility.layout.wiiu";
            fallback = "Wii U layout";
            break;
        case HomeLayoutPreset::Wii:
            key = "accessibility.layout.wii";
            fallback = "Wii layout";
            break;
        case HomeLayoutPreset::Carousel:
        default:
            break;
    }
    m_accessibility.announce(i18n.tr(key, fallback), true, true);
    DebugLog::log("[home-layout] preset=%s mode=%d cols=%d rows=%d",
                  homeLayoutKey(preset), static_cast<int>(mode),
                  geometry.columns, geometry.rows);
}

bool WiiUMenuApp::preferSingleRowPosters() const {
    return preferPosterForMode(m_appLayoutMode);
}

bool WiiUMenuApp::posterIconsEnabled() const {
    return m_config.steamGridDbEnabled
        && (m_config.steamGridDbShowPosterInDynamicLine
            || m_config.fanPosterCards);
}

bool WiiUMenuApp::cartridgeIconsActive() const {
    return m_config.cartridgeIcons && m_openFolderId == 0
        && !posterIconsEnabled();
}

bool WiiUMenuApp::preferFanPosters() const {
    // Fan follows the normal single-row poster setting, so enabling SteamGridDB
    // posters already shows them here. The Fan-specific toggle additionally
    // forces posters when the carousel poster option is off.
    return m_config.steamGridDbEnabled
        && (m_config.fanPosterCards || preferSingleRowPosters());
}

bool WiiUMenuApp::preferHomePosters() const {
    return fanHomeActive() ? preferFanPosters() : preferSingleRowPosters();
}

bool WiiUMenuApp::preferPosterIconData(std::uint64_t titleId) const {
    if (titleId == 0)
        return false;
    if (fanHomeActive())
        return preferFanPosters();
    // Poster Wall wants portrait art for every application; the folder grid and
    // the other grid presets keep their square/landscape sources.
    if (m_openFolderId == 0 && m_appLayoutMode == AppLayoutMode::Grid
        && (m_homeLayout == HomeLayoutPreset::PosterWall
            || m_homeLayout == HomeLayoutPreset::Cover)) {
        return preferPosterForMode(AppLayoutMode::Grid)
            && SteamGridDbManager::hasPoster(titleId);
    }
    // Grid: only tall poster tiles (2x3 / legacy 1x2) keep poster art — never
    // 1x1 or 2x2. Independent of single-row.
    const auto size = gameGridSize(titleId, AppLayoutMode::Grid);
    const bool tallPosterSpan =
        (size.columns == 2 && size.rows == 3)
        || (size.columns == 1 && size.rows == 2);
    if (tallPosterSpan && SteamGridDbManager::hasPoster(titleId))
        return true;
    return preferSingleRowPosters();
}

std::uint64_t WiiUMenuApp::resolveFolderCoverTitleId(
    const switchu::folders::Folder& folder, bool preferPoster) const {
    // The caller decides whether the current HOME preset wants posters; this
    // helper only resolves which title ID owns that art.
    const std::uint64_t pseudo = folderTitleId(folder.id);
    if (preferPoster && SteamGridDbManager::hasPoster(pseudo))
        return pseudo;
    if (SteamGridDbManager::hasGridSquare(pseudo)
        || SteamGridDbManager::hasIcon(pseudo))
        return pseudo;
    return switchu::folders::firstCoverTitleId(folder);
}

void WiiUMenuApp::syncSingleRowPosterPresentation(bool forceReloadIcons) {
    // One preference for the active surface: Fan may force posters even when
    // the carousel option is off, while folders keep their square art.
    const bool preferPoster = preferHomePosters();
    // Poster ↔ squares follows Settings; Change View is grid ↔ single-row only.
    syncLayoutFlipState();

    m_iconStreamer.setIconDataLoaderInto(
        [this](uint64_t titleId, std::vector<uint8_t>& out) {
            return AppListLoader::loadIconDataInto(
                titleId, m_openFolderId == 0 && preferPosterIconData(titleId), out);
        });
    const bool folderOpen = m_openFolderId != 0;
    const bool fanHome = fanHomeActive();
    const bool wantPoster = preferPoster && !folderOpen;
    // Soft art-kind flip: keep current textures on screen and swap in the
    // correct kind as decodes finish (no blank flash).
    const bool artKindChanged = m_iconStreamer.setPreferPosterArt(wantPoster);

    if (!m_grid)
        return;

    const bool wasPoster = m_grid->linePosterAspect();
    m_grid->setLinePosterAspect(wantPoster);
    m_grid->setFanPreset(fanHome);

    // Apps: tall only when they have poster art. Folders + widgets: always
    // tall in poster mode so they match neighbouring title posters. Inside a
    // folder every member stays square even when HOME uses poster frames.
    for (const auto& icon : m_grid->allIcons()) {
        if (!icon) continue;
        bool posterTile = false;
        if (!folderOpen && wantPoster && icon->titleId() != 0) {
            if (icon->entryKind() == GridEntryKind::Folder
                || icon->entryKind() == GridEntryKind::Widget)
                posterTile = true;
            else if (icon->entryKind() == GridEntryKind::Application)
                posterTile = fanHome
                    || SteamGridDbManager::hasPoster(icon->titleId());
        }
        icon->setPosterFrame(posterTile);
        // The poster toggle changes the fan between square and 2:3 cards. Its
        // focused card uses the normal renderer, so keep its shape and bleed in
        // step here; side cards read the same geometry from IconGrid.
        if (fanHome
            && (icon->entryKind() == GridEntryKind::Application
                || icon->entryKind() == GridEntryKind::Folder
                || icon->entryKind() == GridEntryKind::Widget)) {
            applyFanPresentation(*icon);
        }
        // Flow and Fan keep the cartridge on apps; elsewhere poster artwork
        // still wins over the card look.
        const bool flowOrFan = fanHome
            || (m_appLayoutMode == AppLayoutMode::DynamicLine
                && m_homeLayout == HomeLayoutPreset::Flow);
        icon->setCartridgeStyle(cartridgeIconsActive() && !folderOpen
            && icon->entryKind() == GridEntryKind::Application
            && (flowOrFan || !icon->usesPosterFrame()));
    }
    m_grid->setCartridgeScalePct(m_config.iconScale);
    m_grid->invalidateLineLayout();

    if (artKindChanged || wantPoster != wasPoster) {
        m_folderCoverCache.clear();
        m_folderPeekBorrowed.clear();
        m_folderPeekCompositeCache.clear();
        for (auto& pending : m_pendingFolderPeekComposites) {
            if (pending.state)
                pending.state->cancelled.store(true);
        }
        m_pendingFolderPeekComposites.clear();
        m_folderPeekCompositeBakeQueued.clear();
        m_folderCoverFillDone.clear();
        m_lastFolderPeekWarmFocus = -1;
    }
    // Single-row: same soft-landing as slim morph — warm nearby folder peeks,
    // spread the rest across frames. Full sync here was the HOME-return hitch
    // (~1s+ decoding every folder stack before input).
    if (wantPoster && m_appLayoutMode == AppLayoutMode::DynamicLine) {
        // Only defer while leave-splash still covers HOME. Sticky
        // m_fastReturnRequested alone used to skip warm after closing a
        // folder mid-session → blank folder albums until focus moved.
        if (m_fastReturnRequested && leaveSplashActive()) {
            // Applet return / cold boot: zero sync peeks on the critical path.
            // Splash keeps covering HOME; fill starts at handoff / on focus.
            m_pendingFolderCoverFill = false;
            m_armFolderCoverFillAfterSplash = true;
            m_pendingFolderCoverSkipRadius = -1;
            m_folderCoverFillDone.clear();
            m_lastFolderPeekWarmFocus = -1;
        } else {
            // Cached art only: anything else would put folder reads/decodes in
            // the view-toggle frame (the same hitch the morph path avoids).
            // Uncached tiles stay queued for the one-folder-per-frame fill.
            constexpr int kFolderCoverWarmRadius = 4;
            applyFolderCoversToIcons(m_grid->focusedGlobalIndex(),
                                     kFolderCoverWarmRadius,
                                     /*allowColdLoad=*/false);
            m_pendingFolderCoverFill = true;
            m_pendingFolderCoverNext = 0;
            m_pendingFolderCoverSkipRadius = 0;
        }
    } else {
        applyFolderCoversToIcons(-1, -1, /*allowColdLoad=*/false);
        // Cold art deferred from the sweep above arrives one folder per frame,
        // outward from the focus.
        m_pendingFolderCoverFill = true;
        m_pendingFolderCoverNext = 0;
        m_pendingFolderCoverSkipRadius = 0;
    }

    if (m_openFolderId != 0 && (artKindChanged || preferPoster != wasPoster)) {
        const nxui::Rect panel = folderPanelRect();
        if (m_folderZoom) m_folderZoom->retarget(panel);
        placeFolderHeader(panel);
    }

    // Applet return: skip the poster burst here — it was the remaining HOME
    // hitch (same pattern as the old morph). Deferred uploads + post-splash
    // fill warm the focused tile and neighbours gently.
    if ((artKindChanged || forceReloadIcons) && !m_fastReturnRequested) {
        int page = 0, pageSize = 1;
        if (m_appLayoutMode == AppLayoutMode::DynamicLine) {
            page = std::max(0, m_grid->focusedGlobalIndex());
            pageSize = 1;
        } else {
            page = m_grid->currentPage();
            pageSize = std::max(1, m_grid->iconsPerPage());
        }
        if (artKindChanged) {
            m_iconStreamer.startBurst(0.85f);
            m_iconStreamer.onPageChanged(page, pageSize, app().gpu(), app().renderer(),
                                         m_grid->allIcons());
        } else {
            m_iconStreamer.forceReload(page, pageSize, app().gpu(), app().renderer(),
                                       m_grid->allIcons());
        }
    }
}

void WiiUMenuApp::applyFolderDefaultViewOnOpen() {
    // 0 = Auto (keep current HOME layout), 1 = Grid, 2 = Single-row.
    AppLayoutMode desired = m_appLayoutMode;
    switch (std::clamp(m_config.folderDefaultView, 0, 2)) {
        case 1: desired = AppLayoutMode::Grid; break;
        case 2: desired = AppLayoutMode::DynamicLine; break;
        default: return;
    }
    if (desired == m_appLayoutMode)
        return;
    // Temporary for this folder session — HOME stays in config.appLayoutMode.
    m_appLayoutMode = desired;
    syncLayoutFlipState();
    if (m_steamGridDbBackdrop)
        m_steamGridDbBackdrop->setLayoutMode(m_appLayoutMode);
}

void WiiUMenuApp::restoreHomeLayoutAfterFolder() {
    // Always return to the view that was active when the folder opened
    // (locked in config while in-folder flips stay local).
    if (m_appLayoutMode == m_config.appLayoutMode)
        return;
    m_appLayoutMode = m_config.appLayoutMode;
    syncLayoutFlipState();
    if (m_steamGridDbBackdrop)
        m_steamGridDbBackdrop->setLayoutMode(m_appLayoutMode);
}

void WiiUMenuApp::openCapturedFolder() {
    if (!m_grid)
        return;
    const std::uint32_t folderId = m_requestedFolderId;
    const auto* folder = m_folderStore.find(folderId);
    if (!folder) {
        m_requestedFolderId = 0;
        m_folderCaptureReady = false;
        return;
    }
    // applyDisplayModel can rebuild folder-cover state. Copy what this open
    // still needs so no later step touches a stale FolderStore pointer.
    const std::string folderName = folder->name;
    const int folderColor = folder->colorIndex;
    GridModel folderModel = buildOpenFolderModel(folderId);
    m_openFolderId = folderId;
    m_requestedFolderId = 0;
    m_folderCaptureReady = false;
    const bool refocus = (m_folderOpenFocusTitleId != 0);
    // Keep clock + Change View (and the rest of the top HUD) so view can be
    // flipped by touch/controller inside folders. Applet sidebars stay hidden.
    if (m_topHud) m_topHud->setVisible(true);
    placeLayoutFlipButton();
    if (m_leftSidebar) m_leftSidebar->setVisible(false);
    m_sidebar.setStripPlateSuppressed(true);
    if (m_rightSidebar) m_rightSidebar->setVisible(false);
    if (m_folderHeaderLabel) {
        m_folderHeaderLabel->setText(folderName);
        m_folderHeaderLabel->setTextColor(m_homeChrome.textPrimary);
    }
    DebugLog::log("[folders] open id=%u entries=%d layout=%d",
                  folderId, folderModel.count(),
                  static_cast<int>(m_appLayoutMode));
    applyFolderDefaultViewOnOpen();
    syncHeroBackdropPresentation();
    m_grid->setRect(homeGridRect());
    // Don't inherit the root page number into the folder grid.
    m_grid->setPage(0);
    const bool zoom = !refocus && m_folderZoom && m_folderZoomOriginRect.width > 0.f;
    // A folder opened mid-move may reflow the root grid underneath it, so the
    // tile it grew from is no longer a safe target to fly back into.
    m_folderOriginStale = m_editMode;
    if (m_folderBackdrop)
        m_folderBackdrop->show(refocus, m_folderZoomOriginRect, FolderZoom::kOpenDur);
    IconAppearOptions appear;
    if (zoom) {
        appear.baseDelay = kFolderZoomCascadeDelay;
        appear.stagger   = kFolderZoomCascadeStagger;
        appear.fromTile  = true;
        appear.origin    = m_folderZoomOriginRect;
    }
    // FocusManager::setGrid preserves the previous row/col, so opening a folder
    // without an explicit title would land on whatever cell matched the folder
    // tile's home placement. Default to the first title (top-left reading order).
    const auto focusInFolderModel = [&folderModel](std::uint64_t titleId) {
        if (titleId == 0)
            return false;
        for (int i = 0; i < folderModel.count(); ++i) {
            const auto& entry = folderModel.at(i);
            if (entry.isApplication() && entry.titleId == titleId)
                return true;
        }
        return false;
    };
    std::uint64_t openFocus = m_folderOpenFocusTitleId;
    if (!focusInFolderModel(openFocus)) {
        openFocus = 0;
        for (int i = 0; i < folderModel.count(); ++i) {
            const auto& entry = folderModel.at(i);
            if (entry.isApplication()) {
                openFocus = entry.titleId;
                break;
            }
        }
    }
    applyDisplayModel(std::move(folderModel), openFocus,
                      zoom, appear, true);
    m_folderOpenFocusTitleId = 0;
    // Wire titles UP to Change View; sidebars stay unwired while open.
    configureDynamicLineNavigation();
    // Single-row mode scrolls by index instead of paging, so a freshly opened
    // folder must be pinned to its first item explicitly — otherwise the
    // carousel keeps the offset it had on the root grid.
    if (!refocus && m_appLayoutMode == AppLayoutMode::DynamicLine && m_grid) {
        const auto& icons = m_grid->allIcons();
        for (int i = 0; i < static_cast<int>(icons.size()); ++i) {
            if (icons[static_cast<std::size_t>(i)]
                && icons[static_cast<std::size_t>(i)]->isFocusable()) {
                m_grid->focusGlobalIndex(i, true);
                break;
            }
        }
        if (auto* cur = m_grid->focusManager().current())
            focusManager().setFocus(cur);
        updateCursor();
    }
    // The panel is sized from the laid-out folder grid, so place it afterwards.
    if (m_folderZoom) {
        const nxui::Color tint = switchu::folders::colorForIndex(folderColor);
        if (zoom) {
            m_folderZoom->open(m_folderZoomOriginRect, folderPanelRect(), tint,
                               [this]() { snapCursorToFocus(); });
            if (m_cursor) m_cursor->setVisible(false);
        } else {
            m_folderZoom->showStatic(folderPanelRect(), tint);
            // Leave-restore / refocus: Teleport onto the title (never Translate
            // from the HOME folder tile under the splash).
            beginForcedCursorTeleport();
            snapCursorToFocus();
        }
    }
    // Folder leave-restore can finish after enterLockView. Keep the open-folder
    // tile as unlock return, but put focus back on Lock so the blue ring is not
    // parked on a title that shows through a settled (no-hero) Lock plane.
    if (m_lockViewActive && m_lockScreen && !m_lockScreen->isUnlocking()) {
        if (auto* cur = focusManager().current();
            cur && cur->tag() == "glossy_icon") {
            m_lockReturnFocus = cur;
            m_lockReturnTitleId = static_cast<GlossyIcon*>(cur)->titleId();
        }
        focusManager().setFocus(m_lockScreen.get());
        if (m_cursor)
            m_cursor->setVisible(false);
        endForcedCursorTeleport();
    }
    // The title lands just after the panel has reached its top edge.
    // Portrait single-row hides the folder title (placeFolderHeader no-ops it).
    placeFolderHeader(folderPanelRect());
    const bool hideFolderTitle = m_appLayoutMode == AppLayoutMode::DynamicLine
        && m_layoutMetrics.isPortrait();
    if (hideFolderTitle) {
        m_folderHeaderAnim.setImmediate(0.f);
    } else if (zoom) {
        m_folderHeaderAnim.setImmediate(0.f);
        m_folderHeaderAnim.set(1.f, 0.30f, nxui::Easing::outCubic, 0.16f);
    } else {
        m_folderHeaderAnim.setImmediate(1.f);
    }
    syncFolderHeader();
    if (m_editMode) {
        // Always re-anchor: the previous target was a root-grid index.
        syncEditPlacementAfterModelChange(true);
        reattachEditSourceIcon();
    }
    if (!refocus)
        m_audio.playSfx(Sfx::ModalShow);
}

void WiiUMenuApp::refreshOpenFolderChrome() {
    if (m_openFolderId == 0)
        return;
    // Never retarget FolderZoom mid-close: showStatic() drops the close
    // onDone callback, which leaves m_folderClosing stuck (empty folder +
    // soft-lock until a non-animated Home close). Leave-splash handoff can
    // call here right as the user presses B.
    if (m_folderClosing) {
        DebugLog::log("[folders] chrome refresh skipped — close in progress id=%u",
                      m_openFolderId);
        return;
    }
    const auto* folder = m_folderStore.find(m_openFolderId);
    if (!folder)
        return;

    // Leave-restore can open the folder before the grid has its final content
    // rect. Re-anchor the glass panel + title pill once HOME is interactive so
    // the folder name does not stay missing / off-screen.
    const nxui::Rect panel = folderPanelRect();
    if (m_folderZoom) {
        const nxui::Color tint = switchu::folders::colorForIndex(folder->colorIndex);
        m_folderZoom->showStatic(panel, tint);
    }
    if (m_folderHeaderLabel) {
        m_folderHeaderLabel->setText(folder->name);
        m_folderHeaderLabel->setTextColor(m_homeChrome.textPrimary);
    }
    placeFolderHeader(panel);
    if (!(m_appLayoutMode == AppLayoutMode::DynamicLine && m_layoutMetrics.isPortrait()))
        m_folderHeaderAnim.setImmediate(1.f);
    syncFolderHeader();
    DebugLog::log("[folders] chrome refreshed id=%u name=%s headerY=%.0f",
                  m_openFolderId, folder->name.c_str(), m_folderHeaderRest.y);
}

nxui::Rect WiiUMenuApp::folderPanelRect() const {
    if (!m_grid)
        return kFolderGridRect;

    // Single-row mode has no page-sized grid to wrap: contentRect() would be
    // the whole screen band (huge). Hug the carousel instead, using the same
    // geometry as IconGrid::dynamicIconRect so the plate tracks the row.
    if (m_appLayoutMode == AppLayoutMode::DynamicLine) {
        // Keep the glass plate tight to the icon row. Focused Posters may rise
        // outside it — the plate stays mostly transparent so hero art shows.
        const nxui::Rect grid = m_grid->rect();
        const float centerY = grid.y + grid.height * 0.66f;
        constexpr float baseCellH = 150.f;
        constexpr float focusScale = 1.36f;
        constexpr float padY = 16.f;
        const float focusH = baseCellH * focusScale;
        const float top = centerY - focusH * 0.5f - padY;
        const float bottom = centerY + focusH * 0.5f + padY;
        const float x = grid.x + 48.f;
        const float w = std::max(1.f, grid.width - 96.f);
        return {x, top, w, bottom - top};
    }

    const nxui::Rect content = m_grid->contentRect();
    // Tighten the vertical margin (evenly) when the tallest folder grid would
    // push the panel into the title pill.
    const float padY = std::clamp(kFolderPanelMaxBottom - content.bottom(),
                                  4.f, kFolderPanelPadY);
    return {content.x - kFolderPanelPadX, content.y - padY,
            content.width + kFolderPanelPadX * 2.f, content.height + padY * 2.f};
}

void WiiUMenuApp::placeFolderHeader(const nxui::Rect& panel) {
    // Portrait single-row: hide the folder title — it fights the carousel /
    // logo on the tall canvas.
    if (m_appLayoutMode == AppLayoutMode::DynamicLine && m_layoutMetrics.isPortrait()) {
        m_folderHeaderAnim.setImmediate(0.f);
        syncFolderHeader();
        syncSteamGridDbLogoArea();
        return;
    }

    // Anchored to the panel rather than the screen, so the largest folder
    // grid pushes the title up instead of sliding the panel under it.
    // Keep below the top HUD clock band when chrome is visible.
    const float minY = (m_topHud && m_topHud->isVisible()) ? 88.f : kFolderHeaderMinY;
    // Landscape single-row: left so it does not cover clock / Change View /
    // a Poster. Grid: centred.
    if (m_appLayoutMode == AppLayoutMode::DynamicLine) {
        m_folderHeaderRest.x = panel.x + 12.f;
        m_folderHeaderRest.width = 300.f;
    } else {
        const float canvasW = m_layoutMetrics.logicalW();
        m_folderHeaderRest.width = std::min(460.f, canvasW - 48.f);
        m_folderHeaderRest.x = (canvasW - m_folderHeaderRest.width) * 0.5f;
    }
    m_folderHeaderRest.y = std::max(
        minY, panel.y - kFolderHeaderGap - m_folderHeaderRest.height);
    syncFolderHeader();
    syncSteamGridDbLogoArea();
}

void WiiUMenuApp::syncSteamGridDbLogoArea() {
    if (!m_steamGridDbBackdrop)
        return;
    const bool logosOn = m_config.steamGridDbEnabled
        && m_config.steamGridDbShowLogoInDynamicLine;
    // Fan is a deliberately composed center-stage arc; the large logo band
    // would sit behind its focused card, so Fan uses the full height instead.
    const bool showLogo = logosOn && !fanHomeActive();
    m_steamGridDbBackdrop->setShowLogo(showLogo);
    // Single-row (HOME + folders): center tiles when logos are off.
    if (m_grid)
        m_grid->setLineVerticallyCentered(!showLogo);
    const nxui::Rect kCenteredLogo{370.f, 149.f, 540.f, 150.f};

    // Portrait single-row: top-centred logo under the applet strip (~2× the
    // landscape 150px band). With posters, clamp into the gap between the
    // strip and the focused tile so the logo isn't covered.
    if (m_layoutMetrics.isPortrait()
        && presentationLayoutMode() == AppLayoutMode::DynamicLine) {
        const float canvasW = m_layoutMetrics.logicalW();
        constexpr float kEdge = 28.f;
        constexpr float kGap = 12.f;
        constexpr float kLogoH2x = 300.f; // 2× the 150 landscape band
        const float logoW = std::max(80.f, canvasW - kEdge * 2.f);
        const float logoY = m_layoutMetrics.portraitSingleRowStripBottomY() + kGap;
        float logoH = kLogoH2x;
        if (m_grid) {
            const int focusIdx = m_grid->focusedGlobalIndex();
            const auto& icons = m_grid->allIcons();
            const bool posterFocus = focusIdx >= 0
                && focusIdx < static_cast<int>(icons.size())
                && icons[static_cast<std::size_t>(focusIdx)]
                && icons[static_cast<std::size_t>(focusIdx)]->usesPosterFrame();
            if (posterFocus) {
                nxui::Rect focus = m_grid->focusedDisplayRect();
                if (focus.height >= 8.f) {
                    const float maxH = focus.y - kGap - logoY;
                    logoH = std::max(48.f, std::min(kLogoH2x, maxH));
                }
            }
        }
        m_steamGridDbBackdrop->setLogoArea(
            {(canvasW - logoW) * 0.5f, logoY, logoW, logoH});
        return;
    }

    // Landscape single-row: left gutter only when the focused tile is a tall
    // poster. Square icons keep the original centred logo band.
    if (presentationLayoutMode() == AppLayoutMode::DynamicLine && m_grid) {
        const int focusIdx = m_grid->focusedGlobalIndex();
        const auto& icons = m_grid->allIcons();
        const bool posterFocus = focusIdx >= 0
            && focusIdx < static_cast<int>(icons.size())
            && icons[static_cast<std::size_t>(focusIdx)]
            && icons[static_cast<std::size_t>(focusIdx)]->usesPosterFrame();
        if (posterFocus) {
            nxui::Rect focus = m_grid->focusedDisplayRect();
            if (focus.width < 8.f || focus.height < 8.f)
                focus = {520.f, 200.f, 240.f, 360.f};
            constexpr float kGap = 18.f;
            constexpr float kEdge = 28.f;
            constexpr float kHudTop = 88.f;
            constexpr float kQuadH = 220.f; // top-left quadrant band
            const float left = kEdge;
            const float right = focus.x - kGap;
            m_steamGridDbBackdrop->setLogoArea(
                {left, kHudTop, std::max(40.f, right - left), kQuadH});
            return;
        }
    }
    m_steamGridDbBackdrop->setLogoArea(kCenteredLogo);
}

void WiiUMenuApp::syncFolderHeader() {
    if (!m_folderHeader || !m_folderHeaderLabel)
        return;
    const float t = std::clamp(m_folderHeaderAnim.value(), 0.f, 1.f);
    const bool shown = t > 0.005f || m_folderHeaderAnim.target() > 0.f;
    m_folderHeader->setVisible(shown);
    if (!shown)
        return;

    // Rises out of the panel's top edge while fading and growing in.
    const nxui::Rect& rest = m_folderHeaderRest;
    const float s = 0.92f + 0.08f * t;
    const float w = rest.width * s, h = rest.height * s;
    const nxui::Rect r{rest.x + (rest.width - w) * 0.5f,
                       rest.y + (rest.height - h) * 0.5f + (1.f - t) * kFolderHeaderSlide,
                       w, h};
    m_folderHeader->setRect(r);
    m_folderHeader->setOpacity(t);
    m_folderHeaderLabel->setRect({r.x + 18.f * s, r.y + 6.f * s,
                                  r.width - 36.f * s, r.height - 12.f * s});
    m_folderHeaderLabel->setOpacity(t);
}

void WiiUMenuApp::closeFolder(bool preserveEditMode, bool animated) {
    if (m_openFolderId == 0) return;
    // Outside-tap / B dismiss must not leave a pending Activate from the same
    // gesture (root A was historically armed via FocusManager on empty taps).
    cancelHomeChordShortcuts();
    const std::uint32_t oldId = m_openFolderId;
    const auto* old = m_folderStore.find(oldId);
    const nxui::Color tint = switchu::folders::colorForIndex(old ? old->colorIndex : 0);

    if (m_folderClosing) {
        // A second B/tap waits for the running close; anything else needs the
        // root grid back right now.
        if (animated) return;
        m_folderClosing = false;
        if (m_folderZoom) m_folderZoom->hide();
        m_folderHeaderAnim.setImmediate(0.f);
        finishCloseFolder(oldId, false);
        snapCursorToFocus();
        return;
    }

    DebugLog::log("[folders] close id=%u animated=%d", oldId, animated ? 1 : 0);

    // Clear in-folder SGDB art as soon as close begins so a quick open of
    // another folder never inherits the previous title's hero.
    if (m_steamGridDbBackdrop)
        m_steamGridDbBackdrop->showTitle(0, true);

    if (m_folderBackdrop) m_folderBackdrop->hide(FolderZoom::kCloseDur);

    // Mirror of the open: the folder's icons fly back into its tile while the
    // panel shrinks into it, and only then is the root grid rebuilt. Skip the
    // fly-away in single-row — disappearing tall posters leaves HOME blank
    // while root art streams back in.
    if (animated && !preserveEditMode && !m_folderOriginStale && m_grid &&
        m_folderZoom && m_folderZoomOriginRect.width > 0.f &&
        m_appLayoutMode == AppLayoutMode::Grid) {
        m_folderClosing = true;
        m_folderHeaderAnim.set(0.f, 0.16f, nxui::Easing::inCubic);
        if (m_cursor) m_cursor->setVisible(false);
        IconAppearOptions back;
        back.stagger = kFolderCloseStagger;
        back.origin  = m_folderZoomOriginRect;
        m_grid->startDisappearAnimation(back, FolderZoom::kCloseDur - kFolderCloseStagger);
        m_folderZoom->close(m_folderZoomOriginRect, tint, [this, oldId]() {
            m_folderClosing = false;
            finishCloseFolder(oldId, false);
            snapCursorToFocus();
        });
        m_audio.playSfx(Sfx::ModalHide);
        return;
    }

    finishCloseFolder(oldId, preserveEditMode);
    if (m_folderZoom) {
        const nxui::Rect tile = folderTileRect(oldId);
        if (tile.width > 0.f) {
            m_folderZoomOriginRect = tile;
            if (m_cursor) m_cursor->setVisible(false);
            m_folderZoom->close(tile, tint, [this]() { snapCursorToFocus(); });
        } else {
            m_folderZoom->hide();
        }
    }
    m_audio.playSfx(Sfx::ModalHide);
}

void WiiUMenuApp::finishCloseFolder(std::uint32_t oldId, bool preserveEditMode) {
    if (preserveEditMode) {
        detachEditSourceIcon();
        unbindEditActions();
    }
    m_openFolderId = 0;
    restoreHomeLayoutAfterFolder();
    syncHeroBackdropPresentation();
    // Sink back into the panel as it shrinks away.
    if (m_folderHeaderAnim.target() > 0.f)
        m_folderHeaderAnim.set(0.f, 0.16f, nxui::Easing::inCubic);
    if (m_topHud) m_topHud->setVisible(true);
    placeLayoutFlipButton();
    wireLayoutFlipNavigation();
    if (m_leftSidebar) m_leftSidebar->setVisible(true);
    m_sidebar.setStripPlateSuppressed(false);
    if (m_rightSidebar) m_rightSidebar->setVisible(true);
    m_grid->setRect({kGridRectX, kGridRectY, homeGridRectW(), homeGridRectH()});
    applyDisplayModel(buildRootFolderModel(), folderTitleId(oldId), false, {}, true);
    configureDynamicLineNavigation();
    // Leaving Grid-default folders back to single-row HOME can clear poster
    // peeks during the layout restore — re-warm nearby albums immediately so
    // they are not blank until the user scrolls.
    if (preferHomePosters() && m_grid && !leaveSplashActive()) {
        constexpr int kFolderCoverWarmRadius = 4;
        applyFolderCoversToIcons(m_grid->focusedGlobalIndex(),
                                kFolderCoverWarmRadius);
        m_pendingFolderCoverFill = true;
        m_pendingFolderCoverNext = 0;
        m_pendingFolderCoverSkipRadius = kFolderCoverWarmRadius;
        m_armFolderCoverFillAfterSplash = false;
    }
    // The folder title is gone again: put the single-row logo back in its
    // default band.
    syncSteamGridDbLogoArea();
    // Drop in-folder hero art immediately so the next folder open does not
    // briefly (or permanently) show the previous title's artwork.
    if (m_steamGridDbBackdrop)
        m_steamGridDbBackdrop->showTitle(0, true);
    showFocusedSteamGridDbArtwork(true);
    // Leaving a folder into single-row often has an empty texture pool for the
    // HOME row — hold the geometric loader until the focused neighbourhood is
    // streamed instead of flashing a blank carousel.
    if (preferHomePosters() && m_grid) {
        int page = 0, pageSize = 1;
        layoutPrefetchWindow(page, pageSize);
        if (m_iconStreamer.needsVisibleLoads(page, pageSize))
            beginVisibleArtWait();
    }
    if (preserveEditMode) {
        // Focus is on the folder we just left; use that as the root placement target.
        m_editTargetIndex = findTitleIndex(folderTitleId(oldId));
        syncEditPlacementAfterModelChange(false);
        reattachEditSourceIcon();
        m_titlePill->setText(nxui::I18n::instance().tr("game.move_prefix", "Move: ") + m_editHeldTitle);
        m_titlePill->setVisible(true);
    }
}

#ifdef SWITCHU_MENU
void WiiUMenuApp::resumeSuspendedApplication(std::uint64_t titleId,
                                             const std::string& launchTitle) {
    if (titleId == 0 || !m_launchAnim)
        return;

    auto finishResume = [this, titleId, launchTitle]() {
        reclaimForFrameTapLaunch("resume");
        m_audio.playSfx(Sfx::LaunchGame);
        m_launchAnim->startResume([this, titleId, launchTitle]() {
            restoreHomeContentAfterLaunch();
            m_config.noteOpened(titleId);
            m_config.save();
            m_widgetStore.recordLaunch(titleId, launchTitle,
                static_cast<std::int64_t>(std::time(nullptr)));
            m_widgetStore.save();
            m_launcher.resumeApplication();
        });
    };

    // Default: reuse the launch splash. Recapture when the resume title no
    // longer matches the cached leave focus (e.g. Min splash stuck while
    // Sphaira is suspended), or when HOME chrome / tile arrangement changed
    // while suspended (view / orientation / rearrange / sort).
    LeaveFrameSession cached{};
    const bool haveCached = LeaveFrameCache::loadSessionOnly(cached);
    const std::uint64_t liveFingerprint = leaveLayoutFingerprint();
    const bool titleChanged = !haveCached || cached.focusTitleId != titleId;
    const bool chromeChanged = !haveCached
        || cached.appLayoutMode != static_cast<std::uint32_t>(m_appLayoutMode)
        || cached.homeOrientation
            != static_cast<std::uint32_t>(
                homeOrientationFromString(m_config.homeOrientation))
        || cached.layoutFingerprint != liveFingerprint;
    if (titleChanged || chromeChanged) {
        DebugLog::log(
            "[leave] recapture on resume tid=%016lX cachedFocus=%016lX "
            "titleChanged=%d chromeChanged=%d layout=%u→%u orient=%u→%u "
            "fp=%016llX→%016llX",
            static_cast<unsigned long>(titleId),
            static_cast<unsigned long>(haveCached ? cached.focusTitleId : 0ull),
            titleChanged ? 1 : 0,
            chromeChanged ? 1 : 0,
            haveCached ? cached.appLayoutMode : 0u,
            static_cast<unsigned>(m_appLayoutMode),
            haveCached ? cached.homeOrientation : 0u,
            static_cast<unsigned>(
                homeOrientationFromString(m_config.homeOrientation)),
            static_cast<unsigned long long>(
                haveCached ? cached.layoutFingerprint : 0ull),
            static_cast<unsigned long long>(liveFingerprint));
        scheduleLeaveCapture(std::move(finishResume), titleId);
        return;
    }

    DebugLog::log("[leave] skip capture on resume tid=%016lX",
                  static_cast<unsigned long>(titleId));
    finishResume();
}

bool WiiUMenuApp::showBlockedLaunchDialog(const AppEntry& entry,
                                          nxui::Widget* returnFocus) {
    if (entry.isLaunchable())
        return false;

    m_audio.playSfx(Sfx::ModalShow);
    m_dialogReturnFocus = returnFocus;
    std::string reason;
    auto& i18n = nxui::I18n::instance();
    if (entry.isGameCardNotInserted())
        reason = i18n.tr("error.gamecard_not_inserted", "Game card is not inserted.");
    else if (entry.needsVerify())
        reason = i18n.tr("error.needs_verify", "Game data needs verification.");
    else if (entry.needsUpdate())
        reason = i18n.tr("error.needs_update", "A required update is available.");
    else if (!entry.hasContents())
        reason = i18n.tr("error.no_contents", "Game data is missing.");
    else
        reason = i18n.tr("error.cannot_launch", "This game cannot be launched.");
    if (m_dialog) {
        m_dialog->show(i18n.tr("error.title", "Cannot Launch"), reason,
                       {{i18n.tr("button.ok", "OK"), [this]() {}, true}}, 0, {});
        focusManager().setFocus(m_dialog.get());
    }
    return true;
}

void WiiUMenuApp::hideHomeContentForLaunch() {
    // The launch overlay is transparent, so the focus ring must not show
    // through it while the animation plays.
    if (m_cursor)
        m_cursor->setVisible(false);
    if (!m_contentLayer || !m_contentLayer->isVisible())
        return;
    m_contentLayer->setVisible(false);
    m_launchContentHidden = true;
}

void WiiUMenuApp::restoreHomeContentAfterLaunch() {
    if (!m_launchContentHidden)
        return;
    m_launchContentHidden = false;
    if (m_contentLayer)
        m_contentLayer->setVisible(true);
    updateCursor();
}

void WiiUMenuApp::beginApplicationLaunch(const nxui::Rect& frame,
                                         const nxui::Texture* texture,
                                         float cornerRadius, bool posterFrame,
                                         AppEntry* entry, std::uint64_t titleId,
                                         const std::string& launchTitle) {
    if (titleId == 0)
        return;
    const nxui::Color base = m_theme.panelBase;
    const nxui::Color border = m_theme.panelBorder;
    auto startLaunch = [this, frame, texture, cornerRadius, base, border,
                        posterFrame, titleId, launchTitle](AccountUid uid) {
        scheduleLeaveCapture([this, frame, texture, cornerRadius, base, border,
                              posterFrame, titleId, launchTitle, uid]() {
            reclaimForFrameTapLaunch("launch");
            m_audio.playSfx(Sfx::LaunchGame);
            // Close the gateway before the game takes the foreground; reopening
            // the panel starts it again with the saved account.
            m_discord.beginShutdown();
            // Settings may have been constructed after the widget, so apply the
            // persisted launch look at the moment of use as well as live.
            const int launchStyle = ((!m_config.cartridgeIcons || posterIconsEnabled())
                                     && m_config.launchAnimationStyle >= 4)
                ? 0 : m_config.launchAnimationStyle;
            m_launchAnim->setStyle(launchStyle);
            m_launchAnim->setSpeedPct(m_config.launchAnimationSpeed);
            m_launchAnim->setIntensityPct(m_config.launchAnimationIntensity);
            m_launchAnim->setFadeMs(m_config.launchAnimationFadeMs);
            // The launch overlay owns the only visible copy of the tile.
            // Leaving HOME underneath it made Slide and edge Zooms ghost the
            // source icon behind the moving tile.
            hideHomeContentForLaunch();
            m_launchAnim->start(frame, texture, cornerRadius, base, border,
                titleId, uid,
                [this, launchTitle](std::uint64_t id, AccountUid selectedUid) {
                    m_config.noteOpened(id);
                    m_config.save();
                    m_widgetStore.recordLaunch(id, launchTitle,
                        static_cast<std::int64_t>(std::time(nullptr)));
                    m_widgetStore.save();
                    m_launcher.launchApplication(id, selectedUid);
                },
                [this]() { restoreHomeContentAfterLaunch(); },
                posterFrame);
        }, titleId);
    };

    if (entry) {
        if (!entry->startupUserKnown) {
            entry->startupUserAccount = 1;
            entry->startupUserAccountOption = 0;
            entry->userRequired = true;
        }
        DebugLog::log("[launcher] user decision tid=%016lX startup_user=%u option=%u interactive_user=%d",
                      titleId, (unsigned)entry->startupUserAccount,
                      (unsigned)entry->startupUserAccountOption,
                      entry->userRequired ? 1 : 0);

        if (entry->startupUserAccount == 0) {
            AccountUid emptyUid{};
            startLaunch(emptyUid);
            return;
        }
        // The boot/Home profile owns launches, including titles that require a
        // Nintendo Account. The daemon validates the preselected user and leaves
        // the title's own selector available if it cannot use that account.
        if (m_config.defaultProfileEnabled) {
            AccountUid defaultUid{};
            if (hexToAccountUid(m_config.defaultProfileUid, defaultUid)) {
                startLaunch(defaultUid);
                return;
            }
        }

        AccountUid silentUid{};
        const bool networkRequired = entry->startupUserAccount == 2;
        const Result silentResult = accountTrySelectUserWithoutInteraction(
            &silentUid, networkRequired);
        if (R_SUCCEEDED(silentResult) && accountUidIsValid(&silentUid)) {
            startLaunch(silentUid);
            return;
        }
        if (!entry->userRequired) {
            AccountUid emptyUid{};
            startLaunch(emptyUid);
            return;
        }
    }

    if (m_userSelect) {
        const bool usersLoaded = m_userSelect->loadUsers(app().gpu(), app().renderer());
        if (usersLoaded) m_audio.playSfx(Sfx::ModalShow);
        m_userSelect->showUserSelect(
            [startLaunch](AccountUid uid) { startLaunch(uid); });
        focusManager().setFocus(m_userSelect.get());
    }
}

void WiiUMenuApp::activateApplication(GlossyIcon* source, AppEntry* entry,
                                      std::uint64_t titleId,
                                      const std::string& launchTitle) {
    if (!source || titleId == 0) return;

#ifdef SWITCHU_MENU
    // PlayGuard / stock pctl: block launch/resume until PIN (HOME itself stays usable).
    if (switchu::pctl_honor::shouldBlockApplicationStart()) {
        m_parentalLockActive = true;
        const bool resumeSame = m_launcher.isAppSuspended(titleId);
        DebugLog::log("[pctl] launch/resume blocked tid=%016lX — PIN required (resumeSame=%d)",
                      static_cast<unsigned long>(titleId), resumeSame ? 1 : 0);
        m_audio.playSfx(Sfx::ModalShow);
        m_dialogReturnFocus = source;
        auto& i18n = nxui::I18n::instance();
        // Capture the title the user actually tapped (PlayGuard ≠ suspended Mina).
        const std::uint64_t pendingTid = titleId;
        AccountUid pendingUid{};
        if (entry && entry->startupUserAccount != 0) {
            // Best-effort: selected profile when known; launch path re-resolves if needed.
        }
        m_dialog->show(
            i18n.tr("parental.play_time_up", "Play time is up"),
            i18n.tr("parental.enter_pin_to_play",
                    "Enter the Parental Controls PIN to keep playing."),
            {{i18n.tr("parental.enter_pin", "Enter PIN"),
              [this, resumeSame, pendingTid, pendingUid]() {
                  if (resumeSame) {
                      requestParentalUnlock(switchu::smi::ParentalAuthMode::Resume);
                  } else {
                      requestParentalUnlock(switchu::smi::ParentalAuthMode::Launch,
                                            pendingTid, pendingUid);
                  }
              }, true},
             {i18n.tr("button.cancel", "Cancel"), []() {}, false}},
            0, {});
        focusManager().setFocus(m_dialog.get());
        return;
    }
#endif

    if (m_launcher.isAppSuspended(titleId)) {
        resumeSuspendedApplication(titleId, launchTitle);
        return;
    }

    if (entry && showBlockedLaunchDialog(*entry, source))
        return;

    // Launch zoom must match the on-grid tile: 1x1 → icon, 2x3 → tall poster,
    // 2x1/4x2 → landscape wide art. Never force a single-row poster onto other
    // sizes (that made 1x1s zoom as 2:3 posters).
    nxui::Rect frame = source->focusRect();
    const float radius = source->cornerRadius();
    if (source->isCartridgeFace()) {
        // GlossyIcon draws the focused tile at its focus scale; start the
        // Cartridge Flip from that same drawn rect so there is no size jump.
        const float fs = std::max(source->focusScaleValue(),
                                  source->focusScaleTarget());
        if (fs > 1.001f) {
            const float w = frame.width * fs;
            const float h = frame.height * fs;
            frame.x += (frame.width - w) * 0.5f;
            frame.y += (frame.height - h) * 0.5f;
            frame.width = w;
            frame.height = h;
        }
    }
    const auto gridSize = gameGridSize(titleId, AppLayoutMode::Grid);
    const bool landscapeTile = m_appLayoutMode == AppLayoutMode::Grid
        && switchu::widgets::isLandscapeWideGameTile(gridSize);
    const bool tallGridTile = m_appLayoutMode == AppLayoutMode::Grid
        && switchu::widgets::isTallPosterGameTile(gridSize);
    const bool posterTile = source->usesPosterFrame() || tallGridTile;
    const nxui::Texture* texture = source->texture();
    // Load into a fresh texture and swap it in. Reloading a large poster in
    // place drains the GPU queue; the old texture retires on the deferred queue.
    auto loadLaunchPoster = [&](const std::vector<std::uint8_t>& rgba,
                                int width, int height) -> bool {
        nxui::Texture fresh;
        if (!fresh.loadFromPixels(app().gpu(), app().renderer(),
                                  rgba.data(), width, height))
            return false;
        m_launchPosterTex = std::move(fresh);
        return true;
    };
    if (landscapeTile) {
        if (auto* wide = source->wideGameHero(); wide && wide->valid()) {
            texture = wide;
        } else if (SteamGridDbManager::hasGridWide(titleId)) {
            auto decoded = steamgriddb::artwork::decode(
                SteamGridDbManager::gridWidePath(titleId), 460, 215, true);
            if (!decoded.rgba.empty()
                && loadLaunchPoster(decoded.rgba, decoded.width, decoded.height))
                texture = &m_launchPosterTex;
        } else if (SteamGridDbManager::hasArtwork(titleId)) {
            auto decoded = steamgriddb::artwork::decode(
                SteamGridDbManager::heroPath(titleId), 640, 360, true);
            if (!decoded.rgba.empty()
                && loadLaunchPoster(decoded.rgba, decoded.width, decoded.height))
                texture = &m_launchPosterTex;
        }
    } else if (posterTile) {
        if (auto* tall = source->tallGamePoster(); tall && tall->valid()) {
            texture = tall;
        } else if (!(texture && texture->valid())
            && SteamGridDbManager::hasPoster(titleId)) {
            // Match grid 2x3 game-artwork budget (not the 320x480 streamer fit).
            auto decoded = steamgriddb::artwork::decode(
                SteamGridDbManager::posterPath(titleId), 400, 600, true);
            if (!decoded.rgba.empty()
                && loadLaunchPoster(decoded.rgba, decoded.width, decoded.height))
                texture = &m_launchPosterTex;
        }
    }
    beginApplicationLaunch(frame, texture, radius, posterTile, entry, titleId,
                           launchTitle);
}

void WiiUMenuApp::activateApplicationFromShortcut(
    nxui::Widget* anchor, const nxui::Texture* icon, float cornerRadius,
    AppEntry* entry, std::uint64_t titleId, const std::string& launchTitle) {
    if (!anchor || titleId == 0)
        return;
    if (m_launcher.isAppSuspended(titleId)) {
        resumeSuspendedApplication(titleId, launchTitle);
        return;
    }
    if (entry && showBlockedLaunchDialog(*entry, anchor))
        return;
    beginApplicationLaunch(anchor->focusRect(), icon, cornerRadius, false,
                           entry, titleId, launchTitle);
}
#endif

nxui::Texture* WiiUMenuApp::folderCoverTexture(std::uint64_t titleId,
                                               bool preferPoster,
                                               bool allowColdLoad) {
    if (titleId == 0)
        return nullptr;
    auto it = m_folderCoverCache.find(titleId);
    if (it != m_folderCoverCache.end()
        && it->second.texture
        && it->second.preferPoster == preferPoster)
        return it->second.texture.get();
    // Layout toggles ask for covers on the morph frame. A miss there would mean
    // an icon-data read plus decode and upload inside that one frame; the
    // caller arms the incremental fill for it instead.
    if (!allowColdLoad)
        return nullptr;

    auto tex = std::make_unique<nxui::Texture>();
    const auto data = AppListLoader::loadIconData(titleId, preferPoster);
    // Posters are shown larger in single-row; decode sharper than grid icons.
    const int maxSide = preferPoster ? 512 : 192;
    if (data.empty() ||
        !tex->loadFromMemory(app().gpu(), app().renderer(), data.data(), data.size(),
                             maxSide) ||
        !tex->valid()) {
        // Icon data can be temporarily unavailable during an application-list
        // refresh. Do not negative-cache the failure or this folder would keep
        // its placeholder until the menu is restarted.
        return nullptr;
    }
    nxui::Texture* raw = tex.get();
    m_folderCoverCache[titleId] = FolderCoverCacheEntry{std::move(tex), preferPoster};
    return raw;
}

nxui::Texture* WiiUMenuApp::findResidentAppTexture(std::uint64_t titleId) const {
    if (!m_grid || titleId == 0)
        return nullptr;
    for (const auto& icon : m_grid->allIcons()) {
        if (!icon || icon->entryKind() != GridEntryKind::Application)
            continue;
        if (icon->titleId() != titleId)
            continue;
        if (auto* tex = icon->texture(); tex && tex->valid())
            return tex;
    }
    return nullptr;
}

nxui::Texture* WiiUMenuApp::folderPeekTexture(std::uint64_t titleId,
                                              bool allowBorrow) {
    if (titleId == 0)
        return nullptr;
    auto it = m_folderPeekCache.find(titleId);
    if (it != m_folderPeekCache.end() && it->second && it->second->valid()) {
        m_folderPeekBorrowed.erase(titleId);
        return it->second.get();
    }

    // Morph commit: reuse a tile already on the GPU instead of SD decode +
    // upload. Caller must promoteBorrowedFolderPeeks before streamer swaps
    // those slots to poster art.
    if (allowBorrow) {
        if (auto* resident = findResidentAppTexture(titleId)) {
            m_folderPeekBorrowed.insert(titleId);
            return resident;
        }
    }

    auto tex = std::make_unique<nxui::Texture>();
    // Icons only — keep peeks cheap so multi-title stacks stay snappy.
    const auto data = AppListLoader::loadIconData(titleId, false);
    if (data.empty() ||
        !tex->loadFromMemory(app().gpu(), app().renderer(), data.data(), data.size(),
                             128) ||
        !tex->valid()) {
        return nullptr;
    }
    nxui::Texture* raw = tex.get();
    m_folderPeekCache[titleId] = std::move(tex);
    m_folderPeekBorrowed.erase(titleId);
    return raw;
}

int WiiUMenuApp::promoteBorrowedFolderPeeks(int maxPromotions) {
    if (maxPromotions <= 0 || m_folderPeekBorrowed.empty())
        return 0;
    int promoted = 0;
    auto it = m_folderPeekBorrowed.begin();
    while (it != m_folderPeekBorrowed.end() && promoted < maxPromotions) {
        const std::uint64_t titleId = *it;
        it = m_folderPeekBorrowed.erase(it);
        // Force an owned decode into m_folderPeekCache (no resident borrow).
        if (folderPeekTexture(titleId, false))
            ++promoted;
    }
    return promoted;
}

void WiiUMenuApp::ensureFolderCoverFillDoneSize() {
    const int total = m_model.count();
    if (static_cast<int>(m_folderCoverFillDone.size()) != total)
        m_folderCoverFillDone.assign(static_cast<std::size_t>(std::max(0, total)), 0);
}

void WiiUMenuApp::markFolderCoverFilled(int index) {
    ensureFolderCoverFillDoneSize();
    if (index < 0 || index >= static_cast<int>(m_folderCoverFillDone.size()))
        return;
    m_folderCoverFillDone[static_cast<std::size_t>(index)] = 1;
}

bool WiiUMenuApp::folderTileNeedsArt(int index) const {
    if (!m_grid || index < 0 || index >= m_model.count())
        return false;
    if (!m_model.at(index).isFolder())
        return false;
    if (index < static_cast<int>(m_folderCoverFillDone.size())
        && m_folderCoverFillDone[static_cast<std::size_t>(index)])
        return false;
    const auto& icons = m_grid->allIcons();
    if (index >= static_cast<int>(icons.size()) || !icons[static_cast<std::size_t>(index)])
        return false;
    const auto& icon = icons[static_cast<std::size_t>(index)];
    if (icon->folderCoverIsPoster() && icon->folderCoverTexture())
        return false;
    if (icon->folderPeekComposite() && icon->folderCoverTexture())
        return false;
    if (icon->folderPeekCount() > 0)
        return false;
    return true;
}

void WiiUMenuApp::attachFolderPeekComposite(GlossyIcon& icon, std::uint32_t /*folderId*/,
                                            nxui::Texture* composite) {
    icon.setFolderShowCover(m_config.folderShowCover);
    icon.clearFolderPeeks();
    icon.setFolderCoverIsPoster(false);
    icon.setFolderPeekComposite(true);
    icon.setFolderCoverTexture(composite);
}

void WiiUMenuApp::invalidateFolderPeekComposite(std::uint32_t folderId) {
    if (folderId == 0)
        return;
    m_folderPeekCompositeCache.erase(folderId);
    m_folderPeekCompositeBakeQueued.erase(folderId);
    for (auto& pending : m_pendingFolderPeekComposites) {
        if (pending.state && pending.state->folderId == folderId)
            pending.state->cancelled.store(true);
    }
    switchu::folders::peek_composite::remove(folderId);
}

void WiiUMenuApp::invalidateFolderPeekCompositesForTitle(std::uint64_t titleId) {
    if (titleId == 0)
        return;
    for (const auto& folder : m_folderStore.all()) {
        for (const std::uint64_t member : folder.titleIds) {
            if (member == titleId) {
                refreshFolderPeekComposite(folder.id);
                break;
            }
        }
    }
}

void WiiUMenuApp::refreshFolderPeekComposite(std::uint32_t folderId) {
    if (folderId == 0)
        return;
    invalidateFolderPeekComposite(folderId);
    if (!m_grid)
        return;
    for (int i = 0; i < m_model.count(); ++i) {
        if (!m_model.at(i).isFolder() || m_model.at(i).folderId != folderId)
            continue;
        if (i < static_cast<int>(m_folderCoverFillDone.size()))
            m_folderCoverFillDone[static_cast<std::size_t>(i)] = 0;
        applyFolderCoversToIcons(i, 0);
    }
}

void WiiUMenuApp::requestFolderPeekCompositeBake(std::uint32_t folderId) {
    if (folderId == 0)
        return;
    if (m_folderPeekCompositeCache.count(folderId))
        return;
    if (m_folderPeekCompositeBakeQueued.count(folderId))
        return;
    const auto* folder = m_folderStore.find(folderId);
    if (!folder)
        return;

    auto state = std::make_shared<FolderPeekCompositeBakeState>();
    state->folderId = folderId;
    state->folderSnapshot = *folder;
    m_folderPeekCompositeBakeQueued.insert(folderId);
    PendingFolderPeekCompositeBake pending;
    pending.state = state;
    pending.future = m_threadPool.submit([state]() {
        if (state->cancelled.load())
            return;
        const auto started = std::chrono::steady_clock::now();
        // Prefer disk; bake only on miss.
        switchu::folders::peek_composite::BakedImage image;
        if (!switchu::folders::peek_composite::load(state->folderSnapshot, image)) {
            image = switchu::folders::peek_composite::bake(state->folderSnapshot);
            if (!state->cancelled.load() && !image.rgba.empty())
                switchu::folders::peek_composite::save(state->folderSnapshot, image);
        }
        state->elapsedMs = static_cast<long>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - started).count());
        if (state->cancelled.load() || image.rgba.empty()) {
            state->failed = true;
            return;
        }
        state->image = std::move(image);
    });
    m_pendingFolderPeekComposites.push_back(std::move(pending));
}

nxui::Texture* WiiUMenuApp::folderPeekCompositeTexture(std::uint32_t folderId,
                                                       bool allowColdLoad) {
    if (folderId == 0)
        return nullptr;
    auto found = m_folderPeekCompositeCache.find(folderId);
    if (found != m_folderPeekCompositeCache.end() && found->second && found->second->valid())
        return found->second.get();

    const auto* folder = m_folderStore.find(folderId);
    if (!folder)
        return nullptr;

    if (!allowColdLoad) {
        // Morph frame: queue the bake and keep the colour bar this frame.
        requestFolderPeekCompositeBake(folderId);
        return nullptr;
    }

    // Fast path: sync disk load + one GPU upload (no per-icon decode).
    switchu::folders::peek_composite::BakedImage image;
    if (switchu::folders::peek_composite::load(*folder, image) && !image.rgba.empty()) {
        auto tex = std::make_unique<nxui::Texture>();
        if (tex->loadFromPixels(app().gpu(), app().renderer(),
                                image.rgba.data(), image.width, image.height)
            && tex->valid()) {
            nxui::Texture* raw = tex.get();
            m_folderPeekCompositeCache[folderId] = std::move(tex);
            DebugLog::log("[folder-peek] composite disk hit folder=%u %dx%d",
                          folderId, image.width, image.height);
            return raw;
        }
    }

    requestFolderPeekCompositeBake(folderId);
    return nullptr;
}

void WiiUMenuApp::pumpFolderPeekComposites() {
    if (m_pendingFolderPeekComposites.empty())
        return;

    // One GPU upload per frame so a burst of finished bakes cannot hitch.
    constexpr int kUploadsPerFrame = 1;
    int uploads = 0;

    for (auto it = m_pendingFolderPeekComposites.begin();
         it != m_pendingFolderPeekComposites.end() && uploads < kUploadsPerFrame;) {
        if (it->future.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            ++it;
            continue;
        }
        try {
            it->future.get();
        } catch (...) {
        }
        auto state = it->state;
        const std::uint32_t folderId = state ? state->folderId : 0;
        m_folderPeekCompositeBakeQueued.erase(folderId);
        it = m_pendingFolderPeekComposites.erase(it);
        if (!state || state->cancelled.load() || state->failed || state->image.rgba.empty())
            continue;

        auto tex = std::make_unique<nxui::Texture>();
        if (!tex->loadFromPixels(app().gpu(), app().renderer(),
                                 state->image.rgba.data(),
                                 state->image.width, state->image.height)
            || !tex->valid())
            continue;
        nxui::Texture* raw = tex.get();
        m_folderPeekCompositeCache[folderId] = std::move(tex);
        ++uploads;
        DebugLog::log("[folder-peek] composite ready folder=%u in %ldms",
                      folderId, state->elapsedMs);

        if (!m_grid)
            continue;
        const auto& icons = m_grid->allIcons();
        const int total = std::min(m_model.count(), static_cast<int>(icons.size()));
        for (int i = 0; i < total; ++i) {
            if (!m_model.at(i).isFolder() || m_model.at(i).folderId != folderId)
                continue;
            if (!icons[static_cast<std::size_t>(i)])
                continue;
            // Don't clobber a custom SteamGridDB folder poster.
            if (SteamGridDbManager::hasPoster(m_model.at(i).titleId))
                continue;
            attachFolderPeekComposite(*icons[static_cast<std::size_t>(i)], folderId, raw);
            markFolderCoverFilled(i);
        }
    }
}

int WiiUMenuApp::nextFolderCoverFillIndex(int focus) const {
    const int total = m_model.count();
    if (total <= 0)
        return -1;
    const int anchor = (focus >= 0 && focus < total) ? focus : 0;
    int best = -1;
    int bestDist = total + 1;
    for (int i = 0; i < total; ++i) {
        if (!folderTileNeedsArt(i))
            continue;
        const int dist = std::abs(i - anchor);
        if (dist < bestDist) {
            bestDist = dist;
            best = i;
        }
    }
    return best;
}

void WiiUMenuApp::clearFolderCoversForFrameTap() {
    m_folderPeekCache.clear();
    m_folderPeekBorrowed.clear();
    m_folderPeekCompositeCache.clear();
    m_folderPeekCompositeBakeQueued.clear();
    m_folderCoverCache.clear();
    m_pendingFolderCoverFill = false;
    m_folderCoverFillDelayFrames = 0;
    m_pendingFolderCoverNext = 0;
    m_pendingFolderCoverSkipRadius = -1;
    for (auto& pending : m_pendingFolderPeekComposites) {
        if (pending.state)
            pending.state->cancelled.store(true);
    }
    m_pendingFolderPeekComposites.clear();
    if (!m_grid)
        return;
    for (auto& icon : m_grid->allIcons()) {
        if (!icon)
            continue;
        icon->clearFolderPeeks();
        icon->setFolderPeekComposite(false);
        icon->setFolderCoverTexture(nullptr);
        icon->setFolderCoverIsPoster(false);
    }
    DebugLog::log("[ft-headroom] folder covers cleared (peeks/composites/covers)");
}

void WiiUMenuApp::warmFolderPeeksAroundFocus(int radius) {
    if (!m_grid || !preferHomePosters())
        return;
    if (m_grid->isLayoutMorphing() || leaveSplashActive())
        return;
    const int focus = m_grid->focusedGlobalIndex();
    if (focus < 0 || focus >= m_model.count() || !m_model.at(focus).isFolder())
        return;

    // Composites are disk hit or async bake — safe during soft-land.
    if (folderTileNeedsArt(focus))
        applyFolderCoversToIcons(focus, 0);

    if (radius <= 0)
        return;
    for (int distance = 1; distance <= radius; ++distance) {
        for (const int index : {focus - distance, focus + distance}) {
            if (folderTileNeedsArt(index))
                applyFolderCoversToIcons(index, 0);
        }
    }
}

void WiiUMenuApp::warmFolderCompositesEarly() {
    if (!m_grid || !preferHomePosters())
        return;
    ensureFolderCoverFillDoneSize();
    const int focus = m_grid->focusedGlobalIndex();
    const int total = m_model.count();
    int diskAttached = 0;
    int bakeQueued = 0;
    for (int i = 0; i < total; ++i) {
        if (!m_model.at(i).isFolder())
            continue;
        if (SteamGridDbManager::hasPoster(m_model.at(i).titleId))
            continue;
        const std::uint32_t folderId = m_model.at(i).folderId;
        const int dist = (focus >= 0) ? std::abs(i - focus) : i;
        // Nearby only — far folders bake on approach (MEMORY_OPTIMIZATION_PLAN
        // peek LRU). Library-wide handoff bake was unbounded GPU growth.
        if (dist > 4)
            continue;
        applyFolderCoversToIcons(i, 0);
        if (m_folderPeekCompositeCache.count(folderId))
            ++diskAttached;
        else
            ++bakeQueued;
    }
    m_pendingFolderCoverFill = true;
    DebugLog::log("[folder-peek] early warm focus=%d disk=%d queued=%d",
                  focus, diskAttached, bakeQueued);
}

void WiiUMenuApp::trimFolderArtCachesDrip() {
    if (leaveSplashActive())
        return;
    if (m_grid && m_grid->isLayoutMorphing())
        return;
    // 4×2 folders hold 10 peeks each — keep headroom for a few on-screen albums.
    constexpr std::size_t kMaxPeeks = 80;
    constexpr std::size_t kMaxComposites = 24;
    constexpr std::size_t kMaxCovers = 24;
    if (m_folderPeekCache.size() <= kMaxPeeks
        && m_folderPeekCompositeCache.size() <= kMaxComposites
        && m_folderCoverCache.size() <= kMaxCovers)
        return;

    const int focus = m_grid ? m_grid->focusedGlobalIndex() : -1;
    auto farFromFocus = [&](int index) {
        if (focus < 0 || index < 0)
            return true;
        return std::abs(index - focus) > 6;
    };

    // Drop at most one of each kind per tick (deferred texture retire).
    if (m_folderPeekCache.size() > kMaxPeeks) {
        for (auto it = m_folderPeekCache.begin(); it != m_folderPeekCache.end(); ++it) {
            int idx = -1;
            if (m_grid) {
                for (int i = 0; i < m_model.count(); ++i) {
                    if (m_model.at(i).isApplication() && m_model.at(i).titleId == it->first) {
                        idx = i;
                        break;
                    }
                }
            }
            if (!farFromFocus(idx) && m_folderPeekCache.size() <= kMaxPeeks + 8)
                continue;
            // Skip if still borrowed by a visible folder peek stack.
            if (m_folderPeekBorrowed.count(it->first))
                continue;
            m_folderPeekCache.erase(it);
            break;
        }
    }
    if (m_folderPeekCompositeCache.size() > kMaxComposites) {
        for (auto it = m_folderPeekCompositeCache.begin();
             it != m_folderPeekCompositeCache.end(); ++it) {
            int idx = -1;
            for (int i = 0; i < m_model.count(); ++i) {
                if (m_model.at(i).isFolder() && m_model.at(i).folderId == it->first) {
                    idx = i;
                    break;
                }
            }
            if (!farFromFocus(idx) && m_folderPeekCompositeCache.size() <= kMaxComposites + 4)
                continue;
            m_folderPeekCompositeCache.erase(it);
            break;
        }
    }
    if (m_folderCoverCache.size() > kMaxCovers) {
        for (auto it = m_folderCoverCache.begin(); it != m_folderCoverCache.end(); ++it) {
            int idx = -1;
            for (int i = 0; i < m_model.count(); ++i) {
                if (m_model.at(i).folderCoverTitleId == it->first
                    || (m_model.at(i).isApplication() && m_model.at(i).titleId == it->first)) {
                    idx = i;
                    break;
                }
            }
            if (!farFromFocus(idx) && m_folderCoverCache.size() <= kMaxCovers + 4)
                continue;
            m_folderCoverCache.erase(it);
            break;
        }
    }
}

void WiiUMenuApp::applyFolderCoversToIcons(int centerIndex, int radius,
                                           bool allowColdLoad) {
    if (!m_grid)
        return;
    ensureFolderCoverFillDoneSize();
    // A full sweep re-decides every tile, so previous "already painted" marks
    // must not hide a tile that now needs different art (poster vs cover).
    if (centerIndex < 0 || radius < 0)
        std::fill(m_folderCoverFillDone.begin(), m_folderCoverFillDone.end(), 0);
    const bool preferPoster = preferHomePosters();
    const bool styleAllowsCover = switchu::folders::folderShouldShowCover(
        m_config.folderStyle, m_config.folderShowCover);
    const auto& icons = m_grid->allIcons();
    const int total = std::min(m_model.count(), static_cast<int>(icons.size()));
    const int begin = (centerIndex >= 0 && radius >= 0)
        ? std::max(0, centerIndex - radius) : 0;
    const int end = (centerIndex >= 0 && radius >= 0)
        ? std::min(total, centerIndex + radius + 1) : total;
    for (int i = begin; i < end; ++i) {
        if (!m_model.at(i).isFolder() || !icons[static_cast<std::size_t>(i)])
            continue;
        auto& icon = icons[static_cast<std::size_t>(i)];
        icon->setFolderShowCover(m_config.folderShowCover);
        icon->clearFolderPeeks();
        icon->setFolderCoverIsPoster(false);

        const std::uint64_t coverId = m_model.at(i).folderCoverTitleId;
        const std::uint64_t pseudo = m_model.at(i).titleId;
        const std::uint32_t folderId = m_model.at(i).folderId;
        const int spanCols = std::max(1, icon->gridSpanColumns());
        const int spanRows = std::max(1, icon->gridSpanRows());
        const int spanCells = spanCols * spanRows;
        const bool landscapeTile =
            switchu::widgets::isLandscapeWideGameTile(spanCols, spanRows);
        const bool tallTile =
            switchu::widgets::isTallPosterGameTile(spanCols, spanRows);
        const bool customFolderFace =
            (tallTile && SteamGridDbManager::hasPoster(pseudo))
            || (landscapeTile && (SteamGridDbManager::hasGridWide(pseudo)
                                  || SteamGridDbManager::hasHeroPresentation(pseudo)));

        // Single-row: custom folder poster, else baked 2×3 composite (async).
        if (preferPoster) {
            if (SteamGridDbManager::hasPoster(pseudo)) {
                icon->setFolderPeekComposite(false);
                icon->clearFolderPeeks();
                nxui::Texture* poster = folderCoverTexture(pseudo, true, allowColdLoad);
                icon->setFolderCoverTexture(poster);
                icon->setFolderCoverIsPoster(poster != nullptr);
                // Deferred art stays queued; a failed cold load gives up so the
                // fill cannot repeat the same read on every frame.
                if (poster || allowColdLoad)
                    markFolderCoverFilled(i);
                continue;
            }
            if (auto* composite = folderPeekCompositeTexture(folderId, allowColdLoad)) {
                attachFolderPeekComposite(*icon, folderId, composite);
                markFolderCoverFilled(i);
                continue;
            }
            // Bake in flight (or empty folder): keep the colour bar until ready.
            icon->setFolderPeekComposite(false);
            icon->setFolderCoverIsPoster(false);
            icon->setFolderCoverTexture(nullptr);
            icon->clearFolderPeeks();
            // Mark done so outward fill can move on; pump attaches when baked.
            markFolderCoverFilled(i);
            continue;
        }

        // 1×1 / 2×2: square cover (SGDB grids) then Replacement icon, inside
        // folder chrome. Tall poster / landscape poster-wide still win.
        const bool squareTile = (spanCols == 1 && spanRows == 1)
            || (spanCols == 2 && spanRows == 2);
        if (!customFolderFace && squareTile
            && (SteamGridDbManager::hasGridSquare(pseudo)
                || SteamGridDbManager::hasIcon(pseudo))) {
            icon->setFolderPeekComposite(false);
            icon->clearFolderPeeks();
            icon->setWideGameTextures(nullptr, nullptr);
            icon->setTallGamePoster(nullptr);
            // loadIconData prefers gridsquare.img over icon.img.
            nxui::Texture* iconTex = folderCoverTexture(pseudo, false, allowColdLoad);
            icon->setFolderCoverTexture(iconTex);
            // Reuse the custom-face path so classic + other styles keep chrome.
            icon->setFolderCoverIsPoster(iconTex != nullptr);
            if (iconTex || allowColdLoad)
                markFolderCoverFilled(i);
            continue;
        }

        // Grid multi-cell folders: live peeks matching the tile span, unless a
        // custom SGDB folder hero/poster owns the face.
        if (m_appLayoutMode == AppLayoutMode::Grid && spanCells > 1
            && !customFolderFace) {
            icon->setFolderPeekComposite(false);
            icon->setFolderCoverIsPoster(false);
            icon->setFolderCoverTexture(nullptr);
            icon->setWideGameTextures(nullptr, nullptr);
            icon->setTallGamePoster(nullptr);

            int peekCols = spanCols;
            int peekRows = spanRows;
            switchu::folders::folderPeekGridForSpan(spanCols, spanRows, peekCols, peekRows);
            const int want = std::min(peekCols * peekRows, switchu::folders::kFolderPeekMax);
            std::array<nxui::Texture*, switchu::folders::kFolderPeekMax> peeks{};
            int peekCount = 0;
            if (const auto* folder = m_folderStore.find(folderId)) {
                for (const std::uint64_t titleId : folder->titleIds) {
                    if (titleId == 0)
                        continue;
                    if (peekCount >= want)
                        break;
                    if (auto* tex = folderPeekTexture(titleId, true))
                        peeks[static_cast<std::size_t>(peekCount++)] = tex;
                    else if (!allowColdLoad)
                        break;
                }
            }
            icon->setFolderPeekGrid(peekCols, peekRows);
            icon->setFolderPeekTextures(peeks, peekCount);
            const int memberCap = [&]() {
                if (const auto* folder = m_folderStore.find(folderId)) {
                    int n = 0;
                    for (const std::uint64_t titleId : folder->titleIds) {
                        if (titleId != 0)
                            ++n;
                    }
                    return std::min(n, want);
                }
                return 0;
            }();
            if (peekCount >= memberCap || allowColdLoad)
                markFolderCoverFilled(i);
            continue;
        }

        if (customFolderFace) {
            // Same as single-row: custom art sits inside folder style chrome.
            icon->setFolderPeekComposite(false);
            icon->clearFolderPeeks();
            icon->setWideGameTextures(nullptr, nullptr);
            icon->setTallGamePoster(nullptr);
            ensureGameArtwork(pseudo);
            nxui::Texture* face = nullptr;
            const auto artwork = m_gameArtwork.find(pseudo);
            if (artwork != m_gameArtwork.end()) {
                if (tallTile && artwork->second.poster && artwork->second.poster->valid())
                    face = artwork->second.poster.get();
                else if (landscapeTile && artwork->second.hero
                         && artwork->second.hero->valid())
                    face = artwork->second.hero.get();
            }
            if (!face && tallTile)
                face = folderCoverTexture(pseudo, true, allowColdLoad);
            icon->setFolderCoverTexture(face);
            icon->setFolderCoverIsPoster(face != nullptr);
            if (tallTile)
                icon->setPosterFrame(face != nullptr);
            if (face)
                markFolderCoverFilled(i);
            continue;
        }

        nxui::Texture* coverTex = nullptr;
        if (styleAllowsCover && coverId != 0)
            coverTex = folderCoverTexture(coverId, false, allowColdLoad);
        icon->setFolderCoverTexture(coverTex);
        // Deferred art stays queued for the incremental fill; a cold load that
        // failed gives up instead of retrying the same read every frame.
        if (coverTex || allowColdLoad || !styleAllowsCover || coverId == 0)
            markFolderCoverFilled(i);
    }
}

std::shared_ptr<GlossyIcon> WiiUMenuApp::makeIcon(const AppEntry& entry) {
    auto icon = std::make_shared<GlossyIcon>();
    icon->setEntryKind(entry.kind);
    icon->setFolderPreviewCount(entry.folderPreviewCount);
    icon->setFolderVisualSeed(entry.folderId);
    icon->setFolderColorIndex(entry.folderColorIndex);
    icon->setFolderStyleIndex(m_config.folderStyle);
    // Newly built tiles follow the visible HOME chrome: the Switch layout
    // paints a light shelf even when the rest of the theme is dark.
    icon->setThemeMode(m_theme.mode);
    if (entry.kind == GridEntryKind::WidgetContinuation) {
        icon->setTag("widget_continuation");
        icon->setFocusable(false);
        icon->setVisible(false);
        icon->forceVisible();
        return icon;
    }
    if (entry.kind == GridEntryKind::Empty) {
        icon->setTag("glossy_icon");
        icon->setTitle("");
        icon->setTitleId(0);
        icon->setFocusable(true);
        auto& i18n = nxui::I18n::instance();
        icon->setAccessibilityLabel(i18n.tr("accessibility.grid.empty_slot", "Empty slot"));
        icon->setAccessibilityRole(i18n.tr("accessibility.roles.slot", "slot"));
        icon->setAccessibilityHint(i18n.tr(
            "accessibility.hints.grid_empty",
            "Plus opens the add menu. A places software being moved out of a folder."));
        icon->setNotLaunchable(false);
        icon->setCornerRadius(effectiveIconCornerRadius());
        icon->setPanelOpacity(0.96f);
        icon->setOnActivate([this]() {
            if (deletePageAvailable())
                showDeletePageDialog();
        });
        return icon;
    }

    if (entry.isWidget()) {
        auto& i18n = nxui::I18n::instance();
        const auto& recent = m_widgetStore.recentActivity();
        std::string primary;
        std::string secondary;
        switch (entry.widgetType) {
            case switchu::widgets::WidgetType::Clock:
                break;
            case switchu::widgets::WidgetType::RecentlyPlayed:
                primary = recent.title.empty()
                    ? i18n.tr("widget.no_recent_game", "No recent game") : recent.title;
                break;
            case switchu::widgets::WidgetType::RecentPlaytime:
                primary = recent.title.empty()
                    ? i18n.tr("widget.no_recent_game", "No recent game") : recent.title;
                secondary = widgetDurationLabel(
                    recent.totalSeconds > 0 ? recent.totalSeconds : recent.recentSeconds);
                break;
            case switchu::widgets::WidgetType::RandomScreenshot:
            case switchu::widgets::WidgetType::ImagePin:
            case switchu::widgets::WidgetType::Batteries:
                break;
        }
        std::string assetPath = entry.widgetType == switchu::widgets::WidgetType::RandomScreenshot
            ? randomScreenshotPath(entry.widgetId)
            : resolveWidgetAssetRef(entry.widgetAssetRef);
        icon->setTag("glossy_icon");
        icon->setFont(&m_fontNormal);
        icon->setTitle(entry.title);
        icon->setTitleId(entry.titleId);
        icon->setFocusable(true);
        icon->setCornerRadius(effectiveIconCornerRadius());
        icon->setBaseColor(m_theme.iconDefault);
        icon->setLoadingColor(m_theme.cursorNormal);
        icon->setWidgetData(entry.widgetType, entry.widgetColumns, entry.widgetRows,
                            std::move(primary), std::move(secondary), assetPath,
                            &app().gpu(), &app().renderer(),
                            !assetPath.empty());
        if (entry.widgetType == switchu::widgets::WidgetType::RecentlyPlayed)
            icon->setWidgetHeader(i18n.tr("widget.recently_played", "Recently played"));
        if (entry.widgetType == switchu::widgets::WidgetType::RecentPlaytime)
            icon->setWidgetHeader(i18n.tr("widget.played_recently", "Played recently"));
        if (entry.widgetType == switchu::widgets::WidgetType::Batteries) {
            icon->setConsoleBattery(m_consoleBatteryPercent,
                                    m_consoleBatteryCharging);
            icon->setConsoleRailColors(m_batteryRailLeft, m_batteryRailRight);
            icon->setControllerBatteries(m_controllerBatteries);
        }
        icon->setBatteryIconTextures(&m_batteryConsoleTex,
                                     &m_batteryJoyconLeftTex,
                                     &m_batteryJoyconRightTex,
                                     &m_batteryProTex);
        if ((entry.widgetType == switchu::widgets::WidgetType::RecentlyPlayed ||
             entry.widgetType == switchu::widgets::WidgetType::RecentPlaytime) &&
            recent.titleId != 0) {
            ensureRecentWidgetAssets(recent.titleId);
            const bool assetsMatch = m_recentWidgetLoadedTitleId == recent.titleId;
            icon->setWidgetGameTextures(recent.titleId,
                assetsMatch ? m_recentWidgetHero.get() : nullptr,
                assetsMatch ? m_recentWidgetLogo.get() : nullptr,
                assetsMatch ? m_recentWidgetIcon.get() : nullptr);
        }
        icon->setAccessibilityLabel(entry.title);
        icon->setAccessibilityRole(i18n.tr("accessibility.roles.widget", "widget"));
        if (entry.widgetType == switchu::widgets::WidgetType::RecentlyPlayed &&
            recent.titleId != 0) {
            icon->setAccessibilityHint(i18n.tr(
                "accessibility.hints.recently_played_widget",
                "A to launch the recently played game. Plus for widget options. Y to move."));
#ifdef SWITCHU_MENU
            GlossyIcon* raw = icon.get();
            const std::uint64_t recentTitleId = recent.titleId;
            const std::string recentTitle = recent.title;
            icon->setOnActivate([this, raw, recentTitleId, recentTitle]() {
                auto found = std::find_if(m_allApps.begin(), m_allApps.end(),
                    [recentTitleId](const AppEntry& appEntry) {
                        return appEntry.titleId == recentTitleId;
                    });
                AppEntry* appEntry = found == m_allApps.end() ? nullptr : &*found;
                activateApplication(raw, appEntry, recentTitleId, recentTitle);
            });
#endif
        } else {
            icon->setAccessibilityHint(i18n.tr(
                "accessibility.hints.widget", "Plus for widget options. Y to move."));
        }
        // Match folders: Fan's uniform card shape, otherwise the normal
        // single-row poster frame.
        if (fanHomeActive())
            applyFanPresentation(*icon);
        else
            icon->setPosterFrame(preferSingleRowPosters());
        return icon;
    }

    if (entry.isFolder()) {
        icon->setTag("glossy_icon");
        icon->setFont(&m_fontSmall);
        icon->setTitle(entry.title);
        icon->setTitleId(entry.titleId);
        icon->setFocusable(true);
        icon->setCornerRadius(effectiveIconCornerRadius());
        icon->setBaseColor(m_theme.iconDefault);
        icon->setAccessibilityLabel(entry.title);
        auto& i18n = nxui::I18n::instance();
        icon->setAccessibilityRole(i18n.tr("accessibility.roles.folder", "folder"));
        icon->setAccessibilityHint(i18n.tr(
            "folder.open_hint", "A to open. Plus for folder options. Y to move."));
        const std::uint32_t folderId = entry.folderId;
        icon->setOnActivate([this, folderId]() {
            requestOpenFolder(folderId);
        });
        icon->setFolderCoverTitleId(entry.folderCoverTitleId);
        icon->setFolderShowCover(m_config.folderShowCover);
        if (fanHomeActive()) {
            applyFanPresentation(*icon);
        } else {
            const bool posterWall = m_openFolderId == 0
                && m_homeLayout == HomeLayoutPreset::PosterWall
                && m_appLayoutMode == AppLayoutMode::Grid;
            icon->setPosterFrame(posterWall || preferSingleRowPosters());
            icon->setAspectRatio(posterWall ? 2.f / 3.f : 1.f);
        }
        // Cover texture is applied in applyFolderCoversToIcons (poster-aware).
        return icon;
    }

    icon->setTag("glossy_icon");
    icon->setFont(&m_fontNormal);
    icon->setStartHint(&m_fontIcons, buttonGlyph(nxui::Button::A));
    icon->setTitle(entry.title);
    icon->setTitleId(entry.titleId);
    icon->setAccessibilityLabel(entry.title);
    auto& i18n = nxui::I18n::instance();
    icon->setAccessibilityRole(entry.isGameCard()
        ? i18n.tr("accessibility.roles.game_card", "game card")
        : i18n.tr("accessibility.roles.game", "game"));
    icon->setAccessibilityHint(entry.isLaunchable()
        ? i18n.tr("accessibility.hints.game_launchable", "A to launch. Plus for options. Y to move. ZL or ZR to change page.")
        : i18n.tr("accessibility.hints.game_blocked", "A to show why this item is blocked."));
    // Texture is set by IconStreamer::onPageChanged() ΓÇö not here.
    icon->setCornerRadius(effectiveIconCornerRadius());
    icon->setLoadingColor(m_theme.cursorNormal);
    icon->setIsGameCard(entry.isGameCard());
    icon->setGameCardTexture(&m_gameCardTex);
    icon->setNotLaunchable(!entry.isLaunchable());
    const bool inOpenFolder = m_openFolderId != 0;
    {
        const bool tallPosterTile =
            (entry.widgetColumns == 2 && entry.widgetRows == 3)
            || (entry.widgetColumns == 1 && entry.widgetRows == 2);
        if (fanHomeActive()) {
            applyFanPresentation(*icon);
        } else {
            const bool posterWall = !inOpenFolder
                && m_homeLayout == HomeLayoutPreset::PosterWall
                && m_appLayoutMode == AppLayoutMode::Grid;
            icon->setPosterFrame(
                !inOpenFolder
                && ((posterWall || preferSingleRowPosters() || tallPosterTile)
                    && SteamGridDbManager::hasPoster(entry.titleId)));
        }
    }
    icon->setGridSpan(entry.widgetColumns, entry.widgetRows);
    icon->setAspectRatio(homeTileAspectFor(entry.titleId));
    const bool landscapeTile = switchu::widgets::isLandscapeWideGameTile(
        entry.widgetColumns, entry.widgetRows);
    const bool tallTile = switchu::widgets::isTallPosterGameTile(
        entry.widgetColumns, entry.widgetRows);
    if (m_appLayoutMode == AppLayoutMode::Grid
        && (landscapeTile || tallTile)) {
        const auto artwork = m_gameArtwork.find(entry.titleId);
        if (artwork != m_gameArtwork.end()) {
            if (landscapeTile)
                icon->setWideGameTextures(artwork->second.hero.get(),
                                          artwork->second.logo.get());
            else
                icon->setWideGameTextures(nullptr, nullptr);
            if (tallTile)
                icon->setTallGamePoster(artwork->second.poster.get());
            else
                icon->setTallGamePoster(nullptr);
        } else {
            icon->setWideGameTextures(nullptr, nullptr);
            icon->setTallGamePoster(nullptr);
        }
    } else {
        icon->setWideGameTextures(nullptr, nullptr);
        icon->setTallGamePoster(nullptr);
    }

#ifdef SWITCHU_MENU
    if (m_launcher.suspendedTitleId() != 0 &&
        entry.titleId == m_launcher.suspendedTitleId())
        icon->setSuspended(true);

    GlossyIcon* raw = icon.get();
    icon->setOnActivate([this, raw]() {
        AppEntry* appEntry = nullptr;
        const int entryIndex = findTitleIndex(raw->titleId());
        if (entryIndex >= 0)
            appEntry = &m_model.at(entryIndex);
        activateApplication(raw, appEntry, raw->titleId(), raw->title());
    });
#else
    icon->setOnActivate([this]() {
        m_audio.playSfx(Sfx::Activate);
    });
#endif
    return icon;
}

void WiiUMenuApp::buildGrid() {
    reloadThemePresets();
    applyAutoThemeConfig();

    m_activePresetName = m_config.themePreset;

    // If automatic day/night switching is enabled, let it pick the startup
    // preset before any widget is built, so the correct theme is applied in one
    // pass instead of rebuilding after the fact. evaluate() consumes the current
    // phase, so onUpdate won't re-trigger until the phase actually changes.
    {
        const auto snapshot = m_clockService.refresh();
        if (auto desired = m_autoTheme.evaluate(snapshot)) {
            if (findPresetPtr(*desired)) {
                m_activePresetName = *desired;
                m_config.themePreset = *desired;
            }
        }
    }

    ThemePreset* preset = findPresetPtr(m_activePresetName);
    if (!preset) {
        m_activePresetName = "builtin:Default Light";
        preset = findPresetPtr(m_activePresetName);
    }
    if (!preset) {
        m_activePresetName = "Default Light";
        preset = findPresetPtr(m_activePresetName);
    }

    if (preset)
        m_activePresetName = preset->id.empty() ? preset->name : preset->id;

    m_activeColors = preset->colors;
    m_activeMode = preset->mode;

    m_effectivePreset = buildEffectiveThemePreset();
    m_theme = m_effectivePreset.toTheme();

    m_background = std::make_shared<WaraWaraBackground>();
    m_layoutMetrics.orientation =
        homeOrientationFromString(m_config.homeOrientation);
    m_background->setRect(m_layoutMetrics.contentCanvas());
    applyThemeResources(m_effectivePreset);

    GridLayoutMetrics gridMetrics = computeGridLayoutMetrics();

    // Compact empty pads before making icons when booting into single-row.
    // Do NOT call applyDisplayModel here — it wires focus callbacks that touch
    // titlePill/cursor/backdrop before those widgets exist (boot crash).
    if (!m_allApps.empty())
        m_model = buildRootFolderModel();

    const auto iconBuildStarted = std::chrono::steady_clock::now();
    std::vector<std::shared_ptr<GlossyIcon>> icons;
    std::vector<std::uint64_t> titleIds;
    icons.reserve(m_model.count());
    titleIds.reserve(m_model.count());
    for (int i = 0; i < m_model.count(); ++i) {
        icons.push_back(makeIcon(m_model.at(i)));
        titleIds.push_back(m_model.at(i).isApplication() ? m_model.at(i).titleId : 0);
    }
    m_iconStreamer.reconcileTitleIds(titleIds);
    DebugLog::log("[init] grid icon objects built count=%d in %ldms layout=%d",
                  m_model.count(),
                  static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - iconBuildStarted).count()),
                  static_cast<int>(m_appLayoutMode));

    m_grid = std::make_shared<IconGrid>();
    m_grid->setRect({kGridRectX, kGridRectY, homeGridRectW(), homeGridRectH()});
    // Snap to the saved layout immediately — morphing Grid→Line on HOME return
    // briefly showed the grid under/after the leave splash.
    m_grid->setLayoutMode(m_appLayoutMode, false);
    m_grid->setFlowPreset(m_homeLayout == HomeLayoutPreset::Flow);
    m_grid->setFanPreset(m_homeLayout == HomeLayoutPreset::Fan);
    m_grid->setSwitchPreset(m_homeLayout == HomeLayoutPreset::Switch &&
                            m_openFolderId == 0);
    m_grid->setWiiPreset(m_appLayoutMode == AppLayoutMode::Grid
                         && m_homeLayout == HomeLayoutPreset::Wii
                         && m_openFolderId == 0);
    m_grid->setRowLayout(m_appLayoutMode == AppLayoutMode::Grid
                         && m_homeLayout == HomeLayoutPreset::List
                         && !m_layoutMetrics.isPortrait());
    // The grid starts from IconGrid's own default (teleport), so the configured
    // mode has to be applied here too: without it the first page changes after
    // boot ignored the Translate setting until a rebuild happened to fix it.
    m_grid->setSlideTransition(m_config.pageTransitionMode == 0);
    m_grid->setup(std::move(icons),
                  effectiveGridColumns(),
                  effectiveGridRows(),
                  gridMetrics.cellW, gridMetrics.cellH,
                  gridMetrics.padX, gridMetrics.padY);
    applyIconPresentation();
    m_grid->setLayoutMode(m_appLayoutMode, false);
    // Defer syncSingleRowPosterPresentation until after leave-session restore
    // so folder-peek warm uses the real focus (not index 0).

    m_cursor = std::make_shared<SelectionCursor>();
    m_cursor->setInstantMotion(m_config.cursorMotionMode == 1);

    m_clock = std::make_shared<DateTimeWidget>();
    m_clock->setSize(150, 62);
    m_clock->setMarginTop(14.f);
    m_clock->setFont(&m_fontNormal);
    m_clock->setSmallFont(&m_fontSmall);
    m_clock->setClockService(&m_clockService);
    m_clock->setUse12HourClock(m_config.clockUse12Hour);
    m_clock->setCornerRadius((m_theme.cellCornerRadius * uiRadiusScale()));
    // Flat HUD capsule when the clock is separated from the bar: no capture.
    m_clock->setBlurEnabled(false);

    m_layoutFlip = std::make_shared<LayoutFlipButton>();
    m_layoutFlip->setTheme(uiChromeTheme());
    syncLayoutFlipState();
    // Grid view is gone, so there is no second view to flip to. The button is
    // still constructed (other code holds the pointer) but never draws.
    m_layoutFlip->setVisible(false);
    m_layoutFlip->ensureIcon(app().gpu(), app().renderer(),
                             resolveActiveIconGlyphPath(switchu::icons::kChangeViewFile));
    m_layoutFlip->setOnActivate([this]() {
        // HOME and open folders — Minus also flips (session-only in folders).
        if (m_editMode || leaveSplashActive())
            return;
        if (m_layoutTransition.kind != LayoutTransitionKind::Idle)
            return;
        if (m_dialog && m_dialog->isActive())
            return;
        m_retainLayoutFlipFocus = true;
        m_audio.playSfx(Sfx::Navigate);
        toggleAppLayoutMode();
    });

    m_orientationBtn = std::make_shared<OrientationButton>();
    m_orientationBtn->setTheme(uiChromeTheme());
    syncOrientationButtonState();
    m_orientationBtn->ensureIcon(app().gpu(), app().renderer(),
                                 resolveActiveIconGlyphPath(switchu::icons::kScreenRotateFile));
    m_orientationBtn->setOnActivate([this]() {
        if (m_editMode || leaveSplashActive())
            return;
        if (m_dialog && m_dialog->isActive())
            return;
        if (!m_config.homeOrientationButton)
            return;
        m_audio.playSfx(Sfx::Navigate);
        cycleHomeOrientation();
    });
    m_orientationBtn->setVisible(false);

    m_battery = std::make_shared<BatteryWidget>();
    m_battery->setMarginTop(14.f);
    m_battery->setMarginRight(24.f);
    m_battery->setSize(150, 62);
    m_battery->setFont(&m_fontSmall);
    m_battery->setCornerRadius((m_theme.cellCornerRadius * uiRadiusScale()));
    // Flat HUD capsule when the battery is separated: no capture.
    m_battery->setBlurEnabled(false);
    m_battery->setOnActivate([this]() {
        if (m_editMode || leaveSplashActive())
            return;
        m_audio.playSfx(Sfx::Activate);
        openQuickSettings();
    });

    m_profileLock = std::make_shared<ProfileLockButton>();
    m_profileLock->setSize(kProfileLockWidth, kProfileLockHeight);
    m_profileLock->setMinWidth(kProfileLockWidth);
    m_profileLock->setMinHeight(kProfileLockHeight);
    m_profileLock->setShrink(0.f);
    m_profileLock->setMarginTop(14.f);
    m_profileLock->setMarginLeft(24.f);
    m_profileLock->setCornerRadius((m_theme.cellCornerRadius * uiRadiusScale()));
    // The HUD row spreads its items evenly; balance the square tile against the
    // battery widget so the clock lands on the screen's centre line.
    m_profileLock->setMarginRight((150.f + 24.f) - (kProfileLockWidth + 24.f));
    m_profileLock->setTheme(uiChromeTheme());
    m_profileLock->setOnActivate([this]() {
        m_audio.playSfx(Sfx::Activate);
        openProfileCarousel();
    });

    // Startup lock needs the user list immediately so the picker can sit in
    // front of Lock instead of flashing HOME.
    loadProfiles(!m_fastReturnRequested || m_startLocked);

    m_titlePill = std::make_shared<TitlePillWidget>();
    m_titlePill->setPosition(0, 630.f);
    m_titlePill->setFont(&m_fontNormal);
    m_titlePill->setPadding(9.f, 22.f, 9.f, 22.f);
    m_titlePill->setBlurEnabled(false);
    // Seed both nudges and visibility before the first title so the capsule
    // never starts centred and jumps.
    applyTitlePillLayout();

    m_infoCard = std::make_shared<HomeInfoCard>();
    m_infoCard->setFont(&m_fontNormal);
    m_infoCard->setSmallFont(&m_fontSmall);
    m_infoCard->setCornerRadius(m_theme.panelCornerRadius * uiRadiusScale());
    m_infoCard->setTag("home_info_card");
    m_infoCard->setAccessibilityHint("Press A to play");
    // The card is large enough to draw the shared three-layer chrome shadow;
    // over animated wallpaper that extra full-width overdraw showed up as
    // stutter. Its rim already separates it from the background.
    m_infoCard->setPanelShadowEnabled(false);
    m_infoCard->setOnActivate([this]() {
        if (!m_infoCard || !m_infoCard->isVisible() || !m_grid)
            return;
        if (m_infoCard->moreSelected()) {
            openInfoCardGameOptions();
            return;
        }
        if (auto* icon = m_grid->focusManager().current();
            icon && icon->tag() == "glossy_icon")
            icon->activate();
    });
    // While the card owns focus, LEFT/RIGHT picks Play or the "..." circle.
    // These actions run before spatial navigation, so the focus stays on the
    // card and A dispatches the highlighted action.
    m_infoCard->addDirectionAction(nxui::FocusDirection::LEFT, [this]() {
        if (m_infoCard)
            m_infoCard->setMoreSelected(false);
    });
    m_infoCard->addDirectionAction(nxui::FocusDirection::RIGHT, [this]() {
        if (m_infoCard)
            m_infoCard->setMoreSelected(true);
    });
    m_infoCard->setVisible(false);
    layoutHomeInfoCard();
    m_infoCardApplied = m_config.showInfoCard;

    m_launchAnim = std::make_shared<LaunchAnimation>();
    m_launchAnim->setFont(&m_fontNormal);
    m_launchAnim->setOnCartridgeClick([this]() {
        m_audio.playSfx(Sfx::CartridgeClick);
    });

    m_folderZoom = std::make_shared<FolderZoom>();
    m_folderZoom->setRect(m_layoutMetrics.contentCanvas());

    m_userSelect = std::make_shared<OverlayDialog>();
    m_userSelect->cursor().setInstantMotion(m_config.cursorMotionMode == 1);
    m_userSelect->setFont(&m_fontNormal);
    m_userSelect->setSmallFont(&m_fontSmall);
    m_userSelect->setTheme(uiChromeTheme());
    m_userSelect->setAccessibilitySpeechPreferences(m_config.accessibilitySpeakHints,
                                                    m_config.accessibilitySpeakPosition);
    m_userSelect->onNavigateSfx([this]() { m_audio.playSfx(Sfx::Navigate); });
    m_userSelect->onActivateSfx([this]() { m_audio.playSfx(Sfx::Activate); });
    m_userSelect->onCloseSfx([this]() { m_audio.playSfx(Sfx::ModalHide); });
    m_userSelect->onAccessibilityAnnouncement([this](const std::string& text) {
        m_accessibility.announce(text);
    });
    m_userSelect->onAccessibilityStructuredAnnouncement([this](const std::string& context,
                                                               const std::string& position,
                                                               const std::string& summary,
                                                               bool forceRepeat,
                                                               bool forceContext) {
        m_accessibility.announceStructuredFocus(context, position, summary, forceRepeat, forceContext);
    });

    m_dialog = std::make_shared<OverlayDialog>();
    m_dialog->cursor().setInstantMotion(m_config.cursorMotionMode == 1);
    m_dialog->setFont(&m_fontNormal);
    m_dialog->setSmallFont(&m_fontSmall);
    m_dialog->setTheme(uiChromeTheme());
    m_dialog->setAccessibilitySpeechPreferences(m_config.accessibilitySpeakHints,
                                                m_config.accessibilitySpeakPosition);
    m_dialog->onNavigateSfx([this]() { m_audio.playSfx(Sfx::Navigate); });
    m_dialog->onActivateSfx([this]() { m_audio.playSfx(Sfx::Activate); });
    m_dialog->onCloseSfx([this]() { m_audio.playSfx(Sfx::ModalHide); });
    m_dialog->onAccessibilityAnnouncement([this](const std::string& text) {
        m_accessibility.announce(text);
    });
    m_dialog->onAccessibilityStructuredAnnouncement([this](const std::string& context,
                                                           const std::string& position,
                                                           const std::string& summary,
                                                           bool forceRepeat,
                                                           bool forceContext) {
        m_accessibility.announceStructuredFocus(context, position, summary, forceRepeat, forceContext);
    });

    m_contextMenu = std::make_shared<ContextMenu>();
    m_contextMenu->setFont(&m_fontNormal);
    m_contextMenu->setSmallFont(&m_fontSmall);
    m_contextMenu->setTheme(uiChromeTheme());
    m_contextMenu->onNavigate([this]() { m_audio.playSfx(Sfx::Navigate); });
    m_contextMenu->onActivate([this]() { m_audio.playSfx(Sfx::Activate); });
    m_contextMenu->onClose([this]() {
        m_audio.playSfx(Sfx::ModalHide);
        if (!(m_dialog && m_dialog->isActive()) &&
            isCurrentFocusableWidget(m_contextMenuReturnFocus)) {
            m_suppressNextNavigateSfx = true;
            focusManager().setFocus(m_contextMenuReturnFocus);
        }
        m_contextMenuReturnFocus = nullptr;
        updateCursor();
    });

    m_progressDialog = std::make_shared<ProgressDialog>();
    m_progressDialog->setFont(&m_fontNormal);
    m_progressDialog->setSmallFont(&m_fontSmall);
    m_progressDialog->setTheme(uiChromeTheme());

    m_lockAuthStore.load(switchu::lockauth::modeFromInt(m_config.lockAuthMode));
    if (m_lockAuthStore.failsafeCleared()) {
        m_config.lockAuthMode = 0;
        m_config.save();
        m_lockAuthStore.acknowledgeFailsafe();
        DebugLog::log("[lockauth] failsafe cleared Sign-in in settings");
    } else if (m_lockAuthStore.isEnabled()) {
        m_config.lockAuthMode = static_cast<int>(m_lockAuthStore.mode());
    } else {
        m_config.lockAuthMode = 0;
    }

    m_lockScreen = std::make_shared<LockScreen>();
    m_lockScreen->setFonts(&m_fontNormal, &m_fontSmall);
    applyLockScreenClockFont();
    m_lockScreen->setTheme(uiChromeTheme());
    m_lockScreen->setClockService(&m_clockService);
    m_lockScreen->setUse12HourClock(m_config.clockUse12Hour);
    m_lockScreen->setTransition(static_cast<LockScreen::Transition>(
        std::clamp(m_config.lockScreenTransition, 0, 3)));
    m_lockScreen->setZoomDir(m_config.lockScreenZoomDir);
    m_lockScreen->setWipeDir(m_config.lockScreenWipeDir);
    m_lockScreen->setAuthGate([this](bool resume) -> bool {
        if (!m_lockAuthStore.isEnabled())
            return true;
        m_lockAuthFlow = LockAuthFlow::Unlock;
        m_lockAuthResumeIntent = resume;
        if (!beginLockAuthOverlayOrPassword(m_lockAuthStore.mode(), resume))
            return true; // no UI available — allow unlock rather than soft-brick
        return false;
    });
    m_lockScreen->setBackdropDrawer([this](nxui::Renderer& ren, float dy, float opacity, float scale) {
        if (m_background)
            m_background->renderShifted(ren, dy, opacity, scale);
    });
    m_lockScreen->setOnUnlocking([this]() {
        // HOME chrome returns under the Lock plane (Dissolve/Zoom fade; Curtain/Wipe cover).
        if (m_bgLayer) m_bgLayer->setVisible(true);
        if (m_contentLayer) m_contentLayer->setVisible(true);
        setAppLayoutMode(m_config.appLayoutMode);
        syncLayoutFlipState();
        // Park the blue ring on the destination tile immediately (teleport).
        // Otherwise Translate mode morphs from the full-screen Lock focusRect.
        beginForcedCursorTeleport();
        m_leaveCaptureLockCursor = true;
        if (m_cursor)
            m_cursor->setVisible(false);
        restoreFocusAfterLock();
        snapCursorToFocus();
    });
    m_lockScreen->setOnEnterSettled([this]() {
        // Enter finished — tuck HOME chrome away; live wallpaper stays on bgLayer.
        if (m_contentLayer)
            m_contentLayer->setVisible(false);
        if (m_cursor)
            m_cursor->setVisible(false);
    });
    // Parental (PlayGuard): Unlock → HOME is always allowed (browse only).
    // Resume / launch still require the stock PIN via pctlauth.
    m_lockScreen->setOnUnlocked([this]() {
        if (m_parentalLockActive) {
            DebugLog::log("[pctl] Unlock → HOME (play still gated until PIN on resume/launch)");
#ifdef SWITCHU_MENU
            switchu::menu::smi_cmd::parentalDismissLock();
#endif
        }
        m_parentalLockActive = false;
        finishExitLockView(false);
    });
    m_lockScreen->setOnResume([this]() {
        if (m_parentalLockActive) {
            requestParentalUnlock(switchu::smi::ParentalAuthMode::Resume);
            return;
        }
        finishExitLockView(true);
    });

    app().renderer().setBoxWireframeEnabled(m_showWireframe);

    wireFocusCallback();
    m_grid->onPageSwitched([this]() {
        if (m_editMode && m_editTargetIndex >= 0) {
            const int perPage = std::max(1, m_grid->iconsPerPage());
            const int local = m_editTargetIndex % perPage;
            m_editTargetIndex = m_grid->currentPage() * perPage + local;
            if (m_editTargetIndex >= m_model.count())
                m_editTargetIndex = std::max(0, m_model.count() - 1);
            if (m_editGhostIcon)
                m_editGhostTargetRect = m_grid->gridSpanRect(
                    m_editTargetIndex,
                    m_editGhostIcon->gridSpanColumns(),
                    m_editGhostIcon->gridSpanRows());
        }
        // Stream icon textures for the new page / focused single-row tile.
        int page = 0, pageSize = 1;
        if (m_appLayoutMode == AppLayoutMode::DynamicLine) {
            page = std::max(0, m_grid->focusedGlobalIndex());
            pageSize = 1;
        } else {
            page = m_grid->currentPage();
            pageSize = std::max(1, m_grid->iconsPerPage());
        }
        m_iconStreamer.onPageChanged(page, pageSize, app().gpu(), app().renderer(),
                                     m_grid->allIcons());
        auto* target = m_grid->focusManager().current();
        if (target)
            focusManager().setFocus(target);
        updateCursor();
    });

    // Prefer the leave-frame session from the last title launch/resume so the
    // live UI matches the splash. System applets do not rewrite that cache.
    // LockScreen wake must not restore HOME leave session under the Lock cover.
    bool restoredLeaveSession = false;
#ifdef SWITCHU_MENU
    if (m_leaveSession.valid && !m_startLocked) {
        restoreLeaveSession();
        restoredLeaveSession = true;
    } else if (m_launcher.suspendedTitleId() != 0) {
        int initialPage = 0;
        int suspendedIndex = findTitleIndex(m_launcher.suspendedTitleId());
        if (suspendedIndex >= 0 && m_grid->iconsPerPage() > 0)
            initialPage = suspendedIndex / m_grid->iconsPerPage();
        if (initialPage > 0)
            m_grid->setPage(initialPage);
    }
#endif

    // After focus/page restore: poster frames + budgeted folder peeks (±4).
    if (m_grid) {
        const auto posterSyncStarted = std::chrono::steady_clock::now();
        syncSingleRowPosterPresentation(false);
        if (preferHomePosters()) {
            m_deferBackdropPreloadSec = 2.0f;
            // Under splash, keep full streamer radius so neighbours warm while
            // covered; soft-land arms at handoff. No-splash return arms here.
            if (m_fastReturnRequested && !leaveSplashActive()) {
                m_returnPreloadPaceSec = 4.0f;
                m_iconStreamer.startSoftLanding(2.0f, 2, 1.75f, 3);
                if (m_steamGridDbBackdrop)
                    m_steamGridDbBackdrop->setPreloadMinInterval(0.45f);
            }
        }
        // Fast-return without a leave-splash hold still needs the fill armed.
        if (m_armFolderCoverFillAfterSplash && !leaveSplashActive()) {
            m_armFolderCoverFillAfterSplash = false;
            m_pendingFolderCoverFill = false;
            m_folderCoverFillDelayFrames = 0;
            m_pendingFolderCoverNext = 0;
            m_pendingFolderCoverSkipRadius = -1;
            warmFolderCompositesEarly();
        }
        DebugLog::log("[init] single-row poster sync in %ldms focus=%d peeksOwned=%u pendingFill=%d armAfterSplash=%d",
                      static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now() - posterSyncStarted).count()),
                      m_grid->focusedGlobalIndex(),
                      static_cast<unsigned>(m_folderPeekCache.size()),
                      m_pendingFolderCoverFill ? 1 : 0,
                      m_armFolderCoverFillAfterSplash ? 1 : 0);
    }

    const bool fastReturn = m_fastReturnRequested;
    if (fastReturn) {
        // Application updates once before presenting its first frame. Two ticks
        // keep sidebar uploads off the pre-first-frame critical path.
        m_deferredInitialAssetFrames = 2;
        DebugLog::log("[init] return path: deferring initial icon/sidebar uploads");
    } else if (m_grid) {
        // Load textures for the initial visible page.
        int page = 0, pageSize = 1;
        if (m_appLayoutMode == AppLayoutMode::DynamicLine) {
            page = std::max(0, m_grid->focusedGlobalIndex());
            pageSize = 1;
        } else {
            page = m_grid->currentPage();
            pageSize = std::max(1, m_grid->iconsPerPage());
        }
        m_iconStreamer.onPageChanged(page, pageSize, app().gpu(), app().renderer(),
                                     m_grid->allIcons());
    }

    if (fastReturn) {
        for (auto& icon : m_grid->allIcons())
            icon->forceVisible();
        // Placeholders cover progressively loaded artwork, so do not keep an
        // already usable HOME scene hidden behind the old opaque fade.
        m_returnFadeTimer = 0.f;
    } else if (m_appLayoutMode == AppLayoutMode::DynamicLine) {
        // Single-row boot: skip appear-from-zero so the outline ring and
        // centred tile are readable on first paint.
        for (auto& icon : m_grid->allIcons())
            icon->forceVisible();
    } else {
        // The first visible page can animate again: the black-screen issue was
        // caused by a blocking GPU icon-upload wait, not by the appear tween.
        m_grid->startAppearAnimation();
    }
    if (m_tutorialStartupFade) {
        m_tutorialStartupFadeTimer = kTutorialStartupFadeDur;
        const std::uint64_t freq = armGetSystemTickFreq();
        m_tutorialStartupFadeDeadlineTick =
            armGetSystemTick() + static_cast<std::uint64_t>(
                kTutorialStartupFadeDur * static_cast<float>(freq));
    } else {
        m_tutorialStartupFadeDeadlineTick = 0;
    }

    SidebarManager::Actions sidebarActions;
#ifdef SWITCHU_MENU
    sidebarActions.onAlbum = [this]() {
        scheduleLeaveCapture([this]() { m_launcher.launchAlbum(); });
    };
    sidebarActions.onMiiEditor = [this]() {
        scheduleLeaveCapture([this]() { m_launcher.launchMiiEditor(); });
    };
    // Sidebar Controllers = Change Grip/Order (stock shortcut). Wired Comm stays
    // under Settings → Controllers (#215).
    sidebarActions.onControllers = [this]() {
        scheduleLeaveCapture([this]() { m_launcher.launchControllerPairing(); });
    };
#else
    sidebarActions.onAlbum       = [this]() { m_audio.playSfx(Sfx::Activate); };
    sidebarActions.onMiiEditor   = [this]() { m_audio.playSfx(Sfx::Activate); };
    sidebarActions.onControllers = [this]() { m_audio.playSfx(Sfx::Activate); };
#endif
    sidebarActions.onSettings = [this]() {
        m_audio.playSfx(Sfx::ModalShow);
        if (m_settings) {
            beginHomeLayoutHold();
            m_navigator.navigate(switchu::navigation::Route::Settings);
            refreshLockProfilesState();
            if (m_themeShop && m_themeShop->isActive())
                m_themeShop->hide();
            m_settings->setHomeLayoutState(m_config.homeLayout);
            m_settings->setGridLayoutState(m_config.gridColumns, m_config.gridRows);
            m_settings->setWiiUGridState(m_config.wiiuGridColumns, m_config.wiiuGridRows);
            m_settings->rebuildCurrentTab();
            m_settings->show();
            focusManager().setFocus(m_settings.get());
        }
    };
    sidebarActions.onAllApps = [this]() { openAllApps(); };
    sidebarActions.onDiscord = [this]() { openDiscordPanel(); };
    sidebarActions.onYouTubeMusic = [this]() { openYouTubeMusic(); };
    sidebarActions.onSleep = [this]() {
        if (!m_dialog) return;
        auto& i18n = nxui::I18n::instance();
        m_audio.playSfx(Sfx::ModalShow);
        m_dialogReturnFocus = focusManager().current();
        std::vector<OverlayDialog::ButtonDef> buttons;
        if (m_config.lockScreenEnabled) {
            buttons.push_back({i18n.tr("power.lock", "Lock"), [this]() {
                m_audio.playSfx(Sfx::ConfirmPositive);
                requestLockEntry(false);
            }, true});
        }
        buttons.push_back({i18n.tr("power.sleep", "Sleep"), [this]() {
#ifdef SWITCHU_MENU
            m_audio.playSfx(Sfx::ConfirmPositive);
            m_launcher.enterSleep();
#else
            m_audio.playSfx(Sfx::ConfirmPositive);
            app().requestExit();
#endif
        }, true});
        buttons.push_back({i18n.tr("power.reboot", "Reboot"), [this]() {
#ifdef SWITCHU_MENU
            m_audio.playSfx(Sfx::ConfirmPositive);
            m_launcher.reboot();
#else
            m_audio.playSfx(Sfx::ConfirmPositive);
            app().requestExit();
#endif
        }, true});
        buttons.push_back({i18n.tr("power.off", "Off"), [this]() {
#ifdef SWITCHU_MENU
            m_audio.playSfx(Sfx::ConfirmPositive);
            m_launcher.shutdown();
#else
            m_audio.playSfx(Sfx::ConfirmPositive);
            app().requestExit();
#endif
        }, true});
        m_dialog->show(
            i18n.tr("power.title", "Power"),
            i18n.tr("power.choose_action", "Choose a power action."),
            std::move(buttons),
            0,
            {}
        );
        focusManager().setFocus(m_dialog.get());
    };
    sidebarActions.onMiiverse = [this]() {
        m_audio.playSfx(Sfx::ModalShow);
        if (!m_themeShop) return;
        // Theme Shop is memory-heavy: while FT is capturing, drop browse
        // caches first so the Applet pool stays above FT's tight stop margin
        // (avoids donor teardown freezes mid-stream).
        if (m_frameTapStatus.viewerConnected())
            reclaimForFrameTapLaunch("theme-shop");
        m_navigator.navigate(switchu::navigation::Route::ThemeShop);
        if (m_settings && m_settings->isActive())
            m_settings->hide();
        refreshThemeShopState();
        m_themeShop->setCanvasSize(m_layoutMetrics.logicalW(), m_layoutMetrics.logicalH());
        m_themeShop->show();
        focusManager().setFocus(m_themeShop.get());
    };

    m_sidebar.build(app().gpu(), app().renderer(), SD_ASSETS, sidebarActions);
    m_sidebar.setLabelFont(&m_fontSmall);
    if (auto search = m_sidebar.searchBar()) {
        search->setFont(&m_fontSmall);
        search->setPlaceholder(nxui::I18n::instance().tr(
            "home.search_games", "Search games"));
        search->setOnActivate([this]() { beginGameSearch(); });
        search->addAction(static_cast<uint64_t>(nxui::Button::X), [this]() {
            if (m_gameSearchQuery.empty())
                beginGameSearch();
            else
                clearGameSearch();
        });
        search->addAction(static_cast<uint64_t>(nxui::Button::B), [this]() {
            if (!m_gameSearchQuery.empty())
                clearGameSearch();
        });
    }
    applySidebarPresentation();
    configureDynamicLineNavigation();
    if (!fastReturn)
        reloadSidebarIcons();
    applyGameShortcuts();
    // Apply the saved per-pack tint / contrast follow to the freshly built
    // sidebar so a boot never shows chrome-tinted icons unless asked for.
    syncColourIconContrast();

    wireGlobalActions();
    applyTheme();

    auto& root = rootBox();
    root.clearChildren();

    m_bgLayer = std::make_shared<nxui::Box>();
    m_bgLayer->setRect(m_layoutMetrics.contentCanvas());
    m_bgLayer->setTag("bgLayer");
    m_bgLayer->setWireframeEnabled(false);
    m_bgLayer->addChild(m_background);
    m_steamGridDbBackdrop = std::make_shared<SteamGridDbBackdrop>(
        app().gpu(), app().renderer(), &m_threadPool);
    m_steamGridDbBackdrop->setShowHero(m_config.steamGridDbShowHeroes);
    m_steamGridDbBackdrop->setEnabled(m_config.steamGridDbEnabled);
    m_steamGridDbBackdrop->setLayoutMode(m_appLayoutMode);
    applyHeroBackdropResolution();
    applyHeroBackdropBlur();
    m_steamGridDbBackdrop->setDrift(m_config.backgroundDrift,
                                    m_config.backgroundDriftSpeed);
    syncSteamGridDbLogoArea();

    m_contentLayer = std::make_shared<nxui::Box>();
    m_contentLayer->setRect(m_layoutMetrics.contentCanvas());
    m_contentLayer->setTag("contentLayer");
    m_contentLayer->setWireframeEnabled(false);

    m_folderBackdrop = std::make_shared<FolderBackdrop>();
    m_folderBackdrop->setRect(m_layoutMetrics.contentCanvas());
    m_folderBackdrop->setVisible(false);

    m_folderHeader = std::make_shared<nxui::GlassPanel>();
    m_folderHeader->setRect({410.f, 78.f, 460.f, 58.f});
    m_folderHeader->setCornerRadius(22.f);
    // Flat header plate: no liquid glass, but the themed base colour and the
    // panel's own rim stay, so the highlight sits on the surface.
    m_folderHeader->setBlurEnabled(false);
    m_folderHeader->setVisible(false);
    m_folderHeaderLabel = std::make_shared<nxui::Label>("");
    // nxui child rectangles are screen-space; using {18, 6} placed this
    // label outside its bubble in the upper-left corner.
    m_folderHeaderLabel->setRect({428.f, 84.f, 424.f, 46.f});
    m_folderHeaderLabel->setFont(&m_fontNormal);
    m_folderHeaderLabel->setScale(0.66f);
    m_folderHeaderLabel->setMultiline(true);
    m_folderHeaderLabel->setLineSpacing(1.0f);
    m_folderHeaderLabel->setHAlign(nxui::Label::HAlign::Center);
    m_folderHeaderLabel->setVAlign(nxui::Label::VAlign::Center);
    m_folderHeader->addChild(m_folderHeaderLabel);

    m_topHud = std::make_shared<nxui::Box>(nxui::Axis::ROW);
    m_topHud->setRect(m_layoutMetrics.topHud());
    m_topHud->setTag("topHud");
    m_topHud->setWireframeEnabled(false);
    m_topHud->setJustifyContent(nxui::JustifyContent::SPACE_BETWEEN);
    m_topHud->setAlignItems(nxui::AlignItems::FLEX_START);
    m_topHud->addChild(m_profileLock);
    m_topHud->addChild(m_clock);
    m_topHud->addChild(m_battery);
    m_topHud->layout();
    placeLayoutFlipButton();
    // Seed the saved profile / battery size before the first frame.
    applyHudScale();
    applyClockLayout();
    // Flip/battery are visible only after HUD layout — rewire the full strip.
    configureDynamicLineNavigation();

    m_leftSidebar = std::make_shared<nxui::Box>(nxui::Axis::COLUMN);
    m_leftSidebar->setTag("leftSidebar");
    m_leftSidebar->setWireframeEnabled(false);
    for (auto& btn : m_sidebar.allLeftButtons())
        m_leftSidebar->addChild(btn);

    m_rightSidebar = std::make_shared<nxui::Box>(nxui::Axis::COLUMN);
    m_rightSidebar->setTag("rightSidebar");
    m_rightSidebar->setWireframeEnabled(false);
    for (auto& btn : m_sidebar.allRightButtons())
        m_rightSidebar->addChild(btn);

    m_contentLayer->addChild(m_folderBackdrop);
    // Keep live SteamGridDB artwork above the folder's frozen transition
    // snapshot, while still placing it behind every interactive HOME widget.
    m_contentLayer->addChild(m_steamGridDbBackdrop);
    m_contentLayer->addChild(m_folderZoom);
    m_contentLayer->addChild(m_grid);
    m_contentLayer->addChild(m_folderHeader);
    // Added before the sidebar boxes so the plate renders underneath the
    // buttons it backs.
    if (auto plate = m_sidebar.stripPlate())
        m_contentLayer->addChild(plate);
    if (auto search = m_sidebar.searchBar())
        m_contentLayer->addChild(search);
    m_contentLayer->addChild(m_leftSidebar);
    m_contentLayer->addChild(m_rightSidebar);
    // Pinned-game sockets live outside the two column boxes and are added AFTER
    // the strip plate: they sit inside that band, so being added before it left
    // the plate's glass washing over the tile and the icon read as a shadow.
    for (auto& pin : m_sidebar.pinButtons())
        m_contentLayer->addChild(pin);
    m_contentLayer->addChild(m_topHud);
    // Sibling of topHud (not nested) so clock layout stays unchanged and the
    // flip control remains independently focusable / tappable.
    if (m_layoutFlip)
        m_contentLayer->addChild(m_layoutFlip);
    if (m_orientationBtn)
        m_contentLayer->addChild(m_orientationBtn);
    m_contentLayer->addChild(m_titlePill);
    if (m_infoCard)
        m_contentLayer->addChild(m_infoCard);

    m_switchHomeChrome = std::make_shared<SwitchHomeChrome>();
    m_switchHomeChrome->setFont(&m_fontNormal);
    m_switchHomeChrome->setSmallFont(&m_fontSmall);
    m_switchHomeChrome->setRect(m_layoutMetrics.contentCanvas());
    m_switchHomeChrome->setVisible(false);
    m_contentLayer->addChild(m_switchHomeChrome);

    m_overlayLayer = std::make_shared<nxui::Box>();
    m_overlayLayer->setRect({0, 0, 1280, 720});
    m_overlayLayer->setTag("overlayLayer");
    m_overlayLayer->setWireframeEnabled(false);
    m_overlayLayer->addChild(m_cursor);
    m_overlayLayer->addChild(m_userSelect);

    createSettings();
    // Only build the optional clients when their enable switch is on. A
    // disabled client has no screen, no timer and no background work.
    if (m_config.discordEnabled) ensureDiscordPanel();
    if (m_config.ytMusicEnabled) ensureYouTubeMusicScreen();
    m_songToast = std::make_shared<SongToast>();
    m_songToast->setFont(&m_fontNormal);
    m_songToast->setSmallFont(&m_fontSmall);
    if (m_overlayLayer) m_overlayLayer->addChild(m_songToast);
    createThemeShop();
    // All Apps sits under the per-game sheet in the overlay layer, so opening
    // game options from its grid still puts the options on top.
    createAllAppsScreen();
    createGameOptions();
    m_steamGridDbPicker = std::make_shared<SteamGridDbPickerScreen>(
        app().gpu(), app().renderer(), m_threadPool);
    m_steamGridDbPicker->setFont(&m_fontNormal);
    m_steamGridDbPicker->setSmallFont(&m_fontSmall);
    m_steamGridDbPicker->setTheme(uiChromeTheme());
    m_steamGridDbPicker->setCanvasSize(m_layoutMetrics.logicalW(), m_layoutMetrics.logicalH());
    m_steamGridDbPicker->onClosed([this]() {
        if (m_gameOptions && m_gameOptions->isActive())
            focusManager().setFocus(m_gameOptions.get());
        else if (m_folderOptions && m_folderOptions->isActive())
            focusManager().setFocus(m_folderOptions.get());
        else if (m_settings && m_settings->isActive())
            focusManager().setFocus(m_settings.get());
    });
    m_heroCustomize = std::make_shared<HeroCustomizeScreen>(
        app().gpu(), app().renderer());
    m_heroCustomize->setFont(&m_fontNormal);
    m_heroCustomize->setSmallFont(&m_fontSmall);
    m_heroCustomize->setTheme(uiChromeTheme());
    m_heroCustomize->setCanvasSize(m_layoutMetrics.logicalW(), m_layoutMetrics.logicalH());
    m_heroCustomize->onClosed([this]() {
        if (m_gameOptions && m_gameOptions->isActive())
            focusManager().setFocus(m_gameOptions.get());
        else if (m_folderOptions && m_folderOptions->isActive())
            focusManager().setFocus(m_folderOptions.get());
    });
    m_heroCustomize->onSaved([this](std::uint64_t titleId) {
        if (m_steamGridDbBackdrop)
            m_steamGridDbBackdrop->invalidateArtworkCaches();
        showFocusedSteamGridDbArtwork(true);
        if (m_gameOptions && m_gameOptions->isActive()
            && m_gameOptionsTitleId == titleId) {
            std::error_code ec;
            const bool hasHero = std::filesystem::exists(
                SteamGridDbManager::heroPath(titleId), ec);
            ec.clear();
            const bool hasLogo = std::filesystem::exists(
                SteamGridDbManager::logoPath(titleId), ec);
            m_gameOptions->refreshArtworkPresence(
                hasHero, hasLogo, SteamGridDbManager::hasIcon(titleId),
                SteamGridDbManager::hasPoster(titleId),
                SteamGridDbManager::hasGridWide(titleId),
                SteamGridDbManager::hasHeroPresentation(titleId),
                SteamGridDbManager::hasGridSquare(titleId));
            m_gameOptions->requestToast(nxui::I18n::instance().tr(
                "game.steamgriddb.hero_saved", "Hero crop saved."));
        } else if (m_folderOptions && m_folderOptions->isActive()
                   && isFolderTitleId(titleId)
                   && folderIdFromTitleId(titleId) == m_folderOptionsId) {
            if (const auto* folder = m_folderStore.find(m_folderOptionsId)) {
                FolderOptionsScreen::FolderInfo info;
                info.id = folder->id;
                info.name = folder->name;
                info.itemCount = static_cast<int>(folder->titleCount());
                info.colorIndex = folder->colorIndex;
                info.sizeIndex = folder->sizeIndex;
                info.styleIndex = m_config.folderStyle;
                info.defaultViewIndex = std::clamp(m_config.folderDefaultView, 0, 2);
                info.showCover = m_config.folderShowCover;
                const auto tile = gameGridSize(titleId, AppLayoutMode::Grid);
                if (tile.columns == 2 && tile.rows == 1) info.tileSizeIndex = 1;
                else if (tile.columns == 4 && tile.rows == 2) info.tileSizeIndex = 2;
                else if (tile.columns == 2 && tile.rows == 2) info.tileSizeIndex = 3;
                else if (tile.columns == 2 && tile.rows == 3) info.tileSizeIndex = 4;
                else info.tileSizeIndex = 0;
                info.hasCustomIcon = SteamGridDbManager::hasIcon(titleId);
                info.hasCustomSquareCover = SteamGridDbManager::hasGridSquare(titleId);
                info.hasCustomPoster = SteamGridDbManager::hasPoster(titleId);
                info.hasCustomPosterWide = SteamGridDbManager::hasGridWide(titleId);
                {
                    std::error_code ec;
                    info.hasCustomLogo = std::filesystem::exists(
                        SteamGridDbManager::logoPath(titleId), ec);
                    ec.clear();
                    info.hasCustomHero = std::filesystem::exists(
                        SteamGridDbManager::heroPath(titleId), ec);
                }
                info.hasHeroPresentation =
                    SteamGridDbManager::hasHeroPresentation(titleId);
                info.overrideTitleHeroes =
                    folder->overrideTitleHeroes && info.hasCustomHero;
                const auto coverId = resolveFolderCoverTitleId(
                    *folder, preferHomePosters());
                info.cover = folderCoverTexture(coverId, preferHomePosters());
                m_folderOptions->setFolder(info);
            }
            m_folderOptions->requestToast(nxui::I18n::instance().tr(
                "game.steamgriddb.hero_saved", "Hero crop saved."));
        }
    });
    if (m_overlayLayer)
        m_overlayLayer->addChild(m_heroCustomize);
    m_steamGridDbPicker->onSearch([this]() { editSteamGridDbPickerQuery(); });
    m_steamGridDbPicker->onShapeCycle([this]() {
        // 0 = any shape, 1 = 16:9, 3 = both, 2 = 4:3. The artwork filter lives
        // beside the search it shapes instead of in Settings; Y cycles it.
        int& aspect = m_config.steamGridDbAspect;
        aspect = aspect == 0 ? 1 : aspect == 1 ? 3 : aspect == 3 ? 2 : 0;
        m_config.save();
        const char* label = aspect == 0 ? "all shapes"
                          : aspect == 1 ? "16:9 only"
                          : aspect == 3 ? "16:9 + 4:3"
                          : "4:3 only";
        if (!m_steamGridDbPicker)
            return;
        m_steamGridDbPicker->setMessage(
            std::string("Filter: ") + label + " - reloading...", true);
        // Re-run the current query with the new shape. Only relabelling left the
        // grid showing the previous search, so switching to 4:3 looked like it
        // had searched and found nothing.
        const auto kind = m_steamGridDbPicker->artworkKind();
        const auto mappedKind = kind == SteamGridDbManager::ArtworkKind::Logo
            ? GameOptionsScreen::ArtworkKind::Logo
            : kind == SteamGridDbManager::ArtworkKind::Icon
                ? GameOptionsScreen::ArtworkKind::Icon
                : kind == SteamGridDbManager::ArtworkKind::Poster
                    ? GameOptionsScreen::ArtworkKind::Poster
                    : kind == SteamGridDbManager::ArtworkKind::GridWide
                        ? GameOptionsScreen::ArtworkKind::PosterWide
                        : GameOptionsScreen::ArtworkKind::Hero;
        const std::uint64_t titleId = m_steamGridDbPicker->titleId();
        const std::string query = m_steamGridDbPicker->query();
        const std::string title = m_steamGridDbPicker->title();
        if (titleId != 0)
            openSteamGridDbPickerForTitle(titleId, title, mappedKind, query);
    });
    m_steamGridDbPicker->onApply(
        [this](const SteamGridDbManager::BrowseResult& browse,
               const SteamGridDbManager::Candidate& candidate) {
            applySteamGridDbCandidate(browse, candidate);
        });
    m_steamGridDbPicker->onPickGame(
        [this](const SteamGridDbManager::BrowseResult& browse,
               const SteamGridDbManager::GameMatch& match) {
            if (browse.titleId == 0 || match.id <= 0) return;
            if (m_steamGridDbApplyFuture.valid() || m_steamGridDb.running())
                return;
            if (m_overlayLayer && m_steamGridDbPicker) {
                m_overlayLayer->removeChild(m_steamGridDbPicker.get());
                m_overlayLayer->addChild(m_steamGridDbPicker);
            }
            // Prefer the picker's durable search string over a possibly-empty
            // browse.query after list/artwork transitions.
            const std::string query = !m_steamGridDbPicker->query().empty()
                ? m_steamGridDbPicker->query()
                : (!browse.query.empty() ? browse.query : browse.title);
            m_steamGridDbPicker->showLoading(browse.titleId, browse.title, query,
                                             browse.kind, true);
            m_steamGridDbPicker->setMessage("Loading artwork for " + match.name + "...",
                                            true);
            focusManager().setFocus(m_steamGridDbPicker.get());
            ++m_steamGridDbBrowseGeneration;
            m_steamGridDbBrowseFutureGeneration = m_steamGridDbBrowseGeneration;
            if (m_steamGridDbBrowseFuture.valid())
                m_steamGridDbRetiredBrowses.push_back(std::move(m_steamGridDbBrowseFuture));
            m_steamGridDbBrowseFuture = std::async(std::launch::async,
                [apiKey = m_config.steamGridDbApiKey, browse, match, query,
                 aspect = m_config.steamGridDbAspect]() {
                    return SteamGridDbManager::browseGame(
                        apiKey, browse.titleId, browse.title, query,
                        browse.kind, match.id, match.name,
                        static_cast<SteamGridDbManager::ArtworkAspect>(aspect));
                });
        });
    m_wallpaperPicker = std::make_shared<WallpaperPickerScreen>(
        app().gpu(), app().renderer(), m_threadPool);
    m_wallpaperPicker->setFont(&m_fontNormal);
    m_wallpaperPicker->setSmallFont(&m_fontSmall);
    m_wallpaperPicker->setTheme(uiChromeTheme());
    m_wallpaperPicker->onClosed([this]() {
        if (m_settings && m_settings->isActive())
            focusManager().setFocus(m_settings.get());
    });
    m_wallpaperPicker->onApply([this](const std::string& path) {
        m_config.wallpaperPath = path;
        requestConfigSave();
        reloadAnimatedWallpaper();
        if (!m_settings)
            return;
        m_settings->setWallpaperState(m_config.wallpaperPath,
                                      m_config.wallpaperAnimated,
                                      m_config.wallpaperFps);
        auto& i18n = nxui::I18n::instance();
        if (path.empty()) {
            m_settings->requestToast(i18n.tr(
                "settings.appearance.wallpaper_none",
                "No wallpaper selected - using the theme image."));
        } else {
            m_settings->requestToast(i18n.tr(
                "settings.appearance.wallpaper_applied", "Wallpaper: ")
                + std::filesystem::path(path).filename().string());
        }
    });
    m_localImagePicker = std::make_shared<LocalImagePickerScreen>(
        app().gpu(), app().renderer(), m_threadPool);
    m_localImagePicker->setFont(&m_fontNormal);
    m_localImagePicker->setSmallFont(&m_fontSmall);
    m_localImagePicker->setTheme(uiChromeTheme());
    m_localImagePicker->setCanvasSize(m_layoutMetrics.logicalW(), m_layoutMetrics.logicalH());
    m_localImagePicker->onClosed([this]() {
        if (m_gameOptions && m_gameOptions->isActive())
            focusManager().setFocus(m_gameOptions.get());
    });
    m_localImagePicker->onApply([this](std::uint64_t titleId, const std::string& path) {
        applyLocalIconFile(titleId, path);
    });
    // Pickers are added after folder/game options so they paint above them; show
    // path also re-parents it to the top of the overlay stack.
    createFolderOptions();
    m_overlayLayer->addChild(m_steamGridDbPicker);
    m_overlayLayer->addChild(m_wallpaperPicker);
    m_overlayLayer->addChild(m_localImagePicker);
    createControllerTest();

    m_lockAuthOverlay = std::make_shared<switchu::lockauth::LockAuthOverlay>();
    m_lockAuthOverlay->setFonts(&m_fontNormal, &m_fontSmall);
    m_lockAuthOverlay->setTheme(uiChromeTheme());
    m_lockAuthOverlay->setCanvasSize(m_layoutMetrics.logicalW(), m_layoutMetrics.logicalH());
    m_lockAuthOverlay->setStore(&m_lockAuthStore);
    m_lockAuthOverlay->setOnSfx([this](bool ok) {
        m_audio.playSfx(ok ? Sfx::Activate : Sfx::ModalShow);
    });
    m_lockAuthOverlay->setOnDone([this](auto action) {
        handleLockAuthDone(action);
    });

    m_overlayLayer->addChild(m_contextMenu);
    m_overlayLayer->addChild(m_dialog);
    m_overlayLayer->addChild(m_progressDialog);
    m_overlayLayer->addChild(m_lockScreen);
    m_overlayLayer->addChild(m_lockAuthOverlay);
    m_overlayLayer->addChild(m_launchAnim);

    root.addChild(m_bgLayer);
    root.addChild(m_contentLayer);
    root.addChild(m_overlayLayer);

#ifdef SWITCHU_MENU
    // Folder leave-restore must run after HUD/header/sidebars exist so
    // requestOpenFolder can capture the frosted root backdrop correctly.
    if (m_leaveRestoreFolderId != 0) {
        const std::uint32_t folderId = m_leaveRestoreFolderId;
        const std::uint64_t focusId = m_leaveRestoreFolderFocus;
        m_leaveRestoreFolderId = 0;
        m_leaveRestoreFolderFocus = 0;
        requestOpenFolder(folderId, focusId);
        DebugLog::log("[leave] folder restore capture armed id=%u", folderId);
    }

    // Prefer suspended → leave-restored title → last opened → first tile.
    // Always re-pin after the HUD/nav wire so chrome strip setup cannot leave
    // D-pad on a spatial orphan.
    {
        std::uint64_t pin = 0;
#ifdef SWITCHU_MENU
        pin = m_launcher.suspendedTitleId();
#endif
        if (pin == 0 && restoredLeaveSession && m_grid) {
            if (auto* cur = m_grid->focusManager().current();
                cur && cur->tag() == "glossy_icon")
                pin = static_cast<GlossyIcon*>(cur)->titleId();
        }
        ensureHomeTitleFocus(pin);
    }
#else
    ensureHomeTitleFocus(0);
#endif
    if (m_appLayoutMode == AppLayoutMode::DynamicLine && m_grid) {
        for (auto& icon : m_grid->allIcons()) {
            if (icon)
                icon->forceVisible();
        }
    }
    applyHomeOrientationState(false);
    updateCursor();
    {
        std::uint64_t focusedTid = 0;
        if (auto* cur = focusManager().current();
            cur && cur->tag() == "glossy_icon")
            focusedTid = static_cast<GlossyIcon*>(cur)->titleId();
        DebugLog::log("[focus] boot focus ready layout=%d cur=%s gridIdx=%d tid=%016lX",
                      static_cast<int>(m_appLayoutMode),
                      focusManager().current()
                          ? focusManager().current()->tag().c_str() : "<none>",
                      m_grid ? m_grid->focusedGlobalIndex() : -1,
                      static_cast<unsigned long>(focusedTid));
    }
    showFocusedSteamGridDbArtwork();

    if (m_layoutDirty)
        saveMenuLayout();
}

std::string WiiUMenuApp::resolveSoundPresetId(const std::string& preset) const {
    std::string effectivePreset = preset;
    if (!isPackageSoundPreset(effectivePreset) && effectivePreset != kBuiltInSoundPreset) {
        DebugLog::log("[audio] preset '%s' blocked, using '%s' instead",
                      effectivePreset.c_str(),
                      kBuiltInSoundPreset);
        return kBuiltInSoundPreset;
    }

    if (!isPackageSoundPreset(effectivePreset))
        return effectivePreset;

    if (!resolveThemeSoundBase(installedThemePathFromPackagePreset(effectivePreset)).empty()) {
        DebugLog::log("[audio] package preset '%s' resolved from install directory", effectivePreset.c_str());
        return effectivePreset;
    }

    for (const auto& themePreset : m_allPresets) {
        if (themePreset.source != ThemePresetSource::InstalledPackage || themePreset.installPath.empty())
            continue;
        if (themePreset.id != effectivePreset && themePreset.soundPreset != effectivePreset)
            continue;
        return effectivePreset;
    }

    DebugLog::log("[audio] package preset '%s' unavailable, using '%s' instead",
                  effectivePreset.c_str(),
                  kBuiltInSoundPreset);
    return kBuiltInSoundPreset;
}

void WiiUMenuApp::loadSoundPreset(const std::string& preset) {
    std::string effectivePreset = preset;
    const bool useBuiltInBase = (effectivePreset == kBuiltInSoundPreset);
    const std::string builtInBase = std::string(SD_ASSETS) + "/sounds/" + kBuiltInSoundPreset;

    std::string base;
    if (!useBuiltInBase) {
        base = resolveThemeSoundBase(installedThemePathFromPackagePreset(effectivePreset));

        for (const auto& themePreset : m_allPresets) {
            if (!base.empty())
                break;
            if (themePreset.source != ThemePresetSource::InstalledPackage || themePreset.installPath.empty())
                continue;
            if (themePreset.id != effectivePreset && themePreset.soundPreset != effectivePreset)
                continue;

            base = resolveThemeSoundBase(themePreset.installPath);
            break;
        }
    }

    if (base.empty()) {
        if (isPackageSoundPreset(effectivePreset)) {
            base = installedThemePathFromPackagePreset(effectivePreset);
        } else {
            base = std::string(SD_ASSETS) + "/sounds/" + effectivePreset;
        }
    }
    DebugLog::log("[audio] Loading preset '%s' from %s", effectivePreset.c_str(), base.c_str());

    const bool hasCustomSfx = directoryExists(base + "/sfx");
    const bool hasCustomMusic = directoryExists(base + "/music");
    const std::string musicBase = hasCustomMusic ? base : builtInBase;
    const std::string preferredSfxBase = (!useBuiltInBase && hasCustomSfx) ? base : std::string();
    auto sfxPath = [&](const char* relativePath) {
        return resolveAudioOverridePath(preferredSfxBase, builtInBase, relativePath);
    };

    if (!useBuiltInBase && !hasCustomSfx) {
        DebugLog::log("[audio] preset '%s' has no custom SFX directory, using '%s' SFX fallback",
                      effectivePreset.c_str(),
                      kBuiltInSoundPreset);
    }
    if (!useBuiltInBase && !hasCustomMusic) {
        DebugLog::log("[audio] preset '%s' has no custom music, using '%s' music fallback",
                      effectivePreset.c_str(),
                      kBuiltInSoundPreset);
    }

    m_audio.loadSfx(Sfx::Navigate,        sfxPath("sfx/navigation.wav"));
    m_audio.loadSfx(Sfx::Activate,        sfxPath("sfx/activation.wav"));
    m_audio.loadSfx(Sfx::PageChange,      sfxPath("sfx/tab_transition.wav"));
    m_audio.loadSfx(Sfx::ModalShow,       sfxPath("sfx/show_modal.wav"));
    m_audio.loadSfx(Sfx::ModalHide,       sfxPath("sfx/hide_modal.wav"));
    m_audio.loadSfx(Sfx::LaunchGame,      sfxPath("sfx/launch_game.wav"));
    m_audio.loadSfx(Sfx::ThemeToggle,     sfxPath("sfx/toggle_on.wav"));
    m_audio.loadSfx(Sfx::ToggleOff,       sfxPath("sfx/toggle_off.wav"));
    m_audio.loadSfx(Sfx::SliderUp,        sfxPath("sfx/slider_up.wav"));
    m_audio.loadSfx(Sfx::SliderDown,      sfxPath("sfx/slider_down.wav"));
    m_audio.loadSfx(Sfx::ConfirmPositive, sfxPath("sfx/confirm.wav"));
    m_audio.loadSfx(Sfx::Volume,          sfxPath("sfx/volume.wav"));
    m_audio.loadSfx(Sfx::CartridgeClick,  sfxPath("sfx/cartridge_click.wav"));

    // Seed the user drop folder so it shows up on the SD even before anyone
    // copies tracks in. Preset music under sounds/<preset>/music still loads.
    ensureUserMusicDirectory();

    const std::string presetMusicDir = musicBase + "/music";
    const auto presetLib = loadMusicLibraryFromDir(m_audio, presetMusicDir);
    if (presetLib.tracks == 0) {
        DebugLog::log("[audio] No music directory for preset '%s' (%s)",
                      effectivePreset.c_str(), presetMusicDir.c_str());
    } else {
        DebugLog::log("[audio] Loaded %zu preset music tracks (%zu albums) from %s",
                      presetLib.tracks, presetLib.albums, presetMusicDir.c_str());
    }

    // Always also scan the official user library. Keep sounds/wiiu/music working
    // for anyone who already dropped files there.
    const auto userLib = loadMusicLibraryFromDir(m_audio, kUserMusicDir);
    if (userLib.tracks > 0) {
        DebugLog::log("[audio] Loaded %zu user music tracks (%zu albums) from %s",
                      userLib.tracks, userLib.albums, kUserMusicDir);
    }

    if (!m_config.musicPlaylistOrder.empty())
        m_audio.applyPlaylistOrder(m_config.musicPlaylistOrder);
    m_audio.setShuffle(m_config.musicShuffle);
    m_audio.setRepeatMode(static_cast<MusicRepeatMode>(
        std::clamp(m_config.musicRepeatMode, 0, 2)));
    DebugLog::log("[audio] Music library total=%zu (preset=%zu user=%zu)",
                  presetLib.tracks + userLib.tracks,
                  presetLib.tracks,
                  userLib.tracks);
}

void WiiUMenuApp::persistMusicPlaybackState(bool updateEnabledFlag) {
    m_config.musicTrackIndex = m_audio.currentIndex();
    m_config.musicTrackKey = m_audio.currentTrackKey();
    m_config.musicPositionSeconds = m_audio.positionSeconds();
    m_config.musicShuffle = m_audio.shuffle();
    m_config.musicRepeatMode = static_cast<int>(m_audio.repeatMode());
    m_config.musicPlaylistOrder = m_audio.playlistOrderKeys();
    if (updateEnabledFlag)
        m_config.musicEnabled = m_audio.isPlaying();
}

void WiiUMenuApp::resumeMenuMusicAfterReturn() {
    m_audio.setMusicFade(1.f);
    m_musicFadeActive = false;
    // Already-playing BGM must not Mix_PlayMusic again — that restarts the
    // decoder and sounds like a skip when HOME only dismisses an overlay.
    if (m_config.musicEnabled && m_audio.trackCount() > 0 && !m_audio.isPlaying())
        m_audio.play();
}

void WiiUMenuApp::recordYouTubeMusicTrack(const std::string& title,
                                          const std::string& artist) {
    if (title.empty()) return;
    if (title == m_config.ytMusicLastTitle &&
        artist == m_config.ytMusicLastArtist)
        return;
    m_config.ytMusicLastTitle = title;
    m_config.ytMusicLastArtist = artist;
    // Coalesced background save: writing the config on the render thread each
    // time a new song started caused a short freeze on every track change.
    requestConfigSave();
    DebugLog::log("[yt-resume] last song '%s' by '%s'", title.c_str(),
                  artist.c_str());
}

void WiiUMenuApp::finishYouTubeMusicResume() {
    m_ytResumeDone = true;
    m_ytResumeArmed = false;
    m_ytResumeBusy = false;
    m_ytResumePlaySent = false;
    // Do not keep a session open just for the resume. The close runs on the
    // Switube worker after the queued commands, so the menu never waits.
    switube_ipc::closeSession();
}

namespace {

std::string boundedIpcText(const char* text, std::size_t size) {
    const char* end = static_cast<const char*>(std::memchr(text, '\0', size));
    return std::string(text, end ? static_cast<std::size_t>(end - text) : size);
}

}  // namespace

void WiiUMenuApp::armSongToastWatch(const std::string& baseline) {
    if (m_songToastWatch) return;
    if (!m_config.ytMusicEnabled) return;
    m_songToastWatch = true;
    m_songToastTrack = baseline;
    if (!m_songToastTrack.empty()) return;
    // No baseline was given: skip the song that is already loaded, so opening
    // the music screen does not replay a toast for the last one.
    SwitubeIpcStatus status{};
    if (switube_status::status(status) &&
        (status.flags & SwitubeStatusFlag_HasTrack) != 0)
        m_songToastTrack = boundedIpcText(status.title, sizeof(status.title));
}

void WiiUMenuApp::tickSongToast(float dt) {
    if (!m_songToast) return;
    if (!m_config.ytMusicEnabled) {
        m_switubeMusicActive = false;
        m_songToastWatch = false;
        return;
    }
    // Read the poller cache only after music played once in this session, so a
    // boot without YouTube Music opens no service session.
    const bool watching = m_songToastWatch || m_switubeMusicActive ||
                          (m_youtubeMusic && m_youtubeMusic->isActive());
    if (!watching) return;
    m_songToastPoll += dt;
    if (m_songToastPoll < 0.4f) return;
    m_songToastPoll = 0.f;
    SwitubeIpcStatus status{};
    if (!switube_status::status(status)) return;
    if ((status.flags & SwitubeStatusFlag_HasTrack) == 0) return;
    const std::string title = boundedIpcText(status.title, sizeof(status.title));
    if (title.empty() || title == m_songToastTrack) return;
    showSongToast(title, boundedIpcText(status.artist, sizeof(status.artist)));
}

void WiiUMenuApp::showSongToast(const std::string& title,
                                const std::string& artist) {
    if (!m_config.ytMusicEnabled) return;
    if (!m_songToast || title.empty() || title == m_songToastTrack) return;
    m_songToastTrack = title;
    m_songToast->show(title, artist,
                      YouTubeMusicScreen::coverPathFor(title, artist));
    // Draw above whichever panel owns the screen, including the music screen.
    if (m_overlayLayer) {
        m_overlayLayer->removeChild(m_songToast.get());
        m_overlayLayer->addChild(m_songToast);
    }
}

void WiiUMenuApp::tickYouTubeMusicResume(float dt) {
    if (m_ytResumeDone) return;
    if (!m_config.ytMusicEnabled) {
        // Nothing was queued for the resume: mark it done without touching the
        // worker, so a disabled feature never starts a thread.
        m_ytResumeDone = true;
        m_ytResumeArmed = false;
        return;
    }
    // Wait for a modal boot screen (lock, profile picker) to close, so the
    // music never starts behind it.
    const bool blocked = m_lockViewActive ||
        (m_lockAuthOverlay && m_lockAuthOverlay->isActive()) ||
        (m_profileCarousel && m_profileCarousel->isActive()) ||
        (m_userSelect && m_userSelect->isActive());
    if (blocked) return;

    if (!m_ytResumeArmed) {
        m_ytResumeDelay += dt;
        if (m_ytResumeDelay < 2.5f) return;
        m_ytResumeDelay = 0.f;
        m_ytResumeArmed = true;
        m_ytResumeElapsed = 0.f;
        m_ytResumeTitle = m_config.ytMusicLastTitle;
        m_ytResumeArtist = m_config.ytMusicLastArtist;
        if (!m_config.ytMusicAutoResume || m_ytResumeTitle.empty() ||
            m_launcher.suspendedTitleId() != 0) {
            DebugLog::log("[yt-resume] skipped (enabled=%d title=%s)",
                          m_config.ytMusicAutoResume ? 1 : 0,
                          m_ytResumeTitle.c_str());
            m_ytResumeDone = true;
            return;
        }
        DebugLog::log("[yt-resume] looking for '%s' in Downloads",
                      m_ytResumeTitle.c_str());
    }

    m_ytResumeElapsed += dt;
    m_ytResumeTimer += dt;
    if (m_ytResumeTimer < 0.5f) return;
    m_ytResumeTimer = 0.f;

    // Ask for the Downloads page once. The call runs on the Switube worker, so
    // a boot-time stall in the sysmodule cannot freeze the menu.
    if (!m_ytResumeBrowseSent) {
        if (!m_ytResumeBusy) {
            m_ytResumeBusy = true;
            switube_ipc::submit([]() { return switubeIpcBrowseHome(); },
                [this](Result rc) {
                    m_ytResumeBusy = false;
                    if (R_SUCCEEDED(rc)) {
                        m_ytResumeBrowseSent = true;
                    } else {
                        DebugLog::log("[yt-resume] browse request failed 0x%08X",
                                      static_cast<unsigned>(rc));
                    }
                });
        }
        if (m_ytResumeElapsed > 12.f) finishYouTubeMusicResume();
        return;
    }

    SwitubeIpcBrowseHeader header{};
    std::vector<SwitubeIpcBrowseItem> items;
    if (switube_status::page(header, items) &&
        header.state == SwitubeBrowseState_Ready &&
        (header.flags & SWITUBE_IPC_BROWSE_FLAG_ONLINE) == 0 && !items.empty()) {
        // Fixed-size IPC text: stop at the terminator or at the field end.
        auto bounded = [](const char* text, std::size_t size) {
            const char* end = static_cast<const char*>(std::memchr(text, '\0', size));
            return std::string(text, end ? static_cast<std::size_t>(end - text) : size);
        };
        int titleOnly = -1;
        int found = -1;
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (items[i].kind != SwitubeBrowseItemKind_Track) continue;
            const std::string name = bounded(items[i].name, sizeof(items[i].name));
            const std::string subtitle = bounded(items[i].subtitle,
                                                 sizeof(items[i].subtitle));
            const bool titleMatch =
                name == m_ytResumeTitle ||
                (m_ytResumeTitle.size() >= 60 && name.rfind(m_ytResumeTitle, 0) == 0) ||
                (name.size() >= 60 && m_ytResumeTitle.rfind(name, 0) == 0);
            if (!titleMatch) continue;
            if (titleOnly < 0) titleOnly = static_cast<int>(i);
            if (m_ytResumeArtist.empty() || subtitle.empty() ||
                subtitle.find(m_ytResumeArtist) != std::string::npos ||
                m_ytResumeArtist.find(subtitle) != std::string::npos) {
                found = static_cast<int>(i);
                break;
            }
        }
        if (found < 0) found = titleOnly;
        if (found >= 0) {
            if (!m_ytResumePlaySent) {
                m_ytResumePlaySent = true;
                // One player at a time: the menu's own music stops.
                if (m_audio.isPlaying()) m_audio.togglePlayPause();
                m_config.musicEnabled = false;
                persistMusicPlaybackState(false);
                requestConfigSave();
                const std::uint64_t generation = header.generation;
                const std::uint32_t index =
                    items[static_cast<std::size_t>(found)].index;
                const std::string title = m_ytResumeTitle;
                switube_ipc::submit([generation, index]() {
                    return switubeIpcBrowsePlay(generation, index);
                }, [this, title](Result rc) {
                    if (R_FAILED(rc)) {
                        DebugLog::log("[yt-resume] play failed 0x%08X",
                                      static_cast<unsigned>(rc));
                        return;
                    }
                    if (!m_config.ytMusicEnabled) return;
                    m_switubeMusicActive = true;
                    armSongToastWatch(title);
                    DebugLog::log("[yt-resume] playing '%s'", title.c_str());
                });
            }
            finishYouTubeMusicResume();
            return;
        }
    }
    if (m_ytResumeElapsed > 12.f) {
        DebugLog::log("[yt-resume] no downloaded match for '%s'",
                      m_ytResumeTitle.c_str());
        finishYouTubeMusicResume();
    }
}


void WiiUMenuApp::changeSoundPreset(const std::string& preset) {
    const std::string effectivePreset = resolveSoundPresetId(preset);
    if (m_presetChangePending && effectivePreset == m_pendingSoundPreset) {
        DebugLog::log("[audio] Preset change skipped; '%s' is already pending",
                      effectivePreset.c_str());
        return;
    }

    if (m_audioStarted && effectivePreset == m_loadedSoundPreset) {
        DebugLog::log("[audio] Preset change skipped; '%s' is already active",
                      effectivePreset.c_str());
        return;
    }

    m_audio.stop();
    m_audio.clearTracks();
    m_audio.clearSfx();

    m_presetChangePending = true;
    m_pendingSoundPreset = effectivePreset;
    m_audioFuture = m_threadPool.submit([this, effectivePreset]() {
        loadSoundPreset(effectivePreset);
    });
}

std::vector<std::string> WiiUMenuApp::scanAvailablePresets() {
    std::vector<std::string> presets;
    std::string soundsDir = std::string(SD_ASSETS) + "/sounds";
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(soundsDir, ec)) {
        if (ec)
            break;

        std::string name = entry.path().filename().string();
        if (name != kBuiltInSoundPreset) continue;

        std::string sub = entry.path().string();
        if (!entry.is_directory(ec)) {
            ec.clear();
            continue;
        }

        std::string sfxSub = sub + "/sfx";
        std::string musicSub = sub + "/music";
        bool hasSfx = directoryExists(sfxSub);
        bool hasMusic = directoryExists(musicSub);
        if (hasSfx || hasMusic)
            presets.push_back(name);
    }
    std::sort(presets.begin(), presets.end());
    return presets;
}

#ifdef SWITCHU_MENU
void WiiUMenuApp::refreshAppList() {
    DebugLog::log("[refresh] starting async app list fetch");

    if (m_editMode)
        exitEditMode();

    if (m_asyncRefreshPending) {
        DebugLog::log("[refresh] already in progress, queueing another pass");
        m_refreshQueued = true;
        return;
    }

    if (m_launchAnim && m_launchAnim->isPlaying()) m_launchAnim->stop();
    restoreHomeContentAfterLaunch();
    if (m_userSelect && m_userSelect->isActive()) m_userSelect->hide();

    m_refreshPrevPage = m_grid ? m_grid->currentPage() : 0;
    m_refreshPrevFocusTitleId = 0;
    if (m_grid) {
        // finalizeRefresh() rebuilds every icon object, so the grid's focus
        // manager falls back to the first slot. Remember what was focused and
        // put it back, otherwise the cursor visibly jumps to slot 1 shortly
        // after boot while the user is already browsing.
        if (auto* focused = m_grid->focusManager().current())
            if (focused->tag() == "glossy_icon")
                m_refreshPrevFocusTitleId =
                    static_cast<GlossyIcon*>(focused)->titleId();
    }
    m_asyncRefreshPending = true;
    m_refreshQueued = false;

    m_appLoader.startAsync(m_threadPool);
}

void WiiUMenuApp::finalizeRefresh() {
    DebugLog::log("[refresh] finalizing (GPU upload)");
    m_asyncRefreshPending = false;

    GridModel refreshedModel;
    IconStreamer refreshedStreamer;
    if (!m_appLoader.finalize(refreshedModel, refreshedStreamer)) {
        DebugLog::log("[refresh] failed; preserving the current grid");
        m_refreshCooldownFrames = 20;
        return;
    }
    DebugLog::log("[refresh] found %d apps", refreshedModel.count());

    if (gridModelsRefreshEquivalent(m_model, refreshedModel)) {
        DebugLog::log("[refresh] unchanged, keeping existing grid");
        m_refreshCooldownFrames = 20;
        if (m_layoutDirty)
            saveMenuLayout();
        return;
    }

    // Keep already-uploaded textures mapped by title. Destroying and
    // rebuilding the complete streamer here forced a GPU idle and made every
    // icon reappear progressively after even a one-title catalogue change.
    // The refreshed compressed bytes were fetched on the worker already; move
    // those in as well so newly added titles do not need a second SD read.
    m_iconStreamer.reconcileCatalog(std::move(refreshedStreamer));

    // Drop focus pointers into icons that applyDisplayModel is about to replace.
    for (const auto& icon : m_grid->allIcons()) {
        focusManager().invalidateWidget(icon.get());
        m_grid->focusManager().invalidateWidget(icon.get());
    }
    m_editBoundIcon = nullptr;
    m_editSourceIcon = nullptr;

    const std::uint64_t focusId = m_refreshPrevFocusTitleId;
    m_refreshPrevFocusTitleId = 0;
    if (m_openFolderId != 0) {
        applyDisplayModel(buildOpenFolderModel(m_openFolderId), focusId, false,
                          {}, true);
        m_refreshCooldownFrames = 20;
        if (m_layoutDirty) saveMenuLayout();
        DebugLog::log("[refresh] folder view restored folder=%u", m_openFolderId);
        return;
    }

    // Layout-aware rebuild (compacts empty pads in single-row).
    applyDisplayModel(buildRootFolderModel(), focusId, false, {}, true);
    if (m_appLayoutMode == AppLayoutMode::Grid && m_refreshPrevPage > 0)
        m_grid->setPage(m_refreshPrevPage);

    int page = 0, pageSize = 1;
    if (m_appLayoutMode == AppLayoutMode::DynamicLine) {
        page = std::max(0, m_grid->focusedGlobalIndex());
        pageSize = 1;
    } else {
        page = m_grid->currentPage();
        pageSize = std::max(1, m_grid->iconsPerPage());
    }
    m_iconStreamer.onPageChanged(page, pageSize, app().gpu(), app().renderer(),
                                 m_grid->allIcons());

    for (auto& icon : m_grid->allIcons())
        icon->forceVisible();
    focusManager().setFocus(m_grid->focusManager().current());

    m_refreshCooldownFrames = 20;
    applyTheme();
    if (m_dockedReflowPending) {
        m_dockedReflowPending = false;
        reflowHomeGrid();
    }
    if (m_layoutDirty)
        saveMenuLayout();
    DebugLog::log("[refresh] done, %d icons page=%d layout=%d",
                  m_model.count(), page, static_cast<int>(m_appLayoutMode));
}

#endif

void WiiUMenuApp::onUpdate(float dt) {
    perf::tick(dt);
    // Wii U HOME never shows the generic menu clock. The Wii U top bar is
    // owned by its own overlay (page dots, arrows, battery) and has no clock.
    if (m_clock && m_homeLayout == HomeLayoutPreset::WiiU && m_clock->isVisible())
        m_clock->setVisible(false);
    m_homeUiTime += std::max(0.f, dt);
    if (m_homeUiTime > 1000.f)
        m_homeUiTime = std::fmod(m_homeUiTime, 1000.f);
    if (m_switchHomeChrome) {
        m_switchHomeChrome->setTimeText(m_clock ? m_clock->timeText() : std::string());
        m_switchHomeChrome->setBattery(m_consoleBatteryPercent, m_consoleBatteryCharging);
    }
    // Lock settings guard: revert the edited row and ask for the current code
    // on the next frame, so the settings list is not rebuilt mid-callback.
    if (m_lockGuardPending) {
        m_lockGuardPending = false;
        refreshLockProfilesState();
        beginLockSettingsVerify(m_pendingLockUid);
    }
    // L3 orientation cycling is owned by the guarded HOME chord in
    // wireGlobalActions(). A second raw handler here fired on the same press,
    // so every tap advanced twice and skipped a mode.
    if (m_systemAsleep) {
        // Console is asleep. Application stopped presenting frames, so the only
        // work left is reading the wake notification: the frame work in
        // onUpdateAwake() kept the console warm for the whole sleep otherwise.
        if (m_sleepHoldSec > 0.f) {
            m_sleepHoldSec -= dt;
            // Still presenting during the hold — keep Lock enter tweens moving
            // so power→sleep can show the chosen transition before frames stop.
            if (m_lockAuthOverlay && m_lockAuthOverlay->isActive())
                m_lockAuthOverlay->update(dt);
            if (m_lockScreen && m_lockScreen->isActive())
                m_lockScreen->update(dt);
            nxui::AnimationManager::instance().update(dt);
            if (m_sleepHoldSec <= 0.f) {
                m_sleepHoldSec = 0.f;
                DebugLog::log("[lock] sleep: hold done, stopping presents");
                app().setSleeping(true);
            }
            return;
        }
        pollSleepNotifications();
        return;
    }

    if (m_lockScreen)
        m_lockScreen->tickRelease(dt);

    onUpdateAwake(dt);
    updateHomePointers(dt);
}

void WiiUMenuApp::enterSystemSleep() {
    if (m_systemAsleep)
        return;
    m_systemAsleep = true;
    DebugLog::log("[power] console sleeping: frames stopped, music paused");

    // Theme Shop preview workers (especially Icons HSL scrubbing) must not keep
    // decoding/uploading across sleep — overnight wake hung after swapchain
    // recreate with Icons detail still open and hundreds of in-flight primes.
    if (m_themeShop)
        m_themeShop->pausePreviewWorkForSleep();

    // Music keeps the mixer feeding the audio path for the whole sleep. The
    // wake path restores exactly what was audible before.
    m_musicWasPlayingBeforeSleep = m_audio.isPlaying();
    if (m_musicWasPlayingBeforeSleep) {
        persistMusicPlaybackState();
        m_audio.pause();
    }

    // Lock view becomes the last surface so wake retains it (native wake time
    // still varies). Daemon waits ~1.5s when lock is enabled — hold long enough
    // for the enter transition (Dissolve ~1.2s) to finish before presents stop.
    if (m_config.lockScreenEnabled) {
        enterLockView(false);
        if (m_lockViewActive) {
            if (m_lockScreen)
                m_lockScreen->refreshNow();
            m_sleepHoldSec = 1.40f;
            DebugLog::log("[lock] sleep: holding Lock view for enter transition (1.4s)");
            return;
        }
    }

    // The Discord gateway's socket and heartbeat would otherwise keep the
    // console busy through sleep. wake() resumes the same session.
    m_discord.sleep();
    // Stop presenting. A loop that keeps submitting frames never lets the
    // console settle into its low-power sleep state.
    app().setSleeping(true);
}

void WiiUMenuApp::leaveSystemSleep() {
    if (!m_systemAsleep)
        return;
    m_systemAsleep = false;
    m_sleepHoldSec = 0.f;
    app().setSleeping(false);
    m_discord.wake();

    // Sleep/wake is not a cold start: keep the user already selected and go
    // straight to their Lock view instead of reopening the account picker.
    if (m_config.lockScreenEnabled)
        enterLockView(true);
    DebugLog::log("[power] wake: lockView=%d picker=%d",
                  m_lockViewActive ? 1 : 0, m_lockProfileSelectActive ? 1 : 0);

    // The vi layer/swapchain goes stale across sleep: PresentQueue::acquireImage
    // would block forever and freeze the menu on the last presented frame.
    // Rebuild the swapchain before presenting again. Underscan / audio / cursor
    // are deferred a few frames — overnight Icons-page wake logged swapchain OK
    // then never reached "console awake" (likely blocked in a follow-up call).
    DebugLog::log("[power] wake: recreating swapchain");
    app().gpu().recreateSwapchain();
    // The shared display handle is stale across sleep; reacquire it so the
    // vsync pacer and the deferred docked underscan use a live display.
    switchu::menu::refreshDisplayVsync();
    // Re-arm the saved pacing target now that the display handle is fresh.
    app().setTargetRefreshRate(m_config.refreshRate);
    DebugLog::log("[power] wake: swapchain done");

    m_wakePostSwapchainFrames = 3;

    // Notifications pushed during sleep were only inspected for the wake
    // message, so re-read the catalogue and realign the screen state.
    m_refreshQueued = true;
    m_deferredRefreshFrames = std::max(m_deferredRefreshFrames, 3);
    DebugLog::log("[power] console awake: presentation resumed");
}

void WiiUMenuApp::requestLockEntry(bool instant, bool chooseProfile) {
    if (!m_lockScreen)
        return;

    if (m_lockViewActive && m_lockScreen->isActive()) {
        enterLockView(instant);
        return;
    }
    if (chooseProfile && m_lockProfileSelectActive && m_profileCarousel &&
        m_profileCarousel->isActive()) {
        focusManager().setFocus(m_profileCarousel.get());
        return;
    }

    if (!m_lockEntryReturnFocus) {
        auto* current = focusManager().current();
        // The normal picker's own tile is not a useful place to land after
        // unlocking; return to the profile button that opened it.
        if (current && current->tag() == "profileCarousel")
            current = m_profileLock ? m_profileLock.get() : nullptr;
        m_lockEntryReturnFocus = current;
    }

    m_lockEntryInstant = instant;
    m_lockAfterProfilePick = false;
    if (chooseProfile)
        m_lockEntryUid.reset();

    if (!chooseProfile) {
        // Everything except a cold start uses the profile already chosen for
        // this session. Manual Lock, sleep and wake must not reopen the picker.
        m_lockEntryPending = false;
        if (m_profileCarousel && m_profileCarousel->isActive()) {
            m_lockAfterProfilePick = true;
            m_lockProfileSelectActive = false;
            m_profileCarousel->hide();
            return;
        }
        enterLockView(instant);
        return;
    }

    // The normal profile picker may already be open. Let it finish fading, then
    // reopen in lock mode instead of changing modes underneath its actions.
    if (m_profileCarousel && m_profileCarousel->isActive()) {
        m_lockEntryPending = true;
        m_profileCarousel->hide();
        return;
    }

    // Show the gate immediately, even before profiles stream in. The empty
    // picker blocks HOME while the deferred account list finishes loading.
    if (!m_profilesComplete) {
        showLockProfileChooser();
        return;
    }

    m_lockEntryPending = false;
    if (!m_profiles.empty()) {
        showLockProfileChooser();
        return;
    }

    // No usable user list: retain the legacy global code rather than leaving
    // the console with no way to unlock.
    enterLockView(instant);
}

void WiiUMenuApp::showLockProfileChooser() {
    if (!m_lockScreen)
        return;
    if (m_profilesComplete && m_profiles.empty()) {
        enterLockView(m_lockEntryInstant);
        return;
    }

    createProfileCarousel();
    if (!m_profileCarousel || m_profileCarousel->isActive())
        return;

    m_lockEntryPending = false;
    m_lockProfileSelectActive = true;
    m_lockAfterProfilePick = false;
    m_profileCarousel->setMode(ProfileCarouselScreen::Mode::LockSelect);
    refreshProfileLockButton();
    m_profileCarousel->show();
    focusManager().setFocus(m_profileCarousel.get());
    if (m_cursor)
        m_cursor->setVisible(false);
    DebugLog::log("[lock] user picker shown profiles=%d",
                  static_cast<int>(m_profiles.size()));
}

void WiiUMenuApp::lockCodeForUidHex(const std::string& uidHex, bool& enabled,
                                    std::string& code) const {
    auto it = uidHex.empty()
        ? m_config.lockPadCodes.end()
        : m_config.lockPadCodes.find(uidHex);
    if (it != m_config.lockPadCodes.end()) {
        enabled = !it->second.empty();
        code = enabled ? it->second : std::string("UDLR");
    } else {
        // Legacy/global fallback for users without an explicit per-user entry.
        enabled = m_config.lockPadCodeEnabled;
        code = m_config.lockPadCode;
    }

    std::string clean;
    for (char c : code) {
        if ((c == 'U' || c == 'D' || c == 'L' || c == 'R') && clean.size() < 4)
            clean.push_back(c);
    }
    while (clean.size() < 4)
        clean.push_back('U');
    code = std::move(clean);
}

void WiiUMenuApp::enterLockView(bool instant) {
    if (!m_lockScreen)
        return;

    // Customize / picker re-add themselves as the last overlay child; dismiss
    // them before Lock so they cannot paint above the lock screen.
    if (m_heroCustomize && m_heroCustomize->isActive())
        m_heroCustomize->hide();
    if (m_steamGridDbPicker && m_steamGridDbPicker->isActive())
        m_steamGridDbPicker->hide();
    if (m_localImagePicker && m_localImagePicker->isActive())
        m_localImagePicker->hide();

    if (m_lockViewActive && m_lockScreen->isActive()) {
        m_lockScreen->rearmInput();
        m_lockScreen->refreshNow();
        if (m_contentLayer)
            m_contentLayer->setVisible(false);
        if (m_bgLayer)
            m_bgLayer->setVisible(true);
        focusManager().setFocus(m_lockScreen.get());
        if (m_cursor)
            m_cursor->setVisible(false);
        return;
    }

    std::string suspendedGame;
    std::vector<std::uint8_t> gameHero;
    std::vector<std::uint8_t> gameIcon;
    int iconW = 0, iconH = 0;
    const auto suspendedId = m_launcher.suspendedTitleId();
    const bool canResume = suspendedId != 0;
    if (canResume) {
        if (const AppEntry* entry = m_model.findByTitleId(suspendedId))
            suspendedGame = entry->title;
        if (m_config.steamGridDbEnabled && m_config.steamGridDbShowHeroes) {
            auto hero = steamgriddb::artwork::decode(
                SteamGridDbManager::heroPath(suspendedId), 1280, 720, true);
            if (hero.width == 1280 && hero.height == 720 && !hero.rgba.empty())
                gameHero = std::move(hero.rgba);
        }
        auto compressed = AppListLoader::loadIconData(suspendedId, false);
        if (!compressed.empty()) {
            auto decoded = IconStreamer::decodeIconData(compressed);
            if (!decoded.rgba.empty() && decoded.w > 0 && decoded.h > 0) {
                gameIcon = std::move(decoded.rgba);
                iconW = decoded.w;
                iconH = decoded.h;
            }
        }
    }
    m_lockScreen->setGameArt(std::move(gameHero));
    m_lockScreen->setGameIcon(std::move(gameIcon), iconW, iconH);
    m_lockScreen->setSuspendedTitle(suspendedGame, canResume);

    if (m_consoleBatteryPercent > 0)
        m_lockScreen->setBatteryStatus(m_consoleBatteryPercent, m_consoleBatteryCharging);
    m_lockScreen->setUse12HourClock(m_config.clockUse12Hour);
    m_lockScreen->setTransition(static_cast<LockScreen::Transition>(
        std::clamp(m_config.lockScreenTransition, 0, 3)));
    m_lockScreen->setZoomDir(m_config.lockScreenZoomDir);
    m_lockScreen->setWipeDir(m_config.lockScreenWipeDir);

    // The passcode is read at every entry so a change in Settings is picked up
    // without rebuilding the lock view. The chosen profile selects the code.
    std::string lockUidHex;
    if (m_lockEntryUid)
        lockUidHex = accountUidToHex(*m_lockEntryUid);
    bool lockCodeEnabled = false;
    std::string lockCode;
    lockCodeForUidHex(lockUidHex, lockCodeEnabled, lockCode);
    m_lockScreen->setPadCode(lockCodeEnabled, lockCode);
    m_lockReturnFocus = m_lockEntryReturnFocus
        ? m_lockEntryReturnFocus : focusManager().current();
    m_lockEntryReturnFocus = nullptr;
    if (m_lockReturnFocus && m_lockReturnFocus->tag() == "profileCarousel")
        m_lockReturnFocus = m_profileLock.get();
    m_lockReturnTitleId = 0;
    if (m_lockReturnFocus && m_lockReturnFocus->tag() == "glossy_icon")
        m_lockReturnTitleId = static_cast<GlossyIcon*>(m_lockReturnFocus)->titleId();
    if (m_lockReturnTitleId == 0 && m_grid) {
        const int idx = m_grid->focusedGlobalIndex();
        const auto& icons = m_grid->allIcons();
        if (idx >= 0 && idx < static_cast<int>(icons.size()) && icons[idx])
            m_lockReturnTitleId = icons[idx]->titleId();
    }
    m_lockViewActive = true;
    if (m_bgLayer)
        m_bgLayer->setVisible(true);
    // Keep HOME under Lock during animated enter so Curtain/Wipe/Dissolve/Zoom
    // can mirror their exit (slide/clip/fade over the real view).
    if (m_contentLayer)
        m_contentLayer->setVisible(!instant && m_lockScreen->keepsHomeDuringEnter());

    m_lockScreen->show(instant);
    focusManager().setFocus(m_lockScreen.get());
    if (m_cursor)
        m_cursor->setVisible(false);
    DebugLog::log("[lock] Lock view shown hero=%d icon=%d resume=%d user=%s code=%d",
                  m_lockScreen->hasHero() ? 1 : 0, iconW > 0 ? 1 : 0,
                  canResume ? 1 : 0,
                  lockUidHex.empty() ? "<default>" : lockUidHex.c_str(),
                  lockCodeEnabled ? 1 : 0);
}

void WiiUMenuApp::refreshLockClockFontEntries() {
    m_lockClockFontEntries = switchu::lockfonts::buildEntries(m_allPresets);
    if (m_themeShop)
        m_themeShop->setLockClockFontEntries(m_lockClockFontEntries);
}

void WiiUMenuApp::applyLockScreenClockFont() {
    if (!m_lockScreen)
        return;
    if (m_lockClockFontEntries.empty())
        m_lockClockFontEntries = switchu::lockfonts::buildEntries(m_allPresets);
    const std::string path = switchu::lockfonts::resolvePath(
        m_config.lockScreenClockFont,
        m_lockClockFontEntries,
        SD_ASSETS,
        m_loadedRegularFontPath.empty()
            ? std::string(SD_ASSETS) + "/fonts/DejaVuSans.ttf"
            : m_loadedRegularFontPath);
    m_lockScreen->setTimeFontSource(&app().gpu(), &app().renderer(), path);
    m_lockScreen->warmTimeFont();
}

void WiiUMenuApp::applyUiFont() {
    if (m_uiFontEntries.empty())
        m_uiFontEntries = switchu::lockfonts::buildEntries(m_allPresets);
    const ThemePreset effective = buildEffectiveThemePreset();
    const std::string themePath =
        resolveThemeAssetPath(effective, effective.fonts.regularPath);
    const std::string path = switchu::lockfonts::resolvePath(
        m_config.uiFontId, m_uiFontEntries, SD_ASSETS, themePath);
    if (path.empty())
        return;

    auto& gpu = app().gpu();
    auto& ren = app().renderer();
    // Font::load retires the old glyph textures through the deferred queue.
    const bool normalLoaded = m_fontNormal.load(gpu, ren, path, 24);
    const bool smallLoaded = m_fontSmall.load(gpu, ren, path, 18);
    if (normalLoaded) {
        m_loadedRegularFontPath = path;
        nxui::shared_fonts::attachFallbacks(m_fontNormal);
    }
    if (smallLoaded) {
        m_loadedSmallFontPath = path;
        nxui::shared_fonts::attachFallbacks(m_fontSmall);
    }
    DebugLog::log("[font] system UI font: %s (%d/%d)", path.c_str(),
                  normalLoaded ? 1 : 0, smallLoaded ? 1 : 0);

    if (m_settings) {
        m_settings->setUiFontEntries(m_uiFontEntries);
        m_settings->setUiFontState(m_config.uiFontId);
        // Row heights were measured with the old face; rebuild on the next
        // frame so the row that triggered the change is not freed under itself.
        m_settings->requestUiFontRefresh();
    }
}

void WiiUMenuApp::restoreFocusAfterLock() {
    if (m_lockReturnTitleId != 0 && focusTitle(m_lockReturnTitleId, true)) {
        if (auto* cur = focusManager().current();
            cur && cur->isFocusable() && isCurrentFocusableWidget(cur))
            return;
    }
    if (isCurrentFocusableWidget(m_lockReturnFocus)) {
        focusManager().setFocus(m_lockReturnFocus);
        if (auto* cur = focusManager().current();
            cur && cur->tag() == "glossy_icon")
            return;
    }
    ensureHomeTitleFocus(m_lockReturnTitleId);
}

void WiiUMenuApp::beginLockSettingsVerify(const std::string& uidHex) {
    if (!m_lockScreen || !m_settings || m_lockViewActive)
        return;

    m_lockVerifySettings = true;
    m_lockEntryUidRestore = m_lockEntryUid;

    // Verify the code of the profile being edited, not the session's profile.
    bool haveAccount = false;
    if (uidHex.size() == 32) {
        AccountUid account{};
        account.uid[0] = std::strtoull(uidHex.substr(0, 16).c_str(), nullptr, 16);
        account.uid[1] = std::strtoull(uidHex.substr(16, 16).c_str(), nullptr, 16);
        if (accountUidIsValid(&account)) {
            m_lockEntryUid = account;
            haveAccount = true;
        }
    }
    if (!haveAccount)
        m_lockEntryUid.reset();

    m_lockEntryReturnFocus = m_settings.get();
    DebugLog::log("[lock] settings guard — verifying code before change (uid=%s)",
                  uidHex.empty() ? "<default>" : uidHex.c_str());
    enterLockView(false);
}

void WiiUMenuApp::applyPendingLockChange() {
    if (!m_pendingLockChange)
        return;

    m_pendingLockChange = false;
    const std::string uid = m_pendingLockUid;
    const bool enabled = m_pendingLockEnabled;
    const std::string code = m_pendingLockCode;
    m_pendingLockUid.clear();
    m_pendingLockCode.clear();

    if (uid.empty()) {
        m_config.lockPadCodeEnabled = enabled;
        m_config.lockPadCode = code;
    } else {
        m_config.lockPadCodes[uid] = enabled ? code : std::string();
    }
    m_config.save();
    m_lockSettingsVerified = true;
    if (enabled && !m_lockEntryUid && uid.size() == 32) {
        AccountUid account{};
        account.uid[0] = std::strtoull(uid.substr(0, 16).c_str(), nullptr, 16);
        account.uid[1] = std::strtoull(uid.substr(16, 16).c_str(), nullptr, 16);
        if (accountUidIsValid(&account))
            m_lockEntryUid = account;
    }
    refreshLockProfilesState();
    DebugLog::log("[lock] settings guard — verified, code change applied (enabled=%d)",
                  enabled ? 1 : 0);
}

void WiiUMenuApp::requestParentalUnlock(switchu::smi::ParentalAuthMode mode,
                                        std::uint64_t titleId,
                                        AccountUid uid) {
#ifdef SWITCHU_MENU
    DebugLog::log("[pctl] requesting parental PIN auth mode=%u tid=%016lX",
                  static_cast<unsigned>(mode), static_cast<unsigned long>(titleId));
    const Result rc = switchu::menu::smi_cmd::parentalAuthenticate(mode, titleId, uid);
    if (R_FAILED(rc)) {
        DebugLog::log("[pctl] ParentalAuthenticate send FAIL: 0x%X", rc);
        return;
    }
    // Daemon closes the menu, runs pctlauth, then MainMenu / resume / launch.
    app().requestExit();
#else
    (void)mode;
    (void)titleId;
    (void)uid;
#endif
}

void WiiUMenuApp::finishExitLockView(bool resumeSuspended) {
    m_lockEntryPending = false;
    m_lockProfileSelectActive = false;
    m_lockAfterProfilePick = false;
    // Keep the chosen user for the rest of this session: sleep/wake and manual
    // Lock reopen directly in Lock instead of showing the account picker.
    m_lockEntryReturnFocus = nullptr;
    m_lockEntryInstant = false;
    const bool returnToSettings = m_lockVerifySettings;
    m_lockVerifySettings = false;
    if (returnToSettings) {
        m_lockEntryUid = m_lockEntryUidRestore;
        m_lockEntryUidRestore.reset();
    }
#ifdef SWITCHU_MENU
    // Resume while play-timer locked still needs PIN. Unlock→HOME does not.
    if (m_parentalLockActive && resumeSuspended) {
        requestParentalUnlock(switchu::smi::ParentalAuthMode::Resume);
        return;
    }
    if (m_parentalLockActive)
        switchu::menu::smi_cmd::parentalDismissLock();
    m_parentalLockActive = false;
    if (resumeSuspended) {
        // Stay on Lock until the title claims the foreground — revealing HOME
        // under a hide() caused a one-frame flash before resume.
        m_startLocked = false;
        m_leaveCaptureLockCursor = false;
        endForcedCursorTeleport();
        m_musicWasPlayingBeforeSleep = false;
        m_wakeMusicResumeFrames = 0;
        m_audio.playSfx(Sfx::Activate);
        DebugLog::log("[lock] Lock view -> resuming suspended title (hold Lock)");
        m_launcher.resumeApplication();
        return;
    }
#endif

    m_lockViewActive = false;
    if (m_lockScreen && m_lockScreen->isActive())
        m_lockScreen->hide();

    if (m_bgLayer)
        m_bgLayer->setVisible(true);
    if (m_contentLayer)
        m_contentLayer->setVisible(true);

    // HOME must come back exactly as it was left. The sidebar is not laid out
    // while the lock overlay owns the view, so the row came back at stock size
    // after a resize followed by a lock. Re-assert the saved presentation
    // before the user sees the menu again.
    applySidebarPresentation();

    m_audio.playSfx(Sfx::Activate);
    beginForcedCursorTeleport();
    m_leaveCaptureLockCursor = true;
    m_lockExitCursorHoldFrames = 3;
    if (returnToSettings) {
        // Come back to Settings, not the grid, once the guard is satisfied.
        m_lockReturnTitleId = 0;
        m_lockReturnFocus = m_settings.get();
    }
    restoreFocusAfterLock();
    snapCursorToFocus();
    if (m_cursor) {
        if (auto* cur = focusManager().current())
            m_cursor->moveTo(cur->focusRect().expanded(4.f), 0.f);
        m_cursor->setVisible(true);
    }
    // Keep forced teleport for a few frames so a follow-up updateCursor cannot
    // Translate from a stale fullscreen/grid rect.
    m_lockReturnFocus = nullptr;
    m_lockReturnTitleId = 0;

    m_startLocked = false;
    if (returnToSettings)
        applyPendingLockChange();
    DebugLog::log("[lock] Lock view -> HOME layout=%d", static_cast<int>(m_appLayoutMode));
}

void WiiUMenuApp::pollSleepNotifications() {
#ifdef SWITCHU_MENU
    AppletStorage notifySt;
    while (R_SUCCEEDED(appletPopInteractiveInData(&notifySt))) {
        switchu::smi::DaemonNotification notif{};
        s64 sz = 0;
        appletStorageGetSize(&notifySt, &sz);
        if (sz >= (s64)sizeof(notif))
            appletStorageRead(&notifySt, 0, &notif, sizeof(notif));
        appletStorageClose(&notifySt);

        if (notif.magic != switchu::smi::kNotifyMagic)
            continue;
        DebugLog::log("[power] sleep-time notify msg=%u", (unsigned)notif.msg);
        if (notif.msg == switchu::smi::MenuMessage::WakeUp)
            leaveSystemSleep();
    }
#endif
}

void WiiUMenuApp::releaseLeaveSplashGpu(const char* reason) {
    if (!m_leaveSplashTex.valid())
        return;
    // Move-assign empty Texture → retireGpuResources (deferred retire, no waitIdle).
    m_leaveSplashTex = nxui::Texture{};
    DebugLog::log("[leave] splash GPU released (%s)", reason ? reason : "-");
    if (m_memInventoryEnabled)
        logMemInventory("after-splash-free");
}

void WiiUMenuApp::logGpuBreakdown(const char* tag) {
    const nxui::GpuDevice& gpu = app().gpu();
    const auto pool = m_iconStreamer.poolInventory();
    const std::size_t heroBytes = m_steamGridDbBackdrop
        ? m_steamGridDbBackdrop->gpuArtworkBytes() : 0;
    const std::size_t wallpaperBytes = m_background ? m_background->gpuBytes() : 0;
    const std::size_t fontAtlasBytes = m_fontNormal.atlasBytes() + m_fontSmall.atlasBytes();
    const std::size_t fontTextBytes = m_fontNormal.cacheBytes() + m_fontSmall.cacheBytes();
    const std::size_t fontBytes = fontAtlasBytes + fontTextBytes;
    const std::size_t used = static_cast<std::size_t>(gpu.imageMemoryUsed());
    const std::size_t known = pool.textureBytes + heroBytes + wallpaperBytes + fontBytes;
    const std::size_t other = used > known ? used - known : 0;
    DebugLog::log(
        "[gpu] %s img=%zuKB/%zuKB avail=%zuKB headroom=%zuKB | "
        "icons=%d/%zuKB posters=%d/%zuKB idleHeld=%d/%zuKB "
        "hero=%zuKB wallpaper=%zuKB fonts=%zuKB(atlas=%zuKB text=%zuKB) "
        "unattributed=%zuKB",
        tag ? tag : "-",
        used / 1024u, static_cast<std::size_t>(gpu.imageMemoryBudget() / 1024u),
        static_cast<std::size_t>(gpu.imageMemoryAvailable() / 1024u),
        static_cast<std::size_t>(gpu.allocationHeadroom() / 1024u),
        pool.icons, pool.iconBytes / 1024u,
        pool.posters, pool.posterBytes / 1024u,
        pool.held, pool.heldBytes / 1024u,
        heroBytes / 1024u, wallpaperBytes / 1024u,
        fontBytes / 1024u, fontAtlasBytes / 1024u, fontTextBytes / 1024u,
        other / 1024u);
}

void WiiUMenuApp::tickMemInventory(float dt) {
    // One unconditional report once the first hero is on screen and the visible
    // tiles have stopped decoding: that is when the backdrop canvas, the
    // icon/poster pool and the fonts are all resident, so it is the split the
    // budget actually carries in normal use. The deadline keeps the line from
    // being skipped when no title has hero art at all.
    if (!m_gpuBreakdownLogged) {
        m_gpuBreakdownWaitSec += dt;
        const bool heroReady = !m_steamGridDbBackdrop
            || m_steamGridDbBackdrop->hasDisplayedHero();
        const bool tilesSettled = m_iconStreamer.poolInventory().pendingDecodes == 0;
        if ((heroReady && tilesSettled) || m_gpuBreakdownWaitSec >= 8.f) {
            m_gpuBreakdownLogged = true;
            logGpuBreakdown(heroReady && tilesSettled ? "hero-ready" : "deadline");
        }
    }
    m_memInventoryRecheckSec += dt;
    if (m_memInventoryRecheckSec >= kMemInventoryFlagRecheckSec) {
        m_memInventoryRecheckSec = 0.f;
        FILE* f = std::fopen(kMemInventoryFlag, "rb");
        const bool on = f != nullptr;
        if (f)
            std::fclose(f);
        if (on != m_memInventoryEnabled) {
            m_memInventoryEnabled = on;
            m_memInventoryAccumSec = 0.f;
            DebugLog::log("[mem] inventory %s (flag %s)",
                          on ? "ON" : "OFF", kMemInventoryFlag);
            if (on)
                logMemInventory("enable");
        }
    }
    if (!m_memInventoryEnabled)
        return;
    m_memInventoryAccumSec += dt;
    if (m_memInventoryAccumSec < kMemInventoryIntervalSec)
        return;
    m_memInventoryAccumSec = 0.f;
    logMemInventory("tick");
}

void WiiUMenuApp::logMemInventory(const char* tag) {
    u64 total = 0, used = 0, freeBytes = 0;
    if (R_SUCCEEDED(svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0)) &&
        R_SUCCEEDED(svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0)) &&
        total > used) {
        freeBytes = total - used;
    }
    const auto pool = m_iconStreamer.poolInventory();
    DebugLog::log(
        "[mem] %s free=%lluKB used=%lluKB/%lluKB img=%llu/%lluKB headroom=%lluKB "
        "streamer=bound:%d freeTex:%d empty:%d pending:%d compressedKB=%llu "
        "peeks=%zu composites=%zu covers=%zu fontN=%zu/%lluKB fontS=%zu/%lluKB "
        "splash=%d layout=%d",
        tag ? tag : "-",
        static_cast<unsigned long long>(freeBytes / 1024ull),
        static_cast<unsigned long long>(used / 1024ull),
        static_cast<unsigned long long>(total / 1024ull),
        static_cast<unsigned long long>(app().gpu().imageMemoryUsed() / 1024ull),
        static_cast<unsigned long long>(app().gpu().imageMemoryBudget() / 1024ull),
        static_cast<unsigned long long>(app().gpu().allocationHeadroom() / 1024ull),
        pool.bound, pool.freeWithTex, pool.freeEmpty, pool.pendingDecodes,
        static_cast<unsigned long long>(pool.compressedBytes / 1024ull),
        m_folderPeekCache.size(),
        m_folderPeekCompositeCache.size(),
        m_folderCoverCache.size(),
        m_fontNormal.cacheEntryCount(),
        static_cast<unsigned long long>(m_fontNormal.cacheBytes() / 1024ull),
        m_fontSmall.cacheEntryCount(),
        static_cast<unsigned long long>(m_fontSmall.cacheBytes() / 1024ull),
        m_leaveSplashTex.valid() ? 1 : 0,
        static_cast<int>(m_appLayoutMode));
    logGpuBreakdown(tag);
}

void WiiUMenuApp::applyFrameTapHeadroom(bool preferHigherTarget) {
#ifdef NXUI_BACKEND_DEKO3D
    u64 total = 0, used = 0, freeBytes = 0;
    if (R_SUCCEEDED(svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0)) &&
        R_SUCCEEDED(svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0)) &&
        total > used) {
        freeBytes = total - used;
    }
    // Never set headroom > free − UI reserve. Soak 2026-10-28: reclaim briefly
    // saw free≈58 MB and set headroom≈57 MB; free then fell to ~16 MB → every
    // clock/menu/icon alloc refused (thousands of GpuDevice refusing lines).
    constexpr u64 kUiReserve = 8ull * 1024ull * 1024ull;
    u64 headroom = preferHigherTarget
        ? nxui::GpuDevice::kFrameTapReclaimAllocationHeadroom
        : nxui::GpuDevice::kDefaultAllocationHeadroom;
    if (freeBytes > kUiReserve + nxui::GpuDevice::kDefaultAllocationHeadroom)
        headroom = std::min(headroom, freeBytes - kUiReserve);
    else
        headroom = nxui::GpuDevice::kDefaultAllocationHeadroom;
    app().gpu().setAllocationHeadroom(headroom);
    m_ftHeadroomRaised = headroom > nxui::GpuDevice::kDefaultAllocationHeadroom;
#else
    (void)preferHigherTarget;
    m_ftHeadroomRaised = false;
#endif
}

void WiiUMenuApp::reclaimForFrameTapLaunch(const char* reason) {
    m_frameTapStatus.probe(0.f, 0.f);
    const bool needHeadroom = reason && std::strcmp(reason, "need-headroom") == 0;
    // NeedHeadroom must run even if the viewer bit briefly drops; resume/launch
    // reclaim still requires an active viewer.
    if (!needHeadroom && !m_frameTapStatus.viewerConnected())
        return;

    // NeedHeadroom: drop streamer GPU (incl. focus) for the donor map. The
    // remount grace below re-arms posters, heroes and folder covers afterward.
    // Launch/resume keep the focus poster so HOME is not blank mid-transition.
    m_iconStreamer.setPageCacheRadiusCap(0);
    m_iconStreamer.cancelShadowPrefetch();
    m_iconStreamer.cancelPending();
    clearFolderCoversForFrameTap();
    releaseLeaveSplashGpu("ft-reclaim");

    if (m_steamGridDbBackdrop) {
        m_steamGridDbBackdrop->setPreloadPaused(true);
        // Heroes alone are ~2×1280×720; invalidateCaches kept MemBlocks alive.
        m_steamGridDbBackdrop->releaseGpuArtwork();
    }

    const int keepApp = (!needHeadroom && m_grid) ? m_grid->focusedGlobalIndex() : -1;
    if (m_grid) {
        for (int i = 0; i < (int)m_grid->allIcons().size(); ++i) {
            if (i == keepApp)
                continue;
            if (auto& icon = m_grid->allIcons()[(size_t)i])
                icon->setTexture(nullptr);
        }
        m_iconStreamer.releaseAllGpuExcept(keepApp);
        if (!needHeadroom && keepApp >= 0 && m_grid->iconsPerPage() > 0) {
            const bool singleRow = m_appLayoutMode == AppLayoutMode::DynamicLine;
            const int page = singleRow ? keepApp : m_grid->currentPage();
            const int pageSize = singleRow ? 1 : std::max(1, m_grid->iconsPerPage());
            m_iconStreamer.onPageChanged(page, pageSize, app().gpu(), app().renderer(),
                                         m_grid->allIcons());
        }
    }

#ifdef NXUI_BACKEND_DEKO3D
    // Trim, do not wipe — clearCache left clock/menus without glyphs until
    // refuse headroom also blocked reloads (soak empty shell).
    m_fontNormal.trimCache(48, 768ull * 1024ull);
    m_fontSmall.trimCache(48, 768ull * 1024ull);
#endif

    m_ftRemountBrowseRestored = false;
    applyFrameTapHeadroom(true);
    DebugLog::log("[ft-headroom] LAUNCH-RECLAIM reason=%s", reason ? reason : "-");
}

void WiiUMenuApp::restoreFrameTapBrowse(const char* reason) {
    if (m_launchAnim && m_launchAnim->isPlaying())
        return;
    // The donor has mapped at this point. Return the refuse floor to normal
    // even while the viewer stays connected so posters, heroes and covers can
    // upload again; a later NeedHeadroom request will raise it again.
    applyFrameTapHeadroom(m_frameTapStatus.needsHeadroom());
    m_iconStreamer.setPageCacheRadiusCap(-1);
    // Soft-land 1→±3 so neighbors drip in instead of a one-frame dump.
    m_iconStreamer.startSoftLanding(0.75f, 1, 1.25f, 3);
    m_iconStreamer.startBurst(1.5f);
    if (m_grid && m_grid->iconsPerPage() > 0) {
        const bool singleRow = m_appLayoutMode == AppLayoutMode::DynamicLine;
        const int page = singleRow
            ? std::max(0, m_grid->focusedGlobalIndex())
            : m_grid->currentPage();
        const int pageSize = singleRow
            ? 1
            : std::max(1, m_grid->iconsPerPage());
        m_iconStreamer.onPageChanged(page, pageSize, app().gpu(), app().renderer(),
                                     m_grid->allIcons());
    }
    // The reclaim cleared folder art; re-arm the normal incremental fill.
    m_pendingFolderCoverFill = true;
    m_pendingFolderCoverNext = 0;
    m_pendingFolderCoverSkipRadius = 4;
    m_folderCoverFillDone.clear();
    m_ftRemountBrowseRestored = true;
    warmFolderCompositesEarly();
    showFocusedSteamGridDbArtwork(true);
    DebugLog::log("[ft-headroom] restore browse (%s)", reason ? reason : "-");
}

void WiiUMenuApp::tickFrameTap(float dt, bool scrolling) {
    // FT asks via file while waiting for binders (cold-boot seed fallback).
    // Opening it on the SD every frame cost the UI thread an SD round trip at
    // 60 Hz: poll it, fast while a cold-boot remount is armed, else once a second.
    m_ftRemountFilePollSec += dt;
    const float remountFilePollSec =
        (m_ftCaptureRemountNeeded && !m_ftCaptureRemountDone) ? 0.1f : 1.0f;
    if (!scrolling && m_ftRemountFilePollSec >= remountFilePollSec) {
        m_ftRemountFilePollSec = 0.f;
        m_ftAsksRemountFile = false;
        if (FILE* f = std::fopen("sdmc:/config/switch-frame-tap/need_capture_remount", "rb")) {
            std::fclose(f);
            m_ftAsksRemountFile = true;
        }
    }
    const bool ftAsksRemount = m_ftAsksRemountFile;
    // Poll faster while FT is asking for headroom, or while a cold-boot
    // capture remount is armed (must beat the viewer→seed race).
    const float pollMs = m_frameTapStatus.needsHeadroom() || m_ftHeadroomHoldActive
        || ftAsksRemount || (m_ftCaptureRemountNeeded && !m_ftCaptureRemountDone)
        ? 100.f : 500.f;
    m_frameTapStatus.probe(dt, pollMs, !scrolling);
    const bool viewer = m_frameTapStatus.viewerConnected();
    // Remount only when FT asks (need_capture_remount) or a viewer connects
    // after a cold-boot arm. Firing on "sftap appeared" alone flashes HOME
    // whenever Frame Tap is installed but the PC viewer is not running.
#ifndef SWITCHU_HOMEBREW
    // Library-applet only: managed-layer remount + __nx_vi_layer_id. Homebrew
    // builds do not declare that symbol (CI) and are not the FT capture host.
    if (!m_ftCaptureRemountDone &&
        (ftAsksRemount || (m_ftCaptureRemountNeeded && viewer))) {
        m_ftCaptureRemountDone = true;
        DebugLog::log("[ft-headroom] remounting display for FT capture mitm (%s)",
                      ftAsksRemount ? "ft-request" : "viewer-connect");
        {
            if (FILE* f = std::fopen("sdmc:/config/SwitchU/ft_capture_remount.txt", "w")) {
                std::fputs(ftAsksRemount ? "fired-ft-request\n" : "fired-viewer\n", f);
                std::fclose(f);
            }
        }
        app().gpu().remountDisplayForCaptureMitm();
        // __nx_win_exit/init also invalidates the display handle used by the
        // vsync pacer; reacquire it before the next presented frame.
        switchu::menu::refreshDisplayVsync();
        std::remove("sdmc:/config/switch-frame-tap/need_capture_remount");
        m_ftAsksRemountFile = false;
        m_wakePostSwapchainFrames = std::max(m_wakePostSwapchainFrames, 2);
    }
#endif

    if (viewer) {
        m_ftViewerGoneSec = 0.f;
    } else {
        m_ftViewerGoneSec += dt;
    }

    if (m_ftHeadroomHoldActive) {
        m_ftHeadroomHoldSec += dt;
        // Keep the refuse floor raised only until browse is restored; after
        // that, keep it at default so posters/heroes/covers can upload.
        applyFrameTapHeadroom(m_ftRemountBrowseRestored
            ? m_frameTapStatus.needsHeadroom()
            : true);
        // Remount grace: once NeedHeadroom clears, soft-land browse back so
        // posters are not empty for the full 30s ACK-only anti-thrash window.
        // Heap-shrink path waits longer so icon refill can't race the donor map.
        if (!m_ftRemountBrowseRestored
            && !m_frameTapStatus.needsHeadroom()
            && m_iconStreamer.pageCacheRadiusCap() == 0) {
            const float grace = switchu::menu::heapShrunkForFrameTap()
                ? kFtDonorMapBrowseGraceSec
                : kFtRemountBrowseGraceSec;
            if (m_ftHeadroomHoldSec >= grace)
                restoreFrameTapBrowse("remount-grace");
        }
        if (m_ftHeadroomHoldSec >= kFtHeadroomHoldSec) {
            m_ftHeadroomHoldActive = false;
            m_ftHeadroomHoldSec = 0.f;
            applyFrameTapHeadroom(m_frameTapStatus.needsHeadroom());
            if (!m_ftRemountBrowseRestored && m_iconStreamer.pageCacheRadiusCap() == 0)
                restoreFrameTapBrowse("hold-expired");
            DebugLog::log("[ft-headroom] headroom hold expired (%.0fs)", kFtHeadroomHoldSec);
        }
    }

    if (m_frameTapStatus.needsHeadroom()) {
        const std::uint32_t needMb = m_frameTapStatus.headroomNeedMb();
        // One hard reclaim per hold window. Re-ACK without destroy/reload so
        // icons do not flash (soak: restore±2 then hard-release 9 every ~0.5s).
        if (!m_ftHeadroomHoldActive) {
            if (frameTapHeadroomCoveredWithoutReclaim(needMb)) {
                m_ftRemountBrowseRestored = true;
            } else {
                reclaimForFrameTapLaunch("need-headroom");
                m_ftRemountBrowseRestored = false;
            }
            m_ftHeadroomHoldActive = true;
            m_ftHeadroomHoldSec = 0.f;
        }
        // Shrink Applet heap once free space exists (viewer/NeedHeadroom only).
        if (!switchu::menu::heapShrunkForFrameTap())
            switchu::menu::tryShrinkHeapForFrameTapAggressive(needMb);
        std::uint32_t freeKb = 0;
#ifdef NXUI_BACKEND_DEKO3D
        u64 total = 0, used = 0;
        if (R_SUCCEEDED(svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0)) &&
            R_SUCCEEDED(svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0)) &&
            total > used) {
            freeKb = static_cast<std::uint32_t>((total - used) / 1024ull);
        }
#endif
        m_frameTapStatus.ackHeadroom(freeKb);
        DebugLog::log("[ft-headroom] ACK-HEADROOM need=%uMB free=%uKB hold=%d headroom=%lluKB heap=%zuKB shrunk=%d",
                      needMb, freeKb, m_ftHeadroomHoldActive ? 1 : 0,
                      static_cast<unsigned long long>(app().gpu().allocationHeadroom() / 1024ull),
                      switchu::menu::currentHeapSizeBytes() / 1024u,
                      switchu::menu::heapShrunkForFrameTap() ? 1 : 0);
    }

    if (viewer && m_iconStreamer.pageCacheRadiusCap() == 0
        && !m_ftRemountBrowseRestored
        && !(m_launchAnim && m_launchAnim->isPlaying())
        && !m_ftHeadroomHoldActive) {
        // Launch/resume reclaim left focus-only outside a NeedHeadroom hold.
        restoreFrameTapBrowse("post-reclaim");
    } else if (!viewer && m_iconStreamer.pageCacheRadiusCap() == 0
               && !m_ftRemountBrowseRestored
               && !(m_launchAnim && m_launchAnim->isPlaying())
               && !m_ftHeadroomHoldActive) {
        restoreFrameTapBrowse("viewer-gone");
    }

    // No viewer and no pending request: drop the reclaim hold and return the
    // process heap / GPU refuse floor to their normal values after the grace
    // period. This is memory cleanup, not a HOME lite mode.
    if (!viewer && !m_frameTapStatus.needsHeadroom()
        && m_ftViewerGoneSec >= kFtViewerGoneResetSec) {
        if (m_ftHeadroomHoldActive) {
            m_ftHeadroomHoldActive = false;
            m_ftHeadroomHoldSec = 0.f;
            m_ftRemountBrowseRestored = false;
        }
        if (m_ftHeadroomRaised || switchu::menu::heapShrunkForFrameTap()) {
            switchu::menu::tryRestoreHeapAfterFrameTap();
            applyFrameTapHeadroom(false);
            m_iconStreamer.setPageCacheRadiusCap(-1);
        }
    }
}

void WiiUMenuApp::onUpdateAwake(float dt) {
    // All Apps becomes fully opaque after its fade-in; the Settings/Theme Shop
    // panel caches HOME in offscreen target 2 on its first frame. Once either
    // owns the whole view, skip submitting the HOME wallpaper and widget tree.
    if (m_lockViewActive) {
        m_fullscreenHomeHidden = false;
    } else {
        const bool hideHome = (m_allAppsScreen && m_allAppsScreen->isOpaque()) ||
            (m_settings && m_settings->isActive() &&
             m_settings->coversFullscreenHome());
        if (hideHome != m_fullscreenHomeHidden) {
            m_fullscreenHomeHidden = hideHome;
            if (m_bgLayer) m_bgLayer->setVisible(!hideHome);
            if (m_contentLayer) m_contentLayer->setVisible(!hideHome);
        }
    }

    if (m_lockExitCursorHoldFrames > 0) {
        --m_lockExitCursorHoldFrames;
        if (m_lockExitCursorHoldFrames == 0) {
            m_leaveCaptureLockCursor = false;
            endForcedCursorTeleport();
        }
    }

    if (m_wakePostSwapchainFrames > 0) {
        const int step = m_wakePostSwapchainFrames;
        --m_wakePostSwapchainFrames;
        if (step == 2) {
            DebugLog::log("[power] wake step: audio");
            if (m_musicWasPlayingBeforeSleep && m_config.musicEnabled)
                m_audio.play();
            m_musicWasPlayingBeforeSleep = false;
        } else if (step == 1) {
            DebugLog::log("[power] wake step: cursor");
            updateCursor();
        }
    }

    // One scroll read for the whole frame: while the row moves, the SD polls and
    // GPU uploads below wait for the next resting frame.
    const bool scrollMotion = scrollMotionActive();
    tickFrameTap(dt, scrollMotion);
    // Deliver finished Switube worker results (music screen, resume, Quick
    // Settings transport) on the main thread once per frame.
    switube_ipc::pump();
    tickYouTubeMusicResume(dt);
    tickSongToast(dt);
    // Plus / Minus arm here (before the grace tick) so solo taps share the same
    // first-frame timing as L/R/Y/ZL/ZR actions armed during dispatchInput.
    if (handleAccessibilityToggleCombo()) {
        m_plusExitPending = false;
        m_plusExitPendingTimer = 0.f;
    }
    if (!app().input().isHeld(nxui::Button::Plus) || !app().input().isHeld(nxui::Button::Minus))
        m_accessibilityToggleComboHeld = false;
#ifdef SWITCHU_MENU
    if (app().input().isDown(nxui::Button::Plus) &&
        !app().input().isDown(nxui::Button::Minus) &&
        m_navigator.route() == switchu::navigation::Route::Home &&
        !m_editMode &&
        !(m_contextMenu && m_contextMenu->isActive()) &&
        !(m_dialog && m_dialog->isActive()) &&
        !(m_quickSettings && m_quickSettings->isActive()) &&
        !(m_textEntry && m_textEntry->isActive()) &&
        !(m_settings && m_settings->isActive()) &&
        !(m_themeShop && m_themeShop->isActive()) &&
        !(m_gameOptions && m_gameOptions->isActive()) &&
        !(m_folderOptions && m_folderOptions->isActive()) &&
        !(m_controllerTest && m_controllerTest->isActive()) &&
        !(m_profileCarousel && m_profileCarousel->isActive()) &&
        !(m_userSelect && m_userSelect->isActive()) &&
        !panelsOwnInput()) {
        auto* current = focusManager().current();
        if (current && current->tag() == "glossy_icon")
            armHomeChordShortcut(HomeChordShortcut::Properties);
    }
#endif
    if (app().input().isDown(nxui::Button::Minus) &&
        !app().input().isDown(nxui::Button::Plus) &&
        !deletePageAvailable() &&
        m_navigator.route() == switchu::navigation::Route::Home &&
        !m_editMode &&
        !(m_contextMenu && m_contextMenu->isActive()) &&
        !(m_dialog && m_dialog->isActive()) &&
        !(m_quickSettings && m_quickSettings->isActive()) &&
        !(m_settings && m_settings->isActive()) &&
        !(m_themeShop && m_themeShop->isActive()) &&
        !(m_gameOptions && m_gameOptions->isActive()) &&
        !(m_folderOptions && m_folderOptions->isActive()) &&
        !(m_controllerTest && m_controllerTest->isActive()) &&
        !(m_profileCarousel && m_profileCarousel->isActive()) &&
        !(m_userSelect && m_userSelect->isActive()) &&
        !panelsOwnInput()) {
        armHomeChordShortcut(HomeChordShortcut::AllApps);
    }
    tickHomeChordShortcutGuards(dt);
    // The inventory recheck opens a flag file on the SD card. One SD round trip
    // costs a whole frame, so keep it off the scroll path: it runs on the next
    // resting frame and the timer keeps accumulating meanwhile.
    if (!scrollMotion)
        tickMemInventory(dt);

    updateLeaveSplashHandoff(dt);
    pollDeferredLeaveCapture();
    pumpDeferredReturnAssets(dt, scrollMotion);
    const float motionDt = m_leaveMotionFrozen ? 0.f : dt;

    // Widget-owned images are intentionally managed before recording the next
    // frame. This is the only safe point to retire Deko textures from pages
    // that have left the screen and to warm the next page.
    if (m_background) {
        m_background->setScrollActive(scrollMotion);
        m_background->setCarouselActive(carouselMotionActive());
    }
    m_iconStreamer.setScrollActive(carouselMotionActive());
    syncWidgetPageAssets();
    // Reading and decoding happens on a worker. Transfer at most one recent
    // widget texture to the GPU per frame so returning HOME remains smooth.
    // While the row is moving, hold those large uploads until it settles; they
    // are staged and resume on the next idle frame without losing the decode.
    if (!scrollMotion) {
        pollRecentWidgetAssets();
        pollGameArtworkAssets();
    }
    syncFolderHeader();
    syncHomeInfoCard();

#ifdef NXUI_BACKEND_DEKO3D
    // Text is cached as GPU textures. Keep a reserved image-memory margin for
    // labels that only appear after opening a screen (notably Settings).
    // Maintenance happens here, before Application starts recording the next
    // frame, so no texture referenced by the current command buffer is evicted.
    {
        auto& gpu = app().gpu();
        constexpr std::uint64_t kTextImageReserve = 4u * 1024u * 1024u;
        const std::size_t textBytesBefore =
            m_fontNormal.cacheBytes() + m_fontSmall.cacheBytes();
        const bool requested = m_fontNormal.maintenanceRequested() ||
                               m_fontSmall.maintenanceRequested();
        const bool memoryPressure = gpu.imageMemoryAvailable() < kTextImageReserve;
        constexpr std::size_t kPressureEntriesPerFont = 32;
        constexpr std::size_t kPressureBytesPerFont = 1u * 1024u * 1024u;
        const bool usefulPressureTrim = memoryPressure &&
            (m_fontNormal.cacheEntryCount() > kPressureEntriesPerFont ||
             m_fontSmall.cacheEntryCount() > kPressureEntriesPerFont ||
             m_fontNormal.cacheBytes() > kPressureBytesPerFont ||
             m_fontSmall.cacheBytes() > kPressureBytesPerFont);
        // Normal trimming retires old glyph textures through the deferred
        // queue, so it does not drain the GPU. Only real memory pressure waits
        // and reclaims slots immediately. Defer all trimming on scroll frames.
        if (!scrollMotion && (requested || usefulPressureTrim)) {
            DebugLog::log(
                "[text-cache] maintenance requested=%d pressure=%d gpu=%llu/%llu text=%zu entries=%zu",
                requested ? 1 : 0, memoryPressure ? 1 : 0,
                static_cast<unsigned long long>(gpu.imageMemoryUsed()),
                static_cast<unsigned long long>(gpu.imageMemoryBudget()),
                textBytesBefore,
                m_fontNormal.cacheEntryCount() + m_fontSmall.cacheEntryCount());
            // If no cached texture remains, merely acknowledge the request.
            // This avoids an idle-wait loop when non-text artwork alone has
            // consumed all available image memory.
            if (memoryPressure && textBytesBefore > 0)
                gpu.waitIdle();
            if (memoryPressure) {
                // A failed allocation means the fixed pressure target was not
                // enough. Halve both caches on each request until enough room
                // exists; a passive pressure trim keeps the normal 32/1 MiB
                // target instead.
                const std::size_t normalEntries = requested
                    ? m_fontNormal.cacheEntryCount() / 2
                    : kPressureEntriesPerFont;
                const std::size_t smallEntries = requested
                    ? m_fontSmall.cacheEntryCount() / 2
                    : kPressureEntriesPerFont;
                const std::size_t normalBytes = requested
                    ? m_fontNormal.cacheBytes() / 2
                    : kPressureBytesPerFont;
                const std::size_t smallBytes = requested
                    ? m_fontSmall.cacheBytes() / 2
                    : kPressureBytesPerFont;
                m_fontNormal.trimCache(
                    std::min(normalEntries, kPressureEntriesPerFont),
                    std::min(normalBytes, kPressureBytesPerFont));
                m_fontSmall.trimCache(
                    std::min(smallEntries, kPressureEntriesPerFont),
                    std::min(smallBytes, kPressureBytesPerFont));
            } else {
                m_fontNormal.trimCache();
                m_fontSmall.trimCache();
            }
            if (memoryPressure && textBytesBefore > 0)
                app().renderer().reclaimReleasedTextureSlotsAfterIdle();
            DebugLog::log(
                "[text-cache] maintenance done gpu=%llu/%llu text=%zu entries=%zu",
                static_cast<unsigned long long>(gpu.imageMemoryUsed()),
                static_cast<unsigned long long>(gpu.imageMemoryBudget()),
                m_fontNormal.cacheBytes() + m_fontSmall.cacheBytes(),
                m_fontNormal.cacheEntryCount() + m_fontSmall.cacheEntryCount());
        }
    }
#endif

    // Idle drip: unbound streamer slots keep MemBlocks for reuse (~25 MiB in
    // soaks). After quiet HOME browsing, retire one per frame — skip splash /
    // morph / soft-land / FT headroom hold (those paths manage GPU explicitly).
    if (m_grid) {
        const int page = preferHomePosters()
            ? std::max(0, m_grid->focusedGlobalIndex())
            : m_grid->currentPage();
        const int focus = m_grid->focusedGlobalIndex();
        // Time spent in Lock, Settings or another fullscreen screen is not
        // quiet HOME browsing. Trimming neighbor icon textures there left the
        // first scroll back decoding tiles again, which caused small hitches.
        const bool screenOwnsHome = m_lockViewActive
            || m_fullscreenHomeHidden
            || (m_launchAnim && m_launchAnim->isPlaying())
            || (m_settings && m_settings->isActive())
            || (m_themeShop && m_themeShop->isActive())
            || (m_allAppsScreen && m_allAppsScreen->isActive())
            || (m_gameOptions && m_gameOptions->isActive())
            || (m_folderOptions && m_folderOptions->isActive())
            || (m_profileCarousel && m_profileCarousel->isActive())
            || (m_autoThemeScreen && m_autoThemeScreen->isActive())
            || (m_controllerTest && m_controllerTest->isActive())
            || (m_quickSettings && m_quickSettings->isActive())
            || (m_textEntry && m_textEntry->isActive())
            || (m_userSelect && m_userSelect->isActive())
            || (m_wallpaperPicker && m_wallpaperPicker->isActive())
            || (m_localImagePicker && m_localImagePicker->isActive())
            || (m_steamGridDbPicker && m_steamGridDbPicker->isActive())
            || (m_heroCustomize && m_heroCustomize->isActive())
            || (m_progressDialog && m_progressDialog->isActive())
            || (m_dialog && m_dialog->isActive())
            || (m_contextMenu && m_contextMenu->isActive());
        if (screenOwnsHome) {
            m_streamerIdleLastPage = page;
            m_streamerIdleLastFocus = focus;
            m_streamerIdleSec = 0.f;
        } else if (page != m_streamerIdleLastPage || focus != m_streamerIdleLastFocus) {
            m_streamerIdleLastPage = page;
            m_streamerIdleLastFocus = focus;
            m_streamerIdleSec = 0.f;
        } else {
            m_streamerIdleSec += dt;
        }
        const bool streamerBusy = m_iconStreamer.softLandingActive()
            || leaveSplashActive()
            || m_ftHeadroomHoldActive
            || (m_grid->isLayoutMorphing())
            || m_layoutTransition.kind != LayoutTransitionKind::Idle
            || screenOwnsHome;
        if (!streamerBusy && !scrollMotion &&
            m_streamerIdleSec >= kStreamerSettleSec) {
            // Quiet browse: give back the art for pages outside the window.
            // Hold a couple of freed slots for one back-step, then drop the
            // rest once the pause is long. Retirement still goes through the
            // one-per-frame drip, so poster-sized textures never turn into a
            // waitIdle burst while the background is animating.
            const bool longIdle = m_streamerIdleSec >= kStreamerIdleReleaseSec;
            m_iconStreamer.requestIdleTrim(longIdle ? 0 : kStreamerIdleHoldSlots);
            m_iconStreamer.releaseUnusedGpuMemoryDrip(1);
        }
    }

    syncSteamGridDb();
    // The per-game hero is a full-screen layer above the WaraWara wallpaper.
    // Once it is up, leave the wallpaper visible underneath for its slight
    // translucency but stop animating/drawing the shapes that cannot be seen.
    if (m_background)
        m_background->setHeroCover(m_steamGridDbBackdrop
            && m_steamGridDbBackdrop->coversWallpaper());

    // Dynamic-line navigation owns a small internal focus manager. Depending
    // on the route transition, its selected icon can change without producing
    // another global focus callback. Synchronise the artwork from that source
    // of truth while HOME is active; showTitle() is a no-op when unchanged.
    // Skip during prefetch — presentationLayoutMode() still guards, but avoid
    // any chance of enabling single-row hero while the grid is on screen.
    if (m_layoutTransition.kind != LayoutTransitionKind::PrefetchThenMorph
        && m_navigator.route() == switchu::navigation::Route::Home
        && !(m_dialog && m_dialog->isActive())
        && !(m_quickSettings && m_quickSettings->isActive())
        && !(m_textEntry && m_textEntry->isActive())
        && !(m_settings && m_settings->isActive())
        && !(m_themeShop && m_themeShop->isActive())
        && !(m_gameOptions && m_gameOptions->isActive())
        && !(m_folderOptions && m_folderOptions->isActive())
        && !(m_userSelect && m_userSelect->isActive())) {
        // Keep the focused hero live through Frame Tap reclaim/refill.
        showFocusedSteamGridDbArtwork();
        // Dynamic-line focus can move without a global focus callback — warm
        // folder peeks from the grid's source of truth the same way.
        if (m_grid && preferHomePosters()
            && presentationLayoutMode() == AppLayoutMode::DynamicLine
            && !leaveSplashActive()) {
            const int focus = m_grid->focusedGlobalIndex();
            if (focus != m_lastFolderPeekWarmFocus
                && focus >= 0 && focus < m_model.count()
                && m_model.at(focus).isFolder()) {
                m_lastFolderPeekWarmFocus = focus;
                warmFolderPeeksAroundFocus(1);
            }
        }
        // Grid multi-cell folders: fill span-matched peeks as focus moves.
        if (m_grid && m_appLayoutMode == AppLayoutMode::Grid
            && !preferSingleRowPosters()
            && !leaveSplashActive()) {
            const int focus = m_grid->focusedGlobalIndex();
            if (focus != m_lastFolderPeekWarmFocus
                && focus >= 0 && focus < m_model.count()
                && m_model.at(focus).isFolder()) {
                m_lastFolderPeekWarmFocus = focus;
                applyFolderCoversToIcons(focus, 2, /*allowColdLoad=*/false);
            }
        }
    }

    // Both of these upload or retire GPU textures. A finished bake landing on a
    // moving frame shows up as one long frame, so they run on the next resting
    // frame instead; the work is incremental and loses nothing by waiting.
    if (!scrollMotion) {
        pumpFolderPeekComposites();
        trimFolderArtCachesDrip();
    }

    if (m_deferBackdropPreloadSec > 0.f)
        m_deferBackdropPreloadSec = std::max(0.f, m_deferBackdropPreloadSec - dt);
    if (m_returnPreloadPaceSec > 0.f) {
        m_returnPreloadPaceSec = std::max(0.f, m_returnPreloadPaceSec - dt);
        if (m_returnPreloadPaceSec <= 0.f && m_steamGridDbBackdrop)
            m_steamGridDbBackdrop->setPreloadMinInterval(0.35f);
    }
    if (m_steamGridDbBackdrop) {
        // Pause neighbour hero warm while the user is navigating; focused art
        // still updates via showTitle above.
        const bool paceWindow = m_returnPreloadPaceSec > 0.f
            || m_deferBackdropPreloadSec > 0.f
            || m_iconStreamer.softLandingActive();
        m_steamGridDbBackdrop->setPreloadPaused(
            m_ftHeadroomHoldActive
            || (paceWindow && app().input().hasUserActivity()));
        // Hero decode finishes async — re-check contrast when art lands/clears.
        updateHeroAwareChrome();
    }

    // Own borrowed folder peeks before IconStreamer overwrites those GPU slots
    // with posters. Prefer spreading decode across the morph; drain any
    // remainder before the post-morph neighbour burst.
    if (m_grid && !m_folderPeekBorrowed.empty()
        && (preferHomePosters() || m_appLayoutMode == AppLayoutMode::Grid)) {
        const bool morphing = m_grid->isLayoutMorphing();
        const int budget = morphing ? 2 : (m_pendingNeighborArtBurst ? 8 : 1);
        if (promoteBorrowedFolderPeeks(budget) > 0) {
            applyFolderCoversToIcons(m_grid->focusedGlobalIndex(), 4);
        }
    }

    if (m_retainLayoutFlipFocus)
        restoreLayoutFlipFocusIfNeeded();

    if (m_pendingNeighborArtBurst && m_grid && !m_grid->isLayoutMorphing()) {
        // Last chance: do not let onPageChanged recycle textures still aliased
        // by folder peek stacks.
        if (!m_folderPeekBorrowed.empty()
            && (preferHomePosters() || m_appLayoutMode == AppLayoutMode::Grid)) {
            if (promoteBorrowedFolderPeeks(16) > 0)
                applyFolderCoversToIcons(m_grid->focusedGlobalIndex(), 4);
        }
        m_pendingNeighborArtBurst = false;
        // Far folder peeks only — nearby warm radius already applied on commit.
        m_pendingFolderCoverFill = true;
        m_pendingFolderCoverNext = 0;
        // Keep whatever skip radius the commit/sync path armed.
        // No startBurst — neighbours often already warmed during the morph.
        int page = 0, pageSize = 1;
        if (m_appLayoutMode == AppLayoutMode::DynamicLine) {
            page = std::max(0, m_grid->focusedGlobalIndex());
            pageSize = 1;
        } else {
            page = m_grid->currentPage();
            pageSize = std::max(1, m_grid->iconsPerPage());
        }
        m_iconStreamer.onPageChanged(page, pageSize, app().gpu(), app().renderer(),
                                     m_grid->allIcons());
    }

    // Composites: disk/async — do not wait on soft-land / hero preload.
    if (m_folderCoverFillDelayFrames > 0
        && !leaveSplashActive()
        && m_deferredInitialAssetFrames <= 0) {
        --m_folderCoverFillDelayFrames;
        if (m_folderCoverFillDelayFrames == 0) {
            m_pendingFolderCoverFill = true;
            m_pendingFolderCoverNext = 0;
            ensureFolderCoverFillDoneSize();
            const int focus = m_grid ? m_grid->focusedGlobalIndex() : -1;
            const int skipRadius = m_pendingFolderCoverSkipRadius;
            if (skipRadius >= 0 && focus >= 0) {
                const int total = m_model.count();
                for (int i = std::max(0, focus - skipRadius);
                     i < std::min(total, focus + skipRadius + 1); ++i) {
                    if (m_model.at(i).isFolder())
                        markFolderCoverFilled(i);
                }
            }
            DebugLog::log("[leave] folder peek fill armed after delay (outward from focus)");
        }
    }

    // One folder/frame from live focus; composites attach via pump when baked.
    if (m_pendingFolderCoverFill && m_grid
        && m_deferredInitialAssetFrames <= 0
        && m_folderCoverFillDelayFrames <= 0
        && !leaveSplashActive()
        // Never cold-load folder art mid-morph: the transition is exactly when
        // frames must stay cheap. The post-morph arm restarts the walk.
        && !m_grid->isLayoutMorphing()) {
        const int focus = m_grid->focusedGlobalIndex();
        const int index = nextFolderCoverFillIndex(focus);
        if (index < 0)
            m_pendingFolderCoverFill = false;
        else
            applyFolderCoversToIcons(index, 0);
    }

    if (m_folderCaptureReady)
        openCapturedFolder();

    // Periodically re-check whether the automatic day/night theme should switch.
    // Cheap: ClockService::refresh() is cached and shared with the clock widget.
    if (m_autoTheme.mode() != switchu::services::AutoThemeMode::Off) {
        pollGeoLocationFetch();
        maybeFetchGeoLocation();
        m_autoThemeCheckTimer += dt;
        if (m_autoThemeCheckTimer >= 30.f) {
            m_autoThemeCheckTimer = 0.f;
            evaluateAutoTheme(false);
        }
    }

    // Page-empty state feeds both the arrows and the hint strip; scan it once.
    m_deletePageAvailableFrame = deletePageAvailable();
    // Build the hint list once per frame for both hint styles. The panel
    // renderer reuses these capsules instead of rebuilding every string.
    syncHintCapsules(dt);

    {
        // YT Music and Discord own the controller while open; ZR must not add
        // a HOME page underneath them.
        const bool overlayOwnsController = panelsOwnInput();
        m_addPageMode = !overlayOwnsController && addPageAvailable();

        {
            const float d = dt / kPageDeleteFade;
            const bool showDelete = m_deletePageAvailableFrame;
            m_deletePageShow = std::clamp(
                m_deletePageShow + (showDelete ? d : -d), 0.f, 1.f);
            if (!showDelete) {
                m_touchDeletePage = false;
                m_deletePageHold = 0.f;
                m_deletePageMinusArmed = false;
            }
        }

        if (m_addPageMode) {
            const bool holding = app().input().isHeld(nxui::Button::ZR)
                              && !m_pageHoldAddLock;
            if (holding) {
                m_addPageHold = std::min(1.f, m_addPageHold + dt / kAddPageHoldDur);
                if (m_addPageHold >= 1.f) {
                    m_addPageHold = 0.f;
                    createPage();
                }
            } else {
                m_addPageHold = std::max(0.f, m_addPageHold - dt / (kAddPageHoldDur * 0.4f));
            }
        } else {
            m_addPageHold = 0.f;
        }

        // Hold Minus (Select) on an empty page to open the delete-page menu —
        // matches the on-screen − control. Short Minus still switches view.
        // While the delete (or any) dialog is open, ignore Minus entirely so a
        // press cannot flip layout under the modal.
        if (m_deletePageAvailableFrame
            && !(m_dialog && m_dialog->isActive())
            && !(m_contextMenu && m_contextMenu->isActive())
            && !panelsOwnInput()) {
            if (app().input().isDown(nxui::Button::Minus)
                && !app().input().isDown(nxui::Button::Plus))
                m_deletePageMinusArmed = true;
            const bool holdingMinus = m_deletePageMinusArmed
                && app().input().isHeld(nxui::Button::Minus)
                && !app().input().isDown(nxui::Button::Plus);
            if (holdingMinus) {
                m_deletePageHold = std::min(1.f, m_deletePageHold + dt / kAddPageHoldDur);
                if (m_deletePageHold >= 1.f) {
                    m_deletePageHold = 0.f;
                    m_deletePageMinusArmed = false;
                    showDeletePageDialog();
                }
            } else {
                if (m_deletePageMinusArmed && app().input().isUp(nxui::Button::Minus)
                    && m_deletePageHold < 0.35f) {
                    // Short tap: same as normal Minus — cycle the HOME layout.
                    toggleAppLayoutMode();
                }
                m_deletePageHold = std::max(0.f,
                    m_deletePageHold - dt / (kAddPageHoldDur * 0.4f));
                if (!app().input().isHeld(nxui::Button::Minus))
                    m_deletePageMinusArmed = false;
            }
        } else {
            m_deletePageHold = 0.f;
            m_deletePageMinusArmed = false;
        }
    }

    const bool sliding = m_grid && m_grid->isTransitioning();
    if (sliding != m_gridSliding) {
        m_gridSliding = sliding;
        if (sliding) {
            if (m_cursor) m_cursor->setVisible(false);
        } else {
            snapCursorToFocus();
        }
    }
#ifdef SWITCHU_DEBUG_UI
    if (m_debugOverlay) {
        m_debugOverlay->setDeltaTime(dt);
    }
#endif

    syncSoftwareDeletion();
    syncUnnamedSoftwareDeletion();

    if (!m_accessibilityReady && m_accessibilityFuture.valid() &&
        m_accessibilityFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            m_accessibilityFuture.get();
            m_accessibilityReady = true;
            DebugLog::log("[init] accessibility background task completed");
        } catch (const std::exception& ex) {
            DebugLog::log("[init] accessibility task failed: %s", ex.what());
        } catch (...) {
            DebugLog::log("[init] accessibility task failed: unknown exception");
        }
    }

    updateLayoutTransition(dt);

    int streamPage = 0;
    int streamPageSize = 1;
    if (m_layoutTransition.kind != LayoutTransitionKind::Idle)
        layoutPrefetchWindow(streamPage, streamPageSize);
    else if (m_grid && m_appLayoutMode == AppLayoutMode::DynamicLine) {
        streamPage = std::max(0, m_grid->focusedGlobalIndex());
        streamPageSize = 1;
    } else if (m_grid) {
        streamPage = m_grid->currentPage();
        streamPageSize = m_grid->iconsPerPage();
    }
    if (m_deferredInitialAssetFrames == 0 && m_grid && m_iconStreamer.needsVisibleLoads(
            streamPage, streamPageSize)
        && m_layoutTransition.kind == LayoutTransitionKind::Idle) {
        m_iconStreamer.onPageChanged(streamPage, streamPageSize,
                                     app().gpu(), app().renderer(),
                                     m_grid->allIcons());
    }

    if (m_deferredProfileListFuture.valid() &&
        m_deferredProfileListFuture.wait_for(std::chrono::seconds(0)) ==
            std::future_status::ready) {
        try {
            m_deferredProfileListFuture.get();
            if (m_deferredProfileList) {
                m_pendingProfileUids = std::move(m_deferredProfileList->uids);
                m_pendingProfileIndex = 0;
                m_deferredProfileFrames = 1;
                DebugLog::log("[profiles] deferred accountListAllUsers rc=0x%X count=%d",
                              m_deferredProfileList->result,
                              static_cast<int>(m_pendingProfileUids.size()));
                if (m_pendingProfileUids.empty())
                    finishProfileLoading();
            }
        } catch (const std::exception& ex) {
            DebugLog::log("[profiles] deferred enumeration failed: %s", ex.what());
            finishProfileLoading();
        } catch (...) {
            DebugLog::log("[profiles] deferred enumeration failed: unknown exception");
            finishProfileLoading();
        }
        m_deferredProfileList.reset();
    }

    tickConfigSave(dt);

    if (m_deferredProfileFrames > 0) {
        --m_deferredProfileFrames;
    } else if (m_pendingProfileIndex < m_pendingProfileUids.size()) {
        const bool visibleIconsBusy = m_grid && m_iconStreamer.needsVisibleLoads(
            streamPage, streamPageSize);
        const bool returnAssetsBusy = m_sidebarDeferredLoad
            || m_sidebarChromeReloadStep > 0;
        if (!visibleIconsBusy && !returnAssetsBusy)
            loadNextProfile();
    }

    if (m_returnFadeTimer > 0.f)
        m_returnFadeTimer = std::max(0.f, m_returnFadeTimer - dt);
    if (m_tutorialStartupFadeTimer > 0.f)
        m_tutorialStartupFadeTimer = std::max(0.f, m_tutorialStartupFadeTimer - dt);
    if (m_tutorialStartupFadeDeadlineTick != 0 &&
        armGetSystemTick() >= m_tutorialStartupFadeDeadlineTick) {
        m_tutorialStartupFadeTimer = 0.f;
        m_tutorialStartupFadeDeadlineTick = 0;
    }

    if (m_launchAnim && m_launchAnim->isPlaying()) { // fade out music while the launch animation is playing
        const float t = m_launchAnim->musicFadeProgress();
        m_audio.setMusicFade(1.f - nxui::Easing::outQuad(t));
        m_musicFadeActive = true;
        if (t >= 0.98f && m_audio.isPlaying()) {
            persistMusicPlaybackState();
            m_audio.pause();
        }
    } else if (m_musicFadeActive) { // cancel fade if the animation was interrupted
        m_musicFadeActive = false;
        m_audio.setMusicFade(1.f);
    }

    if (m_audioStarted)
        m_audio.update(dt);

    // Discord's gateway/store run on worker threads; update() pumps their
    // completed work back onto the main thread and advances the connection.
    m_discord.update();
    if (m_discordTokenEntryPending && m_discordPanel && m_discordPanel->isActive() &&
        !(m_textEntry && m_textEntry->isActive())) {
        m_discordTokenEntryPending = false;
        requestTextEntry(
            nxui::I18n::instance().tr("discord.token_title", "Discord user token"),
            nxui::I18n::instance().tr("discord.token_guide",
                "Paste a normal user session token. OAuth2 and bot tokens are not supported."),
            std::string(), 200, true,
            [this](const std::string& token) { m_discord.signInWithUserToken(token); });
    }

    if (m_quickSettings && m_quickSettings->isActive())
        m_quickSettings->refreshMusicState();

    syncThemePackageTransfer();
    retryPendingBackgroundImage();

    if (m_deferredInitialAssetFrames > 0) {
        --m_deferredInitialAssetFrames;
        if (m_deferredInitialAssetFrames == 0) {
            DebugLog::log("[init] deferred initial icon/sidebar uploads start");
            if (m_deferredStaticTextures) {
                m_deferredStaticTextures = false;
                // Battery glyphs are small and can be visible on the first
                // HOME frame. The big launch-animation console image is held
                // for an idle frame, and the game-card art is already loaded by
                // applyThemeResources during buildGrid.
                loadPointerTextures();
                std::string gameCardPath = std::string(SD_ASSETS) + "/icons/default/gamecard.png";
                if (!m_gameCardTex.valid() &&
                    m_gameCardTex.loadFromFile(app().gpu(), app().renderer(), gameCardPath))
                    m_loadedGameCardPath = gameCardPath;
                switchu::cart::preloadFrontTemplate(app().renderer());
                m_batteryConsoleTex.loadFromFile(app().gpu(), app().renderer(),
                                                 std::string(SD_ASSETS) + "/icons/default/widget_battery_switch.png", 256);
                m_batteryJoyconLeftTex.loadFromFile(app().gpu(), app().renderer(),
                                                    std::string(SD_ASSETS) + "/icons/default/widget_battery_joycon_left.png", 256);
                m_batteryJoyconRightTex.loadFromFile(app().gpu(), app().renderer(),
                                                     std::string(SD_ASSETS) + "/icons/default/widget_battery_joycon_right.png", 256);
                m_batteryProTex.loadFromFile(app().gpu(), app().renderer(),
                                             std::string(SD_ASSETS) + "/icons/default/widget_battery_pro.png", 256);
            }
            if (m_grid) {
                int page = 0, pageSize = 1;
                if (m_appLayoutMode == AppLayoutMode::DynamicLine) {
                    page = std::max(0, m_grid->focusedGlobalIndex());
                    pageSize = 1;
                } else {
                    page = m_grid->currentPage();
                    pageSize = std::max(1, m_grid->iconsPerPage());
                }
                m_iconStreamer.onPageChanged(page, pageSize,
                                             app().gpu(), app().renderer(),
                                             m_grid->allIcons());
            }
            // Sidebar glyphs load one per idle frame from here; the previous
            // single-frame decode/upload burst made the HOME return stutter.
            beginDeferredSidebarReload();
            DebugLog::log("[init] deferred initial icon/sidebar uploads queued");
        }
    }

    // Public HTTPS clock sync once per console boot (quiet; retry until online).
    if (m_config.webClockSyncEnabled && !m_webClockBootSyncStarted) {
        if (leaveSplashActive() || m_deferredInitialAssetFrames > 0) {
            m_webClockBootSyncDelayFrames =
                std::max(m_webClockBootSyncDelayFrames, 90);
        } else if (m_webClockBootSyncDelayFrames > 0) {
            --m_webClockBootSyncDelayFrames;
        } else if (!themeshop::http::isInternetReadyForHttp()) {
            m_webClockBootSyncDelayFrames = 45;
        } else {
            m_webClockBootSyncStarted = true;
            createSettings();
            if (m_settings) {
                m_settings->setWebClockSyncState(true);
                DebugLog::log("[boot] starting public web clock sync");
                m_settings->startWebClockSync(true);
            }
        }
    }
    if (m_settings) {
        m_settings->pollClockSync();
        m_settings->pollClockVerify();
    }

    // Finish music start only after leave-splash + deferred assets. Doing
    // Mix_PlayMusic/seek in the same burst as sidebar/icon GPU uploads was
    // freezing AppletReturn (menu.log stopped right after deferred uploads).
    if (m_audioPlaybackRestorePending
        && m_audioStarted
        && !leaveSplashActive()
        && m_deferredInitialAssetFrames == 0) {
        if (m_audioPlaybackRestoreDelayFrames > 0)
            --m_audioPlaybackRestoreDelayFrames;
        if (m_audioPlaybackRestoreDelayFrames == 0) {
            DebugLog::log("[boot] restoring music playback");
            m_audioPlaybackRestorePending = false;
            if (m_audio.reconcileResumeConfig(m_config.musicTrackIndex,
                                              m_config.musicPositionSeconds,
                                              m_config.musicTrackKey,
                                              m_config.musicPlaylistOrder)) {
                DebugLog::log(
                    "[boot] music resume config reconciled key=%s index=%d pos=%.2f order=%zu",
                    m_config.musicTrackKey.c_str(),
                    m_config.musicTrackIndex,
                    m_config.musicPositionSeconds,
                    m_config.musicPlaylistOrder.size());
                if (!m_config.musicPlaylistOrder.empty())
                    m_audio.applyPlaylistOrder(m_config.musicPlaylistOrder);
                m_config.save();
            }
            DebugLog::log(
                "[boot] music restore target key=%s index=%d pos=%.2f enabled=%d resumePos=%d",
                m_config.musicTrackKey.c_str(),
                m_config.musicTrackIndex,
                m_config.musicPositionSeconds,
                m_config.musicEnabled ? 1 : 0,
                m_config.musicResumePosition ? 1 : 0);
            m_audio.setResumePositionEnabled(m_config.musicResumePosition);
            m_audio.restorePlaybackState(m_config.musicTrackIndex,
                                         m_config.musicPositionSeconds,
                                         m_config.musicEnabled,
                                         m_config.musicTrackKey);
            // Hard seeks run from AudioManager::update after a short warm-up so
            // Mix_SetMusicPosition is not on the splash/GPU-upload frame (deep
            // MP3 seeks have frozen AppletReturn). Unsafe seeks are dropped
            // inside sanitizeResumeSeekUnlocked — resume still picks the track.
            m_audioSeekAfterHoldoff = m_audio.hasDeferredSeek();
            DebugLog::log("[boot] music playback restore returned deferredSeek=%d",
                          m_audio.hasDeferredSeek() ? 1 : 0);
        }
    } else if (m_audioSeekAfterHoldoff
               && !leaveSplashActive()
               && !m_audio.hasDeferredSeek()) {
        DebugLog::log("[boot] deferred music seek settled");
        m_audioSeekAfterHoldoff = false;
    }

    if (m_audioInitPending) {
        if (m_launcher.appHasForeground()) {
            if (!m_audioHeldLogged) {
                m_audioHeldLogged = true;
                DebugLog::log("[audio] held back: an application still has foreground");
            }
        } else {
            m_audioInitPending = false;
            DebugLog::log("[audio] no foreground application; starting audio subsystem");
            m_audioFuture = m_threadPool.submit([this]() {
                m_audio.initialize();
                m_availablePresets = scanAvailablePresets();
                if (!isPackageSoundPreset(m_config.soundPreset) &&
                    m_config.soundPreset != kBuiltInSoundPreset) {
                    DebugLog::log("[audio] preset '%s' is no longer shipped, falling back to '%s'",
                                  m_config.soundPreset.c_str(), kBuiltInSoundPreset);
                    m_config.soundPreset = kBuiltInSoundPreset;
                }
                loadSoundPreset(resolveSoundPresetId(m_config.soundPreset));
            });
        }
    }

    if (!m_audioStarted && m_audioFuture.valid() &&
        m_audioFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        DebugLog::log("[boot] audio future ready — applying volume/playlist (playback delayed)");
        m_audioFuture.get();
        m_audio.setVolume(m_config.musicVolume);
        m_audio.setSfxVolume(m_config.sfxVolume);
        m_audio.setResumePositionEnabled(m_config.musicResumePosition);
        m_audio.setShuffle(m_config.musicShuffle);
        m_audio.setRepeatMode(static_cast<MusicRepeatMode>(
            std::clamp(m_config.musicRepeatMode, 0, 2)));
        if (!m_config.musicPlaylistOrder.empty())
            m_audio.applyPlaylistOrder(m_config.musicPlaylistOrder);
        m_loadedSoundPreset = resolveSoundPresetId(m_config.soundPreset);
        m_audioStarted = true;
        m_audioPlaybackRestorePending = true;
        // Music was never the deferred spike — resume as soon as splash clears.
        m_audioPlaybackRestoreDelayFrames = 0;
        DebugLog::log("[init] Audio ready (deferred); playback restore armed delay=%d",
                      m_audioPlaybackRestoreDelayFrames);
    }

    if (m_presetChangePending && m_audioFuture.valid() &&
        m_audioFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        m_audioFuture.get();
        m_audio.setVolume(m_config.musicVolume);
        m_audio.setSfxVolume(m_config.sfxVolume);
        m_audio.setShuffle(m_config.musicShuffle);
        m_audio.setRepeatMode(static_cast<MusicRepeatMode>(
            std::clamp(m_config.musicRepeatMode, 0, 2)));
        if (!m_config.musicPlaylistOrder.empty())
            m_audio.applyPlaylistOrder(m_config.musicPlaylistOrder);
        // A preset change swaps the whole playlist, so the saved index/position
        // can point past the new tracks. Arm a delayed start — Mix_PlayMusic on
        // the same frame as theme Apply / shop GPU work has soft-locked (BOTW).
        m_audio.restorePlaybackState(0, 0.f, /*playing=*/false);
        m_config.musicTrackIndex = 0;
        m_config.musicPositionSeconds = 0.f;
        m_config.musicTrackKey = m_audio.currentTrackKey();
        m_audioSeekAfterHoldoff = false;
        m_loadedSoundPreset = m_pendingSoundPreset.empty() ? resolveSoundPresetId(m_config.soundPreset)
                                                           : m_pendingSoundPreset;
        m_pendingSoundPreset.clear();
        m_presetChangePending = false;
        if (m_config.musicEnabled && m_audio.trackCount() > 0) {
            m_themeMusicStartPending = true;
            m_themeMusicStartDelayFrames = 8;
            m_themeMusicStartTrackIndex = 0;
        } else {
            m_themeMusicStartPending = false;
        }
        DebugLog::log("[audio] Preset change complete: %s (playArmed=%d)",
                      m_config.soundPreset.c_str(),
                      m_themeMusicStartPending ? 1 : 0);
    }

    if (m_themeMusicMergePending && m_audioFuture.valid() &&
        m_audioFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        m_audioFuture.get();
        m_themeMusicMergePending = false;
        persistMusicPlaybackState(false);
        m_config.save();
        const int startIdx = std::clamp(m_themeMusicMergeFirstIndex,
                                        0,
                                        std::max(0, m_audio.trackCount() - 1));
        if (m_themeMusicMergePlay && m_audio.trackCount() > m_themeMusicMergeFirstIndex) {
            m_themeMusicStartPending = true;
            m_themeMusicStartDelayFrames = 8;
            m_themeMusicStartTrackIndex = startIdx;
            DebugLog::log("[audio] theme music merge complete; play armed index=%d", startIdx);
        } else {
            DebugLog::log("[audio] theme music merge complete; play skipped");
        }
        m_themeMusicMergePlay = false;
    }

    if (m_themeMusicStartPending) {
        if (m_themeMusicStartDelayFrames > 0) {
            --m_themeMusicStartDelayFrames;
        } else {
            m_themeMusicStartPending = false;
            const int idx = std::clamp(m_themeMusicStartTrackIndex,
                                       0,
                                       std::max(0, m_audio.trackCount() - 1));
            if (m_audio.trackCount() > 0) {
                DebugLog::log("[audio] delayed theme music start index=%d", idx);
                m_audio.playTrackAt(idx);
                m_config.musicTrackIndex = idx;
                m_config.musicPositionSeconds = 0.f;
                m_config.musicTrackKey = m_audio.currentTrackKey();
                // Leave musicEnabled alone: this frame only armed the start,
                // and isPlaying() here is still false, which used to persist
                // "music off" and keep HOME silent on every later boot.
                persistMusicPlaybackState(false);
            }
        }
    }

    if (m_settingsNeedRefresh && m_settings) {
        m_settingsNeedRefresh = false;
        m_settings->refreshTranslations();
    }

    if (m_pendingNetConnect) {
        m_pendingNetConnect = false;
        scheduleLeaveCapture([this]() { m_launcher.launchNetConnect(); });
        return;
    }

#ifdef SWITCHU_MENU
    {
        AppletStorage notifySt;
        while (R_SUCCEEDED(appletPopInteractiveInData(&notifySt))) {
            switchu::smi::DaemonNotification notif{};
            s64 sz = 0;
            appletStorageGetSize(&notifySt, &sz);
            if (sz >= (s64)sizeof(notif))
                appletStorageRead(&notifySt, 0, &notif, sizeof(notif));
            appletStorageClose(&notifySt);

            if (notif.magic != switchu::smi::kNotifyMagic) continue;
            DebugLog::log("[notify] msg=%u", (unsigned)notif.msg);

            switch (notif.msg) {
            case switchu::smi::MenuMessage::HomeRequest:
                // Already on the menu — dismiss open folders/overlays. Do not
                // reuse HomeButton: that path re-focuses a title and can reopen
                // the folder (and re-capture a dimmed frosted backdrop).
                m_sysMsg.pushAction(SysAction::HomeDismiss);
                break;
            case switchu::smi::MenuMessage::ApplicationExited:
                m_launcher.setAppRunning(false);
                m_launcher.setAppHasForeground(false);
                m_launcher.setSuspendedTitleId(0);
                // This live-menu path never calls setStartupStatus(), so queue
                // the wallpaper refresh at the notification source.
                m_wallpaperReturnRefreshPending = true;
                m_sysMsg.pushAction(SysAction::HomeButton);
                break;
            case switchu::smi::MenuMessage::ApplicationSuspended:
                m_launcher.setAppRunning(true);
                m_launcher.setAppHasForeground(false);
                m_launcher.setSuspendedTitleId(notif.app_id);
                m_wallpaperReturnRefreshPending = true;
                m_sysMsg.pushAction(SysAction::HomeButton);
                break;
            case switchu::smi::MenuMessage::AppRecordsChanged:
            case switchu::smi::MenuMessage::GameCardMountFailure:
                m_refreshQueued = true;
                // On a fast HOME return the daemon often delivers a coalesced
                // catalogue refresh right away. Keep its grid rebuild off the
                // first interactive frames so returning from a game is smooth.
                m_deferredRefreshFrames = std::max(m_deferredRefreshFrames,
                    (m_launchAssetWarmDelaySec > 0.f || m_launchAssetWarmPending
                     || m_sidebarDeferredLoad || m_sidebarChromeReloadStep > 0)
                        ? 75 : 3);
                break;
            case switchu::smi::MenuMessage::AppViewFlagsUpdate: {
                uint64_t tid = notif.app_id;
                uint32_t flags = notif.payload;
                m_model.updateViewFlags(tid, flags);
                for (auto& icon : m_grid->allIcons()) {
                    if (icon->titleId() == tid) {
                        bool launchable = (flags == 0) ||
                            (flags & switchu::ns::AppViewFlag_CanLaunch);
                        icon->setNotLaunchable(!launchable);
                        icon->setIsGameCard(
                            flags & switchu::ns::AppViewFlag_IsGameCard);
                        break;
                    }
                }
                break;
            }
            case switchu::smi::MenuMessage::BatteryStatusChanged: {
                const uint32_t percent = switchu::smi::batteryPayloadPercentage(notif.payload);
                const bool charging = switchu::smi::batteryPayloadCharging(notif.payload);
                applyConsoleBatteryStatus(static_cast<int>(percent), charging);
                DebugLog::log("[battery] daemon status percent=%u charging=%d",
                              (unsigned)percent,
                              charging ? 1 : 0);
                break;
            }
            case switchu::smi::MenuMessage::OperationModeChanged: {
                // Daemon processed AppletMessage_OperationModeChanged and sent
                // the fresh Console/Handheld value (menu libnx cache is stale).
                const int mode = static_cast<int>(notif.payload);
                DebugLog::log("[display] daemon operation mode -> %d (was %d)",
                              mode, m_lastOperationMode);
                m_lastOperationMode = mode;
                // The daemon is the authoritative mode source; the applet's
                // own cache can stay stale. Drive the docked layout from it
                // too, so the Docked settings and tiles match the TV.
                applyDockedMode(mode == static_cast<int>(AppletOperationMode_Console));
                switchu::menu::applyScreenUnderscan(mode);
                applyHomeOrientationState(false);
                break;
            }
            case switchu::smi::MenuMessage::ShowLock:
                if (m_config.lockScreenEnabled)
                    requestLockEntry(false);
                break;
            case switchu::smi::MenuMessage::ParentalLock:
                m_parentalLockActive = true;
                DebugLog::log("[pctl] ParentalLock notification — showing Lock");
                enterLockView(false);
                break;
            case switchu::smi::MenuMessage::SleepSequence:
                // The daemon announces the sleep while the applet can still
                // react: stop presenting, pause the music and park the frame
                // work before the console stops responding.
                enterSystemSleep();
                break;
            case switchu::smi::MenuMessage::WakeUp:
                leaveSystemSleep();
                m_clockService.invalidate();
                // Time may have jumped across the day/night boundary while
                // asleep; force an immediate re-evaluation on the next check.
                m_autoThemeCheckTimer = 30.f;
                evaluateAutoTheme(true);
                break;
            case switchu::smi::MenuMessage::OperationFailed:
                if (m_dialog) {
                    char message[96]{};
                    std::snprintf(message, sizeof(message),
                                  "%s (0x%08X)",
                                  nxui::I18n::instance().tr(
                                      "error.operation_failed", "Operation failed").c_str(),
                                  notif.payload);
                    m_dialogReturnFocus = focusManager().current();
                    m_dialog->show(
                        nxui::I18n::instance().tr(
                            "error.operation_failed", "Operation failed"),
                        message,
                        {{nxui::I18n::instance().tr("button.ok", "OK"),
                          []() {}, true}},
                        0, {});
                    focusManager().setFocus(m_dialog.get());
                }
                break;
            default:
                break;
            }
        }
    }
    m_sysMsg.pump();
    if (m_refreshCooldownFrames > 0)
        --m_refreshCooldownFrames;
    if (m_deferredRefreshFrames > 0)
        --m_deferredRefreshFrames;
    if (m_refreshQueued && m_deferredRefreshFrames == 0 &&
        !m_asyncRefreshPending && m_refreshCooldownFrames == 0) {
        DebugLog::log("[update] deferred refresh triggered, starting refreshAppList");
        refreshAppList();
    }
    if (m_asyncRefreshPending && m_appLoader.isReady()) {
        finalizeRefresh();
    }
#endif

    // Pinned sockets can be bound before the daemon writes their icon into the
    // control cache. Retry a few times instead of leaving the tile blank.
    if (m_pinIconRetryFrames > 0 && --m_pinIconRetryFrames <= 0) {
        m_pinIconRetryFrames = 0;
        // Let the return-path sidebar glyphs finish first; a pinned icon reads
        // from SD and uploads on this thread, so it must not overlap them.
        if (m_deferredInitialAssetFrames > 0 || leaveSplashActive()
            || m_sidebarDeferredLoad || m_sidebarChromeReloadStep > 0) {
            m_pinIconRetryFrames = 3;
        } else {
            refreshPinnedIcons();
            if (--m_pinIconRetryAttempts <= 0)
                m_pinIconRetryFrames = 0;
        }
    }

    bool debugTouchBlocked = false;
#ifdef SWITCHU_DEBUG_UI
    debugTouchBlocked = m_showDebugOverlay;
#endif

    if (m_plusExitPending && panelsOwnInput()) {
        // Plus belongs to the open panel (play/pause in YT Music); never let a
        // chord armed on HOME exit the app behind it.
        m_plusExitPending = false;
        m_plusExitPendingTimer = 0.f;
    } else if (m_plusExitPending) {
        m_plusExitPendingTimer -= dt;
        if (m_plusExitPendingTimer <= 0.f) {
            m_plusExitPending = false;
            m_plusExitPendingTimer = 0.f;
#ifdef SWITCHU_HOMEBREW
            m_audio.playSfx(Sfx::ModalHide);
            app().requestExit();
#endif
        }
    }

    if (!debugTouchBlocked
        && !m_launchAnim->isPlaying()
        && !m_folderClosing
        && !m_lockViewActive
        && !(m_contextMenu && m_contextMenu->isActive())
        && !(m_dialog && m_dialog->isActive())
        && !(m_quickSettings && m_quickSettings->isActive())
        && !(m_textEntry && m_textEntry->isActive())
        && !(m_themeShop && m_themeShop->isActive())
        && !(m_settings && m_settings->isActive())
        && !(m_gameOptions && m_gameOptions->isActive())
        && !(m_folderOptions && m_folderOptions->isActive())
        && !(m_controllerTest && m_controllerTest->isActive())
        && !(m_profileCarousel && m_profileCarousel->isActive())
        && !(m_userSelect && m_userSelect->isActive())
        // The YouTube Music screen needs its own touch: handleTouch() sends
        // it there and returns before any HOME handling. Only the Discord
        // panel keeps its own touch path.
        && !(m_discordPanel && m_discordPanel->isActive())
        && !(m_progressDialog && m_progressDialog->isActive()))
    {
        handleTouch(dt);
    }

    bool dialogActiveNow = (m_dialog && m_dialog->isActive());
    const bool textEntryActive = m_textEntry && m_textEntry->isActive();
    if (!debugTouchBlocked && !textEntryActive &&
        m_contextMenu && m_contextMenu->isActive())
        m_contextMenu->handleTouch(app().input());
    if (!debugTouchBlocked && !textEntryActive && dialogActiveNow)
        m_dialog->handleTouch(app().input());
    if (!debugTouchBlocked && !textEntryActive && m_discordPanel &&
        m_discordPanel->isActive())
        m_discordPanel->handleTouch(app().input());

    const bool lockAuthActive = m_lockAuthOverlay && m_lockAuthOverlay->isActive();

    if (!debugTouchBlocked && !textEntryActive && !lockAuthActive &&
        m_themeShop && m_themeShop->isActive())
        m_themeShop->handleTouch(app().input());

    if (!debugTouchBlocked && !textEntryActive && m_settings && m_settings->isActive()
        && !(m_controllerTest && m_controllerTest->isActive())
        && !(m_wallpaperPicker && m_wallpaperPicker->isActive())) {
        m_settings->handleTouch(app().input());
    }

    if (!debugTouchBlocked && !textEntryActive && m_gameOptions && m_gameOptions->isActive()
        && !(m_steamGridDbPicker && m_steamGridDbPicker->isActive())
        && !(m_localImagePicker && m_localImagePicker->isActive())
        && !(m_heroCustomize && m_heroCustomize->isActive()))
        m_gameOptions->handleTouch(app().input());

    if (!debugTouchBlocked && !textEntryActive &&
        m_localImagePicker && m_localImagePicker->isActive())
        m_localImagePicker->handleTouch(app().input());

    if (!debugTouchBlocked && !textEntryActive &&
        m_heroCustomize && m_heroCustomize->isActive())
        m_heroCustomize->handleFrame(app().input());

    if (!debugTouchBlocked && !textEntryActive &&
        m_steamGridDbPicker && m_steamGridDbPicker->isActive())
        m_steamGridDbPicker->handleTouch(app().input());

    if (!debugTouchBlocked && !textEntryActive &&
        m_folderOptions && m_folderOptions->isActive()
        && !(m_steamGridDbPicker && m_steamGridDbPicker->isActive()))
        m_folderOptions->handleTouch(app().input());

    if (!debugTouchBlocked && !textEntryActive &&
        m_controllerTest && m_controllerTest->isActive())
        m_controllerTest->handleTouch(app().input());

    if (!debugTouchBlocked && !textEntryActive &&
        m_profileCarousel && m_profileCarousel->isActive())
        m_profileCarousel->handleTouch(app().input());

    if (!debugTouchBlocked && m_textEntry && m_textEntry->isActive())
        m_textEntry->handleTouch(app().input());

    if (!debugTouchBlocked && m_progressDialog && m_progressDialog->isActive())
        m_progressDialog->handleTouch(app().input());

    if (!debugTouchBlocked && m_lockAuthOverlay && m_lockAuthOverlay->isActive()) {
        m_lockAuthOverlay->handleInput(app().input());
    } else if (!debugTouchBlocked && m_lockViewActive && m_lockScreen
               && !(m_textEntry && m_textEntry->isActive())) {
        m_lockScreen->handleTouch(app().input());
    }

    if (m_dialogWasActive && !dialogActiveNow) {
        if (isCurrentFocusableWidget(m_dialogReturnFocus)) {
            m_suppressNextNavigateSfx = true;
            focusManager().setFocus(m_dialogReturnFocus);
        }
        m_dialogReturnFocus = nullptr;
    }
    m_dialogWasActive = dialogActiveNow;

    if (!debugTouchBlocked && m_userSelect && m_userSelect->isActive())
        m_userSelect->handleTouch(app().input());

    if (!(m_userSelect && m_userSelect->isActive())
        && !(m_dialog && m_dialog->isActive())
        && !(m_quickSettings && m_quickSettings->isActive())
        && !(m_textEntry && m_textEntry->isActive())
        && !(m_lockAuthOverlay && m_lockAuthOverlay->isActive())
        && !m_launchAnim->isPlaying())
    {
        auto* cur = focusManager().current();
        if (!cur || !cur->isFocusable()) {
            if (m_themeShop && m_themeShop->isActive()) {
                focusManager().setFocus(m_themeShop.get());
            } else if (m_controllerTest && m_controllerTest->isActive()) {
                focusManager().setFocus(m_controllerTest.get());
            } else if (m_profileCarousel && m_profileCarousel->isOpen()) {
                focusManager().setFocus(m_profileCarousel.get());
            } else if (m_localImagePicker && m_localImagePicker->isActive()) {
                focusManager().setFocus(m_localImagePicker.get());
            } else if (m_gameOptions && m_gameOptions->isActive()) {
                focusManager().setFocus(m_gameOptions.get());
            } else if (m_folderOptions && m_folderOptions->isActive()) {
                focusManager().setFocus(m_folderOptions.get());
            } else if (m_settings && m_settings->isActive()) {
                focusManager().setFocus(m_settings.get());
            } else {
                auto* target = m_grid->focusManager().current();
                if (target)
                    focusManager().setFocus(target);
            }
        }
    }

    {
        // Live dock/undock fallback: the daemon forwards the authoritative
        // Console/Handheld mode, while this applet's own mode cache can stay
        // frozen on its launch mode. Let the cache drive a change only before
        // the daemon has reported or when it really moved; otherwise a stale
        // Handheld would undo the docked layout on every frame.
        const int appletMode = static_cast<int>(appletGetOperationMode());
        const bool appletFirstSeen = m_lastAppletOperationMode < 0;
        const bool appletChanged = appletMode != m_lastAppletOperationMode;
        m_lastAppletOperationMode = appletMode;
        if (appletMode != m_lastOperationMode
            && (m_lastOperationMode < 0 || (!appletFirstSeen && appletChanged))) {
            m_lastOperationMode = appletMode;
            applyDockedMode(appletMode == static_cast<int>(AppletOperationMode_Console));
            // Follow the console between the TV (underscan-sized layer +
            // magnification) and handheld without relaunching (#214).
            switchu::menu::applyScreenUnderscan(appletMode);
        }
    }
    m_sidebar.update(dt, focusManager().current());
    // The grid must clear a top/bottom shortcut strip no matter which path
    // changed the layout, the edge or the route. setVerticalInsets() is a
    // no-op when the values did not move, so doing this per frame is cheap and
    // removes the ordering trap that used to leave the insets at zero.
    syncGridShortcutInsets();

    // One-shot startup nudge: widen the shortcut row by two pixels and put it
    // straight back. Re-running the arrangement is what settles the icons on
    // the configured size; both steps happen in the same frame, so no motion is
    // visible. Waits a few frames so the icon pack has finished binding.
    if (m_sidebarBootNudge) {
        if (m_sidebarBootNudgeFrames > 0) {
            --m_sidebarBootNudgeFrames;
        } else if (!m_lockViewActive && !(m_settings && m_settings->isActive())) {
            m_sidebarBootNudge = false;
            m_sidebar.nudgeButtonScale(m_config.sidebarScale, 2.f);
        }
    }

    nxui::AnimationManager::instance().update(motionDt);

    // Re-sample the focus ring every frame when the focused tile is moving or
    // focus-scaling: dynamic-line / morph (carousel motion), and grid 2x3 /
    // 4x2 / 2x1 (outside-fit ring must track focusScale like the green pulse).
    if (m_grid) {
        auto* focused = focusManager().current();
        if (focused && focused->tag() == "glossy_icon") {
            const bool lineMoving = m_grid->isLayoutMorphing()
                || (m_grid->isDynamicLine() && m_grid->isDynamicLineScrolling());
            bool resample = lineMoving || m_lineCursorNeedsSample;
            if (!resample && !m_editMode) {
                auto* icon = static_cast<GlossyIcon*>(focused);
                const int cols = icon->gridSpanColumns();
                const int rows = icon->gridSpanRows();
                resample =
                    switchu::widgets::isTallPosterGameTile(cols, rows)
                    || switchu::widgets::isLandscapeWideGameTile(cols, rows);
            }
            if (resample) {
                updateCursor();
                // One extra sample when the spring settles guarantees the ring
                // lands on the final rect, then the resting path goes quiet.
                m_lineCursorNeedsSample = lineMoving;
            }
        }
    }

    // Sample the cursor after animation update to avoid one-frame lag.
    updateEditGhost(dt);

    if (m_editMode && m_editGhostIcon)
        m_editGhostIcon->update(dt);
}

const std::vector<WiiUMenuApp::ActionHint>& WiiUMenuApp::buildActionHints() {
    auto& hints = m_actionHintScratch;
    hints.clear();
    hints.reserve(kHintMaxItems);
    auto& i18n = nxui::I18n::instance();
    // Take the strings by value so glyph/i18n temporaries move into the row
    // instead of being copied into a second allocation.
    auto add = [&](std::string icon, std::string label) {
        // Both consumers clip to kHintMaxItems. Stop before building strings
        // past that point so wide legends do not pay for entries never drawn.
        if (hints.size() >= static_cast<std::size_t>(kHintMaxItems))
            return;
        if (!icon.empty() && !label.empty())
            hints.push_back({std::move(icon), std::move(label)});
    };
    auto addVoiceControls = [&]() {
        if (!m_config.accessibilityEnabled)
            return;
        // HOME + orientation button: L3 cycles orientation (QS still owns L3
        // for Repeat while open). Keep L3=Repeat elsewhere.
        const bool l3IsOrientation =
            m_navigator.route() == switchu::navigation::Route::Home
            && m_config.homeOrientationButton
            && !(m_quickSettings && m_quickSettings->isActive());
        if (!l3IsOrientation)
            add(buttonGlyph(nxui::Button::LStick), i18n.tr("hint.repeat", "Repeat"));
        add(buttonGlyph(nxui::Button::Plus) + buttonGlyph(nxui::Button::Minus),
            i18n.tr("hint.voice", "Voice"));
    };

    if (m_launchAnim && m_launchAnim->isPlaying())
        return hints;

    if (m_quickSettings && m_quickSettings->isActive()) {
        if (m_quickSettings->isCoverFullscreen()) {
            add(dpadGlyph(), i18n.tr("hint.navigate", "Navigate"));
            add(buttonGlyph(nxui::Button::A), i18n.tr("hint.select", "Select"));
            add(buttonGlyph(nxui::Button::ZL), i18n.tr("quicksettings.prev", "Prev"));
            add(buttonGlyph(nxui::Button::ZR), i18n.tr("quicksettings.next", "Next"));
            add(buttonGlyph(nxui::Button::R), i18n.tr("quicksettings.play_pause", "Play/Pause"));
            add(buttonGlyph(nxui::Button::LStick), i18n.tr("quicksettings.repeat", "Repeat"));
            add(buttonGlyph(nxui::Button::RStick), i18n.tr("quicksettings.shuffle", "Shuffle"));
            add(buttonGlyph(nxui::Button::Plus),
                i18n.tr("quicksettings.playlist", "Playlist"));
            add(buttonGlyph(nxui::Button::B) + buttonGlyph(nxui::Button::Minus),
                i18n.tr("hint.close", "Close"));
            return hints;
        }
        if (m_quickSettings->isPlaylistReorderMode()) {
            add(dpadGlyph(), i18n.tr("hint.move", "Move"));
            add(buttonGlyph(nxui::Button::A), i18n.tr("hint.place", "Place"));
            add(buttonGlyph(nxui::Button::B), i18n.tr("hint.cancel", "Cancel"));
        } else if (m_quickSettings->isPlaylistOpen()) {
            add(dpadGlyph(), i18n.tr("hint.navigate", "Navigate"));
            add(buttonGlyph(nxui::Button::A), i18n.tr("hint.select", "Select"));
            if (!m_quickSettings->hasAlbumFolders())
                add(buttonGlyph(nxui::Button::Y), i18n.tr("hint.move", "Move"));
            add(buttonGlyph(nxui::Button::X), i18n.tr("hint.artwork", "Art"));
            add(buttonGlyph(nxui::Button::Plus), i18n.tr("quicksettings.playlist", "Playlist"));
            if (m_quickSettings->isCoverFullscreen() == false)
                add(buttonGlyph(nxui::Button::Minus), i18n.tr("hint.fullscreen", "Fullscreen"));
            add(buttonGlyph(nxui::Button::B), i18n.tr("hint.back", "Back"));
        } else {
            // Lean legend: Navigate / Select / Close are obvious here. L3/R3
            // cycle repeat + toggle shuffle ("Modes").
            add(buttonGlyph(nxui::Button::ZL) + buttonGlyph(nxui::Button::ZR),
                i18n.tr("hint.skip", "Skip"));
            add(buttonGlyph(nxui::Button::R), i18n.tr("quicksettings.play_pause", "Play/Pause"));
            add(buttonGlyph(nxui::Button::LStick) + buttonGlyph(nxui::Button::RStick),
                i18n.tr("hint.modes", "Modes"));
            add(buttonGlyph(nxui::Button::Plus), i18n.tr("quicksettings.playlist", "Playlist"));
            add(buttonGlyph(nxui::Button::Minus), i18n.tr("hint.fullscreen", "Fullscreen"));
        }
        return hints;
    }

    if (m_textEntry && m_textEntry->isActive())
        return hints;

    if (m_contextMenu && m_contextMenu->isActive()) {
        add(dpadGlyph(), i18n.tr("hint.navigate", "Navigate"));
        add(buttonGlyph(nxui::Button::A), i18n.tr("hint.select", "Select"));
        add(buttonGlyph(nxui::Button::B), i18n.tr("hint.back", "Back"));
        return hints;
    }

    if (m_dialog && m_dialog->isActive()) {
        add(buttonGlyph(nxui::Button::A), i18n.tr("hint.confirm", "Confirm"));
        add(buttonGlyph(nxui::Button::B), i18n.tr("hint.back", "Back"));
        addVoiceControls();
        return hints;
    }

    if (m_progressDialog && m_progressDialog->isActive()) {
        if (m_progressDialog->isCancellable())
            add(buttonGlyph(nxui::Button::B), i18n.tr("hint.cancel", "Cancel"));
        return hints;
    }

    if (m_userSelect && m_userSelect->isActive()) {
        add(dpadGlyph(), i18n.tr("hint.navigate", "Navigate"));
        add(buttonGlyph(nxui::Button::A), i18n.tr("hint.select", "Select"));
        add(buttonGlyph(nxui::Button::B), i18n.tr("hint.back", "Back"));
        addVoiceControls();
        return hints;
    }

    if (m_wallpaperPicker && m_wallpaperPicker->isActive()) {
        add(dpadGlyph(), i18n.tr("hint.wallpaper_choose", "Choose"));
        add(buttonGlyph(nxui::Button::A), i18n.tr("hint.apply", "Apply"));
        add(buttonGlyph(nxui::Button::B), i18n.tr("hint.back", "Back"));
        return hints;
    }

    if (m_steamGridDbPicker && m_steamGridDbPicker->isActive()) {
        add(dpadGlyph(), i18n.tr("hint.navigate", "Navigate"));
        add(buttonGlyph(nxui::Button::A), i18n.tr("hint.select", "Select"));
        add(buttonGlyph(nxui::Button::B), i18n.tr("hint.back", "Back"));
        add(buttonGlyph(nxui::Button::X), i18n.tr("hint.search", "Search"));
        add(buttonGlyph(nxui::Button::Y), i18n.tr("hint.shape", "16:9 / 4:3"));
        return hints;
    }

    if (m_localImagePicker && m_localImagePicker->isActive()) {
        add(dpadGlyph(), i18n.tr("hint.navigate", "Navigate"));
        add(buttonGlyph(nxui::Button::A), i18n.tr("hint.select", "Select"));
        add(buttonGlyph(nxui::Button::B), i18n.tr("hint.back", "Back"));
        return hints;
    }

    if (m_themeShop && m_themeShop->isActive()) {
        add(dpadGlyph(), i18n.tr("hint.navigate", "Navigate"));
        add(buttonGlyph(nxui::Button::A), i18n.tr("hint.select", "Select"));
        add(buttonGlyph(nxui::Button::B), i18n.tr("hint.back", "Back"));
        add(buttonGlyph(nxui::Button::X), i18n.tr("hint.search", "Search"));
        addVoiceControls();
        return hints;
    }

    if (m_controllerTest && m_controllerTest->isActive())
        return hints;

    if (m_profileCarousel && m_profileCarousel->isActive()) {
        using Kind = ProfileCarouselScreen::CardKind;
        const Kind kind = m_profileCarousel->selectedKind();
        add(dpadGlyph(), i18n.tr("hint.navigate", "Navigate"));
        if (m_profileCarousel->mode() == ProfileCarouselScreen::Mode::LockSelect) {
            add(buttonGlyph(nxui::Button::A), i18n.tr("lockselect.continue", "Continue"));
            addVoiceControls();
            return hints;
        }
        if (kind == Kind::Profile)
            add(buttonGlyph(nxui::Button::A), i18n.tr("profilelock.open_profile", "View profile"));
        else if (kind == Kind::AddUser)
            add(buttonGlyph(nxui::Button::A), i18n.tr("profilelock.create_user", "Create"));
        if (kind != Kind::AddUser && !m_profileCarousel->selectedIsLocked())
            add(buttonGlyph(nxui::Button::X), kind == Kind::Nobody
                ? i18n.tr("profilelock.always_ask", "Always ask")
                : i18n.tr("profilelock.set_default", "Set as default"));
        add(buttonGlyph(nxui::Button::B), i18n.tr("hint.back", "Back"));
        addVoiceControls();
        return hints;
    }

    if (m_gameOptions && m_gameOptions->isActive())
        return hints;

    if (m_folderOptions && m_folderOptions->isActive())
        return hints;

    if (m_settings && m_settings->isActive()) {
        add(dpadGlyph(), i18n.tr("hint.navigate", "Navigate"));
        add(buttonGlyph(nxui::Button::A), i18n.tr("hint.select", "Select"));
        add(buttonGlyph(nxui::Button::B), i18n.tr("hint.back", "Back"));
        addVoiceControls();
        return hints;
    }

    if (m_editMode) {
        add(dpadGlyph(), i18n.tr("hint.move", "Move"));
        add(buttonGlyph(nxui::Button::A), i18n.tr("hint.place", "Place"));
        add(buttonGlyph(nxui::Button::B), m_openFolderId != 0
            ? i18n.tr("folder.leave_while_moving", "Leave folder")
            : i18n.tr("hint.cancel", "Cancel"));
        addVoiceControls();
        return hints;
    }

    if (m_openFolderId != 0)
        add(buttonGlyph(nxui::Button::B), i18n.tr("hint.back", "Back"));
    else
        add(buttonGlyph(nxui::Button::L),
            i18n.tr("quicksettings.hint_shortcut", "Quick Settings"));

    // The carousel advertises its shoulder jump in the hint strip.
    if (m_openFolderId == 0 && m_navigator.route() == switchu::navigation::Route::Home
        && focusRoot() == &rootBox()
        && m_grid && m_grid->isDynamicLine() && !m_grid->isLayoutMorphing()
        && (int)m_grid->allIcons().size() > 1) {
        add(buttonGlyph(nxui::Button::ZL) + buttonGlyph(nxui::Button::ZR),
            i18n.tr("hint.page", "Page"));
    }

    // The hint builder needs this in two branches. Resolve it once instead of
    // scanning the page twice (and, before this, copying pageIcons() twice).
    const bool deletePage = m_deletePageAvailableFrame;
    nxui::Widget* cur = focusManager().current();
    if (cur && cur->tag() == "glossy_icon") {
        auto* icon = static_cast<GlossyIcon*>(cur);
        if (icon->titleId() != 0) {
            const int index = findTitleIndex(icon->titleId());
            const AppEntry* entry = index >= 0 ? &m_model.at(index) : nullptr;
            if (entry && entry->isFolder()) {
                add(buttonGlyph(nxui::Button::A), i18n.tr("folder.open", "Open"));
                add(buttonGlyph(nxui::Button::Plus), i18n.tr("hint.options", "Options"));
                if (m_openFolderId == 0)
                    add(buttonGlyph(nxui::Button::Y), i18n.tr("hint.move", "Move"));
            } else if (entry && entry->isWidget()) {
                add(buttonGlyph(nxui::Button::Plus), i18n.tr("hint.options", "Options"));
                if (m_openFolderId == 0)
                    add(buttonGlyph(nxui::Button::Y), i18n.tr("hint.move", "Move"));
            } else {
#ifdef SWITCHU_MENU
                add(buttonGlyph(nxui::Button::A),
                    m_launcher.isAppSuspended(icon->titleId())
                        ? i18n.tr("hint.resume", "Resume")
                        : i18n.tr("hint.launch", "Launch"));
                if (m_launcher.isAppSuspended(icon->titleId()))
                    add(buttonGlyph(nxui::Button::X), i18n.tr("hint.close", "Close"));
                add(buttonGlyph(nxui::Button::Plus), i18n.tr("hint.options", "Options"));
#else
                add(buttonGlyph(nxui::Button::A), i18n.tr("hint.open", "Open"));
#endif
                if (m_openFolderId == 0 &&
                    m_appLayoutMode != AppLayoutMode::DynamicLine)
                    add(buttonGlyph(nxui::Button::R), sortModeLabel());
                if (m_openFolderId == 0)
                    add(buttonGlyph(nxui::Button::Y), i18n.tr("hint.move", "Move"));
                else
                    add(buttonGlyph(nxui::Button::Y), i18n.tr("folder.move", "Move"));
            }
        } else if (m_openFolderId == 0 && deletePage) {
#ifdef SWITCHU_MENU
            add(buttonGlyph(nxui::Button::A), i18n.tr("page.delete", "Delete page"));
            add(buttonGlyph(nxui::Button::Plus), i18n.tr("add.title", "Add"));
#else
            add(buttonGlyph(nxui::Button::A), i18n.tr("page.delete", "Delete page"));
#endif
        } else if (m_openFolderId != 0 && deletePage) {
            add(buttonGlyph(nxui::Button::A), i18n.tr("page.delete", "Delete page"));
        } else if (m_openFolderId == 0) {
#ifdef SWITCHU_MENU
            add(buttonGlyph(nxui::Button::Plus), i18n.tr("add.title", "Add"));
#endif // in homebrew builds Plus quits the app, so no hint here
        }
    } else if (cur) {
        for (const auto& btn : m_sidebar.leftButtons()) {
            if (btn.get() == cur) {
                add(buttonGlyph(nxui::Button::A), btn->label());
                break;
            }
        }
        for (const auto& btn : m_sidebar.rightButtons()) {
            if (btn.get() == cur) {
                add(buttonGlyph(nxui::Button::A), btn->label());
                break;
            }
        }
        for (const auto& btn : m_sidebar.pinButtons()) {
            if (btn && btn.get() == cur) {
                add(buttonGlyph(nxui::Button::A), btn->label());
                break;
            }
        }
        if (m_profileLock && m_profileLock.get() == cur)
            add(buttonGlyph(nxui::Button::A), i18n.tr("profilelock.choose", "Change profile"));
        if (m_layoutFlip && m_layoutFlip.get() == cur)
            add(buttonGlyph(nxui::Button::A), i18n.tr("hint.switch_layout", "Switch view"));
        if (m_orientationBtn && m_orientationBtn.get() == cur)
            add(buttonGlyph(nxui::Button::A),
                i18n.tr("hint.switch_orientation", "Switch orientation"));
        if (m_battery && m_battery.get() == cur)
            add(buttonGlyph(nxui::Button::A), i18n.tr("quick_settings.title", "Quick Settings"));
        if (m_sidebar.searchBar() && m_sidebar.searchBar().get() == cur) {
            add(buttonGlyph(nxui::Button::A), m_gameSearchQuery.empty()
                ? i18n.tr("home.search_action", "Search games")
                : i18n.tr("home.search_edit", "Edit search"));
            if (!m_gameSearchQuery.empty())
                add(buttonGlyph(nxui::Button::X), i18n.tr("home.search_clear", "Clear search"));
        }
    }

    if (m_navigator.route() == switchu::navigation::Route::Home && !m_editMode) {
        if (deletePage)
            add(buttonGlyph(nxui::Button::Minus),
                i18n.tr("page.minus_hint", "All Apps · hold delete"));
        else
            add(buttonGlyph(nxui::Button::Minus),
                i18n.tr("hint.all_apps", "All Apps"));
    }

    // Grid paging lives on the arrows; the carousel advertises it above.
    addVoiceControls();

    return hints;
}

float WiiUMenuApp::hintCapsuleWidth(const nxui::Vec2& iconSize,
                                    const nxui::Vec2& labelSize) const {
    return kHintCapPadX * 2.f
         + iconSize.x * kHintIconScale
         + kHintIconGap
         + labelSize.x * kHintTextScale;
}

void WiiUMenuApp::syncHintCapsules(float dt) {
    if (m_config.hideActionHints) {
        // The strip is not drawn, so there is nothing to animate or lay out.
        if (!m_hintCapsules.empty()) {
            m_hintCapsules.clear();
            m_hintRowsValid = false;
        }
        return;
    }
    // The capsules are a training aid, so they dim once navigation goes quiet
    // and come straight back the moment focus moves. Focus changes are the
    // only input this screen acts on, which makes them a good idle signal.
    const void* focusNow = focusManager().current();
    if (focusNow != m_hintIdleFocus) {
        m_hintIdleFocus = focusNow;
        m_hintIdleSeconds = 0.f;
    } else {
        m_hintIdleSeconds = std::min(m_hintIdleSeconds + dt, 60.f);
    }

    const auto& hints = buildActionHints();

    bool sameBindings = hints.size() == m_hintCapsules.size();
    for (size_t i = 0; sameBindings && i < hints.size(); ++i)
        sameBindings = (hints[i].icon == m_hintCapsules[i].icon);

    if (!sameBindings) {
        m_hintCapsules.clear();
        m_hintCapsules.reserve(hints.size());
        for (const auto& h : hints) {
            HintCapsule c;
            c.icon = h.icon;
            c.label = h.label;
            c.iconSize = m_fontIcons.measure(c.icon);
            c.labelSize = m_fontSmall.measure(c.label);
            c.iconRev = m_fontIcons.revision();
            c.labelRev = m_fontSmall.revision();
            c.width = c.widthFrom = c.widthTo = hintCapsuleWidth(c.iconSize, c.labelSize);
            m_hintCapsules.push_back(std::move(c));
        }
        m_hintRowsValid = false;
        if (!hints.empty()) {
            if (!m_hintCapsulesInitialized) {
                m_hintCapsulesInitialized = true;
                m_hintContentReveal.setImmediate(1.f);
            } else {
                m_hintContentReveal.setImmediate(0.45f);
                m_hintContentReveal.set(1.f, 0.18f, nxui::Easing::outCubic);
            }
        }
    } else { // if the button key is the same, just change string
        for (size_t i = 0; i < hints.size(); ++i) {
            HintCapsule& c = m_hintCapsules[i];
            if (c.label == hints[i].label)
                continue;
            c.outgoing     = c.label;
            c.outgoingSize = c.labelSize;
            c.label        = hints[i].label;
            c.labelSize    = m_fontSmall.measure(c.label);
            c.labelRev     = m_fontSmall.revision();
            c.swapT        = 0.f;
            c.widthFrom    = c.width;
            c.widthTo      = hintCapsuleWidth(c.iconSize, c.labelSize);
            c.widthT       = 0.f;
        }
    }

    // A custom font can finish loading after the capsules were built. Reload
    // the metrics without bringing back per-frame measurement.
    const std::uint64_t iconRev = m_fontIcons.revision();
    const std::uint64_t labelRev = m_fontSmall.revision();
    bool metricsChanged = false;
    for (HintCapsule& c : m_hintCapsules) {
        if (c.iconRev == iconRev && c.labelRev == labelRev)
            continue;
        c.iconSize  = m_fontIcons.measure(c.icon);
        c.labelSize = m_fontSmall.measure(c.label);
        if (!c.outgoing.empty())
            c.outgoingSize = m_fontSmall.measure(c.outgoing);
        c.iconRev = iconRev;
        c.labelRev = labelRev;
        const float newWidth = hintCapsuleWidth(c.iconSize, c.labelSize);
        c.width = c.widthFrom = c.widthTo = newWidth;
        c.widthT = 1.f;
        metricsChanged = true;
    }
    if (metricsChanged)
        m_hintRowsValid = false;

    for (HintCapsule& c : m_hintCapsules) {
        if (c.widthT < 1.f) {
            c.widthT = std::min(1.f, c.widthT + dt / kHintWidthDur);
            c.width  = c.widthFrom + (c.widthTo - c.widthFrom) * nxui::Easing::outCubic(c.widthT);
        }
        if (c.swapT < 1.f) {
            c.swapT = std::min(1.f, c.swapT + dt / kHintSwapDur);
            if (c.swapT >= 1.f) {
                c.outgoing.clear();
                c.outgoingSize = {};
            }
        }
    }
}

void WiiUMenuApp::renderActionHintBar(nxui::Renderer& ren) {
    // Hidden by request: the capsules are reminders, the bindings still work.
    if (m_config.hideActionHints)
        return;
    const int count = (int)m_hintCapsules.size();
    if (count <= 0)
        return;

    // Find the smallest possible number of rows, then choose the contiguous
    // split whose widest row is the narrowest. With only eight hints there are
    // at most 128 layouts to inspect, and this avoids an awkward 5+1 split.
    // QS-only (no playlist sheet): always one row — a second row sits on the
    // power buttons. Playlist-open already packs into one row under kHintRowMaxW.
    const bool qsForceOneRow = m_quickSettings && m_quickSettings->isActive()
        && !m_quickSettings->isCoverFullscreen()
        && !m_quickSettings->isPlaylistOpen();
    // Fit the row to the live canvas: a portrait strip is 720 wide, so the
    // landscape allowance wrapped nothing and the bar ran off the left edge.
    const float canvasRowMaxW = std::max(
        120.f, ren.layoutWidth() - 2.f * kHintEdgeX);
    const float rowMaxW = qsForceOneRow
        ? 4096.f : std::min(kHintRowMaxW, canvasRowMaxW);
    bool layoutStale = !m_hintRowsValid
        || m_hintRowsOneRow != qsForceOneRow
        || std::abs(m_hintRowsMaxW - rowMaxW) > 0.01f
        || static_cast<int>(m_hintRowWidths.size()) != count;
    for (int i = 0; !layoutStale && i < count; ++i) {
        if (std::abs(m_hintRowWidths[(size_t)i]
                     - m_hintCapsules[(size_t)i].width) > 0.01f)
            layoutStale = true;
    }
    if (layoutStale) {
        int bestRowCount = count + 1;
        float bestScore = std::numeric_limits<float>::max();
        unsigned bestMask = 0;
        const unsigned splitLayouts = 1u << std::max(0, count - 1);
        for (unsigned mask = 0; mask < splitLayouts; ++mask) {
            if (qsForceOneRow && mask != 0)
                continue;

            int rowCount = 0;
            int rowFirst = 0;
            float width = 0.f;
            float widest = 0.f;
            float narrowest = std::numeric_limits<float>::max();
            bool valid = true;
            for (int i = 0; i < count; ++i) {
                width += m_hintCapsules[(size_t)i].width
                       + (i > rowFirst ? kHintCapGap : 0.f);
                const bool rowEnds = i == count - 1 || (mask & (1u << i));
                if (!rowEnds)
                    continue;
                if (width > rowMaxW && i - rowFirst + 1 > 1) {
                    valid = false;
                    break;
                }
                widest = std::max(widest, width);
                narrowest = std::min(narrowest, width);
                ++rowCount;
                width = 0.f;
                rowFirst = i + 1;
            }
            if (!valid || rowCount > bestRowCount)
                continue;

            const float score = widest + (widest - narrowest) * 0.15f;
            if (rowCount < bestRowCount || score < bestScore) {
                bestRowCount = rowCount;
                bestScore = score;
                bestMask = mask;
            }
        }

        m_hintRows.clear();
        m_hintRows.reserve(bestRowCount > 0 && bestRowCount <= count
                               ? static_cast<std::size_t>(bestRowCount)
                               : 1u);
        int first = 0;
        for (int i = 0; i < count; ++i) {
            if (i == count - 1 || (bestMask & (1u << i))) {
                m_hintRows.emplace_back(first, i + 1);
                first = i + 1;
            }
        }
        if (m_hintRows.empty())
            m_hintRows.emplace_back(0, count);

        m_hintRowWidths.resize((size_t)count);
        for (int i = 0; i < count; ++i)
            m_hintRowWidths[(size_t)i] = m_hintCapsules[(size_t)i].width;
        m_hintRowsValid = true;
        m_hintRowsOneRow = qsForceOneRow;
        m_hintRowsMaxW = rowMaxW;
    }

    const float reveal = std::clamp(m_hintContentReveal.value(), 0.f, 1.f);
    const float idle = m_hintIdleSeconds > 4.f
        ? switchu::ui::chrome::kHintIdleAlpha : 1.f;
    // Every alpha below rides this: the row fades as one block, glyphs and
    // capsule glass together.
    const float hintAlpha = reveal * idle;
    const float blockH = m_hintRows.size() * kHintCapH
        + (m_hintRows.size() - 1) * kHintRowGap;
    // A bottom shortcut bar owns this strip of the screen; lift the capsules
    // clear of it instead of drawing the hints through the bar.
    const float bottomBar = m_sidebar.reservedBottom();
    const float viewW = ren.layoutWidth();
    const float viewH = ren.layoutHeight();
    float y = viewH - kHintEdgeY - blockH - bottomBar + (1.f - reveal) * 4.f;

    nxui::Color tint = m_homeChrome.panelBase;
    nxui::Color hintBorder = m_homeChrome.panelBorder;
    if (ren.opacityTintEnabled()) {
        // Action capsules are part of the same opacity layer as the shortcuts,
        // so a chosen colour has to reach them on every theme.
        const nxui::Color& ot = ren.opacityTint();
        const auto mix = [&ot](const nxui::Color& c, float amount) {
            return nxui::Color(c.r + (ot.r - c.r) * amount,
                               c.g + (ot.g - c.g) * amount,
                               c.b + (ot.b - c.b) * amount,
                               c.a);
        };
        tint = mix(tint, 0.72f);
        hintBorder = mix(hintBorder, 0.45f);
    }
    tint = tint.withAlpha(m_homeChrome.mode == nxui::ThemeMode::Dark
        ? switchu::ui::chrome::kHintAlphaDark
        : switchu::ui::chrome::kHintAlphaLight);

    for (const auto& [first, last] : m_hintRows) {
        float rowW = 0.f;
        for (int i = first; i < last; ++i)
            rowW += m_hintCapsules[(size_t)i].width + (i > first ? kHintCapGap : 0.f);

        float x = viewW - kHintEdgeX - rowW;
        for (int i = first; i < last; ++i) {
            const HintCapsule& c = m_hintCapsules[(size_t)i];
            const nxui::Rect cap = {x, y, c.width, kHintCapH};
            const float radius = kHintCapH * 0.5f;

            ren.drawRoundedRect({cap.x, cap.y + 3.f, cap.width, cap.height},
                                nxui::Color(0.f, 0.f, 0.f, 0.14f * hintAlpha), radius);
            ren.drawFrostedInset(cap, tint.withAlpha(tint.a * hintAlpha),
                                 hintBorder.withAlpha(0.24f * hintAlpha),
                                 m_homeChrome.panelHighlight.withAlpha(0.08f * hintAlpha),
                                 radius, 0.86f);

            const float iconW = c.iconSize.x * kHintIconScale;
            ren.drawText(c.icon,
                         {cap.x + kHintCapPadX,
                          cap.y + (kHintCapH - c.iconSize.y * kHintIconScale) * 0.5f},
                         &m_fontIcons, m_homeChrome.textPrimary.withAlpha(0.94f * hintAlpha), kHintIconScale);

            const float textX = cap.x + kHintCapPadX + iconW + kHintIconGap;
            const float swap  = nxui::Easing::outCubic(std::clamp(c.swapT, 0.f, 1.f));

            ren.pushClipRect(cap);
            if (!c.outgoing.empty()) {
                ren.drawText(c.outgoing,
                             {textX - 7.f * swap,
                              cap.y + (kHintCapH - c.outgoingSize.y * kHintTextScale) * 0.5f},
                             &m_fontSmall,
                             m_homeChrome.textSecondary.withAlpha(0.90f * hintAlpha * (1.f - swap)),
                             kHintTextScale);
            }
            ren.drawText(c.label,
                         {textX + 7.f * (1.f - swap),
                          cap.y + (kHintCapH - c.labelSize.y * kHintTextScale) * 0.5f},
                         &m_fontSmall,
                         m_homeChrome.textSecondary.withAlpha(0.90f * hintAlpha * swap),
                         kHintTextScale);
            ren.popClipRect();

            x += c.width + kHintCapGap;
        }
        y += kHintCapH + kHintRowGap;
    }
}

void WiiUMenuApp::renderActionHintPanel(nxui::Renderer& ren) {
    // syncHintCapsules already built and measured this frame's hints.
    const auto& hints = m_hintCapsules;
    if (hints.empty())
        return;

    constexpr float kIconScale = 0.62f;
    constexpr float kTextScale = 0.50f;
    constexpr float kRowH = 20.f;
    constexpr float kRowGap = 3.f;
    constexpr float kPadX = 9.f;
    constexpr float kPadY = 7.f;
    constexpr float kIconTextGap = 5.f;
    constexpr float kScreenMargin = 18.f;

    const int count = std::min((int)hints.size(), kHintMaxItems);
    const std::uint64_t iconRev = m_fontIcons.revision();
    const std::uint64_t labelRev = m_fontSmall.revision();
    bool contentChanged = !m_hintPanelRowsValid
        || m_hintPanelIconRev != iconRev
        || m_hintPanelLabelRev != labelRev
        || static_cast<int>(m_hintPanelRows.size()) != count;
    if (!contentChanged) {
        for (int i = 0; i < count; ++i) {
            const HintPanelRow& row = m_hintPanelRows[(size_t)i];
            if (row.icon != hints[(size_t)i].icon || row.label != hints[(size_t)i].label) {
                contentChanged = true;
                break;
            }
        }
    }
    float contentW = 0.f;
    if (contentChanged) {
        m_hintPanelRows.resize((size_t)count);
        for (int i = 0; i < count; ++i) {
            const HintCapsule& hint = hints[(size_t)i];
            HintPanelRow& row = m_hintPanelRows[(size_t)i];
            row.icon = hint.icon;
            row.label = hint.label;
            row.iconSize = m_fontIcons.measure(row.icon);
            row.labelSize = m_fontSmall.measure(row.label);
            row.width = row.iconSize.x * kIconScale + kIconTextGap
                      + row.labelSize.x * kTextScale;
            contentW = std::max(contentW, row.width);
        }
        m_hintPanelRowsValid = true;
        m_hintPanelIconRev = iconRev;
        m_hintPanelLabelRev = labelRev;
    } else {
        for (const HintPanelRow& row : m_hintPanelRows)
            contentW = std::max(contentW, row.width);
    }

    float panelW = std::clamp(contentW + kPadX * 2.f, 98.f, 196.f);
    float panelH = kPadY * 2.f + count * kRowH + (count - 1) * kRowGap;
    if (!m_hintPanelInitialized) {
        m_hintPanelInitialized = true;
        m_hintPanelW.setImmediate(panelW);
        m_hintPanelH.setImmediate(panelH);
        m_hintContentReveal.setImmediate(1.f);
    } else {
        if (std::abs(m_hintPanelW.target() - panelW) > 0.5f)
            m_hintPanelW.set(panelW, 0.20f, nxui::Easing::outCubic);
        if (std::abs(m_hintPanelH.target() - panelH) > 0.5f)
            m_hintPanelH.set(panelH, 0.20f, nxui::Easing::outCubic);
        if (contentChanged) {
            m_hintContentReveal.setImmediate(0.45f);
            m_hintContentReveal.set(1.f, 0.18f, nxui::Easing::outCubic);
        }
    }

    panelW = std::max(1.f, m_hintPanelW.value());
    panelH = std::max(1.f, m_hintPanelH.value());
    const nxui::Rect panel = {
        ren.layoutWidth() - kScreenMargin - panelW,
        ren.layoutHeight() - kScreenMargin - panelH,
        panelW,
        panelH
    };
    constexpr float kRadius = switchu::ui::chrome::kRadiusRow;
    const float reveal = std::clamp(m_hintContentReveal.value(), 0.f, 1.f);

    ren.drawRoundedRect({panel.x, panel.y + 4.f, panel.width, panel.height},
                        nxui::Color(0.f, 0.f, 0.f, 0.12f), kRadius);
    nxui::Color tint = m_homeChrome.panelBase;
    nxui::Color panelBorder = m_homeChrome.panelBorder;
    if (ren.opacityTintEnabled()) {
        const nxui::Color& ot = ren.opacityTint();
        const auto mix = [&ot](const nxui::Color& c, float amount) {
            return nxui::Color(c.r + (ot.r - c.r) * amount,
                               c.g + (ot.g - c.g) * amount,
                               c.b + (ot.b - c.b) * amount,
                               c.a);
        };
        tint = mix(tint, 0.72f);
        panelBorder = mix(panelBorder, 0.45f);
    }
    tint = tint.withAlpha(m_homeChrome.mode == nxui::ThemeMode::Dark
        ? 0.30f : 0.26f);
    ren.drawFrostedInset(panel, tint,
                        panelBorder.withAlpha(0.34f),
                        m_homeChrome.panelHighlight.withAlpha(0.12f),
                        kRadius, 0.92f);

    ren.pushClipRect(panel.shrunk(3.f));
    float y = panel.y + kPadY + (1.f - reveal) * 4.f;
    for (int i = 0; i < count; ++i) {
        const HintPanelRow& row = m_hintPanelRows[(size_t)i];
        const float iconX = panel.x + kPadX;
        const float iconY = y + (kRowH - row.iconSize.y * kIconScale) * 0.5f;
        const float labelX = iconX + row.iconSize.x * kIconScale + kIconTextGap;
        const float labelY = y + (kRowH - row.labelSize.y * kTextScale) * 0.5f;

        ren.drawText(row.icon, {iconX, iconY}, &m_fontIcons,
                     m_homeChrome.textPrimary.withAlpha(0.88f * reveal), kIconScale);
        ren.drawText(row.label, {labelX, labelY}, &m_fontSmall,
                     m_homeChrome.textSecondary.withAlpha(0.82f * reveal), kTextScale);
        y += kRowH + kRowGap;
    }
    ren.popClipRect();
}

bool WiiUMenuApp::addPageAvailable() {
    if (m_appLayoutMode == AppLayoutMode::DynamicLine)
        return false;
    if (!m_grid || m_editMode)
        return false;
    if (m_navigator.route() != switchu::navigation::Route::Home || focusRoot() != &rootBox())
        return false;
    if (m_grid->currentPage() < m_grid->totalPages() - 1)
        return false;

    if (m_openFolderId != 0) {
        const auto* folder = m_folderStore.find(m_openFolderId);
        if (!folder || folder->pageCount >= switchu::folders::kMaxFolderPages)
            return false;
        return true;
    }

    return m_grid->totalPages() < kMaxHomePages;
}

bool WiiUMenuApp::currentPageEmpty() const {
    if (!m_grid || m_editMode)
        return false;
    if (m_appLayoutMode == AppLayoutMode::DynamicLine)
        return false;
    if (m_navigator.route() != switchu::navigation::Route::Home)
        return false;
    // pageIcons() builds a fresh pointer vector. This runs from the per-frame
    // hint pass, so scan the page span in place instead.
    const auto& icons = m_grid->allIcons();
    const int perPage = std::max(1, m_grid->iconsPerPage());
    const int begin = m_grid->currentPage() * perPage;
    const int end = std::min(begin + perPage, static_cast<int>(icons.size()));
    for (int i = begin; i < end; ++i) {
        const auto* icon = icons[static_cast<std::size_t>(i)].get();
        if (icon && icon->titleId() != 0)
            return false;
    }
    return true;
}

bool WiiUMenuApp::deletePageAvailable() const {
    if (!currentPageEmpty() || !m_grid)
        return false;
    return m_grid->totalPages() > 1;
}

nxui::Rect WiiUMenuApp::deletePageButtonRect() const {
    constexpr float kSize = 64.f;
    if (!m_grid)
        return {640.f - kSize * 0.5f, 360.f - kSize * 0.5f, kSize, kSize};
    const nxui::Rect content = m_grid->contentRect();
    return {
        content.x + content.width * 0.5f - kSize * 0.5f,
        content.y + content.height * 0.5f - kSize * 0.5f,
        kSize,
        kSize
    };
}

void WiiUMenuApp::createPage() {
    if (!addPageAvailable() || !m_grid)
        return;

    if (m_openFolderId != 0) {
        const auto* folder = m_folderStore.find(m_openFolderId);
        if (!folder)
            return;

        const auto [cols, rows] = folderGridDimensions(m_openFolderId);
        const int perPage = std::max(1, cols * rows);
        const int pages = std::max(folder->pageCount, m_grid->totalPages());
        if (pages >= switchu::folders::kMaxFolderPages)
            return;
        if (!m_folderStore.setPageCount(m_openFolderId, pages + 1))
            return;
        // Keep titleIds padded to the declared page count so empty trailing
        // pages are real slots (delete-all can see and remove them).
        if (auto* folderMut = m_folderStore.find(m_openFolderId))
            folderMut->titleIds.resize(
                static_cast<std::size_t>((pages + 1) * perPage), 0);
        if (!saveFoldersOrReport("add_folder_page"))
            return;

        applyDisplayModel(buildOpenFolderModel(m_openFolderId), 0, false);

        const int target = pages;
        m_grid->setPage(target - 1);
        m_grid->startPageTransition(target);
        if (m_grid->focusGlobalIndex(target * perPage)) {
            if (auto* cur = m_grid->focusManager().current())
                focusManager().setFocus(cur);
        }
        m_audio.playSfx(Sfx::ConfirmPositive);
        m_accessibility.announce(nxui::I18n::instance().tr(
            "folder.page_added", "Page added"), true, true);
        updateCursor();
        return;
    }

    const int cols = effectiveGridColumns();
    const int rows = effectiveGridRows();
    const int perPage = std::max(1, cols * rows);
    const int pages = m_grid->totalPages();
    if (pages >= kMaxHomePages)
        return;

    mutableLayoutSlots().resize(static_cast<std::size_t>((pages + 1) * perPage), 0);
    m_layoutDirty = true;
    saveMenuLayout();

    applyDisplayModel(buildRootFolderModel(), 0, false);

    const int target = pages;
    m_grid->setPage(std::max(0, target - 1));
    m_grid->startPageTransition(target);
    if (m_grid->focusGlobalIndex(target * perPage)) {
        if (auto* cur = m_grid->focusManager().current())
            focusManager().setFocus(cur);
    }
    m_audio.playSfx(Sfx::ConfirmPositive);
    m_accessibility.announce(nxui::I18n::instance().tr(
        "folder.page_added", "Page added"), true, true);
    updateCursor();
}

namespace {

bool pageSlotsEmpty(const std::vector<std::uint64_t>& slots, int page, int perPage) {
    if (perPage <= 0 || page < 0)
        return true;
    const int start = page * perPage;
    const int end = start + perPage;
    for (int index = start; index < end; ++index) {
        if (index < static_cast<int>(slots.size()) &&
            slots[static_cast<std::size_t>(index)] != 0)
            return false;
    }
    return true;
}

bool removeSlotPage(std::vector<std::uint64_t>& slots, int page, int perPage) {
    if (perPage <= 0 || page < 0)
        return false;
    const int pages = std::max(1,
        (static_cast<int>(slots.size()) + perPage - 1) / perPage);
    if (page >= pages || pages <= 1)
        return false;
    slots.resize(static_cast<std::size_t>(pages * perPage), 0);
    slots.erase(slots.begin() + page * perPage,
                slots.begin() + (page + 1) * perPage);
    return true;
}

int removeEmptySlotPages(std::vector<std::uint64_t>& slots, int perPage) {
    if (perPage <= 0)
        return 0;
    int pages = std::max(1,
        (static_cast<int>(slots.size()) + perPage - 1) / perPage);
    slots.resize(static_cast<std::size_t>(pages * perPage), 0);
    int removed = 0;
    for (int page = pages - 1; page >= 0 && pages - removed > 1; --page) {
        if (!pageSlotsEmpty(slots, page, perPage))
            continue;
        slots.erase(slots.begin() + page * perPage,
                    slots.begin() + (page + 1) * perPage);
        ++removed;
    }
    return removed;
}

} // namespace

void WiiUMenuApp::showDeletePageDialog() {
    if (!deletePageAvailable() || !m_dialog)
        return;

    auto& i18n = nxui::I18n::instance();
    m_audio.playSfx(Sfx::ModalShow);
    m_dialogReturnFocus = focusManager().current();
    m_dialog->show(
        i18n.tr("page.delete_title", "Delete page"),
        i18n.tr("page.delete_message", "This page is empty. What would you like to remove?"),
        {
            {i18n.tr("page.delete_this", "Delete this page"), [this]() {
                m_audio.playSfx(Sfx::ConfirmPositive);
                deleteCurrentPage();
            }, true},
            {i18n.tr("page.delete_unused", "Delete all unused pages"), [this]() {
                m_audio.playSfx(Sfx::ConfirmPositive);
                deleteAllUnusedPages();
            }, true},
            {i18n.tr("button.cancel", "Cancel"), [this]() {
                m_audio.playSfx(Sfx::ModalHide);
                if (m_dialogReturnFocus)
                    focusManager().setFocus(m_dialogReturnFocus);
                m_dialogReturnFocus = nullptr;
            }, true},
        },
        0,
        [this]() {
            if (m_dialogReturnFocus)
                focusManager().setFocus(m_dialogReturnFocus);
            m_dialogReturnFocus = nullptr;
        });
    focusManager().setFocus(m_dialog.get());
}

void WiiUMenuApp::deleteCurrentPage() {
    if (!m_grid || m_grid->totalPages() <= 1)
        return;
    m_dialogReturnFocus = nullptr;

    const int page = m_grid->currentPage();
    const int perPage = std::max(1, m_grid->iconsPerPage());

    if (m_openFolderId != 0) {
        auto* folder = m_folderStore.find(m_openFolderId);
        if (!folder)
            return;
        const int pages = std::max(folder->pageCount, m_grid->totalPages());
        folder->titleIds.resize(static_cast<std::size_t>(pages * perPage), 0);
        if (!removeSlotPage(folder->titleIds, page, perPage))
            return;
        folder->pageCount = std::max(1,
            (static_cast<int>(folder->titleIds.size()) + perPage - 1) / perPage);
        if (!saveFoldersOrReport("delete_folder_page"))
            return;

        const int focusPage = std::min(page, folder->pageCount - 1);
        applyDisplayModel(buildOpenFolderModel(m_openFolderId), 0, false);
            m_grid->setPage(focusPage);
        if (m_grid->focusGlobalIndex(focusPage * perPage)) {
            if (auto* cur = m_grid->focusManager().current())
                focusManager().setFocus(cur);
        }
        m_accessibility.announce(nxui::I18n::instance().tr(
            "page.deleted", "Page deleted"), true, true);
        updateCursor();
        return;
    }

    if (!removeSlotPage(m_layoutSlots, page, perPage))
        return;
    m_layoutDirty = true;
    saveMenuLayout();

    const int newPages = std::max(1,
        (static_cast<int>(m_layoutSlots.size()) + perPage - 1) / perPage);
    const int focusPage = std::min(page, newPages - 1);
    applyDisplayModel(buildRootFolderModel(), 0, false);
    m_grid->setPage(focusPage);
    if (m_grid->focusGlobalIndex(focusPage * perPage)) {
        if (auto* cur = m_grid->focusManager().current())
            focusManager().setFocus(cur);
    }
    m_accessibility.announce(nxui::I18n::instance().tr(
        "page.deleted", "Page deleted"), true, true);
    updateCursor();
}

void WiiUMenuApp::deleteAllUnusedPages() {
    if (!m_grid || m_grid->totalPages() <= 1)
        return;
    m_dialogReturnFocus = nullptr;

    const int perPage = std::max(1, m_grid->iconsPerPage());
    const int stayPage = m_grid->currentPage();

    if (m_openFolderId != 0) {
        auto* folder = m_folderStore.find(m_openFolderId);
        if (!folder)
            return;
        // Uninstalled titles still occupy slots in folders.json, so the page
        // looks empty in the UI while pageSlotsEmpty() saw it as occupied —
        // "delete all unused" then no-op'd until a second try. Drop missing
        // titles first so empty pages are actually empty.
        bool purgedMissing = false;
        for (auto& titleId : folder->titleIds) {
            if (titleId == 0)
                continue;
            const bool known = std::any_of(
                m_allApps.begin(), m_allApps.end(),
                [titleId](const AppEntry& app) { return app.titleId == titleId; });
            if (!known) {
                titleId = 0;
                purgedMissing = true;
            }
        }
        const int pages = std::max({
            folder->pageCount,
            m_grid->totalPages(),
            std::max(1, (static_cast<int>(folder->titleIds.size()) + perPage - 1) / perPage)
        });
        folder->titleIds.resize(static_cast<std::size_t>(pages * perPage), 0);

        // Count how many empty pages before stayPage so focus can shift left.
        int removedBefore = 0;
        for (int page = 0; page < stayPage; ++page) {
            if (pageSlotsEmpty(folder->titleIds, page, perPage))
                ++removedBefore;
        }
        const int removed = removeEmptySlotPages(folder->titleIds, perPage);
        const int newPageCount = std::max(1,
            (static_cast<int>(folder->titleIds.size()) + perPage - 1) / perPage);
        // pageCount alone can keep phantom empty pages alive even when titleIds
        // was already compact — always sync it. Also persist purged missing
        // titles even when no page was removed.
        const bool changed = removed > 0 || purgedMissing
            || folder->pageCount != newPageCount;
        folder->pageCount = newPageCount;
        if (!changed)
            return;
        if (!saveFoldersOrReport("delete_unused_folder_pages"))
            return;

        const int focusPage = std::clamp(stayPage - removedBefore, 0, folder->pageCount - 1);
        applyDisplayModel(buildOpenFolderModel(m_openFolderId), 0, false);
            m_grid->setPage(focusPage);
        if (m_grid->focusGlobalIndex(focusPage * perPage)) {
            if (auto* cur = m_grid->focusManager().current())
                focusManager().setFocus(cur);
        }
        m_accessibility.announce(nxui::I18n::instance().tr(
            "page.unused_deleted", "Unused pages deleted"), true, true);
        updateCursor();
        return;
    }

    int removedBefore = 0;
    {
        auto& slots = mutableLayoutSlots();
        const int pages = std::max(1,
            (static_cast<int>(slots.size()) + perPage - 1) / perPage);
        slots.resize(static_cast<std::size_t>(pages * perPage), 0);
        for (int page = 0; page < stayPage; ++page) {
            if (pageSlotsEmpty(slots, page, perPage))
                ++removedBefore;
        }
    }
    const int removed = removeEmptySlotPages(mutableLayoutSlots(), perPage);
    if (removed <= 0)
        return;
    m_layoutDirty = true;
    saveMenuLayout();

    const int newPages = std::max(1,
        (static_cast<int>(mutableLayoutSlots().size()) + perPage - 1) / perPage);
    const int focusPage = std::clamp(stayPage - removedBefore, 0, newPages - 1);
    applyDisplayModel(buildRootFolderModel(), 0, false);
    m_grid->setPage(focusPage);
    if (m_grid->focusGlobalIndex(focusPage * perPage)) {
        if (auto* cur = m_grid->focusManager().current())
            focusManager().setFocus(cur);
    }
    m_accessibility.announce(nxui::I18n::instance().tr(
        "page.unused_deleted", "Unused pages deleted"), true, true);
    updateCursor();
}

bool WiiUMenuApp::flipDynamicLinePage(int dir) {
    if (!m_grid || dir == 0 || m_layoutTransition.kind != LayoutTransitionKind::Idle)
        return false;

    const int perPage = std::max(1, m_grid->iconsPerPage());
    const int focus = m_grid->focusedGlobalIndex();
    if (focus < 0)
        return false;

    const auto& icons = m_grid->allIcons();
    const int totalIcons = static_cast<int>(icons.size());
    if (totalIcons <= 0)
        return false;

    auto nearestFocusable = [&](int prefer) -> int {
        if (prefer < 0) prefer = 0;
        if (prefer >= totalIcons) prefer = totalIcons - 1;
        if (icons[static_cast<std::size_t>(prefer)]
            && icons[static_cast<std::size_t>(prefer)]->isFocusable())
            return prefer;
        for (int dist = 1; dist < totalIcons; ++dist) {
            const int right = prefer + dist;
            if (right < totalIcons && icons[static_cast<std::size_t>(right)]
                && icons[static_cast<std::size_t>(right)]->isFocusable())
                return right;
            const int left = prefer - dist;
            if (left >= 0 && icons[static_cast<std::size_t>(left)]
                && icons[static_cast<std::size_t>(left)]->isFocusable())
                return left;
        }
        return -1;
    };

    // Predictable half-page landmarks: page start, page mid, … last title.
    // Shorter hops than a full page, and always landing on the same spots.
    std::vector<int> landmarks;
    landmarks.reserve(static_cast<std::size_t>(
        (totalIcons + perPage - 1) / perPage * 2 + 1));
    const int totalPages = std::max(1, (totalIcons + perPage - 1) / perPage);
    for (int page = 0; page < totalPages; ++page) {
        const int pageStart = page * perPage;
        const int pageEnd = std::min(totalIcons, pageStart + perPage);
        if (pageStart >= pageEnd)
            break;
        const int start = nearestFocusable(pageStart);
        if (start >= 0
            && (landmarks.empty() || landmarks.back() != start))
            landmarks.push_back(start);
        const int midPrefer = std::min(pageStart + perPage / 2, pageEnd - 1);
        const int mid = nearestFocusable(midPrefer);
        if (mid >= 0 && mid != start
            && (landmarks.empty() || landmarks.back() != mid))
            landmarks.push_back(mid);
    }
    const int last = nearestFocusable(totalIcons - 1);
    if (last >= 0
        && (landmarks.empty() || landmarks.back() != last))
        landmarks.push_back(last);
    if (landmarks.empty())
        return false;

    int best = -1;
    if (dir < 0) {
        for (int i = static_cast<int>(landmarks.size()) - 1; i >= 0; --i) {
            if (landmarks[static_cast<std::size_t>(i)] < focus) {
                best = landmarks[static_cast<std::size_t>(i)];
                break;
            }
        }
    } else {
        for (int landmark : landmarks) {
            if (landmark > focus) {
                best = landmark;
                break;
            }
        }
    }
    if (best < 0 || best == focus)
        return false;

    // Slightly slower than D-pad steps so the half-page glide reads clearly.
    constexpr float kTriggerScrollDuration = 0.48f;
    if (!m_grid->focusGlobalIndex(best, false, kTriggerScrollDuration))
        return false;
    if (auto* focused = m_grid->focusManager().current())
        focusManager().setFocus(focused);

    m_iconStreamer.onPageChanged(best, 1, app().gpu(), app().renderer(),
                                 m_grid->allIcons());
    m_audio.playSfx(Sfx::PageChange);
    updateCursor();
    syncSteamGridDbLogoArea();
    showFocusedSteamGridDbArtwork(false);
    return true;
}

bool WiiUMenuApp::snapGridRowEdge(int dir) {
    if (!m_grid || dir == 0 || m_appLayoutMode == AppLayoutMode::DynamicLine)
        return false;
    const int cols = std::max(1, m_grid->columns());
    const int perPage = std::max(1, m_grid->iconsPerPage());
    const int page = m_grid->currentPage();
    const int focus = m_grid->focusedGlobalIndex();
    if (focus < 0)
        return false;

    const auto& icons = m_grid->allIcons();
    const int totalIcons = static_cast<int>(icons.size());
    if (totalIcons <= 0)
        return false;

    const int local = focus - page * perPage;
    const int row = std::clamp(local / cols, 0, std::max(0, m_grid->rowsPerPage() - 1));
    const int rowStart = page * perPage + row * cols;
    const int rowEnd = std::min(totalIcons - 1, rowStart + cols - 1);

    auto nearestFocusableInRow = [&](int prefer, int lo, int hi) -> int {
        prefer = std::clamp(prefer, lo, hi);
        if (prefer >= 0 && prefer < totalIcons
            && icons[static_cast<std::size_t>(prefer)]
            && icons[static_cast<std::size_t>(prefer)]->isFocusable())
            return prefer;
        for (int dist = 1; dist <= (hi - lo); ++dist) {
            const int right = prefer + dist;
            if (right <= hi && right < totalIcons
                && icons[static_cast<std::size_t>(right)]
                && icons[static_cast<std::size_t>(right)]->isFocusable())
                return right;
            const int left = prefer - dist;
            if (left >= lo
                && icons[static_cast<std::size_t>(left)]
                && icons[static_cast<std::size_t>(left)]->isFocusable())
                return left;
        }
        return -1;
    };

    const int target = (dir < 0)
        ? nearestFocusableInRow(rowStart, rowStart, rowEnd)
        : nearestFocusableInRow(rowEnd, rowStart, rowEnd);
    if (target < 0 || target == focus)
        return false;

    if (!m_grid->focusGlobalIndex(target, true))
        return false;
    if (auto* focused = m_grid->focusManager().current())
        focusManager().setFocus(focused);
    if (m_editMode)
        m_editTargetIndex = target;

    m_iconStreamer.onPageChanged(page, perPage, app().gpu(), app().renderer(),
                                 m_grid->allIcons());
    m_audio.playSfx(Sfx::PageChange);
    updateCursor();
    return true;
}

bool WiiUMenuApp::flipPage(int dir) {
    if (!m_grid || m_grid->isTransitioning())
        return false;
    if (m_layoutTransition.kind != LayoutTransitionKind::Idle)
        return false;
    if (m_appLayoutMode == AppLayoutMode::DynamicLine)
        return flipDynamicLinePage(dir);

    const int p = m_grid->currentPage() + dir;
    if (p < 0 || p >= m_grid->totalPages()) {
        // Already on first/last page: ZL → row start, ZR → row end.
        return snapGridRowEdge(dir);
    }
    if (m_editMode && m_editTargetIndex >= 0) {
        const int perPage = std::max(1, m_grid->iconsPerPage());
        m_editTargetIndex = p * perPage + (m_editTargetIndex % perPage);
        if (m_editTargetIndex >= m_model.count())
            m_editTargetIndex = std::max(0, m_model.count() - 1);
    }
    m_grid->startPageTransition(p);
    m_audio.playSfx(Sfx::PageChange);
    return true;
}

nxui::Rect WiiUMenuApp::wiiuPageArrowRect(int dir) const {
    const float w = m_layoutMetrics.logicalW();
    const float h = m_layoutMetrics.logicalH();
    const float bw = 132.f;
    const float bh = 172.f;
    return {dir < 0 ? 4.f : w - 4.f - bw, h * 0.49f - bh * 0.5f, bw, bh};
}

void WiiUMenuApp::renderWiiUHomeOverlay(nxui::Renderer& ren) {
    if (!m_grid || m_lockViewActive || m_editMode || panelsOwnInput()
        || leaveSplashActive()
        || (m_dialog && m_dialog->isActive())
        || (m_progressDialog && m_progressDialog->isActive())
        || (m_contextMenu && m_contextMenu->isActive())
        || (m_textEntry && m_textEntry->isActive())
        || (m_userSelect && m_userSelect->isActive())
        || (m_settings && m_settings->isActive())
        || (m_themeShop && m_themeShop->isActive())
        || (m_gameOptions && m_gameOptions->isActive())
        || (m_folderOptions && m_folderOptions->isActive())
        || (m_quickSettings && m_quickSettings->isActive())
        || (m_steamGridDbPicker && m_steamGridDbPicker->isActive())
        || (m_wallpaperPicker && m_wallpaperPicker->isActive())
        || (m_localImagePicker && m_localImagePicker->isActive())
        || (m_controllerTest && m_controllerTest->isActive())
        || (m_profileCarousel && m_profileCarousel->isActive())
        || (m_allAppsScreen && m_allAppsScreen->isActive()))
        return;
    const float viewW = ren.layoutWidth();
    const float viewH = ren.layoutHeight();
    const int page = std::clamp(m_grid->currentPage(), 0, 999);
    const int totalPages = std::max(1, m_grid->totalPages());

    // Smooth 0..1 helper shared by the page-dot, arrow and title motion.
    auto smooth01 = [](float x) {
        x = std::clamp(x, 0.f, 1.f);
        return x * x * (3.f - 2.f * x);
    };
    const float uiT = m_homeUiTime;
    const bool sliding = m_grid->isTransitioning();
    const float slideRaw = sliding ? std::clamp(m_grid->slideProgress(), 0.f, 1.f) : 1.f;
    const float slideEase = smooth01(slideRaw);
    const float slideWave = sliding ? std::sin(slideRaw * 3.14159265f) : 0.f;
    const int slideDir = sliding ? m_grid->slideDirection() : 0;
    const int prevPage = std::clamp(page - slideDir, 0, totalPages - 1);

    // Top-centre page dots: wide cyan rounded-square active page and small
    // grey rounded-square inactive slots. Only real pages get dots. The active
    // pill slides from the old page to the new one with the grid and swells
    // slightly mid-slide, so page changes read as one motion.
    {
        constexpr int kSlots = 6;
        const int slotCount = std::min(kSlots, totalPages);
        const float kStep = std::clamp(viewW * 0.031f, 26.f, 42.f);
        const float startX = viewW * 0.5f
            - (kStep * static_cast<float>(slotCount - 1)) * 0.5f;
        const int active = std::clamp(page, 0, totalPages - 1);
        const int windowStart = totalPages > kSlots
            ? std::clamp(active - 2, 0, totalPages - kSlots) : 0;
        for (int slot = 0; slot < slotCount; ++slot) {
            const int idx = windowStart + slot;
            if (idx == active)
                continue;
            const float cx = startX + static_cast<float>(slot) * kStep;
            const bool leaving = sliding && idx == prevPage;
            const float dotA = leaving
                ? 0.78f * (1.f - 0.35f * slideWave) : 0.78f;
            ren.drawRoundedRect({cx - 6.5f, 34.f, 13.f, 13.f},
                                nxui::Color(0.52f, 0.56f, 0.58f, dotA), 3.5f);
            ren.drawRoundedRect({cx - 4.5f, 35.5f, 9.f, 4.f},
                                nxui::Color(1.f, 1.f, 1.f,
                                            0.30f * (leaving ? 1.f - slideWave : 1.f)),
                                2.f);
        }
        float activeX = startX + static_cast<float>(active - windowStart) * kStep;
        if (sliding && prevPage >= windowStart
            && prevPage < windowStart + slotCount) {
            const float prevX = startX
                + static_cast<float>(prevPage - windowStart) * kStep;
            activeX = prevX + (activeX - prevX) * slideEase;
        }
        const float pillW = 28.f + 4.f * slideWave;
        const float pillH = 20.f + 2.f * slideWave;
        const float pillY = 41.f - pillH * 0.5f;
        // Soft cyan halo; brighter while the pill is moving.
        ren.drawRoundedRect({activeX - pillW * 0.5f - 3.f,
                             pillY - 3.f, pillW + 6.f, pillH + 6.f},
                            nxui::Color(0.20f, 0.72f, 0.92f,
                                        0.14f + 0.16f * slideWave), 8.f);
        ren.drawRoundedRect({activeX - pillW * 0.5f, pillY, pillW, pillH},
                            nxui::Color(0.08f, 0.64f, 0.83f, 1.f), 5.f);
        ren.drawRoundedRect({activeX - pillW * 0.5f + 3.f, pillY + 1.5f,
                             pillW - 6.f, 7.f},
                            nxui::Color(0.62f, 0.93f, 1.f, 0.46f), 3.5f);
        ren.drawRoundedRectOutline({activeX - pillW * 0.5f, pillY,
                                    pillW, pillH},
                                   nxui::Color(1.f, 1.f, 1.f, 0.50f),
                                   5.f, 1.2f);
    }

    // Wii U HOME battery: a white glossy capsule at the top-right that matches
    // the avatar card and page-dot chrome, kept clear of the centred dots.
    if (m_config.showHudBattery) {
        constexpr float kPillW = 146.f;
        constexpr float kPillH = 42.f;
        const float dotsHalf = std::clamp(viewW * 0.031f, 26.f, 42.f)
            * static_cast<float>(std::min(6, totalPages) - 1) * 0.5f;
        const float dotsRight = viewW * 0.5f + dotsHalf + 18.f;
        const float edgeX = std::clamp(viewW * 0.038f, 26.f, 50.f);
        const float rightX = viewW - edgeX - kPillW;
        const float pillX = std::min(
            std::max(rightX, dotsRight + 30.f), viewW - kPillW - 12.f);
        const nxui::Rect pill{pillX, 20.f, kPillW, kPillH};
        const float pillR = kPillH * 0.46f;
        // Same glossy white frame as the Wii U avatar card.
        ren.drawRoundedRect({pill.x + 2.f, pill.y + 4.f, pill.width, pill.height},
                            nxui::Color(0.f, 0.f, 0.f, 0.20f), pillR);
        ren.drawRoundedRect(pill,
                            nxui::Color(0.94f, 0.95f, 0.96f, 0.94f), pillR);
        ren.drawRoundedRect(pill.shrunk(2.5f),
                            nxui::Color(0.995f, 0.997f, 1.f, 0.99f),
                            pillR - 2.f);
        ren.drawRoundedRect({pill.x + 7.f, pill.y + 3.f,
                             pill.width - 14.f, 13.f},
                            nxui::Color(1.f, 1.f, 1.f, 0.65f), 6.5f);
        ren.drawRoundedRectOutline(pill.shrunk(0.8f),
                                   nxui::Color(0.f, 0.f, 0.f, 0.24f),
                                   pillR, 1.4f);

        const bool known = m_consoleBatteryKnown;
        const int pct = std::clamp(m_consoleBatteryPercent, 0, 100);
        const float level = known ? static_cast<float>(pct) / 100.f : 0.f;
        const bool low = known && !m_consoleBatteryCharging && pct <= 20;
        const nxui::Color ink(0.24f, 0.28f, 0.32f, 0.96f);
        const nxui::Color chargeFill = low
            ? nxui::Color(0.93f, 0.30f, 0.24f, 1.f)
            : nxui::Color(0.08f, 0.64f, 0.83f, 1.f);

        // Compact Wii U battery: dark slate shell, aqua charge cells, terminal.
        const nxui::Rect shell{pill.x + 15.f, pill.y + 10.f, 54.f, 22.f};
        ren.drawRoundedRect({shell.x - 1.5f, shell.y - 1.5f,
                             shell.width + 3.f, shell.height + 3.f},
                            nxui::Color(0.20f, 0.24f, 0.28f, 0.08f), 5.5f);
        ren.drawRoundedRectOutline(shell, ink, 5.f, 2.f);
        ren.drawRoundedRect({shell.right() + 1.f, shell.y + 6.5f, 4.f, 9.f},
                            ink, 1.8f);
        const nxui::Rect well = shell.shrunk(4.f);
        constexpr int kCells = 4;
        const float cellGap = 2.f;
        const float cellW = (well.width - cellGap * (kCells - 1)) / kCells;
        for (int i = 0; i < kCells; ++i) {
            const nxui::Rect cell{well.x + i * (cellW + cellGap), well.y,
                                  cellW, well.height};
            ren.drawRoundedRect(cell,
                                nxui::Color(0.62f, 0.67f, 0.71f, 0.20f), 2.f);
            const float share = known
                ? std::clamp(level * kCells - static_cast<float>(i), 0.f, 1.f)
                : 0.f;
            if (share > 0.01f) {
                ren.drawRoundedRect({cell.x, cell.y,
                                     std::max(2.f, cell.width * share),
                                     cell.height}, chargeFill, 2.f);
            }
        }
        if (m_consoleBatteryCharging) {
            // Warm amber bolt like the Wii U GamePad charge LED.
            const float pulse = 0.5f + 0.5f * std::sin(uiT * 3.2f);
            const nxui::Rect bolt{shell.x + shell.width * 0.5f - 8.f,
                                  shell.y + 1.5f, 16.f, 19.f};
            switchu::battery_drawing::drawLightningBolt(
                ren, bolt,
                nxui::Color(1.f, 0.80f, 0.26f, 0.96f + 0.04f * pulse),
                nxui::Color(1.f, 0.98f, 0.88f, 0.95f), 1.2f);
        }

        char pctBuf[12] = {};
        if (known)
            std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", pct);
        else
            std::snprintf(pctBuf, sizeof(pctBuf), "--%%");
        const float textScale = 0.56f;
        const nxui::Vec2 ts = m_fontNormal.measure(pctBuf);
        const float textW = ts.x * textScale;
        const float textAreaX = pill.x + 76.f;
        const float textAreaW = pill.width - 76.f - 12.f;
        const float tx = textAreaX + (textAreaW - textW) * 0.5f;
        const float ty = pill.y + (pill.height - ts.y * textScale) * 0.5f - 1.f;
        ren.drawText(pctBuf, {std::round(tx), std::round(ty)}, &m_fontNormal,
                     ink, textScale);
    }

    // Wii U page arrows: a wide frosted rounded arrowhead with a soft pale
    // blue-grey outline, like the GamePad reference image. It is translucent,
    // not a solid white blob, and turns aqua while pressed.
    for (int dir : {-1, 1}) {
        const bool available = dir < 0 ? page > 0 : page + 1 < totalPages;
        if (!available)
            continue;
        const bool pressed = (m_touchWiiUArrow == dir);
        const float breath = 0.5f + 0.5f * std::sin(uiT * 1.7f
                                                    + (dir < 0 ? 0.4f : 2.1f));
        const float nudge = dir * (pressed ? 4.f : 1.0f * breath);
        const float alpha = (1.f - 0.55f * slideWave)
                          * (pressed ? 1.f : 0.96f);
        const nxui::Rect r = wiiuPageArrowRect(dir);
        const nxui::Rect a{r.x + nudge, r.y, r.width, r.height};
        const float cy = a.y + a.height * 0.50f;
        const float tipX = dir > 0 ? a.right() - 6.f : a.x + 6.f;
        const float baseX = tipX - dir * 100.f;
        const float halfH = a.height * 0.44f;
        auto arrowHead = [&](float ox, float oy, const nxui::Color& c,
                             float expand) {
            // Clean triangle only: no corner circles.
            const float bx = baseX + ox - dir * expand;
            const float tx = tipX + ox + dir * expand;
            const float hh = halfH + expand;
            const nxui::Vec2 top{bx, cy - hh + oy};
            const nxui::Vec2 tip{tx, cy + oy};
            const nxui::Vec2 bot{bx, cy + hh + oy};
            ren.drawTriangle(top, tip, bot, c);
        };
        // Soft shadow under the arrowhead.
        arrowHead(4.f, 6.f,
                  nxui::Color(0.10f, 0.16f, 0.22f, 0.15f * alpha), 0.f);
        // Pale blue-grey outline shell, then the frosted white fill.
        const nxui::Color edge = pressed
            ? nxui::Color(0.24f, 0.64f, 0.90f, 0.92f * alpha)
            : nxui::Color(0.58f, 0.66f, 0.74f, 0.78f * alpha);
        const nxui::Color fill = pressed
            ? nxui::Color(0.72f, 0.92f, 1.f, 0.90f * alpha)
            : nxui::Color(1.f, 1.f, 1.f, 0.62f * alpha);
        arrowHead(0.f, 0.f, edge, 2.6f);
        arrowHead(0.f, 0.f, fill, -2.6f);
    }

    // White name bubble above the focused tile, with a small pointer. It eases
    // up and fades in with the selected tile's focus scale instead of popping.
    const int idx = m_grid->focusedGlobalIndex();
    const auto& icons = m_grid->allIcons();
    if (!m_grid->isTransitioning() && idx >= 0
        && idx < static_cast<int>(icons.size())) {
        const auto& icon = icons[static_cast<std::size_t>(idx)];
        if (icon && !icon->title().empty()
            && icon->entryKind() != GridEntryKind::Empty
            && icon->entryKind() != GridEntryKind::WidgetContinuation) {
            const float focusTarget = icon->focusScaleTarget();
            const float focusRaw = focusTarget > 1.001f
                ? std::clamp((icon->focusScaleValue() - 1.f)
                             / (focusTarget - 1.f), 0.f, 1.f)
                : 1.f;
            const float appear = smooth01(focusRaw);
            if (appear > 0.01f) {
                const nxui::Rect tile = icon->rect();
                const std::string& title = icon->title();
                float textScale = 1.10f;
                const nxui::Vec2 ts = m_fontNormal.measure(title);
                float textW = ts.x * textScale;
                const float maxTextW = std::max(140.f, viewW * 0.34f);
                if (textW > maxTextW) {
                    textScale *= maxTextW / textW;
                    textW = maxTextW;
                }
                const float bubbleW = std::max(210.f, textW + 66.f);
                const float bubbleH = std::clamp(viewH * 0.125f, 64.f, 92.f);
                const float tileCx = tile.x + tile.width * 0.5f;
                const float bubbleX = std::clamp(tileCx - bubbleW * 0.5f,
                                                 16.f, std::max(16.f, viewW - bubbleW - 16.f));
                const float bubbleY = std::max(66.f,
                    tile.y - 30.f - bubbleH) + (1.f - appear) * 10.f;
                const float pointerX = std::clamp(tileCx,
                    bubbleX + 34.f, bubbleX + bubbleW - 34.f);
                const float pointerY = bubbleY + bubbleH;
                const float tipY = std::min(tile.y + 2.f, pointerY + 22.f);
                const float A = appear;
                // Soft shadow, white body and downward pointer.
                ren.drawRoundedRect({bubbleX + 2.f, bubbleY + 7.f, bubbleW, bubbleH},
                                    nxui::Color(0.f, 0.f, 0.f, 0.20f * A), 24.f);
                ren.drawTriangle({pointerX - 17.f, pointerY - 2.f + 7.f},
                                 {pointerX + 17.f, pointerY - 2.f + 7.f},
                                 {pointerX, pointerY + 20.f + 7.f},
                                 nxui::Color(0.f, 0.f, 0.f, 0.15f * A));
                ren.drawRoundedRect({bubbleX, bubbleY, bubbleW, bubbleH},
                                    nxui::Color(1.f, 1.f, 1.f, 0.985f * A), 24.f);
                ren.drawRoundedRectOutline({bubbleX, bubbleY, bubbleW, bubbleH},
                                    nxui::Color(0.f, 0.f, 0.f, 0.20f * A), 24.f, 1.6f);
                ren.drawTriangle({pointerX - 17.f, pointerY - 2.f},
                                 {pointerX + 17.f, pointerY - 2.f},
                                 {pointerX, tipY},
                                 nxui::Color(1.f, 1.f, 1.f, 0.985f * A));
                const float textH = ts.y * textScale;
                const float tx = bubbleX + (bubbleW - textW) * 0.5f;
                const float ty = bubbleY + (bubbleH - textH) * 0.5f;
                nxui::Color bubbleText = nxui::Color(0.16f, 0.18f, 0.20f, 0.98f * A);
                if (ren.opacityTintEnabled()) {
                    const auto& t = ren.opacityTint();
                    const float mix = 0.35f;
                    bubbleText = nxui::Color(
                        bubbleText.r + (t.r - bubbleText.r) * mix,
                        bubbleText.g + (t.g - bubbleText.g) * mix,
                        bubbleText.b + (t.b - bubbleText.b) * mix,
                        0.98f * A);
                }
                ren.drawText(title, {tx, ty}, &m_fontNormal, bubbleText, textScale);
            }
        }
    }

    // Small orange HOME badge on the top-left avatar card.
    if (m_profileLock && m_profileLock->isVisible()) {
        const nxui::Rect pr = m_profileLock->rect();
        if (pr.width > 4.f) {
            const nxui::Rect badge{pr.x + pr.width - 22.f, pr.y - 22.f, 32.f, 32.f};
            ren.drawRoundedRect({badge.x + 1.f, badge.y + 2.f, badge.width, badge.height},
                                nxui::Color(0.f, 0.f, 0.f, 0.18f), 7.f);
            ren.drawRoundedRect(badge, nxui::Color(0.96f, 0.50f, 0.10f, 1.f), 7.f);
            ren.drawRoundedRect({badge.x + 3.f, badge.y + 2.5f, badge.width - 6.f,
                                 badge.height * 0.36f},
                                nxui::Color(1.f, 0.82f, 0.62f, 0.30f), 4.f);
            ren.drawRoundedRectOutline(badge, nxui::Color(1.f, 1.f, 1.f, 0.45f), 7.f, 1.3f);
            const float bx = badge.x + badge.width * 0.5f;
            const float by = badge.y + badge.height * 0.5f;
            ren.drawTriangle({bx - 8.5f, by - 0.5f}, {bx + 8.5f, by - 0.5f},
                             {bx, by - 9.5f}, nxui::Color(1.f, 1.f, 1.f, 0.98f));
            ren.drawRect({bx - 5.5f, by - 0.5f, 11.f, 8.5f},
                         nxui::Color(1.f, 1.f, 1.f, 0.98f));
            ren.drawRect({bx - 1.8f, by + 2.f, 3.6f, 5.5f},
                         nxui::Color(0.96f, 0.50f, 0.10f, 1.f));
        }
    }
}

bool WiiUMenuApp::homePointerAllowed() const {
    if (!m_grid || !m_config.showPointer || m_lockViewActive || m_editMode
        || panelsOwnInput() || leaveSplashActive()
        || m_folderCaptureRequested || m_folderClosing
        || (m_launchAnim && m_launchAnim->isPlaying())
        || (m_folderZoom && m_folderZoom->isPlaying())
        || (m_lockScreen && m_lockScreen->isActive())
        || (m_dialog && m_dialog->isActive())
        || (m_progressDialog && m_progressDialog->isActive())
        || (m_contextMenu && m_contextMenu->isActive())
        || (m_textEntry && m_textEntry->isActive())
        || (m_userSelect && m_userSelect->isActive())
        || (m_settings && m_settings->isActive())
        || (m_themeShop && m_themeShop->isActive())
        || (m_gameOptions && m_gameOptions->isActive())
        || (m_folderOptions && m_folderOptions->isActive())
        || (m_quickSettings && m_quickSettings->isActive())
        || (m_steamGridDbPicker && m_steamGridDbPicker->isActive())
        || (m_wallpaperPicker && m_wallpaperPicker->isActive())
        || (m_localImagePicker && m_localImagePicker->isActive())
        || (m_controllerTest && m_controllerTest->isActive())
        || (m_profileCarousel && m_profileCarousel->isActive())
        || (m_allAppsScreen && m_allAppsScreen->isActive()))
        return false;
    return m_navigator.route() == switchu::navigation::Route::Home;
}

int WiiUMenuApp::pointerHoverGlobalIndex(int slot) const {
    if (slot < 0 || slot >= 4 || !homePointerAllowed() || !m_grid)
        return -1;
    const auto& p = m_homePointers[slot];
    if (!p.initialized || m_grid->isTransitioning())
        return -1;
    const int local = m_grid->hitTest(p.pos.x, p.pos.y);
    if (local < 0)
        return -1;
    const int global = m_grid->isDynamicLine()
        ? local
        : m_grid->currentPage() * m_grid->iconsPerPage() + local;
    const auto& icons = m_grid->allIcons();
    if (global < 0 || global >= static_cast<int>(icons.size()))
        return -1;
    auto* icon = icons[static_cast<std::size_t>(global)].get();
    if (!icon || icon->entryKind() == GridEntryKind::Empty
        || icon->entryKind() == GridEntryKind::WidgetContinuation)
        return -1;
    return global;
}

bool WiiUMenuApp::activatePointerHoveredTile(int slot) {
    const int global = pointerHoverGlobalIndex(slot);
    if (global < 0 || !m_grid)
        return false;
    if (!m_grid->focusGlobalIndex(global))
        return false;
    const auto& icons = m_grid->allIcons();
    auto* icon = icons[static_cast<std::size_t>(global)].get();
    if (!icon)
        return false;
    focusManager().setFocus(icon);
    updateCursor();
    icon->activate();
    return true;
}

AppletButton* WiiUMenuApp::pointerShortcutAt(int slot) const {
    if (slot < 0 || slot >= 4 || !homePointerAllowed())
        return nullptr;
    const auto& p = m_homePointers[slot];
    if (!p.initialized)
        return nullptr;
    return m_sidebar.shortcutAt(p.pos.x, p.pos.y);
}

bool WiiUMenuApp::pointerEngagedAt(int slot) const {
    return pointerHoverGlobalIndex(slot) >= 0 || pointerShortcutAt(slot) != nullptr;
}

bool WiiUMenuApp::activatePointerShortcut(int slot) {
    AppletButton* btn = pointerShortcutAt(slot);
    if (!btn)
        return false;
    return btn->activate();
}

void WiiUMenuApp::updateHomePointers(float dt) {
    auto& input = app().input();
    const float viewW = std::max(1.f, m_layoutMetrics.logicalW());
    const float viewH = std::max(1.f, m_layoutMetrics.logicalH());
    const bool allowed = homePointerAllowed();
    input.setPointerOwnsRightStick(allowed && m_grid != nullptr);
    for (int i = 0; i < 4; ++i) {
        auto& p = m_homePointers[i];
        p.pulse = std::max(0.f, p.pulse - dt * 4.5f);
        if (!allowed || !input.controllerConnected(i)) {
            p.vel = {0.f, 0.f};
            p.age = 99.f;
            p.initialized = false;
            p.downReady = false;
            p.gyroRestSec = 0.f;
            p.lastHoveredGlobal = -1;
            p.everMoved = false;
            continue;
        }
        if (!p.initialized) {
            static const float kOffsets[4] = {0.f, -124.f, 124.f, -224.f};
            p.pos = {viewW * 0.5f + kOffsets[i], viewH - 88.f};
            p.vel = {0.f, 0.f};
            p.age = 99.f;
            p.downReady = false;
            // Start with "up" as the vertical axis so left/right turning works
            // at once on boot, before the accelerometer settles on gravity.
            p.downX = 0.f;
            p.downY = 1.f;
            p.downZ = 0.f;
            p.gyroBiasX = p.gyroBiasY = p.gyroBiasZ = 0.f;
            p.gyroRestSec = 0.f;
            p.lastHoveredGlobal = -1;
            p.everMoved = false;
            p.initialized = true;
        }
        float sx = 0.f;
        float sy = 0.f;
        // Optional right-stick pointer control. Stick Y is positive up, while
        // screen Y is positive down, so the vertical axis is flipped.
        input.controllerRightStick(i, sx, sy);
        float mag = std::sqrt(sx * sx + sy * sy);
        constexpr float kDead = 0.14f;
        nxui::Vec2 target{0.f, 0.f};
        bool movingStick = false;
        if (mag > kDead) {
            const float strength = std::clamp((mag - kDead) / (1.f - kDead), 0.f, 1.f);
            const float eased = strength * std::sqrt(strength);
            const float inv = 1.f / mag;
            constexpr float kMaxSpeed = 860.f;
            target.x += sx * inv * eased * kMaxSpeed;
            target.y += -sy * inv * eased * kMaxSpeed;
            movingStick = true;
        }

        // Gyro aiming, like pointing a Wii Remote. The sensor's angular
        // velocity is in turns/second. The accelerometer gives the gravity
        // direction, so turning left or right stays horizontal even when the
        // controller is tilted or the console is held upright.
        float gx = 0.f, gy = 0.f, gz = 0.f;
        float ax = 0.f, ay = 0.f, az = 0.f;
        bool movingGyro = false;
        if (input.controllerGyro(i, gx, gy, gz, ax, ay, az)) {
            const float alen = std::sqrt(ax * ax + ay * ay + az * az);
            // Accept a wider gravity range so motion works right away on boot;
            // the smoothing below filters out short hand accelerations.
            if (alen > 0.50f && alen < 1.60f) {
                const float nx = ax / alen;
                const float ny = ay / alen;
                const float nz = az / alen;
                if (!p.downReady) {
                    p.downX = nx;
                    p.downY = ny;
                    p.downZ = nz;
                    p.downReady = true;
                } else {
                    const float k = std::clamp(dt / 0.25f, 0.f, 1.f);
                    p.downX += (nx - p.downX) * k;
                    p.downY += (ny - p.downY) * k;
                    p.downZ += (nz - p.downZ) * k;
                    const float dl = std::sqrt(p.downX * p.downX
                        + p.downY * p.downY + p.downZ * p.downZ);
                    if (dl > 0.01f) {
                        p.downX /= dl;
                        p.downY /= dl;
                        p.downZ /= dl;
                    }
                }
            }
            // Learn sensor drift only when the controller is really still.
            // A wide limit also ate slow, intended turns as drift.
            const float bwx = gx - p.gyroBiasX;
            const float bwy = gy - p.gyroBiasY;
            const float bwz = gz - p.gyroBiasZ;
            const float wmag = std::sqrt(bwx * bwx + bwy * bwy + bwz * bwz);
            const bool steady = alen > 0.90f && alen < 1.10f;
            if (steady && wmag < 0.012f) { // below about 4 deg/s
                p.gyroRestSec += dt;
                if (p.gyroRestSec > 0.5f) {
                    const float k = std::clamp(dt * 1.2f, 0.f, 1.f);
                    p.gyroBiasX += (gx - p.gyroBiasX) * k;
                    p.gyroBiasY += (gy - p.gyroBiasY) * k;
                    p.gyroBiasZ += (gz - p.gyroBiasZ) * k;
                }
            } else {
                p.gyroRestSec = 0.f;
            }
            const float wx = bwx * 360.f; // degrees/second
            const float wy = bwy * 360.f;
            const float wz = bwz * 360.f;
            auto softRate = [](float r) {
                const float a = std::fabs(r);
                constexpr float kSoft = 3.5f; // deg/s
                if (a >= kSoft)
                    return r;
                const float t = a / kSoft;
                return r * t * t;
            };
            // Turn about world gravity for left/right. Pitch about the local X
            // axis flattened against gravity, so a tilted controller does not
            // leak left/right turns into up/down movement.
            float dx = p.downX, dy = p.downY, dz = p.downZ;
            const float dlen = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dlen > 0.01f) {
                dx /= dlen;
                dy /= dlen;
                dz /= dlen;
            } else {
                dx = 0.f;
                dy = 1.f;
                dz = 0.f;
            }
            const float yawRaw = wx * dx + wy * dy + wz * dz;
            const float rlen = std::sqrt(std::max(0.f, 1.f - dx * dx));
            const float pitchRaw = rlen > 0.25f
                ? (wx * (1.f - dx * dx) - dx * (dy * wy + dz * wz)) / rlen
                : wx;
            const float turnRight = softRate(yawRaw);
            const float pitchUp = softRate(pitchRaw);
            // Left/right turn is more sensitive than up/down tilt so the
            // pointer sweeps across the row with smaller wrist turns.
            constexpr float kYawPxPerDeg = 18.0f;
            constexpr float kPitchPxPerDeg = 11.5f;
            target.x += turnRight * kYawPxPerDeg;
            target.y += -pitchUp * kPitchPxPerDeg;
            movingGyro = std::fabs(turnRight) + std::fabs(pitchUp) > 0.8f;
        }

        // Clamp combined stick and gyro speed so a fast flick stays controllable.
        const float tmag = std::sqrt(target.x * target.x + target.y * target.y);
        constexpr float kMaxAimSpeed = 1900.f;
        if (tmag > kMaxAimSpeed) {
            const float scale = kMaxAimSpeed / tmag;
            target.x *= scale;
            target.y *= scale;
        }
        const bool movingInput = movingStick || movingGyro;
        // Gyro should react at once, like a real Wii Remote. Lower the lag while
        // aiming and brake quickly when the controller stops turning.
        const float response = std::clamp(dt * (movingInput ? 34.f : 22.f), 0.f, 1.f);
        p.vel.x += (target.x - p.vel.x) * response;
        p.vel.y += (target.y - p.vel.y) * response;
        if (!movingInput && std::fabs(p.vel.x) < 4.f) p.vel.x = 0.f;
        if (!movingInput && std::fabs(p.vel.y) < 4.f) p.vel.y = 0.f;
        p.pos.x = std::clamp(p.pos.x + p.vel.x * dt, 22.f, std::max(22.f, viewW - 30.f));
        p.pos.y = std::clamp(p.pos.y + p.vel.y * dt, 22.f, std::max(22.f, viewH - 78.f));
        const float speed = std::sqrt(p.vel.x * p.vel.x + p.vel.y * p.vel.y);
        const bool moving = movingInput || speed > 24.f;
        p.age = moving ? 0.f : std::min(99.f, p.age + dt);
        if (moving)
            p.everMoved = true;

        // Wii-style pointing: moving the hand onto an icon selects it, so the
        // tile under the pointer owns focus (Start prompt, grow and click).
        // Only a changed hover takes focus, so D-pad navigation is not pulled
        // back while the pointer rests over the old icon.
        const int hovered = pointerHoverGlobalIndex(i);
        const bool hoveredChanged = hovered != p.lastHoveredGlobal;
        const bool retakeForPointerMove = moving && hovered >= 0 && m_grid
            && m_grid->focusedGlobalIndex() != hovered;
        if (hoveredChanged || retakeForPointerMove) {
            if (hovered >= 0 && p.everMoved && !m_editMode && m_grid &&
                !m_folderCaptureRequested && m_grid->focusGlobalIndex(hovered)) {
                const auto& icons = m_grid->allIcons();
                if (hovered < static_cast<int>(icons.size()) &&
                    icons[static_cast<std::size_t>(hovered)]) {
                    focusManager().setFocus(
                        icons[static_cast<std::size_t>(hovered)].get());
                    if (m_grid->isDynamicLine()) {
                        m_iconStreamer.onPageChanged(
                            hovered, 1, app().gpu(), app().renderer(),
                            m_grid->allIcons());
                    } else {
                        m_iconStreamer.onPageChanged(
                            m_grid->currentPage(), m_grid->iconsPerPage(),
                            app().gpu(), app().renderer(), m_grid->allIcons());
                    }
                    updateCursor();
                }
            }
            if (hoveredChanged)
                p.lastHoveredGlobal = hovered;
        }

        if (input.controllerButtonDown(i, nxui::Button::A)) {
            if (i == 0) {
                p.pulse = 1.f;
            } else if (activatePointerShortcut(i) || activatePointerHoveredTile(i)) {
                p.pulse = 1.f;
            }
        }
    }
    updatePointerEdgeScroll(dt);
}

void WiiUMenuApp::updatePointerEdgeScroll(float dt) {
    if (m_pointerEdgeCooldown > 0.f)
        m_pointerEdgeCooldown = std::max(0.f, m_pointerEdgeCooldown - dt);
    if (!homePointerAllowed() || !m_grid || m_grid->isTransitioning()) {
        m_pointerEdgeHold = 0.f;
        m_pointerLineStep = 0.f;
        m_pointerEdgeDir = 0;
        return;
    }
    const float viewW = std::max(1.f, m_layoutMetrics.logicalW());
    const float zone = std::clamp(viewW * 0.07f, 56.f, 96.f);
    int bestDir = 0;
    float bestStrength = 0.f;
    for (int i = 0; i < 4; ++i) {
        const auto& p = m_homePointers[i];
        if (!p.initialized || !app().input().controllerConnected(i))
            continue;
        // A pointer resting on a shortcut must not also start edge scrolling.
        if (m_sidebar.shortcutAt(p.pos.x, p.pos.y))
            continue;
        const float leftDist = p.pos.x;
        const float rightDist = viewW - p.pos.x;
        if (leftDist < zone) {
            const float strength = 1.f - leftDist / zone;
            if (strength > bestStrength) {
                bestStrength = strength;
                bestDir = -1;
            }
        }
        if (rightDist < zone) {
            const float strength = 1.f - rightDist / zone;
            if (strength > bestStrength) {
                bestStrength = strength;
                bestDir = 1;
            }
        }
    }
    if (bestDir == 0) {
        m_pointerEdgeHold = 0.f;
        m_pointerLineStep = 0.f;
        m_pointerEdgeDir = 0;
        return;
    }
    if (bestDir != m_pointerEdgeDir) {
        m_pointerEdgeDir = bestDir;
        m_pointerEdgeHold = 0.f;
        m_pointerLineStep = 0.f;
    }
    bestStrength = std::clamp(bestStrength, 0.f, 1.f);
    if (m_grid->isDynamicLine()) {
        // Center line: scroll faster the closer the pointer gets to the edge.
        m_pointerLineStep += dt * (1.6f + 6.5f * bestStrength);
        while (m_pointerLineStep >= 1.f) {
            m_pointerLineStep -= 1.f;
            const int cur = m_grid->focusedGlobalIndex();
            const int count = static_cast<int>(m_grid->allIcons().size());
            const int next = cur + bestDir;
            if (cur < 0 || next < 0 || next >= count)
                break;
            if (!m_grid->focusGlobalIndex(next))
                break;
            m_iconStreamer.onPageChanged(next, 1, app().gpu(), app().renderer(),
                                         m_grid->allIcons());
            if (auto* focused = m_grid->focusManager().current())
                focusManager().setFocus(focused);
            updateCursor();
        }
        return;
    }
    const int page = m_grid->currentPage();
    const int total = std::max(1, m_grid->totalPages());
    const bool can = bestDir > 0 ? page + 1 < total : page > 0;
    if (!can) {
        m_pointerEdgeHold = 0.f;
        return;
    }
    // Page layouts: hold the pointer near the edge to flip one page; the
    // closer the pointer is to the edge, the faster the flip repeats.
    m_pointerEdgeHold += dt;
    const float initial = 0.22f - 0.10f * bestStrength;
    if (m_pointerEdgeHold >= initial && m_pointerEdgeCooldown <= 0.f) {
        flipPageFromEdge(bestDir);
        m_pointerEdgeHold = 0.f;
        m_pointerEdgeCooldown = std::max(0.28f, 0.62f - 0.24f * bestStrength);
    }
}

void WiiUMenuApp::renderHomePointers(nxui::Renderer& ren) {
    if (!homePointerAllowed() || !m_grid)
        return;
    const auto& input = app().input();
    static const nxui::Color kPlayerColors[4] = {
        {0.20f, 0.58f, 0.94f, 1.f},
        {0.96f, 0.32f, 0.30f, 1.f},
        {0.22f, 0.78f, 0.42f, 1.f},
        {0.94f, 0.62f, 0.16f, 1.f},
    };
    const nxui::Color ink(0.05f, 0.06f, 0.08f, 0.95f);
    const nxui::Color glove(1.f, 1.f, 1.f, 0.99f);
    const nxui::Color cuff(0.93f, 0.95f, 0.97f, 1.f);
    const nxui::Color shade(0.80f, 0.84f, 0.90f, 0.42f);

    for (int i = 0; i < 4; ++i) {
        const auto& p = m_homePointers[i];
        if (!input.controllerConnected(i) || !p.initialized)
            continue;
        // Wii U and Wii layouts draw no hover outline ring: Wii U uses the
        // aqua focus body, Wii uses the enlarged tile and name bubble. The
        // other layouts keep their pointer hover ring.
        if (!wiiuHomeLayoutActive() && !wiiHomeLayoutActive()) {
            const int hovered = pointerHoverGlobalIndex(i);
            if (hovered >= 0) {
                const auto& icons = m_grid->allIcons();
                if (hovered < static_cast<int>(icons.size())) {
                    auto* icon = icons[static_cast<std::size_t>(hovered)].get();
                    if (icon) {
                        const nxui::Rect hr = m_grid->gridSpanRect(
                            hovered, std::max(1, icon->gridSpanColumns()),
                            std::max(1, icon->gridSpanRows()));
                        const nxui::Rect outline{hr.x - 3.f, hr.y - 3.f,
                                                 hr.width + 6.f, hr.height + 6.f};
                        const nxui::Color hc = i == 0
                            ? nxui::Color(0.24f, 0.68f, 0.92f, 0.96f)
                            : kPlayerColors[i];
                        ren.drawRoundedRectOutline(outline, hc, 14.f, 3.2f);
                        ren.drawRoundedRectOutline({outline.x + 1.5f, outline.y + 1.5f,
                                                    outline.width - 3.f, outline.height - 3.f},
                                                   nxui::Color(1.f, 1.f, 1.f, 0.55f), 12.f, 1.f);
                    }
                }
            }

            if (auto* sb = pointerShortcutAt(i)) {
                const nxui::Rect br = sb->rect();
                if (br.width > 1.f && br.height > 1.f) {
                    const nxui::Color hc = i == 0
                        ? nxui::Color(0.24f, 0.68f, 0.92f, 0.96f)
                        : kPlayerColors[i];
                    const nxui::Rect ring = br.expanded(3.f);
                    const float rr = std::clamp(std::min(br.width, br.height) * 0.32f
                                                + 3.f, 8.f, 24.f);
                    ren.drawRoundedRectOutline(ring, hc, rr, 3.f);
                }
            }
        }

        const float s = 1.f + p.pulse * 0.045f;
        const float px = p.pos.x;
        const float py = p.pos.y - p.pulse * 2.5f;
        const nxui::Texture* pointerTex = i == 0 ? &m_pointerTex
            : &m_pointerPlayerTex[i - 1];
        if (pointerTex && pointerTex->valid()) {
            // Source images are 96x96 with the fingertip hotspot at (48, 48).
            const float ts = 1.55f * (1.f + p.pulse * 0.05f);
            const nxui::Rect dst{px - 48.f * ts, py - 48.f * ts,
                                 96.f * ts, 96.f * ts};
            if (m_pointerShadowTex.valid()) {
                ren.drawTexture(&m_pointerShadowTex,
                                {dst.x + 3.f, dst.y + 4.f, dst.width, dst.height},
                                nxui::Color(0.f, 0.f, 0.f, 0.34f));
            }
            ren.drawTexture(pointerTex, dst, nxui::Color(1.f, 1.f, 1.f, 1.f));
            continue;
        }
        auto R = [&](float rx, float ry, float rw, float rh) {
            return nxui::Rect{px + rx * s, py + ry * s, rw * s, rh * s};
        };
        struct HandPart { float x, y, w, h, r; };
        const HandPart parts[5] = {
            {-6.5f, 0.f, 13.f, 43.f, 6.5f},   // index finger
            {-15.f, 30.f, 34.f, 36.f, 12.f},   // palm
            {4.f, 25.f, 18.f, 12.f, 5.5f},      // folded finger 1
            {3.f, 36.f, 19.f, 12.f, 5.5f},      // folded finger 2
            {-10.f, 60.f, 25.f, 16.f, 5.5f},    // cuff
        };
        auto handRect = [&](const HandPart& hp, float grow) {
            return nxui::Rect{px + (hp.x - grow) * s, py + (hp.y - grow) * s,
                              (hp.w + grow * 2.f) * s, (hp.h + grow * 2.f) * s};
        };
        // Soft drop shadow under every glove part.
        for (const auto& hp : parts) {
            nxui::Rect r = handRect(hp, 0.f);
            r.x += 4.f;
            r.y += 5.f;
            ren.drawRoundedRect(r, nxui::Color(0.02f, 0.03f, 0.05f, 0.24f),
                                (hp.r + 2.f) * s);
        }
        // Thumb sits behind the palm on the left.
        const nxui::Vec2 thumbA{px - 9.f * s, py + 49.f * s};
        const nxui::Vec2 thumbB{px - 19.f * s, py + 37.f * s};
        ren.drawLine({thumbA.x + 3.f, thumbA.y + 4.f},
                     {thumbB.x + 3.f, thumbB.y + 4.f},
                     nxui::Color(0.02f, 0.03f, 0.05f, 0.24f), 12.f * s);
        ren.drawLine(thumbA, thumbB, ink, 12.f * s);
        ren.drawCircle(thumbA, 6.f * s, ink);
        ren.drawCircle(thumbB, 6.f * s, ink);
        ren.drawLine(thumbA, thumbB, glove, 7.5f * s);
        ren.drawCircle(thumbA, 3.75f * s, glove);
        ren.drawCircle(thumbB, 3.75f * s, glove);
        // Dark outline pass, then the white glove fill pass.
        for (const auto& hp : parts)
            ren.drawRoundedRect(handRect(hp, 2.4f), ink, (hp.r + 2.4f) * s);
        for (const auto& hp : parts) {
            nxui::Color fill = hp.y > 55.f ? cuff : glove;
            ren.drawRoundedRect(handRect(hp, 0.f), fill, hp.r * s);
        }
        // Subtle crease + bottom shading on the palm.
        ren.drawLine({px - 5.f * s, py + 47.f * s}, {px - 5.f * s, py + 59.f * s},
                     shade, 1.8f * s);
        ren.drawRoundedRect(R(-10.f, 54.f, 24.f, 9.f), shade, 4.f * s);
        // Folded-finger seams.
        ren.drawLine({px + 5.f * s, py + 36.f * s}, {px + 18.f * s, py + 36.f * s},
                     nxui::Color(0.05f, 0.06f, 0.08f, 0.55f), 1.6f * s);
        if (i > 0) {
            ren.drawRoundedRect(R(-7.f, 64.f, 19.f, 8.f), kPlayerColors[i], 3.f * s);
            const nxui::Vec2 bc{px + 15.f * s, py + 68.f * s};
            const float br = 10.f * s;
            ren.drawCircle(bc, br + 2.f * s, ink);
            ren.drawCircle(bc, br, kPlayerColors[i]);
            const std::string label = std::to_string(i + 1);
            const nxui::Vec2 ts = m_fontNormal.measure(label);
            const float tsScale = 0.62f * s;
            ren.drawText(label,
                         {bc.x - ts.x * tsScale * 0.5f, bc.y - ts.y * tsScale * 0.5f},
                         &m_fontNormal, nxui::Color(1.f, 1.f, 1.f, 0.98f), tsScale);
        }
    }
}

void WiiUMenuApp::renderWiiHomeOverlay(nxui::Renderer& ren) {
    if (!m_grid || m_lockViewActive || m_editMode || panelsOwnInput()
        || leaveSplashActive()
        || (m_dialog && m_dialog->isActive())
        || (m_progressDialog && m_progressDialog->isActive())
        || (m_contextMenu && m_contextMenu->isActive())
        || (m_textEntry && m_textEntry->isActive())
        || (m_userSelect && m_userSelect->isActive())
        || (m_settings && m_settings->isActive())
        || (m_themeShop && m_themeShop->isActive())
        || (m_gameOptions && m_gameOptions->isActive())
        || (m_folderOptions && m_folderOptions->isActive())
        || (m_quickSettings && m_quickSettings->isActive())
        || (m_steamGridDbPicker && m_steamGridDbPicker->isActive())
        || (m_wallpaperPicker && m_wallpaperPicker->isActive())
        || (m_localImagePicker && m_localImagePicker->isActive())
        || (m_controllerTest && m_controllerTest->isActive())
        || (m_profileCarousel && m_profileCarousel->isActive())
        || (m_allAppsScreen && m_allAppsScreen->isActive()))
        return;
    const float w = ren.layoutWidth();
    const float h = ren.layoutHeight();
    // Reference Wii Menu bar: high shoulders at the screen sides, a smooth
    // S-curve down to the clock valley and a matching rise on the right.
    const float sideY = h * 0.688f;
    const float midY = h * 0.862f;
    auto smoothstep = [](float t) {
        t = std::clamp(t, 0.f, 1.f);
        return t * t * (3.f - 2.f * t);
    };
    auto curveY = [&](float x) {
        const float u = static_cast<float>(std::clamp(x / std::max(1.f, w), 0.f, 1.f));
        if (u < 0.225f) return sideY;
        if (u < 0.365f) return sideY + (midY - sideY) * smoothstep((u - 0.225f) / 0.140f);
        if (u < 0.755f) return midY;
        if (u < 0.905f) return midY + (sideY - midY) * smoothstep((u - 0.755f) / 0.150f);
        return sideY;
    };
    auto fillBar = [&](float offY, const nxui::Color& c) {
        nxui::Vec2 poly[40];
        int n = 0;
        constexpr int kSteps = 28;
        for (int i = 0; i <= kSteps; ++i) {
            const float x = w * static_cast<float>(i) / static_cast<float>(kSteps);
            poly[n++] = {x, curveY(x) + offY};
        }
        poly[n++] = {w, h};
        poly[n++] = {0.f, h};
        ren.drawPolygon(poly, n, c);
    };
    fillBar(0.f, nxui::Color(0.815f, 0.830f, 0.860f, 1.f));
    fillBar(11.f, nxui::Color(0.962f, 0.970f, 0.985f, 1.f));
    fillBar(17.f, nxui::Color(0.925f, 0.940f, 0.962f, 0.55f));
    ren.drawGradientRect({0.f, h * 0.935f, w, h * 0.065f},
                         nxui::Color(0.86f, 0.88f, 0.91f, 0.f),
                         nxui::Color(0.78f, 0.82f, 0.87f, 0.34f));
    // Thin blue piping with a white inner highlight along the top edge.
    constexpr int kPipeSteps = 28;
    auto curveLine = [&](float offY, const nxui::Color& c, float th) {
        nxui::Vec2 prev{0.f, curveY(0.f) + offY};
        for (int i = 1; i <= kPipeSteps; ++i) {
            const float x = w * static_cast<float>(i) / static_cast<float>(kPipeSteps);
            const nxui::Vec2 p{x, curveY(x) + offY};
            ren.drawLine(prev, p, c, th);
            prev = p;
        }
    };
    const float pipeBreath = 0.5f + 0.5f * std::sin(m_homeUiTime * 0.9f);
    curveLine(-3.5f, nxui::Color(0.20f, 0.25f, 0.30f, 0.16f), 6.f);
    curveLine(0.5f, nxui::Color(0.40f, 0.76f, 0.90f, 0.90f + 0.08f * pipeBreath), 2.8f);
    curveLine(2.9f, nxui::Color(1.f, 1.f, 1.f, 0.66f + 0.10f * pipeBreath), 2.0f);
    // A soft glint travels along the blue piping so the Wii bar feels alive.
    {
        const float glintX = w * (0.08f + 0.84f *
            (0.5f + 0.5f * std::sin(m_homeUiTime * 0.42f)));
        const float span = std::max(40.f, w * 0.085f);
        for (int i = 0; i < kPipeSteps; ++i) {
            const float x0 = w * static_cast<float>(i) / static_cast<float>(kPipeSteps);
            const float x1 = w * static_cast<float>(i + 1) / static_cast<float>(kPipeSteps);
            const float xm = (x0 + x1) * 0.5f;
            float a = std::clamp(1.f - std::fabs(xm - glintX) / span, 0.f, 1.f);
            a *= a;
            if (a < 0.03f)
                continue;
            ren.drawLine({x0, curveY(x0) + 0.2f}, {x1, curveY(x1) + 0.2f},
                         nxui::Color(0.86f, 0.98f, 1.f, 0.78f * a), 2.4f);
        }
    }

    // Left circular Wii button, close to the bottom-left corner. Real Wii
    // Menu circles have a thin bright blue ring around a pale grey disc.
    const nxui::Vec2 wiiBtn{w * 0.075f, h * 0.878f};
    const float btnR = std::clamp(h * 0.087f, 40.f, 66.f);
    auto roundButton = [&](const nxui::Vec2& c, float r) {
        ren.drawCircle({c.x, c.y + r * 0.07f}, r * 1.02f,
                       nxui::Color(0.30f, 0.34f, 0.38f, 0.16f));
        ren.drawCircle(c, r, nxui::Color(0.985f, 0.990f, 0.995f, 0.97f));
        ren.drawCircle(c, r - 2.2f, nxui::Color(0.40f, 0.72f, 0.88f, 0.95f));
        ren.drawCircle({c.x, c.y + 0.5f}, r - 5.0f,
                       nxui::Color(0.83f, 0.87f, 0.90f, 0.98f));
        ren.drawCircle({c.x, c.y - r * 0.05f}, r - 7.0f,
                       nxui::Color(0.94f, 0.96f, 0.97f, 0.96f));
        ren.drawCircle({c.x, c.y - r * 0.30f}, r * 0.48f,
                       nxui::Color(1.f, 1.f, 1.f, 0.40f));
    };
    roundButton(wiiBtn, btnR);
    {
        const std::string label = "Wii";
        const float sc = btnR / 63.f * 0.70f;
        const nxui::Vec2 ts = m_fontNormal.measure(label);
        ren.drawText(label,
                     {wiiBtn.x - ts.x * sc * 0.5f, wiiBtn.y - ts.y * sc * 0.5f},
                     &m_fontNormal, nxui::Color(0.42f, 0.50f, 0.54f, 0.96f), sc);
    }

    // White SD card icon just right of the Wii button.
    {
        const float cardW = btnR * 0.55f;
        const float cardH = btnR * 0.78f;
        const nxui::Rect card{w * 0.150f - cardW * 0.5f,
                              h * 0.878f - cardH * 0.5f, cardW, cardH};
        ren.drawRoundedRect({card.x - 2.f, card.y + 3.f, card.width + 4.f,
                             card.height + 3.f},
                            nxui::Color(0.12f, 0.18f, 0.24f, 0.18f), 5.f);
        ren.drawRoundedRect({card.x - 2.f, card.y - 2.f, card.width + 4.f,
                             card.height + 4.f},
                            nxui::Color(0.62f, 0.66f, 0.70f, 0.55f), 5.f);
        ren.drawRoundedRect(card, nxui::Color(0.965f, 0.972f, 0.982f, 1.f), 4.f);
        ren.drawRoundedRect({card.x + 2.5f, card.y + 2.5f,
                             card.width - 5.f, card.height * 0.40f},
                            nxui::Color(1.f, 1.f, 1.f, 0.75f),
                            std::max(2.f, card.width * 0.10f));
        ren.drawRoundedRect({card.x + card.width * 0.22f,
                             card.y + card.height * 0.42f,
                             card.width * 0.56f, card.height * 0.42f},
                            nxui::Color(0.72f, 0.84f, 0.93f, 0.85f),
                            std::max(2.f, card.width * 0.09f));
        const nxui::Vec2 sd = m_fontSmall.measure("SD");
        const float sc = sd.x > 0.f
            ? (card.width * 0.44f) / sd.x : 0.30f;
        ren.drawText("SD",
                     {card.x + (card.width - sd.x * sc) * 0.5f,
                      card.y + card.height * 0.63f - sd.y * sc * 0.5f},
                     &m_fontSmall, nxui::Color(0.25f, 0.48f, 0.70f, 0.95f), sc);
    }

    // Centred clock: segmented digits above the bar valley, date below inside
    // the bar, with a small AM/PM at the baseline, like the Wii Menu.
    {
        const std::time_t now = std::time(nullptr);
        std::tm local{};
#ifdef _WIN32
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        int hour12 = local.tm_hour % 12;
        if (hour12 == 0) hour12 = 12;
        const char* ampm = local.tm_hour < 12 ? "AM" : "PM";
        static const char* wd[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
        char dateBuf[32];
        std::snprintf(dateBuf, sizeof(dateBuf), "%s %d/%d",
                      wd[std::clamp(local.tm_wday, 0, 6)], local.tm_mon + 1,
                      local.tm_mday);
        const std::string hourStr = std::to_string(hour12);
        const std::string dateStr(dateBuf);
        const nxui::Color ink(0.40f, 0.42f, 0.45f, 0.98f);
        const nxui::Color inkShade(0.25f, 0.27f, 0.30f, 0.16f);

        // Rounded LCD-style segments like the picture: soft capsules with
        // round ends and small corner gaps, not sharp line sticks.
        auto segH = [&](float x, float yy, float len, float th,
                        const nxui::Color& c) {
            ren.drawRoundedRect({x, yy - th * 0.5f, len, th}, c, th * 0.5f);
        };
        auto segV = [&](float xx, float y0, float y1, float th,
                        const nxui::Color& c) {
            ren.drawRoundedRect({xx - th * 0.5f, y0, th, y1 - y0}, c,
                                th * 0.5f);
        };
        auto drawSevenSeg = [&](int digit, float x, float y, float dW,
                                float dH, float th, const nxui::Color& c) {
            static constexpr int kMasks[10] =
                {63, 6, 91, 79, 102, 109, 125, 7, 127, 111};
            const int m = kMasks[std::clamp(digit, 0, 9)];
            const float mid = y + dH * 0.5f;
            const float gapH = th * 0.30f;
            const float hx = x + th * 0.92f;
            const float hw = dW - th * 1.84f;
            const float vTop0 = y + th * 0.95f;
            const float vSplit = th * 0.62f;
            auto hseg = [&](float yy) { segH(hx, yy, hw, th, c); };
            if (m & 1) hseg(y + th * 0.5f);
            if (m & 64) hseg(mid);
            if (m & 8) hseg(y + dH - th * 0.5f);
            if (m & 32) segV(x + th * 0.5f, vTop0, mid - vSplit, th, c);
            if (m & 16) segV(x + th * 0.5f, mid + vSplit, y + dH - vTop0, th, c);
            if (m & 2) segV(x + dW - th * 0.5f, vTop0, mid - vSplit, th, c);
            if (m & 4) segV(x + dW - th * 0.5f, mid + vSplit, y + dH - vTop0, th, c);
            (void)gapH;
        };

        const float dh = std::clamp(h * 0.125f, 60.f, 96.f);
        const float dW = dh * 0.56f;
        const float th = dh * 0.145f;
        const float gap = dW * 0.18f;
        const float colonW = dW * 0.42f;
        const int hourDigits = static_cast<int>(hourStr.size());
        const float timeW = static_cast<float>(hourDigits + 2) * dW + colonW
            + static_cast<float>(hourDigits + 2) * gap;
        const nxui::Vec2 asz = m_fontNormal.measure(ampm);
        const float amScale = asz.y > 0.f ? (dh * 0.24f) / asz.y : 0.45f;
        const float amGap = dW * 0.34f;
        // Centre the digits themselves; AM/PM hangs to the right like the
        // real Wii Menu clock.
        const float startX = w * 0.5f - timeW * 0.5f;
        const float timeY = midY - dh + 3.f;
        auto drawTime = [&](float ox, float oy, const nxui::Color& c) {
            float cx = startX + ox;
            for (int i = 0; i < hourDigits; ++i) {
                drawSevenSeg(hourStr[static_cast<std::size_t>(i)] - '0',
                             cx, timeY + oy, dW, dh, th, c);
                cx += dW + gap;
            }
            const float dot = th * 1.05f;
            for (float frac : {0.34f, 0.66f}) {
                ren.drawRoundedRect({cx + colonW * 0.5f - dot * 0.5f + ox,
                                     timeY + oy + dh * frac - dot * 0.5f,
                                     dot, dot}, c, dot * 0.45f);
            }
            cx += colonW + gap;
            drawSevenSeg((local.tm_min / 10) % 10, cx, timeY + oy,
                         dW, dh, th, c);
            cx += dW + gap;
            drawSevenSeg(local.tm_min % 10, cx, timeY + oy,
                         dW, dh, th, c);
        };
        drawTime(0.f, 2.5f, inkShade);
        drawTime(0.f, 0.f, ink);
        ren.drawText(ampm,
                     {startX + timeW + amGap, timeY + dh - asz.y * amScale},
                     &m_fontNormal, ink, amScale);

        const nxui::Vec2 dsz = m_fontNormal.measure(dateStr);
        const float dateScale = dsz.y > 0.f
            ? (dh * 0.40f) / dsz.y : 0.90f;
        ren.drawText(dateStr,
                     {w * 0.5f - dsz.x * dateScale * 0.5f,
                      midY + (h - midY) * 0.24f},
                     &m_fontNormal, ink, dateScale);
    }

    // Right circular mail button near the bottom-right corner.
    {
        const nxui::Vec2 mailBtn{w - w * 0.077f, h * 0.878f};
        roundButton(mailBtn, btnR);
        const float ew = btnR * 1.02f;
        const float eh = btnR * 0.70f;
        const nxui::Rect env{mailBtn.x - ew * 0.5f, mailBtn.y - eh * 0.5f, ew, eh};
        ren.drawRoundedRect({env.x - 1.5f, env.y - 1.5f, env.width + 3.f,
                             env.height + 3.f},
                            nxui::Color(0.55f, 0.60f, 0.64f, 0.55f), 4.f);
        ren.drawRoundedRect(env, nxui::Color(0.82f, 0.85f, 0.88f, 1.f), 3.f);
        ren.drawTriangle({env.x + 2.f, env.y + 2.f},
                         {env.x + env.width - 2.f, env.y + 2.f},
                         {env.x + env.width * 0.5f, env.y + env.height * 0.62f},
                         nxui::Color(0.64f, 0.68f, 0.72f, 1.f));
        ren.drawLine({env.x + 3.f, env.y + env.height - 3.f},
                     {env.x + env.width * 0.5f, env.y + env.height * 0.42f},
                     nxui::Color(0.93f, 0.95f, 0.97f, 0.95f), 1.6f);
        ren.drawLine({env.x + env.width - 3.f, env.y + env.height - 3.f},
                     {env.x + env.width * 0.5f, env.y + env.height * 0.42f},
                     nxui::Color(0.93f, 0.95f, 0.97f, 0.95f), 1.6f);
    }
    // Wii page arrows: flat blue chevrons at the screen edges like the picture.
    const int page = m_grid->currentPage();
    const int totalPages = std::max(1, m_grid->totalPages());
    for (int dir : {-1, 1}) {
        const bool available = dir < 0 ? page > 0 : page + 1 < totalPages;
        if (!available)
            continue;
        const float breath = 0.5f + 0.5f * std::sin(m_homeUiTime * 1.7f
                                                    + (dir < 0 ? 0.4f : 2.1f));
        const float ax = w * 0.5f + dir * (w * 0.5f - 34.f + dir * (2.f * breath));
        const float ay = h * 0.44f;
        const float s = 15.f;
        const nxui::Vec2 tip{ax + dir * s, ay};
        const nxui::Vec2 top{ax - dir * s * 0.55f, ay - s * 1.25f};
        const nxui::Vec2 bot{ax - dir * s * 0.55f, ay + s * 1.25f};
        ren.drawTriangle({top.x + 2.f, top.y + 3.f},
                         {bot.x + 2.f, bot.y + 3.f},
                         {tip.x + 2.f, tip.y + 3.f},
                         nxui::Color(0.10f, 0.16f, 0.22f, 0.20f));
        ren.drawTriangle(top, bot, tip,
                         nxui::Color(0.36f, 0.72f, 0.95f, 0.90f));
        ren.drawTriangle({top.x + dir * 2.f, top.y + 3.f},
                         {bot.x + dir * 2.f, bot.y - 3.f},
                         {tip.x - dir * 3.f, tip.y},
                         nxui::Color(0.78f, 0.92f, 1.f, 0.80f));
    }

    // Focused channel name: white rounded bubble with a thin grey edge and
    // soft shadow, sitting across the bottom of the enlarged tile like the
    // Wii Menu channel title in the picture.
    if (!m_grid->isTransitioning()) {
        const int idx = m_grid->focusedGlobalIndex();
        const auto& icons = m_grid->allIcons();
        if (idx >= 0 && idx < static_cast<int>(icons.size())) {
            const auto& icon = icons[static_cast<std::size_t>(idx)];
            if (icon && !icon->title().empty()
                && icon->entryKind() != GridEntryKind::Empty
                && icon->entryKind() != GridEntryKind::WidgetContinuation) {
                const float focusTarget = icon->focusScaleTarget();
                const float focusRaw = focusTarget > 1.001f
                    ? std::clamp((icon->focusScaleValue() - 1.f)
                                 / (focusTarget - 1.f), 0.f, 1.f)
                    : 1.f;
                const float appear = smoothstep(focusRaw);
                if (appear > 0.01f) {
                    const nxui::Rect tile = icon->focusRect();
                    const std::string& title = icon->title();
                    const float bubbleH = std::clamp(h * 0.066f, 38.f, 54.f);
                    const nxui::Vec2 ts = m_fontNormal.measure(title);
                    float textScale = ts.y > 0.f
                        ? (bubbleH * 0.46f) / ts.y : 0.95f;
                    float textW = ts.x * textScale;
                    const float maxTextW = std::max(160.f, w * 0.30f);
                    if (textW > maxTextW) {
                        textScale *= maxTextW / textW;
                        textW = maxTextW;
                    }
                    const float bubbleW = textW + bubbleH * 1.45f;
                    const float cx = tile.x + tile.width * 0.5f;
                    const float bubbleX = std::clamp(cx - bubbleW * 0.5f,
                        14.f, std::max(14.f, w - bubbleW - 14.f));
                    const float bubbleY = tile.y + tile.height
                        - bubbleH * 0.62f + (1.f - appear) * 8.f;
                    const float rr = bubbleH * 0.42f;
                    const float A = appear;
                    ren.drawRoundedRect({bubbleX + 2.f, bubbleY + 4.f,
                                         bubbleW, bubbleH},
                        nxui::Color(0.f, 0.f, 0.f, 0.22f * A), rr);
                    ren.drawRoundedRect({bubbleX, bubbleY, bubbleW, bubbleH},
                        nxui::Color(0.995f, 0.997f, 1.f, 0.985f * A), rr);
                    ren.drawRoundedRectOutline({bubbleX, bubbleY,
                                                bubbleW, bubbleH},
                        nxui::Color(0.42f, 0.46f, 0.52f, 0.78f * A),
                        rr, 1.4f);
                    ren.drawRoundedRect({bubbleX + 4.f, bubbleY + 2.f,
                                         std::max(0.f, bubbleW - 8.f),
                                         bubbleH * 0.38f},
                        nxui::Color(1.f, 1.f, 1.f, 0.55f * A),
                        std::max(2.f, rr - 3.f));
                    const float textH = ts.y * textScale;
                    ren.drawText(title,
                        {bubbleX + (bubbleW - textW) * 0.5f,
                         bubbleY + (bubbleH - textH) * 0.5f},
                        &m_fontNormal,
                        nxui::Color(0.16f, 0.17f, 0.19f, 0.98f * A),
                        textScale);
                }
            }
        }
    }

    // Shortcut icons sit on the top edge, over the wall, drawn last.
    m_sidebar.renderWiiShortcuts(ren);
}

void WiiUMenuApp::renderDeletePageButton(nxui::Renderer& ren) {
    if (m_deletePageShow <= 0.002f)
        return;
    if ((m_dialog && m_dialog->isActive()) ||
        (m_progressDialog && m_progressDialog->isActive()) ||
        (m_contextMenu && m_contextMenu->isActive()) ||
        (m_textEntry && m_textEntry->isActive()) ||
        (m_userSelect && m_userSelect->isActive()) ||
        (m_settings && m_settings->isActive()) ||
        (m_themeShop && m_themeShop->isActive()) ||
        (m_gameOptions && m_gameOptions->isActive()) ||
        (m_folderOptions && m_folderOptions->isActive()) ||
        (m_quickSettings && m_quickSettings->isActive()) ||
        (m_steamGridDbPicker && m_steamGridDbPicker->isActive()) ||
        (m_wallpaperPicker && m_wallpaperPicker->isActive()) ||
        (m_localImagePicker && m_localImagePicker->isActive()) ||
        (m_profileCarousel && m_profileCarousel->isActive()))
        return;

    const float e = m_deletePageShow * m_deletePageShow * (3.f - 2.f * m_deletePageShow);
    const nxui::Rect base = deletePageButtonRect();
    const float grow = 0.10f * m_deletePageHold;
    const float scale = 1.f + grow;
    const float cx = base.x + base.width * 0.5f;
    const float cy = base.y + base.height * 0.5f;
    const float ring = std::min(base.width, base.height) * 0.42f * scale;

    ren.drawCircle({cx, cy + 2.f}, ring,
                   nxui::Color(0.02f, 0.04f, 0.06f, 0.32f * e), 28);
    ren.drawCircle({cx, cy}, ring,
                   m_homeChrome.panelBase.withAlpha(0.88f * e), 28);
    ren.drawCircle({cx, cy}, ring - 1.6f,
                   m_homeChrome.panelHighlight.withAlpha(0.10f * e), 28);

    // Empty-page hint. The ring only explains that the page can be deleted;
    // it never said why the page is blank or how to fill it.
    if (!m_loadedRegularFontPath.empty()) {
        const auto& emptyI18n = nxui::I18n::instance();
        const std::string emptyTitle = emptyI18n.tr("home.empty_page_title",
                                                    "This page is empty");
        const std::string emptyHint = emptyI18n.tr(
            "home.empty_page_hint", "Press + to add a game, or - to remove this page");
        const float emptyTitleW = m_fontNormal.measure(emptyTitle).x * 0.95f;
        const float emptyHintW = m_fontSmall.measure(emptyHint).x * 0.80f;
        const float emptyY = cy + ring + 30.f;
        ren.drawText(emptyTitle, {cx - emptyTitleW * 0.5f, emptyY}, &m_fontNormal,
                     m_homeChrome.textPrimary.withAlpha(0.92f * e), 0.95f);
        ren.drawText(emptyHint, {cx - emptyHintW * 0.5f, emptyY + 34.f}, &m_fontSmall,
                     m_homeChrome.textPrimary.withAlpha(0.66f * e), 0.80f);
    }

    const float bar = ring * 0.92f;
    const float thick = std::max(2.f, ring * 0.17f);
    const nxui::Color ink = m_homeChrome.textPrimary.withAlpha(0.92f * e);
    ren.drawRoundedRect({cx - bar * 0.5f, cy - thick * 0.5f, bar, thick},
                        ink, thick * 0.5f);

    if (m_deletePageHold > 0.002f) {
        constexpr int kSegments = 44;
        const float rr = ring + 3.5f;
        const int lit = std::max(1, (int)std::ceil(kSegments * m_deletePageHold));
        const nxui::Color arc = m_theme.cursorNormal.withAlpha(0.95f * e);
        for (int i = 0; i < lit; ++i) {
            const float a0 = -1.5707963f + 6.2831853f * (float)i / kSegments;
            const float a1 = -1.5707963f + 6.2831853f * (float)(i + 1) / kSegments;
            ren.drawLine({cx + std::cos(a0) * rr, cy + std::sin(a0) * rr},
                         {cx + std::cos(a1) * rr, cy + std::sin(a1) * rr},
                         arc, 3.f);
        }
    }

    // Match the on-screen −: Minus glyph sits under the circle (hold to delete).
    constexpr float kGlyphScale = 0.70f;
    const std::string glyph = buttonGlyph(nxui::Button::Minus);
    const nxui::Vec2 gs = m_fontIcons.measure(glyph);
    ren.drawText(glyph, {cx - gs.x * kGlyphScale * 0.5f, cy + ring + 6.f},
                 &m_fontIcons, m_homeChrome.textPrimary.withAlpha(0.9f * e), kGlyphScale);
}

void WiiUMenuApp::onRender(nxui::Renderer& ren) {
    if (m_folderCaptureRequested) {
        if (ren.gpu().offscreenReady()) {
            // Cache one complete HOME frame, then use the fork's compact,
            // overlapping blur kernel. Keeping the sample spread below 2.5
            // avoids the visible square lattice produced by wide taps.
            ren.captureToOffscreen(false);
            ren.applyBlur(2.5f, 2);
            ren.copyOffscreen(0, 2);
        }
        m_folderCaptureRequested = false;
        m_folderCaptureReady = true;
    }
    if (m_fastReturnStartupTick != 0) {
        const auto elapsedMs = static_cast<unsigned long>(
            armTicksToNs(armGetSystemTick() - m_fastReturnStartupTick) / 1'000'000ULL);
        DebugLog::log("[first-frame] fast HOME return rendered in %lums", elapsedMs);
        m_fastReturnStartupTick = 0;
    }
    // Screen treatment: a flat veil first, then an edge vignette so the middle
    // of the grid stays the brightest part of the frame.
    {
        // Scrims and vignette cover whatever the live logical canvas is; the
        // landscape constants left the bottom half of a portrait HOME unshaded.
        const float viewW = ren.layoutWidth();
        const float viewH = ren.layoutHeight();
        const int dimPct = std::clamp(m_config.wallpaperDim, 0, 100);
        if (dimPct > 0) {
            // Flat veil at reduced weight plus a top / bottom scrim. A single
            // flat layer darkened the artwork evenly, which flattened the
            // wallpaper and still left the clock band fighting bright art.
            const float strength = static_cast<float>(dimPct) / 100.f;
            const float flat = strength * 0.34f;
            const float scrim = strength * 0.42f;
            ren.drawRect({0, 0, viewW, viewH}, nxui::Color(0, 0, 0, flat));
            ren.drawGradientRect({0.f, 0.f, viewW, 190.f},
                                 nxui::Color(0.f, 0.f, 0.f, scrim),
                                 nxui::Color(0.f, 0.f, 0.f, 0.f));
            ren.drawGradientRect({0.f, viewH - 220.f, viewW, 220.f},
                                 nxui::Color(0.f, 0.f, 0.f, 0.f),
                                 nxui::Color(0.f, 0.f, 0.f, scrim * 1.1f));
        }
        const int vigPct = std::clamp(m_config.vignetteStrength, 0, 100);
        if (vigPct > 0) {
            // True gradients, not strips. Four full-width/height bands built from
            // the renderer's gradient quads, two linear halves each to approximate
            // a (1-t)^2 ramp. Nothing is quantised into steps, so there is no
            // banding and no seam rows to see - the old version stacked 16 (then
            // 44) rectangles whose overlaps composited the same pixels twice.
            // The bands intentionally overlap at the corners: the two falloffs
            // multiply there, so the corners end up darkest the way a vignette
            // should be, instead of leaving a visible rectangular frame.
            const float strength = static_cast<float>(vigPct) / 100.f;
            const float edgeAlpha = strength * 0.30f;
            const float midAlpha = edgeAlpha * 0.25f;   // (1 - 0.5)^2
            constexpr float kHalf = 88.f;              // 176 px of reach per side
            const nxui::Color clear(0.f, 0.f, 0.f, 0.f);
            const nxui::Color edge(0.f, 0.f, 0.f, edgeAlpha);
            const nxui::Color mid(0.f, 0.f, 0.f, midAlpha);
            ren.drawGradientRect({0.f, 0.f, viewW, kHalf}, edge, mid);
            ren.drawGradientRect({0.f, kHalf, viewW, kHalf}, mid, clear);
            ren.drawGradientRect({0.f, viewH - kHalf * 2.f, viewW, kHalf}, clear, mid);
            ren.drawGradientRect({0.f, viewH - kHalf, viewW, kHalf}, mid, edge);
            ren.drawGradientRectH({0.f, 0.f, kHalf, viewH}, edge, mid);
            ren.drawGradientRectH({kHalf, 0.f, kHalf, viewH}, mid, clear);
            ren.drawGradientRectH({viewW - kHalf * 2.f, 0.f, kHalf, viewH}, clear, mid);
            ren.drawGradientRectH({viewW - kHalf, 0.f, kHalf, viewH}, mid, edge);
        }
    }
    if (m_returnFadeTimer > 0.f) {
        float alpha = m_returnFadeTimer / kReturnFadeInDur;
        ren.drawRect({0, 0, ren.layoutWidth(), ren.layoutHeight()},
                     nxui::Color(0, 0, 0, alpha));
    }
    if (m_tutorialStartupFadeTimer > 0.f &&
        (m_tutorialStartupFadeDeadlineTick == 0 ||
         armGetSystemTick() < m_tutorialStartupFadeDeadlineTick)) {
        float t = std::clamp(m_tutorialStartupFadeTimer / kTutorialStartupFadeDur, 0.f, 1.f);
        float alpha = nxui::Easing::outCubic(t);
        ren.drawRect({0, 0, ren.layoutWidth(), ren.layoutHeight()},
                     nxui::Color(1.f, 1.f, 1.f, alpha));
    } else if (m_tutorialStartupFadeTimer > 0.f) {
        m_tutorialStartupFadeTimer = 0.f;
        m_tutorialStartupFadeDeadlineTick = 0;
    }

    if (m_touchHitIndex >= 0 && !m_touchOnFocused && app().input().isTouching()) {
        // Runs every frame while a finger is down; do not allocate a page list.
        auto* icon = m_grid ? m_grid->pageIconAt(m_touchHitIndex) : nullptr;
        if (icon) {
            nxui::Rect r = icon->focusRect();
            float cr = icon->cornerRadius();
            ren.drawRoundedRect(r, nxui::Color(1.f, 1.f, 1.f, 0.18f), cr);
        }
    }


    // Final topmost pass for move-mode ghost.
    if (m_editMode && m_editGhostIcon) {
        const nxui::Rect gr = m_editGhostIcon->rect();
        ren.drawRoundedRect({gr.x + 2.f, gr.y + 12.f, gr.width, gr.height},
                            nxui::Color(0.02f, 0.04f, 0.06f, 0.32f),
                            m_editGhostIcon->cornerRadius() + 2.f);
        m_editGhostIcon->render(ren);
    }

    const bool onHome = m_navigator.route() == switchu::navigation::Route::Home;
    const bool wiiuHome = wiiuHomeLayoutActive() && onHome;
    const bool wiiHome = wiiHomeLayoutActive() && onHome;
    if (wiiuHome)
        renderWiiUHomeOverlay(ren);
    if (wiiHome)
        renderWiiHomeOverlay(ren);
    if (!m_lockViewActive) {
        if (!wiiuHome && !wiiHome)
            renderDeletePageButton(ren);
        if (m_config.actionHintStyle == "panel") {
            if (!wiiuHome && !wiiHome) renderActionHintPanel(ren);
        } else if (!wiiuHome && !wiiHome) {
            renderActionHintBar(ren);
        }
    }
    renderHomePointers(ren);

    // Leave splash last (under debug only) so bottom-right action hints /
    // arrows do not pop on top of the frosted cover before the crossfade.
    if (leaveSplashActive() && m_leaveSplashTex.valid()) {
        const float alpha = (m_leaveSplashPhase == LeaveSplashPhase::Hold)
            ? 1.f
            : m_leaveSplashFade;
        // 1.02 → 1.0 scale punch over ~0.2s (hold is short; finishes into fade).
        float elapsed = 0.f;
        if (m_leaveSplashPhase == LeaveSplashPhase::Hold)
            elapsed = kLeaveSplashHoldDur - m_leaveSplashHoldRemaining;
        else
            elapsed = kLeaveSplashHoldDur
                + (1.f - m_leaveSplashFade) * kLeaveSplashFadeDur;
        constexpr float kPunchDur = 0.20f;
        const float punchT = std::clamp(elapsed / kPunchDur, 0.f, 1.f);
        const float scale = 1.f + 0.02f * (1.f - nxui::Easing::outCubic(punchT));
        // FB-captured splash — map into the current layout so portrait stays tall.
        ren.drawTextureFramebufferCover(&m_leaveSplashTex,
                                        nxui::Color::white().withAlpha(alpha),
                                        scale);
    }

#ifdef SWITCHU_DEBUG_UI
    if (m_debugOverlay) {
        m_debugOverlay->render(ren, app().input(), m_showDebugOverlay);
    }
#endif
}

// ---------------------------------------------------------------------------
// HOME layout projection (portrait derived layout + dense packing) and the
// Lock Sign-in flow. Restored from SwitchU 1.4.2: the merge kept every call
// site but not these definitions.
// ---------------------------------------------------------------------------

int WiiUMenuApp::activeGridColumns() const {
    if (m_homeLayout == HomeLayoutPreset::WiiU && m_openFolderId == 0
        && !m_layoutMetrics.isPortrait())
        return std::clamp(m_config.wiiuGridColumns, 3, 6);
    return m_layoutMetrics.gridColumns(m_config.gridColumns);
}

int WiiUMenuApp::activeGridRows() const {
    if (m_homeLayout == HomeLayoutPreset::WiiU && m_openFolderId == 0
        && !m_layoutMetrics.isPortrait())
        return std::clamp(m_config.wiiuGridRows, 2, 4);
    return m_layoutMetrics.gridRows(m_config.gridRows);
}

int WiiUMenuApp::landscapeGridColumns() const {
    if (m_homeLayout == HomeLayoutPreset::WiiU && m_openFolderId == 0)
        return std::clamp(m_config.wiiuGridColumns, 3, 6);
    return std::clamp(m_config.gridColumns, 1, 8);
}

int WiiUMenuApp::landscapeGridRows() const {
    if (m_homeLayout == HomeLayoutPreset::WiiU && m_openFolderId == 0)
        return std::clamp(m_config.wiiuGridRows, 2, 4);
    return std::clamp(m_config.gridRows, 1, 5);
}

bool WiiUMenuApp::portraitLayoutDerived() const {
    return m_layoutMetrics.isPortrait() && !m_config.separatePortraitLayout;
}

const std::vector<std::uint64_t>& WiiUMenuApp::viewLayoutSlots() const {
    if (!m_layoutMetrics.isPortrait())
        return m_layoutSlots;
    if (m_config.separatePortraitLayout && !m_portraitLayoutSlots.empty())
        return m_portraitLayoutSlots;
    return m_derivedPortraitSlots;
}

std::vector<std::uint64_t>& WiiUMenuApp::mutableLayoutSlots() {
    if (m_layoutMetrics.isPortrait()) {
        ensurePortraitLayoutEditable();
        return m_portraitLayoutSlots;
    }
    return m_layoutSlots;
}

void WiiUMenuApp::refreshDerivedPortraitLayout() {
    m_derivedPortraitSlots = packDenseLayout(
        m_layoutSlots,
        landscapeGridColumns(), landscapeGridRows(),
        activeGridColumns(), activeGridRows());
}

void WiiUMenuApp::ensurePortraitLayoutEditable() {
    if (!m_layoutMetrics.isPortrait())
        return;
    const bool wasSeparate = m_config.separatePortraitLayout;
    if (!m_config.separatePortraitLayout) {
        m_config.separatePortraitLayout = true;
        m_config.save();
        m_accessibility.announce(nxui::I18n::instance().tr(
            "layout.separate_portrait_enabled",
            "Separate portrait layout enabled"), true, true);
    }
    if (m_portraitLayoutSlots.empty()) {
        if (m_derivedPortraitSlots.empty())
            refreshDerivedPortraitLayout();
        m_portraitLayoutSlots = m_derivedPortraitSlots;
        m_layoutDirty = true;
    }
    (void)wasSeparate;
}

void WiiUMenuApp::setSeparatePortraitLayout(bool enabled) {
    if (m_config.separatePortraitLayout == enabled)
        return;
    m_config.separatePortraitLayout = enabled;
    m_config.save();
    if (enabled) {
        if (m_portraitLayoutSlots.empty()) {
            refreshDerivedPortraitLayout();
            m_portraitLayoutSlots = m_derivedPortraitSlots;
            m_layoutDirty = true;
            saveMenuLayout();
        }
    } else if (m_layoutMetrics.isPortrait()) {
        // Fall back to landscape-derived projection; keep portraitSlots stored
        // so re-enabling restores the user's portrait arrangement.
        refreshDerivedPortraitLayout();
    }
    if (m_openFolderId == 0 && m_grid && !m_allApps.empty())
        reflowHomeGrid();
    else if (m_grid)
        reflowHomeShell();
}

std::vector<std::uint64_t> WiiUMenuApp::packDenseLayout(
    const std::vector<std::uint64_t>& source,
    int sourceCols, int sourceRows,
    int destCols, int destRows) const {
    sourceCols = std::max(1, sourceCols);
    sourceRows = std::max(1, sourceRows);
    destCols = std::max(1, destCols);
    destRows = std::max(1, destRows);
    const int srcPerPage = std::max(1, sourceCols * sourceRows);
    const int dstPerPage = std::max(1, destCols * destRows);

    auto spanOf = [&](std::uint64_t id) -> std::pair<int, int> {
        if (const auto* widget = m_widgetStore.find(
                switchu::widgets::widgetIdFromTitleId(id))) {
            const auto size = switchu::widgets::demoteWidgetTileToFit(
                widget->type, widget->size, AppLayoutMode::Grid,
                destCols, destRows);
            return {std::max(1, size.columns), std::max(1, size.rows)};
        }
        const auto size = switchu::widgets::demoteGameTileToFit(
            gameGridSize(id, AppLayoutMode::Grid), destCols, destRows);
        return {std::max(1, size.columns), std::max(1, size.rows)};
    };

    // Pack landscape page → portrait page (same index when it fits). Within a
    // page, first-fit only accepts cells where the demoted footprint fits —
    // never park a 2×3 on column 2 of a 3-wide grid (that forced 1×1 demotion).
    std::vector<std::uint64_t> out;
    std::vector<bool> reserved;
    auto ensurePages = [&](int pageCount) {
        const std::size_t need =
            static_cast<std::size_t>(std::max(1, pageCount) * dstPerPage);
        if (out.size() < need) {
            out.resize(need, 0);
            reserved.resize(need, false);
        }
    };
    auto fitsAt = [&](int index, int spanColumns, int spanRows) {
        if (index < 0 || index >= static_cast<int>(out.size()))
            return false;
        const int local = index % dstPerPage;
        const int column = local % destCols;
        const int row = local / destCols;
        if (column + spanColumns > destCols || row + spanRows > destRows)
            return false;
        for (int dy = 0; dy < spanRows; ++dy) {
            for (int dx = 0; dx < spanColumns; ++dx) {
                const int cell = index + dy * destCols + dx;
                if (cell >= static_cast<int>(out.size()) ||
                    out[static_cast<std::size_t>(cell)] != 0 ||
                    reserved[static_cast<std::size_t>(cell)])
                    return false;
            }
        }
        return true;
    };
    auto occupy = [&](int index, int spanColumns, int spanRows, std::uint64_t id) {
        out[static_cast<std::size_t>(index)] = id;
        for (int dy = 0; dy < spanRows; ++dy)
            for (int dx = 0; dx < spanColumns; ++dx)
                reserved[static_cast<std::size_t>(index + dy * destCols + dx)] =
                    true;
    };

    const int srcPages = std::max(1,
        (static_cast<int>(source.size()) + srcPerPage - 1) / srcPerPage);
    std::unordered_set<std::uint64_t> seen;
    seen.reserve(source.size());
    int spillPage = 0;

    for (int srcPage = 0; srcPage < srcPages; ++srcPage) {
        std::vector<std::uint64_t> pageItems;
        const int srcBegin = srcPage * srcPerPage;
        const int srcEnd = std::min(srcBegin + srcPerPage,
                                    static_cast<int>(source.size()));
        for (int i = srcBegin; i < srcEnd; ++i) {
            const std::uint64_t tid = source[static_cast<std::size_t>(i)];
            if (tid == 0 || !seen.insert(tid).second)
                continue;
            pageItems.push_back(tid);
        }
        if (pageItems.empty()) {
            // Keep page alignment so later landscape pages stay put.
            spillPage = std::max(spillPage, srcPage + 1);
            ensurePages(spillPage);
            continue;
        }

        // Prefer the matching portrait page index; never go backwards so prior
        // landscape pages keep their room (trailing empties OK, no reshuffle).
        int destPage = std::max(spillPage, srcPage);
        for (const std::uint64_t id : pageItems) {
            const auto [spanColumns, spanRows] = spanOf(id);
            bool placed = false;
            for (int page = destPage; !placed; ++page) {
                ensurePages(page + 1);
                const int pageStart = page * dstPerPage;
                for (int local = 0; local < dstPerPage; ++local) {
                    const int index = pageStart + local;
                    if (!fitsAt(index, spanColumns, spanRows))
                        continue;
                    occupy(index, spanColumns, spanRows, id);
                    destPage = page;
                    placed = true;
                    break;
                }
            }
        }
        spillPage = destPage;
        // Next landscape page prefers its own index when there's room.
        if (srcPage + 1 > spillPage)
            spillPage = srcPage + 1;
    }

    const int minSlots = std::max(dstPerPage * kMinHomePages,
                                  static_cast<int>(out.size()));
    const int rounded = ((minSlots + dstPerPage - 1) / dstPerPage) * dstPerPage;
    if (static_cast<int>(out.size()) < rounded) {
        out.resize(static_cast<std::size_t>(rounded), 0);
        reserved.resize(out.size(), false);
    }
    return out;
}

static std::string formatCardPlaytime(std::uint64_t seconds) {
    if (seconds >= 86400ULL)
        return std::to_string(seconds / 86400ULL) + "d";
    if (seconds >= 3600ULL) {
        const std::uint64_t hours = seconds / 3600ULL;
        const std::uint64_t mins = (seconds % 3600ULL) / 60ULL;
        std::string label = std::to_string(hours) + "h";
        if (mins != 0)
            label += " " + std::to_string(mins) + "m";
        return label;
    }
    return std::to_string(seconds / 60ULL) + "m";
}

float WiiUMenuApp::homeInfoCardTop() const {
    return m_layoutMetrics.logicalH() - kInfoCardBottom - kInfoCardH;
}

void WiiUMenuApp::layoutHomeInfoCard() {
    if (!m_infoCard)
        return;
    const float canvasW = m_layoutMetrics.logicalW();
    const float width = std::min(kInfoCardW, std::max(320.f, canvasW - 56.f));
    const nxui::Rect target{(canvasW - width) * 0.5f,
                            homeInfoCardTop(), width, kInfoCardH};
    const nxui::Rect& current = m_infoCard->rect();
    if (current.x == target.x && current.y == target.y
        && current.width == target.width && current.height == target.height)
        return;
    m_infoCard->setRect(target);
}

void WiiUMenuApp::invalidateHomeInfoCardIcon(std::uint64_t titleId) {
    if (titleId == 0)
        return;
    const auto cached = m_infoCardIconCache.find(titleId);
    if (cached != m_infoCardIconCache.end()) {
        // Keep the GPU slot for reuse instead of allocating a new texture when
        // the replacement icon is ready.
        if (cached->second.texture) {
            m_infoCardIconFree.push_back(std::move(cached->second.texture));
            if (m_infoCardIconFree.size() > 4)
                m_infoCardIconFree.erase(m_infoCardIconFree.begin());
        }
        m_infoCardIconCache.erase(cached);
    }
    m_infoCardIconOrder.erase(
        std::remove(m_infoCardIconOrder.begin(), m_infoCardIconOrder.end(),
                    titleId),
        m_infoCardIconOrder.end());
    // Cancel and drop in-flight work for this title. A queued worker may still
    // finish later, but it sees the cancel flag and cannot reinsert old art or
    // block a fresh load for the replacement icon.
    for (auto it = m_infoCardIconLoads.begin();
         it != m_infoCardIconLoads.end();) {
        if (it->titleId == titleId) {
            if (it->cancelled)
                it->cancelled->store(true);
            it = m_infoCardIconLoads.erase(it);
        } else {
            ++it;
        }
    }
    m_infoCardIconRetryAt.erase(titleId);
    m_infoCardVersionCache.erase(titleId);
    // The card may still point at the recycled slot before its next sync.
    // Clear it now so no draw can show the old image.
    if (m_infoCard)
        m_infoCard->setCover(nullptr);
    m_infoCardInfoCover = nullptr;
    if (m_infoCardInfoTitleId == titleId) {
        m_infoCardInfoValid = false;
        m_infoCardVersion.clear();
        m_infoCardVersionTitleId = 0;
    }
}

void WiiUMenuApp::pollHomeInfoCardLoads() {
    // Finish at most one load per frame. A new focus never waits for an older
    // title: their loads run in parallel and stale results still fill the cache.
    for (auto it = m_infoCardIconLoads.begin();
         it != m_infoCardIconLoads.end(); ++it) {
        if (!it->future.valid()
            || it->future.wait_for(std::chrono::seconds(0))
                   != std::future_status::ready)
            continue;

        PendingInfoCardIcon pending = std::move(*it);
        m_infoCardIconLoads.erase(it);

        bool failed = false;
        try {
            pending.future.get();
        } catch (...) {
            failed = true;
        }
        const bool cancelled = pending.cancelled
            && pending.cancelled->load();
        InfoCardIconLoad result;
        if (!failed && !cancelled && pending.result)
            result = std::move(*pending.result);
        else
            failed = true;

        const std::uint64_t doneTitle = pending.titleId;
        const auto now = std::chrono::duration<double>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        if (!failed) {
            if (m_infoCardVersionCache.size() >= 64)
                m_infoCardVersionCache.erase(m_infoCardVersionCache.begin());
            m_infoCardVersionCache[doneTitle] = result.version;
        }

        if (!failed && !result.icon.rgba.empty()) {
            std::unique_ptr<nxui::Texture> texture;
            if (!m_infoCardIconFree.empty()) {
                texture = std::move(m_infoCardIconFree.back());
                m_infoCardIconFree.pop_back();
            } else {
                texture = std::make_unique<nxui::Texture>();
            }
            if (texture->loadFromPixels(
                    app().gpu(), app().renderer(), result.icon.rgba.data(),
                    result.icon.w, result.icon.h)) {
                constexpr std::size_t kIconCacheSize = 8;
                while (m_infoCardIconCache.size() >= kIconCacheSize
                       && !m_infoCardIconOrder.empty()) {
                    const std::uint64_t oldest = m_infoCardIconOrder.front();
                    m_infoCardIconOrder.erase(m_infoCardIconOrder.begin());
                    const auto evicted = m_infoCardIconCache.find(oldest);
                    if (evicted != m_infoCardIconCache.end()) {
                        if (evicted->second.texture) {
                            m_infoCardIconFree.push_back(
                                std::move(evicted->second.texture));
                            if (m_infoCardIconFree.size() > 4)
                                m_infoCardIconFree.erase(
                                    m_infoCardIconFree.begin());
                        }
                        m_infoCardIconCache.erase(evicted);
                    }
                }
                m_infoCardIconCache.emplace(
                    doneTitle,
                    InfoCardIconEntry{std::move(texture), result.version});
                m_infoCardIconOrder.push_back(doneTitle);
                m_infoCardIconRetryAt.erase(doneTitle);
                break; // one GPU upload per frame at most
            }
        }

        // A failed full-icon load (or a failed version read) backs off briefly
        // instead of retrying on every frame. A version-only success with no
        // version string is still cached above and needs no retry.
        if (failed || pending.wantIcon)
            m_infoCardIconRetryAt[doneTitle] = now + 3.0;
        break;
    }
}

void WiiUMenuApp::startHomeInfoCardLoad(std::uint64_t titleId, bool wantIcon) {
    if (titleId == 0)
        return;
    for (const auto& pending : m_infoCardIconLoads) {
        if (pending.titleId == titleId)
            return;
    }
    constexpr std::size_t kMaxParallelLoads = 3;
    if (m_infoCardIconLoads.size() >= kMaxParallelLoads)
        return;
    if (!m_threadPool.acceptingTasks())
        return;

    PendingInfoCardIcon pending;
    pending.titleId = titleId;
    pending.wantIcon = wantIcon;
    pending.result = std::make_shared<InfoCardIconLoad>();
    pending.cancelled = std::make_shared<std::atomic<bool>>(false);
    try {
        // Reuse the persistent worker pool instead of starting a new OS
        // thread for every game the card visits. Thread creation on the
        // render thread was part of the settle hitch while scrolling.
        auto result = pending.result;
        auto cancelled = pending.cancelled;
        pending.future = m_threadPool.submit(
            [this, titleId, wantIcon, result, cancelled]() {
                if (cancelled->load())
                    return;
                if (wantIcon) {
                    // Use the All Apps loader: it falls back to the console's
                    // control data when the SD cache has no icon yet.
                    const auto bytes = loadAllAppsIconData(titleId);
                    if (cancelled->load())
                        return;
                    if (!bytes.empty()) {
                        // The card draws this at 80 logical pixels (about 120
                        // at the largest scale). 128 is sharp and uploads less
                        // than 192.
                        result->icon = IconStreamer::decodeIconData(
                            bytes, false, 128, 128);
                    }
                }
                if (cancelled->load())
                    return;
#ifdef SWITCHU_MENU
                // Read the version on the worker. This was a synchronous SD
                // read on the render thread whenever the row stopped.
                switchu::control_cache::Meta meta{};
                if (switchu::control_cache::readMeta(titleId, meta)
                    && meta.display_version[0] != '\0')
                    result->version = std::string("v") + meta.display_version;
#endif
            });
    } catch (...) {
        const auto now = std::chrono::duration<double>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        m_infoCardIconRetryAt[titleId] = now + 3.0;
        return;
    }
    m_infoCardIconLoads.push_back(std::move(pending));
}

nxui::Texture* WiiUMenuApp::homeInfoCardSquareIcon(std::uint64_t titleId) {
    if (titleId == 0)
        return nullptr;

    // A loaded square icon is reused on every revisit. Move it to the back of
    // the order list so the eight least recently used icons are evicted.
    auto cached = m_infoCardIconCache.find(titleId);
    if (cached != m_infoCardIconCache.end()) {
        // Only touch the LRU order when this is not already the newest icon.
        // The focused icon is queried every frame; rewriting the order vector
        // each time did needless erase/push work on the render thread.
        if (m_infoCardIconOrder.empty()
            || m_infoCardIconOrder.back() != titleId) {
            const auto orderIt = std::find(m_infoCardIconOrder.begin(),
                                           m_infoCardIconOrder.end(), titleId);
            if (orderIt != m_infoCardIconOrder.end()) {
                m_infoCardIconOrder.erase(orderIt);
                m_infoCardIconOrder.push_back(titleId);
            }
        }
        return cached->second.texture.get();
    }

    const auto now = std::chrono::duration<double>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    const auto retry = m_infoCardIconRetryAt.find(titleId);
    if (retry != m_infoCardIconRetryAt.end()) {
        if (now < retry->second)
            return nullptr;
        m_infoCardIconRetryAt.erase(retry);
    }
    startHomeInfoCardLoad(titleId, true);
    return nullptr;
}

void WiiUMenuApp::ensureHomeInfoCardVersion(std::uint64_t titleId) {
    if (titleId == 0)
        return;
    if (m_infoCardVersionCache.find(titleId) != m_infoCardVersionCache.end()
        || m_infoCardIconCache.find(titleId) != m_infoCardIconCache.end())
        return;
    const auto now = std::chrono::duration<double>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    const auto retry = m_infoCardIconRetryAt.find(titleId);
    if (retry != m_infoCardIconRetryAt.end()) {
        if (now < retry->second)
            return;
        m_infoCardIconRetryAt.erase(retry);
    }
    startHomeInfoCardLoad(titleId, false);
}

void WiiUMenuApp::syncHomeInfoCard() {
    if (!m_infoCard)
        return;
    layoutHomeInfoCard();

    auto* current = focusManager().current();
    const bool cardFocused = current == m_infoCard.get();
    const bool allowed = m_config.showInfoCard
        && m_openFolderId == 0
        && !m_editMode
        && !m_lockViewActive
        && !hasActiveLeaveCaptureOverlay()
        && m_navigator.route() == switchu::navigation::Route::Home;

    // The card shares the shortcut plate's moving gradient. The sidebar owns
    // the phase, so both surfaces sweep together instead of drifting apart.
    if (m_config.shortcutStrip && m_config.shortcutGradient)
        m_infoCard->setGradientPhase(m_sidebar.stripGradientPhase());

    // The card belongs to the cover row, not to app-level focus. It must stay
    // put while focus visits the shortcut strip, profile or clock, and only
    // hide when the row itself has no game (folder/empty page) or an overlay
    // owns HOME.
    GlossyIcon* icon = nullptr;
    if (allowed) {
        nxui::Widget* gridCurrent = m_grid ? m_grid->focusManager().current()
                                           : nullptr;
        if (gridCurrent && gridCurrent->tag() == "glossy_icon")
            icon = static_cast<GlossyIcon*>(gridCurrent);
    }

    if (!icon || icon->entryKind() != GridEntryKind::Application
        || icon->titleId() == 0) {
        if (cardFocused) {
            nxui::Widget* target = m_grid ? m_grid->focusManager().current() : nullptr;
            if (target && target->isFocusable() && target->isVisible())
                focusManager().setFocus(target);
        }
        m_infoCard->setVisible(false);
        m_infoCard->setFocusable(false);
        return;
    }

    const std::uint64_t titleId = icon->titleId();
    const bool rowMoving = m_grid && m_grid->isDynamicLine()
        && m_grid->lineMotionSpeed() > 0.02f;

    // A square tile texture is already the game icon. Reuse it directly and
    // load only version metadata on the worker; a poster tile still needs the
    // card's own square decode because the card never shows tall art.
    nxui::Texture* tileSquare = nullptr;
    if (nxui::Texture* tile = icon->texture()) {
        if (tile->valid() && !icon->usesPosterFrame()
            && tile->width() == tile->height())
            tileSquare = tile;
    }

    // Start decodes/reads only after the row settles, so scrolling starts no
    // work and GPU uploads stay out of scroll frames.
    nxui::Texture* cover = nullptr;
    if (!rowMoving) {
        pollHomeInfoCardLoads();
        if (tileSquare) {
            cover = tileSquare;
            ensureHomeInfoCardVersion(titleId);
        } else {
            cover = homeInfoCardSquareIcon(titleId);
        }
    } else {
        const auto cachedIcon = m_infoCardIconCache.find(titleId);
        if (cachedIcon != m_infoCardIconCache.end())
            cover = cachedIcon->second.texture.get();
        if (!cover)
            cover = tileSquare;
    }
    if (!cover) {
        // A ragged image (for example a non-square custom icon) still falls
        // back to the tile only when it passes the square shape check above.
        nxui::Texture* tile = icon->texture();
        if (tile && tile->valid() && !icon->usesPosterFrame()
            && tile->width() == tile->height())
            cover = tile;
    }

    // The card name must match the focused tile during the scroll. Version
    // metadata is read on the icon worker, never on this render thread.
    if (titleId != m_infoCardVersionTitleId) {
        const auto cachedVersion = m_infoCardVersionCache.find(titleId);
        if (cachedVersion != m_infoCardVersionCache.end()) {
            m_infoCardVersion = cachedVersion->second;
            m_infoCardVersionTitleId = titleId;
        } else {
            const auto cachedIcon = m_infoCardIconCache.find(titleId);
            if (cachedIcon != m_infoCardIconCache.end()) {
                m_infoCardVersion = cachedIcon->second.version;
                m_infoCardVersionTitleId = titleId;
            } else {
                m_infoCardVersion.clear();
                // Do not leave an old tile's id here: a later visit could skip
                // the worker result and keep an empty version chip.
                m_infoCardVersionTitleId = 0;
            }
        }
    }

    const std::uint64_t seconds = switchu::playtime::secondsFor(titleId);
    const bool moreSelected = m_infoCard->moreSelected();
    const std::string& cardTitle = icon->title();
    if (!m_infoCardInfoValid
        || titleId != m_infoCardInfoTitleId
        || seconds != m_infoCardInfoSeconds
        || cardTitle != m_infoCardInfoName
        || m_infoCardVersion != m_infoCardInfoVersion
        || moreSelected != m_infoCardInfoMore) {
        auto& i18n = nxui::I18n::instance();
        const std::string playtime = formatCardPlaytime(seconds);
        const std::string state = seconds >= 60ULL
            ? i18n.tr("home.info.played", "Played")
            : i18n.tr("home.info.never_played", "Never played");
        m_infoCard->setInfo(cover, cardTitle, playtime, state,
                            m_infoCardVersion, i18n.tr("home.info.play", "Play"));
        m_infoCard->setAccessibilityLabel(cardTitle);
        m_infoCard->setAccessibilityHint(moreSelected
            ? i18n.tr("home.info.options_hint", "Press A for game options")
            : i18n.tr("home.info.play_hint", "Press A to play"));
        m_infoCardInfoTitleId = titleId;
        m_infoCardInfoSeconds = seconds;
        m_infoCardInfoName = cardTitle;
        m_infoCardInfoVersion = m_infoCardVersion;
        m_infoCardInfoMore = moreSelected;
        m_infoCardInfoValid = true;
    } else if (cover != m_infoCardInfoCover) {
        // A texture pointer swap does not change any string. Hand it to the card
        // without invalidating the text cache, which was the settle hitch.
        m_infoCard->setCover(cover);
    }
    m_infoCardInfoCover = cover;
    m_infoCard->setVisible(true);
    // Keep the card out of the focus chain while the row moves. It comes back
    // as soon as the row stops so the user can drop down to Play.
    m_infoCard->setFocusable(!rowMoving || cardFocused);

    // UP returns to the row's focused tile; the other directions stay put so
    // the card cannot throw focus into the sidebars.
    nxui::Widget* gridTarget = m_grid ? m_grid->focusManager().current() : nullptr;
    if (gridTarget && gridTarget->tag() == "glossy_icon")
        m_infoCard->setCustomNavigation(nxui::FocusDirection::UP, gridTarget);
    else
        m_infoCard->setCustomNavigation(nxui::FocusDirection::UP, nullptr);
    m_infoCard->setCustomNavigation(nxui::FocusDirection::DOWN, m_infoCard.get());
    m_infoCard->setCustomNavigation(nxui::FocusDirection::LEFT, m_infoCard.get());
    m_infoCard->setCustomNavigation(nxui::FocusDirection::RIGHT, m_infoCard.get());
}

nxui::Rect WiiUMenuApp::homeGridRect() const {
    if (!m_layoutMetrics.isPortrait()) {
        if (m_openFolderId != 0)
            return kFolderGridRect;
        if (m_homeLayout == HomeLayoutPreset::Switch)
            return {0.f, 146.f, m_layoutMetrics.logicalW(), 366.f};
        if (m_homeLayout == HomeLayoutPreset::Wii)
            return {0.f, 26.f, m_layoutMetrics.logicalW(), 514.f};
        if (m_homeLayout == HomeLayoutPreset::WiiU)
            return {0.f, 68.f, m_layoutMetrics.logicalW(), 556.f};
        return {kGridRectX, kGridRectY, homeGridRectW(), homeGridRectH()};
    }
    const bool singleRowStrip = m_appLayoutMode == AppLayoutMode::DynamicLine
        && m_openFolderId == 0;
    nxui::Rect band = m_layoutMetrics.gridBand(m_openFolderId != 0, singleRowStrip);
    if (m_config.showInfoCard && m_openFolderId == 0
        && m_appLayoutMode == AppLayoutMode::Grid) {
        const float limit = homeInfoCardTop() - kInfoCardGap;
        if (band.bottom() > limit)
            band.height = std::max(1.f, limit - band.y);
    }
    return band;
}

void WiiUMenuApp::syncLockAuthToThemeShop() {
    if (!m_themeShop) return;
    m_themeShop->setLockAuthModeState(m_config.lockAuthMode);
    m_themeShop->setLockAuthGuardState(m_config.lockAuthGuardSettings);
    m_themeShop->setLockAuthEnabledState(m_lockAuthStore.isEnabled());
}

bool WiiUMenuApp::beginLockAuthOverlayOrPassword(switchu::lockauth::Mode mode,
                                                 bool resumeIntent) {
    m_lockAuthResumeIntent = resumeIntent;
    m_lockAuthPasswordConfirm = false;
    m_lockAuthPasswordFirst.clear();
    if (mode == switchu::lockauth::Mode::Password) {
        promptLockAuthPassword();
        return true;
    }
    if (!m_lockAuthOverlay)
        return false;
    if (m_lockAuthFlow == LockAuthFlow::Enroll)
        m_lockAuthOverlay->beginEnroll(mode);
    else if (m_lockAuthFlow == LockAuthFlow::Unlock)
        m_lockAuthOverlay->beginUnlock(mode, resumeIntent);
    else
        m_lockAuthOverlay->beginVerify(mode);
    focusManager().setFocus(m_lockAuthOverlay.get());
    return true;
}

void WiiUMenuApp::promptLockAuthPassword() {
    auto& i18n = nxui::I18n::instance();
    std::string title;
    std::string guide = i18n.tr(
        "lockauth.hint_password",
        "Password · at least 4 characters · OK to confirm");
    if (m_lockAuthPasswordLockout > 0.f) {
        char buf[64];
        std::snprintf(buf, sizeof(buf),
                      i18n.tr("lockauth.try_again_in", "Try again in %.0fs").c_str(),
                      std::ceil(m_lockAuthPasswordLockout));
        title = buf;
        guide = i18n.tr("lockauth.rate_limited", "Wait a moment, then try again.");
    } else if (m_lockAuthFlow == LockAuthFlow::Enroll) {
        title = m_lockAuthPasswordConfirm
            ? i18n.tr("lockauth.confirm_again", "Enter it again")
            : i18n.tr("lockauth.enroll_password", "Choose a password (4+ characters)");
        guide = i18n.tr("lockauth.enroll_password_guide",
                        "Use at least 4 characters, then press OK.");
    } else if (m_lockAuthFlow == LockAuthFlow::Unlock) {
        title = i18n.tr("lockauth.unlock", "Sign in");
    } else {
        title = i18n.tr("lockauth.verify", "Confirm Sign-in");
    }

    requestTextEntry(title, guide, "", switchu::lockauth::kMaxPasswordLength, true,
                     [this](const std::string& value) {
                         handleLockAuthPasswordAccepted(value);
                     });
    // Override cancel so we clear the Sign-in flow instead of only restoring focus.
    if (m_textEntry) {
        m_textEntry->onCancel([this]() {
            handleLockAuthPasswordCancelled();
        });
    }
}

void WiiUMenuApp::handleLockAuthPasswordCancelled() {
    using PA = switchu::lockauth::LockAuthOverlay::PendingAction;
    m_lockAuthPasswordConfirm = false;
    m_lockAuthPasswordFirst.clear();
    handleLockAuthDone(PA::Cancelled);
    if (m_themeShop && m_themeShop->isActive())
        focusManager().setFocus(m_themeShop.get());
    else if (m_lockViewActive && m_lockScreen)
        focusManager().setFocus(m_lockScreen.get());
}

void WiiUMenuApp::handleLockAuthPasswordAccepted(const std::string& value) {
    using PA = switchu::lockauth::LockAuthOverlay::PendingAction;
    auto& i18n = nxui::I18n::instance();

    if (m_lockAuthPasswordLockout > 0.f) {
        promptLockAuthPassword();
        return;
    }

    if (m_lockAuthFlow == LockAuthFlow::Enroll) {
        if (static_cast<int>(value.size()) < switchu::lockauth::kMinPasswordLength) {
            m_audio.playSfx(Sfx::ModalShow);
            // Re-prompt with the same enroll title; guide already states 4+.
            promptLockAuthPassword();
            return;
        }
        if (!m_lockAuthPasswordConfirm) {
            m_lockAuthPasswordFirst = value;
            m_lockAuthPasswordConfirm = true;
            promptLockAuthPassword();
            return;
        }
        if (value != m_lockAuthPasswordFirst) {
            m_lockAuthPasswordConfirm = false;
            m_lockAuthPasswordFirst.clear();
            m_audio.playSfx(Sfx::ModalShow);
            promptLockAuthPassword();
            return;
        }
        m_lockAuthPasswordConfirm = false;
        m_lockAuthPasswordFirst.clear();
        const auto secret = switchu::lockauth::secretFromPassword(value);
        const bool ok = m_lockAuthStore.enroll(switchu::lockauth::Mode::Password, secret);
        if (ok) {
            m_config.lockAuthMode = static_cast<int>(switchu::lockauth::Mode::Password);
            m_config.save();
            DebugLog::log("[lockauth] enrolled mode=password");
        }
        m_lockAuthFlow = LockAuthFlow::None;
        m_lockAuthPendingMode = 0;
        syncLockAuthToThemeShop();
        m_audio.playSfx(Sfx::Activate);
        if (m_themeShop && m_themeShop->isActive())
            focusManager().setFocus(m_themeShop.get());
        return;
    }

    const auto secret = switchu::lockauth::secretFromPassword(value);
    if (!m_lockAuthStore.verify(secret)) {
        ++m_lockAuthPasswordFails;
        m_audio.playSfx(Sfx::ModalShow);
        if (m_lockAuthPasswordFails >= switchu::lockauth::kFailLimit) {
            m_lockAuthPasswordLockout = switchu::lockauth::kFailLockoutSec;
            m_lockAuthPasswordFails = 0;
        }
        promptLockAuthPassword();
        return;
    }

    m_lockAuthPasswordFails = 0;
    m_lockAuthPasswordLockout = 0.f;
    m_audio.playSfx(Sfx::Activate);
    if (m_lockAuthFlow == LockAuthFlow::Unlock) {
        handleLockAuthDone(m_lockAuthResumeIntent ? PA::UnlockResume : PA::UnlockHome);
        return;
    }
    handleLockAuthDone(PA::VerifyOk);
    (void)i18n;
}

void WiiUMenuApp::beginLockAuthEnroll(int mode) {
    mode = std::clamp(mode, 1, 4);
    auto startEnroll = [this, mode]() {
        m_lockAuthFlow = LockAuthFlow::Enroll;
        m_lockAuthPendingMode = mode;
        beginLockAuthOverlayOrPassword(switchu::lockauth::modeFromInt(mode), false);
    };
    if (m_lockAuthStore.isEnabled() && m_config.lockAuthGuardSettings) {
        gateLockAuthSettingsChange(std::move(startEnroll));
        return;
    }
    startEnroll();
}

void WiiUMenuApp::beginLockAuthDisable() {
    if (!m_lockAuthStore.isEnabled()) {
        m_config.lockAuthMode = 0;
        m_config.save();
        syncLockAuthToThemeShop();
        return;
    }
    auto doDisable = [this]() {
        m_lockAuthStore.clear();
        m_config.lockAuthMode = 0;
        m_config.save();
        syncLockAuthToThemeShop();
        DebugLog::log("[lockauth] Sign-in disabled");
    };
    if (m_config.lockAuthGuardSettings) {
        gateLockAuthSettingsChange(std::move(doDisable));
        return;
    }
    doDisable();
}

bool WiiUMenuApp::gateLockAuthSettingsChange(std::function<void()> afterVerify) {
    if (!m_lockAuthStore.isEnabled() || !m_config.lockAuthGuardSettings) {
        if (afterVerify) afterVerify();
        return true;
    }
    m_lockAuthPendingAfterVerify = std::move(afterVerify);
    m_lockAuthFlow = LockAuthFlow::Disable; // reused as "verify then run pending"
    if (!beginLockAuthOverlayOrPassword(m_lockAuthStore.mode(), false)) {
        m_lockAuthPendingAfterVerify = {};
        m_lockAuthFlow = LockAuthFlow::None;
        return false;
    }
    return false;
}

void WiiUMenuApp::handleLockAuthDone(switchu::lockauth::LockAuthOverlay::PendingAction action) {
    using PA = switchu::lockauth::LockAuthOverlay::PendingAction;
    using Flow = LockAuthFlow;

    if (action == PA::Cancelled) {
        m_lockAuthFlow = Flow::None;
        m_lockAuthPendingAfterVerify = {};
        syncLockAuthToThemeShop();
        if (m_lockViewActive && m_lockScreen)
            focusManager().setFocus(m_lockScreen.get());
        else if (m_themeShop && m_themeShop->isActive())
            focusManager().setFocus(m_themeShop.get());
        return;
    }

    if (m_lockAuthFlow == Flow::Unlock) {
        const bool resume = (action == PA::UnlockResume);
        m_lockAuthFlow = Flow::None;
        if (!m_lockScreen) return;
        if (resume)
            m_lockScreen->completeResumeAfterAuth();
        else
            m_lockScreen->completeUnlockAfterAuth();
        return;
    }

    if (m_lockAuthFlow == Flow::Enroll && action == PA::EnrollDone) {
        const auto mode = switchu::lockauth::modeFromInt(m_lockAuthPendingMode);
        const bool ok = m_lockAuthStore.enroll(
            mode, m_lockAuthOverlay->pendingSecret(),
            m_lockAuthOverlay->pendingPinLength());
        if (ok) {
            m_config.lockAuthMode = m_lockAuthPendingMode;
            m_config.save();
            DebugLog::log("[lockauth] enrolled mode=%d", m_lockAuthPendingMode);
        }
        m_lockAuthFlow = Flow::None;
        m_lockAuthPendingMode = 0;
        syncLockAuthToThemeShop();
        if (m_themeShop && m_themeShop->isActive())
            focusManager().setFocus(m_themeShop.get());
        return;
    }

    if ((m_lockAuthFlow == Flow::Disable || m_lockAuthFlow == Flow::ChangeGuard)
        && action == PA::VerifyOk) {
        auto pending = std::move(m_lockAuthPendingAfterVerify);
        m_lockAuthPendingAfterVerify = {};
        m_lockAuthFlow = Flow::None;
        if (pending) pending();
        syncLockAuthToThemeShop();
        if (m_themeShop && m_themeShop->isActive())
            focusManager().setFocus(m_themeShop.get());
        return;
    }

    m_lockAuthFlow = Flow::None;
    syncLockAuthToThemeShop();
}

void WiiUMenuApp::reflowHomeShell() {
    // Re-apply canvas chrome for the active orientation: layers, wallpaper,
    // hero, HUD and every overlay that sizes itself from the logical canvas.
    // Without this a rotate left the layer rects at 1280x720 and clipped the
    // bottom half of the portrait home screen.
    const bool portrait = m_layoutMetrics.isPortrait();
    const float lw = m_layoutMetrics.logicalW();
    const float lh = m_layoutMetrics.logicalH();
    const nxui::Rect canvas = m_layoutMetrics.contentCanvas();

    if (m_bgLayer) m_bgLayer->setRect(canvas);
    if (m_contentLayer) m_contentLayer->setRect(canvas);
    if (m_overlayLayer) m_overlayLayer->setRect(canvas);
    if (m_folderBackdrop) m_folderBackdrop->setRect(canvas);
    if (m_folderZoom) m_folderZoom->setRect(canvas);
    if (m_background) {
        m_background->setRect(canvas);
        // Portrait fills the tall canvas; leaving portrait restores the active
        // theme's own fit so one visit to Flip-Grip does not leave landscape
        // permanently cropped.
        auto cfg = m_background->config();
        bool cover = cfg.imageCover;
        if (portrait) {
            cover = true;
        } else if (ThemePreset* preset = findPresetPtr(m_activePresetName)) {
            cover = preset->background.imageCover;
        }
        if (cover != cfg.imageCover) {
            cfg.imageCover = cover;
            m_background->setConfig(cfg);
        }
    }
    if (m_steamGridDbBackdrop) {
        m_steamGridDbBackdrop->setRect(canvas);
        applySteamGridDbHeroPresentation();
    }
    if (m_topHud) {
        m_topHud->setRect(m_layoutMetrics.topHud());
        m_topHud->layout();
    }
    if (m_switchHomeChrome)
        m_switchHomeChrome->setRect(canvas);
    m_sidebar.setCanvasSize(lw, lh);

    const float canvasW = portrait ? lw : 1280.f;
    const float canvasH = portrait ? lh : 720.f;
    if (m_contextMenu) m_contextMenu->setCanvasSize(canvasW, canvasH);
    if (m_userSelect) m_userSelect->setCanvasSize(canvasW, canvasH);
    if (m_progressDialog) m_progressDialog->setCanvasSize(canvasW, canvasH);
    if (m_lockScreen) m_lockScreen->setCanvasSize(canvasW, canvasH);
    if (m_lockAuthOverlay) m_lockAuthOverlay->setCanvasSize(canvasW, canvasH);
    if (m_launchAnim) m_launchAnim->setCanvasSize(canvasW, canvasH);
    if (m_folderBackdrop) m_folderBackdrop->setCanvasSize(canvasW, canvasH);
    if (m_quickSettings) m_quickSettings->setCanvasSize(canvasW, canvasH);
    if (m_gameOptions) m_gameOptions->setCanvasSize(canvasW, canvasH);
    if (m_folderOptions) m_folderOptions->setCanvasSize(canvasW, canvasH);
    if (m_settings) m_settings->setCanvasSize(canvasW, canvasH);
    if (m_themeShop) m_themeShop->setCanvasSize(canvasW, canvasH);
    if (m_steamGridDbPicker) m_steamGridDbPicker->setCanvasSize(canvasW, canvasH);
    if (m_heroCustomize) m_heroCustomize->setCanvasSize(canvasW, canvasH);
    if (m_controllerTest) m_controllerTest->setCanvasSize(canvasW, canvasH);
    if (m_profileCarousel) m_profileCarousel->setCanvasSize(canvasW, canvasH);
    if (m_textEntry) m_textEntry->setCanvasSize(canvasW, canvasH);
    if (m_wallpaperPicker) m_wallpaperPicker->setCanvasSize(canvasW, canvasH);
    if (m_localImagePicker) m_localImagePicker->setCanvasSize(canvasW, canvasH);
    if (m_autoThemeScreen) m_autoThemeScreen->setCanvasSize(canvasW, canvasH);
    if (m_allAppsScreen) m_allAppsScreen->setCanvasSize(canvasW, canvasH);

    const bool dynamicLine = m_appLayoutMode == AppLayoutMode::DynamicLine
        && m_openFolderId == 0;
    m_sidebar.setDynamicLineLayout(dynamicLine);
    if (m_grid)
        m_grid->setRect(homeGridRect());
    syncSwitchPresentation();
}
