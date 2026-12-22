#include "test_util.h"

#include "../src/edit/editable_path.h"
#include "../src/edit/point_edit.h"
#include "../src/parser/path_parser.h"
#include "../src/writer/edge_writer.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

using fla::Anchor;
using fla::EditablePath;
using fla::Point;

namespace {

std::unique_ptr<fla::Edge> parseEdge(const std::string& data)
{
    PathParser parser;
    return std::unique_ptr<fla::Edge>(parser.parse(data, nullptr));
}

bool near(double a, double b)
{
    return std::fabs(a - b) < 1.0e-6;
}

bool samePoint(const Point& a, const Point& b)
{
    return near(a.x, b.x) && near(a.y, b.y);
}

} // namespace

TEST(anchor_starts_straight)
{
    Anchor anchor(Point(10.0, 20.0));

    CHECK(!anchor.hasInCurve());
    CHECK(!anchor.hasOutCurve());
    CHECK(samePoint(anchor.inHandle, anchor.position));
}

TEST(anchor_translate_moves_handles_too)
{
    Anchor anchor(Point(10.0, 10.0));
    anchor.outHandle = Point(20.0, 10.0);
    anchor.inHandle = Point(0.0, 10.0);

    anchor.translate(5.0, -3.0);

    CHECK(samePoint(anchor.position, Point(15.0, 7.0)));
    CHECK(samePoint(anchor.outHandle, Point(25.0, 7.0)));
    CHECK(samePoint(anchor.inHandle, Point(5.0, 7.0)));
}

TEST(smooth_anchor_mirrors_its_handles)
{
    Anchor anchor(Point(0.0, 0.0));
    anchor.smooth = true;
    anchor.inHandle = Point(-10.0, 0.0);

    // Dragging the out handle up swings the in handle to stay opposite, keeping
    // its own length.
    anchor.setOutHandle(Point(0.0, 5.0));

    CHECK(samePoint(anchor.outHandle, Point(0.0, 5.0)));
    CHECK(samePoint(anchor.inHandle, Point(0.0, -10.0)));
}

TEST(corner_anchor_leaves_the_other_handle_alone)
{
    Anchor anchor(Point(0.0, 0.0));
    anchor.smooth = false;
    anchor.inHandle = Point(-10.0, 0.0);

    anchor.setOutHandle(Point(0.0, 5.0));

    CHECK(samePoint(anchor.outHandle, Point(0.0, 5.0)));
    // The two sides are independent, which is what makes it a corner.
    CHECK(samePoint(anchor.inHandle, Point(-10.0, 0.0)));
}

TEST(path_of_lines_becomes_straight_anchors)
{
    std::unique_ptr<fla::Edge> edge = parseEdge("!0 0|100 0|100 100");
    CHECK(edge != nullptr);
    if (!edge || edge->paths.empty())
        return;

    const EditablePath path = EditablePath::fromPath(*edge->paths[0]);

    CHECK(path.anchors.size() == 3);
    CHECK(!path.closed);
    if (path.anchors.size() != 3)
        return;

    for (const Anchor& anchor : path.anchors)
    {
        CHECK(!anchor.hasInCurve());
        CHECK(!anchor.hasOutCurve());
    }
    CHECK(samePoint(path.anchors[1].position, Point(5.0, 0.0)));
}

TEST(cubic_splits_into_two_anchor_handles)
{
    // One cubic carries the first anchor's out handle and the second's in
    // handle; the model puts each on the anchor it belongs to.
    std::unique_ptr<fla::Edge> edge = parseEdge("!0 0(100 0 200 100 300 100)");
    CHECK(edge != nullptr);
    if (!edge || edge->paths.empty())
        return;

    const EditablePath path = EditablePath::fromPath(*edge->paths[0]);

    CHECK(path.anchors.size() == 2);
    if (path.anchors.size() != 2)
        return;

    CHECK(samePoint(path.anchors[0].position, Point(0.0, 0.0)));
    CHECK(samePoint(path.anchors[0].outHandle, Point(5.0, 0.0)));
    CHECK(samePoint(path.anchors[1].inHandle, Point(10.0, 5.0)));
    CHECK(samePoint(path.anchors[1].position, Point(15.0, 5.0)));
}

TEST(quadratic_is_raised_to_a_cubic)
{
    std::unique_ptr<fla::Edge> edge = parseEdge("!0 0[60 60 120 0");
    CHECK(edge != nullptr);
    if (!edge || edge->paths.empty())
        return;

    const EditablePath path = EditablePath::fromPath(*edge->paths[0]);
    CHECK(path.anchors.size() == 2);
    if (path.anchors.size() != 2)
        return;

    // Control at (3,3) between (0,0) and (6,0): the cubic controls sit two
    // thirds of the way from each end toward it.
    CHECK(samePoint(path.anchors[0].outHandle, Point(2.0, 2.0)));
    CHECK(samePoint(path.anchors[1].inHandle, Point(4.0, 2.0)));
}

TEST(a_path_ending_where_it_started_is_closed)
{
    std::unique_ptr<fla::Edge> edge = parseEdge("!0 0|100 0|100 100|0 100|0 0");
    CHECK(edge != nullptr);
    if (!edge || edge->paths.empty())
        return;

    const EditablePath path = EditablePath::fromPath(*edge->paths[0]);

    CHECK(path.closed);
    // The repeated final point is the first anchor, not a fifth one.
    CHECK(path.anchors.size() == 4);
}

TEST(anchors_round_trip_back_to_a_path)
{
    const char* sources[] = {
        "!0 0|100 0|100 100",
        "!0 0(100 0 200 100 300 100)",
        "!0 0|100 0|100 100|0 100|0 0",
        "!0 0(100 0 200 100 300 100)|400 100",
    };

    for (const char* source : sources)
    {
        std::unique_ptr<fla::Edge> first = parseEdge(source);
        CHECK(first != nullptr);
        if (!first || first->paths.empty())
            continue;

        const EditablePath path = EditablePath::fromPath(*first->paths[0]);

        fla::Edge rebuilt(nullptr);
        path.applyTo(rebuilt);

        // Reading the rebuilt geometry back must give the same anchors, so an
        // edit that touches nothing changes nothing.
        CHECK(rebuilt.paths.size() == 1);
        if (rebuilt.paths.size() != 1)
            continue;

        const EditablePath again = EditablePath::fromPath(*rebuilt.paths[0]);

        CHECK(again.anchors.size() == path.anchors.size());
        CHECK(again.closed == path.closed);
        if (again.anchors.size() != path.anchors.size())
        {
            std::printf("    source: %s (%d anchors vs %d)\n", source,
                static_cast<int>(path.anchors.size()),
                static_cast<int>(again.anchors.size()));
            continue;
        }

        for (size_t i = 0; i < path.anchors.size(); ++i)
        {
            CHECK(samePoint(again.anchors[i].position, path.anchors[i].position));
            CHECK(samePoint(again.anchors[i].inHandle, path.anchors[i].inHandle));
            CHECK(samePoint(again.anchors[i].outHandle, path.anchors[i].outHandle));
        }
    }
}

TEST(applying_anchors_replaces_what_was_there)
{
    std::unique_ptr<fla::Edge> edge = parseEdge("!0 0|100 0");
    CHECK(edge != nullptr);
    if (!edge)
        return;

    EditablePath path;
    path.anchors.push_back(Anchor(Point(1.0, 2.0)));
    path.anchors.push_back(Anchor(Point(3.0, 4.0)));
    path.applyTo(*edge);

    // One path, not two: the old geometry is gone rather than appended to.
    CHECK(edge->paths.size() == 1);
    if (edge->paths.empty())
        return;
    CHECK(edge->paths[0]->segments.size() == 2);
}

TEST(a_closed_path_writes_its_final_segment_home)
{
    EditablePath path;
    path.anchors.push_back(Anchor(Point(0.0, 0.0)));
    path.anchors.push_back(Anchor(Point(10.0, 0.0)));
    path.anchors.push_back(Anchor(Point(10.0, 10.0)));
    path.closed = true;

    fla::Edge edge(nullptr);
    path.applyTo(edge);

    CHECK(edge.paths.size() == 1);
    if (edge.paths.empty())
        return;

    // Move plus three lines: the last one returns to the start so the outline
    // encloses an area.
    CHECK(edge.paths[0]->segments.size() == 4);
    CHECK(fla::EdgeWriter::writeEdge(edge) == "!0 0|200 0|200 200|0 0");
}

TEST(applying_anchors_leaves_the_edges_other_paths_alone)
{
    // An edge can hold several paths; editing one must not delete the rest.
    std::unique_ptr<fla::Edge> edge = parseEdge("!0 0|100 0!200 200|300 200");
    CHECK(edge != nullptr);
    if (!edge || edge->paths.size() != 2)
    {
        CHECK(edge && edge->paths.size() == 2);
        return;
    }

    EditablePath path;
    path.anchors.push_back(Anchor(Point(1.0, 2.0)));
    path.anchors.push_back(Anchor(Point(3.0, 4.0)));
    path.applyTo(*edge, 1);

    CHECK(edge->paths.size() == 2);
    if (edge->paths.size() != 2)
        return;
    CHECK(fla::EdgeWriter::writeEdge(*edge) == "!0 0|100 0!20 40|60 80");
}

TEST(inserting_a_point_invalidates_imported_geometry_and_keeps_path_styles)
{
    const std::string original = "!0 0S1FS2LS3|400 0";
    auto edge = parseEdge(original);
    CHECK(edge && edge->paths.size() == 1);
    if (!edge || edge->paths.size() != 1)
        return;
    edge->data = original;
    EditablePath path = EditablePath::fromPath(*edge->paths.front());
    CHECK(path.splitSegment(0, 0.5) == 1);
    path.applyTo(*edge);
    CHECK(edge->data.empty());
    CHECK(fla::EdgeWriter::writeEdge(*edge) == "!0 0S1FS2LS3|200 0|400 0");
}

TEST(an_empty_path_clears_the_edge)
{
    std::unique_ptr<fla::Edge> edge = parseEdge("!0 0|100 0");
    CHECK(edge != nullptr);
    if (!edge)
        return;

    EditablePath().applyTo(*edge);
    CHECK(edge->paths.empty());
}

TEST(segment_count_follows_open_or_closed)
{
    EditablePath path;
    CHECK(path.segmentCount() == 0);

    path.anchors.push_back(Anchor(Point(0.0, 0.0)));
    path.anchors.push_back(Anchor(Point(10.0, 0.0)));
    path.anchors.push_back(Anchor(Point(10.0, 10.0)));

    // Three anchors, two joins.
    CHECK(path.segmentCount() == 2);

    // Closing adds the join back to the start.
    path.closed = true;
    CHECK(path.segmentCount() == 3);

    size_t from = 0;
    size_t to = 0;
    CHECK(path.segmentAnchors(2, from, to));
    CHECK(from == 2);
    CHECK(to == 0);
}

TEST(splitting_a_line_puts_a_point_on_it)
{
    EditablePath path;
    path.anchors.push_back(Anchor(Point(0.0, 0.0)));
    path.anchors.push_back(Anchor(Point(10.0, 0.0)));

    const int index = path.splitSegment(0, 0.5);

    CHECK(index == 1);
    CHECK(path.anchors.size() == 3);
    if (path.anchors.size() != 3)
        return;

    CHECK(samePoint(path.anchors[1].position, Point(5.0, 0.0)));
    // A straight segment stays straight.
    CHECK(!path.anchors[1].hasInCurve());
    CHECK(!path.anchors[1].hasOutCurve());
}

TEST(splitting_a_curve_leaves_it_unchanged)
{
    EditablePath path;
    Anchor start(Point(0.0, 0.0));
    start.outHandle = Point(0.0, 10.0);
    Anchor end(Point(10.0, 0.0));
    end.inHandle = Point(10.0, 10.0);
    path.anchors.push_back(start);
    path.anchors.push_back(end);

    // Sample the curve before splitting.
    const EditablePath::PathPoint quarter = path.closestPoint(
        path.closestPoint(Point(2.0, 5.0)).position);

    path.splitSegment(0, 0.5);
    CHECK(path.anchors.size() == 3);
    if (path.anchors.size() != 3)
        return;

    // Subdividing describes the same curve, so a point that was on it still is.
    const EditablePath::PathPoint after = path.closestPoint(quarter.position);
    CHECK(after.valid);
    CHECK(after.distance < 1.0e-6);

    // The inserted anchor is smooth, with handles from the subdivision.
    CHECK(path.anchors[1].smooth);
    CHECK(path.anchors[1].hasInCurve());
    CHECK(path.anchors[1].hasOutCurve());
}

TEST(splitting_rejects_a_segment_that_is_not_there)
{
    EditablePath path;
    path.anchors.push_back(Anchor(Point(0.0, 0.0)));
    path.anchors.push_back(Anchor(Point(10.0, 0.0)));

    CHECK(path.splitSegment(5, 0.5) == -1);
    CHECK(path.anchors.size() == 2);
}

TEST(closest_point_finds_the_nearest_segment)
{
    EditablePath path;
    path.anchors.push_back(Anchor(Point(0.0, 0.0)));
    path.anchors.push_back(Anchor(Point(10.0, 0.0)));
    path.anchors.push_back(Anchor(Point(10.0, 10.0)));

    const EditablePath::PathPoint found = path.closestPoint(Point(9.0, 6.0));

    CHECK(found.valid);
    // Nearest the vertical second segment, not the horizontal first.
    CHECK(found.segment == 1);
    CHECK(std::fabs(found.position.x - 10.0) < 0.6);
}

TEST(removing_an_anchor_joins_its_neighbors)
{
    EditablePath path;
    path.anchors.push_back(Anchor(Point(0.0, 0.0)));
    path.anchors.push_back(Anchor(Point(5.0, 5.0)));
    path.anchors.push_back(Anchor(Point(10.0, 0.0)));

    CHECK(path.removeAnchor(1));
    CHECK(path.anchors.size() == 2);
    if (path.anchors.size() != 2)
        return;
    CHECK(samePoint(path.anchors[1].position, Point(10.0, 0.0)));
}

TEST(removing_refuses_to_destroy_the_path)
{
    EditablePath path;
    path.anchors.push_back(Anchor(Point(0.0, 0.0)));
    path.anchors.push_back(Anchor(Point(10.0, 0.0)));

    // Two anchors is the least that still draws something.
    CHECK(!path.removeAnchor(0));
    CHECK(path.anchors.size() == 2);
    CHECK(!path.removeAnchor(9));
}

TEST(converting_a_corner_grows_handles_through_its_neighbors)
{
    EditablePath path;
    path.anchors.push_back(Anchor(Point(0.0, 0.0)));
    path.anchors.push_back(Anchor(Point(10.0, 0.0)));
    path.anchors.push_back(Anchor(Point(20.0, 0.0)));

    CHECK(path.toggleAnchorSmooth(1));

    const Anchor& anchor = path.anchors[1];
    CHECK(anchor.smooth);
    CHECK(anchor.hasInCurve());
    CHECK(anchor.hasOutCurve());
    // Neighbors are level, so the tangent runs along x and the handles sit
    // opposite each other.
    CHECK(near(anchor.inHandle.y, 0.0));
    CHECK(near(anchor.outHandle.y, 0.0));
    CHECK(anchor.inHandle.x < anchor.position.x);
    CHECK(anchor.outHandle.x > anchor.position.x);
}

TEST(converting_open_endpoints_grows_only_the_handle_on_the_path)
{
    EditablePath path;
    path.anchors = {Anchor(Point(0, 0)), Anchor(Point(30, 15))};
    CHECK(path.toggleAnchorSmooth(0));
    CHECK(!path.anchors[0].hasInCurve());
    CHECK(samePoint(path.anchors[0].outHandle, Point(10, 5)));
    CHECK(path.toggleAnchorSmooth(1));
    CHECK(!path.anchors[1].hasOutCurve());
    CHECK(samePoint(path.anchors[1].inHandle, Point(20, 10)));
    CHECK(path.toggleAnchorSmooth(1));
    CHECK(!path.anchors[1].hasInCurve());
    CHECK(path.anchors[0].hasOutCurve());
}

TEST(converting_a_smooth_point_makes_it_a_corner)
{
    EditablePath path;
    path.anchors.push_back(Anchor(Point(0.0, 0.0)));
    Anchor middle(Point(10.0, 0.0));
    middle.smooth = true;
    middle.inHandle = Point(5.0, 0.0);
    middle.outHandle = Point(15.0, 0.0);
    path.anchors.push_back(middle);
    path.anchors.push_back(Anchor(Point(20.0, 0.0)));

    CHECK(path.toggleAnchorSmooth(1));

    CHECK(!path.anchors[1].smooth);
    CHECK(!path.anchors[1].hasInCurve());
    CHECK(!path.anchors[1].hasOutCurve());
}

TEST(removing_a_curve_point_refits_through_the_gap)
{
    // Two quarter circles of radius 100 meeting at a smooth point on top:
    // the fit through the gap is close to the half circle they made.
    constexpr double k = 0.5522847498 * 100.0;
    EditablePath path;
    Anchor a(Point(0.0, 0.0));
    a.outHandle = Point(0.0, -k);
    Anchor m(Point(100.0, -100.0));
    m.inHandle = Point(100.0 - k, -100.0);
    m.outHandle = Point(100.0 + k, -100.0);
    m.smooth = true;
    Anchor b(Point(200.0, 0.0));
    b.inHandle = Point(200.0, -k);
    path.anchors = {a, m, b};

    CHECK(path.removeAnchor(1));
    CHECK(path.anchors.size() == 2);
    if (path.anchors.size() != 2)
        return;

    // The outer tangents are kept: straight up out of a, straight up into b.
    CHECK(near(path.anchors[0].outHandle.x, 0.0));
    CHECK(path.anchors[0].outHandle.y < -50.0);
    CHECK(near(path.anchors[1].inHandle.x, 200.0));
    CHECK(path.anchors[1].inHandle.y < -50.0);

    // And the curve still passes near where the removed point was.
    const EditablePath::PathPoint nearest = path.closestPoint(Point(100.0, -100.0));
    CHECK(nearest.valid);
    CHECK(nearest.distance < 6.0);
}

TEST(reversing_a_path_swaps_its_handles)
{
    EditablePath path;
    Anchor a(Point(0.0, 0.0));
    a.outHandle = Point(10.0, -10.0);
    Anchor b(Point(50.0, 0.0));
    b.inHandle = Point(40.0, -10.0);
    path.anchors = {a, b};

    const EditablePath back = path.reversed();
    CHECK(back.anchors.size() == 2);
    if (back.anchors.size() != 2)
        return;
    CHECK(samePoint(back.anchors[0].position, Point(50.0, 0.0)));
    CHECK(samePoint(back.anchors[0].outHandle, Point(40.0, -10.0)));
    CHECK(samePoint(back.anchors[1].inHandle, Point(10.0, -10.0)));
}

TEST(transforming_a_path_maps_handles_too)
{
    EditablePath path;
    Anchor a(Point(1.0, 2.0));
    a.outHandle = Point(3.0, 4.0);
    path.anchors = {a};

    fla::Transform t;
    t.m11 = 2.0;
    t.m22 = 2.0;
    t.tx = 10.0;
    t.ty = 20.0;
    const EditablePath moved = path.transformed(t);
    CHECK(samePoint(moved.anchors[0].position, Point(12.0, 24.0)));
    CHECK(samePoint(moved.anchors[0].outHandle, Point(16.0, 28.0)));
}

namespace {

/// A point on the cubic through four control points.
Point bezierAt(const Point& p0, const Point& p1, const Point& p2, const Point& p3, double t)
{
    const double u = 1.0 - t;
    const double a = u * u * u;
    const double b = 3.0 * u * u * t;
    const double c = 3.0 * u * t * t;
    const double d = t * t * t;
    return Point(a * p0.x + b * p1.x + c * p2.x + d * p3.x, a * p0.y + b * p1.y + c * p2.y + d * p3.y);
}

/// The nearest distance from \a point to the cubic by brute force: a dense
/// sweep, then golden-section search around the best sample.
double bruteForceDistance(const Point& p0, const Point& p1, const Point& p2, const Point& p3,
    const Point& point, double& sampled)
{
    const auto distanceAt = [&](double t) {
        const Point at = bezierAt(p0, p1, p2, p3, t);
        return std::hypot(at.x - point.x, at.y - point.y);
    };

    constexpr int kSamples = 100000;
    int bestIndex = 0;
    sampled = distanceAt(0.0);
    for (int i = 1; i <= kSamples; ++i)
    {
        const double distance = distanceAt(static_cast<double>(i) / kSamples);
        if (distance < sampled)
        {
            sampled = distance;
            bestIndex = i;
        }
    }

    double lower = std::max(0.0, (bestIndex - 1.0) / kSamples);
    double upper = std::min(1.0, (bestIndex + 1.0) / kSamples);
    const double ratio = 0.6180339887498949;
    for (int i = 0; i < 200; ++i)
    {
        const double a = upper - ratio * (upper - lower);
        const double b = lower + ratio * (upper - lower);
        if (distanceAt(a) < distanceAt(b))
            upper = b;
        else
            lower = a;
    }
    return std::min(sampled, distanceAt((lower + upper) / 2.0));
}

/// A deterministic stream of numbers in [lo, hi).
struct Numbers
{
    unsigned int state = 12345u;

    double next(double lo, double hi)
    {
        state = state * 1664525u + 1013904223u;
        return lo + (hi - lo) * (static_cast<double>(state >> 8) / 16777216.0);
    }
};

/// Checks closestPoint on a one-segment path against brute force at a spread
/// of points around it.
void checkAgainstBruteForce(const Point& p0, const Point& p1, const Point& p2, const Point& p3, Numbers& numbers)
{
    EditablePath path;
    Anchor start(p0);
    start.outHandle = p1;
    Anchor end(p3);
    end.inHandle = p2;
    path.anchors.push_back(start);
    path.anchors.push_back(end);

    for (int i = 0; i < 12; ++i)
    {
        const Point point(numbers.next(-60.0, 160.0), numbers.next(-60.0, 160.0));
        const EditablePath::PathPoint found = path.closestPoint(point);
        CHECK(found.valid);

        double sampled = 0.0;
        const double exact = bruteForceDistance(p0, p1, p2, p3, point, sampled);
        CHECK(std::fabs(found.distance - exact) < 1.0e-6);
        CHECK(found.distance <= sampled + 1.0e-12);

        // The answer is a point of the curve at the parameter given.
        const Point at = bezierAt(p0, p1, p2, p3, found.t);
        CHECK(std::hypot(at.x - found.position.x, at.y - found.position.y) < 1.0e-9);
    }
}

} // namespace

TEST(closest_point_on_a_quadratic_is_exact)
{
    Numbers numbers;
    for (int curve = 0; curve < 25; ++curve)
    {
        const Point p0(numbers.next(0.0, 100.0), numbers.next(0.0, 100.0));
        const Point control(numbers.next(-50.0, 150.0), numbers.next(-50.0, 150.0));
        const Point p3(numbers.next(0.0, 100.0), numbers.next(0.0, 100.0));

        // Raised to a cubic, as a quadratic read from a file is.
        const Point p1(p0.x + 2.0 / 3.0 * (control.x - p0.x), p0.y + 2.0 / 3.0 * (control.y - p0.y));
        const Point p2(p3.x + 2.0 / 3.0 * (control.x - p3.x), p3.y + 2.0 / 3.0 * (control.y - p3.y));
        checkAgainstBruteForce(p0, p1, p2, p3, numbers);
    }
}

TEST(closest_point_on_a_cubic_is_exact)
{
    Numbers numbers;
    for (int curve = 0; curve < 25; ++curve)
    {
        const Point p0(numbers.next(0.0, 100.0), numbers.next(0.0, 100.0));
        const Point p1(numbers.next(-50.0, 150.0), numbers.next(-50.0, 150.0));
        const Point p2(numbers.next(-50.0, 150.0), numbers.next(-50.0, 150.0));
        const Point p3(numbers.next(0.0, 100.0), numbers.next(0.0, 100.0));
        checkAgainstBruteForce(p0, p1, p2, p3, numbers);
    }

    // An S bend and a loop, where the distance dips more than once.
    checkAgainstBruteForce(Point(0.0, 0.0), Point(100.0, 0.0), Point(0.0, 100.0), Point(100.0, 100.0), numbers);
    checkAgainstBruteForce(Point(0.0, 50.0), Point(150.0, 120.0), Point(-50.0, 120.0), Point(100.0, 50.0), numbers);
}

TEST(closest_point_on_a_curve_from_on_it_and_below_it)
{
    // A point on the curve is found at no distance.
    EditablePath path;
    Anchor start(Point(0.0, 0.0));
    start.outHandle = Point(0.0, 10.0);
    Anchor end(Point(10.0, 0.0));
    end.inHandle = Point(10.0, 10.0);
    path.anchors.push_back(start);
    path.anchors.push_back(end);
    const EditablePath::PathPoint on = path.closestPoint(Point(5.0, 7.5));
    CHECK(on.valid);
    CHECK(on.distance < 1.0e-12);
    CHECK(std::fabs(on.t - 0.5) < 1.0e-9);

    // Below the arc the two ends tie as nearest, and one of them is taken.
    const EditablePath::PathPoint center = path.closestPoint(Point(5.0, -100.0));
    CHECK(center.valid);
    CHECK(std::fabs(center.t - 0.0) < 1.0e-9 || std::fabs(center.t - 1.0) < 1.0e-9);
}

TEST(soft_selection_follows_length_across_edges_and_stops_at_pins_and_corners)
{
    using namespace fla::points;
    std::vector<Part> parts(3);
    parts[0].before.anchors = {Anchor({0,0}),Anchor({10,0}),Anchor({30,0})};
    parts[1].before.anchors = {Anchor({40,10}),Anchor({40,0}),Anchor({30,0})};
    parts[2].before.anchors = {Anchor({0,1}),Anchor({10,1})};
    parts[0].selected = {1};
    Options opt;
    opt.soft = true;
    opt.radius = 40;
    opt.falloff = Falloff::Linear;
    plan(parts,opt);
    for (auto& p : parts)
        move(p,opt,0,20);
    CHECK(near(parts[0].after.anchors[0].position.y,15));
    CHECK(near(parts[0].after.anchors[1].position.y,20));
    CHECK(near(parts[0].after.anchors[2].position.y,10));
    CHECK(near(parts[1].after.anchors[2].position.y,10));
    CHECK(near(parts[1].after.anchors[1].position.y,0));
    CHECK(near(parts[2].after.anchors[1].position.y,1));
    opt.direction = Direction::Next;
    parts[1].before.anchors[2].pinned = true;
    plan(parts,opt);
    CHECK(near(parts[0].weights[0],0));
    CHECK(near(parts[0].weights[2],0));
    CHECK(near(parts[1].weights[2],0));
}

TEST(soft_selection_is_optional_and_does_not_stack_overlapping_influences)
{
    using namespace fla::points;
    std::vector<Part> parts(1);
    auto& part = parts.front();
    part.before.anchors = {Anchor({0,0}),Anchor({10,0}),Anchor({20,0})};
    part.selected = {0,2};
    Options opt;
    plan(parts,opt);
    CHECK(near(part.weights[1],0));
    opt.soft = true;
    opt.radius = 20;
    plan(parts,opt);
    CHECK(near(part.weights[1],0.5));
    for (auto curve : {Falloff::Smooth,Falloff::Linear,Falloff::Sharp,Falloff::Bell})
    {
        CHECK(near(influence(0,curve),1));
        CHECK(near(influence(1,curve),0));
        CHECK(influence(0.3,curve)>influence(0.7,curve));
    }
}

TEST(point_modes_persist_and_auto_handles_follow_neighbors)
{
    using namespace fla::points;
    EditablePath path;
    path.anchors = {Anchor({0,0}),Anchor({10,0}),Anchor({20,0})};
    setMode(path,1,Anchor::Mode::Symmetric);
    path.anchors[1].setOutHandle({13,5});
    CHECK(samePoint(path.anchors[1].inHandle,{7,-5}));
    setMode(path,1,Anchor::Mode::Broken);
    path.anchors[1].setOutHandle({16,0});
    CHECK(samePoint(path.anchors[1].inHandle,{7,-5}));
    path.anchors[0].pinned = true;
    fla::Edge e(nullptr);
    path.applyTo(e);
    auto again = EditablePath::fromPath(*e.paths.front());
    CHECK(equivalent(path,again));
    CHECK(!again.anchors[1].smooth);
    setMode(again,1,Anchor::Mode::Auto);
    again.anchors[2].translate(0,10);
    updateAuto(again);
    CHECK(again.anchors[1].inHandle.y < 0);
    CHECK(again.anchors[1].outHandle.y > 0);
}

TEST(point_mirror_and_area_compensation_keep_the_grab_fixed)
{
    using namespace fla::points;
    std::vector<Part> parts(1);
    auto& p = parts.front();
    p.before.anchors = {Anchor({0,0}),Anchor({20,0}),Anchor({20,20}),Anchor({0,20})};
    p.before.closed = true;
    p.selected = {0};
    Options opt;
    opt.mirror = true;
    opt.axis = 10;
    plan(parts,opt);
    move(p,opt,-2,1);
    CHECK(samePoint(p.after.anchors[1].position,{22,1}));
    opt.keepArea = true;
    move(p,opt,-2,1);
    CHECK(samePoint(p.after.anchors[0].position,{-2,1}));
    CHECK(std::abs(area(p.before)-area(p.after)) < 0.02);
}

TEST(point_cleanup_rounds_simplifies_and_slides_locally)
{
    using namespace fla::points;
    EditablePath path;
    path.anchors = {Anchor({0,0}),Anchor({10,0}),Anchor({10,10})};
    CHECK(fla::points::round(path,1,2));
    CHECK(path.anchors.size()==4);
    CHECK(samePoint(path.anchors[1].position,{8,0}));
    CHECK(samePoint(path.anchors[2].position,{10,2}));
    CHECK(path.anchors[2].hasInCurve());
    path.anchors = {Anchor({0,0}),Anchor({10,0.1}),Anchor({20,0})};
    CHECK(!slide(path,1,0.3));
    relax(path,{1},0.5);
    CHECK(near(path.anchors[1].position.y,0.05));
    simplify(path,{1},0.1);
    CHECK(path.anchors.size()==2);
    path.anchors.front().outHandle = {3,15};
    path.anchors.back().inHandle = {18,12};
    const auto curve = path;
    CHECK(path.splitSegment(0,0.4)==1);
    CHECK(slide(path,1,0.8));
    CHECK(curve.closestPoint(path.anchors[1].position).distance < 1e-5);
}

TEST(reshape_brush_respects_radius_and_pinned_points)
{
    using namespace fla::points;
    Part p;
    p.before.anchors = {Anchor({0,0}),Anchor({10,5}),Anchor({20,0})};
    p.before.anchors[0].pinned = true;
    p.after = p.before;
    Options opt;
    opt.radius = 15;
    brush(p,opt,Brush::Push,{5,0},0,10,1);
    CHECK(samePoint(p.after.anchors[0].position,{0,0}));
    CHECK(p.after.anchors[1].position.y>5);
    CHECK(samePoint(p.after.anchors[2].position,{20,0}));
    brush(p,opt,Brush::Smooth,p.after.anchors[1].position,1,0,1);
    CHECK(p.after.anchors[1].hasInCurve());
}
