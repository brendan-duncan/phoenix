#pragma once

#include "../data/point.h"

#include <vector>

namespace fla {

class Layer;
class Shape;
class Transform;

/// Adds the lines of \a shape to \a lines as points, moved by \a to: its
/// strokes, and the edges of its fills too unless \a strokesOnly.
void flatten(const Shape& shape, const Transform& to, bool strokesOnly, std::vector<std::vector<Point>>& lines);

/// A motion guide's path: the stroked lines of a guide layer's shapes,
/// flattened and joined end to end, which a classic tween on a guided layer
/// carries its object along. Places on it are distances along it, from its
/// start. Free of Qt.
class GuidePath
{
public:
    /// Reads the strokes of \a shapes, each placed by its own transform.
    /// Where they do not join up into one line, the longest is kept.
    void build(const std::vector<const Shape*>& shapes);

    /// Builds from lines already flattened, joining them as build does.
    void build(std::vector<std::vector<Point>> lines);

    bool empty() const { return _points.size() < 2; }

    double length() const { return _lengths.empty() ? 0.0 : _lengths.back(); }

    /// How far along the path its nearest point to \a point is.
    double nearest(const Point& point) const;

    /// The point \a distance along the path, held to its ends.
    Point at(double distance) const;

    /// The path's direction \a distance along it, in degrees.
    double angleAt(double distance) const;

    const std::vector<Point>& points() const { return _points; }

private:
    size_t segmentAt(double distance) const;

    std::vector<Point> _points;
    /// How far along the path each point is.
    std::vector<double> _lengths;
};

/// The line on the guide layer \a guide at frame \a at (part of a frame
/// too), as it shows there: part way along a shape tween, the shape in
/// between. Through a tween, and on the keyframe it ends on, the line runs the
/// way it does on the tween's first keyframe. Empty when there is none.
GuidePath guidePathAt(const Layer& guide, double at);

/// Whether a shape tween on \a guide changes its line anywhere from frame
/// \a first to \a last.
bool guideTweens(const Layer& guide, int first, int last);

} // namespace fla
