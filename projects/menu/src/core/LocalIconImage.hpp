#pragma once

#include <cstdint>
#include <string>
#include <vector>

/// Bounded decode helper shared by the local game-icon picker and importer.
/// It rejects oversized inputs before decoding and scales the result into a
/// small RGBA image, so the menu never holds a full-resolution photo in RAM.
namespace switchu::local_icons {

struct Image {
    std::vector<std::uint8_t> rgba;
    int width = 0;
    int height = 0;
};

bool decode(const std::string& sourcePath, int maxSide, Image& out,
            std::string* error = nullptr);
bool savePng(const std::string& path, const Image& image);

} // namespace switchu::local_icons
