#include "brush_tools.h"
#include "brush_material.h"

#include "../edit/library_media.h"
#include "../edit/library_commands.h"
#include "../edit/property_command.h"
#include "modal.h"
#include "../data/document.h"
#include "../data/fla_document.h"
#include "../data/bitmap_instance.h"
#include "../data/bitmap.h"
#include "../data/bitmap_decoder.h"
#include "../edit/shape_merge.h"
#include "../edit/brush_texture.h"

#include "cursors.h"
#include "draw_placement.h"
#include "drawing_aids_view.h"
#include "phoenix_view.h"

#include "../data/frame.h"
#include "../data/shape.h"
#include "../data/solid_color.h"
#include "../edit/command_stack.h"
#include "../edit/curve_fit.h"
#include "../edit/drawing_style.h"
#include "../edit/element_commands.h"
#include "../edit/region_split.h"
#include "../edit/selection.h"
#include "../edit/shape_transform.h"
#include "../geom/shape_geometry.h"
#include "../util/parallel.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QSpinBox>
#include <QHash>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPaintEngine>
#include <QPainterPathStroker>
#include <QPolygonF>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <functional>

namespace {

constexpr int kStyleIndex = 1;

/// \a dabs and their copies across the symmetry axis, each moved, turned
/// and sized as its copy is.
std::vector<fla::BrushDab> withCopies(const std::vector<fla::BrushDab>& dabs, const std::vector<QTransform>& copies)
{
    std::vector<fla::BrushDab> all = dabs;
    for (const QTransform& copy : copies)
    {
        const double scale = std::sqrt(std::fabs(copy.determinant()));
        for (const fla::BrushDab& dab : dabs)
        {
            fla::BrushDab moved = dab;
            const QPointF center = copy.map(QPointF(dab.x, dab.y));
            moved.x = center.x();
            moved.y = center.y();
            const QPointF turned = copy.map(QPointF(std::cos(dab.angle), std::sin(dab.angle))) - copy.map(QPointF(0, 0));
            moved.angle = std::atan2(turned.y(), turned.x());
            moved.width *= scale;
            moved.height *= scale;
            all.push_back(moved);
        }
    }
    return all;
}

/// Where the line is while a stabilizer trails the pen: the dead zone round
/// it and the string to the pen, drawn over the stroke under way.
void paintTrail(PhoenixView& view, QPainter& painter, const std::vector<fla::BrushSample>& samples,
    double stabilizer, double scale)
{
    if (stabilizer <= 0.0 || samples.empty())
        return;
    const double zoom = std::max(view.zoom(), 1.0e-6);
    const std::vector<fla::BrushSample> line = fla::BrushStroke::stabilized(samples, stabilizer / zoom, false);
    drawaids::paintStabilizer(painter, QPointF(samples.back().x, samples.back().y),
        QPointF(line.back().x, line.back().y), stabilizer * scale, scale);
}

/// The centerline of a drag as a path: the raw samples joined up, or a smooth
/// fit through them as the pencil would make.
QPainterPath centerline(const std::vector<fla::Point>& points, bool smooth, double zoom)
{
    QPainterPath path;
    if (points.empty())
        return path;

    bool stayedPut = true;
    for (const fla::Point& point : points)
    {
        if (std::hypot(point.x - points[0].x, point.y - points[0].y) > 1.0e-6)
        {
            stayedPut = false;
            break;
        }
    }
    if (stayedPut)
    {
        // A tap: a dot the size of the brush, which the stroker's round caps
        // make from a line too short to see.
        path.moveTo(points[0].x, points[0].y);
        path.lineTo(points[0].x + 0.01, points[0].y);
        return path;
    }

    if (smooth)
    {
        fla::CurveFit::Options options;
        options.tolerance = 2.0 / std::max(zoom, 1.0e-6);
        options.minimumSpacing = 0.5 / std::max(zoom, 1.0e-6);
        const fla::EditablePath fitted = fla::CurveFit::fit(points, options);
        if (fitted.anchors.size() >= 2)
        {
            path.moveTo(fitted.anchors[0].position.x, fitted.anchors[0].position.y);
            for (size_t i = 1; i < fitted.anchors.size(); ++i)
            {
                const fla::Anchor& from = fitted.anchors[i - 1];
                const fla::Anchor& to = fitted.anchors[i];
                if (!from.hasOutCurve() && !to.hasInCurve())
                    path.lineTo(to.position.x, to.position.y);
                else
                    path.cubicTo(from.outHandle.x, from.outHandle.y,
                        to.inHandle.x, to.inHandle.y, to.position.x, to.position.y);
            }
            return path;
        }
    }

    path.moveTo(points[0].x, points[0].y);
    for (size_t i = 1; i < points.size(); ++i)
        path.lineTo(points[i].x, points[i].y);
    return path;
}

QPainterPath brushOutline(const std::vector<fla::Point>& points, double width, bool smooth, double zoom)
{
    QPainterPathStroker stroker;
    stroker.setWidth(std::max(width, 0.5));
    stroker.setCapStyle(Qt::RoundCap);
    stroker.setJoinStyle(Qt::RoundJoin);
    // No self-crossings: a stroke that loops back over itself is one region.
    return stroker.createStroke(centerline(points, smooth, zoom)).simplified();
}

/// Signed area of a closed subpath, from its flattened outline. Positive is
/// clockwise on screen, which is the orientation whose inside lies on the
/// left of the edge direction.
double signedArea(const QPainterPath& subpath)
{
    const QPolygonF polygon = subpath.toFillPolygon();
    double area = 0.0;
    for (int i = 0; i < polygon.size(); ++i)
    {
        const QPointF& a = polygon[i];
        const QPointF& b = polygon[(i + 1) % polygon.size()];
        area += a.x() * b.y() - b.x() * a.y();
    }
    return area;
}

/// A merge shape with its arrangement, for asking what it paints where.
struct Arranged
{
    fla::Shape* shape = nullptr;
    std::unique_ptr<fla::RegionSplitter> regions;
    /// From the shape's space to the tool's.
    QTransform placed;

    QTransform toLocal() const { return placed.inverted(); }

    int faceAt(const fla::Point& p) const
    {
        const QPointF local = toLocal().map(QPointF(p.x, p.y));
        return regions->faceAt(fla::Point(local.x(), local.y()));
    }
};

Arranged arrange(PhoenixView& view, fla::Shape* shape)
{
    // Hit testing must leave the live shape and its cached paths untouched.
    Arranged entry;
    entry.shape = shape;
    entry.placed = view.elementToDocumentOf(shape);
    if (!entry.placed.isInvertible())
        return entry;
    entry.regions.reset(new fla::RegionSplitter(*shape));
    return entry;
}

/// The shapes under an area, bottom to top, each arranged. Drawing objects
/// are left out unless asked for: the brush paints over them as fresh
/// artwork, while the eraser takes from them as it does from merge art.
std::vector<Arranged> arrangeShapesIn(PhoenixView& view, const QRectF& area,
    bool includeObjects = false)
{
    std::vector<Arranged> arranged;
    for (fla::Element* element : view.elementsIn(area))
    {
        if (!element || element->elementType() != fla::Element::Type::Shape)
            continue;
        fla::Shape* shape = static_cast<fla::Shape*>(element);
        if (!includeObjects && !fla::isMergeArtwork(*shape))
            continue;
        if (Arranged entry = arrange(view, shape); entry.regions)
            arranged.push_back(std::move(entry));
    }
    return arranged;
}

/// The fills lifted out of the artwork by the selection, arranged.
std::vector<Arranged> arrangeSelectedRegions(PhoenixView& view, const fla::Selection& selection)
{
    std::vector<Arranged> arranged;
    for (fla::DOMElement* selected : selection.elements())
    {
        fla::Element* element = dynamic_cast<fla::Element*>(selected);
        if (!element || element->elementType() != fla::Element::Type::Shape ||
            !view.isFloatingRegion(element))
        {
            continue;
        }
        if (Arranged entry = arrange(view, static_cast<fla::Shape*>(element)); entry.regions)
            arranged.push_back(std::move(entry));
    }
    return arranged;
}

/// Whether any of the shapes paints a fill at a point.
bool paintedAt(const std::vector<Arranged>& arranged, const fla::Point& point)
{
    for (const Arranged& entry : arranged)
    {
        const int face = entry.faceAt(point);
        if (face >= 0 && entry.regions->faceFill(face) != -1)
            return true;
    }
    return false;
}

/// The part of \a brush lying where \a keep holds, as a new shape the
/// caller owns, or null when none of it does. The brush is arranged together
/// with the shapes' outlines, so the test is asked once per region of the
/// brush that those outlines divide it into.
fla::Shape* restrictTo(const fla::Shape& brush, const std::vector<Arranged>& arranged,
    const std::function<bool(const fla::Point&)>& keep)
{
    std::vector<fla::Curve> cutters;
    for (const Arranged& entry : arranged)
    {
        const QTransform& p = entry.placed;
        const fla::Transform t(p.m11(), p.m12(), p.m21(), p.m22(), p.dx(), p.dy());
        for (const fla::ShapeCurve& curve : fla::shapeCurves(*entry.shape))
        {
            const auto& c = curve.curve;
            const auto a = c.start().transformed(t);
            const auto b = c.end().transformed(t);
            cutters.push_back(c.isLine() ? fla::Curve::line(a, b) :
                fla::Curve::cubic(a, c.controlPoint(1).transformed(t), c.controlPoint(2).transformed(t), b));
        }
    }

    fla::RegionSplitter regions(brush, cutters);
    const std::vector<int> faces = regions.facesWhere(keep);
    if (faces.empty())
        return nullptr;

    fla::Shape* piece = nullptr;
    fla::Shape* remainder = nullptr;
    if (!regions.splitSet(faces, {}, piece, remainder))
        return nullptr;
    delete remainder;
    return piece;
}

/// The topmost shape with a region, painted or merely enclosed, under a
/// point: where a stroke in the Inside modes begins. Returns false on empty
/// stage.
bool regionUnder(PhoenixView& view, const QPointF& documentPos, Arranged& found, int& face,
    bool includeObjects)
{
    const double tolerance = view.pickTolerance();
    const QRectF probe(documentPos.x() - tolerance, documentPos.y() - tolerance,
        tolerance * 2.0, tolerance * 2.0);
    std::vector<Arranged> under = arrangeShapesIn(view, probe, includeObjects);
    for (auto it = under.rbegin(); it != under.rend(); ++it)
    {
        const int candidate = it->faceAt(fla::Point(documentPos.x(), documentPos.y()));
        if (candidate >= 0)
        {
            found = std::move(*it);
            face = candidate;
            return true;
        }
    }
    return false;
}

QRectF boundsOf(const fla::Shape& shape)
{
    return QRectF(shape.localBounds.topLeft.x, shape.localBounds.topLeft.y,
        shape.localBounds.width(), shape.localBounds.height());
}

} // namespace

/// A resolved outline as a merge shape filled with the style's fill (or, for
/// the eraser's cutter, any fill). Each loop is fitted with curves to within
/// \a tolerance.
fla::Shape* outlineShape(const QPainterPath& outline, double tolerance, fla::Frame* parent,
    const fla::DrawingStyle& style, bool asFill, bool reduce = false)
{
    if (outline.isEmpty())
        return nullptr;

    fla::Shape* shape = new fla::Shape(parent);

    // The eraser's cutter needs a fill too: only a filled area takes anything
    // away. Its color never shows. A brush paints in the fill color whether
    // or not new shapes are set to get a fill (Fill in the Tool tab).
    fla::DrawingStyle painted = style;
    painted.hasFill = true;
    fla::FillStyle* fill = asFill ? painted.createFill(shape) : new fla::SolidColor(shape);
    if (!fill)
    {
        delete shape;
        return nullptr;
    }
    shape->fills.push_back(fill);
    shape->fillsMap[kStyleIndex] = fill;

    // Each closed loop of the outline becomes one edge. A loop inside an odd
    // number of the others is a hole, filled on its outside, whichever way
    // the outline happens to wind it: a ring stroke keeps its middle empty.
    std::vector<QPolygonF> loops;
    {
        QPainterPath loop;
        for (int i = 0; i < outline.elementCount(); ++i)
        {
            const QPainterPath::Element& element = outline.elementAt(i);
            if (element.type == QPainterPath::MoveToElement && !loop.isEmpty())
            {
                loops.push_back(loop.toFillPolygon());
                loop = QPainterPath();
            }
            if (element.type == QPainterPath::MoveToElement)
                loop.moveTo(element.x, element.y);
            else if (element.type == QPainterPath::LineToElement)
                loop.lineTo(element.x, element.y);
            else if (element.type == QPainterPath::CurveToElement && i + 2 < outline.elementCount())
            {
                const QPainterPath::Element& c2 = outline.elementAt(i + 1);
                const QPainterPath::Element& end = outline.elementAt(i + 2);
                loop.cubicTo(element.x, element.y, c2.x, c2.y, end.x, end.y);
                i += 2;
            }
        }
        if (!loop.isEmpty())
            loops.push_back(loop.toFillPolygon());
    }
    const auto isHole = [&](const QPolygonF& ring) {
        if (ring.isEmpty())
            return false;
        // A point of the loop itself: the resolved loops do not cross.
        const QPointF probe = ring.front();
        int around = 0;
        for (const QPolygonF& other : loops)
        {
            if (&other == &ring || other.size() < 3)
                continue;
            if (other.containsPoint(probe, Qt::OddEvenFill))
                ++around;
        }
        return around % 2 == 1;
    };
    size_t loopIndex = 0;
    QPainterPath subpath;
    const auto flush = [&]() {
        if (subpath.elementCount() < 2)
        {
            subpath = QPainterPath();
            return;
        }

        fla::Edge* edge = new fla::Edge(shape);
        const bool hole = loopIndex < loops.size() && isHole(loops[loopIndex]);
        ++loopIndex;
        if ((signedArea(subpath) >= 0.0) != hole)
            edge->fillStyle1 = kStyleIndex;
        else
            edge->fillStyle0 = kStyleIndex;

        // The resolved outline is a dense polygon: the stroker and the
        // simplification both flatten curves into short straight runs. Fitted
        // again, as the pencil fits a freehand stroke, each loop becomes a
        // few cubics, as a brush stroke in an FLA holds them.
        std::vector<fla::Point> ring;
        const QPolygonF polygon = subpath.toFillPolygon();
        for (const QPointF& point : polygon)
            ring.push_back(fla::Point(point.x(), point.y()));
        if (ring.size() > 1 &&
            std::hypot(ring.back().x - ring.front().x, ring.back().y - ring.front().y) > 1.0e-6)
        {
            ring.push_back(ring.front());
        }

        double fitTolerance = tolerance;
        // Spend a quarter of the precision budget removing the dense
        // sweep vertices. Keep curved runs sampled for the cubic fit.
        if (reduce && ring.size() >= 32)
        {
            auto lean = fla::BrushStroke::reduceOutline(ring, tolerance * 0.25);
            if (lean.size() < ring.size())
            {
                ring = std::move(lean);
                fitTolerance *= 0.75;
            }
        }
        // The fit sees only the points: with none along a long straight edge
        // a curve could bulge away from it unnoticed.
        std::vector<fla::Point> spaced;
        for (size_t i = 0; i < ring.size(); ++i)
        {
            if (i > 0)
            {
                const fla::Point a = ring[i - 1];
                const double dx = ring[i].x - a.x;
                const double dy = ring[i].y - a.y;
                const int count = static_cast<int>(std::clamp(std::hypot(dx, dy) / (6.0 * tolerance), 1.0, 16.0));
                for (int k = 1; k < count; ++k)
                    spaced.push_back(fla::Point(a.x + dx * k / count, a.y + dy * k / count));
            }
            spaced.push_back(ring[i]);
        }
        ring = std::move(spaced);

        fla::CurveFit::Options options;
        options.tolerance = fitTolerance;
        options.minimumSpacing = fitTolerance * 0.4;
        fla::EditablePath fitted = fla::CurveFit::fit(ring, options);
        if (fitted.anchors.size() >= 2)
        {
            // Ending where it began makes it a loop; the fitter may keep the
            // seam point as a last anchor, which the closing segment covers.
            const fla::Point& first = fitted.anchors.front().position;
            const fla::Point& last = fitted.anchors.back().position;
            if (fitted.anchors.size() > 2 &&
                std::hypot(last.x - first.x, last.y - first.y) < 1.0e-6)
            {
                fitted.anchors.front().inHandle = fitted.anchors.back().inHandle;
                fitted.anchors.pop_back();
            }
            fitted.closed = true;
            fitted.applyTo(*edge);
        }
        else
        {
            // Too little to fit: the polygon as it is.
            fla::Path* path = new fla::Path(edge);
            path->segments.push_back(new fla::PathSegment(
                fla::PathSegment::Command::Move, {ring.front()}, path));
            for (size_t i = 1; i < ring.size(); ++i)
            {
                path->segments.push_back(new fla::PathSegment(
                    fla::PathSegment::Command::Line, {ring[i]}, path));
            }
            edge->paths.push_back(path);
        }

        shape->edges.push_back(edge);
        subpath = QPainterPath();
    };

    for (int i = 0; i < outline.elementCount(); ++i)
    {
        const QPainterPath::Element& element = outline.elementAt(i);
        if (element.type == QPainterPath::MoveToElement)
        {
            flush();
            subpath.moveTo(element.x, element.y);
        }
        else if (element.type == QPainterPath::LineToElement)
        {
            subpath.lineTo(element.x, element.y);
        }
        else if (element.type == QPainterPath::CurveToElement && i + 2 < outline.elementCount())
        {
            const QPainterPath::Element& c2 = outline.elementAt(i + 1);
            const QPainterPath::Element& end = outline.elementAt(i + 2);
            subpath.cubicTo(element.x, element.y, c2.x, c2.y, end.x, end.y);
            i += 2;
        }
    }
    flush();

    if (shape->edges.empty())
    {
        delete shape;
        return nullptr;
    }

    const QRectF bounds = outline.boundingRect();
    shape->localBounds = fla::Rect(fla::Point(bounds.left(), bounds.top()),
        fla::Point(bounds.right(), bounds.bottom()));
    shape->bounds = shape->localBounds;
    fla::DrawingStyle::fitFills(*shape);
    return shape;
}

fla::Shape* brushOutlineShape(const std::vector<fla::Point>& points, double width,
    bool smooth, fla::Frame* parent, const fla::DrawingStyle& style, bool asFill)
{
    return outlineShape(brushOutline(points, width, smooth, 1.0), 0.3, parent, style, asFill);
}

QPainterPath sweptOutline(const std::vector<fla::BrushDab>& dabs, double zoom)
{
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    for (const std::vector<fla::Point>& polygon : fla::BrushStroke::sweep(dabs, zoom))
    {
        if (polygon.size() < 3)
            continue;
        QPolygonF ring;
        ring.reserve(static_cast<int>(polygon.size()));
        for (const fla::Point& point : polygon)
            ring << QPointF(point.x, point.y);
        path.addPolygon(ring);
        path.closeSubpath();
    }
    return path;
}

/// \a polygon grown about its center by a few thousandths of a pixel, a
/// different amount for each \a index. Merging areas goes wrong, losing
/// whole stretches of paint, where the edges of two lie exactly on each
/// other, as they do along a straight stroke or one that is its own mirror
/// image. Grown, no two do.
static QPolygonF apart(const QPolygonF& polygon, size_t index, double pixel)
{
    // Multiples of the golden ratio, so near indices never fall together.
    const double by = 0.004 * pixel * (1.0 + std::fmod(static_cast<double>(index) * 0.6180339887498949, 1.0));
    const QRectF box = polygon.boundingRect();
    const double half = std::max(box.width(), box.height()) / 2.0;
    if (!(half > 0.0))
        return polygon;
    const QPointF center = box.center();
    QPolygonF grown;
    grown.reserve(polygon.size());
    for (const QPointF& point : polygon)
        grown << center + (point - center) * (1.0 + by / half);
    return grown;
}

/// Areas, each resolved on its own, merged into one outline.
static QPainterPath joined(const std::vector<QPainterPath>& areas, double pixel)
{
    QPainterPath all;
    all.setFillRule(Qt::WindingFill);
    size_t index = 0;
    for (const QPainterPath& area : areas)
    {
        // Outlines wound one way and holes the other, so every area counts
        // once under the winding rule, mirrored or not.
        const QList<QPolygonF> loops = area.toSubpathPolygons();
        for (const QPolygonF& loop : loops)
        {
            if (loop.size() < 3)
                continue;
            int around = 0;
            for (const QPolygonF& other : loops)
            {
                if (&other != &loop && other.boundingRect().contains(loop.front()) &&
                    other.containsPoint(loop.front(), Qt::OddEvenFill))
                    ++around;
            }
            double turn = 0.0;
            for (int i = 0; i < loop.size(); ++i)
            {
                const QPointF& a = loop[i];
                const QPointF& b = loop[(i + 1) % loop.size()];
                turn += a.x() * b.y() - b.x() * a.y();
            }
            QPolygonF ring = apart(loop, ++index, pixel);
            if ((turn < 0.0) != (around % 2 == 1))
                std::reverse(ring.begin(), ring.end());
            all.addPolygon(ring);
            all.closeSubpath();
        }
    }
    return all.simplified();
}

/// The area a finished stroke covers, with its \a copies and the inside of a
/// closed one (\a loop, empty for none), as one outline with no overlaps.
/// Merging thousands of hulls at once costs far more than their number,
/// since each crosses the many beside it. Short runs are merged on their
/// own, which leaves only their edges to join.
static QPainterPath strokeArea(const std::vector<fla::BrushDab>& dabs, double zoom, double tolerance,
    const std::vector<QTransform>& copies, const QPolygonF& loop = {})
{
    const std::vector<fla::BrushDab> lean = fla::BrushStroke::reduceDabs(dabs, tolerance);
    if (lean.empty())
        return {};
    const double pixel = 1.0 / zoom;
    constexpr size_t kRun = 12;
    // Neighboring runs share a dab, so no gap opens between them.
    std::vector<QPainterPath> runs(lean.size() < 2 ? 1 : (lean.size() - 2) / kRun + 1);
    fla::parallelFor(runs.size(), 1, [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i)
        {
            const size_t first = i * kRun;
            const size_t last = std::min(first + kRun + 1, lean.size());
            QPainterPath path;
            path.setFillRule(Qt::WindingFill);
            size_t index = first;
            for (const std::vector<fla::Point>& polygon : fla::BrushStroke::sweep(std::vector<fla::BrushDab>(
                     lean.begin() + static_cast<long long>(first), lean.begin() + static_cast<long long>(last)), zoom))
            {
                if (polygon.size() < 3)
                    continue;
                QPolygonF ring;
                ring.reserve(static_cast<int>(polygon.size()));
                for (const fla::Point& point : polygon)
                    ring << QPointF(point.x, point.y);
                path.addPolygon(apart(ring, ++index, pixel));
                path.closeSubpath();
            }
            runs[i] = path.simplified();
        }
    });
    if (!loop.isEmpty())
    {
        QPainterPath inside;
        inside.addPolygon(loop);
        inside.closeSubpath();
        runs.push_back(inside.simplified());
    }
    QPainterPath area = joined(runs, pixel);
    if (!copies.empty())
    {
        std::vector<QPainterPath> all{area};
        for (const QTransform& copy : copies)
            all.push_back(copy.map(area));
        area = joined(all, pixel);
    }
    return area;
}

// --------------------------------------------------------- sweep preview

namespace {

/// Whether two dabs sweep the same area. The tip's shape is shared by
/// every dab of one build and made afresh for the next, so it is compared
/// by its points when the pointers differ.
bool sameDab(const fla::BrushDab& a, const fla::BrushDab& b)
{
    if (a.x != b.x || a.y != b.y || a.width != b.width || a.height != b.height || a.angle != b.angle ||
        a.rectangular != b.rectangular)
        return false;
    if (a.shape == b.shape)
        return true;
    if (!a.shape || !b.shape || a.shape->size() != b.shape->size())
        return false;
    for (size_t i = 0; i < a.shape->size(); ++i)
    {
        if ((*a.shape)[i].x != (*b.shape)[i].x || (*a.shape)[i].y != (*b.shape)[i].y)
            return false;
    }
    return true;
}

/// How many dabs from the start two builds of a stroke agree on.
size_t samePrefix(const std::vector<fla::BrushDab>& a, const std::vector<fla::BrushDab>& b)
{
    const size_t most = std::min(a.size(), b.size());
    size_t n = 0;
    while (n < most && sameDab(a[n], b[n]))
        ++n;
    return n;
}

/// The device pixels a painter's device measures: a widget's logical size
/// at its ratio, an image's pixels as they are.
QSize devicePixels(const QPaintDevice* device, qreal ratio)
{
    if (device->devType() == QInternal::Image || device->devType() == QInternal::Pixmap)
        return QSize(device->width(), device->height());
    return QSize(static_cast<int>(std::ceil(device->width() * ratio)),
        static_cast<int>(std::ceil(device->height() * ratio)));
}

/// How many of \a dabs lie at least \a reach behind the last, along the
/// line through their centers.
size_t dabsBehind(const std::vector<fla::BrushDab>& dabs, double reach)
{
    double back = 0.0;
    for (size_t i = dabs.size(); i > 1; --i)
    {
        back += std::hypot(dabs[i - 1].x - dabs[i - 2].x, dabs[i - 1].y - dabs[i - 2].y);
        if (back >= reach)
            return i - 1;
    }
    return 0;
}

} // namespace

double settleReach(const fla::BrushSettings& settings, double zoom)
{
    const double pixel = 1.0 / std::max(zoom, 1.0e-6);
    const bool percent = settings.taperUnits == fla::BrushSettings::TaperUnits::Percent;
    if (percent && (settings.taperStart > 0.0 || settings.taperEnd > 0.0))
        return std::numeric_limits<double>::infinity();
    // The smoothing of the line, its pressure and its speed reaches back
    // up to about 24 screen pixels, the heading two more.
    double reach = 40.0 * pixel;
    if (!percent)
        reach += std::max(0.0, settings.taperEnd);
    return reach;
}

void SweepPreview::reset()
{
    filters = {};
    _image = QImage();
    _tailSaved = QImage();
    _baked.clear();
    _previous.clear();
    _painted = QRect();
    _tailRect = QRect();
    _pixels = QSize();
    _shown = QImage();
    _shownBrush = QBrush();
}

bool SweepPreview::prepare(QPainter& painter, const std::vector<QTransform>& copies, const QColor& color)
{
    const QPaintEngine* engine = painter.paintEngine();
    if (!engine || engine->type() != QPaintEngine::Raster || !painter.device())
        return false;
    const qreal ratio = painter.device()->devicePixelRatioF();
    const QSize pixels = devicePixels(painter.device(), ratio);
    // From the painter's coordinates to device pixels (the combined
    // transform carries the device pixel ratio); the image is kept in
    // device pixels with no ratio of its own, so this maps straight into it.
    const QTransform transform = painter.combinedTransform();
    if (pixels.isEmpty())
        return false;
    const bool same = !_image.isNull() && pixels == _pixels && ratio == _ratio && transform == _transform &&
        copies == _copies && color.rgb() == _color;
    if (same)
        return true;
    if (_image.isNull() || _image.size() != pixels)
    {
        _image = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
        if (_image.isNull())
            return false;
    }
    _image.setDevicePixelRatio(1.0);
    _image.fill(Qt::transparent);
    _tailSaved = QImage();
    _shown = QImage();
    _baked.clear();
    _previous.clear();
    _painted = QRect();
    _tailRect = QRect();
    _pixels = pixels;
    _ratio = ratio;
    _transform = transform;
    _copies = copies;
    _color = color.rgb();
    return true;
}

std::vector<SweepPreview::Piece> SweepPreview::pieces(const std::vector<fla::BrushDab>& dabs, double zoom) const
{
    // A tenth of a pixel is less than antialiasing shows.
    const double scale = std::sqrt(std::fabs(_transform.determinant()));
    const std::vector<fla::BrushDab> lean = fla::BrushStroke::reduceDabs(dabs, 0.1 / std::max(scale, 1.0e-6));
    // Hulls filled together have no seams between them, but cost more the
    // more of them overlap.
    constexpr size_t kRun = 24;
    const size_t runs = lean.size() < 2 ? 1 : (lean.size() - 2) / kRun + 1;
    std::vector<QTransform> placed{_transform};
    for (const QTransform& copy : _copies)
        placed.push_back(copy * _transform);
    std::vector<Piece> made(runs * placed.size());
    fla::parallelFor(runs, 4, [&](size_t from, size_t to) {
        for (size_t run = from; run < to; ++run)
        {
            const size_t first = run * kRun;
            const size_t last = std::min(first + kRun + 1, lean.size());
            const auto swept = fla::BrushStroke::sweep(std::vector<fla::BrushDab>(
                lean.begin() + static_cast<long long>(first), lean.begin() + static_cast<long long>(last)), zoom);
            for (size_t copy = 0; copy < placed.size(); ++copy)
            {
                Piece& piece = made[run * placed.size() + copy];
                QRectF all;
                for (const std::vector<fla::Point>& polygon : swept)
                {
                    if (polygon.size() < 3)
                        continue;
                    QPolygonF ring;
                    ring.reserve(static_cast<int>(polygon.size()) + 1);
                    for (const fla::Point& point : polygon)
                        ring << placed[copy].map(QPointF(point.x, point.y));
                    ring << ring.front();
                    piece.bounds.push_back(ring.boundingRect());
                    all |= piece.bounds.back();
                    piece.polygons.push_back(std::move(ring));
                }
                // Antialiasing reaches a pixel past the outline.
                piece.area = all.toAlignedRect().adjusted(-2, -2, 2, 2) & _image.rect();
            }
        }
    });
    return made;
}

QRect SweepPreview::area(const std::vector<Piece>& pieces) const
{
    QRect all;
    for (const Piece& piece : pieces)
        all |= piece.area;
    return all;
}

void SweepPreview::fill(const std::vector<Piece>& pieces)
{
    brushpaint::eachBand(_image, area(pieces), [&](QImage& view, const QRect& band) {
        QPainter painter(&view);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.translate(0, -band.top());
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(_color));
        for (const Piece& piece : pieces)
        {
            if (!piece.area.intersects(band))
                continue;
            QPainterPath path;
            path.setFillRule(piece.rule);
            for (size_t i = 0; i < piece.polygons.size(); ++i)
            {
                if (piece.bounds[i].bottom() >= band.top() - 1 && piece.bounds[i].top() <= band.bottom() + 2)
                    path.addPolygon(piece.polygons[i]);
            }
            if (!path.isEmpty())
                painter.drawPath(path);
        }
    });
}

void SweepPreview::restoreTail()
{
    if (_tailRect.isEmpty() || _tailSaved.isNull())
    {
        _tailRect = QRect();
        return;
    }
    const size_t bytes = static_cast<size_t>(_tailRect.width()) * 4;
    for (int y = 0; y < _tailRect.height(); ++y)
    {
        std::memcpy(_image.scanLine(_tailRect.y() + y) + static_cast<size_t>(_tailRect.x()) * 4,
            _tailSaved.constScanLine(y), bytes);
    }
    _tailRect = QRect();
}

void SweepPreview::paint(QPainter& painter, const std::vector<fla::BrushDab>& dabs, double zoom,
    const std::vector<QTransform>& copies, double reach, const QPolygonF& loop)
{
    const QBrush brush = painter.brush();
    const bool textured = brush.style() == Qt::TexturePattern;
    // Under a texture only the area counts, and any opaque color marks it.
    const QColor color = textured ? QColor(Qt::black) : brush.color();
    if (dabs.empty() || (!textured && brush.style() != Qt::SolidPattern) || !prepare(painter, copies, color))
    {
        // Fewer hulls, for the GPU to take in with every move. Its edges are
        // finer than the raster ones, and a tenth of a pixel shows as a ripple.
        const double scale = std::sqrt(std::fabs(painter.combinedTransform().determinant()));
        QPainterPath path = sweptOutline(fla::BrushStroke::reduceDabs(dabs, 0.02 / std::max(scale, 1.0e-6)), zoom);
        if (!loop.isEmpty())
        {
            // Wound as the hulls are, so neither cuts a hole in the other.
            QPainterPath inside;
            inside.addPolygon(loop);
            inside.closeSubpath();
            path.addPath(signedArea(inside) >= 0.0 ? inside : inside.toReversed());
        }
        drawaids::drawWithCopies(painter, path, copies);
        return;
    }

    QRect dirty = _tailRect;
    restoreTail();
    // The dabs kept must still be the stroke's; when one behind the pen has
    // changed, the image starts over.
    if (samePrefix(_baked, dabs) < _baked.size())
    {
        dirty |= _painted;
        _image.fill(Qt::transparent);
        _baked.clear();
        _painted = QRect();
    }
    // What has settled: the dabs this build and the last agree on, out of
    // the pen's reach, and never the one under the pen.
    const size_t settled = std::isfinite(reach)
        ? std::min({samePrefix(_previous, dabs), dabsBehind(dabs, reach), dabs.size() - 1}) : 0;
    if (settled > _baked.size() && settled >= 2)
    {
        // The hulls from the last dab in the image on to the last settled.
        const size_t from = _baked.empty() ? 0 : _baked.size() - 1;
        const auto part = pieces(std::vector<fla::BrushDab>(dabs.begin() + static_cast<long long>(from),
            dabs.begin() + static_cast<long long>(settled)), zoom);
        const QRect touched = area(part);
        _painted |= touched;
        dirty |= touched;
        fill(part);
        _baked.assign(dabs.begin(), dabs.begin() + static_cast<long long>(settled));
    }
    _previous = dabs;

    // The tail, from the last dab in the image to the pen, for this paint
    // only: what it covers is kept to put back next time.
    const size_t from = _baked.empty() ? 0 : _baked.size() - 1;
    auto tail = pieces(std::vector<fla::BrushDab>(dabs.begin() + static_cast<long long>(from), dabs.end()), zoom);
    if (!loop.isEmpty())
    {
        const auto inside = [&](const QTransform& placed) {
            Piece piece;
            piece.rule = Qt::OddEvenFill;
            piece.polygons.push_back(placed.map(loop));
            piece.bounds.push_back(piece.polygons.back().boundingRect());
            piece.area = piece.bounds.back().toAlignedRect().adjusted(-2, -2, 2, 2) & _image.rect();
            tail.push_back(std::move(piece));
        };
        inside(_transform);
        for (const QTransform& copy : _copies)
            inside(copy * _transform);
    }
    _tailRect = area(tail);
    if (!_tailRect.isEmpty())
    {
        _tailSaved = _image.copy(_tailRect);
        _painted |= _tailRect;
        dirty |= _tailRect;
        fill(tail);
    }

    if (_painted.isEmpty())
        return;
    const QImage* shown = &_image;
    if (textured)
    {
        if (_shown.size() != _image.size())
        {
            _shown = QImage(_image.size(), QImage::Format_ARGB32_Premultiplied);
            if (_shown.isNull())
                return;
            _shown.fill(Qt::transparent);
            dirty = _painted;
        }
        // Another grain or color: all of it is laid on again.
        if (!(brush == _shownBrush))
            dirty |= _painted;
        _shownBrush = brush;
        brushpaint::layOver(_shown, _image, dirty, _transform, brush, QPainter::CompositionMode_SourceIn,
            painter.testRenderHint(QPainter::SmoothPixmapTransform));
        shown = &_shown;
    }
    // The painted pixels back onto the device, pixel for pixel: the target
    // is in the painter's logical pixels, the source in the image's.
    painter.save();
    painter.setWorldTransform(QTransform());
    if (!textured)
        painter.setOpacity(painter.opacity() * color.alphaF());
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    const QRectF target(_painted.x() / _ratio, _painted.y() / _ratio, _painted.width() / _ratio,
        _painted.height() / _ratio);
    painter.drawImage(target, *shown, QRectF(_painted));
    painter.restore();
}

// ---------------------------------------------------------------- brush

void StampPreview::reset()
{
    _image = QImage();
    _tailSaved = QImage();
    _shown = QImage();
    _paper = QBrush();
    _baked.clear();
    _previous.clear();
    _painted = QRect();
    _tailRect = QRect();
}

void StampPreview::paint(QPainter& painter, const QSizeF& view, const fla::DrawingStyle& style,
    const std::vector<fla::BrushDab>& dabs, const std::vector<QTransform>& copies, const QPolygonF& loop,
    const QImage& tip, const QBrush& paper, double reach)
{
    if (dabs.empty() || tip.isNull() || view.isEmpty() || !painter.device())
        return;
    // The screen's own pixels, or the paint canvas's two to a stage pixel
    // when zoomed in past them, so the paint looks as it will land.
    const QTransform world = painter.combinedTransform();
    const double scale = std::sqrt(std::fabs(world.determinant()));
    if (!(scale > 0.0) || !std::isfinite(scale))
        return;
    const double ratio = painter.device()->devicePixelRatioF();
    const double shrink = std::min(1.0, 2.0 / scale);
    const QTransform toPixels = world * QTransform::fromScale(shrink, shrink);
    const QSize size(static_cast<int>(std::ceil(view.width() * ratio * shrink)) + 1,
        static_cast<int>(std::ceil(view.height() * ratio * shrink)) + 1);
    if (_image.size() != size || _toPixels != toPixels || _copies != copies || _tip != tip.cacheKey())
    {
        reset();
        _image = QImage(size, QImage::Format_ARGB32_Premultiplied);
        if (_image.isNull())
            return;
        _image.fill(Qt::transparent);
        _toPixels = toPixels;
        _copies = copies;
        _tip = tip.cacheKey();
    }

    const std::vector<fla::BrushDab> stamps =
        fla::material::stamps(dabs.data(), dabs.size(), std::max(0.01, style.bitmapSpacing / 100.0));
    const auto same = [&stamps](const std::vector<fla::BrushDab>& before) {
        const size_t most = std::min(before.size(), stamps.size());
        size_t n = 0;
        while (n < most && sameDab(before[n], stamps[n]) && before[n].opacity == stamps[n].opacity &&
            before[n].pressure == stamps[n].pressure)
            ++n;
        return n;
    };
    const auto press = [&](size_t from, size_t to) {
        const std::vector<fla::BrushDab> part(stamps.begin() + static_cast<long long>(from),
            stamps.begin() + static_cast<long long>(to));
        const std::vector<fla::BrushDab> all = withCopies(part, _copies);
        std::vector<brushpaint::Imprint> imprints;
        for (size_t copy = 0; copy <= _copies.size(); ++copy)
            brushpaint::addImprints(imprints, style,
                std::vector<fla::BrushDab>(all.begin() + static_cast<long long>(copy * part.size()),
                    all.begin() + static_cast<long long>((copy + 1) * part.size())),
                _toPixels, tip.size(), copy > 0 && _copies[copy - 1].determinant() < 0.0);
        return imprints;
    };
    const auto areaOf = [&](const std::vector<brushpaint::Imprint>& imprints) {
        QRect area;
        for (const brushpaint::Imprint& imprint : imprints)
            area |= imprint.box & _image.rect();
        return area;
    };

    QRect dirty = _tailRect;
    if (!_tailRect.isEmpty())
    {
        QPainter back(&_image);
        back.setCompositionMode(QPainter::CompositionMode_Source);
        back.drawImage(_tailRect.topLeft(), _tailSaved);
    }
    _tailRect = QRect();
    // As SweepPreview: what is kept must still be the stroke's. A closed
    // loop's inside goes under the stamps, so then all are pressed again.
    if (same(_baked) < _baked.size() || (!loop.isEmpty() && !_baked.empty()))
    {
        dirty |= _painted;
        _image.fill(Qt::transparent);
        _baked.clear();
        _painted = QRect();
    }
    const size_t settled = std::isfinite(reach) && loop.isEmpty()
        ? std::min({same(_previous), dabsBehind(stamps, reach), stamps.size() - 1}) : 0;
    const bool buildUp = brushpaint::buildsUp(style);
    if (settled > _baked.size())
    {
        const auto part = press(_baked.size(), settled);
        const QRect touched = areaOf(part);
        _painted |= touched;
        dirty |= touched;
        brushpaint::press(_image, part, tip, buildUp);
        _baked.assign(stamps.begin(), stamps.begin() + static_cast<long long>(settled));
    }
    _previous = stamps;

    const auto tail = press(_baked.size(), stamps.size());
    _tailRect = areaOf(tail);
    std::vector<QPolygonF> insides;
    if (!loop.isEmpty())
    {
        insides.push_back(_toPixels.map(loop));
        for (const QTransform& copy : _copies)
            insides.push_back((copy * _toPixels).map(loop));
        for (const QPolygonF& inside : insides)
            _tailRect |= inside.boundingRect().toAlignedRect().adjusted(-2, -2, 2, 2) & _image.rect();
    }
    if (!_tailRect.isEmpty())
    {
        _tailSaved = _image.copy(_tailRect);
        if (!insides.empty())
        {
            QPainter fill(&_image);
            fill.setRenderHint(QPainter::Antialiasing);
            fill.setPen(Qt::NoPen);
            fill.setBrush(QColor(style.fillColor[0], style.fillColor[1], style.fillColor[2], style.fillColor[3]));
            for (const QPolygonF& inside : insides)
                fill.drawPolygon(inside);
        }
        brushpaint::press(_image, tail, tip, buildUp);
        _painted |= _tailRect;
        dirty |= _tailRect;
    }
    if (_painted.isEmpty())
        return;

    const QImage* shown = &_image;
    if (paper.style() != Qt::NoBrush)
    {
        if (_shown.size() != _image.size())
        {
            _shown = QImage(_image.size(), QImage::Format_ARGB32_Premultiplied);
            if (_shown.isNull())
                return;
            _shown.fill(Qt::transparent);
        }
        if (!(paper == _paper))
            dirty |= _painted;
        _paper = paper;
        brushpaint::layOver(_shown, _image, dirty, _toPixels, paper, QPainter::CompositionMode_DestinationIn,
                            buildUp);
        shown = &_shown;
    }
    painter.save();
    painter.setWorldTransform(QTransform::fromScale(1.0 / (ratio * shrink), 1.0 / (ratio * shrink)));
    painter.setRenderHint(QPainter::SmoothPixmapTransform, shrink < 1.0);
    painter.drawImage(QRectF(_painted), *shown, QRectF(_painted));
    painter.restore();
}

QString BrushTool::name() const
{
    switch (_kind)
    {
    case Kind::Fluid: return "Brush";
    case Kind::Classic: return "Nib Brush";
    case Kind::Ink: return "Ink Brush";
    }
    return "Brush";
}

const fla::BrushSettings& BrushTool::settings() const
{
    switch (_kind)
    {
    case Kind::Classic: return _style.classicBrush;
    case Kind::Ink: return _style.inkBrush;
    case Kind::Fluid: break;
    }
    return _style.fluidBrush;
}

void BrushTool::takeSamples(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    const bool shift = event && (event->modifiers() & Qt::ShiftModifier);
    if (_pen)
    {
        for (const auto& sample : view.takeTabletSamples())
            addSample(sample, shift, view.zoom(), view.layerSpace());
        if (!_samples.empty())
            return;
    }
    fla::BrushSample sample;
    sample.x = documentPos.x();
    sample.y = documentPos.y();
    sample.pressure = _pen ? view.pressure() : 1.0;
    sample.time = event ? static_cast<double>(event->timestamp()) : 0.0;
    addSample(sample, shift, view.zoom(), view.layerSpace());
}

void BrushTool::addSample(fla::BrushSample sample, bool shift, double zoom, const QTransform& toStage)
{
    if (!_guideAxis && shift && !_samples.empty())
    {
        // Straight across or down the stage, however the layer is turned.
        const auto mapped = [](fla::BrushSample at, const QTransform& by) {
            const QPointF p = by.map(QPointF(at.x, at.y));
            at.x = p.x();
            at.y = p.y();
            return at;
        };
        const double scale = std::sqrt(std::fabs(toStage.determinant()));
        sample = mapped(sample, toStage);
        if (!fla::BrushStroke::constrainSample(sample, mapped(_samples.front(), toStage), zoom / scale, _axis))
            return;
        sample = mapped(sample, toStage.inverted());
    }
    if (_guideAxis == 1)
        sample.x = _guideAt;
    else if (_guideAxis == 2)
        sample.y = _guideAt;
    _samples.push_back(sample);
}

fla::BrushSettings BrushTool::effective(PhoenixView& view) const
{
    fla::BrushSettings brush = settings();
    if (!brush.useTilt && fla::material::grade(_style.brushTexture))
        brush.tiltStretch = 0;
    brush.angle = view.angleInLayer(brush.angle);
    if (brush.sizeFollowsCamera)
        brush.size /= view.cameraScaleFor(view.activeFrame());
    return brush;
}

bool BrushTool::mousePress(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    if (event->button() != Qt::LeftButton || !view.activeFrame())
        return false;
    if (!view.layerInSight())
        return true;

    // Paint Inside keeps to the region the stroke begins in, so that is
    // found now, before anything is drawn.
    _insideShape = nullptr;
    _insideFace = -1;
    _insideRegions.reset();
    if (_style.brushMode == fla::DrawingStyle::BrushMode::Inside)
    {
        Arranged hit;
        int face = -1;
        if (regionUnder(view, documentPos, hit, face, false))
        {
            _insideShape = hit.shape;
            _insideFace = face;
            _insideRegions = std::move(hit.regions);
            _insidePlaced = hit.placed;
        }
    }

    _drawing = true;
    _samples.clear();
    _preview.reset();
    _previewTip = {};
    _previewGrain = QBrush();
    _stamps.reset();
    _axis = 0;
    // Snap to Guides: a stroke begun on a ruler guide keeps to it.
    _guideAxis = 0;
    if (_style.brushSnapGuides)
    {
        std::vector<double> xs;
        std::vector<double> ys;
        view.toolGuides(xs, ys);
        double nearest = 8.0 / std::max(view.zoom(), 1.0e-6);
        for (double x : xs)
        {
            if (std::fabs(documentPos.x() - x) < nearest)
            {
                nearest = std::fabs(documentPos.x() - x);
                _guideAxis = 1;
                _guideAt = x;
            }
        }
        for (double y : ys)
        {
            if (std::fabs(documentPos.y() - y) < nearest)
            {
                nearest = std::fabs(documentPos.y() - y);
                _guideAxis = 2;
                _guideAt = y;
            }
        }
    }
    _pen = view.penDown();
    takeSamples(view, event, documentPos);
    view.update();
    return true;
}

bool BrushTool::mouseMove(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    _hover = documentPos;
    _hoverValid = true;

    if (_drawing)
        takeSamples(view, event, documentPos);

    view.update();
    return _drawing;
}

bool BrushTool::mouseRelease(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    if (event->button() != Qt::LeftButton || !_drawing)
        return false;

    takeSamples(view, event, documentPos);
    _drawing = false;
    finish(view);
    return true;
}

bool BrushTool::keyPress(PhoenixView& view, QKeyEvent* event)
{
    if (event->key() != Qt::Key_Escape || !_drawing)
        return false;

    deactivate(view);
    return true;
}

static QPolygonF closedLoop(const std::vector<fla::BrushDab>& dabs, double size, double zoom, bool enabled)
{
    QPolygonF loop;
    if (!enabled || dabs.size() < 3)
        return loop;
    double length = 0.0;
    for (size_t i = 1; i < dabs.size(); ++i)
        length += std::hypot(dabs[i].x - dabs[i - 1].x, dabs[i].y - dabs[i - 1].y);
    // Closed when it ends near where it began, having gone round.
    const double reach = std::max(size, 8.0 / std::max(zoom, 1.0e-6));
    const double gap = std::hypot(dabs.back().x - dabs.front().x, dabs.back().y - dabs.front().y);
    if (gap > reach || length < reach * 4.0)
        return loop;
    loop.reserve(dabs.size());
    for (const fla::BrushDab& dab : dabs)
        loop.push_back(QPointF(dab.x, dab.y));
    return loop;
}

static void recordPaint(fla::Shape& shape, const fla::DrawingStyle& style,
    const std::vector<fla::BrushDab>& dabs, const std::vector<QTransform>& copies, bool fill)
{
    const auto spec = brushpaint::texture(style);
    if (!spec.valid())
        return;
    shape.isDrawingObject = true;
    fla::texture::set(shape.extraAttributes, spec);
    if (fla::material::needsProfile(spec, style.brushTexturePressure))
        fla::material::set(shape, {withCopies(dabs, copies), dabs.size(), style.brushTexturePressure, fill});
}

// Retain only the most recent gesture. The command and frame identify
// when its samples still describe the artwork on the stage.
struct BrushTool::Stroke
{
    fla::DrawingStyle style;
    fla::BrushSettings brush;
    std::vector<fla::BrushSample> samples;
    std::vector<QTransform> copies;
    double zoom = 1.0;
    fla::Frame* frame = nullptr;
    const fla::Command* command = nullptr;
    fla::Element* element = nullptr;
    // Prefer the existing undo tiles over another copy of the canvas.
    std::shared_ptr<const PaintTiles> underTiles;
    QImage background;
    QPoint backgroundAt;
    QRect footprint;
};

fla::Shape* BrushTool::vectorShape(const Stroke& stroke, const std::vector<fla::BrushDab>& dabs)
{
    const double precision = std::clamp(stroke.brush.precision, 0, 100) / 100.0;
    const double tolerance = (0.15 + (1.0 - precision) * 1.35) / stroke.zoom;
    const QPolygonF loop = closedLoop(dabs, stroke.brush.size, stroke.zoom, stroke.style.brushAutoFill);
    const QPainterPath outline = strokeArea(dabs, stroke.zoom, tolerance * 0.1, stroke.copies, loop);
    auto* shape = outlineShape(outline, tolerance,
        stroke.frame, stroke.style, true, true);
    if (shape)
        recordPaint(*shape, stroke.style, dabs, stroke.copies, !loop.isEmpty());
    return shape;
}

QString BrushTool::paintSamples(PhoenixView& view, fla::Frame& frame, const std::vector<fla::BrushSample>& samples)
{
    Stroke stroke;
    stroke.style = _style;
    stroke.brush = settings();
    stroke.frame = &frame;
    const auto dabs = fla::BrushStroke::dabs(samples, stroke.brush, stroke.zoom, true);
    if (dabs.empty())
        return "These samples produced no brush marks.";
    if (_style.bitmapBrush)
    {
        QString error;
        paintBitmap(view, stroke, dabs, false, &error);
        return error;
    }
    auto* shape = vectorShape(stroke, dabs);
    if (!shape)
        return "These samples have no paintable outline.";
    shape->isDrawingObject = true;
    _commandStack.push(fla::CommandPtr(new fla::AddElementCommand(&frame, shape, "Brush Stroke", &_selection)));
    return {};
}

bool BrushTool::canRefine(PhoenixView& view) const
{
    if (_drawing || !_lastStroke || !_lastStroke->frame || !_lastStroke->command ||
        _lastStroke->command != _commandStack.topCommand() || _lastStroke->frame != view.activeFrame())
        return false;
    const auto& elements = _lastStroke->frame->elements;
    const auto* element = _lastStroke->element;
    return std::find(elements.begin(), elements.end(), element) != elements.end() &&
        !element->isLocked && element->visible &&
        (_lastStroke->style.bitmapBrush || _selection.contains(element));
}

void BrushTool::refineLast(PhoenixView& view)
{
    if (!canRefine(view))
        return;
    auto stroke = _lastStroke;
    auto* dialog = new QDialog(&view);
    dialog->setWindowTitle("Refine Last Brush Stroke");
    auto* form = new QFormLayout(dialog);
    const auto field = [form, dialog](const QString& name, int value, int limit, const QString& suffix) {
        auto* spin = new QSpinBox(dialog);
        spin->setRange(0, limit);
        spin->setSuffix(suffix);
        spin->setValue(value);
        form->addRow(name, spin);
        return spin;
    };
    auto* smoothing = field("Smoothing", stroke->brush.smoothing, 100, "%");
    const bool pixels = stroke->brush.taperUnits == fla::BrushSettings::TaperUnits::Pixels;
    const QString units = pixels ? " px" : "%";
    auto* start = field("Taper start", qRound(stroke->brush.taperStart), pixels ? 2000 : 50, units);
    auto* end = field("Taper end", qRound(stroke->brush.taperEnd), pixels ? 2000 : 50, units);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    modal::open(dialog, [this, &view, stroke, smoothing, start, end](int result) {
        if (result != QDialog::Accepted || stroke != _lastStroke || !canRefine(view))
            return;
        auto adjusted = std::make_shared<Stroke>(*stroke);
        auto& brush = adjusted->brush;
        brush.smoothing = smoothing->value();
        brush.taperStart = start->value();
        brush.taperEnd = end->value();
        if (brush.smoothing == stroke->brush.smoothing && brush.taperStart == stroke->brush.taperStart &&
            brush.taperEnd == stroke->brush.taperEnd)
            return;
        const auto dabs = fla::BrushStroke::dabs(adjusted->samples, brush, adjusted->zoom, true);
        if (adjusted->style.bitmapBrush)
        {
            // Stamp with the original color, texture, blend and symmetry.
            BrushTool replay(_kind, _selection, _commandStack, adjusted->style);
            replay._lastPixels = _lastPixels;
            replay._lastTiles = _lastTiles;
            replay.paintBitmap(view, *adjusted, dabs, true);
            if (adjusted->command == stroke->command)
                return;
            _lastPixels = replay._lastPixels;
            _lastTiles = replay._lastTiles;
        }
        else
        {
            std::unique_ptr<fla::Shape> shape(vectorShape(*adjusted, dabs));
            if (!shape)
                return;
            if (adjusted->style.lockFill)
            {
                const PhoenixView::LayerSpace space(view, this);
                const QRectF stage = view.stageInScope();
                fla::DrawingStyle::fitFillsTo(*shape, stage.left(), stage.top(), stage.right(), stage.bottom());
            }
            fla::DrawingStyle::fitFills(*shape);
            const auto path = fla::material::of(*shape);
            shape->extraAttributes = adjusted->element->extraAttributes;
            if (!path.dabs.empty())
                fla::material::set(*shape, path);
            view.refineBrushShape(*static_cast<fla::Shape*>(adjusted->element), *shape);
            adjusted->command = _commandStack.topCommand();
        }
        _lastStroke = adjusted;
    });
}

void BrushTool::finish(PhoenixView& view)
{
    _preview.reset();
    _stamps.reset();
    fla::Frame* frame = view.activeFrame();
    if (!frame || _samples.empty())
    {
        _samples.clear();
        view.update();
        return;
    }

    auto stroke = std::make_shared<Stroke>();
    stroke->style = _style;
    stroke->brush = effective(view);
    stroke->frame = frame;
    stroke->samples = drawaids::snapped(view, _samples);
    _samples.clear();
    stroke->copies = drawaids::copiesInScope(view);
    stroke->zoom = std::max(view.zoom(), 1.0e-6);
    const auto dabs = fla::BrushStroke::dabs(stroke->samples, stroke->brush, stroke->zoom, true);
    if (_style.bitmapBrush)
    {
        paintBitmap(view, *stroke, dabs, false);
        if (stroke->command)
            _lastStroke = stroke;
        return;
    }
    // Lock Fill: a gradient or bitmap over the whole stage, not the stroke.
    const auto lockFill = [&view, this](fla::Shape* painted) {
        if (!painted || !_style.lockFill)
            return;
        const QRectF stage = view.stageInScope();
        fla::DrawingStyle::fitFillsTo(*painted, stage.left(), stage.top(), stage.right(), stage.bottom());
    };

    // A textured stroke keeps its grain as its own object, so merging never
    // spreads the grain to other paint or takes it away.
    const bool textured = !_style.brushTexture.empty();

    using BrushMode = fla::DrawingStyle::BrushMode;
    const BrushMode mode = _style.brushMode;

    // The stroke and its copies across the symmetry axis are one shape, so
    // they merge, and move while still selected, together.
    fla::Shape* shape = vectorShape(*stroke, dabs);
    lockFill(shape);
    if (!shape)
    {
        view.update();
        return;
    }

    if (mode == BrushMode::Normal || mode == BrushMode::Fills)
    {
        placeDrawnElement(view, _commandStack, _selection, frame, shape, "Brush",
            _style.objectDrawing || textured, mode == BrushMode::Fills);
        if (view.justDrawn() == shape && _selection.contains(shape))
        {
            stroke->frame = view.activeFrame();
            stroke->element = shape;
            stroke->command = _commandStack.topCommand();
            _lastStroke = stroke;
        }
        return;
    }

    // The other modes keep only part of the stroke.
    std::unique_ptr<fla::Shape> whole(shape);
    fla::Shape* piece = nullptr;
    std::vector<Arranged> arranged;
    switch (mode)
    {
    case BrushMode::Behind:
        arranged = arrangeShapesIn(view, boundsOf(*whole));
        piece = restrictTo(*whole, arranged, [&](const fla::Point& point) {
            return !paintedAt(arranged, point);
        });
        break;

    case BrushMode::Selection:
        arranged = arrangeSelectedRegions(view, _selection);
        if (!arranged.empty())
        {
            piece = restrictTo(*whole, arranged, [&](const fla::Point& point) {
                return paintedAt(arranged, point);
            });
        }
        break;

    case BrushMode::Inside:
        if (_insideShape && _insideRegions)
        {
            Arranged began;
            began.shape = _insideShape;
            began.regions = std::move(_insideRegions);
            began.placed = _insidePlaced;
            arranged.push_back(std::move(began));
            const int face = _insideFace;
            piece = restrictTo(*whole, arranged, [&](const fla::Point& point) {
                return arranged.front().faceAt(point) == face;
            });
        }
        else
        {
            // Begun on empty stage: only empty stage is painted.
            arranged = arrangeShapesIn(view, boundsOf(*whole));
            piece = restrictTo(*whole, arranged, [&](const fla::Point& point) {
                return !paintedAt(arranged, point);
            });
        }
        break;

    case BrushMode::Repaint:
        // Only over paint already there, which it recolors.
        arranged = arrangeShapesIn(view, boundsOf(*whole));
        piece = restrictTo(*whole, arranged, [&](const fla::Point& point) {
            return paintedAt(arranged, point);
        });
        break;

    case BrushMode::Normal:
    case BrushMode::Fills:
        break;
    }

    _insideShape = nullptr;
    _insideFace = -1;
    _insideRegions.reset();

    if (!piece)
    {
        view.update();
        return;
    }

    piece->parent = frame;
    if (textured)
    {
        piece->extraAttributes = whole->extraAttributes;
        piece->isDrawingObject = true;
    }
    placeDrawnElement(view, _commandStack, _selection, frame, piece, "Brush",
        _style.objectDrawing || textured, true);
}

// The editable pixmap is cached by the view. History and background saves
// need an immutable version, so share unchanged tiles and encode the FLA
// payload only when a consumer actually requests it.
struct BrushTool::PaintTiles
{
    static constexpr int edge = 128;
    QSize size;
    // Keys stay in the first image's coordinate system even when a new
    // stroke extends the canvas left or up. Missing tiles are transparent.
    QPoint origin;
    QHash<QPoint, QImage> tiles;

    bool update(const QImage& image, QRect dirty, QPoint growth)
    {
        if (size.isEmpty())
            dirty = image.rect();
        else
            origin += growth;
        size = image.size();
        dirty.translate(origin);
        const auto aligned = [](int v) { return static_cast<int>(std::floor(double(v) / edge)) * edge; };
        for (int y = aligned(dirty.top()); y <= dirty.bottom(); y += edge)
            for (int x = aligned(dirty.left()); x <= dirty.right(); x += edge)
            {
                const QPoint at(x, y);
                // QImage::copy zero-pads partial tiles at the canvas edges.
                const QImage tile = image.copy(QRect(at - origin, QSize(edge, edge)));
                if (tile.isNull())
                    return false;
                if (const auto previous = tiles.constFind(at); previous != tiles.constEnd() && *previous == tile)
                    continue;
                const auto* begin = reinterpret_cast<const QRgb*>(tile.constBits());
                if (std::all_of(begin, begin + edge * edge, [](QRgb pixel) { return pixel == 0; }))
                    tiles.remove(at);
                else
                    tiles.insert(at, tile);
            }
        return true;
    }

    std::vector<uint8_t> encode() const
    {
        std::vector<uint32_t> pixels(static_cast<size_t>(size.width()) * size.height());
        for (auto it = tiles.constBegin(); it != tiles.constEnd(); ++it)
        {
            const QPoint at = it.key() - origin;
            const QRect visible = it->rect().translated(at).intersected(QRect(QPoint(), size));
            for (int y = visible.top(); y <= visible.bottom(); ++y)
                std::memcpy(pixels.data() + y * size.width() + visible.left(),
                    it->constScanLine(y - at.y()) + (visible.left() - at.x()) * sizeof(uint32_t),
                    visible.width() * sizeof(uint32_t));
        }
        return fla::encodeLosslessBitmap(size.width(), size.height(), pixels, fla::BitmapCompression::Balanced);
    }
};

static QRectF dabBounds(const std::vector<fla::BrushDab>& dabs)
{
    QRectF stroke;
    for (const fla::BrushDab& dab : dabs)
    {
        // A rotated rectangular tip can extend past either half-axis.
        const double reach = std::hypot(dab.width, dab.height) * 0.5 + 1.0;
        stroke = stroke.united(QRectF(dab.x - reach, dab.y - reach, reach * 2.0, reach * 2.0));
    }
    return stroke;
}

static QPainter::CompositionMode bitmapBlend(const fla::DrawingStyle& style)
{
    using Blend = fla::DrawingStyle::BitmapBlend;
    QPainter::CompositionMode mode = QPainter::CompositionMode_SourceOver;
    switch (style.bitmapBlend)
    {
    case Blend::Normal: mode = QPainter::CompositionMode_SourceOver; break;
    case Blend::Multiply: mode = QPainter::CompositionMode_Multiply; break;
    case Blend::Screen: mode = QPainter::CompositionMode_Screen; break;
    case Blend::Overlay: mode = QPainter::CompositionMode_Overlay; break;
    case Blend::Darken: mode = QPainter::CompositionMode_Darken; break;
    case Blend::Lighten: mode = QPainter::CompositionMode_Lighten; break;
    case Blend::Add: mode = QPainter::CompositionMode_Plus; break;
    }
    if (style.bitmapErase)
        mode = QPainter::CompositionMode_DestinationOut;
    return mode;
}

QBrush BrushTool::bitmapPaper(PhoenixView& view, const std::vector<fla::BrushDab>& dabs, size_t count, bool filled) const
{
    const auto spec = textureSpec();
    if (!spec.valid())
        return {};
    QBrush paper;
    if (fla::material::needsProfile(spec, _style.brushTexturePressure))
        paper = brushpaint::materialBrush(Qt::black, spec, {dabs, count, _style.brushTexturePressure, filled},
            view.textureTile(spec.name));
    return paper.style() == Qt::NoBrush ? view.texturedBrush(Qt::black, spec) : paper;
}

void BrushTool::previewBitmap(PhoenixView& view, QPainter& painter, const std::vector<fla::BrushDab>& source,
    const std::vector<QTransform>& copies, const fla::BrushSettings& brush)
{
    if (source.empty() || _style.bitmapOpacity <= 0)
        return;
    if (_previewTip.isNull())
    {
        const QColor color(_style.fillColor[0], _style.fillColor[1], _style.fillColor[2], _style.fillColor[3]);
        _previewTip = bitmapTip(view, color, source.front());
    }
    const QPolygonF loop = closedLoop(source, brush.size, view.zoom(), _style.brushAutoFill);
    QBrush paper;
    const auto spec = textureSpec();
    if (spec.valid() && fla::material::needsProfile(spec, _style.brushTexturePressure))
        paper = bitmapPaper(view, withCopies(source, copies), source.size(), !loop.isEmpty());
    else if (spec.valid())
    {
        // The same grain for the whole stroke, made once.
        if (_previewGrain.style() == Qt::NoBrush)
            _previewGrain = bitmapPaper(view, source, source.size(), false);
        paper = _previewGrain;
    }
    // A fade at the end moves along with the pen.
    const double reach = settleReach(brush, view.zoom()) + std::max(0.0, brush.fadeEnd);
    painter.save();
    painter.setOpacity(std::clamp(_style.bitmapOpacity / 100.0, 0.0, 1.0));
    painter.setCompositionMode(bitmapBlend(_style));
    _stamps.paint(painter, view.size(), _style, source, copies, loop, _previewTip, paper, reach);
    painter.restore();
}

void BrushTool::paintBitmap(PhoenixView& view, Stroke& gesture, const std::vector<fla::BrushDab>& source,
    bool refining, QString* error)
{
    auto* frame = gesture.frame;
    const auto mirrored = gesture.copies.empty() ? std::vector<fla::BrushDab>() : withCopies(source, gesture.copies);
    const auto& dabs = gesture.copies.empty() ? source : mirrored;
    const fla::FLADocument* fla = view.flaDocument();
    fla::Document* document = fla ? fla->document : nullptr;
    if (!document || dabs.empty())
    {
        view.update();
        return;
    }
    // Canvas pixels to a stage pixel, so paint stays crisp zoomed in a little.
    constexpr double kDensity = 2.0;
    constexpr int kMaxPixels = 8192;

    const QRectF stroke = dabBounds(dabs);
    // The frame's canvas: a library bitmap placed on it, marked as Phoenix's.
    fla::BitmapInstance* canvas = nullptr;
    for (fla::Element* element : frame->elements)
    {
        auto* candidate = dynamic_cast<fla::BitmapInstance*>(element);
        if (!candidate)
            continue;
        for (const auto& attribute : candidate->extraAttributes)
            if (attribute.first == "phoenixPaint")
                canvas = candidate;
    }
    fla::Bitmap* bitmap = nullptr;
    QImage old;
    fla::Transform placed(1.0 / kDensity, 0.0, 0.0, 1.0 / kDensity, 0.0, 0.0);
    const auto reject = [&view, error](const QString& message) {
        view.update();
        if (error)
            *error = message;
        else
            modal::warning(&view, "Bitmap Brush", message);
    };
    if (canvas)
    {
        for (fla::Resource* resource : document->resources)
        {
            if (resource && resource->resourceType() == fla::Resource::Type::Bitmap &&
                static_cast<fla::Bitmap*>(resource)->name == canvas->libraryItemName)
                bitmap = static_cast<fla::Bitmap*>(resource);
        }
        old = view.libraryBitmap(QString::fromStdString(canvas->libraryItemName)).toImage();
        if (!bitmap || old.isNull())
            return reject("The paint canvas could not be loaded. The stroke was canceled.");
        placed = canvas->transform;
    }
    bool invertible = false;
    const QTransform toStage(placed.m11, placed.m12, placed.m21, placed.m22, placed.tx, placed.ty);
    const QTransform toPixels = toStage.inverted(&invertible);
    if (!invertible)
        return reject("The paint canvas has zero scale. Restore its scale before painting.");

    // Work in the existing canvas's pixel grid, including after a transform.
    // Erasing can only shrink coverage. Check the union before allocating or
    // moving the origin, so neither edge of the old image can be cropped.
    QRectF bounds = toPixels.mapRect(stroke);
    if (_style.bitmapErase)
        bounds = bounds.intersected(QRectF(old.rect()));
    if (bounds.isEmpty() || _style.bitmapOpacity <= 0)
    {
        view.update();
        return;
    }
    if (refining)
    {
        if (canvas != gesture.element)
            return;
        // Restore only the previous version's footprint. The background
        // stays in its original grid even if the canvas grows to the left.
        QPainter restore(&old);
        restore.setCompositionMode(QPainter::CompositionMode_Source);
        restore.setClipRect(gesture.footprint);
        restore.fillRect(gesture.footprint, Qt::transparent);
        if (const auto& tiles = gesture.underTiles)
        {
            for (auto it = tiles->tiles.cbegin(); it != tiles->tiles.cend(); ++it)
            {
                const QPoint at = gesture.backgroundAt + it.key() - tiles->origin;
                if (gesture.footprint.intersects(it->rect().translated(at)))
                    restore.drawImage(at, *it);
            }
        }
        else if (!gesture.background.isNull())
            restore.drawImage(gesture.backgroundAt, gesture.background);
    }
    const QRectF extent = QRectF(old.rect()).united(bounds);
    if (std::ceil(extent.right()) - std::floor(extent.left()) > kMaxPixels ||
        std::ceil(extent.bottom()) - std::floor(extent.top()) > kMaxPixels ||
        std::abs(extent.x()) > 1.0e9 || std::abs(extent.y()) > 1.0e9)
        return reject("This stroke would exceed the 8192 pixel canvas limit. Paint on a new layer instead.");

    const QRect dirty = bounds.toAlignedRect();
    QRect area = old.rect().united(dirty);
    // Reserve a little room only where a stroke actually crosses an edge.
    const int padX = std::min(64, (kMaxPixels - area.width()) / 2);
    const int padY = std::min(64, (kMaxPixels - area.height()) / 2);
    area.adjust(!canvas || area.left() < 0 ? -padX : 0, !canvas || area.top() < 0 ? -padY : 0,
        !canvas || area.right() >= old.width() ? padX : 0, !canvas || area.bottom() >= old.height() ? padY : 0);
    const int width = area.width();
    const int height = area.height();
    const QPointF origin = toStage.map(QPointF(area.topLeft()));
    placed.tx = origin.x();
    placed.ty = origin.y();

    const auto loop = closedLoop(source, gesture.brush.size, gesture.zoom, _style.brushAutoFill);
    const QColor color(_style.fillColor[0], _style.fillColor[1], _style.fillColor[2], _style.fillColor[3]);
    const QImage layer = brushpaint::bitmapLayer(_style, dabs, loop, gesture.copies, toPixels, dirty,
        bitmapTip(view, color, dabs.front()), bitmapPaper(view, dabs, source.size(), !loop.isEmpty()));
    if (layer.isNull())
        return reject("There is not enough memory to paint this stroke.");
    const bool shared = canvas && fla::library::useCounts(*document)[bitmap->name] > 1;
    const QPoint offset = dirty.topLeft() - area.topLeft();
    const QRect previous = gesture.footprint.translated(-area.topLeft());
    if (!refining && bitmap && _lastPixels.lock() == bitmap->datData.token().lock())
        gesture.underTiles = _lastTiles.lock();
    if (gesture.underTiles)
        gesture.backgroundAt -= area.topLeft();
    else if (!old.isNull())
    {
        // The first edit after opening an FLA has no cached undo tiles.
        const QRect covered = dirty.intersected(old.rect());
        gesture.background = covered.isEmpty() ? QImage() : old.copy(covered);
        if (!covered.isEmpty() && gesture.background.isNull())
            return reject("There is not enough memory to keep this stroke.");
        gesture.backgroundAt = covered.topLeft() - area.topLeft();
    }
    gesture.footprint = QRect(offset, dirty.size());
    QImage image;
    if (canvas && area == old.rect())
    {
        // Let Qt reuse the cached backing store when it has no other owners.
        if (!shared)
            view.forgetBitmap(QString::fromStdString(bitmap->name));
        image = std::move(old).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }
    else
    {
        image = QImage(area.size(), QImage::Format_ARGB32_Premultiplied);
        if (!image.isNull())
        {
            image.fill(Qt::transparent);
            if (!old.isNull())
            {
                QPainter copy(&image);
                copy.drawImage(-area.topLeft(), old);
            }
        }
    }
    if (image.isNull())
        return reject("There is not enough memory to paint this stroke.");
    {
        QPainter merge(&image);
        merge.setOpacity(std::clamp(_style.bitmapOpacity / 100.0, 0.0, 1.0));
        merge.setCompositionMode(bitmapBlend(_style));
        merge.drawImage(offset, layer);
    }

    auto snapshot = std::make_shared<PaintTiles>();
    if (bitmap && _lastPixels.lock() == bitmap->datData.token().lock())
    {
        if (auto previous = _lastTiles.lock())
            *snapshot = *previous;
    }
    if (!snapshot->update(image, QRect(offset, dirty.size()).united(previous), area.topLeft()))
        return reject("There is not enough memory to keep this stroke.");
    auto data = fla::LazyBytes::generated([snapshot]() { return snapshot->encode(); });

    const char* name = refining ? "Refine Brush Stroke" : (_style.bitmapErase ? "Bitmap Erase" : "Bitmap Brush");
    _commandStack.beginMacro(name);
    if (!canvas || shared)
    {
        // Keyframe duplication copies the instance, including its library
        // reference. Detach on the first edit, in the same undo step.
        bitmap = fla::media::newBitmap(*document, "Paint.png", "", width, height, {}, false);
        bitmap->datData = std::move(data);
        _commandStack.push(fla::CommandPtr(new fla::AddBitmapCommand(document, bitmap, name)));
        if (canvas)
            _commandStack.push(fla::CommandPtr(new fla::SetPropertyCommand<std::string>(
                canvas->libraryItemName, canvas->libraryItemName, bitmap->name, name)));
        else
        {
            canvas = new fla::BitmapInstance(frame);
            canvas->libraryItemName = bitmap->name;
            canvas->transform = placed;
            canvas->extraAttributes.emplace_back("phoenixPaint", "1");
            _commandStack.push(fla::CommandPtr(new fla::AddElementCommand(frame, canvas, name, &_selection)));
        }
    }
    else
        _commandStack.push(fla::CommandPtr(
            new fla::SetBitmapPixelsCommand(bitmap, std::move(data), width, height, name)));
    if (placed.tx != canvas->transform.tx || placed.ty != canvas->transform.ty)
        _commandStack.push(fla::CommandPtr(
            new fla::SetElementTransformCommand(canvas, canvas->transform, placed, name)));
    _lastPixels = bitmap->datData.token();
    _lastTiles = snapshot;
    view.cachePaintedBitmap(*bitmap, std::move(image));
    _commandStack.endMacro();
    _commandStack.breakMergeChain();
    gesture.command = _commandStack.topCommand();
    gesture.element = canvas;
    view.clearCaches();
    view.update();
}

fla::texture::Spec BrushTool::textureSpec() const
{
    return brushpaint::texture(_style);
}

QImage BrushTool::bitmapTip(PhoenixView& view, const QColor& color, const fla::BrushDab& dab) const
{
    const auto stamp = _style.bitmapTip.empty()
        ? QImage() : view.libraryBitmap(QString::fromStdString(_style.bitmapTip)).toImage();
    QBrush grain;
    if (!_style.bitmapTipTexture.empty())
        grain = view.texturedBrush(Qt::black, {_style.bitmapTipTexture, .5});
    return brushpaint::bitmapTip(_style, color, dab, stamp, grain);
}

void BrushTool::paintOverlay(PhoenixView& view, QPainter& painter, double scale)
{

    painter.setPen(Qt::NoPen);

    const double zoom = std::max(view.zoom(), 1.0e-6);
    const fla::BrushSettings brush = effective(view);
    if (_drawing && !_samples.empty())
    {
        // The stroke as it will land: the same sweep, in the fill color.
        painter.setBrush(QColor(_style.fillColor[0], _style.fillColor[1],
            _style.fillColor[2], _style.fillColor[3]));
        const std::vector<fla::BrushSample> samples = drawaids::snapped(view, _samples);
        const auto dabs = fla::BrushStroke::dabs(samples, brush, zoom, false, &_preview.filters);
        const auto copies = drawaids::copiesInScope(view);
        if (_style.bitmapBrush)
            previewBitmap(view, painter, dabs, copies, brush);
        else if (!_style.brushTexture.empty() && _style.fillKind == fla::DrawingStyle::FillKind::Solid)
        {
            const QColor color = painter.brush().color();
            const auto spec = textureSpec();
            const auto loop = closedLoop(dabs, brush.size, zoom, _style.brushAutoFill);
            QBrush paint;
            if (fla::material::needsProfile(spec, _style.brushTexturePressure))
                paint = brushpaint::materialBrush(color, spec,
                    {withCopies(dabs, copies), dabs.size(), _style.brushTexturePressure, !loop.isEmpty()},
                    view.textureTile(spec.name));
            if (paint.style() == Qt::NoBrush)
            {
                // The same grain for the whole stroke, made once.
                if (_previewGrain.style() == Qt::NoBrush)
                    _previewGrain = view.texturedBrush(color, spec);
                paint = _previewGrain;
            }
            painter.setBrush(paint);
            _preview.paint(painter, dabs, zoom, copies, settleReach(brush, zoom), loop);
        }
        else
            _preview.paint(painter, dabs, zoom, copies, settleReach(brush, zoom));
        paintTrail(view, painter, samples, brush.stabilizer, scale);
    }

    if (_hoverValid)
    {
        // The brush itself: the tip's outline at full size under the cursor.
        fla::BrushDab tip;
        tip.x = _hover.x();
        tip.y = _hover.y();
        tip.width = std::max(brush.size, 0.1);
        tip.height = std::max(brush.size * std::max(1.0, std::min(100.0, brush.roundness)) / 100.0, 0.1);
        tip.angle = brush.angle * 3.14159265358979323846 / 180.0;
        tip.rectangular = brush.tip == fla::BrushSettings::Tip::Rectangle;
        const std::vector<fla::Point> shape = fla::tipPolygon(brush);
        if (shape.size() >= 3)
            tip.shape = std::make_shared<const std::vector<fla::Point>>(shape);
        QPolygonF ring;
        for (const fla::Point& point : fla::BrushStroke::dabOutline(tip, zoom))
            ring << QPointF(point.x, point.y);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(0, 0, 0), 1.0 * scale));
        painter.drawPolygon(ring);
    }
}

void BrushTool::deactivate(PhoenixView& view)
{
    _drawing = false;
    _samples.clear();
    _preview.reset();
    _stamps.reset();
    _hoverValid = false;
    _insideShape = nullptr;
    _insideFace = -1;
    _insideRegions.reset();
    view.update();
}

// ---------------------------------------------------------------- eraser

QCursor EraserTool::cursor() const
{
    return _style.faucet ? Cursors::cursor(Cursors::Kind::Faucet) : QCursor(Qt::BlankCursor);
}

bool EraserTool::mousePress(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    if (event->button() != Qt::LeftButton || !view.activeFrame())
        return false;

    if (_style.faucet)
    {
        faucet(view, documentPos);
        return true;
    }

    _insideShape = nullptr;
    _insideFace = -1;
    _insideRegions.reset();
    if (_style.eraserMode == fla::DrawingStyle::EraserMode::Inside)
    {
        Arranged hit;
        int face = -1;
        if (regionUnder(view, documentPos, hit, face, true))
        {
            _insideShape = hit.shape;
            _insideFace = face;
            _insideRegions = std::move(hit.regions);
            _insidePlaced = hit.placed;
        }
    }

    _erasing = true;
    _points.clear();
    _samples.clear();
    _preview.reset();
    _pen = view.penDown();
    _points.push_back(fla::Point(documentPos.x(), documentPos.y()));
    takeSamples(view, event, documentPos);
    view.update();
    return true;
}

fla::BrushSettings EraserTool::nib() const
{
    if (_style.eraserSyncWithBrush)
    {
        // The eraser's stabilizer is its own, whichever nib it uses.
        fla::BrushSettings synced = _style.classicBrush;
        synced.stabilizer = _style.eraserBrush.stabilizer;
        return synced;
    }
    fla::BrushSettings nib = _style.eraserBrush;
    nib.size = _style.eraserSize;
    return nib;
}

void EraserTool::takeSamples(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    if (_pen)
    {
        const std::vector<fla::BrushSample> taken = view.takeTabletSamples();
        _samples.insert(_samples.end(), taken.begin(), taken.end());
        if (!taken.empty())
            return;
    }
    fla::BrushSample sample;
    sample.x = documentPos.x();
    sample.y = documentPos.y();
    sample.pressure = _pen ? view.pressure() : 1.0;
    sample.time = event ? static_cast<double>(event->timestamp()) : 0.0;
    _samples.push_back(sample);
}

bool EraserTool::mouseMove(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    (void)event;

    _hover = documentPos;
    _hoverValid = true;

    if (_erasing)
    {
        _points.push_back(fla::Point(documentPos.x(), documentPos.y()));
        takeSamples(view, event, documentPos);
    }

    view.update();
    return _erasing;
}

bool EraserTool::mouseRelease(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    if (event->button() != Qt::LeftButton || !_erasing)
        return false;

    _points.push_back(fla::Point(documentPos.x(), documentPos.y()));
    takeSamples(view, event, documentPos);
    _erasing = false;
    finish(view);
    return true;
}

bool EraserTool::keyPress(PhoenixView& view, QKeyEvent* event)
{
    if (event->key() != Qt::Key_Escape || !_erasing)
        return false;

    deactivate(view);
    return true;
}

void EraserTool::finish(PhoenixView& view)
{
    _preview.reset();
    fla::Frame* frame = view.activeFrame();
    if (!frame || _points.empty())
    {
        _points.clear();
        view.update();
        return;
    }

    // The pass swept by the eraser's nib, at the pen's pressure and tilt
    // when it uses them, kept to a drawing guide and copied across the
    // symmetry axis as a stroke is.
    _samples = drawaids::snapped(view, _samples);
    _points = drawaids::snapped(view, _points);
    const std::vector<QTransform> copies = drawaids::copiesInScope(view);
    const double zoom = std::max(view.zoom(), 1.0e-6);
    const std::vector<fla::BrushDab> dabs = fla::BrushStroke::dabs(_samples, nib(), zoom, true);
    std::unique_ptr<fla::Shape> cutter(dabs.empty()
            ? brushOutlineShape(_points, _style.eraserSize, false, nullptr, _style, false)
            : outlineShape(strokeArea(dabs, zoom, 0.03 / zoom, copies), 0.3 / zoom,
                  nullptr, _style, false));
    _points.clear();
    _samples.clear();
    if (!cutter)
    {
        view.update();
        return;
    }

    using EraserMode = fla::DrawingStyle::EraserMode;
    const EraserMode mode = _style.eraserMode;

    std::vector<Arranged> targets;
    std::unique_ptr<fla::Shape> restricted;
    const fla::Shape* applied = cutter.get();
    switch (mode)
    {
    case EraserMode::Normal:
    case EraserMode::Fills:
    case EraserMode::Lines:
        // Anything floating goes in first, so the eraser works on the artwork
        // as it will be. Drawing objects lose what the eraser covers too, and
        // stay objects.
        view.flushPendingMerge();
        targets = arrangeShapesIn(view, boundsOf(*cutter), true);
        break;

    case EraserMode::SelectedFills:
        // Only what the selection lifted out, which stays lifted.
        targets = arrangeSelectedRegions(view, _selection);
        break;

    case EraserMode::Inside:
        // Only the region the pass began in; begun on empty stage, nothing.
        if (_insideShape && _insideRegions)
        {
            Arranged began;
            began.shape = _insideShape;
            began.regions = std::move(_insideRegions);
            began.placed = _insidePlaced;
            targets.push_back(std::move(began));
            const int face = _insideFace;
            restricted.reset(restrictTo(*cutter, targets, [&](const fla::Point& point) {
                return targets.front().faceAt(point) == face;
            }));
            applied = restricted.get();
        }
        break;
    }

    _insideShape = nullptr;
    _insideFace = -1;
    _insideRegions.reset();

    if (targets.empty() || !applied)
    {
        view.update();
        return;
    }

    // Every mode but Normal leaves the lines alone; Lines takes only them.
    fla::MergeOptions options;
    options.keepStrokes = mode != EraserMode::Normal;

    _commandStack.beginMacro("Eraser");
    for (const Arranged& target : targets)
    {
        // The command edits local geometry. Transform only a private copy of
        // the cutter, preserving the object's placement, fills and stroke scale.
        std::unique_ptr<fla::Shape> local;
        const QTransform m = target.toLocal();
        if (!m.isIdentity())
        {
            local.reset(fla::cloneShape(*applied, nullptr));
            local->transform = fla::Transform(m.m11(), m.m12(), m.m21(), m.m22(), m.dx(), m.dy());
            fla::bakeTransform(*local);
        }
        const fla::Shape& cut = local ? *local : *applied;
        if (mode == EraserMode::Lines)
        {
            _commandStack.push(fla::CommandPtr(
                new fla::EraseStrokesCommand(target.shape, cut, "Eraser")));
        }
        else
        {
            _commandStack.push(fla::CommandPtr(
                new fla::SubtractShapeCommand(target.shape, cut, "Eraser", options)));
        }
    }
    _commandStack.endMacro();
    _commandStack.breakMergeChain();

    view.clearCaches();
    view.update();
}

void EraserTool::faucet(PhoenixView& view, const QPointF& documentPos)
{
    const double tolerance = view.pickTolerance();
    const QRectF probe(documentPos.x() - tolerance, documentPos.y() - tolerance,
        tolerance * 2.0, tolerance * 2.0);

    // Topmost first: what the click lands on is what the stage shows there.
    std::vector<Arranged> under = arrangeShapesIn(view, probe, true);
    for (auto it = under.rbegin(); it != under.rend(); ++it)
    {
        const QTransform m = it->toLocal();
        const QPointF at = m.map(documentPos);
        const fla::RegionPick pick = it->regions->pickAt(
            fla::Point(at.x(), at.y()), tolerance * std::sqrt(std::abs(m.determinant())), false);
        if (pick.isEmpty())
            continue;

        std::unique_ptr<fla::Shape> after(pick.kind == fla::RegionPick::Kind::Fill
            ? it->regions->withFaceFill(pick.face, -1)
            : it->regions->withStroke(pick, -1));
        if (!after)
            continue;

        _commandStack.push(fla::CommandPtr(
            new fla::SetShapeContentsCommand(it->shape, *after, "Faucet")));
        _commandStack.breakMergeChain();
        view.clearCaches();
        view.update();
        return;
    }
}

void EraserTool::paintOverlay(PhoenixView& view, QPainter& painter, double scale)
{
    painter.setPen(Qt::NoPen);

    const fla::BrushSettings eraser = nib();
    if (_erasing && !_samples.empty())
    {
        // What will be taken away, shown as the stage color so it reads as
        // already gone.
        painter.setBrush(QColor(255, 255, 255, 200));
        const double zoom = std::max(view.zoom(), 1.0e-6);
        const std::vector<fla::BrushSample> samples = drawaids::snapped(view, _samples);
        _preview.paint(painter, fla::BrushStroke::dabs(samples, eraser, zoom, false, &_preview.filters), zoom,
            drawaids::copiesInScope(view), settleReach(eraser, zoom));
        paintTrail(view, painter, samples, eraser.stabilizer, scale);
    }

    if (_hoverValid && !_style.faucet)
    {
        // The nib, its shape and turn.
        fla::BrushDab tip;
        tip.x = _hover.x();
        tip.y = _hover.y();
        tip.width = eraser.size;
        tip.height = eraser.size * std::max(1.0, eraser.roundness) / 100.0;
        tip.angle = eraser.angle * 3.14159265358979323846 / 180.0;
        tip.rectangular = eraser.tip == fla::BrushSettings::Tip::Rectangle;
        const auto shape = fla::tipPolygon(eraser);
        if (shape.size() >= 3)
            tip.shape = std::make_shared<const std::vector<fla::Point>>(shape);
        QPolygonF outline;
        for (const fla::Point& point : fla::BrushStroke::dabOutline(tip, view.zoom()))
            outline << QPointF(point.x, point.y);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(0, 0, 0), 1.0 * scale));
        painter.drawPolygon(outline);
    }
}

void EraserTool::deactivate(PhoenixView& view)
{
    _erasing = false;
    _samples.clear();
    _points.clear();
    _preview.reset();
    _hoverValid = false;
    _insideShape = nullptr;
    _insideFace = -1;
    _insideRegions.reset();
    view.update();
}
