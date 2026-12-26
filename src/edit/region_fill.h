#pragma once

#include "../data/point.h"
#include "../data/transform.h"
#include "../geom/curve.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fla {

class DrawingStyle;
class Element;
class Frame;
class Layer;
class RegionSplitter;
class Shape;
class Timeline;

/// The paint bucket's bigger strokes: filling every region a scribble
/// passes over or a lasso goes round, and filling one region on every
/// drawing of a run of frames, finding it again on each by where it is or
/// by following it as it moves. Free of Qt.
namespace regionfill {

/// The index of a fill in \a shape matching the current fill color, adding
/// one when there is none. -1 when fills are switched off.
int ensureFill(Shape& shape, const DrawingStyle& style);

/// \a t undone. False when it squashes everything flat.
bool inverse(const Transform& t, Transform& result);

/// Every enclosed region of \a regions the path passes over, each once, in
/// the order it reaches them, the path sampled every \a step units.
std::vector<int> facesAlong(const RegionSplitter& regions, const std::vector<Point>& path, double step);

/// The point a loop must take in for region \a face to count as inside it:
/// the middle of its area, or for a region curled round so that its middle
/// lies outside it, some point within it. False for no such region.
bool regionMiddle(const RegionSplitter& regions, int face, Point& point);

/// Every enclosed region of \a regions whose middle lies inside the closed
/// \a loop.
std::vector<int> facesInside(const RegionSplitter& regions, const std::vector<Point>& loop);

/// Whether \a point is inside the closed polygon \a loop (even-odd).
bool insideLoop(const std::vector<Point>& loop, const Point& point);

/// Whether \a shape is a stroke of a textured brush. Everything filled in
/// such a shape shows through the texture, so paint put in a region the
/// stroke encloses goes in a shape of its own.
bool isTextured(const Shape& shape);

/// Where a shape's paint can be seen. A Dry Bristle or graphite stroke keeps
/// the path of its brush, and only what the brush went over shows, whatever
/// else its outline takes in.
class PaintCover
{
public:
    explicit PaintCover(const Shape& shape);

    bool textured() const { return _textured; }

    /// Whether paint at \a point, in the shape's own space, would show.
    bool shows(const Point& point) const;

    /// The lines the brush followed, one for each symmetry copy, when only
    /// what it went over shows. Empty for any other shape.
    const std::vector<std::vector<Point>>& paths() const { return _paths; }

private:
    bool _textured = false;
    std::vector<std::vector<Point>> _paths;
    /// Half the brush's width at each point of the paths.
    std::vector<std::vector<double>> _reach;
};

/// The empty regions of a drawing that no one shape can fill for itself:
/// those textured strokes enclose, alone or together with each other and with
/// the merge artwork beside them, and those that several pieces of merge
/// artwork enclose between them, as strokes that nearly meet do. Each
/// textured stroke is an object of its own, so two that cross to close an
/// outline are only seen to when they are looked at together. A stroke that
/// keeps its brush's path bounds a region by that path, so that the paint
/// runs under it and leaves no gap beside sparse bristles. Everything is in
/// the frame's own space.
class StrokeRegions
{
public:
    /// \a gap is how wide a gap may be closed, 0 for none. Elements \a usable
    /// turns down are left out, as hidden and locked ones are.
    StrokeRegions(const Frame& frame, double gap,
        const std::function<bool(const Element&)>& usable = nullptr);
    ~StrokeRegions();

    /// False when the drawing has no textured strokes and no more than one
    /// piece of merge artwork.
    bool valid() const { return _regions != nullptr; }

    /// The empty region at \a point that a textured stroke borders, or that
    /// it takes several pieces to enclose, or -1: also where something is
    /// painted already, or where a drawing object has a region of its own to
    /// fill.
    int faceAt(const Point& point) const;

    /// Every region faceAt can find.
    std::vector<int> faces() const;

    /// The new paint before any region is filled, for ensureFill to give a
    /// fill to, and the regions that withFacesFill paints on it.
    Shape& paint() const { return *_paint; }
    const RegionSplitter& regions() const { return *_regions; }

    /// Where among the frame's elements the paint of \a faces goes: under
    /// everything that borders them.
    int indexUnder(const std::vector<int>& faces) const;

private:
    struct Piece;
    /// Whether any of the drawing's paint shows at \a point.
    bool covered(const Point& point) const;
    /// Of the joins that would close gaps, those crossing no more than
    /// \a gap of open stage and cutting off more than a stroke's tail.
    std::vector<Curve> joinsFor(const std::vector<Curve>& outlines, double gap) const;

    std::vector<Piece> _pieces;
    /// The widest stroke that is bounded by its path.
    double _widest = 0.0;
    /// Which piece each of the regions' curves is from.
    std::vector<int> _owners;
    std::unique_ptr<Shape> _paint;
    std::unique_ptr<RegionSplitter> _regions;
};

/// Where a filled region lies on the stage: the middle of its area and how
/// much area it covers, to find it again on the next drawing.
struct Footprint
{
    Point centroid;
    double area = 0.0;
    /// What painted the region before: "" for nothing, else its color as
    /// paintKey gives it. A region is followed only into regions painted
    /// the same, so it never jumps onto the lines around it.
    std::string paint;
    bool valid = false;
};

/// What paints fill \a fillIndex of \a shape, as text to compare across
/// shapes: "" for none, "#rrggbbaa" for a solid color, "other" for a
/// gradient or a bitmap.
std::string paintKey(const Shape& shape, int fillIndex);

/// The footprint of region \a face of a shape placed on the stage by
/// \a shapeToStage.
Footprint footprintOf(const RegionSplitter& regions, int face, const Transform& shapeToStage);

/// How well a region with footprint \a candidate stands for \a was on the
/// next drawing: lower is better; negative when it is too far off or too
/// different in size to be the same region. \a holdsCentroid says whether
/// the candidate covers the point \a was was centered on.
double matchScore(const Footprint& was, const Footprint& candidate, bool holdsCentroid);

/// What Fill Across Frames is asked to do.
struct AcrossSettings
{
    /// The fill, which each drawing's shape gains when it lacks it.
    const DrawingStyle* style = nullptr;
    /// Where the click was, on the stage.
    Point stagePoint;
    /// How wide a gap in an outline may be closed, in stage units; 0 for none.
    double gap = 0.0;
    /// Follow the region as it moves from drawing to drawing, rather than
    /// filling whatever region is under the same point.
    bool follow = false;
};

/// One drawing's new paint.
struct DrawingFill
{
    /// The frame number the drawing starts on.
    int frameIndex = 0;
    /// The keyframe painted. Null when a keyframe has to be made there
    /// first, as on a color art layer whose paint did not change with the
    /// lines: the new keyframe copies the span's, and the paint goes on
    /// that copy.
    Frame* frame = nullptr;
    /// Which of the keyframe's elements is the shape painted, -1 for a new
    /// shape added to it.
    int elementIndex = -1;
    /// The shape painted, when \a frame is given and it is not new.
    Shape* target = nullptr;
    /// Where a new shape goes among the frame's elements, -1 for the usual
    /// place.
    int insertAt = -1;
    /// Its new contents.
    std::unique_ptr<Shape> after;
};

struct AcrossResult
{
    std::vector<DrawingFill> fills;
    /// The drawings on which no region matched, by frame number.
    std::vector<int> missed;
    /// Drawings whose region already had the fill.
    int unchanged = 0;
};

/// The frame numbers where the drawings of \a layer seen between frames
/// \a first and \a last begin, in order: its keyframes, or on a color art
/// layer the keyframes of its line layer.
std::vector<int> drawingsIn(const Timeline& timeline, Layer& layer, int first, int last);

/// Fills the region at the click on each of \a drawings (frame numbers from
/// drawingsIn), starting with \a startDrawing, the drawing clicked, and
/// going out from it both ways so each drawing can follow from its
/// neighbor. Nothing is changed: the caller applies the fills.
AcrossResult fillAcross(const Timeline& timeline, Layer& layer, const std::vector<int>& drawings,
    int startDrawing, const AcrossSettings& settings);

} // namespace regionfill

} // namespace fla
