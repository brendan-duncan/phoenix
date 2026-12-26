#include "shape_merge.h"
#include "shape_operators.h"

#include "../data/bitmap_fill.h"
#include "../data/linear_gradient.h"
#include "../data/radial_gradient.h"
#include "../data/shape.h"
#include "../data/solid_color.h"
#include "../data/stroke_style.h"
#include "../geom/planar_map.h"
#include "../geom/shape_geometry.h"

#include <algorithm>
#include <map>
#include <set>
#include <type_traits>
#include <vector>

namespace fla {

bool isMergeArtwork(const Shape& shape)
{
    // Operators belong to the whole shape. Even a disabled operator would
    // lose its owner if a selection split the shape or a drop merged it away.
    // A split would also drop the path's stored pins and tangent constraints.
    if (shape.isDrawingObject)
        return false;
    for (const Edge* edge : shape.edges)
        if (edge)
            for (const Path* path : edge->paths)
                if (path && !path->anchorFlags.empty())
                    return false;
    return std::none_of(shape.extraAttributes.begin(), shape.extraAttributes.end(), [](const auto& attribute) {
            return attribute.first == shapeops::kAttribute && !attribute.second.empty();
        });
}

namespace {

FillStyle* cloneFillContents(const FillStyle* fill, DOMElement* parent);

} // namespace

FillStyle* cloneFill(const FillStyle* fill, DOMElement* parent)
{
    // What the fill carries besides (a palette link) goes with it.
    FillStyle* copy = cloneFillContents(fill, parent);
    if (copy)
        copy->extraAttributes = fill->extraAttributes;
    return copy;
}

namespace {

FillStyle* cloneFillContents(const FillStyle* fill, DOMElement* parent)
{
    if (!fill)
        return nullptr;

    switch (fill->type())
    {
    case FillStyle::Type::SolidColor:
    {
        const SolidColor* source = static_cast<const SolidColor*>(fill);
        SolidColor* copy = new SolidColor(parent);
        for (int i = 0; i < 4; ++i)
            copy->color[i] = source->color[i];
        copy->transform = source->transform;
        return copy;
    }

    case FillStyle::Type::LinearGradient:
    {
        const LinearGradient* source = static_cast<const LinearGradient*>(fill);
        LinearGradient* copy = new LinearGradient(parent);
        copy->entries = source->entries;
        copy->spreadMethod = source->spreadMethod;
        copy->interpolationMethod = source->interpolationMethod;
        copy->transform = source->transform;
        return copy;
    }

    case FillStyle::Type::RadialGradient:
    {
        const RadialGradient* source = static_cast<const RadialGradient*>(fill);
        RadialGradient* copy = new RadialGradient(parent);
        copy->entries = source->entries;
        copy->spreadMethod = source->spreadMethod;
        copy->interpolationMethod = source->interpolationMethod;
        copy->focalPointRatio = source->focalPointRatio;
        copy->transform = source->transform;
        return copy;
    }

    case FillStyle::Type::BitmapFill:
    {
        const BitmapFill* source = static_cast<const BitmapFill*>(fill);
        BitmapFill* copy = new BitmapFill(parent);
        copy->bitmapPath = source->bitmapPath;
        copy->bitmapIsClipped = source->bitmapIsClipped;
        copy->transform = source->transform;
        return copy;
    }
    }

    return nullptr;
}

} // namespace

StrokeStyle* cloneStroke(const StrokeStyle* stroke, DOMElement* parent)
{
    if (!stroke)
        return nullptr;

    StrokeStyle* copy = nullptr;
    switch (stroke->style())
    {
    case StrokeStyle::Style::Dashed:  copy = new DashedStroke(parent); break;
    case StrokeStyle::Style::Ragged:  copy = new RaggedStroke(parent); break;
    case StrokeStyle::Style::Stipple: copy = new StippleStroke(parent); break;
    case StrokeStyle::Style::Dotted:  copy = new DottedStroke(parent); break;
    case StrokeStyle::Style::Hatched: copy = new HatchedStroke(parent); break;
    case StrokeStyle::Style::Solid:   copy = new SolidStroke(parent); break;
    case StrokeStyle::Style::PaintBrush: copy = new PaintBrushStroke(parent); break;
    }

    if (!copy)
        return nullptr;

    copy->paintBrushDefinition = stroke->paintBrushDefinition;
    copy->weight = stroke->weight;
    copy->scaleMode = stroke->scaleMode;
    copy->solidStyle = stroke->solidStyle;
    copy->caps = stroke->caps;
    copy->joints = stroke->joints;
    copy->miterLimit = stroke->miterLimit;
    copy->pixelHinting = stroke->pixelHinting;
    copy->dash1 = stroke->dash1;
    copy->dash2 = stroke->dash2;
    copy->dotSpace = stroke->dotSpace;
    copy->styleAttributes = stroke->styleAttributes;
    copy->extraAttributes = stroke->extraAttributes;
    copy->extraChildren = stroke->extraChildren;
    copy->widthProfile = stroke->widthProfile;
    copy->fill = cloneFill(stroke->fill, copy);
    return copy;
}

namespace {

int nextIndex(const std::map<int, FillStyle*>& styles)
{
    return styles.empty() ? 1 : styles.rbegin()->first + 1;
}

int nextIndex(const std::map<int, StrokeStyle*>& styles)
{
    return styles.empty() ? 1 : styles.rbegin()->first + 1;
}

/// Builds an arrangement of a set of curves and reads the file's own fills into
/// its faces, so it can be asked what is painted where.
void arrange(PlanarMap& map, const std::vector<ShapeCurve>& curves)
{
    for (size_t i = 0; i < curves.size(); ++i)
        map.addCurve(curves[i].curve, static_cast<int>(i));

    map.build();
    attributeFillsFromSource(map, curves);
}

} // namespace

namespace {

Edge* cloneEdge(const Edge* source, DOMElement* parent)
{
    if (!source)
        return nullptr;

    Edge* copy = new Edge(parent);
    copy->fillStyle0 = source->fillStyle0;
    copy->fillStyle1 = source->fillStyle1;
    copy->strokeStyle = source->strokeStyle;
    copy->data = source->data;

    for (const Path* path : source->paths)
    {
        if (!path)
            continue;

        Path* pathCopy = new Path(copy);
        pathCopy->anchorFlags = path->anchorFlags;
        pathCopy->styleIndex = path->styleIndex;
        pathCopy->fillStyleIndex = path->fillStyleIndex;
        pathCopy->lineStyleIndex = path->lineStyleIndex;

        for (const PathSegment* segment : path->segments)
        {
            if (segment)
            {
                pathCopy->segments.push_back(new PathSegment(
                    segment->command, segment->points, pathCopy));
            }
        }

        copy->paths.push_back(pathCopy);
    }

    return copy;
}

} // namespace

Shape* cloneShape(const Shape& shape, DOMElement* parent)
{
    Shape* copy = new Shape(parent);

    copy->transform = shape.transform;
    copy->transformationPoint = shape.transformationPoint;
    copy->localBounds = shape.localBounds;
    copy->bounds = shape.bounds;
    copy->isDrawingObject = shape.isDrawingObject;

    // The index a style is filed under is part of the geometry's meaning, so the
    // table is rebuilt with the same numbers rather than renumbered.
    for (const auto& entry : shape.fillsMap)
    {
        FillStyle* fill = cloneFill(entry.second, copy);
        if (!fill)
            continue;
        copy->fills.push_back(fill);
        copy->fillsMap[entry.first] = fill;
    }

    for (const auto& entry : shape.strokesMap)
    {
        StrokeStyle* stroke = cloneStroke(entry.second, copy);
        if (!stroke)
            continue;
        copy->strokes.push_back(stroke);
        copy->strokesMap[entry.first] = stroke;
    }

    for (const Edge* edge : shape.edges)
    {
        Edge* edgeCopy = cloneEdge(edge, copy);
        if (edgeCopy)
            copy->edges.push_back(edgeCopy);
    }

    return copy;
}

void setShapeContents(Shape& target, const Shape& source)
{
    for (FillStyle* fill : target.fills)
        delete fill;
    for (StrokeStyle* stroke : target.strokes)
        delete stroke;
    for (Edge* edge : target.edges)
        delete edge;

    target.fills.clear();
    target.strokes.clear();
    target.edges.clear();
    target.fillsMap.clear();
    target.strokesMap.clear();

    for (const auto& entry : source.fillsMap)
    {
        FillStyle* fill = cloneFill(entry.second, &target);
        if (!fill)
            continue;
        target.fills.push_back(fill);
        target.fillsMap[entry.first] = fill;
    }

    for (const auto& entry : source.strokesMap)
    {
        StrokeStyle* stroke = cloneStroke(entry.second, &target);
        if (!stroke)
            continue;
        target.strokes.push_back(stroke);
        target.strokesMap[entry.first] = stroke;
    }

    for (const Edge* edge : source.edges)
    {
        Edge* copy = cloneEdge(edge, &target);
        if (copy)
            target.edges.push_back(copy);
    }

    target.localBounds = source.localBounds;
    target.bounds = source.bounds;
}

bool ShapeMerger::merge(Shape& target, const Shape& addition, const MergeOptions& options)
{
    return combine(target, addition, Operation::Paint, options);
}

bool ShapeMerger::subtract(Shape& target, const Shape& cutter, const MergeOptions& options)
{
    return combine(target, cutter, Operation::Erase, options);
}

bool ShapeMerger::eraseStrokes(Shape& target, const Shape& cutter)
{
    return combine(target, cutter, Operation::EraseStrokes, MergeOptions());
}

bool ShapeMerger::clip(Shape& target, const Shape& cutter)
{
    return combine(target, cutter, Operation::Keep, MergeOptions());
}


bool ShapeMerger::combine(Shape& target, const Shape& addition, Operation operation,
    const MergeOptions& options)
{
    const std::vector<ShapeCurve> additionCurves = shapeCurves(addition);
    if (additionCurves.empty())
        return false;

    const std::vector<ShapeCurve> targetCurves = shapeCurves(target);

    // What the target paints today, so regions the addition does not cover keep
    // their color.
    PlanarMap targetMap;
    if (!targetCurves.empty())
        arrange(targetMap, targetCurves);

    // The two shapes number their styles independently, so the addition's are
    // copied in under fresh numbers before anything else looks at them.
    std::map<int, int> fillRemap;
    for (const auto& entry : addition.fillsMap)
    {
        FillStyle* copy = cloneFill(entry.second, &target);
        if (!copy)
            continue;

        const int index = nextIndex(target.fillsMap);
        target.fills.push_back(copy);
        target.fillsMap[index] = copy;
        fillRemap[entry.first] = index;
    }

    std::map<int, int> strokeRemap;
    for (const auto& entry : addition.strokesMap)
    {
        StrokeStyle* copy = cloneStroke(entry.second, &target);
        if (!copy)
            continue;

        const int index = nextIndex(target.strokesMap);
        target.strokes.push_back(copy);
        target.strokesMap[index] = copy;
        strokeRemap[entry.first] = index;
    }

    const auto remap = [](const std::map<int, int>& table, int style) {
        if (style == -1)
            return -1;
        const auto it = table.find(style);
        return it == table.end() ? -1 : it->second;
    };

    std::vector<ShapeCurve> renumbered = additionCurves;
    for (ShapeCurve& curve : renumbered)
    {
        curve.fillStyle0 = remap(fillRemap, curve.fillStyle0);
        curve.fillStyle1 = remap(fillRemap, curve.fillStyle1);
        curve.strokeStyle = remap(strokeRemap, curve.strokeStyle);
    }

    // What the addition paints, in the target's numbering.
    PlanarMap additionMap;
    arrange(additionMap, renumbered);

    // Everything together, which is where the outlines finally cut each other.
    std::vector<ShapeCurve> combined = targetCurves;
    combined.insert(combined.end(), renumbered.begin(), renumbered.end());

    PlanarMap merged;
    for (size_t i = 0; i < combined.size(); ++i)
        merged.addCurve(combined[i].curve, static_cast<int>(i));
    merged.build();

    // What each shape paints on each face. A face bordered by one of the
    // shape's own edges reads the fill straight off that edge's side, which
    // is exact; only a face lying wholly inside a region of the shape, cut
    // out by the other shape's curves alone, has to be asked geometrically.
    const size_t targetCurveCount = targetCurves.size();
    const size_t faceCount = merged.faces().size();
    std::vector<int> additionFillOfFace(faceCount, -1);
    std::vector<int> targetFillOfFace(faceCount, -1);

    for (size_t face = 0; face < faceCount; ++face)
    {
        const int index = static_cast<int>(face);

        if (merged.faces()[face].unbounded)
        {
            merged.setFaceFill(index, -1);
            continue;
        }

        int additionFill = -1;
        int targetFill = -1;
        const bool additionKnown = faceFillFromSources(merged, index, combined,
            targetCurveCount, combined.size(), additionFill);
        const bool targetKnown = faceFillFromSources(merged, index, combined,
            0, targetCurveCount, targetFill);

        if (!additionKnown || !targetKnown)
        {
            Point inside;
            if (!merged.interiorPoint(index, inside))
            {
                merged.setFaceFill(index, -1);
                continue;
            }
            if (!additionKnown)
                additionFill = additionMap.fillAt(inside);
            if (!targetKnown)
                targetFill = targetMap.fillAt(inside);
        }
        additionFillOfFace[face] = additionFill;
        targetFillOfFace[face] = targetFill;

        // The newer drawing wins where it paints. Where it paints nothing --
        // outside it, or inside an unfilled part of it -- whatever was already
        // there shows through, which is how an outline drawn over a fill cuts
        // without erasing.
        int fill;
        if (operation == Operation::Keep)
        {
            // The target as it was, where the cutter covers it; nothing
            // elsewhere.
            fill = additionFill != -1 ? targetFill : -1;
        }
        else if (additionFill == -1 || operation == Operation::EraseStrokes)
        {
            // Erasing strokes alone leaves every fill as it was.
            fill = targetFill;
        }
        else
        {
            // Erasing takes the same area away instead of painting it, which is
            // what lifting a drawing back out of the artwork leaves behind.
            fill = operation == Operation::Paint ? additionFill : -1;
        }

        merged.setFaceFill(index, fill);
    }

    // Two outlines that ought to coincide but miss each other by rounding
    // leave a face between them thinner than a twip. Nothing that thin can be
    // seen, but kept apart it splits a region in two and leaves seams; it is
    // taken as part of the face it borders most, so the edges between them
    // drop out.
    const std::vector<int> settledAddition = additionFillOfFace;
    const std::vector<int> settledTarget = targetFillOfFace;
    std::vector<int> settledFill(faceCount, -1);
    for (size_t face = 0; face < faceCount; ++face)
        settledFill[face] = merged.faceFill(static_cast<int>(face));
    for (size_t face = 0; face < faceCount; ++face)
    {
        const int index = static_cast<int>(face);
        if (merged.faces()[face].unbounded || !merged.isSliver(index))
            continue;
        const int neighbor = merged.widestNeighbor(index);
        if (neighbor < 0)
            continue;
        additionFillOfFace[face] = settledAddition[neighbor];
        targetFillOfFace[face] = settledTarget[neighbor];
        merged.setFaceFill(index, settledFill[neighbor]);
    }

    // Whether the addition paints a face, by index.
    const auto additionCovers = [&](int face) {
        if (face < 0 || face >= static_cast<int>(faceCount))
            return false;
        if (merged.faces()[face].unbounded)
            return false;
        return additionFillOfFace[face] != -1;
    };

    // Drawing a filled shape over something covers what was there, outlines
    // included. A stroke that belonged to the target and has the addition's
    // fill on both sides of it is buried, and goes.
    //
    // The addition's own outline stays whatever it lies over: it is the thing
    // that was just drawn.
    const auto keepStroke = [&](const HalfEdge& half) {
        const bool fromAddition = half.source < 0 ||
            static_cast<size_t>(half.source) >= targetCurveCount;

        // Erasing leaves nothing of its own behind: the cutter is a hole being
        // punched, not artwork being added.
        if (fromAddition)
            return operation == Operation::Paint;

        const int sidesOf[2] = {
            half.face,
            half.twin >= 0 && half.twin < static_cast<int>(merged.halfEdges().size())
                ? merged.halfEdges()[half.twin].face : -1
        };
        // Keeping, a stroke stays where the cutter covers it, on either side.
        if (operation == Operation::Keep)
            return additionCovers(sidesOf[0]) || additionCovers(sidesOf[1]);

        // Both sides, because a stroke along the edge of the addition's fill is
        // still visible from the outside and has to stay.
        const int sides[2] = {
            half.face,
            half.twin >= 0 && half.twin < static_cast<int>(merged.halfEdges().size())
                ? merged.halfEdges()[half.twin].face : -1
        };

        // Erasing strokes takes every piece lying inside the cutter's area,
        // which is a piece with the cutter on both sides of it.
        if (operation == Operation::EraseStrokes)
            return !(additionCovers(sides[0]) && additionCovers(sides[1]));

        // The fills-only modes paint or cut under the strokes and leave them.
        if (options.keepStrokes)
            return true;

        for (const int face : sides)
        {
            if (!additionCovers(face))
                return true;
        }

        return false;
    };

    // Where outlines coincide, the newer curve stands for them all. One that
    // draws no stroke does not hide the stroke running along it: a plain fill
    // dropped flush against an outline leaves the outline there.
    const auto strokeFor = [&](const HalfEdge& half) {
        if (half.under.empty() || half.source < 0 || combined[half.source].strokeStyle != -1)
            return kKeepStroke;
        const bool fromTarget = static_cast<size_t>(half.source) < targetCurveCount;
        int found = -1;
        for (const int source : half.under)
        {
            if (source <= found || combined[source].strokeStyle == -1)
                continue;
            if (!fromTarget && static_cast<size_t>(source) < targetCurveCount)
            {
                // Cutting along an outline takes it, as ever, and so does
                // covering both its sides.
                const bool buried = half.twin >= 0 && additionCovers(half.face) &&
                    additionCovers(merged.halfEdges()[half.twin].face);
                if (operation != Operation::Paint || (buried && !options.keepStrokes))
                    continue;
            }
            found = source;
        }
        return found == -1 ? kKeepStroke : combined[found].strokeStyle;
    };

    rebuildShapeEdges(target, merged, combined, keepStroke, strokeFor);
    pruneUnusedStyles(target);
    return true;
}

void pruneUnusedStyles(Shape& shape)
{
    std::set<int> fillsUsed;
    std::set<int> strokesUsed;
    for (const Edge* edge : shape.edges)
    {
        if (!edge)
            continue;
        fillsUsed.insert(edge->fillStyle0);
        fillsUsed.insert(edge->fillStyle1);
        strokesUsed.insert(edge->strokeStyle);
        for (const Path* path : edge->paths)
        {
            if (!path)
                continue;
            fillsUsed.insert(path->fillStyleIndex);
            strokesUsed.insert(path->lineStyleIndex);
        }
    }

    // Kept styles numbered from 1 in their old order; the rest deleted.
    const auto compact = [](auto& map, auto& list, const std::set<int>& used) {
        std::map<int, int> renumber;
        std::remove_reference_t<decltype(map)> kept;
        int next = 1;
        for (const auto& [index, style] : map)
        {
            if (used.count(index))
            {
                renumber[index] = next;
                kept[next] = style;
                ++next;
            }
            else
            {
                list.erase(std::remove(list.begin(), list.end(), style), list.end());
                delete style;
            }
        }
        map = std::move(kept);
        return renumber;
    };
    const std::map<int, int> fills = compact(shape.fillsMap, shape.fills, fillsUsed);
    const std::map<int, int> strokes = compact(shape.strokesMap, shape.strokes, strokesUsed);

    const auto apply = [](const std::map<int, int>& table, int& index) {
        if (index == -1)
            return;
        const auto it = table.find(index);
        // An index with no style behind it reads as none, as it always did.
        index = it == table.end() ? -1 : it->second;
    };
    for (Edge* edge : shape.edges)
    {
        if (!edge)
            continue;
        apply(fills, edge->fillStyle0);
        apply(fills, edge->fillStyle1);
        apply(strokes, edge->strokeStyle);
        for (Path* path : edge->paths)
        {
            if (!path)
                continue;
            apply(fills, path->fillStyleIndex);
            apply(strokes, path->lineStyleIndex);
        }
    }
}

} // namespace fla
