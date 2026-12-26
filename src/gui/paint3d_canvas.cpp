#include "paint3d_canvas.h"

#include "scene3d_picture.h"

#include "../paint3d/bare.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTabletEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

using namespace painted3d;

Paint3DCanvas::Paint3DCanvas()
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumSize(320, 200);
    setCursor(Qt::CrossCursor);
    _spin.setInterval(0);
    connect(&_spin, &QTimer::timeout, this, [this] {
        // By the clock, so that it turns as fast however long a frame takes.
        _orbit.rotate(std::min<qint64>(_spinClock.restart(), 100) * 0.02, 0.0);
        update();
    });
}

void Paint3DCanvas::show(fla::scene3d::ScenePtr scene, const Orbit& orbit, const RenderSettings& air)
{
    _drag = Drag::None;
    if (_scene != scene)
    {
        _picked.clear();
        _chosen.clear();
        _pose.clear();
    }
    _knotItem = kNoWay;
    _scene = std::move(scene);
    _orbit = orbit;
    _air = air;
    tell();
}

void Paint3DCanvas::setOrbit(const Orbit& orbit)
{
    end();
    _orbit = orbit;
    update();
}

void Paint3DCanvas::setAir(const RenderSettings& air)
{
    if (air == _air)
        return;
    _air = air;
    update();
}

void Paint3DCanvas::setPose(const Pose& pose)
{
    // The one being moved is where the hand has it.
    if ((_drag != Drag::None && _drag != Drag::Knot) || !_scene || pose == _pose)
        return;
    _pose = pose;
    // An undo may have taken some away.
    std::erase_if(_picked, [&](size_t item) {
        return item >= _pose.size() || item >= _scene->model->items.size() || !present(_scene->model->items[item]);
    });
    update();
}

void Paint3DCanvas::setTool(Tool tool)
{
    end();
    _tool = tool;
    update();
}

void Paint3DCanvas::setSpinning(bool on)
{
    end();
    _spinClock.restart();
    on ? _spin.start() : _spin.stop();
}

void Paint3DCanvas::focusOn(const QPointF& at)
{
    if (!_scene)
        return;
    _scene->model->pose(_pose);
    const Camera camera = view();
    const Vec3 ray = rayAt(at);
    const Hit hit = _scene->model->raycast(camera.eye, ray, camera.nearest, 1e6, -1, true);
    if (!hit.found)
        return;
    _orbit.target = camera.eye + ray * hit.distance;
    update();
}

void Paint3DCanvas::setWays(std::vector<Way> ways)
{
    _ways = std::move(ways);
    update();
}

void Paint3DCanvas::drawWays(QPainter& painter) const
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const fla::scene3d::Knot* picked = pickedKnot();
    for (const Way& way : _ways)
    {
        const QColor color = way.item < 0 ? QColor(200, 70, 150) : QColor(40, 110, 220);
        QPainterPath path;
        bool on = false;
        for (const Vec3& p : way.points)
        {
            QPointF at;
            const bool shows = onScreen(p, at);
            if (shows)
                on ? path.lineTo(at) : path.moveTo(at);
            on = shows;
        }
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(255, 255, 255, 200), 4.0));
        painter.drawPath(path);
        painter.setPen(QPen(color, 2.0));
        painter.drawPath(path);
        for (size_t i = 0; i < way.knots.size(); ++i)
        {
            const fla::scene3d::Knot& knot = way.knots[i];
            const bool its = &knot == picked;
            if (its)
            {
                painter.setPen(QPen(QColor(245, 130, 30), 1.4));
                Vec3 handle;
                for (const bool ahead : {true, false})
                {
                    QPointF end;
                    if (!handleOf(knot, ahead, handle) || !onScreen(handle, end))
                        continue;
                    line(painter, knot.at, handle);
                    painter.setBrush(Qt::white);
                    painter.drawRect(QRectF(end - QPointF(4.0, 4.0), QSizeF(8.0, 8.0)));
                }
                QPointF target;
                if (i < way.targets.size() && onScreen(way.targets[i], target))
                {
                    painter.setPen(QPen(QColor(245, 130, 30), 1.2, Qt::DashLine));
                    line(painter, knot.at, way.targets[i]);
                    painter.setPen(QPen(QColor(245, 130, 30), 2.0));
                    painter.setBrush(Qt::NoBrush);
                    painter.drawEllipse(target, 6.0, 6.0);
                    painter.drawLine(target - QPointF(9.0, 0.0), target + QPointF(9.0, 0.0));
                    painter.drawLine(target - QPointF(0.0, 9.0), target + QPointF(0.0, 9.0));
                }
            }
            QPointF at;
            painter.setPen(QPen(Qt::white, 1.5));
            painter.setBrush(its ? QColor(245, 130, 30) : color);
            if (onScreen(knot.at, at))
                painter.drawEllipse(at, its ? 6.0 : 5.0, its ? 6.0 : 5.0);
        }
        if (way.item >= 0 || !filming)
            continue;
        // What the camera takes in, from where it is now.
        const CameraAxes axes = cameraAxes(*filming);
        const double far = std::max(length(filming->target - filming->eye) * 0.18, 0.01);
        const double up = far * std::tan(filming->fov * 3.14159265358979 / 360.0);
        const double wide = up * (aspect > 0.0 ? aspect : 1.6);
        Vec3 corners[4];
        for (int k = 0; k < 4; ++k)
            corners[k] = filming->eye + axes.forward * far + axes.right * (k == 0 || k == 3 ? -wide : wide) + axes.down * (k < 2 ? -up : up);
        for (const QPen& pen : {QPen(QColor(255, 255, 255, 200), 3.5), QPen(color, 1.6)})
        {
            painter.setPen(pen);
            for (int k = 0; k < 4; ++k)
            {
                line(painter, filming->eye, corners[k]);
                line(painter, corners[k], corners[(k + 1) % 4]);
            }
        }
    }
    painter.restore();
}

Vec3 Paint3DCanvas::rayAt(const QPointF& at) const
{
    const Camera camera = view();
    const QPointF p = at * devicePixelRatioF();
    const CameraAxes axes = cameraAxes(camera);
    const double pixel = std::tan(camera.fov * 3.14159265358979 / 360.0) / (camera.height * 0.5);
    return axes.forward + axes.right * ((p.x() - camera.width * 0.5) * pixel) + axes.down * ((p.y() - camera.height * 0.5) * pixel);
}

// Laying out ----------------------------------------------------------------

bool Paint3DCanvas::onScreen(const Vec3& p, QPointF& at) const
{
    const Camera camera = view();
    const CameraAxes axes = cameraAxes(camera);
    const double focal = camera.height * 0.5 / std::tan(camera.fov * 3.14159265358979 / 360.0);
    const Vec3 d = p - camera.eye;
    const double depth = dot(d, axes.forward);
    if (depth < camera.nearest)
        return false;
    at = QPointF(camera.width * 0.5 + dot(d, axes.right) * focal / depth, camera.height * 0.5 + dot(d, axes.down) * focal / depth)
        / devicePixelRatioF();
    return true;
}

/// A line in the scene, cut where it passes the eye.
void Paint3DCanvas::line(QPainter& painter, const Vec3& a, const Vec3& b) const
{
    const Camera camera = view();
    const Vec3 ahead = cameraAxes(camera).forward;
    const double least = camera.nearest * 1.01;
    const double from = dot(a - camera.eye, ahead);
    const double to = dot(b - camera.eye, ahead);
    if (from < least && to < least)
        return;
    const Vec3 start = from < least ? mix(a, b, (least - from) / (to - from)) : a;
    const Vec3 end = to < least ? mix(b, a, (least - to) / (from - to)) : b;
    QPointF p;
    QPointF q;
    if (onScreen(start, p) && onScreen(end, q))
        painter.drawLine(p, q);
}

bool Paint3DCanvas::isPicked(size_t item) const
{
    return std::find(_picked.begin(), _picked.end(), item) != _picked.end();
}

bool Paint3DCanvas::isLocked(size_t item) const
{
    return std::find(_locked.begin(), _locked.end(), item) != _locked.end();
}

void Paint3DCanvas::setLocked(std::vector<size_t> items)
{
    _locked = std::move(items);
}

bool Paint3DCanvas::isLikePicked(size_t item) const
{
    // Copies have as many points and triangles as what they are made of.
    const std::vector<Item>& items = _scene->model->items;
    return std::any_of(_picked.begin(), _picked.end(), [&](size_t one) {
        return items[one].positionCount == items[item].positionCount && items[one].partCount == items[item].partCount;
    });
}

void Paint3DCanvas::setPicked(std::vector<size_t> items)
{
    _picked = std::move(items);
    std::erase_if(_picked, [&](size_t item) { return !_scene || item >= _scene->model->items.size() || !present(_scene->model->items[item]); });
    _hot = {};
    tell();
}

void Paint3DCanvas::pickAll()
{
    std::vector<size_t> all;
    for (size_t i = 0; i < _pose.size(); ++i)
        if (_pose[i].place.shown && !isLocked(i))
            all.push_back(i);
    setPicked(std::move(all));
}

Bounds Paint3DCanvas::boundsOf(const std::vector<size_t>& items) const
{
    _scene->model->pose(_pose);
    Bounds box;
    for (const size_t item : items)
    {
        const Bounds one = _scene->model->bounds(_scene->model->items[item]);
        box.add(one.low);
        box.add(one.high);
    }
    return box;
}

Vec3 Paint3DCanvas::footOfPicked() const
{
    const Bounds box = boundsOf(_picked);
    if (_picked.size() == 1)
    {
        // Its own origin, when that is anywhere on it: it stays put as the
        // model turns.
        const Vec3 at = _pose[_picked.front()].place.at;
        const Vec3 room = (box.high - box.low) * 0.01;
        if (at.x >= box.low.x - room.x && at.x <= box.high.x + room.x && at.y >= box.low.y - room.y && at.y <= box.high.y + room.y
            && at.z >= box.low.z - room.z && at.z <= box.high.z + room.z)
            return at;
    }
    return {(box.low.x + box.high.x) * 0.5, box.low.y, (box.low.z + box.high.z) * 0.5};
}

double Paint3DCanvas::fittingStep() const
{
    if (!_scene)
        return 1.0;
    const Bounds box = _scene->model->bounds();
    const double rough = length(box.high - box.low) / 40.0;
    // 1, 2 or 5 of some power of ten.
    const double ten = std::pow(10.0, std::floor(std::log10(std::max(rough, 1e-6))));
    return ten * (rough / ten < 1.5 ? 1.0 : rough / ten < 3.5 ? 2.0 : rough / ten < 7.5 ? 5.0 : 10.0);
}

double Paint3DCanvas::toStep(double value) const
{
    // Free of the dust that a whole number of tenths comes with.
    return step > 0.0 ? std::round(std::round(value / step) * step * 1e9) / 1e9 : value;
}

Hit Paint3DCanvas::under(const Vec3& from, const Vec3& ray, double least) const
{
    const Model& model = *_scene->model;
    Hit best;
    double most = 1e6;
    for (size_t i = 0; i < model.items.size(); ++i)
    {
        if (_tool == Tool::Stamp ? isLikePicked(i) : isPicked(i))
            continue;
        for (uint32_t part = model.items[i].firstPart; part < model.items[i].firstPart + model.items[i].partCount; ++part)
        {
            const Hit hit = model.raycast(from, ray, least, most, static_cast<int>(part), true);
            if (!hit.found)
                continue;
            best = hit;
            most = hit.distance;
        }
    }
    return best;
}

bool Paint3DCanvas::lever(Lever& out) const
{
    if (!_scene || _picked.empty() || _picked.back() >= _pose.size())
        return false;
    const Camera camera = view();
    out.at = footOfPicked();
    const double depth = dot(out.at - camera.eye, cameraAxes(camera).forward);
    if (depth < camera.nearest * 2.0)
        return false;
    out.pixel = depth * std::tan(camera.fov * 3.14159265358979 / 360.0) / (std::max(height(), 1) * 0.5);
    out.reach = out.pixel * 90.0;
    const Matrix own = turned(_pose[_picked.back()].place);
    const bool its = ownAxes || (handles == Handles::Size && _picked.size() == 1);
    for (int k = 0; k < 3; ++k)
        out.axes[k] = its ? Vec3{own.m[k * 4], own.m[k * 4 + 1], own.m[k * 4 + 2]} : Vec3{k == 0 ? 1.0 : 0.0, k == 1 ? 1.0 : 0.0, k == 2 ? 1.0 : 0.0};
    return true;
}

namespace {

constexpr int kRing = 64;

/// A point of the ring about an axis.
Vec3 onRing(const Vec3& at, const Vec3 (&axes)[3], int axis, double radius, double angle)
{
    return at + axes[(axis + 1) % 3] * (radius * std::cos(angle)) + axes[(axis + 2) % 3] * (radius * std::sin(angle));
}

double toSegment(const QPointF& p, const QPointF& a, const QPointF& b)
{
    const QPointF d = b - a;
    const double size = QPointF::dotProduct(d, d);
    const double t = size > 0.0 ? std::clamp(QPointF::dotProduct(p - a, d) / size, 0.0, 1.0) : 0.0;
    const QPointF off = p - (a + d * t);
    return std::hypot(off.x(), off.y());
}

/// How far along an axis through \a at, of length one, the point nearest to
/// a ray is.
bool alongAxis(const Vec3& at, const Vec3& axis, const Vec3& eye, const Vec3& ray, double& along)
{
    const Vec3 w = at - eye;
    const double b = dot(axis, ray);
    const double c = dot(ray, ray);
    const double level = c - b * b;
    if (level < c * 1e-3)
        return false;
    along = (b * dot(ray, w) - c * dot(axis, w)) / level;
    return true;
}

bool onPlane(const Vec3& at, const Vec3& normal, const Vec3& eye, const Vec3& ray, Vec3& out)
{
    const double fall = dot(ray, normal);
    if (std::fabs(fall) < 1e-3 * length(ray))
        return false;
    const double reach = dot(at - eye, normal) / fall;
    if (!(reach > 0.0))
        return false;
    out = eye + ray * reach;
    return true;
}

} // namespace

const Paint3DCanvas::Way* Paint3DCanvas::wayOf(int item) const
{
    for (const Way& way : _ways)
        if (way.item == item)
            return &way;
    return nullptr;
}

const fla::scene3d::Knot* Paint3DCanvas::pickedKnot() const
{
    if (const Way* way = _knotItem == kNoWay ? nullptr : wayOf(_knotItem))
        for (const fla::scene3d::Knot& knot : way->knots)
            if (knot.frame == _knotFrame)
                return &knot;
    return nullptr;
}

bool Paint3DCanvas::handleOf(const fla::scene3d::Knot& knot, bool ahead, Vec3& at) const
{
    const int frames = ahead ? knot.after : knot.before;
    const Way* way = wayOf(_knotItem);
    if (frames <= 0 || !way)
        return false;
    // A third of the way there at the pace it has, as curves are shaped.
    Vec3 off = knot.way * (frames / 3.0 * (ahead ? 1.0 : -1.0));
    if (!knot.bent && length(off) < 1e-9)
        // It turns back here; the handle is there to be pulled all the same.
        for (size_t i = 0; i < way->knots.size(); ++i)
            if (way->knots[i].frame == knot.frame)
                off = (way->knots[ahead ? i + 1 : i - 1].at - knot.at) * (1.0 / 3.0);
    at = knot.at + off;
    return true;
}

Paint3DCanvas::Reach Paint3DCanvas::reachAt(const QPointF& at) const
{
    Reach best;
    double nearest = 9.0;
    const auto offer = [&](const Vec3& p, Reach::Kind kind, int item, int frame) {
        QPointF seen;
        if (!onScreen(p, seen))
            return;
        const double off = std::hypot(seen.x() - at.x(), seen.y() - at.y());
        if (off >= nearest)
            return;
        nearest = off;
        best = {kind, item, frame};
    };
    if (const fla::scene3d::Knot* knot = pickedKnot())
    {
        Vec3 handle;
        for (const bool ahead : {true, false})
            if (handleOf(*knot, ahead, handle))
                offer(handle, ahead ? Reach::Kind::Ahead : Reach::Kind::Behind, _knotItem, knot->frame);
        const Way& way = *wayOf(_knotItem);
        const size_t which = static_cast<size_t>(knot - way.knots.data());
        if (which < way.targets.size())
            offer(way.targets[which], Reach::Kind::Target, _knotItem, knot->frame);
    }
    if (best.kind != Reach::Kind::None)
        return best;
    for (const Way& way : _ways)
        for (const fla::scene3d::Knot& knot : way.knots)
            offer(knot.at, Reach::Kind::Knot, way.item, knot.frame);
    return best;
}

/// Where a hand on a way has it: over the ground, or up and down with Shift.
void Paint3DCanvas::bend(const QPointF& at, Qt::KeyboardModifiers held, bool done)
{
    if (!bending)
        return;
    const Camera camera = view();
    const Vec3 ray = rayAt(at);
    Vec3 by;
    if (std::hypot(at.x() - _heldAt.x(), at.y() - _heldAt.y()) >= 3.0)
    {
        double up = 0.0;
        if (held & Qt::ShiftModifier)
        {
            const double depth = dot(_hold - camera.eye, cameraAxes(camera).forward);
            up = -(at.y() - _heldAt.y()) * depth * std::tan(camera.fov * 3.14159265358979 / 360.0) / (std::max(height(), 1) * 0.5);
            by.y = up;
        }
        else
        {
            Vec3 on;
            if (!onPlane(_hold, {0.0, 1.0, 0.0}, camera.eye, ray, on) || length(on - camera.eye) > length(_hold - camera.eye) * 8.0)
                return;
            by = on - _hold;
        }
        if (snap)
            by = {toStep(_hold.x + by.x) - _hold.x, held & Qt::ShiftModifier ? toStep(_hold.y + by.y) - _hold.y : 0.0, toStep(_hold.z + by.z) - _hold.z};
        if (held & Qt::ShiftModifier)
            by.x = by.z = 0.0;
    }
    _bend = {_reach.item, _reach.frame, {}, {}, std::nullopt, false};
    if (_reach.kind == Reach::Kind::Knot)
        _bend.by = by;
    else if (_reach.kind == Reach::Kind::Target)
        _bend.targetBy = by;
    else if (length(by) > 0.0 || _knot.bent)
    {
        const bool ahead = _reach.kind == Reach::Kind::Ahead;
        _bend.way = (_hold + by - _knot.at) * (3.0 / (ahead ? _knot.after : -_knot.before));
    }
    const Vec3 now = _hold + by;
    _saying = QString("%1, %2, %3").arg(now.x, 0, 'f', 2).arg(now.y, 0, 'f', 2).arg(now.z, 0, 'f', 2);
    bending(_bend, done);
}

Paint3DCanvas::Grip Paint3DCanvas::gripAt(const QPointF& at) const
{
    Lever is;
    if (!lever(is))
        return {};
    const Camera camera = view();
    QPointF middle;
    if (!onScreen(is.at, middle))
        return {};
    Grip best;
    double nearest = 8.0;
    const auto offer = [&](Grip::Kind kind, int axis, double distance) {
        if (distance < nearest)
        {
            nearest = distance;
            best = {kind, axis};
        }
    };
    const auto to = [&](const Vec3& p) {
        QPointF q;
        return onScreen(p, q) ? std::hypot(q.x() - at.x(), q.y() - at.y()) : 1e9;
    };
    if (handles == Handles::Size)
        offer(Grip::Kind::Whole, 0, to(is.at) - 5.0);
    for (int k = 0; k < 3; ++k)
    {
        QPointF tip;
        if (handles == Handles::Turn)
        {
            QPointF last;
            bool on = onScreen(onRing(is.at, is.axes, k, is.reach, 0.0), last);
            for (int i = 1; i <= kRing; ++i)
            {
                QPointF next;
                const bool shows = onScreen(onRing(is.at, is.axes, k, is.reach, i * 6.283185307 / kRing), next);
                if (on && shows)
                    offer(Grip::Kind::Ring, k, toSegment(at, last, next));
                last = next;
                on = shows;
            }
            continue;
        }
        if (handles == Handles::Size && _picked.size() > 1)
            continue;
        // Not one that points at the eye: there is no telling how far.
        const Vec3 away = normalized(is.at - camera.eye);
        if (onScreen(is.at + is.axes[k] * is.reach, tip) && std::fabs(dot(away, is.axes[k])) < 0.985)
            offer(handles == Handles::Size ? Grip::Kind::Stretch : Grip::Kind::Axis, k,
                toSegment(at, middle + (tip - middle) * 0.25, tip) - (toSegment(at, tip, tip) < 9.0 ? 2.0 : 0.0));
        if (handles == Handles::Move && std::fabs(dot(away, is.axes[k])) > 0.12)
            offer(Grip::Kind::Level, k, to(is.at + (is.axes[(k + 1) % 3] + is.axes[(k + 2) % 3]) * (is.reach * 0.32)) - 3.0);
    }
    return best;
}

void Paint3DCanvas::pickUp(const QPointF& at, Qt::KeyboardModifiers held)
{
    const Camera camera = view();
    const Vec3 ray = rayAt(at);
    _heldAt = at;
    _adding = held & Qt::ShiftModifier;
    const auto stand = [&] {
        _stood.clear();
        for (const size_t item : _picked)
            _stood.push_back(_pose[item].place);
    };
    _reach = reachAt(at);
    _grip = gripAt(at);
    // The handles of a way before those of a model, which may be on the same
    // place; its keyframes only where there are none of those.
    if (_reach.kind != Reach::Kind::None && (_reach.kind != Reach::Kind::Knot || _grip.kind == Grip::Kind::None))
    {
        const bool knot = _reach.kind == Reach::Kind::Knot;
        _knotItem = _reach.item;
        _knotFrame = _reach.frame;
        const Way& way = *wayOf(_knotItem);
        const fla::scene3d::Knot* picked = pickedKnot();
        _knot = *picked;
        _hold = _knot.at;
        if (_reach.kind == Reach::Kind::Target)
            _hold = way.targets[static_cast<size_t>(picked - way.knots.data())];
        else if (!knot)
            handleOf(_knot, _reach.kind == Reach::Kind::Ahead, _hold);
        if (held & Qt::ControlModifier && bending)
        {
            // By itself again.
            bending({_reach.item, _reach.frame, {}, {}, std::nullopt, true}, true);
            return;
        }
        // From the middle of what was taken hold of, so that it doesn't jump.
        _bend = {};
        _drag = Drag::Knot;
        return;
    }
    _knotItem = kNoWay;
    if (_grip.kind != Grip::Kind::None && lever(_lever))
    {
        stand();
        if (toEdges && handles == Handles::Move)
            gatherEdges();
        _along = 0.0;
        _turnedBy = 0.0;
        const Vec3& axis = _lever.axes[_grip.axis];
        if (_grip.kind == Grip::Kind::Axis || _grip.kind == Grip::Kind::Stretch)
            alongAxis(_lever.at, axis, camera.eye, ray, _along);
        else if (_grip.kind == Grip::Kind::Level || _grip.kind == Grip::Kind::Ring)
            onPlane(_lever.at, axis, camera.eye, ray, _hold);
        _drag = Drag::Handle;
        return;
    }
    Hit hit = _scene->model->raycast(camera.eye, ray, camera.nearest, 1e6, -1, true);
    if (hit.found)
        _touched = _scene->model->itemOf(_scene->model->triangles[hit.triangle].part);
    // Paint that hangs over the edge of a model is part of it to the eye.
    const std::vector<SurfaceStroke>& strokes = _scene->painting.strokes();
    const QPointF p = at * devicePixelRatioF();
    uint32_t part = 0;
    const int stroke = strokeAt(*_scene->model, strokes, camera, p.x(), p.y(), &part);
    if (stroke >= 0)
    {
        const Vec3 ahead = cameraAxes(camera).forward;
        double nearest = 1e30;
        double depth = 0.0;
        // On a copy that shares its paint, where it lies there.
        const SurfaceStroke& seenOn = strokes[static_cast<size_t>(stroke)];
        std::vector<SurfaceDab> dabs = seenOn.dabs;
        if (part != seenOn.part)
            dabsOnCopy(*_scene->model, seenOn, part, dabs);
        for (const SurfaceDab& dab : dabs)
        {
            const Triangle& t = _scene->model->triangles[dab.triangle];
            const Vec3& a = _scene->model->positions[t.a];
            const Vec3 on = a + (_scene->model->positions[t.b] - a) * dab.u + (_scene->model->positions[t.c] - a) * dab.v;
            QPointF seen;
            if (!onScreen(on, seen))
                continue;
            const double off = std::hypot(seen.x() - at.x(), seen.y() - at.y());
            if (off < nearest)
            {
                nearest = off;
                depth = dot(on - camera.eye, ahead);
            }
        }
        if (nearest < 1e30 && (!hit.found || depth < hit.distance))
        {
            _touched = _scene->model->itemOf(part);
            hit.found = true;
            hit.distance = depth;
        }
    }
    if (!hit.found || isLocked(_touched))
    {
        _drag = Drag::Frame;
        return;
    }
    if (_touched >= _pose.size())
        return;
    if (isPicked(_touched))
    {
        // It leads the others now.
        std::erase(_picked, _touched);
        _picked.push_back(_touched);
    }
    else
    {
        if (!_adding)
            _picked.clear();
        _picked.push_back(_touched);
        _adding = false;
        // A click with Shift has done all it does.
        if (held & Qt::ShiftModifier)
        {
            tell();
            _drag = Drag::Place;
        }
    }
    stand();
    if (toEdges)
        gatherEdges();
    _hold = camera.eye + ray * hit.distance;
    _foot = footOfPicked();
    if (_drag == Drag::None)
        _drag = Drag::Hold;
}

void Paint3DCanvas::carry(const QPointF& at, Qt::KeyboardModifiers held)
{
    const Camera camera = view();
    const CameraAxes axes = cameraAxes(camera);
    const double depth = dot(_hold - camera.eye, axes.forward);
    // Straight ahead a plain press may still be shaking.
    if (std::hypot(at.x() - _heldAt.x(), at.y() - _heldAt.y()) < 4.0)
    {
        for (size_t i = 0; i < _picked.size(); ++i)
            _pose[_picked[i]].place = _stood[i];
        _saying.clear();
        return;
    }
    if (held & Qt::ControlModifier)
    {
        double by = (at.x() - _heldAt.x()) * 0.5;
        if (snap)
            by = std::round(by / 15.0) * 15.0;
        for (size_t i = 0; i < _picked.size(); ++i)
            _pose[_picked[i]].place = rotated(_stood[i], _foot, {0.0, 1.0, 0.0}, by);
        _saying = QString("%1%2").arg(by, 0, 'f', 1).arg(QChar(0xb0));
        return;
    }
    Vec3 by;
    if (held & Qt::ShiftModifier)
    {
        by.y = -(at.y() - _heldAt.y()) * depth * std::tan(camera.fov * 3.14159265358979 / 360.0) / (std::max(height(), 1) * 0.5);
        if (snap)
            by.y = toStep(_foot.y + by.y) - _foot.y;
    }
    else
    {
        bool stands = false;
        QPointF foot;
        if (onSurfaces && onScreen(_foot, foot))
        {
            // The foot goes with the pointer, and onto what is seen there.
            const Vec3 ray = rayAt(foot + at - _heldAt);
            Hit hit = under(camera.eye, ray, camera.nearest);
            if (hit.found)
            {
                Vec3 on = camera.eye + ray * hit.distance;
                if (snap)
                {
                    const Vec3 above{toStep(on.x), on.y + step * 2.0, toStep(on.z)};
                    hit = under(above, {0.0, -1.0, 0.0}, 0.0);
                    on = {above.x, hit.found ? above.y - hit.distance : on.y, above.z};
                }
                by = on - _foot;
                stands = true;
            }
        }
        if (!stands)
        {
            // Over the level it was taken hold of at. Toward the horizon that
            // runs off for ever, so no farther than a good way beyond.
            const Vec3 ray = rayAt(at);
            const double fall = _hold.y - camera.eye.y;
            const double reach = std::fabs(ray.y) > 1e-9 ? fall / ray.y : -1.0;
            if (!(reach > camera.nearest) || reach > depth * 8.0)
                return;
            by = camera.eye + ray * reach - _hold;
            by.y = 0.0;
            if (snap)
                by = {toStep(_foot.x + by.x) - _foot.x, 0.0, toStep(_foot.z + by.z) - _foot.z};
        }
    }
    if (toEdges)
        by = ontoEdges(by, held & Qt::ShiftModifier ? std::vector<Vec3>{{0.0, 1.0, 0.0}} : std::vector<Vec3>());
    for (size_t i = 0; i < _picked.size(); ++i)
    {
        _pose[_picked[i]].place = _stood[i];
        _pose[_picked[i]].place.at = _stood[i].at + by;
    }
    const Vec3 now = _foot + by;
    _saying = QString("%1, %2, %3").arg(now.x, 0, 'f', 2).arg(now.y, 0, 'f', 2).arg(now.z, 0, 'f', 2);
}

void Paint3DCanvas::pull(const QPointF& at, Qt::KeyboardModifiers held)
{
    const Camera camera = view();
    const Vec3 ray = rayAt(at);
    const Vec3& axis = _lever.axes[_grip.axis];
    const bool whole = snap != static_cast<bool>(held & Qt::ControlModifier);
    std::vector<Placement> to = _stood;
    switch (_grip.kind)
    {
    case Grip::Kind::Axis:
    case Grip::Kind::Level:
    {
        Vec3 by;
        if (_grip.kind == Grip::Kind::Axis)
        {
            double along = 0.0;
            if (!alongAxis(_lever.at, axis, camera.eye, ray, along))
                return;
            by = axis * std::clamp(along - _along, -_lever.pixel * 2e4, _lever.pixel * 2e4);
        }
        else
        {
            Vec3 on;
            if (!onPlane(_lever.at, axis, camera.eye, ray, on) || length(on - _lever.at) > _lever.pixel * 2e4)
                return;
            by = on - _hold;
        }
        if (whole)
        {
            // Onto the grid along the scene's axes, and by whole steps along
            // a model's own.
            Vec3 stepped;
            for (int k = 0; k < 3; ++k)
            {
                if (_grip.kind == Grip::Kind::Axis ? k != _grip.axis : k == _grip.axis)
                    continue;
                const Vec3& way = _lever.axes[k];
                const double from = ownAxes ? 0.0 : dot(_lever.at, way);
                stepped = stepped + way * (toStep(from + dot(by, way)) - from);
            }
            by = stepped;
        }
        if (toEdges)
        {
            std::vector<Vec3> ways;
            for (int k = 0; k < 3; ++k)
                if (_grip.kind == Grip::Kind::Axis ? k == _grip.axis : k != _grip.axis)
                    ways.push_back(_lever.axes[k]);
            by = ontoEdges(by, ways);
        }
        for (Placement& each : to)
            each.at = each.at + by;
        const Vec3 now = _lever.at + by;
        _saying = QString("%1, %2, %3").arg(now.x, 0, 'f', 2).arg(now.y, 0, 'f', 2).arg(now.z, 0, 'f', 2);
        break;
    }
    case Grip::Kind::Ring:
    {
        const Vec3 away = normalized(_lever.at - camera.eye);
        const double facing = dot(away, axis);
        Vec3 on;
        if (std::fabs(facing) > 0.25 && onPlane(_lever.at, axis, camera.eye, ray, on))
        {
            const Vec3 a = _hold - _lever.at;
            const Vec3 b = on - _lever.at;
            // Bit by bit, so that it can go round more than once.
            _turnedBy += std::atan2(dot(axis, cross(a, b)), dot(a, b)) * 180.0 / 3.14159265358979;
            _hold = on;
        }
        else
        {
            // Seen from its edge it is pulled along like a wheel.
            const CameraAxes axes = cameraAxes(camera);
            const Vec3 way = normalized(cross(axis, away));
            const QPointF by = at - _heldAt;
            _turnedBy += (by.x() * dot(way, axes.right) + by.y() * dot(way, axes.down)) * -0.6;
            _heldAt = at;
            onPlane(_lever.at, axis, camera.eye, ray, _hold);
        }
        const double by = whole ? std::round(_turnedBy / 15.0) * 15.0 : _turnedBy;
        for (Placement& each : to)
            each = rotated(each, _lever.at, axis, by);
        _saying = QString("%1%2").arg(by, 0, 'f', 1).arg(QChar(0xb0));
        break;
    }
    case Grip::Kind::Stretch:
    {
        double along = 0.0;
        if (!alongAxis(_lever.at, axis, camera.eye, ray, along) || !(_along > 0.0))
            return;
        double factor = std::clamp(along / _along, 0.01, 1000.0);
        // How long it is along that axis, for whole steps of it.
        const Model& model = *_scene->model;
        const Item& item = model.items[_picked.front()];
        double low = 1e30;
        double high = -1e30;
        for (uint32_t i = item.firstPosition; i < item.firstPosition + item.positionCount; ++i)
        {
            const Vec3& p = model.atRest()[i];
            const double on = _grip.axis == 0 ? p.x : _grip.axis == 1 ? p.y : p.z;
            low = std::min(low, on);
            high = std::max(high, on);
        }
        Placement& each = to.front();
        double& stretch = _grip.axis == 0 ? each.stretch.x : _grip.axis == 1 ? each.stretch.y : each.stretch.z;
        const double size = (high - low) * each.scale * stretch;
        if (whole && size > 1e-9 && step > 0.0)
            factor = std::max(toStep(size * factor), step) / size;
        stretch *= factor;
        _saying = size > 1e-9 ? QString::number(size * factor, 'f', 2) : QString("%1%").arg(factor * 100.0, 0, 'f', 0);
        // The handle stays, though an origin elsewhere would take it along.
        const Vec3 was = _lever.at - _stood.front().at;
        each.at = _stood.front().at - axis * (dot(was, axis) * (factor - 1.0));
        break;
    }
    case Grip::Kind::Whole:
    {
        double factor = std::pow(2.0, std::clamp((at.x() - _heldAt.x() - at.y() + _heldAt.y()) / 100.0, -8.0, 8.0));
        if (whole)
            factor = std::max(std::round(factor * 10.0) / 10.0, 0.1);
        for (Placement& each : to)
            each = resized(each, _lever.at, factor);
        _saying = QString("%1%").arg(factor * 100.0, 0, 'f', 0);
        break;
    }
    case Grip::Kind::None:
        return;
    }
    for (size_t i = 0; i < _picked.size(); ++i)
        _pose[_picked[i]].place = to[i];
}

/// Says where the models picked are now, if that is not where they stood.
void Paint3DCanvas::hand(const std::vector<Placement>& before)
{
    fla::scene3d::Placements to;
    for (size_t i = 0; i < _picked.size() && i < before.size(); ++i)
        if (_pose[_picked[i]].place != before[i])
            to.emplace_back(_picked[i], _pose[_picked[i]].place);
    if (!to.empty() && placed)
        placed(to);
    tell();
}

void Paint3DCanvas::nudge(double x, double y, double z)
{
    if (!_scene || _picked.empty() || _drag != Drag::None)
        return;
    std::vector<Placement> before;
    for (const size_t item : _picked)
    {
        before.push_back(_pose[item].place);
        _pose[item].place.at = _pose[item].place.at + Vec3{x, y, z} * step;
    }
    hand(before);
}

bool Paint3DCanvas::drop()
{
    if (!_scene || _drag != Drag::None)
        return false;
    _scene->model->pose(_pose);
    std::vector<Placement> before;
    bool any = false;
    for (const size_t item : _picked)
    {
        before.push_back(_pose[item].place);
        const Bounds box = _scene->model->bounds(_scene->model->items[item]);
        // From its top, as it may have sunk in.
        const Hit hit = under({(box.low.x + box.high.x) * 0.5, box.high.y, (box.low.z + box.high.z) * 0.5}, {0.0, -1.0, 0.0}, 0.0);
        if (!hit.found)
            continue;
        _pose[item].place.at.y += box.high.y - hit.distance - box.low.y;
        any = true;
    }
    hand(before);
    return any;
}

void Paint3DCanvas::frame(const QPointF& at, bool add)
{
    const QRectF area = QRectF(_heldAt, at).normalized();
    std::vector<size_t> found = add ? _picked : std::vector<size_t>();
    if (area.width() > 3.0 || area.height() > 3.0)
    {
        for (size_t i = 0; i < _pose.size(); ++i)
        {
            if (!_pose[i].place.shown || isLocked(i) || !present(_scene->model->items[i]) || std::find(found.begin(), found.end(), i) != found.end())
                continue;
            const Bounds box = _scene->model->bounds(_scene->model->items[i]);
            QPointF middle;
            if (onScreen(mix(box.low, box.high, 0.5), middle) && area.contains(middle))
                found.push_back(i);
        }
    }
    setPicked(std::move(found));
}

namespace {

/// Which way a surface leans about \a on, by where it is around there.
Vec3 slopeAt(const Vec3& on, double radius, const std::function<bool(const Vec3& above, Vec3& at)>& ground)
{
    Vec3 sum;
    std::vector<Vec3> round;
    for (int i = 0; i < 6; ++i)
    {
        const double angle = i * 6.283185307 / 6.0;
        Vec3 at;
        // Not over an edge, where the ground is somewhere else altogether.
        if (ground(on + Vec3{std::cos(angle) * radius, radius * 2.0, -std::sin(angle) * radius}, at) && std::fabs(at.y - on.y) < radius * 2.0)
            round.push_back(at - on);
        else
            round.push_back({0.0, -1e30, 0.0});
    }
    for (size_t i = 0; i < round.size(); ++i)
    {
        const Vec3& a = round[i];
        const Vec3& b = round[(i + 1) % round.size()];
        if (a.y > -1e29 && b.y > -1e29)
            sum = sum + cross(a, b);
    }
    return length(sum) > 1e-12 ? normalized(sum) : Vec3{0.0, 1.0, 0.0};
}

} // namespace

void Paint3DCanvas::gatherEdges()
{
    _snapped = false;
    _ownCorners.clear();
    _corners.clear();
    _edges.clear();
    const Model& model = *_scene->model;
    if (_edgesOf != _scene->model)
    {
        _edgesOf = _scene->model;
        _edgesIn.clear();
        _edgesIn.resize(model.items.size());
    }
    // More than these are a surface to the eye and not corners.
    constexpr size_t kMost = 400;
    for (size_t i = 0; i < model.items.size() && i < _pose.size(); ++i)
    {
        const Item& item = model.items[i];
        const bool own = isPicked(i);
        if (!present(item) || !_pose[i].place.shown || (own && _ownCorners.size() > kMost))
            continue;
        if (!_edgesIn[i])
            _edgesIn[i] = std::make_unique<ModelEdges>(edgesOf(model, item));
        const ModelEdges& edges = *_edgesIn[i];
        std::vector<Vec3>& to = own ? _ownCorners : _corners;
        if (!edges.corners.empty() && edges.corners.size() <= kMost)
            for (const uint32_t corner : edges.corners)
                to.push_back(model.positions[corner]);
        else if (own)
        {
            // Round or very fine: by its foot and the box around it.
            const Bounds box = model.bounds(item);
            to.push_back(footOfPicked());
            for (int k = 0; k < 8; ++k)
                to.push_back({k & 1 ? box.high.x : box.low.x, k & 2 ? box.high.y : box.low.y, k & 4 ? box.high.z : box.low.z});
        }
        if (!own && edges.corners.size() <= kMost)
            for (const ModelEdges::Edge& edge : edges.edges)
                if (edge.hard)
                    _edges.emplace_back(model.positions[edge.a], model.positions[edge.b]);
    }
}

Vec3 Paint3DCanvas::ontoEdges(const Vec3& by, const std::vector<Vec3>& ways)
{
    _snapped = false;
    const Camera camera = view();
    const Vec3 ahead = cameraAxes(camera).forward;
    const double unit = std::tan(camera.fov * 3.14159265358979 / 360.0) / (std::max(height(), 1) * 0.5);
    // Only as far as it is free to go.
    const auto along = [&](const Vec3& d) {
        if (ways.empty())
            return d;
        Vec3 out;
        for (const Vec3& way : ways)
            out = out + way * dot(d, way);
        return out;
    };
    Vec3 best;
    double nearest = 1e30;
    const auto offer = [&](const Vec3& from, const Vec3& to, double worth) {
        const double depth = dot(to - camera.eye, ahead);
        if (depth < camera.nearest)
            return;
        const Vec3 step = along(to - from);
        const double pixels = length(step) / (depth * unit);
        // What is close by all in all before what is only level with it.
        const double off = pixels + length(to - from - step) / (depth * unit) * 0.02 + worth;
        if (pixels > 12.0 || off >= nearest)
            return;
        nearest = off;
        best = step;
        _snapped = true;
        _snappedAt = to;
    };
    for (const Vec3& own : _ownCorners)
    {
        const Vec3 at = own + by;
        for (const Vec3& corner : _corners)
            offer(at, corner, 0.0);
        if (!ways.empty())
            continue;
        // A corner a little farther off wins over an edge.
        for (const auto& [a, b] : _edges)
        {
            const Vec3 d = b - a;
            const double t = std::clamp(dot(at - a, d) / std::max(dot(d, d), 1e-30), 0.0, 1.0);
            offer(at, a + d * t, 6.0);
        }
    }
    return _snapped ? by + best : by;
}

void Paint3DCanvas::drawSnap(QPainter& painter) const
{
    QPointF at;
    if (!_snapped || (_drag != Drag::Place && _drag != Drag::Handle) || !onScreen(_snappedAt, at))
        return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(Qt::NoBrush);
    for (const QPen& pen : {QPen(QColor(255, 255, 255, 220), 4.0), QPen(QColor(210, 40, 160), 2.0)})
    {
        painter.setPen(pen);
        painter.drawRect(QRectF(at - QPointF(6.0, 6.0), QSizeF(12.0, 12.0)));
    }
    painter.restore();
}

void Paint3DCanvas::stampAt(const QPointF& at)
{
    if (area <= 0.0)
    {
        stampOne(at);
        return;
    }
    // As many as fit: no more once a good few tries in a row found no room.
    int missed = 0;
    for (int tries = 0; tries < 80 && missed < 16; ++tries)
    {
        const double angle = std::uniform_real_distribution<double>(0.0, 6.283185307)(_chance);
        const double out = area * 0.5 * std::sqrt(std::uniform_real_distribution<double>(0.0, 1.0)(_chance));
        missed = stampOne(at + QPointF(std::cos(angle), std::sin(angle)) * out) ? 0 : missed + 1;
    }
}

bool Paint3DCanvas::stampOne(const QPointF& at)
{
    if (_picked.empty())
        return false;
    const Camera camera = view();
    const Vec3 ray = rayAt(at);
    const Hit hit = under(camera.eye, ray, camera.nearest);
    if (!hit.found)
        return false;
    Vec3 on = camera.eye + ray * hit.distance;
    if (snap)
    {
        const Vec3 above{toStep(on.x), on.y + step * 2.0, toStep(on.z)};
        const Hit there = under(above, {0.0, -1.0, 0.0}, 0.0);
        if (!there.found)
            return false;
        on = {above.x, above.y - there.distance, above.z};
    }
    // Any of those picked, for a wood of several kinds.
    const size_t item = _picked[std::uniform_int_distribution<size_t>(0, _picked.size() - 1)(_chance)];
    const Bounds box = _scene->model->bounds(_scene->model->items[item]);
    Stamp made;
    made.at = on;
    made.copy.of = item;
    if (vary)
    {
        made.copy.turn = std::uniform_real_distribution<double>(-180.0, 180.0)(_chance);
        made.copy.scale = std::uniform_real_distribution<double>(0.75, 1.3)(_chance);
    }
    made.radius = std::max({box.high.x - box.low.x, box.high.z - box.low.z}) * 0.5 * made.copy.scale;
    for (const Stamp& other : _stamps)
        if (std::hypot(on.x - other.at.x, on.z - other.at.z) < (made.radius + other.radius) * spacing + 1e-6)
            return false;
    // Nor into one that stands there already.
    for (size_t i = 0; i < _pose.size(); ++i)
    {
        if (!_pose[i].place.shown || !present(_scene->model->items[i]) || !isLikePicked(i))
            continue;
        const Bounds there = _scene->model->bounds(_scene->model->items[i]);
        const double radius = std::max(there.high.x - there.low.x, there.high.z - there.low.z) * 0.5;
        if (std::hypot(on.x - (there.low.x + there.high.x) * 0.5, on.z - (there.low.z + there.high.z) * 0.5) < (made.radius + radius) * spacing)
            return false;
    }
    if (lean)
        made.copy.up = slopeAt(on, std::max(made.radius * 0.5, 1e-6), [&](const Vec3& above, Vec3& found) {
            const Hit there = under(above, {0.0, -1.0, 0.0}, 0.0);
            found = above - Vec3{0.0, there.distance, 0.0};
            return there.found;
        });
    made.copy.by = on - painted3d::placed(_pose[item].place).map(fla::scene3d::footOf(*_scene->model, item));
    _stamps.push_back(made);
    _saying = _stamps.size() == 1 ? QString("1 copy") : QString("%1 copies").arg(_stamps.size());
    return true;
}

void Paint3DCanvas::showBare(bool on)
{
    end();
    _bare.reset();
    if (on && _scene && findBare)
    {
        std::vector<SurfaceStroke> marks = findBare();
        // Which moved the model about.
        _scene->model->pose(_pose);
        _bare = std::make_shared<fla::scene3d::Scene>(std::string(), _scene->model, std::move(marks));
    }
    tell();
}

void Paint3DCanvas::focusOnPicked()
{
    if (!_scene || _picked.empty())
        return;
    const Bounds box = boundsOf(_picked);
    _orbit.target = mix(box.low, box.high, 0.5);
    _orbit.distance = length(box.high - box.low) * 1.6 + 0.2;
    update();
}

void Paint3DCanvas::drawPicked(QPainter& painter) const
{
    if (_picked.empty())
        return;
    _scene->model->pose(_pose);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const Model& model = *_scene->model;
    for (const size_t item : _picked)
    {
        const Item& one = model.items[item];
        // Its own box, turned as it is; around all of it when it plays.
        const bool plays = one.rig && _pose[item].place.clip >= 0;
        Bounds box;
        for (uint32_t i = one.firstPosition; i < one.firstPosition + one.positionCount; ++i)
            box.add(plays ? model.positions[i] : model.atRest()[i]);
        const Matrix to = plays ? Matrix() : painted3d::placed(_pose[item].place);
        Vec3 corners[8];
        for (int i = 0; i < 8; ++i)
            corners[i] = to.map({i & 1 ? box.high.x : box.low.x, i & 2 ? box.high.y : box.low.y, i & 4 ? box.high.z : box.low.z});
        const bool leads = item == _picked.back();
        for (const QPen& pen : {QPen(QColor(255, 255, 255, 130), 3.0), QPen(leads ? QColor(245, 130, 30) : QColor(40, 110, 220), 1.4)})
        {
            painter.setPen(pen);
            for (int i = 0; i < 8; ++i)
                for (const int side : {1, 2, 4})
                    if (!(i & side))
                        line(painter, corners[i], corners[i | side]);
        }
    }
    painter.restore();
}

void Paint3DCanvas::drawGrid(QPainter& painter) const
{
    if (!snap || !(step > 0.0) || _picked.empty())
        return;
    const Vec3 foot = footOfPicked();
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    constexpr int kLines = 10;
    const double x = toStep(foot.x);
    const double z = toStep(foot.z);
    for (int i = -kLines; i <= kLines; ++i)
    {
        painter.setPen(QPen(QColor(40, 60, 100, i % 5 ? 60 : 120), 1.0));
        line(painter, {x + i * step, foot.y, z - kLines * step}, {x + i * step, foot.y, z + kLines * step});
        line(painter, {x - kLines * step, foot.y, z + i * step}, {x + kLines * step, foot.y, z + i * step});
    }
    painter.restore();
}

void Paint3DCanvas::drawLever(QPainter& painter) const
{
    Lever is;
    if (_drag != Drag::Frame && _drag != Drag::Stamp && _drag != Drag::Knot && lever(is))
    {
        QPointF middle;
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing);
        static const QColor colors[3] = {QColor(222, 60, 55), QColor(70, 165, 60), QColor(50, 110, 225)};
        const Grip lit = _drag == Drag::Handle ? _grip : _hot;
        const auto pen = [&](const Grip& grip, double width) {
            return QPen(grip == lit ? QColor(255, 190, 40) : colors[grip.axis], grip == lit ? width + 1.5 : width, Qt::SolidLine, Qt::RoundCap);
        };
        const Vec3 away = normalized(is.at - view().eye);
        const bool shows = onScreen(is.at, middle);
        for (int k = 0; k < 3 && shows; ++k)
        {
            if (handles == Handles::Turn)
            {
                painter.setPen(pen({Grip::Kind::Ring, k}, 2.2));
                for (int i = 0; i < kRing; ++i)
                {
                    const double angle = i * 6.283185307 / kRing;
                    const Vec3 a = onRing(is.at, is.axes, k, is.reach, angle);
                    // The far half only just.
                    painter.setOpacity(dot(a - is.at, away) > is.reach * 0.05 ? 0.3 : 1.0);
                    line(painter, a, onRing(is.at, is.axes, k, is.reach, angle + 6.283185307 / kRing));
                }
                painter.setOpacity(1.0);
                continue;
            }
            if (handles == Handles::Size && _picked.size() > 1)
                continue;
            const Grip grip{handles == Handles::Size ? Grip::Kind::Stretch : Grip::Kind::Axis, k};
            const Vec3 end = is.at + is.axes[k] * is.reach;
            QPointF tip;
            if (std::fabs(dot(away, is.axes[k])) < 0.985 && onScreen(end, tip))
            {
                painter.setPen(pen(grip, 2.6));
                painter.drawLine(middle, tip);
                painter.setPen(Qt::NoPen);
                painter.setBrush(grip == lit ? QColor(255, 190, 40) : colors[k]);
                if (handles == Handles::Size)
                    painter.drawRect(QRectF(tip - QPointF(5.5, 5.5), QSizeF(11.0, 11.0)));
                else
                {
                    const QPointF along = tip - middle;
                    const double size = std::max(std::hypot(along.x(), along.y()), 1e-6);
                    const QPointF ahead = along / size;
                    const QPointF side(-ahead.y(), ahead.x());
                    painter.drawPolygon(QPolygonF({tip + ahead * 11.0, tip + side * 6.0, tip - side * 6.0}));
                }
            }
            if (handles == Handles::Move && std::fabs(dot(away, is.axes[k])) > 0.12)
            {
                const Grip level{Grip::Kind::Level, k};
                const Vec3 u = is.axes[(k + 1) % 3] * is.reach;
                const Vec3 v = is.axes[(k + 2) % 3] * is.reach;
                QPolygonF field;
                for (const auto& [a, b] : {std::pair(0.22, 0.22), std::pair(0.42, 0.22), std::pair(0.42, 0.42), std::pair(0.22, 0.42)})
                {
                    QPointF p;
                    if (onScreen(is.at + u * a + v * b, p))
                        field << p;
                }
                QColor fill = level == lit ? QColor(255, 190, 40) : colors[k];
                painter.setPen(QPen(fill, 1.2));
                fill.setAlpha(110);
                painter.setBrush(fill);
                painter.drawPolygon(field);
            }
        }
        if (shows)
        {
            const bool whole = handles == Handles::Size;
            painter.setPen(QPen(QColor(60, 60, 60), 1.2));
            painter.setBrush(whole && lit.kind == Grip::Kind::Whole ? QColor(255, 190, 40) : QColor(250, 250, 250));
            const double r = whole ? 7.0 : 3.5;
            whole ? painter.drawRect(QRectF(middle - QPointF(r, r), QSizeF(r * 2, r * 2))) : painter.drawEllipse(middle, r, r);
        }
        painter.restore();
    }
    if (_saying.isEmpty())
        return;
    const QRectF box = QRectF(painter.fontMetrics().boundingRect(_saying)).adjusted(-7.0, -4.0, 7.0, 4.0);
    const QPointF at = _at + QPointF(20.0, 30.0) - box.topLeft();
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(30, 30, 34, 210));
    painter.drawRoundedRect(box.translated(at), 4.0, 4.0);
    painter.setPen(Qt::white);
    painter.drawText(at, _saying);
}

void Paint3DCanvas::drawStamps(QPainter& painter) const
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(245, 130, 30), 2.0));
    for (const Stamp& stamp : _stamps)
    {
        const Vec3 axes[3] = {{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}};
        for (int i = 0; i < 24; ++i)
            line(painter, onRing(stamp.at, axes, 1, stamp.radius, i * 6.283185307 / 24), onRing(stamp.at, axes, 1, stamp.radius, (i + 1) * 6.283185307 / 24));
        const Bounds box = _scene->model->bounds(_scene->model->items[stamp.copy.of]);
        line(painter, stamp.at, stamp.at + stamp.copy.up * ((box.high.y - box.low.y) * stamp.copy.scale));
    }
    if (_over && area > 0.0)
        for (const auto& [color, width] : {std::pair(QColor(255, 255, 255, 170), 2.5), std::pair(QColor(30, 30, 30, 220), 1.0)})
        {
            painter.setPen(QPen(color, width));
            painter.drawEllipse(_at, area * 0.5, area * 0.5);
        }
    painter.restore();
}

void Paint3DCanvas::fit()
{
    if (_scene)
        _scene->model->pose(_pose);
    if (_scene)
        _orbit.fit(_scene->model->bounds());
    update();
}

void Paint3DCanvas::end()
{
    const Drag was = _drag;
    _drag = Drag::None;
    if (was == Drag::Paint)
    {
        handOverStroke();
        const size_t before = _scene->painting.strokeStart();
        _scene->painting.finish();
        if (_bare && _bare->model == _scene->model)
        {
            const std::vector<SurfaceStroke>& all = _scene->painting.strokes();
            std::vector<SurfaceStroke> left = _bare->painting.strokes();
            BareSpots::cover(*_scene->model, {all.begin() + static_cast<std::ptrdiff_t>(before), all.end()}, left);
            _bare = std::make_shared<fla::scene3d::Scene>(std::string(), _bare->model, std::move(left));
        }
        if (painted && _scene->painting.strokes().size() > before)
            painted("Paint 3D");
        tell();
    }
    else if (was == Drag::Erase)
    {
        // They are out of the picture already, but others show it too.
        _scene->changed(_scene->painting.strokes().size());
        if (_scene->painting.finishErase() && painted)
            painted("Erase 3D");
        tell();
    }
    else if (was == Drag::Hold)
    {
        // A click: this one alone, or with Shift in or out of those picked.
        if (!_adding)
            setPicked({_touched});
        else if (isPicked(_touched) && _picked.size() > 1)
        {
            std::erase(_picked, _touched);
            tell();
        }
    }
    else if (was == Drag::Knot)
    {
        // A click only picks it.
        const bool moved = std::hypot(_at.x() - _heldAt.x(), _at.y() - _heldAt.y()) >= 3.0;
        if (moved && bending)
            bending(_bend, true);
        else if (_reach.kind == Reach::Kind::Knot && goTo)
            goTo(_reach.frame);
        tell();
    }
    else if (was == Drag::Place || was == Drag::Handle)
        hand(_stood);
    else if (was == Drag::Bend)
        letGoOfStrokes();
    else if (was == Drag::Frame && _tool == Tool::Strokes)
        frameStrokes(_at, _adding);
    else if (was == Drag::Frame)
        frame(_at, _adding);
    else if (was == Drag::Stamp && !_stamps.empty())
    {
        std::vector<fla::scene3d::Copy> copies;
        for (const Stamp& stamp : _stamps)
            copies.push_back(stamp.copy);
        _stamps.clear();
        if (stamped)
            stamped(copies);
        tell();
    }
    _saying.clear();
    update();
}

void Paint3DCanvas::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), QColor(238, 235, 227));
    if (!_scene)
        return;
    if (_drag == Drag::Paint)
        handOverStroke();
    PictureOptions how;
    how.guide = !guide ? Guide::None : materials ? Guide::Materials : Guide::Clay;
    how.wire = wire;
    PictureStats stats;
    const Color paper{0.93f, 0.92f, 0.89f};
    QImage image = scene3d_picture::draw(*_scene, _pose, view(), _air, how, &paper, &stats);
    image.setDevicePixelRatio(devicePixelRatioF());
    painter.drawImage(QPointF(0, 0), image);
    for (const uint32_t skin : skins)
    {
        RenderSettings alone = _air;
        alone.drawing = skin;
        alone.alone = true;
        QImage other = scene3d_picture::draw(*_scene, _pose, view(), alone, {});
        other.setDevicePixelRatio(devicePixelRatioF());
        painter.setOpacity(0.3);
        painter.drawImage(QPointF(0, 0), other);
        painter.setOpacity(1.0);
    }
    // Of the model as it was when they were looked for.
    if (_bare && _bare->model != _scene->model)
        _bare.reset();
    if (_bare && !_bare->painting.strokes().empty())
    {
        QImage marks = scene3d_picture::draw(*_bare, _pose, view(), {}, {});
        marks.setDevicePixelRatio(devicePixelRatioF());
        painter.setOpacity(0.75);
        painter.drawImage(QPointF(0, 0), marks);
        painter.setOpacity(1.0);
    }
    if (say && !image.isNull())
        say(QString("Strokes: %1, %2 ms a frame").arg(_scene->painting.strokes().size())
                .arg(stats.prepareMs + stats.drawMs + stats.readMs, 0, 'f', 1));
    if (_tool == Tool::Place)
    {
        drawWays(painter);
        drawGrid(painter);
    }
    if (_tool == Tool::Place || _tool == Tool::Stamp)
        drawPicked(painter);
    if (_tool == Tool::Place)
    {
        drawLever(painter);
        drawSnap(painter);
    }
    if (_tool == Tool::Stamp)
        drawStamps(painter);
    if (_tool == Tool::Strokes)
        drawChosen(painter);
    if (_drag == Drag::Frame)
    {
        painter.setPen(QPen(QColor(40, 110, 220), 1.0));
        painter.setBrush(QColor(40, 110, 220, 40));
        painter.drawRect(QRectF(_heldAt, _at).normalized());
    }
    // What is outside the stage, dimmed: a camera sees as far up and
    // down as the window does.
    const double side = aspect > 0.0 ? (width() - height() * aspect) * 0.5 : 0.0;
    if (side >= 1.0)
        for (const double x : {0.0, width() - side})
            painter.fillRect(QRectF(x, 0.0, side, height()), QColor(238, 235, 227, 150));
    if (_over && _drag != Drag::Turn && _drag != Drag::Pan && _tool != Tool::Place && _tool != Tool::Stamp
        && _tool != Tool::Strokes)
    {
        painter.setRenderHint(QPainter::Antialiasing);
        const double r = _tool == Tool::Paint ? brush.size * 0.5 : 5.0;
        for (const auto& [color, width] : {std::pair(QColor(255, 255, 255, 170), 2.5), std::pair(QColor(30, 30, 30, 220), 1.0)})
        {
            painter.setPen(QPen(color, width));
            painter.drawEllipse(_at, r, r);
        }
    }
}

void Paint3DCanvas::mousePressEvent(QMouseEvent* event)
{
    press(event->position(), event->button(), event->modifiers(), -1.0, event);
}

void Paint3DCanvas::mouseMoveEvent(QMouseEvent* event)
{
    move(event->position(), -1.0, event);
}

void Paint3DCanvas::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == _button)
        end();
}

void Paint3DCanvas::tabletEvent(QTabletEvent* event)
{
    // Taken, so that no mouse events are made of them.
    event->accept();
    if (event->type() == QEvent::TabletPress)
    {
        _eraserEnd = event->pointerType() == QPointingDevice::PointerType::Eraser;
        press(event->position(), event->button(), event->modifiers(), event->pressure(), event);
    }
    else if (event->type() == QEvent::TabletMove)
        move(event->position(), event->pressure(), event);
    else if (event->type() == QEvent::TabletRelease && event->button() == _button)
    {
        end();
        _eraserEnd = false;
    }
}

void Paint3DCanvas::wheelEvent(QWheelEvent* event)
{
    // The view a stroke is painted from holds still until it is done.
    if (_drag != Drag::None || !_scene)
        return;
    _scene->model->pose(_pose);
    if (event->modifiers() & Qt::ControlModifier)
        _orbit.travel(event->angleDelta().y() / 120.0 * 0.15 * _orbit.pace(*_scene->model), 0.0);
    else
        _orbit.zoom(std::pow(0.999, event->angleDelta().y()));
    update();
}

void Paint3DCanvas::leaveEvent(QEvent*)
{
    _over = false;
    update();
}

void Paint3DCanvas::focusOutEvent(QFocusEvent* event)
{
    end();
    QWidget::focusOutEvent(event);
}

Camera Paint3DCanvas::view() const
{
    const double ratio = devicePixelRatioF();
    return _orbit.camera(static_cast<int>(std::lround(width() * ratio)), static_cast<int>(std::lround(height() * ratio)));
}

fla::BrushSample Paint3DCanvas::sample(const QPointF& at, double pressure, const QPointerEvent* event) const
{
    fla::BrushSample made;
    made.x = at.x() * devicePixelRatioF();
    made.y = at.y() * devicePixelRatioF();
    // A mouse presses the same all along.
    made.pressure = pressure < 0.0 ? 1.0 : pressure;
    made.time = static_cast<double>(event->timestamp());
    return made;
}

void Paint3DCanvas::press(const QPointF& at, Qt::MouseButton button, Qt::KeyboardModifiers held, double pressure, const QPointerEvent* event)
{
    _at = at;
    _over = true;
    if (!_scene || _drag != Drag::None)
        return;
    _button = button;
    _scene->model->pose(_pose);
    _scene->painting.seen = _air;
    brush.drawing = onAllDrawings ? 0 : _air.drawing;
    const QPointF p = at * devicePixelRatioF();
    if (button == Qt::MiddleButton || (button == Qt::RightButton && held & Qt::ShiftModifier)
        || (button == Qt::LeftButton && held & Qt::AltModifier && held & Qt::ShiftModifier))
        _drag = Drag::Pan;
    else if (button == Qt::RightButton || (button == Qt::LeftButton && held & Qt::AltModifier))
        _drag = Drag::Turn;
    else if (button != Qt::LeftButton)
        return;
    else if (_tool == Tool::Place && !_eraserEnd)
        pickUp(at, held);
    else if (_tool == Tool::Stamp && !_eraserEnd)
    {
        _stamps.clear();
        _drag = Drag::Stamp;
        stampAt(at);
    }
    else if (held & Qt::ControlModifier)
    {
        if (_scene->painting.colorAt(view(), p.x(), p.y(), brush.color) && changed)
            changed();
    }
    else if (spinning())
        return;
    else if (_tool == Tool::Strokes && !_eraserEnd)
        pickStroke(at, held);
    else if (_tool == Tool::Erase || _eraserEnd)
    {
        _drag = Drag::Erase;
        _scene->painting.beginErase();
        _rubbedAt = at;
        rub(at);
    }
    else
    {
        HandBrush scaled = brush;
        scaled.size *= devicePixelRatioF();
        // Off the model, the stroke begins where the pointer comes to it.
        _drag = _scene->painting.begin(view(), scaled, sample(at, pressure, event)) ? Drag::Paint : Drag::Reach;
    }
    update();
}

void Paint3DCanvas::move(const QPointF& at, double pressure, const QPointerEvent* event)
{
    const QPointF by = at - _at;
    _at = at;
    _over = true;
    if (_scene && _drag != Drag::None)
        _scene->model->pose(_pose);
    switch (_drag)
    {
    case Drag::Reach:
    {
        HandBrush scaled = brush;
        scaled.size *= devicePixelRatioF();
        if (_scene->painting.begin(view(), scaled, sample(at, pressure, event)))
            _drag = Drag::Paint;
        break;
    }
    case Drag::Paint:
        _scene->painting.extend(sample(at, pressure, event));
        break;
    case Drag::Erase:
    {
        // Every few pixels along the way, or a quick rub would skip some.
        const QPointF way = at - _rubbedAt;
        const double length = std::hypot(way.x(), way.y());
        const int steps = std::min(static_cast<int>(length / 5.0), 12);
        const QPointF from = _rubbedAt;
        for (int i = 1; i <= steps; ++i)
            rub(from + way * (static_cast<double>(i) / steps));
        if (steps > 0)
            _rubbedAt = at;
        break;
    }
    case Drag::Turn:
        _orbit.rotate(-by.x() * 0.4, by.y() * 0.4);
        break;
    case Drag::Pan:
        _orbit.pan(by.x(), by.y(), height());
        break;
    case Drag::Hold:
        // A hand is never quite still in a click.
        if (std::hypot(at.x() - _heldAt.x(), at.y() - _heldAt.y()) < 4.0)
            break;
        _drag = Drag::Place;
        [[fallthrough]];
    case Drag::Place:
        carry(at, event->modifiers());
        break;
    case Drag::Handle:
        pull(at, event->modifiers());
        break;
    case Drag::Bend:
        bendStrokes(at, event->modifiers());
        break;
    case Drag::Knot:
        bend(at, event->modifiers(), false);
        break;
    case Drag::Stamp:
        stampAt(at);
        break;
    case Drag::Frame:
        break;
    case Drag::None:
        if (_tool == Tool::Place && _scene)
            _hot = gripAt(at);
        break;
    }
    update();
}

void Paint3DCanvas::rub(const QPointF& at)
{
    const QPointF p = at * devicePixelRatioF();
    const int found = _scene->painting.erase(view(), p.x(), p.y());
    if (found >= 0)
        scene3d_picture::painter(*_scene).hide(static_cast<size_t>(found), true);
}

void Paint3DCanvas::tell()
{
    if (changed)
        changed();
    update();
}
