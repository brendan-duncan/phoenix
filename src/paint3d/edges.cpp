#include "edges.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace painted3d {

ModelEdges edgesOf(const Model& model, const Item& item, double degrees)
{
    ModelEdges out;
    const std::vector<Vec3>& rest = model.atRest();
    Bounds box;
    for (uint32_t i = 0; i < item.positionCount; ++i)
        box.add(rest[item.firstPosition + i]);
    const double near = std::max(length(box.high - box.low) * 1e-6, 1e-12);

    // Each point goes by the first one that lies where it does, looked for
    // in the cells around as well, as two may lie either side of a cell's end.
    std::vector<uint32_t> as(item.positionCount);
    std::unordered_multimap<uint64_t, uint32_t> cells;
    cells.reserve(item.positionCount);
    const auto cell = [](int64_t x, int64_t y, int64_t z) {
        return static_cast<uint64_t>(x) * 0x9E3779B97F4A7C15ull ^ static_cast<uint64_t>(y) * 0xC2B2AE3D27D4EB4Full
            ^ static_cast<uint64_t>(z) * 0x165667B19E3779F9ull;
    };
    for (uint32_t i = 0; i < item.positionCount; ++i)
    {
        const Vec3& p = rest[item.firstPosition + i];
        const double side = near * 4.0;
        const Vec3 on{(p.x - box.low.x) / side, (p.y - box.low.y) / side, (p.z - box.low.z) / side};
        const auto nearby = [](double v, int64_t (&to)[2]) {
            to[0] = static_cast<int64_t>(std::floor(v));
            to[1] = v - std::floor(v) < 0.5 ? to[0] - 1 : to[0] + 1;
        };
        int64_t xs[2];
        int64_t ys[2];
        int64_t zs[2];
        nearby(on.x, xs);
        nearby(on.y, ys);
        nearby(on.z, zs);
        as[i] = i;
        for (int k = 0; k < 8 && as[i] == i; ++k)
        {
            const auto [from, to] = cells.equal_range(cell(xs[k & 1], ys[k >> 1 & 1], zs[k >> 2]));
            for (auto it = from; it != to; ++it)
                if (length(rest[item.firstPosition + it->second] - p) <= near)
                {
                    as[i] = it->second;
                    break;
                }
        }
        if (as[i] == i)
            cells.emplace(cell(xs[0], ys[0], zs[0]), i);
    }

    const auto normal = [&](uint32_t t) {
        const Triangle& one = model.triangles[t];
        return normalized(cross(rest[one.b] - rest[one.a], rest[one.c] - rest[one.a]));
    };
    struct Met
    {
        size_t edge = 0;
        int count = 0;
    };
    std::unordered_map<uint64_t, Met> met;
    for (uint32_t p = item.firstPart; p < item.firstPart + item.partCount; ++p)
    {
        const Part& part = model.parts[p];
        for (uint32_t t = part.firstTriangle; t < part.firstTriangle + part.triangleCount; ++t)
        {
            const Triangle& one = model.triangles[t];
            // The other side of a double-sided one.
            if (t > part.firstTriangle && one.a == model.triangles[t - 1].a && one.b == model.triangles[t - 1].c && one.c == model.triangles[t - 1].b)
                continue;
            const uint32_t corners[3] = {as[one.a - item.firstPosition], as[one.b - item.firstPosition], as[one.c - item.firstPosition]};
            for (int k = 0; k < 3; ++k)
            {
                const uint32_t a = std::min(corners[k], corners[(k + 1) % 3]);
                const uint32_t b = std::max(corners[k], corners[(k + 1) % 3]);
                if (a == b)
                    continue;
                Met& found = met[static_cast<uint64_t>(a) << 32 | b];
                if (++found.count == 1)
                {
                    found.edge = out.edges.size();
                    out.edges.push_back({a + item.firstPosition, b + item.firstPosition, t, ModelEdges::kNone, false});
                }
                else
                    out.edges[found.edge].other = found.count == 2 ? t : ModelEdges::kNone;
            }
        }
    }
    const double level = std::cos(degrees * 3.14159265358979 / 180.0);
    struct Ends
    {
        int count = 0;
        Vec3 way;
        bool turns = false;
    };
    std::unordered_map<uint32_t, Ends> ends;
    for (ModelEdges::Edge& edge : out.edges)
    {
        edge.hard = edge.other == ModelEdges::kNone || dot(normal(edge.one), normal(edge.other)) < level;
        if (!edge.hard)
            continue;
        const Vec3 way = normalized(rest[edge.b] - rest[edge.a]);
        for (const auto& [end, out_] : {std::pair(edge.a, way), std::pair(edge.b, way * -1.0)})
        {
            Ends& at = ends[end];
            // Two that go on from each other pass through; any more meet.
            at.turns = at.turns || (at.count > 0 && -dot(at.way, out_) < level);
            at.way = out_;
            ++at.count;
        }
    }
    for (const auto& [point, at] : ends)
        if (at.count != 2 || at.turns)
            out.corners.push_back(point);
    std::sort(out.corners.begin(), out.corners.end());
    return out;
}

} // namespace painted3d
