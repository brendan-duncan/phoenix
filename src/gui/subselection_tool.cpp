#include "subselection_tool.h"

#include "phoenix_view.h"
#include "point_editor.h"

#include "../data/shape.h"
#include "../edit/command_stack.h"
#include "../edit/element_commands.h"
#include "../edit/selection.h"

#include <QKeyEvent>
#include <QMouseEvent>

#include <algorithm>
#include <cmath>

namespace {

QPointF toQPointF(const fla::Point& point)
{
    return QPointF(point.x, point.y);
}

/// The geometry is in pixels and the format stores twips, so anchors that
/// are meant to be the same point agree to well inside half a twip. Anything
/// further apart is a different corner, and the format could not tell them apart
/// either.
constexpr double kHalfTwip = 1.0 / 40.0;

bool samePlace(const fla::Point& a, const fla::Point& b)
{
    return std::fabs(a.x - b.x) <= kHalfTwip && std::fabs(a.y - b.y) <= kHalfTwip;
}

} // namespace

SubselectionTool::SubselectionTool(PhoenixView& view, fla::Selection& selection, fla::CommandStack& stack)
    : editor(new PointEditor(view, *this, stack))
    , _selection(selection)
    , _commandStack(stack)
{}

fla::Shape* SubselectionTool::editedShape() const
{
    // Only a single shape shows its anchors: a mixed or multiple selection has
    // no one path to edit.
    fla::DOMElement* single = _selection.single();
    if (!single)
        return nullptr;

    fla::Element* element = dynamic_cast<fla::Element*>(single);
    if (!element || element->elementType() != fla::Element::Type::Shape)
        return nullptr;

    return static_cast<fla::Shape*>(element);
}

QTransform SubselectionTool::shapeToDocument(PhoenixView& view) const
{
    const fla::Shape* shape = editedShape();
    if (!shape)
        return QTransform();
    // Through the layer's placement too (a peg, a parent layer), so the
    // anchors sit on the shape where it is drawn.
    return view.elementToDocumentOf(shape);
}

bool SubselectionTool::isSelected(const AnchorRef& ref) const
{
    return std::find(_selected.begin(), _selected.end(), ref) != _selected.end();
}

std::vector<fla::Point> SubselectionTool::selectedPositions(const fla::Shape& shape) const
{
    std::vector<fla::Point> result;
    for (const auto& ref : _selected)
    {
        if (std::find(shape.edges.begin(), shape.edges.end(), ref.edge) == shape.edges.end() ||
            !ref.edge || ref.pathIndex >= ref.edge->paths.size() || !ref.edge->paths[ref.pathIndex])
            continue;
        const auto path = fla::EditablePath::fromPath(*ref.edge->paths[ref.pathIndex]);
        if (ref.anchorIndex < path.anchors.size())
            result.push_back(path.anchors[ref.anchorIndex].position);
    }
    return result;
}

void SubselectionTool::select(const AnchorRef& ref, bool add)
{
    if (!add)
    {
        _selected.clear();
        _selected.push_back(ref);
        return;
    }

    // Shift on a selected anchor takes it out again.
    const auto found = std::find(_selected.begin(), _selected.end(), ref);
    if (found != _selected.end())
        _selected.erase(found);
    else
        _selected.push_back(ref);
}

void SubselectionTool::anchorsAt(fla::Shape& shape, const fla::Point& position,
    std::vector<AnchorRef>& refs) const
{
    for (fla::Edge* edge : shape.edges)
    {
        if (!edge)
            continue;

        for (size_t pathIndex = 0; pathIndex < edge->paths.size(); ++pathIndex)
        {
            if (!edge->paths[pathIndex])
                continue;

            const fla::EditablePath path = fla::EditablePath::fromPath(*edge->paths[pathIndex]);
            for (size_t i = 0; i < path.anchors.size(); ++i)
            {
                if (!samePlace(path.anchors[i].position, position))
                    continue;
                const AnchorRef ref{edge, pathIndex, i};
                if (std::find(refs.begin(), refs.end(), ref) == refs.end())
                    refs.push_back(ref);
            }
        }
    }
}

bool SubselectionTool::mousePress(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    if (event->button() != Qt::LeftButton)
        return false;

    if (editor->specialPress(documentPos))
        return true;
    fla::Shape* shape = editedShape();
    if (!shape)
    {
        // Nothing is showing anchors yet, so this click is an ordinary pick.
        const HitResult hit = view.hitTest(documentPos, view.pickTolerance());
        if (hit)
        {
            _selection.select(hit.element);
            _selected.clear();
            view.update();
            return true;
        }

        _selection.clear();
        _selected.clear();
        view.update();
        return true;
    }

    bool invertible = false;
    const QTransform toShape = shapeToDocument(view).inverted(&invertible);
    if (!invertible)
        return false;

    const QPointF localPos = toShape.map(documentPos);
    const double tolerance = localTolerance(view);
    const bool alt = (event->modifiers() & Qt::AltModifier) != 0;
    const bool shift = (event->modifiers() & Qt::ShiftModifier) != 0;

    _dragMoved = false;

    // Of every anchor and handle within reach, the nearest wins, and a
    // handle only beats its own anchor when it is nearer than the anchor
    // is: an earlier anchor must not shadow a later handle that is closer,
    // and a handle pulled hard back onto its anchor stays grabbable.
    struct Candidate
    {
        AnchorRef ref;
        fla::EditablePath path;
        Grip grip = Grip::None;
        double distance = 0.0;
    };
    Candidate best;
    bool haveBest = false;

    for (fla::Edge* edge : shape->edges)
    {
        if (!edge)
            continue;

        for (size_t pathIndex = 0; pathIndex < edge->paths.size(); ++pathIndex)
        {
            if (!edge->paths[pathIndex])
                continue;

            const fla::EditablePath path = fla::EditablePath::fromPath(*edge->paths[pathIndex]);

            for (size_t i = 0; i < path.anchors.size(); ++i)
            {
                const fla::Anchor& anchor = path.anchors[i];
                const auto distanceTo = [&](const fla::Point& point) {
                    return std::hypot(point.x - localPos.x(), point.y - localPos.y());
                };

                const double anchorDistance = distanceTo(anchor.position);
                double nearest = anchorDistance;
                Grip grip = anchorDistance <= tolerance ? Grip::Anchor : Grip::None;
                if (anchor.hasInCurve())
                {
                    const double d = distanceTo(anchor.inHandle);
                    if (d <= tolerance && d < nearest)
                    {
                        nearest = d;
                        grip = Grip::InHandle;
                    }
                }
                if (anchor.hasOutCurve())
                {
                    const double d = distanceTo(anchor.outHandle);
                    if (d <= tolerance && d < nearest)
                    {
                        nearest = d;
                        grip = Grip::OutHandle;
                    }
                }
                if (grip == Grip::None)
                    continue;
                if (!haveBest || nearest < best.distance)
                {
                    best.ref = AnchorRef{edge, pathIndex, i};
                    best.path = path;
                    best.grip = grip;
                    best.distance = nearest;
                    haveBest = true;
                }
            }
        }
    }

    if (haveBest)
    {
        const AnchorRef ref = best.ref;
        const fla::EditablePath path = best.path;
        const fla::Anchor& anchor = path.anchors[ref.anchorIndex];
        Grip grip = best.grip;

        _grabbed.clear();
        if (grip == Grip::Anchor && alt)
        {
            select(ref, false);
            _conversion.beginConversion(view, *shape, shapeToDocument(view), anchor.position, documentPos);
            view.update();
            return true;
        }
        else if (grip == Grip::Anchor)
        {
            // Shift adds to or takes from the selection; a plain press on an
            // anchor not yet selected selects just it. A press on one that is
            // selected keeps the selection, since the drag moves all of it.
            if (shift)
                select(ref, true);
            else if (!isSelected(ref))
                select(ref, false);
            editor->begin(*shape, shapeToDocument(view), selectedPositions(*shape), documentPos, "Move Anchor");
        }
        else
        {
            if (anchor.pinned)
                return true;
            // A handle belongs to one curve, so only that one moves.
            select(ref, false);
            editor->startHandle(*shape, shapeToDocument(view), ref.edge, ref.pathIndex,
                ref.anchorIndex, grip == Grip::InHandle, documentPos);
        }
        view.update();
        return true;
    }

    // Off the anchors: on something else it is a pick, on empty stage it
    // starts a marquee. Adding an anchor is the pen's job.
    const HitResult hit = view.hitTest(documentPos, view.pickTolerance());
    if (hit && hit.element != shape)
    {
        _selection.select(hit.element);
        _selected.clear();
        view.update();
        return true;
    }

    _grip = Grip::Marquee;
    _marqueeStart = documentPos;
    _marqueeEnd = documentPos;
    if (!shift)
        _selected.clear();
    view.update();
    return true;
}

void SubselectionTool::grabSelectedAnchors(fla::Shape& shape)
{
    _grabbed.clear();

    // Every anchor sitting on a selected one comes along.
    std::vector<AnchorRef> refs;
    for (const AnchorRef& ref : _selected)
    {
        if (std::find(shape.edges.begin(), shape.edges.end(), ref.edge) == shape.edges.end() ||
            !ref.edge || ref.pathIndex >= ref.edge->paths.size() || !ref.edge->paths[ref.pathIndex])
            continue;
        const fla::EditablePath path = fla::EditablePath::fromPath(*ref.edge->paths[ref.pathIndex]);
        if (ref.anchorIndex >= path.anchors.size())
            continue;
        anchorsAt(shape, path.anchors[ref.anchorIndex].position, refs);
    }

    // Grouped by path, since a path is written as a whole.
    for (const AnchorRef& ref : refs)
    {
        Grabbed* group = nullptr;
        for (Grabbed& candidate : _grabbed)
        {
            if (candidate.edge == ref.edge && candidate.pathIndex == ref.pathIndex)
            {
                group = &candidate;
                break;
            }
        }
        if (!group)
        {
            const fla::EditablePath path = fla::EditablePath::fromPath(*ref.edge->paths[ref.pathIndex]);
            _grabbed.push_back({ref.edge, ref.pathIndex, {}, path, path});
            group = &_grabbed.back();
        }
        group->anchors.push_back(ref.anchorIndex);
    }
}

bool SubselectionTool::mouseMove(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    if (editor->active())
    {
        editor->drag(documentPos, event->modifiers().testFlag(Qt::AltModifier));
        return true;
    }
    if (_conversion.active())
    {
        _conversion.update(view, documentPos);
        return true;
    }
    if (_grip == Grip::Marquee)
    {
        _marqueeEnd = documentPos;
        _dragMoved = true;
        view.update();
        return true;
    }

    return false;
}

bool SubselectionTool::mouseRelease(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    if (event->button() == Qt::LeftButton && editor->active())
    {
        editor->finish();
        return true;
    }
    if (event->button() == Qt::LeftButton && _conversion.active())
    {
        _conversion.update(view, documentPos);
        _conversion.commit(view, _commandStack);
        return true;
    }
    if (event->button() != Qt::LeftButton || _grip == Grip::None)
        return false;

    if (_grip == Grip::Marquee)
    {
        _marqueeEnd = documentPos;
        _grip = Grip::None;

        fla::Shape* shape = editedShape();
        if (shape && _dragMoved)
        {
            // Every anchor inside the marquee, in document space.
            const QRectF marquee = QRectF(_marqueeStart, _marqueeEnd).normalized();
            const QTransform toDocument = shapeToDocument(view);
            for (fla::Edge* edge : shape->edges)
            {
                if (!edge)
                    continue;
                for (size_t pathIndex = 0; pathIndex < edge->paths.size(); ++pathIndex)
                {
                    if (!edge->paths[pathIndex])
                        continue;
                    const fla::EditablePath path = fla::EditablePath::fromPath(*edge->paths[pathIndex]);
                    for (size_t i = 0; i < path.anchors.size(); ++i)
                    {
                        if (!marquee.contains(toDocument.map(toQPointF(path.anchors[i].position))))
                            continue;
                        const AnchorRef ref{edge, pathIndex, i};
                        if (!isSelected(ref))
                            _selected.push_back(ref);
                    }
                }
            }
        }
        _dragMoved = false;
        view.update();
        return true;
    }

    return false;
}

double SubselectionTool::localTolerance(PhoenixView& view) const
{
    return PhoenixView::toleranceInLocalSpace(shapeToDocument(view), view.pickTolerance() * 1.5);
}

void SubselectionTool::deleteSelected(PhoenixView& view)
{
    fla::Shape* shape = editedShape();
    if (!shape || _selected.empty())
        return;

    // One anchor at the end of an open piece, meeting the end of another
    // open piece with the same styles: the two are one outline that was cut
    // there, so they are joined into one path and the corner refitted away.
    if (_selected.size() == 1)
    {
        const AnchorRef ref = _selected.front();
        if (std::find(shape->edges.begin(), shape->edges.end(), ref.edge) != shape->edges.end() &&
            ref.edge && ref.pathIndex < ref.edge->paths.size() && ref.edge->paths[ref.pathIndex])
        {
            const fla::EditablePath first = fla::EditablePath::fromPath(*ref.edge->paths[ref.pathIndex]);
            const bool atEnd = !first.closed && first.anchors.size() >= 2 &&
                (ref.anchorIndex == 0 || ref.anchorIndex + 1 == first.anchors.size());
            if (atEnd && !first.anchors[ref.anchorIndex].pinned)
            {
                std::vector<AnchorRef> meeting;
                anchorsAt(*shape, first.anchors[ref.anchorIndex].position, meeting);
                meeting.erase(std::remove(meeting.begin(), meeting.end(), ref), meeting.end());

                if (meeting.size() == 1)
                {
                    const AnchorRef other = meeting.front();
                    const fla::EditablePath second =
                        fla::EditablePath::fromPath(*other.edge->paths[other.pathIndex]);
                    const bool otherAtEnd = !second.closed && second.anchors.size() >= 2 &&
                        (other.anchorIndex == 0 || other.anchorIndex + 1 == second.anchors.size());
                    const bool sameStyles = other.edge->fillStyle0 == ref.edge->fillStyle0 &&
                        other.edge->fillStyle1 == ref.edge->fillStyle1 &&
                        other.edge->strokeStyle == ref.edge->strokeStyle &&
                        other.edge->paths[other.pathIndex]->fillStyleIndex == -1 &&
                        other.edge->paths[other.pathIndex]->lineStyleIndex == -1 &&
                        ref.edge->paths[ref.pathIndex]->fillStyleIndex == -1 &&
                        ref.edge->paths[ref.pathIndex]->lineStyleIndex == -1;

                    if (otherAtEnd && !second.anchors[other.anchorIndex].pinned && sameStyles &&
                        !(other.edge == ref.edge && other.pathIndex == ref.pathIndex))
                    {
                        // The first piece arrives at the corner, the second
                        // leaves it: turned round as needed, and joined.
                        fla::EditablePath joined = ref.anchorIndex == 0 ? first.reversed() : first;
                        const fla::EditablePath tail = other.anchorIndex == 0 ? second : second.reversed();
                        const size_t corner = joined.anchors.size() - 1;
                        joined.anchors.back().outHandle = tail.anchors.front().outHandle;
                        for (size_t i = 1; i < tail.anchors.size(); ++i)
                            joined.anchors.push_back(tail.anchors[i]);
                        joined.closed = false;
                        joined.removeAnchor(corner);

                        _commandStack.beginMacro("Delete Anchor");
                        joined.applyTo(*ref.edge, ref.pathIndex);
                        _commandStack.push(fla::CommandPtr(new fla::SetEdgeGeometryCommand(
                            ref.edge, first, joined, "Delete Anchor", ref.pathIndex)));
                        fla::EditablePath gone;
                        gone.applyTo(*other.edge, other.pathIndex);
                        _commandStack.push(fla::CommandPtr(new fla::SetEdgeGeometryCommand(
                            other.edge, second, gone, "Delete Anchor", other.pathIndex)));
                        _commandStack.endMacro();
                        _commandStack.breakMergeChain();

                        _selected.clear();
                        view.markShapeEdited(shape);
                        view.clearCaches();
                        view.update();
                        return;
                    }
                }
            }
        }
    }

    // Otherwise each path loses its selected anchors, highest index first so
    // the others keep their places.
    grabSelectedAnchors(*shape);
    std::vector<Grabbed> groups = _grabbed;
    _grabbed.clear();

    std::vector<fla::CommandPtr> commands;
    for (Grabbed& group : groups)
    {
        std::vector<size_t> indices = group.anchors;
        std::sort(indices.begin(), indices.end(), std::greater<size_t>());
        indices.erase(std::unique(indices.begin(), indices.end()), indices.end());

        fla::EditablePath after = group.before;
        bool changed = false;
        for (const size_t index : indices)
            if (index < after.anchors.size() && !after.anchors[index].pinned)
                changed = after.removeAnchor(index) || changed;
        if (!changed)
            continue;

        after.applyTo(*group.edge, group.pathIndex);
        commands.push_back(fla::CommandPtr(new fla::SetEdgeGeometryCommand(
            group.edge, group.before, after, "Delete Anchor", group.pathIndex)));
    }

    if (commands.empty())
        return;

    const bool needsMacro = commands.size() > 1;
    if (needsMacro)
        _commandStack.beginMacro("Delete Anchor");
    for (fla::CommandPtr& command : commands)
        _commandStack.push(std::move(command));
    if (needsMacro)
        _commandStack.endMacro();
    _commandStack.breakMergeChain();

    _selected.clear();
    view.markShapeEdited(shape);
    view.clearCaches();
    view.update();
}

bool SubselectionTool::keyPress(PhoenixView& view, QKeyEvent* event)
{
    const int key = event->key();
    if (key == Qt::Key_Escape && editor->escape())
        return true;
    if (editor->active())
        return true;
    if (_conversion.active())
    {
        if (key == Qt::Key_Escape)
            _conversion.cancel(view);
        return true;
    }

    if ((key == Qt::Key_Delete || key == Qt::Key_Backspace) && !_selected.empty() && _grip == Grip::None)
    {
        deleteSelected(view);
        return true;
    }

    if ((key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up || key == Qt::Key_Down) &&
        !_selected.empty() && _grip == Grip::None)
    {
        fla::Shape* shape = editedShape();
        if (!shape)
            return false;

        // A nudge is a screen pixel, ten with shift, in the shape's space.
        const double step = ((event->modifiers() & Qt::ShiftModifier) ? 10.0 : 1.0) /
            qMax(view.zoom(), 1.0e-6);
        const QPointF documentDelta(key == Qt::Key_Left ? -step : key == Qt::Key_Right ? step : 0.0,
                                    key == Qt::Key_Up ? -step : key == Qt::Key_Down ? step : 0.0);
        const auto start = shapeToDocument(view).map(QPointF());
        editor->begin(*shape, shapeToDocument(view), selectedPositions(*shape), start, "Nudge Anchor");
        editor->drag(start + documentDelta);
        editor->finish();
        return true;
    }

    if (key != Qt::Key_Escape)
        return false;

    if (_grip != Grip::None)
    {
        _grip = Grip::None;
        _dragMoved = false;
        view.update();
        return true;
    }

    if (!_selected.empty())
    {
        _selected.clear();
        view.update();
        return true;
    }

    if (!_selection.isEmpty())
    {
        _selection.clear();
        view.update();
        return true;
    }

    return false;
}

void SubselectionTool::paintOverlay(PhoenixView& view, QPainter& painter, double scale)
{
    fla::Shape* shape = editedShape();
    editor->paint(painter, scale, shape);
    if (!shape)
        return;

    painter.save();
    const QTransform toDocument = shapeToDocument(view);
    painter.setTransform(toDocument, true);

    // The same size on screen however large the shape is made.
    const double pixel = scale / std::max(std::sqrt(std::fabs(toDocument.determinant())), 1.0e-9);
    const double anchorSize = 3.0 * pixel;
    const double handleSize = 2.5 * pixel;

    for (const fla::Edge* edge : shape->edges)
    {
        if (!edge)
            continue;

        for (size_t pathIndex = 0; pathIndex < edge->paths.size(); ++pathIndex)
        {
            if (!edge->paths[pathIndex])
                continue;

            const fla::EditablePath path = fla::EditablePath::fromPath(*edge->paths[pathIndex]);

            for (size_t i = 0; i < path.anchors.size(); ++i)
            {
                const fla::Anchor& anchor = path.anchors[i];
                const QPointF position = toQPointF(anchor.position);

                painter.setPen(QPen(QColor(120, 200, 255), 1.0 * pixel));
                if (anchor.hasInCurve())
                {
                    painter.drawLine(position, toQPointF(anchor.inHandle));
                    painter.setBrush(QColor(120, 200, 255));
                    painter.drawEllipse(toQPointF(anchor.inHandle), handleSize, handleSize);
                }
                if (anchor.hasOutCurve())
                {
                    painter.drawLine(position, toQPointF(anchor.outHandle));
                    painter.setBrush(QColor(120, 200, 255));
                    painter.drawEllipse(toQPointF(anchor.outHandle), handleSize, handleSize);
                }

                // Every anchor is a small hollow square, filled once it is
                // selected. Smooth and corner anchors look the same.
                const bool picked = isSelected(AnchorRef{const_cast<fla::Edge*>(edge), pathIndex, i});

                painter.setPen(QPen(QColor(0, 0, 0), 1.0 * pixel));
                painter.setBrush(picked ? QColor(0, 0, 0) : QColor(255, 255, 255));
                painter.drawRect(QRectF(position.x() - anchorSize, position.y() - anchorSize,
                    anchorSize * 2.0, anchorSize * 2.0));
            }
        }
    }

    painter.restore();

    if (_grip == Grip::Marquee && _dragMoved)
    {
        painter.setBrush(QColor(0, 120, 255, 30));
        painter.setPen(QPen(QColor(0, 120, 255), 1.0 * pixel, Qt::DashLine));
        painter.drawRect(QRectF(_marqueeStart, _marqueeEnd).normalized());
    }
}

void SubselectionTool::deactivate(PhoenixView& view)
{
    editor->cancel();
    _conversion.cancel(view);
    _grip = Grip::None;
    _selected.clear();
}
