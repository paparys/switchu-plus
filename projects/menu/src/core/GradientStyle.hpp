#pragma once

#include <algorithm>

// Patterns offered by the animated background gradient. All styles share the
// deep graded console field and ambient clock; Sweep is the XMB-style silk
// wave. Each style also keeps its own speed, strength, scale, detail, closeness
// and variation tuning. Values are persisted in config.json, so append new
// styles rather than reordering the existing ones.
namespace switchu::ui {

enum class GradientStyle : int {
    Sweep = 0,
    Hoops,
    Dots,
    Curves,
    Lines,
    Splotches,
    Spiral,
    Ps3,
    Mesh,
    Count,
};

inline constexpr int kGradientStyleCount = static_cast<int>(GradientStyle::Count);
// Background gradient colours are picked from AccentPalette and stored as five
// slots; the user chooses how many of them are active (1..5).
inline constexpr int kGradientColorSlots = 5;

// PS3 and Mesh start from coherent palettes so their reference looks appear as
// soon as they are selected. These are only seed values: every gradient colour
// picker, the colour count and Main color strength stay authoritative and can
// recolour the whole pattern afterwards. Palette indices are 1-based and match
// AccentPalette's append-only order.
struct GradientStylePalettePreset {
    int colorA;
    int colorB;
    int colorC;
    int colorD;
    int colorE;
    int colorCount;
    int baseColor;
    int baseMix;
};

inline constexpr GradientStylePalettePreset kPs3GradientPreset {
    9,   // Purple: main field
    26,  // Violet: ribbon body
    25,  // Indigo: cool shadow colour
    27,  // Magenta: extra fold
    8,   // Pink: extra fold
    2,   // two colours at first, like the reference
    0,   // Auto main colour
    55,  // let the graded field show through the main colour
};

// Mesh is a full-screen colour field rather than a pattern over the field, so
// it starts with five colours and clears the default flat main-colour layer.
// An explicit red base at 0% keeps every seeded colour un-harmonised while
// painting no background wash; at 0% all five picks feed the mesh directly.
inline constexpr GradientStylePalettePreset kMeshGradientPreset {
    7,   // Red: warm upper-left field
    27,  // Magenta: centre bloom
    1,   // Blue: cool right-hand field
    25,  // Indigo: transition into the floor
    24,  // Navy: dark lower bloom
    5,   // use the full five-colour ramp
    7,   // explicit Red base prevents the Auto palette harmony mix
    0,   // no flat backdrop: the mesh owns the whole background
};

inline GradientStyle gradientStyleFromInt(int value) {
    return static_cast<GradientStyle>(
        std::clamp(value, 0, kGradientStyleCount - 1));
}

// Per-style tuning for the animated gradient. 100 is the tuned default for
// every field, so a config written before these values existed keeps the stock
// look. Ranges: speed 25..200%, intensity 0..150%, scale 50..200%, detail
// 25..175%, closeness 25..200% and variation 0..200%.
struct GradientStyleTuning {
    int speed = 100;
    int intensity = 100;
    int scale = 100;
    // Fine structure for the selected style. Below 100 a mode fades out its
    // secondary bands, pools or filaments; above 100 it adds features where
    // there is room and enriches beams, halos and sparkles. 100 is the tuned
    // look.
    int detail = 100;
    // How tightly the selected style packs its features. Higher pulls bands,
    // rings, pools, filaments and beams closer together; Curves compresses
    // every filament vertically around the centre and PS3 packs its ribbon
    // streams toward the sheet's centreline, so high values overlap. Mesh
    // tightens its colour pools around their centres, leaving more of the
    // surrounding blend visible. Other styles keep their outer field populated.
    // Lower spreads features farther apart. 100 is the tuned spacing.
    int closeness = 100;
    // How irregular the selected style looks. 0 draws even, uniform shapes and
    // regularises placement where the mode has a free layout; 100 is the tuned
    // organic look; higher exaggerates wobble, size differences and drift. Mesh
    // moves from a regular translating field at 0 to independently drifting
    // colour pools and a stronger domain warp above 100.
    int variation = 100;
};

} // namespace switchu::ui
