#include "point_editor.h"
#include "modal.h"
#include "phoenix_view.h"
#include "subselection_tool.h"

#include "../data/frame.h"
#include "../data/layer.h"
#include "../data/shape.h"
#include "../edit/command_stack.h"
#include "../edit/element_commands.h"
#include "../edit/shape_tween.h"

#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QMenu>
#include <QPainterPath>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <map>

namespace
{
using namespace fla;
using namespace fla::points;
using Mode = Anchor::Mode;
using Locations = PointEditor::Locations;
constexpr double pi = 3.141592653589793;

QPointF q(const Point& p)
{
    return {p.x, p.y};
}
Point pt(const QPointF& p)
{
    return {p.x(), p.y()};
}
double length(QPointF v)
{
    return std::hypot(v.x(), v.y());
}
bool same(Point a, Point b)
{
    return std::abs(a.x - b.x) < 0.025 && std::abs(a.y - b.y) < 0.025;
}

QRectF bounds(const Locations& positions)
{
    if (positions.empty())
        return {};
    QPointF lo = q(positions.front()), hi = lo;
    for (const auto& p : positions)
    {
        lo.setX(std::min(lo.x(), p.x));
        lo.setY(std::min(lo.y(), p.y));
        hi.setX(std::max(hi.x(), p.x));
        hi.setY(std::max(hi.y(), p.y));
    }
    return {lo, hi};
}

std::vector<Part> collect(Shape& shape, const Locations& positions)
{
    std::vector<Part> result;
    for (auto* e : shape.edges)
    {
        if (!e || !e->visible)
            continue;
        for (size_t j = 0; j < e->paths.size(); ++j)
        {
            if (!e->paths[j] || !e->paths[j]->visible)
                continue;
            Part part;
            part.edge = e;
            part.index = j;
            part.before = EditablePath::fromPath(*e->paths[j]);
            part.after = part.before;
            for (size_t i = 0; i < part.before.anchors.size(); ++i)
                for (const auto& p : positions)
                    if (same(p, part.before.anchors[i].position))
                    {
                        part.selected.push_back(i);
                        break;
                    }
            result.push_back(std::move(part));
        }
    }
    return result;
}

void transformSelection(Part& part, const QTransform& transform)
{
    for (size_t i : part.selected)
    {
        auto& a = part.after.anchors[i];
        if (a.pinned)
            continue;
        a.position = pt(transform.map(q(a.position)));
        a.inHandle = pt(transform.map(q(a.inHandle)));
        a.outHandle = pt(transform.map(q(a.outHandle)));
    }
    updateAuto(part.after);
}

QPainterPath outline(const EditablePath& path)
{
    QPainterPath result;
    if (path.anchors.empty())
        return result;
    result.moveTo(q(path.anchors.front().position));
    for (size_t i = 0; i < path.segmentCount(); ++i)
    {
        const auto& a = path.anchors[i];
        const auto& b = path.anchors[(i + 1) % path.anchors.size()];
        if (a.hasOutCurve() || b.hasInCurve())
            result.cubicTo(q(a.outHandle), q(b.inHandle), q(b.position));
        else
            result.lineTo(q(b.position));
    }
    return result;
}

QDoubleSpinBox* field(QFormLayout* form, const QString& name, double value, double low = -100000, double high = 100000)
{
    auto* box = new QDoubleSpinBox;
    box->setRange(low, high);
    box->setDecimals(3);
    box->setValue(value);
    box->setKeyboardTracking(false);
    form->addRow(name, box);
    return box;
}

QDialogButtonBox* buttons(QDialog* dialog, QVBoxLayout* layout)
{
    auto* row = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QObject::connect(row, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(row, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addWidget(row);
    return row;
}

struct Neighbor
{
    Shape* shape;
    int offset;
    QTransform map;
};

// Only match direct siblings at the same drawing index. Skip an entire
// drawing on a topology mismatch, so a partial edit cannot tear an outline.
std::vector<Neighbor> neighbors(PhoenixView& view, Shape& shape)
{
    std::vector<Neighbor> result;
    auto* frame = dynamic_cast<Frame*>(shape.parent);
    auto* layer = frame ? dynamic_cast<Layer*>(frame->parent) : nullptr;
    if (!layer || layer->isLocked() || !layer->isVisible())
        return result;
    const auto found = std::find(frame->elements.begin(), frame->elements.end(), &shape);
    if (found == frame->elements.end())
        return result;
    const size_t slot = found - frame->elements.begin();
    for (auto* f : layer->frames)
    {
        if (!f || f == frame || f->elements.size() != frame->elements.size() || slot >= f->elements.size())
            continue;
        const int delta = f->index - frame->index;
        if (delta < -view.onionBefore() || delta > view.onionAfter())
            continue;
        auto* other = dynamic_cast<Shape*>(f->elements[slot]);
        if (!other || other->isLocked || !other->visible || other->edges.size() != shape.edges.size())
            continue;
        bool matches = true;
        for (size_t i = 0; matches && i < shape.edges.size(); ++i)
        {
            const auto* a = shape.edges[i];
            const auto* b = other->edges[i];
            matches = a && b && a->paths.size() == b->paths.size();
            for (size_t j = 0; matches && j < a->paths.size(); ++j)
            {
                if (!a->paths[j] || !b->paths[j] || !b->paths[j]->visible || !b->visible)
                {
                    matches = false;
                    break;
                }
                const auto u = EditablePath::fromPath(*a->paths[j]);
                const auto v = EditablePath::fromPath(*b->paths[j]);
                matches = u.closed == v.closed && u.anchors.size() == v.anchors.size();
            }
        }
        const auto map = view.elementToDocumentOf(other);
        if (matches && map.isInvertible())
            result.push_back({other, delta, map});
    }
    std::sort(result.begin(), result.end(), [](const Neighbor& a, const Neighbor& b) { return a.offset < b.offset; });
    return result;
}
} // namespace

PointEditor::PointEditor(PhoenixView& view, SubselectionTool& sub, CommandStack& stack)
    : QObject(&view), _view(view), _sub(sub), _stack(stack)
{
    view.installEventFilter(this);
}

void PointEditor::message(const QString& text)
{
    QToolTip::showText(QCursor::pos(), text, &_view);
}

void PointEditor::addOptions(QMenu& menu, QWidget* panel)
{
    _optionsMenu = &menu;
    auto toggle = [&](const char* title, bool& value) {
        auto* action = menu.addAction(title);
        action->setCheckable(true);
        action->setChecked(value);
        connect(action, &QAction::toggled, this, [this, &value](bool checked) {
            value = checked;
            _view.update();
        });
    };
    toggle("Soft Selection", _options.soft);
    menu.addAction("Point Settings...", this, [this] { configure(); });
    toggle("Preserve Sharp Corners", _options.corners);
    toggle("Move Tangents with Points", _options.tangents);
    toggle("Snap Tangents to 15 Degrees", constrain);
    toggle("Preserve Area", _options.keepArea);
    toggle("Mirror Point Edits", _options.mirror);
    menu.addSeparator();
    toggle("Transform Box", _box);
    toggle("Corner Radius Grips", _roundGrip);
    auto* brushes = menu.addMenu("Reshape Brush");
    auto* group = new QActionGroup(brushes);
    int index = 0;
    for (const char* name : {"Off", "Smooth", "Push", "Inflate", "Pinch"})
    {
        const auto kind = static_cast<Brush>(index++);
        auto* item = brushes->addAction(name);
        group->addAction(item);
        item->setCheckable(true);
        item->setChecked(kind == _brush);
        connect(item, &QAction::triggered, this, [this, kind] {
            _brush = kind;
            _refreshControls();
            _view.update();
        });
        connect(brushes, &QMenu::aboutToShow, item, [this, item, kind] { item->setChecked(kind == _brush); });
    }
    menu.addSeparator();
    toggle("Reference Silhouette", _reference);
    toggle("Curvature Comb", _comb);
    toggle("Shape Tween Correspondence", _pairs);
    toggle("Point Motion Trails", _trails);
    toggle("Temporal Falloff", _temporal);
    if (panel)
        buildControls(*panel);
}

void PointEditor::buildControls(QWidget& panel)
{
    auto* layout = new QVBoxLayout(&panel);
    layout->setContentsMargins(2, 0, 2, 4);
    layout->setSpacing(6);
    auto heading = [&](const QString& text) {
        auto* label = new QLabel(text);
        QFont font = label->font();
        font.setBold(true);
        label->setFont(font);
        layout->addSpacing(5);
        layout->addWidget(label);
    };
    // Both UI surfaces use the same actions, including their checked state.
    auto check = [&](const char* text) {
        for (auto* action : _optionsMenu->actions())
        {
            if (action->text() != text)
                continue;
            auto* box = new QCheckBox(text);
            box->setChecked(action->isChecked());
            connect(box, &QCheckBox::clicked, action, &QAction::setChecked);
            connect(action, &QAction::toggled, box, &QCheckBox::setChecked);
            layout->addWidget(box);
        }
    };
    check("Soft Selection");
    auto* form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    layout->addLayout(form);
    auto* radius = field(form, "Radius", _options.radius, 0.1);
    radius->setObjectName("pointRadius");
    radius->setToolTip("Distance along the outline. Scroll during a drag to adjust it.");
    auto combo = [form](const QString& title, QStringList names) {
        auto* c = new QComboBox;
        c->addItems(names);
        form->addRow(title, c);
        return c;
    };
    auto* curve = combo("Falloff", {"Smooth", "Linear", "Sharp", "Bell"});
    auto* direction = combo("Direction", {"Both", "Previous", "Next"});
    auto* brush = combo("Brush", {"Off", "Smooth", "Push", "Inflate", "Pinch"});
    auto* strength = field(form, "Strength", 100 * _strength, 1, 100);
    strength->setDecimals(0);
    strength->setSuffix("%");
    connect(radius, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        _options.radius = v;
        _view.update();
    });
    connect(curve, &QComboBox::currentIndexChanged, this, [this](int i) {
        _options.falloff = Falloff(i);
        _view.update();
    });
    connect(direction, &QComboBox::currentIndexChanged, this, [this](int i) {
        _options.direction = Direction(i);
        _view.update();
    });
    connect(brush, &QComboBox::currentIndexChanged, this, [this](int i) {
        _brush = Brush(i);
        _view.update();
    });
    connect(strength, &QDoubleSpinBox::valueChanged, this, [this](double v) { _strength = v / 100; });
    _refreshControls = [this, guard = QPointer<QWidget>(&panel), radius, curve, direction, brush, strength] {
        if (!guard)
            return;
        const QSignalBlocker block(radius);
        radius->setValue(_options.radius);
        curve->setCurrentIndex(int(_options.falloff));
        direction->setCurrentIndex(int(_options.direction));
        brush->setCurrentIndex(int(_brush));
        strength->setValue(_strength * 100);
    };
    _refreshControls();
    check("Preserve Sharp Corners");
    check("Move Tangents with Points");
    check("Snap Tangents to 15 Degrees");
    check("Preserve Area");
    check("Mirror Point Edits");
    auto* settings = new QPushButton("Point and Mirror Settings...");
    connect(settings, &QPushButton::clicked, this, [this] { configure(); });
    layout->addWidget(settings);
    heading("Subselection");
    check("Transform Box");
    check("Corner Radius Grips");
    heading("Overlays");
    check("Reference Silhouette");
    check("Curvature Comb");
    check("Shape Tween Correspondence");
    check("Point Motion Trails");
    heading("Edit Multiple Frames");
    check("Temporal Falloff");
    auto* hint = new QLabel("Right-click a point to edit its type, pin it or refine the selection.");
    hint->setWordWrap(true);
    layout->addWidget(hint);
}

void PointEditor::configure()
{
    auto* d = new QDialog(&_view);
    d->setWindowTitle("Point Settings");
    auto* layout = new QVBoxLayout(d);
    auto* form = new QFormLayout;
    layout->addLayout(form);
    auto* radius = field(form, "Radius (shape units)", _options.radius, 0.1);
    auto* strength = field(form, "Brush strength (%)", 100 * _strength, 1, 100);
    auto combo = [form](const QString& name, QStringList list, int index) {
        auto* c = new QComboBox;
        c->addItems(list);
        c->setCurrentIndex(index);
        form->addRow(name, c);
        return c;
    };
    auto* curve = combo("Falloff", {"Smooth", "Linear", "Sharp", "Bell"}, int(_options.falloff));
    auto* side = combo("Direction", {"Both", "Previous", "Next"}, int(_options.direction));
    auto* axis = combo("Mirror across", {"Vertical line (X)", "Horizontal line (Y)"}, _options.horizontal);
    auto* coordinate = field(form, "Axis position", _options.axis);
    layout->addWidget(new QLabel("Use the wheel during a drag to adjust the radius.\n"
                                 "Edit Multiple Frames uses the onion skin range."));
    buttons(d, layout);
    modal::open(d, [=](int result) {
        if (result != QDialog::Accepted)
            return;
        _options.radius = radius->value();
        _strength = strength->value() / 100;
        _options.falloff = static_cast<Falloff>(curve->currentIndex());
        _options.direction = static_cast<Direction>(side->currentIndex());
        _options.horizontal = axis->currentIndex() == 1;
        _options.axis = coordinate->value();
        _refreshControls();
        _view.update();
    });
}

void PointEditor::begin(Shape& shape, const QTransform& map, const Locations& selected, const QPointF& doc,
                        const char* label)
{
    cancel();
    if (shape.isLocked || !map.isInvertible())
        return;
    _shape = &shape;
    _map = map;
    _press = _last = _map.inverted().map(doc);
    _bounds = bounds(selected);
    _parts = collect(shape, selected);
    _dirty.assign(_parts.size(), false);
    _label = label;
    _op = Operation::Move;
    plan(_parts, _options);
}

void PointEditor::reset()
{
    _unsplit.reset();
    _parts.clear();
    _shape = nullptr;
    _moved = false;
    _op = Operation::Move;
    _view.update();
}

namespace
{
// The original edge text may include cubic records and formatting which a
// round trip through EditablePath cannot reproduce. Invalidate it only when
// the undo command commits a change, never for preview or cancellation.
void showPath(const Part& part, const EditablePath& path)
{
    auto original = std::move(part.edge->data);
    path.applyTo(*part.edge, part.index);
    part.edge->data = std::move(original);
}
} // namespace

void PointEditor::preview()
{
    for (size_t i = 0; i < _parts.size(); ++i)
    {
        auto& p = _parts[i];
        const bool changed = (_unsplit && i == _focus) || !equivalent(p.before, p.after);
        if (changed || _dirty[i])
            showPath(p, p.after);
        _dirty[i] = changed;
    }
    _view.forgetShape(_shape);
}

void PointEditor::cancel()
{
    if (!_shape)
        return;
    restoreUnsplit();
    for (size_t i = 0; i < _parts.size(); ++i)
        if (_dirty[i])
            showPath(_parts[i], _parts[i].before);
    _view.clearCaches();
    reset();
}

bool PointEditor::escape()
{
    if (active())
        cancel();
    else if (_brush != Brush::Move)
    {
        _brush = Brush::Move;
        _refreshControls();
    }
    else
        return false;
    _view.update();
    return true;
}

bool PointEditor::eventFilter(QObject*, QEvent* event)
{
    if (event->type() == QEvent::MouseMove && _brush != Brush::Move)
        _view.update();
    if (event->type() == QEvent::Wheel && active() &&
        ((_op == Operation::Move && _options.soft) || _op == Operation::Brush))
    {
        const auto* wheel = static_cast<QWheelEvent*>(event);
        _options.radius = std::clamp(_options.radius * std::pow(1.15, wheel->angleDelta().y() / 120.), 0.1, 100000.);
        _refreshControls();
        if (_op == Operation::Move)
        {
            plan(_parts, _options);
            drag(_map.map(_last));
        }
        _view.update();
        return true;
    }
    return false;
}

void PointEditor::apply(const char* label)
{
    if (!_shape)
        return;
    std::vector<CommandPtr> commands;
    bool topology = false;
    for (const auto& p : _parts)
    {
        if (equivalent(p.before, p.after))
            continue;
        topology |= p.before.anchors.size() != p.after.anchors.size() || p.before.closed != p.after.closed;
        commands.emplace_back(new SetEdgeGeometryCommand(p.edge, p.before, p.after, label, p.index));
    }
    // Propagate the final displacement in document space, once per keyframe.
    // Topology-changing commands never use point indices across frames.
    if (_view.editMultipleFrames() && !commands.empty() && !topology && _op != Operation::Preview)
    {
        for (const Neighbor& other : neighbors(_view, *_shape))
        {
            const int extent = other.offset < 0 ? _view.onionBefore() : _view.onionAfter();
            const double w = _temporal ? influence(std::abs(other.offset) / double(extent + 1), _options.falloff) : 1;
            const QTransform map = _map * other.map.inverted();
            for (const auto& p : _parts)
            {
                if (equivalent(p.before, p.after))
                    continue;
                const auto at = std::find(_shape->edges.begin(), _shape->edges.end(), p.edge);
                if (at == _shape->edges.end())
                    continue;
                auto* edge = other.shape->edges[at - _shape->edges.begin()];
                const auto before = EditablePath::fromPath(*edge->paths[p.index]);
                auto after = before;
                for (size_t i = 0; i < after.anchors.size(); ++i)
                {
                    auto& a = after.anchors[i];
                    if (a.pinned)
                        continue;
                    const QPointF delta =
                        w * (map.map(q(p.after.anchors[i].position)) - map.map(q(p.before.anchors[i].position)));
                    if (_op == Operation::Handle)
                    {
                        const auto& original = p.before.anchors[i];
                        const auto& moved = p.after.anchors[i];
                        auto shift = [&](Point& control, const Point& old, const Point& now) {
                            control = pt(q(control) + w * (map.map(q(now)) - map.map(q(old))));
                        };
                        shift(a.inHandle, original.inHandle, moved.inHandle);
                        shift(a.outHandle, original.outHandle, moved.outHandle);
                        if (moved.mode != original.mode)
                            a.mode = moved.mode;
                    }
                    else
                        a.translate(delta.x(), delta.y());
                }
                updateAuto(after);
                if (!equivalent(before, after))
                    commands.emplace_back(new SetEdgeGeometryCommand(edge, before, after, label, p.index));
            }
        }
    }
    if (!commands.empty())
    {
        _stack.breakMergeChain();
        if (commands.size() > 1)
            _stack.beginMacro(label);
        for (auto& cmd : commands)
            _stack.push(std::move(cmd));
        if (commands.size() > 1)
            _stack.endMacro();
        _stack.breakMergeChain();
        if (topology)
            _sub.clearPoints();
        if (_op != Operation::Preview)
            _view.markShapeEdited(_shape);
    }
    _view.clearCaches();
    reset();
}

void PointEditor::finish()
{
    restoreUnsplit();
    if (_moved)
        apply(_label);
    else
        reset();
}

bool PointEditor::specialPress(const QPointF& doc)
{
    auto* shape = _sub.editedShape();
    if (_brush != Brush::Move)
    {
        const auto hit = _view.hitTest(doc, _view.pickTolerance());
        if (hit)
            shape = dynamic_cast<Shape*>(hit.element);
        if (!shape)
            return false;
        begin(*shape, _view.elementToDocumentOf(shape), {}, doc, "Reshape Brush");
        if (active())
            _op = Operation::Brush;
        return true;
    }
    if (_view.activeTool() != &_sub || !shape || (!_roundGrip && !_box))
        return false;
    const auto positions = _sub.selectedPositions(*shape);
    if (positions.empty())
        return false;
    const auto map = _view.elementToDocumentOf(shape);
    const QPointF at = map.inverted().map(doc);
    const double unit = PhoenixView::toleranceInLocalSpace(map, 1 / _view.zoom());
    if (_roundGrip)
        for (const Point& p : positions)
            if (length(at - q(p) - QPointF(12, -12) * unit) <= 5 * unit)
            {
                begin(*shape, map, positions, doc, "Round Corners");
                _op = Operation::Round;
                return true;
            }
    if (!_box || positions.size() < 2)
        return false;
    const QRectF rect = bounds(positions);
    const auto center = rect.center();
    // Handles sit outside the selection so the outermost points remain pickable.
    const QRectF box = rect.adjusted(-10 * unit, -10 * unit, 10 * unit, 10 * unit);
    for (const auto& h : {box.topLeft(), box.topRight(), box.bottomLeft(), box.bottomRight()})
        if (length(at - h) <= 5 * unit)
        {
            begin(*shape, map, positions, doc, "Scale Points");
            _origin = 2 * center - h;
            _op = Operation::Scale;
            return true;
        }
    const QPointF top(center.x(), box.top());
    if (length(at - top) <= 5 * unit || length(at - top + QPointF(0, 22) * unit) <= 5 * unit)
    {
        const bool skew = length(at - top) <= 5 * unit;
        begin(*shape, map, positions, doc, skew ? "Skew Points" : "Rotate Points");
        _origin = center;
        _op = skew ? Operation::Skew : Operation::Rotate;
        return true;
    }
    return false;
}

void PointEditor::startHandle(Shape& shape, const QTransform& map, Edge* edge, size_t pathIndex, size_t index,
                              bool incoming, const QPointF& doc)
{
    begin(shape, map, {}, doc, "Move Handle");
    for (size_t i = 0; i < _parts.size(); ++i)
    {
        const auto& p = _parts[i];
        if (p.edge != edge || p.index != pathIndex || index >= p.before.anchors.size())
            continue;
        if (p.before.anchors[index].pinned)
            break;
        _focus = i;
        _anchor = index;
        _incoming = incoming;
        _op = Operation::Handle;
        return;
    }
    reset();
}

void PointEditor::moveHandle(const QPointF& delta, bool breakTangent)
{
    for (auto& part : _parts)
        part.after = part.before;
    const auto& src = _parts[_focus].before.anchors[_anchor];
    const auto origin = q(src.position);
    const auto old = q(_incoming ? src.inHandle : src.outHandle) - origin;
    auto v = old + delta;
    if (constrain)
    {
        const double step = pi / 12;
        const double angle = std::round(std::atan2(v.y(), v.x()) / step) * step;
        v = length(v) * QPointF(std::cos(angle), std::sin(angle));
    }
    auto applyHandle = [&](Anchor& a, bool in, QPointF vector) {
        if (breakTangent)
        {
            a.mode = Mode::Broken;
            a.smooth = false;
        }
        const auto handle = pt(q(a.position) + vector);
        if (in)
            a.setInHandle(handle);
        else
            a.setOutHandle(handle);
    };
    applyHandle(_parts[_focus].after.anchors[_anchor], _incoming, v);
    if (!_options.mirror)
        return;
    const auto reflect = [this](QPointF vec) {
        return _options.horizontal ? QPointF(vec.x(), -vec.y()) : QPointF(-vec.x(), vec.y());
    };
    const auto target =
        reflect(origin) + (_options.horizontal ? QPointF(0, 2 * _options.axis) : QPointF(2 * _options.axis, 0));
    if (length(target - origin) < 0.025)
        return;
    for (auto& p : _parts)
        for (auto& a : p.after.anchors)
        {
            if (a.pinned || length(q(a.position) - target) > 0.025)
                continue;
            // Closed outlines often traverse the opposite side in reverse.
            // Match the original tangent instead of assuming path direction.
            const auto expected = q(a.position) + reflect(old);
            const bool in = length(q(a.inHandle) - expected) < length(q(a.outHandle) - expected);
            applyHandle(a, in, reflect(v));
        }
}

void PointEditor::insert(Shape& shape, const QTransform& map, Edge* edge, size_t pathIndex, size_t segment, double t,
                         const QPointF& doc)
{
    begin(shape, map, {}, doc, "Insert Point");
    for (size_t i = 0; i < _parts.size(); ++i)
    {
        auto& part = _parts[i];
        if (part.edge != edge || part.index != pathIndex)
            continue;
        const int index = part.after.splitSegment(segment, t);
        if (index < 0)
            break;
        _focus = i;
        _unsplit = part.before;
        part.before = part.after;
        part.selected = {size_t(index)};
        plan(_parts, _options);
        _moved = true;
        preview();
        return;
    }
    reset();
}

void PointEditor::restoreUnsplit()
{
    if (_unsplit)
    {
        _parts[_focus].before = std::move(*_unsplit);
        _unsplit.reset();
    }
}

void PointEditor::drag(const QPointF& doc, bool breakTangent)
{
    if (!_shape || _op == Operation::Preview)
        return;
    const auto at = _map.inverted().map(doc);
    const auto delta = at - _press;
    if (!_moved && length(doc - _map.map(_press)) * _view.zoom() < 3 && _op != Operation::Brush &&
        QString::fromLatin1(_label) != "Nudge Anchor")
        return;
    _moved = true;
    if (_op == Operation::Handle)
    {
        moveHandle(delta, breakTangent);
        preview();
        return;
    }
    for (auto& part : _parts)
    {
        if (_op == Operation::Brush)
        {
            const auto d = at - _last;
            const int count = std::clamp(int(std::ceil(length(d) / (_options.radius * 0.25))), 1, 128);
            for (int j = 0; j < count; ++j)
                brush(part, _options, _brush, pt(_last + d * (j + 0.5) / count), d.x() / count, d.y() / count,
                      _strength);
        }
        else if (_op == Operation::Move)
            points::move(part, _options, delta.x(), delta.y());
        else
        {
            part.after = part.before;
            if (_op == Operation::Round)
            {
                for (auto it = part.selected.rbegin(); it != part.selected.rend(); ++it)
                    points::round(part.after, *it, length(delta));
                continue;
            }
            QTransform t;
            t.translate(_origin.x(), _origin.y());
            const auto start = _press - _origin;
            const auto end = at - _origin;
            if (_op == Operation::Scale)
                t.scale(end.x() / start.x(), end.y() / start.y());
            else if (_op == Operation::Rotate)
                t.rotateRadians(std::atan2(end.y(), end.x()) - std::atan2(start.y(), start.x()));
            else if (_op == Operation::Skew)
                t.shear(delta.x() / start.y(), 0);
            t.translate(-_origin.x(), -_origin.y());
            transformSelection(part, t);
        }
    }
    _last = at;
    preview();
}

void PointEditor::context(QMenu& menu, Shape& shape, const Point& position)
{
    Locations selected;
    if (_view.activeTool() == &_sub && _sub.editedShape() == &shape)
        selected = _sub.selectedPositions(shape);
    if (std::none_of(selected.begin(), selected.end(), [&](const Point& p) { return same(position, p); }))
        selected = {position};
    const unsigned revision = _view.revision();
    auto start = [this, &shape, selected, revision](const char* name) {
        if (_view.revision() != revision || active())
            return false;
        begin(shape, _view.elementToDocumentOf(&shape), selected, {}, name);
        _op = Operation::Preview;
        return active();
    };
    const auto rows = collect(shape, {position});
    bool pinned = false;
    for (const auto& row : rows)
        for (auto i : row.selected)
            pinned |= row.before.anchors[i].pinned;
    auto* types = menu.addMenu("Anchor Type");
    for (const auto& entry : std::vector<std::pair<const char*, Mode>>{{"Linear", Mode::Linear},
                                                                       {"Smooth", Mode::Smooth},
                                                                       {"Symmetric", Mode::Symmetric},
                                                                       {"Broken", Mode::Broken},
                                                                       {"Auto Bezier", Mode::Auto}})
    {
        types->addAction(entry.first, this, [this, start, mode = entry.second]() {
            if (!start("Set Anchor Type"))
                return;
            for (auto& part : _parts)
                for (auto i : part.selected)
                    setMode(part.after, i, mode);
            apply(_label);
        });
    }
    menu.addAction(pinned ? "Unpin Point" : "Pin Point", this, [this, start, pinned] {
        if (!start(pinned ? "Unpin Point" : "Pin Point"))
            return;
        for (auto& part : _parts)
            for (auto i : part.selected)
                part.after.anchors[i].pinned = !pinned;
        apply(_label);
    });
    auto command = [&](const char* label, Action action) {
        return menu.addAction(label, this, [this, &shape, position, selected, revision, action] {
            if (_view.revision() == revision && !active())
                dialog(action, shape,
                       (action == Action::Inspect || action == Action::Slide) ? Locations{position} : selected);
        });
    };
    command("Point Inspector...", Action::Inspect);
    command("Relax Selected Points...", Action::Relax);
    command("Simplify Selected Points...", Action::Simplify);
    command("Round Corners...", Action::Round);
    command("Slide Point...", Action::Slide);
    // A shared endpoint may be represented by two edges but have one grip.
    size_t endpoints = 0;
    for (const auto& row : rows)
        for (size_t i : row.selected)
            if (!row.before.closed && (i == 0 || i + 1 == row.before.anchors.size()))
                ++endpoints;
    if (selected.size() > 1)
    {
        command("Transform Selected Points...", Action::Transform);
        auto* align = menu.addMenu("Align and Distribute");
        int index = 0;
        for (const char* name :
             {"Align Horizontally", "Align Vertically", "Distribute Horizontally", "Distribute Vertically"})
        {
            const int code = index++;
            align->addAction(name, this, [this, start, selected, code, name]() mutable {
                if (!start(name))
                    return;
                const bool x = code == 1 || code == 2;
                auto coord = [x](const Point& p) { return x ? p.x : p.y; };
                std::sort(selected.begin(), selected.end(),
                          [&](const Point& a, const Point& b) { return coord(a) < coord(b); });
                const double lo = coord(selected.front()), hi = coord(selected.back());
                for (auto& p : _parts)
                {
                    for (auto i : p.selected)
                    {
                        auto& a = p.after.anchors[i];
                        if (a.pinned)
                            continue;
                        const auto match = std::find_if(selected.begin(), selected.end(),
                                                        [&](const Point& at) { return same(at, a.position); });
                        if (match == selected.end())
                            continue;
                        const double t = code < 2 ? 0.5 : double(match - selected.begin()) / (selected.size() - 1);
                        const double delta = lo + t * (hi - lo) - coord(a.position);
                        a.translate(x ? delta : 0, x ? 0 : delta);
                    }
                    updateAuto(p.after);
                }
                apply(_label);
            });
        }
    }
    if (selected.size() == 2 || (selected.size() == 1 && endpoints == 2))
    {
        for (bool weld : {false, true})
            menu.addAction(weld ? "Weld Endpoints" : "Join Endpoints", this, [this, start, weld] {
                if (!start(weld ? "Weld Endpoints" : "Join Endpoints"))
                    return;
                std::vector<std::pair<Part*, size_t>> ends;
                for (auto& part : _parts)
                    for (size_t i : part.selected)
                        if (!part.before.closed && part.before.anchors.size() >= 2 &&
                            (i == 0 || i + 1 == part.before.anchors.size()) && !part.before.anchors[i].pinned)
                            ends.emplace_back(&part, i);
                if (ends.size() != 2)
                {
                    reset();
                    message("Select two free endpoints of open paths.");
                    return;
                }
                auto [a, i] = ends.front();
                auto [b, j] = ends.back();
                const bool mergeEnds = weld || same(a->before.anchors[i].position, b->before.anchors[j].position);
                if (a == b)
                {
                    auto& anchors = a->after.anchors;
                    if (weld && anchors.size() < 3)
                    {
                        reset();
                        message("Welding would remove the path.");
                        return;
                    }
                    if (weld)
                    {
                        auto& first = anchors.front();
                        auto& last = anchors.back();
                        const auto center = (q(first.position) + q(last.position)) / 2;
                        first.inHandle = pt(center + q(last.inHandle) - q(last.position));
                        first.outHandle = pt(center + q(first.outHandle) - q(first.position));
                        first.position = pt(center);
                        anchors.pop_back();
                    }
                    a->after.closed = true;
                }
                else
                {
                    const bool reverseA = i == 0, reverseB = j != 0;
                    if (b->index + 1 != b->edge->paths.size() || a->edge->strokeStyle != b->edge->strokeStyle ||
                        (reverseA ? a->edge->fillStyle1 : a->edge->fillStyle0) != a->edge->fillStyle0 ||
                        (reverseB ? b->edge->fillStyle1 : b->edge->fillStyle0) != a->edge->fillStyle0 ||
                        (reverseB ? b->edge->fillStyle0 : b->edge->fillStyle1) != a->edge->fillStyle1)
                    {
                        reset();
                        message("Choose compatible paths with matching stroke and fill sides.");
                        return;
                    }
                    if (reverseA)
                        a->after = a->before.reversed();
                    if (reverseB)
                        b->after = b->before.reversed();
                    auto& left = a->after.anchors;
                    auto& right = b->after.anchors;
                    if (mergeEnds)
                    {
                        auto& join = left.back();
                        auto& next = right.front();
                        const auto center = (q(join.position) + q(next.position)) / 2;
                        join.inHandle = pt(center + q(join.inHandle) - q(join.position));
                        join.outHandle = pt(center + q(next.outHandle) - q(next.position));
                        join.position = pt(center);
                    }
                    left.insert(left.end(), right.begin() + (mergeEnds ? 1 : 0), right.end());
                    right.clear();
                }
                apply(_label);
            });
    }
    if (_optionsMenu)
        menu.addMenu(_optionsMenu);
}

void PointEditor::dialog(Action action, Shape& shape, Locations selected)
{
    const char* names[] = {"Point Inspector", "Relax Selected Points", "Simplify Selected Points",
                           "Round Corners",   "Slide Point",           "Transform Selected Points"};
    begin(shape, _view.elementToDocumentOf(&shape), selected, {}, names[int(action)]);
    if (!active())
        return;
    _op = Operation::Preview;
    auto* d = new QDialog(&_view);
    d->setWindowTitle(_label);
    auto* layout = new QVBoxLayout(d);
    auto* form = new QFormLayout;
    layout->addLayout(form);
    std::vector<QDoubleSpinBox*> boxes;
    auto add = [&](const char* name, double value, double low = -100000, double high = 100000) {
        boxes.push_back(field(form, name, value, low, high));
    };
    switch (action)
    {
    case Action::Inspect: {
        const Anchor* point = nullptr;
        for (const auto& part : _parts)
            if (!part.selected.empty())
                point = &part.before.anchors[part.selected.front()];
        if (!point)
        {
            delete d;
            reset();
            return;
        }
        add("X", point->position.x);
        add("Y", point->position.y);
        for (bool in : {true, false})
        {
            const auto v = q(in ? point->inHandle : point->outHandle) - q(point->position);
            add(in ? "In angle (deg)" : "Out angle (deg)", std::atan2(v.y(), v.x()) * 180 / pi, -360, 360);
            add(in ? "In length" : "Out length", length(v), 0);
        }
        break;
    }
    case Action::Relax:
        add("Strength (%)", 40, 0, 100);
        break;
    case Action::Simplify:
        add("Tolerance", 1, 0);
        break;
    case Action::Slide:
        add("Position on combined segment (%)", 50, 0.1, 99.9);
        break;
    case Action::Round:
        add("Radius", 8, 0);
        break;
    case Action::Transform:
        add("Scale X (%)", 100);
        add("Scale Y (%)", 100);
        add("Rotation (deg)", 0, -360, 360);
        add("Skew X (deg)", 0, -89, 89);
        add("Skew Y (deg)", 0, -89, 89);
        add("Offset X", 0);
        add("Offset Y", 0);
        break;
    }
    auto* note = new QLabel;
    note->setWordWrap(true);
    layout->addWidget(note);
    buttons(d, layout);
    auto refresh = [this, action, boxes, note] {
        if (!_shape)
            return;
        const auto v = [&](int i) { return boxes[i]->value(); };
        int difference = 0;
        bool changed = false;
        for (auto& part : _parts)
        {
            part.after = part.before;
            auto& p = part.after;
            if (part.selected.empty())
                continue;
            if (action == Action::Relax)
                relax(p, part.selected, v(0) / 100);
            else if (action == Action::Simplify)
                simplify(p, part.selected, v(0));
            else if (action == Action::Transform)
            {
                const auto c = _bounds.center();
                QTransform t;
                t.translate(c.x() + v(5), c.y() + v(6));
                t.rotate(v(2));
                t.shear(std::tan(v(3) * pi / 180), std::tan(v(4) * pi / 180));
                t.scale(v(0) / 100, v(1) / 100);
                t.translate(-c.x(), -c.y());
                transformSelection(part, t);
            }
            else
                for (auto it = part.selected.rbegin(); it != part.selected.rend(); ++it)
                {
                    const auto i = *it;
                    auto& a = p.anchors[i];
                    if (a.pinned)
                        continue;
                    if (action == Action::Round)
                        points::round(p, i, v(0));
                    else if (action == Action::Slide)
                        slide(p, i, v(0) / 100);
                    else
                    {
                        a.translate(v(0) - a.position.x, v(1) - a.position.y);
                        for (bool in : {true, false})
                        {
                            if (!p.closed && (in ? i == 0 : i + 1 == p.anchors.size()))
                                continue;
                            const double angle = v(in ? 2 : 4) * pi / 180;
                            const double r = v(in ? 3 : 5);
                            auto& handle = in ? a.inHandle : a.outHandle;
                            const auto next = q(a.position) + r * QPointF(std::cos(angle), std::sin(angle));
                            if (length(q(handle) - next) > 0.001 + r * 0.00001)
                            {
                                handle = pt(next);
                                a.mode = Mode::Broken;
                                a.smooth = false;
                            }
                        }
                        updateAuto(p);
                    }
                }
            difference += int(part.before.anchors.size()) - int(p.anchors.size());
            changed |= !equivalent(part.before, p);
        }
        if (action == Action::Slide && !changed)
            note->setText("Slide works on a straight run or a subdivided cubic. Try another position.");
        else if (action == Action::Simplify)
            note->setText(QString("%1 points removed").arg(difference));
        else
            note->setText(changed ? "Preview" : "No change");
        _moved = true;
        preview();
    };
    for (auto* box : boxes)
        connect(box, &QDoubleSpinBox::valueChanged, d, refresh);
    refresh();
    modal::open(d, [this](int result) {
        if (result == QDialog::Accepted)
            finish();
        else
            cancel();
    });
}

void PointEditor::drawAnimation(QPainter& painter, Shape& shape, double scale)
{
    const auto map = _view.elementToDocumentOf(&shape);
    if (_trails)
    {
        auto list = neighbors(_view, shape);
        list.insert(std::find_if(list.begin(), list.end(), [](const Neighbor& f) { return f.offset > 0; }),
                    {&shape, 0, map});
        const auto selected = _sub.selectedPositions(shape);
        std::map<std::tuple<size_t, size_t, size_t>, QPointF> previous;
        for (const auto& frame : list)
        {
            const QColor color = frame.offset < 0 ? QColor(60, 148, 255, 180) : QColor(250, 125, 55, 180);
            painter.setPen(QPen(color, scale));
            painter.setBrush(color);
            for (size_t e = 0; e < frame.shape->edges.size(); ++e)
            {
                const auto* edge = frame.shape->edges[e];
                for (size_t j = 0; edge && j < edge->paths.size(); ++j)
                {
                    if (!edge->paths[j])
                        continue;
                    const auto p = EditablePath::fromPath(*edge->paths[j]);
                    const auto current = EditablePath::fromPath(*shape.edges[e]->paths[j]);
                    for (size_t i = 0; i < p.anchors.size(); ++i)
                    {
                        if (!selected.empty() && std::none_of(selected.begin(), selected.end(), [&](const Point& v) {
                                return same(v, current.anchors[i].position);
                            }))
                            continue;
                        const auto id = std::make_tuple(e, j, i);
                        const auto at = frame.map.map(q(p.anchors[i].position));
                        if (previous.count(id))
                            painter.drawLine(previous[id], at);
                        painter.drawEllipse(at, 2 * scale, 2 * scale);
                        previous[id] = at;
                    }
                }
            }
        }
    }
    if (!_pairs)
        return;
    auto* frame = dynamic_cast<Frame*>(shape.parent);
    auto* layer = frame ? dynamic_cast<Layer*>(frame->parent) : nullptr;
    if (!layer)
        return;
    Frame* start = nullptr;
    Frame* end = nullptr;
    for (auto* f : layer->frames)
    {
        if (!f)
            continue;
        if (frame->tweenType == TweenType::Shape && f->index == frame->index + frame->duration)
        {
            start = frame;
            end = f;
            break;
        }
        if (f->tweenType == TweenType::Shape && f->index + f->duration == frame->index)
        {
            start = f;
            end = frame;
        }
    }
    const Shape* from = nullptr;
    const Shape* to = nullptr;
    if (!start || !end || !tweenShapes(*start, *end, from, to) || (from != &shape && to != &shape))
        return;
    if (!active() || !_moved)
        ensureMorph(*start, *end);
    if (!start->morphShape)
        return;
    const auto a = _view.elementToDocumentOf(from);
    const auto b = _view.elementToDocumentOf(to);
    const auto connectPair = [&](const Point& lhs, const Point& rhs) {
        const auto x = a.map(q(lhs)), y = b.map(q(rhs));
        painter.setPen(QPen(QColor(225, 99, 185, 160), scale, Qt::DashLine));
        painter.drawLine(x, y);
        painter.setBrush(QColor(235, 126, 202));
        painter.drawEllipse(y, 2 * scale, 2 * scale);
    };
    for (auto* segment : start->morphShape->segments)
    {
        if (!segment)
            continue;
        connectPair(segment->startPointA, segment->startPointB);
        for (auto* c : segment->curves)
            if (c)
                connectPair(c->anchorPointA, c->anchorPointB);
    }
}

void PointEditor::paint(QPainter& painter, double scale, Shape* shown)
{
    auto* shape = _shape ? _shape : shown;
    if (!shape)
        return;
    painter.save();
    if (_trails || _pairs)
        drawAnimation(painter, *shape, scale);
    const auto map = active() ? _map : _view.elementToDocumentOf(shape);
    const double unit = PhoenixView::toleranceInLocalSpace(map, scale);
    painter.setTransform(map, true);
    const QColor accent(30, 145, 232);
    painter.setBrush(Qt::NoBrush);
    if (_options.mirror)
    {
        painter.setPen(QPen(QColor(154, 95, 226, 180), unit, Qt::DashLine));
        const double a = _options.axis;
        if (_options.horizontal)
            painter.drawLine(QPointF(-10000, a), QPointF(10000, a));
        else
            painter.drawLine(QPointF(a, -10000), QPointF(a, 10000));
    }
    if (_reference && active())
    {
        painter.setPen(QPen(QColor(105, 120, 145, 170), unit, Qt::DashLine));
        for (const auto& p : _parts)
            painter.drawPath(outline(p.before));
    }
    if (_brush != Brush::Move || (active() && _options.soft && _op == Operation::Move))
    {
        painter.setPen(QPen(accent, unit, Qt::DashLine));
        const auto center =
            active() ? _last : map.inverted().map(_view.mapToDocument(_view.mapFromGlobal(QCursor::pos())));
        if (_brush != Brush::Move)
            painter.drawEllipse(center, _options.radius, _options.radius);
        if (active())
        {
            painter.save();
            const auto at = painter.worldTransform().map(center);
            painter.resetTransform();
            painter.drawText(at + QPointF(10, -16), QString("R %1").arg(_options.radius, 0, 'f', 1));
            painter.restore();
        }
    }
    if (_comb || !active())
    {
        for (const auto* edge : shape->edges)
        {
            if (!edge || !edge->visible)
                continue;
            for (const auto* path : edge->paths)
            {
                if (!path || !path->visible || (!_comb && path->anchorFlags.empty()))
                    continue;
                const auto p = EditablePath::fromPath(*path);
                painter.setPen(QPen(QColor(218, 107, 42), 1.7 * unit));
                for (const auto& a : p.anchors)
                    if (a.pinned)
                        painter.drawEllipse(q(a.position), 6 * unit, 6 * unit);
                if (!_comb)
                    continue;
                painter.setPen(QPen(QColor(0, 163, 144, 180), unit));
                for (size_t i = 0; i < p.segmentCount(); ++i)
                {
                    const auto& a = p.anchors[i];
                    const auto& b = p.anchors[(i + 1) % p.anchors.size()];
                    const auto x = q(a.position), y = q(a.outHandle), z = q(b.inHandle), w = q(b.position);
                    for (int k = 1; k < 16; ++k)
                    {
                        const double t = k / 16., s = 1 - t;
                        const auto at = s * s * s * x + 3 * s * s * t * y + 3 * s * t * t * z + t * t * t * w;
                        const auto v = 3 * (s * s * (y - x) + 2 * s * t * (z - y) + t * t * (w - z));
                        const auto d = 6 * (s * (z - 2 * y + x) + t * (w - 2 * z + y));
                        const double speed = length(v);
                        if (speed < 1e-6)
                            continue;
                        const double curvature = (v.x() * d.y() - v.y() * d.x()) / (speed * speed * speed);
                        const double size = std::clamp(curvature * 700., -40., 40.) * unit;
                        painter.drawLine(at, at + QPointF(-v.y(), v.x()) * (size / speed));
                    }
                }
            }
        }
    }
    if (_options.soft && _op == Operation::Move)
    {
        std::vector<Part> hover;
        if (!active() && _view.activeTool() == &_sub)
        {
            const auto selected = _sub.selectedPositions(*shape);
            if (!selected.empty())
            {
                hover = collect(*shape, selected);
                plan(hover, _options);
            }
        }
        for (const auto& p : active() ? _parts : hover)
            for (size_t i = 0; i < p.weights.size(); ++i)
            {
                const double weight = std::max(p.weights[i], p.reflected[i]);
                if (weight <= 0)
                    continue;
                auto color = QColor::fromHsvF((1 - weight) * 0.54, 0.82, 0.99, 0.9);
                painter.setPen(QPen(color, 2.6 * unit));
                painter.drawEllipse(q(p.after.anchors[i].position), 6 * unit, 6 * unit);
            }
    }
    if ((_box || _roundGrip) && _view.activeTool() == &_sub)
    {
        const auto selected = _sub.selectedPositions(*shape);
        painter.setPen(QPen(accent, unit));
        painter.setBrush(QColor(255, 255, 255));
        if (_box && selected.size() > 1)
        {
            const auto r = bounds(selected).adjusted(-10 * unit, -10 * unit, 10 * unit, 10 * unit);
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(r);
            const QPointF top(r.center().x(), r.top());
            painter.drawLine(top, top - QPointF(0, 22) * unit);
            painter.setBrush(Qt::white);
            for (auto at : {r.topLeft(), r.topRight(), r.bottomLeft(), r.bottomRight(), top})
                painter.drawRect(QRectF(at - QPointF(4, 4) * unit, QSizeF(8, 8) * unit));
            painter.drawEllipse(top - QPointF(0, 22) * unit, 4 * unit, 4 * unit);
        }
        if (_roundGrip)
            for (const auto& p : selected)
                painter.drawEllipse(q(p) + QPointF(12, -12) * unit, 4 * unit, 4 * unit);
    }
    painter.restore();
}
