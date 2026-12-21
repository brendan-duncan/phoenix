#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace fla::tracking {

struct GrayFrame
{
    const uint8_t* data;
    int width, height, stride;
};

/// Search around the last good position. Match the original patch each
/// time to limit drift. Reject blank patches and low-confidence matches.
inline bool trackPoint(GrayFrame reference, GrayFrame next, int originX, int originY, int& x, int& y)
{
    constexpr int radius = 5, search = 16, side = 2 * radius + 1;
    if (!reference.data || !next.data || reference.width != next.width || reference.height != next.height ||
        reference.stride < reference.width || next.stride < next.width ||
        originX < radius || originY < radius || originX >= reference.width - radius ||
        originY >= reference.height - radius || x < 0 || y < 0 || x >= next.width || y >= next.height)
        return false;
    auto row = [](GrayFrame frame, int line) { return frame.data + static_cast<size_t>(frame.stride) * line; };
    double sum = 0, squares = 0;
    for (int j = -radius; j <= radius; ++j)
        for (int i = -radius; i <= radius; ++i)
        {
            const int p = row(reference, originY+j)[originX+i];
            sum += p;
            squares += p * p;
        }
    const double variance = squares - sum * sum / (side * side);
    if (variance < 36 * side * side)
        return false;
    double best = -1;
    int bestX = x, bestY = y;
    for (int v = std::max(radius, y-search); v <= std::min(next.height-radius-1, y+search); ++v)
        for (int u = std::max(radius, x-search); u <= std::min(next.width-radius-1, x+search); ++u)
        {
            double total = 0, energy = 0, product = 0;
            for (int j = -radius; j <= radius; ++j)
            {
                const auto* a = row(reference, originY+j) + originX;
                const auto* b = row(next, v+j) + u;
                for (int i = -radius; i <= radius; ++i)
                {
                    total += b[i];
                    energy += b[i]*b[i];
                    product += a[i]*b[i];
                }
            }
            const double spread = energy - total * total / (side * side);
            if (spread < 16 * side * side)
                continue;
            const double corr = (product - sum * total / (side * side)) / std::sqrt(variance * spread);
            const double score = corr - 0.0001 * ((u-x)*(u-x) + (v-y)*(v-y));
            if (score > best)
            {
                best = score;
                bestX = u;
                bestY = v;
            }
        }
    if (best < 0.75)
        return false;
    x = bestX;
    y = bestY;
    return true;
}

} // namespace fla::tracking
