#include "test_util.h"
#include "../src/data/symbol_instance.h"
#include "../src/data/linear_gradient.h"
#include "../src/data/stroke_style.h"
#include "../src/edit/command_stack.h"
#include "../src/edit/element_commands.h"
#include "../src/data/frame.h"
#include "../src/data/shape.h"
#include "../src/edit/transform_blend.h"

#include "../src/data/shape.h"
#include "../src/data/solid_color.h"
#include "../src/edit/shape_transform.h"
#include "../src/parser/path_parser.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

using fla::Point;
using fla::Shape;
using fla::Transform;

namespace {

/// A filled rectangle, in twips, carrying the edge text it was built from --
/// which is what the writer prefers when it has not been invalidated.
std::unique_ptr<Shape> rectangle(int left, int top, int right, int bottom)
{
    std::unique_ptr<Shape> shape(new Shape(nullptr));

    fla::SolidColor* fill = new fla::SolidColor(shape.get());
    fill->color[3] = 255;
    shape->fills.push_back(fill);
    shape->fillsMap[1] = fill;

    char data[160];
    std::snprintf(data, sizeof(data), "!%d %d|%d %d|%d %d|%d %d|%d %d",
        left, top, right, top, right, bottom, left, bottom, left, top);

    PathParser parser;
    fla::Edge* edge = parser.parse(data, shape.get());
    if (edge)
    {
        edge->fillStyle1 = 1;
        edge->data = data;
        shape->edges.push_back(edge);
    }

    shape->localBounds = fla::Rect(Point(left, top), Point(right, bottom));
    shape->bounds = shape->localBounds;
    return shape;
}

/// Every point in a shape's geometry, in order.
std::vector<Point> points(const Shape& shape)
{
    std::vector<Point> found;
    for (const fla::Edge* edge : shape.edges)
    {
        for (const fla::Path* path : edge->paths)
        {
            for (const fla::PathSegment* segment : path->segments)
            {
                for (const Point& point : segment->points)
                    found.push_back(point);
            }
        }
    }
    return found;
}

} // namespace

TEST(bake_transform_leaves_an_untransformed_shape_alone)
{
    std::unique_ptr<Shape> shape = rectangle(0, 0, 100, 200);
    const std::vector<Point> before = points(*shape);

    fla::bakeTransform(*shape);

    const std::vector<Point> after = points(*shape);
    CHECK(before.size() == after.size());
    for (size_t i = 0; i < before.size() && i < after.size(); ++i)
    {
        CHECK_NEAR(before[i].x, after[i].x);
        CHECK_NEAR(before[i].y, after[i].y);
    }
}

/// An untouched shape keeps the text it was read with, which round-trips
/// exactly. Only one that actually moved has to give that up.
TEST(bake_transform_keeps_edge_text_when_there_is_nothing_to_do)
{
    std::unique_ptr<Shape> shape = rectangle(0, 0, 100, 200);

    fla::bakeTransform(*shape);

    CHECK(!shape->edges.empty());
    CHECK(!shape->edges[0]->data.empty());
}

TEST(bake_transform_moves_the_points_by_a_translation)
{
    std::unique_ptr<Shape> shape = rectangle(0, 0, 100, 200);
    const std::vector<Point> before = points(*shape);

    shape->transform = Transform::fromTranslate(40.0, -25.0);
    fla::bakeTransform(*shape);

    const std::vector<Point> after = points(*shape);
    CHECK(before.size() == after.size());
    for (size_t i = 0; i < before.size() && i < after.size(); ++i)
    {
        CHECK_NEAR(after[i].x, before[i].x + 40.0);
        CHECK_NEAR(after[i].y, before[i].y - 25.0);
    }
}

TEST(bake_transform_leaves_the_transform_as_the_identity)
{
    std::unique_ptr<Shape> shape = rectangle(0, 0, 100, 200);
    shape->transform = Transform::fromTranslate(40.0, -25.0);

    fla::bakeTransform(*shape);

    CHECK_NEAR(shape->transform.m11, 1.0);
    CHECK_NEAR(shape->transform.m12, 0.0);
    CHECK_NEAR(shape->transform.m21, 0.0);
    CHECK_NEAR(shape->transform.m22, 1.0);
    CHECK_NEAR(shape->transform.tx, 0.0);
    CHECK_NEAR(shape->transform.ty, 0.0);
}

/// The writer prefers the text an edge was read with, so an edge whose points
/// have moved has to stop offering it -- otherwise saving would write the
/// geometry back exactly where it used to be.
TEST(bake_transform_drops_the_stale_edge_text)
{
    std::unique_ptr<Shape> shape = rectangle(0, 0, 100, 200);
    CHECK(!shape->edges[0]->data.empty());

    shape->transform = Transform::fromTranslate(40.0, -25.0);
    fla::bakeTransform(*shape);

    CHECK(shape->edges[0]->data.empty());
}

TEST(bake_transform_carries_the_bounds_across)
{
    std::unique_ptr<Shape> shape = rectangle(0, 0, 100, 200);

    shape->transform = Transform::fromTranslate(40.0, -25.0);
    fla::bakeTransform(*shape);

    CHECK_NEAR(shape->localBounds.topLeft.x, 40.0);
    CHECK_NEAR(shape->localBounds.topLeft.y, -25.0);
    CHECK_NEAR(shape->localBounds.bottomRight.x, 140.0);
    CHECK_NEAR(shape->localBounds.bottomRight.y, 175.0);
    CHECK_NEAR(shape->bounds.topLeft.x, shape->localBounds.topLeft.x);
    CHECK_NEAR(shape->bounds.bottomRight.y, shape->localBounds.bottomRight.y);
}

TEST(bake_transform_handles_scale)
{
    std::unique_ptr<Shape> shape = rectangle(0, 0, 100, 200);
    const std::vector<Point> before = points(*shape);

    shape->transform = Transform::fromScale(2.0, 0.5);
    fla::bakeTransform(*shape);

    const std::vector<Point> after = points(*shape);
    for (size_t i = 0; i < before.size() && i < after.size(); ++i)
    {
        CHECK_NEAR(after[i].x, before[i].x * 2.0);
        CHECK_NEAR(after[i].y, before[i].y * 0.5);
    }
}

/// Baking must agree with what the renderer would have drawn, or a shape would
/// jump the moment it merged. Rotation is where a transposed matrix would show
/// up, which the shear terms of a translation or a scale cannot catch.
TEST(bake_transform_matches_transforming_each_point)
{
    std::unique_ptr<Shape> shape = rectangle(0, 0, 100, 200);
    const std::vector<Point> before = points(*shape);

    const Transform rotation = Transform::fromRotation(30.0);
    shape->transform = rotation;
    fla::bakeTransform(*shape);

    const std::vector<Point> after = points(*shape);
    CHECK(before.size() == after.size());
    for (size_t i = 0; i < before.size() && i < after.size(); ++i)
    {
        const Point expected = before[i].transformed(rotation);
        CHECK_NEAR(after[i].x, expected.x);
        CHECK_NEAR(after[i].y, expected.y);
    }
}

TEST(warp_shape_moves_every_point_through_the_map)
{
    std::unique_ptr<Shape> shape = rectangle(0, 0, 100, 200);
    const std::vector<Point> before = points(*shape);
    CHECK(!shape->edges.empty() && !shape->edges[0]->data.empty());

    fla::warpShape(*shape, [](const Point& p) { return Point(p.x * 2.0, p.y + 10.0); });

    const std::vector<Point> after = points(*shape);
    CHECK(before.size() == after.size());
    for (size_t i = 0; i < before.size() && i < after.size(); ++i)
    {
        CHECK_NEAR(after[i].x, before[i].x * 2.0);
        CHECK_NEAR(after[i].y, before[i].y + 10.0);
    }

    // The edge text would save the old points, so it is gone; the bounds
    // are measured from the new points, which the parser read in pixels
    // (the rectangle was given in twips, so 100 by 200 is 5 by 10).
    CHECK(shape->edges[0]->data.empty());
    CHECK_NEAR(shape->localBounds.topLeft.x, 0.0);
    CHECK_NEAR(shape->localBounds.topLeft.y, 10.0);
    CHECK_NEAR(shape->localBounds.bottomRight.x, 10.0);
    CHECK_NEAR(shape->localBounds.bottomRight.y, 20.0);
}

TEST(prepare_for_warp_cuts_lines_into_cubics)
{
    // A 5 by 10 pixel rectangle (twips in the helper): sides of 5 and 10.
    std::unique_ptr<Shape> shape = rectangle(0, 0, 100, 200);
    fla::prepareForWarp(*shape, 4.0);

    int cubics = 0;
    int lines = 0;
    for (const fla::Edge* edge : shape->edges)
    {
        for (const fla::Path* path : edge->paths)
        {
            for (const fla::PathSegment* segment : path->segments)
            {
                if (segment->command == fla::PathSegment::Command::Cubic)
                    ++cubics;
                if (segment->command == fla::PathSegment::Command::Line)
                    ++lines;
            }
        }
    }
    // Sides of 5 become two pieces, sides of 10 three: ten cubics in all.
    CHECK(lines == 0);
    CHECK(cubics == 10);
    CHECK(shape->edges[0]->data.empty());

    // The pieces still trace the rectangle: every point stays on its edge.
    for (const Point& point : points(*shape))
    {
        const bool onVertical = std::fabs(point.x) < 1.0e-9 || std::fabs(point.x - 5.0) < 1.0e-9;
        const bool onHorizontal = std::fabs(point.y) < 1.0e-9 || std::fabs(point.y - 10.0) < 1.0e-9;
        CHECK(onVertical || onHorizontal);
    }
}

#include "../src/edit/transform_blend.h"

namespace {

fla::Transform rotation(double degrees, double scale = 1.0)
{
    const double radians = degrees * 3.14159265358979323846 / 180.0;
    fla::Transform m;
    m.m11 = scale * std::cos(radians);
    m.m12 = scale * std::sin(radians);
    m.m21 = -scale * std::sin(radians);
    m.m22 = scale * std::cos(radians);
    return m;
}

bool near(double a, double b)
{
    return std::fabs(a - b) < 1.0e-6;
}

} // namespace

TEST(tween_blends_rotation_without_shrinking)
{
    // Half way from upright to a quarter turn is an eighth of a turn at full
    // size. Blending the entries would give a matrix of scale cos(45).
    const fla::Transform mid = fla::blendTransforms(rotation(0.0), rotation(90.0), 0.5);
    const fla::Transform expected = rotation(45.0);
    CHECK(near(mid.m11, expected.m11));
    CHECK(near(mid.m12, expected.m12));
    CHECK(near(mid.m21, expected.m21));
    CHECK(near(mid.m22, expected.m22));
    CHECK(near(std::hypot(mid.m11, mid.m12), 1.0));
}

TEST(tween_turns_the_short_way_round)
{
    // From 350 to 10 degrees goes through 0, not back through 180.
    const fla::Transform mid = fla::blendTransforms(rotation(350.0), rotation(10.0), 0.5);
    const fla::Transform expected = rotation(0.0);
    CHECK(near(mid.m11, expected.m11));
    CHECK(near(mid.m12, expected.m12));
}

TEST(tween_blends_scale_and_position_linearly)
{
    fla::Transform from = rotation(0.0, 1.0);
    from.tx = 0.0;
    from.ty = 0.0;
    fla::Transform to = rotation(0.0, 3.0);
    to.tx = 100.0;
    to.ty = 50.0;
    const fla::Transform mid = fla::blendTransforms(from, to, 0.5);
    CHECK(near(mid.m11, 2.0));
    CHECK(near(mid.m22, 2.0));
    CHECK(near(mid.tx, 50.0));
    CHECK(near(mid.ty, 25.0));
}

TEST(tween_keeps_a_mirrored_keyframe_mirrored)
{
    fla::Transform flipped;
    flipped.m11 = 1.0;
    flipped.m22 = -1.0;
    const fla::Transform same = fla::blendTransforms(flipped, flipped, 0.5);
    CHECK(near(same.m11, 1.0));
    CHECK(near(same.m22, -1.0));
    CHECK(near(same.m12, 0.0));
    CHECK(near(same.m21, 0.0));
}

TEST(tween_turns_the_way_it_is_told)
{
    // Told to go counter-clockwise from 0 to 90, the tween goes the long way
    // round through -135 at the half way point; clockwise with one extra turn
    // it passes 225.
    const fla::Transform ccw = fla::blendTransforms(rotation(0.0), rotation(90.0), 0.5,
        fla::TweenRotation::CounterClockwise);
    const fla::Transform ccwExpected = rotation(-135.0);
    CHECK(near(ccw.m11, ccwExpected.m11));
    CHECK(near(ccw.m12, ccwExpected.m12));

    const fla::Transform cw = fla::blendTransforms(rotation(0.0), rotation(90.0), 0.5,
        fla::TweenRotation::Clockwise, 1);
    const fla::Transform cwExpected = rotation(225.0);
    CHECK(near(cw.m11, cwExpected.m11));
    CHECK(near(cw.m12, cwExpected.m12));

    // Clockwise with no extra turns between equal angles stays put.
    const fla::Transform same = fla::blendTransforms(rotation(30.0), rotation(30.0), 0.5,
        fla::TweenRotation::Clockwise);
    CHECK(near(same.m12, rotation(30.0).m12));
}

TEST(tween_blends_color_transforms)
{
    fla::ColorTransform from;
    fla::ColorTransform to;
    to.alphaMultiplier = 0.0;
    to.tintMultiplier = 1.0;
    to.tintColor[0] = 200;
    to.brightness = -0.5;
    to.redOffset = 100;

    const fla::ColorTransform mid = fla::blendColorTransforms(from, to, 0.5);
    CHECK(near(mid.alphaMultiplier, 0.5));
    CHECK(near(mid.tintMultiplier, 0.5));
    CHECK(mid.tintColor[0] == 100);
    CHECK(near(mid.brightness, -0.25));
    CHECK(mid.redOffset == 50);
    CHECK(near(fla::blendColorTransforms(from, to, 0.0).alphaMultiplier, 1.0));
    CHECK(near(fla::blendColorTransforms(from, to, 1.0).alphaMultiplier, 0.0));
}

TEST(rotate_none_blends_the_matrix_without_turning)
{
    // A quarter turn with Rotate None does not turn: half way, the matrix
    // is half of each, which squashes rather than rotates.
    const fla::Transform from(1.0, 0.0, 0.0, 1.0, 0.0, 0.0);
    const fla::Transform to(0.0, 1.0, -1.0, 0.0, 10.0, 0.0);
    const fla::Transform half = fla::blendTransforms(from, to, 0.5, fla::TweenRotation::None);
    CHECK_NEAR(half.m11, 0.5);
    CHECK_NEAR(half.m12, 0.5);
    CHECK_NEAR(half.m21, -0.5);
    CHECK_NEAR(half.m22, 0.5);
    CHECK_NEAR(half.tx, 5.0);
    // Auto turns it, keeping its size.
    const fla::Transform turned = fla::blendTransforms(from, to, 0.5);
    CHECK_NEAR(turned.m11 * turned.m11 + turned.m12 * turned.m12, 1.0);
}

TEST(classic_tween_elements_pair_as_animate_pairs_them)
{
    fla::Frame from(nullptr);
    fla::Frame to(nullptr);
    const auto instance = [](fla::Frame& frame, const char* name) {
        auto* element = new fla::SymbolInstance(&frame);
        element->libraryItemName = name;
        frame.elements.push_back(element);
    };
    // The end keyframe has the same two symbols in the other order, and a
    // shape that does not tween.
    instance(from, "Wheel");
    instance(from, "Body");
    from.elements.push_back(new fla::Shape(&from));
    instance(to, "Body");
    instance(to, "Wheel");
    to.elements.push_back(new fla::Shape(&to));
    const std::vector<int> pairs = fla::pairTweenElements(from.elements, to.elements);
    CHECK(pairs.size() == 3 && pairs[0] == 1 && pairs[1] == 0 && pairs[2] == -1);

    // A lone symbol swapped for another still tweens.
    fla::Frame a(nullptr);
    fla::Frame b(nullptr);
    instance(a, "Head");
    instance(b, "Head copy");
    CHECK(fla::pairTweenElements(a.elements, b.elements) == std::vector<int>{0});
}

TEST(bake_transform_keeps_a_mirrored_shape_looking_the_same)
{
    std::unique_ptr<Shape> shape = rectangle(0, 0, 2000, 1000);
    auto* gradient = new fla::LinearGradient(shape.get());
    gradient->transform = Transform(0.05, 0.0, 0.0, 0.05, 50.0, 25.0);
    shape->fills.push_back(gradient);
    shape->fillsMap[2] = gradient;
    const auto stroke = [&shape](int index, const char* scaleMode) {
        auto* style = new fla::SolidStroke(shape.get());
        style->weight = 4.0;
        style->scaleMode = scaleMode;
        shape->strokes.push_back(style);
        shape->strokesMap[index] = style;
        return style;
    };
    const fla::StrokeStyle* scaled = stroke(1, "normal");
    const fla::StrokeStyle* fixed = stroke(2, "none");
    shape->transform = Transform(-3.0, 0.0, 0.0, 3.0, 640.0, 10.0);

    fla::bakeTransform(*shape);
    // What was on the right of an edge is on its left.
    CHECK(shape->edges[0]->fillStyle0 == 1 && shape->edges[0]->fillStyle1 == -1);
    CHECK_NEAR(scaled->weight, 12.0);
    CHECK_NEAR(fixed->weight, 4.0);
    CHECK_NEAR(gradient->transform.m11, -0.15);
    CHECK_NEAR(gradient->transform.m22, 0.15);
    CHECK_NEAR(gradient->transform.tx, 640.0 - 150.0);
    CHECK_NEAR(gradient->transform.ty, 85.0);
}

TEST(bake_transform_command_is_undone_past_an_earlier_move)
{
    std::unique_ptr<Shape> shape = rectangle(0, 0, 100, 100);
    fla::CommandStack stack;
    const Transform still;
    const Transform moved(1.0, 0.0, 0.0, 1.0, 30.0, 0.0);
    stack.push(fla::CommandPtr(new fla::SetElementTransformCommand(shape.get(), still, moved, "Move")));
    const std::vector<Point> before = points(*shape);
    CHECK(fla::BakeTransformCommand::needed(*shape));
    stack.push(fla::CommandPtr(new fla::BakeTransformCommand(shape.get())));
    CHECK(!fla::BakeTransformCommand::needed(*shape));
    CHECK_NEAR(points(*shape)[0].x, before[0].x + 30.0);
    stack.undo();
    CHECK_NEAR(points(*shape)[0].x, before[0].x);
    CHECK_NEAR(shape->transform.tx, 30.0);
    stack.undo();
    CHECK_NEAR(shape->transform.tx, 0.0);
    stack.redo();
    stack.redo();
    CHECK_NEAR(points(*shape)[0].x, before[0].x + 30.0);
    CHECK_NEAR(shape->transform.tx, 0.0);
}
