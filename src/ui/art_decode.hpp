#pragma once

#include <vector>

namespace resona::ui {

struct DecodedImage {
    int width = 0;
    int height = 0;
    std::vector<unsigned char> rgba;
};

DecodedImage decodeImage(const std::vector<unsigned char>& bytes, int maxDimension = 0);

}  // namespace resona::ui
