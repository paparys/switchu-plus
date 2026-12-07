#pragma once

#include <nxui/core/Types.hpp>
#include <ui/AccentPalette.hpp>

#include <algorithm>
#include <vector>

namespace switchu::folders {

struct Entry {
    const char* key;       // i18n key for the option label
    const char* fallback;  // English name used when the key is missing
    nxui::Color color;
};

inline nxui::Color accentColor(const char* key) {
    return switchu::ui::accent::colorForKey(key);
}

// Shared by the folder icon, the folder options screen and the page indicator.
// Folder files store 0-based indexes into this list, so the first eight entries
// must keep their exact order and colours. New colours are appended.
//
// The extended entries reuse ui/AccentPalette.hpp's named colours, so the two
// pickers cannot drift. The count is derived from the list rather than repeated.
inline const std::vector<Entry>& palette() {
    static const std::vector<Entry> kPalette = {
        // Original eight folder colours. Do not reorder or remove these.
        {"folder.color_blue",   "Blue",   {0.22f, 0.68f, 0.86f, 1.f}},
        {"folder.color_green",  "Green",  {0.28f, 0.82f, 0.31f, 1.f}},
        {"folder.color_yellow", "Yellow", {0.98f, 0.77f, 0.12f, 1.f}},
        {"folder.color_orange", "Orange", {1.00f, 0.49f, 0.13f, 1.f}},
        {"folder.color_red",    "Red",    {0.93f, 0.28f, 0.30f, 1.f}},
        {"folder.color_pink",   "Pink",   {0.94f, 0.30f, 0.64f, 1.f}},
        {"folder.color_purple", "Purple", {0.57f, 0.29f, 0.88f, 1.f}},
        {"folder.color_gray",   "Gray",   {0.38f, 0.40f, 0.43f, 1.f}},
        // Extended range. Values come from the accent palette by name.
        {"folder.color_black",      "Black",      accentColor("settings.accent.black")},
        {"folder.color_white",      "White",      accentColor("settings.accent.white")},
        {"folder.color_dark_gray",  "Dark Gray",  accentColor("settings.accent.grey_dark")},
        {"folder.color_light_gray", "Light Gray", accentColor("settings.accent.grey_light")},
        {"folder.color_brown",      "Brown",      accentColor("settings.accent.brown")},
        {"folder.color_cream",      "Cream",      accentColor("settings.accent.cream")},
        {"folder.color_sand",       "Sand",       accentColor("settings.accent.sand")},
        {"folder.color_gold",       "Gold",       accentColor("settings.accent.gold")},
        {"folder.color_olive",      "Olive",      accentColor("settings.accent.olive")},
        {"folder.color_mint",       "Mint",       accentColor("settings.accent.mint")},
        {"folder.color_cyan",       "Cyan",       accentColor("settings.accent.cyan")},
        {"folder.color_sky_blue",   "Sky Blue",   accentColor("settings.accent.sky")},
        {"folder.color_navy",       "Navy",       accentColor("settings.accent.navy")},
        {"folder.color_indigo",     "Indigo",     accentColor("settings.accent.indigo")},
        {"folder.color_violet",     "Violet",     accentColor("settings.accent.violet")},
        {"folder.color_magenta",    "Magenta",    accentColor("settings.accent.magenta")},
        {"folder.color_rose",       "Rose",       accentColor("settings.accent.rose")},
        {"folder.color_coral",      "Coral",      accentColor("settings.accent.coral")},
        {"folder.color_peach",      "Peach",      accentColor("settings.accent.peach")},
        {"folder.color_forest",     "Forest",     accentColor("settings.accent.forest")},
        {"folder.color_slate",      "Slate",      accentColor("settings.accent.slate")},
        {"folder.color_royal_blue", "Royal Blue", accentColor("settings.accent.blue")},
        {"folder.color_teal",       "Teal",       accentColor("settings.accent.teal")},
        {"folder.color_lime",       "Lime",       accentColor("settings.accent.lime")},
    };
    return kPalette;
}

inline int count() {
    return static_cast<int>(palette().size());
}

// New folders still cycle through the original eight colours; the extended
// colours are opt-in so an upgrade does not repaint new folders unexpectedly.
inline constexpr int kFolderDefaultColorCount = 8;

inline int clampColorIndex(int index) {
    return std::clamp(index, 0, count() - 1);
}

inline nxui::Color colorForIndex(int index) {
    const auto& entries = palette();
    return entries[static_cast<std::size_t>(clampColorIndex(index))].color;
}

} // namespace switchu::folders
