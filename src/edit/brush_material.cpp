#include "brush_material.h"

#include "../data/dom_element.h"
#include "../util/parallel.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <locale>
#include <sstream>

namespace fla::material
{

const std::vector<Grade>& grades()
{
    static const std::vector<Grade> list = {{"4H Pencil", 1.6, 0.06, 105},   {"2H Pencil", 2, 0.18, 140},
                                            {"HB Pencil", 3, 0.38, 210},     {"2B Pencil", 4, 0.55, 260},
                                            {"4B Pencil", 5, 0.70, 300},     {"6B Pencil", 6, 0.86, 340},
                                            {"8B Pencil", 8, 1, 380},        {"Mechanical Pencil", 1.5, 0.36, 0},
                                            {"Animation Blue", 3, .32, 180}, {"Animation Red", 3.5, .48, 190}};
    return list;
}

const Grade* grade(const std::string& name)
{
    for (const auto& g : grades())
        if (name == g.name)
            return &g;
    return nullptr;
}

bool needsProfile(const texture::Spec& spec, bool pressure)
{
    return grade(spec.name) || spec.name == kBristles || (pressure && spec.valid());
}

namespace
{
constexpr const char* kPath = "phoenixBrushPath";
constexpr size_t kMaxDabs = 200000;
constexpr double kTau = 6.283185307179586;
double unit(double x)
{
    return std::clamp(x, 0.0, 1.0);
}

BrushDab between(const BrushDab& a, const BrushDab& b, double t)
{
    BrushDab d = a;
    d.x += (b.x - a.x) * t;
    d.y += (b.y - a.y) * t;
    d.width += (b.width - a.width) * t;
    d.height += (b.height - a.height) * t;
    d.angle += std::remainder(b.angle - a.angle, kTau) * t;
    d.opacity += (b.opacity - a.opacity) * t;
    d.pressure += (b.pressure - a.pressure) * t;
    return d;
}

double distance(const BrushDab& a, const BrushDab& b)
{
    return std::hypot(a.x - b.x, a.y - b.y);
}

double noise(int x, int y)
{
    uint32_t n = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u;
    n = (n ^ (n >> 13)) * 1274126177u;
    return ((n ^ (n >> 16)) & 65535) / 65536.0;
}

bool valid(const BrushDab& d)
{
    return std::abs(d.x) <= 1e7 && std::abs(d.y) <= 1e7 && std::abs(d.angle) <= 1e5 && d.width > 0 &&
           d.width <= 1e5 && d.height > 0 && d.height <= 1e5 && d.pressure >= 0 && d.pressure <= 1;
}
} // namespace

void set(DOMElement& shape, const Profile& path)
{
    auto& attrs = shape.extraAttributes;
    attrs.erase(std::remove_if(attrs.begin(), attrs.end(), [](const auto& a) { return a.first == kPath; }),
                attrs.end());
    if (!path.count || path.dabs.empty() || path.dabs.size() % path.count || path.dabs.size() > kMaxDabs)
        return;
    // Fixed-point readings keep FLA attributes compact and locale independent.
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << 1 << ' ' << path.count << ' ' << path.pressure << ' ' << path.fill;
    for (const auto& d : path.dabs)
    {
        if (!valid(d))
            return;
        out << ' ' << std::lround(d.x * 100) << ' ' << std::lround(d.y * 100) << ' '
            << std::max(1L, std::lround(d.width * 100)) << ' ' << std::max(1L, std::lround(d.height * 100)) << ' '
            << std::lround(d.angle * 1000) << ' ' << std::lround(d.pressure * 1000);
    }
    attrs.emplace_back(kPath, out.str());
}

const std::string& encoded(const DOMElement& shape)
{
    for (const auto& attr : shape.extraAttributes)
        if (attr.first == kPath && attr.second.size() <= 16000000)
            return attr.second;
    static const std::string empty;
    return empty;
}

Profile of(const DOMElement& shape)
{
    const auto& text = encoded(shape);
    const char* at = text.data();
    const char* end = at + text.size();
    const auto skip = [&] {
        while (at != end && (*at == ' ' || (*at >= '\t' && *at <= '\r')))
            ++at;
    };
    const auto read = [&](auto& value) {
        skip();
        if (at != end && *at == '+' && at + 1 != end && at[1] >= '0' && at[1] <= '9')
            ++at;
        const auto result = std::from_chars(at, end, value);
        at = result.ptr;
        return result.ec == std::errc{};
    };
    Profile path;
    int version, pressure, fill;
    if (!read(version) || version != 1 || !read(path.count) || !path.count || path.count > kMaxDabs ||
        !read(pressure) || pressure < 0 || pressure > 1 || !read(fill) || fill < 0 || fill > 1)
        return {};
    path.pressure = pressure != 0;
    path.fill = fill != 0;
    path.dabs.reserve(std::min(kMaxDabs, text.size() / 24));
    skip();
    while (at != end)
    {
        int x, y, width, height, angle, force;
        if (path.dabs.size() >= kMaxDabs || !read(x) || !read(y) || !read(width) || !read(height) ||
            !read(angle) || !read(force))
            return {};
        BrushDab d;
        d.x = x * .01;
        d.y = y * .01;
        d.width = width * .01;
        d.height = height * .01;
        d.angle = angle * .001;
        d.pressure = force * .001;
        if (!valid(d))
            return {};
        path.dabs.push_back(d);
        skip();
    }
    if (path.dabs.size() % path.count)
        return {};
    return path;
}

std::vector<BrushDab> stamps(const BrushDab* dabs, size_t count, double spacing)
{
    if (!count)
        return {};
    std::vector<BrushDab> result{dabs[0]};
    const auto gap = [spacing](const BrushDab& d) { return std::max(.25, spacing * std::max(d.width, d.height)); };
    double next = gap(dabs[0]);
    for (size_t i = 1; i < count; ++i)
    {
        const double length = distance(dabs[i - 1], dabs[i]);
        if (length <= 1e-9)
            continue;
        while (next <= length && result.size() < kMaxDabs)
        {
            result.push_back(between(dabs[i - 1], dabs[i], next / length));
            next += gap(result.back());
        }
        if (result.size() >= kMaxDabs)
            break;
        next -= length;
    }
    if (distance(result.back(), dabs[count - 1]) > .01)
        result.push_back(dabs[count - 1]);
    return result;
}

Mask render(const Profile& path, const texture::Spec& spec, const texture::Tile& grain)
{
    const auto& dabs = path.dabs;
    if (!path.count || dabs.empty() || dabs.size() % path.count || dabs.size() > kMaxDabs || grain.size <= 0 ||
        grain.coverage.size() != size_t(grain.size) * grain.size ||
        !(spec.scale >= .01 && spec.scale <= 1e4 && spec.strength >= 0 && spec.strength <= 1) ||
        !(std::abs(spec.offsetX) <= 1e7 && std::abs(spec.offsetY) <= 1e7 && std::abs(spec.rotation) <= 1e7))
        return {};
    const Grade* lead = grade(spec.name);
    const bool bristles = spec.name == kBristles;
    double left = 1e9, top = 1e9, right = -1e9, bottom = -1e9;
    double work = 0, length = 0;
    for (size_t i = 0; i < dabs.size(); ++i)
    {
        const auto& d = dabs[i];
        if (!valid(d))
            return {};
        const double r = std::max(d.width, d.height) * .5 + 2;
        left = std::min(left, d.x - r);
        top = std::min(top, d.y - r);
        right = std::max(right, d.x + r);
        bottom = std::max(bottom, d.y + r);
        const auto& a = i % path.count ? dabs[i - 1] : d;
        const double side = std::max({2 * r, a.width, a.height});
        work += (side + std::abs(d.x - a.x)) * (side + std::abs(d.y - a.y));
        if (i && i < path.count)
            length += distance(d, a);
    }

    // Bound both storage and the work of many overlapping broad tips.
    Mask mask;
    const double w = right - left, h = bottom - top;
    const double step = std::max({.5, w / 4092, h / 4092, std::sqrt(w * h / 1500000), std::sqrt(work / 8000000)});
    mask.x = std::floor(left / step) * step;
    mask.y = std::floor(top / step) * step;
    mask.step = step;
    mask.width = int(std::ceil((right - mask.x) / step));
    mask.height = int(std::ceil((bottom - mask.y) / step));
    struct Contact
    {
        float radius2 = 2, pressure = 0, across = 0, along = 0, lean = 0;
    };
    // Curved and diagonal strokes can leave most of the bounding box
    // untouched. Pack only the span crossed by tips on each scanline.
    struct Row
    {
        int first, last;
        size_t offset;
    };
    std::vector<Row> rows(mask.height, {mask.width, 0, 0});
    const auto visitSegments = [&](auto visit) {
        for (size_t i = 0; i < dabs.size(); ++i)
        {
            if (path.count > 1 && i % path.count == 0)
                continue;
            const auto& a = dabs[i - (path.count > 1 ? 1 : 0)];
            const auto& b = dabs[i];
            const double r = .5 * std::max({a.width, a.height, b.width, b.height});
            const int x0 = std::max(0, int((std::min(a.x, b.x) - r - mask.x) / step));
            const int y0 = std::max(0, int((std::min(a.y, b.y) - r - mask.y) / step));
            const int x1 = std::min(mask.width, 1 + int((std::max(a.x, b.x) + r - mask.x) / step));
            const int y1 = std::min(mask.height, 1 + int((std::max(a.y, b.y) + r - mask.y) / step));
            visit(i, a, b, x0, y0, x1, y1);
        }
    };
    visitSegments([&](size_t, const BrushDab&, const BrushDab&, int x0, int y0, int x1, int y1) {
        for (int y = y0; y < y1; ++y)
        {
            rows[y].first = std::min(rows[y].first, x0);
            rows[y].last = std::max(rows[y].last, x1);
        }
    });
    size_t total = 0;
    for (auto& row : rows)
    {
        row.offset = total;
        total += std::max(0, row.last - row.first);
    }
    const double angle = spec.rotation * kTau / 360;
    const double grainCos = std::cos(angle) / spec.scale, grainSin = std::sin(angle) / spec.scale;
    const auto tile = [&grain](double x, double y) {
        const auto wrap = [&](double value) {
            const auto cell = int64_t(std::floor(value));
            if (grain.size == 256)
                return int(uint64_t(cell) & 255);
            const int i = int(cell % grain.size);
            return i < 0 ? i + grain.size : i;
        };
        return grain.coverage[size_t(wrap(y)) * grain.size + wrap(x)] / 255.;
    };
    const bool sparse = (lead || bristles) && !path.fill;
    const uint8_t outside = uint8_t(std::lround(255 * (1 - spec.strength)));
    mask.alpha.resize(size_t(mask.width) * mask.height, outside);
    const double phase = 128 * noise(int(std::round(dabs[0].x * 10)), int(std::round(dabs[0].y * 10)));
    const Contact empty;

    // Each band sees the same segments in the same order, so overlaps
    // and paint depletion are independent of how many threads run.
    // Keep small strokes serial and bound repeated path traversal.
    const int bands = std::clamp(int(work / (step * step * 250000)), 1, 8);
    parallelFor(rows.size(), (rows.size() + bands - 1) / bands, [&](size_t first, size_t last) {
        const size_t base = rows[first].offset;
        const size_t limit = last < rows.size() ? rows[last].offset : total;
        std::vector<Contact> hits(limit - base);
        double along = 0;
        visitSegments([&](size_t i, const BrushDab& a, const BrushDab& b, int x0, int y0, int x1, int y1) {
            if (path.count == 1 || i % path.count == 1)
                along = 0;
            const double len = distance(a, b);
            const double start = along;
            along += len;
            y0 = std::max(y0, int(first));
            y1 = std::min(y1, int(last));
            if (y0 >= y1)
                return;
            const double dx = b.x - a.x, dy = b.y - a.y;
            // Project onto the segment in tip space, accounting for the
            // azimuth and elongated contact patch of a pencil on its side.
            const double turn = a.angle + .5 * std::remainder(b.angle - a.angle, kTau);
            const double c = std::cos(turn), s = std::sin(turn);
            const double u = dx * c + dy * s, v = dy * c - dx * s;
            const double ratio = (a.width + b.width) / (a.height + b.height);
            const double v2 = v * ratio * ratio;
            const double denom = u * u + v * v2;
            const double axis = std::sqrt(denom);
            for (int y = y0; y < y1; ++y)
            {
                const auto& row = rows[y];
                const double py = mask.y + (y + .5) * step - a.y;
                for (int x = x0; x < x1; ++x)
                {
                    const double px = mask.x + (x + .5) * step - a.x;
                    const double ex = px * c + py * s, ey = py * c - px * s;
                    const double t = denom > 1e-12 ? unit((ex * u + ey * v2) / denom) : 0;
                    const double width = a.width + t * (b.width - a.width);
                    const double height = a.height + t * (b.height - a.height);
                    const double nx = 2 * (ex - t * u) / width, ny = 2 * (ey - t * v) / height;
                    const double radius2 = nx * nx + ny * ny;
                    auto& hit = hits[row.offset - base + (x - row.first)];
                    if (radius2 >= hit.radius2)
                        continue;
                    hit.radius2 = float(radius2);
                    hit.pressure = float(a.pressure + t * (b.pressure - a.pressure));
                    hit.along = float(start + t * len);
                    hit.across = float(axis > 1e-6 ? (ny * u - nx * v * ratio) / axis : ny);
                    hit.lean = float(nx * unit(1 - height / width));
                }
            }
        });

        for (int iy = int(first); iy < int(last); ++iy)
        {
            const auto& row = rows[iy];
            const double y = mask.y + (iy + .5) * step - spec.offsetY;
            const int end = sparse ? row.last : mask.width;
            for (int ix = sparse ? row.first : 0; ix < end; ++ix)
            {
                const auto& hit = ix >= row.first && ix < row.last ? hits[row.offset - base + (ix - row.first)] : empty;
                if (sparse && hit.radius2 > 1)
                    continue;
                const double x = mask.x + (ix + .5) * step - spec.offsetX;
                const double gx = x * grainCos + y * grainSin, gy = y * grainCos - x * grainSin;
                const double p = path.pressure ? hit.pressure : 1;
                const double paper = bristles && hit.radius2 <= 1 ? 0 : tile(gx, gy);
                double alpha = paper, strength = spec.strength;
                if ((lead || bristles) && hit.radius2 <= 1)
                {
                    const auto cell = [](double coord) { return int(int64_t(std::floor(2 * coord)) % 1000000000); };
                    const double grit = noise(cell(gx), cell(gy));
                    if (lead)
                    {
                        const double soft = lead->softness;
                        const double edge = unit(1 - hit.radius2 * hit.radius2);
                        const double load = unit((.03 + .14 * soft + (.38 + .68 * soft) * std::pow(p, 1.2 - .6 * soft)) *
                                                 edge * (1 - .45 * hit.lean));
                        const double drag = tile(hit.along * .12, hit.across * 18);
                        const double tooth = .56 * paper + .32 * grit + .12 * drag;
                        alpha = unit(2.6 * (tooth + .84 * load - .58)) * (.08 + .92 * std::sqrt(load)) * unit(7 * edge);
                    }
                    else
                    {
                        const double b = 64 + phase + hit.across * 24 + .52 * std::sin(hit.along * .06 + hit.across * 3);
                        const double track =
                            .65 * tile(hit.along * .36 + phase, b) + .35 * tile(hit.along * .045, b * 2.6);
                        const double progress = hit.along / std::max(1., length);
                        const double load = .1 + .37 * p - .76 * progress * progress - .32 * hit.radius2 * hit.radius2;
                        alpha = unit(2.25 * (track + load + .28 * (grit - .5) - .22)) * (.8 + .2 * grit);
                    }
                }
                else if (lead || bristles)
                    alpha = path.fill ? paper : 0;
                else if (path.pressure)
                    strength = unit(strength * (1.75 - 1.5 * p));
                mask.alpha[size_t(iy) * mask.width + ix] = uint8_t(std::lround(255 * (1 - strength + strength * alpha)));
            }
        }
    });
    return mask;
}

} // namespace fla::material
