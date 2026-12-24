#pragma once

#include <cstdint>
#include <string>

enum class AppLayoutMode : std::uint8_t {
    Grid,
    DynamicLine,
};

// User-facing HOME arrangement. Grid presets all use AppLayoutMode::Grid;
// keeping the preset separate avoids adding a third navigation/art mode to
// every Grid/DynamicLine branch in the menu.
enum class HomeLayoutPreset : std::uint8_t {
    Carousel,
    Shelf,
    Showcase,
    PosterWall,
    Deck,
    Cover,
    Metro,
    Grid,
    Flow,
    Fan,
    List,
    Switch,
    WiiU,
    Wii,
};

inline constexpr int kHomeLayoutPresetCount = 14;

struct HomeLayoutGeometry {
    int columns;
    int rows;
};

inline HomeLayoutGeometry homeLayoutGeometry(HomeLayoutPreset preset) {
    switch (preset) {
        case HomeLayoutPreset::Shelf:      return {5, 2};
        case HomeLayoutPreset::Showcase:   return {3, 2};
        case HomeLayoutPreset::PosterWall: return {6, 2};
        case HomeLayoutPreset::Deck:       return {3, 2};
        case HomeLayoutPreset::Cover:      return {2, 2};
        case HomeLayoutPreset::Metro:      return {4, 3};
        case HomeLayoutPreset::Grid:       return {5, 3};
        case HomeLayoutPreset::Flow:       return {5, 3};
        case HomeLayoutPreset::Fan:        return {5, 3};
        case HomeLayoutPreset::List:       return {1, 5};
        case HomeLayoutPreset::Switch:     return {5, 3};
        case HomeLayoutPreset::WiiU:       return {5, 3};
        case HomeLayoutPreset::Wii:        return {4, 3};
        case HomeLayoutPreset::Carousel:
        default:                           return {5, 3};
    }
}

inline const char* homeLayoutKey(HomeLayoutPreset preset) {
    switch (preset) {
        case HomeLayoutPreset::Shelf:      return "shelf";
        case HomeLayoutPreset::Showcase:   return "showcase";
        case HomeLayoutPreset::PosterWall: return "poster_wall";
        case HomeLayoutPreset::Deck:       return "deck";
        case HomeLayoutPreset::Cover:      return "cover";
        case HomeLayoutPreset::Metro:      return "metro";
        case HomeLayoutPreset::Grid:       return "grid";
        case HomeLayoutPreset::Flow:       return "flow";
        case HomeLayoutPreset::Fan:        return "fan";
        case HomeLayoutPreset::List:       return "list";
        case HomeLayoutPreset::Switch:     return "switch";
        case HomeLayoutPreset::WiiU:       return "wiiu";
        case HomeLayoutPreset::Wii:        return "wii";
        case HomeLayoutPreset::Carousel:
        default:                           return "carousel";
    }
}

inline HomeLayoutPreset homeLayoutFromKey(const std::string& key) {
    if (key == "shelf") return HomeLayoutPreset::Shelf;
    if (key == "showcase") return HomeLayoutPreset::Showcase;
    if (key == "poster_wall" || key == "posterwall") return HomeLayoutPreset::PosterWall;
    if (key == "deck") return HomeLayoutPreset::Deck;
    if (key == "cover") return HomeLayoutPreset::Cover;
    if (key == "metro") return HomeLayoutPreset::Metro;
    if (key == "grid") return HomeLayoutPreset::Grid;
    if (key == "flow") return HomeLayoutPreset::Flow;
    if (key == "fan" || key == "halo") return HomeLayoutPreset::Fan;
    if (key == "list") return HomeLayoutPreset::List;
    if (key == "switch") return HomeLayoutPreset::Switch;
    if (key == "wiiu" || key == "wii_u") return HomeLayoutPreset::WiiU;
    if (key == "wii") return HomeLayoutPreset::Wii;
    return HomeLayoutPreset::Carousel;
}

// Flow and Fan are carousel variants: same single-row engine, tuned
// presentation. Fan keeps the focused card upright and fans up to two
// neighbours either side, using the same poster/single-row art pipeline.
inline bool homeLayoutIsDynamicLine(HomeLayoutPreset preset) {
    return preset == HomeLayoutPreset::Carousel
        || preset == HomeLayoutPreset::Flow
        || preset == HomeLayoutPreset::Fan
        || preset == HomeLayoutPreset::Switch;
}

inline bool homeLayoutIsGrid(HomeLayoutPreset preset) {
    return !homeLayoutIsDynamicLine(preset);
}
