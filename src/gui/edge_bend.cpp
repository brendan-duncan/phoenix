#include "edge_bend.h"

#include "phoenix_view.h"

#include "../data/shape.h"
#include "../edit/command_stack.h"
#include "../edit/element_commands.h"
#include "../edit/path_bend.h"

#include <algorithm>
#include <cmath>

namespace {

fla::Point toPoint(const QPointF& point)
{
    return fla::Point(point.x(), point.y());
}

/// Anchors meant to be the same point agree to well inside half a twip.
constexpr double kHalfTwip = 1.0 / 40.0;

/// A drag shorter than this, in screen pixels, is a click.
constexpr double kDragThresholdPixels = 3.0;

} // namespace

EdgeBender::Probe EdgeBender::probe(PhoenixView& view, const HitResult& hit, const QPointF& documentPos)
{
    Probe result;

    if (!hit || !hit.element || hit.element->elementType() != fla::Element::Type::Shape)
        return result;

    fla::Shape* shape = static_cast<fla::Shape*>(hit.element);

    bool invertible = false;
    const QTransform toShape = hit.elementToDocument.inverted(&invertible);
    if (!invertible)
        return result;

    const QPointF localPos = toShape.map(documentPos);
    const double tolerance = PhoenixView::toleranceInLocalSpace(
        hit.elementToDocument, view.pickTolerance());

    Probe corner;
    Probe curve;
    double cornerDistance = tolerance;
    double curveDistance = tolerance;

    for (fla::Edge* edge : shape->edges)
    {
        if (!edge || !edge->visible)
            continue;

        for (size_t pathIndex = 0; pathIndex < edge->paths.size(); ++pathIndex)
        {
            const fla::Path* path = edge->paths[pathIndex];
            if (!path || !path->visible)
                continue;

            const fla::EditablePath editable = fla::EditablePath::fromPath(*path);

            for (const fla::Anchor& anchor : editable.anchors)
            {
                const double distance = std::hypot(anchor.position.x - localPos.x(),
                    anchor.position.y - localPos.y());
                if (distance <= cornerDistance)
                {
                    cornerDistance = distance;
                    corner.grab = Grab::Corner;
                    corner.edge = edge;
                    corner.pathIndex = pathIndex;
                    corner.position = anchor.position;
                }
            }

            const fla::EditablePath::PathPoint found = editable.closestPoint(toPoint(localPos));
            if (found.valid && found.distance <= curveDistance)
            {
                curveDistance = found.distance;
                curve.grab = Grab::Curve;
                curve.edge = edge;
                curve.pathIndex = pathIndex;
                curve.segment = found.segment;
                curve.t = found.t;
                curve.position = found.position;
            }
        }
    }

    // A segment runs through its own ends, so a corner within reach is what
    // the user is after.
    result = corner.grab != Grab::None ? corner : curve;
    if (result.grab == Grab::None)
        return result;

    result.shape = shape;
    result.shapeToDocument = hit.elementToDocument;
    return result;
}

void EdgeBender::grabCorner(fla::Shape& shape, const fla::Point& position)
{
    for (fla::Edge* edge : shape.edges)
    {
        if (!edge)
            continue;

        for (size_t pathIndex = 0; pathIndex < edge->paths.size(); ++pathIndex)
        {
            const fla::Path* path = edge->paths[pathIndex];
            if (!path)
                continue;

            const fla::EditablePath editable = fla::EditablePath::fromPath(*path);
            for (size_t i = 0; i < editable.anchors.size(); ++i)
            {
                const fla::Point& at = editable.anchors[i].position;
                if (std::fabs(at.x - position.x) > kHalfTwip || std::fabs(at.y - position.y) > kHalfTwip)
                    continue;

                _edited.push_back({edge, pathIndex, editable, editable, i});
            }
        }
    }
}

void EdgeBender::begin(PhoenixView& view, const Probe& probe, const QPointF& documentPos, Mode mode)
{
    cancel(view);

    if (probe.grab == Grab::None || !probe.shape || !probe.edge)
        return;

    bool invertible = false;
    const QTransform toShape = probe.shapeToDocument.inverted(&invertible);
    if (!invertible)
        return;

    _shape = probe.shape;
    _shapeToDocument = probe.shapeToDocument;
    _startLocal = toShape.map(documentPos);
    _moved = false;
    _edited.clear();

    if (probe.grab == Grab::Corner)
    {
        _grab = Grab::Corner;
        grabCorner(*probe.shape, probe.position);
    }
    else if (probe.grab == Grab::InHandle || probe.grab == Grab::OutHandle)
    {
        // A handle belongs to one path, even at a shared corner.
        if (probe.pathIndex >= probe.edge->paths.size() || !probe.edge->paths[probe.pathIndex])
            return;
        const auto path = fla::EditablePath::fromPath(*probe.edge->paths[probe.pathIndex]);
        if (probe.anchorIndex >= path.anchors.size() || path.anchors[probe.anchorIndex].pinned)
            return;
        _grab = probe.grab;
        _edited.push_back({probe.edge, probe.pathIndex, path, path, probe.anchorIndex});
    }
    else if (mode != Mode::Bend)
    {
        // Split the segment and drag the new point like any other corner.
        if (probe.pathIndex >= probe.edge->paths.size() || !probe.edge->paths[probe.pathIndex])
            return;

        const fla::EditablePath before = fla::EditablePath::fromPath(*probe.edge->paths[probe.pathIndex]);
        fla::EditablePath current = before;
        const int inserted = current.splitSegment(probe.segment, probe.t);
        if (inserted < 0)
            return;

        _grab = Grab::Corner;
        _edited.push_back({probe.edge, probe.pathIndex, before, current, static_cast<size_t>(inserted)});
        _edited.back().start = current;
        _edited.back().started = true;
        if (mode == Mode::InsertOnPress)
        {
            // Measure motion from the actual press. A click slightly off
            // the curve should leave the point exactly on the curve.
            _insertedOnPress = true;
            applyCurrent(view);
        }
        else
            _startLocal = QPointF(probe.position.x, probe.position.y);
    }
    else
    {
        if (probe.pathIndex >= probe.edge->paths.size() || !probe.edge->paths[probe.pathIndex])
            return;

        const fla::EditablePath before = fla::EditablePath::fromPath(*probe.edge->paths[probe.pathIndex]);
        _grab = Grab::Curve;
        _edited.push_back({probe.edge, probe.pathIndex, before, before, 0});
        _bend.emplace(before, probe.segment, probe.t);
    }

    if (_edited.empty())
        _grab = Grab::None;
}

void EdgeBender::beginConversion(PhoenixView& view, fla::Shape& shape, const QTransform& shapeToDocument,
    const fla::Point& position, const QPointF& documentPos)
{
    cancel(view);
    _shape = &shape;
    _shapeToDocument = shapeToDocument;
    _startLocal = shapeToDocument.inverted().map(documentPos);
    grabCorner(shape, position);
    if (std::any_of(_edited.begin(), _edited.end(), [](const Edited& e) {
            return e.before.anchors[e.anchorIndex].pinned;
        }))
        _edited.clear();
    if (!_edited.empty())
        _grab = Grab::Convert;
}

bool EdgeBender::hasHandles() const
{
    return std::any_of(_edited.begin(), _edited.end(), [](const Edited& edit) {
        const auto& anchor = edit.before.anchors[edit.anchorIndex];
        return anchor.hasInCurve() || anchor.hasOutCurve();
    });
}

void EdgeBender::toggleCorner(PhoenixView& view, fla::CommandStack& commandStack)
{
    // When only one of several meeting edges is curved, linearize that one
    // without growing new handles on the other edges.
    const bool linearize = hasHandles();
    for (auto it = _edited.begin(); it != _edited.end();)
    {
        const auto& anchor = it->before.anchors[it->anchorIndex];
        if ((linearize && !anchor.hasInCurve() && !anchor.hasOutCurve()) ||
            !it->current.toggleAnchorSmooth(it->anchorIndex))
            it = _edited.erase(it);
        else
            ++it;
    }
    if (_edited.empty())
    {
        cancel(view);
        return;
    }
    finish(view, commandStack, "Convert Anchor");
}

void EdgeBender::update(PhoenixView& view, const QPointF& documentPos, bool breakTangent)
{
    if (_grab == Grab::None)
        return;

    bool invertible = false;
    const QTransform toShape = _shapeToDocument.inverted(&invertible);
    if (!invertible)
        return;

    const QPointF localPos = toShape.map(documentPos);
    const QPointF delta = localPos - _startLocal;

    if (!_moved)
    {
        const double threshold = PhoenixView::toleranceInLocalSpace(_shapeToDocument,
            kDragThresholdPixels / std::max(view.zoom(), 1.0e-6));
        if (std::hypot(delta.x(), delta.y()) <= threshold)
            return;
        _moved = true;
    }

    for (Edited& edited : _edited)
    {
        // Rebuilt from the starting geometry every time, so a long drag does
        // not accumulate rounding error.
        edited.current = edited.started ? edited.start : edited.before;

        if (_grab == Grab::Convert)
        {
            auto& anchor = edited.current.anchors[edited.anchorIndex];
            const bool incoming = edited.current.closed || edited.anchorIndex > 0;
            const bool outgoing = edited.current.closed || edited.anchorIndex + 1 < edited.current.anchors.size();
            const auto tip = toPoint(localPos);
            const fla::Point opposite(2 * anchor.position.x - tip.x, 2 * anchor.position.y - tip.y);
            anchor.mode = fla::Anchor::Mode::Default;
            anchor.smooth = incoming && outgoing;
            if (anchor.smooth)
            {
                anchor.outHandle = tip;
                anchor.inHandle = opposite;
            }
            else
            {
                // Two edges can both start (or both end) at this corner.
                // Keep their handles opposite regardless of path direction.
                auto& handle = outgoing ? anchor.outHandle : anchor.inHandle;
                const bool mirror = _edited.size() == 2 ? &edited == &_edited.front()
                                                       : _edited.size() > 2 && incoming;
                handle = mirror ? opposite : tip;
            }
            continue;
        }

        if (_grab == Grab::Corner)
        {
            if (edited.anchorIndex < edited.current.anchors.size())
                edited.current.anchors[edited.anchorIndex].translate(delta.x(), delta.y());
            continue;
        }

        if (_grab == Grab::InHandle || _grab == Grab::OutHandle)
        {
            auto& anchor = edited.current.anchors[edited.anchorIndex];
            if (breakTangent)
            {
                anchor.mode = fla::Anchor::Mode::Broken;
                anchor.smooth = false;
            }
            // Keep the initial pointer offset when grabbing near a handle.
            if (_grab == Grab::InHandle)
                anchor.setInHandle({anchor.inHandle.x + delta.x(), anchor.inHandle.y + delta.y()});
            else
                anchor.setOutHandle({anchor.outHandle.x + delta.x(), anchor.outHandle.y + delta.y()});
            continue;
        }

        if (_bend)
            edited.current = _bend->apply(delta.x(), delta.y());
    }

    applyCurrent(view);
}

void EdgeBender::applyCurrent(PhoenixView& view)
{
    for (const Edited& edited : _edited)
    {
        if (edited.edge)
            edited.current.applyTo(*edited.edge, edited.pathIndex);
    }

    view.forgetShape(_shape);
}

void EdgeBender::commit(PhoenixView& view, fla::CommandStack& commandStack)
{
    if (_grab == Grab::None)
        return;

    if (!_moved && !_insertedOnPress)
    {
        if (_grab == Grab::Convert && hasHandles())
            toggleCorner(view, commandStack);
        else
            cancel(view);
        return;
    }

    const char* gesture = _insertedOnPress ? "Insert Point" :
        _grab == Grab::Convert ? "Convert Anchor" :
        _grab == Grab::Corner ? "Move Corner" : _grab == Grab::Curve ? "Bend Edge" : "Move Handle";
    finish(view, commandStack, gesture);
}

void EdgeBender::finish(PhoenixView& view, fla::CommandStack& commandStack, const char* gesture)
{
    const bool needsMacro = _edited.size() > 1;
    if (needsMacro)
        commandStack.beginMacro(gesture);

    for (const Edited& edited : _edited)
    {
        if (!edited.edge)
            continue;

        // Pushing applies the conversion or re-applies the drag preview.
        commandStack.push(fla::CommandPtr(new fla::SetEdgeGeometryCommand(
            edited.edge, edited.before, edited.current, gesture, edited.pathIndex)));
    }

    if (needsMacro)
        commandStack.endMacro();
    commandStack.breakMergeChain();

    // A reshaped shape belongs to the artwork it now covers.
    if (_shape && _moved)
        view.markShapeEdited(_shape);

    _grab = Grab::None;
    _shape = nullptr;
    _edited.clear();
    _moved = false;
    _insertedOnPress = false;
    view.clearCaches();
    view.update();
}

void EdgeBender::cancel(PhoenixView& view)
{
    if (_grab == Grab::None)
        return;

    if (_moved || _insertedOnPress)
    {
        for (const Edited& edited : _edited)
        {
            if (edited.edge)
                edited.before.applyTo(*edited.edge, edited.pathIndex);
        }
        view.clearCaches();
        view.update();
    }

    _grab = Grab::None;
    _shape = nullptr;
    _edited.clear();
    _moved = false;
    _insertedOnPress = false;
}
