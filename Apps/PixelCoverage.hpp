#pragma once
#include "ViewportSize.hpp"
#include <algorithm>

namespace haniya {
struct PixelCoverage {
    int pixels = 0;
    int left = width, top = height, right = -1, bottom = -1;
    int sampleX = 0, sampleY = 0;
    int longest = 0;
    void add(int start, int end, int y) {
        pixels += end - start;
        left = std::min(left, start);
        right = std::max(right, end - 1);
        top = std::min(top, y);
        bottom = y;
        // Unlike a bounding box centre, the midpoint of a visible run is on the object.
        if (end - start > longest) {
            longest = end - start;
            sampleX = (start + end) / 2;
            sampleY = y;
        }
    }
};
}
