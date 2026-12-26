#include "painted3d.h"

#include "../util/json.h"
#include "../util/parallel.h"
#include "../util/png_writer.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numeric>

namespace painted3d {

namespace {

constexpr double kPi = 3.14159265358979323846;

/// The edges of the guide, and how dark they are, as wireFragment() in
/// gpu_painter.wgsl.h has them.
constexpr Color kWireColor{0.12f, 0.20f, 0.36f};
constexpr double kWireShade = 0.75;

/// How many depths are kept across each pixel, to hide strokes by.
constexpr int kDepthScale = 2;

/// A share of light, as files give a color's, as the share of a screen's
/// brightness that pictures and paint are in.
float screenShare(double light)
{
    light = std::clamp(light, 0.0, 1.0);
    return static_cast<float>(light <= 0.0031308 ? light * 12.92 : 1.055 * std::pow(light, 1.0 / 2.4) - 0.055);
}

double axis(const Vec3& v, int k)
{
    return k == 0 ? v.x : k == 1 ? v.y : v.z;
}

double smoothstep(double a, double b, double x)
{
    const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

/// The same number for the same seed and place, 0 to 1.
double noise(uint32_t seed, uint32_t k)
{
    uint32_t h = seed * 0x9E3779B1u + k * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return h / 4294967296.0;
}

/// A camera's axes and its scale: points to (right, down, depth), and those
/// to pixels.
struct Lens
{
    Vec3 eye;
    Vec3 right;
    Vec3 down;
    Vec3 forward;
    double focal = 1.0;
    double cx = 0.0;
    double cy = 0.0;

    explicit Lens(const Camera& camera)
        : eye(camera.eye)
        , forward(normalized(camera.target - camera.eye))
        , focal(focalOf(camera))
        , cx(middleX(camera))
        , cy(middleY(camera))
    {
        Vec3 side = cross(forward, camera.up);
        if (length(side) < 1e-6)
            side = cross(forward, std::fabs(forward.y) < 0.9 ? Vec3{0, 1, 0} : Vec3{0, 0, 1});
        side = normalized(side);
        const Vec3 below = cross(forward, side);
        const double c = std::cos(camera.roll * kPi / 180.0);
        const double s = std::sin(camera.roll * kPi / 180.0);
        right = side * c + below * s;
        down = below * c - side * s;
    }

    Vec3 turned(const Vec3& d) const { return {dot(d, right), dot(d, down), dot(d, forward)}; }
    Vec3 seen(const Vec3& p) const { return turned(p - eye); }
    Vec3 ray(double x, double y) const { return forward + right * ((x - cx) / focal) + down * ((y - cy) / focal); }
};

/// The directions along a triangle's surface that a dab's turn is kept in.
void surfaceAxes(const Vec3& a, const Vec3& b, const Vec3& c, Vec3& along, Vec3& across, Vec3& normal)
{
    normal = normalized(cross(b - a, c - a));
    along = normalized(b - a);
    across = cross(normal, along);
}

double milliseconds(std::chrono::steady_clock::time_point since)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since).count();
}

/// Where the upright and the two level axes are among those below.
constexpr size_t kUpright = 0;
constexpr size_t kLevelX = 1;
constexpr size_t kLevelZ = 13;

/// Directions objects are told apart along: level ones all round, since most
/// things stand beside each other, and some steeper ones.
const std::vector<Vec3>& sortingDirections()
{
    static const std::vector<Vec3> directions = [] {
        std::vector<Vec3> made{{0.0, 1.0, 0.0}};
        for (int k = 0; k < 24; ++k)
            made.push_back({std::cos(k * kPi / 24.0), 0.0, std::sin(k * kPi / 24.0)});
        for (int k = 0; k < 8; ++k)
            for (const double rise : {0.5, 1.5})
                made.push_back(normalized({std::cos(k * kPi / 4.0), rise, std::sin(k * kPi / 4.0)}));
        return made;
    }();
    return directions;
}

} // namespace

void Bounds::add(const Vec3& p)
{
    low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
    high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
}

double Bounds::nearest(const Vec3& p) const
{
    const Vec3 d{std::max({low.x - p.x, 0.0, p.x - high.x}), std::max({low.y - p.y, 0.0, p.y - high.y}),
        std::max({low.z - p.z, 0.0, p.z - high.z})};
    return length(d);
}

double Bounds::farthest(const Vec3& p) const
{
    const Vec3 d{std::max(std::fabs(low.x - p.x), std::fabs(high.x - p.x)),
        std::max(std::fabs(low.y - p.y), std::fabs(high.y - p.y)),
        std::max(std::fabs(low.z - p.z), std::fabs(high.z - p.z))};
    return length(d);
}

// The model ----------------------------------------------------------------

Vec3 Model::normal(uint32_t index) const
{
    const Triangle& t = triangles[index];
    return normalized(cross(positions[t.b] - positions[t.a], positions[t.c] - positions[t.a]));
}

uint32_t Model::build(uint32_t from, uint32_t to)
{
    const uint32_t index = static_cast<uint32_t>(_nodes.size());
    _nodes.emplace_back();
    Bounds bounds;
    Bounds middles;
    const auto middle = [&](uint32_t i) {
        const Triangle& t = triangles[i];
        return (positions[t.a] + positions[t.b] + positions[t.c]) * (1.0 / 3.0);
    };
    for (uint32_t i = from; i < to; ++i)
    {
        const Triangle& t = triangles[_order[i]];
        bounds.add(positions[t.a]);
        bounds.add(positions[t.b]);
        bounds.add(positions[t.c]);
        middles.add(middle(_order[i]));
    }
    _nodes[index].bounds = bounds;
    if (to - from <= 4)
    {
        _nodes[index].first = from;
        _nodes[index].count = to - from;
        return index;
    }
    const Vec3 size = middles.high - middles.low;
    const int k = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
    const uint32_t half = (from + to) / 2;
    std::nth_element(_order.begin() + from, _order.begin() + half, _order.begin() + to,
        [&](uint32_t a, uint32_t b) { return axis(middle(a), k) < axis(middle(b), k); });
    build(from, half);
    const uint32_t right = build(half, to);
    _nodes[index].right = right;
    return index;
}

bool Placement::operator==(const Placement& o) const
{
    return at == o.at && turn == o.turn && tilt == o.tilt && lean == o.lean && scale == o.scale && stretch == o.stretch
        && shown == o.shown && clip == o.clip && start == o.start && speed == o.speed && loop == o.loop && blend == o.blend
        && inStep == o.inStep && byGround == o.byGround;
}

bool ItemPose::alike(const ItemPose& o) const
{
    const Placement& a = place;
    const Placement& b = o.place;
    return a.at == b.at && a.turn == b.turn && a.tilt == b.tilt && a.lean == b.lean && a.scale == b.scale
        && a.stretch == b.stretch && a.shown == b.shown && a.clip == b.clip && onSpot == o.onSpot
        && std::equal(before.begin(), before.end(), o.before.begin(), o.before.end(), [](const auto& x, const auto& y) { return x.clip == y.clip && x.onSpot == y.onSpot; });
}

void Model::prepare()
{
    _rest = positions;
    if (items.empty())
    {
        Item all;
        all.partCount = static_cast<uint32_t>(parts.size());
        all.positionCount = static_cast<uint32_t>(positions.size());
        items.push_back(all);
    }
    _itemOf.assign(parts.size(), 0);
    _copies.assign(parts.size(), {});
    _hasCopies = false;
    for (size_t i = 0; i < items.size(); ++i)
    {
        const Item& item = items[i];
        for (uint32_t p = 0; p < item.partCount; ++p)
            _itemOf[item.firstPart + p] = static_cast<uint32_t>(i);
        if (item.like < 0)
            continue;
        _hasCopies = true;
        for (uint32_t p = 0; p < item.partCount; ++p)
            _copies[items[static_cast<size_t>(item.like)].firstPart + p].push_back(item.firstPart + p);
    }
    _nodes.clear();
    _roots.clear();
    _order.resize(triangles.size());
    std::iota(_order.begin(), _order.end(), 0u);
    for (const Part& part : parts)
        _roots.push_back(build(part.firstTriangle, part.firstTriangle + part.triangleCount));
    _movedAt.assign(parts.size(), ++_moved);
    _pose.assign(items.size(), {});
    for (uint32_t i = 0; i < parts.size(); ++i)
        refit(i);
    settle(std::vector<bool>(items.size(), true));
    pose({});
}

/// An object's box and the boxes of its tree, after its points moved.
void Model::refit(uint32_t index)
{
    // What a node holds comes after it.
    const uint32_t begin = _roots[index];
    const uint32_t end = index + 1 < _roots.size() ? _roots[index + 1] : static_cast<uint32_t>(_nodes.size());
    for (uint32_t i = end; i-- > begin;)
    {
        Node& node = _nodes[i];
        node.bounds = Bounds();
        if (node.count == 0 && node.right)
        {
            for (const uint32_t half : {i + 1, node.right})
            {
                node.bounds.add(_nodes[half].bounds.low);
                node.bounds.add(_nodes[half].bounds.high);
            }
            continue;
        }
        for (uint32_t k = node.first; k < node.first + node.count; ++k)
            for (const uint32_t corner : {triangles[_order[k]].a, triangles[_order[k]].b, triangles[_order[k]].c})
                node.bounds.add(positions[corner]);
    }
    parts[index].bounds = _nodes[begin].bounds;
}

/// An item's points in a pose.
namespace {

Matrix wholeOf(const Placement& at, double unit)
{
    const auto about = [](double degrees, int axis) {
        double turn[4] = {0.0, 0.0, 0.0, std::cos(degrees * kPi / 360.0)};
        turn[axis] = std::sin(degrees * kPi / 360.0);
        return Matrix::of({}, turn, {1.0, 1.0, 1.0});
    };
    const double none[4] = {0.0, 0.0, 0.0, 1.0};
    return Matrix::of(at.at, none, {1.0, 1.0, 1.0}) * about(at.turn, 1) * about(at.tilt, 0) * about(at.lean, 2)
        * Matrix::of({}, none, at.stretch * unit);
}

} // namespace

bool Model::standing(size_t item, Matrix& whole) const
{
    const Placement& at = _pose[item].place;
    if (items[item].rig || !at.shown || !(at.scale > 0.0))
        return false;
    whole = wholeOf(at, at.scale);
    return true;
}

void Model::place(const Item& item, const ItemPose& pose, Vec3* out) const
{
    const Placement& at = pose.place;
    if (!at.shown || !(at.scale > 0.0))
    {
        // Drawn together to a point, which is no triangle at all.
        std::fill(out, out + item.positionCount, at.at);
        return;
    }
    const bool played = item.rig && (at.clip >= 0 || !pose.before.empty());
    if (played)
    {
        std::vector<Rig::Playing> playing = pose.before;
        playing.push_back({at.clip, pose.time, pose.share, pose.onSpot});
        item.rig->pose(playing, out);
    }
    else
        std::copy(_rest.begin() + item.firstPosition, _rest.begin() + item.firstPosition + item.positionCount, out);
    const double unit = at.scale * (played ? item.unit : 1.0);
    const bool turned = at.turn != 0.0 || at.tilt != 0.0 || at.lean != 0.0;
    if (unit == 1.0 && !turned && at.at == Vec3() && at.stretch == Vec3{1.0, 1.0, 1.0})
        return;
    const Matrix whole = wholeOf(at, unit);
    for (uint32_t i = 0; i < item.positionCount; ++i)
        out[i] = whole.map(out[i]);
}

void Model::pose(const Pose& given)
{
    std::vector<bool> settling(items.size(), false);
    bool any = false;
    for (size_t i = 0; i < items.size(); ++i)
    {
        const Item& item = items[i];
        ItemPose next = i < given.size() ? given[i] : ItemPose{item.home, 0.0};
        // One that has no such clip stands as it was made.
        if (!item.rig || next.place.clip >= static_cast<int>(item.rig->clips.size()))
            next.place.clip = -1;
        if (next.place.clip < 0)
            next.time = 0.0;
        if (!item.rig)
            next.before.clear();
        for (Rig::Playing& each : next.before)
            if (each.clip < 0 || each.clip >= static_cast<int>(item.rig->clips.size()))
                each = {-1, 0.0, each.share};
        if (next == _pose[i])
            continue;
        settling[i] = !next.alike(_pose[i]);
        any = any || settling[i];
        _pose[i] = next;
        place(item, next, positions.data() + item.firstPosition);
        ++_moved;
        for (uint32_t part = item.firstPart; part < item.firstPart + item.partCount; ++part)
        {
            _movedAt[part] = _moved;
            refit(part);
        }
    }
    if (any)
        settle(settling);
}

/// Which objects run into which, after \a items changed: over all of a clip
/// at once, so that what goes over what stays as it is while it plays.
void Model::settle(const std::vector<bool>& changed)
{
    const std::vector<Vec3>& directions = sortingDirections();
    std::vector<Vec3> points;
    for (size_t i = 0; i < items.size(); ++i)
    {
        if (!changed[i])
            continue;
        const Item& item = items[i];
        ItemPose moment = _pose[i];
        // Going over from one clip to another, over all of both.
        std::vector<Rig::Playing> clips = moment.before;
        clips.push_back({moment.place.clip, 0.0, 1.0, moment.onSpot});
        const bool played = item.rig && (clips.size() > 1 || clips[0].clip >= 0);
        const int moments = played ? 16 : 1;
        moment.before.clear();
        for (uint32_t p = item.firstPart; p < item.firstPart + item.partCount; ++p)
            parts[p].reach.assign(directions.size(), {1e30, -1e30});
        for (int k = 0; k < moments * static_cast<int>(clips.size()); ++k)
        {
            const Vec3* at = positions.data() + item.firstPosition;
            if (played)
            {
                points.resize(item.positionCount);
                moment.place.clip = clips[static_cast<size_t>(k / moments)].clip;
                moment.onSpot = clips[static_cast<size_t>(k / moments)].onSpot;
                if (moment.place.clip < 0 && k % moments)
                    continue;
                moment.time = moment.place.clip < 0 ? 0.0
                    : item.rig->clips[static_cast<size_t>(moment.place.clip)].length * (k % moments) / (moments - 1);
                place(item, moment, points.data());
                at = points.data();
            }
            for (uint32_t p = item.firstPart; p < item.firstPart + item.partCount; ++p)
            {
                Part& part = parts[p];
                for (size_t d = 0; d < directions.size(); ++d)
                {
                    std::pair<double, double>& reach = part.reach[d];
                    for (uint32_t t = part.firstTriangle; t < part.firstTriangle + part.triangleCount; ++t)
                        for (const uint32_t corner : {triangles[t].a, triangles[t].b, triangles[t].c})
                        {
                            const double along = dot(at[corner - item.firstPosition], directions[d]);
                            reach = {std::min(reach.first, along), std::max(reach.second, along)};
                        }
                }
            }
        }
    }
    // Two objects that no plane square to one of the directions parts run
    // into each other, or near enough.
    const auto apart = [](const Part& a, const Part& b) {
        for (size_t k = 0; k < a.reach.size(); ++k)
            if (a.reach[k].second <= b.reach[k].first || b.reach[k].second <= a.reach[k].first)
                return true;
        return false;
    };
    // By their reach and not their boxes, which change as a clip plays.
    std::vector<double> size(parts.size());
    for (size_t i = 0; i < parts.size(); ++i)
    {
        parts[i].under.clear();
        size[i] = length(Vec3{parts[i].reach[kUpright].second - parts[i].reach[kUpright].first,
            parts[i].reach[kLevelX].second - parts[i].reach[kLevelX].first, parts[i].reach[kLevelZ].second - parts[i].reach[kLevelZ].first});
    }
    for (uint32_t i = 0; i < parts.size(); ++i)
        for (uint32_t j = i + 1; j < parts.size(); ++j)
            if (!apart(parts[i], parts[j]))
                size[i] >= size[j] ? parts[i].under.push_back(j) : parts[j].under.push_back(i);
}

double Model::stretch(uint32_t index) const
{
    const Triangle& t = triangles[index];
    const auto area = [&](const std::vector<Vec3>& at) { return length(cross(at[t.b] - at[t.a], at[t.c] - at[t.a])); };
    const double rest = area(_rest);
    const double now = area(positions);
    return rest > 0.0 && now != rest ? std::min(std::sqrt(now / rest), 1e4) : 1.0;
}

void Model::facing(uint32_t index, std::vector<Vec3>& out) const
{
    const Part& part = parts[index];
    out.resize(static_cast<size_t>(part.triangleCount) * 3);
    if (out.empty())
        return;
    uint32_t low = UINT32_MAX;
    uint32_t high = 0;
    for (uint32_t t = part.firstTriangle; t < part.firstTriangle + part.triangleCount; ++t)
        for (const uint32_t corner : {triangles[t].a, triangles[t].b, triangles[t].c})
        {
            low = std::min(low, corner);
            high = std::max(high, corner);
        }
    std::vector<Vec3> sums(high - low + 1);
    for (uint32_t t = part.firstTriangle; t < part.firstTriangle + part.triangleCount; ++t)
    {
        const Triangle& one = triangles[t];
        // The other side of a double-sided one would cancel it out.
        if (t > part.firstTriangle && one.a == triangles[t - 1].a && one.b == triangles[t - 1].c && one.c == triangles[t - 1].b)
            continue;
        const Vec3 face = cross(positions[one.b] - positions[one.a], positions[one.c] - positions[one.a]);
        for (const uint32_t corner : {one.a, one.b, one.c})
            sums[corner - low] = sums[corner - low] + face;
    }
    for (uint32_t k = 0; k < part.triangleCount; ++k)
    {
        const Triangle& one = triangles[part.firstTriangle + k];
        const Vec3 flat = normal(part.firstTriangle + k);
        const uint32_t corners[3] = {one.a, one.b, one.c};
        for (int i = 0; i < 3; ++i)
        {
            const Vec3 sum = sums[corners[i] - low];
            const double size = length(sum);
            const Vec3 way = size > 1e-12 ? sum * (1.0 / size) : flat;
            out[static_cast<size_t>(k) * 3 + i] = dot(way, flat) < 0.0 ? way * -1.0 : way;
        }
    }
}

Color Model::colorAt(uint32_t index, double u, double v, double pixel) const
{
    const Triangle& t = triangles[index];
    const Material& material = materials[t.material];
    Color color = material.color;
    const double share[3] = {1.0 - u - v, u, v};
    const uint32_t corners[3] = {t.a, t.b, t.c};
    if (!tints.empty())
    {
        double sum[3] = {};
        for (int i = 0; i < 3; ++i)
            for (int k = 0; k < 3; ++k)
                sum[k] += share[i] * (tints[corners[i]] >> (k * 8) & 255) / 255.0;
        color = {color.r * static_cast<float>(sum[0]), color.g * static_cast<float>(sum[1]), color.b * static_cast<float>(sum[2])};
    }
    if (material.image >= 0 && !spots.empty() && !images[static_cast<size_t>(material.image)]->levels.empty())
    {
        float alpha = 1.0f;
        const Color texel = textureAt(index, u, v, pixel, alpha);
        color = {color.r * texel.r, color.g * texel.g, color.b * texel.b};
    }
    return color;
}

bool Model::cutAt(uint32_t index, double u, double v, double pixel) const
{
    const Material& material = materials[triangles[index].material];
    if (!(material.cutoff > 0.0f) || material.image < 0 || spots.empty())
        return false;
    float alpha = 1.0f;
    textureAt(index, u, v, pixel, alpha);
    return alpha < material.cutoff;
}

/// The picture on a triangle, which has one, at a place.
Color Model::textureAt(uint32_t index, double u, double v, double pixel, float& alpha) const
{
    const Triangle& t = triangles[index];
    const Material& material = materials[t.material];
    const double share[3] = {1.0 - u - v, u, v};
    const uint32_t corners[3] = {t.a, t.b, t.c};
    const Image& image = *images[static_cast<size_t>(material.image)];
    double at[2] = {};
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 2; ++k)
            at[k] += share[i] * spots[static_cast<size_t>(corners[i]) * 2 + k];
    double level = 0.0;
    if (pixel > 0.0)
    {
        // How many of its pixels go to one of the eye's.
        const auto side = [&](uint32_t to, int k) { return static_cast<double>(spots[to * size_t(2) + k]) - spots[t.a * size_t(2) + k]; };
        const double on = std::fabs(side(t.b, 0) * side(t.c, 1) - side(t.b, 1) * side(t.c, 0)) * image.levels[0].width
            * image.levels[0].height;
        const double area = length(cross(positions[t.b] - positions[t.a], positions[t.c] - positions[t.a]));
        level = area > 0.0 && on > 0.0 ? std::log2(std::sqrt(on / area) * pixel) : 0.0;
    }
    return image.at(at[0], at[1], material.across, material.down, level, &alpha);
}

size_t Model::itemOf(uint32_t part) const
{
    return part < _itemOf.size() ? _itemOf[part] : 0;
}

bool Model::sharesPaint(size_t item) const
{
    return items[item].like >= 0 || (items[item].partCount > 0 && !_copies[items[item].firstPart].empty());
}

void dabsOnCopy(const Model& model, const SurfaceStroke& stroke, uint32_t part, std::vector<SurfaceDab>& out)
{
    out.clear();
    const Item& own = model.items[model.itemOf(stroke.part)];
    for (SurfaceDab dab : stroke.dabs)
    {
        const uint32_t on = model.triangles[dab.triangle].part;
        if (on < own.firstPart || on - own.firstPart >= own.partCount)
            continue;
        dab.triangle = dab.triangle - model.parts[on].firstTriangle + model.parts[on - stroke.part + part].firstTriangle;
        out.push_back(dab);
    }
}

Bounds Model::bounds(const Item& item) const
{
    Bounds all;
    for (uint32_t i = item.firstPosition; i < item.firstPosition + item.positionCount; ++i)
        all.add(positions[i]);
    return all;
}

Bounds Model::bounds() const
{
    Bounds all;
    for (size_t i = 0; i < items.size(); ++i)
    {
        if (!_pose[i].place.shown || items[i].positionCount == 0)
            continue;
        const Bounds one = bounds(items[i]);
        all.add(one.low);
        all.add(one.high);
    }
    // With all of it hidden, a room of some size.
    if (all.low.x > all.high.x)
        all = {{-1.0, -1.0, -1.0}, {1.0, 1.0, 1.0}};
    return all;
}

Hit Model::nearest(const Vec3& point, double most, int only) const
{
    Hit best;
    best.distance = most;
    // The nearest places on the boxes first, so that most are never opened.
    std::vector<std::pair<double, uint32_t>> open;
    const auto offer = [&](uint32_t node) {
        const double off = _nodes[node].bounds.nearest(point);
        if (off < best.distance)
        {
            open.emplace_back(off, node);
            std::push_heap(open.begin(), open.end(), std::greater<>());
        }
    };
    for (size_t p = only >= 0 ? static_cast<size_t>(only) : 0; p < (only >= 0 ? static_cast<size_t>(only) + 1 : parts.size()) && p < _roots.size(); ++p)
        if (parts[p].triangleCount > 0)
            offer(_roots[p]);
    while (!open.empty())
    {
        std::pop_heap(open.begin(), open.end(), std::greater<>());
        const auto [off, index] = open.back();
        open.pop_back();
        if (off >= best.distance)
            break;
        const Node& node = _nodes[index];
        if (node.count == 0)
        {
            offer(node.right);
            offer(index + 1);
            continue;
        }
        for (uint32_t i = node.first; i < node.first + node.count; ++i)
        {
            const Triangle& t = triangles[_order[i]];
            const Vec3& a = positions[t.a];
            const Vec3 ab = positions[t.b] - a;
            const Vec3 ac = positions[t.c] - a;
            const Vec3 to = point - a;
            const double bb = dot(ab, ab);
            const double bc = dot(ab, ac);
            const double cc = dot(ac, ac);
            const double whole = bb * cc - bc * bc;
            // One of something hidden is only a point.
            if (!(whole > 1e-14 * bb * cc) || !(bb > 0.0) || !(cc > 0.0))
                continue;
            double u = (dot(to, ab) * cc - dot(to, ac) * bc) / whole;
            double v = (dot(to, ac) * bb - dot(to, ab) * bc) / whole;
            if (u < 0.0 || v < 0.0 || u + v > 1.0)
            {
                // Over none of it: the nearest of its sides.
                double least = 1e300;
                const auto side = [&](double u0, double v0, double u1, double v1) {
                    const Vec3 from = ab * u0 + ac * v0;
                    const Vec3 way = ab * (u1 - u0) + ac * (v1 - v0);
                    const double share = std::clamp(dot(to - from, way) / dot(way, way), 0.0, 1.0);
                    const Vec3 apart = to - from - way * share;
                    if (dot(apart, apart) >= least)
                        return;
                    least = dot(apart, apart);
                    u = u0 + (u1 - u0) * share;
                    v = v0 + (v1 - v0) * share;
                };
                side(0.0, 0.0, 1.0, 0.0);
                side(0.0, 0.0, 0.0, 1.0);
                side(1.0, 0.0, 0.0, 1.0);
            }
            const double distance = length(to - ab * u - ac * v);
            if (distance >= best.distance || cutAt(_order[i], u, v))
                continue;
            best = {true, _order[i], u, v, distance};
        }
    }
    return best;
}

void Model::anchor(SurfaceDab& dab, uint32_t triangle, const Vec3& point) const
{
    const Triangle& t = triangles[triangle];
    const Vec3 ab = positions[t.b] - positions[t.a];
    const Vec3 ac = positions[t.c] - positions[t.a];
    const Vec3 to = point - positions[t.a];
    const Vec3 square = cross(ab, ac);
    const double whole = std::max(dot(square, square), 1e-300);
    dab.triangle = triangle;
    dab.u = static_cast<float>(dot(cross(to, ac), square) / whole);
    dab.v = static_cast<float>(dot(cross(ab, to), square) / whole);
    dab.lift = static_cast<float>(dot(to, square) / std::sqrt(whole) / std::max(stretch(triangle), 1e-6));
}

Vec3 Model::at(const SurfaceDab& dab) const
{
    const Triangle& t = triangles[dab.triangle];
    const Vec3& a = positions[t.a];
    return a + (positions[t.b] - a) * dab.u + (positions[t.c] - a) * dab.v + normal(dab.triangle) * (dab.lift * stretch(dab.triangle));
}

Model joined(const Model& model, const Model& added, const Placement& home)
{
    Model all;
    all.positions = model.atRest();
    all.triangles = model.triangles;
    all.materials = model.materials;
    all.items = model.items;
    for (const Part& part : model.parts)
        all.parts.push_back({part.name, part.firstTriangle, part.triangleCount, {}, {}, {}});
    const uint32_t points = static_cast<uint32_t>(all.positions.size());
    const uint32_t triangles = static_cast<uint32_t>(all.triangles.size());
    const uint32_t parts = static_cast<uint32_t>(all.parts.size());
    const uint32_t materials = static_cast<uint32_t>(all.materials.size());
    all.positions.insert(all.positions.end(), added.atRest().begin(), added.atRest().end());
    const int32_t images = static_cast<int32_t>(model.images.size());
    all.images = model.images;
    all.images.insert(all.images.end(), added.images.begin(), added.images.end());
    for (Material material : added.materials)
    {
        material.image += material.image >= 0 ? images : 0;
        all.materials.push_back(std::move(material));
    }
    // A point that lies nowhere or has no color where others do.
    const auto both = [&](auto& to, const auto& one, const auto& other, size_t each, auto none) {
        if (one.empty() && other.empty())
            return;
        to = one;
        to.resize(points * each, none);
        to.insert(to.end(), other.begin(), other.end());
        to.resize(all.positions.size() * each, none);
    };
    both(all.spots, model.spots, added.spots, 2, 0.0f);
    both(all.tints, model.tints, added.tints, 1, UINT32_MAX);
    for (const Triangle& t : added.triangles)
        all.triangles.push_back({t.a + points, t.b + points, t.c + points, t.material + materials, t.part + parts});
    for (const Part& part : added.parts)
        all.parts.push_back({part.name, part.firstTriangle + triangles, part.triangleCount, {}, {}, {}});
    for (Item item : added.items)
    {
        item.firstPart += parts;
        item.firstPosition += points;
        item.home = home;
        item.like += item.like >= 0 ? static_cast<int32_t>(model.items.size()) : 0;
        all.items.push_back(std::move(item));
    }
    all.prepare();
    return all;
}

Hit Model::raycast(const Vec3& origin, const Vec3& direction, double least, double most, int only, bool frontOnly) const
{
    Hit hit;
    hit.distance = most;
    const Vec3 inverse{1.0 / direction.x, 1.0 / direction.y, 1.0 / direction.z};
    const auto crosses = [&](const Bounds& box) {
        double from = least;
        double to = hit.distance;
        for (int k = 0; k < 3; ++k)
        {
            double a = (axis(box.low, k) - axis(origin, k)) * axis(inverse, k);
            double b = (axis(box.high, k) - axis(origin, k)) * axis(inverse, k);
            if (a > b)
                std::swap(a, b);
            // A ray along the box's side gives not-a-number, which these
            // comparisons pass over.
            if (a > from)
                from = a;
            if (b < to)
                to = b;
        }
        return from <= to * (1.0 + 1e-9) + 1e-9;
    };
    uint32_t stack[64];
    const size_t begin = only >= 0 ? static_cast<size_t>(only) : 0;
    const size_t end = only >= 0 ? begin + 1 : parts.size();
    for (size_t p = begin; p < end && p < _roots.size(); ++p)
    {
        int depth = 0;
        stack[depth++] = _roots[p];
        while (depth > 0)
        {
            const uint32_t index = stack[--depth];
            const Node& node = _nodes[index];
            if (!crosses(node.bounds))
                continue;
            if (node.count == 0)
            {
                stack[depth++] = node.right;
                stack[depth++] = index + 1;
                continue;
            }
            for (uint32_t i = node.first; i < node.first + node.count; ++i)
            {
                const Triangle& t = triangles[_order[i]];
                const Vec3 ab = positions[t.b] - positions[t.a];
                const Vec3 ac = positions[t.c] - positions[t.a];
                const Vec3 q = cross(direction, ac);
                const double det = dot(ab, q);
                if (std::fabs(det) < 1e-14 || (frontOnly && det < 0.0))
                    continue;
                const Vec3 s = origin - positions[t.a];
                const double u = dot(s, q) / det;
                if (u < 0.0 || u > 1.0)
                    continue;
                const Vec3 r = cross(s, ab);
                const double v = dot(direction, r) / det;
                if (v < 0.0 || u + v > 1.0)
                    continue;
                const double distance = dot(ac, r) / det;
                if (distance < least || distance >= hit.distance || cutAt(_order[i], u, v))
                    continue;
                hit.found = true;
                hit.triangle = _order[i];
                hit.u = u;
                hit.v = v;
                hit.distance = distance;
            }
        }
    }
    return hit;
}

// glTF ---------------------------------------------------------------------

namespace {

Rig::Node placement(const json::Value& node, int parent)
{
    Rig::Node out;
    out.parent = parent;
    const json::Value& given = node["matrix"];
    if (given.isArray() && given.toArray().size() == 16)
    {
        out.fixed = true;
        for (size_t i = 0; i < 16; ++i)
            out.matrix.m[i] = given[i].toNumber();
        return out;
    }
    double* const move[3] = {&out.move.x, &out.move.y, &out.move.z};
    double* const size[3] = {&out.size.x, &out.size.y, &out.size.z};
    for (size_t i = 0; i < 3; ++i)
    {
        *move[i] = node["translation"][i].toNumber(0);
        *size[i] = node["scale"][i].toNumber(1);
    }
    for (size_t i = 0; i < 4; ++i)
        out.turn[i] = node["rotation"][i].toNumber(i == 3 ? 1 : 0);
    return out;
}

std::vector<uint8_t> fromBase64(const std::string& text, size_t from)
{
    std::vector<uint8_t> out;
    uint32_t bits = 0;
    int held = 0;
    for (size_t i = from; i < text.size(); ++i)
    {
        const char c = text[i];
        int value;
        if (c >= 'A' && c <= 'Z')
            value = c - 'A';
        else if (c >= 'a' && c <= 'z')
            value = c - 'a' + 26;
        else if (c >= '0' && c <= '9')
            value = c - '0' + 52;
        else if (c == '+')
            value = 62;
        else if (c == '/')
            value = 63;
        else
            continue;
        bits = (bits << 6) | static_cast<uint32_t>(value);
        held += 6;
        if (held >= 8)
        {
            held -= 8;
            out.push_back(static_cast<uint8_t>(bits >> held));
        }
    }
    return out;
}

bool readFile(const std::filesystem::path& path, std::vector<uint8_t>& out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

/// A whole number from the file that has to be an index into something with
/// \a count entries.
bool indexIn(const json::Value& value, size_t count, size_t& out)
{
    const double number = value.toNumber(-1);
    if (!(number >= 0.0) || number >= static_cast<double>(count))
        return false;
    out = static_cast<size_t>(number);
    return true;
}

/// A file's name out of an address, where a space is %20.
std::string plain(const std::string& uri)
{
    std::string out;
    for (size_t i = 0; i < uri.size(); ++i)
    {
        const std::string code = uri[i] == '%' ? uri.substr(i + 1, 2) : std::string();
        if (code.size() == 2 && code.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos)
        {
            out += static_cast<char>(std::stoi(code, nullptr, 16));
            i += 2;
        }
        else
        {
            out += uri[i];
        }
    }
    return out;
}

/// The file a model's \a uri names. It is beside the model: an address that
/// leads elsewhere (another drive, another computer) names nothing.
bool readBeside(const std::filesystem::path& folder, const std::string& uri, std::vector<uint8_t>& out)
{
    const std::filesystem::path name = std::filesystem::u8path(plain(uri));
    return !name.has_root_path() && readFile(folder / name, out);
}

class GltfReader
{
public:
    GltfReader(const json::Value& root, const std::vector<std::vector<uint8_t>>& buffers, const std::filesystem::path& folder,
        Model& model)
        : _root(root)
        , _buffers(buffers)
        , _folder(folder)
        , _model(model)
    {}

    /// Takes a node and those under it: their places, and their meshes'
    /// points as they are in the mesh.
    bool node(size_t index, int parent, int depth, std::string& error)
    {
        if (depth > 256)
        {
            error = "The nodes are nested too deeply.";
            return false;
        }
        _placeOf.resize(_root["nodes"].toArray().size(), -1);
        if (_placeOf[index] >= 0)
        {
            error = "A node is in the model twice.";
            return false;
        }
        const json::Value& node = _root["nodes"][index];
        const int at = static_cast<int>(_rig.nodes.size());
        _placeOf[index] = at;
        _rig.nodes.push_back(placement(node, parent));
        size_t mesh = 0;
        if (indexIn(node["mesh"], _root["meshes"].toArray().size(), mesh) && !addMesh(node, mesh, at, error))
            return false;
        for (const json::Value& child : node["children"].toArray())
        {
            size_t under = 0;
            if (indexIn(child, _root["nodes"].toArray().size(), under) && !this->node(under, at, depth + 1, error))
                return false;
        }
        return true;
    }

    /// The picture on each material that has one. One that can't be read is
    /// done without.
    void takeImages()
    {
        std::vector<int32_t> taken(_root["images"].toArray().size(), -1);
        std::vector<std::vector<uint8_t>> files;
        for (size_t i = 0; i + 1 < _model.materials.size(); ++i)
        {
            size_t texture = 0;
            size_t image = 0;
            if (!indexIn(_root["materials"][i]["pbrMetallicRoughness"]["baseColorTexture"]["index"], _root["textures"].toArray().size(), texture))
                continue;
            const json::Value& given = _root["textures"][texture];
            if (!indexIn(given["source"], taken.size(), image)
                && !indexIn(given["extensions"]["EXT_texture_webp"]["source"], taken.size(), image))
                continue;
            if (taken[image] < 0)
            {
                const json::Value& from = _root["images"][image];
                const std::string& uri = from["uri"].toString();
                const size_t comma = uri.find("base64,");
                std::vector<uint8_t> file;
                size_t view = 0;
                const uint8_t* data = nullptr;
                size_t stride = 0;
                if (uri.compare(0, 5, "data:") == 0 && comma != std::string::npos)
                    file = fromBase64(uri, comma + 7);
                else if (!uri.empty())
                    readBeside(_folder, uri, file);
                else if (indexIn(from["bufferView"], _root["bufferViews"].toArray().size(), view))
                {
                    const double size = _root["bufferViews"][view]["byteLength"].toNumber(0);
                    if (size >= 1.0 && size < 1e9 && span(from["bufferView"], 0.0, static_cast<size_t>(size), 1, data, stride))
                        file.assign(data, data + static_cast<size_t>(size));
                }
                if (file.empty())
                    continue;
                taken[image] = static_cast<int32_t>(files.size());
                files.push_back(std::move(file));
            }
            Material& material = _model.materials[i];
            material.image = taken[image];
            // Half seen through is not made: it is there or not.
            const std::string& how = _root["materials"][i]["alphaMode"].toString();
            if (how == "MASK")
                material.cutoff = static_cast<float>(std::clamp(_root["materials"][i]["alphaCutoff"].toNumber(0.5), 0.0, 1.0));
            else if (how == "BLEND")
                material.cutoff = 0.5f;
            size_t sampler = 0;
            if (!indexIn(given["sampler"], _root["samplers"].toArray().size(), sampler))
                continue;
            const auto wrap = [&](const char* name) {
                const int how = _root["samplers"][sampler][name].toInt(10497);
                return how == 33071 ? Wrap::Clamp : how == 33648 ? Wrap::Mirror : Wrap::Repeat;
            };
            material.across = wrap("wrapS");
            material.down = wrap("wrapT");
        }
        _model.images.resize(files.size());
        fla::parallelFor(files.size(), 1, [&](size_t from, size_t to) {
            for (size_t i = from; i < to; ++i)
                _model.images[i] = readImage(std::move(files[i]));
        });
        // One that is solid all over cuts nothing out.
        for (Material& material : _model.materials)
        {
            if (!(material.cutoff > 0.0f) || material.image < 0)
                continue;
            const Image& image = *_model.images[static_cast<size_t>(material.image)];
            bool solid = true;
            for (size_t k = 3; !image.levels.empty() && solid && k < image.levels[0].rgba.size(); k += 4)
                solid = image.levels[0].rgba[k] >= material.cutoff * 255.0f;
            if (solid)
                material.cutoff = 0.0f;
        }
    }

    /// Puts the points where they are in the world, once every node is known,
    /// and keeps what moves them when something does.
    void finish(const std::string& name)
    {
        takeSkins();
        takeClips();
        if (_rig.joints.empty())
            _rig.pulls.clear();
        _model.positions.resize(_rig.pointCount());
        // Skins, shapes or clips that don't hold together are done without.
        const bool sound = _rig.sound();
        if (!sound)
        {
            _rig.clips.clear();
            _rig.skins.clear();
            _rig.joints.clear();
            _rig.pulls.clear();
            for (Rig::Body& body : _rig.bodies)
            {
                body.skin = -1;
                body.shapes.clear();
                body.weights.clear();
            }
        }
        _rig.pose(-1, 0.0, _model.positions.data());
        for (size_t i = 0; i < _rig.bodies.size(); ++i)
        {
            // A mirroring transform turns the triangles round.
            const Part& part = _model.parts[i];
            if (_rig.handedness(_rig.bodies[i]) < 0.0)
                for (uint32_t t = part.firstTriangle; t < part.firstTriangle + part.triangleCount; ++t)
                    std::swap(_model.triangles[t].b, _model.triangles[t].c);
        }
        Item item;
        item.name = name;
        item.partCount = static_cast<uint32_t>(_model.parts.size());
        item.positionCount = static_cast<uint32_t>(_model.positions.size());
        if (!_rig.clips.empty())
        {
            item.home.clip = 0;
            item.rig = std::make_shared<const Rig>(std::move(_rig));
        }
        _model.items = {item};
        if (std::all_of(_model.tints.begin(), _model.tints.end(), [](uint32_t tint) { return tint == UINT32_MAX; }))
            _model.tints.clear();
        if (_model.images.empty())
            _model.spots.clear();
    }

private:
    /// The numbers of an accessor, \a width to an item, checked to lie within
    /// its buffer. Whole numbers stand for shares when it says so.
    bool numbers(const json::Value& which, size_t width, std::vector<float>& out, bool shares = false) const
    {
        size_t index = 0;
        if (!indexIn(which, _root["accessors"].toArray().size(), index))
            return false;
        const json::Value& a = _root["accessors"][index];
        const std::string& type = a["type"].toString();
        const size_t held = type == "SCALAR" ? 1 : type == "VEC2" ? 2 : type == "VEC3" ? 3 : type == "VEC4" ? 4 : type == "MAT4" ? 16 : 0;
        const double count = a["count"].toNumber(0);
        if (held != width || !(count >= 1.0) || !(count <= 1e8))
            return false;
        const int kind = a["componentType"].toInt();
        shares = shares || a["normalized"].toBool();
        const size_t items = static_cast<size_t>(count);
        const json::Value& sparse = a["sparse"];
        if (!a["bufferView"].isNumber())
        {
            // None but those a sparse one gives, which can't be more than
            // the file holds by much.
            if (!sparse.isObject() || items > 20000000)
                return false;
            out.assign(items * width, 0.0f);
        }
        else if (!viewed(a["bufferView"], a["byteOffset"].toNumber(0), kind, width, items, shares, out))
        {
            return false;
        }
        if (!sparse.isObject())
            return true;
        const double few = sparse["count"].toNumber(0);
        if (!(few >= 1.0) || few > count)
            return false;
        std::vector<uint32_t> places;
        std::vector<float> values;
        const size_t some = static_cast<size_t>(few);
        if (!whole(sparse["indices"]["bufferView"], sparse["indices"]["byteOffset"].toNumber(0),
                sparse["indices"]["componentType"].toInt(), some, places)
            || !viewed(sparse["values"]["bufferView"], sparse["values"]["byteOffset"].toNumber(0), kind, width, some, shares, values))
            return false;
        for (size_t i = 0; i < some; ++i)
        {
            if (places[i] >= items)
                return false;
            std::copy_n(values.begin() + static_cast<std::ptrdiff_t>(i * width), width,
                out.begin() + static_cast<std::ptrdiff_t>(places[i] * width));
        }
        return true;
    }

    /// Where a buffer view's items begin and how far apart they are.
    bool span(const json::Value& which, double offset, size_t itemBytes, size_t items, const uint8_t*& data, size_t& stride) const
    {
        size_t view = 0;
        size_t buffer = 0;
        if (!indexIn(which, _root["bufferViews"].toArray().size(), view))
            return false;
        const json::Value& v = _root["bufferViews"][view];
        if (!indexIn(v["buffer"], _buffers.size(), buffer))
            return false;
        const double start = v["byteOffset"].toNumber(0) + offset;
        const double step = v["byteStride"].toNumber(static_cast<double>(itemBytes));
        if (!(start >= 0.0) || !(step >= static_cast<double>(itemBytes)) || items == 0
            || !(start + step * static_cast<double>(items - 1) + static_cast<double>(itemBytes)
                <= static_cast<double>(_buffers[buffer].size())))
            return false;
        data = _buffers[buffer].data() + static_cast<size_t>(start);
        stride = static_cast<size_t>(step);
        return true;
    }

    bool viewed(const json::Value& view, double offset, int kind, size_t width, size_t items, bool shares, std::vector<float>& out) const
    {
        const size_t bytes = kind == 5126 || kind == 5125 ? 4 : kind == 5122 || kind == 5123 ? 2 : kind == 5120 || kind == 5121 ? 1 : 0;
        const uint8_t* data = nullptr;
        size_t stride = 0;
        if (bytes == 0 || !span(view, offset, bytes * width, items, data, stride))
            return false;
        out.resize(items * width);
        const auto read = [&](auto one, double most) {
            for (size_t i = 0; i < items; ++i)
                for (size_t k = 0; k < width; ++k)
                {
                    std::memcpy(&one, data + i * stride + k * bytes, sizeof(one));
                    out[i * width + k] = static_cast<float>(shares && most > 0.0 ? std::max(one / most, -1.0) : static_cast<double>(one));
                }
        };
        switch (kind)
        {
        case 5120: read(int8_t(), 127.0); break;
        case 5121: read(uint8_t(), 255.0); break;
        case 5122: read(int16_t(), 32767.0); break;
        case 5123: read(uint16_t(), 65535.0); break;
        case 5125: read(uint32_t(), 0.0); break;
        default: read(float(), 0.0); break;
        }
        return true;
    }

    bool whole(const json::Value& view, double offset, int kind, size_t items, std::vector<uint32_t>& out) const
    {
        const size_t bytes = kind == 5125 ? 4 : kind == 5123 ? 2 : kind == 5121 ? 1 : 0;
        const uint8_t* data = nullptr;
        size_t stride = 0;
        if (bytes == 0 || !span(view, offset, bytes, items, data, stride))
            return false;
        out.assign(items, 0);
        for (size_t i = 0; i < items; ++i)
            std::memcpy(&out[i], data + i * stride, bytes);
        return true;
    }

    bool indices(const json::Value& which, std::vector<uint32_t>& out) const
    {
        size_t index = 0;
        if (!indexIn(which, _root["accessors"].toArray().size(), index))
            return false;
        const json::Value& a = _root["accessors"][index];
        const double count = a["count"].toNumber(0);
        return !a["sparse"].isObject() && count >= 1.0 && count <= 1e9
            && whole(a["bufferView"], a["byteOffset"].toNumber(0), a["componentType"].toInt(), static_cast<size_t>(count), out);
    }

    bool addMesh(const json::Value& node, size_t index, int place, std::string& error)
    {
        const json::Value& mesh = _root["meshes"][index];
        Part part;
        part.name = node["name"].isString() ? node["name"].toString() : mesh["name"].toString();
        part.firstTriangle = static_cast<uint32_t>(_model.triangles.size());
        const uint32_t partIndex = static_cast<uint32_t>(_model.parts.size());
        Rig::Body body;
        body.first = static_cast<uint32_t>(_rig.pointCount());
        body.node = static_cast<uint32_t>(place);
        for (const json::Value& primitive : mesh["primitives"].toArray())
        {
            if (primitive["mode"].toInt(4) != 4)
                continue;
            const uint32_t base = static_cast<uint32_t>(_rig.pointCount());
            std::vector<float> points;
            if (!numbers(primitive["attributes"]["POSITION"], 3, points)
                || !std::all_of(points.begin(), points.end(), [](float v) { return std::isfinite(v); }))
            {
                error = "The positions of " + part.name + " can't be read.";
                return false;
            }
            const size_t count = points.size() / 3;
            std::vector<uint32_t> order;
            if (primitive["indices"].isNumber())
            {
                if (!indices(primitive["indices"], order))
                {
                    error = "The triangles of " + part.name + " can't be read.";
                    return false;
                }
                if (std::any_of(order.begin(), order.end(), [&](uint32_t v) { return v >= count; }))
                {
                    error = "A triangle of " + part.name + " uses a point that isn't there.";
                    return false;
                }
            }
            else
            {
                order.resize(count);
                std::iota(order.begin(), order.end(), 0u);
            }
            _rig.points.insert(_rig.points.end(), points.begin(), points.end());
            takePulls(primitive["attributes"], count);
            takeColors(primitive, count);
            takeShapes(primitive["targets"], count, base - body.first, body);
            size_t material = 0;
            if (!indexIn(primitive["material"], _model.materials.size() - 1, material))
                material = _model.materials.size() - 1;
            for (size_t i = 0; i + 2 < order.size(); i += 3)
            {
                Triangle t{base + order[i], base + order[i + 1], base + order[i + 2], static_cast<uint32_t>(material), partIndex};
                _model.triangles.push_back(t);
                // Its other side is a face of its own, to be painted apart.
                if (_root["materials"][material]["doubleSided"].toBool())
                {
                    std::swap(t.b, t.c);
                    _model.triangles.push_back(t);
                }
            }
        }
        body.count = static_cast<uint32_t>(_rig.pointCount()) - body.first;
        for (std::vector<float>& shape : body.shapes)
            shape.resize(static_cast<size_t>(body.count) * 3, 0.0f);
        const json::Value& weights = node["weights"].isArray() ? node["weights"] : mesh["weights"];
        for (size_t i = 0; i < body.shapes.size(); ++i)
            body.weights.push_back(static_cast<float>(weights[i].toNumber(0)));
        part.triangleCount = static_cast<uint32_t>(_model.triangles.size()) - part.firstTriangle;
        if (part.triangleCount > 0)
        {
            size_t skin = 0;
            _skinOf.push_back(indexIn(node["skin"], _root["skins"].toArray().size(), skin) ? static_cast<int>(skin) : -1);
            _rig.bodies.push_back(std::move(body));
            _model.parts.push_back(part);
        }
        else
        {
            // Points no triangle uses.
            _rig.points.resize(static_cast<size_t>(body.first) * 3);
            _rig.joints.resize(static_cast<size_t>(body.first) * 4);
            _rig.pulls.resize(static_cast<size_t>(body.first) * 4);
            _model.spots.resize(static_cast<size_t>(body.first) * 2);
            _model.tints.resize(body.first);
        }
        return true;
    }

    /// Where a primitive's points lie on its material's picture, and the
    /// colors they have of their own.
    void takeColors(const json::Value& primitive, size_t count)
    {
        size_t material = 0;
        std::vector<float> spots;
        if (indexIn(primitive["material"], _model.materials.size() - 1, material) && _model.materials[material].image >= 0)
        {
            const json::Value& texture = _root["materials"][material]["pbrMetallicRoughness"]["baseColorTexture"];
            const json::Value& moved = texture["extensions"]["KHR_texture_transform"];
            const int set = moved["texCoord"].isNumber() ? moved["texCoord"].toInt() : texture["texCoord"].toInt(0);
            if (numbers(primitive["attributes"]["TEXCOORD_" + std::to_string(set)], 2, spots) && spots.size() == count * 2
                && moved.isObject())
            {
                const double turn = moved["rotation"].toNumber(0);
                const double wide = moved["scale"][size_t(0)].toNumber(1);
                const double high = moved["scale"][1].toNumber(1);
                for (size_t i = 0; i < count; ++i)
                {
                    const double x = spots[i * 2] * wide;
                    const double y = spots[i * 2 + 1] * high;
                    spots[i * 2] = static_cast<float>(x * std::cos(turn) + y * std::sin(turn) + moved["offset"][size_t(0)].toNumber(0));
                    spots[i * 2 + 1] = static_cast<float>(y * std::cos(turn) - x * std::sin(turn) + moved["offset"][1].toNumber(0));
                }
            }
            for (float& spot : spots)
                spot = std::isfinite(spot) ? spot : 0.0f;
        }
        spots.resize(count * 2, 0.0f);
        _model.spots.insert(_model.spots.end(), spots.begin(), spots.end());

        std::vector<float> tints;
        size_t each = 3;
        if (!numbers(primitive["attributes"]["COLOR_0"], 3, tints, true))
        {
            each = 4;
            numbers(primitive["attributes"]["COLOR_0"], 4, tints, true);
        }
        for (size_t i = 0; i < count; ++i)
        {
            uint32_t tint = UINT32_MAX;
            if (tints.size() == count * each)
            {
                tint = 0xff000000u;
                for (size_t k = 0; k < 3; ++k)
                    tint |= static_cast<uint32_t>(screenShare(std::isfinite(tints[i * each + k]) ? tints[i * each + k] : 1.0) * 255.0f + 0.5f)
                        << (k * 8);
            }
            _model.tints.push_back(tint);
        }
    }

    /// The joints that pull each of a primitive's points: none when it
    /// doesn't say.
    void takePulls(const json::Value& attributes, size_t count)
    {
        std::vector<float> joints;
        std::vector<float> pulls;
        if (!numbers(attributes["JOINTS_0"], 4, joints) || !numbers(attributes["WEIGHTS_0"], 4, pulls, true)
            || joints.size() != count * 4 || pulls.size() != count * 4)
        {
            joints.assign(count * 4, 0.0f);
            pulls.assign(count * 4, 0.0f);
        }
        for (const float joint : joints)
            _rig.joints.push_back(static_cast<uint16_t>(joint > 0.0f ? std::min(joint, 65535.0f) : 0.0f));
        _rig.pulls.insert(_rig.pulls.end(), pulls.begin(), pulls.end());
    }

    void takeShapes(const json::Value& targets, size_t count, size_t before, Rig::Body& body)
    {
        const size_t shapes = std::min<size_t>(targets.toArray().size(), 1024);
        if (body.shapes.size() < shapes)
            body.shapes.resize(shapes);
        for (size_t i = 0; i < body.shapes.size(); ++i)
        {
            std::vector<float> by;
            body.shapes[i].resize(before * 3, 0.0f);
            if (i < shapes && numbers(targets[i]["POSITION"], 3, by) && by.size() == count * 3)
                body.shapes[i].insert(body.shapes[i].end(), by.begin(), by.end());
            else
                body.shapes[i].resize((before + count) * 3, 0.0f);
        }
    }

    void takeSkins()
    {
        std::vector<int> taken(_root["skins"].toArray().size(), -1);
        for (size_t b = 0; b < _rig.bodies.size(); ++b)
        {
            const int which = _skinOf[b];
            if (which < 0)
                continue;
            if (taken[static_cast<size_t>(which)] < 0)
            {
                const json::Value& given = _root["skins"][static_cast<size_t>(which)];
                Rig::Skin skin;
                std::vector<float> inverse;
                const bool bound = numbers(given["inverseBindMatrices"], 16, inverse);
                for (const json::Value& joint : given["joints"].toArray())
                {
                    size_t index = 0;
                    if (!indexIn(joint, _placeOf.size(), index) || _placeOf[index] < 0)
                        break;
                    skin.joints.push_back(static_cast<uint32_t>(_placeOf[index]));
                    Matrix matrix;
                    for (size_t k = 0; bound && k < 16 && (skin.joints.size() * 16) <= inverse.size(); ++k)
                        matrix.m[k] = inverse[(skin.joints.size() - 1) * 16 + k];
                    skin.inverse.push_back(matrix);
                }
                // One whose joints aren't in the scene bends nothing.
                if (skin.joints.empty() || skin.joints.size() != given["joints"].toArray().size())
                    continue;
                taken[static_cast<size_t>(which)] = static_cast<int>(_rig.skins.size());
                _rig.skins.push_back(std::move(skin));
            }
            _rig.bodies[b].skin = taken[static_cast<size_t>(which)];
        }
        if (_rig.skins.empty())
        {
            _rig.joints.clear();
            _rig.pulls.clear();
        }
    }

    void takeClips()
    {
        for (const json::Value& animation : _root["animations"].toArray())
        {
            Rig::Clip clip;
            clip.name = animation["name"].toString();
            if (clip.name.empty())
                clip.name = "Animation " + std::to_string(_rig.clips.size() + 1);
            for (const json::Value& channel : animation["channels"].toArray())
            {
                size_t node = 0;
                size_t sampler = 0;
                if (!indexIn(channel["target"]["node"], _placeOf.size(), node) || _placeOf[node] < 0
                    || !indexIn(channel["sampler"], animation["samplers"].toArray().size(), sampler))
                    continue;
                const std::string& path = channel["target"]["path"].toString();
                const json::Value& from = animation["samplers"][sampler];
                Rig::Track track;
                track.node = static_cast<uint32_t>(_placeOf[node]);
                if (path == "translation")
                    track.path = Rig::Track::Path::Move;
                else if (path == "rotation")
                    track.path = Rig::Track::Path::Turn;
                else if (path == "scale")
                    track.path = Rig::Track::Path::Size;
                else if (path == "weights")
                    track.path = Rig::Track::Path::Shapes;
                else
                    continue;
                const std::string& way = from["interpolation"].toString();
                track.way = way == "STEP" ? Rig::Track::Way::Step : way == "CUBICSPLINE" ? Rig::Track::Way::Cubic : Rig::Track::Way::Linear;
                const size_t width = path == "weights" ? 1 : path == "rotation" ? 4 : 3;
                if (!numbers(from["input"], 1, track.times) || !numbers(from["output"], width, track.values))
                    continue;
                clip.length = std::max(clip.length, static_cast<double>(track.times.back()));
                clip.tracks.push_back(std::move(track));
            }
            if (!clip.tracks.empty())
                _rig.clips.push_back(std::move(clip));
        }
    }

    const json::Value& _root;
    const std::vector<std::vector<uint8_t>>& _buffers;
    const std::filesystem::path _folder;
    Model& _model;
    Rig _rig;
    /// The place in the rig of each of the file's nodes, or -1.
    std::vector<int> _placeOf;
    /// The file's skin each body has.
    std::vector<int> _skinOf;
};

bool loadGltfUnguarded(const std::string& path, Model& model, std::string& error)
{
    model = Model();
    std::vector<uint8_t> file;
    if (!readFile(std::filesystem::u8path(path), file))
    {
        error = "The model can't be opened: " + path;
        return false;
    }
    std::string text;
    std::vector<uint8_t> embedded;
    if (file.size() >= 12 && std::memcmp(file.data(), "glTF", 4) == 0)
    {
        size_t at = 12;
        while (at + 8 <= file.size())
        {
            uint32_t size = 0;
            std::memcpy(&size, file.data() + at, 4);
            const bool isJson = std::memcmp(file.data() + at + 4, "JSON", 4) == 0;
            const bool isBinary = std::memcmp(file.data() + at + 4, "BIN\0", 4) == 0;
            at += 8;
            if (size > file.size() - at)
            {
                error = "The model is cut short.";
                return false;
            }
            if (isJson)
                text.assign(file.begin() + at, file.begin() + at + size);
            else if (isBinary)
                embedded.assign(file.begin() + at, file.begin() + at + size);
            at += size;
        }
    }
    else
    {
        text.assign(file.begin(), file.end());
    }
    bool ok = false;
    const json::Value root = json::Value::parse(text, &ok);
    if (!ok || !root.isObject())
    {
        error = "The model is not a glTF file.";
        return false;
    }
    std::vector<std::vector<uint8_t>> buffers;
    for (const json::Value& buffer : root["buffers"].toArray())
    {
        const std::string& uri = buffer["uri"].toString();
        const size_t comma = uri.find("base64,");
        std::vector<uint8_t> bytes;
        if (uri.empty())
            bytes = embedded;
        else if (uri.compare(0, 5, "data:") == 0 && comma != std::string::npos)
            bytes = fromBase64(uri, comma + 7);
        else if (!readBeside(std::filesystem::u8path(path).parent_path(), uri, bytes))
        {
            error = "The model's data can't be opened: " + uri;
            return false;
        }
        buffers.push_back(std::move(bytes));
    }
    for (const json::Value& material : root["materials"].toArray())
    {
        const json::Value& c = material["pbrMetallicRoughness"]["baseColorFactor"];
        model.materials.push_back({material["name"].toString(),
            {screenShare(c[size_t(0)].toNumber(1)), screenShare(c[1].toNumber(1)), screenShare(c[2].toNumber(1))}});
    }
    // For triangles with no material.
    model.materials.push_back({"", {0.7f, 0.7f, 0.7f}});

    GltfReader reader(root, buffers, std::filesystem::u8path(path).parent_path(), model);
    reader.takeImages();
    size_t scene = 0;
    if (!indexIn(root["scene"], root["scenes"].toArray().size(), scene))
        scene = 0;
    for (const json::Value& node : root["scenes"][scene]["nodes"].toArray())
    {
        size_t index = 0;
        if (indexIn(node, root["nodes"].toArray().size(), index) && !reader.node(index, -1, 0, error))
            return false;
    }
    if (model.triangles.empty())
    {
        error = "The model has no triangles.";
        return false;
    }
    reader.finish(std::filesystem::u8path(path).stem().u8string());
    model.prepare();
    return true;
}

} // namespace

bool loadGltf(const std::string& path, Model& model, std::string& error)
{
    // A damaged file can hold a name that is not text or ask for more memory
    // than there is.
    try
    {
        if (loadGltfUnguarded(path, model, error))
            return true;
    }
    catch (const std::exception&)
    {
        error = "The model is damaged and can't be read.";
    }
    model = Model();
    return false;
}

// The camera ---------------------------------------------------------------

Camera cameraAt(const std::vector<CameraKey>& keys, double time, int width, int height)
{
    Camera camera;
    camera.width = width;
    camera.height = height;
    if (keys.empty())
        return camera;
    size_t i = 0;
    while (i + 2 < keys.size() && time > keys[i + 1].time)
        ++i;
    const CameraKey& a = keys[i];
    const CameraKey& b = keys[std::min(i + 1, keys.size() - 1)];
    const double span = b.time - a.time;
    const double t = span > 0.0 ? std::clamp((time - a.time) / span, 0.0, 1.0) : 0.0;
    // Hermite curves, with each key's speed taken from its neighbors on
    // either side; at rest at the ends.
    const auto speed = [&](size_t k, auto field) {
        if (k == 0 || k + 1 >= keys.size())
            return field(keys[k]) * 0.0;
        return (field(keys[k + 1]) - field(keys[k - 1])) * (1.0 / (keys[k + 1].time - keys[k - 1].time));
    };
    const auto at = [&](auto field) {
        const double t2 = t * t;
        const double t3 = t2 * t;
        const size_t j = std::min(i + 1, keys.size() - 1);
        return field(a) * (2 * t3 - 3 * t2 + 1) + speed(i, field) * ((t3 - 2 * t2 + t) * span) + field(b) * (3 * t2 - 2 * t3)
            + speed(j, field) * ((t3 - t2) * span);
    };
    camera.eye = at([](const CameraKey& k) { return k.eye; });
    camera.target = at([](const CameraKey& k) { return k.target; });
    camera.roll = at([](const CameraKey& k) { return k.roll; });
    camera.fov = at([](const CameraKey& k) { return k.fov; });
    return camera;
}

// Painting -----------------------------------------------------------------

Hit meetsAbove(const Model& model, const Camera& view, const Vec3& ray, double above, int part)
{
    const double pace = 1.0 / length(ray);
    const Vec3 way = ray * pace;
    // From where it comes near anything at all, by steps as long as it is
    // still away.
    Bounds box;
    if (part >= 0)
        box = model.parts[static_cast<size_t>(part)].bounds;
    else
        box = model.bounds();
    double along = std::max(view.nearest, box.nearest(view.eye) - above);
    const double end = box.farthest(view.eye) + above;
    Hit nearest;
    double least = 1e300;
    for (int step = 0; step < 200 && along <= end; ++step)
    {
        const Hit hit = model.nearest(view.eye + way * along, 1e30, part);
        if (!hit.found)
            return {};
        const double off = hit.distance - above;
        if (hit.distance < least)
        {
            least = hit.distance;
            nearest = hit;
            nearest.distance = along * pace;
        }
        if (above > 0.0 && off <= 0.01 * above)
        {
            nearest.found = true;
            return nearest;
        }
        along += std::max(off, above > 0.0 ? 0.02 * above : 0.002 * end);
    }
    nearest.found = least < 1e300 && above <= 0.0;
    return nearest;
}

std::vector<SurfaceStroke> paint(const Model& model, const Camera& view, const std::vector<fla::BrushSample>& pen,
    const fla::BrushSettings& brush, const PaintOptions& options)
{
    std::vector<SurfaceStroke> strokes;
    const std::vector<fla::BrushDab> dabs = fla::BrushStroke::dabs(pen, brush, 1.0, true);
    if (dabs.empty())
        return strokes;
    const Lens lens(view);

    SurfaceStroke current;
    Hit last;
    double past = 0.0;
    const fla::BrushDab* before = nullptr;
    const auto finish = [&] {
        if (!current.dabs.empty())
            strokes.push_back(std::move(current));
        current = SurfaceStroke();
        last = Hit();
        past = 0.0;
    };
    for (size_t i = 0; i < dabs.size(); ++i)
    {
        const fla::BrushDab& dab = dabs[i];
        // The brush spaces its dabs for the screen. Swept from one to the
        // next, half a tip apart is as good.
        if (before && i + 1 < dabs.size()
            && std::hypot(dab.x - before->x, dab.y - before->y) < 0.5 * std::max(dab.width, dab.height))
            continue;
        const double step = before ? std::hypot(dab.x - before->x, dab.y - before->y) : 0.0;
        before = &dab;
        const Vec3 ray = lens.ray(dab.x, dab.y);
        const double share = dabs.size() > 1 ? static_cast<double>(i) / (dabs.size() - 1) : 0.0;
        if (options.air > 0.0 || options.above > 0.0)
        {
            // Off the surface: a place in space, kept by a triangle near it.
            Hit hit;
            if (options.air > 0.0)
                hit = {true, options.airBy, 0.0, 0.0, options.air};
            else
                hit = meetsAbove(model, view, ray, options.above, options.within >= 0 ? options.within : options.part);
            if (!hit.found || hit.distance > options.farthest
                || (last.found && std::fabs(hit.distance - last.distance) > std::max(options.jump, options.jumpShare * last.distance)))
            {
                finish();
                continue;
            }
            SurfaceDab out;
            model.anchor(out, hit.triangle, view.eye + ray * hit.distance);
            const Triangle& t = model.triangles[hit.triangle];
            Vec3 along;
            Vec3 across;
            Vec3 normal;
            surfaceAxes(model.positions[t.a], model.positions[t.b], model.positions[t.c], along, across, normal);
            const double stretch = std::max(model.stretch(hit.triangle), 1e-6);
            const double scale = hit.distance / lens.focal / stretch;
            const Vec3 tip = lens.right * std::cos(dab.angle) + lens.down * std::sin(dab.angle);
            out.lift += static_cast<float>((options.liftStart + (options.liftEnd - options.liftStart) * share) / stretch);
            out.width = static_cast<float>(dab.width * scale);
            out.height = static_cast<float>(dab.height * scale);
            out.angle = static_cast<float>(std::atan2(dot(tip, across), dot(tip, along)));
            if (current.dabs.empty())
                current.part = t.part;
            current.dabs.push_back(out);
            last = hit;
            continue;
        }
        Hit hit = model.raycast(view.eye, ray, view.nearest, options.farthest, options.part, true);
        if (hit.found && options.material >= 0 && model.triangles[hit.triangle].material != static_cast<uint32_t>(options.material))
            hit = Hit();
        if (hit.found && options.within >= 0 && model.triangles[hit.triangle].part != static_cast<uint32_t>(options.within))
            hit = Hit();
        const double jump = std::max(options.jump, options.jumpShare * last.distance);
        if (hit.found && last.found && std::fabs(hit.distance - last.distance) > jump)
            hit = Hit();
        if (hit.found)
        {
            past = 0.0;
        }
        else if (last.found)
        {
            // Off the edge: carried on across the plane it was last on.
            past += step * last.distance / lens.focal;
            if (past > options.overshoot)
            {
                finish();
                continue;
            }
            const Triangle& t = model.triangles[last.triangle];
            const Vec3 a = model.positions[t.a];
            const Vec3 ab = model.positions[t.b] - a;
            const Vec3 ac = model.positions[t.c] - a;
            const Vec3 q = cross(ray, ac);
            const double det = dot(ab, q);
            if (std::fabs(det) < 1e-12)
            {
                finish();
                continue;
            }
            const Vec3 r = cross(view.eye - a, ab);
            hit.triangle = last.triangle;
            hit.u = dot(view.eye - a, q) / det;
            hit.v = dot(ray, r) / det;
            hit.distance = dot(ac, r) / det;
            if (!(hit.distance > 0.0) || std::fabs(hit.distance - last.distance) > jump)
            {
                finish();
                continue;
            }
        }
        else
        {
            continue;
        }
        const Triangle& t = model.triangles[hit.triangle];
        Vec3 along;
        Vec3 across;
        Vec3 normal;
        surfaceAxes(model.positions[t.a], model.positions[t.b], model.positions[t.c], along, across, normal);
        // Kept in the model's own size, whatever it is stretched to now.
        const double stretch = std::max(model.stretch(hit.triangle), 1e-6);
        const double scale = hit.distance / lens.focal / stretch;
        const Vec3 tip = lens.right * std::cos(dab.angle) + lens.down * std::sin(dab.angle);
        SurfaceDab out;
        out.triangle = hit.triangle;
        out.u = static_cast<float>(hit.u);
        out.v = static_cast<float>(hit.v);
        out.lift = static_cast<float>((options.liftStart + (options.liftEnd - options.liftStart) * share) / stretch);
        out.width = static_cast<float>(dab.width * scale);
        out.height = static_cast<float>(dab.height * scale);
        out.angle = static_cast<float>(std::atan2(dot(tip, across), dot(tip, along)));
        if (current.dabs.empty())
            current.part = t.part;
        current.dabs.push_back(out);
        hit.found = true;
        last = hit;
    }
    finish();
    return strokes;
}

std::vector<SurfaceDab> thinned(const Model& model, const std::vector<SurfaceDab>& dabs)
{
    if (dabs.size() < 3)
        return dabs;
    // By the size they have now, as they are kept in the model's own.
    struct Spot
    {
        Vec3 at;
        double width = 0.0;
        double height = 0.0;
        double angle = 0.0;
    };
    std::vector<Spot> spots;
    spots.reserve(dabs.size());
    for (const SurfaceDab& dab : dabs)
    {
        const double stretch = model.stretch(dab.triangle);
        spots.push_back({model.at(dab), dab.width * stretch, dab.height * stretch, dab.angle});
    }
    // What bends may be straight only now.
    const double farthest = model.items[model.itemOf(model.triangles[dabs.front().triangle].part)].rig ? 1.0 : 2.5;
    std::vector<SurfaceDab> kept{dabs.front()};
    for (size_t i = 0; i + 1 < dabs.size();)
    {
        const Spot& a = spots[i];
        size_t next = i + 1;
        for (size_t j = i + 2; j < dabs.size(); ++j)
        {
            const Spot& b = spots[j];
            const Vec3 way = b.at - a.at;
            const double whole = dot(way, way);
            bool even = std::sqrt(whole) < farthest * std::min(a.width, b.width);
            for (size_t k = i + 1; k < j && even; ++k)
            {
                const Spot& c = spots[k];
                const double t = whole > 0.0 ? std::clamp(dot(c.at - a.at, way) / whole, 0.0, 1.0) : 0.0;
                const double off = 0.05 * c.width;
                even = length(a.at + way * t - c.at) < off && std::fabs(a.width + (b.width - a.width) * t - c.width) < off
                    && std::fabs(a.height + (b.height - a.height) * t - c.height) < off;
            }
            if (!even)
                break;
            next = j;
        }
        kept.push_back(dabs[next]);
        i = next;
    }
    return kept;
}

// Drawing ------------------------------------------------------------------

namespace {

/// A triangle in the camera's axes, cut at the near plane and handed to
/// \a pixel (index, 1 / depth) for each pixel its front covers.
template <typename Pixel>
void coverTriangle(const Camera& camera, const Lens& lens, const Vec3 (&corner)[3], int top, int bottom, const Pixel& pixel)
{
    Vec3 cut[4];
    int count = 0;
    for (int k = 0; k < 3; ++k)
    {
        const Vec3& a = corner[k];
        const Vec3& b = corner[(k + 1) % 3];
        if (a.z >= camera.nearest)
            cut[count++] = a;
        if ((a.z >= camera.nearest) != (b.z >= camera.nearest))
            cut[count++] = mix(a, b, (camera.nearest - a.z) / (b.z - a.z));
    }
    for (int k = 1; k + 1 < count; ++k)
    {
        double x[3];
        double y[3];
        double w[3];
        const Vec3* points[3] = {&cut[0], &cut[k], &cut[k + 1]};
        for (int i = 0; i < 3; ++i)
        {
            w[i] = 1.0 / points[i]->z;
            x[i] = lens.cx + points[i]->x * lens.focal * w[i];
            y[i] = lens.cy + points[i]->y * lens.focal * w[i];
        }
        const double area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        // Seen from behind, a face hides nothing and takes no paint.
        if (area > -1e-9)
            continue;
        const int x0 = static_cast<int>(std::max(0.0, std::floor(std::min({x[0], x[1], x[2]}) - 0.5)));
        const int x1 = static_cast<int>(std::min(camera.width - 1.0, std::ceil(std::max({x[0], x[1], x[2]}))));
        const int y0 = static_cast<int>(std::max<double>(top, std::floor(std::min({y[0], y[1], y[2]}) - 0.5)));
        const int y1 = static_cast<int>(std::min(bottom - 1.0, std::ceil(std::max({y[0], y[1], y[2]}))));
        const double inverse = 1.0 / area;
        for (int py = y0; py <= y1; ++py)
        {
            for (int px = x0; px <= x1; ++px)
            {
                const double cx = px + 0.5;
                const double cy = py + 0.5;
                const double b = ((cx - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (cy - y[0])) * inverse;
                const double c = ((x[1] - x[0]) * (cy - y[0]) - (cx - x[0]) * (y[1] - y[0])) * inverse;
                // On the edge between two, both have it, or how it is rounded
                // could leave it to neither.
                constexpr double kEdge = 1e-9;
                if (b < -kEdge || c < -kEdge || b + c > 1.0 + kEdge)
                    continue;
                pixel(static_cast<size_t>(py) * camera.width + px, w[0] + (w[1] - w[0]) * b + (w[2] - w[0]) * c);
            }
        }
    }
}

/// Where on the plane of a triangle a point is, by its shares.
void sharesAt(const Model& model, uint32_t face, const Vec3& point, double& u, double& v)
{
    const Triangle& t = model.triangles[face];
    const Vec3 ab = model.positions[t.b] - model.positions[t.a];
    const Vec3 ac = model.positions[t.c] - model.positions[t.a];
    const Vec3 at = point - model.positions[t.a];
    const Vec3 square = cross(ab, ac);
    const double whole = dot(square, square);
    u = whole > 0.0 ? std::clamp(dot(cross(at, ac), square) / whole, 0.0, 1.0) : 0.0;
    v = whole > 0.0 ? std::clamp(dot(cross(ab, at), square) / whole, 0.0, 1.0 - u) : 0.0;
}

/// Calls \a pixel for every face over every pixel, bands of rows at once.
template <typename Pixel>
void coverModel(const Model& model, const Camera& camera, const Pixel& pixel)
{
    const Lens lens(camera);
    std::vector<Vec3> seen(model.positions.size());
    fla::parallelFor(seen.size(), 4096, [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i)
            seen[i] = lens.seen(model.positions[i]);
    });
    const size_t bands = static_cast<size_t>(std::min(camera.height, 32));
    fla::parallelFor(bands, 1, [&](size_t from, size_t to) {
        for (size_t band = from; band < to; ++band)
        {
            const int top = static_cast<int>(band * camera.height / bands);
            const int bottom = static_cast<int>((band + 1) * camera.height / bands);
            for (size_t i = 0; i < model.triangles.size(); ++i)
            {
                const Triangle& t = model.triangles[i];
                const Vec3 corner[3] = {seen[t.a], seen[t.b], seen[t.c]};
                if (std::max({corner[0].z, corner[1].z, corner[2].z}) < camera.nearest)
                    continue;
                if (!(model.materials[t.material].cutoff > 0.0f))
                {
                    coverTriangle(camera, lens, corner, top, bottom, [&](size_t at, double w) { pixel(i, at, w); });
                    continue;
                }
                coverTriangle(camera, lens, corner, top, bottom, [&](size_t at, double w) {
                    const uint32_t face = static_cast<uint32_t>(i);
                    double u = 0.0;
                    double v = 0.0;
                    sharesAt(model, face, lens.eye + lens.ray(static_cast<double>(at % camera.width) + 0.5, static_cast<double>(at / camera.width) + 0.5) * (1.0 / w), u, v);
                    if (!model.cutAt(face, u, v, 1.0 / w / lens.focal))
                        pixel(i, at, w);
                });
            }
        }
    });
}

void addPolygons(PaintedShape& shape, const std::vector<std::vector<fla::Point>>& polygons)
{
    for (const std::vector<fla::Point>& polygon : polygons)
    {
        for (const fla::Point& p : polygon)
        {
            const float x = static_cast<float>(p.x);
            const float y = static_cast<float>(p.y);
            if (shape.points.empty())
            {
                shape.left = shape.right = x;
                shape.top = shape.bottom = y;
            }
            shape.left = std::min(shape.left, x);
            shape.right = std::max(shape.right, x);
            shape.top = std::min(shape.top, y);
            shape.bottom = std::max(shape.bottom, y);
            shape.points.push_back(x);
            shape.points.push_back(y);
        }
        shape.ends.push_back(static_cast<uint32_t>(shape.points.size() / 2));
    }
}

Color shade(const Color& c, double k)
{
    return {static_cast<float>(std::clamp(c.r * k, 0.0, 1.0)), static_cast<float>(std::clamp(c.g * k, 0.0, 1.0)),
        static_cast<float>(std::clamp(c.b * k, 0.0, 1.0))};
}

Color blend(const Color& a, const Color& b, double t)
{
    return {static_cast<float>(a.r + (b.r - a.r) * t), static_cast<float>(a.g + (b.g - a.g) * t),
        static_cast<float>(a.b + (b.b - a.b) * t)};
}

/// The least part of its size that a dab is cut off at before the camera.
constexpr double kCutShare = 0.02;

/// Draws one stroke for one camera.
class StrokeProjector
{
public:
    StrokeProjector(const Model& model, const Camera& camera, const RenderSettings& settings, const std::vector<float>& depths, size_t count)
        : _model(model)
        , _camera(camera)
        , _lens(camera)
        , _settings(settings)
        , _depths(depths)
        , _count(count)
        , _light(normalized(settings.light))
    {}

    void draw(const SurfaceStroke& stroke, uint32_t index, std::vector<PaintedShape>& out) const
    {
        if (stroke.hidden || (stroke.drawing != 0 || _settings.alone ? stroke.drawing != _settings.drawing : false))
            return;
        // Up to which dab it is drawn.
        double last = static_cast<double>(stroke.dabs.size());
        if (_settings.drawn < 1.0)
        {
            const double begins = static_cast<double>(index) / _count * (1.0 - _settings.each);
            const double share = (_settings.drawn - begins) / _settings.each;
            if (share <= 0.0)
                return;
            last = std::min(share, 1.0) * (stroke.dabs.size() - 1);
        }
        std::vector<fla::BrushDab> run;
        size_t first = 0;
        double depth = 0.0;
        size_t counted = 0;
        // Whether it goes on out of the picture where it begins and ends.
        bool goesOn = false;
        for (size_t i = 0; i < stroke.dabs.size(); ++i)
        {
            fla::BrushDab flat;
            double z = 0.0;
            bool beside = false;
            if (!project(stroke, i, last, flat, z, beside))
            {
                finish(stroke, index, run, first, counted ? depth / counted : 0.0, goesOn || beside, out);
                goesOn = beside;
                depth = 0.0;
                counted = 0;
                continue;
            }
            depth += z;
            ++counted;
            // An ellipse is the same turned half round: keep the turn
            // nearest the dab before, so a sweep doesn't spin.
            if (run.empty())
                first = i;
            else
                flat.angle += kPi * std::round((run.back().angle - flat.angle) / kPi);
            run.push_back(flat);
        }
        finish(stroke, index, run, first, counted ? depth / counted : 0.0, goesOn, out);
    }

private:
    /// \a beside says whether it is only not there for being out of the picture.
    bool project(const SurfaceStroke& stroke, size_t which, double last, fla::BrushDab& flat, double& depth, bool& beside) const
    {
        if (static_cast<double>(which) >= last + 1.0)
            return false;
        SurfaceDab dab = stroke.dabs[which];
        const float stretch = static_cast<float>(_model.stretch(dab.triangle));
        if (!(stretch > 0.0f))
            return false;
        dab.width *= stretch;
        dab.height *= stretch;
        dab.lift *= stretch;
        const Triangle& t = _model.triangles[dab.triangle];
        const Vec3& a = _model.positions[t.a];
        const Vec3& b = _model.positions[t.b];
        const Vec3& c = _model.positions[t.c];
        Vec3 ground = a + (b - a) * dab.u + (c - a) * dab.v;
        if (static_cast<double>(which) > last)
        {
            // The end of it as far as it is drawn, between two dabs.
            const SurfaceDab& before = stroke.dabs[which - 1];
            const float t = static_cast<float>(last - (static_cast<double>(which) - 1.0));
            const float had = static_cast<float>(_model.stretch(before.triangle));
            const Vec3 from = _model.at(before);
            ground = from + (ground + _model.normal(dab.triangle) * dab.lift - from) * t - _model.normal(dab.triangle) * dab.lift;
            dab.width = before.width * had + (dab.width - before.width * had) * t;
            dab.height = before.height * had + (dab.height - before.height * had) * t;
        }
        dab.width *= static_cast<float>(_settings.thickness);
        dab.height *= static_cast<float>(_settings.thickness);
        // The cheap test first: most strokes are out of the picture. A dab is
        // when it and those next to it are all past one side, so that nothing
        // swept between them shows either.
        const Vec3 rough = _lens.seen(ground + _model.normal(dab.triangle) * dab.lift);
        const double reach = std::max(dab.width, dab.height);
        // What is nearer is cut off, which for a big dab is a little sooner.
        const double cut = std::max(_camera.nearest, reach * kCutShare);
        const bool more = which + 1 < stroke.dabs.size() && static_cast<double>(which) + 1.0 < last + 1.0;
        Vec3 before;
        Vec3 after;
        if (const int past = pastSides(rough, reach, cut); past || rough.z < cut)
        {
            before = which > 0 ? _lens.seen(_model.at(stroke.dabs[which - 1])) : rough;
            after = more ? _lens.seen(_model.at(stroke.dabs[which + 1])) : rough;
            if ((past & pastSides(before, reach, cut)) && (past & pastSides(after, reach, cut)))
            {
                beside = true;
                return false;
            }
        }

        Vec3 along;
        Vec3 across;
        Vec3 normal;
        surfaceAxes(a, b, c, along, across, normal);
        if (_settings.wobble > 0.0)
        {
            const uint32_t seed = stroke.seed + _settings.boil * 0x9E37u;
            const double stray = _settings.wobble * std::min(dab.width, dab.height);
            const Vec3 tip = along * std::cos(dab.angle) + across * std::sin(dab.angle);
            ground = ground + tip * ((drift(seed, which, 0) - 0.5) * stray) + cross(normal, tip) * ((drift(seed, which, 1) - 0.5) * stray);
            const float grown = static_cast<float>(1.0 + _settings.wobble * 0.8 * (drift(seed, which, 2) - 0.5));
            dab.width *= grown;
            dab.height *= grown;
        }
        Vec3 at = ground + normal * dab.lift;
        Vec3 seen = _lens.seen(at);
        if (seen.z < cut)
        {
            // Where the stroke comes out from behind the camera it is cut off.
            const Vec3& front = before.z > cut ? before : after;
            if (front.z > cut)
            {
                const Vec3 to = mix(seen, front, (cut - seen.z) / (front.z - seen.z));
                const Vec3 step = to - seen;
                const Vec3 by = _lens.right * step.x + _lens.down * step.y + _lens.forward * step.z;
                at = at + by;
                ground = ground + by;
                seen = to;
            }
        }
        // One the camera goes right through goes gradually.
        double show = smoothstep(cut, 1.5 * cut, length(seen));
        const double facing = dot(normal, normalized(_camera.eye - ground));
        if (!stroke.standing)
        {
            // Strokes thin out as their surface turns edge on.
            show *= smoothstep(0.0, 0.14, facing);
        }
        if (stroke.light != SurfaceStroke::Light::Any)
        {
            const double lit = smoothstep(-0.1, 0.3, dot(normal, _light));
            show *= stroke.light == SurfaceStroke::Light::Lit ? lit : 1.0 - lit;
        }
        if (show <= 0.02)
            return false;
        // The tip lies on the surface; seen from the camera it is an ellipse.
        const double cosine = std::cos(dab.angle);
        const double sine = std::sin(dab.angle);
        const Vec3 u = _lens.turned((along * cosine + across * sine) * (dab.width * 0.5));
        const Vec3 v = _lens.turned((across * cosine - along * sine) * (dab.height * 0.5));
        // With all of it nearer than what it is to be in front of.
        if (const double nearer = _settings.nearerOn(stroke.part); nearer > 0.0 && seen.z + std::hypot(u.z, v.z) > nearer)
        {
            beside = true;
            return false;
        }
        // Turned so that only one half of it goes off into the picture, whose
        // ends then are seen at the ends of the ellipse.
        const double off = std::hypot(u.z, v.z);
        Vec3 deep = u;
        Vec3 level = v;
        if (off > 1e-9)
        {
            deep = u * (u.z / off) + v * (v.z / off);
            level = v * (u.z / off) - u * (v.z / off);
        }
        // Only what is far enough off of it.
        Vec3 middle = seen;
        double half = off;
        if (seen.z + off <= cut * 1.0001)
        {
            beside = true;
            return false;
        }
        if (seen.z - off < cut)
        {
            const double from = off > 1e-9 ? std::clamp((cut - seen.z) / off, -1.0, 1.0) : -1.0;
            middle = seen + deep * ((1.0 + from) * 0.5);
            deep = deep * ((1.0 - from) * 0.5);
            half = off * (1.0 - from) * 0.5;
        }
        const Vec3 far = middle + deep;
        const Vec3 near = middle - deep;
        const double farScale = _lens.focal / std::max(middle.z + half, cut);
        const double nearScale = _lens.focal / std::max(middle.z - half, cut);
        const double levelScale = std::sqrt(farScale * nearScale);
        const double x = _lens.cx + (far.x * farScale + near.x * nearScale) * 0.5;
        const double y = _lens.cy + (far.y * farScale + near.y * nearScale) * 0.5;
        const double scale = _lens.focal / middle.z;
        depth = middle.z;
        const double m00 = (far.x * farScale - near.x * nearScale) * 0.5;
        const double m10 = (far.y * farScale - near.y * nearScale) * 0.5;
        const double m01 = level.x * levelScale;
        const double m11 = level.y * levelScale;
        const double e = (m00 + m11) * 0.5;
        const double f = (m00 - m11) * 0.5;
        const double g = (m10 + m01) * 0.5;
        const double h = (m10 - m01) * 0.5;
        const double q = std::hypot(e, h);
        const double r = std::hypot(f, g);
        const double flatWidth = q + r;
        const double flatHeight = std::max(std::fabs(q - r), stroke.facing * 0.5 * std::min(dab.width, dab.height) * scale);

        if (_settings.occlusion)
        {
            const double open = visible(stroke, dab, ground, normal, middle.z, x, y, std::max(flatHeight, 2.0));
            // What is nearer is painted over it, so it keeps its width until
            // little of it is left: shrinking sooner would bare the edges.
            show *= smoothstep(0.0, 0.55, open);
            if (show <= 0.02)
                return false;
        }
        flat.x = x;
        flat.y = y;
        flat.width = std::max(2.0 * flatWidth * show, 0.05);
        flat.height = std::max(2.0 * flatHeight * show, 0.05);
        // How much of it is left, for the run it is part of.
        flat.opacity = show;
        flat.angle = (std::atan2(h, e) + std::atan2(g, f)) * 0.5;
        return true;
    }

    /// Which sides of what is seen a place is past by \a reach, a bit for each.
    int pastSides(const Vec3& at, double reach, double cut) const
    {
        const double focal = _lens.focal;
        const double right = _camera.width - _lens.cx;
        const double down = _camera.height - _lens.cy;
        return (at.z + reach < cut ? 1 : 0)
            | (at.x * focal - right * at.z > reach * std::hypot(focal, right) ? 2 : 0)
            | (-at.x * focal - _lens.cx * at.z > reach * std::hypot(focal, _lens.cx) ? 4 : 0)
            | (at.y * focal - down * at.z > reach * std::hypot(focal, down) ? 8 : 0)
            | (-at.y * focal - _lens.cy * at.z > reach * std::hypot(focal, _lens.cy) ? 16 : 0);
    }

    /// A number from 0 to 1 that goes over slowly from one dab to the next.
    static double drift(uint32_t seed, size_t dab, uint32_t which)
    {
        const double x = dab * 0.5;
        const uint32_t from = static_cast<uint32_t>(x);
        const double a = noise(seed, 4096 + from * 3 + which);
        return a + (noise(seed, 4096 + (from + 1) * 3 + which) - a) * smoothstep(0.0, 1.0, x - from);
    }

    /// How much of the middle of a dab the model leaves in view, 0 to 1.
    /// Each point is held against the depth the dab's own plane has there, so
    /// a surface seen at a slant doesn't hide its own paint.
    double visible(const SurfaceStroke& stroke, const SurfaceDab& dab, const Vec3& ground, const Vec3& normal, double own,
        double x, double y, double radius) const
    {
        // How much of a bump the paint shows through.
        const double slack = 0.02 + 0.0015 * own + 0.12 * std::min(dab.width, dab.height);
        const double plane = dot(normal, ground - _camera.eye);
        const double spread = std::min(radius * 0.7, 24.0);
        // Points round a sunflower's head, no two in line, so that an edge
        // passing over takes them one at a time. The bigger the dab, the more.
        const int count = static_cast<int>(std::clamp(spread * 6.0, 24.0, 96.0));
        double open = 0.0;
        int within = 0;
        for (int k = 0; k < count; ++k)
        {
            const double out = spread * std::sqrt((k + 0.5) / count);
            const double px = x + out * std::cos(k * 2.399963);
            const double py = y + out * std::sin(k * 2.399963);
            if (!(px >= 0.0) || !(py >= 0.0) || px >= _camera.width || py >= _camera.height)
                continue;
            ++within;
            const float stored = _depths[static_cast<size_t>(py * kDepthScale) * _camera.width * kDepthScale
                + static_cast<size_t>(px * kDepthScale)];
            if (stored <= 0.0f)
            {
                open += 1.0;
                continue;
            }
            double expected = own;
            if (!stroke.standing)
            {
                const double slope = dot(normal, _lens.ray(px, py));
                if (std::fabs(slope) > 1e-9 && plane / slope > 0.0)
                    expected = std::clamp(plane / slope, own * 0.5, own * 2.0);
            }
            // Gradual too, for where one thing sinks slowly into another.
            open += std::clamp((1.0 / stored - expected + 1.5 * slack) / slack, 0.0, 1.0);
        }
        // Off the edge of the picture there is nothing to ask.
        return within ? open / within : 1.0;
    }

    void finish(const SurfaceStroke& stroke, uint32_t index, std::vector<fla::BrushDab>& run, size_t first, double depth, bool goesOn,
        std::vector<PaintedShape>& out) const
    {
        if (run.empty())
            return;
        // A scrap of a longer stroke, all but hidden, would show as a dot:
        // strokes come into view from nothing.
        double shown = 0.0;
        for (const fla::BrushDab& dab : run)
            shown += dab.opacity;
        const double whole = goesOn ? 1.0 : std::min(1.0, shown / std::min<double>(4.0, stroke.dabs.size() * 0.4));
        for (fla::BrushDab& dab : run)
        {
            dab.width *= whole;
            dab.height *= whole;
        }
        double widest = 0.0;
        for (const fla::BrushDab& dab : run)
            widest = std::max(widest, std::max(dab.width, dab.height));
        Color color = stroke.color;
        if (_settings.hazeHalf > 0.0)
            color = blend(color, _settings.haze, stroke.haze * (1.0 - std::pow(0.5, depth / _settings.hazeHalf)));
        const std::vector<fla::BrushDab> kept = fla::BrushStroke::reduceDabs(run, 0.05);
        PaintedShape body;
        body.color = color;
        body.opacity = stroke.opacity;
        body.stroke = index;
        addPolygons(body, fla::BrushStroke::sweep(kept, 1.0));
        out.push_back(std::move(body));

        // The bristles come in as the stroke gets big enough to show them.
        const double streaks = smoothstep(7.0, 18.0, widest);
        if (stroke.bristles > 0 && streaks > 0.02 && run.size() > 1)
        {
            for (int k = 0; k < stroke.bristles; ++k)
            {
                const double side = (k + 0.2 + 0.6 * noise(stroke.seed, k * 4u)) / stroke.bristles * 1.7 - 0.85;
                const double thick = 0.07 + 0.13 * noise(stroke.seed, k * 4u + 1u);
                const double from = 0.35 * noise(stroke.seed, k * 4u + 2u);
                const double tone = noise(stroke.seed, k * 4u + 3u) - 0.5;
                std::vector<fla::BrushDab> streak;
                for (size_t i = 0; i < run.size(); ++i)
                {
                    // By the dab's place in the stroke as painted, so a streak
                    // stays put whatever else of the stroke shows.
                    const double share = static_cast<double>(first + i) / (stroke.dabs.size() - 1);
                    if (stroke.dabs.size() > 3 && (share < from || share > 1.0 - from * 0.6))
                        continue;
                    const fla::BrushDab& last = run[i > 0 ? i - 1 : 0];
                    const fla::BrushDab& next = run[std::min(i + 1, run.size() - 1)];
                    const double heading = std::atan2(next.y - last.y, next.x - last.x);
                    const double turn = heading + kPi * 0.5 - run[i].angle;
                    const double half = 0.5 * std::hypot(run[i].width * std::cos(turn), run[i].height * std::sin(turn));
                    fla::BrushDab hair;
                    hair.x = run[i].x - std::sin(heading) * half * side;
                    hair.y = run[i].y + std::cos(heading) * half * side;
                    hair.width = hair.height = std::max(0.05, 2.0 * half * thick);
                    streak.push_back(hair);
                }
                if (streak.size() < 2)
                    continue;
                PaintedShape line;
                line.color = shade(color, 1.0 + stroke.grain * tone);
                line.opacity = static_cast<float>(stroke.opacity * streaks);
                line.stroke = index;
                addPolygons(line, fla::BrushStroke::sweep(fla::BrushStroke::reduceDabs(streak, 0.05), 1.0));
                out.push_back(std::move(line));
            }
        }
        run.clear();
    }

    const Model& _model;
    const Camera& _camera;
    const Lens _lens;
    const RenderSettings& _settings;
    const std::vector<float>& _depths;
    /// How many strokes the painting has.
    const size_t _count;
    const Vec3 _light;
};

} // namespace

std::vector<float> depthBuffer(const Model& model, const Camera& camera)
{
    std::vector<float> depths(static_cast<size_t>(camera.width) * camera.height, 0.0f);
    coverModel(model, camera, [&](size_t, size_t at, double w) { depths[at] = std::max(depths[at], static_cast<float>(w)); });
    return depths;
}

std::vector<uint32_t> facesSeen(const Model& model, const Camera& camera, std::vector<float>& depths)
{
    depths.assign(static_cast<size_t>(camera.width) * camera.height, 0.0f);
    std::vector<uint32_t> faces(depths.size(), 0);
    coverModel(model, camera, [&](size_t face, size_t at, double w) {
        if (w > depths[at])
        {
            depths[at] = static_cast<float>(w);
            faces[at] = static_cast<uint32_t>(face) + 1;
        }
    });
    return faces;
}

double focalOf(const Camera& camera)
{
    return (camera.wholeHeight > 0 ? camera.wholeHeight : camera.height) * 0.5 / std::tan(camera.fov * kPi / 360.0);
}

double middleX(const Camera& camera)
{
    return (camera.wholeWidth > 0 ? camera.wholeWidth : camera.width) * 0.5 - camera.left;
}

double middleY(const Camera& camera)
{
    return (camera.wholeHeight > 0 ? camera.wholeHeight : camera.height) * 0.5 - camera.top;
}

CameraAxes cameraAxes(const Camera& camera)
{
    const Lens lens(camera);
    return {lens.right, lens.down, lens.forward};
}

std::vector<uint32_t> objectOrder(const Model& model, const Vec3& eye)
{
    const size_t count = model.parts.size();
    std::vector<int> waiting(count, 0);
    for (const Part& part : model.parts)
        for (const uint32_t other : part.under)
            ++waiting[other];
    std::vector<double> far(count);
    for (size_t i = 0; i < count; ++i)
        far[i] = model.parts[i].bounds.farthest(eye);
    // The farthest of those with nothing left to go under them. There always
    // is one: what goes under what is by size, so it never runs in a ring.
    const auto nearer = [&](uint32_t a, uint32_t b) { return far[a] != far[b] ? far[a] < far[b] : a > b; };
    std::vector<uint32_t> ready;
    for (uint32_t i = 0; i < count; ++i)
        if (waiting[i] == 0)
            ready.push_back(i);
    std::make_heap(ready.begin(), ready.end(), nearer);
    std::vector<uint32_t> order;
    while (!ready.empty())
    {
        std::pop_heap(ready.begin(), ready.end(), nearer);
        const uint32_t next = ready.back();
        ready.pop_back();
        order.push_back(next);
        for (const uint32_t other : model.parts[next].under)
        {
            if (--waiting[other] == 0)
            {
                ready.push_back(other);
                std::push_heap(ready.begin(), ready.end(), nearer);
            }
        }
    }
    return order;
}

std::vector<PaintedShape> render(const Model& model, const std::vector<SurfaceStroke>& strokes, const Camera& camera,
    const RenderSettings& settings, RenderStats* stats)
{
    const auto started = std::chrono::steady_clock::now();
    // Finer than the picture, so edges pass over the strokes in small steps.
    const Camera fine = camera.times(kDepthScale);
    const std::vector<float> depths = settings.occlusion ? depthBuffer(model, fine) : std::vector<float>();
    const double depthMs = milliseconds(started);
    const auto drawing = std::chrono::steady_clock::now();

    const std::vector<uint32_t> objects = objectOrder(model, camera.eye);
    std::vector<uint32_t> place(objects.size());
    for (size_t i = 0; i < objects.size(); ++i)
        place[objects[i]] = static_cast<uint32_t>(i);
    // Each stroke on its own part, and on those of the copies that share it.
    std::vector<std::pair<uint32_t, uint32_t>> order;
    order.reserve(strokes.size());
    for (uint32_t i = 0; i < strokes.size(); ++i)
    {
        if (strokes[i].hidden)
            continue;
        if (!settings.leavesOut(strokes[i].part))
            order.emplace_back(i, strokes[i].part);
        for (const uint32_t copy : model.copies(strokes[i].part))
            if (!settings.leavesOut(copy))
                order.emplace_back(i, copy);
    }
    std::stable_sort(order.begin(), order.end(), [&](const auto& a, const auto& b) { return place[a.second] < place[b.second]; });

    const StrokeProjector projector(model, camera, settings, depths, strokes.size());
    constexpr size_t kChunk = 256;
    std::vector<std::vector<PaintedShape>> chunks((order.size() + kChunk - 1) / kChunk);
    fla::parallelFor(chunks.size(), 1, [&](size_t from, size_t to) {
        SurfaceStroke copy;
        std::vector<SurfaceDab> dabs;
        for (size_t chunk = from; chunk < to; ++chunk)
        {
            for (size_t i = chunk * kChunk; i < std::min(order.size(), (chunk + 1) * kChunk); ++i)
            {
                const auto [index, part] = order[i];
                const SurfaceStroke& stroke = strokes[index];
                const size_t before = chunks[chunk].size();
                if (part == stroke.part)
                {
                    projector.draw(stroke, index, chunks[chunk]);
                }
                else
                {
                    dabsOnCopy(model, stroke, part, dabs);
                    copy = stroke;
                    copy.part = part;
                    copy.dabs = dabs;
                    projector.draw(copy, index, chunks[chunk]);
                }
                for (size_t k = before; k < chunks[chunk].size(); ++k)
                    chunks[chunk][k].part = part;
            }
        }
    });
    std::vector<PaintedShape> shapes;
    size_t total = 0;
    for (const std::vector<PaintedShape>& chunk : chunks)
        total += chunk.size();
    shapes.reserve(total);
    for (std::vector<PaintedShape>& chunk : chunks)
        std::move(chunk.begin(), chunk.end(), std::back_inserter(shapes));
    if (stats)
    {
        stats->depthMs = depthMs;
        stats->strokesMs = milliseconds(drawing);
        stats->shapes = shapes.size();
        stats->strokesDrawn = 0;
        stats->points = 0;
        for (size_t i = 0; i < shapes.size(); ++i)
        {
            stats->points += shapes[i].points.size() / 2;
            if (i == 0 || shapes[i].stroke != shapes[i - 1].stroke || shapes[i].part != shapes[i - 1].part)
                ++stats->strokesDrawn;
        }
    }
    return shapes;
}

namespace {

/// Adds an edge's signed area to a coverage buffer whose running sum along
/// a row is how much of each pixel is inside.
void addEdge(std::vector<float>& cover, int stride, int width, int height, float x0, float y0, float x1, float y1)
{
    if (y0 == y1)
        return;
    float sign = 1.0f;
    if (y0 > y1)
    {
        std::swap(x0, x1);
        std::swap(y0, y1);
        sign = -1.0f;
    }
    if (y1 <= 0.0f || y0 >= height)
        return;
    const float slope = (x1 - x0) / (y1 - y0);
    float x = x0;
    if (y0 < 0.0f)
        x -= y0 * slope;
    const int first = static_cast<int>(std::max(0.0f, y0));
    const int last = std::min(height, static_cast<int>(std::ceil(y1)));
    for (int y = first; y < last; ++y)
    {
        const float dy = std::min(y + 1.0f, y1) - std::max(static_cast<float>(y), y0);
        const float next = x + slope * dy;
        const float d = dy * sign;
        float left = std::clamp(std::min(x, next), 0.0f, static_cast<float>(width));
        float right = std::clamp(std::max(x, next), 0.0f, static_cast<float>(width));
        x = next;
        float* row = cover.data() + static_cast<size_t>(y) * stride;
        const int from = static_cast<int>(left);
        const int to = static_cast<int>(std::ceil(right));
        if (to <= from + 1)
        {
            const float middle = 0.5f * (left + right) - from;
            row[from] += d * (1.0f - middle);
            row[from + 1] += d * middle;
            continue;
        }
        const float s = 1.0f / (right - left);
        const float x0f = left - from;
        const float a0 = 0.5f * s * (1.0f - x0f) * (1.0f - x0f);
        const float x1f = right - to + 1.0f;
        const float am = 0.5f * s * x1f * x1f;
        row[from] += d * a0;
        if (to == from + 2)
        {
            row[from + 1] += d * (1.0f - a0 - am);
        }
        else
        {
            const float a1 = s * (1.5f - x0f);
            row[from + 1] += d * (a1 - a0);
            for (int xi = from + 2; xi < to - 1; ++xi)
                row[xi] += d * s;
            const float a2 = a1 + (to - from - 3) * s;
            row[to - 1] += d * (1.0f - a2 - am);
        }
        row[to] += d * am;
    }
}

} // namespace

Picture rasterize(const std::vector<PaintedShape>& shapes, int width, int height, const Color* paper)
{
    Picture picture;
    picture.width = width;
    picture.height = height;
    picture.rgba.assign(static_cast<size_t>(width) * height * 4, 0);
    const size_t bands = static_cast<size_t>(std::min(height, 48));
    fla::parallelFor(bands, 1, [&](size_t fromBand, size_t toBand) {
        std::vector<float> cover;
        for (size_t band = fromBand; band < toBand; ++band)
        {
            const int top = static_cast<int>(band * height / bands);
            const int bottom = static_cast<int>((band + 1) * height / bands);
            // Premultiplied.
            std::vector<float> pixels(static_cast<size_t>(width) * (bottom - top) * 4, 0.0f);
            if (paper)
            {
                for (size_t i = 0; i < pixels.size(); i += 4)
                {
                    pixels[i] = paper->r;
                    pixels[i + 1] = paper->g;
                    pixels[i + 2] = paper->b;
                    pixels[i + 3] = 1.0f;
                }
            }
            for (const PaintedShape& shape : shapes)
            {
                if (!(shape.bottom > top) || !(shape.top < bottom) || !(shape.right > 0.0f) || !(shape.left < width))
                    continue;
                const int x0 = static_cast<int>(std::max(0.0f, std::floor(shape.left)));
                const int x1 = static_cast<int>(std::min(static_cast<float>(width), std::ceil(shape.right)));
                const int y0 = std::max(top, static_cast<int>(std::floor(std::max(shape.top, static_cast<float>(top)))));
                const int y1 = static_cast<int>(std::min(static_cast<float>(bottom), std::ceil(shape.bottom)));
                const int w = x1 - x0;
                const int h = y1 - y0;
                if (w <= 0 || h <= 0)
                    continue;
                const int stride = w + 2;
                cover.assign(static_cast<size_t>(stride) * h, 0.0f);
                uint32_t start = 0;
                for (const uint32_t end : shape.ends)
                {
                    for (uint32_t i = start; i < end; ++i)
                    {
                        const uint32_t j = i + 1 < end ? i + 1 : start;
                        addEdge(cover, stride, w, h, shape.points[i * 2] - x0, shape.points[i * 2 + 1] - y0,
                            shape.points[j * 2] - x0, shape.points[j * 2 + 1] - y0);
                    }
                    start = end;
                }
                for (int y = 0; y < h; ++y)
                {
                    float sum = 0.0f;
                    const float* row = cover.data() + static_cast<size_t>(y) * stride;
                    float* to = pixels.data() + (static_cast<size_t>(y0 - top + y) * width + x0) * 4;
                    for (int x = 0; x < w; ++x, to += 4)
                    {
                        sum += row[x];
                        const float alpha = std::min(1.0f, std::fabs(sum)) * shape.opacity;
                        if (alpha <= 0.002f)
                            continue;
                        to[0] += (shape.color.r - to[0]) * alpha;
                        to[1] += (shape.color.g - to[1]) * alpha;
                        to[2] += (shape.color.b - to[2]) * alpha;
                        to[3] += (1.0f - to[3]) * alpha;
                    }
                }
            }
            uint8_t* out = picture.rgba.data() + static_cast<size_t>(top) * width * 4;
            for (size_t i = 0; i < pixels.size(); i += 4)
            {
                const float alpha = pixels[i + 3];
                for (size_t k = 0; k < 3; ++k)
                    out[i + k] = static_cast<uint8_t>(
                        std::clamp(alpha > 0.0f ? pixels[i + k] / alpha : 0.0f, 0.0f, 1.0f) * 255.0f + 0.5f);
                out[i + 3] = static_cast<uint8_t>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
            }
        }
    });
    return picture;
}

int strokeAt(const Model& model, const std::vector<SurfaceStroke>& strokes, const Camera& camera, double x, double y,
    uint32_t* part, const RenderSettings& settings)
{
    // A small picture from the same eye, looking straight at the point, so
    // that only what is near it is worked out.
    const Lens lens(camera);
    const Vec3 ray = lens.ray(x, y);
    Camera close = camera;
    close.target = camera.eye + ray;
    close.width = close.height = 16;
    close.wholeWidth = close.wholeHeight = close.left = close.top = 0;
    close.fov = 2.0 * std::atan(close.height * 0.5 / (lens.focal * length(ray))) * 180.0 / kPi;
    const std::vector<PaintedShape> shapes = render(model, strokes, close, settings);
    for (size_t k = shapes.size(); k-- > 0;)
    {
        const PaintedShape& shape = shapes[k];
        const float middle = close.width * 0.5f;
        if (shape.left > middle || shape.right < middle || shape.top > middle || shape.bottom < middle)
            continue;
        PaintedShape solid = shape;
        solid.opacity = 1.0f;
        if (rasterize({solid}, close.width, close.height).rgba[(8 * 16 + 8) * 4 + 3] >= 128)
        {
            if (part)
                *part = shape.part;
            return static_cast<int>(shape.stroke);
        }
    }
    return -1;
}

Picture guidePicture(const Model& model, const Camera& camera, Guide look, const RenderSettings& air, double wire)
{
    Picture picture;
    picture.width = camera.width;
    picture.height = camera.height;
    std::vector<float> depths;
    const std::vector<uint32_t> faces = facesSeen(model, camera, depths);
    picture.rgba.assign(depths.size() * 4, 0);
    // Both looks as gpu_painter.wgsl.h has them.
    const Lens lens(camera);
    const Vec3 lamp = normalized({0.35, 0.6, 0.75});
    const Vec3 light = normalized({0.7, 0.8, 0.4});
    std::vector<std::vector<Vec3>> facing(look == Guide::Materials ? model.parts.size() : 0);
    fla::parallelFor(facing.size(), 1, [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i)
            model.facing(static_cast<uint32_t>(i), facing[i]);
    });
    fla::parallelRows(camera.height, camera.width, [&](int y) {
        for (int x = 0; x < camera.width; ++x)
        {
            const size_t i = static_cast<size_t>(y) * camera.width + x;
            if (!faces[i])
                continue;
            const uint32_t on = model.triangles[faces[i] - 1].part;
            if (air.leavesOut(on) || (air.nearerOn(on) > 0.0 && 1.0 / depths[i] > air.nearerOn(on)))
                continue;
            const uint32_t face = faces[i] - 1;
            // How much of an edge is on the pixel, as wireFragment() has it.
            double line = 0.0;
            if (wire > 0.0)
            {
                const Triangle& t = model.triangles[face];
                const Vec3 ab = model.positions[t.b] - model.positions[t.a];
                const Vec3 ac = model.positions[t.c] - model.positions[t.a];
                const Vec3 square = cross(ab, ac);
                const double whole = dot(square, square);
                const auto shares = [&](double px, double py, double (&to)[3]) {
                    const Vec3 ray = lens.ray(px, py);
                    const double fall = dot(ray, square);
                    const Vec3 at = lens.eye + ray * (fall != 0.0 ? dot(model.positions[t.a] - lens.eye, square) / fall : 0.0) - model.positions[t.a];
                    to[1] = dot(cross(at, ac), square) / whole;
                    to[2] = dot(cross(ab, at), square) / whole;
                    to[0] = 1.0 - to[1] - to[2];
                };
                double at[3];
                double right[3];
                double below[3];
                shares(x + 0.5, y + 0.5, at);
                shares(x + 1.5, y + 0.5, right);
                shares(x + 0.5, y + 1.5, below);
                for (int k = 0; k < 3; ++k)
                {
                    const double step = std::hypot(right[k] - at[k], below[k] - at[k]);
                    line = std::max(line, step > 0.0 ? std::clamp(wire * 0.5 + 0.5 - at[k] / step, 0.0, 1.0) : 0.0);
                }
                line *= kWireShade;
            }
            if (look == Guide::None && line <= 0.0)
                continue;
            Color color{0.80f, 0.78f, 0.75f};
            if (look == Guide::Materials)
            {
                const Triangle& t = model.triangles[face];
                const double depth = 1.0 / depths[i];
                double u = 0.0;
                double v = 0.0;
                sharesAt(model, face, lens.eye + lens.ray(x + 0.5, y + 0.5) * depth, u, v);
                const size_t corner = static_cast<size_t>(face - model.parts[t.part].firstTriangle) * 3;
                const std::vector<Vec3>& ways = facing[t.part];
                const Vec3 way = normalized(ways[corner] * (1.0 - u - v) + ways[corner + 1] * u + ways[corner + 2] * v);
                color = shade(model.colorAt(face, u, v, depth / lens.focal), 0.9 + 0.1 * dot(way, light));
                if (air.hazeHalf > 0.0)
                    color = blend(color, air.haze, 1.0 - std::pow(0.5, depth / air.hazeHalf));
            }
            else
            {
                color = shade(color, 0.35 + 0.6 * std::fabs(dot(lens.turned(model.normal(face)), lamp)));
            }
            color = blend(color, kWireColor, look == Guide::None ? 1.0 : line);
            picture.rgba[i * 4] = static_cast<uint8_t>(color.r * 255.0f + 0.5f);
            picture.rgba[i * 4 + 1] = static_cast<uint8_t>(color.g * 255.0f + 0.5f);
            picture.rgba[i * 4 + 2] = static_cast<uint8_t>(color.b * 255.0f + 0.5f);
            picture.rgba[i * 4 + 3] = look == Guide::None ? static_cast<uint8_t>(line * 255.0 + 0.5) : 255;
        }
    });
    return picture;
}

std::string toSvg(const std::vector<PaintedShape>& shapes, int width, int height)
{
    char text[160];
    std::snprintf(text, sizeof(text), "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%d\" height=\"%d\" viewBox=\"0 0 %d %d\">\n",
        width, height, width, height);
    std::string out = text;
    for (const PaintedShape& shape : shapes)
    {
        std::snprintf(text, sizeof(text), "<path fill=\"#%02x%02x%02x\" fill-opacity=\"%.3g\" d=\"",
            static_cast<int>(shape.color.r * 255.0f + 0.5f), static_cast<int>(shape.color.g * 255.0f + 0.5f),
            static_cast<int>(shape.color.b * 255.0f + 0.5f), shape.opacity);
        out += text;
        uint32_t start = 0;
        for (const uint32_t end : shape.ends)
        {
            for (uint32_t i = start; i < end; ++i)
            {
                std::snprintf(text, sizeof(text), "%c%.1f %.1f", i == start ? 'M' : 'L', shape.points[i * 2], shape.points[i * 2 + 1]);
                out += text;
            }
            out += 'Z';
            start = end;
        }
        out += "\"/>\n";
    }
    return out + "</svg>\n";
}

bool savePng(const Picture& picture, const std::string& path)
{
    const std::vector<uint8_t> bytes = png::encodeRgba(picture.width, picture.height, picture.rgba);
    std::ofstream out(std::filesystem::u8path(path), std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return !bytes.empty() && out.good();
}

} // namespace painted3d
