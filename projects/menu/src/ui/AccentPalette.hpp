#pragma once

#include <nxui/Theme.hpp>

#include <array>
#include <string_view>

// One palette for every colour picker in settings (liquid glass, accent,
// background and shortcut gradients) and for the accent sweep itself. Names,
// order and RGB values live here only, so the dropdown label in a tab and the
// colour the renderer receives can never drift apart.
//
// The first nine entries are the original palette. Keep them in this order:
// saved configurations store 1-based indexes into this list, and reordering
// would silently repaint an existing menu. New colours are appended.
namespace switchu::ui::accent {

struct Entry {
    const char* key;       // i18n key for the option label
    const char* fallback;  // English name used when the key is missing
    nxui::Color color;
};

inline constexpr int kColorCount = 32;

inline const std::array<Entry, kColorCount>& palette() {
    static const std::array<Entry, kColorCount> kPalette = {{
        {"settings.accent.blue",   "Blue",   {0.32f, 0.55f, 0.95f, 1.f}},
        {"settings.accent.teal",   "Teal",   {0.20f, 0.72f, 0.72f, 1.f}},
        {"settings.accent.green",  "Green",  {0.35f, 0.78f, 0.45f, 1.f}},
        {"settings.accent.lime",   "Lime",   {0.65f, 0.85f, 0.30f, 1.f}},
        {"settings.accent.amber",  "Amber",  {0.95f, 0.72f, 0.28f, 1.f}},
        {"settings.accent.orange", "Orange", {0.95f, 0.52f, 0.24f, 1.f}},
        {"settings.accent.red",    "Red",    {0.90f, 0.32f, 0.34f, 1.f}},
        {"settings.accent.pink",   "Pink",   {0.93f, 0.45f, 0.72f, 1.f}},
        {"settings.accent.purple", "Purple", {0.62f, 0.45f, 0.92f, 1.f}},
        // Neutrals, including pure black and pure white.
        {"settings.accent.black",      "Black",      {0.00f, 0.00f, 0.00f, 1.f}},
        {"settings.accent.white",      "White",      {1.00f, 1.00f, 1.00f, 1.f}},
        {"settings.accent.grey_dark",  "Dark Grey",  {0.20f, 0.21f, 0.24f, 1.f}},
        {"settings.accent.grey",       "Grey",       {0.45f, 0.46f, 0.50f, 1.f}},
        {"settings.accent.grey_light", "Light Grey", {0.72f, 0.74f, 0.78f, 1.f}},
        {"settings.accent.brown",      "Brown",      {0.55f, 0.36f, 0.22f, 1.f}},
        {"settings.accent.cream",      "Cream",      {0.96f, 0.94f, 0.85f, 1.f}},
        {"settings.accent.sand",       "Sand",       {0.85f, 0.78f, 0.62f, 1.f}},
        {"settings.accent.gold",       "Gold",       {0.90f, 0.75f, 0.30f, 1.f}},
        {"settings.accent.yellow",     "Yellow",     {0.97f, 0.90f, 0.35f, 1.f}},
        {"settings.accent.olive",      "Olive",      {0.55f, 0.58f, 0.25f, 1.f}},
        {"settings.accent.mint",       "Mint",       {0.45f, 0.90f, 0.68f, 1.f}},
        {"settings.accent.cyan",       "Cyan",       {0.25f, 0.85f, 0.92f, 1.f}},
        {"settings.accent.sky",        "Sky Blue",   {0.42f, 0.72f, 0.98f, 1.f}},
        {"settings.accent.navy",       "Navy",       {0.18f, 0.26f, 0.52f, 1.f}},
        {"settings.accent.indigo",     "Indigo",     {0.36f, 0.34f, 0.78f, 1.f}},
        {"settings.accent.violet",     "Violet",     {0.55f, 0.32f, 0.85f, 1.f}},
        {"settings.accent.magenta",    "Magenta",    {0.85f, 0.30f, 0.85f, 1.f}},
        {"settings.accent.rose",       "Rose",       {0.95f, 0.55f, 0.65f, 1.f}},
        {"settings.accent.coral",      "Coral",      {0.98f, 0.48f, 0.40f, 1.f}},
        {"settings.accent.peach",      "Peach",      {0.98f, 0.72f, 0.55f, 1.f}},
        {"settings.accent.forest",     "Forest",     {0.20f, 0.48f, 0.32f, 1.f}},
        {"settings.accent.slate",      "Slate",      {0.36f, 0.44f, 0.52f, 1.f}},
    }};
    return kPalette;
}

inline constexpr int count() {
    return kColorCount;
}

// The "Gradient" entry follows the colours in selectors that offer it:
// 0 = Theme, 1..count() = palette, count() + 1 = Gradient.
inline constexpr int gradientOption() {
    return kColorCount + 1;
}

// 0 means "leave the theme alone"; 1..count() index the palette above.
inline bool valid(int idx) {
    return idx >= 1 && idx <= count();
}

inline nxui::Color colorFor(int idx) {
    return valid(idx) ? palette()[static_cast<std::size_t>(idx - 1)].color
                      : nxui::Color::white();
}

// Named lookup for other palettes that reuse these colours. Keyed by the
// stable i18n key rather than a position, so reordering this palette cannot
// silently recolour another picker.
inline nxui::Color colorForKey(std::string_view key) {
    for (const auto& entry : palette()) {
        if (key == entry.key)
            return entry.color;
    }
    return nxui::Color::white();
}

} // namespace switchu::ui::accent
