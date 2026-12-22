#include "LocalIconImage.hpp"

#include <nxui/third_party/stb/stb_image.h>
#include <nxui/third_party/stb/stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <memory>
#include <system_error>
#include <vector>

namespace switchu::local_icons {
namespace {

constexpr std::uint64_t kMaxImageBytes = 32ull << 20;
constexpr int kMaxSourceSide = 4096;
constexpr std::uint64_t kMaxSourcePixels = 8000000ull;

void setError(std::string* error, const char* message) {
    if (error) *error = message;
}

} // namespace

bool decode(const std::string& sourcePath, int maxSide, Image& out,
            std::string* error) {
    out = {};
    if (error) error->clear();
    if (sourcePath.empty()) {
        setError(error, "Image file not found.");
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(sourcePath, ec)) {
        setError(error, "Image file not found.");
        return false;
    }
    ec.clear();
    const auto fileSize = std::filesystem::file_size(sourcePath, ec);
    if (ec || fileSize == 0) {
        setError(error, "Image file is empty.");
        return false;
    }
    if (fileSize > kMaxImageBytes) {
        setError(error, "Image file is too large.");
        return false;
    }

    int width = 0, height = 0, channels = 0;
    if (!stbi_info(sourcePath.c_str(), &width, &height, &channels)
        || width <= 0 || height <= 0) {
        setError(error, "Unsupported image. Use PNG, JPEG, BMP or GIF.");
        return false;
    }
    const std::uint64_t pixels = static_cast<std::uint64_t>(width)
                               * static_cast<std::uint64_t>(height);
    if (width > kMaxSourceSide || height > kMaxSourceSide
        || pixels > kMaxSourcePixels) {
        setError(error, "Image is too large. Use an image up to 8 megapixels.");
        return false;
    }

    stbi_uc* raw = stbi_load(sourcePath.c_str(), &width, &height, &channels, 4);
    if (!raw || width <= 0 || height <= 0) {
        if (raw) stbi_image_free(raw);
        setError(error, "Could not read image. The file may be damaged.");
        return false;
    }
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixelsGuard(
        raw, &stbi_image_free);

    const int limit = maxSide > 0 ? maxSide : 512;
    if (width <= limit && height <= limit) {
        out.rgba.assign(raw, raw + static_cast<std::size_t>(width) * height * 4u);
        out.width = width;
        out.height = height;
        return true;
    }

    const float scale = std::min(
        static_cast<float>(limit) / static_cast<float>(width),
        static_cast<float>(limit) / static_cast<float>(height));
    const int dstW = std::max(1, static_cast<int>(width * scale + 0.5f));
    const int dstH = std::max(1, static_cast<int>(height * scale + 0.5f));
    out.rgba.resize(static_cast<std::size_t>(dstW) * dstH * 4u);

    struct XSample {
        int x0;
        int x1;
        float fx;
        float invFx;
    };
    std::vector<XSample> xSamples(static_cast<std::size_t>(dstW));
    const float scaleX = static_cast<float>(width) / dstW;
    for (int x = 0; x < dstW; ++x) {
        const float srcXf = (x + 0.5f) * scaleX - 0.5f;
        int x0 = static_cast<int>(srcXf);
        if (x0 < 0) x0 = 0;
        int x1 = x0 + 1;
        if (x1 >= width) x1 = width - 1;
        const float fx = srcXf - x0;
        xSamples[static_cast<std::size_t>(x)] = {x0, x1, fx, 1.f - fx};
    }
    const float scaleY = static_cast<float>(height) / dstH;
    for (int y = 0; y < dstH; ++y) {
        const float srcYf = (y + 0.5f) * scaleY - 0.5f;
        int y0 = static_cast<int>(srcYf);
        if (y0 < 0) y0 = 0;
        int y1 = y0 + 1;
        if (y1 >= height) y1 = height - 1;
        const float fy = srcYf - y0;
        const float invFy = 1.f - fy;
        for (int x = 0; x < dstW; ++x) {
            const XSample& sample = xSamples[static_cast<std::size_t>(x)];
            const stbi_uc* p00 = raw + (static_cast<std::size_t>(y0) * width
                                        + sample.x0) * 4u;
            const stbi_uc* p10 = raw + (static_cast<std::size_t>(y0) * width
                                        + sample.x1) * 4u;
            const stbi_uc* p01 = raw + (static_cast<std::size_t>(y1) * width
                                        + sample.x0) * 4u;
            const stbi_uc* p11 = raw + (static_cast<std::size_t>(y1) * width
                                        + sample.x1) * 4u;
            std::uint8_t* dst = out.rgba.data()
                + (static_cast<std::size_t>(y) * dstW + x) * 4u;
            for (int c = 0; c < 4; ++c) {
                dst[c] = static_cast<std::uint8_t>(
                    p00[c] * sample.invFx * invFy
                    + p10[c] * sample.fx * invFy
                    + p01[c] * sample.invFx * fy
                    + p11[c] * sample.fx * fy + 0.5f);
            }
        }
    }
    out.width = dstW;
    out.height = dstH;
    return true;
}

bool savePng(const std::string& path, const Image& image) {
    if (path.empty() || image.width <= 0 || image.height <= 0
        || image.rgba.size()
            != static_cast<std::size_t>(image.width) * image.height * 4u)
        return false;
    return stbi_write_png(path.c_str(), image.width, image.height, 4,
                          image.rgba.data(), image.width * 4) != 0;
}

} // namespace switchu::local_icons
