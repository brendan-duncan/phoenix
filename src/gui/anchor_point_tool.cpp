#include "anchor_point_tool.h"

#include "phoenix_view.h"
#include "point_editor.h"

#include "../data/edge.h"
#include "../data/frame.h"
#include "../data/shape.h"
#include "../edit/command_stack.h"
#include "../edit/element_commands.h"

#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace {

QPointF toQ(const fla::Point& p)
{
    return QPointF(p.x, p.y);
}

/// How near an anchor or a path the cursor must be, in screen pixels.
constexpr double kReach = 6.0;

} // namespace

QString AnchorPointTool::name() const
{
    switch (_mode)
    {
    case Mode::Insert: return "Insert Point";
    case Mode::Add: return "Add Anchor Point";
    case Mode::Delete: return "Delete Anchor Point";
    case Mode::Convert: return "Convert Anchor Point";
    }
    return "Anchor Point";
}

bool AnchorPointTool::shapeStillThere() const
{
    return _shape && _frame &&
        std::find(_frame->elements.begin(), _frame->elements.end(), _shape) != _frame->elements.end();
}

bool AnchorPointTool::pickShape(PhoenixView& view, const QPointF& documentPos)
{
    const HitResult hit = view.hitTest(documentPos, view.pickTolerance());
    if (hit && hit.element->elementType() == fla::Element::Type::Shape)
    {
        _shape = static_cast<fla::Shape*>(hit.element);
        _frame = hit.frame;
        _toDocument = hit.elementToDocument;
        return true;
    }
    // Near the shape already showing its anchors, it stays.
    return shapeStillThere();
}

bool AnchorPointTool::insertShapeValid(const PhoenixView& view) const
{
    // Hover can outlive the artwork when the playhead or document changes.
    return (_bender.active() || (_insertRevision == view.revision() && _insertFrame == view.playheadFrame()))
        && shapeStillThere();
}

EdgeBender::Probe AnchorPointTool::handleNear(const QPointF& documentPos, double tolerance) const
{
    EdgeBender::Probe best;
    double nearest = tolerance;
    double corner = tolerance;
    const auto distance = [&](const fla::Point& point) {
        const auto delta = _toDocument.map(toQ(point)) - documentPos;
        return std::hypot(delta.x(), delta.y());
    };
    for (auto* edge : _shape->edges)
    {
        if (!edge || !edge->visible)
            continue;
        for (size_t p = 0; p < edge->paths.size(); ++p)
        {
            if (!edge->paths[p] || !edge->paths[p]->visible)
                continue;
            const auto path = fla::EditablePath::fromPath(*edge->paths[p]);
            for (size_t i = 0; i < path.anchors.size(); ++i)
            {
                const auto& anchor = path.anchors[i];
                corner = std::min(corner, distance(anchor.position));
                const auto consider = [&](EdgeBender::Grab side, const fla::Point& handle) {
                    const double d = distance(handle);
                    if (d >= nearest)
                        return;
                    nearest = d;
                    best.grab = side;
                    best.shape = _shape;
                    best.shapeToDocument = _toDocument;
                    best.edge = edge;
                    best.pathIndex = p;
                    best.anchorIndex = i;
                    best.position = handle;
                };
                if (anchor.hasInCurve())
                    consider(EdgeBender::Grab::InHandle, anchor.inHandle);
                if (anchor.hasOutCurve())
                    consider(EdgeBender::Grab::OutHandle, anchor.outHandle);
            }
        }
    }
    // A short handle and its anchor may share the same pick radius.
    return nearest < corner ? best : EdgeBender::Probe{};
}

EdgeBender::Probe AnchorPointTool::probeInsert(PhoenixView& view, const QPointF& documentPos)
{
    const bool showing = insertShapeValid(view);
    EdgeBender::Probe probe;
    if (showing)
        probe = handleNear(documentPos, kReach / std::max(view.zoom(), 1.0e-6));
    if (!probe.shape)
    {
        const auto hit = view.hitTest(documentPos, view.pickTolerance());
        probe = EdgeBender::probe(view, hit, documentPos);
        // Keep the last outline visible across the gap to its handles.
        if (probe.shape || !showing)
        {
            if (_shape != probe.shape)
                view.update();
            _shape = probe.shape;
            _frame = hit.frame;
            _toDocument = probe.shapeToDocument;
            _insertRevision = view.revision();
            _insertFrame = view.playheadFrame();
        }
    }
    const bool onCurve = probe.grab == EdgeBender::Grab::Curve;
    const QPointF point = toQ(probe.position);
    if (_hoverOnPath != onCurve || (onCurve && _hoverPoint != point))
        view.update();
    _hoverOnPath = onCurve;
    _hoverPoint = point;
    return probe;
}

bool AnchorPointTool::anchorNear(const QPointF& local, double tolerance, fla::Edge*& edge, size_t& pathIndex,
    size_t& anchor) const
{
    double best = tolerance;
    bool found = false;
    for (fla::Edge* candidate : _shape->edges)
    {
        if (!candidate)
            continue;
        for (size_t p = 0; p < candidate->paths.size(); ++p)
        {
            if (!candidate->paths[p])
                continue;
            const fla::EditablePath path = fla::EditablePath::fromPath(*candidate->paths[p]);
            for (size_t i = 0; i < path.anchors.size(); ++i)
            {
                const double d = std::hypot(path.anchors[i].position.x - local.x(), path.anchors[i].position.y - local.y());
                if (d <= best)
                {
                    best = d;
                    edge = candidate;
                    pathIndex = p;
                    anchor = i;
                    found = true;
                }
            }
        }
    }
    return found;
}

void AnchorPointTool::commit(PhoenixView& view, fla::Edge* edge, size_t pathIndex, const fla::EditablePath& before,
    const fla::EditablePath& after, const char* name)
{
    after.applyTo(*edge, pathIndex);
    _commandStack.push(fla::CommandPtr(new fla::SetEdgeGeometryCommand(edge, before, after, name, pathIndex)));
    _commandStack.breakMergeChain();
    view.forgetShape(_shape);
}

void AnchorPointTool::addConversionAction(QMenu& menu, PhoenixView& view, const HitResult& hit,
    const QPointF& documentPos)
{
    const auto probe = EdgeBender::probe(view, hit, documentPos);
    if (probe.grab != EdgeBender::Grab::Corner || _bender.active())
        return;

    EdgeBender conversion;
    conversion.beginConversion(view, *probe.shape, probe.shapeToDocument, probe.position, documentPos);
    const QString label = conversion.hasHandles() ? QStringLiteral("Convert to Linear") : QStringLiteral("Convert to B\u00e9zier");
    const bool editable = conversion.active();
    auto* convert = menu.addAction(label, &view, [this, &view, documentPos, revision = view.revision(),
                                    conversion = std::move(conversion)]() mutable {
        // A web popup can outlive the artwork it was opened on.
        if (view.revision() != revision)
            return;
        conversion.toggleCorner(view, _commandStack);
        if (view.activeTool() == this)
            probeInsert(view, documentPos);
    });
    convert->setEnabled(editable);
    if (editor)
    {
        editor->context(menu, *probe.shape, probe.position);
        // Menu commands can change the geometry revision without a mouse
        // movement. Keep freshly edited handles visible over the same path.
        QObject::connect(&menu, &QMenu::triggered, &view, [this, &view, documentPos] {
            if (view.activeTool() == this)
                probeInsert(view, documentPos);
        });
    }
    menu.addSeparator();
}

bool AnchorPointTool::mousePress(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    if (event->button() != Qt::LeftButton)
        return false;
    if (_mode == Mode::Insert)
    {
        if (editor && editor->specialPress(documentPos))
            return true;
        const auto probe = probeInsert(view, documentPos);
        _hoverOnPath = false;
        if (!probe.shape)
        {
            _shape = nullptr;
            _frame = nullptr;
            view.update();
        }
        if (probe.grab == EdgeBender::Grab::Corner && event->modifiers().testFlag(Qt::AltModifier))
            _bender.beginConversion(view, *probe.shape, probe.shapeToDocument, probe.position, documentPos);
        else if (editor && probe.grab == EdgeBender::Grab::Corner)
            editor->begin(*probe.shape, probe.shapeToDocument, {probe.position}, documentPos, "Move Corner");
        else if (editor && (probe.grab == EdgeBender::Grab::InHandle || probe.grab == EdgeBender::Grab::OutHandle))
            editor->startHandle(*probe.shape, probe.shapeToDocument, probe.edge, probe.pathIndex,
                probe.anchorIndex, probe.grab == EdgeBender::Grab::InHandle, documentPos);
        else if (editor && probe.grab == EdgeBender::Grab::Curve)
        {
            editor->insert(*probe.shape, probe.shapeToDocument, probe.edge, probe.pathIndex,
                probe.segment, probe.t, documentPos);
            _insertRevision = view.revision();
        }
        else
            _bender.begin(view, probe, documentPos, EdgeBender::Mode::InsertOnPress);
        return true;
    }
    if (!pickShape(view, documentPos))
        return true;
    bool invertible = false;
    const QTransform toLocal = _toDocument.inverted(&invertible);
    if (!invertible)
        return true;
    const QPointF local = toLocal.map(documentPos);
    const double tolerance = PhoenixView::toleranceInLocalSpace(_toDocument, kReach / std::max(view.zoom(), 1.0e-6));

    if (_mode == Mode::Add)
    {
        // The nearest point on any path: a new anchor goes there.
        fla::Edge* bestEdge = nullptr;
        size_t bestPath = 0;
        fla::EditablePath::PathPoint best;
        for (fla::Edge* edge : _shape->edges)
        {
            if (!edge)
                continue;
            for (size_t p = 0; p < edge->paths.size(); ++p)
            {
                if (!edge->paths[p])
                    continue;
                const fla::EditablePath path = fla::EditablePath::fromPath(*edge->paths[p]);
                const fla::EditablePath::PathPoint point = path.closestPoint(fla::Point(local.x(), local.y()));
                if (point.valid && point.distance <= tolerance && (!best.valid || point.distance < best.distance))
                {
                    best = point;
                    bestEdge = edge;
                    bestPath = p;
                }
            }
        }
        if (bestEdge && best.t > 1.0e-4 && best.t < 1.0 - 1.0e-4)
        {
            const fla::EditablePath before = fla::EditablePath::fromPath(*bestEdge->paths[bestPath]);
            fla::EditablePath after = before;
            if (after.splitSegment(best.segment, best.t) >= 0)
                commit(view, bestEdge, bestPath, before, after, "Add Anchor Point");
        }
        return true;
    }

    fla::Edge* edge = nullptr;
    size_t pathIndex = 0;
    size_t anchor = 0;
    if (!anchorNear(local, tolerance, edge, pathIndex, anchor))
        return true;
    const fla::EditablePath before = fla::EditablePath::fromPath(*edge->paths[pathIndex]);

    if (before.anchors[anchor].pinned)
        return true;
    if (_mode == Mode::Delete)
    {
        // The ends of an open path are where it meets the rest of the shape;
        // taking them out would open a gap.
        if (!before.closed && (anchor == 0 || anchor + 1 == before.anchors.size()))
            return true;
        fla::EditablePath after = before;
        if (after.removeAnchor(anchor))
            commit(view, edge, pathIndex, before, after, "Delete Anchor Point");
        return true;
    }

    // Convert: a click makes a smooth anchor a corner; a drag pulls handles.
    _converting = true;
    _dragged = false;
    _edge = edge;
    _pathIndex = pathIndex;
    _anchor = anchor;
    _before = before;
    _pressPos = local;
    return true;
}

bool AnchorPointTool::mouseMove(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    if (_mode == Mode::Insert)
    {
        if (editor && editor->active())
        {
            editor->drag(documentPos, event->modifiers().testFlag(Qt::AltModifier));
            _insertRevision = view.revision();
            return true;
        }
        if (_bender.active())
        {
            _bender.update(view, documentPos, event->modifiers().testFlag(Qt::AltModifier));
            return true;
        }
        probeInsert(view, documentPos);
        return false;
    }
    if (_converting && shapeStillThere())
    {
        bool invertible = false;
        const QPointF local = _toDocument.inverted(&invertible).map(documentPos);
        if (!_dragged && std::hypot(local.x() - _pressPos.x(), local.y() - _pressPos.y()) * view.zoom() < 3.0)
            return true;
        _dragged = true;
        fla::EditablePath after = _before;
        fla::Anchor& anchor = after.anchors[_anchor];
        anchor.mode = fla::Anchor::Mode::Default;
        anchor.smooth = true;
        anchor.outHandle = fla::Point(local.x(), local.y());
        anchor.inHandle = fla::Point(2.0 * anchor.position.x - local.x(), 2.0 * anchor.position.y - local.y());
        after.applyTo(*_edge, _pathIndex);
        view.forgetShape(_shape);
        return true;
    }

    // Hovering: the shape under the cursor shows its anchors, and the add
    // tool marks where an anchor would go.
    const fla::Shape* before = _shape;
    pickShape(view, documentPos);
    _hoverOnPath = false;
    if (_mode == Mode::Add && shapeStillThere())
    {
        bool invertible = false;
        const QPointF local = _toDocument.inverted(&invertible).map(documentPos);
        const double tolerance = kReach / std::max(view.zoom(), 1.0e-6);
        for (fla::Edge* edge : _shape->edges)
        {
            for (size_t p = 0; edge && p < edge->paths.size(); ++p)
            {
                if (!edge->paths[p])
                    continue;
                const fla::EditablePath::PathPoint point =
                    fla::EditablePath::fromPath(*edge->paths[p]).closestPoint(fla::Point(local.x(), local.y()));
                if (point.valid && point.distance <= tolerance)
                {
                    _hoverOnPath = true;
                    _hoverPoint = toQ(point.position);
                }
            }
        }
    }
    if (before != _shape || _mode == Mode::Add)
        view.update();
    return false;
}

bool AnchorPointTool::mouseRelease(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    if (_mode == Mode::Insert && event->button() == Qt::LeftButton)
    {
        if (editor && editor->active())
        {
            editor->finish();
            _insertRevision = view.revision();
            probeInsert(view, documentPos);
            return true;
        }
        if (!_bender.active())
            return true;
        _bender.update(view, documentPos, event->modifiers().testFlag(Qt::AltModifier));
        _bender.commit(view, _commandStack);
        _insertRevision = view.revision();
        probeInsert(view, documentPos);
        return true;
    }
    if (!_converting)
        return false;
    _converting = false;
    if (!shapeStillThere())
        return true;
    fla::EditablePath after = _before;
    if (_dragged)
    {
        // The handles as the drag left them.
        after = fla::EditablePath::fromPath(*_edge->paths[_pathIndex]);
        _before.applyTo(*_edge, _pathIndex);
        commit(view, _edge, _pathIndex, _before, after, "Convert Anchor Point");
        return true;
    }
    // A click: a smooth anchor (or one with handles) becomes a corner.
    fla::Anchor& anchor = after.anchors[_anchor];
    if (!anchor.hasInCurve() && !anchor.hasOutCurve())
        return true;
    anchor.mode = fla::Anchor::Mode::Default;
    anchor.smooth = false;
    anchor.inHandle = anchor.position;
    anchor.outHandle = anchor.position;
    commit(view, _edge, _pathIndex, _before, after, "Convert Anchor Point");
    return true;
}

bool AnchorPointTool::keyPress(PhoenixView& view, QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape && editor && editor->escape())
    {
        _insertRevision = view.revision();
        return true;
    }
    if (event->key() != Qt::Key_Escape || !_bender.active())
        return false;
    _bender.cancel(view);
    _insertRevision = view.revision();
    return true;
}

void AnchorPointTool::paintOverlay(PhoenixView& view, QPainter& painter, double scale)
{
    const bool insert = _mode == Mode::Insert;
    if (editor)
        editor->paint(painter, scale, insertShapeValid(view) ? _shape : nullptr);
    if (insert ? !insertShapeValid(view) : !shapeStillThere())
        return;
    painter.save();
    // Paint in document space so grips stay the same size on scaled art.
    const auto mapped = [&](const fla::Point& p) { return _toDocument.map(toQ(p)); };
    const double anchorSize = 3.0 * scale;
    for (const fla::Edge* edge : _shape->edges)
    {
        if (!edge || !edge->visible)
            continue;
        for (size_t p = 0; p < edge->paths.size(); ++p)
        {
            if (!edge->paths[p] || !edge->paths[p]->visible)
                continue;
            const fla::EditablePath path = fla::EditablePath::fromPath(*edge->paths[p]);
            for (const fla::Anchor& anchor : path.anchors)
            {
                const QPointF at = mapped(anchor.position);
                const auto tangent = [&](const fla::Point& handle) {
                    const auto tip = mapped(handle);
                    painter.setPen(QPen(QColor(120, 200, 255), scale));
                    painter.drawLine(at, tip);
                    if (insert)
                    {
                        painter.setPen(QPen(QColor(20, 75, 145), scale));
                        painter.setBrush(QColor(120, 200, 255));
                        painter.drawEllipse(tip, 3.0 * scale, 3.0 * scale);
                    }
                };
                if (anchor.hasInCurve())
                    tangent(anchor.inHandle);
                if (anchor.hasOutCurve())
                    tangent(anchor.outHandle);
                painter.setPen(QPen(QColor(0, 0, 0), 1.0 * scale));
                painter.setBrush(QColor(255, 255, 255));
                painter.drawRect(QRectF(at.x() - anchorSize, at.y() - anchorSize, anchorSize * 2.0, anchorSize * 2.0));
            }
        }
    }
    if (_hoverOnPath)
    {
        // Where the new anchor would go.
        painter.setPen(QPen(QColor(41, 128, 238), 1.5 * scale));
        painter.setBrush(Qt::NoBrush);
        const auto hover = _toDocument.map(_hoverPoint);
        painter.drawEllipse(hover, 4.0 * scale, 4.0 * scale);
        painter.drawLine(hover - QPointF(2.5 * scale, 0), hover + QPointF(2.5 * scale, 0));
        painter.drawLine(hover - QPointF(0, 2.5 * scale), hover + QPointF(0, 2.5 * scale));
    }
    painter.restore();
}

void AnchorPointTool::deactivate(PhoenixView& view)
{
    if (editor)
        editor->cancel();
    _bender.cancel(view);
    if (_converting && shapeStillThere())
    {
        _before.applyTo(*_edge, _pathIndex);
        view.forgetShape(_shape);
    }
    _converting = false;
    _shape = nullptr;
    _frame = nullptr;
    _hoverOnPath = false;
    view.update();
}
