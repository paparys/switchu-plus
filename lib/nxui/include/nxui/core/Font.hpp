#pragma once
#include <nxui/core/Types.hpp>
#include "Texture.hpp"
#include <SDL2/SDL_ttf.h>
#include <cstdint>
#include <array>
#include <memory>
#include <string>
#include <unordered_map>
#include <list>
#include <vector>

namespace nxui {

class Renderer;
class GpuDevice;

class Font {
public:
    Font() = default;
    ~Font();

    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;

    bool load(GpuDevice& gpu, Renderer& ren,
              const std::string& path, int ptSize);

    // Open a TTF/OTF already mapped in memory (e.g. pl shared font). The buffer
    // must outlive this Font (Nintendo sharedmem does).
    bool loadFromMemory(GpuDevice& gpu, Renderer& ren,
                        const void* data, std::size_t size, int ptSize);

    // Extra faces consulted when the primary font lacks a glyph (CJK).
    bool addFallbackFromMemory(const void* data, std::size_t size);
    void clearFallbacks();
    // Face that can draw `cp`: the primary, or the first fallback that has it.
    TTF_Font* fontForCodepoint(std::uint32_t cp) const;
    bool primaryCovers(const std::string& text) const;
    // True when the primary face or one of the fallbacks can draw `cp`.
    bool hasGlyph(std::uint32_t cp) const;

    // Render a string to a texture (cached) and draw it
    void draw(Renderer& ren, const std::string& text,
              const Vec2& pos, const Color& color, float scale = 1.f);

    // Measure text dimensions
    Vec2 measure(const std::string& text) const;

    // Clear all cached glyph textures (call before GPU descriptor reset)
    void clearCache();
    // Shared ASCII atlas budget for this font. Non-ASCII text still uses the
    // whole-string cache below.
    std::size_t atlasBytes() const { return m_atlasBytes; }

    bool maintenanceRequested() const { return m_maintenanceRequested; }
    std::size_t cacheBytes() const { return m_cacheBytes; }
    std::size_t cacheEntryCount() const { return m_lruList.size(); }
    void trimCache(std::size_t maxEntries = 72,
                   std::size_t maxBytes = 2u * 1024u * 1024u);

    int ptSize() const { return m_ptSize; }

    std::uint64_t revision() const { return m_revision; }
    bool valid() const { return m_font != nullptr; }

private:
    // Render full string to texture. Keyed by text + raster pixel size, so a
    // label drawn at 120% is rasterized at 120% instead of magnified.
    Texture* getOrRender(GpuDevice& gpu, Renderer& ren, const std::string& text,
                         float scale);
    TTF_Font* fontForPixels(int pixelSize);
    TTF_Font* fontForCodepointPixels(std::uint32_t cp, int pixelSize);
    std::vector<TTF_Font*> fallbackFacesForPixels(int pixelSize);
    void closeSizeFonts();
    // Rasterize `text` with the fallback faces participating (CJK/Korean runs).
    SDL_Surface* renderMixedSurface(const std::string& text, int pixelSize);

    struct AtlasGlyph {
        int page = -1;
        int sx = 0, sy = 0;
        int w = 0, h = 0;
        int minX = 0;
        int maxY = 0;
        int advance = 0;
        bool present = false;
    };
    struct Atlas {
        int pixelSize = 0;
        int ascent = 0;
        std::array<AtlasGlyph, 95> glyphs{};
        std::vector<std::unique_ptr<Texture>> pages;
        std::size_t bytes = 0;
        bool ready = false;
    };
    bool drawWithAtlas(Renderer& ren, const std::string& text,
                       const Vec2& pos, const Color& color, float scale);
    Atlas* atlasForSize(int pixelSize);
    void clearAtlases();

    TTF_Font* m_font = nullptr;
    // Fallback faces (shared CJK/Korean fonts) at the same point size as the primary.
    std::vector<TTF_Font*> m_fallbacks;
    struct MemoryFaceSource {
        const void* data = nullptr;
        std::size_t size = 0;
    };
    std::vector<MemoryFaceSource> m_fallbackSources;
    void closePrimary();
    std::string m_path;
    const void* m_memoryData = nullptr;
    std::size_t m_memorySize = 0;
    // Extra faces opened at the raster size a scaled label asks for. A handful
    // of sizes covers every scale the UI uses; the base face stays for measure().
    std::unordered_map<int, TTF_Font*> m_sizeFonts;
    std::unordered_map<int, std::vector<TTF_Font*>> m_sizeFallbacks;
    struct MeasureEntry {
        Vec2 size{};
        std::uint64_t lastUse = 0;
    };
    mutable std::unordered_map<std::string, MeasureEntry> m_measureCache;
    mutable std::uint64_t m_measureClock = 0;
    // Reused lookup key for the string-texture LRU, so a draw does not allocate.
    std::string m_keyScratch;
    int       m_ptSize = 0;
    GpuDevice* m_gpu = nullptr;
    Renderer*  m_ren = nullptr;
    std::uint64_t m_revision = 0;

    static constexpr std::size_t kMaxCacheEntries = 144;
    static constexpr std::size_t kMaxCacheBytes = 4u * 1024u * 1024u;
    static constexpr std::size_t kGpuHeadroom = 768u * 1024u;
    static constexpr int kAtlasPageSize = 512;
    static constexpr int kAtlasMaxPages = 6;
    static constexpr std::size_t kAtlasMaxBytes = 6u * 1024u * 1024u;

    std::unordered_map<int, std::unique_ptr<Atlas>> m_atlases;
    std::size_t m_atlasBytes = 0;

    struct CacheEntry {
        std::string key;
        Texture     tex;
        int         w = 0, h = 0;
    };
    using LruList = std::list<CacheEntry>;
    using LruMap  = std::unordered_map<std::string, LruList::iterator>;

    LruList m_lruList;
    LruMap  m_lruMap;
    std::size_t m_cacheBytes = 0;
    bool m_maintenanceRequested = false;
};

} // namespace nxui
