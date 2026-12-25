#include "paint3d_canvas.h"

#include "scene3d_picture.h"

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
    _air = air;
    update();
}

void Paint3DCanvas::setPose(const Pose& pose)
{
    // The one being moved is where the hand has it.
    if (_drag != Drag::None || pose == _pose)
        return;
    _pose = pose;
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
    const Camera camera = view();
    const CameraAxes axes = cameraAxes(camera);
    const double focal = camera.height * 0.5 / std::tan(camera.fov * 3.14159265358979 / 360.0);
    const auto seen = [&](const Vec3& p, QPointF& at) {
        const Vec3 d = p - camera.eye;
        const double depth = dot(d, axes.forward);
        if (depth < camera.nearest)
            return false;
        at = QPointF(camera.width * 0.5 + dot(d, axes.right) * focal / depth, camera.height * 0.5 + dot(d, axes.down) * focal / depth)
            / devicePixelRatioF();
        return true;
    };
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    for (const Way& way : _ways)
    {
        QPainterPath path;
        bool on = false;
        for (const Vec3& p : way.points)
        {
            QPointF at;
            const bool shows = seen(p, at);
            if (shows)
                on ? path.lineTo(at) : path.moveTo(at);
            on = shows;
        }
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(255, 255, 255, 200), 4.0));
        painter.drawPath(path);
        painter.setPen(QPen(QColor(40, 110, 220), 2.0));
        painter.drawPath(path);
        painter.setPen(QPen(Qt::white, 1.5));
        painter.setBrush(QColor(40, 110, 220));
        for (const size_t key : way.keys)
        {
            QPointF at;
            if (key < way.points.size() && seen(way.points[key], at))
                painter.drawEllipse(at, 5.0, 5.0);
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

void Paint3DCanvas::pickUp(const QPointF& at)
{
    const Camera camera = view();
    const Vec3 ray = rayAt(at);
    const Hit hit = _scene->model->raycast(camera.eye, ray, camera.nearest, 1e6, -1, true);
    if (!hit.found)
        return;
    _carried = _scene->model->itemOf(_scene->model->triangles[hit.triangle].part);
    if (_carried >= _pose.size())
        return;
    _stood = _pose[_carried].place;
    _hold = camera.eye + ray * hit.distance;
    _heldAt = at;
    _drag = Drag::Place;
}

void Paint3DCanvas::carry(const QPointF& at, Qt::KeyboardModifiers held)
{
    const Camera camera = view();
    const CameraAxes axes = cameraAxes(camera);
    const double depth = dot(_hold - camera.eye, axes.forward);
    Placement to = _stood;
    if (held & Qt::ControlModifier)
        to.turn = _stood.turn + (at.x() - _heldAt.x()) * 0.5;
    else if (held & Qt::ShiftModifier)
        to.at.y -= (at.y() - _heldAt.y()) * depth * std::tan(camera.fov * 3.14159265358979 / 360.0) / (std::max(height(), 1) * 0.5);
    else
    {
        // Over the level it was taken hold of at. Toward the horizon that
        // runs off for ever, so no farther than a good way beyond.
        const Vec3 ray = rayAt(at);
        const double fall = _hold.y - camera.eye.y;
        const double reach = std::fabs(ray.y) > 1e-9 ? fall / ray.y : -1.0;
        if (!(reach > camera.nearest) || reach > depth * 8.0)
            return;
        const Vec3 by = camera.eye + ray * reach - _hold;
        to.at = {_stood.at.x + by.x, _stood.at.y, _stood.at.z + by.z};
    }
    _pose[_carried].place = to;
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
    else if (was == Drag::Place && placed && _carried < _pose.size() && _pose[_carried].place != _stood)
    {
        placed(_carried, _pose[_carried].place);
        tell();
    }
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
    PictureStats stats;
    const Color paper{0.93f, 0.92f, 0.89f};
    QImage image = scene3d_picture::draw(*_scene, _pose, view(), _air, how, &paper, &stats);
    image.setDevicePixelRatio(devicePixelRatioF());
    painter.drawImage(QPointF(0, 0), image);
    if (say)
        say(QString("Strokes: %1, %2 ms a frame").arg(_scene->painting.strokes().size())
                .arg(stats.prepareMs + stats.drawMs + stats.readMs, 0, 'f', 1));
    if (_tool == Tool::Place)
        drawWays(painter);
    // What is outside the stage, dimmed: a camera sees as far up and
    // down as the window does.
    const double side = aspect > 0.0 ? (width() - height() * aspect) * 0.5 : 0.0;
    if (side >= 1.0)
        for (const double x : {0.0, width() - side})
            painter.fillRect(QRectF(x, 0.0, side, height()), QColor(238, 235, 227, 150));
    if (_over && _drag != Drag::Turn && _drag != Drag::Pan && _tool != Tool::Place)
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
    const QPointF p = at * devicePixelRatioF();
    if (button == Qt::MiddleButton || (button == Qt::RightButton && held & Qt::ShiftModifier)
        || (button == Qt::LeftButton && held & Qt::AltModifier && held & Qt::ShiftModifier))
        _drag = Drag::Pan;
    else if (button == Qt::RightButton || (button == Qt::LeftButton && held & Qt::AltModifier))
        _drag = Drag::Turn;
    else if (button != Qt::LeftButton)
        return;
    else if (_tool == Tool::Place && !_eraserEnd)
        pickUp(at);
    else if (held & Qt::ControlModifier)
    {
        if (_scene->painting.colorAt(view(), p.x(), p.y(), brush.color) && changed)
            changed();
    }
    else if (spinning())
        return;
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
    case Drag::Place:
        carry(at, event->modifiers());
        break;
    case Drag::None:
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
