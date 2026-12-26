#include "lines.h"

#include "../util/parallel.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <unordered_map>

namespace painted3d {

namespace {

/// How far apart the points of a line are, in pixels.
constexpr double kStep = 4.0;
/// How far past the picture's edge lines go on, so that a wide one is not
/// seen to end there.
constexpr double kPast = 24.0;

double noiseOf(uint32_t seed, uint32_t k)
{
    uint32_t h = seed * 0x9E3779B1u + k * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return h / 4294967296.0;
}

double drift(uint32_t seed, double x)
{
    const uint32_t from = static_cast<uint32_t>(x);
    const double t = x - from;
    const double a = noiseOf(seed, from);
    return a + (noiseOf(seed, from + 1) - a) * t * t * (3.0 - 2.0 * t);
}

class Finder
{
public:
    Finder(const Model& model, const Camera& camera, const std::vector<float>& depths, const LineOptions& options, const RenderSettings& settings)
        : _model(model)
        , _camera(camera)
        , _axes(cameraAxes(camera))
        , _focal(focalOf(camera))
        , _cx(middleX(camera))
        , _cy(middleY(camera))
        , _depths(depths)
        , _options(options)
        , _settings(settings)
    {}

    void find(const Item& item, const ModelEdges& edges, std::vector<ModelLine>& out) const
    {
        // Which of them are lines, seen from here.
        std::vector<uint32_t> chosen;
        std::unordered_map<uint32_t, std::vector<uint32_t>> at;
        for (uint32_t i = 0; i < edges.edges.size(); ++i)
        {
            const ModelEdges::Edge& edge = edges.edges[i];
            const bool ends = edge.other == ModelEdges::kNone;
            const bool one = toCamera(edge.one);
            const bool other = ends ? one : toCamera(edge.other);
            if (_settings.leavesOut(_model.triangles[edge.one].part))
                continue;
            if (ends || one != other ? !_options.outlines : !_options.creases || !edge.hard || !(one || other))
                continue;
            chosen.push_back(i);
            at[edge.a].push_back(i);
            at[edge.b].push_back(i);
        }
        std::vector<uint8_t> used(edges.edges.size(), 0);
        for (const uint32_t begin : chosen)
        {
            if (used[begin])
                continue;
            used[begin] = 1;
            // On from both of its ends, by the edge that turns least.
            std::vector<uint32_t> points{edges.edges[begin].a, edges.edges[begin].b};
            for (int side = 0; side < 2; ++side)
            {
                for (;;)
                {
                    const uint32_t end = points.back();
                    const Vec3 way = normalized(_model.positions[end] - _model.positions[points[points.size() - 2]]);
                    double straightest = 0.35;
                    uint32_t next = UINT32_MAX;
                    for (const uint32_t i : at[end])
                    {
                        if (used[i])
                            continue;
                        const uint32_t far = edges.edges[i].a == end ? edges.edges[i].b : edges.edges[i].a;
                        const double turn = dot(way, normalized(_model.positions[far] - _model.positions[end]));
                        if (turn > straightest)
                        {
                            straightest = turn;
                            next = i;
                        }
                    }
                    if (next == UINT32_MAX)
                        break;
                    used[next] = 1;
                    points.push_back(edges.edges[next].a == end ? edges.edges[next].b : edges.edges[next].a);
                }
                std::reverse(points.begin(), points.end());
            }
            trace(points, item.firstPosition + begin, _settings.nearerOn(_model.triangles[edges.edges[begin].one].part), out);
        }
    }

private:
    bool toCamera(uint32_t triangle) const
    {
        const Triangle& t = _model.triangles[triangle];
        const Vec3& a = _model.positions[t.a];
        return dot(cross(_model.positions[t.b] - a, _model.positions[t.c] - a), _camera.eye - a) > 0.0;
    }

    /// Whether a place in the picture so far off is not behind anything.
    /// Right by an outline there is something else beside it, so the farthest
    /// around counts.
    bool open(double x, double y, double depth, double nearer) const
    {
        if (x < -kPast || y < -kPast || x > _camera.width + kPast || y > _camera.height + kPast)
            return false;
        if (nearer > 0.0 && depth > nearer)
            return false;
        const int px = std::clamp(static_cast<int>(x), 0, _camera.width - 1);
        const int py = std::clamp(static_cast<int>(y), 0, _camera.height - 1);
        float least = 1e30f;
        for (int v = std::max(py - 1, 0); v <= std::min(py + 1, _camera.height - 1); ++v)
            for (int u = std::max(px - 1, 0); u <= std::min(px + 1, _camera.width - 1); ++u)
                least = std::min(least, _depths[static_cast<size_t>(v) * _camera.width + u]);
        return least <= 0.0f || depth < 1.0 / least * 1.004 + 0.002;
    }

    void trace(const std::vector<uint32_t>& through, uint32_t seed, double nearer, std::vector<ModelLine>& out) const
    {
        ModelLine line;
        double total = 0.0;
        double left = 0.0;
        const auto end = [&] {
            finish(line, total, seed, out);
            line = {};
            total = 0.0;
            left = 0.0;
        };
        for (size_t i = 0; i + 1 < through.size(); ++i)
        {
            Vec3 a = turned(_model.positions[through[i]]);
            Vec3 b = turned(_model.positions[through[i + 1]]);
            if (a.z < _camera.nearest && b.z < _camera.nearest)
            {
                end();
                continue;
            }
            if (a.z < _camera.nearest)
                a = b + (a - b) * ((b.z - _camera.nearest) / (b.z - a.z));
            if (b.z < _camera.nearest)
                b = a + (b - a) * ((a.z - _camera.nearest) / (a.z - b.z));
            const fla::Point from = seen(a);
            const fla::Point to = seen(b);
            const double length = std::hypot(to.x - from.x, to.y - from.y);
            // One that is far out of the picture is not gone along.
            const auto beside = [&](double p, double q, double size) { return std::max(p, q) < -kPast || std::min(p, q) > size + kPast; };
            if (beside(from.x, to.x, _camera.width) || beside(from.y, to.y, _camera.height) || length > 1e5)
            {
                end();
                continue;
            }
            double along = left;
            for (; along <= length; along += kStep)
            {
                const double t = length > 0.0 ? along / length : 0.0;
                // Straight in the picture is not even in depth.
                const double depth = 1.0 / (1.0 / a.z + (1.0 / b.z - 1.0 / a.z) * t);
                const fla::Point p{from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t};
                if (!open(p.x, p.y, depth, nearer))
                {
                    if (!line.points.empty())
                    {
                        finish(line, total, seed, out);
                        line = {};
                        total = 0.0;
                    }
                }
                else
                {
                    line.points.push_back(p);
                    total += depth;
                }
            }
            left = along - length;
        }
        end();
    }

    void finish(ModelLine& line, double total, uint32_t seed, std::vector<ModelLine>& out) const
    {
        std::vector<fla::Point>& points = line.points;
        if (points.size() < 2 || (points.size() - 1) * kStep < _options.shortest)
            return;
        line.depth = total / points.size();
        line.seed = seed;
        // The faces' own corners taken off, but not those of the model.
        for (int pass = 0; pass < 3; ++pass)
        {
            std::vector<fla::Point> smooth = points;
            for (size_t i = 1; i + 1 < points.size(); ++i)
            {
                const double ax = points[i].x - points[i - 1].x;
                const double ay = points[i].y - points[i - 1].y;
                const double bx = points[i + 1].x - points[i].x;
                const double by = points[i + 1].y - points[i].y;
                if (ax * bx + ay * by < 0.75 * std::hypot(ax, ay) * std::hypot(bx, by))
                    continue;
                smooth[i] = {(points[i - 1].x + points[i].x * 2.0 + points[i + 1].x) * 0.25, (points[i - 1].y + points[i].y * 2.0 + points[i + 1].y) * 0.25};
            }
            points = std::move(smooth);
        }
        if (_settings.wobble > 0.0)
        {
            const uint32_t way = seed * 7u + _settings.boil * 0x9E37u;
            const double stray = 5.0 * _settings.wobble;
            for (size_t i = 0; i < points.size(); ++i)
            {
                points[i].x += (drift(way, i * 0.2) - 0.5) * stray;
                points[i].y += (drift(way + 1, i * 0.2) - 0.5) * stray;
            }
        }
        if (_settings.drawn < 1.0)
        {
            const double last = _settings.drawn * (points.size() - 1);
            const size_t whole = static_cast<size_t>(last);
            if (whole + 1 < points.size())
            {
                const double t = last - whole;
                points[whole + 1] = {points[whole].x + (points[whole + 1].x - points[whole].x) * t,
                    points[whole].y + (points[whole + 1].y - points[whole].y) * t};
                points.resize(whole + 2);
            }
            if (last * kStep < 0.5)
                return;
        }
        out.push_back(std::move(line));
    }

    Vec3 turned(const Vec3& p) const
    {
        const Vec3 d = p - _camera.eye;
        return {dot(d, _axes.right), dot(d, _axes.down), dot(d, _axes.forward)};
    }
    fla::Point seen(const Vec3& p) const { return {_cx + p.x / p.z * _focal, _cy + p.y / p.z * _focal}; }

    const Model& _model;
    const Camera& _camera;
    const CameraAxes _axes;
    const double _focal;
    const double _cx;
    const double _cy;
    const std::vector<float>& _depths;
    const LineOptions& _options;
    const RenderSettings& _settings;
};

} // namespace

std::vector<ModelLine> linesSeen(const Model& model, const std::vector<ModelEdges>& edges, const Camera& camera,
    const std::vector<float>& depths, const LineOptions& options, const RenderSettings& settings)
{
    const size_t items = std::min(edges.size(), model.items.size());
    std::vector<std::vector<ModelLine>> found(items);
    const Finder finder(model, camera, depths, options, settings);
    fla::parallelFor(items, 1, [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i)
            if (std::find(options.without.begin(), options.without.end(), i) == options.without.end())
                finder.find(model.items[i], edges[i], found[i]);
    });
    std::vector<ModelLine> all;
    for (std::vector<ModelLine>& each : found)
        std::move(each.begin(), each.end(), std::back_inserter(all));
    // The nearest over the rest.
    std::stable_sort(all.begin(), all.end(), [](const ModelLine& a, const ModelLine& b) { return a.depth > b.depth; });
    return all;
}

} // namespace painted3d
