#include "ui/art_decode.hpp"

#include <algorithm>
#include <limits>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

namespace resona::ui {

DecodedImage decodeImage(const std::vector<unsigned char>& bytes, int maxDimension) {
    DecodedImage result;
    if (bytes.empty() || bytes.size() > static_cast<size_t>(std::numeric_limits<int>::max())) return result;

    int width = 0;
    int height = 0;
    int channels = 0;
    unsigned char* pixels = stbi_load_from_memory(
        bytes.data(), static_cast<int>(bytes.size()), &width, &height, &channels, 4);
    if (pixels == nullptr || width <= 0 || height <= 0) {
        stbi_image_free(pixels);
        return result;
    }

    int targetW = width;
    int targetH = height;
    if (maxDimension > 0 && std::max(width, height) > maxDimension) {
        const float scale = static_cast<float>(maxDimension) / static_cast<float>(std::max(width, height));
        targetW = std::max(1, static_cast<int>(width * scale));
        targetH = std::max(1, static_cast<int>(height * scale));
    }

    result.width = targetW;
    result.height = targetH;
    result.rgba.resize(static_cast<size_t>(targetW) * targetH * 4);
    if (targetW == width && targetH == height) {
        std::copy(pixels, pixels + result.rgba.size(), result.rgba.begin());
    } else {
        for (int y = 0; y < targetH; ++y) {
            const int sy0 = y * height / targetH;
            const int sy1 = std::max(sy0 + 1, (y + 1) * height / targetH);
            for (int x = 0; x < targetW; ++x) {
                const int sx0 = x * width / targetW;
                const int sx1 = std::max(sx0 + 1, (x + 1) * width / targetW);
                int sum[4] = {0, 0, 0, 0};
                for (int sy = sy0; sy < sy1; ++sy) {
                    for (int sx = sx0; sx < sx1; ++sx) {
                        const unsigned char* src = pixels + (static_cast<size_t>(sy) * width + sx) * 4;
                        for (int c = 0; c < 4; ++c) sum[c] += src[c];
                    }
                }
                const int count = (sy1 - sy0) * (sx1 - sx0);
                unsigned char* dst = result.rgba.data() + (static_cast<size_t>(y) * targetW + x) * 4;
                for (int c = 0; c < 4; ++c) dst[c] = static_cast<unsigned char>(sum[c] / count);
            }
        }
    }
    stbi_image_free(pixels);
    return result;
}

}  // namespace resona::ui
