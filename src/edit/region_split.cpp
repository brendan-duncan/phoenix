#include "region_split.h"

#include "shape_merge.h"

#include "../data/shape.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <unordered_map>

namespace fla {

namespace {

double distanceToSegment(const Point& p, const Point& a, const Point& b)
{
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double lengthSquared = dx * dx + dy * dy;
    double t = 0.0;
    if (lengthSquared > 1.0e-12)
        t = std::max(0.0, std::min(1.0, ((p.x - a.x) * dx + (p.y - a.y) * dy) / lengthSquared));
    const double x = a.x + dx * t;
    const double y = a.y + dy * t;
    return std::hypot(p.x - x, p.y - y);
}

/// How far a point is from a curve, measured against a fine polyline. Picking
/// needs only pixel accuracy.
double distanceToCurve(const Point& p, const Curve& curve)
{
    if (curve.isLine())
        return distanceToSegment(p, curve.start(), curve.end());

    constexpr int kSamples = 24;
    double best = 1.0e300;
    Point previous = curve.start();
    for (int i = 1; i <= kSamples; ++i)
    {
        const Point next = curve.pointAt(static_cast<double>(i) / kSamples);
        best = std::min(best, distanceToSegment(p, previous, next));
        previous = next;
    }
    return best;
}

Path* pathFor(Edge* edge, const Curve& curve)
{
    Path* path = new Path(edge);
    path->segments.push_back(new PathSegment(
        PathSegment::Command::Move, {curve.start()}, path));

    if (curve.isLine())
    {
        path->segments.push_back(new PathSegment(
            PathSegment::Command::Line, {curve.end()}, path));
    }
    else
    {
        path->segments.push_back(new PathSegment(
            PathSegment::Command::Cubic,
            {curve.controlPoint(1), curve.controlPoint(2), curve.end()}, path));
    }
    return path;
}

} // namespace

RegionSplitter::RegionSplitter(const Shape& shape)
    : _shape(shape)
    , _curves(shapeCurves(shape))
{
    if (_curves.empty())
        return;

    for (size_t i = 0; i < _curves.size(); ++i)
        _map.addCurve(_curves[i].curve, static_cast<int>(i));
    _map.build();
    attributeFillsFromSource(_map, _curves);
}

RegionSplitter::RegionSplitter(const Shape& shape, const std::vector<Curve>& cutters)
    : _shape(shape)
    , _curves(shapeCurves(shape))
{
    // An empty shape still divides by its cutters alone: painting under
    // another layer's lines starts that way.
    if (_curves.empty() && cutters.empty())
        return;

    // What the shape paints, on its own, to ask about each divided face.
    PlanarMap painted;
    const bool paints = !_curves.empty();
    if (paints)
    {
        for (size_t i = 0; i < _curves.size(); ++i)
            painted.addCurve(_curves[i].curve, static_cast<int>(i));
        painted.build();
        attributeFillsFromSource(painted, _curves);
    }

    // The cutters join the arrangement as curves with no styles of their own.
    for (const Curve& curve : cutters)
    {
        ShapeCurve cutter;
        cutter.curve = curve;
        _curves.push_back(cutter);
    }

    for (size_t i = 0; i < _curves.size(); ++i)
        _map.addCurve(_curves[i].curve, static_cast<int>(i));
    _map.build();

    // Every face, cut or not, is painted with whatever the shape painted
    // where it lies: read off the shape's own edge where one borders the
    // face, and asked of the shape's arrangement for a face bordered only by
    // cutter pieces.
    const size_t shapeCurveCount = _curves.size() - cutters.size();
    for (size_t face = 0; face < _map.faces().size(); ++face)
    {
        const int index = static_cast<int>(face);
        if (_map.faces()[face].unbounded)
        {
            _map.setFaceFill(index, -1);
            continue;
        }
        int fill = -1;
        if (faceFillFromSources(_map, index, _curves, 0, shapeCurveCount, fill))
        {
            _map.setFaceFill(index, fill);
            continue;
        }
        Point inside;
        if (!_map.interiorPoint(index, inside))
        {
            _map.setFaceFill(index, -1);
            continue;
        }
        _map.setFaceFill(index, paints ? painted.fillAt(inside) : -1);
    }
}

namespace {

/// The nearest point of a curve to \a target, by sampling and then closing
/// in on the best sample. Returns the distance.
double closestOnCurve(const Curve& curve, const Point& target, Point& nearest)
{
    const auto distanceAt = [&](double t) {
        const Point p = curve.pointAt(t);
        return std::hypot(p.x - target.x, p.y - target.y);
    };

    const int samples = 32;
    double bestT = 0.0;
    double best = distanceAt(0.0);
    for (int i = 1; i <= samples; ++i)
    {
        const double t = static_cast<double>(i) / samples;
        const double d = distanceAt(t);
        if (d < best)
        {
            best = d;
            bestT = t;
        }
    }

    double low = std::max(0.0, bestT - 1.0 / samples);
    double high = std::min(1.0, bestT + 1.0 / samples);
    for (int i = 0; i < 24; ++i)
    {
        const double a = low + (high - low) / 3.0;
        const double b = high - (high - low) / 3.0;
        if (distanceAt(a) < distanceAt(b))
            high = b;
        else
            low = a;
    }
    const double t = (low + high) * 0.5;
    const double d = distanceAt(t);
    if (d < best)
    {
        best = d;
        bestT = t;
    }
    nearest = curve.pointAt(bestT);
    return best;
}

} // namespace

std::vector<Curve> RegionSplitter::gapJoins(double gap) const
{
    std::vector<Curve> joins;
    if (!valid() || gap <= 0.0)
        return joins;

    const std::vector<MapVertex>& vertices = _map.vertices();
    const std::vector<HalfEdge>& halves = _map.halfEdges();

    // A loose end is a vertex with one piece leaving it; fills cannot dangle,
    // so these are stroke ends.
    std::vector<int> loose;
    for (size_t v = 0; v < vertices.size(); ++v)
    {
        if (vertices[v].outgoing.size() == 1)
            loose.push_back(static_cast<int>(v));
    }

    std::vector<bool> joined(vertices.size(), false);
    for (const int v : loose)
    {
        if (joined[v])
            continue;
        const Point& from = vertices[v].position;

        // Another loose end first: two strokes that nearly meet.
        int bestVertex = -1;
        double bestDistance = gap;
        for (const int other : loose)
        {
            if (other == v || joined[other])
                continue;
            const Point& to = vertices[other].position;
            const double d = std::hypot(to.x - from.x, to.y - from.y);
            if (d <= bestDistance)
            {
                bestDistance = d;
                bestVertex = other;
            }
        }
        if (bestVertex >= 0)
        {
            joins.push_back(Curve::line(from, vertices[bestVertex].position));
            joined[v] = true;
            joined[bestVertex] = true;
            continue;
        }

        // Otherwise the side of a piece that the stroke stops short of.
        Point bestPoint;
        bool found = false;
        bestDistance = gap;
        for (const HalfEdge& half : halves)
        {
            if (!half.forward || half.from == v || half.to == v)
                continue;
            Point nearest;
            const double d = closestOnCurve(half.curve, from, nearest);
            if (d <= bestDistance)
            {
                bestDistance = d;
                bestPoint = nearest;
                found = true;
            }
        }
        if (found && bestDistance > 1.0e-9)
        {
            joins.push_back(Curve::line(from, bestPoint));
            joined[v] = true;
        }
    }
    const std::vector<Curve> openings =
        fillGapJoins(gap, [this](const Point& point) { return _map.fillAt(point) > 0; }, joins);
    joins.insert(joins.end(), openings.begin(), openings.end());
    return joins;
}

std::vector<Curve> RegionSplitter::fillGapJoins(double gap, const std::function<bool(const Point&)>& painted,
    const std::vector<Curve>& others) const
{
    if (!valid() || gap <= 0.0)
        return {};

    // The edges of the paint, sampled, each sample with the way out of it.
    struct Sample
    {
        Point at;
        Point out;
        /// How squarely another must lie before it: a corner faces most ways.
        double facing = 0.8;
    };
    // At each vertex, the ways its painted edges leave, for the corners.
    struct Leaving
    {
        Point out;
        Point away;
    };
    std::unordered_map<int, std::vector<Leaving>> corners;
    std::vector<Sample> samples;
    const double probe = PlanarMap::kTwip * 3.0;
    const double step = std::clamp(gap / 6.0, 0.25, 0.5);
    for (const HalfEdge& half : _map.halfEdges())
    {
        if (!half.forward)
            continue;
        const auto outward = [&](double t, Point& out) {
            const Point tangent = half.curve.tangentAt(t);
            const double length = std::hypot(tangent.x, tangent.y);
            if (length <= 1.0e-9)
                return false;
            out = Point(-tangent.y / length, tangent.x / length);
            return true;
        };
        // One piece has the same paint along all of each side.
        Point normal;
        if (!outward(0.5, normal))
            continue;
        const Point middle = half.curve.pointAt(0.5);
        const bool left = painted(Point(middle.x + normal.x * probe, middle.y + normal.y * probe));
        const bool right = painted(Point(middle.x - normal.x * probe, middle.y - normal.y * probe));
        if (left == right)
            continue;
        for (const bool start : {true, false})
        {
            Leaving leaving;
            const double t = start ? 0.0 : 1.0;
            if (!outward(t, leaving.out))
                continue;
            // Along the edge from this end: the normal turned back.
            leaving.away = start ? Point(leaving.out.y, -leaving.out.x) : Point(-leaving.out.y, leaving.out.x);
            if (left)
                leaving.out = Point(-leaving.out.x, -leaving.out.y);
            corners[start ? half.from : half.to].push_back(leaving);
        }
        double length = 0.0;
        Point last = half.curve.start();
        for (int i = 1; i <= 8; ++i)
        {
            const Point next = half.curve.pointAt(i / 8.0);
            length += std::hypot(next.x - last.x, next.y - last.y);
            last = next;
        }
        const int count = std::max(1, static_cast<int>(std::ceil(length / step)));
        for (int i = 0; i < count; ++i)
        {
            const double t = (i + 0.5) / count;
            Sample sample;
            if (!outward(t, sample.out))
                continue;
            if (left)
                sample.out = Point(-sample.out.x, -sample.out.y);
            sample.at = half.curve.pointAt(t);
            samples.push_back(sample);
        }
    }
    // Corners that stick out, as the tip of a tapered stroke does.
    for (const auto& [vertex, leaving] : corners)
    {
        if (leaving.size() != 2 ||
            leaving[0].out.x * leaving[1].away.x + leaving[0].out.y * leaving[1].away.y > -0.3)
            continue;
        const double x = -leaving[0].away.x - leaving[1].away.x;
        const double y = -leaving[0].away.y - leaving[1].away.y;
        const double length = std::hypot(x, y);
        if (length <= 1.0e-6)
            continue;
        Sample sample;
        sample.at = _map.vertices()[vertex].position;
        sample.out = Point(x / length, y / length);
        sample.facing = 0.3;
        samples.push_back(sample);
    }

    // The nearest sample facing each, looked up in squares of the gap's size.
    const auto cellOf = [gap](double x, double y) {
        return (static_cast<int64_t>(std::floor(x / gap)) << 32) ^
            (static_cast<int64_t>(std::floor(y / gap)) & 0xffffffffLL);
    };
    std::unordered_map<int64_t, std::vector<int>> cells;
    for (size_t i = 0; i < samples.size(); ++i)
        cells[cellOf(samples[i].at.x, samples[i].at.y)].push_back(static_cast<int>(i));
    std::vector<int> nearest(samples.size(), -1);
    std::vector<double> distance(samples.size(), gap);
    for (size_t i = 0; i < samples.size(); ++i)
    {
        const Sample& from = samples[i];
        for (int cx = -1; cx <= 1; ++cx)
        {
            for (int cy = -1; cy <= 1; ++cy)
            {
                const auto cell = cells.find(cellOf(from.at.x + cx * gap, from.at.y + cy * gap));
                if (cell == cells.end())
                    continue;
                for (const int other : cell->second)
                {
                    const Sample& to = samples[other];
                    const double dx = to.at.x - from.at.x;
                    const double dy = to.at.y - from.at.y;
                    const double d = std::hypot(dx, dy);
                    if (d <= 1.0e-6 || d > distance[i])
                        continue;
                    // Straight across from each other; for ones closer than
                    // the samples are spaced, only on facing edges.
                    const bool close = d < step * 2.0;
                    const double reach = close ? 0.0 : d;
                    if (dx * from.out.x + dy * from.out.y <= reach * from.facing ||
                        -dx * to.out.x - dy * to.out.y <= reach * to.facing ||
                        (close && from.facing == to.facing && from.out.x * to.out.x + from.out.y * to.out.y > -0.8))
                        continue;
                    distance[i] = d;
                    nearest[i] = other;
                }
            }
        }
    }

    // An opening is narrowest where two samples are each other's nearest.
    // Along two edges that run side by side that is so all the way; one
    // join a gap's width or so apart does.
    std::vector<int> order;
    for (size_t i = 0; i < samples.size(); ++i)
        if (nearest[i] > static_cast<int>(i) && nearest[nearest[i]] == static_cast<int>(i))
            order.push_back(static_cast<int>(i));
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return distance[a] < distance[b]; });
    std::vector<Curve> joins;
    std::vector<Point> middles;
    for (const int i : order)
    {
        const Point a = samples[i].at;
        const Point b = samples[nearest[i]].at;
        const Point middle((a.x + b.x) / 2.0, (a.y + b.y) / 2.0);
        if (std::any_of(middles.begin(), middles.end(),
                [&](const Point& p) { return std::hypot(p.x - middle.x, p.y - middle.y) < gap; }))
            continue;
        bool open = true;
        for (int k = 1; k < 8 && open; ++k)
            open = !painted(Point(a.x + (b.x - a.x) * k / 8.0, a.y + (b.y - a.y) * k / 8.0));
        if (!open)
            continue;
        middles.push_back(middle);
        // Run a little into the paint at each end, so that it meets the
        // edges however they are rounded.
        const double x = (b.x - a.x) / distance[i] * probe;
        const double y = (b.y - a.y) / distance[i] * probe;
        joins.push_back(Curve::line(Point(a.x - x, a.y - y), Point(b.x + x, b.y + y)));
    }

    // Kept: a join with the outside on one side and a region worth filling on
    // the other. First those between two regions go, which makes the regions
    // whole, and then those that only shut off a notch.
    for (const bool whole : {false, true})
    {
        if (joins.empty())
            break;
        PlanarMap map;
        for (const ShapeCurve& curve : _curves)
            map.addCurve(curve.curve, 0);
        for (const Curve& curve : others)
            map.addCurve(curve, 0);
        for (size_t i = 0; i < joins.size(); ++i)
            map.addCurve(joins[i], static_cast<int>(i) + 1);
        map.build();
        std::vector<bool> keep(joins.size(), false);
        for (const HalfEdge& half : map.halfEdges())
        {
            if (!half.forward || half.source <= 0 || half.twin < 0)
                continue;
            const int one = half.face;
            const int two = map.halfEdges()[half.twin].face;
            const int outside = map.unboundedFace();
            if (one == two || (one != outside && two != outside) || painted(half.curve.pointAt(0.5)))
                continue;
            if (!whole || std::fabs(map.faces()[one == outside ? two : one].area) > gap * gap)
                keep[half.source - 1] = true;
        }
        std::vector<Curve> kept;
        for (size_t i = 0; i < joins.size(); ++i)
            if (keep[i])
                kept.push_back(joins[i]);
        joins = std::move(kept);
    }
    return joins;
}

int RegionSplitter::strokeOf(const HalfEdge& half) const
{
    if (half.source < 0 || half.source >= static_cast<int>(_curves.size()))
        return -1;
    return _curves[half.source].strokeStyle;
}

int RegionSplitter::forwardOf(int half) const
{
    const std::vector<HalfEdge>& halves = _map.halfEdges();
    if (half < 0 || half >= static_cast<int>(halves.size()))
        return -1;
    if (halves[half].forward)
        return half;
    return halves[half].twin;
}

std::vector<int> RegionSplitter::faceBoundary(int face) const
{
    std::vector<int> boundary;
    if (face < 0 || face >= static_cast<int>(_map.faces().size()))
        return boundary;

    const MapFace& mapFace = _map.faces()[face];
    boundary = _map.cycleFrom(mapFace.halfEdge);
    for (const int hole : mapFace.holes)
    {
        const std::vector<int> cycle = _map.cycleFrom(hole);
        boundary.insert(boundary.end(), cycle.begin(), cycle.end());
    }
    return boundary;
}

std::vector<int> RegionSplitter::connectedStrokes(int half) const
{
    const std::vector<HalfEdge>& halves = _map.halfEdges();
    const std::vector<MapVertex>& vertices = _map.vertices();

    std::vector<int> result;
    const int start = forwardOf(half);
    if (start < 0)
        return result;

    const int stroke = strokeOf(halves[start]);
    std::set<int> seen;
    std::vector<int> pending{start};

    while (!pending.empty())
    {
        const int current = pending.back();
        pending.pop_back();
        if (!seen.insert(current).second)
            continue;
        result.push_back(current);

        // At either end, carry on only where exactly two pieces meet: a
        // corner that nothing else touches. Where three or more meet the run
        // stops.
        const HalfEdge& edge = halves[current];
        for (const int vertex : {edge.from, edge.to})
        {
            if (vertex < 0 || vertex >= static_cast<int>(vertices.size()))
                continue;
            const std::vector<int>& outgoing = vertices[vertex].outgoing;
            if (outgoing.size() != 2)
                continue;

            for (const int leaving : outgoing)
            {
                const int candidate = forwardOf(leaving);
                if (candidate < 0 || candidate == current)
                    continue;
                if (strokeOf(halves[candidate]) != stroke)
                    continue;
                pending.push_back(candidate);
            }
        }
    }

    return result;
}

RegionPick RegionSplitter::pickAt(const Point& localPos, double tolerance, bool extended) const
{
    RegionPick pick;
    if (!valid())
        return pick;

    const std::vector<HalfEdge>& halves = _map.halfEdges();

    // Strokes draw over fills, so a stroke within reach is what was clicked.
    int nearest = -1;
    double nearestDistance = tolerance;
    for (size_t i = 0; i < halves.size(); ++i)
    {
        const HalfEdge& half = halves[i];
        if (!half.forward || strokeOf(half) == -1)
            continue;

        const double distance = distanceToCurve(localPos, half.curve);
        if (distance <= nearestDistance)
        {
            nearestDistance = distance;
            nearest = static_cast<int>(i);
        }
    }

    if (nearest >= 0)
    {
        pick.kind = RegionPick::Kind::Stroke;
        pick.strokeHalfEdges = extended ? connectedStrokes(nearest) : std::vector<int>{nearest};
        return pick;
    }

    const int face = _map.faceAt(localPos);
    if (face < 0 || _map.faceFill(face) == -1)
        return pick;

    pick.kind = RegionPick::Kind::Fill;
    pick.face = face;

    if (extended)
    {
        // A double-click takes the strokes round the fill with it.
        for (const int half : faceBoundary(face))
        {
            const int forward = forwardOf(half);
            if (forward >= 0 && strokeOf(halves[forward]) != -1 &&
                std::find(pick.strokeHalfEdges.begin(), pick.strokeHalfEdges.end(), forward) ==
                    pick.strokeHalfEdges.end())
            {
                pick.strokeHalfEdges.push_back(forward);
            }
        }
    }

    return pick;
}

std::vector<int> RegionSplitter::facesWhere(const std::function<bool(const Point&)>& inside) const
{
    std::vector<int> faces;
    if (!valid())
        return faces;

    for (size_t face = 0; face < _map.faces().size(); ++face)
    {
        const int index = static_cast<int>(face);
        if (_map.faces()[face].unbounded || _map.faceFill(index) == -1)
            continue;

        Point point;
        if (_map.interiorPoint(index, point) && inside(point))
            faces.push_back(index);
    }
    return faces;
}

std::vector<Point> RegionSplitter::regionsFilledWith(int fill) const
{
    std::vector<Point> points;
    if (!valid())
        return points;
    for (size_t face = 0; face < _map.faces().size(); ++face)
    {
        const int index = static_cast<int>(face);
        Point point;
        if (!_map.faces()[face].unbounded && _map.faceFill(index) == fill && _map.interiorPoint(index, point))
            points.push_back(point);
    }
    return points;
}

std::vector<int> RegionSplitter::strokesWhere(const std::function<bool(const Point&)>& inside) const
{
    std::vector<int> strokes;
    if (!valid())
        return strokes;

    const std::vector<HalfEdge>& halves = _map.halfEdges();
    for (size_t i = 0; i < halves.size(); ++i)
    {
        const HalfEdge& half = halves[i];
        if (!half.forward || strokeOf(half) == -1)
            continue;

        // Ends and middle all inside: a piece the area's outline cut has its
        // ends on that outline, and the middle decides which side it is on.
        if (inside(half.curve.pointAt(0.5)) &&
            inside(half.curve.pointAt(0.25)) && inside(half.curve.pointAt(0.75)))
        {
            strokes.push_back(static_cast<int>(i));
        }
    }
    return strokes;
}

bool RegionSplitter::splitSet(const std::vector<int>& faces, const std::vector<int>& strokes,
    Shape*& piece, Shape*& remainder) const
{
    piece = nullptr;
    remainder = nullptr;
    if (!valid() || (faces.empty() && strokes.empty()))
        return false;

    const std::set<int> chosen(faces.begin(), faces.end());
    const std::set<int> lifted(strokes.begin(), strokes.end());

    const auto isLifted = [&](const HalfEdge& half, const std::vector<HalfEdge>& halves) {
        const int index = static_cast<int>(&half - &halves[0]);
        return lifted.count(index) > 0 || (half.twin >= 0 && lifted.count(half.twin) > 0);
    };

    // The piece: the chosen fills and strokes, nothing else.
    PlanarMap pieceMap = _map;
    for (size_t face = 0; face < pieceMap.faces().size(); ++face)
    {
        if (chosen.count(static_cast<int>(face)) == 0)
            pieceMap.setFaceFill(static_cast<int>(face), -1);
    }
    piece = cloneShape(_shape, nullptr);
    const std::vector<HalfEdge>& pieceHalves = pieceMap.halfEdges();
    rebuildShapeEdges(*piece, pieceMap, _curves,
        [&](const HalfEdge& half) { return isLifted(half, pieceHalves); });

    // The remainder: everything but.
    PlanarMap restMap = _map;
    for (const int face : chosen)
        restMap.setFaceFill(face, -1);
    remainder = cloneShape(_shape, nullptr);
    const std::vector<HalfEdge>& restHalves = restMap.halfEdges();
    rebuildShapeEdges(*remainder, restMap, _curves,
        [&](const HalfEdge& half) { return !isLifted(half, restHalves); });

    return true;
}

int RegionSplitter::faceAt(const Point& localPos) const
{
    return valid() ? _map.faceAt(localPos) : -1;
}

int RegionSplitter::faceFill(int face) const
{
    return _map.faceFill(face);
}

int RegionSplitter::strokeOf(const RegionPick& pick) const
{
    if (pick.kind != RegionPick::Kind::Stroke || pick.strokeHalfEdges.empty())
        return -1;
    const int index = pick.strokeHalfEdges.front();
    if (index < 0 || index >= static_cast<int>(_map.halfEdges().size()))
        return -1;
    return strokeOf(_map.halfEdges()[index]);
}

Shape* RegionSplitter::withFaceFill(int face, int fillIndex) const
{
    if (!valid() || face < 0 || face >= static_cast<int>(_map.faces().size()))
        return nullptr;

    PlanarMap painted = _map;
    painted.setFaceFill(face, fillIndex);

    Shape* result = cloneShape(_shape, nullptr);
    rebuildShapeEdges(*result, painted, _curves);
    return result;
}

Shape* RegionSplitter::withFacesFill(const std::vector<int>& faces, int fillIndex) const
{
    if (!valid() || faces.empty())
        return nullptr;

    PlanarMap painted = _map;
    for (const int face : faces)
    {
        if (face >= 0 && face < static_cast<int>(_map.faces().size()) && !_map.faces()[face].unbounded)
            painted.setFaceFill(face, fillIndex);
    }

    Shape* result = cloneShape(_shape, nullptr);
    rebuildShapeEdges(*result, painted, _curves);
    return result;
}

std::vector<int> RegionSplitter::boundedFaces() const
{
    std::vector<int> faces;
    if (!valid())
        return faces;
    for (size_t face = 0; face < _map.faces().size(); ++face)
    {
        if (!_map.faces()[face].unbounded)
            faces.push_back(static_cast<int>(face));
    }
    return faces;
}

std::vector<std::vector<Point>> RegionSplitter::faceOutline(int face) const
{
    std::vector<std::vector<Point>> rings;
    if (!valid() || face < 0 || face >= static_cast<int>(_map.faces().size()) || _map.faces()[face].unbounded)
        return rings;

    const auto ringFrom = [&](int start) {
        std::vector<Point> ring;
        for (const int index : _map.cycleFrom(start))
        {
            const Curve& curve = _map.halfEdges()[index].curve;
            if (ring.empty())
                ring.push_back(curve.start());
            if (curve.isLine())
            {
                ring.push_back(curve.end());
                continue;
            }
            constexpr int kSamples = 8;
            for (int i = 1; i <= kSamples; ++i)
                ring.push_back(curve.pointAt(static_cast<double>(i) / kSamples));
        }
        return ring;
    };

    const MapFace& mapFace = _map.faces()[face];
    rings.push_back(ringFrom(mapFace.halfEdge));
    for (const int hole : mapFace.holes)
        rings.push_back(ringFrom(hole));
    return rings;
}

std::vector<int> RegionSplitter::borderCurves(int face) const
{
    std::set<int> curves;
    for (const int half : faceBoundary(face))
        curves.insert(_map.halfEdges()[half].source);
    return std::vector<int>(curves.begin(), curves.end());
}

namespace {

/// A ring's area, unsigned, and the sums its centroid is made from.
void ringMoments(const std::vector<Point>& ring, double& area, double& mx, double& my)
{
    double twice = 0.0;
    double sx = 0.0;
    double sy = 0.0;
    for (size_t i = 0; i < ring.size(); ++i)
    {
        const Point& a = ring[i];
        const Point& b = ring[(i + 1) % ring.size()];
        const double cross = a.x * b.y - b.x * a.y;
        twice += cross;
        sx += (a.x + b.x) * cross;
        sy += (a.y + b.y) * cross;
    }
    // Moments with the ring's own sign, turned positive with its area.
    const double sign = twice < 0.0 ? -1.0 : 1.0;
    area = std::fabs(twice) / 2.0;
    mx = sign * sx / 6.0;
    my = sign * sy / 6.0;
}

} // namespace

double RegionSplitter::faceArea(int face) const
{
    double total = 0.0;
    const std::vector<std::vector<Point>> rings = faceOutline(face);
    for (size_t i = 0; i < rings.size(); ++i)
    {
        double area = 0.0, mx = 0.0, my = 0.0;
        ringMoments(rings[i], area, mx, my);
        total += i == 0 ? area : -area;
    }
    return std::max(0.0, total);
}

Point RegionSplitter::faceCentroid(int face) const
{
    double total = 0.0, sumX = 0.0, sumY = 0.0;
    const std::vector<std::vector<Point>> rings = faceOutline(face);
    for (size_t i = 0; i < rings.size(); ++i)
    {
        double area = 0.0, mx = 0.0, my = 0.0;
        ringMoments(rings[i], area, mx, my);
        const double sign = i == 0 ? 1.0 : -1.0;
        total += sign * area;
        sumX += sign * mx;
        sumY += sign * my;
    }
    if (total <= 1.0e-12)
    {
        Point inside;
        return faceInterior(face, inside) ? inside : Point();
    }
    return Point(sumX / total, sumY / total);
}

bool RegionSplitter::faceInterior(int face, Point& point) const
{
    if (!valid() || face < 0 || face >= static_cast<int>(_map.faces().size()))
        return false;
    return _map.interiorPoint(face, point);
}

Shape* RegionSplitter::withStroke(const RegionPick& pick, int strokeIndex) const
{
    if (!valid() || pick.isEmpty())
        return nullptr;

    std::set<int> affected;
    if (pick.kind == RegionPick::Kind::Fill)
    {
        for (const int half : faceBoundary(pick.face))
        {
            const int forward = forwardOf(half);
            if (forward >= 0)
                affected.insert(forward);
        }
    }
    else
    {
        affected.insert(pick.strokeHalfEdges.begin(), pick.strokeHalfEdges.end());
    }

    const std::vector<HalfEdge>& halves = _map.halfEdges();
    Shape* result = cloneShape(_shape, nullptr);
    rebuildShapeEdges(*result, _map, _curves, nullptr, [&](const HalfEdge& half) {
        const int index = static_cast<int>(&half - &halves[0]);
        const bool hit = affected.count(index) > 0 ||
            (half.twin >= 0 && affected.count(half.twin) > 0);
        return hit ? strokeIndex : kKeepStroke;
    });
    return result;
}

bool RegionSplitter::split(const RegionPick& pick, Shape*& piece, Shape*& remainder) const
{
    piece = nullptr;
    remainder = nullptr;
    if (pick.isEmpty() || !valid())
        return false;

    const std::vector<HalfEdge>& halves = _map.halfEdges();

    // The lifted strokes, as forward half-edges, looked up by either direction.
    std::set<int> lifted(pick.strokeHalfEdges.begin(), pick.strokeHalfEdges.end());
    const auto isLifted = [&](const HalfEdge& half) {
        const int index = static_cast<int>(&half - &halves[0]);
        return lifted.count(index) > 0 || (half.twin >= 0 && lifted.count(half.twin) > 0);
    };

    // The piece keeps the source's whole style table so its indices still
    // mean the same thing; a merge renumbers what it uses anyway.
    piece = cloneShape(_shape, nullptr);
    for (Edge* edge : piece->edges)
        delete edge;
    piece->edges.clear();

    if (pick.kind == RegionPick::Kind::Fill)
    {
        const int fill = _map.faceFill(pick.face);
        for (const int index : faceBoundary(pick.face))
        {
            const HalfEdge& half = halves[index];

            // The half-edge belongs to the face, so the face is on its left:
            // fillStyle1 by the file's convention.
            Edge* edge = new Edge(piece);
            edge->fillStyle1 = fill;
            edge->fillStyle0 = -1;
            edge->strokeStyle = isLifted(half) ? strokeOf(half) : -1;
            edge->paths.push_back(pathFor(edge, half.curve));
            piece->edges.push_back(edge);
        }
    }
    else
    {
        for (const int index : pick.strokeHalfEdges)
        {
            if (index < 0 || index >= static_cast<int>(halves.size()))
                continue;
            const HalfEdge& half = halves[index];

            Edge* edge = new Edge(piece);
            edge->strokeStyle = strokeOf(half);
            edge->paths.push_back(pathFor(edge, half.curve));
            piece->edges.push_back(edge);
        }
    }

    // What is left: the same arrangement with the lifted fill emptied and the
    // lifted strokes dropped, written back out as edges.
    PlanarMap rest = _map;
    if (pick.kind == RegionPick::Kind::Fill)
        rest.setFaceFill(pick.face, -1);

    remainder = cloneShape(_shape, nullptr);
    const std::vector<HalfEdge>& restHalves = rest.halfEdges();
    rebuildShapeEdges(*remainder, rest, _curves, [&](const HalfEdge& half) {
        const int index = static_cast<int>(&half - &restHalves[0]);
        return lifted.count(index) == 0 &&
            !(half.twin >= 0 && lifted.count(half.twin) > 0);
    });

    return true;
}

} // namespace fla
