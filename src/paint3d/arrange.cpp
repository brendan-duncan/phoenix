#include "arrange.h"

#include "fill.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace painted3d {

namespace {

constexpr double kPi = 3.14159265358979323846;

/// Puts a shape together out of flat and round pieces. Points are shared
/// only inside a piece, so that light rounds it off but not its edges.
class Shaper
{
public:
    /// A sheet of \a across by \a down fields, each point given by \a at.
    template <typename At>
    void sheet(int across, int down, const At& at)
    {
        const uint32_t base = static_cast<uint32_t>(_model.positions.size());
        for (int y = 0; y <= down; ++y)
            for (int x = 0; x <= across; ++x)
                _model.positions.push_back(at(static_cast<double>(x) / across, static_cast<double>(y) / down));
        const uint32_t row = static_cast<uint32_t>(across) + 1;
        for (uint32_t y = 0; y < static_cast<uint32_t>(down); ++y)
            for (uint32_t x = 0; x < static_cast<uint32_t>(across); ++x)
            {
                const uint32_t a = base + y * row + x;
                triangle(a, a + 1, a + row + 1);
                triangle(a, a + row + 1, a + row);
            }
    }
    /// A flat field with corners \a a, \a b, \a c, \a d, seen where they go
    /// round against the clock.
    void field(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, int across, int down)
    {
        sheet(across, down, [&](double u, double v) { return mix(mix(a, b, u), mix(d, c, u), v); });
    }
    void corner(const Vec3& a, const Vec3& b, const Vec3& c)
    {
        const uint32_t base = static_cast<uint32_t>(_model.positions.size());
        for (const Vec3& p : {a, b, c})
            _model.positions.push_back(p);
        triangle(base, base + 1, base + 2);
    }
    /// A round lid at a height, facing up or down.
    void disc(double radius, double height, bool up, int around)
    {
        sheet(around, 4, [&](double u, double v) {
            const double angle = (up ? u : -u) * 2.0 * kPi;
            const double r = radius * (1.0 - v);
            return Vec3{r * std::sin(angle), height, r * std::cos(angle)};
        });
    }
    Model take(const char* name)
    {
        // As floats, which is what a document keeps.
        for (Vec3& p : _model.positions)
            p = {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
        _model.materials.push_back({name, {0.78f, 0.76f, 0.72f}});
        Part part;
        part.name = name;
        part.triangleCount = static_cast<uint32_t>(_model.triangles.size());
        _model.parts.push_back(std::move(part));
        Item item;
        item.name = name;
        item.partCount = 1;
        item.positionCount = static_cast<uint32_t>(_model.positions.size());
        _model.items.push_back(std::move(item));
        _model.prepare();
        return std::move(_model);
    }

private:
    void triangle(uint32_t a, uint32_t b, uint32_t c)
    {
        // Those drawn together at a pole are left out.
        const Vec3& p = _model.positions[a];
        if (length(cross(_model.positions[b] - p, _model.positions[c] - p)) > 1e-12)
            _model.triangles.push_back({a, b, c, 0, 0});
    }
    Model _model;
};

} // namespace

const char* shapeName(Shape shape)
{
    static const char* const names[kShapes] = {"Plane", "Box", "Ramp", "Sphere", "Dome", "Cylinder", "Cone", "Pyramid", "Ring", "Sky"};
    return names[static_cast<int>(shape)];
}

Model shapeModel(Shape shape, double size)
{
    constexpr int kAround = 48;
    const double r = size * 0.5;
    Shaper shaper;
    // Corners by which side they are on: x, foot or top, z.
    const auto at = [&](double x, double y, double z) { return Vec3{x * r, y * size, z * r}; };
    const auto ball = [&](double from, double to, double middle, int down, bool inside) {
        shaper.sheet(kAround, down, [&](double u, double v) {
            const double angle = (inside ? -u : u) * 2.0 * kPi;
            const double rise = (from + (to - from) * v) * kPi;
            return Vec3{r * std::cos(rise) * std::sin(angle), middle + r * std::sin(rise), r * std::cos(rise) * std::cos(angle)};
        });
    };
    switch (shape)
    {
    case Shape::Plane:
        shaper.field(at(-1, 0, 1), at(1, 0, 1), at(1, 0, -1), at(-1, 0, -1), 16, 16);
        break;
    case Shape::Box:
        shaper.field(at(-1, 0, 1), at(1, 0, 1), at(1, 1, 1), at(-1, 1, 1), 4, 4);
        shaper.field(at(1, 0, 1), at(1, 0, -1), at(1, 1, -1), at(1, 1, 1), 4, 4);
        shaper.field(at(1, 0, -1), at(-1, 0, -1), at(-1, 1, -1), at(1, 1, -1), 4, 4);
        shaper.field(at(-1, 0, -1), at(-1, 0, 1), at(-1, 1, 1), at(-1, 1, -1), 4, 4);
        shaper.field(at(-1, 1, 1), at(1, 1, 1), at(1, 1, -1), at(-1, 1, -1), 4, 4);
        shaper.field(at(-1, 0, -1), at(1, 0, -1), at(1, 0, 1), at(-1, 0, 1), 4, 4);
        break;
    case Shape::Ramp:
        // Up toward the back, half as high as it is wide.
        shaper.field(at(-1, 0, 1), at(1, 0, 1), at(1, 0.5, -1), at(-1, 0.5, -1), 4, 4);
        shaper.field(at(1, 0, -1), at(-1, 0, -1), at(-1, 0.5, -1), at(1, 0.5, -1), 4, 2);
        shaper.field(at(-1, 0, -1), at(1, 0, -1), at(1, 0, 1), at(-1, 0, 1), 4, 4);
        shaper.corner(at(1, 0, 1), at(1, 0, -1), at(1, 0.5, -1));
        shaper.corner(at(-1, 0, -1), at(-1, 0, 1), at(-1, 0.5, -1));
        break;
    case Shape::Sphere:
        ball(-0.5, 0.5, r, 24, false);
        break;
    case Shape::Dome:
        ball(0.0, 0.5, 0.0, 12, false);
        shaper.disc(r, 0.0, false, kAround);
        break;
    case Shape::Cylinder:
    case Shape::Cone:
        shaper.sheet(kAround, 8, [&](double u, double v) {
            const double angle = u * 2.0 * kPi;
            const double wide = shape == Shape::Cone ? r * (1.0 - v) : r;
            return Vec3{wide * std::sin(angle), v * size, wide * std::cos(angle)};
        });
        shaper.disc(r, 0.0, false, kAround);
        if (shape == Shape::Cylinder)
            shaper.disc(r, size, true, kAround);
        break;
    case Shape::Pyramid:
        shaper.corner(at(-1, 0, 1), at(1, 0, 1), at(0, 1, 0));
        shaper.corner(at(1, 0, 1), at(1, 0, -1), at(0, 1, 0));
        shaper.corner(at(1, 0, -1), at(-1, 0, -1), at(0, 1, 0));
        shaper.corner(at(-1, 0, -1), at(-1, 0, 1), at(0, 1, 0));
        shaper.field(at(-1, 0, -1), at(1, 0, -1), at(1, 0, 1), at(-1, 0, 1), 4, 4);
        break;
    case Shape::Ring:
    {
        // Lying flat, a fifth as thick as it is wide.
        const double thick = size * 0.1;
        shaper.sheet(kAround, 16, [&](double u, double v) {
            const double angle = u * 2.0 * kPi;
            const double round = v * 2.0 * kPi;
            const double out = r - thick + thick * std::cos(round);
            return Vec3{out * std::sin(angle), thick + thick * std::sin(round), out * std::cos(angle)};
        });
        break;
    }
    case Shape::Sky:
        // A little under the ground as well, so that no gap shows there.
        ball(-0.1, 0.5, 0.0, 18, true);
        break;
    }
    return shaper.take(shapeName(shape));
}

Matrix turned(const Placement& p)
{
    const auto about = [](double degrees, int axis) {
        double turn[4] = {0.0, 0.0, 0.0, std::cos(degrees * kPi / 360.0)};
        turn[axis] = std::sin(degrees * kPi / 360.0);
        return Matrix::of({}, turn, {1.0, 1.0, 1.0});
    };
    return about(p.turn, 1) * about(p.tilt, 0) * about(p.lean, 2);
}

Matrix placed(const Placement& p)
{
    const double none[4] = {0.0, 0.0, 0.0, 1.0};
    return Matrix::of(p.at, none, {1.0, 1.0, 1.0}) * turned(p) * Matrix::of({}, none, p.stretch * p.scale);
}

Placement rotated(const Placement& p, const Vec3& pivot, const Vec3& axis, double degrees)
{
    const double half = degrees * kPi / 360.0;
    const double turn[4] = {axis.x * std::sin(half), axis.y * std::sin(half), axis.z * std::sin(half), std::cos(half)};
    const Matrix by = Matrix::of({}, turn, {1.0, 1.0, 1.0});
    Placement out = p;
    out.at = pivot + by.map(p.at - pivot);
    const double none = 1e-12;
    if (std::fabs(axis.x) < none && std::fabs(axis.z) < none)
    {
        // About the upright, which is the turn itself: nothing to round off.
        out.turn += axis.y < 0.0 ? -degrees : degrees;
        return out;
    }
    const Matrix now = by * turned(p);
    // Taken apart again into a turn, a tilt and a lean.
    const double sine = std::clamp(-now.m[9], -1.0, 1.0);
    out.tilt = std::asin(sine) * 180.0 / kPi;
    if (std::fabs(sine) < 1.0 - 1e-9)
    {
        out.turn = std::atan2(now.m[8], now.m[10]) * 180.0 / kPi;
        out.lean = std::atan2(now.m[1], now.m[5]) * 180.0 / kPi;
    }
    else
    {
        // Straight up or down, where a turn and a lean are the same.
        out.lean = 0.0;
        out.turn = std::atan2(-now.m[2], now.m[0]) * 180.0 / kPi;
    }
    // No long way round, for what is tweened from there.
    out.turn += 360.0 * std::round((p.turn - out.turn) / 360.0);
    out.lean += 360.0 * std::round((p.lean - out.lean) / 360.0);
    // A number that isn't quite whole for no reason but the sums.
    for (double* const v : {&out.turn, &out.tilt, &out.lean})
        *v = std::round(*v * 1e7) / 1e7;
    return out;
}

Placement resized(const Placement& p, const Vec3& pivot, double factor)
{
    Placement out = p;
    out.at = pivot + (p.at - pivot) * factor;
    out.scale = p.scale * factor;
    return out;
}

int64_t Gone::after(const std::vector<Range>& ranges, uint32_t was)
{
    // The first that begins past it, and all those before are out.
    int64_t is = was;
    for (const Range& range : ranges)
    {
        if (was < range.first)
            break;
        if (was - range.first < range.count)
            return -1;
        is -= range.count;
    }
    return is;
}

uint32_t Gone::before(const std::vector<Range>& ranges, uint32_t is)
{
    for (const Range& range : ranges)
    {
        if (is < range.first)
            break;
        is += range.count;
    }
    return is;
}

bool alike(const Model& model, size_t one, size_t other)
{
    const Item& a = model.items[one];
    const Item& b = model.items[other];
    if (one == other || (a.like >= 0 ? static_cast<size_t>(a.like) : one) == (b.like >= 0 ? static_cast<size_t>(b.like) : other))
        return true;
    if (!present(a) || a.partCount != b.partCount || a.positionCount != b.positionCount || a.unit != b.unit || !a.rig != !b.rig)
        return false;
    Bounds box;
    for (uint32_t i = 0; i < a.positionCount; ++i)
        box.add(model.atRest()[a.firstPosition + i]);
    const double near = 1e-5 * length(box.high - box.low);
    for (uint32_t i = 0; i < a.positionCount; ++i)
        if (length(model.atRest()[a.firstPosition + i] - model.atRest()[b.firstPosition + i]) > near)
            return false;
    for (uint32_t p = 0; p < a.partCount; ++p)
    {
        const Part& from = model.parts[a.firstPart + p];
        const Part& to = model.parts[b.firstPart + p];
        if (from.triangleCount != to.triangleCount)
            return false;
        for (uint32_t k = 0; k < from.triangleCount; ++k)
        {
            const Triangle& s = model.triangles[from.firstTriangle + k];
            const Triangle& t = model.triangles[to.firstTriangle + k];
            const uint32_t on = b.firstPosition - a.firstPosition;
            const Material& m = model.materials[s.material];
            const Material& n = model.materials[t.material];
            if (s.a + on != t.a || s.b + on != t.b || s.c + on != t.c || m.name != n.name || m.color.r != n.color.r || m.color.g != n.color.g
                || m.color.b != n.color.b || (m.image < 0) != (n.image < 0))
                return false;
        }
    }
    if (!a.rig || a.rig == b.rig)
        return true;
    return a.rig->points == b.rig->points && a.rig->nodes.size() == b.rig->nodes.size() && a.rig->joints == b.rig->joints
        && std::equal(a.rig->clips.begin(), a.rig->clips.end(), b.rig->clips.begin(), b.rig->clips.end(),
            [](const Rig::Clip& x, const Rig::Clip& y) { return x.name == y.name && x.length == y.length && x.tracks.size() == y.tracks.size(); });
}

namespace {

/// Puts a model together from what another has.
struct Copying
{
    const Model& model;
    Model& all;

    /// A point and all there is on it.
    void point(uint32_t from, const Vec3& at)
    {
        all.positions.push_back(at);
        if (!model.spots.empty())
            all.spots.insert(all.spots.end(), {model.spots[from * size_t(2)], model.spots[from * size_t(2) + 1]});
        if (!model.tints.empty())
            all.tints.push_back(model.tints[from]);
    }

    template <typename Number>
    void object(const Part& from, const Number& number)
    {
        const uint32_t part = static_cast<uint32_t>(all.parts.size());
        all.parts.push_back({from.name, static_cast<uint32_t>(all.triangles.size()), from.triangleCount, {}, {}, {}});
        for (uint32_t t = from.firstTriangle; t < from.firstTriangle + from.triangleCount; ++t)
        {
            const Triangle& one = model.triangles[t];
            all.triangles.push_back({number(one.a), number(one.b), number(one.c), one.material, part});
        }
    }

    /// All that \a from has, as \a item.
    void whole(const Item& from, Item item)
    {
        const uint32_t first = static_cast<uint32_t>(all.positions.size());
        item.firstPart = static_cast<uint32_t>(all.parts.size());
        item.partCount = from.partCount;
        item.firstPosition = first;
        item.positionCount = from.positionCount;
        for (uint32_t i = 0; i < from.positionCount; ++i)
            point(from.firstPosition + i, model.atRest()[from.firstPosition + i]);
        for (uint32_t p = 0; p < from.partCount; ++p)
            object(model.parts[from.firstPart + p], [&](uint32_t corner) { return corner - from.firstPosition + first; });
        all.items.push_back(std::move(item));
    }

    void finish()
    {
        // Only the materials and pictures something still has.
        constexpr uint32_t kUnused = UINT32_MAX;
        std::vector<uint32_t> material(model.materials.size(), kUnused);
        std::vector<int32_t> image(model.images.size(), -1);
        for (const Triangle& t : all.triangles)
            material[t.material] = 0;
        for (size_t m = 0; m < material.size(); ++m)
        {
            if (material[m] == kUnused)
                continue;
            material[m] = static_cast<uint32_t>(all.materials.size());
            Material kept = model.materials[m];
            if (kept.image >= 0)
            {
                int32_t& at = image[static_cast<size_t>(kept.image)];
                if (at < 0)
                {
                    at = static_cast<int32_t>(all.images.size());
                    all.images.push_back(model.images[static_cast<size_t>(kept.image)]);
                }
                kept.image = at;
            }
            all.materials.push_back(std::move(kept));
        }
        for (Triangle& t : all.triangles)
            t.material = material[t.material];
        all.prepare();
    }
};

uint32_t firstTriangleOf(const Model& model, const Item& item)
{
    return present(item) ? model.parts[item.firstPart].firstTriangle : 0;
}

/// An item by itself, as it was made.
Model alone(const Model& model, size_t item)
{
    Model one;
    Copying copying{model, one};
    Item its = model.items[item];
    its.like = -1;
    copying.whole(model.items[item], std::move(its));
    copying.finish();
    return one;
}

} // namespace

Arranged arranged(const Model& model, const std::vector<SurfaceStroke>& strokes, const std::vector<NewItem>& made,
    const std::vector<size_t>& removed, const std::vector<size_t>& apart,
    int64_t with)
{
    Arranged out;
    Model& all = out.model;
    const std::vector<Vec3>& rest = model.atRest();
    const auto takesOut = [&](size_t item) { return std::find(removed.begin(), removed.end(), item) != removed.end(); };
    // Whose paint each has now: its own number when it has its own.
    std::vector<size_t> like(model.items.size());
    // Which of those sharing the paint of one that goes its own way has it
    // from now on.
    std::vector<int64_t> heir(model.items.size(), -1);
    const auto leaves = [&](size_t i) { return takesOut(i) || std::find(apart.begin(), apart.end(), i) != apart.end(); };
    for (size_t i = 0; i < model.items.size(); ++i)
    {
        like[i] = i;
        if (with >= 0 && !takesOut(i) && leaves(i))
            like[i] = static_cast<size_t>(with);
        if (model.items[i].like < 0 || leaves(i))
            continue;
        const size_t from = static_cast<size_t>(model.items[i].like);
        if (leaves(from) && heir[from] < 0)
            heir[from] = static_cast<int64_t>(i);
        like[i] = leaves(from) ? static_cast<size_t>(heir[from]) : from;
    }
    Copying copying{model, all};
    const auto whole = [&](const Item& from, Item item) { copying.whole(from, std::move(item)); };
    for (size_t i = 0; i < model.items.size(); ++i)
    {
        Item item = model.items[i];
        item.like = !takesOut(i) && like[i] != i ? static_cast<int32_t>(like[i]) : -1;
        if (!takesOut(i))
        {
            // As it will be read again: with all that one has.
            const Item& from = model.items[like[i]];
            item.rig = from.rig;
            whole(from, std::move(item));
            continue;
        }
        const uint32_t firstTriangle = item.partCount ? model.parts[item.firstPart].firstTriangle : 0;
        uint32_t triangles = 0;
        for (uint32_t p = item.firstPart; p < item.firstPart + item.partCount; ++p)
            triangles += model.parts[p].triangleCount;
        const auto lose = [](std::vector<Gone::Range>& ranges, uint32_t first, uint32_t count) {
            if (!ranges.empty() && ranges.back().first + ranges.back().count == first)
                ranges.back().count += count;
            else if (count)
                ranges.push_back({first, count});
        };
        lose(out.gone.triangles, firstTriangle, triangles);
        lose(out.gone.parts, item.firstPart, item.partCount);
        item.rig = nullptr;
        item.home = {};
        item.firstPart = static_cast<uint32_t>(all.parts.size());
        item.firstPosition = static_cast<uint32_t>(all.positions.size());
        item.partCount = item.positionCount = 0;
        all.items.push_back(std::move(item));
    }

    std::vector<std::vector<uint32_t>> on(model.parts.size());
    for (uint32_t i = 0; i < strokes.size(); ++i)
        if (!strokes[i].hidden)
            on[strokes[i].part].push_back(i);
    // Those that shared another's paint and now have their own.
    for (size_t i = 0; i < model.items.size(); ++i)
    {
        const Item& item = model.items[i];
        if (item.like < 0 || takesOut(i) || like[i] != i)
            continue;
        const uint32_t first = model.items[static_cast<size_t>(item.like)].firstPart;
        for (uint32_t k = 0; k < strokes.size(); ++k)
        {
            const uint32_t from = strokes[k].part;
            if (strokes[k].hidden || from < first || from - first >= item.partCount)
                continue;
            SurfaceStroke stroke = strokes[k];
            dabsOnCopy(model, strokes[k], item.firstPart + (from - first), stroke.dabs.own());
            stroke.part = item.firstPart + (from - first);
            if (!stroke.dabs.empty())
                out.paint.push_back(std::move(stroke));
        }
    }
    // And what is under paint they are to share instead.
    for (size_t k = 0; with >= 0 && k < strokes.size(); ++k)
    {
        const size_t on = model.itemOf(strokes[k].part);
        if (!strokes[k].hidden && like[on] != on)
            out.erased.push_back(k);
    }
    // By the numbers from before anything was taken out.
    uint32_t nextTriangle = static_cast<uint32_t>(model.triangles.size());
    uint32_t nextPart = static_cast<uint32_t>(model.parts.size());
    const auto paint = [&](uint32_t from, bool asItStands) {
        const Part& part = model.parts[from];
        // The paint is on another when it is shared.
        const Item& item = model.items[model.itemOf(from)];
        const uint32_t painted = item.like < 0 ? from : from - item.firstPart + model.items[static_cast<size_t>(item.like)].firstPart;
        for (const uint32_t i : on[painted])
        {
            SurfaceStroke stroke = strokes[i];
            if (painted != from)
                dabsOnCopy(model, strokes[i], from, stroke.dabs.own());
            stroke.part = nextPart;
            // One that went on to another object is copied as far as this one.
            std::erase_if(stroke.dabs.own(), [&](const SurfaceDab& dab) { return model.triangles[dab.triangle].part != from; });
            for (SurfaceDab& dab : stroke.dabs.own())
            {
                if (asItStands)
                {
                    // Its size now is the size it was made in from here on.
                    const float stretch = static_cast<float>(model.stretch(dab.triangle));
                    dab.width *= stretch;
                    dab.height *= stretch;
                    dab.lift *= stretch;
                }
                dab.triangle += nextTriangle - part.firstTriangle;
            }
            out.paint.push_back(std::move(stroke));
        }
        nextTriangle += part.triangleCount;
        ++nextPart;
    };
    for (const NewItem& one : made)
    {
        if (one.parts.empty())
        {
            const Item& from = model.items[one.copyOf];
            Item item = from;
            item.name = one.name;
            item.home = one.home;
            item.home.stretch = {1.0, 1.0, 1.0};
            item.like = one.shares ? static_cast<int32_t>(like[one.copyOf]) : -1;
            whole(from, std::move(item));
            for (uint32_t p = 0; p < from.partCount && !one.shares; ++p)
                paint(from.firstPart + p, false);
            if (one.shares)
            {
                for (uint32_t p = 0; p < from.partCount; ++p)
                    nextTriangle += model.parts[from.firstPart + p].triangleCount;
                nextPart += from.partCount;
            }
            continue;
        }
        Item item;
        item.name = one.name;
        item.home = one.home;
        item.firstPart = static_cast<uint32_t>(all.parts.size());
        item.partCount = static_cast<uint32_t>(one.parts.size());
        item.firstPosition = static_cast<uint32_t>(all.positions.size());
        std::unordered_map<uint32_t, uint32_t> numbers;
        const auto number = [&](uint32_t corner) {
            const auto [found, fresh] = numbers.try_emplace(corner, static_cast<uint32_t>(all.positions.size()));
            if (fresh)
            {
                const Vec3 at = model.positions[corner] - one.origin;
                copying.point(corner, {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)});
            }
            return found->second;
        };
        for (const uint32_t p : one.parts)
        {
            copying.object(model.parts[p], number);
            out.moved.push_back({model.parts[p].firstTriangle, model.parts[p].triangleCount, nextTriangle});
            paint(p, true);
        }
        item.positionCount = static_cast<uint32_t>(all.positions.size()) - item.firstPosition;
        all.items.push_back(std::move(item));
    }

    copying.finish();
    return out;
}

Arranged replaced(const Model& model, const std::vector<SurfaceStroke>& strokes, size_t item, const Model& added,
    std::vector<size_t>& of, size_t& lost)
{
    const size_t root = model.items[item].like >= 0 ? static_cast<size_t>(model.items[item].like) : item;
    const Item& old = model.items[root];
    const Model before = alone(model, root);

    // In the units that the one before was brought to.
    Model fresh = alone(added, 0);
    const auto boxOf = [](const Model& one) {
        Bounds box;
        for (const Vec3& p : one.atRest())
            box.add(p);
        return box;
    };
    const auto footOf = [](const Bounds& box) { return Vec3{(box.low.x + box.high.x) * 0.5, box.low.y, (box.low.z + box.high.z) * 0.5}; };
    const auto change = [&](double by, const Vec3& to) {
        std::vector<Vec3> points = fresh.atRest();
        for (Vec3& p : points)
            p = p * by + to;
        fresh.positions = std::move(points);
        fresh.items.front().unit *= by;
        fresh.prepare();
    };
    change(old.unit, {});
    const Bounds was = boxOf(before);
    const Bounds is = boxOf(fresh);
    const double size = length(was.high - was.low);
    const double ratio = length(is.high - is.low) / std::max(size, 1e-12);
    const bool meets = is.low.x <= was.high.x && was.low.x <= is.high.x && is.low.y <= was.high.y && was.low.y <= is.high.y
        && is.low.z <= was.high.z && was.low.z <= is.high.z;
    const bool another = ratio > 5.0 || ratio < 0.2;
    if ((another || !meets) && ratio > 0.0)
    {
        const double by = another ? 1.0 / ratio : 1.0;
        // One that its clips move stays about its own origin.
        change(by, fresh.items.front().rig ? Vec3{} : footOf(was) - footOf(is) * by);
    }

    Arranged out;
    out.whole = true;
    const Model both = joined(model, fresh, {});
    const Item& next = both.items.back();
    Copying copying{both, out.model};
    for (size_t i = 0; i < model.items.size(); ++i)
    {
        Item one = model.items[i];
        const bool goes = i == root || one.like == static_cast<int32_t>(root);
        if (goes)
        {
            if (!one.rig && next.rig)
                one.home.clip = added.items.front().home.clip;
            one.rig = next.rig;
            one.unit = next.unit;
        }
        copying.whole(goes ? next : both.items[i], std::move(one));
    }
    copying.finish();

    // The paint on it by its own numbers, and what went on from it to
    // others or was there all along by the new ones.
    const uint32_t firstWas = firstTriangleOf(model, old);
    const uint32_t firstIs = firstTriangleOf(out.model, out.model.items[root]);
    const uint32_t count = static_cast<uint32_t>(before.triangles.size());
    const auto onIt = [&](const SurfaceDab& dab) { return dab.triangle >= firstWas && dab.triangle - firstWas < count; };
    std::vector<SurfaceStroke> its;
    std::vector<size_t> whose;
    std::vector<std::pair<size_t, SurfaceStroke>> rest;
    for (size_t k = 0; k < strokes.size(); ++k)
    {
        if (strokes[k].hidden)
            continue;
        SurfaceStroke here = strokes[k];
        std::erase_if(here.dabs.own(), [&](const SurfaceDab& dab) { return !onIt(dab); });
        if (!here.dabs.empty())
        {
            for (SurfaceDab& dab : here.dabs.own())
                dab.triangle -= firstWas;
            here.part = before.triangles[here.dabs.front().triangle].part;
            its.push_back(std::move(here));
            whose.push_back(k);
        }
        SurfaceStroke there = strokes[k];
        std::erase_if(there.dabs.own(), onIt);
        if (there.dabs.empty())
            continue;
        for (SurfaceDab& dab : there.dabs.own())
        {
            const size_t on = model.itemOf(model.triangles[dab.triangle].part);
            dab.triangle += firstTriangleOf(out.model, out.model.items[on]) - firstTriangleOf(model, model.items[on]);
        }
        there.part = out.model.triangles[there.dabs.front().triangle].part;
        rest.emplace_back(k, std::move(there));
    }
    std::vector<size_t> from;
    std::vector<SurfaceStroke> moved = repainted(before, alone(out.model, root), its, &lost, &from);
    // All of it in the order it was painted in.
    of.clear();
    size_t r = 0;
    const auto until = [&](size_t k) {
        for (; r < rest.size() && rest[r].first < k; ++r)
        {
            of.push_back(rest[r].first);
            out.paint.push_back(std::move(rest[r].second));
        }
    };
    for (size_t m = 0; m < moved.size(); ++m)
    {
        const size_t k = whose[from[m]];
        until(k);
        for (SurfaceDab& dab : moved[m].dabs.own())
            dab.triangle += firstIs;
        moved[m].part += out.model.items[root].firstPart;
        of.push_back(k);
        out.paint.push_back(std::move(moved[m]));
    }
    until(strokes.size());
    return out;
}

} // namespace painted3d
