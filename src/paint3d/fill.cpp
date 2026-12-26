// Paint that is put on a model without a hand: more strokes like some there
// are, and those there are on an edited version of it.

#include "fill.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <unordered_map>

namespace painted3d {

namespace {

constexpr double kPi = 3.14159265358979323846;

/// Two ways across a surface that faces \a normal: level, and up it.
void levelOn(const Vec3& normal, Vec3& level, Vec3& up)
{
    level = cross(Vec3{0.0, 1.0, 0.0}, normal);
    // Over the ground, along x.
    if (length(level) < 0.05)
        level = Vec3{1.0, 0.0, 0.0} - normal * normal.x;
    level = normalized(level);
    up = cross(normal, level);
}

/// A symmetric matrix: xx, yy, zz, xy, xz, yz.
using Bend = std::array<double, 6>;

double across(const Bend& m, const Vec3& a, const Vec3& b)
{
    return a.x * (m[0] * b.x + m[3] * b.y + m[4] * b.z) + a.y * (m[3] * b.x + m[1] * b.y + m[5] * b.z)
        + a.z * (m[4] * b.x + m[5] * b.y + m[2] * b.z);
}

struct Spot
{
    int64_t x;
    int64_t y;
    int64_t z;
    bool operator==(const Spot&) const = default;
};
struct SpotHash
{
    size_t operator()(const Spot& s) const
    {
        return static_cast<size_t>(s.x * 73856093 ^ s.y * 19349663 ^ s.z * 83492791);
    }
};

Spot spotOf(const Vec3& p, double cell)
{
    return {static_cast<int64_t>(std::floor(p.x / cell)), static_cast<int64_t>(std::floor(p.y / cell)), static_cast<int64_t>(std::floor(p.z / cell))};
}

Vec3 turnedOnto(const Vec3& way, const Vec3& normal)
{
    return normalized(way - normal * dot(way, normal));
}

/// The way a dab lies, and the angle to lie that way.
Vec3 wayOf(const Model& model, const SurfaceDab& dab, const Vec3& normal)
{
    const Triangle& t = model.triangles[dab.triangle];
    const Vec3 edge = normalized(model.positions[t.b] - model.positions[t.a]);
    return edge * std::cos(dab.angle) + cross(normal, edge) * std::sin(dab.angle);
}

float angleOf(const Model& model, uint32_t triangle, const Vec3& normal, const Vec3& way)
{
    const Triangle& t = model.triangles[triangle];
    const Vec3 edge = normalized(model.positions[t.b] - model.positions[t.a]);
    return static_cast<float>(std::atan2(dot(way, cross(normal, edge)), dot(way, edge)));
}

/// A stroke as steps over any surface, from the middle of it: each step by
/// a frame that goes along with it and starts out along the curves there.
struct Pattern
{
    struct Step
    {
        double ahead = 0.0;
        double aside = 0.0;
        /// How the dab there lies, to the frame.
        double turn = 0.0;
        SurfaceDab dab;
    };
    std::vector<Step> after;
    std::vector<Step> before;
    Step middle;
    const SurfaceStroke* stroke = nullptr;
    /// How much room it takes along the curves and across.
    double along = 0.0;
    double over = 0.0;
};

Pattern patternOf(const Model& still, const std::vector<Vec3>& curves, uint32_t firstTriangle, const SurfaceStroke& stroke)
{
    Pattern pattern;
    pattern.stroke = &stroke;
    const std::vector<SurfaceDab>& dabs = stroke.dabs;
    const size_t middle = dabs.size() / 2;
    const auto lying = [&](const SurfaceDab& dab, const Vec3& frame, const Vec3& normal) {
        const Vec3 way = wayOf(still, dab, normal);
        return std::atan2(dot(way, cross(normal, frame)), dot(way, frame));
    };
    const auto placeOf = [&](const SurfaceDab& dab) {
        SurfaceDab flat = dab;
        flat.lift = 0.0f;
        return still.at(flat);
    };
    const Vec3 normal = still.normal(dabs[middle].triangle);
    const Vec3 frame = turnedOnto(curves[dabs[middle].triangle - firstTriangle], normal);
    pattern.middle.dab = dabs[middle];
    pattern.middle.turn = lying(dabs[middle], frame, normal);
    double low[2] = {0.0, 0.0};
    double high[2] = {0.0, 0.0};
    double wide = std::min(dabs[middle].width, dabs[middle].height);
    for (const int way : {1, -1})
    {
        Vec3 here = placeOf(dabs[middle]);
        Vec3 ahead = frame;
        double at[2] = {0.0, 0.0};
        for (size_t i = middle; way > 0 ? i + 1 < dabs.size() : i > 0;)
        {
            i = way > 0 ? i + 1 : i - 1;
            const Vec3 n = still.normal(dabs[i].triangle);
            const Vec3 next = placeOf(dabs[i]);
            // By the frame as it lies there.
            const Vec3 turned = turnedOnto(ahead, n);
            if (length(turned) < 0.5)
                break;
            ahead = turned;
            Pattern::Step step;
            const Vec3 by = next - here;
            const Vec3 aside = cross(n, ahead);
            step.ahead = dot(by, ahead);
            step.aside = dot(by, aside);
            step.turn = lying(dabs[i], ahead, n);
            step.dab = dabs[i];
            (way > 0 ? pattern.after : pattern.before).push_back(step);
            here = next;
            at[0] += step.ahead;
            at[1] += step.aside;
            for (int k = 0; k < 2; ++k)
            {
                low[k] = std::min(low[k], at[k]);
                high[k] = std::max(high[k], at[k]);
            }
            wide = std::max<double>(wide, std::min(dabs[i].width, dabs[i].height));
        }
    }
    pattern.along = high[0] - low[0] + wide;
    pattern.over = high[1] - low[1] + wide;
    return pattern;
}

} // namespace

Model asMade(const Model& model)
{
    Model still;
    still.positions = model.atRest().empty() ? model.positions : model.atRest();
    still.triangles = model.triangles;
    still.parts = model.parts;
    still.materials = model.materials;
    still.images = model.images;
    still.spots = model.spots;
    still.tints = model.tints;
    still.items = model.items;
    for (Item& item : still.items)
    {
        item.home = Placement();
        item.rig = nullptr;
    }
    still.prepare();
    return still;
}

std::vector<Vec3> curvesOf(const Model& still, uint32_t part)
{
    const Part& its = still.parts[part];
    const size_t count = its.triangleCount;
    std::vector<Vec3> corners;
    still.facing(part, corners);
    Bounds box;
    for (size_t i = 0; i < count; ++i)
        for (const uint32_t p : {still.triangles[its.firstTriangle + i].a, still.triangles[its.firstTriangle + i].b, still.triangles[its.firstTriangle + i].c})
            box.add(still.positions[p]);
    const double size = std::max(length(box.high - box.low), 1e-12);
    // How the surface bends on each triangle, by how its corners face.
    std::vector<Bend> bends(count, Bend{});
    std::vector<Vec3> normals(count);
    std::vector<double> areas(count, 0.0);
    std::vector<std::array<uint32_t, 3>> spots(count);
    std::unordered_map<Spot, uint32_t, SpotHash> numbers;
    for (size_t i = 0; i < count; ++i)
    {
        const Triangle& t = still.triangles[its.firstTriangle + i];
        const Vec3 p[3] = {still.positions[t.a], still.positions[t.b], still.positions[t.c]};
        const Vec3 whole = cross(p[1] - p[0], p[2] - p[0]);
        areas[i] = length(whole) * 0.5;
        for (int k = 0; k < 3; ++k)
            spots[i][static_cast<size_t>(k)] = numbers.try_emplace(spotOf(p[k] + Vec3{size, size, size} * 0.31, size * 1e-5), static_cast<uint32_t>(numbers.size())).first->second;
        if (!(areas[i] > 1e-14 * size * size))
            continue;
        normals[i] = normalized(whole);
        const Vec3 u = normalized(p[1] - p[0]);
        const Vec3 v = cross(normals[i], u);
        // The shape that turns each side into how much its ends differ, by
        // least squares.
        double m[3][3] = {};
        double r[3] = {};
        for (int k = 0; k < 3; ++k)
        {
            const Vec3 side = p[(k + 1) % 3] - p[k];
            const Vec3 turn = corners[i * 3 + static_cast<size_t>((k + 1) % 3)] - corners[i * 3 + static_cast<size_t>(k)];
            const double x = dot(side, u);
            const double y = dot(side, v);
            const double rows[2][3] = {{x, y, 0.0}, {0.0, x, y}};
            const double to[2] = {dot(turn, u), dot(turn, v)};
            for (int row = 0; row < 2; ++row)
                for (int a = 0; a < 3; ++a)
                {
                    r[a] += rows[row][a] * to[row];
                    for (int b = 0; b < 3; ++b)
                        m[a][b] += rows[row][a] * rows[row][b];
                }
        }
        const auto det = [](const double (&a)[3][3]) {
            return a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0])
                + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
        };
        const double all = det(m);
        if (!(std::fabs(all) > 1e-300))
            continue;
        double w[3];
        for (int k = 0; k < 3; ++k)
        {
            double other[3][3];
            for (int a = 0; a < 3; ++a)
                for (int b = 0; b < 3; ++b)
                    other[a][b] = b == k ? r[a] : m[a][b];
            w[k] = det(other) / all;
        }
        const auto put = [&](int at, double ua, double ub, double va, double vb) {
            bends[i][static_cast<size_t>(at)] = w[0] * ua * ub + w[1] * (ua * vb + va * ub) + w[2] * va * vb;
        };
        put(0, u.x, u.x, v.x, v.x);
        put(1, u.y, u.y, v.y, v.y);
        put(2, u.z, u.z, v.z, v.z);
        put(3, u.x, u.y, v.x, v.y);
        put(4, u.x, u.z, v.x, v.z);
        put(5, u.y, u.z, v.y, v.z);
    }
    // Evened out with what is round it: one triangle says little.
    for (int round = 0; round < 3; ++round)
    {
        std::vector<Bend> sums(numbers.size(), Bend{});
        std::vector<double> weights(numbers.size(), 0.0);
        for (size_t i = 0; i < count; ++i)
            for (const uint32_t spot : spots[i])
            {
                for (size_t k = 0; k < 6; ++k)
                    sums[spot][k] += bends[i][k] * areas[i];
                weights[spot] += areas[i];
            }
        for (size_t i = 0; i < count; ++i)
        {
            Bend mean{};
            double weight = 0.0;
            for (const uint32_t spot : spots[i])
            {
                for (size_t k = 0; k < 6; ++k)
                    mean[k] += sums[spot][k];
                weight += weights[spot];
            }
            for (size_t k = 0; k < 6 && weight > 0.0; ++k)
                bends[i][k] = mean[k] / weight;
        }
    }
    std::vector<Vec3> ways(count);
    for (size_t i = 0; i < count; ++i)
    {
        Vec3 level;
        Vec3 up;
        if (areas[i] > 1e-14 * size * size)
            levelOn(normals[i], level, up);
        else
            level = {1.0, 0.0, 0.0};
        ways[i] = level;
        if (up == Vec3())
            continue;
        const double a = across(bends[i], level, level);
        const double b = across(bends[i], level, up);
        const double c = across(bends[i], up, up);
        const double apart = std::hypot((a - c) * 0.5, b);
        const double strong = std::fabs((a + c) * 0.5) + apart;
        // Flat, or as round every way: nothing to follow.
        const double told = strong * size < 0.3 ? 0.0 : std::clamp((2.0 * apart / (strong + 0.3 / size) - 0.25) / 0.5, 0.0, 1.0);
        // Where it bends least. As lines and not as arrows, by twice the
        // angle.
        double most = std::atan2(b, (a - c) * 0.5);
        if ((a + c) * 0.5 >= 0.0)
            most += kPi;
        const double x = told * std::cos(most) + (1.0 - told) * 0.999;
        const double y = told * std::sin(most);
        const double angle = std::atan2(y, x) * 0.5;
        ways[i] = level * std::cos(angle) + up * std::sin(angle);
    }
    return ways;
}

std::vector<SurfaceStroke> filledLike(const Model& model, const std::vector<SurfaceStroke>& examples, uint32_t part, const FillOptions& options)
{
    std::vector<SurfaceStroke> made;
    if (part >= model.parts.size() || model.parts[part].triangleCount == 0)
        return made;
    const Model still = asMade(model);
    const Part& its = still.parts[part];
    const std::vector<Vec3> curves = curvesOf(still, part);
    const auto on = [&](const SurfaceDab& dab) { return dab.triangle >= its.firstTriangle && dab.triangle < its.firstTriangle + its.triangleCount; };
    std::vector<Pattern> patterns;
    double along = 0.0;
    double over = 0.0;
    for (const SurfaceStroke& stroke : examples)
        if (!stroke.dabs.empty() && std::all_of(stroke.dabs.begin(), stroke.dabs.end(), on))
        {
            patterns.push_back(patternOf(still, curves, its.firstTriangle, stroke));
            along = std::max(along, patterns.back().along);
            over = std::max(over, patterns.back().over);
        }
    std::vector<double> areas;
    double area = 0.0;
    for (uint32_t i = 0; i < its.triangleCount; ++i)
    {
        const Triangle& t = still.triangles[its.firstTriangle + i];
        area += length(cross(still.positions[t.b] - still.positions[t.a], still.positions[t.c] - still.positions[t.a])) * 0.5;
        areas.push_back(area);
    }
    if (patterns.empty() || !(area > 0.0) || !(along * over > 0.0))
        return made;

    // Thrown at random, and each let lie where none is too near: farther off
    // along a stroke than across it.
    const double near = 0.48 / std::sqrt(std::clamp(options.density, 0.05, 10.0));
    const double cell = std::max(along, over) * near;
    struct Placed
    {
        Vec3 at;
        Vec3 normal;
        Vec3 way;
        double along;
        double over;
    };
    std::vector<Placed> placed;
    std::unordered_map<Spot, std::vector<uint32_t>, SpotHash> cells;
    const auto free = [&](const Placed& one) {
        const Spot spot = spotOf(one.at, cell);
        for (int64_t x = -1; x <= 1; ++x)
            for (int64_t y = -1; y <= 1; ++y)
                for (int64_t z = -1; z <= 1; ++z)
                {
                    const auto found = cells.find({spot.x + x, spot.y + y, spot.z + z});
                    if (found == cells.end())
                        continue;
                    for (const uint32_t i : found->second)
                    {
                        const Placed& other = placed[i];
                        // The far side of something thin is another place.
                        if (dot(other.normal, one.normal) < 0.0)
                            continue;
                        const Vec3 by = other.at - one.at;
                        const double a = dot(by, one.way) / std::min(one.along, other.along);
                        const double b = dot(by, cross(one.normal, one.way)) / std::min(one.over, other.over);
                        const double c = dot(by, one.normal) / std::min(one.over, other.over);
                        if (a * a + b * b + c * c < near * near)
                            return false;
                    }
                }
        return true;
    };
    const auto put = [&](const Placed& one) {
        cells[spotOf(one.at, cell)].push_back(static_cast<uint32_t>(placed.size()));
        placed.push_back(one);
    };
    for (const Pattern& pattern : patterns)
    {
        const SurfaceDab& dab = pattern.middle.dab;
        const Vec3 normal = still.normal(dab.triangle);
        SurfaceDab flat = dab;
        flat.lift = 0.0f;
        put({still.at(flat), normal, turnedOnto(curves[dab.triangle - its.firstTriangle], normal), pattern.along, pattern.over});
    }

    std::mt19937 chance(options.seed);
    const auto random = [&] { return static_cast<double>(chance() >> 5) / 134217728.0; };
    const double room = 0.8 * along * over * near * near;
    const size_t tries = static_cast<size_t>(std::clamp(area / room * 12.0, 200.0, 400000.0));
    for (size_t n = 0; n < tries && made.size() < options.most; ++n)
    {
        const size_t which = std::min<size_t>(static_cast<size_t>(std::upper_bound(areas.begin(), areas.end(), random() * area) - areas.begin()), areas.size() - 1);
        const uint32_t triangle = its.firstTriangle + static_cast<uint32_t>(which);
        double u = random();
        double v = random();
        if (u + v > 1.0)
        {
            u = 1.0 - u;
            v = 1.0 - v;
        }
        const Triangle& t = still.triangles[triangle];
        const Vec3 at = still.positions[t.a] + (still.positions[t.b] - still.positions[t.a]) * u + (still.positions[t.c] - still.positions[t.a]) * v;
        const Vec3 normal = still.normal(triangle);
        const Vec3 way = turnedOnto(curves[which], normal);
        if (length(way) < 0.5)
            continue;
        const Pattern& pattern = patterns[std::min<size_t>(static_cast<size_t>(random() * static_cast<double>(patterns.size())), patterns.size() - 1)];
        const Placed one{at, normal, way, pattern.along, pattern.over};
        if (!free(one))
            continue;
        const double large = 0.88 + 0.24 * random();
        const auto dabAt = [&](const Pattern::Step& step, uint32_t on, double du, double dv, const Vec3& frame, const Vec3& facing) {
            SurfaceDab dab = step.dab;
            dab.triangle = on;
            dab.u = static_cast<float>(du);
            dab.v = static_cast<float>(dv);
            dab.width *= static_cast<float>(large);
            dab.height *= static_cast<float>(large);
            dab.lift *= static_cast<float>(large);
            dab.angle = angleOf(still, on, facing, frame * std::cos(step.turn) + cross(facing, frame) * std::sin(step.turn));
            return dab;
        };
        std::vector<SurfaceDab> dabs{dabAt(pattern.middle, triangle, u, v, way, normal)};
        for (const std::vector<Pattern::Step>* steps : {&pattern.before, &pattern.after})
        {
            if (steps == &pattern.after)
                std::reverse(dabs.begin(), dabs.end());
            Vec3 here = at;
            Vec3 facing = normal;
            Vec3 frame = way;
            for (const Pattern::Step& step : *steps)
            {
                const double far = std::hypot(step.ahead, step.aside) * large;
                const Vec3 to = here + (frame * step.ahead + cross(facing, frame) * step.aside) * large;
                const double slack = 0.3 * far + 0.35 * std::min(step.dab.width, step.dab.height);
                const Hit hit = still.nearest(to, slack, static_cast<int>(part));
                // Past the edge of it, or round a corner.
                if (!hit.found)
                    break;
                const Vec3 next = still.normal(hit.triangle);
                const Vec3 turned = turnedOnto(frame, next);
                if (dot(next, facing) < 0.3 || length(turned) < 0.5)
                    break;
                const Triangle& s = still.triangles[hit.triangle];
                here = still.positions[s.a] + (still.positions[s.b] - still.positions[s.a]) * hit.u + (still.positions[s.c] - still.positions[s.a]) * hit.v;
                facing = next;
                frame = turned;
                dabs.push_back(dabAt(step, hit.triangle, hit.u, hit.v, frame, facing));
            }
        }
        if (dabs.size() < 2 && !(pattern.after.empty() && pattern.before.empty()))
            continue;
        put(one);
        SurfaceStroke stroke = *pattern.stroke;
        stroke.part = part;
        stroke.seed = static_cast<uint32_t>(chance());
        stroke.dabs = SurfaceDabs(std::move(dabs));
        if (options.modelColor)
            stroke.color = still.colorAt(triangle, u, v, pattern.over / 8.0);
        else
        {
            // Never quite the same twice.
            const float by = static_cast<float>(0.95 + 0.1 * random());
            for (float* c : {&stroke.color.r, &stroke.color.g, &stroke.color.b})
                *c = std::clamp(*c * by, 0.0f, 1.0f);
        }
        made.push_back(std::move(stroke));
    }
    return made;
}

std::vector<SurfaceStroke> repainted(const Model& from, const Model& to, const std::vector<SurfaceStroke>& strokes, size_t* lost,
    std::vector<size_t>* of)
{
    const Model before = asMade(from);
    const Model after = asMade(to);
    const Bounds box = after.bounds();
    const double size = length(box.high - box.low);
    // Objects by their names, the first of a name for the first of it.
    std::vector<int> partOf(before.parts.size(), -1);
    std::vector<bool> taken(after.parts.size(), false);
    for (size_t p = 0; p < before.parts.size(); ++p)
        for (size_t q = 0; q < after.parts.size(); ++q)
            if (!taken[q] && after.parts[q].name == before.parts[p].name && after.parts[q].triangleCount > 0)
            {
                partOf[p] = static_cast<int>(q);
                taken[q] = true;
                break;
            }
    std::vector<uint32_t> partAt(after.triangles.size(), 0);
    for (size_t q = 0; q < after.parts.size(); ++q)
        for (uint32_t t = after.parts[q].firstTriangle; t < after.parts[q].firstTriangle + after.parts[q].triangleCount; ++t)
            partAt[t] = static_cast<uint32_t>(q);
    std::vector<SurfaceStroke> made;
    size_t gone = 0;
    for (size_t k = 0; k < strokes.size(); ++k)
    {
        const SurfaceStroke& stroke = strokes[k];
        if (stroke.hidden)
            continue;
        std::vector<SurfaceDab> dabs;
        for (const SurfaceDab& dab : stroke.dabs)
        {
            SurfaceDab flat = dab;
            flat.lift = 0.0f;
            const Vec3 at = before.at(flat);
            const Vec3 normal = before.normal(dab.triangle);
            const Vec3 way = wayOf(before, dab, normal);
            const uint32_t part = before.triangles[dab.triangle].part;
            const double reach = std::max(0.05 * size, 1.5 * std::max(dab.width, dab.height));
            const int wanted = part < partOf.size() ? partOf[part] : -1;
            const Hit hit = after.nearest(at, reach, wanted);
            if (!hit.found)
                continue;
            const Vec3 facing = after.normal(hit.triangle);
            Vec3 turned = turnedOnto(way, facing);
            if (length(turned) < 0.5)
                turned = turnedOnto(cross(normal, way), facing);
            SurfaceDab moved = dab;
            moved.triangle = hit.triangle;
            moved.u = static_cast<float>(hit.u);
            moved.v = static_cast<float>(hit.v);
            // Paint on one a hair apart stays as far off as it was, over
            // what is there now.
            moved.angle = angleOf(after, hit.triangle, facing, turned);
            dabs.push_back(moved);
        }
        if (dabs.empty() || (dabs.size() < 2 && stroke.dabs.size() > 1))
        {
            ++gone;
            continue;
        }
        if (of)
            of->push_back(k);
        made.push_back(stroke);
        made.back().part = partAt[dabs.front().triangle];
        made.back().dabs = SurfaceDabs(std::move(dabs));
    }
    if (lost)
        *lost = gone;
    return made;
}

} // namespace painted3d
