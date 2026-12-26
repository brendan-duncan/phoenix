#include "camera_tool.h"

#include "phoenix_view.h"

#include "../data/document.h"
#include "../data/fla_document.h"
#include "../data/frame.h"
#include "../data/layer.h"
#include "../data/symbol_instance.h"
#include "../edit/command_stack.h"
#include "../edit/property_command.h"
#include "../edit/timeline_edit.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>

#include <cmath>
#include <algorithm>

namespace {

constexpr double kPi = 3.14159265358979323846;

} // namespace

CameraTool::CameraTool(fla::CommandStack& commands, std::function<fla::Layer*()> camera,
    std::function<fla::Layer*()> scene3D)
    : _commands(commands)
    , _camera(std::move(camera))
    , _scene3D(std::move(scene3D))
{
}

fla::Frame* CameraTool::keyframe(PhoenixView& view, fla::Layer* layer)
{
    if (!layer)
        return nullptr;
    const int at = view.playheadFrame();
    for (fla::Frame* frame : layer->frames)
        if (frame && frame->index == at)
            return frame;
    // A keyframe here, holding what the camera shows here, and the span
    // before it tweening into it.
    _commands.push(fla::CommandPtr(new fla::EditFramesCommand({layer}, "Camera",
        [layer, at](std::vector<fla::Frame*>&) {
            fla::Frame* span = fla::timeline::spanAt(*layer, at);
            fla::timeline::insertKeyframe(*layer, at, false);
            if (span && span->index < at)
                span->tweenType = fla::TweenType::Motion;
        })));
    _madeKey = true;
    for (fla::Frame* frame : layer->frames)
        if (frame && frame->index == at)
            return frame;
    return nullptr;
}

bool CameraTool::mousePress(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    if (event->button() != Qt::LeftButton)
        return false;
    const fla::FLADocument* fla = view.flaDocument();
    const fla::Document* document = fla ? fla->document : nullptr;
    if (!document)
        return true;
    _madeKey = false;
    _moved = false;
    _lastBefore = _commands.topCommand();
    if (fla::Layer* layer = _scene3D ? _scene3D() : nullptr)
    {
        if (layer->isLocked())
            return true;
        _startShot = fla::scene3d::shotAt(*layer, view.playheadFrame());
        const fla::scene3d::ScenePtr scene = fla::scene3d::find(*document, *layer);
        _pace = 1.5 * (scene ? _startShot.orbit().pace(*scene->model) : _startShot.distance);
        _commands.beginMacro("3D Camera");
        _frame = fla::scene3d::cameraKeyframe(_commands, *layer, view.playheadFrame(), _madeKey);
        if (!_frame)
        {
            _commands.endMacro();
            return true;
        }
        _before = _frame->extraAttributes;
        _instance = nullptr;
        _grab = documentPos;
        _dragging = _in3D = true;
        return true;
    }
    if (view.inSymbol())
        return true;
    _commands.beginMacro("Camera");
    fla::Layer* layer = _camera ? _camera() : nullptr;
    const fla::Timeline* scene = document->currentScene();
    if (!layer || !scene)
    {
        _commands.endMacro();
        return true;
    }
    // Where the camera is now, tweened or not, is where the drag starts.
    _start = fla::camera::stateAt(*scene, view.playheadFrame(), document->width, document->height);
    _frame = keyframe(view, layer);
    if (!_frame)
    {
        _commands.endMacro();
        return true;
    }
    _before = _frame->extraAttributes;
    const fla::Layer* keyed = dynamic_cast<const fla::Layer*>(_frame->parent);
    _instance = keyed && fla::camera::isFileCamera(*keyed) ? fla::camera::fileCameraOf(*_frame) : nullptr;
    if (_instance)
    {
        // A keyframe made in a tween holds the color tweened to there.
        if (_madeKey)
            _instance->colorTransform = _start.color;
        _beforeMatrix = _instance->transform;
    }
    key(_start);
    _grab = documentPos;
    _dragging = true;
    return true;
}

bool CameraTool::mouseMove(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    if (!_dragging || !_frame)
        return false;
    const fla::FLADocument* fla = view.flaDocument();
    const fla::Document* document = fla ? fla->document : nullptr;
    if (!document)
        return true;
    const QPointF delta = documentPos - _grab;
    _moved = _moved || !delta.isNull();
    if (_in3D)
    {
        // By the stage's height, so that it feels the same on any stage.
        const double height = std::max(1, document->height);
        fla::scene3d::Shot shot = _startShot;
        const bool ctrl = event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier);
        if (ctrl && event->modifiers() & Qt::ShiftModifier)
            shot = shot.traveled(-delta.y() / height * _pace, delta.x() / height * _pace);
        else if (event->modifiers() & Qt::ShiftModifier)
            shot.distance = std::clamp(shot.distance * std::exp(delta.y() / height * 3.0), 0.05, 5000.0);
        else if (event->modifiers() & Qt::AltModifier)
        {
            painted3d::Orbit orbit = shot.orbit();
            orbit.pan(delta.x(), delta.y(), document->height);
            shot = shot.from(orbit);
        }
        else if (ctrl)
            shot = shot.looking(delta.x() / height * shot.fov, -delta.y() / height * shot.fov);
        else
        {
            shot.turn -= delta.x() / height * 200.0;
            shot.rise = std::clamp(shot.rise + delta.y() / height * 200.0, -89.0, 89.0);
        }
        if (delta.isNull())
            _frame->extraAttributes = _before;
        else
            fla::scene3d::setShot(_frame->extraAttributes, shot);
        view.clearCaches();
        view.update();
        return true;
    }
    fla::camera::State state = _start;
    if (event->modifiers() & Qt::ShiftModifier)
    {
        // Up moves in, down moves out.
        state.zoom = std::clamp(_start.zoom * std::exp(-delta.y() / 200.0), 5.0, 5000.0);
    }
    else if (event->modifiers() & Qt::AltModifier)
    {
        // The picture turns with the hand about the stage's middle, so the
        // camera turns the other way.
        const QPointF middle(document->width / 2.0, document->height / 2.0);
        const QPointF from = _grab - middle;
        const QPointF to = documentPos - middle;
        const double turn = (std::atan2(to.y(), to.x()) - std::atan2(from.y(), from.x())) * 180.0 / kPi;
        state.rotation = _start.rotation - turn;
    }
    else
    {
        // The picture follows the hand: the camera moves the other way, as
        // far in the scene as the hand went on the stage.
        const double r = _start.rotation * kPi / 180.0;
        const double scale = 100.0 / std::max(1.0, _start.zoom);
        state.x = _start.x - (delta.x() * std::cos(r) - delta.y() * std::sin(r)) * scale;
        state.y = _start.y - (delta.x() * std::sin(r) + delta.y() * std::cos(r)) * scale;
    }
    key(state);
    view.clearCaches();
    view.update();
    return true;
}

bool CameraTool::mouseRelease(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos)
{
    if (event->button() != Qt::LeftButton || !_dragging)
        return false;
    mouseMove(view, event, documentPos);
    finish(view, _moved);
    return true;
}

bool CameraTool::keyPress(PhoenixView& view, QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape && _dragging)
    {
        finish(view, false);
        return true;
    }
    return false;
}

void CameraTool::finish(PhoenixView& view, bool keep)
{
    if (!_dragging)
        return;
    _dragging = false;
    const char* name = _in3D ? "3D Camera" : "Camera";
    _in3D = false;
    if (_frame && _instance)
    {
        const fla::Transform after = _instance->transform;
        _instance->transform = _beforeMatrix;
        if (keep)
            _commands.push(fla::CommandPtr(
                new fla::SetPropertyCommand<fla::Transform>(_instance->transform, _beforeMatrix, after, "Camera")));
    }
    else if (_frame)
    {
        const auto after = _frame->extraAttributes;
        _frame->extraAttributes = _before;
        if (keep && after != _before)
            _commands.push(fla::CommandPtr(new fla::SetPropertyCommand<std::vector<std::pair<std::string, std::string>>>(
                _frame->extraAttributes, _before, after, name)));
    }
    _commands.endMacro();
    // A keyframe or camera made for a gesture that was called off goes with it.
    if (!keep && _commands.topCommand() != _lastBefore && _commands.canUndo())
        _commands.discardLast();
    _commands.breakMergeChain();
    _frame = nullptr;
    _instance = nullptr;
    view.clearCaches();
    view.update();
}

void CameraTool::key(const fla::camera::State& state)
{
    if (_instance)
        _instance->transform = fla::camera::fileTransformOf(state);
    else if (_frame)
        fla::camera::set(_frame->extraAttributes, state);
}

void CameraTool::deactivate(PhoenixView& view)
{
    finish(view, false);
}

void CameraTool::paintOverlay(PhoenixView& view, QPainter& painter, double scale)
{
    // What the camera is doing on the frame shown, in the stage's corner.
    const fla::FLADocument* fla = view.flaDocument();
    const fla::Document* document = fla ? fla->document : nullptr;
    const fla::Timeline* scene = document ? document->currentScene() : nullptr;
    const fla::Layer* scene3D = _scene3D ? _scene3D() : nullptr;
    if (!scene || (view.inSymbol() && !scene3D))
        return;
    const fla::camera::State state = fla::camera::stateAt(*scene, view.playheadFrame(), document->width, document->height);
    const fla::scene3d::Shot shot = scene3D ? fla::scene3d::shotAt(*scene3D, view.playheadFrame()) : fla::scene3d::Shot();
    const QString text = scene3D
        ? QString("3D camera  %1 away   turn %2\u00b0   rise %3\u00b0      Drag: go round   Shift: nearer   Alt: slide   Ctrl: look round   Ctrl+Shift: go forward")
              .arg(shot.distance, 0, 'f', 1)
              .arg(shot.turn, 0, 'f', 0)
              .arg(shot.rise, 0, 'f', 0)
        : fla::camera::filmingOf(*scene)
        ? QString("Camera  %1, %2   %3%   %4\u00b0")
              .arg(state.x, 0, 'f', 0)
              .arg(state.y, 0, 'f', 0)
              .arg(state.zoom, 0, 'f', 0)
              .arg(state.rotation, 0, 'f', 0)
        : QString("Camera: drag to pan, Shift-drag to zoom, Alt-drag to turn");
    // In the view's own corner, wherever the stage has been scrolled to.
    (void)scale;
    painter.save();
    painter.resetTransform();
    QFont font = painter.font();
    font.setPixelSize(12);
    painter.setFont(font);
    const QRectF box(8.0, 8.0, painter.fontMetrics().horizontalAdvance(text) + 14.0, 22.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 160));
    painter.drawRoundedRect(box, 4.0, 4.0);
    painter.setPen(Qt::white);
    painter.drawText(box, Qt::AlignCenter, text);
    painter.restore();
}
