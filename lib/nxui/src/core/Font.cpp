#include <nxui/core/Font.hpp>
#include <nxui/core/Renderer.hpp>
#include <nxui/core/GpuDevice.hpp>
#include <SDL2/SDL.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

namespace {

// Rasterize at (or above) the requested size in quarter steps. Below 1x the
// base raster is kept and minified, which stays sharper than a tiny bitmap.
float textRasterBucket(float scale) {
    return std::max(1.f, std::round(std::clamp(scale, 0.1f, 4.f) * 4.f) / 4.f);
}

} // namespace

namespace nxui {

namespace {

bool nextUtf8(const char*& p, const char* end, std::uint32_t& cp) {
    if (p >= end)
        return false;
    const unsigned char c0 = static_cast<unsigned char>(*p++);
    if (c0 < 0x80) {
        cp = c0;
        return true;
    }
    if ((c0 & 0xE0) == 0xC0 && p < end) {
        const unsigned char c1 = static_cast<unsigned char>(*p++);
        cp = (std::uint32_t(c0 & 0x1F) << 6) | std::uint32_t(c1 & 0x3F);
        return true;
    }
    if ((c0 & 0xF0) == 0xE0 && p + 1 < end) {
        const unsigned char c1 = static_cast<unsigned char>(*p++);
        const unsigned char c2 = static_cast<unsigned char>(*p++);
        cp = (std::uint32_t(c0 & 0x0F) << 12) | (std::uint32_t(c1 & 0x3F) << 6)
            | std::uint32_t(c2 & 0x3F);
        return true;
    }
    if ((c0 & 0xF8) == 0xF0 && p + 2 < end) {
        const unsigned char c1 = static_cast<unsigned char>(*p++);
        const unsigned char c2 = static_cast<unsigned char>(*p++);
        const unsigned char c3 = static_cast<unsigned char>(*p++);
        cp = (std::uint32_t(c0 & 0x07) << 18) | (std::uint32_t(c1 & 0x3F) << 12)
            | (std::uint32_t(c2 & 0x3F) << 6) | std::uint32_t(c3 & 0x3F);
        return true;
    }
    cp = 0xFFFD;
    return true;
}

TTF_Font* openMemoryFace(const void* data, std::size_t size, int ptSize) {
    if (!data || size == 0 || ptSize <= 0)
        return nullptr;
    SDL_RWops* rw = SDL_RWFromConstMem(data, static_cast<int>(size));
    if (!rw)
        return nullptr;
    // freesrc=1 frees the RWops wrapper only; const sharedmem stays mapped.
    TTF_Font* font = TTF_OpenFontRW(rw, 1, ptSize);
    if (!font)
        std::fprintf(stderr, "[Font] TTF_OpenFontRW failed: %s\n", TTF_GetError());
    return font;
}

} // namespace

Font::~Font() {
    clearAtlases();
    closeSizeFonts();
    clearFallbacks();
    if (m_font) TTF_CloseFont(m_font);
}

void Font::closeSizeFonts() {
    for (auto& entry : m_sizeFonts) {
        if (entry.second && entry.second != m_font)
            TTF_CloseFont(entry.second);
    }
    m_sizeFonts.clear();
    for (auto& entry : m_sizeFallbacks) {
        for (TTF_Font* face : entry.second) {
            if (face)
                TTF_CloseFont(face);
        }
    }
    m_sizeFallbacks.clear();
}

void Font::clearFallbacks() {
    for (TTF_Font* face : m_fallbacks) {
        if (face)
            TTF_CloseFont(face);
    }
    m_fallbacks.clear();
    for (auto& entry : m_sizeFallbacks) {
        for (TTF_Font* face : entry.second) {
            if (face)
                TTF_CloseFont(face);
        }
    }
    m_sizeFallbacks.clear();
    m_fallbackSources.clear();
}

void Font::closePrimary() {
    if (m_font) {
        TTF_CloseFont(m_font);
        m_font = nullptr;
    }
}

bool Font::load(GpuDevice& gpu, Renderer& ren,
                const std::string& path, int ptSize)
{
    TTF_Font* newFont = TTF_OpenFont(path.c_str(), ptSize);
    if (!newFont) {
        std::fprintf(stderr, "[Font] TTF_OpenFont failed: %s\n", TTF_GetError());
        return false;
    }

    closeSizeFonts();
    clearFallbacks();
    m_measureCache.clear();

    if (m_font)
        TTF_CloseFont(m_font);

    m_font = newFont;
    m_path = path;
    m_memoryData = nullptr;
    m_memorySize = 0;
    m_gpu = &gpu;
    m_ren = &ren;
    m_ptSize = ptSize;
    ++m_revision;
    clearCache();
    return true;
}

bool Font::loadFromMemory(GpuDevice& gpu, Renderer& ren,
                          const void* data, std::size_t size, int ptSize)
{
    TTF_Font* newFont = openMemoryFace(data, size, ptSize);
    if (!newFont)
        return false;

    closeSizeFonts();
    clearFallbacks();
    closePrimary();
    m_font = newFont;
    m_path.clear();
    m_memoryData = data;
    m_memorySize = size;
    m_gpu = &gpu;
    m_ren = &ren;
    m_ptSize = ptSize;
    m_measureCache.clear();
    ++m_revision;
    clearCache();
    return true;
}

bool Font::addFallbackFromMemory(const void* data, std::size_t size) {
    if (!m_font || m_ptSize <= 0)
        return false;
    TTF_Font* face = openMemoryFace(data, size, m_ptSize);
    if (!face)
        return false;
    m_fallbacks.push_back(face);
    m_fallbackSources.push_back(MemoryFaceSource{data, size});
    ++m_revision;
    clearCache();
    return true;
}

std::vector<TTF_Font*> Font::fallbackFacesForPixels(int pixelSize) {
    if (pixelSize == m_ptSize)
        return m_fallbacks;
    auto cached = m_sizeFallbacks.find(pixelSize);
    if (cached != m_sizeFallbacks.end())
        return cached->second;
    std::vector<TTF_Font*> faces;
    faces.reserve(m_fallbackSources.size());
    for (const MemoryFaceSource& source : m_fallbackSources) {
        TTF_Font* face = openMemoryFace(source.data, source.size, pixelSize);
        if (face)
            faces.push_back(face);
    }
    m_sizeFallbacks[pixelSize] = faces;
    return faces;
}

TTF_Font* Font::fontForCodepointPixels(std::uint32_t cp, int pixelSize) {
    TTF_Font* primary = fontForPixels(pixelSize);
    if (primary && TTF_GlyphIsProvided32(primary, cp))
        return primary;
    const std::vector<TTF_Font*> faces = fallbackFacesForPixels(pixelSize);
    for (TTF_Font* face : faces) {
        if (face && TTF_GlyphIsProvided32(face, cp))
            return face;
    }
    return primary ? primary : m_font;
}

TTF_Font* Font::fontForCodepoint(std::uint32_t cp) const {
    if (m_font && TTF_GlyphIsProvided32(m_font, cp))
        return m_font;
    for (TTF_Font* face : m_fallbacks) {
        if (face && TTF_GlyphIsProvided32(face, cp))
            return face;
    }
    return m_font;
}

bool Font::primaryCovers(const std::string& text) const {
    if (!m_font)
        return false;
    if (m_fallbacks.empty())
        return true;
    const char* p = text.data();
    const char* end = p + text.size();
    std::uint32_t cp = 0;
    while (nextUtf8(p, end, cp)) {
        if (cp == 0)
            continue;
        if (!TTF_GlyphIsProvided32(m_font, cp))
            return false;
    }
    return true;
}

bool Font::hasGlyph(std::uint32_t cp) const {
    if (m_font && TTF_GlyphIsProvided32(m_font, cp))
        return true;
    for (TTF_Font* face : m_fallbacks) {
        if (face && TTF_GlyphIsProvided32(face, cp))
            return true;
    }
    return false;
}

SDL_Surface* Font::renderMixedSurface(const std::string& text, int pixelSize) {
    if (!m_font || text.empty())
        return nullptr;

    SDL_Color white = {255, 255, 255, 255};

    // Mixed-script path: render each glyph with the first face that provides it.
    struct GlyphBlit {
        SDL_Surface* surface = nullptr;
        int advance = 0;
        int minx = 0;
        int maxy = 0;
    };
    std::vector<GlyphBlit> glyphs;
    glyphs.reserve(text.size());

    int totalAdvance = 0;
    int maxAscent = 0;
    int maxDescent = 0;
    const char* p = text.data();
    const char* end = p + text.size();
    std::uint32_t cp = 0;
    while (nextUtf8(p, end, cp)) {
        if (cp == 0)
            continue;
        TTF_Font* face = fontForCodepointPixels(cp, pixelSize);
        if (!face)
            face = m_font;
        int minx = 0, maxx = 0, miny = 0, maxy = 0, advance = 0;
        if (TTF_GlyphMetrics32(face, cp, &minx, &maxx, &miny, &maxy, &advance) != 0)
            advance = TTF_FontHeight(face) / 2;
        SDL_Surface* g = TTF_RenderGlyph32_Blended(face, cp, white);
        GlyphBlit blit{};
        blit.surface = g;
        blit.advance = advance > 0 ? advance : (g ? g->w : 0);
        blit.minx = minx;
        blit.maxy = maxy;
        glyphs.push_back(blit);
        totalAdvance += blit.advance;
        maxAscent = std::max(maxAscent, TTF_FontAscent(face));
        maxDescent = std::max(maxDescent, -TTF_FontDescent(face));
    }

    if (glyphs.empty())
        return nullptr;

    const int width = std::max(1, totalAdvance + 2);
    const int height = std::max(1, maxAscent + maxDescent + 2);
    SDL_Surface* out = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32,
                                                      SDL_PIXELFORMAT_ABGR8888);
    if (!out) {
        for (auto& g : glyphs)
            if (g.surface) SDL_FreeSurface(g.surface);
        return nullptr;
    }
    SDL_SetSurfaceBlendMode(out, SDL_BLENDMODE_BLEND);

    int penX = 0;
    const int baseline = maxAscent;
    for (auto& g : glyphs) {
        if (g.surface) {
            SDL_Rect dst{
                penX + g.minx,
                baseline - g.maxy,
                g.surface->w,
                g.surface->h};
            SDL_BlitSurface(g.surface, nullptr, out, &dst);
            SDL_FreeSurface(g.surface);
            g.surface = nullptr;
        }
        penX += g.advance;
    }
    return out;
}

Vec2 Font::measure(const std::string& text) const {
    if (!m_font || text.empty()) return {0, 0};
    // Measured with the base face so layout is stable no matter which raster
    // size happened to be cached for drawing; the cache keeps SDL_ttf off the
    // hot path for labels that are measured every frame.
    ++m_measureClock;
    const auto cached = m_measureCache.find(text);
    if (cached != m_measureCache.end()) {
        cached->second.lastUse = m_measureClock;
        return cached->second.size;
    }
    int w = 0, h = 0;
    if (primaryCovers(text)) {
        TTF_SizeUTF8(m_font, text.c_str(), &w, &h);
    } else {
        // Mixed-script strings: sum advances from the first face that owns each
        // glyph so Korean/CJK labels get the same width they render with.
        int totalAdvance = 0;
        int maxAscent = 0;
        int maxDescent = 0;
        const char* p = text.data();
        const char* end = p + text.size();
        std::uint32_t cp = 0;
        while (nextUtf8(p, end, cp)) {
            if (cp == 0)
                continue;
            TTF_Font* face = fontForCodepoint(cp);
            if (!face)
                face = m_font;
            int minx = 0, maxx = 0, miny = 0, maxy = 0, advance = 0;
            if (TTF_GlyphMetrics32(face, cp, &minx, &maxx, &miny, &maxy, &advance) != 0)
                advance = TTF_FontHeight(face) / 2;
            totalAdvance += advance > 0 ? advance : 0;
            maxAscent = std::max(maxAscent, TTF_FontAscent(face));
            maxDescent = std::max(maxDescent, -TTF_FontDescent(face));
        }
        w = totalAdvance + 2;
        h = maxAscent + maxDescent + 2;
        if (w <= 2 || h <= 2)
            TTF_SizeUTF8(m_font, text.c_str(), &w, &h);
    }
    const Vec2 size{(float)w, (float)h};
    constexpr std::size_t kMeasureCacheMax = 1024;
    if (m_measureCache.size() >= kMeasureCacheMax) {
        // Drop only the least-recently-used slice. The old eviction erased an
        // arbitrary 256 entries, so hot labels could vanish while short-lived
        // ellipsize prefixes stayed. Keep the hot entries and free 64 slots.
        constexpr std::size_t kEvict = 64;
        std::vector<std::pair<std::uint64_t, const std::string*>> oldest;
        oldest.reserve(m_measureCache.size());
        for (const auto& entry : m_measureCache)
            oldest.emplace_back(entry.second.lastUse, &entry.first);
        std::nth_element(oldest.begin(), oldest.begin() + kEvict, oldest.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
        for (std::size_t i = 0; i < kEvict && i < oldest.size(); ++i)
            m_measureCache.erase(*oldest[i].second);
    }
    m_measureCache[text] = MeasureEntry{size, m_measureClock};
    return size;
}

void Font::clearCache() {
    clearAtlases();
    m_lruList.clear();
    m_lruMap.clear();
    m_cacheBytes = 0;
    m_maintenanceRequested = false;
}

void Font::clearAtlases() {
    m_atlases.clear();
    m_atlasBytes = 0;
}

void Font::trimCache(std::size_t maxEntries, std::size_t maxBytes) {
    while (!m_lruList.empty() &&
           (m_lruList.size() > maxEntries || m_cacheBytes > maxBytes)) {
        auto victim = std::prev(m_lruList.end());
        const std::size_t bytes = victim->tex.allocationSize();
        m_lruMap.erase(victim->key);
        m_lruList.erase(victim);
        m_cacheBytes = bytes <= m_cacheBytes ? m_cacheBytes - bytes : 0;
    }
    m_maintenanceRequested = false;
}

Texture* Font::getOrRender(GpuDevice& gpu, Renderer& ren, const std::string& text,
                           float scale) {
    const int pixelSize = std::max(1, static_cast<int>(std::lround(
        m_ptSize * textRasterBucket(scale))));
    // drawText runs for every label every frame, so building
    // text + '\x1f' + std::to_string() allocated a fresh key string per call.
    // Reuse one scratch buffer (capacity kept between calls) instead.
    m_keyScratch.assign(text);
    m_keyScratch.push_back('\x1f');
    char sizeBuf[12];
    const auto sizeConv = std::to_chars(sizeBuf, sizeBuf + sizeof(sizeBuf), pixelSize);
    m_keyScratch.append(sizeBuf, sizeConv.ptr);
    const std::string& key = m_keyScratch;

    // Cache hit: promote to the front.
    auto it = m_lruMap.find(key);
    if (it != m_lruMap.end()) {
        m_lruList.splice(m_lruList.begin(), m_lruList, it->second);
        return &it->second->tex;
    }

    // Render the string via SDL_ttf at the size it will be drawn. Strings the
    // primary face cannot fully draw (Korean/CJK) take the per-glyph fallback
    // path so shared system fonts contribute the missing syllables.
    SDL_Color white = {255, 255, 255, 255};
    SDL_Surface* surface = nullptr;
    if (primaryCovers(text)) {
        TTF_Font* face = fontForPixels(pixelSize);
        surface = TTF_RenderUTF8_Blended(face ? face : m_font, text.c_str(), white);
    } else {
        surface = renderMixedSurface(text, pixelSize);
        if (!surface) {
            TTF_Font* face = fontForPixels(pixelSize);
            surface = TTF_RenderUTF8_Blended(face ? face : m_font, text.c_str(), white);
        }
    }
    if (!surface) return nullptr;

    SDL_Surface* rgba = SDL_ConvertSurfaceFormat(surface, SDL_PIXELFORMAT_ABGR8888, 0);
    SDL_FreeSurface(surface);
    if (!rgba) return nullptr;

    SDL_LockSurface(rgba);
    const uint8_t* pixels = static_cast<const uint8_t*>(rgba->pixels);
    int w = rgba->w, h = rgba->h, pitch = rgba->pitch;

    constexpr std::size_t kTextureAllocationAlignment = 4096u;
    const std::size_t estimatedBytes =
        (static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u +
         kTextureAllocationAlignment - 1u) &
        ~(kTextureAllocationAlignment - 1u);
    // Both display modes render at 1280x720, so the cache budgets stay fixed.
    // Evict least-recently-used strings instead of refusing to draw. This used
    // to return nullptr once the cache reached its cap, which made every label
    // with a not-yet-cached string vanish instead of re-rasterizing.
    while (!m_lruList.empty() &&
           (m_lruList.size() >= kMaxCacheEntries ||
            m_cacheBytes + estimatedBytes > kMaxCacheBytes)) {
        auto victim = std::prev(m_lruList.end());
        const std::size_t freed = victim->tex.allocationSize();
        m_lruMap.erase(victim->key);
        m_lruList.erase(victim);
        m_cacheBytes = freed <= m_cacheBytes ? m_cacheBytes - freed : 0;
    }
    if (m_cacheBytes + estimatedBytes > kMaxCacheBytes ||
        gpu.imageMemoryAvailable() < estimatedBytes + kGpuHeadroom) {
        m_maintenanceRequested = true;
        SDL_UnlockSurface(rgba);
        SDL_FreeSurface(rgba);
        return nullptr;
    }

    m_lruList.emplace_front();
    auto& entry = m_lruList.front();
    entry.key = key;
    entry.w = w;
    entry.h = h;
    if (!entry.tex.loadFromSurface(gpu, ren, pixels, w, h, pitch)) {
        m_lruList.pop_front();
        m_maintenanceRequested = true;
        SDL_UnlockSurface(rgba);
        SDL_FreeSurface(rgba);
        return nullptr;
    }
    m_cacheBytes += entry.tex.allocationSize();

    SDL_UnlockSurface(rgba);
    SDL_FreeSurface(rgba);

    m_lruMap[key] = m_lruList.begin();
    return &m_lruList.front().tex;
}

TTF_Font* Font::fontForPixels(int pixelSize) {
    if (!m_font || pixelSize <= 0 || pixelSize == m_ptSize)
        return m_font;
    const auto cached = m_sizeFonts.find(pixelSize);
    if (cached != m_sizeFonts.end())
        return cached->second;
    TTF_Font* font = nullptr;
    if (!m_path.empty()) {
        font = TTF_OpenFont(m_path.c_str(), pixelSize);
    } else if (m_memoryData && m_memorySize > 0) {
        font = openMemoryFace(m_memoryData, m_memorySize, pixelSize);
    }
    if (!font)
        return m_font;
    m_sizeFonts[pixelSize] = font;
    return font;
}

Font::Atlas* Font::atlasForSize(int pixelSize) {
    auto found = m_atlases.find(pixelSize);
    if (found != m_atlases.end())
        return found->second.get();
    if (!m_gpu || !m_ren || !m_font || pixelSize <= 0)
        return nullptr;

    TTF_Font* face = fontForPixels(pixelSize);
    if (!face || (pixelSize != m_ptSize && face == m_font))
        return nullptr;

    auto atlas = std::make_unique<Atlas>();
    atlas->pixelSize = pixelSize;
    atlas->ascent = TTF_FontAscent(face);

    constexpr int kSize = kAtlasPageSize;
    constexpr int kPad = 1;
    constexpr std::size_t kPageBytes =
        static_cast<std::size_t>(kSize) * static_cast<std::size_t>(kSize) * 4u;
    std::vector<std::vector<std::uint8_t>> pagePixels;
    int cursorX = kPad;
    int cursorY = kPad;
    int rowHeight = 0;

    auto addPage = [&]() -> bool {
        if ((int)atlas->pages.size() >= kAtlasMaxPages)
            return false;
        if (m_atlasBytes + atlas->bytes + kPageBytes + kGpuHeadroom >
            m_gpu->imageMemoryAvailable())
            return false;
        if (m_atlasBytes + atlas->bytes + kPageBytes > kAtlasMaxBytes)
            return false;
        pagePixels.emplace_back(kPageBytes, 0u);
        cursorX = kPad;
        cursorY = kPad;
        rowHeight = 0;
        return true;
    };

    if (!addPage()) {
        m_atlases.emplace(pixelSize, std::move(atlas));
        return nullptr;
    }

    SDL_Color white = {255, 255, 255, 255};
    bool ok = true;
    for (int code = 32; code <= 126 && ok; ++code) {
        AtlasGlyph& glyph = atlas->glyphs[(std::size_t)(code - 32)];
        int minX = 0, maxX = 0, minY = 0, maxY = 0, advance = 0;
        if (TTF_GlyphMetrics(face, (Uint16)code, &minX, &maxX, &minY, &maxY,
                             &advance) != 0) {
            glyph.advance = 0;
            glyph.present = false;
            continue;
        }
        glyph.minX = minX;
        glyph.maxY = maxY;
        glyph.advance = advance;

        SDL_Surface* surface = TTF_RenderGlyph_Blended(face, (Uint16)code, white);
        if (!surface) {
            glyph.present = false;
            continue;
        }
        SDL_Surface* rgba = SDL_ConvertSurfaceFormat(surface, SDL_PIXELFORMAT_ABGR8888, 0);
        SDL_FreeSurface(surface);
        if (!rgba) {
            ok = false;
            break;
        }
        const int gw = rgba->w;
        const int gh = rgba->h;
        if (gw <= 0 || gh <= 0 || gw >= kSize || gh >= kSize) {
            SDL_FreeSurface(rgba);
            glyph.present = false;
            continue;
        }

        if (cursorX + gw + kPad > kSize) {
            cursorX = kPad;
            cursorY += rowHeight + kPad;
            rowHeight = 0;
        }
        if (cursorY + gh + kPad > kSize) {
            if (!addPage()) {
                SDL_FreeSurface(rgba);
                ok = false;
                break;
            }
        }

        SDL_LockSurface(rgba);
        auto& pixels = pagePixels.back();
        const int pitch = rgba->pitch;
        const auto* src = static_cast<const std::uint8_t*>(rgba->pixels);
        for (int row = 0; row < gh; ++row) {
            std::memcpy(pixels.data() +
                            (static_cast<std::size_t>(cursorY + row) * kSize +
                             static_cast<std::size_t>(cursorX)) * 4u,
                        src + static_cast<std::size_t>(row) * static_cast<std::size_t>(pitch),
                        static_cast<std::size_t>(gw) * 4u);
        }
        SDL_UnlockSurface(rgba);
        SDL_FreeSurface(rgba);

        glyph.page = static_cast<int>(pagePixels.size()) - 1;
        glyph.sx = cursorX;
        glyph.sy = cursorY;
        glyph.w = gw;
        glyph.h = gh;
        glyph.present = true;
        cursorX += gw + kPad;
        rowHeight = std::max(rowHeight, gh);
    }

    if (ok) {
        for (auto& pixels : pagePixels) {
            auto tex = std::make_unique<Texture>();
            if (!tex->loadFromSurface(*m_gpu, *m_ren, pixels.data(), kSize, kSize,
                                      kSize * 4)) {
                ok = false;
                break;
            }
            atlas->bytes += tex->allocationSize();
            atlas->pages.push_back(std::move(tex));
        }
    }

    if (!ok || atlas->pages.empty()) {
        atlas->pages.clear();
        atlas->bytes = 0;
        atlas->ready = false;
    } else {
        atlas->ready = true;
        m_atlasBytes += atlas->bytes;
        m_maintenanceRequested = true;
    }

    Atlas* raw = atlas.get();
    m_atlases.emplace(pixelSize, std::move(atlas));
    return raw;
}

bool Font::drawWithAtlas(Renderer& ren, const std::string& text,
                         const Vec2& pos, const Color& color, float scale) {
    for (unsigned char c : text) {
        if (c < 32 || c > 126)
            return false;
    }
    if (text.empty() || !m_gpu)
        return false;

    const float displayScale = std::max(1.f, m_gpu->displayScale());
    const int pixelSize = std::max(1, static_cast<int>(std::lround(
        m_ptSize * textRasterBucket(scale * displayScale))));
    Atlas* atlas = atlasForSize(pixelSize);
    if (!atlas || !atlas->ready)
        return false;

    const float bucket = textRasterBucket(scale * displayScale);
    const float glyphScale = scale / bucket;
    const float x = std::round(pos.x * displayScale) / displayScale;
    const float y = std::round(pos.y * displayScale) / displayScale;

    // The whole-string fallback draws the string's ink box at pos, and Label
    // measures that same ink box for layout. Anchor the atlas path to it too:
    // glyphs are placed relative to the string's own ink top/left instead of the
    // font's ascender line. Anchoring to the ascender line pushed every ASCII
    // string down by an amount that depended on its tallest glyph, so text sat
    // off its measured box and strings with different glyph coverage (or the
    // non-ASCII fallback) disagreed vertically.
    int inkTop = 0;
    int inkLeft = 0;
    {
        int top = 0;
        int left = 0;
        bool any = false;
        for (unsigned char c : text) {
            const AtlasGlyph& glyph = atlas->glyphs[(std::size_t)(c - 32)];
            if (!glyph.present || glyph.w <= 0 || glyph.h <= 0)
                continue;
            const int glyphTop = atlas->ascent - glyph.maxY;
            if (!any || glyphTop < top) top = glyphTop;
            if (!any || glyph.minX < left) left = glyph.minX;
            any = true;
        }
        if (any) {
            inkTop = top;
            inkLeft = left;
        }
    }

    float pen = 0.f;
    for (unsigned char c : text) {
        const AtlasGlyph& glyph = atlas->glyphs[(std::size_t)(c - 32)];
        if (glyph.page >= 0 && glyph.page < (int)atlas->pages.size() &&
            glyph.present && glyph.w > 0 && glyph.h > 0) {
            const Texture* tex = atlas->pages[(std::size_t)glyph.page].get();
            if (tex && tex->valid()) {
                const float gx = x + (float)(pen + glyph.minX - inkLeft) * glyphScale;
                const float gy = y +
                    (float)((atlas->ascent - glyph.maxY) - inkTop) * glyphScale;
                ren.drawTextureSub(tex,
                                   {(float)glyph.sx, (float)glyph.sy,
                                    (float)glyph.w, (float)glyph.h},
                                   {gx, gy, (float)glyph.w * glyphScale,
                                    (float)glyph.h * glyphScale},
                                   color);
            }
        }
        pen += (float)glyph.advance;
    }
    return true;
}

void Font::draw(Renderer& ren, const std::string& text,
                const Vec2& pos, const Color& color, float scale) {
    if (!m_font || !m_gpu || text.empty()) return;

    // Per-glyph atlas drawing is off. It places every glyph from its own
    // metrics, and on this renderer that kept surfacing as letters drifting
    // vertically inside words. The whole-string path below is SDL_ttf's own
    // layout of the string, so its pixels are exactly what measure() reports
    // and what Label positions; there is no per-glyph math left to get wrong.
    // The atlas builder and drawWithAtlas stay in the file behind this switch
    // so it can be re-enabled once it can be checked on a console.
    static constexpr bool kUseGlyphAtlas = false;
    if (kUseGlyphAtlas && drawWithAtlas(ren, text, pos, color, scale))
        return;

    // The framebuffer is 1280x720 in both modes, so UI coordinates map 1:1.
    const float renderScale = scale;
    Texture* tex = getOrRender(*m_gpu, ren, text, renderScale);
    if (!tex || !tex->valid()) return;

    // The texture was rasterized at a quarter-step bucket at or above the draw
    // size, so this is a near-1:1 sample (usually a slight minify) instead of a
    // magnification of a 24 pt bitmap.
    const float rasterScale = scale / textRasterBucket(renderScale);
    float w = tex->width()  * rasterScale;
    float h = tex->height() * rasterScale;
    // Snap the origin to a whole framebuffer pixel.
    const float x = std::round(pos.x);
    const float y = std::round(pos.y);
    ren.drawTexture(tex, {x, y, w, h}, color);
}

} // namespace nxui
