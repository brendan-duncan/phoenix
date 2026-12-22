#include "point_edit.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace fla::points
{
namespace
{

constexpr double eps = 1.e-7;
constexpr double pi = 3.141592653589793;
using Mode = Anchor::Mode;
using Key = std::pair<long long, long long>;

Key key(const Point& p)
{
    return {std::llround(p.x * 40), std::llround(p.y * 40)};
}

double dist(const Point& a, const Point& b)
{
    return std::hypot(a.x - b.x, a.y - b.y);
}

Point mix(const Point& a, const Point& b, double t)
{
    return {a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)};
}

Point sample(const Anchor& a, const Anchor& b, double t)
{
    if (!a.hasOutCurve() && !b.hasInCurve())
        return mix(a.position, b.position, t);
    const double s = 1 - t;
    const auto cubic = [=](double x, double u, double v, double y) {
        return s * s * s * x + 3 * s * t * (s * u + t * v) + t * t * t * y;
    };
    return {cubic(a.position.x, a.outHandle.x, b.inHandle.x, b.position.x),
            cubic(a.position.y, a.outHandle.y, b.inHandle.y, b.position.y)};
}

bool interior(const EditablePath& path, size_t i)
{
    return path.anchors.size() > 2 && (path.closed || (i > 0 && i + 1 < path.anchors.size()));
}

void offset(Anchor& a, const Point& p, double w)
{
    a.translate(w * (p.x - a.position.x), w * (p.y - a.position.y));
}

struct Step
{
    Key end;
    double length;
    double startAngle;
    double turn;
    bool forward;
};

struct Node
{
    std::vector<Step> steps;
    bool pinned = false;
    bool selected = false;
    double weight = 0;
};

double angle(const Point& a, const Point& b)
{
    return std::atan2(b.y - a.y, b.x - a.x);
}

// Compensate at free points along the area gradient. Dragged and pinned
// points stay where requested, even when there are no free points left.
void restoreArea(Part& part)
{
    auto& path = part.after;
    if (!path.closed || path.anchors.size() < 3)
        return;
    const double target = area(part.before);
    if (std::abs(target) < eps)
        return;
    const size_t n = path.anchors.size();
    std::vector<Point> gradient(n);
    for (int pass = 0; pass < 6; ++pass)
    {
        const double residual = target - area(path);
        if (std::abs(residual) <= std::abs(target) * 1.e-5)
            break;
        double norm = 0;
        for (size_t i = 0; i < n; ++i)
        {
            if (path.anchors[i].pinned || (i < part.weights.size() && part.weights[i] >= 1) ||
                (i < part.reflected.size() && part.reflected[i] >= 1))
                continue;
            const auto& a = path.anchors[(i + n - 1) % n].position;
            const auto& b = path.anchors[(i + 1) % n].position;
            auto& g = gradient[i];
            g = {(b.y - a.y) / 2, (a.x - b.x) / 2};
            norm += g.x * g.x + g.y * g.y;
        }
        if (norm < eps)
            break;
        const double k = std::clamp(residual / norm, -0.5, 0.5);
        for (size_t i = 0; i < n; ++i)
            path.anchors[i].translate(k * gradient[i].x, k * gradient[i].y);
        updateAuto(path);
    }
}

} // namespace

bool equivalent(const EditablePath& a, const EditablePath& b)
{
    if (a.closed != b.closed || a.anchors.size() != b.anchors.size())
        return false;
    for (size_t i = 0; i < a.anchors.size(); ++i)
    {
        const auto& x = a.anchors[i];
        const auto& y = b.anchors[i];
        if (x.mode != y.mode || x.pinned != y.pinned || dist(x.position, y.position) > eps ||
            dist(x.inHandle, y.inHandle) > eps || dist(x.outHandle, y.outHandle) > eps)
            return false;
    }
    return true;
}

double influence(double fraction, Falloff falloff)
{
    const double x = 1 - std::clamp(fraction, 0.0, 1.0);
    switch (falloff)
    {
    case Falloff::Linear:
        return x;
    case Falloff::Sharp:
        return x * x;
    case Falloff::Bell:
        return (1 - std::cos(pi * x)) / 2;
    default:
        return x * x * (3 - 2 * x);
    }
}

void plan(std::vector<Part>& parts, const Options& opt)
{
    // Connect coincident ends even when the importer split one outline
    // across multiple edges. Never jump to a nearby but disconnected side.
    std::map<Key, Node> nodes;
    for (auto& part : parts)
    {
        const auto& p = part.before;
        for (const Anchor& a : p.anchors)
            nodes[key(a.position)].pinned |= a.pinned;
        for (size_t i : part.selected)
            if (i < p.anchors.size())
                nodes[key(p.anchors[i].position)].selected = true;
        if (!opt.soft)
            continue;
        for (size_t i = 0; i < p.segmentCount(); ++i)
        {
            const auto& a = p.anchors[i];
            const auto& b = p.anchors[(i + 1) % p.anchors.size()];
            double length = 0, turn = 0, first = 0, last = 0;
            Point prev = a.position;
            const int count = a.hasOutCurve() || b.hasInCurve() ? 12 : 1;
            for (int j = 1; j <= count; ++j)
            {
                const Point at = sample(a, b, double(j) / count);
                const double heading = angle(prev, at);
                if (j == 1)
                    first = heading;
                else
                    turn += std::remainder(heading - last, 2 * pi);
                length += dist(prev, at);
                prev = at;
                last = heading;
            }
            if (length <= eps)
                continue;
            nodes[key(a.position)].steps.push_back({key(b.position), length, first, turn, true});
            nodes[key(b.position)].steps.push_back({key(a.position), length, last + pi, -turn, false});
        }
    }

    for (auto& [start, node] : nodes)
    {
        if (node.pinned || !node.selected)
            continue;
        node.weight = 1;
        for (const Step& direction : node.steps)
        {
            if ((opt.direction == Direction::Previous && direction.forward) ||
                (opt.direction == Direction::Next && !direction.forward))
                continue;
            double distance = 0, turn = 0;
            Key previous = start;
            const Step* step = &direction;
            for (size_t visited = 0; visited < nodes.size(); ++visited)
            {
                distance += step->length;
                turn += step->turn;
                Node& next = nodes.at(step->end);
                if (distance >= opt.radius || step->end == start || next.pinned || next.selected ||
                    next.steps.size() > 2 || std::abs(turn) > pi / 2 + eps)
                    break;
                const Step* onward = nullptr;
                for (const Step& adjacent : next.steps)
                    if (adjacent.end != previous)
                        onward = &adjacent;
                if (onward)
                {
                    const double bend = std::remainder(onward->startAngle - step->startAngle - step->turn, 2 * pi);
                    if (opt.corners && std::abs(bend) > 40 * pi / 180)
                        break;
                    turn += bend;
                }
                next.weight = std::max(next.weight, influence(distance / opt.radius, opt.falloff));
                if (!onward || std::abs(turn) > pi / 2 + eps)
                    break;
                previous = step->end;
                step = onward;
            }
        }
    }
    for (auto& part : parts)
    {
        part.weights.clear();
        part.reflected.clear();
        for (const auto& a : part.before.anchors)
        {
            const auto& node = nodes.at(key(a.position));
            part.weights.push_back(node.weight);
            Point mirror = a.position;
            double& coord = opt.horizontal ? mirror.y : mirror.x;
            coord = 2 * opt.axis - coord;
            const auto match = opt.mirror ? nodes.find(key(mirror)) : nodes.end();
            part.reflected.push_back(!node.pinned && match != nodes.end() ? match->second.weight : 0.0);
        }
    }
}

void setMode(EditablePath& p, size_t i, Mode mode)
{
    if (i >= p.anchors.size() || p.anchors.size() < 2)
        return;
    auto& a = p.anchors[i];
    if (a.pinned)
        return;
    const size_t n = p.anchors.size();
    const bool in = p.closed || i > 0;
    const bool out = p.closed || i + 1 < n;
    const auto& prev = p.anchors[(i + n - 1) % n].position;
    const auto& next = p.anchors[(i + 1) % n].position;
    if (mode == Mode::Linear)
        a.inHandle = a.outHandle = a.position;
    else if (mode != Mode::Broken || (!a.hasInCurve() && !a.hasOutCurve()))
    {
        const bool automatic = mode == Mode::Auto;
        const double left = dist(prev, a.position) / 3;
        const double right = dist(next, a.position) / 3;
        double l = !automatic && a.hasInCurve() ? dist(a.position, a.inHandle) : left;
        double r = !automatic && a.hasOutCurve() ? dist(a.position, a.outHandle) : right;
        if (mode == Mode::Symmetric)
            l = r = (l + r) / 2;
        const double heading = !automatic && a.hasOutCurve()  ? angle(a.position, a.outHandle)
                               : !automatic && a.hasInCurve() ? angle(a.inHandle, a.position)
                                                              : angle(in ? prev : a.position, out ? next : a.position);
        const double x = std::cos(heading), y = std::sin(heading);
        a.inHandle = in ? Point(a.position.x - l * x, a.position.y - l * y) : a.position;
        a.outHandle = out ? Point(a.position.x + r * x, a.position.y + r * y) : a.position;
    }
    a.smooth = mode != Mode::Broken && mode != Mode::Linear;
    a.mode = mode;
}

void updateAuto(EditablePath& path)
{
    for (size_t i = 0; i < path.anchors.size(); ++i)
        if (path.anchors[i].mode == Mode::Auto)
            setMode(path, i, Mode::Auto);
}

void move(Part& part, const Options& opt, double dx, double dy)
{
    part.after = part.before;
    for (size_t i = 0; i < part.after.anchors.size(); ++i)
    {
        auto& a = part.after.anchors[i];
        double x = part.weights[i], y = x;
        if (part.reflected[i] > 0)
        {
            const double w = part.reflected[i];
            double& normal = opt.horizontal ? y : x;
            if (std::abs((opt.horizontal ? a.position.y : a.position.x) - opt.axis) < 0.0125)
                normal = 0;
            else if (w > x)
            {
                x = y = w;
                normal = -w;
            }
        }
        const auto in = a.inHandle, out = a.outHandle;
        a.translate(dx * x, dy * y);
        if (!opt.tangents && (x || y))
        {
            if (part.before.anchors[i].hasInCurve())
                a.inHandle = in;
            if (part.before.anchors[i].hasOutCurve())
                a.outHandle = out;
        }
    }
    updateAuto(part.after);
    if (opt.keepArea)
        restoreArea(part);
}

double area(const EditablePath& path)
{
    double sum = 0;
    for (size_t i = 0; i < path.segmentCount(); ++i)
    {
        const auto& a = path.anchors[i];
        const auto& b = path.anchors[(i + 1) % path.anchors.size()];
        auto prev = a.position;
        const int count = a.hasOutCurve() || b.hasInCurve() ? 16 : 1;
        for (int j = 1; j <= count; ++j)
        {
            const auto at = sample(a, b, double(j) / count);
            sum += prev.x * at.y - prev.y * at.x;
            prev = at;
        }
    }
    return sum / 2;
}

void relax(EditablePath& p, const std::vector<size_t>& indices, double amount)
{
    const auto before = p.anchors;
    const size_t n = before.size();
    for (size_t i : indices)
    {
        if (i >= n || !interior(p, i) || before[i].pinned)
            continue;
        const auto& a = before[(i + n - 1) % n];
        const auto& b = before[(i + 1) % n];
        offset(p.anchors[i], mix(a.position, b.position, 0.5), amount);
    }
    updateAuto(p);
}

void brush(Part& part, const Options& opt, Brush kind, const Point& center, double dx, double dy, double strength)
{
    auto& p = part.after;
    const auto before = p.anchors;
    const size_t n = before.size();
    for (size_t i = 0; i < n; ++i)
    {
        auto& a = p.anchors[i];
        const double d = dist(center, a.position);
        const double w = strength * influence(d / opt.radius, opt.falloff);
        if (a.pinned || w <= 0)
            continue;
        if (kind == Brush::Smooth)
        {
            if (!interior(p, i))
                continue;
            const auto& prev = before[(i + n - 1) % n].position;
            const auto& next = before[(i + 1) % n].position;
            offset(a, mix(prev, next, 0.5), w * 0.5);
            const Point v((next.x - prev.x) / 6, (next.y - prev.y) / 6);
            a.inHandle = mix(a.inHandle, {a.position.x - v.x, a.position.y - v.y}, w);
            a.outHandle = mix(a.outHandle, {a.position.x + v.x, a.position.y + v.y}, w);
            a.mode = Mode::Default;
        }
        else if (kind == Brush::Push)
            a.translate(dx * w, dy * w);
        else if (d > eps)
        {
            const double sign = kind == Brush::Inflate ? 1 : -1;
            const double k = sign * w * std::min(0.5, std::hypot(dx, dy) / d);
            a.translate((a.position.x - center.x) * k, (a.position.y - center.y) * k);
        }
    }
    updateAuto(p);
    if (opt.keepArea)
        restoreArea(part);
}

void simplify(EditablePath& p, std::vector<size_t> indices, double tolerance)
{
    std::sort(indices.begin(), indices.end(), std::greater<size_t>());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    for (size_t i : indices)
    {
        const size_t n = p.anchors.size();
        if (i >= n || !interior(p, i) || (p.closed && n <= 3))
            continue;
        const auto& a = p.anchors[(i + n - 1) % n];
        const auto& b = p.anchors[i];
        const auto& c = p.anchors[(i + 1) % n];
        if (a.pinned || b.pinned || c.pinned)
            continue;
        EditablePath replacement;
        replacement.anchors = {a, b, c};
        if (!replacement.removeAnchor(1))
            continue;
        bool fits = true;
        for (int j = 0; j <= 12 && fits; ++j)
            fits = replacement.closestPoint(sample(a, b, j / 12.0)).distance <= tolerance &&
                   replacement.closestPoint(sample(b, c, j / 12.0)).distance <= tolerance;
        if (fits)
            p.removeAnchor(i);
    }
    updateAuto(p);
}

bool round(EditablePath& p, size_t i, double radius)
{
    const size_t n = p.anchors.size();
    if (i >= n || !interior(p, i) || radius <= 0)
        return false;
    const size_t left = (i + n - 1) % n, right = (i + 1) % n;
    const Anchor& mid = p.anchors[i];
    if (mid.pinned || p.anchors[left].pinned || p.anchors[right].pinned)
        return false;
    const Point corner = mid.position;
    const auto& a = p.anchors[left].position;
    const auto& b = p.anchors[right].position;
    const double l = dist(a, corner), r = dist(b, corner);
    const double turn = std::abs(std::remainder(angle(corner, b) - angle(a, corner), 2 * pi));
    if (std::min(l, r) < eps || turn < eps || turn > pi - eps)
        return false;
    const double cut = std::min({radius * std::tan(turn / 2), l * 0.49, r * 0.49});
    // Trim each adjacent Bezier by subdivision, retaining the outer curves.
    EditablePath first, second;
    first.anchors = {p.anchors[left], mid};
    second.anchors = {mid, p.anchors[right]};
    first.splitSegment(0, 1 - cut / l);
    second.splitSegment(0, cut / r);
    Anchor start = first.anchors[1], end = second.anchors[1];
    const double k = (4.0 / 3.0) * std::tan(turn / 4) / std::tan(turn / 2);
    start.outHandle = mix(start.position, corner, k);
    end.inHandle = mix(end.position, corner, k);
    p.anchors[left] = first.anchors.front();
    p.anchors[right] = second.anchors.back();
    p.anchors[i] = start;
    p.anchors.insert(p.anchors.begin() + i + 1, end);
    return true;
}

bool slide(EditablePath& p, size_t i, double fraction)
{
    // Invert subdivision when the two sides belong to a single cubic.
    // Moving the split on an arbitrary pair of curves would change the outline.
    const size_t n = p.anchors.size();
    if (i >= n || !interior(p, i) || fraction <= 0 || fraction >= 1)
        return false;
    const size_t left = (i + n - 1) % n, right = (i + 1) % n;
    const auto& mid = p.anchors[i];
    if (mid.pinned || p.anchors[left].pinned || p.anchors[right].pinned)
        return false;
    EditablePath pair;
    pair.anchors = {p.anchors[left], p.anchors[right]};
    auto& a = pair.anchors.front();
    auto& b = pair.anchors.back();
    const double l = dist(mid.position, mid.inHandle);
    const double r = dist(mid.position, mid.outHandle);
    if (l + r > eps)
    {
        if (l < eps || r < eps)
            return false;
        const double t = l / (l + r);
        a.outHandle = mix(a.position, a.outHandle, 1 / t);
        b.inHandle = mix(b.position, b.inHandle, 1 / (1 - t));
        EditablePath check = pair;
        check.splitSegment(0, t);
        const Anchor& join = check.anchors[1];
        if (dist(join.position, mid.position) > 0.002 || dist(join.inHandle, mid.inHandle) > 0.002 ||
            dist(join.outHandle, mid.outHandle) > 0.002)
            return false;
    }
    else if (a.hasOutCurve() || b.hasInCurve() ||
             dist(a.position, mid.position) + dist(mid.position, b.position) - dist(a.position, b.position) > eps)
        return false;
    pair.splitSegment(0, fraction);
    p.anchors[left] = pair.anchors[0];
    p.anchors[right] = pair.anchors[2];
    p.anchors[i] = pair.anchors[1];
    return true;
}

} // namespace fla::points
