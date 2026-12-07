#pragma once

#include <nxui/core/Texture.hpp>
#include <nxui/core/Types.hpp>
#include <cstdint>

namespace nxui {
class Renderer;
}

// Soft-background sprites are pre-composited into one RGBA atlas. The layers
// of a mote all share one tint, so baking their alpha together is visually
// equivalent and turns hundreds of small triangles into one quad per mote.
// This helper owns the texture lifecycle instead of growing WaraWaraBackground
// with another set of GPU-resource flags.
class BackgroundSpriteAtlas {
public:
    enum class Tile {
        Mote0, Mote1, Mote2, Mote3,
        Bokeh0, Bokeh1, Bokeh2, Bokeh3,
        Glint,
        ShapeCircle, ShapeTriangle, ShapeSquare, ShapeDiamond, ShapeHexagon,
        Flare,
        Count,
    };

    enum class Shape {
        Circle, Triangle, Square, Diamond, Hexagon,
    };

    bool ensure(nxui::Renderer& ren, float shapeRoundness = 0.f);
    void invalidate();
    bool valid() const { return m_texture.valid(); }
    const nxui::Texture* texture() const { return &m_texture; }
    std::size_t gpuBytes() const {
        return m_texture.valid() ? m_texture.allocationSize() : 0;
    }

    // Framebuffer-independent source rectangle for drawTextureSub().
    nxui::Rect region(Tile tile) const;

    Tile moteTile(bool bokeh, float haloScale) const;
    Tile shapeTile(Shape shape) const {
        return static_cast<Tile>(static_cast<int>(Tile::ShapeCircle) +
                                 static_cast<int>(shape));
    }

    // Single layout source for painting and UV generation.
    static constexpr int kAtlasWidth = 512;
    static constexpr int kAtlasHeight = 128;
    static constexpr int kCellSize = 64;
    static constexpr int kColumns = 8;
    static constexpr int kInset = 2;
    static constexpr int kContent = kCellSize - 2 * kInset;

private:

    nxui::Texture m_texture;
    const nxui::Renderer* m_owner = nullptr;
    std::uint64_t m_ownerEpoch = 0;
    float m_shapeRoundness = -1.f;
    bool m_failed = false;
};
