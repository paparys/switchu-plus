#include "SteamGridDbManager.hpp"

#include "ArtworkCache.hpp"
#include "core/ChunkedIo.hpp"
#include "core/LocalIconImage.hpp"
#include "core/DebugLog.hpp"
#include "themeshop/ThemeHttp.hpp"

#include <nxui/core/I18n.hpp>

#include <algorithm>
#include <cmath>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <future>
#include <list>
#include <mutex>
#include <nlohmann/json.hpp>
#include <set>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace {

constexpr const char* kApiBase = "https://www.steamgriddb.com/api/v2";
constexpr int kMatcherVersion = 4; // v4: short query tokens cover longer titles.

// Per-title existence cache for custom art. Low nibble marks which kinds have
// been probed, high nibble whether the file was there (bit << 4).
enum ArtProbeBit : std::uint8_t {
    kProbeIcon     = 1u,
    kProbePoster   = 2u,
    kProbeGridWide = 4u,
};
std::mutex g_artProbeMutex;
std::unordered_map<std::uint64_t, std::uint8_t> g_artProbeBits;

bool cachedArtExists(std::uint64_t titleId, std::uint8_t bit, const std::string& path) {
    {
        std::lock_guard<std::mutex> lock(g_artProbeMutex);
        const auto it = g_artProbeBits.find(titleId);
        if (it != g_artProbeBits.end() && (it->second & bit) != 0)
            return (it->second & static_cast<std::uint8_t>(bit << 4)) != 0;
    }
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec);
    {
        std::lock_guard<std::mutex> lock(g_artProbeMutex);
        std::uint8_t& bits = g_artProbeBits[titleId];
        bits |= bit;
        if (exists)
            bits |= static_cast<std::uint8_t>(bit << 4);
        else
            bits &= static_cast<std::uint8_t>(~static_cast<std::uint8_t>(bit << 4));
    }
    return exists;
}

struct ArtworkKindInfo {
    const char* endpoint = "/icons";
    const char* label = "Icon";
    const char* flag = "icon";
    const char* idKey = "selectedIconId";
    const char* indexKey = "selectedIconIndex";
    // Appended after nsfw/humor (and optional types=static).
    const char* querySuffix = "&mimes=image/png";
    bool useStaticTypes = false;
    bool requireLandscape = false;
    bool requirePortrait = false;
    bool prepareCache = false;
    int prepW = 0;
    int prepH = 0;
};

ArtworkKindInfo kindInfo(SteamGridDbManager::ArtworkKind kind) {
    using Kind = SteamGridDbManager::ArtworkKind;
    switch (kind) {
    case Kind::Hero:
        // Cap to ~1080p-class heroes (skip 3840x1240). UI cards use 640x360.
        return {"/heroes", "Hero", "hero", "selectedHeroId", "selectedHeroIndex",
                "&mimes=image/png,image/jpeg&dimensions=1920x620,1600x650",
                true, true, false, true, 640, 360};
    case Kind::Logo:
        // Logos have no SGDB dimension enum; PNG for alpha. UI uses 384x192.
        return {"/logos", "Logo", "logo", "selectedLogoId", "selectedLogoIndex",
                "&mimes=image/png", true, false, false, true, 384, 192};
    case Kind::Poster:
        // SteamGridDB "grids" — portrait covers only for SwitchU Poster tiles.
        // prepW/H are the IconStreamer fit box (see prepareFit), not letterboxed.
        // No server-side dimensions filter: SGDB has 2:3 (600x900) and Galaxy
        // 2.0 (342x482, 660x930) portrait grids, and may add more sizes. Fetch
        // all grids and let rankedImages() keep every portrait size that fits
        // the 2:3 poster tile, so no matching resolution is hidden.
        return {"/grids", "Poster", "poster", "selectedPosterId", "selectedPosterIndex",
                "&mimes=image/png,image/jpeg",
                true, false, true, true, 320, 480};
    case Kind::GridWide:
        // Landscape SGDB grids for 2x1 / 4x2 HOME tiles and wide channel art.
        // Fetch all grids instead of filtering by the fixed 460x215 / 920x430
        // dimensions enum: requireLandscape below keeps every wide upload,
        // and no wide poster is hidden if SGDB adds another wide size.
        return {"/grids", "Poster wide", "gridWide", "selectedGridWideId",
                "selectedGridWideIndex",
                "&mimes=image/png,image/jpeg",
                true, true, false, true, 460, 215};
    case Kind::GridSquare:
        // Square SGDB grids for 1x1 / 2x2 when Replacement icon is missing or weak.
        return {"/grids", "Square cover", "gridSquare", "selectedGridSquareId",
                "selectedGridSquareIndex",
                "&mimes=image/png,image/jpeg&dimensions=512x512,1024x1024",
                true, false, false, true, 512, 512};
    case Kind::Icon:
    default:
        // Icons are PNG-only on SGDB. No dimensions filter: the search returns
        // every icon size the library holds (128, 256, 512, 1024 and anything
        // else), so a title with only one unusual size is still found. Asking
        // for a fixed set of sizes hid those titles entirely.
        return {"/icons", "Icon", "icon", "selectedIconId", "selectedIconIndex",
                "&mimes=image/png",
                false, false, false, false, 0, 0};
    }
}

float aspectTargetFor(SteamGridDbManager::ArtworkAspect aspect) {
    switch (aspect) {
    case SteamGridDbManager::ArtworkAspect::Wide16x9:   return 16.f / 9.f;
    case SteamGridDbManager::ArtworkAspect::Classic4x3: return 4.f / 3.f;
    case SteamGridDbManager::ArtworkAspect::Any:
    default: return 0.f;
    }
}

// SteamGridDB validates the dimensions parameter against its own fixed enum, so
// sending arbitrary pixel sizes is rejected outright with "invalid asset
// dimensions specified". A shaped search therefore drops the server-side filter
// and fetches every upload, keeping the shape check client-side in
// rankedImages(). That also sees every resolution the library has, which no
// fixed size list could cover.
std::string querySuffixFor(const ArtworkKindInfo& info,
                           SteamGridDbManager::ArtworkAspect aspect) {
    std::string suffix = info.querySuffix;
    if (aspect == SteamGridDbManager::ArtworkAspect::Any)
        return suffix;
    const std::size_t dimensions = suffix.find("&dimensions=");
    if (dimensions != std::string::npos)
        suffix.resize(dimensions);
    return suffix;
}

std::string titleDirectory(std::uint64_t titleId);

std::string pathForKind(SteamGridDbManager::ArtworkKind kind, std::uint64_t titleId) {
    using Kind = SteamGridDbManager::ArtworkKind;
    switch (kind) {
    case Kind::Hero:       return SteamGridDbManager::heroPath(titleId);
    case Kind::Logo:       return SteamGridDbManager::logoPath(titleId);
    case Kind::Poster:     return SteamGridDbManager::posterPath(titleId);
    case Kind::GridWide:   return SteamGridDbManager::gridWidePath(titleId);
    case Kind::GridSquare: return SteamGridDbManager::gridSquarePath(titleId);
    case Kind::Icon:
    default:               return titleDirectory(titleId) + "/icon.img";
    }
}

// Only TLS/certificate failures can come from a wrong console clock. Every
// transport error starts with "HTTPS failed", so matching that (or an empty
// message) used to blame the clock for timeouts and DNS failures too.
bool looksLikeHttpsClockFailure(const std::string& error) {
    std::string lower = error;
    for (char& c : lower)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lower.find("ssl") != std::string::npos
        || lower.find("tls") != std::string::npos
        || lower.find("certificate") != std::string::npos
        || lower.find("cert verify") != std::string::npos;
}

// Wrong console clocks break TLS to SteamGridDB and used to surface as a blank
// picker error (empty curl what()). Point people at System clock sync.
std::string friendlySteamGridDbTransportError(const std::string& error) {
    if (!looksLikeHttpsClockFailure(error))
        return error.empty() ? "SteamGridDB search failed." : error;
    return nxui::I18n::instance().tr(
        "settings.steamgriddb.https_clock_hint",
        "HTTPS failed. If the console clock is wrong, fix it in Settings > System - "
        "try Synchronize Clock via Public Servers.");
}

std::string titleDirectory(std::uint64_t titleId) {
    char id[17]{};
    std::snprintf(id, sizeof(id), "%016llX", static_cast<unsigned long long>(titleId));
    return std::string(SteamGridDbManager::kCacheRoot) + "/" + id;
}

std::string percentEncode(const std::string& value) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size() * 2);
    for (unsigned char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 15]);
        }
    }
    return out;
}

std::string normalized(std::string value) {
    std::string out;
    out.reserve(value.size());
    for (unsigned char c : value) {
        if (std::isalnum(c))
            out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::set<std::string> titleTokens(const std::string& value) {
    std::set<std::string> tokens;
    std::string token;
    for (unsigned char c : value) {
        if (std::isalnum(c)) {
            token.push_back(static_cast<char>(std::tolower(c)));
        } else if (!token.empty()) {
            tokens.insert(std::move(token));
            token.clear();
        }
    }
    if (!token.empty()) tokens.insert(std::move(token));
    return tokens;
}

float titleSimilarity(const std::string& requested, const std::string& candidate) {
    const std::string a = normalized(requested);
    const std::string b = normalized(candidate);
    if (a.empty() || b.empty()) return 0.f;
    if (a == b) return 1.f;

    const auto aTokens = titleTokens(requested);
    const auto bTokens = titleTokens(candidate);
    if (aTokens.empty() || bTokens.empty()) return 0.f;

    int intersection = 0;
    for (const auto& token : aTokens)
        if (bTokens.count(token)) ++intersection;
    const int unionCount = static_cast<int>(aTokens.size() + bTokens.size()) - intersection;
    const int smallerCount = static_cast<int>(std::min(aTokens.size(), bTokens.size()));
    const float jaccard = unionCount > 0 ? static_cast<float>(intersection) / unionCount : 0.f;
    const float coverage = smallerCount > 0 ? static_cast<float>(intersection) / smallerCount : 0.f;

    // Query tokens fully covered by the candidate ("ocarina" → "Ocarina of Time").
    const bool queryCovered = !aTokens.empty()
        && intersection == static_cast<int>(aTokens.size());

    // Containment helps with edition/subtitle suffixes and short query prefixes.
    const std::size_t shorter = std::min(a.size(), b.size());
    const std::size_t longer = std::max(a.size(), b.size());
    const bool contained = a.find(b) != std::string::npos || b.find(a) != std::string::npos;
    const float containmentRatio = longer > 0 ? static_cast<float>(shorter) / longer : 0.f;
    float tokenScore = coverage * 0.65f + jaccard * 0.35f;
    if (queryCovered)
        tokenScore = std::max(tokenScore, 0.88f);
    return contained && containmentRatio >= 0.50f
        ? std::max(tokenScore, 0.84f)
        : tokenScore;
}

nlohmann::json apiData(const std::string& url, const std::list<std::string>& headers,
                       const themeshop::http::AbortCheck& shouldAbort = {}) {
    auto body = themeshop::http::getText(url, headers, shouldAbort);
    auto json = nlohmann::json::parse(body);
    if (!json.value("success", false)) {
        std::string error = "SteamGridDB request failed";
        if (json.contains("errors") && json["errors"].is_array() && !json["errors"].empty())
            error = json["errors"].front().get<std::string>();
        throw std::runtime_error(error);
    }
    return json.value("data", nlohmann::json::array());
}

const nlohmann::json* chooseGame(const nlohmann::json& games, const std::string& title,
                                 float& outScore, std::string& outClosest,
                                 bool& outAmbiguous) {
    constexpr float kMinimumMatchScore = 0.78f;
    outScore = 0.f;
    outClosest.clear();
    outAmbiguous = false;
    if (!games.is_array() || games.empty()) return nullptr;
    const nlohmann::json* best = nullptr;
    float secondBestScore = 0.f;
    for (const auto& game : games) {
        if (!game.is_object() || !game.contains("id")) continue;
        float score = titleSimilarity(title, game.value("name", std::string()));
        if (game.value("verified", false) && score < 1.f)
            score = std::min(1.f, score + 0.02f);
        if (!best || score > outScore) {
            secondBestScore = outScore;
            best = &game;
            outScore = score;
            outClosest = game.value("name", std::string());
        } else if (score > secondBestScore) {
            secondBestScore = score;
        }
    }
    outAmbiguous = outScore < 0.999f && secondBestScore >= outScore - 0.04f;
    if (outAmbiguous) return nullptr;
    return outScore >= kMinimumMatchScore ? best : nullptr;
}

bool cacheUsesCurrentMatcher(std::uint64_t titleId) {
    std::ifstream input(titleDirectory(titleId) + "/metadata.json");
    if (!input.is_open()) return false;
    try {
        nlohmann::json metadata;
        input >> metadata;
        const bool manuallySelected = metadata.contains("selectedHeroId")
                                   || metadata.contains("selectedLogoId")
                                   || metadata.contains("selectedIconId")
                                   || metadata.contains("selectedPosterId")
                                   || metadata.contains("selectedGridWideId")
                                   || metadata.contains("selectedGridSquareId");
        return manuallySelected
            || metadata.value("matcherVersion", 0) == kMatcherVersion;
    } catch (...) {
        return false;
    }
}

void removeCachedArtwork(std::uint64_t titleId) {
    std::error_code ec;
    auto removeFile = [&](const std::string& path) {
        std::filesystem::remove(path, ec);
        ec.clear();
    };
    const std::string dir = titleDirectory(titleId);
    const std::string hero = SteamGridDbManager::heroPath(titleId);
    const std::string logo = SteamGridDbManager::logoPath(titleId);
    const std::string poster = SteamGridDbManager::posterPath(titleId);
    const std::string gridWide = SteamGridDbManager::gridWidePath(titleId);
    const std::string gridSquare = SteamGridDbManager::gridSquarePath(titleId);
    removeFile(hero);
    SteamGridDbManager::clearHeroDecodeCaches(titleId);
    removeFile(logo + ".384x192.rgba-cache");
    removeFile(logo + ".640x180.rgba-cache"); // legacy prep size
    removeFile(logo);
    removeFile(dir + "/icon.img"); // keeps a local custom icon
    removeFile(poster + ".fit320x480.rgba-cache");
    removeFile(poster + ".600x900.rgba-cache");
    removeFile(poster);
    removeFile(gridWide + ".460x215.rgba-cache");
    removeFile(gridWide);
    removeFile(gridSquare + ".512x512.rgba-cache");
    removeFile(gridSquare);
    removeFile(dir + "/metadata.json");
    SteamGridDbManager::invalidateArtProbe(titleId);
}

// SwitchU poster tiles are 2:3 (0.667). SteamGridDB's portrait grids include
// 2:3 (600x900) and Galaxy 2.0 (~0.710: 342x482, 660x930); both crop cleanly
// into the tile. Keep that fit window so all resolutions that fit are used,
// while square, wide and extreme tall uploads stay out of the poster list.
bool fitsPosterTile(int width, int height) {
    if (width <= 0 || height <= 0 || height <= width) return false;
    const float ratio = static_cast<float>(width) / static_cast<float>(height);
    return ratio >= 0.64f && ratio <= 0.74f;
}

const nlohmann::json* chooseImage(const nlohmann::json& images, bool portrait) {
    if (!images.is_array()) return nullptr;
    const nlohmann::json* best = nullptr;
    long bestScore = -1000000;
    for (const auto& image : images) {
        if (!image.is_object() || !image.contains("url")) continue;
        std::string url = image.value("url", std::string());
        std::string lowerUrl = url;
        std::transform(lowerUrl.begin(), lowerUrl.end(), lowerUrl.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const std::size_t query = lowerUrl.find('?');
        if (query != std::string::npos) lowerUrl.resize(query);
        const bool supported = lowerUrl.ends_with(".png")
                            || lowerUrl.ends_with(".jpg")
                            || lowerUrl.ends_with(".jpeg");
        if (!supported) continue;
        const int w = image.value("width", 0);
        const int h = image.value("height", 0);
        if (portrait && !fitsPosterTile(w, h))
            continue;
        const bool orientationOk = portrait || (w >= h);
        const long score = image.value("score", 0L)
                         + image.value("upvotes", 0L)
                         - image.value("downvotes", 0L)
                         + (orientationOk ? 100000L : 0L);
        if (!best || score > bestScore) {
            best = &image;
            bestScore = score;
        }
    }
    return best;
}

std::vector<const nlohmann::json*> rankedImages(
    const nlohmann::json& images, bool requireLandscape,
    bool requirePortrait = false,
    SteamGridDbManager::ArtworkAspect aspect = SteamGridDbManager::ArtworkAspect::Any,
    float targetAspect = 0.f) {
    std::vector<const nlohmann::json*> ranked;
    if (!images.is_array()) return ranked;
    for (const auto& image : images) {
        if (!image.is_object() || !image.contains("url")) continue;
        std::string url = image.value("url", std::string());
        std::transform(url.begin(), url.end(), url.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const std::size_t query = url.find('?');
        if (query != std::string::npos) url.resize(query);
        if (!url.ends_with(".png") && !url.ends_with(".jpg") && !url.ends_with(".jpeg"))
            continue;
        const int w = image.value("width", 0);
        const int h = image.value("height", 0);
        if (requireLandscape && w < h)
            continue;
        if (requirePortrait && !fitsPosterTile(w, h))
            continue;
        if (aspect != SteamGridDbManager::ArtworkAspect::Any && w > 0 && h > 0) {
            const float ratio = static_cast<float>(w) / static_cast<float>(h);
            // SteamGridDB's wide grids are 460x215 / 920x430, i.e. 2.14, not the
            // ideal 1.78, and "4:3" uploads run from 5:4 through 3:2. Matching a
            // tight window around 16:9 therefore threw away almost every upload,
            // which is why shaped searches looked empty.
            const bool wide = ratio >= 1.50f && ratio <= 2.80f;
            const bool classic = ratio >= 1.15f && ratio < 1.50f;
            bool accept = true;
            switch (aspect) {
                case SteamGridDbManager::ArtworkAspect::WideAndClassic:
                    accept = wide || classic;
                    break;
                case SteamGridDbManager::ArtworkAspect::Wide16x9:
                    accept = wide;
                    break;
                case SteamGridDbManager::ArtworkAspect::Classic4x3:
                    accept = classic;
                    break;
                default:
                    break;
            }
            if (!accept)
                continue;
        }
        ranked.push_back(&image);
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto* a, const auto* b) {
        const long scoreA = a->value("score", 0L) + a->value("upvotes", 0L)
                          - a->value("downvotes", 0L);
        const long scoreB = b->value("score", 0L) + b->value("upvotes", 0L)
                          - b->value("downvotes", 0L);
        return scoreA > scoreB;
    });
    if (targetAspect > 0.f) {
        // Votes still order the list, but only inside a bucket: a 4:3 request
        // must not show the widest upload first just because it has the most
        // upvotes. 0 = on shape, 1 = usable, 2 = unknown size.
        auto offTarget = [targetAspect](const nlohmann::json* image) {
            const int w = image->value("width", 0);
            const int h = image->value("height", 0);
            if (w <= 0 || h <= 0) return 2;
            const float diff = static_cast<float>(w) / static_cast<float>(h) - targetAspect;
            return (diff < 0.f ? -diff : diff) <= 0.22f ? 0 : 1;
        };
        std::stable_sort(ranked.begin(), ranked.end(),
            [&offTarget](const auto* a, const auto* b) {
                return offTarget(a) < offTarget(b);
            });
    }
    if (requirePortrait && ranked.size() > 1) {
        // Posters: round-robin by exact resolution after the vote sort, so a
        // pile of high-vote 600x900 uploads cannot fill the whole candidate
        // list and hide fitting 342x482 / 660x930 / other-size grids.
        std::vector<std::vector<const nlohmann::json*>> groups;
        for (const auto* image : ranked) {
            const int w = image->value("width", 0);
            const int h = image->value("height", 0);
            auto group = std::find_if(groups.begin(), groups.end(),
                [w, h](const std::vector<const nlohmann::json*>& g) {
                    return g.front()->value("width", 0) == w
                        && g.front()->value("height", 0) == h;
                });
            if (group == groups.end())
                groups.push_back({image});
            else
                group->push_back(image);
        }
        ranked.clear();
        for (std::size_t round = 0;; ++round) {
            bool any = false;
            for (const auto& group : groups) {
                if (round < group.size()) {
                    ranked.push_back(group[round]);
                    any = true;
                }
            }
            if (!any) break;
        }
    }
    return ranked;
}

nlohmann::json readMetadata(std::uint64_t titleId) {
    std::ifstream input(titleDirectory(titleId) + "/metadata.json");
    if (!input.is_open()) return nlohmann::json::object();
    try {
        nlohmann::json metadata;
        input >> metadata;
        return metadata.is_object() ? metadata : nlohmann::json::object();
    } catch (...) {
        return nlohmann::json::object();
    }
}

void writeMetadata(std::uint64_t titleId, const nlohmann::json& metadata) {
    if (titleId == 0) return;
    std::error_code ec;
    std::filesystem::create_directories(titleDirectory(titleId), ec);
    std::ofstream output(titleDirectory(titleId) + "/metadata.json", std::ios::trunc);
    if (output.is_open())
        output << metadata.dump(2);
}

bool saveBytes(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    if (bytes.empty()) return false;
    const std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        if (!switchu::io::writeChunked(out, bytes.data(), bytes.size())) return false;
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    ec.clear();
    std::filesystem::rename(tmp, path, ec);
    return !ec;
}

bool fetchImage(const nlohmann::json& images, bool portrait,
                const std::string& path,
                const themeshop::http::ProgressCallback& onProgress = {},
                const themeshop::http::AbortCheck& shouldAbort = {}) {
    const auto* image = chooseImage(images, portrait);
    if (!image) return false;
    const std::string url = image->value("url", std::string());
    if (url.empty()) return false;
    return saveBytes(path, themeshop::http::getBytes(url, {}, onProgress, shouldAbort));
}

bool prepareArtwork(SteamGridDbManager::ArtworkKind kind, const std::string& path) {
    const auto info = kindInfo(kind);
    if (!info.prepareCache)
        return true;
    if (kind == SteamGridDbManager::ArtworkKind::Poster)
        return steamgriddb::artwork::prepareFit(path, info.prepW, info.prepH);
    return steamgriddb::artwork::prepare(path, info.prepW, info.prepH,
                                         kind == SteamGridDbManager::ArtworkKind::Hero
                                         || kind == SteamGridDbManager::ArtworkKind::GridWide
                                         || kind == SteamGridDbManager::ArtworkKind::GridSquare);
}

void removePreparedArtwork(SteamGridDbManager::ArtworkKind kind, const std::string& path) {
    const auto info = kindInfo(kind);
    if (!info.prepareCache)
        return;
    if (kind == SteamGridDbManager::ArtworkKind::Poster) {
        steamgriddb::artwork::removeFit(path, info.prepW, info.prepH);
        // Legacy fixed-canvas cache from earlier poster prep.
        steamgriddb::artwork::remove(path, 600, 900);
        return;
    }
    steamgriddb::artwork::remove(path, info.prepW, info.prepH);
}

/// Cheap existence check for the selected artwork kind. Network failures return
/// true so a flaky probe does not wipe the whole result list.
bool probeGameHasArtwork(const std::string& apiKey, long long gameId,
                         SteamGridDbManager::ArtworkKind kind) {
    if (apiKey.empty() || gameId <= 0 || kind == SteamGridDbManager::ArtworkKind::None)
        return false;
    const std::list<std::string> headers = {
        "Authorization: Bearer " + apiKey,
        "Accept: application/json",
    };
    try {
        const auto info = kindInfo(kind);
        std::string url = std::string(kApiBase) + info.endpoint + "/game/"
                        + std::to_string(gameId) + "?nsfw=false&humor=false";
        if (info.useStaticTypes) url += "&types=static";
        url += info.querySuffix;
        const auto images = apiData(url, headers);
        const auto ranked = rankedImages(images, info.requireLandscape,
                                         info.requirePortrait);
        for (const auto* image : ranked) {
            if (image && !image->value("url", std::string()).empty())
                return true;
        }
        return false;
    } catch (...) {
        return true;
    }
}

} // namespace

SteamGridDbManager::~SteamGridDbManager() {
    cancelAndWait();
}

SteamGridDbManager::BrowseResult SteamGridDbManager::browse(
    const std::string& apiKey, std::uint64_t titleId, const std::string& title,
    const std::string& query, ArtworkKind kind, ArtworkAspect aspect) {
    BrowseResult result;
    result.titleId = titleId;
    result.title = title;
    result.query = query.empty() ? title : query;
    result.kind = kind;
    result.aspect = aspect;
    if (apiKey.empty() || titleId == 0 || result.query.empty() || kind == ArtworkKind::None) {
        result.error = "Invalid SteamGridDB search";
        return result;
    }

    const std::list<std::string> headers = {
        "Authorization: Bearer " + apiKey,
        "Accept: application/json",
    };
    try {
        const auto games = apiData(std::string(kApiBase) + "/search/autocomplete/"
                                   + percentEncode(result.query), headers);
        if (!games.is_array() || games.empty())
            throw std::runtime_error("No SteamGridDB games for '" + result.query + "'");

        std::vector<GameMatch> ranked;
        ranked.reserve(games.size());
        for (const auto& game : games) {
            if (!game.is_object() || !game.contains("id")) continue;
            GameMatch match;
            match.id = game.at("id").get<long long>();
            match.name = game.value("name", std::string());
            match.score = titleSimilarity(result.query, match.name);
            if (game.value("verified", false) && match.score < 1.f)
                match.score = std::min(1.f, match.score + 0.02f);
            // Keep loose matches so short queries like "ocarina" still surface
            // "Ocarina of Time" for the user to pick.
            if (match.score >= 0.40f || ranked.size() < 8)
                ranked.push_back(std::move(match));
        }
        std::sort(ranked.begin(), ranked.end(),
                  [](const GameMatch& a, const GameMatch& b) { return a.score > b.score; });
        if (ranked.size() > 12)
            ranked.resize(12);
        // Drop trailing junk once we have at least one decent hit.
        while (ranked.size() > 1 && ranked.back().score < 0.40f)
            ranked.pop_back();
        if (ranked.empty())
            throw std::runtime_error("No sufficiently close game match for '" + result.query + "'");

        // Probe each ranked game for the requested artwork kind so empty
        // SteamGridDB entries (no icons/heroes/logos) never reach the picker.
        {
            std::vector<std::future<bool>> probes;
            probes.reserve(ranked.size());
            for (const auto& match : ranked) {
                probes.push_back(std::async(std::launch::async,
                    [apiKey, kind, aspect, id = match.id]() {
                        // A shaped icon search is really a grid search, so probe
                        // grids too. Otherwise a game that only has landscape art
                        // is dropped before the picker can show it.
                        if (aspect != ArtworkAspect::Any && kind == ArtworkKind::Icon) {
                            // Shaped icon searches prefer grids but fall back to the
                            // square icon set, so keep games that have either.
                            return probeGameHasArtwork(apiKey, id, ArtworkKind::GridWide)
                                || probeGameHasArtwork(apiKey, id, ArtworkKind::Icon);
                        }
                        if (aspect != ArtworkAspect::Any
                            && kind == ArtworkKind::Poster) {
                            // Shaped poster searches switch to wide grids so the
                            // picker can show wide poster icons; keep games that
                            // have either kind.
                            return probeGameHasArtwork(apiKey, id, ArtworkKind::GridWide)
                                || probeGameHasArtwork(apiKey, id, ArtworkKind::Poster);
                        }
                        return probeGameHasArtwork(apiKey, id, kind);
                    }));
            }
            std::vector<GameMatch> withArt;
            withArt.reserve(ranked.size());
            for (std::size_t i = 0; i < ranked.size(); ++i) {
                bool keep = true;
                try {
                    keep = probes[i].get();
                } catch (...) {
                    keep = true;
                }
                if (keep)
                    withArt.push_back(std::move(ranked[i]));
            }
            ranked = std::move(withArt);
        }
        if (ranked.empty())
            throw std::runtime_error(
                "No games with " + std::string(kindInfo(kind).label) +
                " artwork for '" + result.query + "'");

        result.gameMatches = ranked;
        result.matchScore = ranked.front().score;

        // Only auto-open artwork when one game clearly wins. Otherwise the
        // picker shows the ranked game list so the user can drill down.
        const bool clearWinner = ranked.size() == 1
            || (ranked.front().score >= 0.92f
                && ranked.front().score >= ranked[1].score + 0.08f);
        if (!clearWinner) {
            result.success = true;
            result.error.clear();
            return result;
        }

        auto artwork = browseGame(apiKey, titleId, title, result.query, kind,
                                  ranked.front().id, ranked.front().name, aspect);
        // Keep the list available for B→games when search was ambiguous-but-clear.
        if (ranked.size() > 1)
            artwork.gameMatches = ranked;
        artwork.matchScore = ranked.front().score;
        return artwork;
    } catch (const std::exception& ex) {
        result.error = friendlySteamGridDbTransportError(ex.what() ? ex.what() : "");
        DebugLog::log("[steamgriddb] browse '%s' failed: %s",
                      result.query.c_str(), result.error.c_str());
    }
    return result;
}

SteamGridDbManager::BrowseResult SteamGridDbManager::browseGame(
    const std::string& apiKey, std::uint64_t titleId, const std::string& title,
    const std::string& query, ArtworkKind kind, long long gameId,
    const std::string& gameName, ArtworkAspect aspect) {
    BrowseResult result;
    result.titleId = titleId;
    result.title = title;
    result.query = query.empty() ? title : query;
    result.kind = kind;
    result.gameId = gameId;
    result.gameName = gameName.empty() ? result.query : gameName;
    result.aspect = aspect;
    if (apiKey.empty() || titleId == 0 || gameId <= 0 || kind == ArtworkKind::None) {
        result.error = "Invalid SteamGridDB game";
        return result;
    }

    const std::list<std::string> headers = {
        "Authorization: Bearer " + apiKey,
        "Accept: application/json",
    };
    try {
        // 16:9 / 4:3 artwork only exists in the grids endpoint. A shaped search
        // for a replacement icon therefore reads grids too: the square /icons set
        // has no landscape uploads, so filtering it by shape always came back empty.
        const bool shaped = aspect != ArtworkAspect::Any;
        const bool shapedIcon = shaped && kind == ArtworkKind::Icon;
        const bool shapedPoster = shaped && kind == ArtworkKind::Poster;
        const bool useWideGrid = shapedIcon || shapedPoster;
        const auto info = useWideGrid ? kindInfo(ArtworkKind::GridWide) : kindInfo(kind);
        const ArtworkAspect effectiveAspect =
            (kind == ArtworkKind::GridWide || useWideGrid) ? aspect : ArtworkAspect::Any;
        if (shapedPoster) {
            // A shaped Poster search is a wide poster search: store and apply
            // the result as wide grid art instead of a tall poster.
            result.kind = ArtworkKind::GridWide;
        }
        std::string url = std::string(kApiBase) + info.endpoint + "/game/"
                        + std::to_string(gameId) + "?nsfw=false&humor=false";
        if (info.useStaticTypes) url += "&types=static";
        url += querySuffixFor(info, effectiveAspect);
        const auto images = apiData(url, headers);
        const float shapeTarget = aspectTargetFor(effectiveAspect);
        const auto ranked = rankedImages(images, info.requireLandscape,
                                         info.requirePortrait, effectiveAspect,
                                         shapeTarget);
        constexpr std::size_t kMaxCandidates = kMaxBrowseCandidates;
        for (std::size_t i = 0; i < ranked.size() && i < kMaxCandidates; ++i) {
            Candidate candidate;
            candidate.id = ranked[i]->value("id", 0LL);
            candidate.url = ranked[i]->value("url", std::string());
            candidate.thumbnailUrl = ranked[i]->value("thumb", candidate.url);
            candidate.width = ranked[i]->value("width", 0);
            candidate.height = ranked[i]->value("height", 0);
            if (!candidate.url.empty()) result.candidates.push_back(std::move(candidate));
        }
        if (result.candidates.empty() && shaped) {
            // Nothing sits inside the requested shape window. 4:3 is the usual
            // case: SteamGridDB stores wide grids (~2.14) and portrait covers,
            // and genuine 4:3 uploads are rare. Responses are already in hand
            // and shape-independent, so re-rank them unfiltered instead of
            // rejecting the game or silently swapping in square icons.
            const auto relaxed = rankedImages(images, info.requireLandscape,
                                              info.requirePortrait,
                                              ArtworkAspect::Any, shapeTarget);
            for (std::size_t i = 0; i < relaxed.size() && i < kMaxCandidates; ++i) {
                Candidate candidate;
                candidate.id = relaxed[i]->value("id", 0LL);
                candidate.url = relaxed[i]->value("url", std::string());
                candidate.thumbnailUrl = relaxed[i]->value("thumb", candidate.url);
                candidate.width = relaxed[i]->value("width", 0);
                candidate.height = relaxed[i]->value("height", 0);
                if (!candidate.url.empty())
                    result.candidates.push_back(std::move(candidate));
            }
        }
        if (result.candidates.empty() && shapedIcon) {
            // Nothing on SteamGridDB matches that shape for this game, so offer
            // the square icon set instead of an empty picker.
            const auto iconInfo = kindInfo(ArtworkKind::Icon);
            std::string iconUrl = std::string(kApiBase) + iconInfo.endpoint + "/game/"
                                + std::to_string(gameId) + "?nsfw=false&humor=false";
            if (iconInfo.useStaticTypes) iconUrl += "&types=static";
            iconUrl += querySuffixFor(iconInfo, ArtworkAspect::Any);
            const auto iconImages = apiData(iconUrl, headers);
            const auto iconRanked = rankedImages(iconImages, iconInfo.requireLandscape,
                                                 iconInfo.requirePortrait);
            for (std::size_t i = 0; i < iconRanked.size() && i < kMaxCandidates; ++i) {
                Candidate candidate;
                candidate.id = iconRanked[i]->value("id", 0LL);
                candidate.url = iconRanked[i]->value("url", std::string());
                candidate.thumbnailUrl = iconRanked[i]->value("thumb", candidate.url);
                candidate.width = iconRanked[i]->value("width", 0);
                candidate.height = iconRanked[i]->value("height", 0);
                if (!candidate.url.empty())
                    result.candidates.push_back(std::move(candidate));
            }
        }
        if (result.candidates.empty()) {
            if (effectiveAspect != ArtworkAspect::Any)
                throw std::runtime_error(
                    std::string("No ")
                    + (effectiveAspect == ArtworkAspect::Wide16x9 ? "16:9"
                       : effectiveAspect == ArtworkAspect::Classic4x3 ? "4:3"
                       : "16:9 or 4:3")
                    + " grids for '" + result.gameName
                    + "'. Press Y in the artwork browser to change the shape filter");
            throw std::runtime_error("No artwork available");
        }
        result.success = true;
    } catch (const std::exception& ex) {
        result.error = friendlySteamGridDbTransportError(ex.what() ? ex.what() : "");
        DebugLog::log("[steamgriddb] browseGame id=%lld failed: %s",
                      static_cast<long long>(gameId), result.error.c_str());
    }
    return result;
}

SteamGridDbManager::ApplyResult SteamGridDbManager::applyCandidate(
    const BrowseResult& browseResult, const Candidate& candidate,
    const ProgressCallback& onProgress,
    const AbortCheck& shouldAbort) {
    ApplyResult result;
    result.titleId = browseResult.titleId;
    result.kind = browseResult.kind;
    auto aborted = [&]() {
        return shouldAbort && shouldAbort();
    };
    try {
        if (aborted()) {
            result.cancelled = true;
            result.message = "Cancelled";
            return result;
        }
        const auto info = kindInfo(result.kind);
        const std::string destination = pathForKind(result.kind, result.titleId);
        std::error_code ec;
        std::filesystem::create_directories(titleDirectory(result.titleId), ec);
        if (info.prepareCache)
            removePreparedArtwork(result.kind, destination);
        if (onProgress) onProgress("Downloading artwork...", 0.02f);
        DebugLog::log("[steamgriddb] apply start title=%016llX kind=%d url=%s %dx%d",
                      static_cast<unsigned long long>(result.titleId),
                      static_cast<int>(result.kind),
                      candidate.url.c_str(),
                      candidate.width,
                      candidate.height);
        auto downloadProgress = [&](std::uint64_t downloaded, std::uint64_t total) {
            if (!onProgress) return;
            const float networkProgress = total > 0
                ? std::clamp(static_cast<float>(downloaded) / static_cast<float>(total), 0.f, 1.f)
                : 0.f;
            onProgress("Downloading artwork...", 0.02f + networkProgress * 0.68f);
        };
        if (candidate.url.empty())
            throw std::runtime_error("Artwork download failed");
        auto bytes = themeshop::http::getBytes(candidate.url, {}, downloadProgress, shouldAbort);
        if (aborted()) {
            result.cancelled = true;
            result.message = "Cancelled";
            DebugLog::log("[steamgriddb] apply cancelled during download title=%016llX",
                          static_cast<unsigned long long>(result.titleId));
            return result;
        }
        if (bytes.empty() || !saveBytes(destination, bytes))
            throw std::runtime_error("Artwork download failed");
        if (result.kind == ArtworkKind::Icon) {
            std::error_code localEc;
            std::filesystem::remove(localIconPath(result.titleId), localEc);
        }
        invalidateArtProbe(result.titleId);
        DebugLog::log("[steamgriddb] apply downloaded title=%016llX bytes=%zu",
                      static_cast<unsigned long long>(result.titleId),
                      bytes.size());

        if (info.prepareCache) {
            if (aborted()) {
                result.cancelled = true;
                result.message = "Cancelled";
                return result;
            }
            if (onProgress) onProgress("Preparing artwork cache...", 0.74f);
            if (!prepareArtwork(result.kind, destination))
                throw std::runtime_error("Artwork decode failed");
        }
        if (aborted()) {
            result.cancelled = true;
            result.message = "Cancelled";
            return result;
        }
        if (onProgress) onProgress("Saving artwork...", 0.96f);

        nlohmann::json metadata = readMetadata(result.titleId);
        metadata["titleId"] = result.titleId;
        metadata["title"] = browseResult.title;
        metadata["steamGridDbGameId"] = browseResult.gameId;
        metadata["steamGridDbName"] = browseResult.gameName;
        metadata["matcherVersion"] = kMatcherVersion;
        metadata["matchScore"] = browseResult.matchScore;
        if (!browseResult.query.empty())
            metadata["searchQuery"] = browseResult.query;
        metadata[info.flag] = true;
        metadata[info.idKey] = candidate.id;
        if (result.kind == ArtworkKind::Icon)
            metadata["iconSource"] = "steamgriddb";
        writeMetadata(result.titleId, metadata);
        result.success = true;
        result.message = std::string(info.label) + " applied";
        if (onProgress) onProgress(result.message, 1.f);
        DebugLog::log("[steamgriddb] apply done title=%016llX kind=%d",
                      static_cast<unsigned long long>(result.titleId),
                      static_cast<int>(result.kind));
    } catch (const std::exception& ex) {
        if (aborted()) {
            result.cancelled = true;
            result.message = "Cancelled";
            DebugLog::log("[steamgriddb] apply cancelled title=%016llX",
                          static_cast<unsigned long long>(result.titleId));
        } else {
            result.message = ex.what();
            DebugLog::log("[steamgriddb] apply candidate failed: %s", ex.what());
        }
    }
    return result;
}

void SteamGridDbManager::wait() {
    if (m_task.valid()) m_task.wait();
}

void SteamGridDbManager::cancelAndWait() {
    m_cancelRequested.store(true);
    wait();
}

void SteamGridDbManager::requestCancel() {
    m_cancelRequested.store(true);
    updateStatus([](Status& status) {
        status.message = "Cancelling...";
        ++status.revision;
    });
}

std::string SteamGridDbManager::heroPath(std::uint64_t titleId) {
    return titleDirectory(titleId) + "/hero.img";
}

std::string SteamGridDbManager::logoPath(std::uint64_t titleId) {
    return titleDirectory(titleId) + "/logo.img";
}

std::string SteamGridDbManager::localIconPath(std::uint64_t titleId) {
    char id[17]{};
    std::snprintf(id, sizeof(id), "%016llX",
                  static_cast<unsigned long long>(titleId));
    return std::string("sdmc:/config/SwitchU/custom_icons/") + id + ".png";
}

std::string SteamGridDbManager::iconPath(std::uint64_t titleId) {
    std::error_code ec;
    const std::string local = localIconPath(titleId);
    if (std::filesystem::exists(local, ec))
        return local;
    return titleDirectory(titleId) + "/icon.img";
}

std::string SteamGridDbManager::posterPath(std::uint64_t titleId) {
    return titleDirectory(titleId) + "/poster.img";
}

std::string SteamGridDbManager::gridWidePath(std::uint64_t titleId) {
    return titleDirectory(titleId) + "/gridwide.img";
}

std::string SteamGridDbManager::gridSquarePath(std::uint64_t titleId) {
    return titleDirectory(titleId) + "/gridsquare.img";
}

bool SteamGridDbManager::hasArtwork(std::uint64_t titleId) {
    std::error_code ec;
    return cacheUsesCurrentMatcher(titleId)
        && (std::filesystem::exists(heroPath(titleId), ec)
        || std::filesystem::exists(logoPath(titleId), ec));
}

bool SteamGridDbManager::hasIcon(std::uint64_t titleId) {
    std::error_code ec;
    return titleId != 0 && std::filesystem::exists(iconPath(titleId), ec);
}

bool SteamGridDbManager::hasPoster(std::uint64_t titleId) {
    std::error_code ec;
    return titleId != 0 && std::filesystem::exists(posterPath(titleId), ec);
}

bool SteamGridDbManager::hasIconCached(std::uint64_t titleId) {
    return titleId != 0 && cachedArtExists(titleId, kProbeIcon, iconPath(titleId));
}

bool SteamGridDbManager::applyLocalIcon(std::uint64_t titleId,
                                        const std::string& sourcePath,
                                        std::string* error) {
    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    if (titleId == 0 || sourcePath.empty())
        return fail("Invalid game or image file.");
    switchu::local_icons::Image image;
    std::string decodeError;
    if (!switchu::local_icons::decode(sourcePath, 512, image, &decodeError))
        return fail(decodeError.empty()
            ? "Could not read image. The file may be damaged."
            : decodeError);

    std::error_code ec;
    const std::filesystem::path localDir =
        std::filesystem::path(localIconPath(titleId)).parent_path();
    std::filesystem::create_directories(localDir, ec);
    const std::string destination = localIconPath(titleId);
    const std::string temporaryPath = destination + ".tmp";
    if (!switchu::local_icons::savePng(temporaryPath, image)) {
        std::filesystem::remove(temporaryPath, ec);
        return fail("Could not save icon.");
    }
    image.rgba.clear();
    ec.clear();
    std::filesystem::remove(destination, ec);
    ec.clear();
    std::filesystem::rename(temporaryPath, destination, ec);
    if (ec) {
        ec.clear();
        std::filesystem::remove(temporaryPath, ec);
        return fail("Could not save icon.");
    }
    // The local image owns the icon slot until it is cleared or replaced by a
    // SteamGridDB icon. Drop the old cached replacement so clearing returns to
    // the console icon instead of an older SteamGridDB download.
    std::error_code sgdbEc;
    std::filesystem::remove(titleDirectory(titleId) + "/icon.img", sgdbEc);
    invalidateArtProbe(titleId);
    nlohmann::json metadata = readMetadata(titleId);
    metadata["titleId"] = titleId;
    metadata["icon"] = true;
    metadata["iconSource"] = "local";
    metadata.erase("selectedIconId");
    metadata.erase("selectedIconIndex");
    writeMetadata(titleId, metadata);
    DebugLog::log("[steamgriddb] local icon applied title=%016llX source=%s",
                  static_cast<unsigned long long>(titleId), sourcePath.c_str());
    return true;
}

bool SteamGridDbManager::hasPosterCached(std::uint64_t titleId) {
    return titleId != 0 && cachedArtExists(titleId, kProbePoster, posterPath(titleId));
}

void SteamGridDbManager::invalidateArtProbe(std::uint64_t titleId) {
    if (titleId == 0)
        return;
    std::lock_guard<std::mutex> lock(g_artProbeMutex);
    g_artProbeBits.erase(titleId);
}

bool SteamGridDbManager::hasGridWide(std::uint64_t titleId) {
    std::error_code ec;
    return titleId != 0 && std::filesystem::exists(gridWidePath(titleId), ec);
}

bool SteamGridDbManager::hasGridSquare(std::uint64_t titleId) {
    std::error_code ec;
    return titleId != 0 && std::filesystem::exists(gridSquarePath(titleId), ec);
}

std::string SteamGridDbManager::savedSearchQuery(std::uint64_t titleId) {
    if (titleId == 0) return {};
    return readMetadata(titleId).value("searchQuery", std::string());
}

void SteamGridDbManager::saveSearchQuery(std::uint64_t titleId, const std::string& query) {
    if (titleId == 0) return;
    std::string trimmed = query;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front())))
        trimmed.erase(trimmed.begin());
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back())))
        trimmed.pop_back();
    if (trimmed.empty()) return;
    nlohmann::json metadata = readMetadata(titleId);
    metadata["titleId"] = titleId;
    metadata["searchQuery"] = trimmed;
    writeMetadata(titleId, metadata);
}

SteamGridDbManager::HeroPresentation SteamGridDbManager::heroPresentation(
    std::uint64_t titleId, bool portrait) {
    HeroPresentation out;
    if (titleId == 0) return out;
    const nlohmann::json metadata = readMetadata(titleId);
    const auto rootIt = metadata.find("heroPresentation");
    if (rootIt == metadata.end() || !rootIt->is_object())
        return out;
    const char* key = portrait ? "portrait" : "landscape";
    const auto slotIt = rootIt->find(key);
    if (slotIt == rootIt->end() || !slotIt->is_object())
        return out;
    const std::string fit = slotIt->value("fit", std::string("fill"));
    out.fill = fit != "fit" && fit != "contain";
    out.focusX = std::clamp(slotIt->value("focusX", 0.5f), 0.f, 1.f);
    out.focusY = std::clamp(slotIt->value("focusY", 0.5f), 0.f, 1.f);
    // Prefer per-mode zooms; fall back to legacy single "zoom" for fill.
    const float legacyZoom = std::clamp(slotIt->value("zoom", 1.f), 1.f, 2.5f);
    out.zoomFill = std::clamp(slotIt->value("zoomFill", legacyZoom), 1.f, 2.5f);
    out.zoomFit = std::clamp(slotIt->value("zoomFit", 1.f), 1.f, 2.5f);
    return out;
}

void SteamGridDbManager::saveHeroPresentation(std::uint64_t titleId, bool portrait,
                                              const HeroPresentation& presentation) {
    if (titleId == 0) return;
    nlohmann::json metadata = readMetadata(titleId);
    metadata["titleId"] = titleId;
    nlohmann::json& root = metadata["heroPresentation"];
    if (!root.is_object())
        root = nlohmann::json::object();
    nlohmann::json slot;
    slot["fit"] = presentation.fill ? "fill" : "fit";
    slot["focusX"] = std::clamp(presentation.focusX, 0.f, 1.f);
    slot["focusY"] = std::clamp(presentation.focusY, 0.f, 1.f);
    slot["zoomFill"] = std::clamp(presentation.zoomFill, 1.f, 2.5f);
    slot["zoomFit"] = std::clamp(presentation.zoomFit, 1.f, 2.5f);
    root[portrait ? "portrait" : "landscape"] = std::move(slot);
    writeMetadata(titleId, metadata);
}

bool SteamGridDbManager::hasHeroPresentation(std::uint64_t titleId) {
    if (titleId == 0) return false;
    const nlohmann::json metadata = readMetadata(titleId);
    const auto rootIt = metadata.find("heroPresentation");
    return rootIt != metadata.end() && rootIt->is_object() && !rootIt->empty();
}

void SteamGridDbManager::clearHeroPresentation(std::uint64_t titleId) {
    if (titleId == 0) return;
    nlohmann::json metadata = readMetadata(titleId);
    if (!metadata.contains("heroPresentation"))
        return;
    metadata.erase("heroPresentation");
    writeMetadata(titleId, metadata);
}

int SteamGridDbManager::clearHeroDecodeCaches(std::uint64_t titleId) {
    if (titleId == 0) return 0;
    std::error_code ec;
    const std::string dir = titleDirectory(titleId);
    if (!std::filesystem::exists(dir, ec))
        return 0;
    const std::string hero = heroPath(titleId);
    const std::string heroName = std::filesystem::path(hero).filename().string();
    int removed = 0;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (ec) break;
        if (!it->is_regular_file(ec)) {
            ec.clear();
            continue;
        }
        const std::string name = it->path().filename().string();
        if (name.find(".rgba-cache") == std::string::npos) {
            ec.clear();
            continue;
        }
        // hero.img.…rgba-cache (any size / focus / contain variant)
        if (name.rfind(heroName, 0) != 0) {
            ec.clear();
            continue;
        }
        if (std::filesystem::remove(it->path(), ec))
            ++removed;
        ec.clear();
    }
    return removed;
}

bool SteamGridDbManager::clearArtwork(std::uint64_t titleId, ArtworkKind kind) {
    if (titleId == 0)
        return false;

    std::error_code ec;
    bool removed = false;
    auto removeFile = [&](const std::string& path) {
        if (std::filesystem::remove(path, ec))
            removed = true;
        ec.clear();
    };

    // The art files below are about to change: drop cached existence probes so
    // the next icon load re-stats instead of trusting a stale answer.
    invalidateArtProbe(titleId);

    const bool clearHero = kind == ArtworkKind::None || kind == ArtworkKind::Hero;
    const bool clearLogo = kind == ArtworkKind::None || kind == ArtworkKind::Logo;
    const bool clearIcon = kind == ArtworkKind::None || kind == ArtworkKind::Icon;
    const bool clearPoster = kind == ArtworkKind::None || kind == ArtworkKind::Poster;
    const bool clearGridWide = kind == ArtworkKind::None || kind == ArtworkKind::GridWide;
    const bool clearGridSquare = kind == ArtworkKind::None || kind == ArtworkKind::GridSquare;

    if (clearHero) {
        removeFile(heroPath(titleId));
        clearHeroDecodeCaches(titleId);
    }
    if (clearLogo) {
        removeFile(logoPath(titleId));
        removeFile(logoPath(titleId) + ".384x192.rgba-cache");
        removeFile(logoPath(titleId) + ".640x180.rgba-cache"); // legacy
    }
    if (clearIcon) {
        removeFile(localIconPath(titleId));
        removeFile(titleDirectory(titleId) + "/icon.img");
    }
    if (clearPoster) {
        removeFile(posterPath(titleId));
        removeFile(posterPath(titleId) + ".fit320x480.rgba-cache");
        removeFile(posterPath(titleId) + ".600x900.rgba-cache");
    }
    if (clearGridWide) {
        removeFile(gridWidePath(titleId));
        removeFile(gridWidePath(titleId) + ".460x215.rgba-cache");
    }
    if (clearGridSquare) {
        removeFile(gridSquarePath(titleId));
        removeFile(gridSquarePath(titleId) + ".512x512.rgba-cache");
    }

    nlohmann::json metadata = readMetadata(titleId);
    if (clearHero) {
        metadata["hero"] = false;
        metadata.erase("selectedHeroId");
        metadata.erase("selectedHeroIndex");
        metadata.erase("heroPresentation");
    }
    if (clearLogo) {
        metadata["logo"] = false;
        metadata.erase("selectedLogoId");
        metadata.erase("selectedLogoIndex");
    }
    if (clearIcon) {
        metadata["icon"] = false;
        metadata.erase("iconSource");
        metadata.erase("selectedIconId");
        metadata.erase("selectedIconIndex");
    }
    if (clearPoster) {
        metadata["poster"] = false;
        metadata.erase("selectedPosterId");
        metadata.erase("selectedPosterIndex");
    }
    if (clearGridWide) {
        metadata["gridWide"] = false;
        metadata.erase("selectedGridWideId");
        metadata.erase("selectedGridWideIndex");
    }
    if (clearGridSquare) {
        metadata["gridSquare"] = false;
        metadata.erase("selectedGridSquareId");
        metadata.erase("selectedGridSquareIndex");
    }

    const bool anyLeft = metadata.value("hero", false)
                      || metadata.value("logo", false)
                      || metadata.value("icon", false)
                      || metadata.value("poster", false)
                      || metadata.value("gridWide", false)
                      || metadata.value("gridSquare", false)
                      || std::filesystem::exists(heroPath(titleId), ec)
                      || std::filesystem::exists(logoPath(titleId), ec)
                      || std::filesystem::exists(localIconPath(titleId), ec)
                      || std::filesystem::exists(titleDirectory(titleId) + "/icon.img", ec)
                      || std::filesystem::exists(posterPath(titleId), ec)
                      || std::filesystem::exists(gridWidePath(titleId), ec)
                      || std::filesystem::exists(gridSquarePath(titleId), ec);
    ec.clear();
    if (!anyLeft) {
        removeFile(titleDirectory(titleId) + "/metadata.json");
        std::filesystem::remove(titleDirectory(titleId), ec);
    } else {
        std::ofstream output(titleDirectory(titleId) + "/metadata.json", std::ios::trunc);
        if (output.is_open())
            output << metadata.dump(2);
    }
    return removed;
}

int SteamGridDbManager::clearDecodeCaches() {
    std::error_code ec;
    if (!std::filesystem::exists(kCacheRoot, ec))
        return 0;
    int removed = 0;
    for (std::filesystem::recursive_directory_iterator it(kCacheRoot, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (ec) break;
        if (!it->is_regular_file(ec)) {
            ec.clear();
            continue;
        }
        const std::string name = it->path().filename().string();
        if (name.find(".rgba-cache") == std::string::npos)
            continue;
        if (std::filesystem::remove(it->path(), ec))
            ++removed;
        ec.clear();
    }
    return removed;
}

int SteamGridDbManager::clearUnusedArtwork(
    const std::vector<std::uint64_t>& keepTitleIds) {
    std::error_code ec;
    if (!std::filesystem::exists(kCacheRoot, ec))
        return 0;
    std::unordered_set<std::string> keep;
    keep.reserve(keepTitleIds.size());
    for (std::uint64_t id : keepTitleIds) {
        if (id == 0) continue;
        char buf[17];
        std::snprintf(buf, sizeof(buf), "%016llX",
                      static_cast<unsigned long long>(id));
        keep.emplace(buf);
    }
    int removed = 0;
    for (std::filesystem::directory_iterator it(kCacheRoot, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (ec) break;
        if (!it->is_directory(ec)) {
            ec.clear();
            continue;
        }
        const std::string name = it->path().filename().string();
        if (keep.count(name))
            continue;
        const auto n = std::filesystem::remove_all(it->path(), ec);
        if (!ec && n > 0)
            ++removed;
        ec.clear();
    }
    return removed;
}

int SteamGridDbManager::clearAllArtwork() {
    std::error_code ec;
    if (!std::filesystem::exists(kCacheRoot, ec))
        return 0;
    int removed = 0;
    for (std::filesystem::directory_iterator it(kCacheRoot, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (ec) break;
        if (!it->is_directory(ec)) {
            ec.clear();
            continue;
        }
        const auto n = std::filesystem::remove_all(it->path(), ec);
        if (!ec && n > 0)
            ++removed;
        ec.clear();
    }
    return removed;
}

bool SteamGridDbManager::start(const std::string& apiKey,
                               const std::vector<AppEntry>& apps) {
    if (apiKey.empty() || apps.empty()) return false;
    if (m_running.exchange(true)) return false;
    if (m_task.valid()) m_task.get();
    m_cancelRequested.store(false);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const std::uint64_t nextRevision = m_status.revision + 1;
        m_status = {};
        m_status.running = true;
        m_status.total = static_cast<int>(apps.size());
        m_status.message = "Starting SteamGridDB scan...";
        m_status.progress01 = 0.f;
        m_status.revision = nextRevision;
    }
    m_task = std::async(std::launch::async,
                        [this, apiKey, apps]() mutable {
                            scrape(std::move(apiKey), std::move(apps));
                        });
    return true;
}

bool SteamGridDbManager::startSelectNext(const std::string& apiKey,
                                         std::uint64_t titleId,
                                         const std::string& title,
                                         ArtworkKind kind, int direction) {
    if (apiKey.empty() || titleId == 0 || title.empty() || kind == ArtworkKind::None
        || m_running.exchange(true))
        return false;
    if (m_task.valid()) m_task.get();
    m_cancelRequested.store(false);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const std::uint64_t nextRevision = m_status.revision + 1;
        m_status = {};
        m_status.running = true;
        m_status.total = 1;
        m_status.currentTitle = title;
        m_status.message = "Loading SteamGridDB choices...";
        m_status.progress01 = 0.f;
        m_status.selectedKind = kind;
        m_status.revision = nextRevision;
    }
    m_task = std::async(std::launch::async,
                        [this, apiKey, titleId, title, kind, direction]() mutable {
                            selectNext(std::move(apiKey), titleId, std::move(title), kind,
                                       direction < 0 ? -1 : 1);
                        });
    return true;
}

void SteamGridDbManager::selectNext(std::string apiKey, std::uint64_t titleId,
                                    std::string title, ArtworkKind kind, int direction) {
    const std::list<std::string> headers = {
        "Authorization: Bearer " + apiKey,
        "Accept: application/json",
    };
    bool saved = false;
    int selectedIndex = -1;
    int selectionCount = 0;
    std::string message;
    try {
        nlohmann::json metadata = readMetadata(titleId);
        long long gameId = metadata.value("steamGridDbGameId", 0LL);
        std::string matchedName = metadata.value("steamGridDbName", std::string());
        float matchScore = metadata.value("matchScore", 0.f);
        if (gameId <= 0 || metadata.value("matcherVersion", 0) != kMatcherVersion) {
            const auto games = apiData(std::string(kApiBase) + "/search/autocomplete/"
                                       + percentEncode(title), headers);
            std::string closest;
            bool ambiguous = false;
            const auto* game = chooseGame(games, title, matchScore, closest, ambiguous);
            if (!game) throw std::runtime_error("No sufficiently close game match");
            gameId = game->at("id").get<long long>();
            matchedName = game->value("name", title);
        }

        const auto info = kindInfo(kind);
        const std::string destination = pathForKind(kind, titleId);
        std::string url = std::string(kApiBase) + info.endpoint + "/game/"
                        + std::to_string(gameId) + "?nsfw=false&humor=false";
        if (info.useStaticTypes)
            url += "&types=static";
        url += info.querySuffix;
        const auto images = apiData(url, headers);
        const auto ranked = rankedImages(images, info.requireLandscape,
                                         info.requirePortrait);
        selectionCount = static_cast<int>(ranked.size());
        if (ranked.empty()) throw std::runtime_error("No artwork available");
        std::error_code existingEc;
        const bool hasCurrent = metadata.value(info.flag, false)
            && std::filesystem::exists(destination, existingEc);
        const int currentIndex = hasCurrent ? metadata.value(info.indexKey, 0)
                                           : (direction > 0 ? -1 : 0);
        selectedIndex = (currentIndex + direction + selectionCount) % selectionCount;
        const std::string imageUrl = ranked[(size_t)selectedIndex]->value("url", std::string());
        std::error_code ec;
        std::filesystem::create_directories(titleDirectory(titleId), ec);
        if (info.prepareCache)
            removePreparedArtwork(kind, destination);
        saved = !imageUrl.empty() && saveBytes(destination, themeshop::http::getBytes(imageUrl));
        if (!saved) throw std::runtime_error("Artwork download failed");
        if (!prepareArtwork(kind, destination))
            throw std::runtime_error("Artwork decode failed");
        if (kind == ArtworkKind::Icon) {
            std::filesystem::remove(localIconPath(titleId), ec);
            invalidateArtProbe(titleId);
        }

        metadata["titleId"] = titleId;
        metadata["title"] = title;
        metadata["steamGridDbGameId"] = gameId;
        metadata["steamGridDbName"] = matchedName;
        metadata["matcherVersion"] = kMatcherVersion;
        metadata["matchScore"] = matchScore;
        metadata[info.indexKey] = selectedIndex;
        metadata[info.flag] = true;
        if (kind == ArtworkKind::Icon)
            metadata["iconSource"] = "steamgriddb";
        std::ofstream output(titleDirectory(titleId) + "/metadata.json", std::ios::trunc);
        if (output.is_open()) output << metadata.dump(2);
        message = std::string(info.label) + " " + std::to_string(selectedIndex + 1) + "/"
                + std::to_string(selectionCount) + " applied";
    } catch (const std::exception& ex) {
        message = ex.what();
        DebugLog::log("[steamgriddb] manual selection '%s' failed: %s",
                      title.c_str(), ex.what());
    }

    updateStatus([&](Status& status) {
        status.running = false;
        status.finished = true;
        status.completed = 1;
        status.matched = saved ? 1 : 0;
        status.failed = saved ? 0 : 1;
        status.currentTitle.clear();
        status.message = message;
        status.lastCompletedTitleId = titleId;
        status.selectedKind = kind;
        status.selectedIndex = selectedIndex;
        status.selectionCount = selectionCount;
        status.progress01 = 1.f;
    });
    m_running.store(false);
}

SteamGridDbManager::Status SteamGridDbManager::status() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_status;
}

void SteamGridDbManager::updateStatus(const std::function<void(Status&)>& change) {
    std::lock_guard<std::mutex> lock(m_mutex);
    change(m_status);
    ++m_status.revision;
}

void SteamGridDbManager::scrape(std::string apiKey, std::vector<AppEntry> apps) {
    const std::list<std::string> headers = {
        "Authorization: Bearer " + apiKey,
        "Accept: application/json",
    };
    const themeshop::http::AbortCheck shouldAbort = [this]() {
        return m_cancelRequested.load();
    };
    auto isFatalHttpError = [](const std::string& error) {
        return error.find("HTTP error 401") != std::string::npos
            || error.find("HTTP error 403") != std::string::npos
            || error.find("HTTP error 429") != std::string::npos;
    };
    auto fileHasData = [](const std::string& path) {
        std::error_code sizeEc;
        return std::filesystem::is_regular_file(path, sizeEc)
            && std::filesystem::file_size(path, sizeEc) > 0;
    };
    // SteamGridDB allows a limited number of requests per window. Ease off and
    // retry 429 responses so one busy minute does not leave the scan half done.
    auto fetchApi = [&](const std::string& url) {
        for (int attempt = 0;; ++attempt) {
            try {
                return apiData(url, headers, shouldAbort);
            } catch (const std::exception& ex) {
                const std::string error = ex.what();
                if (error.find("HTTP error 429") == std::string::npos || attempt >= 3)
                    throw;
                const int delayMs = 2000 << attempt;
                DebugLog::log("[steamgriddb] rate limited, retrying in %d ms", delayMs);
                for (int waited = 0; waited < delayMs; waited += 100) {
                    if (m_cancelRequested.load())
                        throw std::runtime_error("Cancelled");
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
            }
        }
    };

    std::error_code ec;
    std::filesystem::create_directories(kCacheRoot, ec);
    std::string fatalError;

    struct ScanKind {
        ArtworkKind kind;
        bool portrait;
        const char* metaKey;
    };
    const ScanKind scanKinds[] = {
        {ArtworkKind::Hero, false, "hero"},
        {ArtworkKind::Logo, false, "logo"},
        {ArtworkKind::Icon, false, "icon"},
        {ArtworkKind::Poster, true, "poster"},
        {ArtworkKind::GridWide, false, "gridWide"},
        {ArtworkKind::GridSquare, false, "gridSquare"},
    };
    const int kindCount = static_cast<int>(sizeof(scanKinds) / sizeof(scanKinds[0]));

    for (const auto& app : apps) {
        if (m_cancelRequested.load()) break;
        if (!app.isApplication() || app.titleId == 0) {
            updateStatus([](Status& s) {
                ++s.completed;
                s.progress01 = s.total > 0
                    ? static_cast<float>(s.completed) / static_cast<float>(s.total) : 1.f;
            });
            continue;
        }

        updateStatus([&](Status& s) {
            s.currentTitle = app.title;
            s.message = "Searching " + app.title;
            s.progress01 = s.total > 0
                ? static_cast<float>(s.completed) / static_cast<float>(s.total) : 0.f;
        });

        auto artworkPresent = [&](ArtworkKind kind) {
            if (kind == ArtworkKind::Icon) {
                std::error_code localEc;
                const std::string local = localIconPath(app.titleId);
                if (std::filesystem::exists(local, localEc))
                    return fileHasData(local);
                return fileHasData(pathForKind(kind, app.titleId));
            }
            return fileHasData(pathForKind(kind, app.titleId));
        };
        bool have[6]{};
        for (int i = 0; i < kindCount; ++i)
            have[i] = artworkPresent(scanKinds[i].kind);
        bool anyHave = false;
        bool allHave = true;
        int missingCount = 0;
        auto recount = [&]() {
            bool any = false;
            bool all = true;
            int missing = 0;
            for (int i = 0; i < kindCount; ++i) {
                any = any || have[i];
                all = all && have[i];
                if (!have[i]) ++missing;
            }
            anyHave = any;
            allHave = all;
            missingCount = missing;
        };
        recount();

        bool wrote = false;
        bool matched = anyHave;
        try {
            bool usedCachedMatch = false;
            nlohmann::json metadata = readMetadata(app.titleId);
            long long gameId = metadata.value("steamGridDbGameId", 0LL);
            if (gameId > 0 && cacheUsesCurrentMatcher(app.titleId))
                usedCachedMatch = true;
            // A complete set with a trusted match needs no network calls. A
            // stale or missing match is redone even when every file exists.
            if (!allHave || !usedCachedMatch) {
                if (!usedCachedMatch) {
                    // Stale metadata with no artwork left is safe to drop.
                    if (!anyHave) removeCachedArtwork(app.titleId);
                    if (m_cancelRequested.load())
                        throw std::runtime_error("Cancelled");
                    const std::string& searchTitle = app.steamGridDbTitle();
                    const auto games = fetchApi(std::string(kApiBase) + "/search/autocomplete/"
                                                + percentEncode(searchTitle));
                    if (m_cancelRequested.load())
                        throw std::runtime_error("Cancelled");
                    float matchScore = 0.f;
                    std::string closest;
                    bool ambiguous = false;
                    const auto* game = chooseGame(games, searchTitle, matchScore, closest, ambiguous);
                    if (!game) {
                        DebugLog::log("[steamgriddb] display='%s' search='%s' rejected candidates=%d closest='%s' score=%.2f ambiguous=%d",
                                      app.title.c_str(), searchTitle.c_str(),
                                      games.is_array() ? static_cast<int>(games.size()) : 0,
                                      closest.empty() ? "none" : closest.c_str(), matchScore,
                                      ambiguous ? 1 : 0);
                        throw std::runtime_error("No sufficiently close game match");
                    }
                    gameId = game->at("id").get<long long>();
                    DebugLog::log("[steamgriddb] display='%s' search='%s' matched '%s' score=%.2f id=%lld",
                                  app.title.c_str(), searchTitle.c_str(),
                                  game->value("name", std::string()).c_str(),
                                  matchScore, gameId);
                    // Files from an older matcher may belong to a different
                    // game. Drop them once the new match is known, but keep a
                    // local custom icon, then fill every kind from the new id.
                    bool keptLocalIcon = false;
                    if (anyHave) {
                        std::error_code localEc;
                        const std::string local = localIconPath(app.titleId);
                        keptLocalIcon = std::filesystem::exists(local, localEc)
                            && fileHasData(local);
                        removeCachedArtwork(app.titleId);
                        for (int i = 0; i < kindCount; ++i)
                            have[i] = scanKinds[i].kind == ArtworkKind::Icon
                                && keptLocalIcon;
                        recount();
                    }
                    metadata = nlohmann::json::object();
                    metadata["titleId"] = app.titleId;
                    metadata["title"] = app.title;
                    metadata["searchTitle"] = searchTitle;
                    metadata["steamGridDbGameId"] = gameId;
                    metadata["steamGridDbName"] = game->value("name", app.title);
                    metadata["matcherVersion"] = kMatcherVersion;
                    metadata["matchScore"] = matchScore;
                    if (keptLocalIcon) {
                        metadata["icon"] = true;
                        metadata["iconSource"] = "local";
                    }
                }
                const std::string dir = titleDirectory(app.titleId);
                std::filesystem::create_directories(dir, ec);
                ec.clear();

                int missingDone = 0;
                for (int i = 0; i < kindCount; ++i) {
                    if (have[i]) continue;
                    if (m_cancelRequested.load())
                        throw std::runtime_error("Cancelled");
                    const ScanKind& spec = scanKinds[i];
                    const auto info = kindInfo(spec.kind);
                    const std::string destination = pathForKind(spec.kind, app.titleId);
                    const float phaseStart = 0.08f
                        + 0.84f * static_cast<float>(missingDone)
                          / static_cast<float>(missingCount);
                    const float phaseSpan = 0.84f / static_cast<float>(missingCount);
                    ++missingDone;
                    try {
                        const std::string url = std::string(kApiBase) + info.endpoint
                            + "/game/" + std::to_string(gameId)
                            + "?nsfw=false&humor=false"
                            + (info.useStaticTypes ? "&types=static" : "")
                            + info.querySuffix;
                        const auto images = fetchApi(url);
                        if (m_cancelRequested.load())
                            throw std::runtime_error("Cancelled");
                        auto networkProgress = [&](std::uint64_t downloaded,
                                                   std::uint64_t total) {
                            const float fraction = total > 0
                                ? std::clamp(static_cast<float>(downloaded)
                                             / static_cast<float>(total), 0.f, 1.f)
                                : 0.f;
                            updateStatus([&](Status& s) {
                                s.message = "Downloading artwork for " + app.title;
                                s.progress01 = s.total > 0
                                    ? (static_cast<float>(s.completed)
                                       + phaseStart + phaseSpan * fraction)
                                        / static_cast<float>(s.total)
                                    : 0.f;
                            });
                        };
                        updateStatus([&](Status& s) {
                            s.message = "Downloading artwork for " + app.title;
                        });
                        const bool saved = fetchImage(images, spec.portrait, destination,
                                                      networkProgress, shouldAbort);
                        if (m_cancelRequested.load())
                            throw std::runtime_error("Cancelled");
                        if (saved && info.prepareCache) {
                            updateStatus([&](Status& s) {
                                s.message = "Preparing artwork for " + app.title;
                                s.progress01 = s.total > 0
                                    ? (static_cast<float>(s.completed) + phaseStart + phaseSpan)
                                        / static_cast<float>(s.total)
                                    : 0.f;
                            });
                            if (!prepareArtwork(spec.kind, destination)) {
                                // Never keep a cache file we could not decode:
                                // the next scan would treat it as complete.
                                std::error_code rmEc;
                                std::filesystem::remove(destination, rmEc);
                                throw std::runtime_error("Artwork decode failed");
                            }
                        }
                        if (saved) {
                            metadata[spec.metaKey] = true;
                            metadata.erase(info.idKey);
                            metadata.erase(info.indexKey);
                            if (spec.kind == ArtworkKind::Icon) {
                                std::error_code localEc;
                                std::filesystem::remove(localIconPath(app.titleId), localEc);
                                metadata["iconSource"] = "steamgriddb";
                            }
                            invalidateArtProbe(app.titleId);
                            // Save after each kind so a cancel or error later in
                            // this title keeps what already downloaded.
                            writeMetadata(app.titleId, metadata);
                            wrote = true;
                        }
                        DebugLog::log("[steamgriddb] '%s' %s candidates=%d saved=%d",
                                      app.title.c_str(), info.endpoint,
                                      images.is_array() ? static_cast<int>(images.size()) : 0,
                                      saved ? 1 : 0);
                    } catch (const std::exception& ex) {
                        const std::string error = ex.what();
                        if (error == "Cancelled" || m_cancelRequested.load())
                            throw;
                        if (isFatalHttpError(error))
                            throw;
                        // A missing or unsupported asset must not discard others.
                        DebugLog::log("[steamgriddb] '%s' %s failed: %s",
                                      app.title.c_str(), info.endpoint, error.c_str());
                    }
                }
                if (!wrote && !usedCachedMatch)
                    writeMetadata(app.titleId, metadata);
                matched = anyHave || wrote;
            }
        } catch (const std::exception& ex) {
            if (std::string(ex.what()) == "Cancelled" || m_cancelRequested.load())
                break;
            DebugLog::log("[steamgriddb] '%s' failed: %s", app.title.c_str(), ex.what());
            const std::string error = ex.what();
            if (isFatalHttpError(error)) {
                fatalError = error.find("HTTP error 429") != std::string::npos
                    ? "SteamGridDB rate limit reached; try again later"
                    : "The SteamGridDB API key was rejected";
            }
        }

        if (m_cancelRequested.load())
            break;

        updateStatus([&](Status& s) {
            ++s.completed;
            if (matched) ++s.matched;
            else ++s.failed;
            if (wrote)
                s.lastCompletedTitleId = app.titleId;
            s.progress01 = s.total > 0
                ? static_cast<float>(s.completed) / static_cast<float>(s.total) : 1.f;
        });
        if (!fatalError.empty()) {
            updateStatus([&](Status& s) {
                s.failed += std::max(0, s.total - s.completed);
                s.completed = s.total;
                s.message = fatalError;
            });
            break;
        }
    }

    updateStatus([&](Status& s) {
        s.running = false;
        s.finished = true;
        s.currentTitle.clear();
        if (m_cancelRequested.load())
            s.message = "SteamGridDB scan cancelled";
        else if (!fatalError.empty())
            s.message = fatalError;
        else
            s.message = "SteamGridDB scan complete";
        s.progress01 = 1.f;
    });
    m_running.store(false);
}
