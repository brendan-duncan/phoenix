#pragma once

namespace fla {

class DOMElement;
class FillStyle;
class Shape;
class StrokeStyle;

/// Whether selection and drawing can split or combine this shape as raw artwork.
bool isMergeArtwork(const Shape& shape);

/// Copies a fill style, gradients and all, so it can live in another element.
FillStyle* cloneFill(const FillStyle* fill, DOMElement* parent);

/// Copies a stroke style together with the fill it paints with.
StrokeStyle* cloneStroke(const StrokeStyle* stroke, DOMElement* parent);

/// Deep-copies a shape's geometry and styles. The copy owns everything it holds.
///
/// Undo needs a snapshot of a shape before an edit rewrites it, and a shape owns
/// its edges and styles outright, so the snapshot has to be a real copy rather
/// than a second pointer to the same things.
Shape* cloneShape(const Shape& shape, DOMElement* parent);

/// Replaces everything in a target shape with a copy of another.
void setShapeContents(Shape& target, const Shape& source);

/// Drops the fill and stroke styles no edge uses, and numbers the rest from 1
/// in their old order, renumbering the edges to match. A merge copies the
/// addition's styles into the target before it knows which survive; a cut
/// (subtract, erase, clip) copies the cutter's, which never do. Without this
/// they stay in the tables and in the file.
void pruneUnusedStyles(Shape& shape);

/// How a merge or a cut treats what it covers. The brush and eraser modes
/// are these rules.
struct MergeOptions
{
    /// The target's strokes survive even where the addition's fill covers
    /// both sides of them: Paint Fills, Paint Behind, Erase Fills.
    bool keepStrokes = false;
};

/// Merges one shape into another, as the default drawing mode does.
///
/// Drawing over an existing shape does not stack a second object on top of it.
/// The two become one: outlines cut each other where they cross, the newer fill
/// replaces the older wherever they overlap, and any seam left between two
/// regions that ended up the same color disappears.
///
/// This is what the planar map was built for. The two shapes are taken apart
/// into an arrangement, every region is asked what paints it, and the result is
/// written back out as edges.
class ShapeMerger
{
public:
    /// Merges \a addition into \a target, rewriting the target in place.
    ///
    /// The addition's fills and strokes are copied into the target and
    /// renumbered, since the two shapes number their styles independently and
    /// the same index means different things in each.
    ///
    /// The addition is left untouched; the caller still owns it.
    ///
    /// Returns false when there is nothing to merge, leaving the target alone.
    static bool merge(Shape& target, const Shape& addition,
        const MergeOptions& options = MergeOptions());

    /// Takes \a cutter's filled area out of \a target, leaving a hole.
    ///
    /// The inverse of merging, and what lifting a drawing back out of the
    /// artwork leaves behind. Drawing over something destroys what was under it,
    /// so moving the drawing away afterwards reveals the hole rather than
    /// putting anything back.
    ///
    /// The cutter contributes nothing of its own: no fill, and no outline around
    /// the hole. Only where it is filled does anything happen, so a stroke-only
    /// cutter takes nothing away.
    ///
    /// Returns false when there is nothing to cut, leaving the target alone.
    static bool subtract(Shape& target, const Shape& cutter,
        const MergeOptions& options = MergeOptions());

    /// Takes away only the strokes lying inside \a cutter's filled area,
    /// leaving every fill as it was: the eraser's Erase Lines mode.
    static bool eraseStrokes(Shape& target, const Shape& cutter);

    /// Keeps only what of \a target lies inside \a cutter's filled area,
    /// fills and strokes: Combine Objects' Crop and Intersect. The cutter
    /// adds nothing of its own.
    static bool clip(Shape& target, const Shape& cutter);

private:
    enum class Operation
    {
        /// The addition paints its area, replacing what was there.
        Paint,
        /// The addition takes its area away.
        Erase,
        /// The addition takes away the strokes inside it and nothing else.
        EraseStrokes,
        /// Only what the addition covers stays.
        Keep
    };
    static bool combine(Shape& target, const Shape& addition, Operation operation,
        const MergeOptions& options);
};

} // namespace fla
