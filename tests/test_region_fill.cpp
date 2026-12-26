#include "test_util.h"

#include "../src/data/frame.h"
#include "../src/data/layer.h"
#include "../src/data/shape.h"
#include "../src/data/solid_color.h"
#include "../src/data/stroke_style.h"
#include "../src/data/timeline.h"
#include "../src/edit/brush_material.h"
#include "../src/edit/brush_texture.h"
#include "../src/edit/drawing_style.h"
#include "../src/edit/region_fill.h"
#include "../src/edit/region_split.h"
#include "../src/edit/shape_merge.h"
#include "../src/parser/path_parser.h"

#include <cmath>
#include <memory>
#include <string>
#include <vector>

using fla::Point;
using fla::RegionSplitter;
using fla::Shape;
namespace regionfill = fla::regionfill;

namespace {

/// Line art: strokes only, along each polyline (in pixels), moved by
/// \a dx, \a dy.
Shape* lineArt(fla::DOMElement* parent, const std::vector<std::vector<Point>>& lines, double dx = 0.0, double dy = 0.0)
{
    Shape* shape = new Shape(parent);
    fla::SolidStroke* stroke = new fla::SolidStroke(shape);
    stroke->weight = 1.0;
    stroke->fill = new fla::SolidColor(stroke);
    shape->strokes.push_back(stroke);
    shape->strokesMap[1] = stroke;
    PathParser parser;
    for (const std::vector<Point>& line : lines)
    {
        std::string text;
        for (size_t i = 0; i < line.size(); ++i)
        {
            text += i == 0 ? "!" : "|";
            text += std::to_string(static_cast<int>(std::lround((line[i].x + dx) * 20.0))) + " " +
                    std::to_string(static_cast<int>(std::lround((line[i].y + dy) * 20.0)));
        }
        fla::Edge* edge = parser.parse(text.c_str(), shape);
        if (!edge)
            continue;
        edge->fillStyle0 = -1;
        edge->fillStyle1 = -1;
        edge->strokeStyle = 1;
        shape->edges.push_back(edge);
    }
    return shape;
}

/// Three cells in a row, each 100 pixels square: 0..300 by 0..100.
std::vector<std::vector<Point>> threeCells()
{
    return {
        {Point(0, 0), Point(300, 0), Point(300, 100), Point(0, 100), Point(0, 0)},
        {Point(100, 0), Point(100, 100)},
        {Point(200, 0), Point(200, 100)},
    };
}

/// A square 0..size each way and, well away, a small square 300..320.
std::vector<std::vector<Point>> squareAndSpeck(double size)
{
    return {
        {Point(0, 0), Point(size, 0), Point(size, size), Point(0, size), Point(0, 0)},
        {Point(300, 0), Point(320, 0), Point(320, 20), Point(300, 20), Point(300, 0)},
    };
}

fla::DrawingStyle red()
{
    fla::DrawingStyle style;
    style.hasFill = true;
    style.fillColor[0] = 255;
    style.fillColor[1] = 0;
    style.fillColor[2] = 0;
    style.fillColor[3] = 255;
    return style;
}

/// The fill painting the region at \a at, or -1.
int fillAt(const Shape& shape, const Point& at)
{
    RegionSplitter regions(shape);
    const int face = regions.faceAt(at);
    return face < 0 ? -2 : regions.faceFill(face);
}

/// A keyframe at \a index holding \a shape.
fla::Frame* keyframe(fla::Layer* layer, int index, int duration, Shape* shape)
{
    fla::Frame* frame = new fla::Frame(layer);
    frame->index = index;
    frame->duration = duration;
    shape->parent = frame;
    frame->elements.push_back(shape);
    layer->frames.push_back(frame);
    return frame;
}

} // namespace

TEST(region_fill_scribble_takes_every_region_it_passes_over)
{
    std::unique_ptr<Shape> shape(lineArt(nullptr, threeCells()));
    RegionSplitter regions(*shape);
    CHECK(regions.boundedFaces().size() == 3);

    // Across the first two cells, then all three.
    std::vector<int> two = regionfill::facesAlong(regions, {Point(50, 50), Point(150, 60)}, 2.0);
    CHECK(two.size() == 2);
    CHECK(two.size() == 2 && two[0] == regions.faceAt(Point(20, 20)) && two[1] == regions.faceAt(Point(180, 80)));
    // A wiggle back and forth still takes each once.
    std::vector<int> all = regionfill::facesAlong(regions,
        {Point(50, 50), Point(250, 50), Point(40, 40), Point(260, 70)}, 2.0);
    CHECK(all.size() == 3);
    // Outside the art there is nothing to take.
    CHECK(regionfill::facesAlong(regions, {Point(-50, -50), Point(-10, 300)}, 2.0).empty());

    // Painted in one go: the two cells take the fill, the third stays empty.
    fla::DrawingStyle style = red();
    std::unique_ptr<Shape> working(fla::cloneShape(*shape, nullptr));
    RegionSplitter divided(*working);
    const int fill = regionfill::ensureFill(*working, style);
    CHECK(fill >= 1);
    std::unique_ptr<Shape> after(divided.withFacesFill(regionfill::facesAlong(divided, {Point(50, 50), Point(150, 60)}, 2.0), fill));
    CHECK(after != nullptr);
    if (after)
    {
        CHECK(fillAt(*after, Point(50, 50)) == fill);
        CHECK(fillAt(*after, Point(150, 50)) == fill);
        CHECK(fillAt(*after, Point(250, 50)) == -1);
        // The same color again reuses the fill.
        CHECK(regionfill::ensureFill(*after, style) == fill);
    }
}

TEST(region_fill_lasso_takes_the_regions_inside_the_loop)
{
    std::unique_ptr<Shape> shape(lineArt(nullptr, threeCells()));
    RegionSplitter regions(*shape);
    // Round the first two cells only.
    const std::vector<Point> loop = {Point(-10, -10), Point(205, -10), Point(205, 110), Point(-10, 110)};
    std::vector<int> inside = regionfill::facesInside(regions, loop);
    CHECK(inside.size() == 2);
    const int third = regions.faceAt(Point(250, 50));
    for (const int face : inside)
        CHECK(face != third);
    // A loop round nothing, or too few points to be a loop.
    CHECK(regionfill::facesInside(regions, {Point(400, 400), Point(500, 400), Point(450, 500)}).empty());
    CHECK(regionfill::facesInside(regions, {Point(0, 0), Point(300, 100)}).empty());
    CHECK(regionfill::insideLoop(loop, Point(100, 50)));
    CHECK(!regionfill::insideLoop(loop, Point(250, 50)));
}

TEST(region_fill_footprints_measure_a_region)
{
    std::unique_ptr<Shape> shape(lineArt(nullptr, threeCells()));
    RegionSplitter regions(*shape);
    const int middle = regions.faceAt(Point(150, 50));
    CHECK(middle >= 0);
    CHECK(std::fabs(regions.faceArea(middle) - 10000.0) < 1.0);
    const Point center = regions.faceCentroid(middle);
    CHECK(std::fabs(center.x - 150.0) < 0.5 && std::fabs(center.y - 50.0) < 0.5);

    // Placed on the stage moved and doubled.
    const regionfill::Footprint footprint = regionfill::footprintOf(regions, middle, fla::Transform(2, 0, 0, 2, 10, 0));
    CHECK(footprint.valid);
    CHECK(std::fabs(footprint.area - 40000.0) < 4.0);
    CHECK(std::fabs(footprint.centroid.x - 310.0) < 1.0);

    fla::Transform back;
    CHECK(regionfill::inverse(fla::Transform(2, 0, 0, 2, 10, 0), back));
    const Point origin = Point(310, 100).transformed(back);
    CHECK(std::fabs(origin.x - 150.0) < 1.0e-9 && std::fabs(origin.y - 50.0) < 1.0e-9);
    CHECK(!regionfill::inverse(fla::Transform(0, 0, 0, 0, 1, 1), back));

    // The same region a little moved scores well; one far off or much
    // smaller does not count.
    regionfill::Footprint near = footprint;
    near.centroid.x += 20.0;
    regionfill::Footprint far = footprint;
    far.centroid.x += 1000.0;
    regionfill::Footprint tiny = footprint;
    tiny.area /= 10.0;
    CHECK(regionfill::matchScore(footprint, near, false) >= 0.0);
    CHECK(regionfill::matchScore(footprint, near, true) < regionfill::matchScore(footprint, near, false));
    CHECK(regionfill::matchScore(footprint, far, false) < 0.0);
    CHECK(regionfill::matchScore(footprint, tiny, false) < 0.0);
}

TEST(region_fill_across_frames_finds_the_region_by_position)
{
    // Four drawings of a 100 pixel square, drifting right 30 pixels a
    // drawing, and a speck to one side.
    fla::Timeline scene(nullptr);
    fla::Layer* layer = new fla::Layer(&scene);
    scene.layers.push_back(layer);
    for (int i = 0; i < 4; ++i)
        keyframe(layer, i * 2, 2, lineArt(nullptr, squareAndSpeck(100), 30.0 * i));

    CHECK(regionfill::drawingsIn(scene, *layer, 0, 7).size() == 4);
    CHECK(regionfill::drawingsIn(scene, *layer, 3, 4).size() == 2);
    CHECK(regionfill::drawingsIn(scene, *layer, 5, 5).size() == 1 && regionfill::drawingsIn(scene, *layer, 5, 5)[0] == 4);

    fla::DrawingStyle style = red();
    regionfill::AcrossSettings settings;
    settings.style = &style;
    settings.stagePoint = Point(70, 50);
    // Clicked on the second drawing: the point is in the square on the
    // first three drawings (0..100, 30..130, 60..160) but not the fourth
    // (90..190).
    const regionfill::AcrossResult result =
        regionfill::fillAcross(scene, *layer, regionfill::drawingsIn(scene, *layer, 0, 7), 2, settings);
    CHECK(result.fills.size() == 3);
    CHECK(result.missed.size() == 1 && result.missed[0] == 6);
    for (const regionfill::DrawingFill& fill : result.fills)
    {
        CHECK(fill.frame != nullptr && fill.target == fill.frame->elements[0] && fill.after != nullptr);
        if (!fill.after)
            continue;
        const double dx = 30.0 * (fill.frameIndex / 2);
        // The square is painted with the new fill, the speck is not.
        const int painted = fillAt(*fill.after, Point(50 + dx, 50));
        CHECK(painted >= 1 && fill.after->fillsMap.count(painted) == 1);
        CHECK(fillAt(*fill.after, Point(310 + dx, 10)) == -1);
    }
    // The clicked drawing comes first.
    CHECK(!result.fills.empty() && result.fills[0].frameIndex == 2);
}

TEST(region_fill_across_frames_follows_a_moving_region)
{
    // The square moves 60 pixels a drawing: no one point stays inside it,
    // but each drawing's square overlaps the last one's.
    fla::Timeline scene(nullptr);
    fla::Layer* layer = new fla::Layer(&scene);
    scene.layers.push_back(layer);
    for (int i = 0; i < 4; ++i)
        keyframe(layer, i, 1, lineArt(nullptr, squareAndSpeck(100), 60.0 * i, 10.0 * i));

    fla::DrawingStyle style = red();
    regionfill::AcrossSettings settings;
    settings.style = &style;
    settings.stagePoint = Point(20, 50);

    // By position only the first two drawings have the point inside.
    const regionfill::AcrossResult byPosition =
        regionfill::fillAcross(scene, *layer, regionfill::drawingsIn(scene, *layer, 0, 3), 0, settings);
    CHECK(byPosition.fills.size() == 1);
    CHECK(byPosition.missed.size() == 3);

    // Following, every drawing's square is found, and never the speck.
    settings.follow = true;
    const regionfill::AcrossResult followed =
        regionfill::fillAcross(scene, *layer, regionfill::drawingsIn(scene, *layer, 0, 3), 0, settings);
    CHECK(followed.fills.size() == 4);
    CHECK(followed.missed.empty());
    for (const regionfill::DrawingFill& fill : followed.fills)
    {
        if (!fill.after)
            continue;
        const double dx = 60.0 * fill.frameIndex;
        const double dy = 10.0 * fill.frameIndex;
        CHECK(fillAt(*fill.after, Point(50 + dx, 50 + dy)) >= 1);
        CHECK(fillAt(*fill.after, Point(310 + dx, 10 + dy)) == -1);
    }

    // Started from the last drawing it follows the square back the other way.
    settings.stagePoint = Point(230, 80);
    const regionfill::AcrossResult backwards =
        regionfill::fillAcross(scene, *layer, regionfill::drawingsIn(scene, *layer, 0, 3), 3, settings);
    CHECK(backwards.fills.size() == 4 && backwards.missed.empty());
}

TEST(region_fill_follows_only_into_regions_painted_alike)
{
    // The square shrinks and moves right; just below where it was there is
    // a black square, nearer in place and size but painted, as line art
    // drawn as fills is. Following must not jump onto it.
    fla::Timeline scene(nullptr);
    fla::Layer* layer = new fla::Layer(&scene);
    scene.layers.push_back(layer);
    keyframe(layer, 0, 1, lineArt(nullptr, {{Point(0, 0), Point(100, 0), Point(100, 100), Point(0, 100), Point(0, 0)}}));
    Shape* next = lineArt(nullptr, {{Point(100, 10), Point(180, 10), Point(180, 90), Point(100, 90), Point(100, 10)}});
    fla::SolidColor* black = new fla::SolidColor(next);
    next->fills.push_back(black);
    next->fillsMap[1] = black;
    PathParser parser;
    fla::Edge* painted = parser.parse("!0 2040|2000 2040|2000 4040|0 4040|0 2040", next);
    painted->fillStyle1 = 1;
    painted->fillStyle0 = -1;
    painted->strokeStyle = -1;
    next->edges.push_back(painted);
    keyframe(layer, 1, 1, next);

    fla::DrawingStyle style = red();
    regionfill::AcrossSettings settings;
    settings.style = &style;
    settings.stagePoint = Point(50, 50);
    settings.follow = true;
    const regionfill::AcrossResult result =
        regionfill::fillAcross(scene, *layer, regionfill::drawingsIn(scene, *layer, 0, 1), 0, settings);
    CHECK(result.fills.size() == 2 && result.missed.empty());
    if (result.fills.size() == 2 && result.fills[1].after)
    {
        const Shape& after = *result.fills[1].after;
        const int filled = fillAt(after, Point(140, 50));
        CHECK(filled >= 1 && regionfill::paintKey(after, filled) == "#ff0000ff");
        CHECK(regionfill::paintKey(after, fillAt(after, Point(50, 150))) == "#000000ff");
    }
}

namespace {

/// A textured brush stroke, a drawing object of its own: the band between
/// each pair of outlines, or one outline filled whole.
Shape* texturedStroke(const std::vector<std::vector<Point>>& outlines)
{
    Shape* shape = lineArt(nullptr, outlines);
    fla::SolidColor* blue = new fla::SolidColor(shape);
    blue->color[2] = 255;
    shape->fills.push_back(blue);
    shape->fillsMap[1] = blue;
    for (size_t i = 0; i < shape->edges.size(); ++i)
    {
        shape->edges[i]->strokeStyle = -1;
        shape->edges[i]->fillStyle0 = i % 2 == 0 ? -1 : 1;
        shape->edges[i]->fillStyle1 = i % 2 == 0 ? 1 : -1;
    }
    shape->isDrawingObject = true;
    fla::texture::Spec spec;
    spec.name = "Dry Bristle";
    fla::texture::set(shape->extraAttributes, spec);
    return shape;
}

std::vector<Point> box(double left, double top, double right, double bottom)
{
    return {Point(left, top), Point(right, top), Point(right, bottom), Point(left, bottom), Point(left, top)};
}

} // namespace

TEST(region_fill_paints_under_a_textured_stroke)
{
    // A ring drawn in one stroke over a backdrop: the paint goes between them.
    fla::Layer layer(nullptr);
    fla::Frame* frame = keyframe(&layer, 0, 1, lineArt(nullptr, {{Point(500, 0), Point(600, 0)}}));
    Shape* ring = texturedStroke({box(0, 0, 100, 100), box(10, 10, 90, 90)});
    ring->transform = fla::Transform(1, 0, 0, 1, 20, 0);
    ring->parent = frame;
    frame->elements.push_back(ring);

    regionfill::StrokeRegions strokes(*frame, 0.0);
    CHECK(strokes.valid());
    const int face = strokes.faceAt(Point(70, 50));
    CHECK(face >= 0);
    // Not on the stroke's own paint, nor outside it.
    CHECK(strokes.faceAt(Point(25, 50)) == -1);
    CHECK(strokes.faceAt(Point(5, 50)) == -1);
    CHECK(strokes.faces().size() == 1);
    CHECK(strokes.indexUnder({face}) == 1);
    const int fill = regionfill::ensureFill(strokes.paint(), red());
    std::unique_ptr<Shape> paint(strokes.regions().withFacesFill({face}, fill));
    CHECK(paint != nullptr);
    if (!paint)
        return;
    CHECK(!regionfill::isTextured(*paint));
    CHECK(fillAt(*paint, Point(70, 50)) == fill);
    CHECK(fillAt(*paint, Point(25, 50)) == -2);

    // Painted now, so there is no empty region there any more.
    paint->parent = frame;
    frame->elements.insert(frame->elements.begin() + 1, paint.release());
    CHECK(regionfill::StrokeRegions(*frame, 0.0).faceAt(Point(70, 50)) == -1);
}

TEST(region_fill_closes_an_outline_of_several_textured_strokes)
{
    // Four bars that cross at the corners; no one of them encloses anything.
    fla::Layer layer(nullptr);
    fla::Frame* frame = keyframe(&layer, 0, 1, texturedStroke({box(0, 10, 100, 20)}));
    for (const std::vector<Point>& bar : {box(0, 80, 100, 90), box(10, 0, 20, 100), box(80, 0, 90, 100)})
    {
        Shape* stroke = texturedStroke({bar});
        stroke->parent = frame;
        frame->elements.push_back(stroke);
    }
    regionfill::StrokeRegions strokes(*frame, 0.0);
    CHECK(strokes.faceAt(Point(50, 50)) >= 0);
    CHECK(strokes.faces().size() == 1);
    CHECK(strokes.indexUnder(strokes.faces()) == 0);

    // One turned down leaves the outline open.
    const fla::Element* last = frame->elements.back();
    CHECK(regionfill::StrokeRegions(*frame, 0.0, [last](const fla::Element& e) { return &e != last; }).faces().empty());
}

TEST(region_fill_leaves_plain_art_to_itself)
{
    fla::Layer layer(nullptr);
    fla::Frame* frame = keyframe(&layer, 0, 1, lineArt(nullptr, threeCells()));
    CHECK(!regionfill::StrokeRegions(*frame, 0.0).valid());
    // A textured stroke elsewhere on the drawing changes nothing.
    Shape* ring = texturedStroke({box(400, 0, 500, 100), box(410, 10, 490, 90)});
    ring->parent = frame;
    frame->elements.push_back(ring);
    regionfill::StrokeRegions strokes(*frame, 0.0);
    CHECK(strokes.faceAt(Point(50, 50)) == -1);
    CHECK(strokes.faceAt(Point(450, 50)) >= 0);
}

TEST(region_fill_runs_under_a_stroke_to_the_path_of_its_brush)
{
    // A brush 10 wide round a square, ending where it touches its start: the
    // paths' ends are 8 apart. The hole was filled by mistake before, which
    // left paint in the stroke's shape that its texture never shows.
    fla::Layer layer(nullptr);
    Shape* ring = texturedStroke({box(0, 0, 100, 100)});
    fla::material::Profile profile;
    const auto dabTo = [&profile](double x, double y) {
        fla::BrushDab dab;
        dab.x = x;
        dab.y = y;
        dab.width = dab.height = 10.0;
        profile.dabs.push_back(dab);
    };
    for (int i = 0; i <= 9; ++i)
        dabTo(5 + 10 * i, 5);
    for (int i = 1; i <= 9; ++i)
        dabTo(95, 5 + 10 * i);
    for (int i = 1; i <= 9; ++i)
        dabTo(95 - 10 * i, 95);
    for (int i = 1; i <= 8; ++i)
        dabTo(5, 95 - 10 * i);
    dabTo(5, 13);
    profile.count = profile.dabs.size();
    fla::material::set(*ring, profile);
    fla::Frame* frame = keyframe(&layer, 0, 1, ring);

    const regionfill::PaintCover cover(*ring);
    CHECK(cover.shows(Point(5, 50)) && !cover.shows(Point(50, 50)));
    regionfill::StrokeRegions strokes(*frame, 0.0);
    const int face = strokes.faceAt(Point(50, 50));
    CHECK(face >= 0);
    CHECK(strokes.faceAt(Point(5, 50)) == -1);
    // To the middle of the stroke all round.
    CHECK(std::fabs(strokes.regions().faceArea(face) - 90.0 * 90.0) < 5.0);

    // Ends that do not touch stay open unless the gap is to be closed.
    for (int i = 0; i < 2; ++i)
        profile.dabs.pop_back();
    profile.count = profile.dabs.size();
    fla::material::set(*ring, profile);
    CHECK(regionfill::StrokeRegions(*frame, 3.0).faceAt(Point(50, 50)) == -1);
    CHECK(regionfill::StrokeRegions(*frame, 12.0).faceAt(Point(50, 50)) >= 0);
}

namespace {

/// Merge artwork painted inside each outline, as plain brush strokes are.
Shape* paint(const std::vector<std::vector<Point>>& outlines)
{
    Shape* shape = texturedStroke(outlines);
    for (fla::Edge* edge : shape->edges)
    {
        edge->fillStyle0 = -1;
        edge->fillStyle1 = 1;
    }
    shape->isDrawingObject = false;
    fla::texture::set(shape->extraAttributes, fla::texture::Spec());
    return shape;
}

/// A band 10 wide round a square of 100, open for \a gap in its left side.
std::vector<Point> openBand(double gap)
{
    const double top = 50.0 - gap / 2.0;
    const double bottom = 50.0 + gap / 2.0;
    return {Point(0, 0), Point(100, 0), Point(100, 100), Point(0, 100), Point(0, bottom), Point(10, bottom),
        Point(10, 90), Point(90, 90), Point(90, 10), Point(10, 10), Point(10, top), Point(0, top), Point(0, 0)};
}

} // namespace

TEST(region_fill_closes_a_gap_between_the_ends_of_a_painted_outline)
{
    std::unique_ptr<Shape> band(paint({openBand(4.0)}));
    RegionSplitter open(*band);
    CHECK(open.faceAt(Point(50, 50)) == -1);
    CHECK(open.gapJoins(3.0).empty());
    const std::vector<fla::Curve> joins = open.gapJoins(8.0);
    CHECK(joins.size() == 1);
    RegionSplitter closed(*band, joins);
    const int face = closed.faceAt(Point(50, 50));
    CHECK(face >= 0 && closed.faceFill(face) <= 0);
    if (face < 0)
        return;
    // The whole inside, and at most the opening with it.
    CHECK(closed.faceArea(face) >= 6400.0 && closed.faceArea(face) <= 6442.0);
    const int fill = regionfill::ensureFill(*band, red());
    std::unique_ptr<Shape> after(closed.withFaceFill(face, fill));
    CHECK(after && fillAt(*after, Point(50, 50)) == fill && fillAt(*after, Point(5, 20)) == 1);
}

TEST(region_fill_closes_narrow_gaps_at_every_setting)
{
    // Pointed ends, which face each other at one place only.
    for (const double opening : {0.5, 2.0, 6.0})
    {
        std::vector<Point> band = openBand(20.0);
        band.insert(band.begin() + 5, Point(5, 50 + opening / 2.0));
        band.insert(band.begin() + 12, Point(5, 50 - opening / 2.0));
        std::unique_ptr<Shape> shape(paint({band}));
        RegionSplitter open(*shape);
        CHECK(open.faceAt(Point(50, 50)) == -1);
        for (const double gap : {opening + 1.0, 8.0, 20.0})
            CHECK(RegionSplitter(*shape, open.gapJoins(gap)).faceAt(Point(50, 50)) >= 0);
    }
}

TEST(region_fill_closes_gaps_only_where_they_let_the_outside_in)
{
    // Closed already: a slot across the middle divides nothing.
    std::unique_ptr<Shape> rooms(paint({box(0, 0, 100, 10), box(0, 90, 100, 100), box(0, 10, 10, 90), box(90, 10, 100, 90),
        box(45, 10, 55, 48), box(45, 52, 55, 90)}));
    CHECK(RegionSplitter(*rooms).gapJoins(8.0).empty());
    // A notch in the outside of a block is no region.
    std::unique_ptr<Shape> notched(paint({{Point(0, 0), Point(48, 0), Point(48, 5), Point(52, 5), Point(52, 0),
        Point(100, 0), Point(100, 50), Point(0, 50), Point(0, 0)}}));
    CHECK(RegionSplitter(*notched).gapJoins(8.0).empty());
    // Nor are the corners of a small block, or a spike.
    std::unique_ptr<Shape> small(paint({box(0, 0, 5, 5), {Point(50, 0), Point(52, 30), Point(48, 30), Point(50, 0)}}));
    CHECK(RegionSplitter(*small).gapJoins(20.0).empty());
}

TEST(region_fill_closes_gaps_between_separate_painted_strokes)
{
    // Four bars whose ends stop 4 short of each other.
    fla::Layer layer(nullptr);
    fla::Frame* frame = keyframe(&layer, 0, 1, paint({box(0, 0, 100, 10)}));
    for (const std::vector<Point>& bar : {box(0, 90, 100, 100), box(0, 14, 10, 86), box(90, 14, 100, 86)})
    {
        Shape* stroke = paint({bar});
        stroke->parent = frame;
        frame->elements.push_back(stroke);
    }
    CHECK(regionfill::StrokeRegions(*frame, 0.0).faceAt(Point(50, 50)) == -1);
    CHECK(regionfill::StrokeRegions(*frame, 3.0).faceAt(Point(50, 50)) == -1);
    regionfill::StrokeRegions strokes(*frame, 8.0);
    CHECK(strokes.faceAt(Point(50, 50)) >= 0);
    CHECK(strokes.faceAt(Point(5, 50)) == -1);
    CHECK(strokes.faceAt(Point(-20, 50)) == -1);
    CHECK(strokes.faces().size() == 1);
    CHECK(strokes.indexUnder(strokes.faces()) == 0);
}

TEST(region_fill_leaves_a_shape_the_region_it_encloses)
{
    // A closed ring with a dot in it: the ring fills round its own inside.
    fla::Layer layer(nullptr);
    fla::Frame* frame = keyframe(&layer, 0, 1, lineArt(nullptr, {box(0, 0, 100, 100)}));
    Shape* dot = paint({box(40, 40, 60, 60)});
    dot->parent = frame;
    frame->elements.push_back(dot);
    CHECK(regionfill::StrokeRegions(*frame, 3.0).faceAt(Point(20, 20)) == -1);
}

TEST(region_fill_across_frames_paints_under_textured_strokes)
{
    fla::Timeline scene(nullptr);
    fla::Layer* layer = new fla::Layer(&scene);
    scene.layers.push_back(layer);
    for (int i = 0; i < 3; ++i)
        keyframe(layer, i, 1, texturedStroke({box(60.0 * i, 0, 60.0 * i + 100, 100), box(60.0 * i + 10, 10, 60.0 * i + 90, 90)}));
    fla::DrawingStyle style = red();
    regionfill::AcrossSettings settings;
    settings.style = &style;
    settings.stagePoint = Point(50, 50);
    settings.follow = true;
    const regionfill::AcrossResult result =
        regionfill::fillAcross(scene, *layer, regionfill::drawingsIn(scene, *layer, 0, 2), 0, settings);
    CHECK(result.fills.size() == 3 && result.missed.empty());
    for (const regionfill::DrawingFill& fill : result.fills)
    {
        // New paint under the stroke, whose own shape is left alone.
        CHECK(fill.target == nullptr && fill.elementIndex == -1 && fill.insertAt == 0);
        CHECK(fill.after && !regionfill::isTextured(*fill.after) && fillAt(*fill.after, Point(50 + 60.0 * fill.frameIndex, 50)) >= 1);
    }
}
