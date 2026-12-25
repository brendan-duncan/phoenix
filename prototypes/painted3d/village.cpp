#include "village.h"

#include "../../src/util/parallel.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <map>
#include <tuple>

namespace painted3d {

namespace {

constexpr double kPi = 3.14159265358979323846;

/// How wide the brush is in the painter's view, in pixels.
constexpr double kBrushPixels = 14.0;

/// The low sun, from over the fjord.
const Vec3 kSun = normalized({0.66, 0.50, 0.44});

class Random
{
public:
    explicit Random(uint64_t seed) : _state(seed * 0x9E3779B97F4A7C15ull + 0x1234567ull) {}
    double next()
    {
        _state ^= _state >> 12;
        _state ^= _state << 25;
        _state ^= _state >> 27;
        return static_cast<double>((_state * 0x2545F4914F6CDD1Dull) >> 11) / 9007199254740992.0;
    }
    double between(double a, double b) { return a + (b - a) * next(); }
    double about(double middle, double spread) { return middle * (1.0 + spread * (2.0 * next() - 1.0)); }
    uint32_t bits() { return static_cast<uint32_t>(next() * 4294967295.0); }

private:
    uint64_t _state;
};

enum class Along
{
    /// Down the slope of the surface, or level across it.
    Down,
    Across,
    /// The longest way over the surface.
    Longest,
    /// Whichever way.
    Any
};

/// One coat of paint on a material.
struct Coat
{
    double width = 0.4;
    double length = 1.5;
    /// How many times over the strokes cover the surface.
    double cover = 1.5;
    Along along = Along::Down;
    /// How far strokes turn from that way, in degrees.
    double sway = 6.0;
    /// How much the color varies in brightness and in hue.
    double tone = 0.1;
    double hue = 0.03;
    double brightness = 1.0;
    int bristles = 3;
    double overshoot = 0.12;
    double liftEnd = 0.0;
    double facing = 0.35;
    bool standing = false;
    double pressureEnd = 0.6;
    double grain = 0.4;
    float opacity = 1.0f;
    /// Laid in even rows, as boards and thatch are, rather than scattered.
    bool rows = false;
};

struct Recipe
{
    std::vector<Coat> coats;
    /// Its own light: the sun doesn't shade it.
    bool glows = false;
    /// The line drawn along its edges: 0 none, below 1 darker, above lighter.
    double edge = 0.0;
};

Coat coat(double width, double length, double cover, Along along, double sway, double tone)
{
    Coat c;
    c.width = width;
    c.length = length;
    c.cover = cover;
    c.along = along;
    c.sway = sway;
    c.tone = tone;
    return c;
}

std::map<std::string, Recipe> recipes()
{
    std::map<std::string, Recipe> all;
    const auto add = [&](const std::string& name, std::vector<Coat> coats, double edge = 0.0, bool glows = false) {
        all[name] = Recipe{std::move(coats), glows, edge};
    };

    // Ground: a broad base coat, broken color over it, then grass flicked up.
    Coat base = coat(1.5, 3.4, 3.0, Along::Any, 180, 0.07);
    base.bristles = 5;
    base.pressureEnd = 0.85;
    base.grain = 0.28;
    base.overshoot = 0.0;
    Coat broken = coat(0.75, 2.2, 0.75, Along::Any, 180, 0.17);
    broken.hue = 0.06;
    broken.bristles = 4;
    Coat blades = coat(0.11, 0.34, 0.055, Along::Any, 180, 0.24);
    blades.liftEnd = 0.42;
    blades.standing = true;
    blades.facing = 1.0;
    blades.brightness = 1.12;
    blades.hue = 0.07;
    blades.bristles = 0;
    blades.pressureEnd = 0.1;
    add("grass", {base, broken, blades});
    Coat dirt = coat(0.95, 2.4, 3.6, Along::Any, 180, 0.08);
    dirt.bristles = 5;
    dirt.overshoot = 0.0;
    Coat ruts = coat(0.26, 1.7, 0.5, Along::Any, 180, 0.17);
    add("dirt", {dirt, ruts});
    add("shore", {dirt, broken});
    Coat sea = coat(2.4, 10.0, 4.0, Along::Any, 0, 0.06);
    sea.grain = 0.22;
    sea.bristles = 6;
    sea.pressureEnd = 0.8;
    sea.overshoot = 0.0;
    Coat swell = coat(0.8, 5.5, 0.45, Along::Any, 0, 0.16);
    swell.hue = 0.05;
    Coat glint = coat(0.24, 2.6, 0.045, Along::Any, 0, 0.12);
    glint.brightness = 2.1;
    glint.bristles = 0;
    add("water", {sea, swell, glint});

    // Boards: a stroke to a board, and the dark gaps between.
    Coat boards = coat(0.36, 2.6, 1.7, Along::Down, 1.2, 0.17);
    boards.rows = true;
    boards.pressureEnd = 0.85;
    boards.bristles = 4;
    boards.overshoot = 0.05;
    // A broad coat first, so no bare wall shows between the boards.
    Coat under = coat(0.62, 2.2, 2.6, Along::Down, 2.0, 0.08);
    under.rows = true;
    under.pressureEnd = 0.95;
    under.brightness = 0.72;
    under.bristles = 0;
    under.overshoot = 0.05;
    Coat gaps = coat(0.045, 1.8, 0.10, Along::Down, 1.0, 0.1);
    gaps.brightness = 0.5;
    gaps.bristles = 0;
    gaps.rows = true;
    add("planks", {under, boards, gaps}, 0.55);
    add("planks_dark", {under, boards, gaps}, 0.55);

    // Thatch hangs past the eaves.
    Coat straw = coat(0.5, 1.8, 2.4, Along::Down, 7, 0.13);
    straw.rows = true;
    straw.bristles = 6;
    straw.overshoot = 0.25;
    Coat loose = coat(0.11, 1.2, 0.35, Along::Down, 11, 0.28);
    loose.overshoot = 0.4;
    loose.brightness = 1.12;
    loose.bristles = 0;
    loose.pressureEnd = 0.2;
    add("thatch", {straw, loose}, 0.0);
    Coat shingles = coat(0.42, 0.75, 2.2, Along::Down, 4, 0.2);
    shingles.rows = true;
    shingles.hue = 0.05;
    shingles.pressureEnd = 0.95;
    Coat butts = coat(0.06, 0.45, 0.09, Along::Across, 3, 0.1);
    butts.brightness = 0.5;
    butts.bristles = 0;
    add("shingle", {shingles, butts}, 0.7);

    Coat grain = coat(0.24, 1.7, 2.8, Along::Longest, 2, 0.14);
    grain.overshoot = 0.06;
    grain.pressureEnd = 0.85;
    add("beam", {grain}, 1.45);
    Coat bark = coat(0.3, 1.6, 3.0, Along::Longest, 4, 0.18);
    add("log", {bark});
    Coat stones = coat(0.42, 0.6, 2.4, Along::Across, 16, 0.22);
    stones.hue = 0.04;
    stones.pressureEnd = 0.8;
    Coat joints = coat(0.06, 0.4, 0.12, Along::Any, 180, 0.1);
    joints.brightness = 0.5;
    joints.bristles = 0;
    add("stone", {stones, joints});
    Coat facets = coat(0.5, 1.0, 2.5, Along::Down, 22, 0.14);
    facets.bristles = 5;
    add("rock", {facets}, 1.3);
    Coat plain = coat(0.24, 0.9, 2.4, Along::Down, 5, 0.13);
    plain.overshoot = 0.04;
    add("door", {plain}, 0.55);
    add("shield", {plain}, 0.55);
    Coat cloth = coat(0.36, 1.7, 2.3, Along::Down, 4, 0.1);
    cloth.bristles = 5;
    cloth.overshoot = 0.05;
    add("sail_red", {cloth});
    add("sail_cream", {cloth});
    Coat light = coat(0.2, 0.55, 2.5, Along::Down, 14, 0.14);
    light.overshoot = 0.02;
    add("glow", {light}, 0.0, true);
    Coat flame = coat(0.22, 0.8, 4.0, Along::Down, 14, 0.4);
    flame.liftEnd = 0.25;
    flame.hue = 0.12;
    flame.pressureEnd = 0.1;
    flame.overshoot = 0.3;
    flame.standing = true;
    flame.facing = 0.8;
    add("fire", {flame}, 0.0, true);

    // People, who are small: wool, leather, skin and hair.
    Coat wool = coat(0.13, 0.34, 3.4, Along::Down, 9, 0.12);
    wool.bristles = 4;
    wool.overshoot = 0.015;
    wool.pressureEnd = 0.85;
    Coat folds = coat(0.035, 0.26, 0.10, Along::Down, 8, 0.12);
    folds.brightness = 0.62;
    folds.bristles = 0;
    folds.overshoot = 0.0;
    for (const char* name : {"wool_blue", "wool_red", "wool_green", "wool_cream", "wool_brown", "wool_gold"})
        add(name, {wool, folds});
    Coat small = coat(0.10, 0.18, 3.6, Along::Down, 12, 0.08);
    small.overshoot = 0.0;
    small.bristles = 2;
    small.pressureEnd = 0.9;
    add("leather", {small});
    add("skin", {small});
    Coat locks = coat(0.07, 0.22, 4.0, Along::Down, 16, 0.2);
    locks.overshoot = 0.03;
    locks.pressureEnd = 0.4;
    for (const char* name : {"hair_red", "hair_fair", "hair_dark"})
        add(name, {locks});
    Coat dot = coat(0.03, 0.03, 2.0, Along::Down, 0, 0.05);
    dot.bristles = 0;
    dot.overshoot = 0.0;
    add("eye", {dot});

    // Needles and leaves stand past the shape under them.
    Coat boughs = coat(0.8, 1.5, 3.0, Along::Down, 14, 0.16);
    boughs.overshoot = 0.45;
    boughs.liftEnd = 0.22;
    boughs.standing = false;
    boughs.pressureEnd = 0.3;
    boughs.facing = 0.55;
    Coat needles = coat(0.22, 0.95, 0.6, Along::Down, 26, 0.32);
    needles.overshoot = 0.6;
    needles.liftEnd = 0.4;
    needles.brightness = 1.25;
    needles.hue = 0.06;
    needles.pressureEnd = 0.1;
    needles.bristles = 0;
    needles.facing = 0.7;
    add("pine", {boughs, needles});
    Coat leaves = coat(0.5, 0.75, 2.6, Along::Any, 180, 0.24);
    leaves.liftEnd = 0.25;
    leaves.overshoot = 0.3;
    leaves.hue = 0.1;
    leaves.facing = 0.7;
    add("leaf", {leaves});

    Coat slopes = coat(8.5, 24, 4.2, Along::Down, 24, 0.09);
    slopes.grain = 0.2;
    slopes.bristles = 6;
    slopes.overshoot = 3.0;
    slopes.facing = 0.5;
    Coat ridges = coat(2.6, 14, 0.5, Along::Down, 28, 0.2);
    ridges.overshoot = 2.0;
    add("mountain", {slopes, ridges});
    Coat heaven = coat(28, 100, 5.5, Along::Across, 7, 0.025);
    heaven.grain = 0.07;
    heaven.bristles = 6;
    heaven.hue = 0.01;
    heaven.pressureEnd = 0.9;
    heaven.facing = 0.8;
    heaven.overshoot = 0.0;
    Coat clouds = coat(8, 52, 0.2, Along::Across, 6, 0.03);
    clouds.grain = 0.08;
    clouds.bristles = 4;
    clouds.brightness = 1.16;
    clouds.pressureEnd = 0.2;
    clouds.facing = 0.8;
    clouds.opacity = 0.75f;
    clouds.overshoot = 0.0;
    add("sky", {heaven, clouds}, 0.0, true);
    return all;
}

/// Triangles of one object and one material, worked on together: a flat face
/// when they lie in a plane, or a whole rounded surface.
struct Surface
{
    std::vector<uint32_t> triangles;
    uint32_t material = 0;
    uint32_t part = 0;
    bool flat = false;
};

std::vector<Surface> surfacesOf(const Model& model, const std::map<std::string, Recipe>& book)
{
    std::vector<Surface> out;
    for (uint32_t p = 0; p < model.parts.size(); ++p)
    {
        const Part& part = model.parts[p];
        std::map<std::array<long long, 5>, size_t> known;
        for (uint32_t i = part.firstTriangle; i < part.firstTriangle + part.triangleCount; ++i)
        {
            const Triangle& t = model.triangles[i];
            const auto recipe = book.find(model.materials[t.material].name);
            const bool rows = recipe != book.end() && recipe->second.coats.front().rows;
            std::array<long long, 5> key{t.material, 0, 0, 0, 0};
            if (rows)
            {
                const Vec3 n = model.normal(i);
                key = {t.material, std::llround(n.x * 40), std::llround(n.y * 40), std::llround(n.z * 40),
                    std::llround(dot(n, model.positions[t.a]) * 20)};
            }
            const auto found = known.emplace(key, out.size());
            if (found.second)
            {
                out.emplace_back();
                out.back().material = t.material;
                out.back().part = p;
                out.back().flat = rows;
            }
            out[found.first->second].triangles.push_back(i);
        }
    }
    return out;
}

class Painter
{
public:
    Painter(const Model& model, const VillagePaint& settings)
        : _model(model)
        , _settings(settings)
        , _book(recipes())
        , _surfaces(surfacesOf(model, _book))
    {}

    std::vector<SurfaceStroke> all() const
    {
        // Each object's own coats go on in order, whole coat by whole coat,
        // so that detail is never under another face's base.
        std::vector<std::vector<SurfaceStroke>> done(_surfaces.size());
        fla::parallelFor(_surfaces.size(), 1, [&](size_t from, size_t to) {
            for (size_t i = from; i < to; ++i)
                done[i] = surface(_surfaces[i], i);
        });
        std::vector<std::vector<SurfaceStroke>> lines(_model.parts.size());
        fla::parallelFor(lines.size(), 1, [&](size_t from, size_t to) {
            for (size_t i = from; i < to; ++i)
                lines[i] = edges(static_cast<uint32_t>(i));
        });
        std::vector<SurfaceStroke> out;
        size_t next = 0;
        for (size_t p = 0; p < _model.parts.size(); ++p)
        {
            for (; next < _surfaces.size() && _surfaces[next].part == p; ++next)
                std::move(done[next].begin(), done[next].end(), std::back_inserter(out));
            std::move(lines[p].begin(), lines[p].end(), std::back_inserter(out));
        }
        return out;
    }

private:
    /// A gesture square to the surface at \a at, running \a way.
    void gesture(const Vec3& at, const Vec3& normal, const Vec3& way, double width, double length, const Coat& coat, uint32_t part,
        uint32_t material, const Color& color, Random& random, std::vector<SurfaceStroke>& out) const
    {
        Camera view;
        const double pixel = width / kBrushPixels;
        const double span = length / pixel;
        view.width = view.height = static_cast<int>(span + 80.0);
        const double away = std::max(2.5 * length, 2.0);
        view.eye = at + normal * away;
        view.target = at;
        view.up = way;
        view.fov = 2.0 * std::atan(view.height * 0.5 * pixel / away) * 180.0 / kPi;
        // Only what is close to the surface is in the way of the brush.
        view.nearest = away - std::max(0.5 * length, 0.25);

        std::vector<fla::BrushSample> pen;
        const double middle = view.height * 0.5;
        const double bow = random.between(-0.05, 0.05) * span;
        constexpr int kSamples = 9;
        for (int i = 0; i < kSamples; ++i)
        {
            const double t = static_cast<double>(i) / (kSamples - 1);
            fla::BrushSample sample;
            // The view's up is the way the stroke goes.
            sample.y = middle + (0.5 - t) * span;
            sample.x = middle + bow * std::sin(t * kPi) + random.between(-0.6, 0.6);
            const double press = t < 0.15 ? 0.75 + 0.25 * t / 0.15 : 1.0 + (coat.pressureEnd - 1.0) * (t - 0.15) / 0.85;
            sample.pressure = std::clamp(press + random.between(-0.05, 0.05), 0.05, 0.98);
            sample.time = i * 12.0;
            pen.push_back(sample);
        }
        fla::BrushSettings brush = fla::BrushSettings::inkDefaults();
        brush.size = kBrushPixels;
        brush.minSize = 8.0;
        brush.pressureCurve = 1.0;
        brush.smoothing = 30;
        brush.stabilizer = 0.0;
        brush.taperStart = brush.taperEnd = 0.0;
        PaintOptions options;
        options.part = static_cast<int>(part);
        // Strokes blend across the ground, but keep to one thing on a building.
        const std::string& name = _model.materials[material].name;
        if (name != "grass" && name != "dirt" && name != "shore")
            options.material = static_cast<int>(material);
        options.farthest = away + std::max(coat.rows ? 0.1 : 0.5 * length, 0.25);
        options.liftEnd = coat.liftEnd;
        options.overshoot = coat.overshoot;
        options.jump = std::max(width * 1.2, 0.15);
        for (SurfaceStroke& stroke : paint(_model, view, pen, brush, options))
        {
            // The brush only brushed past.
            if (stroke.dabs.size() < 3)
                continue;
            stroke.color = color;
            stroke.opacity = coat.opacity;
            stroke.bristles = coat.bristles;
            stroke.seed = random.bits();
            stroke.grain = static_cast<float>(coat.grain);
            stroke.haze = name == "sky" ? 0.0f : 1.0f;
            stroke.facing = static_cast<float>(coat.facing);
            stroke.standing = coat.standing;
            out.push_back(std::move(stroke));
        }
    }

    /// The color the painter mixes for a spot: the material's, in the sun or
    /// in the blue shade, varied from stroke to stroke.
    Color mixed(const Recipe& recipe, const Coat& coat, uint32_t material, const Vec3& at, const Vec3& normal, Random& random) const
    {
        const std::string& name = _model.materials[material].name;
        Color c = _model.materials[material].color;
        if (name == "sky")
        {
            const double high = std::clamp(at.y / 330.0, 0.0, 1.0);
            const double sunward = std::max(0.0, dot(normalized({at.x, 0.0, at.z}), normalized({kSun.x, 0.0, kSun.z})));
            const Color low{0.96f, 0.80f, 0.64f};
            const Color far{0.80f, 0.77f, 0.80f};
            const Color top{0.36f, 0.55f, 0.78f};
            const double t = std::pow(high, 0.6);
            const auto across = [&](float a, float b, float d) {
                const double horizon = b + (a - b) * std::pow(sunward, 2.0);
                return static_cast<float>(horizon + (d - horizon) * std::min(1.0, t * 1.15));
            };
            c = {across(low.r, far.r, top.r), across(low.g, far.g, top.g), across(low.b, far.b, top.b)};
            if (coat.brightness > 1.0)
                c = {static_cast<float>(c.r * 0.4 + 0.58), static_cast<float>(c.g * 0.4 + 0.52), static_cast<float>(c.b * 0.4 + 0.50)};
        }
        double r = c.r;
        double g = c.g;
        double b = c.b;
        if (name == "mountain" && at.y > 34.0 + 14.0 * random.next())
            r = 0.86, g = 0.88, b = 0.94;
        if (name == "grass")
        {
            // Dry patches and lush ones.
            const double dry = 0.5 + 0.5 * std::sin(at.x * 0.21 + 2.0 * std::sin(at.z * 0.13));
            r *= 0.82 + 0.45 * dry;
            g *= 0.94 + 0.12 * dry;
        }
        if (!recipe.glows)
        {
            double sun = std::max(0.0, dot(normal, kSun));
            if (sun > 0.0 && _model.raycast(at + normal * 0.06, kSun, 0.02, 90.0).found)
                sun = 0.0;
            const double sky = 0.55 + 0.45 * normal.y;
            r *= 0.50 * sky + 0.16 + 1.22 * sun;
            g *= 0.56 * sky + 0.16 + 0.98 * sun;
            b *= 0.80 * sky + 0.18 + 0.66 * sun;
            if (name == "water")
            {
                // The sky in it.
                r = r * 0.6 + 0.24;
                g = g * 0.6 + 0.24;
                b = b * 0.6 + 0.26;
            }
        }
        const double light = coat.brightness * (1.0 + coat.tone * (2.0 * random.next() - 1.0));
        const auto vary = [&](double value) {
            return static_cast<float>(std::clamp(value * light * (1.0 + coat.hue * (2.0 * random.next() - 1.0)), 0.0, 1.0));
        };
        Color out;
        out.r = vary(name == "sky" && coat.brightness > 1.0 ? r / coat.brightness : r);
        out.g = vary(name == "sky" && coat.brightness > 1.0 ? g / coat.brightness : g);
        out.b = vary(name == "sky" && coat.brightness > 1.0 ? b / coat.brightness : b);
        return out;
    }

    Vec3 wayAcross(Along along, const Vec3& normal, const Vec3& longest, double sway, Random& random) const
    {
        const Vec3 down{0.0, -1.0, 0.0};
        Vec3 way = down - normal * dot(down, normal);
        if (along == Along::Longest)
            way = longest - normal * dot(longest, normal);
        // On the level nothing is down: along the surface's length instead.
        if (length(way) < 0.08)
            way = longest - normal * dot(longest, normal);
        if (length(way) < 1e-4)
            way = cross(normal, std::fabs(normal.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 0, 1});
        way = normalized(way);
        if (along == Along::Across)
            way = cross(normal, way);
        const double turn = random.between(-sway, sway) * kPi / 180.0;
        return normalized(way * std::cos(turn) + cross(normal, way) * std::sin(turn));
    }

    /// The direction \a surface is longest in, near enough: its farthest pair
    /// of points from its middle.
    Vec3 longestWay(const Surface& surface) const
    {
        const Vec3 start = _model.positions[_model.triangles[surface.triangles.front()].a];
        const auto farthest = [&](const Vec3& from) {
            Vec3 best = from;
            for (const uint32_t i : surface.triangles)
                for (const uint32_t v : {_model.triangles[i].a, _model.triangles[i].b, _model.triangles[i].c})
                    if (length(_model.positions[v] - from) > length(best - from))
                        best = _model.positions[v];
            return best;
        };
        const Vec3 one = farthest(start);
        return normalized(farthest(one) - one);
    }

    /// Triangle \a index's own longest edge, for beams and logs of any lie.
    Vec3 longestEdge(uint32_t index) const
    {
        const Triangle& t = _model.triangles[index];
        Vec3 best;
        const uint32_t v[3] = {t.a, t.b, t.c};
        double most = 0.0;
        for (int k = 0; k < 3; ++k)
        {
            // Not the diagonal of a four-sided face, but the side by it.
            const Vec3 e = _model.positions[v[(k + 1) % 3]] - _model.positions[v[k]];
            const Vec3 f = _model.positions[v[(k + 2) % 3]] - _model.positions[v[(k + 1) % 3]];
            const double square = std::fabs(dot(normalized(e), normalized(f)));
            const double score = length(e) * (square < 0.25 ? 2.0 : 1.0);
            if (score > most)
            {
                most = score;
                best = e;
            }
        }
        // Either of the sides at that corner may be the long one.
        for (int k = 0; k < 3; ++k)
        {
            const Vec3 e = _model.positions[v[(k + 1) % 3]] - _model.positions[v[k]];
            const Vec3 f = _model.positions[v[(k + 2) % 3]] - _model.positions[v[(k + 1) % 3]];
            if (std::fabs(dot(normalized(e), normalized(f))) < 0.25)
                return length(e) > length(f) ? e : f;
        }
        return best;
    }

    std::vector<SurfaceStroke> surface(const Surface& surface, size_t index) const
    {
        std::vector<SurfaceStroke> out;
        const auto found = _book.find(_model.materials[surface.material].name);
        if (found == _book.end())
            return out;
        const Recipe& recipe = found->second;
        Random random(index + 11);
        for (const Coat& coat : recipe.coats)
        {
            if (surface.flat && coat.rows)
                rows(surface, recipe, coat, random, out);
            else
                scatter(surface, recipe, coat, random, out);
        }
        return out;
    }

    void rows(const Surface& surface, const Recipe& recipe, const Coat& coat, Random& random, std::vector<SurfaceStroke>& out) const
    {
        const Vec3 normal = _model.normal(surface.triangles.front());
        const Vec3 way = wayAcross(coat.along, normal, longestEdge(surface.triangles.front()), 0.0, random);
        const Vec3 side = cross(normal, way);
        const Vec3 origin = _model.positions[_model.triangles[surface.triangles.front()].a];
        double low[2] = {1e30, 1e30};
        double high[2] = {-1e30, -1e30};
        for (const uint32_t i : surface.triangles)
        {
            const Triangle& t = _model.triangles[i];
            for (const uint32_t v : {t.a, t.b, t.c})
            {
                const double at[2] = {dot(_model.positions[v] - origin, side), dot(_model.positions[v] - origin, way)};
                for (int k = 0; k < 2; ++k)
                {
                    low[k] = std::min(low[k], at[k]);
                    high[k] = std::max(high[k], at[k]);
                }
            }
        }
        // Thin edges of slabs take a thinner brush.
        const double width = std::min(coat.width, std::max(0.12, (high[0] - low[0]) * 0.9));
        const double cover = std::max(coat.cover * std::min(1.0, _settings.density), std::min(coat.cover, 1.15));
        const int count = std::max(1, static_cast<int>(std::ceil((high[0] - low[0]) * std::sqrt(cover) / width)));
        // The rows go down the slope one above the next, the lowest first, so
        // that each laps over the one below, as thatch and shingles do.
        const double step = coat.length / std::sqrt(cover);
        const int steps = std::max(1, static_cast<int>(std::ceil((high[1] - low[1]) / step)));
        for (int s = steps - 1; s >= 0; --s)
        {
            for (int k = 0; k < count; ++k)
            {
                const double u = low[0] + (high[0] - low[0]) * (k + 0.5 + random.between(-0.2, 0.2)) / count;
                double v = low[1] + (high[1] - low[1]) * (s + 0.5) / steps + random.between(-0.3, 0.3) * step;
                v = std::clamp(v, low[1], high[1]);
                const Vec3 at = origin + side * u + way * v;
                const Color color = mixed(recipe, coat, surface.material, at, normal, random);
                const double turn = random.between(-coat.sway, coat.sway) * kPi / 180.0;
                gesture(at, normal, way * std::cos(turn) + side * std::sin(turn), random.about(width, 0.15),
                    std::min(random.about(coat.length, 0.2), (high[1] - low[1]) * 1.1 + coat.overshoot), coat, surface.part, surface.material, color, random, out);
            }
        }
    }

    void scatter(const Surface& surface, const Recipe& recipe, const Coat& coat, Random& random, std::vector<SurfaceStroke>& out) const
    {
        const std::string& name = _model.materials[surface.material].name;
        std::vector<double> sums;
        double area = 0.0;
        for (const uint32_t i : surface.triangles)
        {
            const Triangle& t = _model.triangles[i];
            const Vec3 middle = (_model.positions[t.a] + _model.positions[t.b] + _model.positions[t.c]) * (1.0 / 3.0);
            double weight = 0.5 * length(cross(_model.positions[t.b] - _model.positions[t.a], _model.positions[t.c] - _model.positions[t.a]));
            if (coat.standing && name == "grass")
            {
                // Grass is only worth drawing blade by blade near the flight.
                const double away = std::hypot(middle.x, middle.z * 0.7);
                weight *= away < 22.0 ? 1.0 : away < 48.0 ? 0.35 : 0.0;
            }
            if (name == "sky" && coat.brightness > 1.0 && middle.y < 24.0)
                weight = 0.0;
            // The far water is seen from far off.
            if (name == "water" && coat.brightness > 1.0 && length(middle) > 110.0)
                weight = 0.0;
            area += weight;
            sums.push_back(area);
        }
        if (area <= 0.0)
            return;
        const double stroke = coat.width * coat.length * 0.8;
        // With fewer strokes, a coat that covers still has to, and one laid
        // with a broad brush takes few as it is.
        const double least = coat.cover < 1.0 ? 0.0 : std::min(coat.cover, coat.width > 2.0 ? coat.cover : 2.0);
        const double wanted = area * std::max(coat.cover * _settings.density, least) / stroke;
        const Vec3 longest = longestWay(surface);
        // Each face takes its share, and a covering coat puts one at least on
        // every face. Within a face the strokes are spread evenly, not left to
        // chance, which would leave bare patches.
        std::vector<std::pair<uint32_t, uint32_t>> places;
        double owed = random.next();
        for (size_t i = 0; i < surface.triangles.size(); ++i)
        {
            owed += (sums[i] - (i ? sums[i - 1] : 0.0)) / area * wanted;
            size_t here = static_cast<size_t>(owed);
            owed -= static_cast<double>(here);
            if (coat.cover >= 1.0)
                here = std::max<size_t>(here, 1);
            for (size_t k = 0; k < here; ++k)
                places.emplace_back(surface.triangles[i], static_cast<uint32_t>(k));
        }
        // In no order, so no face's strokes all lie over the next one's.
        for (size_t i = places.size(); i > 1; --i)
            std::swap(places[i - 1], places[std::min(i - 1, static_cast<size_t>(random.next() * i))]);
        for (const auto& [triangle, k] : places)
        {
            const Triangle& t = _model.triangles[triangle];
            double u = std::fmod(0.5 + triangle * 0.618 + k * 0.7548776662 + random.between(0.0, 0.08), 1.0);
            double v = std::fmod(0.5 + triangle * 0.414 + k * 0.5698402910 + random.between(0.0, 0.08), 1.0);
            if (u + v > 1.0)
            {
                u = 1.0 - u;
                v = 1.0 - v;
            }
            const Vec3 ab = _model.positions[t.b] - _model.positions[t.a];
            const Vec3 ac = _model.positions[t.c] - _model.positions[t.a];
            const Vec3 at = _model.positions[t.a] + ab * u + ac * v;
            const Vec3 normal = _model.normal(triangle);
            Vec3 way = wayAcross(coat.along, normal, coat.along == Along::Longest ? longestEdge(triangle) : longest, coat.sway, random);
            double width = random.about(coat.width, 0.25);
            double run = random.about(coat.length, 0.3);
            if (name == "water")
                // Along the shore, as the swell lies.
                way = normalized(Vec3{0.22 + random.between(-0.12, 0.12), 0.0, 1.0});
            if (name == "dirt" && !coat.standing)
                way = normalized(Vec3{random.between(-0.5, 0.5), 0.0, 1.0});
            // Small faces take a smaller brush.
            const double size = std::sqrt(length(cross(ab, ac)));
            if (coat.along != Along::Any && name != "sky" && name != "mountain")
            {
                width = std::min(width, std::max(0.10, size * 0.85));
                run = std::min(run, std::max(size * 2.2, width * 2.0));
            }
            const Color color = mixed(recipe, coat, surface.material, at, normal, random);
            if (coat.standing)
            {
                // A flick: hardly any way along the ground, and up.
                Coat blade = coat;
                blade.liftEnd = random.about(coat.liftEnd, 0.5);
                gesture(at, normal, way, width, random.about(coat.length, 0.6), blade, surface.part, surface.material, color, random, out);
                continue;
            }
            gesture(at, normal, way, width, run, coat, surface.part, surface.material, color, random, out);
        }
    }

    /// The lines along an object's sharp edges, that keep it readable.
    std::vector<SurfaceStroke> edges(uint32_t p) const
    {
        std::vector<SurfaceStroke> out;
        const Part& part = _model.parts[p];
        struct Side
        {
            Vec3 a;
            Vec3 b;
            std::vector<uint32_t> faces;
        };
        using Place = std::tuple<long long, long long, long long>;
        const auto place = [](const Vec3& v) {
            return Place(std::llround(v.x * 500), std::llround(v.y * 500), std::llround(v.z * 500));
        };
        std::map<std::pair<Place, Place>, Side> sides;
        for (uint32_t i = part.firstTriangle; i < part.firstTriangle + part.triangleCount; ++i)
        {
            const Triangle& t = _model.triangles[i];
            const auto recipe = _book.find(_model.materials[t.material].name);
            if (recipe == _book.end() || recipe->second.edge <= 0.0)
                continue;
            const uint32_t v[3] = {t.a, t.b, t.c};
            for (int k = 0; k < 3; ++k)
            {
                Vec3 a = _model.positions[v[k]];
                Vec3 b = _model.positions[v[(k + 1) % 3]];
                if (place(b) < place(a))
                    std::swap(a, b);
                Side& side = sides[{place(a), place(b)}];
                side.a = a;
                side.b = b;
                side.faces.push_back(i);
            }
        }
        Random random(p + 90001);
        for (const auto& entry : sides)
        {
            const Side& side = entry.second;
            const double run = length(side.b - side.a);
            if (side.faces.size() != 2 || run < 0.7 || random.next() > 0.85 * std::min(1.0, _settings.density + 0.2))
                continue;
            const Vec3 one = _model.normal(side.faces[0]);
            const Vec3 two = _model.normal(side.faces[1]);
            if (dot(one, two) > 0.75 || length(one + two) < 0.3)
                continue;
            const uint32_t material = _model.triangles[side.faces[0]].material;
            const Recipe& recipe = _book.at(_model.materials[material].name);
            Coat line = coat(0.075, run, 1.0, Along::Longest, 0.0, 0.12);
            line.brightness = recipe.edge;
            line.bristles = 0;
            line.overshoot = 0.08;
            line.facing = 0.7;
            const Vec3 normal = normalized(one + two);
            const Vec3 at = mix(side.a, side.b, 0.5);
            const Color color = mixed(recipe, line, material, at, dot(one, kSun) > dot(two, kSun) ? one : two, random);
            // Long edges in several strokes, as a hand draws them.
            const int pieces = std::max(1, static_cast<int>(std::ceil(run / 2.6)));
            for (int k = 0; k < pieces; ++k)
                gesture(mix(side.a, side.b, (k + 0.5) / pieces), normal, normalized(side.b - side.a), random.about(line.width, 0.3),
                    run / pieces * 1.08, line, p, material, color, random, out);
        }
        return out;
    }

    const Model& _model;
    const VillagePaint _settings;
    const std::map<std::string, Recipe> _book;
    const std::vector<Surface> _surfaces;
};

} // namespace

std::vector<SurfaceStroke> paintVillage(const Model& model, const VillagePaint& settings)
{
    return Painter(model, settings).all();
}

std::vector<CameraKey> villageFlight()
{
    return {
        {0.0, {92, 24, 58}, {8, 3, -4}, 0, 46},
        {3.0, {62, 9.5, 31}, {20, 4, 4}, -3, 48},
        {5.2, {45.5, 4.2, 5.4}, {12, 2.6, 4}, -2, 52},
        {7.4, {24, 3.0, 5.0}, {0, 2.2, 1.5}, 0, 54},
        {9.4, {6.5, 2.7, 7.5}, {-1.0, 2.4, -14}, 3, 56},
        {11.6, {-0.8, 2.6, -8}, {0.0, 3.6, -38}, 0, 54},
        {13.4, {0.5, 4.6, -19}, {0.5, 5.2, -46}, 0, 52},
        {15.4, {-10, 17, -16}, {8, 3.5, -34}, -3, 52},
        {18.0, {-36, 27, 24}, {10, 1, -4}, 0, 50},
    };
}

double villageFlightLength()
{
    return villageFlight().back().time;
}

RenderSettings villageAir()
{
    RenderSettings settings;
    settings.haze = {0.80f, 0.77f, 0.80f};
    settings.hazeHalf = 300.0;
    return settings;
}

} // namespace painted3d
