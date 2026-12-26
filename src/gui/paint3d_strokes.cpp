// The strokes of a 3D scene after they are painted: picked, bent, moved,
// recolored, thickened and taken away.

#include "paint3d_canvas.h"

#include "scene3d_picture.h"

#include "../paint3d/fill.h"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>

using namespace painted3d;

namespace {

QPainterPath pathOf(const std::vector<fla::Point>& points, double ratio)
{
    QPainterPath path;
    for (size_t i = 0; i < points.size(); ++i)
    {
        const QPointF at(points[i].x / ratio, points[i].y / ratio);
        i ? path.lineTo(at) : path.moveTo(at);
    }
    // A dot, which is as good as a short line.
    if (points.size() == 1)
        path.lineTo(path.currentPosition() + QPointF(0.5, 0.0));
    return path;
}

} // namespace

const std::vector<Paint3DCanvas::Chosen>& Paint3DCanvas::chosen()
{
    // An undo may have taken some away.
    std::erase_if(_chosen, [&](const Chosen& one) {
        return !_scene || one.stroke >= _scene->painting.strokes().size() || _scene->painting.strokes()[one.stroke].hidden
            || one.part >= _scene->model->parts.size()
            || (_scene->painting.strokes()[one.stroke].drawing != 0 && _scene->painting.strokes()[one.stroke].drawing != _air.drawing);
    });
    return _chosen;
}

void Paint3DCanvas::chooseNone()
{
    _chosen.clear();
    tell();
}

void Paint3DCanvas::pickStroke(const QPointF& at, Qt::KeyboardModifiers held)
{
    _heldAt = at;
    _adding = held & Qt::ShiftModifier;
    const QPointF p = at * devicePixelRatioF();
    uint32_t part = 0;
    const int found = strokeAt(*_scene->model, _scene->painting.strokes(), view(), p.x(), p.y(), &part, _air);
    if (found < 0 || isLocked(_scene->model->itemOf(part)))
    {
        _drag = Drag::Frame;
        return;
    }
    const size_t stroke = static_cast<size_t>(found);
    const auto is = [&](const Chosen& one) { return one.stroke == stroke; };
    const bool was = std::any_of(chosen().begin(), chosen().end(), is);
    if (!was && !_adding)
        _chosen.clear();
    std::erase_if(_chosen, is);
    // The one taken hold of is the last.
    _chosen.push_back({stroke, part});
    // A click with Shift on one already picked lets go of it.
    _adding = _adding && was;
    _drag = Drag::Bend;
    _bent.clear();
}

/// Pulls the stroke in hand, or with Shift all those picked as they are.
void Paint3DCanvas::bendStrokes(const QPointF& at, Qt::KeyboardModifiers held)
{
    const double ratio = devicePixelRatioF();
    const QPointF by = (at - _heldAt) * ratio;
    if (_bent.empty() && std::hypot(by.x(), by.y()) < 4.0 * ratio)
        return;
    _adding = false;
    const Camera camera = view();
    const std::vector<SurfaceStroke>& strokes = _scene->painting.strokes();
    std::vector<size_t> before;
    for (const auto& [i, stroke] : _bent)
        before.push_back(i);
    _bent.clear();
    if (held & Qt::ShiftModifier)
    {
        for (const Chosen& one : _chosen)
            _bent.emplace_back(one.stroke, pulled(*_scene->model, camera, strokes[one.stroke], one.part, _heldAt.x() * ratio, _heldAt.y() * ratio,
                                               by.x(), by.y(), 0.0));
    }
    else
    {
        const Chosen& one = _chosen.back();
        const std::vector<fla::Point> seen = seenAlong(*_scene->model, camera, strokes[one.stroke], one.part);
        double length = 0.0;
        for (size_t i = 1; i < seen.size(); ++i)
            length += std::hypot(seen[i].x - seen[i - 1].x, seen[i].y - seen[i - 1].y);
        _bent.emplace_back(one.stroke, pulled(*_scene->model, camera, strokes[one.stroke], one.part, _heldAt.x() * ratio, _heldAt.y() * ratio,
                                           by.x(), by.y(), std::max(length * 0.45, 40.0 * ratio)));
    }
    // Out of the picture while they are drawn over it.
    Painter& painter = scene3d_picture::painter(*_scene);
    for (const size_t i : before)
        if (std::none_of(_bent.begin(), _bent.end(), [&](const auto& each) { return each.first == i; }))
            painter.hide(i, false);
    for (const auto& [i, stroke] : _bent)
        if (std::find(before.begin(), before.end(), i) == before.end())
            painter.hide(i, true);
}

void Paint3DCanvas::replaceStrokes(std::vector<std::pair<size_t, SurfaceStroke>> with, const char* what)
{
    if (with.empty())
        return;
    _scene->changed(_scene->painting.replace(std::move(with)));
    if (painted)
        painted(what);
    tell();
}

void Paint3DCanvas::letGoOfStrokes()
{
    if (!_bent.empty())
    {
        Painter& painter = scene3d_picture::painter(*_scene);
        for (const auto& [i, stroke] : _bent)
            painter.hide(i, false);
        replaceStrokes(std::move(_bent), "Reshape 3D Stroke");
        _bent.clear();
        return;
    }
    if (_adding && !_chosen.empty())
        _chosen.pop_back();
    tell();
}

/// Those most of which is in a frame and in view.
void Paint3DCanvas::frameStrokes(const QPointF& at, bool add)
{
    if (!add)
        _chosen.clear();
    const QRectF frame = QRectF(_heldAt, at).normalized();
    if (frame.width() < 3.0 && frame.height() < 3.0)
    {
        tell();
        return;
    }
    const Model& model = *_scene->model;
    const Camera camera = view();
    const double ratio = devicePixelRatioF();
    const QRectF within(frame.topLeft() * ratio, frame.size() * ratio);
    const std::vector<float> depths = depthBuffer(model, camera);
    const CameraAxes axes = cameraAxes(camera);
    const std::vector<SurfaceStroke>& strokes = _scene->painting.strokes();
    const auto look = [&](size_t i, uint32_t part) {
        const std::vector<fla::Point> seen = seenAlong(model, camera, strokes[i], part);
        if (seen.empty())
            return;
        const size_t in = static_cast<size_t>(std::count_if(seen.begin(), seen.end(), [&](const fla::Point& p) { return within.contains(p.x, p.y); }));
        if (in * 2 <= seen.size())
            return;
        std::vector<SurfaceDab> dabs = strokes[i].dabs;
        if (part != strokes[i].part)
            dabsOnCopy(model, strokes[i], part, dabs);
        size_t open = 0;
        for (const SurfaceDab& dab : dabs)
        {
            const Vec3 at3 = model.at(dab);
            QPointF p;
            if (!onScreen(at3, p) || !rect().contains(p.toPoint()))
                continue;
            const size_t x = static_cast<size_t>(std::clamp(p.x() * ratio, 0.0, camera.width - 1.0));
            const size_t y = static_cast<size_t>(std::clamp(p.y() * ratio, 0.0, camera.height - 1.0));
            const float stored = depths[y * camera.width + x];
            const double depth = dot(at3 - camera.eye, axes.forward);
            open += stored <= 0.0f || depth < 1.0 / stored * 1.01 + dab.width;
        }
        if (open * 2 <= dabs.size())
            return;
        if (std::none_of(_chosen.begin(), _chosen.end(), [&](const Chosen& one) { return one.stroke == i; }))
            _chosen.push_back({i, part});
    };
    for (size_t i = 0; i < strokes.size(); ++i)
    {
        if (strokes[i].hidden || (strokes[i].drawing != 0 && strokes[i].drawing != _air.drawing) || isLocked(model.itemOf(strokes[i].part)))
            continue;
        look(i, strokes[i].part);
        for (const uint32_t copy : model.copies(strokes[i].part))
            look(i, copy);
    }
    tell();
}

void Paint3DCanvas::recolorChosen()
{
    std::vector<std::pair<size_t, SurfaceStroke>> with;
    for (const Chosen& one : chosen())
    {
        with.emplace_back(one.stroke, _scene->painting.strokes()[one.stroke]);
        with.back().second.color = brush.color;
        with.back().second.opacity = brush.opacity;
    }
    replaceStrokes(std::move(with), "Recolor 3D Strokes");
}

void Paint3DCanvas::thickenChosen(double by)
{
    std::vector<std::pair<size_t, SurfaceStroke>> with;
    for (const Chosen& one : chosen())
    {
        with.emplace_back(one.stroke, _scene->painting.strokes()[one.stroke]);
        for (SurfaceDab& dab : with.back().second.dabs.own())
        {
            dab.width *= static_cast<float>(by);
            dab.height *= static_cast<float>(by);
        }
    }
    replaceStrokes(std::move(with), "Resize 3D Strokes");
}

void Paint3DCanvas::lightChosen(SurfaceStroke::Light light)
{
    std::vector<std::pair<size_t, SurfaceStroke>> with;
    for (const Chosen& one : chosen())
    {
        with.emplace_back(one.stroke, _scene->painting.strokes()[one.stroke]);
        with.back().second.light = light;
    }
    replaceStrokes(std::move(with), "Light of 3D Strokes");
}

size_t Paint3DCanvas::fillLikeChosen()
{
    // Those on each object, the paint of a copy being on what it is one of.
    std::map<uint32_t, std::vector<SurfaceStroke>> examples;
    for (const Chosen& one : chosen())
    {
        const SurfaceStroke& stroke = _scene->painting.strokes()[one.stroke];
        examples[stroke.part].push_back(stroke);
    }
    std::vector<SurfaceStroke> made;
    for (const auto& [part, like] : examples)
    {
        FillOptions options;
        options.seed = _chance();
        options.modelColor = brush.modelColor;
        std::vector<SurfaceStroke> more = filledLike(*_scene->model, like, part, options);
        std::move(more.begin(), more.end(), std::back_inserter(made));
    }
    const size_t many = made.size();
    if (many == 0)
        return 0;
    _scene->changed(_scene->painting.add(std::move(made)));
    if (painted)
        painted("Fill with 3D Strokes");
    tell();
    return many;
}

void Paint3DCanvas::eraseChosen()
{
    std::vector<size_t> which;
    for (const Chosen& one : chosen())
        which.push_back(one.stroke);
    if (which.empty())
        return;
    _chosen.clear();
    _scene->changed(_scene->painting.eraseAll(std::move(which)));
    if (painted)
        painted("Delete 3D Strokes");
    tell();
}

void Paint3DCanvas::drawChosen(QPainter& painter)
{
    const Camera camera = view();
    const double ratio = devicePixelRatioF();
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    if (!_bent.empty())
    {
        // Those in hand, over all the rest.
        std::vector<SurfaceStroke> strokes;
        for (const auto& [i, stroke] : _bent)
            strokes.push_back(stroke);
        RenderSettings air = _air;
        air.occlusion = false;
        painter.scale(1.0 / ratio, 1.0 / ratio);
        for (const PaintedShape& shape : painted3d::render(*_scene->model, strokes, camera, air))
        {
            QPainterPath path;
            path.setFillRule(Qt::WindingFill);
            uint32_t from = 0;
            for (const uint32_t end : shape.ends)
            {
                for (uint32_t k = from; k < end; ++k)
                    k == from ? path.moveTo(shape.points[k * 2], shape.points[k * 2 + 1]) : path.lineTo(shape.points[k * 2], shape.points[k * 2 + 1]);
                path.closeSubpath();
                from = end;
            }
            painter.fillPath(path, QColor::fromRgbF(shape.color.r, shape.color.g, shape.color.b, shape.opacity));
        }
        painter.scale(ratio, ratio);
    }
    painter.setBrush(Qt::NoBrush);
    for (const Chosen& one : chosen())
    {
        const auto bent = std::find_if(_bent.begin(), _bent.end(), [&](const auto& each) { return each.first == one.stroke; });
        const SurfaceStroke& stroke = bent != _bent.end() ? bent->second : _scene->painting.strokes()[one.stroke];
        const QPainterPath path = pathOf(seenAlong(*_scene->model, camera, stroke, one.part), ratio);
        for (const QPen& pen : {QPen(QColor(255, 255, 255, 210), 4.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin),
                 QPen(&one == &_chosen.back() ? QColor(245, 130, 30) : QColor(40, 110, 220), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)})
        {
            painter.setPen(pen);
            painter.drawPath(path);
        }
    }
    painter.restore();
}
